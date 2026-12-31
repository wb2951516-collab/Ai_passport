// main/badge_weather_map.c —— Open-Meteo weather_code 文案/图标映射。
#include "badge_weather_map.h"

badge_weather_icon_t badge_weather_map(int code, const char **text)
{
    badge_weather_icon_t icon = BADGE_WICON_CLOUD;
    const char *label = "多云";
    if (code <= 0) {
        icon = BADGE_WICON_SUN;      label = "晴";
    } else if (code == 1) {
        icon = BADGE_WICON_PARTLY;   label = "渐晴";
    } else if (code == 2) {
        icon = BADGE_WICON_PARTLY;   label = "多云";
    } else if (code == 3) {
        icon = BADGE_WICON_CLOUD;    label = "阴";
    } else if (code == 45 || code == 48) {
        icon = BADGE_WICON_FOG;      label = "雾";
    } else if (code >= 51 && code <= 57) {
        icon = BADGE_WICON_DRIZZLE;  label = "毛毛雨";
    } else if (code >= 61 && code <= 67) {
        icon = BADGE_WICON_RAIN;     label = "雨";
    } else if ((code >= 71 && code <= 77) || code == 85 || code == 86) {
        icon = BADGE_WICON_SNOW;     label = "雪";
    } else if (code >= 80 && code <= 82) {
        icon = BADGE_WICON_RAIN;     label = "阵雨";
    } else if (code >= 95) {
        icon = BADGE_WICON_THUNDER;  label = "雷阵雨";
    }
    if (text) *text = label;
    return icon;
}
