// main/badge_ble_prov.h —— BLE 配网(最小自定义 GATT)。
//
// 为什么不用 ESP-IDF 的 wifi_prov_mgr / protocomm:
//   1) wifi_prov_mgr 会自行接管 WiFi 模式并拉起 softAP,绕过 badge_net.c 的
//      set_mode_maybe_ap() 堆预检 —— 那正是本项目 OOM 崩溃的入口,绝不能放开;
//   2) protocomm + protobuf 会额外占用可观 RAM(当前稳态仅约 39.5KB)。
// 因此这里只实现一个最小 GATT 服务(沿用 Nordic UART 的 UUID 约定,通用工具可直连),
// 把收到的 SSID/密码交给 badge_net_apply_wifi() —— 与配置面板走完全相同的受护栏路径。
//
// 发现方式:不往广播里塞服务 UUID(广播负载已用 30/31 字节,见 badge_ble.c),
// 而是用设备名 "FoloPassport" 过滤(Web Bluetooth 的 namePrefix / nRF Connect 均可)。
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

// GATT 设备名。与 badge_ble.c 的广播名保持一致 —— 手机端靠它过滤发现设备
// (广播负载已用 30/31 字节,没有空间再放服务 UUID)。
#define BADGE_BLE_PROV_NAME "FoloPassport"

// 注册 GATT 配网服务。必须在 nimble_port_init() 之后、
// nimble_port_freertos_init() 之前调用一次。
esp_err_t badge_ble_prov_init(void);

// 广播是否应使用「可连接」模式。
// 未配网(无 SSID)时为 true —— 此时开放 BLE 配网;已配网则回到非连接广播,
// 既省电又避免被无关中心设备连走而打断妙记触发连发。
bool badge_ble_prov_connectable(void);

// 供 badge_ble.c 的 gap 事件转发,用于维护连接句柄与通知能力。
void badge_ble_prov_on_connect(uint16_t conn_handle);
void badge_ble_prov_on_disconnect(void);
