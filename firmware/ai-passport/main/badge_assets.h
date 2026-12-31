// main/badge_assets.h —— 按当前主题取图像资产(表由 tools/assets/make_tables.py 生成)。
#pragma once

#include <stdint.h>

#include "badge_tables.h"
#include "lvgl.h"

// 狗狗表情索引(与 tools/assets/split_grid.py 拼图顺序一致)
typedef enum {
    BADGE_DOG_HAPPY = 0,      // 吐舌大笑
    BADGE_DOG_SQUINT = 1,     // 眯眼笑
    BADGE_DOG_PAW = 2,        // 托腮
    BADGE_DOG_SMILE = 3,      // 闭眼微笑
    BADGE_DOG_TILT = 4,       // 歪头微笑
    BADGE_DOG_GENTLE = 5,     // 睁眼微笑(空闲默认)
    BADGE_DOG_EXCITED = 6,    // 兴奋吐舌(妙记触发)
    BADGE_DOG_YAWN = 7,       // 打哈欠(低电量)
    BADGE_DOG_PROFILE = 8,    // 侧脸
    BADGE_DOG_COUNT = 9,
} badge_dog_expr_t;

uint8_t badge_theme_index(void);

static inline const lv_image_dsc_t *badge_dog_image(badge_dog_expr_t expr)
{
    if (expr >= BADGE_DOG_COUNT) expr = BADGE_DOG_GENTLE;
    return badge_dog_set[badge_theme_index()][expr];
}

static inline const lv_image_dsc_t *badge_cartoon_image(void)
{
    return badge_cartoon_set[badge_theme_index()];
}

// 天气图标索引(badge_weather_map 输出序):sun partly cloud fog drizzle rain snow thunder
static inline const lv_image_dsc_t *badge_weather_image(int icon)
{
    if (icon < 0 || icon >= BADGE_WEATHER_IMG_COUNT) icon = 2;
    return badge_weather_set[badge_theme_index()][icon];
}
