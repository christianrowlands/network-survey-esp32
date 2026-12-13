// Shared between the files of the gatt_server component (gap.c, gap_adv.c,
// gap_conns.c, gap_link.c, gatt_svc.c, pairing.c, pairing_store.c). Not part
// of the component API.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "conn_track.h"
#include "gatt_server.h"
#include "host/ble_uuid.h"
#include "pairing_policy.h"

// 72AAxxxx-0D8E-4D18-8877-63C24ABE28D2, little-endian byte order.
#define NS_UUID(x)                                                                                  \
    BLE_UUID128_INIT(0xD2, 0x28, 0xBE, 0x4A, 0xC2, 0x63, 0x77, 0x88, 0x18, 0x4D, 0x8E, 0x0D,      \
                     (x) & 0xFF, ((x) >> 8) & 0xFF, 0xAA, 0x72)

extern const ble_uuid128_t gatt_svc_uuid;

// Value handles of the notify/indicate characteristics, by gatt_chr_t.
extern uint16_t gatt_chr_handles[GATT_CHR_COUNT];

// Link layer callbacks (NULL until set).
extern const gatt_link_hooks_t *gatt_link_hooks;

// gatt_chr_t of a value handle, or GATT_CHR_COUNT if it is none of ours.
gatt_chr_t gatt_chr_from_handle(uint16_t attr_handle);

int gatt_svc_register(void);

// Link is encrypted with keys from a stored bond (protocol.md "Encrypted,
// bonded"): the bond must still be in the store.
bool gatt_link_bonded(uint16_t conn_handle);

// gap.c, host task only: the GAP event handler (advertising and
// connections) and the component's event callback.
struct ble_gap_event;
int gap_event(struct ble_gap_event *event, void *arg);
void gap_emit(gatt_event_t event, uint16_t conn_handle);

// gap_adv.c, host task only. gap_advertise applies the pairing policy's
// advertising mode shortly after (from the host queue); gap_adv_stop stops it
// at once. gap_adv_init runs before the host starts; gap_adv_on_sync gives
// the name and address type once the host has synced (name must stay valid).
void gap_advertise(void);
void gap_adv_stop(void);
void gap_adv_init(void);
void gap_adv_on_sync(const char *name, uint8_t own_addr_type);
void gap_adv_on_reset(void);

// gap_conns.c: the connection list for other tasks, the RSSI and soft-off.
// gap_conns_init runs before the host starts; the rest is host task only.
void gap_conns_init(void);
void gap_conns_publish(const ct_state_t *conns);  // after every change to gap.c's list
bool gap_conns_off(void);                         // soft-off began: never advertise again

// gap_link.c: link parameters per connection and the board's parameter
// requests (gatt_server_conn_params, gatt_server_request_conn_params).
// gap_link_init runs before the host starts; the rest is host task only.
void gap_link_init(void);
void gap_link_on_sync(void);
void gap_link_reset(void);
void gap_link_on_connect(uint16_t conn);  // requests 2M PHY and DLE, logs the parameters
void gap_link_on_disconnect(uint16_t conn);
void gap_link_on_conn_update(uint16_t conn, int status);
void gap_link_on_phy(uint16_t conn, int status, uint8_t tx_phy, uint8_t rx_phy);
void gap_link_on_data_len(uint16_t conn, uint16_t tx_octets, uint16_t rx_octets);

// pairing.c: bond policy glue, host task only (pairing_init before the host
// starts, after ble_store_config_init).
void pairing_init(void);
void pairing_on_sync(void);
void pairing_on_reset(void);
void pairing_on_connect(uint16_t conn);
void pairing_on_disconnect(uint16_t conn);
void pairing_on_enc_change(uint16_t conn, int status);
int pairing_on_repeat_pairing(uint16_t conn);  // BLE_GAP_REPEAT_PAIRING_*
pp_adv_t pairing_advertising(void);
pp_state_t *pairing_policy(void);       // the policy state, for pairing_store.c
void pairing_update_bonded_mask(void);  // after a policy change made outside pairing.c

// pairing_store.c: the bond store side, host task only. pairing_store_init
// installs the store callbacks (after ble_store_config_init);
// pairing_store_claim_new_bond tells whether keys stored just before the
// encryption change of conn belong to it (and forgets them).
void pairing_store_init(void);
int pairing_store_count_bonds(void);
void pairing_store_wipe(void);  // unpairs and deletes every bond
bool pairing_store_claim_new_bond(uint16_t conn);

// Board identity, filled by gap.c at host sync.
extern uint8_t gatt_bt_address[6];  // printed order, most significant byte first
extern char gatt_short_id[5];
