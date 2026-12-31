// tools/simulator/sim_shim.c —— 桩实现:时钟、锁、背光、假电量/配置。
#include "sim_shim.h"

#include "SDL.h"

#include <stdio.h>

#include "badge_config.h"  // g_badge_cfg 真实声明(单例定义在本文件)
#include "badge_net.h"     // g_badge_net

// ---- 时钟 ----

int64_t esp_timer_get_time(void)
{
    return (int64_t)SDL_GetTicks() * 1000;
}

// ---- LVGL 锁(单线程,空锁) ----

bool bsp_lvgl_lock(int timeout_ms)
{
    (void)timeout_ms;
    return true;
}

void bsp_lvgl_unlock(void)
{
}

void bsp_display_backlight(uint8_t percent)
{
    static uint8_t last = 255;
    if (percent != last) {
        printf("[sim] backlight %u%%\n", (unsigned)percent);
        last = percent;
    }
}

// ---- 假电量状态(按键 'b' 循环切换,见 main_sim.c) ----

badge_power_state_t g_sim_power = { .soc = 78, .mv = 3900, .low = false, .critical = false, .charging = false };

const badge_power_state_t *badge_power_state(void)
{
    return &g_sim_power;
}

bool badge_power_screen_on(void)
{
    return true;
}

void badge_power_tick(void)
{
}

void badge_power_activity(void)
{
}

void badge_power_kick_display(void)
{
}

void badge_power_hold_awake(bool hold)
{
    (void)hold;   // 模拟器无 doze,常亮保持为空操作
}

// ---- badge_config 桩(单例定义;保存即打印) ----

// badge_config.h 声明的全局单例,固件里定义在 badge_config.c(模拟器不编译)。
badge_config_t g_badge_cfg;

esp_err_t badge_config_save(void)
{
    printf("[sim] config saved: name=%s dept=%s\n", g_badge_cfg.name, g_badge_cfg.dept);
    return ESP_OK;
}

esp_err_t badge_config_clear_wifi(void)
{
    return ESP_OK;
}

uint32_t badge_config_next_ble_counter(void)
{
    static uint32_t counter = 100;
    return ++counter;
}

// ---- NVS 桩:命名空间×键 内存表(上限 32 条,值最大 256B) ----

#include <string.h>

#define SIM_NVS_MAX   32
#define SIM_VAL_MAX   256

typedef struct {
    char ns[12];
    char key[16];
    uint8_t data[SIM_VAL_MAX];
    size_t len;
} sim_nvs_entry_t;

static sim_nvs_entry_t s_nvs[SIM_NVS_MAX];
static char s_nvs_ns[8][12];      // handle(1..8) → 命名空间

#define NVS_MODE_RDONLY 0   // 与 IDF nvs_open 语义一致的常量(桩内不区分)

static sim_nvs_entry_t *nvs_find(nvs_handle_t h, const char *key)
{
    const char *ns = s_nvs_ns[h % 8][0] ? s_nvs_ns[h % 8] : "";
    for (int i = 0; i < SIM_NVS_MAX; i++) {
        if (!strcmp(s_nvs[i].ns, ns) && !strcmp(s_nvs[i].key, key)) return &s_nvs[i];
    }
    return NULL;
}

esp_err_t nvs_open(const char *ns, int mode, nvs_handle_t *out)
{
    (void)mode;
    static uint32_t handle_seq = 1;
    *out = handle_seq++;
    snprintf(s_nvs_ns[*out % 8], sizeof(s_nvs_ns[0]), "%s", ns);
    return ESP_OK;
}

void nvs_close(nvs_handle_t h) { (void)h; }

esp_err_t nvs_get_u8(nvs_handle_t h, const char *key, uint8_t *v)
{
    sim_nvs_entry_t *e = nvs_find(h, key);
    if (!e || e->len != 1) return 0x1101;   // ESP_ERR_NVS_NOT_FOUND
    *v = e->data[0];
    return ESP_OK;
}

esp_err_t nvs_get_u32(nvs_handle_t h, const char *key, uint32_t *v)
{
    sim_nvs_entry_t *e = nvs_find(h, key);
    if (!e || e->len != 4) return 0x1101;
    memcpy(v, e->data, 4);
    return ESP_OK;
}

esp_err_t nvs_get_blob(nvs_handle_t h, const char *key, void *out, size_t *len)
{
    sim_nvs_entry_t *e = nvs_find(h, key);
    if (!e) return 0x1101;
    if (*len < e->len) return 0x1104;       // ESP_ERR_NVS_INVALID_LENGTH
    memcpy(out, e->data, e->len);
    *len = e->len;
    return ESP_OK;
}

static esp_err_t nvs_put(nvs_handle_t h, const char *key, const void *data, size_t len)
{
    const char *ns = s_nvs_ns[h % 8][0] ? s_nvs_ns[h % 8] : "";
    sim_nvs_entry_t *e = nvs_find(h, key);
    if (!e) {
        for (int i = 0; i < SIM_NVS_MAX; i++) {
            if (s_nvs[i].len == 0 && !s_nvs[i].ns[0]) { e = &s_nvs[i]; break; }
        }
        if (!e) return 1;
        snprintf(e->ns, sizeof(e->ns), "%s", ns);
        snprintf(e->key, sizeof(e->key), "%s", key);
    }
    memcpy(e->data, data, len);
    e->len = len;
    return ESP_OK;
}

esp_err_t nvs_set_u8(nvs_handle_t h, const char *key, uint8_t v)
{
    return nvs_put(h, key, &v, 1);
}

esp_err_t nvs_set_u32(nvs_handle_t h, const char *key, uint32_t v)
{
    return nvs_put(h, key, &v, 4);
}

esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *data, size_t len)
{
    return nvs_put(h, key, data, len);
}

esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return ESP_OK; }
