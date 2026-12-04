// Minimal OBD-II (SAE J1979) client over CAN (ISO 15765-4, 11-bit IDs).
//
// Sends functional requests to 0x7DF and collects the replies ECUs send on
// 0x7E8-0x7EF, including multi-frame (ISO-TP) replies such as the VIN.
// All functions are thread-safe; requests from different tasks are serialized.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "hal/gpio_types.h"

#ifdef __cplusplus
extern "C" {
#endif

// Largest data payload of a Mode 01 single-frame reply (bytes A..E).
#define OBD2_PID_DATA_MAX 5

// Longest reply payload kept by obd2_request(); longer replies are truncated.
#define OBD2_MAX_PAYLOAD 128

typedef struct {
    gpio_num_t tx_gpio;
    gpio_num_t rx_gpio;
    uint32_t bitrate;   // ISO 15765-4 allows 500000 or 250000
} obd2_config_t;

typedef struct {
    uint16_t ecu_id;                  // CAN ID the ECU answered on (0x7E8-0x7EF)
    uint16_t len;                     // payload length, from the response service byte on
    uint8_t data[OBD2_MAX_PAYLOAD];   // e.g. 0x41 0x0C A B for an RPM reply
} obd2_reply_t;

esp_err_t obd2_init(const obd2_config_t *cfg);

// Requests Mode 01 `pid` and waits up to `timeout_ms` for the first positive
// reply. On success copies the PID's data bytes into `data` and their count
// into `*len`. Returns ESP_ERR_TIMEOUT if no ECU answered, or
// ESP_ERR_NOT_SUPPORTED if an ECU rejected the request.
esp_err_t obd2_read_pid(uint8_t pid, uint8_t data[OBD2_PID_DATA_MAX], size_t *len, int timeout_ms);

// Sends `req` (service byte + up to 6 parameter bytes, e.g. {0x09, 0x02} for
// the VIN) and collects every ECU's positive reply for `timeout_ms`. Returns
// how many replies were stored in `replies`.
int obd2_request(const uint8_t *req, size_t req_len, obd2_reply_t *replies, int max_replies, int timeout_ms);

// Reads the supported-PID bitmaps (PIDs 0x00, 0x20, 0x40, ...) from every ECU
// that answers within `timeout_ms` per range. Returns ESP_ERR_TIMEOUT if none did.
esp_err_t obd2_scan_supported_pids(int timeout_ms);

// True if any ECU reported Mode 01 `pid` as supported in the last scan.
bool obd2_pid_supported(uint8_t pid);

#ifdef __cplusplus
}
#endif
