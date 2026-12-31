// main/badge_power.c —— CW2017 电量轮询 + 背光自动熄屏 + doze 省电状态机。
//
// 三级能耗阶梯:
//   亮屏   —— WiFi(MAX modem sleep)+BLE 可连接广播+面板 60Hz,全功能。
//   熄屏   —— 只关背光并冻结 UI 重绘;WiFi/BLE 保持,面板/配网随时可达。
//   doze   —— 熄屏持续 60s 后:WiFi stop、BLE 广播停、LCD 面板 Sleep In、
//             UI 定时器暂停、CPU 降频 40MHz。任意按键唤醒并立即重连同步。
//             目标:8 小时工作日(亮屏约 1h + 待机 7h)总耗电 <150mAh。
// 例外:充电中不进 doze(插着 USB 时面板/配网随时可用);配网热点开着不进;
//       勿扰屏/番茄钟(badge_power_hold_awake)不熄屏也不进。
// 熄屏时长由 NVS 配置 screen_off_s 决定(badge_config);0 = 常亮。
#include "badge_power.h"

#include "badge_ble.h"
#include "badge_config.h"
#include "badge_net.h"
#include "badge_ui.h"
#include "bsp_battery.h"
#include "bsp_display.h"

#include "esp_log.h"
#include "esp_pm.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "badge_pwr";

#define POLL_PERIOD_MS      10000
#define SOC_SMOOTH_N        6
#define LOW_SOC_PCT         20
#define CRITICAL_SOC_PCT    10
#define CHARGE_MV_THRESHOLD 4150   // 电压高且满电 → 视为充电中(启发式)
#define CRITICAL_FLASH_MS   2000   // 低电提醒:每次点亮 2s
#define CRITICAL_EVERY_MS   60000  // 低电提醒间隔 60s
#define DOZE_AFTER_OFF_US   (60LL * 1000000)  // 熄屏持续 60s 后进入 doze

static badge_power_state_t s_state;
static volatile int64_t s_last_activity_us;
static volatile bool s_screen_on = true;
static int64_t s_flash_off_us;
static int64_t s_next_critical_flash_us;
static int64_t s_screen_off_us;      // 进入熄屏的时刻(0=亮屏)
static bool s_hold_awake;            // 功能页保持常亮
static volatile bool s_doze;
static bool s_started;

// 点亮时使用的亮度。三处原本硬编码 100 的地方统一走这里,避免漏改。
static uint8_t bl_on_level(void)
{
    uint8_t b = g_badge_cfg.brightness;
    if (b < BADGE_BRIGHTNESS_MIN) b = BADGE_BRIGHTNESS_MIN;
    if (b > 100) b = 100;
    return b;
}

// 电量读数滑动平均(单写者:轮询任务)。
static void poll_once(void)
{
    int soc = bsp_battery_soc();
    int mv = bsp_battery_mv();
    static int history[SOC_SMOOTH_N];
    static int filled;

    if (soc >= 0) {
        history[filled % SOC_SMOOTH_N] = soc;
        filled++;
        int sum = 0;
        int n = filled < SOC_SMOOTH_N ? filled : SOC_SMOOTH_N;
        for (int i = 0; i < n; i++) sum += history[i];
        s_state.soc = (sum + n / 2) / n;
    } else {
        s_state.soc = -1;
    }
    s_state.mv = mv;
    s_state.low = s_state.soc >= 0 && s_state.soc <= LOW_SOC_PCT;
    s_state.critical = s_state.soc >= 0 && s_state.soc <= CRITICAL_SOC_PCT;
    s_state.charging = mv > CHARGE_MV_THRESHOLD && s_state.soc >= 99;
}

static void mark_screen_off(int64_t now)
{
    bsp_display_backlight(0);
    if (s_screen_on) s_screen_off_us = now;
    s_screen_on = false;
}

// ---- doze 进入/退出 ----
// enter 由 power_task(10s 节拍)调用;exit 由 badge_power_activity(按键)调用。
// 两侧都是任务上下文,可以承受 LCD SLPOUT 的 120ms 等待与锁竞争。

static void doze_enter(void)
{
    s_doze = true;
    ESP_LOGI(TAG, "进入 doze:WiFi/BLE 广播/面板休眠,CPU 降到 40MHz(任意键唤醒)");
    badge_ui_pause();          // 停 1s 时钟定时器,LVGL 彻底静止
    bsp_display_sleep(true);   // 面板 Sleep In,自刷新停止
    badge_net_pause();         // esp_wifi_stop(未启动时为空操作)
    badge_ble_pause();         // 停广播(host 保留,重连配置不受影响)
#if CONFIG_PM_ENABLE
    esp_pm_config_t pm = {
        .max_freq_mhz = 160,
        .min_freq_mhz = 40,
        .light_sleep_enable = false,
    };
    (void)esp_pm_configure(&pm);
#endif
}

static void doze_exit(void)
{
    s_doze = false;
#if CONFIG_PM_ENABLE
    esp_pm_config_t pm = {
        .max_freq_mhz = 160,
        .min_freq_mhz = 80,
        .light_sleep_enable = false,
    };
    (void)esp_pm_configure(&pm);
#endif
    bsp_display_sleep(false);  // SLPOUT + 120ms + DISPON
    badge_net_resume();        // 重连 STA + 请求天气/时间同步
    badge_ble_resume();
    badge_ui_resume();
    ESP_LOGI(TAG, "doze 唤醒:屏幕恢复,WiFi 重连中");
}

static void power_task(void *arg)
{
    (void)arg;
    for (;;) {
        poll_once();

        int64_t now = esp_timer_get_time();
        if (s_doze) {
            // doze 中掉到严重低电:放弃省电状态亮屏明示(用户必须看到),随后走常规节奏。
            if (s_state.critical && !s_state.charging) {
                doze_exit();
                bsp_display_backlight(bl_on_level());
                s_screen_on = true;
                s_screen_off_us = 0;
            }
            vTaskDelay(pdMS_TO_TICKS(POLL_PERIOD_MS));
            continue;
        }
        if (!s_screen_on && !s_hold_awake && !s_state.charging &&
            !g_badge_net.ap_active && s_screen_off_us &&
            now - s_screen_off_us >= DOZE_AFTER_OFF_US) {
            doze_enter();
        }
        vTaskDelay(pdMS_TO_TICKS(POLL_PERIOD_MS));
    }
}

esp_err_t badge_power_start(void)
{
    if (s_started) return ESP_OK;
    if (bsp_battery_init() != ESP_OK) {
        ESP_LOGW(TAG, "CW2017 不可用,电量显示将降级为 --");
        s_state.soc = -1;
        s_state.mv = -1;
    } else {
        poll_once();
    }
    s_last_activity_us = esp_timer_get_time();
    if (xTaskCreate(power_task, "badge_pwr", 4096, NULL, 4, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    s_started = true;
    return ESP_OK;
}

const badge_power_state_t *badge_power_state(void)
{
    return &s_state;
}

bool badge_power_screen_on(void)
{
    return s_screen_on;
}

bool badge_power_doze(void)
{
    return s_doze;
}

void badge_power_hold_awake(bool hold)
{
    s_hold_awake = hold;
    if (hold) {
        s_last_activity_us = esp_timer_get_time();
    }
}

void badge_power_activity(void)
{
    s_last_activity_us = esp_timer_get_time();
    s_flash_off_us = 0;  // 用户操作取消低电提醒的自动熄灭
    if (s_doze) doze_exit();
    if (!s_screen_on) {
        bsp_display_backlight(bl_on_level());
        s_screen_on = true;
        s_screen_off_us = 0;
    }
}

void badge_power_kick_display(void)
{
    badge_power_activity();
}

// 由 UI 1s 定时器调用(LVGL 上下文);只操作背光 PWM,不触碰 LVGL 对象。
void badge_power_tick(void)
{
    int64_t now = esp_timer_get_time();

    // 低电(≤10%)周期提醒:每 60s 点亮 2s,非充电且当前熄屏时执行。
    if (s_state.critical && !s_state.charging && !s_screen_on &&
        now >= s_next_critical_flash_us) {
        bsp_display_backlight(bl_on_level());
        s_screen_on = true;
        s_flash_off_us = now + (int64_t)CRITICAL_FLASH_MS * 1000;
        s_next_critical_flash_us = now + (int64_t)CRITICAL_EVERY_MS * 1000;
    }

    if (!s_screen_on) return;

    // 低电提醒点亮到期(且用户未操作)→ 熄屏。
    if (s_flash_off_us && now >= s_flash_off_us) {
        mark_screen_off(now);
        s_flash_off_us = 0;
        return;
    }

    // 常规无操作熄屏,时长由配置决定;screen_off_s == 0 表示常亮。
    // 充电中不再强制常亮(按正常节奏熄屏,doze 仍被充电条件挡住)。
    const uint16_t off_s = g_badge_cfg.screen_off_s;
    if (off_s == 0 || s_hold_awake) return;   // 常亮档位 / 功能页保持
    if (now - s_last_activity_us >= (int64_t)off_s * 1000000 && !s_flash_off_us) {
        mark_screen_off(now);
    }
}

void badge_power_set_brightness(uint8_t percent)
{
    if (percent < BADGE_BRIGHTNESS_MIN) percent = BADGE_BRIGHTNESS_MIN;
    if (percent > 100) percent = 100;
    g_badge_cfg.brightness = percent;
    // 只在屏亮时改 PWM:熄屏状态下改脉宽会让屏幕"自己亮起来",与熄屏语义冲突。
    if (s_screen_on) bsp_display_backlight(percent);
    ESP_LOGI(TAG, "背光亮度设为 %u%%", (unsigned)percent);
}
