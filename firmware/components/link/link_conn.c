// Runs the connection interval policy (link_conn_policy.h) for the data
// connection, in the link task. The board drives the interval because only
// it knows its backlog, and because iOS gives apps no way to set one: a
// CoreBluetooth central only ever changes the interval when the peripheral
// asks. Android apps can (requestConnectionPriority), and the Android app asks
// for high priority at connect; the board's requests then take over, and a
// phone that keeps overriding them wins after a few rounds.

#include "esp_log.h"
#include "gatt_server.h"
#include "link_conn_policy.h"
#include "link_internal.h"

static const char *TAG = "link";

// Status for a request that could not even be queued (one still waiting).
#define REQUEST_NOT_QUEUED (-1)

static lcp_config_t s_cfg;
static lcp_state_t s_state;
static bool s_active;
static uint16_t s_conn;

static uint16_t current_itvl(uint16_t conn)
{
    gatt_conn_params_t p;
    return gatt_server_conn_params(conn, &p) ? p.itvl : 0;
}

void link_conn_init(void)
{
    lcp_config_default(&s_cfg, link_sink_ring_capacity());
}

// The phone sets the pace during an update (Android asks for its shortest
// interval) and while the pairing window is open: a request could collide
// with the encryption procedure. The board asks for nothing then, and the
// phone's own updates do not count as refusals.
static bool paused(void)
{
    return link_board_state() == ns_board_v1_BoardState_BOARD_STATE_OTA || gatt_server_pairing_window_left_ms() > 0;
}

void link_conn_service(bool have_peer, uint16_t conn)
{
    if (!have_peer) {
        return;  // the state stays until the connection ends
    }
    int64_t now = (int64_t)link_mono_ms();
    if (!s_active || conn != s_conn) {
        lcp_init(&s_state, now, &s_cfg);
        s_conn = conn;
        s_active = true;
    }
    if (paused()) {
        return;
    }
    uint16_t itvl = current_itvl(conn);
    size_t backlog = link_sink_backlog_bytes();
    lcp_request_t req;
    if (!lcp_step(&s_state, &s_cfg, now, backlog, link_raw_wanted(), itvl, &req)) {
        return;
    }
    ESP_LOGI(TAG, "asking for a %s interval: now %u (1.25 ms units), backlog %u B, refused before %u",
             req.mode == LCP_FAST ? "short" : "live", (unsigned)itvl, (unsigned)backlog,
             (unsigned)s_state.refusals[req.mode]);
    if (!gatt_server_request_conn_params(conn, req.itvl_min, req.itvl_max, req.latency, req.timeout)) {
        lcp_on_update(&s_state, &s_cfg, now, REQUEST_NOT_QUEUED, itvl);
    }
}

void link_conn_on_update(uint16_t conn, int status)
{
    if (!s_active || conn != s_conn || (paused() && !s_state.pending)) {
        return;
    }
    lcp_on_update(&s_state, &s_cfg, (int64_t)link_mono_ms(), status, current_itvl(conn));
}

void link_conn_on_disconnect(uint16_t conn)
{
    if (s_active && conn == s_conn) {
        s_active = false;
    }
}

uint32_t link_conn_interval_us(uint16_t conn)
{
    return (uint32_t)current_itvl(conn) * 1250u;
}
