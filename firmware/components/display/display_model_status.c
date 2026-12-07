// The Status page for each board state: starting, pairing, idle (no phone or
// connected), surveying (phone near or away), updating and the error screen.
// Positions follow the approved layout; the host tests measure every label.

#include <stdio.h>

#include "display_format.h"
#include "display_model_internal.h"

#define BUFFERED_SHOW_PERCENT 10

void dm_build_starting(dmb_t *b)
{
    const dm_input_t *in = b->in;
    b->v->screen = DM_SCREEN_STARTING;
    dm_band(b, DM_TONE_MUTED, "Starting", NULL);
    dmb_group(b);
    dmb_text(b, DM_FONT_28, DM_RGB_TEXT, DM_ALIGN_CENTER, 0, 92, "NS Scout");
    dm_text_t *fw = dmb_text(b, DM_FONT_14, DM_RGB_MUTED, DM_ALIGN_CENTER, 0, 132, "Firmware %s", in->firmware);
    fw->max_w = DM_RIGHT - DM_LEFT;
    // Only an automatic off needs explaining: the user did a manual one.
    if (in->last_off_reason == DM_OFF_NO_PHONE || in->last_off_reason == DM_OFF_BATTERY) {
        dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_CENTER, 0, 172, "Turned off last time:");
        if (in->last_off_reason == DM_OFF_NO_PHONE) {
            char span[12];
            dm_fmt_minutes(span, sizeof(span), in->auto_off_min);
            dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_CENTER, 0, 190, "no phone for %s", span);
        } else {
            dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_CENTER, 0, 190, "battery empty");
        }
    }
    if (in->power_on_held) {
        dmb_text(b, DM_FONT_20, DM_RGB_TEXT, DM_ALIGN_CENTER, 0, 232, "You can let go");
    }
}

// How to pair, four lines from y. The same words work for both apps: iPhone
// lists the Scout under Survey > Scouts with Connect, Android under NS Scout
// > Add a Scout with Pair.
static void pair_copy(dmb_t *b, int y)
{
    dmb_group(b);
    dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_LEFT, y, "In Network Survey,");
    dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_LEFT, y + 18, "tap Pair (Android)");
    dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_LEFT, y + 36, "or Connect (iPhone)");
    dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_LEFT, y + 54, "next to NS-%s.", b->in->short_id);
}

void dm_build_pairing(dmb_t *b)
{
    const dm_input_t *in = b->in;
    dm_band(b, DM_TONE_PAIR, "Ready to pair", NULL);
    if (in->window_left_ms > 0) {
        b->v->screen = DM_SCREEN_PAIRING;
        dmb_name(b, 66);
        char left[12];
        dm_fmt_countdown(left, sizeof(left), in->window_left_ms);
        dmb_group(b);
        dmb_text(b, DM_FONT_40, DM_RGB_TEXT, DM_ALIGN_CENTER, 0, 100, "%s", left);
        dmb_text(b, DM_FONT_14, DM_RGB_MUTED, DM_ALIGN_CENTER, 0, 146, "left to pair");
        dmb_bar(b, DM_LEFT, 168, DM_RIGHT - DM_LEFT, 6, dm_tone_rgb(DM_TONE_PAIR),
                dm_permille(in->window_left_ms, PAIR_WINDOW_MS));
        pair_copy(b, 186);
    } else {
        b->v->screen = DM_SCREEN_NOT_PAIRED;
        dmb_name(b, 68);
        dmb_group(b);
        dmb_text(b, DM_FONT_14, DM_RGB_MUTED, DM_ALIGN_CENTER, 0, 106, "No phone paired yet.");
        pair_copy(b, 136);
    }
}

// What the last survey found, under a rule at rule_y. The rows are pitch
// apart from row0.
static void last_survey(dmb_t *b, int rule_y, int header_y, int row0, int pitch)
{
    const dm_last_survey_t *s = &b->in->last_survey;
    dmb_group(b);
    dmb_rule(b, rule_y);
    if (!s->valid) {
        dmb_text(b, DM_FONT_14, DM_RGB_MUTED, DM_ALIGN_LEFT, DM_LEFT, rule_y + 12, "No survey since it");
        dmb_text(b, DM_FONT_14, DM_RGB_MUTED, DM_ALIGN_LEFT, DM_LEFT, rule_y + 28, "was turned on.");
        return;
    }
    char buf[16];
    uint64_t now = b->in->now_ms;
    dm_fmt_ago(buf, sizeof(buf), now > s->ended_ms ? now - s->ended_ms : 0);
    // "Survey", not "Last survey": with "59 min ago" that measured 161 px.
    dmb_text(b, DM_FONT_14, DM_RGB_MUTED, DM_ALIGN_LEFT, DM_LEFT, header_y, "Survey");
    dmb_text(b, DM_FONT_14, DM_RGB_MUTED, DM_ALIGN_RIGHT, DM_RIGHT, header_y, "%s", buf);
    const char *labels[4] = {"Ran for", "APs", "Clients", "BLE"};
    uint32_t counts[4] = {0, s->aps, s->clients, s->ble_devices};
    int rows = s->ble_on ? 4 : 3;
    for (int i = 0; i < rows; i++) {
        int y = row0 + i * pitch;
        if (i == 0) {
            dm_fmt_clock(buf, sizeof(buf), s->ran_ms);
        } else {
            dm_fmt_count(buf, sizeof(buf), counts[i], s->full);
        }
        dmb_text(b, DM_FONT_14, DM_RGB_MUTED, DM_ALIGN_LEFT, DM_LEFT, y + 3, "%s", labels[i]);
        dmb_text(b, DM_FONT_20, DM_RGB_TEXT, DM_ALIGN_RIGHT, DM_RIGHT, y, "%s", buf);
    }
}

void dm_build_idle(dmb_t *b)
{
    if (b->in->connections > 0) {
        b->v->screen = DM_SCREEN_CONNECTED;
        dm_band(b, DM_TONE_CONNECTED, "Connected", NULL);
        dmb_name(b, 68);
        dmb_group(b);
        dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_LEFT, 106, "Start a survey in");
        dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_LEFT, 122, "Network Survey.");
        last_survey(b, 150, 158, 178, 24);
    } else {
        b->v->screen = DM_SCREEN_NO_PHONE;
        dm_band(b, DM_TONE_MUTED, "No phone", NULL);
        dmb_name(b, 68);
        dmb_group(b);
        dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_LEFT, 106, "Open the Network");
        dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_LEFT, 122, "Survey app near this");
        dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_LEFT, 138, "Scout to connect.");
        last_survey(b, 158, 166, 186, 22);
    }
}

// One count: label, 28 pt value and, in its own group, the growth per minute.
static void count_row(dmb_t *b, int top, const char *label, uint32_t n, int32_t per_min)
{
    char buf[16];
    dm_fmt_count(buf, sizeof(buf), n, b->in->counts_full);
    dmb_group(b);
    dmb_text(b, DM_FONT_14, DM_RGB_MUTED, DM_ALIGN_LEFT, DM_LEFT, top + 8, "%s", label);
    dmb_text(b, DM_FONT_28, DM_RGB_TEXT, DM_ALIGN_RIGHT, DM_RIGHT, top, "%s", buf);
    if (per_min >= 0) {
        dmb_group(b);
        dm_fmt_count(buf, sizeof(buf), (uint32_t)per_min, false);
        uint32_t c = per_min > 0 ? dm_tone_rgb(DM_TONE_SURVEY) : DM_RGB_MUTED;
        dmb_text(b, DM_FONT_14, c, DM_ALIGN_RIGHT, DM_RIGHT, top + 30, "+%s /min", buf);
    }
}

static void count_rows(dmb_t *b)
{
    const dm_input_t *in = b->in;
    if (in->ble_only) {
        count_row(b, 64, "BLE", in->ble_devices, in->ble_per_min);
        return;
    }
    count_row(b, 64, "APs", in->aps, in->aps_per_min);
    count_row(b, 110, "Clients", in->clients, in->clients_per_min);
    if (in->ble_on) {
        count_row(b, 156, "BLE", in->ble_devices, in->ble_per_min);
    }
}

// Which channels the radio hops over: the current one tall and green, those
// visited in the last 10 s dim green. It replaces a channel number, which
// changed every 150 to 250 ms and could not be read.
static void hop_strip(dmb_t *b)
{
    const dm_input_t *in = b->in;
    dmb_group(b);
    dmb_text(b, DM_FONT_14, DM_RGB_MUTED, DM_ALIGN_LEFT, DM_LEFT, 236, "2.4");
    int cells = in->has_5ghz ? DM_CHANNELS : DM_CHANNELS_24;
    if (in->has_5ghz) {
        dmb_text(b, DM_FONT_14, DM_RGB_MUTED, DM_ALIGN_LEFT, DM_LEFT, 254, "5");
    }
    for (int i = 0; i < cells; i++) {
        int x, y, w;
        if (i < DM_CHANNELS_24) {
            x = 34 + 9 * i;
            y = 240;
            w = 7;
        } else {
            // Gaps where the 5 GHz channel numbers jump: 64 to 100, 144 to 149.
            int k = i - DM_CHANNELS_24;
            x = 34 + 4 * k + (k >= 20 ? 10 : k >= 8 ? 5 : 0);
            y = 258;
            w = 3;
        }
        if (i == in->channel_index) {
            dmb_box(b, x, y - 1, w, 10, dm_tone_rgb(DM_TONE_SURVEY));
        } else {
            dmb_box(b, x, y, w, 8, (in->visited_mask >> i) & 1 ? DM_RGB_VISITED : DM_RGB_DIVIDER);
        }
    }
}

void dm_build_surveying(dmb_t *b)
{
    const dm_input_t *in = b->in;
    char buf[16];
    bool away = in->orphan_left_ms > 0;
    b->v->screen = away ? DM_SCREEN_PHONE_AWAY : DM_SCREEN_SURVEYING;
    dm_band(b, away ? DM_TONE_WARN : DM_TONE_SURVEY, away ? "Phone away" : "Surveying", NULL);
    count_rows(b);
    dmb_group(b);
    dmb_rule(b, 206);
    if (away) {
        // How long the Scout keeps listening matters more than the channels.
        dm_fmt_countdown(buf, sizeof(buf), in->orphan_left_ms);
        dmb_group(b);
        dmb_text(b, DM_FONT_14, DM_RGB_MUTED, DM_ALIGN_LEFT, DM_LEFT, 212, "Stops in");
        dmb_text(b, DM_FONT_20, dm_tone_rgb(DM_TONE_WARN), DM_ALIGN_RIGHT, DM_RIGHT, 209, "%s", buf);
        dmb_text(b, DM_FONT_14, DM_RGB_MUTED, DM_ALIGN_LEFT, DM_LEFT, 238, "Not sent yet");
        dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_RIGHT, DM_RIGHT, 238, "%u%%", (unsigned)in->buffered_percent);
        dmb_bar(b, DM_LEFT, 260, DM_RIGHT - DM_LEFT, 6, dm_tone_rgb(DM_TONE_WARN), in->buffered_percent * 10);
        return;
    }
    dmb_group(b);
    if (in->buffered_percent >= BUFFERED_SHOW_PERCENT) {
        dmb_text(b, DM_FONT_14, DM_RGB_MUTED, DM_ALIGN_LEFT, DM_LEFT, 212, "Sending");
        dmb_text(b, DM_FONT_14, dm_tone_rgb(DM_TONE_WARN), DM_ALIGN_RIGHT, DM_RIGHT, 212, "%u%% left",
                 (unsigned)in->buffered_percent);
    } else {
        dmb_text(b, DM_FONT_14, DM_RGB_MUTED, DM_ALIGN_LEFT, DM_LEFT, 212, "Last sent");
        // A send from before this survey does not count.
        if (in->last_sent_ms == 0 || in->last_sent_ms < in->survey_start_ms) {
            snprintf(buf, sizeof(buf), "Not yet");
        } else {
            dm_fmt_ago(buf, sizeof(buf), in->now_ms > in->last_sent_ms ? in->now_ms - in->last_sent_ms : 0);
        }
        dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_RIGHT, DM_RIGHT, 212, "%s", buf);
    }
    if (in->ble_only) {
        dmb_text(b, DM_FONT_14, DM_RGB_MUTED, DM_ALIGN_LEFT, DM_LEFT, 240, "BLE only, no Wi-Fi");
    } else {
        hop_strip(b);
    }
}

void dm_build_updating(dmb_t *b)
{
    const dm_input_t *in = b->in;
    b->v->screen = DM_SCREEN_UPDATING;
    dm_band(b, DM_TONE_OTA, "Updating", NULL);
    dmb_group(b);
    if (in->ota_total > 0) {
        int p = dm_permille(in->ota_done, in->ota_total);
        char done[12], total[12];
        dm_fmt_mb(done, sizeof(done), in->ota_done);
        dm_fmt_mb(total, sizeof(total), in->ota_total);
        dmb_text(b, DM_FONT_40, DM_RGB_TEXT, DM_ALIGN_CENTER, 0, 76, "%d%%", p / 10);
        dmb_bar(b, DM_LEFT, 128, DM_RIGHT - DM_LEFT, 6, dm_tone_rgb(DM_TONE_OTA), p);
        dmb_text(b, DM_FONT_14, DM_RGB_MUTED, DM_ALIGN_CENTER, 0, 144, "%s of %s MB", done, total);
    } else {
        dmb_text(b, DM_FONT_14, DM_RGB_MUTED, DM_ALIGN_CENTER, 0, 144, "Getting ready");
    }
    dmb_group(b);
    dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_LEFT, 180, "Keep it powered and");
    dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_LEFT, 196, "near the phone. It");
    dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_LEFT, 212, "restarts by itself.");
}

void dm_build_error(dmb_t *b)
{
    b->v->screen = DM_SCREEN_ERROR;
    dm_band(b, DM_TONE_ERROR, "Problem", NULL);
    dmb_group(b);
    dmb_text(b, DM_FONT_40, dm_tone_rgb(DM_TONE_ERROR), DM_ALIGN_CENTER, 0, 66, DM_SYM_WARNING);
    dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_LEFT, 120, "Part of the Scout");
    dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_LEFT, 136, "did not start.");
    // Unplugging does not restart a Scout with a battery: the power path
    // keeps the battery connected. Turning it off and on does.
    if (b->in->can_power_off) {
        dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_LEFT, 166, "To restart it, hold");
        dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_LEFT, 182, DM_SYM_POWER " 3 s to turn off,");
        dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_LEFT, 198, "then hold it 2 s.");
        dmb_text(b, DM_FONT_14, DM_RGB_MUTED, DM_ALIGN_LEFT, DM_LEFT, 228, "Or press Reset in");
        dmb_text(b, DM_FONT_14, DM_RGB_MUTED, DM_ALIGN_LEFT, DM_LEFT, 244, "the side pinhole.");
    } else {
        dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_LEFT, 166, "To restart it, press");
        dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_LEFT, 182, "Reset in the side");
        dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_LEFT, 198, "pinhole.");
    }
}
