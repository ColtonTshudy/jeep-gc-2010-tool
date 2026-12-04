#include <stdio.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "board.h"
#include "fuel.h"
#include "obd2.h"
#include "obd_all.h"
#include "web.h"

static const char *TAG = "jeep_gc_tool";

// Writes `value` with `fmt`, or "--" when it isn't known yet (negative).
static const char *fmt_or_dash(char *buf, size_t size, const char *fmt, float value)
{
    if (value < 0) {
        snprintf(buf, size, "--");
    } else {
        snprintf(buf, size, fmt, value);
    }
    return buf;
}

static void log_status(const fuel_status_t *s)
{
    if (!s->connected) {
        ESP_LOGI(TAG, "waiting for an OBD-II response (ignition on? CAN wired? bitrate %d kbit/s)",
                 CONFIG_OBD2_BITRATE / 1000);
        return;
    }

    char avg[16], trip[16], tank_pct[16], tank_gal[16], range[16], left[16] = "--";
    if (s->minutes_left >= 0) {
        int m = (int)s->minutes_left;
        snprintf(left, sizeof(left), "%dh%02dm", m / 60, m % 60);
    }
    ESP_LOGI(TAG, "%.4f gal/min (avg %s) | %.0f mph, %.1f mpg, trip %s mpg | "
             "tank %s%% = %s gal | %s left, %s mi | used %.3f gal [%s]",
             s->gal_per_min, fmt_or_dash(avg, sizeof(avg), "%.4f", s->gal_per_min_avg),
             s->mph, s->mpg,
             fmt_or_dash(trip, sizeof(trip), "%.1f", s->trip_mpg),
             fmt_or_dash(tank_pct, sizeof(tank_pct), "%.1f", s->tank_pct),
             fmt_or_dash(tank_gal, sizeof(tank_gal), "%.1f", s->tank_gal),
             left,
             fmt_or_dash(range, sizeof(range), "%.0f", s->range_mi),
             s->used_gal, fuel_source_name(s->source));
}

void app_main(void)
{
    const obd2_config_t obd_cfg = {
        .tx_gpio = BOARD_CAN_TX,
        .rx_gpio = BOARD_CAN_RX,
        .bitrate = CONFIG_OBD2_BITRATE,
    };
    ESP_ERROR_CHECK(obd2_init(&obd_cfg));
    ESP_ERROR_CHECK(obd_all_start());

    if (web_start() != ESP_OK) {
        ESP_LOGE(TAG, "phone display unavailable; still logging over USB");
    }

    int64_t next_log_us = 0;
    for (;;) {
        fuel_update();

        int64_t now = esp_timer_get_time();
        if (now >= next_log_us) {
            fuel_status_t s;
            fuel_get_status(&s);
            log_status(&s);
            next_log_us = now + (s.connected ? 1000000 : 5000000);
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
