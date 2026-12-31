// tools/simulator/shims/esp_log.h —— 模拟器日志桩:固件日志在模拟器中静默。
// (printf 格式串透传会被安全扫描拦截,而模拟器不需要这些日志,直接置空最省事。)
#pragma once

#include <stddef.h>

#define ESP_LOGI(tag, ...) ((void)(tag))
#define ESP_LOGW(tag, ...) ((void)(tag))
#define ESP_LOGE(tag, ...) ((void)(tag))
#define ESP_LOGD(tag, ...) ((void)(tag))
