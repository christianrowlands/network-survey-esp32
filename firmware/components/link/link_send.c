// The data send path (link task): builds Records and Raw frames from the
// rings and hands them to NimBLE. A frame the stack accepted counts as sent
// and is forgotten; a frame it could not take yet stays pending, with its
// sequence number, until the next try. Which records a Records frame holds,
// and what happens to them after, is the stream's (link_stream.h): live
// first and kept until acknowledged with acked delivery, else oldest first
// and gone once built.

#include "esp_log.h"
#include "gatt_server.h"
#include "host/ble_hs.h"
#include "link_frame.h"
#include "link_internal.h"
#include "link_tune.h"

static const char *TAG = "link";

// Records and Raw wait for at least the protocol's minimum MTU.
#define MIN_DATA_MTU 185
// Frames sent per call and characteristic.
#define FRAMES_PER_CALL 8
// Records and Raw stop while fewer than link_tx_reserve() blocks of the
// notification mbuf pool are free (a quarter of the pool, at least 10, at
// most half). That keeps buffers for Status and Control (protocol.md: they
// take priority), for ATT write responses and L2CAP signaling, and bounds
// how long Status queues behind records. A 495-byte Records frame takes 5
// blocks of 128 bytes (C5, C6) or 3 of 256 (C3, S3); a Status frame 1 or 2;
// the largest Control indication 5. A gate that stays closed lets one frame
// through every LINK_TX_GATE_MAX_MS (link_tune.h), so counts that stop
// moving can only slow Records, never stop them.

typedef struct {
    uint8_t buf[LINK_FRAME_MAX];
    size_t len;
    int count;       // records or raw frames in it
    bool stamped;    // has a sequence number of the current subscription
    uint16_t owner;  // connection that stamped it
} pending_t;

static pending_t s_rec_pending;
static pending_t s_raw_pending;
static int64_t s_gate_closed_ms = -1;  // when the gate last started refusing, -1 while open

bool link_soft_error(int rc)
{
    return rc == BLE_HS_ENOMEM || rc == BLE_HS_EBUSY || rc == BLE_HS_ESTALLED;
}

// A frame that will not be sent: raw frames and protocol 1.0 records are
// counted as dropped; with acked delivery the records go out again.
static void lost(bool raw, pending_t *pend)
{
    if (raw) {
        link_sink_raw_lost((uint32_t)pend->count);
    } else {
        link_sink_records_give_up();
    }
    pend->len = 0;
}

// The reserve, with a log of the pool the first time it is known.
static int tx_reserve(void)
{
    static bool logged;
    int total = gatt_server_tx_buffers_total();
    int reserve = link_tx_reserve(total);
    if (!logged && total > 0) {
        logged = true;
        ESP_LOGI(TAG, "tx gate: %d blocks, %d free, reserve %d", total, gatt_server_tx_buffers_free(), reserve);
    }
    return reserve;
}

// The gate in front of each notification: open while enough buffers are
// free; while not, one probe frame every LINK_TX_GATE_MAX_MS.
static bool gate_open(int reserve)
{
    int free_blocks = gatt_server_tx_buffers_free();
    link_tx_gate_t g = link_tx_gate_step(&s_gate_closed_ms, free_blocks, reserve, (int64_t)link_mono_ms());
    if (g == LINK_TX_CLOSED) {
        return false;
    }
    static bool warned;
    if (g == LINK_TX_PROBE && !warned) {
        warned = true;
        ESP_LOGW(TAG, "tx gate closed for %d ms (%d of %d blocks free, reserve %d): probing once a period",
                 LINK_TX_GATE_MAX_MS, free_blocks, gatt_server_tx_buffers_total(), reserve);
    }
    return true;
}

size_t link_records_payload(uint16_t conn, uint16_t mtu)
{
    size_t payload = link_frame_payload(mtu);
    gatt_conn_params_t p;
    if (!gatt_server_conn_params(conn, &p)) {
        return payload;
    }
    return link_frame_align_ll(payload, p.tx_octets, link_frame_payload(MIN_DATA_MTU));
}

void link_send_unstamp(uint16_t conn, gatt_chr_t chr)
{
    if (s_rec_pending.owner == conn && (chr == GATT_CHR_RECORDS || chr == GATT_CHR_COUNT)) {
        s_rec_pending.stamped = false;
    }
    if (s_raw_pending.owner == conn && (chr == GATT_CHR_RAW || chr == GATT_CHR_COUNT)) {
        s_raw_pending.stamped = false;
    }
}

link_drain_t link_send_drain(gatt_chr_t chr, uint16_t conn, link_seq_t *seq)
{
    bool raw = chr == GATT_CHR_RAW;
    pending_t *pend = raw ? &s_raw_pending : &s_rec_pending;
    uint16_t mtu = gatt_server_mtu(conn);
    if (mtu < MIN_DATA_MTU) {
        // MTU not exchanged yet, or the connection just went away (0): wait
        // rather than discard records sized for a real MTU.
        return LINK_DRAIN_EMPTY;
    }
    // Records frames are cut to whole LL PDUs (link_tune.h); Raw frames use
    // the full MTU, since their snaplen is already fixed per Configure.
    size_t payload = raw ? link_frame_payload(mtu) : link_records_payload(conn, mtu);
    if (!raw) {
        link_sink_set_fit(mtu, payload);
    }
    if (!raw && pend->len != 0 && !link_sink_records_pending_for(conn)) {
        // The stream dropped it (a new session), or it was built for another
        // connection's acked session: its records go out again from there.
        link_sink_records_give_up();
        pend->len = 0;
    }
    if (pend->stamped && pend->owner != conn) {
        pend->stamped = false;  // the data connection changed
    }
    int reserve = tx_reserve();
    for (int i = 0; i < FRAMES_PER_CALL; i++) {
        if (pend->len == 0) {
            pend->len = raw ? link_sink_build_raw(pend->buf, payload, &pend->count)
                            : link_sink_build_records(conn, pend->buf, payload, &pend->count);
            pend->stamped = false;
            if (pend->len == 0) {
                return LINK_DRAIN_EMPTY;
            }
        }
        // Only a frame larger than this MTU allows is lost (built before a
        // reconnect with a smaller MTU). One built for a payload that the LL
        // alignment has since cut (the DLE event came after the first
        // build) still fits and goes out as it is.
        if (pend->len > link_frame_payload(mtu)) {
            lost(raw, pend);
            continue;
        }
        if (!gate_open(reserve)) {
            return LINK_DRAIN_CONGESTED;
        }
        if (!pend->stamped) {
            link_frame_set_seq(pend->buf, link_seq_take(seq));
            pend->stamped = true;
            pend->owner = conn;
        }
        int rc = gatt_server_notify(conn, chr, pend->buf, (uint16_t)pend->len);
        if (link_soft_error(rc)) {
            return LINK_DRAIN_CONGESTED;  // same frame and number next time
        }
        if (rc == BLE_HS_ENOTCONN) {
            // Keep it for the next subscription. With acked delivery a
            // disconnect ends the session and the stream drops it instead.
            pend->stamped = false;
            return LINK_DRAIN_CONGESTED;
        }
        if (rc != 0) {
            ESP_LOGW(TAG, "chr %d frame not sent: %d", chr, rc);
            lost(raw, pend);
            if (!raw) {
                return LINK_DRAIN_CONGESTED;  // acked records go again, after a pause
            }
            continue;
        }
        if (!raw) {
            link_sink_records_sent();
        }
        pend->len = 0;
    }
    return LINK_DRAIN_MORE;
}

bool link_send_records_idle(void)
{
    return s_rec_pending.len == 0 && link_sink_records_all_sent();
}

void link_send_drop_raw(void)
{
    link_sink_clear_raw();
    s_raw_pending.len = 0;
}
