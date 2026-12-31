// main/badge_web.h —— 配置面板 HTTP 服务。
#pragma once

#include "esp_err.h"

// 启动 :80 HTTP 服务(任何接口:AP 配网与 LAN 面板共用)。
esp_err_t badge_web_start(void);
