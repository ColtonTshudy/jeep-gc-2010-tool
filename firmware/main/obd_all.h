// Collects every read-only OBD-II service the car answers, as raw replies, for
// the phone page's "All data" tab (which decodes them):
//   Mode 01 live data (all supported PIDs)      Mode 02 freeze frame
//   Modes 03/07/0A stored/pending/permanent DTCs Mode 06 monitor test results
//   Mode 09 vehicle info (VIN, ECU names, calibration IDs)
// Modes 04 (clear DTCs) and 08 (actuator control) are never sent.
// It only polls while the page is being viewed (see obd_all_note_viewer()).
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "obd2.h"

typedef struct {
    uint16_t ecu;       // CAN ID the ECU answered on
    uint8_t mode;       // request service (0x01, 0x02, 0x03, ...)
    uint8_t id;         // PID / MID / info type; 0 for the DTC services
    uint8_t len;
    int64_t time_us;    // when it was last received (esp_timer)
    uint8_t data[OBD2_MAX_PAYLOAD];   // reply after the response service byte
} obd_all_entry_t;

esp_err_t obd_all_start(void);

// Call whenever the page asks for data; polling stops ~5 s after the last call.
void obd_all_note_viewer(void);

// Copies entry `index` (0, 1, ...); false once past the last entry.
bool obd_all_get(int index, obd_all_entry_t *out);
