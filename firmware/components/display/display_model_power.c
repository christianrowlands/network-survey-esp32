// The power-off screens ("Turn off?" and "Turning off") and the overlay
// panels: off hold, BOOT hold, auto-off warning, low battery and the toasts.
// The task loop decides when each applies (dm_input_t power fields); this
// file only draws them.

#include <string.h>

#include "display_format.h"
#include "display_model_internal.h"

#define BOOT_HOLD_SHOW_MS 300u
#define PAIR_HOLD_MS 3000u
#define WIPE_HOLD_MS 10000u
// BATTERY_1 is 18 px at 14 pt; the text after it starts there.
#define BATTERY_GLYPH_W 18

void dm_build_confirm_off(dmb_t *b)
{
    const dm_input_t *in = b->in;
    b->v->screen = DM_SCREEN_CONFIRM_OFF;
    dmb_group(b);
    dmb_text(b, DM_FONT_40, DM_RGB_TEXT, DM_ALIGN_CENTER, 0, 34, DM_SYM_POWER);
    dmb_text(b, DM_FONT_28, DM_RGB_TEXT, DM_ALIGN_CENTER, 0, 84, "Turn off?");
    dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_LEFT, 130, "The phone is away.");
    dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_LEFT, 146, "%u%% of this survey",
             (unsigned)in->buffered_percent);
    dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_LEFT, 162, "is not sent yet and");
    dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_LEFT, 178, "will be lost.");
    dmb_bar(b, DM_LEFT, 214, DM_RIGHT - DM_LEFT, 4, DM_RGB_MUTED, dm_permille(in->confirm_left_ms, DM_CONFIRM_MS));
    dmb_text(b, DM_FONT_14, DM_RGB_MUTED, DM_ALIGN_CENTER, 0, 226, "Cancels in %u s",
             (unsigned)((in->confirm_left_ms + 999) / 1000));
}

void dm_build_turning_off(dmb_t *b)
{
    const dm_input_t *in = b->in;
    b->v->screen = DM_SCREEN_TURNING_OFF;
    dmb_group(b);
    dmb_text(b, DM_FONT_40, DM_RGB_MUTED, DM_ALIGN_CENTER, 0, 60, DM_SYM_POWER);
    // 28 pt measured 157 px, too wide.
    dmb_text(b, DM_FONT_20, DM_RGB_TEXT, DM_ALIGN_CENTER, 0, 116, "Turning off");
    if (in->off_reason == DM_OFF_NO_PHONE) {
        char span[12];
        dm_fmt_minutes(span, sizeof(span), in->auto_off_min);
        dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_CENTER, 0, 150, "Not used for %s.", span);
    } else if (in->off_reason == DM_OFF_BATTERY) {
        dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_CENTER, 0, 150, "Battery empty.");
    }
    if (in->off_reason == DM_OFF_BATTERY) {
        dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_CENTER, 0, 184, "Charge it, then hold");
        dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_CENTER, 0, 200, DM_SYM_POWER " for 2 s.");
    } else {
        dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_CENTER, 0, 184, "Hold " DM_SYM_POWER " for 2 s to");
        dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_CENTER, 0, 200, "turn it on.");
    }
    // The Qwiic port stays powered while off, and a GPS draws 20 to 45 mA.
    if (in->gps_seen) {
        dmb_text(b, DM_FONT_14, dm_tone_rgb(DM_TONE_WARN), DM_ALIGN_CENTER, 0, 240, "GPS stays powered.");
        dmb_text(b, DM_FONT_14, dm_tone_rgb(DM_TONE_WARN), DM_ALIGN_CENTER, 0, 256, "Unplug it to store.");
    }
}

// --- overlay panels ---

static int item_bottom(int y, int h)
{
    return y + h - 1;
}

static bool overlaps(int y, int h, int top)
{
    return item_bottom(y, h) >= top && y <= DM_PANEL_BOTTOM;
}

// Drops every body group with any part from top down to the panel's bottom,
// so nothing shows half covered, then adds the panel itself.
static void panel(dmb_t *b, dm_panel_t kind, int top, uint32_t border)
{
    dm_view_t *v = b->v;
    bool hide[256] = {false};
    for (int i = 0; i < v->text_count; i++) {
        const dm_text_t *t = &v->texts[i];
        if (overlaps(t->y, DM_LINE_H[t->font], top)) {
            hide[t->group] = true;
        }
    }
    for (int i = 0; i < v->box_count; i++) {
        if (overlaps(v->boxes[i].y, v->boxes[i].h, top)) {
            hide[v->boxes[i].group] = true;
        }
    }
    for (int i = 0; i < v->bar_count; i++) {
        if (overlaps(v->bars[i].y, v->bars[i].h, top)) {
            hide[v->bars[i].group] = true;
        }
    }
    if (v->spark.show && overlaps(v->spark.y, v->spark.h, top)) {
        hide[v->spark.group] = true;
    }
    hide[DM_GROUP_CHROME] = false;

    uint8_t n = 0;
    for (int i = 0; i < v->text_count; i++) {
        if (!hide[v->texts[i].group]) {
            v->texts[n++] = v->texts[i];
        }
    }
    v->text_count = n;
    n = 0;
    for (int i = 0; i < v->box_count; i++) {
        if (!hide[v->boxes[i].group]) {
            v->boxes[n++] = v->boxes[i];
        }
    }
    v->box_count = n;
    n = 0;
    for (int i = 0; i < v->bar_count; i++) {
        if (!hide[v->bars[i].group]) {
            v->bars[n++] = v->bars[i];
        }
    }
    v->bar_count = n;
    if (hide[v->spark.group]) {
        memset(&v->spark, 0, sizeof(v->spark));
    }

    v->panel = kind;
    b->group = DM_GROUP_PANEL;
    dm_box_t *p = dmb_box(b, DM_LEFT, top, DM_RIGHT - DM_LEFT, DM_PANEL_BOTTOM - top, DM_RGB_SURFACE);
    p->radius = 10;
    p->border_w = 2;
    p->border_rgb = border;
}

static void line(dmb_t *b, int y, uint32_t rgb, const char *text)
{
    dmb_text(b, DM_FONT_14, rgb, DM_ALIGN_LEFT, DM_PANEL_LEFT, y, "%s", text);
}

static void panel_bar(dmb_t *b, uint32_t rgb, int permille)
{
    dmb_bar(b, DM_PANEL_LEFT, 248, DM_PANEL_RIGHT - DM_PANEL_LEFT, 6, rgb, permille);
}

static bool hold_off_panel(dmb_t *b)
{
    const dm_input_t *in = b->in;
    if (in->off_hold_ms < DM_OFF_HOLD_SHOW_MS) {
        return false;
    }
    if (in->off_blocked) {
        panel(b, DM_PANEL_OFF_BLOCKED, 216, DM_RGB_MUTED);
        line(b, 226, DM_RGB_TEXT, "Can't turn off");
        line(b, 242, DM_RGB_TEXT, "during an update.");
        return true;
    }
    if (in->state == DM_STATE_OTA) {
        return false;
    }
    panel(b, DM_PANEL_HOLD_OFF, 186, DM_RGB_TEXT);
    line(b, 196, DM_RGB_TEXT, DM_SYM_POWER " Keep holding");
    line(b, 212, DM_RGB_TEXT, "to turn off.");
    if (in->state == DM_STATE_SURVEYING) {
        line(b, 228, DM_RGB_MUTED, "The survey stops.");
    }
    panel_bar(b, DM_RGB_TEXT, dm_permille(in->off_hold_ms - DM_OFF_HOLD_SHOW_MS, DM_OFF_HOLD_MS - DM_OFF_HOLD_SHOW_MS));
    return true;
}

static bool hold_pair_panel(dmb_t *b)
{
    const dm_input_t *in = b->in;
    if (!in->boot_held || in->held_ms < BOOT_HOLD_SHOW_MS || in->state == DM_STATE_OTA) {
        return false;
    }
    uint32_t cyan = dm_tone_rgb(DM_TONE_PAIR), amber = dm_tone_rgb(DM_TONE_WARN);
    panel(b, DM_PANEL_HOLD_PAIR, 186, cyan);
    // "Keep holding to pair" on one line measured 150 px, over the 134 inside.
    if (in->held_ms < PAIR_HOLD_MS) {
        line(b, 196, DM_RGB_TEXT, "Keep holding");
        line(b, 212, DM_RGB_TEXT, "to pair.");
        panel_bar(b, cyan, dm_permille(in->held_ms, PAIR_HOLD_MS));
    } else if (in->held_at_boot && in->held_ms < WIPE_HOLD_MS) {
        line(b, 196, DM_RGB_TEXT, "Keep holding to");
        line(b, 212, DM_RGB_TEXT, "erase pairings");
        panel_bar(b, amber, dm_permille(in->held_ms - PAIR_HOLD_MS, WIPE_HOLD_MS - PAIR_HOLD_MS));
    } else if (in->held_at_boot) {
        line(b, 196, DM_RGB_TEXT, "Erasing pairings");
        panel_bar(b, amber, 1000);
    } else {
        line(b, 196, DM_RGB_TEXT, "Pairing is open.");
        line(b, 212, DM_RGB_TEXT, "Let go.");
        panel_bar(b, cyan, 1000);
    }
    return true;
}

static bool auto_off_panel(dmb_t *b)
{
    const dm_input_t *in = b->in;
    if (in->auto_off_left_ms == 0) {
        return false;
    }
    char left[12];
    dm_fmt_countdown(left, sizeof(left), in->auto_off_left_ms);
    panel(b, DM_PANEL_AUTO_OFF, 160, DM_RGB_MUTED);
    line(b, 170, DM_RGB_TEXT, "Not in use, so it");
    dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_PANEL_LEFT, 186, "turns off in %s.", left);
    line(b, 202, DM_RGB_TEXT, "Press a button");
    line(b, 218, DM_RGB_TEXT, "to keep it on.");
    panel_bar(b, DM_RGB_MUTED, dm_permille(in->auto_off_left_ms, DM_AUTO_OFF_WARN_MS));
    return true;
}

static void toast_panel(dmb_t *b)
{
    const dm_input_t *in = b->in;
    switch (in->toast) {
    case DM_TOAST_PAIRED:
        panel(b, DM_PANEL_PAIRED, 206, dm_tone_rgb(DM_TONE_SURVEY));
        line(b, 216, DM_RGB_TEXT, "Paired. Ready to");
        line(b, 232, DM_RGB_TEXT, "use with the app.");
        break;
    case DM_TOAST_BONDS_WIPED:
        panel(b, DM_PANEL_ERASED, 190, dm_tone_rgb(DM_TONE_WARN));
        line(b, 200, DM_RGB_TEXT, "Pairings erased.");
        line(b, 216, DM_RGB_TEXT, "Pair a phone");
        line(b, 232, DM_RGB_TEXT, "again to use it.");
        break;
    case DM_TOAST_LOW_BATTERY: {
        uint32_t red = dm_tone_rgb(DM_TONE_ERROR);
        panel(b, DM_PANEL_LOW_BATTERY, 196, red);
        line(b, 206, red, DM_SYM_BATTERY_1);
        dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_PANEL_LEFT + BATTERY_GLYPH_W, 206, " Battery %d%%",
                 in->battery_percent < 0 ? 0 : in->battery_percent);
        if (in->time_left_min >= 0) {
            char left[12];
            dm_fmt_time_left(left, sizeof(left), (uint32_t)in->time_left_min);
            dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, DM_PANEL_LEFT, 222, "About %s left.", left);
        }
        line(b, 238, DM_RGB_MUTED, "Plug in USB-C.");
        break;
    }
    case DM_TOAST_NONE:
        break;
    }
}

void dm_build_panel(dmb_t *b)
{
    // One panel at a time: what the user is doing with a button first.
    if (hold_off_panel(b) || hold_pair_panel(b) || auto_off_panel(b)) {
        return;
    }
    if (b->in->state != DM_STATE_OTA) {
        toast_panel(b);
    }
}
