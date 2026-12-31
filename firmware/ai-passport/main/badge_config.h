// main/badge_config.h —— NVS 持久化配置:个人信息、二维码、城市、形象、WiFi。
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#define BADGE_CFG_NAME_MAX   48
#define BADGE_CFG_DEPT_MAX   96
#define BADGE_CFG_QR_MAX     256
#define BADGE_CFG_SSID_MAX   33
#define BADGE_CFG_PASS_MAX   65
#define BADGE_CFG_CITY_MAX   32
#define BADGE_CFG_KEY_MAX    64
#define BADGE_CFG_SEAL_MAX   9    // 印章字(1-2 个 CJK 字符的 UTF-8,含 '\0')
#define BADGE_CFG_ORG_MAX    32   // 公司名(英文/中文行)

// 背光亮度下限。低于这个值屏幕几乎看不见 —— 连"面板 IP"也读不到会形成自锁,
// 所以用户可调范围是 BADGE_BRIGHTNESS_MIN..100。
// 熄屏是另一条独立路径(badge_power 直接写 0),不经过这里。
#define BADGE_BRIGHTNESS_MIN 10

// 形象模式:0=卡通静态 1=自定义上传(无上传图时回退卡通) 2=狗狗表情(2..10 预留手动浏览)
// 历史值 1 曾是「卡通动画」——动画资产已移除,加载时按"有上传图用上传图,否则卡通"
// 处理(badge_ui),无需 NVS 迁移写入。
#define BADGE_AVATAR_CARTOON  0
#define BADGE_AVATAR_CUSTOM   1
#define BADGE_AVATAR_DOG      2

typedef struct {
    char name[BADGE_CFG_NAME_MAX];
    char dept[BADGE_CFG_DEPT_MAX];   // 部门(第一行)
    char center[BADGE_CFG_DEPT_MAX]; // 中心(第二行)
    char qr[BADGE_CFG_QR_MAX];
    char city[BADGE_CFG_CITY_MAX];
    double lat;
    double lon;
    char qweather_key[BADGE_CFG_KEY_MAX];  // 可选;非空时改走和风天气
    char seal_text[BADGE_CFG_SEAL_MAX];    // 品牌印章字(1-2 字,竖排)
    char org_en[BADGE_CFG_ORG_MAX];        // 品牌英文行
    char org_cn[BADGE_CFG_ORG_MAX];        // 品牌中文行
    uint8_t avatar_mode;                   // BADGE_AVATAR_*
    uint8_t dog_expr;                      // 狗狗手动表情索引 0..8
    char wifi_ssid[BADGE_CFG_SSID_MAX];
    char wifi_pass[BADGE_CFG_PASS_MAX];
    uint8_t theme;                         // 配色主题 0..3(badge_theme)
    uint16_t screen_off_s;                 // 无操作自动熄屏秒数;0=常亮(badge_power)
    uint8_t  brightness;                   // 背光亮度 %(BADGE_BRIGHTNESS_MIN..100)
} badge_config_t;

// 全局配置单例(启动时加载,网页保存时更新)。只读访问;写经 badge_config_save()。
extern badge_config_t g_badge_cfg;

esp_err_t badge_config_load(void);
esp_err_t badge_config_save(void);          // 将 g_badge_cfg 写入 NVS
esp_err_t badge_config_clear_wifi(void);    // 清除 WiFi 凭据(组合键重置配网)
