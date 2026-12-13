// Advertising: the manufacturer data and scan response, started, refreshed
// and stopped as the pairing policy says (pairing_advertising).

#include <string.h>

#include "board.h"
#include "esp_log.h"
#include "gatt_internal.h"
#include "gatt_server.h"
#include "host/ble_hs.h"
#include "nimble/nimble_port.h"
#include "ns_board.pb.h"

static const char *TAG = "gatt";

#define COMPANY_ID 0xFFFF  // Bluetooth SIG test value until a registered ID exists
#define ADV_FLAG_GPS 0x04
#define ADV_FLAG_5GHZ 0x08

// 152.5 to 211.25 ms, intervals Apple recommends for accessories.
#define ADV_ITVL_MIN 244
#define ADV_ITVL_MAX 338

// Advertising uses the extended advertising API (needed for extended
// scanning) with legacy PDUs, so phones see a plain ADV_IND as before.
#define ADV_INSTANCE 0

static struct ble_npl_event s_adv_ev;
static bool s_adv_ready;  // the advertising event is initialized
static bool s_synced;     // host task
static const char *s_name;
static uint8_t s_own_addr_type;

void gap_adv_stop(void)
{
    // Sends the disable even when the host thinks the set is idle; EINVAL
    // only means it was never configured.
    ble_gap_ext_adv_stop(ADV_INSTANCE);
}

// Advertising or scan response data from fields (the mbuf is consumed).
static int set_adv_data(const struct ble_hs_adv_fields *fields, bool scan_rsp)
{
    struct os_mbuf *om = os_msys_get_pkthdr(BLE_HS_ADV_MAX_SZ, 0);
    if (om == NULL) {
        return BLE_HS_ENOMEM;
    }
    int rc = ble_hs_adv_set_fields_mbuf(fields, om);
    if (rc != 0) {
        os_mbuf_free_chain(om);
        return rc;
    }
    return scan_rsp ? ble_gap_ext_adv_rsp_set_data(ADV_INSTANCE, om) : ble_gap_ext_adv_set_data(ADV_INSTANCE, om);
}

// Starts, refreshes or stops advertising as the pairing policy says: one phone
// at a time, a second one only while the pairing window is open. Host task.
static void advertise_now(struct ble_npl_event *ev)
{
    (void)ev;
    if (!s_synced || gap_conns_off()) {
        return;
    }
    gap_adv_stop();
    pp_adv_t mode = pairing_advertising();
    if (!mode.on) {
        return;
    }
    uint8_t flags = mode.flags;  // PP_ADV_FLAG_PAIRABLE, PP_ADV_FLAG_HAS_BOND
    if (board_gps_present()) {
        flags |= ADV_FLAG_GPS;
    }
    if (board_has_5ghz()) {
        flags |= ADV_FLAG_5GHZ;
    }
    const uint8_t mfg[5] = {
        COMPANY_ID & 0xFF, COMPANY_ID >> 8, ns_board_v1_ProtocolVersion_PROTOCOL_VERSION_MAJOR, flags,
        (uint8_t)board_model(),
    };

    struct ble_hs_adv_fields adv = {0};
    adv.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    adv.uuids128 = &gatt_svc_uuid;
    adv.num_uuids128 = 1;
    adv.uuids128_is_complete = 1;
    adv.mfg_data = mfg;
    adv.mfg_data_len = sizeof(mfg);

    struct ble_hs_adv_fields rsp = {0};
    rsp.name = (const uint8_t *)s_name;
    rsp.name_len = strlen(s_name);
    rsp.name_is_complete = 1;

    // Connectable and scannable undirected legacy advertising (ADV_IND).
    struct ble_gap_ext_adv_params params = {
        .connectable = 1,
        .scannable = 1,
        .legacy_pdu = 1,
        .itvl_min = ADV_ITVL_MIN,
        .itvl_max = ADV_ITVL_MAX,
        .own_addr_type = s_own_addr_type,
        .primary_phy = BLE_HCI_LE_PHY_1M,
        .secondary_phy = BLE_HCI_LE_PHY_1M,
        .tx_power = 127,  // controller default
    };
    int rc = ble_gap_ext_adv_configure(ADV_INSTANCE, &params, NULL, gap_event, NULL);
    if (rc == 0 && s_own_addr_type == BLE_OWN_ADDR_RANDOM) {
        ble_addr_t addr = {.type = BLE_ADDR_RANDOM};
        rc = ble_hs_id_copy_addr(BLE_ADDR_RANDOM, addr.val, NULL);
        if (rc == 0) {
            rc = ble_gap_ext_adv_set_addr(ADV_INSTANCE, &addr);
        }
    }
    if (rc == 0) {
        rc = set_adv_data(&adv, false);
    }
    if (rc == 0) {
        rc = set_adv_data(&rsp, true);
    }
    if (rc != 0) {
        ESP_LOGE(TAG, "advertising setup: rc=%d", rc);
        return;
    }
    rc = ble_gap_ext_adv_start(ADV_INSTANCE, 0, 0);
    if (rc != 0) {
        ESP_LOGE(TAG, "advertising start: rc=%d", rc);
        return;
    }
    ESP_LOGI(TAG, "advertising as %s (flags 0x%02x)", s_name, flags);
}

// Runs advertise_now from the host queue, after the event being handled. With
// extended advertising a connection arrives as CONNECT and then ADV_COMPLETE
// for the same set within one HCI event; refreshing in between would leave
// the host and controller disagreeing about the set's state.
void gap_advertise(void)
{
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &s_adv_ev);
}

void gatt_server_refresh_advertising(void)
{
    if (s_adv_ready) {
        gap_advertise();  // safe from any task: only posts to the host queue
    }
}

void gap_adv_init(void)
{
    ble_npl_event_init(&s_adv_ev, advertise_now, NULL);
    s_adv_ready = true;
}

void gap_adv_on_sync(const char *name, uint8_t own_addr_type)
{
    s_name = name;
    s_own_addr_type = own_addr_type;
    s_synced = true;
}

void gap_adv_on_reset(void)
{
    s_synced = false;
}
