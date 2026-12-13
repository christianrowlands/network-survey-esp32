// Host tests for the status screen: which screen shows for each board
// state, its text, the overlay and footer rules, and that every label fits
// the fonts with worst-case values. The power side is in test_power.c, the
// distinct-address counter in test_heard.c, the formats in test_format.c.

#include <stdio.h>
#include <string.h>

#include "check.h"
#include "display_model.h"
#include "display_seq.h"
#include "fit.h"
#include "scenarios.h"
#include "view_helpers.h"

int g_failures;
int g_checks;

// --- metrics the model relies on ---

static void test_metrics(void)
{
    extern const int16_t DM_LINE_H[DM_FONT_COUNT];
    for (int f = 0; f < DM_FONT_COUNT; f++) {
        CHECK_EQ(DM_LINE_H[f], fit_line_height((dm_font_t)f));
    }
    // display_model_power.c starts the low-battery text after this glyph.
    CHECK_EQ(fit_width(DM_FONT_14, DM_SYM_BATTERY_1), 18);
    // display_model_pages.c sizes the firmware value from this label.
    CHECK_EQ(fit_width(DM_FONT_14, "Firmware"), 69);
    const char *syms[] = {DM_SYM_POWER, DM_SYM_WARNING, DM_SYM_CHARGE, DM_SYM_GPS, DM_SYM_BATTERY_FULL,
                          DM_SYM_BATTERY_3, DM_SYM_BATTERY_2, DM_SYM_BATTERY_1, DM_SYM_BATTERY_EMPTY,
                          DM_SYM_BLUETOOTH};
    for (size_t i = 0; i < sizeof(syms) / sizeof(syms[0]); i++) {
        CHECK(fit_width(DM_FONT_14, syms[i]) > 0);
    }
    // Widths from the approved spec, measured there with the same rules.
    CHECK_EQ(fit_width(DM_FONT_28, "NS-DDDD"), 144);
    CHECK_EQ(fit_width(DM_FONT_28, "8,888+"), 95);
    CHECK_EQ(fit_width(DM_FONT_20, "Ready to pair"), 135);
    CHECK_EQ(fit_width(DM_FONT_40, "0:47"), 85);
    CHECK_EQ(fit_width(DM_FONT_14, "No phone paired yet."), 153);
    CHECK_EQ(fit_width(DM_FONT_20, "Turning off"), 114);
    CHECK_EQ(fit_width(DM_FONT_14, "\xC3\xA9"), -1);  // not in the font

    // The checker itself: two labels on one line that touch, a label past
    // the right gutter, a label too wide for the panel.
    dm_view_t v;
    memset(&v, 0, sizeof(v));
    v.text_count = 2;
    v.texts[0] = (dm_text_t){.text = "Last survey", .x = 8, .y = 166, .font = DM_FONT_14};
    v.texts[1] = (dm_text_t){.text = "18 min ago", .x = 162, .y = 166, .font = DM_FONT_14, .align = DM_ALIGN_RIGHT};
    fprintf(stderr, "(expected problems follow)\n");
    CHECK_EQ(fit_check(&v, "expected overlap"), 1);
    strcpy(v.texts[0].text, "Survey");
    CHECK_EQ(fit_check(&v, "fixed"), 0);
    v.texts[0] = (dm_text_t){.text = "In Network Survey, tap", .x = 8, .y = 100, .font = DM_FONT_14};
    CHECK_EQ(fit_check(&v, "expected too wide"), 1);
    v.texts[0] = (dm_text_t){.text = "Keep holding to pair", .x = 18, .y = 196, .group = DM_GROUP_PANEL};
    CHECK_EQ(fit_check(&v, "expected panel too wide"), 1);
    fprintf(stderr, "(end of expected problems)\n");
}

// --- every scenario, then again with worst-case values ---

static void worst(dm_input_t *in, char digit)
{
    memset(in->short_id, digit, 4);
    in->short_id[4] = '\0';
    in->aps = in->clients = in->ble_devices = 8888;
    in->counts_full = true;
    in->last_survey.aps = in->last_survey.clients = in->last_survey.ble_devices = 8888;
    in->last_survey.full = true;
    in->last_survey.ran_ms = (10 * 3600 + 2 * 60 + 34) * 1000ULL;
    in->last_survey.ended_ms = in->now_ms - (59 * 60 + 30) * 1000ULL;  // "59 min ago"
    if (in->aps_per_min >= 0) {
        in->aps_per_min = in->clients_per_min = in->ble_per_min = 9999;
    }
    if (in->state == DM_STATE_SURVEYING) {
        in->survey_start_ms = 0;
        in->now_ms = (10 * 3600 + 2 * 60 + 34) * 1000ULL;  // "10:02:34"
        in->last_sent_ms = in->now_ms - (59 * 60 + 30) * 1000ULL;
    }
    if (in->orphan_left_ms > 0) {
        in->orphan_left_ms = 29 * 60000 + 59000;
        in->buffered_percent = 100;
    }
    in->battery_percent = 100;
    in->battery_mv = 4200;
    in->battery_ma = -1999;
    in->time_left_min = 59;
    in->rssi_dbm = -100;
    in->gps_sats = 24;
    in->records_sent = 9999;
    in->frames_per_s = 9999;
    in->bonds = in->bonds > 0 ? 99 : 0;
    strcpy(in->firmware, "1.5.0-rc.12+g1a");
    if (in->ota_total > 0) {
        in->ota_total = in->ota_done = 9999999;
    }
    if (in->window_left_ms > 0) {
        in->window_left_ms = 60000;
    }
    in->auto_off_min = 99;
}

static void test_scenarios_fit(void)
{
    const char digits[] = "0123456789ABCDEF";
    for (int i = 0; i < SCENARIO_COUNT; i++) {
        const scenario_t *s = &SCENARIOS[i];
        dm_input_t in = scenario_input(s);
        dm_view_t v;
        dm_build(&in, s->page, &v);
        CHECK_EQ(fit_check(&v, s->id), 0);
        for (int d = 0; d < 16; d++) {
            in = scenario_input(s);
            worst(&in, digits[d]);
            dm_build(&in, s->page, &v);
            char where[64];
            snprintf(where, sizeof(where), "%s worst %c", s->id, digits[d]);
            CHECK_EQ(fit_check(&v, where), 0);
        }
        // Every page of every state fits too.
        for (int p = 0; p < DM_PAGE_COUNT; p++) {
            in = scenario_input(s);
            worst(&in, 'D');
            dm_build(&in, (dm_page_t)p, &v);
            char where[64];
            snprintf(where, sizeof(where), "%s page %d", s->id, p);
            CHECK_EQ(fit_check(&v, where), 0);
        }
    }
}

// --- screens ---

static void test_screen_choice(void)
{
    static const struct {
        const char *id;
        dm_screen_t screen;
        dm_panel_t panel;
        dm_tone_t tone;
    } want[] = {
        {"starting", DM_SCREEN_STARTING, DM_PANEL_NONE, DM_TONE_MUTED},
        {"not_paired", DM_SCREEN_NOT_PAIRED, DM_PANEL_NONE, DM_TONE_PAIR},
        {"pairing_window", DM_SCREEN_PAIRING, DM_PANEL_NONE, DM_TONE_PAIR},
        {"no_phone", DM_SCREEN_NO_PHONE, DM_PANEL_NONE, DM_TONE_MUTED},
        {"connected", DM_SCREEN_CONNECTED, DM_PANEL_NONE, DM_TONE_CONNECTED},
        {"surveying", DM_SCREEN_SURVEYING, DM_PANEL_NONE, DM_TONE_SURVEY},
        {"phone_away", DM_SCREEN_PHONE_AWAY, DM_PANEL_NONE, DM_TONE_WARN},
        {"updating", DM_SCREEN_UPDATING, DM_PANEL_NONE, DM_TONE_OTA},
        {"error", DM_SCREEN_ERROR, DM_PANEL_NONE, DM_TONE_ERROR},
        {"page_survey", DM_SCREEN_SURVEY_PAGE, DM_PANEL_NONE, DM_TONE_MUTED},
        {"page_scout", DM_SCREEN_SCOUT_PAGE, DM_PANEL_NONE, DM_TONE_MUTED},
        {"hold_off", DM_SCREEN_SURVEYING, DM_PANEL_HOLD_OFF, DM_TONE_SURVEY},
        {"hold_pair", DM_SCREEN_CONNECTED, DM_PANEL_HOLD_PAIR, DM_TONE_CONNECTED},
        {"confirm_off", DM_SCREEN_CONFIRM_OFF, DM_PANEL_NONE, DM_TONE_MUTED},
        {"turning_off", DM_SCREEN_TURNING_OFF, DM_PANEL_NONE, DM_TONE_MUTED},
        {"auto_off_warning", DM_SCREEN_NO_PHONE, DM_PANEL_AUTO_OFF, DM_TONE_MUTED},
        {"low_battery", DM_SCREEN_SURVEYING, DM_PANEL_LOW_BATTERY, DM_TONE_SURVEY},
        {"toast", DM_SCREEN_CONNECTED, DM_PANEL_PAIRED, DM_TONE_CONNECTED},
        {"v_updating_hold", DM_SCREEN_UPDATING, DM_PANEL_OFF_BLOCKED, DM_TONE_OTA},
        {"v_toast_erased", DM_SCREEN_NOT_PAIRED, DM_PANEL_ERASED, DM_TONE_PAIR},
    };
    for (size_t i = 0; i < sizeof(want) / sizeof(want[0]); i++) {
        dm_view_t v = build_id(want[i].id);
        if (v.screen != want[i].screen || v.panel != want[i].panel || v.tone != want[i].tone) {
            fprintf(stderr, "%s: screen %d panel %d tone %d\n", want[i].id, v.screen, v.panel, v.tone);
        }
        CHECK_EQ(v.screen, want[i].screen);
        CHECK_EQ(v.panel, want[i].panel);
        CHECK_EQ(v.tone, want[i].tone);
    }

    // Priorities: pairing wins over surveying; the error wins over pairing
    // unless the window is open (the user is pairing right now).
    dm_input_t in = scenario_input(scenario("surveying"));
    in.pairable = true;
    in.bonds = 0;
    CHECK_EQ(build(&in, DM_PAGE_STATUS).screen, DM_SCREEN_NOT_PAIRED);
    in.error = true;
    CHECK_EQ(build(&in, DM_PAGE_STATUS).screen, DM_SCREEN_ERROR);
    in.window_left_ms = 30000;
    CHECK_EQ(build(&in, DM_PAGE_STATUS).screen, DM_SCREEN_PAIRING);
    // An update takes over every page, turning off takes over everything.
    in = scenario_input(scenario("updating"));
    CHECK_EQ(build(&in, DM_PAGE_SCOUT).screen, DM_SCREEN_UPDATING);
    in.turning_off = true;
    CHECK_EQ(build(&in, DM_PAGE_SCOUT).screen, DM_SCREEN_TURNING_OFF);
    // The Survey page only while surveying.
    in = scenario_input(scenario("connected"));
    CHECK_EQ(build(&in, DM_PAGE_SURVEY).screen, DM_SCREEN_CONNECTED);
}

static void test_status_bar(void)
{
    dm_view_t v = build_id("surveying");
    const dm_text_t *t = find(&v, DM_SYM_BLUETOOTH);
    CHECK(t != NULL && t->rgb == dm_tone_rgb(DM_TONE_CONNECTED) && t->x == 8 && t->y == 3);
    t = find(&v, DM_SYM_GPS);
    CHECK(t != NULL && t->rgb == DM_RGB_TEXT && t->x == 24);
    t = find(&v, "1:02:34");
    CHECK(t != NULL && t->x == 46);
    t = find(&v, DM_SYM_BATTERY_FULL " 87%");
    CHECK(t != NULL && t->align == DM_ALIGN_RIGHT && t->x == 162 && t->rgb == DM_RGB_TEXT);

    v = build_id("phone_away");
    t = find(&v, DM_SYM_BLUETOOTH);
    CHECK(t != NULL && t->rgb == dm_tone_rgb(DM_TONE_WARN));
    CHECK(has(&v, DM_SYM_BATTERY_3 " 71%"));

    v = build_id("no_phone");
    CHECK(find(&v, DM_SYM_BLUETOOTH)->rgb == DM_RGB_MUTED);
    CHECK(!has_prefix(&v, "0:"));  // no elapsed time when idle

    v = build_id("low_battery");
    t = find(&v, DM_SYM_BATTERY_EMPTY " 9%");
    CHECK(t != NULL && t->rgb == dm_tone_rgb(DM_TONE_ERROR));
    CHECK(has(&v, "3:41:10"));

    v = build_id("usb_ambient");
    t = find(&v, DM_SYM_CHARGE " 64%");
    CHECK(t != NULL && t->rgb == dm_tone_rgb(DM_TONE_SURVEY));
    // Full on USB: the charge glyph, in the text color; 9% on USB is not red.
    dm_input_t in = scenario_input(scenario("connected"));
    in.on_external_power = true;
    in.battery_percent = 100;
    v = build(&in, DM_PAGE_STATUS);
    t = find(&v, DM_SYM_CHARGE " 100%");
    CHECK(t != NULL && t->rgb == DM_RGB_TEXT);
    in.battery_percent = 9;
    v = build(&in, DM_PAGE_STATUS);
    CHECK(find(&v, DM_SYM_CHARGE " 9%")->rgb == DM_RGB_TEXT);

    v = build_id("starting");
    CHECK(!has(&v, DM_SYM_BLUETOOTH));
    CHECK(!has(&v, DM_SYM_GPS));
    CHECK(has(&v, DM_SYM_BATTERY_FULL " 87%"));
    v = build_id("updating");
    CHECK(!has(&v, DM_SYM_GPS));
    in = scenario_input(scenario("connected"));
    in.has_battery = false;
    in.gps = DM_GPS_NONE;
    v = build(&in, DM_PAGE_STATUS);
    CHECK(!has_prefix(&v, DM_SYM_BATTERY_FULL));
    CHECK(!has(&v, DM_SYM_GPS));
}

static void test_footer(void)
{
    dm_view_t v = build_id("connected");
    const dm_text_t *t = find(&v, "Next");
    CHECK(t != NULL && t->x == 8 && t->y == 284 && t->align == DM_ALIGN_LEFT);
    t = find(&v, DM_SYM_POWER " Hold: off");
    CHECK(t != NULL && t->x == 8 && t->y == 302 && t->rgb == DM_RGB_MUTED);
    t = find(&v, "Screen off");
    CHECK(t != NULL && t->x == 162 && t->align == DM_ALIGN_RIGHT);
    CHECK(has(&v, "Hold: pair"));

    v = build_id("v_connected_flipped");
    t = find(&v, "Next");
    CHECK(t != NULL && t->x == 162 && t->align == DM_ALIGN_RIGHT);
    t = find(&v, "Screen off");
    CHECK(t != NULL && t->x == 8 && t->align == DM_ALIGN_LEFT);

    v = build_id("pairing_window");
    CHECK(has(&v, "Next"));
    CHECK(!has(&v, "Screen off"));  // the window keeps the screen on
    CHECK(has(&v, "Hold: pair"));

    v = build_id("updating");
    CHECK(!has(&v, "Next"));
    CHECK(!has(&v, "Hold: pair"));
    v = build_id("starting");
    CHECK(!has(&v, "Next"));
    v = build_id("turning_off");
    CHECK(!has(&v, "Next"));
    CHECK(v.box_count == 0);

    v = build_id("confirm_off");
    t = find(&v, "Turn off");
    CHECK(t != NULL && t->rgb == dm_tone_rgb(DM_TONE_ERROR) && t->x == 8);
    CHECK(has(&v, "Cancel"));
    CHECK(!has(&v, "Hold: pair"));
    CHECK(!has(&v, DM_SYM_POWER " Hold: off"));

    // A board without soft-off hides the hold line and explains restart
    // with Reset.
    dm_input_t in = scenario_input(scenario("error"));
    in.can_power_off = false;
    v = build(&in, DM_PAGE_STATUS);
    CHECK(!has(&v, DM_SYM_POWER " Hold: off"));
    CHECK(has(&v, "Reset in the side"));
    CHECK(!has_prefix(&v, DM_SYM_POWER " 3 s"));
}

static void test_status_screens(void)
{
    dm_view_t v = build_id("starting");
    CHECK(has(&v, "Starting"));
    CHECK(has(&v, "NS Scout"));
    CHECK(has(&v, "Firmware 1.5.0"));
    CHECK(has(&v, "Turned off last time:"));
    CHECK(has(&v, "no phone for 30 min"));
    CHECK(has(&v, "You can let go"));
    dm_input_t in = scenario_input(scenario("starting"));
    in.last_off_reason = DM_OFF_BATTERY;
    in.power_on_held = false;
    v = build(&in, DM_PAGE_STATUS);
    CHECK(has(&v, "battery empty"));
    CHECK(!has(&v, "You can let go"));
    in.last_off_reason = DM_OFF_MANUAL;
    v = build(&in, DM_PAGE_STATUS);
    CHECK(!has(&v, "Turned off last time:"));

    v = build_id("not_paired");
    CHECK(has(&v, "Ready to pair"));
    CHECK(has(&v, "NS-A1B2"));
    CHECK(has(&v, "No phone paired yet."));
    CHECK(has(&v, "next to NS-A1B2."));
    CHECK(has(&v, "or Connect (iPhone)"));

    v = build_id("pairing_window");
    CHECK(has(&v, "0:47"));
    CHECK(has(&v, "left to pair"));
    CHECK_EQ(v.bar_count, 1);
    CHECK_EQ(v.bars[0].permille, 783);
    in = scenario_input(scenario("pairing_window"));
    in.window_left_ms = 85000;  // an extended window does not overflow the bar
    v = build(&in, DM_PAGE_STATUS);
    CHECK(has(&v, "1:25"));
    CHECK_EQ(v.bars[0].permille, 1000);

    v = build_id("no_phone");
    CHECK(has(&v, "Survey app near this"));
    CHECK(has(&v, "18 min ago"));
    CHECK(has(&v, "1:42:10"));
    CHECK(has(&v, "1,284"));
    CHECK(has(&v, "3,921"));
    CHECK(has(&v, "212"));
    in = scenario_input(scenario("no_phone"));
    in.last_survey.ble_on = false;
    v = build(&in, DM_PAGE_STATUS);
    CHECK(!has(&v, "BLE"));
    v = build_id("v_no_phone_no_survey");
    CHECK(has(&v, "No survey since it"));
    CHECK(!has(&v, "Survey"));

    v = build_id("connected");
    CHECK(has(&v, "Start a survey in"));
    CHECK(find(&v, "Ran for")->y == 181);

    v = build_id("error");
    CHECK(has(&v, "Problem"));
    CHECK(has(&v, DM_SYM_WARNING));
    CHECK(has(&v, DM_SYM_POWER " 3 s to turn off,"));
    CHECK(!has_prefix(&v, "Unplug"));

    v = build_id("updating");
    CHECK(has(&v, "62%"));
    CHECK(has(&v, "1.1 of 1.8 MB"));
    CHECK(has(&v, "restarts by itself."));
    in = scenario_input(scenario("updating"));
    in.ota_total = 0;
    v = build(&in, DM_PAGE_STATUS);
    CHECK(has(&v, "Getting ready"));
    CHECK_EQ(v.bar_count, 0);
}

static void test_surveying(void)
{
    dm_view_t v = build_id("surveying");
    CHECK(has(&v, "Surveying"));
    const dm_text_t *t = find(&v, "1,284");
    CHECK(t != NULL && t->font == DM_FONT_28 && t->y == 64);
    t = find(&v, "+12 /min");
    CHECK(t != NULL && t->y == 94 && t->rgb == dm_tone_rgb(DM_TONE_SURVEY));
    t = find(&v, "+0 /min");
    CHECK(t != NULL && t->rgb == DM_RGB_MUTED);
    CHECK(has(&v, "Last sent"));
    CHECK(has(&v, "2 s ago"));
    CHECK(has(&v, "2.4"));
    CHECK(has(&v, "5"));
    // Hop strip: 41 cells, the current one (index 8) tall and green.
    int cells = 0, current = 0, visited = 0;
    for (int i = 0; i < v.box_count; i++) {
        const dm_box_t *b = &v.boxes[i];
        if (b->y >= 239 && b->y <= 258) {
            cells++;
            current += b->rgb == dm_tone_rgb(DM_TONE_SURVEY);
            visited += b->rgb == DM_RGB_VISITED;
            if (b->rgb == dm_tone_rgb(DM_TONE_SURVEY)) {
                CHECK(b->x == 34 + 9 * 8 && b->h == 10 && b->y == 239);
            }
        }
    }
    CHECK_EQ(cells, 41);
    CHECK_EQ(current, 1);
    CHECK_EQ(visited, 10 + 25);
    // The last 5 GHz cell (channel 177) ends at x 155.
    CHECK_EQ(v.boxes[v.box_count - 2].x + v.boxes[v.box_count - 2].w, 155);  // last is the footer rule

    // No 5 GHz: one strip row.
    dm_input_t in = scenario_input(scenario("surveying"));
    in.has_5ghz = false;
    v = build(&in, DM_PAGE_STATUS);
    CHECK(!has(&v, "5"));

    // Counts unknown yet: no deltas. BLE off: no BLE row.
    in = scenario_input(scenario("surveying"));
    in.aps_per_min = in.clients_per_min = in.ble_per_min = -1;
    in.ble_on = false;
    v = build(&in, DM_PAGE_STATUS);
    CHECK(!has_prefix(&v, "+"));
    CHECK(!has(&v, "BLE"));
    // A send from the last survey is not this survey's.
    in.last_sent_ms = in.survey_start_ms - 1;
    v = build(&in, DM_PAGE_STATUS);
    CHECK(has(&v, "Not yet"));

    v = build_id("v_surveying_sending");
    CHECK(has(&v, "Sending"));
    t = find(&v, "23% left");
    CHECK(t != NULL && t->rgb == dm_tone_rgb(DM_TONE_WARN));

    v = build_id("v_surveying_ble_only");
    CHECK(has(&v, "BLE only, no Wi-Fi"));
    CHECK(!has(&v, "APs"));
    CHECK(find(&v, "BLE")->y == 72);
    CHECK(!has(&v, "2.4"));

    v = build_id("phone_away");
    CHECK(has(&v, "Phone away"));
    t = find(&v, "4:12");
    CHECK(t != NULL && t->font == DM_FONT_20 && t->rgb == dm_tone_rgb(DM_TONE_WARN));
    CHECK(has(&v, "Not sent yet"));
    CHECK(has(&v, "23%"));
    CHECK(!has(&v, "2.4"));
    CHECK_EQ(v.bar_count, 1);
    CHECK_EQ(v.bars[0].permille, 230);
}

static void test_pages(void)
{
    CHECK_EQ(dm_page_next(DM_PAGE_STATUS, true), DM_PAGE_SURVEY);
    CHECK_EQ(dm_page_next(DM_PAGE_SURVEY, true), DM_PAGE_SCOUT);
    CHECK_EQ(dm_page_next(DM_PAGE_SCOUT, true), DM_PAGE_STATUS);
    CHECK_EQ(dm_page_next(DM_PAGE_STATUS, false), DM_PAGE_SCOUT);
    CHECK_EQ(dm_page_next(DM_PAGE_SCOUT, false), DM_PAGE_STATUS);
    CHECK_EQ(dm_page_valid(DM_PAGE_SURVEY, false), DM_PAGE_STATUS);
    CHECK_EQ(dm_page_valid(DM_PAGE_SURVEY, true), DM_PAGE_SURVEY);
    CHECK_EQ(dm_page_valid(DM_PAGE_SCOUT, false), DM_PAGE_SCOUT);
    CHECK_EQ(dm_page_valid((dm_page_t)7, true), DM_PAGE_STATUS);

    dm_view_t v = build_id("page_survey");
    CHECK(has(&v, "Survey"));
    CHECK(has(&v, "2/3"));
    CHECK(has(&v, "412"));
    CHECK(has(&v, "48k"));
    CHECK(has(&v, "0%"));
    CHECK(has(&v, "-61 dBm"));
    CHECK(has(&v, "9 sats"));
    CHECK(has(&v, "On"));
    CHECK(v.spark.show);
    CHECK_EQ(v.spark.count, DM_SPARK_N);
    CHECK_EQ(v.spark.values[DM_SPARK_N - 1], 412);
    CHECK_EQ(v.spark.pad_left, 5);
    CHECK(v.spark.max >= 412);

    dm_input_t in = scenario_input(scenario("surveying"));
    in.rssi_known = false;
    in.gps = DM_GPS_NONE;
    in.ble_on = false;
    in.fps_hist_count = 3;
    in.fps_hist[0] = 1;
    in.fps_hist[1] = 2;
    in.fps_hist[2] = 3;
    v = build(&in, DM_PAGE_SURVEY);
    CHECK(has(&v, "-"));
    CHECK(!has(&v, "GPS"));
    CHECK(has(&v, "Off"));
    CHECK(find(&v, "BLE scan")->y == 221);  // the GPS row's place
    CHECK_EQ(v.spark.count, 3);
    CHECK_EQ(v.spark.values[DM_SPARK_N - 1], 3);  // newest at the right
    CHECK_EQ(v.spark.max, 10);                    // at least 10
    in.gps = DM_GPS_NO_FIX;
    v = build(&in, DM_PAGE_SURVEY);
    CHECK(has(&v, "No fix"));
    in.gps = DM_GPS_FIX;
    in.gps_sats = 1;
    v = build(&in, DM_PAGE_SURVEY);
    CHECK(has(&v, "1 sat"));

    v = build_id("page_scout");
    CHECK(has(&v, "This Scout"));
    CHECK(has(&v, "2/2"));  // not surveying: Status, This Scout
    CHECK(has(&v, "1.5.0"));
    CHECK(has(&v, "3.92 V"));
    CHECK(has(&v, "Drawing"));
    CHECK(has(&v, "142 mA"));
    CHECK(has(&v, "7 h"));
    CHECK(has(&v, "2 h 14 m"));
    in = scenario_input(scenario("surveying"));
    v = build(&in, DM_PAGE_SCOUT);
    CHECK(has(&v, "3/3"));

    in = scenario_input(scenario("usb_ambient"));
    v = build(&in, DM_PAGE_SCOUT);
    CHECK(has(&v, "Charging"));
    CHECK(has(&v, "480 mA"));
    CHECK(find(&v, "Time left") != NULL);
    in.charging = false;
    v = build(&in, DM_PAGE_SCOUT);
    CHECK(has(&v, "On USB"));
    CHECK(has(&v, "Full"));
    in = scenario_input(scenario("connected"));
    in.time_left_min = -1;
    in.battery_ma_known = false;
    v = build(&in, DM_PAGE_SCOUT);
    CHECK(!has(&v, "142 mA"));
    in.has_battery = false;
    v = build(&in, DM_PAGE_SCOUT);
    CHECK(has(&v, "None"));
    CHECK(!has(&v, "Drawing"));
    CHECK(!has(&v, "Time left"));
    // A long version ends in "..." instead of running into its label.
    in = scenario_input(scenario("connected"));
    strcpy(in.firmware, "1.5.0-rc.12+g1a");
    v = build(&in, DM_PAGE_SCOUT);
    CHECK(find(&v, "1.5.0-rc.12+g1a")->max_w == 77);
}

// The LCD flush counters (display_lcd.c): chunks sent versus completed,
// compared across the 32-bit wrap.
static void test_flush_seq(void)
{
    CHECK(!display_seq_before(5, 5));  // all sent chunks done
    CHECK(display_seq_before(4, 5));   // one still in flight
    CHECK(!display_seq_before(6, 5));  // never in practice, but not "waiting"
    CHECK(display_seq_before(0xFFFFFFFFu, 0));  // sent wrapped, done not yet
    CHECK(!display_seq_before(0, 0xFFFFFFFFu));
    CHECK(!display_seq_before(3, 3));
    CHECK(display_seq_before(0xFFFFFFF0u, 2));
}

int main(void)
{
    test_flush_seq();
    test_metrics();
    test_scenarios_fit();
    test_screen_choice();
    test_status_bar();
    test_footer();
    test_status_screens();
    test_surveying();
    test_pages();
    test_panels();
    test_power_screens();
    test_wake();
    test_format();
    test_stats();
    test_heard();
    if (g_failures) {
        printf("display: %d of %d checks FAILED\n", g_failures, g_checks);
        return 1;
    }
    printf("display: OK (%d checks)\n", g_checks);
    return 0;
}
