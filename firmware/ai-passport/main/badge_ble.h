// main/badge_ble.h —— NimBLE 广播基座(配网发现)。
//
// 历史:本模块曾承载「妙记触发帧」(厂商自定义数据 + 100ms 连发窗口 + counter 去重)。
// 录音模块整体删除后,广播只剩一个用途 —— 未配网时让手机发现设备、走 GATT 配网。
//
// ⚠ 为什么不能把本文件整块删掉:badge_ble_prov.c(最小 GATT 配网服务)依赖这里的
//   nimble_port_init() 与广播(设备名 FoloPassport 是发现依据),GAP 事件也由这里
//   转发给配网模块维护连接句柄。所以只剥离触发相关部分,保留协议栈基座。
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

// 初始化 NimBLE 并进入常态广播。成功调用可重复。
esp_err_t badge_ble_start(void);

// BLE 协议栈是否已就绪(host 同步完成)。
bool badge_ble_ready(void);

// 是否有中心设备正连着工牌(配网会话进行中)。
bool badge_ble_linked(void);

// doze 省电:停广播(host 与 GATT 连接保留)/恢复。未启动时空操作。
void badge_ble_pause(void);
void badge_ble_resume(void);
