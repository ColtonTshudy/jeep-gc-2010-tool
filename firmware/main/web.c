#include <stdio.h>
#include <string.h>

#include "esp_check.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

#include "fuel.h"
#include "obd_all.h"
#include "web.h"

#define MAX_PHONES 4

static const char *TAG = "web";

// Files embedded by main/CMakeLists.txt (EMBED_FILES)
#define EMBEDDED(sym) \
    extern const char sym##_start[] asm("_binary_" #sym "_start"); \
    extern const char sym##_end[] asm("_binary_" #sym "_end");
EMBEDDED(index_html)
EMBEDDED(manifest_webmanifest)
EMBEDDED(sw_js)
EMBEDDED(icon_192_png)
EMBEDDED(icon_512_png)

typedef struct {
    const char *start;
    const char *end;
    const char *type;
} static_file_t;

static const static_file_t s_index = {index_html_start, index_html_end, "text/html; charset=utf-8"};
static const static_file_t s_manifest = {manifest_webmanifest_start, manifest_webmanifest_end, "application/manifest+json"};
static const static_file_t s_sw = {sw_js_start, sw_js_end, "text/javascript"};
static const static_file_t s_icon192 = {icon_192_png_start, icon_192_png_end, "image/png"};
static const static_file_t s_icon512 = {icon_512_png_start, icon_512_png_end, "image/png"};

static void on_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (id == WIFI_EVENT_AP_STACONNECTED) {
        ESP_LOGI(TAG, "device joined the Wi-Fi");
    } else if (id == WIFI_EVENT_AP_STADISCONNECTED) {
        ESP_LOGI(TAG, "device left the Wi-Fi");
    }
}

static esp_err_t start_wifi_ap(void)
{
    size_t pw_len = strlen(CONFIG_WIFI_AP_PASSWORD);
    ESP_RETURN_ON_FALSE(pw_len >= 8 && pw_len <= 63, ESP_ERR_INVALID_ARG, TAG,
                        "Wi-Fi password must be 8-63 characters (menuconfig > Jeep GC tool)");

    esp_err_t err = nvs_flash_init();   // the Wi-Fi driver keeps calibration data in NVS
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_RETURN_ON_ERROR(nvs_flash_erase(), TAG, "erase NVS");
        err = nvs_flash_init();
    }
    ESP_RETURN_ON_ERROR(err, TAG, "init NVS");

    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "init netif");
    ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG, "create event loop");
    esp_netif_t *netif = esp_netif_create_default_wifi_ap();

    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init_cfg), TAG, "init Wi-Fi");
    ESP_RETURN_ON_ERROR(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi_event, NULL, NULL),
                        TAG, "register Wi-Fi events");

    wifi_config_t cfg = {
        .ap = {
            .ssid = CONFIG_WIFI_AP_SSID,
            .ssid_len = strlen(CONFIG_WIFI_AP_SSID),
            .password = CONFIG_WIFI_AP_PASSWORD,
            .channel = CONFIG_WIFI_AP_CHANNEL,
            .max_connection = MAX_PHONES,
            .authmode = WIFI_AUTH_WPA2_PSK,
        },
    };
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_AP), TAG, "set AP mode");
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_AP, &cfg), TAG, "configure AP");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "start Wi-Fi");

    esp_netif_ip_info_t ip;
    esp_netif_get_ip_info(netif, &ip);
    ESP_LOGI(TAG, "Wi-Fi \"%s\" is up; open http://" IPSTR " on your phone", CONFIG_WIFI_AP_SSID, IP2STR(&ip.ip));
    return ESP_OK;
}

static esp_err_t static_get(httpd_req_t *req)
{
    const static_file_t *f = req->user_ctx;
    httpd_resp_set_type(req, f->type);
    // Always revalidate, so a firmware update replaces the cached app.
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    return httpd_resp_send(req, f->start, f->end - f->start);
}

// Appends "key":value, writing null for unknown (negative) values.
static void json_num(char **p, const char *end, const char *key, float value, int decimals)
{
    int n = value < 0 ? snprintf(*p, end - *p, "\"%s\":null,", key)
                      : snprintf(*p, end - *p, "\"%s\":%.*f,", key, decimals, value);
    if (n > 0 && n < end - *p) {
        *p += n;
    }
}

static esp_err_t status_get(httpd_req_t *req)
{
    fuel_status_t s;
    fuel_get_status(&s);

    char json[640];
    char *p = json;
    const char *end = json + sizeof(json);
    p += snprintf(p, end - p, "{\"connected\":%s,\"source\":\"%s\",",
                  s.connected ? "true" : "false", fuel_source_name(s.source));
    json_num(&p, end, "gal_per_min", s.gal_per_min, 4);
    json_num(&p, end, "gal_per_min_avg", s.gal_per_min_avg, 4);
    json_num(&p, end, "mph", s.mph, 1);
    json_num(&p, end, "mpg", s.mpg, 1);
    json_num(&p, end, "trip_mpg", s.trip_mpg, 1);
    json_num(&p, end, "tank_pct", s.tank_pct, 1);
    json_num(&p, end, "tank_gal", s.tank_gal, 2);
    json_num(&p, end, "tank_capacity_gal", CONFIG_FUEL_TANK_CAPACITY_DECIGAL / 10.0f, 1);
    json_num(&p, end, "minutes_left", s.minutes_left, 0);
    json_num(&p, end, "range_mi", s.range_mi, 0);
    json_num(&p, end, "used_gal", s.used_gal, 3);
    json_num(&p, end, "trip_mi", s.trip_mi, 2);
    p[-1] = '}';   // replace the trailing comma

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, json, p - json);
}

// Buffers JSON text and sends it as HTTP chunks. The server runs one handler
// at a time, so a single static instance is safe.
static struct {
    httpd_req_t *req;
    size_t n;
    char buf[1024];
} s_out;

static void out_flush(void)
{
    if (s_out.n) {
        httpd_resp_send_chunk(s_out.req, s_out.buf, s_out.n);
        s_out.n = 0;
    }
}

static void out_reserve(size_t len)
{
    if (s_out.n + len > sizeof(s_out.buf)) {
        out_flush();
    }
}

// Raw replies for the "All data" tab; the page decodes them. One entry looks
// like {"e":2024,"m":1,"i":12,"a":350,"d":"0C1E0E"}: ECU CAN ID, service, ID
// (PID/MID/info type), age in ms, and the reply bytes after the service byte.
static esp_err_t all_get(httpd_req_t *req)
{
    obd_all_note_viewer();
    fuel_status_t s;
    fuel_get_status(&s);

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    s_out.req = req;
    s_out.n = 0;
    s_out.n += snprintf(s_out.buf, sizeof(s_out.buf), "{\"connected\":%s,\"entries\":[",
                        s.connected ? "true" : "false");

    static obd_all_entry_t e;
    int64_t now = esp_timer_get_time();
    for (int i = 0; obd_all_get(i, &e); i++) {
        out_reserve(64 + 2 * e.len);
        s_out.n += snprintf(&s_out.buf[s_out.n], sizeof(s_out.buf) - s_out.n,
                            "%s{\"e\":%u,\"m\":%u,\"i\":%u,\"a\":%lu,\"d\":\"",
                            i ? "," : "", e.ecu, e.mode, e.id, (unsigned long)((now - e.time_us) / 1000));
        for (int j = 0; j < e.len; j++) {
            s_out.n += snprintf(&s_out.buf[s_out.n], 3, "%02X", e.data[j]);
        }
        s_out.buf[s_out.n++] = '"';
        s_out.buf[s_out.n++] = '}';
    }
    out_reserve(2);
    s_out.buf[s_out.n++] = ']';
    s_out.buf[s_out.n++] = '}';
    out_flush();
    return httpd_resp_send_chunk(req, NULL, 0);
}

static esp_err_t no_content(httpd_req_t *req)
{
    httpd_resp_set_status(req, "204 No Content");
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t start_http_server(void)
{
    static const httpd_uri_t routes[] = {
        {.uri = "/", .method = HTTP_GET, .handler = static_get, .user_ctx = (void *)&s_index},
        {.uri = "/manifest.webmanifest", .method = HTTP_GET, .handler = static_get, .user_ctx = (void *)&s_manifest},
        {.uri = "/sw.js", .method = HTTP_GET, .handler = static_get, .user_ctx = (void *)&s_sw},
        {.uri = "/icon-192.png", .method = HTTP_GET, .handler = static_get, .user_ctx = (void *)&s_icon192},
        {.uri = "/icon-512.png", .method = HTTP_GET, .handler = static_get, .user_ctx = (void *)&s_icon512},
        {.uri = "/api/status", .method = HTTP_GET, .handler = status_get},
        {.uri = "/api/all", .method = HTTP_GET, .handler = all_get},
        {.uri = "/favicon.ico", .method = HTTP_GET, .handler = no_content},
    };
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    httpd_handle_t server;
    ESP_RETURN_ON_ERROR(httpd_start(&server, &cfg), TAG, "start HTTP server");
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
        ESP_RETURN_ON_ERROR(httpd_register_uri_handler(server, &routes[i]), TAG, "register %s", routes[i].uri);
    }
    return ESP_OK;
}

esp_err_t web_start(void)
{
    ESP_RETURN_ON_ERROR(start_wifi_ap(), TAG, "Wi-Fi");
    return start_http_server();
}
