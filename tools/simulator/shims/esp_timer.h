// shims/esp_timer.h —— 模拟器桩:微秒时钟(基于 SDL_GetTicks)。
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int64_t esp_timer_get_time(void);

#ifdef __cplusplus
}
#endif
