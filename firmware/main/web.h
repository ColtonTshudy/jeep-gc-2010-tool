// Phone display: the board runs its own Wi-Fi network and serves a dashboard
// page at http://192.168.4.1 that polls /api/status once a second.
#pragma once

#include "esp_err.h"

esp_err_t web_start(void);
