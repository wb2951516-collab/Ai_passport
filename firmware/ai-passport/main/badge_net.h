// main/badge_net.h —— WiFi(STA+AP 配网)、配置面板 HTTP 服务、SNTP、天气。
#pragma once

#include <stdbool.h>

#include "esp_err.h"

typedef struct {
    bool sta_connected;
    bool sta_has_ip;
    bool ap_active;
    bool time_synced;
    char ip_str[16];        // STA IP,未连接为 0.0.0.0
    char ap_ssid[20];       // LuckyBadge-XXXX
    // 最近一次天气(界面直接读)
    bool weather_valid;
    float temperature;
    int weather_code;
} badge_net_state_t;

extern badge_net_state_t g_badge_net;

// 启动网络服务:有凭据先连 STA,无凭据/失败自动开 AP 配网;HTTP 服务常开。
esp_err_t badge_net_start(void);

// 更新 WiFi 凭据并重连(配置面板/配网页调用)。返回是否已发起重连。
esp_err_t badge_net_apply_wifi(const char *ssid, const char *pass);

// 清除凭据并重启进入配网模式(UP+DOWN 组合键)。
void badge_net_reset_provisioning(void);

// 重新开启配网热点(切到 APSTA),但**不清除已保存的 WiFi 凭据**。
// 与 badge_net_reset_provisioning() 的区别:后者会擦掉凭据并重启,代价是必须重新配网。
// 开启后进入 AP_KEEP_SLICES x 10s 的保护期,期间不会被「配网完成后自动关 AP」的逻辑撤下,
// 以便用户从容连入热点完成配置。返回 ESP_OK 已开启;堆不足时按护栏拒绝(ESP_ERR_NO_MEM)。
esp_err_t badge_net_open_provisioning_ap(void);

// 请求立即刷新天气(置位标志;周期任务 10s 节拍内消费,常态每 30 分钟自动拉取一次)。
void badge_net_request_weather(void);

// 触发 SNTP 立即同步(已有 IP 时)。
void badge_net_request_time(void);

// doze 省电:暂停(stop WiFi)/恢复(start + 重连 + 请求天气时间)。
// 未启动(安全模式)时均为空操作;重复调用安全。
void badge_net_pause(void);
void badge_net_resume(void);
