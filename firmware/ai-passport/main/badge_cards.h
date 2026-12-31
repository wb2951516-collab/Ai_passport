// main/badge_cards.h —— 「政治学习卡片」模块。
//
// 进入方式:主工牌页长按 OK(原录音触发的位置)。退出:再长按一次。
// 浏览模型:洗牌牌堆 —— 进入时把卡片池洗一次牌,UP/DOWN 沿这一轮顺序前后翻,
//   一轮走完自动重洗;位置存 NVS,退出再进接着上次那张继续。
// 目录:模块内 OK 双击打开,UP/DOWN 选组、OK 短按进入。
// 誓词快捷:模块内 OK 短按直接跳到入党誓词(经常要念)。
//
// 数据与排版全部来自构建期(tools/assets/make_study_cards.py),
// 本文件只负责绘制与交互,不做断行、不做字宽测量。
#pragma once

#include <stdbool.h>

#include "bsp_button.h"

// 启动时创建模块页面(隐藏,不占前台;LVGL 锁由调用方持有或函数内部处理)。
void badge_cards_start(void);

// 长按 OK:进入 / 退出。
void badge_cards_toggle(void);

// 当前是否停在卡片模块内。
bool badge_cards_active(void);

// 模块内的按键处理。返回 true 表示已消费(调用方应跳过默认行为)。
bool badge_cards_key(bsp_btn_t btn, bsp_btn_ev_t ev);
