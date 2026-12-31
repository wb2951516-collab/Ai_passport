// main/badge_avatar.c —— 自定义头像/LOGO 存储与渲染(设计见头文件)。
// 固件:storage 裸分区 + esp_partition_mmap 零拷贝;模拟器(BADGE_SIM):
// 内存位槽 + 测试图案,用于验证 LVGL9 RGB565A8 渲染路径,不依赖 IDF 头文件。
#include "badge_avatar.h"

#include "badge_ui.h"

#include "bsp_display.h"

#include <string.h>

#ifndef BADGE_SIM
#include "esp_partition.h"
#endif

// 头部:magic(4) + w(u16) + h(u16),最后写入 = 提交标记。
#define HDR_SIZE 8

typedef struct {
    bool valid;
    lv_image_dsc_t dsc;           // badge_avatar_image() 返回值
#ifndef BADGE_SIM
    esp_partition_mmap_handle_t map;
    const uint8_t *pixels;        // mmap 后的像素基址(无效时为 NULL)
#else
    uint8_t *pixels;
#endif
} slot_t;

static slot_t s_slot[2];
static bool s_uploading[2];   // begin..commit 之间拒绝重复上传
static size_t s_written[2];   // 上传已写字节(此时位槽尚未装配,与 dsc 无关)

static void dsc_init(lv_image_dsc_t *dsc, uint16_t w, uint16_t h, const void *data)
{
    memset(dsc, 0, sizeof(*dsc));
    dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
    dsc->header.cf = LV_COLOR_FORMAT_RGB565A8;
    dsc->header.w = w;
    dsc->header.h = h;
    dsc->header.stride = w * 2;
    // RGB565 平面(w*h*2) + A8 平面(w*h);解码器用 data_size 校验缓冲,不能为 0。
    dsc->data_size = (uint32_t)w * h * 3;
    dsc->data = data;
}

// ---- 模拟器实现 ----
#ifdef BADGE_SIM

#include <stdio.h>
#include <stdlib.h>

static uint8_t sim_pixels[2][BADGE_CUSTOM_IMG_BYTES];   // [0]头像位 [1]LOGO 位

static void sim_slot_reset(int idx, int w, int h)
{
    slot_t *s = &s_slot[idx];
    memset(s, 0, sizeof(*s));
    // 测试图案:RGB565 红绿渐变斜纹 + 圆形 alpha 蒙版,验证双平面混合与圆边。
    const int cx = w / 2, cy = h / 2, r = w / 2 - 1;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int i = y * w + x;
            int dx = x - cx, dy = y - cy;
            uint16_t rgb = (uint16_t)(((x * 31 / w) << 11) | ((y * 63 / h) << 5) | 0x1F);
            uint8_t a = (dx * dx + dy * dy <= r * r) ? 255 : 0;
            sim_pixels[idx][i * 2] = (uint8_t)(rgb & 0xFF);
            sim_pixels[idx][i * 2 + 1] = (uint8_t)(rgb >> 8);
            sim_pixels[idx][2 * w * h + i] = a;
        }
    }
    s->pixels = sim_pixels[idx];
    dsc_init(&s->dsc, w, h, sim_pixels[idx]);
    s->valid = true;
}

esp_err_t badge_avatar_init(void)
{
    if (getenv("SIM_AVATAR_CUSTOM")) {
        sim_slot_reset(BADGE_AVATAR_KIND_IMG, BADGE_CUSTOM_IMG_W, BADGE_CUSTOM_IMG_H);
    }
    sim_slot_reset(BADGE_AVATAR_KIND_LOGO, BADGE_LOGO_IMG_W, BADGE_LOGO_IMG_H);
    return ESP_OK;
}

bool badge_avatar_valid(badge_avatar_kind_t kind) { return s_slot[kind].valid; }

const lv_image_dsc_t *badge_avatar_image(badge_avatar_kind_t kind)
{
    return s_slot[kind].valid ? &s_slot[kind].dsc : NULL;
}

esp_err_t badge_avatar_upload_begin(badge_avatar_kind_t kind) { (void)kind; return ESP_OK; }

esp_err_t badge_avatar_upload_chunk(badge_avatar_kind_t kind, const uint8_t *data, size_t len)
{
    (void)kind; (void)data; (void)len;
    return ESP_OK;
}

esp_err_t badge_avatar_upload_commit(badge_avatar_kind_t kind) { (void)kind; return ESP_OK; }

void badge_avatar_upload_abort(badge_avatar_kind_t kind) { (void)kind; }

// ---- 固件实现 ----
#else

#include "esp_log.h"
#include "esp_partition.h"

static const char *TAG = "badge_avatar";

// ---- storage 分区位槽布局(分区 3MB,0x40 子类型,见 partitions.csv) ----
// [0x00000] 头像位槽 9 扇区 (36864B):8B 头 + 36300B 像素
// [0x10000] LOGO 位槽 2 扇区 ( 8192B):8B 头 +  6912B 像素
#define SLOT_ALIGN        0x1000
#define SLOT_IMG_OFF      0x00000
#define SLOT_IMG_CAP      (8 + BADGE_CUSTOM_IMG_BYTES)
#define SLOT_LOGO_OFF     0x10000
#define SLOT_LOGO_CAP     (8 + BADGE_LOGO_IMG_BYTES)
#define SLOT_CAP(kind)    ((kind) == BADGE_AVATAR_KIND_IMG ? SLOT_IMG_CAP : SLOT_LOGO_CAP)
#define SLOT_OFF(kind)    ((kind) == BADGE_AVATAR_KIND_IMG ? SLOT_IMG_OFF : SLOT_LOGO_OFF)
#define SLOT_SIZE(kind)   (((SLOT_CAP(kind)) + SLOT_ALIGN - 1) & ~(SLOT_ALIGN - 1))

static const esp_partition_t *s_part;

static void slot_unmap(slot_t *s)
{
    if (s->pixels) {
        esp_partition_munmap(s->map);
        s->pixels = NULL;
    }
    s->valid = false;
}

// 读 8B 头并校验;有效则 mmap 像素并装配描述符。
static esp_err_t slot_map(slot_t *s, badge_avatar_kind_t kind)
{
    uint16_t w = (kind == BADGE_AVATAR_KIND_IMG) ? BADGE_CUSTOM_IMG_W : BADGE_LOGO_IMG_W;
    uint16_t h = (kind == BADGE_AVATAR_KIND_IMG) ? BADGE_CUSTOM_IMG_H : BADGE_LOGO_IMG_H;
    const char *magic = (kind == BADGE_AVATAR_KIND_IMG) ? "AVA1" : "LGO1";

    uint8_t hdr[HDR_SIZE];
    esp_err_t err = esp_partition_read(s_part, SLOT_OFF(kind), hdr, sizeof(hdr));
    if (err != ESP_OK) return err;
    if (memcmp(hdr, magic, 4) != 0) return ESP_ERR_NOT_FOUND;
    uint16_t hw, hh;
    memcpy(&hw, hdr + 4, 2);
    memcpy(&hh, hdr + 6, 2);
    if (hw != w || hh != h) return ESP_ERR_NOT_FOUND;

    const void *mapped = NULL;
    err = esp_partition_mmap(s_part, SLOT_OFF(kind) + HDR_SIZE, (size_t)w * h * 3,
                             ESP_PARTITION_MMAP_DATA, &mapped, &s->map);
    if (err != ESP_OK) return err;
    s->pixels = (const uint8_t *)mapped;

    dsc_init(&s->dsc, w, h, s->pixels);
    s->valid = true;
    return ESP_OK;
}

// 置无效并让 UI 立即回退(在 LVGL 锁内重绘,杜绝并发读被擦写区域)。
static void slot_invalidate(badge_avatar_kind_t kind)
{
    slot_t *s = &s_slot[kind];
    if (!s->valid && !s->pixels) return;
    slot_unmap(s);
    badge_ui_refresh_avatar();   // 内部持 LVGL 锁重绘形象/品牌位
}

esp_err_t badge_avatar_init(void)
{
    static bool inited;
    if (inited) return ESP_OK;
    s_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                      (esp_partition_subtype_t)0x40, "storage");
    if (!s_part) {
        ESP_LOGE(TAG, "未找到 storage 分区(旧分区表?),自定义头像不可用");
        return ESP_ERR_NOT_FOUND;
    }
    esp_err_t e1 = slot_map(&s_slot[BADGE_AVATAR_KIND_IMG], BADGE_AVATAR_KIND_IMG);
    esp_err_t e2 = slot_map(&s_slot[BADGE_AVATAR_KIND_LOGO], BADGE_AVATAR_KIND_LOGO);
    ESP_LOGI(TAG, "storage 分区 %uKB:头像=%s LOGO=%s",
             (unsigned)(s_part->size / 1024),
             e1 == ESP_OK ? "有效上传图" : "无",
             e2 == ESP_OK ? "有效上传图" : "无");
    inited = true;
    return ESP_OK;
}

bool badge_avatar_valid(badge_avatar_kind_t kind) { return s_slot[kind].valid; }

const lv_image_dsc_t *badge_avatar_image(badge_avatar_kind_t kind)
{
    return s_slot[kind].valid ? &s_slot[kind].dsc : NULL;
}

esp_err_t badge_avatar_upload_begin(badge_avatar_kind_t kind)
{
    if (kind != BADGE_AVATAR_KIND_IMG && kind != BADGE_AVATAR_KIND_LOGO) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_uploading[kind]) return ESP_ERR_INVALID_STATE;
    slot_invalidate(kind);
    esp_err_t err = esp_partition_erase_range(s_part, SLOT_OFF(kind), SLOT_SIZE(kind));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "位槽擦除失败: %s", esp_err_to_name(err));
        return err;
    }
    s_written[kind] = 0;
    s_uploading[kind] = true;
    return ESP_OK;
}

esp_err_t badge_avatar_upload_chunk(badge_avatar_kind_t kind, const uint8_t *data, size_t len)
{
    if (!s_uploading[kind]) return ESP_ERR_INVALID_STATE;
    if (s_written[kind] + len > SLOT_CAP(kind) - HDR_SIZE) return ESP_ERR_INVALID_SIZE;
    esp_err_t err = esp_partition_write(s_part, SLOT_OFF(kind) + HDR_SIZE + s_written[kind],
                                        data, len);
    if (err == ESP_OK) s_written[kind] += len;
    return err;
}

esp_err_t badge_avatar_upload_commit(badge_avatar_kind_t kind)
{
    if (!s_uploading[kind]) return ESP_ERR_INVALID_STATE;
    uint16_t w = (kind == BADGE_AVATAR_KIND_IMG) ? BADGE_CUSTOM_IMG_W : BADGE_LOGO_IMG_W;
    uint16_t h = (kind == BADGE_AVATAR_KIND_IMG) ? BADGE_CUSTOM_IMG_H : BADGE_LOGO_IMG_H;
    if (s_written[kind] != (size_t)w * h * 3) {
        s_written[kind] = 0;
        s_uploading[kind] = false;
        ESP_LOGE(TAG, "上传字节数不符,放弃提交");
        return ESP_ERR_INVALID_SIZE;
    }
    const char *magic = (kind == BADGE_AVATAR_KIND_IMG) ? "AVA1" : "LGO1";
    uint8_t hdr[HDR_SIZE];
    memcpy(hdr, magic, 4);
    memcpy(hdr + 4, &w, 2);
    memcpy(hdr + 6, &h, 2);
    esp_err_t err = esp_partition_write(s_part, SLOT_OFF(kind), hdr, sizeof(hdr));
    s_written[kind] = 0;
    s_uploading[kind] = false;
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "头部写入失败: %s", esp_err_to_name(err));
        return err;
    }
    err = slot_map(&s_slot[kind], kind);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "上传图已生效(kind=%d %ux%u)", (int)kind, w, h);
        badge_ui_refresh_avatar();
    }
    return err;
}

void badge_avatar_upload_abort(badge_avatar_kind_t kind)
{
    s_written[kind] = 0;
    s_uploading[kind] = false;
}
#endif
