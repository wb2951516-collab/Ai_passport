// main/badge_weather_map.h —— Open-Meteo weather_code → 中文文案 + 图标索引。
// 纯逻辑,便于后续补 host 测试。
#pragma once

#include <stdint.h>

typedef enum {
    BADGE_WICON_SUN = 0,
    BADGE_WICON_PARTLY,
    BADGE_WICON_CLOUD,
    BADGE_WICON_FOG,
    BADGE_WICON_DRIZZLE,
    BADGE_WICON_RAIN,
    BADGE_WICON_SNOW,
    BADGE_WICON_THUNDER,
    BADGE_WICON_COUNT,
} badge_weather_icon_t;

// 返回图标索引;*text 置中文短语(静态存储)。
badge_weather_icon_t badge_weather_map(int code, const char **text);
