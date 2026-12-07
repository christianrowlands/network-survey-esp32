// Link parameters of each connection: the 2M PHY and data length requests at
// connect, the connection interval, latency, supervision timeout, PHY and
// data length as the controller reports them (logged on connect and on every
// change), and the board's connection parameter requests.

#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "gatt_internal.h"
#include "gatt_server.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"

static const char *TAG = "gatt";

#define DLE_TX_OCTETS 251
#define DLE_TX_TIME_US 2120

typedef struct {
    bool used;
    uint16_t conn;
    gatt_conn_params_t p;
} entry_t;

// Written by the host task, read by any task.
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static entry_t s_table[CT_MAX_CONNS];

// One connection parameter request waiting for the host task.
static struct ble_npl_event s_upd_ev;
static bool s_upd_queued;  // under s_mux
static uint16_t s_upd_conn;
static struct ble_gap_upd_params s_upd;
static bool s_ready;

// Entry of conn, created when absent. Caller holds s_mux.
static entry_t *entry_locked(uint16_t conn, bool create)
{
    entry_t *free_slot = NULL;
    for (int i = 0; i < CT_MAX_CONNS; i++) {
        if (s_table[i].used && s_table[i].conn == conn) {
            return &s_table[i];
        }
        if (!s_table[i].used && free_slot == NULL) {
            free_slot = &s_table[i];
        }
    }
    if (!create || free_slot == NULL) {
        return NULL;
    }
    memset(free_slot, 0, sizeof(*free_slot));
    free_slot->used = true;
    free_slot->conn = conn;
    // A legacy-advertised connection starts on 1M with 27-octet PDUs.
    free_slot->p.tx_phy = BLE_GAP_LE_PHY_1M;
    free_slot->p.rx_phy = BLE_GAP_LE_PHY_1M;
    free_slot->p.tx_octets = 27;
    return free_slot;
}

static const char *phy_name(uint8_t phy)
{
    switch (phy) {
    case BLE_GAP_LE_PHY_1M:
        return "1M";
    case BLE_GAP_LE_PHY_2M:
        return "2M";
    case BLE_GAP_LE_PHY_CODED:
        return "coded";
    default:
        return "?";
    }
}

static void log_params(uint16_t conn, const char *why)
{
    gatt_conn_params_t p;
    if (!gatt_server_conn_params(conn, &p)) {
        return;
    }
    unsigned itvl_x100 = (unsigned)p.itvl * 125u;  // 1.25 ms units to 0.01 ms
    ESP_LOGI(TAG, "link %d %s: interval %u.%02u ms, latency %u, timeout %u ms, PHY tx %s rx %s, LL tx %u octets",
             conn, why, itvl_x100 / 100, itvl_x100 % 100, (unsigned)p.latency, (unsigned)p.timeout * 10u,
             phy_name(p.tx_phy), phy_name(p.rx_phy), (unsigned)p.tx_octets);
}

// Interval, latency and timeout from the host's connection record.
static bool refresh_timing(uint16_t conn)
{
    struct ble_gap_conn_desc desc;
    if (ble_gap_conn_find(conn, &desc) != 0) {
        return false;
    }
    taskENTER_CRITICAL(&s_mux);
    entry_t *e = entry_locked(conn, true);
    if (e != NULL) {
        e->p.itvl = desc.conn_itvl;
        e->p.latency = desc.conn_latency;
        e->p.timeout = desc.supervision_timeout;
    }
    taskEXIT_CRITICAL(&s_mux);
    return e != NULL;
}

void gap_link_on_connect(uint16_t conn)
{
    int rc = ble_gap_set_prefered_le_phy(conn, BLE_GAP_LE_PHY_2M_MASK, BLE_GAP_LE_PHY_2M_MASK,
                                         BLE_GAP_LE_PHY_CODED_ANY);
    if (rc != 0) {
        ESP_LOGW(TAG, "2M PHY request: rc=%d", rc);
    }
    rc = ble_gap_set_data_len(conn, DLE_TX_OCTETS, DLE_TX_TIME_US);
    if (rc != 0) {
        ESP_LOGW(TAG, "data length request: rc=%d", rc);
    }
    // ATT MTU: the preferred MTU (CONFIG_BT_NIMBLE_ATT_PREFERRED_MTU) is
    // offered when the phone, as GATT client, starts the exchange.
    uint8_t tx_phy, rx_phy;
    bool phy_ok = ble_gap_read_le_phy(conn, &tx_phy, &rx_phy) == 0;
    if (!refresh_timing(conn)) {
        return;
    }
    if (phy_ok) {
        taskENTER_CRITICAL(&s_mux);
        entry_t *e = entry_locked(conn, false);
        if (e != NULL) {
            e->p.tx_phy = tx_phy;
            e->p.rx_phy = rx_phy;
        }
        taskEXIT_CRITICAL(&s_mux);
    }
    log_params(conn, "connected");
}

void gap_link_on_disconnect(uint16_t conn)
{
    taskENTER_CRITICAL(&s_mux);
    entry_t *e = entry_locked(conn, false);
    if (e != NULL) {
        e->used = false;
    }
    taskEXIT_CRITICAL(&s_mux);
}

void gap_link_reset(void)
{
    taskENTER_CRITICAL(&s_mux);
    memset(s_table, 0, sizeof(s_table));
    taskEXIT_CRITICAL(&s_mux);
}

void gap_link_on_conn_update(uint16_t conn, int status)
{
    if (status != 0) {
        ESP_LOGW(TAG, "link %d parameter update failed: status %d", conn, status);
    } else if (refresh_timing(conn)) {
        log_params(conn, "updated");
    }
    if (gatt_link_hooks != NULL && gatt_link_hooks->conn_updated != NULL) {
        gatt_link_hooks->conn_updated(conn, status);
    }
}

void gap_link_on_phy(uint16_t conn, int status, uint8_t tx_phy, uint8_t rx_phy)
{
    if (status != 0) {
        ESP_LOGW(TAG, "link %d PHY update failed: status %d", conn, status);
        return;
    }
    taskENTER_CRITICAL(&s_mux);
    entry_t *e = entry_locked(conn, false);  // on_connect made it; none after a disconnect
    if (e != NULL) {
        e->p.tx_phy = tx_phy;
        e->p.rx_phy = rx_phy;
    }
    taskEXIT_CRITICAL(&s_mux);
    log_params(conn, "PHY changed");
}

void gap_link_on_data_len(uint16_t conn, uint16_t tx_octets, uint16_t rx_octets)
{
    taskENTER_CRITICAL(&s_mux);
    entry_t *e = entry_locked(conn, false);  // on_connect made it; none after a disconnect
    if (e != NULL) {
        e->p.tx_octets = tx_octets;
    }
    taskEXIT_CRITICAL(&s_mux);
    ESP_LOGI(TAG, "link %d data length tx %u rx %u octets", conn, (unsigned)tx_octets, (unsigned)rx_octets);
}

bool gatt_server_conn_params(uint16_t conn, gatt_conn_params_t *out)
{
    taskENTER_CRITICAL(&s_mux);
    entry_t *e = entry_locked(conn, false);
    if (e != NULL) {
        *out = e->p;
    }
    taskEXIT_CRITICAL(&s_mux);
    return e != NULL;
}

// Host task: sends the queued request. A request the stack refuses to start
// is reported like a failed update, so the caller's policy backs off.
static void update_now(struct ble_npl_event *ev)
{
    (void)ev;
    taskENTER_CRITICAL(&s_mux);
    uint16_t conn = s_upd_conn;
    struct ble_gap_upd_params params = s_upd;
    s_upd_queued = false;
    taskEXIT_CRITICAL(&s_mux);
    int rc = ble_gap_update_params(conn, &params);
    if (rc != 0) {
        ESP_LOGW(TAG, "link %d parameter request not sent: rc=%d", conn, rc);
        if (gatt_link_hooks != NULL && gatt_link_hooks->conn_updated != NULL) {
            gatt_link_hooks->conn_updated(conn, rc);
        }
        return;
    }
    ESP_LOGI(TAG, "link %d: asked for interval %u to %u (1.25 ms units), latency %u, timeout %u ms", conn,
             (unsigned)params.itvl_min, (unsigned)params.itvl_max, (unsigned)params.latency,
             (unsigned)params.supervision_timeout * 10u);
}

bool gatt_server_request_conn_params(uint16_t conn, uint16_t itvl_min, uint16_t itvl_max, uint16_t latency,
                                     uint16_t timeout)
{
    if (!s_ready) {
        return false;
    }
    taskENTER_CRITICAL(&s_mux);
    bool busy = s_upd_queued;
    if (!busy) {
        s_upd_queued = true;
        s_upd_conn = conn;
        s_upd = (struct ble_gap_upd_params){
            .itvl_min = itvl_min,
            .itvl_max = itvl_max,
            .latency = latency,
            .supervision_timeout = timeout,
        };
    }
    taskEXIT_CRITICAL(&s_mux);
    if (!busy) {
        ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &s_upd_ev);
    }
    return !busy;
}

void gap_link_init(void)
{
    ble_npl_event_init(&s_upd_ev, update_now, NULL);
    s_ready = true;
}

void gap_link_on_sync(void)
{
    ble_gap_set_prefered_default_le_phy(BLE_GAP_LE_PHY_2M_MASK, BLE_GAP_LE_PHY_2M_MASK);
    ble_gap_write_sugg_def_data_len(DLE_TX_OCTETS, DLE_TX_TIME_US);
}
