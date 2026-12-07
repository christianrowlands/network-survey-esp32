// The Survey page (only while surveying) and the This Scout page.

#include <stdio.h>
#include <stdlib.h>

#include "display_format.h"
#include "display_model_internal.h"

#define ROW_PITCH 26
// "Firmware" is 69 px at 14 pt; a long version ends in "..." 8 px after it.
#define FIRMWARE_MAX_W (DM_RIGHT - DM_LEFT - 69 - 8)
#define SPARK_MIN_SCALE 10

static void spark(dmb_t *b, int y, int h)
{
    const dm_input_t *in = b->in;
    dm_spark_t *s = &b->v->spark;
    dmb_group(b);
    s->show = true;
    s->x = DM_LEFT;
    s->y = (int16_t)y;
    s->w = DM_RIGHT - DM_LEFT;
    s->h = (int16_t)h;
    // 50 bars of 2 px on a 3 px pitch are 149 px: pad the left so the newest
    // bar ends at the right edge, under the value.
    s->pad_left = (int16_t)(s->w - (DM_SPARK_N * 3 - 1));
    s->rgb = dm_tone_rgb(DM_TONE_SURVEY);
    s->group = b->group;
    uint8_t n = in->fps_hist_count > DM_SPARK_N ? DM_SPARK_N : in->fps_hist_count;
    uint16_t peak = SPARK_MIN_SCALE;
    // Right-align the history: the newest sample is always the last bar.
    for (int i = 0; i < DM_SPARK_N; i++) {
        int k = i - (DM_SPARK_N - n);
        s->values[i] = k >= 0 ? in->fps_hist[k] : 0;
        if (s->values[i] > peak) {
            peak = s->values[i];
        }
    }
    s->count = n;  // the bars before the oldest sample are left empty
    s->max = peak;
}

void dm_build_survey_page(dmb_t *b)
{
    const dm_input_t *in = b->in;
    char buf[20];
    b->v->screen = DM_SCREEN_SURVEY_PAGE;
    dm_band(b, DM_TONE_MUTED, "Survey", "2/3");
    dm_fmt_count(buf, sizeof(buf), in->frames_per_s, false);
    dmb_row(b, 66, "Frames/s", buf);
    spark(b, 90, 40);

    int y = 140;
    dm_fmt_count(buf, sizeof(buf), in->records_sent, false);
    dmb_row(b, y, "Records sent", buf);
    y += ROW_PITCH;
    snprintf(buf, sizeof(buf), "%u%%", (unsigned)in->buffered_percent);
    dmb_row(b, y, "Not sent yet", buf);
    y += ROW_PITCH;
    // "Phone signal" with "-61 dBm" measured 177 px, so just "Phone".
    if (in->rssi_known) {
        snprintf(buf, sizeof(buf), "%d dBm", in->rssi_dbm);
    } else {
        snprintf(buf, sizeof(buf), "-");
    }
    dmb_row(b, y, "Phone", buf);
    y += ROW_PITCH;
    if (in->gps != DM_GPS_NONE) {
        if (in->gps == DM_GPS_NO_FIX) {
            snprintf(buf, sizeof(buf), "No fix");
        } else if (in->gps_sats == 0) {
            snprintf(buf, sizeof(buf), "Fix");
        } else {
            snprintf(buf, sizeof(buf), "%u sat%s", (unsigned)in->gps_sats, in->gps_sats == 1 ? "" : "s");
        }
        dmb_row(b, y, "GPS", buf);
        y += ROW_PITCH;
    }
    dmb_row(b, y, "BLE scan", in->ble_on ? "On" : "Off");
}

// The power row and time left, on battery, charging or on USB.
static int power_rows(dmb_t *b, int y)
{
    const dm_input_t *in = b->in;
    char buf[20];
    bool external = in->charging || in->on_external_power;
    if (in->charging) {
        // No plus sign: "+480 mA" did not fit beside "Charging".
        if (in->battery_ma_known) {
            snprintf(buf, sizeof(buf), "%d mA", (int)abs(in->battery_ma));
        } else {
            snprintf(buf, sizeof(buf), "-");
        }
        dmb_row(b, y, "Charging", buf);
    } else if (in->on_external_power) {
        dmb_row(b, y, "On USB", "Full");
    } else {
        if (in->battery_ma_known) {
            snprintf(buf, sizeof(buf), "%d mA", (int)abs(in->battery_ma));
        } else {
            snprintf(buf, sizeof(buf), "-");
        }
        dmb_row(b, y, "Drawing", buf);
    }
    y += ROW_PITCH;
    // "about 40 min" measured 138 px and did not fit, so no "about".
    if (!external && in->time_left_min >= 0) {
        dm_fmt_time_left(buf, sizeof(buf), (uint32_t)in->time_left_min);
    } else {
        snprintf(buf, sizeof(buf), "-");
    }
    dmb_row(b, y, "Time left", buf);
    return y + ROW_PITCH;
}

void dm_build_scout_page(dmb_t *b)
{
    const dm_input_t *in = b->in;
    char buf[20];
    b->v->screen = DM_SCREEN_SCOUT_PAGE;
    dm_band(b, DM_TONE_MUTED, "This Scout", in->state == DM_STATE_SURVEYING ? "3/3" : "2/2");
    dmb_name(b, 66);
    int y = 108;
    dm_text_t *fw = dmb_row(b, y, "Firmware", in->firmware);
    fw->max_w = FIRMWARE_MAX_W;
    y += ROW_PITCH;
    snprintf(buf, sizeof(buf), "%d", in->bonds);
    dmb_row(b, y, "Paired phones", buf);
    y += ROW_PITCH;
    if (in->has_battery && in->battery_mv > 0) {
        snprintf(buf, sizeof(buf), "%u.%02u V", (unsigned)(in->battery_mv / 1000),
                 (unsigned)(in->battery_mv % 1000 / 10));
        dmb_row(b, y, "Battery", buf);
        y = power_rows(b, y + ROW_PITCH);
    } else {
        dmb_row(b, y, "Battery", "None");
        y += ROW_PITCH;
    }
    dm_fmt_uptime(buf, sizeof(buf), in->now_ms);
    dmb_row(b, y, "Up for", buf);
}
