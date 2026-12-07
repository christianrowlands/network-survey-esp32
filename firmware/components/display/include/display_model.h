// What the status screen shows, worked out from a snapshot of the board's
// state. Pure logic with no ESP-IDF or LVGL includes, so host tests can check
// every screen. display.c fills dm_input_t; dm_build turns it into a
// dm_view_t, a flat list of positioned texts, boxes and bars that
// display_view.c draws as it is. Every position and color of the layout lives
// here, so the host tests can measure each label against the fonts.
//
// Text is ASCII plus the DM_SYM_* glyphs: the screen's fonts have nothing
// else.
#pragma once

#include <stdbool.h>
#include <stdint.h>

// Pages the IO0 button cycles through: Status, Survey (only while surveying)
// and This Scout. Update, confirm and turning-off screens take over all of
// them.
typedef enum {
    DM_PAGE_STATUS,
    DM_PAGE_SURVEY,
    DM_PAGE_SCOUT,
    DM_PAGE_COUNT,
} dm_page_t;

// Colors follow the status LED of the boards without a screen.
typedef enum {
    DM_TONE_MUTED,
    DM_TONE_CONNECTED,  // blue
    DM_TONE_SURVEY,     // green
    DM_TONE_PAIR,       // cyan
    DM_TONE_OTA,        // magenta
    DM_TONE_ERROR,      // red
    DM_TONE_WARN,       // amber
    DM_TONE_COUNT,
} dm_tone_t;

typedef enum {
    DM_STATE_IDLE,
    DM_STATE_SURVEYING,
    DM_STATE_OTA,
} dm_state_t;

typedef enum {
    DM_GPS_NONE,
    DM_GPS_NO_FIX,
    DM_GPS_FIX,
} dm_gps_t;

// Short messages after an event, shown for dm_toast_ms().
typedef enum {
    DM_TOAST_NONE,
    DM_TOAST_PAIRED,
    DM_TOAST_BONDS_WIPED,
    DM_TOAST_LOW_BATTERY,
} dm_toast_t;

// Why the Scout turned itself off. Mirrors power_reason_t.
typedef enum {
    DM_OFF_NONE,
    DM_OFF_MANUAL,
    DM_OFF_NO_PHONE,
    DM_OFF_BATTERY,
    DM_OFF_STUCK,
} dm_off_reason_t;

// Hop strip: one cell per channel_planner_index, 13 at 2.4 GHz then 28 at 5.
#define DM_CHANNELS_24 13
#define DM_CHANNELS 41
// Frames/s sparkline: one sample every 2 s.
#define DM_SPARK_N 50

// What the last finished survey found, for the idle screens.
typedef struct {
    bool valid;
    uint64_t ended_ms;  // now_ms when it stopped
    uint64_t ran_ms;
    uint32_t aps, clients, ble_devices;
    bool full;
    bool ble_on;  // the BLE row shows only when BLE was scanned
} dm_last_survey_t;

typedef struct {
    uint64_t now_ms;   // ms since boot: the clock of every *_ms time below, and the uptime
    char short_id[8];  // "XXXX" of NS-XXXX, empty until BLE is up
    char firmware[16];
    bool has_5ghz;
    bool flip;           // CONFIG_NS_DISPLAY_FLIP: the footer hints swap sides
    bool can_power_off;  // IO0 can turn the Scout off (power_off_supported)
    uint16_t auto_off_min;  // NS_AUTO_OFF_MIN, for the reason text

    bool ready;  // BLE is up and the bonds are loaded; until then bonds and
                 // pairable are not known yet
    bool error;  // something failed to start
    dm_state_t state;
    int connections;
    int bonds;
    bool pairable;            // no bonds, or the pairing window is open
    uint32_t window_left_ms;  // pairing window, 0 when closed

    // Survey.
    uint8_t channel;        // 0 when not on a Wi-Fi channel
    int8_t channel_index;   // channel_planner_index of channel, -1 none
    uint64_t visited_mask;  // channels visited in the last 10 s, by index
    bool ble_on;
    bool ble_only;  // ROLE_BLE_SNIFFER: no Wi-Fi at all
    uint32_t frames_per_s;
    uint16_t fps_hist[DM_SPARK_N];  // oldest first
    uint8_t fps_hist_count;
    uint32_t aps, clients, ble_devices;
    bool counts_full;  // a count stopped growing (table full)
    int32_t aps_per_min, clients_per_min, ble_per_min;  // -1 not known yet
    uint64_t survey_start_ms;  // when the current survey started
    uint32_t orphan_left_ms;   // surveying with no phone: time until it stops
    uint8_t buffered_percent;  // records waiting for the phone
    uint64_t last_sent_ms;     // last record batch the phone got, 0 none
    uint32_t records_sent;     // since the survey started
    bool rssi_known;
    int8_t rssi_dbm;  // the phone's signal
    dm_last_survey_t last_survey;

    uint32_t ota_done, ota_total;  // bytes

    bool has_battery;
    int battery_percent;  // -1 unknown
    uint32_t battery_mv;
    bool charging;
    bool battery_ma_known;
    int32_t battery_ma;     // gauge current, positive while charging
    int32_t time_left_min;  // on battery, -1 not known

    dm_gps_t gps;
    uint8_t gps_sats;  // satellites in use, 0 unknown
    bool gps_seen;     // a GPS was seen since boot

    bool boot_held;
    uint32_t held_ms;
    bool held_at_boot;

    // Power flow. The task loop decides these; the model only draws them.
    bool on_external_power;
    bool power_on_held;        // IO0 still held after the power-on hold
    uint32_t off_hold_ms;      // IO0 held for an off hold (began lit), 0 none
    bool off_blocked;          // an off hold now would be refused (update)
    bool confirm_off;          // the "Turn off?" screen
    uint32_t confirm_left_ms;  // until it cancels by itself
    bool turning_off;
    dm_off_reason_t off_reason;       // for the turning-off screen
    uint32_t auto_off_left_ms;        // auto-off warning countdown, 0 none
    dm_off_reason_t last_off_reason;  // what the Starting screen reports

    dm_toast_t toast;
} dm_input_t;

// --- the view: what to draw, in pixels ---

typedef enum {
    DM_FONT_14,
    DM_FONT_20,
    DM_FONT_28,
    DM_FONT_40,
    DM_FONT_COUNT,
} dm_font_t;

typedef enum {
    DM_ALIGN_LEFT,    // x is the left edge
    DM_ALIGN_RIGHT,   // x is the right edge (exclusive)
    DM_ALIGN_CENTER,  // centered on the screen; x unused
} dm_align_t;

// Group 0 is the chrome (status bar, band, footer), never hidden by a panel.
// DM_GROUP_PANEL is the overlay panel and what is in it.
#define DM_GROUP_CHROME 0
#define DM_GROUP_PANEL 255

typedef struct {
    char text[32];
    uint32_t rgb;
    int16_t x, y;   // y is the top of the line
    int16_t max_w;  // > 0: longer text ends in "..."
    uint8_t font;   // dm_font_t
    uint8_t align;  // dm_align_t
    uint8_t group;
} dm_text_t;

typedef struct {
    int16_t x, y, w, h;
    uint32_t rgb;
    uint8_t opa;  // fill, 0 to 255
    uint32_t border_rgb;
    uint8_t border_w;
    uint8_t radius;
    uint8_t group;
} dm_box_t;

// Progress bar: SURFACE track, rgb indicator, radius h / 2.
typedef struct {
    int16_t x, y, w, h;
    uint32_t rgb;
    int16_t permille;
    uint8_t group;
} dm_bar_t;

// Bar chart of the frames/s history, newest bar at the right.
typedef struct {
    bool show;
    int16_t x, y, w, h;
    int16_t pad_left;  // the bars take DM_SPARK_N * 3 - 1 px, flush right
    uint32_t rgb;
    uint16_t values[DM_SPARK_N];  // newest last
    uint8_t count;                // only the last count values are samples
    uint16_t max;
    uint8_t group;
} dm_spark_t;

// Which layout dm_build chose, for tests and the task loop.
typedef enum {
    DM_SCREEN_STARTING,
    DM_SCREEN_NOT_PAIRED,
    DM_SCREEN_PAIRING,
    DM_SCREEN_NO_PHONE,
    DM_SCREEN_CONNECTED,
    DM_SCREEN_SURVEYING,
    DM_SCREEN_PHONE_AWAY,
    DM_SCREEN_UPDATING,
    DM_SCREEN_ERROR,
    DM_SCREEN_SURVEY_PAGE,
    DM_SCREEN_SCOUT_PAGE,
    DM_SCREEN_CONFIRM_OFF,
    DM_SCREEN_TURNING_OFF,
} dm_screen_t;

typedef enum {
    DM_PANEL_NONE,
    DM_PANEL_HOLD_OFF,
    DM_PANEL_OFF_BLOCKED,
    DM_PANEL_HOLD_PAIR,
    DM_PANEL_AUTO_OFF,
    DM_PANEL_LOW_BATTERY,
    DM_PANEL_PAIRED,
    DM_PANEL_ERASED,
} dm_panel_t;

#define DM_MAX_TEXTS 40
#define DM_MAX_BOXES 56
#define DM_MAX_BARS 4

typedef struct {
    dm_screen_t screen;
    dm_panel_t panel;
    dm_tone_t tone;  // the band's tone, MUTED when there is no band
    uint32_t bg_rgb;

    dm_text_t texts[DM_MAX_TEXTS];
    uint8_t text_count;
    dm_box_t boxes[DM_MAX_BOXES];  // drawn first, in order
    uint8_t box_count;
    dm_bar_t bars[DM_MAX_BARS];  // over the boxes
    uint8_t bar_count;
    dm_spark_t spark;  // over the bars; the texts are drawn last
    bool overflow;     // a list was full and something was dropped (a bug)
} dm_view_t;

// Palette (dark theme).
#define DM_RGB_BG 0x0A0E13
#define DM_RGB_SURFACE 0x1A222C
#define DM_RGB_DIVIDER 0x26313D
#define DM_RGB_TEXT 0xE6EDF3
#define DM_RGB_MUTED 0x8B98A5
#define DM_RGB_VISITED 0x2F6B45

uint32_t dm_tone_rgb(dm_tone_t tone);

// Glyphs of the built-in LVGL symbols (lv_symbol_def.h), UTF-8.
#define DM_SYM_POWER "\xEF\x80\x91"
#define DM_SYM_WARNING "\xEF\x81\xB1"
#define DM_SYM_CHARGE "\xEF\x83\xA7"
#define DM_SYM_GPS "\xEF\x84\xA4"
#define DM_SYM_BATTERY_FULL "\xEF\x89\x80"
#define DM_SYM_BATTERY_3 "\xEF\x89\x81"
#define DM_SYM_BATTERY_2 "\xEF\x89\x82"
#define DM_SYM_BATTERY_1 "\xEF\x89\x83"
#define DM_SYM_BATTERY_EMPTY "\xEF\x89\x84"
#define DM_SYM_BLUETOOTH "\xEF\x8A\x93"

void dm_build(const dm_input_t *in, dm_page_t page, dm_view_t *out);

// The page after page for an IO0 press. Survey is skipped when not
// surveying.
dm_page_t dm_page_next(dm_page_t page, bool surveying);

// page if it can show now, else the Status page (the survey ended while
// the Survey page was up).
dm_page_t dm_page_valid(dm_page_t page, bool surveying);

// True when the change from prev to cur should turn the screen on: an error,
// an update starting, the pairing window opening, a new bond, the bonds being
// deleted, or the battery dropping to 10 % while not charging.
bool dm_should_wake(const dm_input_t *prev, const dm_input_t *cur);

// The toast for the change from prev to cur, or DM_TOAST_NONE.
dm_toast_t dm_toast_for(const dm_input_t *prev, const dm_input_t *cur);

// How long a toast stays up.
uint32_t dm_toast_ms(dm_toast_t toast);

// True while the screen must stay on regardless of the timeout: an update
// with a phone connected, an open pairing window, or BOOT held (for at most
// DM_HOLD_KEEP_ON_MS, in case the button is stuck).
bool dm_keep_on(const dm_input_t *in);

#define DM_HOLD_KEEP_ON_MS 15000u

// Battery percent at or below this counts as low.
#define DM_BATTERY_LOW_PERCENT 10

// IO0 off hold: the panel shows from DM_OFF_HOLD_SHOW_MS, full at
// DM_OFF_HOLD_MS. The confirm screen cancels after DM_CONFIRM_MS, the
// auto-off warning lasts DM_AUTO_OFF_WARN_MS.
#define DM_OFF_HOLD_SHOW_MS 500u
#define DM_OFF_HOLD_MS 3000u
#define DM_CONFIRM_MS 10000u
#define DM_AUTO_OFF_WARN_MS 60000u
