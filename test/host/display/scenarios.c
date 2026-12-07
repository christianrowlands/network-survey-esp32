// The board states behind each reference render (see scenarios.h). Values
// are the ones the reference renders show.

#include "scenarios.h"

#include <stdlib.h>
#include <string.h>

#define MIN_MS 60000ULL
#define HOUR_MS (60 * MIN_MS)
#define NOW_MS (2 * HOUR_MS + 14 * MIN_MS + 5000)

dm_input_t scenario_base(void)
{
    dm_input_t in;
    memset(&in, 0, sizeof(in));
    in.now_ms = NOW_MS;
    strcpy(in.short_id, "A1B2");
    strcpy(in.firmware, "1.5.0");
    in.has_5ghz = true;
    in.can_power_off = true;
    in.auto_off_min = 30;
    in.ready = true;
    in.bonds = 1;
    in.channel_index = -1;
    in.aps_per_min = in.clients_per_min = in.ble_per_min = -1;
    in.has_battery = true;
    in.battery_percent = 87;
    in.battery_mv = 3920;
    in.battery_ma_known = true;
    in.battery_ma = -142;
    in.time_left_min = 7 * 60 + 20;
    in.gps = DM_GPS_FIX;
    in.gps_sats = 9;
    in.gps_seen = true;
    in.last_survey.valid = true;
    in.last_survey.ended_ms = NOW_MS - 18 * MIN_MS;
    in.last_survey.ran_ms = HOUR_MS + 42 * MIN_MS + 10000;
    in.last_survey.aps = 1284;
    in.last_survey.clients = 3921;
    in.last_survey.ble_devices = 212;
    in.last_survey.ble_on = true;
    return in;
}

dm_input_t scenario_input(const scenario_t *s)
{
    dm_input_t in = scenario_base();
    s->fill(&in);
    return in;
}

static void connected(dm_input_t *in)
{
    in->connections = 1;
}

static void surveying(dm_input_t *in)
{
    in->connections = 1;
    in->state = DM_STATE_SURVEYING;
    in->survey_start_ms = in->now_ms - (HOUR_MS + 2 * MIN_MS + 34000);
    in->channel = 9;
    in->channel_index = 8;
    in->ble_on = true;
    in->aps = 1284;
    in->clients = 3921;
    in->ble_devices = 212;
    in->aps_per_min = 12;
    in->clients_per_min = 40;
    in->ble_per_min = 0;
    in->last_sent_ms = in->now_ms - 2000;
    in->records_sent = 48000;
    in->frames_per_s = 412;
    in->rssi_known = true;
    in->rssi_dbm = -61;
    // Channels 1 to 11 and 36 to 165 visited (the US plan).
    for (int i = 0; i < 11; i++) {
        in->visited_mask |= 1ULL << i;
    }
    for (int i = 13; i <= 37; i++) {
        in->visited_mask |= 1ULL << i;
    }
    // The reference sparkline's values (srand 7, the same libc).
    srand(7);
    for (int i = 0; i < DM_SPARK_N; i++) {
        int base = i < 6 ? 60 + i * 40 : 300;
        int v = base + (rand() % 160) - (i % 11 == 3 ? 180 : 0);
        if (i == 23 || i == 24) {
            v = 470 + rand() % 40;
        }
        in->fps_hist[i] = (uint16_t)(v < 8 ? 8 : v);
    }
    in->fps_hist[DM_SPARK_N - 1] = 412;
    in->fps_hist_count = DM_SPARK_N;
}

static void phone_away(dm_input_t *in)
{
    surveying(in);
    in->connections = 0;
    in->orphan_left_ms = 252000;
    in->buffered_percent = 23;
    in->battery_percent = 71;
    in->rssi_known = false;
}

static void starting(dm_input_t *in)
{
    in->ready = false;
    in->bonds = 0;
    in->last_off_reason = DM_OFF_NO_PHONE;
    in->power_on_held = true;
}

static void not_paired(dm_input_t *in)
{
    in->bonds = 0;
    in->pairable = true;
}

static void pairing_window(dm_input_t *in)
{
    in->pairable = true;
    in->window_left_ms = 47000;
}

static void no_phone(dm_input_t *in)
{
    (void)in;
}

static void updating(dm_input_t *in)
{
    in->connections = 1;
    in->state = DM_STATE_OTA;
    in->ota_total = 1800000;
    in->ota_done = 1116000;
}

static void error(dm_input_t *in)
{
    in->error = true;
    in->gps = DM_GPS_NONE;
}

static void hold_off(dm_input_t *in)
{
    surveying(in);
    in->off_hold_ms = 500 + 1100;
}

static void hold_pair(dm_input_t *in)
{
    connected(in);
    in->boot_held = true;
    in->held_ms = 1800;
}

static void confirm_off(dm_input_t *in)
{
    phone_away(in);
    in->confirm_off = true;
    in->confirm_left_ms = 8000;
}

static void turning_off(dm_input_t *in)
{
    in->turning_off = true;
    in->off_reason = DM_OFF_NO_PHONE;
}

static void auto_off_warning(dm_input_t *in)
{
    in->auto_off_left_ms = 59000;
}

static void low_battery(dm_input_t *in)
{
    in->now_ms = 4 * HOUR_MS;
    surveying(in);
    in->survey_start_ms = in->now_ms - (3 * HOUR_MS + 41 * MIN_MS + 10000);
    in->battery_percent = 9;
    in->time_left_min = 25;
    in->toast = DM_TOAST_LOW_BATTERY;
}

static void toast(dm_input_t *in)
{
    connected(in);
    in->toast = DM_TOAST_PAIRED;
}

static void usb_ambient(dm_input_t *in)
{
    surveying(in);
    in->charging = true;
    in->on_external_power = true;
    in->battery_percent = 64;
    in->battery_ma = 480;
}

static void no_phone_no_survey(dm_input_t *in)
{
    in->last_survey.valid = false;
}

static void surveying_sending(dm_input_t *in)
{
    surveying(in);
    in->buffered_percent = 23;
}

static void surveying_ble_only(dm_input_t *in)
{
    surveying(in);
    in->ble_only = true;
    in->channel = 0;
    in->channel_index = -1;
    in->ble_per_min = 3;
}

static void updating_hold(dm_input_t *in)
{
    updating(in);
    in->off_hold_ms = 1200;
    in->off_blocked = true;
}

static void hold_pair_erase(dm_input_t *in)
{
    connected(in);
    in->boot_held = true;
    in->held_at_boot = true;
    in->held_ms = 3000 + 3010;
}

static void turning_off_battery(dm_input_t *in)
{
    in->turning_off = true;
    in->off_reason = DM_OFF_BATTERY;
}

static void toast_erased(dm_input_t *in)
{
    not_paired(in);
    in->toast = DM_TOAST_BONDS_WIPED;
}

static void connected_flipped(dm_input_t *in)
{
    connected(in);
    in->flip = true;
}

static void scout_long_firmware(dm_input_t *in)
{
    surveying(in);
    strcpy(in->firmware, "1.5.0-rc.12+g1a");
    in->charging = true;
    in->on_external_power = true;
    in->battery_ma = 480;
}

static void survey_page_starting(dm_input_t *in)
{
    surveying(in);
    in->fps_hist_count = 7;
    memmove(in->fps_hist, in->fps_hist + DM_SPARK_N - 7, 7 * sizeof(in->fps_hist[0]));
    in->gps = DM_GPS_NO_FIX;
    in->rssi_known = false;
}

const scenario_t SCENARIOS[] = {
    {"starting", DM_PAGE_STATUS, starting},
    {"not_paired", DM_PAGE_STATUS, not_paired},
    {"pairing_window", DM_PAGE_STATUS, pairing_window},
    {"no_phone", DM_PAGE_STATUS, no_phone},
    {"connected", DM_PAGE_STATUS, connected},
    {"surveying", DM_PAGE_STATUS, surveying},
    {"phone_away", DM_PAGE_STATUS, phone_away},
    {"updating", DM_PAGE_STATUS, updating},
    {"error", DM_PAGE_STATUS, error},
    {"page_survey", DM_PAGE_SURVEY, surveying},
    {"page_scout", DM_PAGE_SCOUT, connected},
    {"hold_off", DM_PAGE_STATUS, hold_off},
    {"hold_pair", DM_PAGE_STATUS, hold_pair},
    {"confirm_off", DM_PAGE_STATUS, confirm_off},
    {"turning_off", DM_PAGE_STATUS, turning_off},
    {"auto_off_warning", DM_PAGE_STATUS, auto_off_warning},
    {"low_battery", DM_PAGE_STATUS, low_battery},
    {"toast", DM_PAGE_STATUS, toast},
    {"usb_ambient", DM_PAGE_STATUS, usb_ambient},
    {"v_no_phone_no_survey", DM_PAGE_STATUS, no_phone_no_survey},
    {"v_surveying_sending", DM_PAGE_STATUS, surveying_sending},
    {"v_surveying_ble_only", DM_PAGE_STATUS, surveying_ble_only},
    {"v_updating_hold", DM_PAGE_STATUS, updating_hold},
    {"v_hold_pair_erase", DM_PAGE_STATUS, hold_pair_erase},
    {"v_turning_off_battery", DM_PAGE_STATUS, turning_off_battery},
    {"v_toast_erased", DM_PAGE_STATUS, toast_erased},
    {"v_connected_flipped", DM_PAGE_STATUS, connected_flipped},
    // No reference render for these.
    {"x_scout_long_firmware", DM_PAGE_SCOUT, scout_long_firmware},
    {"x_survey_page_starting", DM_PAGE_SURVEY, survey_page_starting},
};

const int SCENARIO_COUNT = (int)(sizeof(SCENARIOS) / sizeof(SCENARIOS[0]));
