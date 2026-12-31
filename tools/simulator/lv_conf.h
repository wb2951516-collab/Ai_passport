// tools/simulator/lv_conf.h —— LVGL9 模拟器配置(最小集,其余走内部默认值)。
#pragma once

// 与固件一致:RGB565。
#define LV_COLOR_DEPTH 16

// 使用系统 malloc(模拟器内存充裕,不必用内置池)。
#define LV_USE_STDLIB_MALLOC LV_STDLIB_CLIB

// SDL 窗口驱动(固件用 SPI ST7789,模拟器用 SDL 窗口,渲染代码完全相同)。
#define LV_USE_SDL 1

// 二维码控件(与固件 sdkconfig CONFIG_LV_USE_QRCODE 对应)。
#define LV_USE_QRCODE 1

// 缺字占位可见(与固件一致,便于发现字体子集覆盖问题)。
#define LV_USE_FONT_PLACEHOLDER 1

// 字库子集压缩(与固件 CONFIG_LV_USE_FONT_COMPRESSED 对应,make_fonts 已去 --no-compress)。
#define LV_USE_FONT_COMPRESSED 1

// GB2312 全集 6763 字超出 16 位字形偏移,与固件 CONFIG_LV_FONT_FMT_TXT_LARGE 对应。
#define LV_FONT_FMT_TXT_LARGE 1

// 刷新周期 33ms(模拟器 30fps 足够观察 8fps 动画)。
#define LV_DEF_REFR_PERIOD 33
