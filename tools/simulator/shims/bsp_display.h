// shims/bsp_display.h —— 模拟器桩:LVGL 锁(单线程空锁)与背光(打印)。
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

bool bsp_lvgl_lock(int timeout_ms);
void bsp_lvgl_unlock(void);
void bsp_display_backlight(uint8_t percent);

#ifdef __cplusplus
}
#endif
