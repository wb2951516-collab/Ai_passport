// main/badge_pomo.h —— 番茄钟功能页。
// OK 短按 开始/暂停;UP/DOWN 短按(空闲或暂停时)调专注时长(5 分钟步进);
// 完成 25 分钟自动进入 5 分钟休息,再回空闲并累计当日完成数(NVS,主页可见角标)。
// 计时进行中页面保持常亮;OK 长按退出由 badge_pages 调度器统一处理。
#pragma once

#include <stdbool.h>

#include "bsp_button.h"
#include "lvgl.h"

void badge_pomo_start(void);

void badge_pomo_enter(void);
void badge_pomo_exit(void);
bool badge_pomo_active(void);

// 页面内按键。返回 true 表示已消费。
bool badge_pomo_key(bsp_btn_t btn, bsp_btn_ev_t ev);

// 今日已完成番茄数(主页角标;无记录为 0)。
int badge_pomo_today_count(void);
