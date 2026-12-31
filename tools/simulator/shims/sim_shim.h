// tools/simulator/shims/sim_shim.h —— 模拟器桩:替换固件 BSP/NVS/任务环境,
// 使 badge_ui.c / badge_weather_map.c 与生成的资产 C 文件原样编译运行。
//
// 放在 include 搜索路径最前,覆盖固件同名头文件(esp_err/esp_timer/bsp_display);
// badge_config.h / badge_net.h / badge_power.h 使用固件真实头文件(纯声明),
// 其函数实现与全局单例在本文件提供。
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"  // 桩版(shims/esp_err.h)

// esp_timer.h / bsp_display.h 的桩接口(同目录同名头文件声明,此处不重复):
//   int64_t esp_timer_get_time(void);
//   bool bsp_lvgl_lock(int); void bsp_lvgl_unlock(void);
//   void bsp_display_backlight(uint8_t);

// ---- 假状态(模拟器数据源;结构体直接复用固件 badge_power.h,避免重复定义冲突) ----
#include "badge_power.h"

extern badge_power_state_t g_sim_power;

// badge_power.h 的桩实现
const badge_power_state_t *badge_power_state(void);
bool badge_power_screen_on(void);
void badge_power_tick(void);
void badge_power_activity(void);
void badge_power_kick_display(void);
void badge_power_hold_awake(bool hold);

// badge_config.h 的桩实现(单例在 main_sim.c 填默认值)
esp_err_t badge_config_save(void);
esp_err_t badge_config_clear_wifi(void);
uint32_t badge_config_next_ble_counter(void);

// badge_theme.c 依赖的 NVS/持久化桩(badge_theme.c 已编入模拟器)
// 主题保存直接落到 g_badge_cfg(内存态),无需额外桩。

// ---- NVS 桩(内存键值,badge_pomo/badge_days 的 NVS 读写落到这里) ----
typedef uint32_t nvs_handle_t;

esp_err_t nvs_open(const char *ns, int mode, nvs_handle_t *out);
void nvs_close(nvs_handle_t h);
esp_err_t nvs_get_u8(nvs_handle_t h, const char *key, uint8_t *v);
esp_err_t nvs_get_u32(nvs_handle_t h, const char *key, uint32_t *v);
esp_err_t nvs_get_blob(nvs_handle_t h, const char *key, void *out, size_t *len);
esp_err_t nvs_set_u8(nvs_handle_t h, const char *key, uint8_t v);
esp_err_t nvs_set_u32(nvs_handle_t h, const char *key, uint32_t v);
esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *data, size_t len);
esp_err_t nvs_commit(nvs_handle_t h);
