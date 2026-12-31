// shims/esp_err.h —— 模拟器桩:esp_err_t 与常用返回值。
#pragma once

typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_NOT_FOUND 0x105
#define ESP_ERR_TIMEOUT 0x107
#define ESP_ERROR_CHECK(x) do { (void)(x); } while (0)
#define esp_err_to_name(e) "ERR"
