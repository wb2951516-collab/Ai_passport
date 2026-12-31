// main/badge_power.h —— 电量轮询、背光自动熄屏与 doze 省电状态机。
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

typedef struct {
    int soc;          // 电量百分比 0..100,读失败为 -1
    int mv;           // 电池电压 mV,读失败为 -1
    bool low;         // soc <= 20
    bool critical;    // soc <= 10
    bool charging;    // 启发式判定:电压高且满电(USB 在位)
} badge_power_state_t;

// 启动电量轮询任务(10s 周期,滑动平均)、背光活动管理与 doze 状态机。
esp_err_t badge_power_start(void);

// 最近一次电量状态(UI 定时器读取,无锁,仅单写者)。
const badge_power_state_t *badge_power_state(void);

// 背光当前是否点亮。
bool badge_power_screen_on(void);

// 当前是否处于 doze(熄屏 60s 后:WiFi/BLE 广播/面板自刷新全停,任意键唤醒)。
bool badge_power_doze(void);

// 每秒由 UI 定时器调用:检查无操作计时并熄屏。LVGL 定时器上下文调用安全。
void badge_power_tick(void);

// 背光活动打点:任何按键调用;处于 doze 时先唤醒(WiFi 重连/天气同步随之触发)。
void badge_power_activity(void);

// 勿扰屏/番茄钟运行期间保持常亮(不熄屏、不进 doze)。成对调用。
void badge_power_hold_awake(bool hold);

// 妙记触发时短暂强制点亮屏幕并重置计时(给用户反馈)。
void badge_power_kick_display(void);

// 设置背光亮度 %(clamp 到 BADGE_BRIGHTNESS_MIN..100)并立即生效。
// 熄屏状态下只记配置、不动 PWM —— 否则等于"隔空把屏点亮",违背熄屏语义。
// 任意上下文可调。
void badge_power_set_brightness(uint8_t percent);
