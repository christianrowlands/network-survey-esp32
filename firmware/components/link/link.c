// The link task: sends Control indications, Status and Records/Raw
// notifications (the data path is in link_send.c, the per-connection state,
// GATT events and Control requests in link_peer.c). The GATT callbacks in
// link_gatt.c only post events or fill Control request slots, so no lock is
// held while calling into NimBLE.

#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "gatt_server.h"
#include "host/ble_hs.h"
#include "link_frame.h"
#include "link_internal.h"
#include "link_shut.h"
#include "pb_encode.h"
#include "sdkconfig.h"

static const char *TAG = "link";

#define TICK_MS 20
// While frames are waiting for buffers: one FreeRTOS tick (10 ms at 100 Hz).
// NimBLE has no transmit-complete event for notifications (BLE_GAP_EVENT_
// NOTIFY_TX fires inside the send call), so the task polls, sooner when busy.
#define BUSY_WAIT_TICKS 1
#define STATUS_PERIOD_MS 1000

static volatile bool s_status_due;
static int64_t s_last_status_ms;
static uint32_t s_records_per_sec;
static TaskHandle_t s_task;

static link_shut_t s_shut;  // soft-off (link_shutdown), link_shut.h

void link_status_changed(void)
{
    s_status_due = true;
}

// ---------------------------------------------------------------------------
// Link task

static bool wants_status(const link_peer_t *p)
{
    return p->in_use && p->hello_ok && p->subscribed[GATT_CHR_STATUS];
}

static void send_status(void)
{
    bool any = false;
    for (int i = 0; i < LINK_MAX_PEERS; i++) {
        any |= wants_status(&link_peers[i]);
    }
    s_status_due = false;
    if (!any) {
        link_sink_stream_announced(0);
        return;  // also keeps NimBLE calls away until a phone is connected
    }
    static ns_board_v1_BoardStatus st;
    st = (ns_board_v1_BoardStatus)ns_board_v1_BoardStatus_init_zero;
    link_control_fill_status(&st);
    link_sink_fill_status(&st);
    st.records_per_sec = s_records_per_sec;
    bool all_sent = true;
    for (int i = 0; i < LINK_MAX_PEERS; i++) {
        link_peer_t *p = &link_peers[i];
        if (!wants_status(p)) {
            continue;
        }
        st.mtu = gatt_server_mtu(p->conn);
        st.conn_interval_us = link_conn_interval_us(p->conn);
        uint8_t msg[ns_board_v1_BoardStatus_size];
        pb_ostream_t os = pb_ostream_from_buffer(msg, sizeof(msg));
        uint8_t frame[LINK_FRAME_MAX];
        link_frame_t f;
        link_frame_init(&f, frame, link_frame_payload(st.mtu), p->seq[GATT_CHR_STATUS].next);
        if (!pb_encode(&os, ns_board_v1_BoardStatus_fields, &st) || !link_frame_add(&f, msg, os.bytes_written)) {
            all_sent = false;
            continue;  // MTU not exchanged yet
        }
        int rc = gatt_server_notify(p->conn, GATT_CHR_STATUS, frame, (uint16_t)f.len);
        if (link_soft_error(rc)) {
            s_status_due = true;  // not sent: try again, with the same number
            all_sent = false;
        } else {
            link_seq_take(&p->seq[GATT_CHR_STATUS]);
        }
    }
    if (all_sent) {
        link_sink_stream_announced(st.stream_id);
    }
}

static bool any_bonded_peer(void)
{
    for (int i = 0; i < LINK_MAX_PEERS; i++) {
        if (link_peers[i].in_use && gatt_server_link_bonded(link_peers[i].conn)) {
            return true;
        }
    }
    return false;
}

// Status goes out once a second and as soon as state or role change
// (protocol.md section 7). Pairing and GPS modules call link_status_changed.
static void service_status(void)
{
    static ns_board_v1_BoardState last_state;
    static ns_board_v1_Role last_role;
    int64_t now = (int64_t)link_mono_ms();
    if (now - s_last_status_ms >= STATUS_PERIOD_MS) {
        s_last_status_ms = now;
        s_records_per_sec = link_sink_take_produced();
        link_peer_check();
        link_session_tick(any_bonded_peer());
        s_status_due = true;
    }
    ns_board_v1_BoardState state = link_board_state();
    ns_board_v1_Role role = link_control_role();
    if (state != last_state || role != last_role) {
        last_state = state;
        last_role = role;
        s_status_due = true;
    }
    if (s_status_due) {
        send_status();
    }
}

// Soft-off, link task (link_shut.h).
static void service_shutdown(void)
{
    bool records_empty = link_send_records_idle();
    switch (link_shut_step(&s_shut, (int64_t)link_mono_ms(), records_empty, link_peer_data(GATT_CHR_RECORDS) != NULL,
                           s_status_due)) {
    case LINK_SHUT_ACT_BEGIN:
        link_control_begin_shutdown();
        break;
    case LINK_SHUT_ACT_SET_OFF:
        link_control_set_off();  // service_status sends it on the change
        break;
    default:
        break;
    }
}

bool link_shutdown(uint32_t flush_ms)
{
    if (s_task == NULL) {
        return false;  // the link never started: nothing to stop or send
    }
    link_shut_request(&s_shut, flush_ms);
    int64_t give_up = (int64_t)link_mono_ms() + flush_ms + 1000;
    while (!link_shut_done(&s_shut) && (int64_t)link_mono_ms() < give_up) {
        vTaskDelay(pdMS_TO_TICKS(TICK_MS));
    }
    if (!link_shut_done(&s_shut)) {
        ESP_LOGW(TAG, "turn-off Status not confirmed sent");
    }
    return link_shut_done(&s_shut) && s_shut.flushed;
}

static link_drain_t drain(gatt_chr_t chr)
{
    link_peer_t *p = link_peer_data(chr);
    return p != NULL ? link_send_drain(chr, p->conn, &p->seq[chr]) : LINK_DRAIN_EMPTY;
}

// Records, then Raw only when Records is idle (Control and Status went
// first). Returns true while frames are still waiting to go out.
static bool service_data(void)
{
    link_sink_set_raw_listener(link_peer_data(GATT_CHR_RAW) != NULL);
    link_drain_t rec = drain(GATT_CHR_RECORDS);
    if (rec == LINK_DRAIN_CONGESTED || !link_send_records_idle()) {
        return rec != LINK_DRAIN_EMPTY;
    }
    if (!link_control_raw_enabled()) {
        link_send_drop_raw();
        return false;
    }
    return drain(GATT_CHR_RAW) != LINK_DRAIN_EMPTY;
}

static void link_task(void *arg)
{
    (void)arg;
    TickType_t wait = pdMS_TO_TICKS(TICK_MS);
    for (;;) {
        link_event_t ev;
        if (link_gatt_next_event(&ev, wait)) {
            do {
                link_peer_event(&ev);
            } while (link_gatt_next_event(&ev, 0));
        }
        uint16_t conn;
        int status;
        while (link_gatt_take_conn_update(&conn, &status)) {
            link_conn_on_update(conn, status);
        }
        link_peer_service_control();
        service_shutdown();
        service_status();
        bool busy = service_data();
        link_peer_t *dp = link_peer_data(GATT_CHR_RECORDS);
        link_conn_service(dp != NULL, dp != NULL ? dp->conn : 0);
        wait = busy ? BUSY_WAIT_TICKS : pdMS_TO_TICKS(TICK_MS);
    }
}

esp_err_t link_init(const link_survey_ops_t *ops, link_status_hook_t status_hook)
{
    link_control_init(ops, status_hook);
    esp_err_t err = link_sink_init();
    if (err != ESP_OK) {
        return err;
    }
    link_conn_init();
    err = link_gatt_init();
    if (err != ESP_OK) {
        return err;
    }
    if (xTaskCreate(link_task, "link", 6144, NULL, 5, &s_task) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
