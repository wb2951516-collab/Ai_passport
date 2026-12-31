// main/badge_pages.h —— 功能页调度:勿扰屏 → 番茄钟 → 倒数日 → 主页。
#pragma once

#include <stdbool.h>

#include "bsp_button.h"

// 构建全部功能页(调用方持 LVGL 锁;与 badge_cards_start 同一时机)。
void badge_pages_init(void);

// UP 长按:循环切换 勿扰屏 → 番茄钟 → 倒数日 → 主页。
void badge_pages_cycle(void);

// 任一功能页在前台。
bool badge_pages_active(void);

// 页面内按键分发(含 OK 长按退出当前页)。返回 true 表示已消费。
bool badge_pages_key(bsp_btn_t btn, bsp_btn_ev_t ev);
