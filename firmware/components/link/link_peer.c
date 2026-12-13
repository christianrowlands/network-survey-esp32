// Per-connection state of the link task: the peer table, the GATT events
// that change it, Control requests and their responses, and which
// connection receives Records and Raw. Link task only.

#include <string.h>

#include "esp_log.h"
#include "gatt_server.h"
#include "host/ble_hs.h"
#include "link_frame.h"
#include "link_internal.h"
#include "pb_encode.h"

static const char *TAG = "link";

// A Control indication without a confirmation event for this long is
// considered lost (the ATT timeout is 30 s).
#define INDICATE_TIMEOUT_MS 35000

link_peer_t link_peers[LINK_MAX_PEERS];

static link_peer_t *find_peer(uint16_t conn)
{
    for (int i = 0; i < LINK_MAX_PEERS; i++) {
        if (link_peers[i].in_use && link_peers[i].conn == conn) {
            return &link_peers[i];
        }
    }
    return NULL;
}

// The connection that receives Records and Raw: the one with acked delivery
// if it is subscribed, else the first one past a compatible Hello that is.
// Records never go to another connection while one holds an acked session:
// a protocol 1.0 connection would take records out of the ring that the
// acked phone has not acknowledged (link_stream_build).
link_peer_t *link_peer_data(gatt_chr_t chr)
{
    link_peer_t *first = NULL;
    bool acked_elsewhere = false;
    for (int i = 0; i < LINK_MAX_PEERS; i++) {
        link_peer_t *p = &link_peers[i];
        if (!p->in_use) {
            continue;
        }
        bool acked = link_sink_session_acked(p->conn);
        if (p->hello_ok && p->subscribed[chr]) {
            if (acked) {
                return p;
            }
            first = first != NULL ? first : p;
        } else if (acked) {
            acked_elsewhere = true;
        }
    }
    return chr == GATT_CHR_RECORDS && acked_elsewhere ? NULL : first;
}

// A connection the link task learns of (CONNECTED, or a SUBSCRIBED whose
// CONNECTED was lost). A reused entry for this handle starts afresh too.
static link_peer_t *add_peer(uint16_t conn)
{
    link_peer_t *p = find_peer(conn);
    for (int i = 0; i < LINK_MAX_PEERS && p == NULL; i++) {
        if (!link_peers[i].in_use) {
            p = &link_peers[i];
        }
    }
    if (p != NULL) {
        memset(p, 0, sizeof(*p));
        p->in_use = true;
        p->conn = conn;
    }
    return p;
}

// conn went away (DISCONNECTED, or link_peer_check found it gone). Idempotent.
static void peer_gone(uint16_t conn)
{
    link_peer_t *p = find_peer(conn);
    if (p != NULL) {
        p->in_use = false;
    }
    link_sink_session_end(conn);
    link_send_unstamp(conn, GATT_CHR_COUNT);
    link_conn_on_disconnect(conn);
}

// Once a second: repairs what a lost DISCONNECTED (or a host reset, which
// reports no disconnects) left behind. The GATT server's link table gets a
// connection before CONNECTED is posted and loses it before DISCONNECTED is,
// so a peer missing from it is gone, even if its DISCONNECTED is still
// queued (handling that one again changes nothing).
void link_peer_check(void)
{
    for (int i = 0; i < LINK_MAX_PEERS; i++) {
        gatt_conn_params_t params;
        if (link_peers[i].in_use && !gatt_server_conn_params(link_peers[i].conn, &params)) {
            ESP_LOGW(TAG, "connection %u is gone without a disconnect event", (unsigned)link_peers[i].conn);
            peer_gone(link_peers[i].conn);
        }
    }
}

void link_peer_event(const struct link_event *ev)
{
    link_peer_t *p = find_peer(ev->conn);
    switch (ev->type) {
    case LINK_EV_CONNECTED:
        add_peer(ev->conn);
        break;
    case LINK_EV_DISCONNECTED:
        peer_gone(ev->conn);
        break;
    case LINK_EV_SUBSCRIBED:
        if (p == NULL) {
            gatt_conn_params_t params;
            if (gatt_server_conn_params(ev->conn, &params)) {
                ESP_LOGW(TAG, "connection %u was never reported connected", (unsigned)ev->conn);
                p = add_peer(ev->conn);
            }
        }
        if (p != NULL && ev->chr < GATT_CHR_COUNT) {
            p->subscribed[ev->chr] = ev->enabled;
            if (ev->enabled) {
                link_seq_reset(&p->seq[ev->chr]);
                link_send_unstamp(ev->conn, (gatt_chr_t)ev->chr);
                if (ev->chr == GATT_CHR_STATUS) {
                    link_status_changed();
                }
            }
        }
        break;
    case LINK_EV_INDICATE_DONE:
        if (p != NULL && ev->chr == GATT_CHR_CONTROL) {
            p->indicating = false;
            if (ev->status != BLE_HS_EDONE) {
                ESP_LOGW(TAG, "Control indication failed: %d", ev->status);
            }
        }
        break;
    case LINK_EV_OTA_ACK:
        if (p != NULL && p->subscribed[GATT_CHR_OTA]) {
            uint8_t frame[2 + 1 + sizeof(ev->data)];
            link_frame_t f;
            link_frame_init(&f, frame, sizeof(frame), link_seq_take(&p->seq[GATT_CHR_OTA]));
            link_frame_add(&f, ev->data, ev->len);
            int rc = gatt_server_notify(p->conn, GATT_CHR_OTA, frame, (uint16_t)f.len);
            if (rc != 0) {
                ESP_LOGW(TAG, "OTA ack not sent: %d", rc);
            }
        }
        break;
    default:
        break;
    }
}

// Frames a ControlResponse; a response too large for the MTU becomes ERROR.
static void frame_response(link_peer_t *p, ns_board_v1_ControlResponse *resp)
{
    size_t payload = link_frame_payload(gatt_server_mtu(p->conn));
    uint8_t msg[ns_board_v1_ControlResponse_size];
    pb_ostream_t os = pb_ostream_from_buffer(msg, sizeof(msg));
    bool ok = pb_encode(&os, ns_board_v1_ControlResponse_fields, resp);
    if (!ok || os.bytes_written > link_frame_max_message(payload)) {
        ns_board_v1_ControlResponse err = ns_board_v1_ControlResponse_init_zero;
        err.request_id = resp->request_id;
        err.result = ns_board_v1_ResultCode_RESULT_CODE_ERROR;
        strlcpy(err.message, "response too large", sizeof(err.message));
        os = pb_ostream_from_buffer(msg, sizeof(msg));
        pb_encode(&os, ns_board_v1_ControlResponse_fields, &err);
    }
    link_frame_t f;
    link_frame_init(&f, p->ctl_frame, payload, p->seq[GATT_CHR_CONTROL].next);
    if (!link_frame_add(&f, msg, os.bytes_written)) {
        ESP_LOGW(TAG, "request %u: MTU %u too small for the response", (unsigned)resp->request_id,
                 (unsigned)gatt_server_mtu(p->conn));
        p->ctl_len = 0;
        return;
    }
    link_seq_take(&p->seq[GATT_CHR_CONTROL]);
    p->ctl_len = (uint16_t)f.len;
}

static uint8_t s_req[LINK_CTL_MAX];
static ns_board_v1_ControlResponse s_resp;

// Requests that get no response (AckRecords) do not wait behind a response
// still to be confirmed: acks free the ring, and four waiting writes would
// make the GATT server refuse every further Control write.
static void take_no_response(link_peer_t *p)
{
    size_t len;
    while (link_gatt_take_request(p->conn, true, s_req, &len)) {
        if (link_control_handle(p->conn, &p->hello_ok, s_req, len, &s_resp)) {
            // Not an AckRecords after all (the decode failed): an AckRecords
            // sends request_id 0 and expects nothing back.
            ESP_LOGW(TAG, "malformed AckRecords dropped");
        }
    }
}

void link_peer_service_control(void)
{
    for (int i = 0; i < LINK_MAX_PEERS; i++) {
        link_peer_t *p = &link_peers[i];
        if (p->in_use && p->indicating && (int64_t)link_mono_ms() - p->indicated_ms > INDICATE_TIMEOUT_MS) {
            ESP_LOGW(TAG, "Control indication never confirmed");
            p->indicating = false;
        }
        if (!p->in_use) {
            continue;
        }
        if (p->indicating || p->ctl_len != 0) {
            take_no_response(p);
            if (p->indicating) {
                continue;
            }
        }
        if (p->ctl_len == 0) {
            size_t len;
            if (!link_gatt_take_request(p->conn, false, s_req, &len)) {
                continue;
            }
            if (!link_control_handle(p->conn, &p->hello_ok, s_req, len, &s_resp)) {
                continue;  // AckRecords: never answered
            }
            if (!p->subscribed[GATT_CHR_CONTROL]) {
                ESP_LOGW(TAG, "request %u: Control indications are off, no response", (unsigned)s_resp.request_id);
                continue;
            }
            frame_response(p, &s_resp);
            if (p->ctl_len == 0) {
                continue;
            }
        }
        int rc = gatt_server_indicate(p->conn, GATT_CHR_CONTROL, p->ctl_frame, p->ctl_len);
        if (rc == 0) {
            p->indicating = true;
            p->indicated_ms = (int64_t)link_mono_ms();
            p->ctl_len = 0;
        } else if (!link_soft_error(rc)) {
            ESP_LOGW(TAG, "Control response dropped: %d", rc);
            p->ctl_len = 0;
        }
    }
}
