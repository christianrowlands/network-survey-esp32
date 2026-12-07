// LVGL objects for a dm_view_t. The model places every item in pixels, so
// this file only keeps a fixed pool of objects and copies each item onto
// one: boxes first, then bars, the sparkline and the texts, which sets the
// drawing order (an overlay panel's box sits under its own text and bar).
// An object is touched only when its item changed since the last frame, so
// a 200 ms redraw of an unchanged screen invalidates nothing.
//
// Every object has its theme styles removed: the look comes from the model
// alone, the same with and without LVGL's default theme.

#include "display_view.h"

#include <string.h>

#define W 170

static lv_obj_t *s_scr;
static lv_obj_t *s_boxes[DM_MAX_BOXES];
static lv_obj_t *s_bars[DM_MAX_BARS];
static lv_obj_t *s_texts[DM_MAX_TEXTS];
static lv_obj_t *s_chart;
static lv_chart_series_t *s_series;

// What each object shows now; an object past the view's count is hidden.
static dm_box_t s_box_now[DM_MAX_BOXES];
static dm_bar_t s_bar_now[DM_MAX_BARS];
static dm_text_t s_text_now[DM_MAX_TEXTS];
static dm_spark_t s_spark_now;
static bool s_box_shown[DM_MAX_BOXES], s_bar_shown[DM_MAX_BARS], s_text_shown[DM_MAX_TEXTS];
static uint32_t s_bg;

static const lv_font_t *font_of(uint8_t font)
{
    switch (font) {
    case DM_FONT_20:
        return &lv_font_montserrat_20;
    case DM_FONT_28:
        return &lv_font_montserrat_28;
    case DM_FONT_40:
        return &lv_font_montserrat_40;
    default:
        return &lv_font_montserrat_14;
    }
}

static lv_obj_t *bare(lv_obj_t *o)
{
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    return o;
}

static void show(lv_obj_t *o, bool *shown, bool visible)
{
    if (*shown == visible) {
        return;
    }
    *shown = visible;
    if (visible) {
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    }
}

// The newest frames/s bar is solid, the history behind it dimmer.
static void spark_draw_cb(lv_event_t *e)
{
    lv_draw_task_t *t = lv_event_get_draw_task(e);
    lv_draw_dsc_base_t *base = lv_draw_task_get_draw_dsc(t);
    if (base->part != LV_PART_ITEMS || lv_draw_task_get_type(t) != LV_DRAW_TASK_TYPE_FILL) {
        return;
    }
    lv_draw_fill_dsc_t *f = lv_draw_task_get_fill_dsc(t);
    f->opa = base->id2 == DM_SPARK_N - 1 ? LV_OPA_COVER : LV_OPA_60;
}

void display_view_init(void)
{
    s_scr = lv_screen_active();
    lv_obj_remove_flag(s_scr, LV_OBJ_FLAG_SCROLLABLE);
    s_bg = DM_RGB_BG;
    lv_obj_set_style_bg_color(s_scr, lv_color_hex(s_bg), 0);
    lv_obj_set_style_bg_opa(s_scr, LV_OPA_COVER, 0);

    for (int i = 0; i < DM_MAX_BOXES; i++) {
        s_boxes[i] = bare(lv_obj_create(s_scr));
    }
    for (int i = 0; i < DM_MAX_BARS; i++) {
        lv_obj_t *b = bare(lv_bar_create(s_scr));
        lv_bar_set_range(b, 0, 1000);
        lv_obj_set_style_bg_color(b, lv_color_hex(DM_RGB_SURFACE), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_INDICATOR);
        s_bars[i] = b;
    }
    s_chart = bare(lv_chart_create(s_scr));
    lv_chart_set_type(s_chart, LV_CHART_TYPE_BAR);
    lv_chart_set_div_line_count(s_chart, 0, 0);
    lv_chart_set_point_count(s_chart, DM_SPARK_N);
    lv_obj_set_style_pad_column(s_chart, 1, LV_PART_MAIN);  // 2 px bars on a 3 px pitch
    lv_obj_add_flag(s_chart, LV_OBJ_FLAG_SEND_DRAW_TASK_EVENTS);
    lv_obj_add_event_cb(s_chart, spark_draw_cb, LV_EVENT_DRAW_TASK_ADDED, NULL);
    s_series = lv_chart_add_series(s_chart, lv_color_hex(DM_RGB_MUTED), LV_CHART_AXIS_PRIMARY_Y);
    for (int i = 0; i < DM_MAX_TEXTS; i++) {
        lv_obj_t *l = bare(lv_label_create(s_scr));
        lv_label_set_text(l, "");
        s_texts[i] = l;
    }
}

lv_obj_t *display_view_screen(void)
{
    return s_scr;
}

static void apply_box(lv_obj_t *o, const dm_box_t *b)
{
    lv_obj_set_pos(o, b->x, b->y);
    lv_obj_set_size(o, b->w, b->h);
    lv_obj_set_style_bg_color(o, lv_color_hex(b->rgb), 0);
    lv_obj_set_style_bg_opa(o, b->opa, 0);
    lv_obj_set_style_radius(o, b->radius, 0);
    lv_obj_set_style_border_width(o, b->border_w, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(b->border_rgb), 0);
    lv_obj_set_style_border_opa(o, LV_OPA_COVER, 0);
}

static void apply_bar(lv_obj_t *o, const dm_bar_t *b)
{
    lv_obj_set_pos(o, b->x, b->y);
    lv_obj_set_size(o, b->w, b->h);
    lv_obj_set_style_radius(o, b->h / 2, LV_PART_MAIN);
    lv_obj_set_style_radius(o, b->h / 2, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(o, lv_color_hex(b->rgb), LV_PART_INDICATOR);
    lv_bar_set_value(o, b->permille, LV_ANIM_OFF);
}

static void apply_text(lv_obj_t *o, const dm_text_t *t, const dm_text_t *was)
{
    const lv_font_t *font = font_of(t->font);
    lv_obj_set_style_text_font(o, font, 0);
    lv_obj_set_style_text_color(o, lv_color_hex(t->rgb), 0);
    if (strcmp(t->text, was->text) != 0 || t->max_w != was->max_w || t->font != was->font) {
        // Too long for max_w: fixed width, ending in "...". Otherwise the
        // label is as wide as its text, so right and center alignment work.
        lv_point_t size;
        lv_text_get_size(&size, t->text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (t->max_w > 0 && size.x > t->max_w) {
            lv_label_set_long_mode(o, LV_LABEL_LONG_DOT);
            lv_obj_set_width(o, t->max_w);
        } else {
            lv_label_set_long_mode(o, LV_LABEL_LONG_CLIP);
            lv_obj_set_width(o, LV_SIZE_CONTENT);
        }
        lv_label_set_text(o, t->text);
    }
    switch (t->align) {
    case DM_ALIGN_RIGHT:
        lv_obj_align(o, LV_ALIGN_TOP_RIGHT, t->x - W, t->y);
        break;
    case DM_ALIGN_CENTER:
        lv_obj_align(o, LV_ALIGN_TOP_MID, 0, t->y);
        break;
    default:
        lv_obj_align(o, LV_ALIGN_TOP_LEFT, t->x, t->y);
        break;
    }
}

static void apply_spark(const dm_spark_t *s)
{
    lv_obj_set_pos(s_chart, s->x, s->y);
    lv_obj_set_size(s_chart, s->w, s->h);
    lv_obj_set_style_pad_left(s_chart, s->pad_left, LV_PART_MAIN);
    lv_chart_set_series_color(s_chart, s_series, lv_color_hex(s->rgb));
    lv_chart_set_range(s_chart, LV_CHART_AXIS_PRIMARY_Y, 0, s->max > 0 ? s->max : 1);
    int32_t *y = lv_chart_get_y_array(s_chart, s_series);
    for (int i = 0; i < DM_SPARK_N; i++) {
        y[i] = i < DM_SPARK_N - s->count ? LV_CHART_POINT_NONE : s->values[i];
    }
    lv_chart_refresh(s_chart);
}

void display_view_update(const dm_view_t *v)
{
    if (v->bg_rgb != s_bg) {
        s_bg = v->bg_rgb;
        lv_obj_set_style_bg_color(s_scr, lv_color_hex(s_bg), 0);
    }
    for (int i = 0; i < DM_MAX_BOXES; i++) {
        bool on = i < v->box_count;
        if (on && (!s_box_shown[i] || memcmp(&v->boxes[i], &s_box_now[i], sizeof(dm_box_t)) != 0)) {
            apply_box(s_boxes[i], &v->boxes[i]);
            s_box_now[i] = v->boxes[i];
        }
        show(s_boxes[i], &s_box_shown[i], on);
    }
    for (int i = 0; i < DM_MAX_BARS; i++) {
        bool on = i < v->bar_count;
        if (on && (!s_bar_shown[i] || memcmp(&v->bars[i], &s_bar_now[i], sizeof(dm_bar_t)) != 0)) {
            apply_bar(s_bars[i], &v->bars[i]);
            s_bar_now[i] = v->bars[i];
        }
        show(s_bars[i], &s_bar_shown[i], on);
    }
    bool spark_on = v->spark.show;
    if (spark_on && memcmp(&v->spark, &s_spark_now, sizeof(dm_spark_t)) != 0) {
        apply_spark(&v->spark);
    }
    if (spark_on != s_spark_now.show) {
        bool shown = s_spark_now.show;
        show(s_chart, &shown, spark_on);
    }
    s_spark_now = v->spark;
    for (int i = 0; i < DM_MAX_TEXTS; i++) {
        bool on = i < v->text_count;
        if (on && (!s_text_shown[i] || memcmp(&v->texts[i], &s_text_now[i], sizeof(dm_text_t)) != 0)) {
            apply_text(s_texts[i], &v->texts[i], &s_text_now[i]);
            s_text_now[i] = v->texts[i];
        }
        show(s_texts[i], &s_text_shown[i], on);
    }
}
