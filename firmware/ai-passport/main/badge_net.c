// main/badge_net.c —— WiFi 状态机、SNTP 时间、天气拉取(Open-Meteo/和风备选)。
// HTTP 配置面板在 badge_web.c。凭据只存 NVS,不入日志。
#include "badge_net.h"
#include "badge_config.h"

#include "badge_ui.h"
#include "badge_weather_map.h"

#include "cJSON.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "esp_system.h"
#include "esp_crt_bundle.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "lwip/netdb.h"
#include "lwip/inet.h"
#include "string.h"
#include "time.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include <stdlib.h>
#include <string.h>

static const char *TAG = "badge_net";

#define NET_TICK_SLICES_MS    10000    // 任务节拍:10s
#define WEATHER_PERIOD_SLICES 180      // 180 x 10s = 30 分钟
#define AP_CLOSE_SLICES       6        // IP 稳定 6 x 10s = 60 秒后关闭 AP
#define AP_KEEP_MS            300000   // 手动开 AP 后的保护期 5 分钟(期间不自动撤下)
#define IP_LOG_SLICES         30       // 每 30 x 10s = 5 分钟打印一次面板入口
#define NET_TASK_STACK        6144
#define HTTP_BUF_SIZE         1024

// softAP 启动的最小堆水位。低于此值绝不能进入 WIFI_MODE_APSTA:
// 闭源库 ieee80211_hostap_attach() 在 beacon element buffer 分配失败时不判空,
// 会解引用 NULL+0x2C 直接 panic(实测 MCAUSE 0x05 / MTVAL 0x2c)。
// 该路径无法用返回值捕获(esp_wifi_start() 甚至可能已返回 ESP_OK),因此只能靠
// 「不喂不够的内存」来防护。
//
// 阈值依据设备实测(见启动日志的 [HEAP] 表):WiFi 完整拉起(init+APSTA+AP)在
// free=108,664B 时消耗 49,124B;而「已 init 后单独重开 AP」的增量远小于此。
// 稳态(AP+STA+BLE+LVGL+面板全开)只剩 free≈35.2KB / largest≈26.6KB,
// 故把阈值定在 32KB/12KB —— 仍远高于真实需求(旧固件崩溃时不足 752B),
// 同时保证稳态下真的能重开 AP,不会因门槛过高把配网入口锁死。
#define WIFI_MIN_FREE_HEAP     (32 * 1024)
#define WIFI_MIN_LARGEST_BLOCK (12 * 1024)

#define BIT_GOT_IP   (1 << 0)
#define BIT_FAIL     (1 << 1)

badge_net_state_t g_badge_net;

static bool s_started;
static bool s_paused;          // doze 期间 WiFi 已 stop
static EventGroupHandle_t s_wifi_events;
static TaskHandle_t s_net_task;
static int s_retry_count;
// WiFi 重连退避:找不到热点时**指数拉长**重试间隔。
// ⚠ 功耗要点:每次 esp_wifi_connect() 都会做一次全信道主动扫描(约 1 秒、射频满功率),
//   原来固定每 10s 重试一次 —— 热点不在时这就是持续十几毫安的隐性耗电,
//   比屏幕背光还高。退避到 5 分钟后摊薄到 0.5mA 量级。
static int s_fail_streak;      // 连续失败次数(连上即清零)
static int s_backoff_left;     // 还需跳过的 10s 节拍数
static volatile bool s_weather_request;
// 「策略上是否应开 AP」,与实际状态 g_badge_net.ap_active 区分开:
// 启动时若因堆不足被降级为 STA-only,net_task 会在此标志下周期性重试补开。
static bool s_ap_wanted;
// 堆不足告警去重:net_task 每 10s 重试一次补开 AP,避免同一条告警刷屏。
static bool s_ap_low_heap_warned;
// STA 掉线超过 3 次后置位,由 net_task 按 10s 节拍退避重连(不再放弃重连)。
static bool s_reconnect_pending;
// 手动开 AP 后的保护期截止时刻(esp_timer_get_time() 微秒);0=无保护。
static int64_t s_ap_keep_until_us;

// 确保 AP 的 DHCP 服务在运行(定义在文件后部;badge_net_resume 先用到)。
static void ensure_ap_dhcp(void);

// ---- softAP 安全护栏 ----
// 背景:esp_wifi_start() 在 softAP 的 beacon element buffer 分配失败后不做判空,
// 直接解引用 NULL+0x2C 触发 Load access fault。该崩溃位于预编译库
// libnet80211.a 的 ieee80211_hostap_attach(),无法修改、也无法用返回值捕获。
// 因此唯一可靠的防护是:进入该路径之前先确认堆足够。

// softAP 承载能力预检(beacon 需要一次性拿到足够大的连续块)。
static bool ap_capacity_ok(void)
{
    const uint32_t free_heap = esp_get_free_heap_size();
    const size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (free_heap >= WIFI_MIN_FREE_HEAP && largest >= WIFI_MIN_LARGEST_BLOCK) {
        s_ap_low_heap_warned = false;   // 内存恢复后允许再次告警
        return true;
    }
    if (!s_ap_low_heap_warned) {
        ESP_LOGW(TAG, "堆不足 free=%u largest=%u (需 >=%d/%d),暂不启用 softAP",
                 (unsigned)free_heap, (unsigned)largest,
                 WIFI_MIN_FREE_HEAP, WIFI_MIN_LARGEST_BLOCK);
        s_ap_low_heap_warned = true;
    }
    return false;
}

// 下发 AP 参数。纯驱动侧拷贝,开销极小,且与「是否启用 AP」解耦——
// 这样运行期任何时候切到 APSTA 都是安全的(不会出现 AP 无配置的中间态)。
static void apply_ap_config(void)
{
    uint8_t mac[6] = { 0 };
    esp_wifi_get_mac(WIFI_IF_STA, mac);
    snprintf(g_badge_net.ap_ssid, sizeof(g_badge_net.ap_ssid),
             "LuckyBadge-%02X%02X", mac[4], mac[5]);
    wifi_config_t ap = { 0 };
    strlcpy((char *)ap.ap.ssid, g_badge_net.ap_ssid, sizeof(ap.ap.ssid));
    ap.ap.ssid_len = strlen(g_badge_net.ap_ssid);
    strlcpy((char *)ap.ap.password, "12345678", sizeof(ap.ap.password));
    ap.ap.authmode = WIFI_AUTH_WPA_WPA2_PSK;
    ap.ap.max_connection = 2;
    esp_wifi_set_config(WIFI_IF_AP, &ap);
}

// 所有「开启 AP」的时机都必须走这里:堆不足则静默降级为 STA-only。
static esp_err_t set_mode_maybe_ap(bool want_ap)
{
    if (want_ap && !ap_capacity_ok()) {
        want_ap = false;
    }
    esp_err_t err = esp_wifi_set_mode(want_ap ? WIFI_MODE_APSTA : WIFI_MODE_STA);
    if (err == ESP_OK) {
        g_badge_net.ap_active = want_ap;
    }
    return err;
}

// ---- HTTP JSON 拉取(一次连接,小响应体) ----

static bool http_get_json(const char *url, char *buf, size_t cap)
{
    esp_http_client_config_t cfg = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 10000,
        .buffer_size = 2048,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) {
        ESP_LOGE(TAG, "HTTP init 失败");
        return false;
    }
    // 诊断:HTTPS 失败必须给出确切原因。TLS 握手与普通 TCP 完全不同——
    // mbedTLS 按 MBEDTLS_SSL_IN_CONTENT_LEN(16KB)+OUT(4KB) 需要一大块连续堆,
    // 内存不足时表现为 open 失败,而连通性其实是好的。
    esp_err_t e = esp_http_client_open(client, 0);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "HTTP open 失败: %s (free=%u largest=%u)", esp_err_to_name(e),
                 (unsigned)esp_get_free_heap_size(),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        esp_http_client_cleanup(client);
        return false;
    }
    const int hlen = esp_http_client_fetch_headers(client);
    const int status = esp_http_client_get_status_code(client);
    int total = 0, read_len;
    while ((read_len = esp_http_client_read(client, buf + total, (int)cap - 1 - total)) > 0) {
        total += read_len;
        if (total >= (int)cap - 1) break;
    }
    ESP_LOGI(TAG, "HTTP status=%d hdr=%d body=%d", status, hlen, total);
    buf[total] = '\0';
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return total > 0;
}

static void store_weather(float temp, int code)
{
    g_badge_net.temperature = temp;
    g_badge_net.weather_code = code;
    g_badge_net.weather_valid = true;
    ESP_LOGI(TAG, "天气更新: %.1f°C code=%d", g_badge_net.temperature, g_badge_net.weather_code);
}

// HTTPS 首次失败时做一次连通性分类,用于区分三种完全不同的原因:
//   DNS 解析失败 / 明文 TCP 出网失败 / 仅 TLS(443) 失败。
// 这类问题在只有「请求失败」一个提示时无法定位,故固化此探针(仅执行一次)。
static void probe_reachability(void)
{
    struct addrinfo hints = { 0 };
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo *res = NULL;
    int g = getaddrinfo("api.open-meteo.com", "443", &hints, &res);
    if (g == 0 && res) {
        char ip[16] = { 0 };
        struct sockaddr_in *sin = (struct sockaddr_in *)res->ai_addr;
        snprintf(ip, sizeof(ip), "%s", inet_ntoa(sin->sin_addr));
        ESP_LOGW(TAG, "探针: DNS api.open-meteo.com -> OK %s", ip);
        freeaddrinfo(res);
    } else {
        ESP_LOGE(TAG, "探针: DNS api.open-meteo.com -> 失败(%d)", g);
    }

    esp_http_client_config_t c1 = {
        .url = "http://connectivitycheck.gstatic.com/generate_204",
        .timeout_ms = 6000,
    };
    esp_http_client_handle_t h1 = esp_http_client_init(&c1);
    if (h1) {
        esp_err_t e = esp_http_client_open(h1, 0);
        ESP_LOGW(TAG, "探针: 明文 TCP80 gstatic -> %s", esp_err_to_name(e));
        esp_http_client_cleanup(h1);
    }

    esp_http_client_config_t c2 = {
        .url = "https://www.baidu.com/",
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 8000,
    };
    esp_http_client_handle_t h2 = esp_http_client_init(&c2);
    if (h2) {
        esp_err_t e = esp_http_client_open(h2, 0);
        ESP_LOGW(TAG, "探针: TLS443 baidu -> %s", esp_err_to_name(e));
        esp_http_client_cleanup(h2);
    }
}

static bool fetch_weather(void)
{
    char url[288];
    char buf[HTTP_BUF_SIZE];

    if (g_badge_cfg.qweather_key[0] != '\0') {
        // 和风天气备选路径(键值不打印)。
        snprintf(url, sizeof(url),
                 "https://devapi.qweather.com/v7/weather/now?location=%.4f,%.4f&key=%s",
                 g_badge_cfg.lon, g_badge_cfg.lat, g_badge_cfg.qweather_key);
        if (!http_get_json(url, buf, sizeof(buf))) return false;
        cJSON *root = cJSON_Parse(buf);
        if (!root) return false;
        cJSON *now = cJSON_GetObjectItem(root, "now");
        cJSON *temp = now ? cJSON_GetObjectItem(now, "temp") : NULL;
        bool ok = false;
        if (cJSON_IsString(temp)) {
            store_weather((float)atof(temp->valuestring), -2);  // -2: 无 weather_code,UI 只显示温度
            ok = true;
        }
        cJSON_Delete(root);
        return ok;
    }

    snprintf(url, sizeof(url),
             "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f&current=temperature_2m,weather_code",
             g_badge_cfg.lat, g_badge_cfg.lon);
    if (!http_get_json(url, buf, sizeof(buf))) {
        ESP_LOGW(TAG, "open-meteo 请求失败,保留上次数据");
        return false;
    }
    cJSON *root = cJSON_Parse(buf);
    if (!root) return false;
    cJSON *current = cJSON_GetObjectItem(root, "current");
    cJSON *temp = current ? cJSON_GetObjectItem(current, "temperature_2m") : NULL;
    cJSON *code = current ? cJSON_GetObjectItem(current, "weather_code") : NULL;
    bool ok = false;
    if (cJSON_IsNumber(temp) && cJSON_IsNumber(code)) {
        store_weather((float)temp->valuedouble, (int)code->valuedouble);
        ok = true;
    }
    cJSON_Delete(root);
    return ok;
}

// 常驻工作任务(10s 节拍):
//  - IP 稳定 60s 后关闭 AP(specs/config-connectivity:配网成功即撤下热点)
//  - 每 30 分钟拉一次天气;badge_net_request_weather() 置位标志立即拉取
// 退避阶梯(单位 = 10s 节拍):10s,20s,40s,80s,160s,300s(上限)
// doze 上线后热点不在范围是常态,上限从 5 分钟拉到 10 分钟,摊薄扫描耗电。
#define BACKOFF_MAX_SLICES 60
static int backoff_slices(int streak)
{
    if (streak <= 0) return 0;
    if (streak >= 6) return BACKOFF_MAX_SLICES;
    int s = 1 << (streak - 1);
    return s > BACKOFF_MAX_SLICES ? BACKOFF_MAX_SLICES : s;
}

static void net_task(void *arg)
{
    (void)arg;
    int ap_stable_slices = 0;
    int weather_slices = 0;
    bool first_done = false;   // 首次天气是否已完成
    int first_tries = 0;       // 首次天气尝试次数
    int first_wait = 0;        // 等时钟校准的节拍数
    bool probed = false;       // 是否已做过连通性分类探针
    int ip_log_slices = 0;     // 面板入口的打印节拍
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(NET_TICK_SLICES_MS));

        // 面板入口每 5 分钟打印一次。原因:IP 只在联网瞬间提示 30 秒,过后就查不到;
        // 而过去一旦连不上面板,只能「长按 UP+DOWN」,那会连带清掉 WiFi 凭据,代价过大。
        if (++ip_log_slices >= IP_LOG_SLICES) {
            ip_log_slices = 0;
            if (g_badge_net.sta_has_ip) {
                ESP_LOGI(TAG, "面板入口: http://%s/ (STA)", g_badge_net.ip_str);
            }
            if (g_badge_net.ap_active) {
                ESP_LOGI(TAG, "面板入口: http://192.168.4.1/ (配网热点 %s)", g_badge_net.ap_ssid);
            }
        }

        // 手动开 AP 的保护期内不撤下热点,让用户有时间连进来配置。
        if (g_badge_net.ap_active && g_badge_net.sta_has_ip &&
            esp_timer_get_time() >= s_ap_keep_until_us) {
            if (++ap_stable_slices >= AP_CLOSE_SLICES) {
                esp_err_t err = esp_wifi_set_mode(WIFI_MODE_STA);
                if (err == ESP_OK) {
                    g_badge_net.ap_active = false;
                    s_ap_wanted = false;   // 主动撤下热点,不再自动补开
                    s_ap_keep_until_us = 0;
                    ESP_LOGI(TAG, "配网完成,AP 已关闭(DOWN 双击可再次开启)");
                }
            }
        } else {
            ap_stable_slices = 0;
        }

        // 退避重连:掉线超过 3 次后每 10s 试一次,保证设备不会永久离线
        //(旧实现 3 次后即放弃,热点恢复后设备也不会自己连回来)。
        if (s_reconnect_pending && !g_badge_net.sta_has_ip &&
            g_badge_cfg.wifi_ssid[0] != '\0') {
            if (s_backoff_left > 0) {
                s_backoff_left--;          // 退避中:本拍不打扰射频
            } else {
                esp_wifi_connect();
                s_backoff_left = backoff_slices(s_fail_streak);
            }
        }

        // 启动时若因堆不足把 AP 降级掉,这里周期性重试补开,
        // 避免设备永久失去配网入口(设计上 AP 是唯一的配网通道)。
        // 仅在尚未联网时尝试;已联网则说明无需配网。
        if (s_ap_wanted && !g_badge_net.ap_active && !g_badge_net.sta_has_ip) {
            if (set_mode_maybe_ap(true) == ESP_OK && g_badge_net.ap_active) {
                ESP_LOGI(TAG, "内存已宽裕,补开 AP 配网热点 %s", g_badge_net.ap_ssid);
            }
        }

        if (!g_badge_net.sta_has_ip) {
            weather_slices = 0;
            first_done = false;
            first_tries = 0;
            first_wait = 0;
            continue;
        }

        // 首次天气:必须先等 SNTP 把时钟校准好,否则 HTTPS 证书校验会因
        // 「当前时间早于证书生效时间」而必然失败 —— 实测拿到 IP 后 1 秒就发起
        // 请求时,open-meteo 100% 失败。这里最多等 3 分钟,之后每 10s 重试,
        // 最多 6 次;全失败则转入常规 30 分钟周期(不再阻塞)。
        if (!first_done) {
            if (time(NULL) <= 1735689600 && ++first_wait < 18) continue;
            if (++first_tries > 6) {
                first_done = true;
                ESP_LOGW(TAG, "首次天气连续 6 次失败,转入 30 分钟周期重试");
                continue;
            }
            ESP_LOGI(TAG, "首次天气尝试 %d/6(时钟%s)", first_tries,
                     time(NULL) > 1735689600 ? "已同步" : "未同步");
            if (fetch_weather()) {
                first_done = true;
            } else if (!probed) {
                probed = true;
                probe_reachability();   // 只做一次,给出失败的确切层次
            }
            continue;
        }

        if (s_weather_request) {
            s_weather_request = false;
            fetch_weather();
            continue;
        }
        if (++weather_slices >= WEATHER_PERIOD_SLICES) {
            weather_slices = 0;
            fetch_weather();
        }
    }
}

void badge_net_request_weather(void)
{
    s_weather_request = true;
}

void badge_net_request_time(void)
{
    if (g_badge_net.sta_has_ip && esp_sntp_enabled()) {
        esp_sntp_restart();
    }
}

void badge_net_pause(void)
{
    if (!s_started || s_paused) return;
    s_paused = true;
    esp_wifi_stop();
    g_badge_net.sta_connected = false;
    g_badge_net.sta_has_ip = false;
    g_badge_net.ap_active = false;
    ESP_LOGI(TAG, "WiFi 已停(doze)");
}

void badge_net_resume(void)
{
    if (!s_started || !s_paused) return;
    s_paused = false;
    // 清掉 doze 期间累积的退避状态:唤醒即连,不等退避。
    s_retry_count = 0;
    s_fail_streak = 0;
    s_backoff_left = 0;
    s_reconnect_pending = false;
    // 模式与凭据都在,start 后由 STA_START 事件发起连接;AP 若在 APSTA 模式下
    // 会一并恢复(60s 无人连入后由既有逻辑撤下)。
    esp_err_t err = esp_wifi_start();
    wifi_mode_t mode = WIFI_MODE_NULL;
    if (esp_wifi_get_mode(&mode) == ESP_OK && mode == WIFI_MODE_APSTA) {
        g_badge_net.ap_active = true;
        ensure_ap_dhcp();
    }
    badge_net_request_weather();
    ESP_LOGI(TAG, "WiFi 恢复: %s", esp_err_to_name(err));
}

// ---- WiFi 事件 ----

static void on_got_ip(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg; (void)base; (void)id; (void)data;
    esp_netif_ip_info_t info;
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (netif && esp_netif_get_ip_info(netif, &info) == ESP_OK) {
        esp_ip4addr_ntoa(&info.ip, g_badge_net.ip_str, sizeof(g_badge_net.ip_str));
    }
    g_badge_net.sta_connected = true;
    g_badge_net.sta_has_ip = true;
    s_retry_count = 0;
    s_reconnect_pending = false;   // 已恢复,撤销退避重连
    s_fail_streak = 0;
    s_backoff_left = 0;
    xEventGroupSetBits(s_wifi_events, BIT_GOT_IP);
    // 联网瞬间就把面板入口打出来:屏幕只提示 30 秒,之后就只能靠串口或手机热点列表查找。
    ESP_LOGI(TAG, "STA 已连接;面板入口: http://%s/", g_badge_net.ip_str);
    badge_ui_show_ip(g_badge_net.ip_str);  // 屏幕 IPv地址 提示 30 秒

    if (!esp_sntp_enabled()) {
        esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
        esp_sntp_setservername(0, "ntp.aliyun.com");
        esp_sntp_setservername(1, "time.windows.com");
        // 时区不做全局设置;UI 按 UTC+8 手动换算北京时间(见 badge_ui)。
        esp_sntp_init();
    } else {
        esp_sntp_restart();
    }
}

static void on_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg; (void)base;

    // STA 真正就绪后再发起连接。这是 IDF 的规范做法:
    // 直接在 esp_wifi_start() 之后调用 esp_wifi_connect() 可能因驱动尚未就绪
    // 而返回 ESP_ERR_WIFI_STATE —— 旧代码忽略了返回值,于是「启动后既连不上、
    // 也没有任何日志」,极难排查。
    if (id == WIFI_EVENT_STA_START) {
        if (g_badge_cfg.wifi_ssid[0] != '\0') {
            esp_err_t e = esp_wifi_connect();
            ESP_LOGI(TAG, "STA 就绪,发起连接: %s", esp_err_to_name(e));
        } else {
            ESP_LOGI(TAG, "STA 就绪(无凭据,处于配网模式)");
        }
        return;
    }

    if (id != WIFI_EVENT_STA_DISCONNECTED) return;

    // ⚠ 必须打印 reason:没有它就无法区分
    //   NO_AP_FOUND(201)=频段/范围问题 vs 4WAY_HANDSHAKE_TIMEOUT(15)=密码错。
    //   本项目的数次排查都因缺失这一个字段而走了弯路。
    const wifi_event_sta_disconnected_t *d = (const wifi_event_sta_disconnected_t *)data;
    const int reason = d ? d->reason : -1;
    const char *why = "other";
    switch (reason) {
    case WIFI_REASON_NO_AP_FOUND: why = "NO_AP_FOUND(不在范围/频段不符)"; break;
    case WIFI_REASON_AUTH_FAIL: why = "AUTH_FAIL(认证失败)"; break;
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT: why = "4WAY_HANDSHAKE_TIMEOUT(密码错)"; break;
    case WIFI_REASON_ASSOC_FAIL: why = "ASSOC_FAIL"; break;
    case WIFI_REASON_BEACON_TIMEOUT: why = "BEACON_TIMEOUT"; break;
    default: break;
    }
    ESP_LOGW(TAG, "STA 断开: reason=%d %s rssi=%d", reason, why, d ? d->rssi : 0);

    g_badge_net.sta_connected = false;
    g_badge_net.sta_has_ip = false;
    if (g_badge_cfg.wifi_ssid[0] == '\0') return;   // 无凭据:本就处于配网模式

    // 前 3 次立即重连以快速恢复;之后交给 net_task 按 10s 节拍**无限**退避重试。
    // ⚠ 这里刻意不再「放弃重连后自动开 AP」:
    //   1) 那会让设备在稳态被迫进入 APSTA,射频需在两个信道间来回切,
    //      造成 STA 侧吞吐抖动;
    //   2) 它是运行期进入 softAP 分配路径的第二入口,风险面更大。
    //   需要重新配网时,长按 UP+DOWN 会清除凭据并重启进入配网模式(既有能力)。
    if (s_retry_count < 3) {
        s_retry_count++;
        esp_wifi_connect();
        ESP_LOGW(TAG, "立即重试 %d/3", s_retry_count);
    } else {
        s_reconnect_pending = true;
        ESP_LOGW(TAG, "转为每 %ds 退避重试(长按 UP+DOWN 可重置配网)",
                 NET_TICK_SLICES_MS / 1000);
    }
}

// ---- 公共 API ----

esp_err_t badge_net_apply_wifi(const char *ssid, const char *pass)
{
    if (!ssid || ssid[0] == '\0') return ESP_ERR_INVALID_ARG;
    strlcpy(g_badge_cfg.wifi_ssid, ssid, sizeof(g_badge_cfg.wifi_ssid));
    strlcpy(g_badge_cfg.wifi_pass, pass ? pass : "", sizeof(g_badge_cfg.wifi_pass));
    badge_config_save();

    wifi_config_t sta = { 0 };
    strlcpy((char *)sta.sta.ssid, ssid, sizeof(sta.sta.ssid));
    if (pass) strlcpy((char *)sta.sta.password, pass, sizeof(sta.sta.password));
    esp_wifi_set_config(WIFI_IF_STA, &sta);
    s_retry_count = 0;
    xEventGroupClearBits(s_wifi_events, BIT_GOT_IP | BIT_FAIL);
    esp_wifi_disconnect();
    return esp_wifi_connect();
}

void badge_net_reset_provisioning(void)
{
    badge_config_clear_wifi();
    esp_restart();
}

// 确保 AP 的 DHCP 服务在运行。
// ⚠ 运行时重开热点与开机启动**不等价**:开机时 AP netif 的启动动作会顺带拉起
//   DHCP 服务(日志「DHCP server started ... 192.168.4.1」);而运行期经
//   esp_wifi_set_mode(APSTA) 只把 AP 接口带起来, DHCP 服务**不会**重启。
//   症状:手机连得上热点却拿不到 IP,于是 http://192.168.4.1/ 打不开
//   —— 这正是用户实测「连上设备热点后仍打不开面板」的原因。
//   因此「新开」与「已开」两条路径都必须调用本函数(前者补启动,后者补修复)。
static void ensure_ap_dhcp(void)
{
    esp_netif_t *ap_netif = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
    if (!ap_netif) {
        ESP_LOGE(TAG, "未找到 WIFI_AP_DEF netif,AP DHCP 无法确认");
        return;
    }
    esp_err_t de = esp_netif_dhcps_start(ap_netif);
    if (de != ESP_OK && de != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STARTED) {
        ESP_LOGE(TAG, "AP DHCP 启动失败: %s(客户端将拿不到 IP)", esp_err_to_name(de));
        return;
    }
    esp_netif_ip_info_t ipinfo;
    if (esp_netif_get_ip_info(ap_netif, &ipinfo) == ESP_OK) {
        ESP_LOGI(TAG, "AP DHCP 已就绪 -> http://" IPSTR "/ (面板入口)", IP2STR(&ipinfo.ip));
    } else {
        ESP_LOGI(TAG, "AP DHCP 已就绪");
    }
}

esp_err_t badge_net_open_provisioning_ap(void)
{
    const int64_t now = esp_timer_get_time();

    if (g_badge_net.ap_active) {
        // 已开着:延长保护期(不做模式切换,避免中断已连入的客户端);
        // 但仍要确保 DHCP 在跑 —— 否则会停在「连得上、拿不到 IP」的坏状态。
        s_ap_keep_until_us = now + (int64_t)AP_KEEP_MS * 1000;
        ESP_LOGI(TAG, "配网热点已开启: %s / 密码 12345678(保护期延长 %d 分钟)",
                 g_badge_net.ap_ssid, AP_KEEP_MS / 60000);
        ensure_ap_dhcp();
        return ESP_OK;
    }

    // 与启动路径共用同一道堆预检:绝不能绕过 set_mode_maybe_ap()。
    esp_err_t err = set_mode_maybe_ap(true);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "重开配网热点失败: %s", esp_err_to_name(err));
        return err;
    }
    if (!g_badge_net.ap_active) {
        // 打印实测堆,便于标定阈值:稳态 free 距 32KB 阈值仅约 3KB,瞬时分配
        // (如天气 HTTPS)极易把它压到阈值以下 —— 这不是「真的没内存」。
        ESP_LOGW(TAG, "堆护栏拒绝开热点: free=%u largest=%u (阈值 %u/%u)",
                 (unsigned)esp_get_free_heap_size(),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                 (unsigned)WIFI_MIN_FREE_HEAP, (unsigned)WIFI_MIN_LARGEST_BLOCK);
        return ESP_ERR_NO_MEM;
    }

    ensure_ap_dhcp();

    s_ap_keep_until_us = now + (int64_t)AP_KEEP_MS * 1000;
    ESP_LOGI(TAG, "已重开配网热点: %s / 密码 12345678 -> 面板 http://192.168.4.1/ (保护期 %d 分钟)",
             g_badge_net.ap_ssid, AP_KEEP_MS / 60000);
    ESP_LOGI(TAG, "[HEAP] 重开热点后 free=%u largest=%u (用于标定阈值)",
             (unsigned)esp_get_free_heap_size(),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    if (g_badge_net.sta_has_ip) {
        ESP_LOGI(TAG, "设备已联网,亦可经 STA IP 访问面板: http://%s/", g_badge_net.ip_str);
    }
    return ESP_OK;
}

static esp_err_t wifi_start(void)
{
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_err_t err = esp_wifi_init(&cfg);
    if (err != ESP_OK) return err;
    err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (err != ESP_OK) return err;

    // ⚠⚠ 顺序铁律:必须先 esp_wifi_set_mode,再 esp_wifi_set_config。
    //   在默认的 WIFI_MODE_NULL 下调 esp_wifi_set_config(WIFI_IF_STA) 会被驱动
    //   判为「该接口未启用」而失败;若忽略其返回值,症状就是
    //   「凭据明明在 NVS 里、驱动却没有 SSID」→ esp_wifi_connect() 返回
    //   ESP_ERR_WIFI_SSID 且**不产生任何事件**,表现为既不连接也无日志。
    //   (本工程曾因重构时调整了这三步的顺序而踩到此坑,已固化于此。)
    //
    //   同时保留堆护栏:先按堆水位决定本次用 APSTA 还是 STA-only,再下发模式。
    s_ap_wanted = true;
    const bool ap_ok = ap_capacity_ok();
    err = esp_wifi_set_mode(ap_ok ? WIFI_MODE_APSTA : WIFI_MODE_STA);
    if (err != ESP_OK) return err;
    g_badge_net.ap_active = ap_ok;

    if (g_badge_cfg.wifi_ssid[0] != '\0') {
        wifi_config_t sta = { 0 };
        strlcpy((char *)sta.sta.ssid, g_badge_cfg.wifi_ssid, sizeof(sta.sta.ssid));
        strlcpy((char *)sta.sta.password, g_badge_cfg.wifi_pass, sizeof(sta.sta.password));
        err = esp_wifi_set_config(WIFI_IF_STA, &sta);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "STA 凭据下发失败: %s(将无法连接)", esp_err_to_name(err));
        } else {
            ESP_LOGI(TAG, "STA 凭据已下发: ssid=\"%s\"", g_badge_cfg.wifi_ssid);
        }
    }

    // AP 参数无条件下发(开销极小),以便 net_task 之后能安全补开 APSTA。
    if (ap_ok) {
        apply_ap_config();
    } else {
        ESP_LOGW(TAG, "堆不足,本次以 STA-only 启动;内存宽裕后自动补开 AP");
    }

    err = esp_wifi_start();
    if (err != ESP_OK) return err;

    // 亮屏期间也省一点:MAX modem sleep 按更长的 listen 间隔醒来,
    // 面板响应略慢(数百 ms 级)但待机射频占空比显著下降;doze 期间 WiFi 整体关闭。
    esp_wifi_set_ps(WIFI_PS_MAX_MODEM);

    // 连接由 on_wifi_event() 在 WIFI_EVENT_STA_START 里发起(IDF 规范做法)。
    return ESP_OK;
}

esp_err_t badge_net_start(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS 布局不兼容,擦除重建");
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    if (err != ESP_OK) return err;
    err = esp_netif_init();
    if (err != ESP_OK) return err;
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;

    (void)esp_netif_create_default_wifi_sta();
    (void)esp_netif_create_default_wifi_ap();

    s_wifi_events = xEventGroupCreate();
    if (!s_wifi_events) return ESP_ERR_NO_MEM;

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi_event, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, on_got_ip, NULL, NULL));

    err = wifi_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "WiFi 启动失败: %s", esp_err_to_name(err));
        return err;
    }

    if (xTaskCreate(net_task, "badge_net", NET_TASK_STACK, NULL, 4, &s_net_task) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    s_started = true;
    return ESP_OK;
}
