#include <inttypes.h>
#include <string.h>

#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_twai.h"
#include "esp_twai_onchip.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

#include "obd2.h"

#define OBD2_REQUEST_ID     0x7DF   // functional (broadcast) request
#define OBD2_RESPONSE_ID    0x7E8   // ECU n answers on 0x7E8 + n...
#define OBD2_RESPONSE_MASK  0x7F8   // ...so match the top 8 ID bits only
#define OBD2_PHYS_OFFSET    8       // ...and listens on 0x7E0 + n
#define OBD2_MAX_ECUS       8
#define OBD2_NEGATIVE       0x7F
#define NRC_PENDING         0x78    // "response pending": the real reply follows later
#define RX_QUEUE_LEN        32
#define MULTIFRAME_GRACE_US 200000  // keep listening this long after a first frame
#define PENDING_GRACE_US    1000000 // ...or after a "response pending"

typedef struct {
    uint32_t id;
    uint8_t len;
    uint8_t data[TWAI_FRAME_MAX_LEN];
} rx_msg_t;

// Reassembly state for one ECU's multi-frame (ISO-TP) reply.
typedef struct {
    bool active;
    uint8_t next_sn;    // expected consecutive-frame sequence number
    uint16_t total;     // payload length announced in the first frame
    uint16_t received;  // bytes received so far (may exceed what fits in buf)
    uint8_t buf[OBD2_MAX_PAYLOAD];
} isotp_rx_t;

// Called with each complete reply payload; returns true to stop listening.
typedef bool (*reply_fn_t)(uint16_t ecu_id, const uint8_t *p, size_t n, void *ctx);

static const char *TAG = "obd2";

static twai_node_handle_t s_node;
static QueueHandle_t s_rx_queue;
static SemaphoreHandle_t s_lock;            // one request on the bus at a time
static isotp_rx_t s_isotp[OBD2_MAX_ECUS];

// Bit (7 - k % 8) of byte k / 8 is set when PID k + 1 is supported.
static uint8_t s_supported[32];

// The driver transmits straight from these frames and buffers (no copy), so
// each must stay untouched until its transmission has finished.
static uint8_t s_req_buf[TWAI_FRAME_MAX_LEN];
static uint8_t s_fc_buf[TWAI_FRAME_MAX_LEN];
static twai_frame_t s_req_frame = {
    .header.id = OBD2_REQUEST_ID,
    .buffer = s_req_buf,
    .buffer_len = sizeof(s_req_buf),
};
static twai_frame_t s_fc_frame = {
    .buffer = s_fc_buf,
    .buffer_len = sizeof(s_fc_buf),
};

static bool IRAM_ATTR on_rx_done(twai_node_handle_t node, const twai_rx_done_event_data_t *edata, void *ctx)
{
    rx_msg_t msg;
    twai_frame_t frame = {.buffer = msg.data, .buffer_len = sizeof(msg.data)};
    BaseType_t woken = pdFALSE;

    if (twai_node_receive_from_isr(node, &frame) == ESP_OK && !frame.header.ide && !frame.header.rtr) {
        msg.id = frame.header.id;
        msg.len = frame.header.dlc > TWAI_FRAME_MAX_LEN ? TWAI_FRAME_MAX_LEN : frame.header.dlc;
        xQueueSendFromISR(s_rx_queue, &msg, &woken);
    }
    return woken == pdTRUE;
}

esp_err_t obd2_init(const obd2_config_t *cfg)
{
    s_rx_queue = xQueueCreate(RX_QUEUE_LEN, sizeof(rx_msg_t));
    s_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_rx_queue && s_lock, ESP_ERR_NO_MEM, TAG, "no memory");

    twai_onchip_node_config_t node_cfg = {
        .io_cfg = {
            .tx = cfg->tx_gpio,
            .rx = cfg->rx_gpio,
            .quanta_clk_out = GPIO_NUM_NC,
            .bus_off_indicator = GPIO_NUM_NC,
        },
        .bit_timing.bitrate = cfg->bitrate,
        // Single-shot: a frame that fails (no ACK, wrong bitrate) is not
        // re-sent by hardware, so a misconfigured node can't flood the bus.
        .fail_retry_cnt = 0,
        .tx_queue_depth = 2,   // request + flow control
    };
    ESP_RETURN_ON_ERROR(twai_new_node_onchip(&node_cfg, &s_node), TAG, "create TWAI node");

    twai_mask_filter_config_t filter = {
        .id = OBD2_RESPONSE_ID,
        .mask = OBD2_RESPONSE_MASK,
        .is_ext = false,
    };
    ESP_RETURN_ON_ERROR(twai_node_config_mask_filter(s_node, 0, &filter), TAG, "set RX filter");

    twai_event_callbacks_t cbs = {.on_rx_done = on_rx_done};
    ESP_RETURN_ON_ERROR(twai_node_register_event_callbacks(s_node, &cbs, NULL), TAG, "register callbacks");
    ESP_RETURN_ON_ERROR(twai_node_enable(s_node), TAG, "enable TWAI node");

    ESP_LOGI(TAG, "CAN up at %" PRIu32 " kbit/s (TX GPIO%d, RX GPIO%d)",
             cfg->bitrate / 1000, cfg->tx_gpio, cfg->rx_gpio);
    return ESP_OK;
}

static esp_err_t transmit(twai_frame_t *frame)
{
    esp_err_t err = twai_node_transmit(s_node, frame, 20);
    if (err == ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "bus-off, starting recovery");
        twai_node_recover(s_node);
    }
    return err;
}

// Tells the ECU that sent a first frame to send the rest: all frames, no gap.
static void send_flow_control(uint32_t ecu_id)
{
    twai_node_transmit_wait_all_done(s_node, 50);   // s_fc_buf may still be in use
    memset(s_fc_buf, 0x00, sizeof(s_fc_buf));
    s_fc_buf[0] = 0x30;
    s_fc_frame.header.id = ecu_id - OBD2_PHYS_OFFSET;
    transmit(&s_fc_frame);
}

// Waits for the next frame until `deadline_us`; false once the deadline passes.
static bool next_frame(rx_msg_t *m, int64_t deadline_us)
{
    int64_t left_us = deadline_us - esp_timer_get_time();
    return left_us > 0 && xQueueReceive(s_rx_queue, m, pdMS_TO_TICKS(left_us / 1000) + 1) == pdTRUE;
}

// Sends `req` as a single-frame request, then reassembles replies from every
// ECU and passes each complete one to `on_reply`. Caller holds s_lock.
static void transact(const uint8_t *req, size_t req_len, int timeout_ms, reply_fn_t on_reply, void *ctx)
{
    twai_node_transmit_wait_all_done(s_node, 50);   // s_req_buf may still be in use
    memset(s_req_buf, 0x00, sizeof(s_req_buf));     // pad to 8 bytes, as ELM327 does
    s_req_buf[0] = req_len;                         // ISO-TP single frame
    memcpy(&s_req_buf[1], req, req_len);

    memset(s_isotp, 0, sizeof(s_isotp));
    xQueueReset(s_rx_queue);                        // drop stale replies
    if (transmit(&s_req_frame) != ESP_OK) {
        return;
    }

    int64_t deadline = esp_timer_get_time() + timeout_ms * 1000LL;
    rx_msg_t m;
    while (next_frame(&m, deadline)) {
        uint32_t slot = m.id - OBD2_RESPONSE_ID;
        if (slot >= OBD2_MAX_ECUS || m.len < 2) {
            continue;
        }
        isotp_rx_t *r = &s_isotp[slot];

        switch (m.data[0] >> 4) {
        case 0x0: {   // single frame
            uint8_t n = m.data[0] & 0x0F;
            if (n == 0 || n >= m.len) {
                break;
            }
            const uint8_t *p = &m.data[1];
            if (n >= 3 && p[0] == OBD2_NEGATIVE && p[2] == NRC_PENDING) {
                int64_t later = esp_timer_get_time() + PENDING_GRACE_US;
                deadline = later > deadline ? later : deadline;
            } else if (on_reply(m.id, p, n, ctx)) {
                return;
            }
            break;
        }
        case 0x1: {   // first frame of a multi-frame reply
            if (m.len < 8) {
                break;
            }
            r->active = true;
            r->total = ((m.data[0] & 0x0F) << 8) | m.data[1];
            r->received = 6;
            memcpy(r->buf, &m.data[2], 6);
            r->next_sn = 1;
            send_flow_control(m.id);
            int64_t later = esp_timer_get_time() + MULTIFRAME_GRACE_US;
            deadline = later > deadline ? later : deadline;
            break;
        }
        case 0x2:     // consecutive frame
            if (!r->active) {
                break;
            }
            if ((m.data[0] & 0x0F) != r->next_sn) {
                r->active = false;   // lost a frame; drop this reply
                break;
            }
            r->next_sn = (r->next_sn + 1) & 0x0F;
            for (int i = 1; i < m.len && r->received < r->total; i++, r->received++) {
                if (r->received < OBD2_MAX_PAYLOAD) {
                    r->buf[r->received] = m.data[i];
                }
            }
            if (r->received >= r->total) {
                r->active = false;
                size_t n = r->total < OBD2_MAX_PAYLOAD ? r->total : OBD2_MAX_PAYLOAD;
                if (on_reply(m.id, r->buf, n, ctx)) {
                    return;
                }
            }
            break;
        default:
            break;
        }
    }
}

typedef struct {
    uint8_t pid;
    uint8_t *data;
    size_t *len;
    bool ok;
    bool negative;
} pid_ctx_t;

static bool on_pid_reply(uint16_t ecu_id, const uint8_t *p, size_t n, void *arg)
{
    pid_ctx_t *c = arg;
    if (n >= 2 && p[0] == OBD2_NEGATIVE && p[1] == 0x01) {
        c->negative = true;
        return false;
    }
    if (n < 2 || p[0] != 0x41 || p[1] != c->pid) {
        return false;
    }
    *c->len = n - 2 < OBD2_PID_DATA_MAX ? n - 2 : OBD2_PID_DATA_MAX;
    memcpy(c->data, &p[2], *c->len);
    c->ok = true;
    return true;   // first answer is enough
}

esp_err_t obd2_read_pid(uint8_t pid, uint8_t data[OBD2_PID_DATA_MAX], size_t *len, int timeout_ms)
{
    const uint8_t req[] = {0x01, pid};
    pid_ctx_t c = {.pid = pid, .data = data, .len = len};

    xSemaphoreTake(s_lock, portMAX_DELAY);
    transact(req, sizeof(req), timeout_ms, on_pid_reply, &c);
    xSemaphoreGive(s_lock);

    if (c.ok) {
        return ESP_OK;
    }
    return c.negative ? ESP_ERR_NOT_SUPPORTED : ESP_ERR_TIMEOUT;
}

typedef struct {
    uint8_t sid;
    obd2_reply_t *out;
    int max;
    int count;
} collect_ctx_t;

static bool on_collect_reply(uint16_t ecu_id, const uint8_t *p, size_t n, void *arg)
{
    collect_ctx_t *c = arg;
    if (p[0] == c->sid + 0x40 && c->count < c->max) {
        obd2_reply_t *r = &c->out[c->count++];
        r->ecu_id = ecu_id;
        r->len = n;
        memcpy(r->data, p, n);
    }
    return false;   // keep listening for other ECUs
}

int obd2_request(const uint8_t *req, size_t req_len, obd2_reply_t *replies, int max_replies, int timeout_ms)
{
    if (req_len < 1 || req_len > 7) {
        return 0;
    }
    collect_ctx_t c = {.sid = req[0], .out = replies, .max = max_replies};

    xSemaphoreTake(s_lock, portMAX_DELAY);
    transact(req, req_len, timeout_ms, on_collect_reply, &c);
    xSemaphoreGive(s_lock);
    return c.count;
}

typedef struct {
    uint8_t base;
    bool any;
} bitmap_ctx_t;

static bool on_bitmap_reply(uint16_t ecu_id, const uint8_t *p, size_t n, void *arg)
{
    bitmap_ctx_t *c = arg;
    if (n >= 6 && p[0] == 0x41 && p[1] == c->base) {
        for (int i = 0; i < 4; i++) {
            s_supported[c->base / 8 + i] |= p[2 + i];   // OR every ECU's bitmap
        }
        c->any = true;
    }
    return false;
}

esp_err_t obd2_scan_supported_pids(int timeout_ms)
{
    bool any = false;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    memset(s_supported, 0, sizeof(s_supported));
    // PID 0x00 lists PIDs 0x01-0x20; each range's last PID (0x20, 0x40, ...)
    // says whether the next range exists.
    for (int base = 0x00; base <= 0xE0; base += 0x20) {
        if (base != 0x00 && !obd2_pid_supported(base)) {
            break;
        }
        const uint8_t req[] = {0x01, base};
        bitmap_ctx_t c = {.base = base};
        transact(req, sizeof(req), timeout_ms, on_bitmap_reply, &c);
        if (!c.any) {
            break;
        }
        any = true;
    }
    xSemaphoreGive(s_lock);
    return any ? ESP_OK : ESP_ERR_TIMEOUT;
}

bool obd2_pid_supported(uint8_t pid)
{
    if (pid == 0x00) {
        return true;
    }
    unsigned k = pid - 1u;
    return s_supported[k / 8] & (0x80u >> (k % 8));
}
