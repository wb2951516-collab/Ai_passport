// main/badge_config.c —— NVS 配置存储与默认值。
#include "badge_config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "badge_cfg";

badge_config_t g_badge_cfg;

static const char *NVS_NS = "badge";

static void set_str(char *dst, size_t cap, const char *src)
{
    if (!src) src = "";
    strncpy(dst, src, cap - 1);
    dst[cap - 1] = '\0';
}

static void defaults(void)
{
    memset(&g_badge_cfg, 0, sizeof(g_badge_cfg));
    set_str(g_badge_cfg.name, sizeof(g_badge_cfg.name), "您的姓名");
    set_str(g_badge_cfg.dept, sizeof(g_badge_cfg.dept), "地服部");
    set_str(g_badge_cfg.center, sizeof(g_badge_cfg.center), "供应商管理中心");
    set_str(g_badge_cfg.qr, sizeof(g_badge_cfg.qr),
            "MECARD:N:您的姓名;TEL:;ORG:祥鹏航空;;");
    set_str(g_badge_cfg.city, sizeof(g_badge_cfg.city), "昆明");
    g_badge_cfg.lat = 25.0389;   // 昆明长水:祥鹏主基地
    g_badge_cfg.lon = 102.7183;
    set_str(g_badge_cfg.qweather_key, sizeof(g_badge_cfg.qweather_key), "");
    set_str(g_badge_cfg.seal_text, sizeof(g_badge_cfg.seal_text), "祥鹏");
    set_str(g_badge_cfg.org_en, sizeof(g_badge_cfg.org_en), "LuckyAir");
    set_str(g_badge_cfg.org_cn, sizeof(g_badge_cfg.org_cn), "祥鹏航空");
    g_badge_cfg.avatar_mode = BADGE_AVATAR_DOG;
    g_badge_cfg.dog_expr = 5;  // BADGE_DOG_GENTLE 睁眼微笑(见 badge_assets.h)
    set_str(g_badge_cfg.wifi_ssid, sizeof(g_badge_cfg.wifi_ssid), "");
    set_str(g_badge_cfg.wifi_pass, sizeof(g_badge_cfg.wifi_pass), "");
    g_badge_cfg.theme = 0;
    g_badge_cfg.screen_off_s = 30;   // 无操作 30s 熄屏;0=常亮(面板可改)
    // 默认 70%:doze 迭代起屏幕是常亮使用的桌面设备,70% 白天工位清晰可读
    // 且显著省电;老设备 NVS 里已存过 bright 的不受影响,只有全新刷机生效。
    g_badge_cfg.brightness = 70;
}

static void load_str(nvs_handle_t h, const char *key, char *dst, size_t cap)
{
    size_t len = cap;
    if (nvs_get_str(h, key, dst, &len) != ESP_OK) {
        // 保持 defaults 中的值
    }
}

esp_err_t badge_config_load(void)
{
    defaults();
    // NVS 必须先于首次 nvs_open 初始化(幂等;badge_net_start 中的调用是空操作)。
    esp_err_t init_err = nvs_flash_init();
    if (init_err == ESP_ERR_NVS_NO_FREE_PAGES || init_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS 布局不兼容,擦除重建");
        ESP_ERROR_CHECK(nvs_flash_erase());
        init_err = nvs_flash_init();
    }
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (err != ESP_OK) {
        if (err == ESP_ERR_NVS_NOT_FOUND) {
            ESP_LOGI(TAG, "无已存配置,使用默认值");
            return init_err == ESP_OK ? ESP_OK : init_err;
        }
        return err;
    }
    load_str(h, "name", g_badge_cfg.name, sizeof(g_badge_cfg.name));
    load_str(h, "dept", g_badge_cfg.dept, sizeof(g_badge_cfg.dept));
    load_str(h, "center", g_badge_cfg.center, sizeof(g_badge_cfg.center));
    load_str(h, "qr", g_badge_cfg.qr, sizeof(g_badge_cfg.qr));
    load_str(h, "city", g_badge_cfg.city, sizeof(g_badge_cfg.city));
    nvs_get_u8(h, "avatar", &g_badge_cfg.avatar_mode);
    nvs_get_u8(h, "dogexpr", &g_badge_cfg.dog_expr);

    char buf[BADGE_CFG_QR_MAX];
    size_t len = sizeof(buf);
    if (nvs_get_str(h, "lat", buf, &len) == ESP_OK) {
        char *end = NULL;
        double v = strtod(buf, &end);
        if (end && *end == '\0' && end != buf) g_badge_cfg.lat = v;
    }
    len = sizeof(buf);
    if (nvs_get_str(h, "lon", buf, &len) == ESP_OK) {
        char *end = NULL;
        double v = strtod(buf, &end);
        if (end && *end == '\0' && end != buf) g_badge_cfg.lon = v;
    }
    load_str(h, "qkey", g_badge_cfg.qweather_key, sizeof(g_badge_cfg.qweather_key));
    load_str(h, "seal", g_badge_cfg.seal_text, sizeof(g_badge_cfg.seal_text));
    load_str(h, "orgen", g_badge_cfg.org_en, sizeof(g_badge_cfg.org_en));
    load_str(h, "orgcn", g_badge_cfg.org_cn, sizeof(g_badge_cfg.org_cn));
    load_str(h, "ssid", g_badge_cfg.wifi_ssid, sizeof(g_badge_cfg.wifi_ssid));
    load_str(h, "wpass", g_badge_cfg.wifi_pass, sizeof(g_badge_cfg.wifi_pass));
    nvs_get_u8(h, "theme", &g_badge_cfg.theme);
    nvs_get_u16(h, "screenoff", &g_badge_cfg.screen_off_s);
    // clamp:旧固件不会写 bright,NVS 里可能是 0;若原样采用就成了"黑屏自锁"。
    uint8_t bright = 100;
    if (nvs_get_u8(h, "bright", &bright) == ESP_OK) {
        if (bright < BADGE_BRIGHTNESS_MIN) bright = BADGE_BRIGHTNESS_MIN;
        if (bright > 100) bright = 100;
        g_badge_cfg.brightness = bright;
    }
    nvs_close(h);
    return ESP_OK;
}

esp_err_t badge_config_save(void)
{
    // nvs_flash_init 已在 badge_config_load 中完成;此处直接使用。
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;

    char buf[32];
    snprintf(buf, sizeof(buf), "%.4f", g_badge_cfg.lat);
    nvs_set_str(h, "lat", buf);
    snprintf(buf, sizeof(buf), "%.4f", g_badge_cfg.lon);
    nvs_set_str(h, "lon", buf);
    nvs_set_str(h, "name", g_badge_cfg.name);
    nvs_set_str(h, "dept", g_badge_cfg.dept);
    nvs_set_str(h, "center", g_badge_cfg.center);
    nvs_set_str(h, "qr", g_badge_cfg.qr);
    nvs_set_str(h, "city", g_badge_cfg.city);
    nvs_set_str(h, "qkey", g_badge_cfg.qweather_key);
    nvs_set_str(h, "seal", g_badge_cfg.seal_text);
    nvs_set_str(h, "orgen", g_badge_cfg.org_en);
    nvs_set_str(h, "orgcn", g_badge_cfg.org_cn);
    nvs_set_str(h, "ssid", g_badge_cfg.wifi_ssid);
    nvs_set_str(h, "wpass", g_badge_cfg.wifi_pass);
    nvs_set_u8(h, "theme", g_badge_cfg.theme);
    nvs_set_u8(h, "avatar", g_badge_cfg.avatar_mode);
    nvs_set_u8(h, "dogexpr", g_badge_cfg.dog_expr);
    nvs_set_u16(h, "screenoff", g_badge_cfg.screen_off_s);
    nvs_set_u8(h, "bright", g_badge_cfg.brightness);
    err = nvs_commit(h);
    nvs_close(h);
    return err;
}

esp_err_t badge_config_clear_wifi(void)
{
    set_str(g_badge_cfg.wifi_ssid, sizeof(g_badge_cfg.wifi_ssid), "");
    set_str(g_badge_cfg.wifi_pass, sizeof(g_badge_cfg.wifi_pass), "");
    return badge_config_save();
}
