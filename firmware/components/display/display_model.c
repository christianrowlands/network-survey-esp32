// dm_build: picks the screen for the board's state and adds the chrome
// around it (status bar, state band, footer hints over the two buttons).
// The screens themselves are in display_model_status.c, _pages.c and
// _power.c; the builder helpers they share are here.

#include <stdio.h>
#include <string.h>

#include "display_format.h"
#include "display_model_internal.h"

#define TOAST_MS 4000u
#define LOW_BATTERY_TOAST_MS 6000u

const int16_t DM_LINE_H[DM_FONT_COUNT] = {16, 22, 30, 44};

static const uint32_t TONE_RGB[DM_TONE_COUNT] = {
    [DM_TONE_MUTED] = DM_RGB_MUTED,
    [DM_TONE_CONNECTED] = 0x3B82F6,
    [DM_TONE_SURVEY] = 0x22C55E,
    [DM_TONE_PAIR] = 0x22D3EE,
    [DM_TONE_OTA] = 0xE879F9,
    [DM_TONE_ERROR] = 0xF87171,
    [DM_TONE_WARN] = 0xFBBF24,
};

uint32_t dm_tone_rgb(dm_tone_t tone)
{
    return tone < DM_TONE_COUNT ? TONE_RGB[tone] : DM_RGB_MUTED;
}

int dm_permille(uint64_t num, uint64_t den)
{
    if (den == 0) {
        return 0;
    }
    uint64_t p = num * 1000 / den;
    return p > 1000 ? 1000 : (int)p;
}

// --- builder ---

void dmb_group(dmb_t *b)
{
    if (b->group < DM_GROUP_PANEL - 1) {
        b->group++;
    }
}

dm_text_t *dmb_text(dmb_t *b, dm_font_t font, uint32_t rgb, dm_align_t align, int x, int y, const char *fmt, ...)
{
    dm_view_t *v = b->v;
    if (v->text_count >= DM_MAX_TEXTS) {
        v->overflow = true;
        static dm_text_t sink;
        return &sink;  // dropped, but the caller may still set fields
    }
    dm_text_t *t = &v->texts[v->text_count++];
    memset(t, 0, sizeof(*t));
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(t->text, sizeof(t->text), fmt, ap);
    va_end(ap);
    t->rgb = rgb;
    t->x = (int16_t)x;
    t->y = (int16_t)y;
    t->font = (uint8_t)font;
    t->align = (uint8_t)align;
    t->group = b->group;
    return t;
}

dm_box_t *dmb_box(dmb_t *b, int x, int y, int w, int h, uint32_t rgb)
{
    dm_view_t *v = b->v;
    if (v->box_count >= DM_MAX_BOXES) {
        v->overflow = true;
        static dm_box_t sink;
        return &sink;
    }
    dm_box_t *o = &v->boxes[v->box_count++];
    memset(o, 0, sizeof(*o));
    o->x = (int16_t)x;
    o->y = (int16_t)y;
    o->w = (int16_t)w;
    o->h = (int16_t)h;
    o->rgb = rgb;
    o->opa = 255;
    o->group = b->group;
    return o;
}

dm_bar_t *dmb_bar(dmb_t *b, int x, int y, int w, int h, uint32_t rgb, int permille)
{
    dm_view_t *v = b->v;
    if (v->bar_count >= DM_MAX_BARS) {
        v->overflow = true;
        static dm_bar_t sink;
        return &sink;
    }
    dm_bar_t *o = &v->bars[v->bar_count++];
    o->x = (int16_t)x;
    o->y = (int16_t)y;
    o->w = (int16_t)w;
    o->h = (int16_t)h;
    o->rgb = rgb;
    o->permille = (int16_t)(permille < 0 ? 0 : permille > 1000 ? 1000 : permille);
    o->group = b->group;
    return o;
}

void dmb_rule(dmb_t *b, int y)
{
    dmb_box(b, DM_LEFT, y, DM_RIGHT - DM_LEFT, 1, DM_RGB_DIVIDER);
}

dm_text_t *dmb_row(dmb_t *b, int y, const char *label, const char *value)
{
    dmb_group(b);
    dmb_text(b, DM_FONT_14, DM_RGB_MUTED, DM_ALIGN_LEFT, DM_LEFT, y + 3, "%s", label);
    return dmb_text(b, DM_FONT_20, DM_RGB_TEXT, DM_ALIGN_RIGHT, DM_RIGHT, y, "%s", value);
}

void dmb_name(dmb_t *b, int y)
{
    dmb_group(b);
    if (b->in->short_id[0] != '\0') {
        dmb_text(b, DM_FONT_28, DM_RGB_TEXT, DM_ALIGN_CENTER, 0, y, "NS-%s", b->in->short_id);
    } else {
        dmb_text(b, DM_FONT_28, DM_RGB_TEXT, DM_ALIGN_CENTER, 0, y, "NS Scout");
    }
}

// --- chrome ---

static const char *battery_glyph(int pct)
{
    return pct > 80   ? DM_SYM_BATTERY_FULL
           : pct > 55 ? DM_SYM_BATTERY_3
           : pct > 30 ? DM_SYM_BATTERY_2
           : pct > 10 ? DM_SYM_BATTERY_1
                      : DM_SYM_BATTERY_EMPTY;
}

void dm_status_bar(dmb_t *b)
{
    const dm_input_t *in = b->in;
    uint8_t saved = b->group;
    b->group = DM_GROUP_CHROME;
    bool surveying = in->state == DM_STATE_SURVEYING;
    if (in->ready) {
        uint32_t bt = surveying && in->orphan_left_ms > 0 ? dm_tone_rgb(DM_TONE_WARN)
                      : in->connections > 0               ? dm_tone_rgb(DM_TONE_CONNECTED)
                                                          : DM_RGB_MUTED;
        dmb_text(b, DM_FONT_14, bt, DM_ALIGN_LEFT, 8, 3, DM_SYM_BLUETOOTH);
        if (in->gps != DM_GPS_NONE && in->state != DM_STATE_OTA) {
            uint32_t c = in->gps == DM_GPS_FIX ? DM_RGB_TEXT : DM_RGB_MUTED;
            dmb_text(b, DM_FONT_14, c, DM_ALIGN_LEFT, 24, 3, DM_SYM_GPS);
        }
        if (surveying && in->now_ms >= in->survey_start_ms) {
            char clock[16];
            dm_fmt_clock(clock, sizeof(clock), in->now_ms - in->survey_start_ms);
            dmb_text(b, DM_FONT_14, DM_RGB_TEXT, DM_ALIGN_LEFT, 46, 3, "%s", clock);
        }
    }
    if (in->has_battery && in->battery_percent >= 0) {
        int pct = in->battery_percent > 100 ? 100 : in->battery_percent;
        bool external = in->charging || in->on_external_power;
        uint32_t c = in->charging                               ? dm_tone_rgb(DM_TONE_SURVEY)
                     : !external && pct <= DM_BATTERY_LOW_PERCENT ? dm_tone_rgb(DM_TONE_ERROR)
                                                                  : DM_RGB_TEXT;
        dmb_text(b, DM_FONT_14, c, DM_ALIGN_RIGHT, DM_RIGHT, 3, "%s %d%%", external ? DM_SYM_CHARGE : battery_glyph(pct),
                 pct);
    }
    b->group = saved;
}

void dm_band(dmb_t *b, dm_tone_t tone, const char *word, const char *index)
{
    uint8_t saved = b->group;
    b->group = DM_GROUP_CHROME;
    b->v->tone = tone;
    dm_box_t *box = dmb_box(b, DM_LEFT, 26, DM_RIGHT - DM_LEFT, 32, DM_RGB_SURFACE);
    box->radius = 8;
    box->border_w = 2;
    box->border_rgb = dm_tone_rgb(tone);
    if (tone != DM_TONE_MUTED) {
        box->rgb = dm_tone_rgb(tone);
        box->opa = 76;  // LV_OPA_30
    }
    dm_text_t *t = dmb_text(b, DM_FONT_20, DM_RGB_TEXT, DM_ALIGN_LEFT, 16, 31, "%s", word);
    t->max_w = 138;
    if (index != NULL) {
        dmb_text(b, DM_FONT_14, DM_RGB_MUTED, DM_ALIGN_RIGHT, 154, 34, "%s", index);
    }
    b->group = saved;
}

typedef struct {
    const char *io0_press, *io0_hold, *boot_press, *boot_hold;
    uint32_t io0_rgb;
} footer_t;

static void footer(dmb_t *b, const footer_t *f)
{
    uint8_t saved = b->group;
    b->group = DM_GROUP_CHROME;
    dmb_rule(b, 279);
    // IO0 is the bottom-left button, BOOT the bottom-right; flipped 180
    // degrees they trade places, and each hint stays over its own button.
    bool flip = b->in->flip;
    int io0_x = flip ? DM_RIGHT : DM_LEFT, boot_x = flip ? DM_LEFT : DM_RIGHT;
    dm_align_t io0_al = flip ? DM_ALIGN_RIGHT : DM_ALIGN_LEFT, boot_al = flip ? DM_ALIGN_LEFT : DM_ALIGN_RIGHT;
    if (f->io0_press != NULL) {
        dmb_text(b, DM_FONT_14, f->io0_rgb, io0_al, io0_x, 284, "%s", f->io0_press);
    }
    if (f->io0_hold != NULL) {
        dmb_text(b, DM_FONT_14, DM_RGB_MUTED, io0_al, io0_x, 302, "%s", f->io0_hold);
    }
    if (f->boot_press != NULL) {
        dmb_text(b, DM_FONT_14, DM_RGB_TEXT, boot_al, boot_x, 284, "%s", f->boot_press);
    }
    if (f->boot_hold != NULL) {
        dmb_text(b, DM_FONT_14, DM_RGB_MUTED, boot_al, boot_x, 302, "%s", f->boot_hold);
    }
    b->group = saved;
}

static void standard_footer(dmb_t *b)
{
    footer_t f = {
        .io0_press = "Next",
        .io0_hold = b->in->can_power_off ? DM_SYM_POWER " Hold: off" : NULL,
        // The open pairing window keeps the screen on, so BOOT's screen-off
        // press does nothing then.
        .boot_press = b->in->window_left_ms > 0 ? NULL : "Screen off",
        .boot_hold = "Hold: pair",
        .io0_rgb = DM_RGB_TEXT,
    };
    footer(b, &f);
}

// --- dm_build ---

static void build_status(dmb_t *b)
{
    const dm_input_t *in = b->in;
    if (!in->ready) {
        dm_build_starting(b);
    } else if (in->error && in->window_left_ms == 0) {
        dm_build_error(b);  // an open pairing window still shows, so pairing works
    } else if (in->pairable) {
        dm_build_pairing(b);
    } else if (in->state == DM_STATE_SURVEYING) {
        dm_build_surveying(b);
    } else {
        dm_build_idle(b);
    }
}

void dm_build(const dm_input_t *in, dm_page_t page, dm_view_t *out)
{
    memset(out, 0, sizeof(*out));
    out->bg_rgb = DM_RGB_BG;
    out->tone = DM_TONE_MUTED;
    dmb_t b = {.v = out, .in = in, .group = DM_GROUP_CHROME};
    page = dm_page_valid(page, in->state == DM_STATE_SURVEYING);

    if (in->turning_off) {
        dm_build_turning_off(&b);  // no chrome
        return;
    }
    if (in->confirm_off) {
        dm_status_bar(&b);
        dm_build_confirm_off(&b);
        footer_t f = {.io0_press = "Turn off", .boot_press = "Cancel", .io0_rgb = dm_tone_rgb(DM_TONE_ERROR)};
        footer(&b, &f);
        return;
    }
    dm_status_bar(&b);
    if (in->state == DM_STATE_OTA) {
        dm_build_updating(&b);  // takes over every page; no footer
    } else if (page == DM_PAGE_SURVEY) {
        dm_build_survey_page(&b);
        standard_footer(&b);
    } else if (page == DM_PAGE_SCOUT) {
        dm_build_scout_page(&b);
        standard_footer(&b);
    } else {
        build_status(&b);
        if (in->ready) {
            standard_footer(&b);  // the buttons are not live while starting
        }
    }
    dm_build_panel(&b);
}

dm_page_t dm_page_next(dm_page_t page, bool surveying)
{
    switch (page) {
    case DM_PAGE_STATUS:
        return surveying ? DM_PAGE_SURVEY : DM_PAGE_SCOUT;
    case DM_PAGE_SURVEY:
        return DM_PAGE_SCOUT;
    default:
        return DM_PAGE_STATUS;
    }
}

dm_page_t dm_page_valid(dm_page_t page, bool surveying)
{
    if (page >= DM_PAGE_COUNT || (page == DM_PAGE_SURVEY && !surveying)) {
        return DM_PAGE_STATUS;
    }
    return page;
}

// --- wake, toasts, keep on ---

static bool battery_went_low(const dm_input_t *prev, const dm_input_t *cur)
{
    return cur->has_battery && !cur->charging && cur->battery_percent >= 0 &&
           cur->battery_percent <= DM_BATTERY_LOW_PERCENT && prev->battery_percent > DM_BATTERY_LOW_PERCENT;
}

bool dm_should_wake(const dm_input_t *prev, const dm_input_t *cur)
{
    if (!prev->ready || !cur->ready) {
        return false;  // bonds and pairable are not known before BLE is up
    }
    return (cur->error && !prev->error) || (cur->state == DM_STATE_OTA && prev->state != DM_STATE_OTA) ||
           (cur->window_left_ms > 0 && prev->window_left_ms == 0) || dm_toast_for(prev, cur) != DM_TOAST_NONE ||
           (cur->boot_held && !prev->boot_held) || battery_went_low(prev, cur);
}

dm_toast_t dm_toast_for(const dm_input_t *prev, const dm_input_t *cur)
{
    if (!prev->ready || !cur->ready) {
        return DM_TOAST_NONE;
    }
    if (cur->bonds > prev->bonds) {
        return DM_TOAST_PAIRED;
    }
    if (cur->bonds == 0 && prev->bonds > 0) {
        return DM_TOAST_BONDS_WIPED;
    }
    if (battery_went_low(prev, cur)) {
        return DM_TOAST_LOW_BATTERY;
    }
    return DM_TOAST_NONE;
}

uint32_t dm_toast_ms(dm_toast_t toast)
{
    return toast == DM_TOAST_LOW_BATTERY ? LOW_BATTERY_TOAST_MS : toast == DM_TOAST_NONE ? 0 : TOAST_MS;
}

bool dm_keep_on(const dm_input_t *in)
{
    // An update with no phone waits up to 5 minutes for it to come back; the
    // screen need not stay on for that.
    return (in->state == DM_STATE_OTA && in->connections > 0) || in->window_left_ms > 0 ||
           (in->boot_held && in->held_ms < DM_HOLD_KEEP_ON_MS);
}
