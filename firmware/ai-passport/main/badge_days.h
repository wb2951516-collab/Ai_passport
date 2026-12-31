// main/badge_days.h —— 倒数日功能页与数据(手机面板配置,NVS 存储)。
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "bsp_button.h"
#include "lvgl.h"

#define BADGE_DAYS_MAX       5
#define BADGE_DAYS_NAME_MAX  24   // 条目名(UTF-8 含 '\0')

typedef struct {
    char name[BADGE_DAYS_NAME_MAX];
    uint16_t year;
    uint8_t month;
    uint8_t day;
} badge_day_item_t;

void badge_days_start(void);

void badge_days_enter(void);
void badge_days_exit(void);
bool badge_days_active(void);

// 页面内按键。返回 true 表示已消费。
bool badge_days_key(bsp_btn_t btn, bsp_btn_ev_t ev);

// ---- 数据(面板 /api/days 读写) ----
int badge_days_count(void);
const badge_day_item_t *badge_days_items(void);
bool badge_days_set(const badge_day_item_t *items, int n);   // 持久化;0..BADGE_DAYS_MAX
