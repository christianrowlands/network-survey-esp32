// BLE host setup and connection handling (advertising is in gap_adv.c).

#include <stdio.h>

#include "conn_track.h"
#include "esp_log.h"
#include "gatt_internal.h"
#include "gatt_server.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"

static const char *TAG = "gatt";

// Not declared in a public NimBLE header.
void ble_store_config_init(void);

uint8_t gatt_bt_address[6];
char gatt_short_id[5];

static char s_name[8];  // "NS-XXXX"
static uint8_t s_own_addr_type;
static volatile int s_conn_count;
static ct_state_t s_conns;  // connections reported to link and pairing (conn_track.h)
_Static_assert(CONFIG_BT_NIMBLE_MAX_CONNECTIONS <= CT_MAX_CONNS, "conn_track table too small");
static gatt_event_cb_t s_cb;
static void *s_cb_ctx;

void gap_emit(gatt_event_t event, uint16_t conn_handle)
{
    if (s_cb != NULL) {
        s_cb(event, conn_handle, s_cb_ctx);
    }
}

static void log_security(uint16_t conn)
{
    struct ble_gap_conn_desc desc;
    if (ble_gap_conn_find(conn, &desc) == 0) {
        ESP_LOGI(TAG, "security: encrypted=%d authenticated=%d bonded=%d key_size=%d",
                 desc.sec_state.encrypted, desc.sec_state.authenticated, desc.sec_state.bonded,
                 desc.sec_state.key_size);
    }
}

// Reports conn as connected at its first event: NimBLE may deliver
// ENC_CHANGE and SUBSCRIBE before CONNECT (conn_track.h).
static void conn_seen(uint16_t conn, const char *event)
{
    if (!ct_seen(&s_conns, conn)) {
        return;
    }
    gap_conns_publish(&s_conns);
    s_conn_count++;
    ESP_LOGI(TAG, "connected, handle %d (%d connected, at %s)", conn, s_conn_count, event);
    gap_link_on_connect(conn);  // 2M PHY and data length requests, parameter log
    if (gatt_link_hooks != NULL) {
        gatt_link_hooks->connected(conn);
    }
    gap_emit(GATT_EVENT_CONNECTED, conn);
    pairing_on_connect(conn);  // advertising continues only in a window
}

int gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status != 0) {
            ESP_LOGW(TAG, "connect failed: status=%d", event->connect.status);
            gap_advertise();
            return 0;
        }
        conn_seen(event->connect.conn_handle, "connect");
        return 0;

    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "disconnected, reason 0x%03x", event->disconnect.reason);
        if (!ct_gone(&s_conns, event->disconnect.conn.conn_handle)) {
            gap_advertise();  // never reported: nobody else knows it
            return 0;
        }
        gap_conns_publish(&s_conns);
        gap_link_on_disconnect(event->disconnect.conn.conn_handle);
        if (s_conn_count > 0) {
            s_conn_count--;
        }
        if (gatt_link_hooks != NULL) {
            gatt_link_hooks->disconnected(event->disconnect.conn.conn_handle);
        }
        gap_emit(GATT_EVENT_DISCONNECTED, event->disconnect.conn.conn_handle);
        pairing_on_disconnect(event->disconnect.conn.conn_handle);
        return 0;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        gap_advertise();
        return 0;

    case BLE_GAP_EVENT_ENC_CHANGE:
        conn_seen(event->enc_change.conn_handle, "encryption");
        ESP_LOGI(TAG, "encryption change: status=%d", event->enc_change.status);
        log_security(event->enc_change.conn_handle);
        pairing_on_enc_change(event->enc_change.conn_handle, event->enc_change.status);
        if (event->enc_change.status == 0) {
            gap_emit(GATT_EVENT_ENCRYPTED, event->enc_change.conn_handle);
        }
        return 0;

    case BLE_GAP_EVENT_REPEAT_PAIRING:
        conn_seen(event->repeat_pairing.conn_handle, "repeat pairing");
        return pairing_on_repeat_pairing(event->repeat_pairing.conn_handle);

    case BLE_GAP_EVENT_AUTHORIZE:
        // CCCD writes of the NS Board Service characteristics on an encrypted
        // link (NOTIFY_INDICATE_AUTHOR): only a bonded phone may subscribe.
        event->authorize.out_response = gatt_link_bonded(event->authorize.conn_handle)
                                            ? BLE_GAP_AUTHORIZE_ACCEPT
                                            : BLE_GAP_AUTHORIZE_REJECT;
        return 0;

    case BLE_GAP_EVENT_SUBSCRIBE: {
        conn_seen(event->subscribe.conn_handle, "subscribe");
        ESP_LOGI(TAG, "subscribe: attr %d notify=%d indicate=%d", event->subscribe.attr_handle,
                 event->subscribe.cur_notify, event->subscribe.cur_indicate);
        // Only the NS Board Service characteristics are bonded-only. Phones
        // subscribe to Service Changed before pairing, which is fine.
        gatt_chr_t chr = gatt_chr_from_handle(event->subscribe.attr_handle);
        if (chr == GATT_CHR_COUNT) {
            return 0;
        }
        bool enabled = event->subscribe.cur_notify || event->subscribe.cur_indicate;
        if (enabled && !gatt_link_bonded(event->subscribe.conn_handle)) {
            // The CCCD write is refused before this (AUTHORIZE above); this
            // only guards against a subscription restored for a stale bond.
            ESP_LOGW(TAG, "subscribe on an unbonded link, ignored");
            return 0;
        }
        if (gatt_link_hooks != NULL) {
            gatt_link_hooks->subscribed(event->subscribe.conn_handle, chr, enabled);
        }
        return 0;
    }

    case BLE_GAP_EVENT_NOTIFY_TX:
        // Indications report twice: 0 when queued, then EDONE (confirmed),
        // ETIMEOUT or another error. For a notification NimBLE raises this
        // inside ble_gatts_notify_custom, in the caller's task, as soon as the
        // stack took it: it is not a transmit-complete signal (the link task
        // already has the result from gatt_server_notify), so it is ignored.
        if (event->notify_tx.indication && event->notify_tx.status != 0 && gatt_link_hooks != NULL) {
            gatt_chr_t chr = gatt_chr_from_handle(event->notify_tx.attr_handle);
            if (chr != GATT_CHR_COUNT) {
                gatt_link_hooks->indicate_done(event->notify_tx.conn_handle, chr, event->notify_tx.status);
            }
        }
        return 0;

    case BLE_GAP_EVENT_MTU:
        ESP_LOGI(TAG, "MTU %d", event->mtu.value);
        return 0;

    case BLE_GAP_EVENT_PHY_UPDATE_COMPLETE:
        gap_link_on_phy(event->phy_updated.conn_handle, event->phy_updated.status, event->phy_updated.tx_phy,
                        event->phy_updated.rx_phy);
        return 0;

    case BLE_GAP_EVENT_DATA_LEN_CHG:
        gap_link_on_data_len(event->data_len_chg.conn_handle, event->data_len_chg.max_tx_octets,
                             event->data_len_chg.max_rx_octets);
        return 0;

    case BLE_GAP_EVENT_CONN_UPDATE:
        gap_link_on_conn_update(event->conn_update.conn_handle, event->conn_update.status);
        return 0;

    default:
        return 0;
    }
}

static void on_sync(void)
{
    int rc = ble_hs_util_ensure_addr(0);
    if (rc == 0) {
        rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
    }
    uint8_t addr[6] = {0};
    if (rc == 0) {
        rc = ble_hs_id_copy_addr(s_own_addr_type, addr, NULL);
    }
    if (rc != 0) {
        ESP_LOGE(TAG, "no BLE identity address: rc=%d", rc);
        return;
    }
    // NimBLE stores addresses least significant byte first.
    for (int i = 0; i < 6; i++) {
        gatt_bt_address[i] = addr[5 - i];
    }
    snprintf(gatt_short_id, sizeof(gatt_short_id), "%02X%02X", addr[1], addr[0]);
    snprintf(s_name, sizeof(s_name), "NS-%s", gatt_short_id);
    ble_svc_gap_device_name_set(s_name);
    ESP_LOGI(TAG, "BLE address %02X:%02X:%02X:%02X:%02X:%02X, name %s", gatt_bt_address[0],
             gatt_bt_address[1], gatt_bt_address[2], gatt_bt_address[3], gatt_bt_address[4],
             gatt_bt_address[5], s_name);

    gap_link_on_sync();  // 2M PHY and 251-octet PDUs as defaults

    gap_adv_on_sync(s_name, s_own_addr_type);
    pairing_on_sync();  // counts bonds and advertises
}

static void on_reset(int reason)
{
    gap_adv_on_reset();
    // The host forgets its connections without reporting their ends.
    ct_init(&s_conns);
    gap_conns_publish(&s_conns);
    gap_link_reset();
    s_conn_count = 0;
    pairing_on_reset();
    ESP_LOGW(TAG, "host reset, reason %d", reason);
}

static void host_task(void *param)
{
    (void)param;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

esp_err_t gatt_server_init(gatt_event_cb_t cb, void *ctx)
{
    s_cb = cb;
    s_cb_ctx = ctx;

    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init: %s", esp_err_to_name(err));
        return err;
    }

    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    gap_adv_init();
    gap_conns_init();
    gap_link_init();

    // LE Secure Connections, Just Works, bonding, encryption and identity keys
    // both ways (the phone's IRK lets the board resolve its private address).
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_NO_INPUT_OUTPUT;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 0;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    int rc = gatt_svc_register();
    if (rc != 0) {
        ESP_LOGE(TAG, "GATT registration: rc=%d", rc);
        return ESP_FAIL;
    }
    ble_store_config_init();  // bonds in NVS (CONFIG_BT_NIMBLE_NVS_PERSIST)
    pairing_init();           // bond gate on top of the store

    nimble_port_freertos_init(host_task);
    return ESP_OK;
}

const char *gatt_server_short_id(void)
{
    return gatt_short_id;
}

int gatt_server_connection_count(void)
{
    return s_conn_count;
}
