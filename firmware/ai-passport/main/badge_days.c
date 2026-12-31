// main/badge_days.c —— 倒数日:列表页展示「还有 N 天」,数据来自手机面板。
#include "badge_days.h"

#include "badge_days_math.h"
#include "badge_power.h"
#include "badge_theme.h"
#include "badge_ui.h"

#include "bsp_display.h"

#include "esp_log.h"
#include "lvgl.h"
#include "nvs.h"
#include <stdio.h>
#include <time.h>

static const char *TAG = "badge_days";

#define NVS_NS "days"

static lv_obj_t *s_scr;
static lv_obj_t *s_title;
static lv_obj_t *s_rows[BADGE_DAYS_MAX];     // 每条:名称 + 天数
static lv_obj_t *s_hint;
static bool s_active;
static bool s_loaded;

static badge_day_item_t s_items[BADGE_DAYS_MAX];
static int s_count;

// ---- 数据 ----

int badge_days_count(void) { return s_count; }

const badge_day_item_t *badge_days_items(void) { return s_items; }

static void days_load(void)
{
    s_count = 0;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return;
    uint8_t n = 0;
    if (nvs_get_u8(h, "n", &n) == ESP_OK && n <= BADGE_DAYS_MAX) {
        for (int i = 0; i < n; i++) {
            char key[4] = "d0";
            key[1] = (char)('0' + i);
            size_t len = sizeof(badge_day_item_t);
            if (nvs_get_blob(h, key, &s_items[i], &len) == ESP_OK &&
                len == sizeof(badge_day_item_t)) {
                s_count++;
            }
        }
    }
    nvs_close(h);
}

bool badge_days_set(const badge_day_item_t *items, int n)
{
    if (n < 0 || n > BADGE_DAYS_MAX || (!items && n > 0)) return false;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return false;
    nvs_set_u8(h, "n", (uint8_t)n);
    for (int i = 0; i < n; i++) {
        char key[4] = "d0";
        key[1] = (char)('0' + i);
        badge_day_item_t it = items[i];
        it.name[sizeof(it.name) - 1] = '\0';
        nvs_set_blob(h, key, &it, sizeof(it));
    }
    nvs_commit(h);
    nvs_close(h);
    s_count = n;
    if (n) memcpy(s_items, items, (size_t)n * sizeof(badge_day_item_t));
    ESP_LOGI(TAG, "倒数日已更新:%d 条", n);
    return true;
}

// ---- 渲染(日期换算用 badge_days_math,host 门禁可测) ----

static void render(void)
{
    int64_t today = (time(NULL) + 8 * 3600) / 86400;   // 北京时间的 epoch 天数
    bool synced = time(NULL) > 1735689600;

    if (s_count == 0) {
        for (int i = 0; i < BADGE_DAYS_MAX; i++) lv_obj_add_flag(s_rows[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_hint, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(s_title, "倒数日");
        return;
    }
    lv_obj_add_flag(s_hint, LV_OBJ_FLAG_HIDDEN);

    for (int i = 0; i < BADGE_DAYS_MAX; i++) {
        if (i >= s_count) { lv_obj_add_flag(s_rows[i], LV_OBJ_FLAG_HIDDEN); continue; }
        lv_obj_remove_flag(s_rows[i], LV_OBJ_FLAG_HIDDEN);
        int64_t target = badge_days_from_civil(s_items[i].year, s_items[i].month, s_items[i].day);
        int64_t diff = target - today;
        char line[64];
        if (!synced) {
            snprintf(line, sizeof(line), "%s  -- 天", s_items[i].name);
        } else if (diff == 0) {
            snprintf(line, sizeof(line), "%s  就是今天", s_items[i].name);
        } else if (diff > 0) {
            snprintf(line, sizeof(line), "%s  还有 %d 天", s_items[i].name, (int)diff);
        } else {
            snprintf(line, sizeof(line), "%s  已过 %d 天", s_items[i].name, (int)(-diff));
        }
        lv_label_set_text(s_rows[i], line);
    }
}

void badge_days_start(void)
{
    if (s_scr) return;
    s_scr = lv_obj_create(NULL);
    lv_obj_set_style_pad_all(s_scr, 0, 0);
    lv_obj_set_style_border_width(s_scr, 0, 0);
    lv_obj_set_style_radius(s_scr, 0, 0);
    lv_obj_clear_flag(s_scr, LV_OBJ_FLAG_SCROLLABLE);

    s_title = lv_label_create(s_scr);
    lv_obj_set_style_text_font(s_title, &app_font_22, 0);
    lv_obj_set_pos(s_title, 0, 24);
    lv_obj_set_width(s_title, 240);
    lv_obj_set_style_text_align(s_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(s_title, "倒数日");

    for (int i = 0; i < BADGE_DAYS_MAX; i++) {
        s_rows[i] = lv_label_create(s_scr);
        lv_obj_set_style_text_font(s_rows[i], &app_font_16, 0);
        lv_obj_set_width(s_rows[i], 216);
        lv_label_set_long_mode(s_rows[i], LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(s_rows[i], 12, 78 + i * 34);
    }

    s_hint = lv_label_create(s_scr);
    lv_obj_set_style_text_font(s_hint, &app_font_14, 0);
    lv_label_set_text(s_hint, "在手机面板添加 · OK长按返回");
    lv_obj_align(s_hint, LV_ALIGN_BOTTOM_MID, 0, -8);

    if (!s_loaded) {
        days_load();
        s_loaded = true;
    }
}

void badge_days_enter(void)
{
    if (!s_scr) return;
    if (!bsp_lvgl_lock(500)) {
        ESP_LOGE(TAG, "LVGL 锁超时,进入倒数日失败");
        return;
    }
    s_active = true;
    days_load();   // 面板可能刚改过
    lv_obj_set_style_bg_color(s_scr, lv_color_hex(BADGE_PAL->paper), 0);
    lv_obj_set_style_text_color(s_title, lv_color_hex(BADGE_PAL->ink), 0);
    for (int i = 0; i < BADGE_DAYS_MAX; i++) {
        lv_obj_set_style_text_color(s_rows[i], lv_color_hex(BADGE_PAL->ink), 0);
    }
    lv_obj_set_style_text_color(s_hint, lv_color_hex(BADGE_PAL->gray), 0);
    render();
    lv_screen_load(s_scr);
    bsp_lvgl_unlock();
}

void badge_days_exit(void)
{
    if (!s_active) return;
    if (!bsp_lvgl_lock(500)) return;
    s_active = false;
    lv_screen_load(badge_ui_screen());
    bsp_lvgl_unlock();
}

bool badge_days_active(void) { return s_active; }

bool badge_days_key(bsp_btn_t btn, bsp_btn_ev_t ev)
{
    // 条目一屏放得下(≤5),UP/DOWN 无需翻页:吞掉避免误触形象切换即可。
    (void)btn; (void)ev;
    return s_active && (btn == BSP_BTN_UP || btn == BSP_BTN_DOWN) &&
           ev == BSP_BTN_CLICK;
}
