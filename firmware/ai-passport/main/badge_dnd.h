// main/badge_dnd.h —— 「会议勿扰屏」功能页。
// UP/DOWN 短按切换预设文案(会议中/专注中/暂离),页面常亮(badge_power_hold_awake),
// 放在工位上就是一块实体状态牌。OK 长按退出由 badge_pages 调度器统一处理。
#pragma once

#include <stdbool.h>

#include "bsp_button.h"
#include "lvgl.h"

// 构建页面(调用方持 LVGL 锁;badge_pages_init 统一调用)。
void badge_dnd_start(void);

void badge_dnd_enter(void);              // 进入(加载屏幕 + 保持常亮)
void badge_dnd_exit(void);               // 退出(回工牌主页)
bool badge_dnd_active(void);

// 页面内按键。返回 true 表示已消费。
bool badge_dnd_key(bsp_btn_t btn, bsp_btn_ev_t ev);
