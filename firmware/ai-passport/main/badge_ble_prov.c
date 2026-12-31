// main/badge_ble_prov.c —— BLE 配网实现(最小 GATT,见头文件说明)。
//
// 协议(UTF-8 文本,一行一条命令;通知通道回状态)—— 覆盖面板全部配置能力:
//   WiFi 配网
//     S:<ssid>      设置 WiFi SSID   (<= 32 字节)
//     P:<password>  设置 WiFi 密码   (<= 64 字节,可为空=开放网络)
//     C             提交并连接 WiFi
//   名片/界面配置(写入内存,待 V 提交)
//     N:<姓名>      姓名
//     D:<部门>      部门(第一行)
//     E:<中心>      中心(第二行)
//     Q:<内容>      二维码内容(URL 或 MECARD/vCard 文本)
//     G:<城市>      天气城市名
//     T:<纬度>,<经度>  天气坐标(直接给数值,优先于城市)
//     O:<秒>        屏幕熄屏档位,0=常亮
//     H:<0-3>       配色主题(立即应用)
//     A             重开配网热点(不清凭据,5 分钟保护期)
//     K             回读配置摘要   L 回读二维码内容(闭环验证用)
//     V             保存全部配置并让屏幕立即刷新
//     ?             查询状态(ST:idle|connecting|connected:<ip>)
//   设备 -> 手机 (TX 特征通知)
//     OK:ssid|pass|applied|name|dept|center|qr|city|coord|
//        screenoff|theme|config   /   ERR:*   /   ST:*
//
// 说明:BLE 链路本身未加密(未启用 SMP 配对)。可连接广播常开 —— 这样配网与
// 配置(改姓名等)随时可用,不依赖热点/面板是否可达;代价是近距离内可被他人写入。
#include "badge_ble_prov.h"

#include "badge_config.h"
#include "badge_net.h"
#include "badge_power.h"
#include "badge_theme.h"
#include "badge_ui.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_gatt.h"
#include "host/ble_hs.h"
#include "host/ble_uuid.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include <stdlib.h>
#include <string.h>

static const char *TAG = "badge_ble_prov";

#define PROV_APPLY_TASK_STACK 4096

// 沿用 Nordic UART Service 的 UUID 约定:通用 BLE 调试工具与 Web Bluetooth 都好对接。
static const ble_uuid128_t s_svc_uuid =
    BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
                     0x93, 0xf3, 0xa3, 0xb5, 0x01, 0x00, 0x40, 0x6e);
static const ble_uuid128_t s_rx_uuid =
    BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
                     0x93, 0xf3, 0xa3, 0xb5, 0x02, 0x00, 0x40, 0x6e);
static const ble_uuid128_t s_tx_uuid =
    BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
                     0x93, 0xf3, 0xa3, 0xb5, 0x03, 0x00, 0x40, 0x6e);

static uint16_t s_tx_val_handle;
static uint16_t s_conn_handle = BLE_HS_CONN_HANDLE_NONE;

// 收到的待提交凭据。长度上限与 badge_config.h 的字段保持一致。
static char s_ssid[BADGE_CFG_SSID_MAX];
static char s_pass[BADGE_CFG_PASS_MAX];
static bool s_has_ssid;
static bool s_has_pass;

static void notify_status(const char *msg)
{
    if (s_conn_handle == BLE_HS_CONN_HANDLE_NONE || s_tx_val_handle == 0) return;
    struct os_mbuf *om = ble_hs_mbuf_from_flat(msg, strlen(msg));
    if (!om) return;
    (void)ble_gatts_notify_custom(s_conn_handle, s_tx_val_handle, om);
    ESP_LOGI(TAG, "通知: %s", msg);
}

// 在独立任务里提交,避免在 NimBLE host 任务栈上做 NVS 写入与 esp_wifi 调用。
static void apply_task(void *arg)
{
    (void)arg;
    esp_err_t err = badge_net_apply_wifi(s_ssid, s_pass);
    ESP_LOGI(TAG, "BLE 配网提交: ssid=\"%s\" -> %s", s_ssid, esp_err_to_name(err));
    notify_status(err == ESP_OK ? "OK:applied" : "ERR:apply");
    vTaskDelete(NULL);
}

static void report_status(void)
{
    char buf[48];
    if (g_badge_net.sta_has_ip) {
        snprintf(buf, sizeof(buf), "ST:connected:%s", g_badge_net.ip_str);
    } else {
        snprintf(buf, sizeof(buf), "ST:%s", g_badge_cfg.wifi_ssid[0] ? "connecting" : "idle");
    }
    notify_status(buf);
}

static int gatt_access(uint16_t conn_handle, uint16_t attr_handle,
                       struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)attr_handle; (void)arg;
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;

    // 静态缓冲:最长命令是二维码内容(256B)+前缀。放 NimBLE host 栈上会挤爆 4KB 栈。
    // GATT 写入由 host 任务串行处理,无并发问题。
    static uint8_t raw[512];
    uint16_t len = 0;
    int rc = ble_hs_mbuf_to_flat(ctxt->om, raw, sizeof(raw) - 1, &len);
    if (rc != 0) return BLE_ATT_ERR_UNLIKELY;
    raw[len] = '\0';
    const char *cmd = (const char *)raw;   // 以 NUL 结尾,便于当字符串用

    if (cmd[0] == 'S' && cmd[1] == ':') {
        strlcpy(s_ssid, cmd + 2, sizeof(s_ssid));
        s_has_ssid = s_ssid[0] != '\0';
        ESP_LOGI(TAG, "收到 SSID: \"%s\"", s_ssid);
        notify_status(s_has_ssid ? "OK:ssid" : "ERR:ssid");
    } else if (cmd[0] == 'P' && cmd[1] == ':') {
        strlcpy(s_pass, cmd + 2, sizeof(s_pass));
        s_has_pass = true;
        ESP_LOGI(TAG, "收到密码: 长度 %u", (unsigned)strlen(s_pass));
        notify_status("OK:pass");
    } else if (cmd[0] == 'N' && cmd[1] == ':') {
        strlcpy(g_badge_cfg.name, cmd + 2, sizeof(g_badge_cfg.name));
        ESP_LOGI(TAG, "收到姓名: \"%s\"", g_badge_cfg.name);
        notify_status("OK:name");
    } else if (cmd[0] == 'D' && cmd[1] == ':') {
        strlcpy(g_badge_cfg.dept, cmd + 2, sizeof(g_badge_cfg.dept));
        ESP_LOGI(TAG, "收到部门: \"%s\"", g_badge_cfg.dept);
        notify_status("OK:dept");
    } else if (cmd[0] == 'E' && cmd[1] == ':') {
        strlcpy(g_badge_cfg.center, cmd + 2, sizeof(g_badge_cfg.center));
        ESP_LOGI(TAG, "收到中心: \"%s\"", g_badge_cfg.center);
        notify_status("OK:center");
    } else if (cmd[0] == 'V') {
        // 保存全部配置并让屏幕立即刷新 —— 与配置面板「保存」完全同路径。
        esp_err_t e = badge_config_save();
        badge_ui_notify_config_changed();
        ESP_LOGI(TAG, "BLE 提交配置: %s", esp_err_to_name(e));
        notify_status(e == ESP_OK ? "OK:config" : "ERR:config");
    } else if (cmd[0] == 'Q' && cmd[1] == ':') {
        strlcpy(g_badge_cfg.qr, cmd + 2, sizeof(g_badge_cfg.qr));
        ESP_LOGI(TAG, "收到二维码内容: %u 字节", (unsigned)strlen(g_badge_cfg.qr));
        notify_status("OK:qr");
    } else if (cmd[0] == 'G' && cmd[1] == ':') {
        strlcpy(g_badge_cfg.city, cmd + 2, sizeof(g_badge_cfg.city));
        ESP_LOGI(TAG, "收到天气城市: \"%s\"", g_badge_cfg.city);
        notify_status("OK:city");
    } else if (cmd[0] == 'T' && cmd[1] == ':') {
        // T:<lat>,<lon> —— 直接给坐标(面板的城市下拉会换算,这里直填)
        char *comma = strchr(cmd + 2, ',');
        if (comma) {
            *comma = '\0';
            g_badge_cfg.lat = atof(cmd + 2);
            g_badge_cfg.lon = atof(comma + 1);
            ESP_LOGI(TAG, "收到坐标: %.4f,%.4f", g_badge_cfg.lat, g_badge_cfg.lon);
            notify_status("OK:coord");
        } else {
            notify_status("ERR:coord");
        }
    } else if (cmd[0] == 'O') {
        // O:<秒> —— 屏幕熄屏档位,0=常亮
        int sec = atoi(cmd + (cmd[1] == ':' ? 2 : 1));
        if (sec < 0 || sec > 3600) {
            notify_status("ERR:screenoff");
        } else {
            g_badge_cfg.screen_off_s = (uint16_t)sec;
            ESP_LOGI(TAG, "收到熄屏档位: %u 秒", (unsigned)sec);
            notify_status("OK:screenoff");
        }
    } else if (cmd[0] == 'H') {
        // H:<0-3> —— 配色主题(实时应用并持久化)
        int th = atoi(cmd + (cmd[1] == ':' ? 2 : 1));
        if (th < 0 || th > 3) {
            notify_status("ERR:theme");
        } else {
            badge_theme_set((uint8_t)th);   // 持久化 + 实时重着色
            notify_status("OK:theme");
        }
    } else if (cmd[0] == 'B') {
        // B:<0-100> —— 背光亮度(与面板同一实现,立即生效并随 V 持久化)
        int pct = atoi(cmd + (cmd[1] == ':' ? 2 : 1));
        if (pct < BADGE_BRIGHTNESS_MIN || pct > 100) {
            notify_status("ERR:bright");
        } else {
            badge_power_set_brightness((uint8_t)pct);
            notify_status("OK:bright");
        }
    } else if (cmd[0] == 'K') {
        // K —— 回读当前配置摘要(用于闭环验证:写入 -> 保存 -> 回读比对)。
        // 不含二维码正文(它最长),二维码用 L 单独取。
        static char out[384];
        snprintf(out, sizeof(out),
                 "K:name=%s|dept=%s|center=%s|city=%s|lat=%.4f|lon=%.4f|"
                 "soff=%u|bright=%u|theme=%u|qr_len=%u",
                 g_badge_cfg.name, g_badge_cfg.dept, g_badge_cfg.center,
                 g_badge_cfg.city, g_badge_cfg.lat, g_badge_cfg.lon,
                 (unsigned)g_badge_cfg.screen_off_s, (unsigned)g_badge_cfg.brightness,
                 (unsigned)g_badge_cfg.theme,
                 (unsigned)strlen(g_badge_cfg.qr));
        notify_status(out);
    } else if (cmd[0] == 'L') {
        // L —— 回读二维码内容(可能较长,单包通知)
        static char out[288];
        snprintf(out, sizeof(out), "L:%s", g_badge_cfg.qr);
        notify_status(out);
    } else if (cmd[0] == 'A') {
        // A —— 重开配网热点(不清凭据)。主机侧/手机可远程开启,
        // 便于用户连入 http://192.168.4.1/ 使用配置面板。
        esp_err_t e = badge_net_open_provisioning_ap();
        notify_status(e == ESP_OK ? "OK:apon" : "ERR:apon");
    } else if (cmd[0] == 'C') {
        // C —— 提交并连接 WiFi(协议文档里的入口,此前误写成重复的 'V' 分支,
        // 导致 C 落入"未知指令"、BLE 配网的 WiFi 步骤实际从未生效)。
        if (!s_has_ssid) {
            ESP_LOGW(TAG, "未收到 SSID,拒绝提交");
            notify_status("ERR:ssid");
        } else if (xTaskCreate(apply_task, "bleprov_apply",
                               PROV_APPLY_TASK_STACK, NULL, 5, NULL) != pdPASS) {
            ESP_LOGE(TAG, "提交任务创建失败");
            notify_status("ERR:task");
        }
    } else if (cmd[0] == '?') {
        report_status();
    } else {
        ESP_LOGW(TAG, "未知指令: %c", cmd[0] ? cmd[0] : '?');
        notify_status("ERR:cmd");
    }
    (void)conn_handle;
    return 0;
}

static const struct ble_gatt_svc_def s_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_svc_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]){
            {
                // 手机写入 SSID / 密码 / 提交 / 查询
                .uuid = &s_rx_uuid.u,
                .access_cb = gatt_access,
                .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
            },
            {
                // 设备回状态
                .uuid = &s_tx_uuid.u,
                .access_cb = gatt_access,
                .flags = BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &s_tx_val_handle,
            },
            { 0 },
        },
    },
    { 0 },
};

esp_err_t badge_ble_prov_init(void)
{
    ble_svc_gap_init();
    ble_svc_gatt_init();
    int rc = ble_gatts_count_cfg(s_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gatts_count_cfg 失败: 0x%02x", rc);
        return ESP_FAIL;
    }
    rc = ble_gatts_add_svcs(s_svcs);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gatts_add_svcs 失败: 0x%02x", rc);
        return ESP_FAIL;
    }
    (void)ble_svc_gap_device_name_set(BADGE_BLE_PROV_NAME);
    ESP_LOGI(TAG, "BLE 配网服务已注册(可连接模式仅在未配网时开放)");
    return ESP_OK;
}

bool badge_ble_prov_connectable(void)
{
    // 常开:配网与配置(改姓名等)不依赖热点/面板是否可达。
    return true;
}

void badge_ble_prov_on_connect(uint16_t conn_handle)
{
    s_conn_handle = conn_handle;
    ESP_LOGI(TAG, "中心设备已连接(配网会话开始)");
}

void badge_ble_prov_on_disconnect(void)
{
    s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
    ESP_LOGI(TAG, "中心设备已断开");
}
