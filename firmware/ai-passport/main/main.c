// main/main.c —— 「祥鹏航空 × 登机牌」工牌应用入口。
//
// 按键语义(specs/badge-ui):
//   UP/DOWN 短按   切换形象:卡通静态 → 自定义上传 → 狗狗 9 表情(循环)
//   OK    短按     唤醒屏幕
//   OK    长按     进入「政治学习卡片」模块(见 badge_cards.c)
//   UP    长按     循环切换功能页:会议勿扰屏 → 番茄钟 → 倒数日 → 主页
//                  (勿扰屏/番茄钟/倒数日页内 OK 长按回主页)
//   UP+DOWN 长按   清除 WiFi 凭据并重启进入配网
//
// 初始化顺序:配置 → 上传图校验 → 显示/LVGL → 电量/背光 → 按键 → 页面 → BLE 广播 → 网络/面板。
#include "badge_avatar.h"
#include "badge_ble.h"
#include "badge_cards.h"
#include "badge_config.h"
#include "badge_net.h"
#include "badge_pages.h"
#include "badge_power.h"
#include "badge_theme.h"
#include "badge_ui.h"
#include "badge_web.h"

#include "bsp_battery.h"
#include "bsp_button.h"
#include "bsp_display.h"
#include "bsp_i2c.h"
#include "bsp_pins.h"

#include "esp_heap_caps.h"
#include "esp_pm.h"
#include "esp_pm.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "nvs.h"
#include <stdint.h>

static const char *TAG = "badge";

#define INPUT_QUEUE_DEPTH 8
#define COMBO_WINDOW_MS   2000

typedef struct {
    bsp_btn_t btn;
    bsp_btn_ev_t event;
} input_event_t;

static QueueHandle_t s_input_queue;
static volatile bool s_input_ready;
// 安全模式(连续异常重启后置位,见 boot_guard):跳过 WiFi/面板。
static bool s_safe_mode;

// ---- 输入处理(工作任务;慢操作在此,按键回调只入队) ----

static void process_input(const input_event_t *input)
{
    badge_power_activity();

    // 学习卡片模块优先吃按键;未消费的(如熄屏后短按唤醒)继续走默认逻辑。
    // ⚠ 必须在最前面:否则 UP/DOWN 会被下面的形象切换逻辑先吃掉。
    if (badge_cards_active() && badge_cards_key(input->btn, input->event)) return;

    // 功能页(勿扰屏/番茄钟/倒数日):页内按键分发(含 OK 长按退出)。
    if (badge_pages_key(input->btn, input->event)) return;

    static int64_t up_long_us = INT64_MIN;
    static int64_t down_long_us = INT64_MIN;

    if (input->event == BSP_BTN_LONG && input->btn == BSP_BTN_UP) {
        up_long_us = esp_timer_get_time();
    }
    if (input->event == BSP_BTN_LONG && input->btn == BSP_BTN_DOWN) {
        down_long_us = esp_timer_get_time();
    }

    // 双击:UP=切换主题,DOWN=重开配网热点(espressif/button 组件中 SINGLE 与
    // DOUBLE 事件源头上互斥——单击仅在双击窗口过期后触发,无需延迟确认)。
    if (input->event == BSP_BTN_DOUBLE) {
        if (input->btn == BSP_BTN_UP) {
            badge_theme_next();
        } else if (input->btn == BSP_BTN_DOWN) {
            // DOWN 双击 = 重开配网热点(不清凭据)。
            // 与「UP+DOWN 双长按」严格区分:后者会清掉 WiFi 凭据并重启。
            // 因为 DOWN 的长按时间戳仍会被下面的组合键逻辑记录,这里不会干扰它。
            esp_err_t e = badge_net_open_provisioning_ap();
            ESP_LOGI(TAG, "DOWN 双击 -> 重开配网热点: %s", esp_err_to_name(e));
            char cap[64];
            if (g_badge_net.ap_active) {
                snprintf(cap, sizeof(cap), "热点 %s / 密码 12345678", g_badge_net.ap_ssid);
            } else {
                snprintf(cap, sizeof(cap), "热点开启失败(堆不足),稍后再试");
            }
            badge_ui_show_caption(cap);
        }
        return;
    }

    // 工牌模式:UP+DOWN 双长按重置配网(组合窗口内)。
    if (up_long_us > 0 && down_long_us > 0 &&
        (up_long_us - down_long_us) < (int64_t)COMBO_WINDOW_MS * 1000 &&
        (down_long_us - up_long_us) < (int64_t)COMBO_WINDOW_MS * 1000) {
        ESP_LOGW(TAG, "组合键触发:清除 WiFi 凭据并重启");
        badge_net_reset_provisioning();
        return;
    }

    switch (input->btn) {
    case BSP_BTN_UP:
        if (input->event == BSP_BTN_CLICK) badge_ui_avatar_step(+1);
        else if (input->event == BSP_BTN_LONG && !badge_cards_active()) {
            badge_pages_cycle();   // 功能页循环:勿扰屏 → 番茄钟 → 倒数日 → 主页
        }
        break;
    case BSP_BTN_DOWN:
        if (input->event == BSP_BTN_CLICK) badge_ui_avatar_step(-1);
        break;
    case BSP_BTN_OK:
        // 长按 OK = 进入/退出学习卡片模块。
        if (input->event == BSP_BTN_LONG) badge_cards_toggle();
        break;
    default:
        break;
    }
}

static void input_task(void *arg)
{
    (void)arg;
    input_event_t input;
    for (;;) {
        if (xQueueReceive(s_input_queue, &input, portMAX_DELAY) == pdTRUE) {
            process_input(&input);
        }
    }
}

// 按键回调运行于共享 esp_timer 任务:只入队,立即返回。
static void on_key(bsp_btn_t btn, bsp_btn_ev_t ev, void *user)
{
    (void)user;
    if (!s_input_ready || !s_input_queue) return;
    const input_event_t input = { .btn = btn, .event = ev };
    (void)xQueueSend(s_input_queue, &input, 0);
}

static esp_err_t input_dispatch_init(void)
{
    s_input_queue = xQueueCreate(INPUT_QUEUE_DEPTH, sizeof(input_event_t));
    if (!s_input_queue) return ESP_ERR_NO_MEM;
    if (xTaskCreate(input_task, "badge_input", 4096, NULL, 5, NULL) != pdPASS) {
        vQueueDelete(s_input_queue);
        s_input_queue = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

// ---- 内存水位探针 ----
// 用于验证 OOM 修复效果并防止「贴线」复发。开销极小,保留为常规诊断日志。
static void log_heap(const char *stage)
{
    ESP_LOGI(TAG, "[HEAP] %-16s free=%u largest=%u min=%u", stage,
             (unsigned)esp_get_free_heap_size(),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)esp_get_minimum_free_heap_size());
}

// ---- 启动循环保护 ----
// 若故障是确定性的(例如 softAP 内存不足),panic → 重启 → 再 panic 会形成无
// 法自救的无限循环(历史事故:1.9s 一轮,7 次启动 0 次成功)。此处用 NVS 计数
// 在连续异常重启后进入安全模式:保留 BLE 广播与屏幕,跳过两个重负载子系统,
// 使用户仍能通过 UP+DOWN 组合键重置配网、或直接重刷固件。
//
// 判定依据:esp_reset_reason()。panic handler 会把提示写入 RTC_CNTL_STORE6_REG
// (见 esp_system/port/soc/esp32c3/reset_reason.c),该寄存器不受
// CONFIG_BOOTLOADER_RESERVE_RTC_SIZE=0 影响,故 rst:0xc 之后能正确识别为
// ESP_RST_PANIC。计数本身存 NVS(无 RTC 保留区可用)。
// 计数用独立命名空间 "sys",与 badge_config 的 "badge"(用户配置)解耦:
// 即便日后清空用户配置,启动异常计数也不受影响。s_safe_mode 已在文件上方声明。
#define BOOTFAIL_NS        "sys"
#define BOOTFAIL_KEY       "bootfail"
#define BOOTFAIL_LIMIT     3     // 累计 3 次异常重启即进入安全模式
#define BOOTFAIL_STABLE_S  60    // 稳定运行 60s 后清零计数

static esp_timer_handle_t s_bootfail_timer;   // 供回调自删(句柄 create 后才有)

// 稳定运行足够久即确认本次启动正常,清零计数(覆盖非 panic 型重启循环,如欠压)。
static void bootfail_clear_cb(void *arg)
{
    (void)arg;
    nvs_handle_t h;
    if (nvs_open(BOOTFAIL_NS, NVS_READWRITE, &h) == ESP_OK) {
        uint32_t n = 0;
        (void)nvs_get_u32(h, BOOTFAIL_KEY, &n);
        if (n != 0) {
            (void)nvs_set_u32(h, BOOTFAIL_KEY, 0);
            (void)nvs_commit(h);
            ESP_LOGI(TAG, "已稳定运行 %ds,异常重启计数清零", BOOTFAIL_STABLE_S);
        }
        nvs_close(h);
    }
    // 单次定时器已到期,无需先 stop 即可删除(见 esp_timer.h:209)。
    esp_timer_handle_t th = s_bootfail_timer;
    s_bootfail_timer = NULL;
    if (th) (void)esp_timer_delete(th);
}

static void boot_guard(void)
{
    const esp_reset_reason_t why = esp_reset_reason();
    const bool abnormal = (why == ESP_RST_PANIC || why == ESP_RST_TASK_WDT ||
                           why == ESP_RST_INT_WDT || why == ESP_RST_WDT ||
                           why == ESP_RST_BROWNOUT);

    uint32_t n = 0;
    nvs_handle_t h;
    if (nvs_open(BOOTFAIL_NS, NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGW(TAG, "启动保护:NVS 不可用,跳过计数");
        return;
    }
    (void)nvs_get_u32(h, BOOTFAIL_KEY, &n);
    n = abnormal ? n + 1 : 0;   // 正常上电/软件复位立即清零,避免长期误判
    (void)nvs_set_u32(h, BOOTFAIL_KEY, n);
    (void)nvs_commit(h);
    nvs_close(h);

    if (n >= BOOTFAIL_LIMIT) {
        s_safe_mode = true;
        ESP_LOGE(TAG, "累计 %u 次异常重启(复位原因=%d) → 进入安全模式:"
                      "仅 BLE 广播+屏幕,跳过 WiFi/面板。"
                      "修好后正常上电一次即可恢复", (unsigned)n, (int)why);
    } else if (n > 0) {
        ESP_LOGW(TAG, "上次为异常重启(复位原因=%d),累计 %u/%d",
                 (int)why, (unsigned)n, BOOTFAIL_LIMIT);
    }

    // 安全模式下不启动清零定时器:让计数保持 ≥ 上限,安全模式才不会
    // 被自身的「稳定运行」判据撤销。要退出安全模式请正常上电一次
    // (复位原因非异常即清零),这也符合「安全模式挡的是自动重启循环,
    // 不是人为断电」的语义。
    if (s_safe_mode) return;

    const esp_timer_create_args_t targs = {
        .callback = bootfail_clear_cb,
        .name = "bootfail_clr",
    };
    if (esp_timer_create(&targs, &s_bootfail_timer) == ESP_OK) {
        (void)esp_timer_start_once(s_bootfail_timer,
                                   (uint64_t)BOOTFAIL_STABLE_S * 1000000ULL);
    } else {
        s_bootfail_timer = NULL;
    }
}

// ---- 启动 ----

void app_main(void)
{
    ESP_LOGI(TAG, "祥鹏工牌启动");
#if CONFIG_PM_ENABLE
    // DFS:空闲降到 80MHz,有活时升到 160MHz;不开 light sleep(显示走 SPI,
    // 休眠唤醒路径收益/风险不划算)。LCD PCLK 已降到 40MHz,屏幕时序不受调频影响。
    {
        esp_pm_config_t pm = {
            .max_freq_mhz = 160,
            .min_freq_mhz = 80,
            .light_sleep_enable = false,
        };
        ESP_LOGI(TAG, "DFS: %s", esp_err_to_name(esp_pm_configure(&pm)));
    }
#endif

    log_heap("app_main 入口");

    ESP_ERROR_CHECK(badge_config_load());
    // NVS 已就绪,此处做启动循环保护判定(必须在任何子系统启动之前)。
    boot_guard();

    // 上传图位槽校验(storage 分区,决定形象循环是否有"自定义"档与品牌 LOGO)。
    // 失败仅降级为内置形象,不阻断启动。
    if (badge_avatar_init() != ESP_OK) {
        ESP_LOGW(TAG, "storage 分区不可用,自定义头像/LOGO 不可用");
    }

    // 显示是 UI 载体:失败则无法继续,打日志后退出(与基线一致)。
    badge_theme_init(g_badge_cfg.theme);  // 先定调色板,UI 构建即用正确配色
    if (bsp_i2c_init() != ESP_OK || bsp_display_init() != ESP_OK || !bsp_lvgl_init()) {
        ESP_LOGE(TAG, "显示/LVGL 初始化失败。"
                      "检查 SPI 接线(MOSI=%d SCLK=%d CS=%d DC=%d BL=%d)",
                 BSP_LCD_MOSI, BSP_LCD_SCLK, BSP_LCD_CS, BSP_LCD_DC, BSP_LCD_BL);
        return;
    }
    bsp_display_backlight(g_badge_cfg.brightness);   // 按 NVS 里配置的亮度点亮
    log_heap("显示/LVGL 后");

    if (badge_power_start() != ESP_OK) {
        ESP_LOGW(TAG, "电量/背光服务启动失败,电量显示降级");
    }

    if (input_dispatch_init() != ESP_OK || bsp_button_init(on_key, NULL) != ESP_OK) {
        ESP_LOGE(TAG, "按键初始化失败,仅展示功能可用");
    } else {
        s_input_ready = true;
    }

    // badge_ui_start 内部按 NVS 配置恢复形象位置;页面构建须持 LVGL 锁。
    if (bsp_lvgl_lock(1000)) {
        badge_ui_start();
        badge_cards_start();
        badge_pages_init();
        bsp_lvgl_unlock();
    }

    // BLE 先启动:NimBLE 主机需要较大的连续内存块,在堆最干净时分配;
    // 随后 WiFi APSTA(其内存需求更碎片化友好),最后配置面板。
    if (badge_ble_start() != ESP_OK) {
        ESP_LOGW(TAG, "BLE 启动失败,配网发现不可用");
    }
    log_heap("BLE 后");

    if (!s_safe_mode) {
        // 关键门限:此处的堆水位决定 softAP 能否安全启动(见 badge_net.c 的护栏)。
        log_heap("WiFi 启动前");
        if (badge_net_start() != ESP_OK) {
            ESP_LOGW(TAG, "网络启动失败,时间/天气不可用");
        }
        log_heap("WiFi 后");
        badge_web_start();
    } else {
        ESP_LOGW(TAG, "安全模式:跳过 WiFi/配置面板(BLE 广播与屏幕保持可用,"
                      "长按 UP+DOWN 可重置配网)");
    }

    log_heap("工牌就绪");
    ESP_LOGI(TAG, "工牌就绪");

#ifdef BADGE_BOOTFAIL_SELFTEST
    // 启动循环保护自测:默认关闭,仅由 main/CMakeLists.txt 的
    // BADGE_BOOTFAIL_SELFTEST=ON 打开。主动 panic 以验证 boot_guard 能否在
    // 连续异常重启后进入安全模式(见 _verify_boot_guard.py)。
    // 安全模式下不再 panic —— 这正是「安全模式成功跳出循环」的验收点。
    if (!s_safe_mode) {
        ESP_LOGE(TAG, "SELFTEST: 主动 panic 以验证启动循环保护");
        esp_system_abort("bootfail selftest");
    }
    ESP_LOGI(TAG, "SELFTEST: 已进入安全模式,循环已跳出");
#endif
}
