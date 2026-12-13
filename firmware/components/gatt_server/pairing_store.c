// The bond store side of the pairing glue (pairing.c): counting, wiping and
// replacing bonds, the store callbacks that keep a stranger's keys out, and
// the bonded check of a link. NimBLE host task only.

#include "esp_log.h"
#include "gatt_internal.h"
#include "host/ble_hs.h"
#include "host/ble_store.h"
#include "sdkconfig.h"

static const char *TAG = "pairing";

static ble_store_write_fn *s_store_write;
static bool s_new_bond;  // peer keys of s_new_bond_peer were just stored
static ble_addr_t s_new_bond_peer;

int pairing_store_count_bonds(void)
{
    int n = 0;
    ble_store_util_count(BLE_STORE_OBJ_TYPE_OUR_SEC, &n);
    return n;
}

// ble_gap_unpair (it also updates the resolving list) refuses while advertising
// or scanning. Advertising returns with the next policy result; the BLE sniffer
// restarts its scan by itself within about a second.
static void quiesce_radio(void)
{
    gap_adv_stop();
    if (ble_gap_disc_active()) {
        ble_gap_disc_cancel();
    }
}

// Unpairs and deletes every bond (the store is cleared regardless).
void pairing_store_wipe(void)
{
    quiesce_radio();
    ble_addr_t peers[CONFIG_BT_NIMBLE_MAX_BONDS];
    int n = 0;
    if (ble_store_util_bonded_peers(peers, &n, CONFIG_BT_NIMBLE_MAX_BONDS) == 0) {
        for (int i = 0; i < n; i++) {
            int rc = ble_gap_unpair(&peers[i]);
            if (rc != 0) {
                ESP_LOGW(TAG, "unpair: rc=%d", rc);
            }
        }
    }
    int rc = ble_store_clear();
    ESP_LOGW(TAG, "all bonds deleted (rc=%d)", rc);
}

// Makes room for a new bond during the window: deletes the oldest bond and
// disconnects its phone (protocol.md section 3).
static int replace_oldest_bond(void)
{
    ble_addr_t peers[CONFIG_BT_NIMBLE_MAX_BONDS];
    int n = 0;
    int rc = ble_store_util_bonded_peers(peers, &n, CONFIG_BT_NIMBLE_MAX_BONDS);
    if (rc != 0 || n == 0) {
        return rc != 0 ? rc : BLE_HS_ENOENT;
    }
    quiesce_radio();
    // That phone loses access now; the policy is applied (and advertising
    // restarted) when the new pairing reports its encryption change.
    struct ble_gap_conn_desc desc;
    bool connected = ble_gap_conn_find_by_addr(&peers[0], &desc) == 0;
    if (connected) {
        pp_out_t out;
        pp_link_unbonded(pairing_policy(), desc.conn_handle, pairing_policy()->bonds, &out);
        pairing_update_bonded_mask();
    }
    rc = ble_gap_unpair(&peers[0]);  // also disconnects that phone
    if (rc != 0) {
        // Still busy: delete and disconnect by hand.
        ESP_LOGW(TAG, "unpair oldest: rc=%d, deleting directly", rc);
        if (connected) {
            ble_gap_terminate(desc.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
        }
        rc = ble_store_util_delete_peer(&peers[0]);
    }
    ESP_LOGI(TAG, "replaced the oldest bond (rc=%d)", rc);
    return rc;
}

static int store_status(struct ble_store_status_event *event, void *arg)
{
    (void)arg;
    pp_pair_t decision = pp_pair_request(pairing_policy());
    switch (event->event_code) {
    case BLE_STORE_EVENT_FULL:
        // A pairing request while the store is full.
        if (decision == PP_PAIR_DENY) {
            ESP_LOGW(TAG, "pairing request refused: not pairable");
            return BLE_HS_ESTORE_CAP;
        }
        return 0;
    case BLE_STORE_EVENT_OVERFLOW:
        switch (event->overflow.obj_type) {
        case BLE_STORE_OBJ_TYPE_OUR_SEC:
        case BLE_STORE_OBJ_TYPE_PEER_SEC:
        case BLE_STORE_OBJ_TYPE_PEER_ADDR:
            if (decision == PP_PAIR_DENY) {
                ESP_LOGW(TAG, "bond store full outside the pairing window, not storing");
                return BLE_HS_ESTORE_CAP;
            }
            return replace_oldest_bond();
        default:
            // CCCDs and the like: never evict a bond for them. The app
            // subscribes again on every connection.
            return BLE_HS_ESTORE_CAP;
        }
    default:
        return BLE_HS_EUNKNOWN;
    }
}

// Notes a new bond: NimBLE writes the peer keys only when a pairing with
// bonding completes, just before it reports the encryption change.
static int store_write(int obj_type, const union ble_store_value *val)
{
    int rc = s_store_write(obj_type, val);
    if (rc == 0 && obj_type == BLE_STORE_OBJ_TYPE_PEER_SEC) {
        s_new_bond = true;
        s_new_bond_peer = val->sec.peer_addr;
    }
    return rc;
}

bool gatt_link_bonded(uint16_t conn_handle)
{
    struct ble_gap_conn_desc desc;
    if (ble_gap_conn_find(conn_handle, &desc) != 0 || !desc.sec_state.encrypted || !desc.sec_state.bonded ||
        desc.sec_state.key_size < 16) {
        return false;
    }
    // The bond may have been deleted since the link was encrypted.
    struct ble_store_key_sec key = {.peer_addr = desc.peer_id_addr};
    struct ble_store_value_sec value;
    return ble_store_read_peer_sec(&key, &value) == 0;
}

bool pairing_store_claim_new_bond(uint16_t conn)
{
    // The keys stored just before belong to this connection (with two phones
    // in a window, another one may re-encrypt in between).
    struct ble_gap_conn_desc desc;
    bool found = ble_gap_conn_find(conn, &desc) == 0;
    bool new_bond = s_new_bond && found && ble_addr_cmp(&s_new_bond_peer, &desc.peer_id_addr) == 0;
    if (s_new_bond && !new_bond) {
        ESP_LOGW(TAG, "connection %d encrypted while keys of another peer were just stored", conn);
    }
    if (new_bond) {
        s_new_bond = false;
        struct ble_store_key_sec key = {.peer_addr = desc.peer_id_addr};
        struct ble_store_value_sec value = {0};
        ble_store_read_peer_sec(&key, &value);
        ESP_LOGI(TAG, "new bond on connection %d (identity key %s)", conn,
                 value.irk_present ? "stored" : "not sent");
    }
    return new_bond;
}

void pairing_store_init(void)
{
    ble_hs_cfg.store_status_cb = store_status;
    s_store_write = ble_hs_cfg.store_write_cb;
    ble_hs_cfg.store_write_cb = store_write;
}
