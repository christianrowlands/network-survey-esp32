// GATT callbacks (NimBLE host task). They queue events for the link task and
// keep Control writes in a few request slots until the link task takes them.
// Lifecycle events have queue places of their own (link_ctl.h); a Control
// write or a connection update only needs the link task woken once, so it
// queues one WAKE for any number of them and leaves its data in a slot.

#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "gatt_server.h"
#include "host/ble_hs.h"
#include "link_internal.h"
#include "pb_encode.h"

static const char *TAG = "link";

#define CTL_SLOTS 4
#define EVENT_DEPTH 32
#define UPD_SLOTS CONFIG_BT_NIMBLE_MAX_CONNECTIONS

typedef struct {
    volatile bool used;
    volatile bool ready;
    volatile bool taken;  // being copied out by the link task
    bool no_resp;         // AckRecords: never answered (link_ctl_no_response)
    uint16_t conn;
    uint16_t len;
    uint32_t order;
    uint8_t data[LINK_CTL_MAX];
} ctl_slot_t;

// The latest connection update result of a connection, not yet taken.
typedef struct {
    bool pending;
    uint16_t conn;
    int16_t status;
} upd_slot_t;

static QueueHandle_t s_events;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;  // Control and update slots
static ctl_slot_t s_slots[CTL_SLOTS];
static uint32_t s_slot_order;
static upd_slot_t s_upd[UPD_SLOTS];
static volatile bool s_wake_queued;  // a WAKE is queued and not yet received

static link_ota_write_t s_ota_write;

// Never blocks: indicate_done can come from inside a NimBLE call the link
// task itself makes. A lost lifecycle event is repaired by the link task's
// connection check (link_peer_check).
static bool post(const link_event_t *ev)
{
    link_event_type_t type = (link_event_type_t)ev->type;
    if (link_ev_may_post(type, (unsigned)uxQueueSpacesAvailable(s_events)) && xQueueSend(s_events, ev, 0) == pdTRUE) {
        return true;
    }
    if (link_ev_lifecycle(type)) {
        ESP_LOGE(TAG, "event queue full, event %d of %u lost", ev->type, (unsigned)ev->conn);
    } else if (type != LINK_EV_WAKE) {
        ESP_LOGW(TAG, "event queue full, event %d lost", ev->type);
    }
    return false;
}

// One WAKE in the queue at a time: the link task takes every waiting
// request and update when it gets it (and every 20 ms anyway).
static void wake(void)
{
    if (!__atomic_exchange_n(&s_wake_queued, true, __ATOMIC_ACQ_REL) && !post(&(link_event_t){.type = LINK_EV_WAKE})) {
        __atomic_store_n(&s_wake_queued, false, __ATOMIC_RELEASE);
    }
}

static void free_slots_of(uint16_t conn)
{
    taskENTER_CRITICAL(&s_mux);
    for (int i = 0; i < CTL_SLOTS; i++) {
        if (s_slots[i].used && !s_slots[i].taken && s_slots[i].conn == conn) {
            s_slots[i].used = false;
            s_slots[i].ready = false;
        }
    }
    for (int i = 0; i < UPD_SLOTS; i++) {
        if (s_upd[i].conn == conn) {
            s_upd[i].pending = false;  // a reused handle must not get it
        }
    }
    taskEXIT_CRITICAL(&s_mux);
}

static void hook_connected(uint16_t conn)
{
    post(&(link_event_t){.type = LINK_EV_CONNECTED, .conn = conn});
}

static void hook_disconnected(uint16_t conn)
{
    free_slots_of(conn);
    post(&(link_event_t){.type = LINK_EV_DISCONNECTED, .conn = conn});
}

static void hook_subscribed(uint16_t conn, gatt_chr_t chr, bool enabled)
{
    post(&(link_event_t){.type = LINK_EV_SUBSCRIBED, .conn = conn, .chr = (uint8_t)chr, .enabled = enabled});
}

static void hook_indicate_done(uint16_t conn, gatt_chr_t chr, int status)
{
    post(&(link_event_t){.type = LINK_EV_INDICATE_DONE, .conn = conn, .chr = (uint8_t)chr, .status = (int16_t)status});
}

// Keeps the latest result per connection: the board has at most one request
// of its own in flight, so only the phone's own updates can be merged.
static void hook_conn_updated(uint16_t conn, int status)
{
    upd_slot_t *slot = NULL;
    taskENTER_CRITICAL(&s_mux);
    for (int i = 0; i < UPD_SLOTS; i++) {
        if (s_upd[i].pending && s_upd[i].conn == conn) {
            slot = &s_upd[i];
            break;
        }
        if (!s_upd[i].pending && slot == NULL) {
            slot = &s_upd[i];
        }
    }
    if (slot != NULL) {
        slot->pending = true;
        slot->conn = conn;
        slot->status = (int16_t)status;
    }
    taskEXIT_CRITICAL(&s_mux);
    if (slot == NULL) {
        ESP_LOGW(TAG, "connection update of %u lost", (unsigned)conn);
        return;
    }
    wake();
}

static int hook_write(uint16_t conn, gatt_chr_t chr, const uint8_t *data, uint16_t len)
{
    if (chr == GATT_CHR_OTA) {
        if (s_ota_write != NULL) {
            s_ota_write(conn, data, len);
        }
        return 0;
    }
    if (chr != GATT_CHR_CONTROL || len > LINK_CTL_MAX) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    ctl_slot_t *slot = NULL;
    taskENTER_CRITICAL(&s_mux);
    for (int i = 0; i < CTL_SLOTS && slot == NULL; i++) {
        if (!s_slots[i].used) {
            slot = &s_slots[i];
            slot->used = true;
            slot->ready = false;
        }
    }
    taskEXIT_CRITICAL(&s_mux);
    if (slot == NULL) {
        return BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    slot->conn = conn;
    slot->len = len;
    slot->no_resp = link_ctl_no_response(data, len);
    memcpy(slot->data, data, len);
    taskENTER_CRITICAL(&s_mux);
    slot->order = ++s_slot_order;
    slot->ready = true;
    taskEXIT_CRITICAL(&s_mux);
    wake();
    return 0;
}

static const gatt_link_hooks_t s_hooks = {
    .connected = hook_connected,
    .disconnected = hook_disconnected,
    .subscribed = hook_subscribed,
    .indicate_done = hook_indicate_done,
    .write = hook_write,
    .conn_updated = hook_conn_updated,
};

void link_set_ota_write_handler(link_ota_write_t handler)
{
    s_ota_write = handler;
}

bool link_send_ota_ack(uint16_t conn, const ns_board_v1_OtaAck *ack)
{
    link_event_t ev = {.type = LINK_EV_OTA_ACK, .conn = conn};
    pb_ostream_t os = pb_ostream_from_buffer(ev.data, sizeof(ev.data));
    if (!pb_encode(&os, ns_board_v1_OtaAck_fields, ack)) {
        return false;
    }
    ev.len = (uint8_t)os.bytes_written;
    return post(&ev);
}

// Oldest ready Control request of conn, copied out and released.
bool link_gatt_take_request(uint16_t conn, bool no_resp_only, uint8_t *out, size_t *len)
{
    taskENTER_CRITICAL(&s_mux);
    ctl_slot_t *best = NULL;
    for (int i = 0; i < CTL_SLOTS; i++) {
        ctl_slot_t *s = &s_slots[i];
        if (s->used && s->ready && s->conn == conn && (s->no_resp || !no_resp_only) &&
            (best == NULL || s->order < best->order)) {
            best = s;
        }
    }
    if (best != NULL) {
        best->ready = false;
        best->taken = true;  // keeps the slot from being freed or reused
    }
    taskEXIT_CRITICAL(&s_mux);
    if (best == NULL) {
        return false;
    }
    // Copy with interrupts on, then release the slot.
    *len = best->len;
    memcpy(out, best->data, best->len);
    taskENTER_CRITICAL(&s_mux);
    best->taken = false;
    best->used = false;
    taskEXIT_CRITICAL(&s_mux);
    return true;
}

bool link_gatt_take_conn_update(uint16_t *conn, int *status)
{
    bool found = false;
    taskENTER_CRITICAL(&s_mux);
    for (int i = 0; i < UPD_SLOTS && !found; i++) {
        if (s_upd[i].pending) {
            s_upd[i].pending = false;
            *conn = s_upd[i].conn;
            *status = s_upd[i].status;
            found = true;
        }
    }
    taskEXIT_CRITICAL(&s_mux);
    return found;
}

bool link_gatt_next_event(link_event_t *ev, TickType_t wait)
{
    if (xQueueReceive(s_events, ev, wait) != pdTRUE) {
        return false;
    }
    if (ev->type == LINK_EV_WAKE) {
        // Before the caller looks at the slots: a write after this queues a
        // new WAKE, one before it is taken by that look.
        __atomic_store_n(&s_wake_queued, false, __ATOMIC_RELEASE);
    }
    return true;
}

esp_err_t link_gatt_init(void)
{
    s_events = xQueueCreate(EVENT_DEPTH, sizeof(link_event_t));
    if (s_events == NULL) {
        return ESP_ERR_NO_MEM;
    }
    gatt_server_set_link_hooks(&s_hooks);
    return ESP_OK;
}
