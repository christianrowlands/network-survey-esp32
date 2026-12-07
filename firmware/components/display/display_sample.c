// The board's state for the screen: counts distinct APs, clients and BLE
// devices from the records, samples every module the screen reports on, and
// keeps the short histories (counts per minute, frames/s, visited channels)
// and the summary of the last survey. Only the screen task calls
// display_sample; the record hooks run in other tasks.

#include "display_sample.h"

#include <string.h>

#include "board.h"
#include "channel_planner.h"
#include "display.h"
#include "display_stats.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "gatt_server.h"
#include "gps.h"
#include "heard.h"
#include "link.h"
#include "ota.h"
#include "power.h"
#include "sdkconfig.h"
#include "sniffer.h"

#define BATTERY_ON_MS 2000  // battery reads while the screen is lit (the gauge caches 2 s)
#if CONFIG_NS_DISPLAY_LOG_CURRENT
#define BATTERY_OFF_MS 2000  // measuring: the 60 s current log wants every read
#else
#define BATTERY_OFF_MS 30000  // battery reads while the screen is dark
#endif
#define RSSI_EVERY_MS 2000
#define AP_SLOTS 4096
#define CLIENT_SLOTS 8192
#define BLE_SLOTS 4096

#ifdef CONFIG_NS_AUTO_OFF_MIN
#define AUTO_OFF_MIN CONFIG_NS_AUTO_OFF_MIN
#else
#define AUTO_OFF_MIN 0
#endif

_Static_assert(DM_CHANNELS == CP_INDEX_COUNT, "the hop strip has one cell per channel index");
_Static_assert(DM_CHANNELS_24 == CP_INDEX_24_COUNT, "2.4 GHz cells come first");

// The tables are in PSRAM, so a mutex rather than a critical section: no
// interrupts masked during a cache miss. Record producers never wait for it.
static SemaphoreHandle_t s_heard_lock;
static volatile bool s_counting;
static heard_set_t s_aps, s_clients, s_ble;

// Set by the link task when a survey starts; the screen task starts its
// histories over when it sees a new value.
static volatile uint64_t s_survey_start_ms;

// Screen task only.
static uint64_t s_hist_start_ms = UINT64_MAX;
static ds_counts_t s_counts;
static ds_spark_t s_spark;
static ds_visited_t s_visited;
static dm_last_survey_t s_last;
static bool s_gps_seen;

void display_on_record(const ns_board_v1_Record *rec)
{
    heard_set_t *set = NULL;
    const uint8_t *mac = NULL;
    switch (rec->which_kind) {
    case ns_board_v1_Record_ap_tag:
        set = &s_aps;
        mac = rec->kind.ap.bssid;
        break;
    case ns_board_v1_Record_client_tag:
        set = &s_clients;
        mac = rec->kind.client.client_mac;
        break;
    case ns_board_v1_Record_ble_tag:
        set = &s_ble;
        mac = rec->kind.ble.address;
        break;
    default:
        return;
    }
    if (!s_counting) {
        return;
    }
    // Busy (the screen is reading the counts): skip. The same address comes
    // again in the next dwell or scan window.
    if (xSemaphoreTake(s_heard_lock, 0) == pdTRUE) {
        heard_add(set, mac);
        xSemaphoreGive(s_heard_lock);
    }
}

void display_survey_started(void)
{
    s_survey_start_ms = link_mono_ms();
    if (!s_counting) {
        return;
    }
    xSemaphoreTake(s_heard_lock, portMAX_DELAY);  // O(1), held briefly
    heard_clear(&s_aps);
    heard_clear(&s_clients);
    heard_clear(&s_ble);
    xSemaphoreGive(s_heard_lock);
}

static void heard_alloc(heard_set_t *set, uint32_t cap)
{
    uint64_t *slots = heap_caps_calloc(cap, sizeof(uint64_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (slots == NULL) {
        cap /= 16;  // no PSRAM: a smaller table in internal RAM
        slots = heap_caps_calloc(cap, sizeof(uint64_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    heard_init(set, slots, slots != NULL ? cap : 0);
}

esp_err_t display_sample_init(void)
{
    s_heard_lock = xSemaphoreCreateMutex();
    if (s_heard_lock == NULL) {
        return ESP_ERR_NO_MEM;
    }
    heard_alloc(&s_aps, AP_SLOTS);
    heard_alloc(&s_clients, CLIENT_SLOTS);
    heard_alloc(&s_ble, BLE_SLOTS);
    s_counting = true;  // the tables and the lock are ready
    return ESP_OK;
}

// --- per-module reads ---

typedef struct {
    uint32_t last_rx;
    uint64_t last_ms;
    uint32_t per_s;
} rate_t;

static uint32_t frames_per_s(rate_t *r, uint64_t now)
{
    sniffer_stats_t st;
    sniffer_get_stats(&st);
    if (r->last_ms == 0 || now - r->last_ms >= 1000) {
        r->per_s = r->last_ms == 0 ? 0 : (uint32_t)((uint64_t)(st.rx_frames - r->last_rx) * 1000 / (now - r->last_ms));
        r->last_rx = st.rx_frames;
        r->last_ms = now;
    }
    return r->per_s;
}

// True when this call read the gauge: the power policy takes each read once.
static bool read_battery(dm_input_t *in, const dm_input_t *prev, uint64_t now, bool screen_on)
{
    static uint64_t last_ms;
    static bool read_once;
    in->has_battery = board_has_battery();
    if (read_once && now - last_ms < (screen_on ? BATTERY_ON_MS : BATTERY_OFF_MS)) {
        in->battery_percent = prev->battery_percent;
        in->battery_mv = prev->battery_mv;
        in->charging = prev->charging;
        in->battery_ma_known = prev->battery_ma_known;
        in->battery_ma = prev->battery_ma;
        return false;
    }
    last_ms = now;
    read_once = true;
    board_battery_t b;
    if (in->has_battery && board_battery_read(&b) == ESP_OK) {
        in->battery_percent = b.percent;
        in->battery_mv = b.mv;
        in->charging = b.charging;
        in->battery_ma_known = true;
        in->battery_ma = b.current_ma;
        return true;
    }
    in->battery_percent = -1;
    return false;
}

// Each call asks the BLE host task for an HCI round trip (and answers with
// the previous one), so only every RSSI_EVERY_MS and only while the screen
// shows it.
static void read_rssi(dm_input_t *in, const dm_input_t *prev, uint64_t now, bool screen_on)
{
    static uint64_t last_ms;
    if (in->connections == 0) {
        return;
    }
    if (!screen_on || (last_ms != 0 && now - last_ms < RSSI_EVERY_MS)) {
        in->rssi_known = prev->rssi_known;
        in->rssi_dbm = prev->rssi_dbm;
        return;
    }
    last_ms = now;
    in->rssi_known = gatt_server_conn_rssi(&in->rssi_dbm);
}

// The histories: a new survey starts them over; a survey that ended leaves
// its summary for the idle screens.
static void update_survey(dm_input_t *in, const dm_input_t *prev, uint64_t now)
{
    uint64_t start = s_survey_start_ms;
    bool surveying = in->state == DM_STATE_SURVEYING;
    if (surveying && start != s_hist_start_ms) {
        s_hist_start_ms = start;
        ds_counts_reset(&s_counts);
        ds_spark_reset(&s_spark);
        ds_visited_reset(&s_visited);
    }
    if (!surveying && prev->state == DM_STATE_SURVEYING) {
        s_last.valid = true;
        s_last.ended_ms = now;
        s_last.ran_ms = now > prev->survey_start_ms ? now - prev->survey_start_ms : 0;
        s_last.aps = in->aps;  // the counts stay until the next survey starts
        s_last.clients = in->clients;
        s_last.ble_devices = in->ble_devices;
        s_last.full = in->counts_full;
        s_last.ble_on = prev->ble_on;
    }
    in->survey_start_ms = start;
    in->last_survey = s_last;

    uint64_t mask = 0;
    sniffer_take_visited(&mask);
    in->visited_mask = ds_visited_update(&s_visited, mask, now);
    int index = channel_planner_index(in->channel);
    in->channel_index = (int8_t)index;
    if (surveying) {
        ds_counts_push(&s_counts, now, in->aps, in->clients, in->ble_devices);
        ds_spark_push(&s_spark, now, in->frames_per_s);
    }
    in->aps_per_min = ds_counts_per_min(&s_counts, 0);
    in->clients_per_min = ds_counts_per_min(&s_counts, 1);
    in->ble_per_min = ds_counts_per_min(&s_counts, 2);
    in->fps_hist_count = ds_spark_copy(&s_spark, in->fps_hist);
}

bool display_sample(dm_input_t *in, const dm_input_t *prev, bool screen_on)
{
    static rate_t rate;
    uint64_t now = link_mono_ms();
    memset(in, 0, sizeof(*in));
    in->now_ms = now;
    in->ready = gatt_server_ready();
    strlcpy(in->short_id, gatt_server_short_id(), sizeof(in->short_id));
    strlcpy(in->firmware, esp_app_get_description()->version, sizeof(in->firmware));
    in->has_5ghz = board_has_5ghz();
#if CONFIG_NS_DISPLAY_FLIP
    in->flip = true;
#endif
    in->can_power_off = power_off_supported();
    in->auto_off_min = AUTO_OFF_MIN;
    in->error = (ui_io_led_mask() & (1u << UI_LED_ERROR)) != 0;
    in->time_left_min = -1;

    ns_board_v1_BoardState st = link_board_state();
    in->state = st == ns_board_v1_BoardState_BOARD_STATE_SURVEYING ? DM_STATE_SURVEYING
                : st == ns_board_v1_BoardState_BOARD_STATE_OTA     ? DM_STATE_OTA
                                                                   : DM_STATE_IDLE;
    in->connections = gatt_server_connection_count();
    in->bonds = gatt_server_bond_count();
    in->pairable = gatt_server_pairable();
    in->window_left_ms = gatt_server_pairing_window_left_ms();
    read_rssi(in, prev, now, screen_on);

    in->channel = (uint8_t)sniffer_current_channel();
    ns_board_v1_Configure cfg;
    link_get_config(&cfg);
    in->ble_only = cfg.role == ns_board_v1_Role_ROLE_BLE_SNIFFER;
    in->ble_on = cfg.ble || in->ble_only;
    if (in->state == DM_STATE_SURVEYING) {
        in->frames_per_s = frames_per_s(&rate, now);
    } else {
        rate.last_ms = 0;  // start over at the next survey
    }
    xSemaphoreTake(s_heard_lock, portMAX_DELAY);
    in->aps = s_aps.count;
    in->clients = s_clients.count;
    in->ble_devices = s_ble.count;
    in->counts_full = s_aps.full || s_clients.full || s_ble.full;
    xSemaphoreGive(s_heard_lock);
    in->orphan_left_ms = link_orphan_left_ms();
    in->buffered_percent = link_buffered_percent();
    in->last_sent_ms = link_last_sent_ms();
    in->records_sent = link_records_sent();
    if (!ota_progress(&in->ota_done, &in->ota_total)) {
        in->ota_done = in->ota_total = 0;
    }
    update_survey(in, prev, now);

    bool fresh = read_battery(in, prev, now, screen_on);
    ns_board_v1_GpsState gps = gps_state();
    bool gps_present = board_gps_present();
    s_gps_seen = s_gps_seen || gps_present;
    in->gps_seen = s_gps_seen;
    in->gps = !gps_present                                 ? DM_GPS_NONE
              : gps == ns_board_v1_GpsState_GPS_STATE_FIX ? DM_GPS_FIX
                                                          : DM_GPS_NO_FIX;
    in->gps_sats = gps_present ? gps_satellites() : 0;
    in->boot_held = ui_io_boot_hold(&in->held_ms, &in->held_at_boot);
    return fresh;
}
