// Fuel flow, tank level and time-remaining estimates from OBD-II data.
#pragma once

#include <stdbool.h>

typedef enum {
    FUEL_SRC_NONE,            // no ECU connection yet
    FUEL_SRC_FUEL_RATE,       // PID 0x5E: ECU-reported fuel rate (most accurate)
    FUEL_SRC_MAF,             // PID 0x10: mass airflow / air-fuel ratio
    FUEL_SRC_SPEED_DENSITY,   // PIDs 0x0B/0x0C/0x0F: airflow estimated from MAP, RPM, IAT
} fuel_source_t;

// Values that aren't known yet are negative.
typedef struct {
    bool connected;           // an ECU is answering
    fuel_source_t source;
    float gal_per_min;        // instantaneous fuel flow
    float gal_per_min_avg;    // ~5-minute average; drives the time-left estimate
    float mph;
    float mpg;                // instantaneous (0 when stopped)
    float trip_mpg;           // since power-up
    float tank_pct;           // smoothed tank level
    float tank_gal;
    float minutes_left;       // tank_gal / gal_per_min_avg
    float range_mi;           // tank_gal * trip_mpg
    float used_gal;           // fuel used since power-up (compare against fill-ups)
    float trip_mi;
} fuel_status_t;

// Runs one polling cycle: a handful of OBD-II requests, ~10-250 ms. Call it
// repeatedly from a single task after obd2_init().
void fuel_update(void);

// Copies the latest status. Safe to call from any task.
void fuel_get_status(fuel_status_t *out);

const char *fuel_source_name(fuel_source_t src);
