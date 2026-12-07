// The connection list as other tasks see it, the RSSI of the first phone,
// and the soft-off (no more advertising, every link dropped). gap.c keeps
// the host task's own list and publishes each change here.

#include <stdatomic.h>

#include "conn_track.h"
#include "freertos/FreeRTOS.h"
#include "gatt_internal.h"
#include "gatt_server.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"

// A copy of gap.c's connection list for other tasks.
static portMUX_TYPE s_pub_mux = portMUX_INITIALIZER_UNLOCKED;
static ct_state_t s_conns_pub;

// The last RSSI read, packed so other tasks read it in one load: bit 31 set
// when valid, the connection handle in bits 16 to 27, dBm in bits 0 to 7.
#define RSSI_VALID 0x80000000u
static _Atomic uint32_t s_rssi;
static struct ble_npl_event s_rssi_ev;

static bool s_off;  // soft-off: no more advertising (host task)
static struct ble_npl_event s_off_ev;
static bool s_ready;  // the events are initialized

static bool first_conn(uint16_t *conn)
{
    taskENTER_CRITICAL(&s_pub_mux);
    bool any = s_conns_pub.count > 0;
    *conn = s_conns_pub.handles[0];
    taskEXIT_CRITICAL(&s_pub_mux);
    return any;
}

void gap_conns_publish(const ct_state_t *conns)
{
    taskENTER_CRITICAL(&s_pub_mux);
    s_conns_pub = *conns;
    taskEXIT_CRITICAL(&s_pub_mux);
}

// Host task: one HCI round trip. Run here rather than in the caller's task,
// so a slow controller never stalls the screen.
static void read_rssi(struct ble_npl_event *ev)
{
    (void)ev;
    uint16_t conn;
    int8_t rssi;
    uint32_t packed = 0;
    // 127 is the HCI value for "not available".
    if (first_conn(&conn) && ble_gap_conn_rssi(conn, &rssi) == 0 && rssi != 127) {
        packed = RSSI_VALID | ((uint32_t)(conn & 0x0FFF) << 16) | (uint8_t)rssi;
    }
    atomic_store(&s_rssi, packed);
}

bool gatt_server_conn_rssi(int8_t *out_dbm)
{
    uint16_t conn;
    if (!s_ready || !first_conn(&conn)) {
        return false;
    }
    // Asks for a new read (a no-op while one is queued) and answers with the
    // last one, which is one call old: the caller reads every few seconds.
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &s_rssi_ev);
    uint32_t packed = atomic_load(&s_rssi);
    if (!(packed & RSSI_VALID) || ((packed >> 16) & 0x0FFF) != (conn & 0x0FFF)) {
        return false;  // none yet, or from an earlier connection
    }
    *out_dbm = (int8_t)(packed & 0xFF);
    return true;
}

bool gap_conns_off(void)
{
    return s_off;
}

// Host task: advertising off for good, then every link dropped. The
// disconnects come back as DISCONNECT events, which no longer re-advertise.
// The published list matches the host task's own list here.
static void shutdown_now(struct ble_npl_event *ev)
{
    (void)ev;
    s_off = true;
    gap_adv_stop();
    ct_state_t conns;
    taskENTER_CRITICAL(&s_pub_mux);
    conns = s_conns_pub;
    taskEXIT_CRITICAL(&s_pub_mux);
    for (int i = 0; i < conns.count; i++) {
        ble_gap_terminate(conns.handles[i], BLE_ERR_REM_USER_CONN_TERM);
    }
}

void gatt_server_shutdown(void)
{
    if (s_ready) {
        ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &s_off_ev);
    }
}

void gap_conns_init(void)
{
    ble_npl_event_init(&s_rssi_ev, read_rssi, NULL);
    ble_npl_event_init(&s_off_ev, shutdown_now, NULL);
    s_ready = true;
}
