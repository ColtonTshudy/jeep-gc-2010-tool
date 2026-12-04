#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "sdkconfig.h"

#include "fuel.h"
#include "obd2.h"

// Mode 01 PIDs (SAE J1979) and their scaling.
#define PID_MAP         0x0B    // intake manifold pressure: kPa = A
#define PID_RPM         0x0C    // rpm = (256A + B) / 4
#define PID_SPEED       0x0D    // km/h = A
#define PID_IAT         0x0F    // intake air temp: deg C = A - 40
#define PID_MAF         0x10    // g/s = (256A + B) / 100
#define PID_FUEL_LEVEL  0x2F    // % = 100 * A / 255
#define PID_LAMBDA      0x44    // commanded equivalence ratio = (256A + B) / 32768
#define PID_FUEL_RATE   0x5E    // L/h = (256A + B) / 20

// US pump gas is E10.
#define AFR_STOICH      14.1f       // stoichiometric air/fuel mass ratio
#define FUEL_G_PER_GAL  2835.0f     // 0.749 kg/L
#define L_PER_GAL       3.78541f
#define KMH_TO_MPH      0.621371f
#define R_AIR           287.05f     // J/(kg K)

#define TANK_CAPACITY_GAL (CONFIG_FUEL_TANK_CAPACITY_DECIGAL / 10.0f)
#define DISPLACEMENT_L    (CONFIG_ENGINE_DISPLACEMENT_DECILITERS / 10.0f)
#define VOL_EFFICIENCY    (CONFIG_ENGINE_VOLUMETRIC_EFFICIENCY_PCT / 100.0f)

#define REPLY_TIMEOUT_MS  60        // J1979 ECUs must answer within 50 ms
#define SCAN_TIMEOUT_MS   100
#define RESCAN_PERIOD_US  5000000   // retry interval while no ECU answers
#define LOST_AFTER_FAILS  10        // consecutive failed cycles = ECU gone
#define TANK_PERIOD_US    2000000   // tank level changes slowly
#define AVG_TAU_S         300.0f    // fuel-rate average behind "time left"
#define TANK_TAU_S        60.0f     // smooths fuel slosh in the level sender
#define MAX_DT_S          2.0f      // don't integrate across long gaps

static const char *TAG = "fuel";

#define STATUS_INIT {                                         \
    .gal_per_min_avg = -1, .trip_mpg = -1, .tank_pct = -1,    \
    .tank_gal = -1, .minutes_left = -1, .range_mi = -1,       \
}

static fuel_status_t s_st = STATUS_INIT;          // owned by the polling task
static fuel_status_t s_published = STATUS_INIT;   // snapshot for other tasks
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static int64_t s_last_us, s_next_scan_us, s_next_tank_us;
static int s_fails;

void fuel_get_status(fuel_status_t *out)
{
    taskENTER_CRITICAL(&s_lock);
    *out = s_published;
    taskEXIT_CRITICAL(&s_lock);
}

const char *fuel_source_name(fuel_source_t src)
{
    switch (src) {
    case FUEL_SRC_FUEL_RATE:     return "fuel-rate PID";
    case FUEL_SRC_MAF:           return "MAF";
    case FUEL_SRC_SPEED_DENSITY: return "MAP/RPM/IAT estimate";
    default:                     return "none";
    }
}

// Reads a 1- or 2-byte PID as an unsigned integer (A, or 256A + B).
static bool read_pid(uint8_t pid, int bytes, uint32_t *val)
{
    uint8_t d[OBD2_PID_DATA_MAX];
    size_t n;
    if (obd2_read_pid(pid, d, &n, REPLY_TIMEOUT_MS) != ESP_OK || n < (size_t)bytes) {
        return false;
    }
    *val = bytes == 2 ? ((uint32_t)d[0] << 8) | d[1] : d[0];
    return true;
}

static float ema(float prev, float sample, float dt, float tau)
{
    return prev + (sample - prev) * dt / (tau + dt);
}

// Air/fuel ratio the ECU is targeting, as a multiple of stoichiometric.
static float commanded_lambda(void)
{
    uint32_t v;
    if (obd2_pid_supported(PID_LAMBDA) && read_pid(PID_LAMBDA, 2, &v)) {
        float lambda = v / 32768.0f;
        if (lambda > 0.5f && lambda < 2.0f) {
            return lambda;
        }
    }
    return 1.0f;
}

static float air_to_gal_per_min(float air_g_s)
{
    float fuel_g_s = air_g_s / (AFR_STOICH * commanded_lambda());
    return fuel_g_s * 60.0f / FUEL_G_PER_GAL;
}

// Instantaneous fuel flow in gal/min; false if the ECU didn't answer.
static bool read_fuel_flow(float *gpm)
{
    uint32_t v, map_kpa, rpm_x4, iat;

    switch (s_st.source) {
    case FUEL_SRC_FUEL_RATE:
        if (!read_pid(PID_FUEL_RATE, 2, &v)) {
            return false;
        }
        *gpm = v / 20.0f / L_PER_GAL / 60.0f;
        return true;

    case FUEL_SRC_MAF:
        if (!read_pid(PID_MAF, 2, &v)) {
            return false;
        }
        *gpm = air_to_gal_per_min(v / 100.0f);
        return true;

    case FUEL_SRC_SPEED_DENSITY: {
        if (!read_pid(PID_MAP, 1, &map_kpa) || !read_pid(PID_RPM, 2, &rpm_x4) || !read_pid(PID_IAT, 1, &iat)) {
            return false;
        }
        // Ideal gas law: each 2 crank revolutions draw displacement x VE of
        // manifold air, at mass = P V / (R T).
        float t_k = (float)iat - 40.0f + 273.15f;
        float kg_per_cycle = (map_kpa * 1000.0f) * (DISPLACEMENT_L / 1000.0f) * VOL_EFFICIENCY / (R_AIR * t_k);
        float cycles_per_s = (rpm_x4 / 4.0f) / 120.0f;
        *gpm = air_to_gal_per_min(kg_per_cycle * 1000.0f * cycles_per_s);
        return true;
    }

    default:
        return false;
    }
}

static fuel_source_t pick_source(void)
{
    if (obd2_pid_supported(PID_FUEL_RATE)) {
        return FUEL_SRC_FUEL_RATE;
    }
    if (obd2_pid_supported(PID_MAF)) {
        return FUEL_SRC_MAF;
    }
    if (obd2_pid_supported(PID_MAP) && obd2_pid_supported(PID_RPM) && obd2_pid_supported(PID_IAT)) {
        return FUEL_SRC_SPEED_DENSITY;
    }
    return FUEL_SRC_NONE;
}

static void connect(int64_t now)
{
    if (now < s_next_scan_us) {
        return;
    }
    s_next_scan_us = now + RESCAN_PERIOD_US;
    if (obd2_scan_supported_pids(SCAN_TIMEOUT_MS) != ESP_OK) {
        return;   // ignition off, not wired up, or wrong bitrate
    }
    s_st.source = pick_source();
    if (s_st.source == FUEL_SRC_NONE) {
        ESP_LOGE(TAG, "ECU supports none of the PIDs needed to compute fuel flow");
        return;
    }
    ESP_LOGI(TAG, "ECU connected: fuel flow from %s, speed %s, tank level %s",
             fuel_source_name(s_st.source),
             obd2_pid_supported(PID_SPEED) ? "yes" : "NOT supported",
             obd2_pid_supported(PID_FUEL_LEVEL) ? "yes" : "NOT supported");
    s_st.connected = true;
    s_fails = 0;
    s_last_us = now;
    s_next_tank_us = now;
}

static void update(void)
{
    int64_t now = esp_timer_get_time();

    if (!s_st.connected) {
        connect(now);
        return;
    }

    float gpm;
    if (!read_fuel_flow(&gpm)) {
        if (++s_fails >= LOST_AFTER_FAILS) {
            ESP_LOGW(TAG, "ECU stopped answering (ignition off?)");
            s_st.connected = false;
            s_st.source = FUEL_SRC_NONE;
            s_next_scan_us = now + RESCAN_PERIOD_US;
        }
        return;
    }
    s_fails = 0;

    uint32_t v;
    float mph = 0;
    if (obd2_pid_supported(PID_SPEED) && read_pid(PID_SPEED, 1, &v)) {
        mph = v * KMH_TO_MPH;
    }

    if (now >= s_next_tank_us && obd2_pid_supported(PID_FUEL_LEVEL) && read_pid(PID_FUEL_LEVEL, 1, &v)) {
        s_next_tank_us = now + TANK_PERIOD_US;
        float pct = v * 100.0f / 255.0f;
        s_st.tank_pct = s_st.tank_pct < 0 ? pct : ema(s_st.tank_pct, pct, TANK_PERIOD_US / 1e6f, TANK_TAU_S);
    }

    float dt = (now - s_last_us) / 1e6f;
    s_last_us = now;
    if (dt > MAX_DT_S) {
        dt = MAX_DT_S;
    }

    s_st.gal_per_min = gpm;
    s_st.gal_per_min_avg = s_st.gal_per_min_avg < 0 ? gpm : ema(s_st.gal_per_min_avg, gpm, dt, AVG_TAU_S);
    s_st.used_gal += gpm * dt / 60.0f;
    s_st.trip_mi += mph * dt / 3600.0f;
    s_st.mph = mph;
    s_st.mpg = gpm > 0 ? mph / (gpm * 60.0f) : 0;
    s_st.trip_mpg = s_st.used_gal > 0.01f ? s_st.trip_mi / s_st.used_gal : -1;

    if (s_st.tank_pct >= 0) {
        s_st.tank_gal = s_st.tank_pct / 100.0f * TANK_CAPACITY_GAL;
        s_st.minutes_left = s_st.gal_per_min_avg > 1e-4f ? s_st.tank_gal / s_st.gal_per_min_avg : -1;
        s_st.range_mi = (s_st.trip_mpg > 0 && s_st.trip_mi > 1.0f) ? s_st.tank_gal * s_st.trip_mpg : -1;
    }
}

void fuel_update(void)
{
    update();
    taskENTER_CRITICAL(&s_lock);
    s_published = s_st;
    taskEXIT_CRITICAL(&s_lock);
}
