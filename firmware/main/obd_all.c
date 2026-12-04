#include <string.h>

#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "fuel.h"
#include "obd_all.h"

#define MAX_ENTRIES      256
#define MAX_ECUS         8
#define REPLY_WINDOW_MS  60          // time for every ECU to answer (J1979 allows 50 ms)
#define VIEW_TIMEOUT_MS  5000        // stop polling once nobody has looked for this long
#define DTC_PERIOD_US    10000000LL
#define SLOW_PERIOD_US   60000000LL  // freeze frame, monitor test results
#define INFO_PERIOD_US   300000000LL // VIN, calibration IDs, ECU names
#define LOOP_DELAY_MS    20          // leaves gaps for the fuel monitor's requests

static const char *TAG = "obd_all";

static obd_all_entry_t *s_entries;   // in PSRAM
static int s_count;
static SemaphoreHandle_t s_store_lock;
static volatile uint32_t s_last_view_ms;
static obd2_reply_t s_replies[MAX_ECUS];

void obd_all_note_viewer(void)
{
    s_last_view_ms = (uint32_t)(esp_timer_get_time() / 1000);
}

static bool viewer_present(void)
{
    uint32_t last = s_last_view_ms;
    return last != 0 && (uint32_t)(esp_timer_get_time() / 1000) - last < VIEW_TIMEOUT_MS;
}

bool obd_all_get(int index, obd_all_entry_t *out)
{
    bool ok = false;
    xSemaphoreTake(s_store_lock, portMAX_DELAY);
    if (index < s_count) {
        *out = s_entries[index];
        ok = true;
    }
    xSemaphoreGive(s_store_lock);
    return ok;
}

static void store(uint16_t ecu, uint8_t mode, uint8_t id, const uint8_t *p, size_t n)
{
    xSemaphoreTake(s_store_lock, portMAX_DELAY);
    obd_all_entry_t *e = NULL;
    for (int i = 0; i < s_count && !e; i++) {
        if (s_entries[i].ecu == ecu && s_entries[i].mode == mode && s_entries[i].id == id) {
            e = &s_entries[i];
        }
    }
    if (!e && s_count < MAX_ENTRIES) {
        e = &s_entries[s_count++];
    }
    if (e) {
        e->ecu = ecu;
        e->mode = mode;
        e->id = id;
        e->len = n;
        memcpy(e->data, p, n);
        e->time_us = esp_timer_get_time();
    }
    xSemaphoreGive(s_store_lock);
}

// Sends `req` and stores every ECU's reply. Replies are filed under the ID
// byte they carry (not the one requested), so a late reply to an earlier
// request can't be stored under the wrong PID. Leaves the replies in s_replies.
static int query(const uint8_t *req, size_t req_len)
{
    uint8_t mode = req[0];
    bool has_id = mode == 0x01 || mode == 0x02 || mode == 0x06 || mode == 0x09;
    int n = obd2_request(req, req_len, s_replies, MAX_ECUS, REPLY_WINDOW_MS);
    for (int i = 0; i < n; i++) {
        const obd2_reply_t *r = &s_replies[i];
        if (r->len >= 1 + has_id) {
            store(r->ecu_id, mode, has_id ? r->data[1] : 0, &r->data[1], r->len - 1);
        }
    }
    return n;
}

static bool bit_set(const uint8_t bitmap[32], int id)
{
    unsigned k = id - 1u;
    return bitmap[k / 8] & (0x80u >> (k % 8));
}

// Request for `id` in `mode`; Mode 02 also needs the freeze frame number.
static size_t make_request(uint8_t req[3], uint8_t mode, uint8_t id)
{
    req[0] = mode;
    req[1] = id;
    req[2] = 0x00;
    return mode == 0x02 ? 3 : 2;
}

// Reads the "supported IDs" bitmaps a service exposes at 0x00, 0x20, ...
// (Mode 01/02 PIDs, Mode 06 MIDs, Mode 09 info types), OR-ing every ECU's.
static void read_supported(uint8_t mode, uint8_t bitmap[32])
{
    size_t off = mode == 0x02 ? 3 : 2;   // SID, ID (and frame number) precede the bitmap
    memset(bitmap, 0, 32);
    for (int base = 0x00; base <= 0xE0; base += 0x20) {
        if (base != 0x00 && !bit_set(bitmap, base)) {
            break;
        }
        uint8_t req[3];
        int n = query(req, make_request(req, mode, base));
        for (int i = 0; i < n; i++) {
            const obd2_reply_t *r = &s_replies[i];
            if (r->data[1] == base && r->len >= off + 4) {
                for (int j = 0; j < 4; j++) {
                    bitmap[base / 8 + j] |= r->data[off + j];
                }
            }
        }
    }
}

// Reads every supported ID in `bitmap` except the bitmap IDs themselves.
static void read_all(uint8_t mode, const uint8_t bitmap[32])
{
    for (int id = 0x01; id <= 0xFF; id++) {
        if (id % 0x20 != 0 && bit_set(bitmap, id)) {
            uint8_t req[3];
            query(req, make_request(req, mode, id));
        }
    }
}

static void read_dtcs(void)
{
    static const uint8_t services[] = {0x03, 0x07, 0x0A};   // stored, pending, permanent
    for (int i = 0; i < sizeof(services); i++) {
        query(&services[i], 1);
    }
}

static void read_freeze_frame(void)
{
    static uint8_t bitmap[32];
    const uint8_t req[] = {0x02, 0x02, 0x00};   // PID 02: the DTC that stored the frame
    int n = query(req, sizeof(req));
    for (int i = 0; i < n; i++) {
        const obd2_reply_t *r = &s_replies[i];
        if (r->len >= 5 && (r->data[3] || r->data[4])) {   // 42 02 frame DTC_hi DTC_lo
            read_supported(0x02, bitmap);
            read_all(0x02, bitmap);
            return;
        }
    }
}

static void explorer_task(void *arg)
{
    static uint8_t mode1[32], mode6[32], mode9[32];
    int64_t next_info = 0, next_dtc = 0, next_slow = 0;
    int pid = 0x100;   // past the end: start by reading the bitmaps

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(LOOP_DELAY_MS));

        fuel_status_t fs;
        fuel_get_status(&fs);
        if (!fs.connected) {
            next_info = next_dtc = next_slow = 0;   // re-read everything once the ECU is back
            pid = 0x100;
            continue;
        }
        if (!viewer_present()) {
            continue;
        }

        int64_t now = esp_timer_get_time();
        if (now >= next_dtc) {
            next_dtc = now + DTC_PERIOD_US;
            read_dtcs();
        } else if (now >= next_info) {
            next_info = now + INFO_PERIOD_US;
            read_supported(0x09, mode9);
            read_all(0x09, mode9);
        } else if (now >= next_slow) {
            next_slow = now + SLOW_PERIOD_US;
            read_freeze_frame();
            read_supported(0x06, mode6);
            read_all(0x06, mode6);
        } else if (pid > 0xFF) {
            read_supported(0x01, mode1);   // live data: refresh the bitmaps, then sweep
            pid = 0x01;
        } else {
            while (pid <= 0xFF && (pid % 0x20 == 0 || !bit_set(mode1, pid))) {
                pid++;
            }
            if (pid <= 0xFF) {
                uint8_t req[3];
                query(req, make_request(req, 0x01, pid++));
            }
        }
    }
}

esp_err_t obd_all_start(void)
{
    s_entries = heap_caps_calloc(MAX_ENTRIES, sizeof(obd_all_entry_t), MALLOC_CAP_SPIRAM);
    s_store_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_entries && s_store_lock, ESP_ERR_NO_MEM, TAG, "no memory");
    ESP_RETURN_ON_FALSE(xTaskCreate(explorer_task, "obd_all", 4096, NULL, 1, NULL) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "create task");
    return ESP_OK;
}
