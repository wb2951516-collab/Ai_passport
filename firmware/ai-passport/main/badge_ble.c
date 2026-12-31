// main/badge_ble.c —— NimBLE 广播基座 + 配网发现。
//
// 广播策略:未配网 → 可连接广播(开放 GATT 配网);已配网 → 非连接广播。
//   ⚠ 连接态下(CONFIG_BT_NIMBLE_MAX_CONNECTIONS=1)不能开可连接广播,
//     协议栈直接回 0x06(BLE_HS_EBUSY),因此连接期间一律用非连接广播。
#include "badge_ble.h"

#include "badge_ble_prov.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_gap.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include <string.h>

static const char *TAG = "badge_ble";

#define DEVICE_NAME        BADGE_BLE_PROV_NAME
// 常态广播间隔。功耗取舍:500ms 时射频占空比约 0.6%,2s 降到约 0.15%;
// 配网发现仍足够快(手机扫描一次就能看到),换来约 1-2mA 的常态节省。
#define IDLE_INTERVAL_MS   2000

typedef struct {
    volatile bool host_up;
    volatile bool connected;   // 有中心设备连着(此时开不了可连接广播)
    uint8_t addr_type;
} ble_state_t;

static ble_state_t s_ble;
static bool s_started;
static bool s_adv_paused;   // doze 期间停广播;恢复前不因事件重启广播

static int gap_event(struct ble_gap_event *event, void *arg);

// 广播负载:flags(3) + 完整设备名(2+12) = 17B,远低于 31B 上限。
static int build_fields(void)
{
    struct ble_hs_adv_fields fields = { 0 };
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.name = (const uint8_t *)DEVICE_NAME;
    fields.name_len = strlen(DEVICE_NAME);
    fields.name_is_complete = 1;
    return ble_gap_adv_set_fields(&fields);
}

static int start_adv(uint16_t itvl_ms)
{
    struct ble_gap_adv_params params = { 0 };
    params.itvl_min = itvl_ms * 1000 / 625;   // 单位 0.625ms
    params.itvl_max = itvl_ms * 1000 / 625;
    params.conn_mode = (!s_ble.connected && badge_ble_prov_connectable())
                           ? BLE_GAP_CONN_MODE_UND : BLE_GAP_CONN_MODE_NON;
    params.disc_mode = BLE_GAP_DISC_MODE_GEN;

    int rc = build_fields();
    if (rc != 0) return rc;
    rc = ble_gap_adv_start(s_ble.addr_type, NULL, BLE_HS_FOREVER, &params, gap_event, NULL);
    if (rc != 0 && rc != BLE_HS_EALREADY) {
        ESP_LOGE(TAG, "adv_start 失败: 0x%02x itvl=%ums conn=%d", rc, itvl_ms, params.conn_mode);
    }
    return rc;
}

static void restart_advertising(void)
{
    if (s_adv_paused) return;   // doze 期间:事件(断连/广播完成)不得唤醒射频
    ble_gap_adv_stop();
    start_adv(IDLE_INTERVAL_MS);
}

static int gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    if (event->type == BLE_GAP_EVENT_CONNECT) {
        if (event->connect.status == 0) {
            s_ble.connected = true;
            badge_ble_prov_on_connect(event->connect.conn_handle);
        } else {
            restart_advertising();   // 连接失败:广播已被撤销,恢复
        }
        return 0;
    }
    if (event->type == BLE_GAP_EVENT_DISCONNECT) {
        s_ble.connected = false;
        badge_ble_prov_on_disconnect();
        // ⚠ 可连接模式下建立连接不会有 ADV_COMPLETE 事件,断开后必须显式恢复广播。
        restart_advertising();
        return 0;
    }
    if (event->type == BLE_GAP_EVENT_ADV_COMPLETE) {
        restart_advertising();
        return 0;
    }
    return 0;
}

static void on_sync(void)
{
    int rc = ble_hs_util_ensure_addr(0);
    if (rc == 0) rc = ble_hs_id_infer_auto(0, &s_ble.addr_type);
    if (rc == 0) {
        restart_advertising();
        s_ble.host_up = true;
        ESP_LOGI(TAG, "BLE 广播就绪(%s)", DEVICE_NAME);
    } else {
        ESP_LOGE(TAG, "BLE 同步失败: 0x%02x", rc);
    }
}

static void on_reset(int reason)
{
    s_ble.host_up = false;
    ESP_LOGE(TAG, "NimBLE 复位: 0x%02x", reason);
}

static void host_task(void *arg)
{
    (void)arg;
    nimble_port_run();   // 返回即 host 停止
    nimble_port_freertos_deinit();
}

esp_err_t badge_ble_start(void)
{
    if (s_started) return ESP_OK;

    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init 失败: %s", esp_err_to_name(err));
        return err;
    }
    // 广播器 + 可连接配网服务。GATT 服务的注册也顺带提供 GAP 服务
    // (PERIPHERAL=y 后 ble_svc_gap 才被编译)。
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    esp_err_t perr = badge_ble_prov_init();
    if (perr != ESP_OK) {
        ESP_LOGE(TAG, "BLE 配网服务注册失败: %s(配网不可用,广播照常)",
                 esp_err_to_name(perr));
    }
    nimble_port_freertos_init(host_task);
    s_started = true;
    return ESP_OK;
}

bool badge_ble_ready(void)
{
    return s_started && s_ble.host_up;
}

bool badge_ble_linked(void)
{
    return s_ble.connected;
}

// doze 省电:停广播(host 与已建立的 GATT 连接保留,重连后配置照常用)。
// 只省广播占空比(约 2-3mA);NimBLE 整栈 deinit/re-init 的额外 ~0.3mA
// 不值得冒堆碎片与重复注册服务的风险,刻意不做。
void badge_ble_pause(void)
{
    if (!s_started) return;
    s_adv_paused = true;
    ble_gap_adv_stop();
}

void badge_ble_resume(void)
{
    if (!s_started) return;
    s_adv_paused = false;
    if (!s_ble.connected) restart_advertising();
}
