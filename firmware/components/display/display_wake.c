// The screen while the power button wakes the board from soft-off, from
// power_boot_check before anything else has started. A press that wakes the
// board lights the screen at once: "Keep holding" while the hold counts, and
// after a press too short, how to turn it on, before it sleeps again. Without
// this a short press looked the same as a dead board. The status screen
// replaces this one in display_init.

#include "display.h"
#include "display_internal.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"

static const char *TAG = "display";

#define LET_GO_SHOW_MS 2000  // long enough to read two short lines

static lv_obj_t *s_scr;   // the wake screen, while it is up
static lv_obj_t *s_prev;  // the display's own screen, for display_view_init
static lv_obj_t *s_title;
static lv_obj_t *s_line1;
static lv_obj_t *s_line2;

static lv_obj_t *label(const lv_font_t *font, uint32_t rgb, int32_t y)
{
    lv_obj_t *l = lv_label_create(s_scr);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(rgb), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(l, DISPLAY_W);
    lv_obj_set_pos(l, 0, y);
    lv_label_set_text(l, "");
    return l;
}

// The same layout as "Turning off" (display_model_power.c).
static bool screen_up(void)
{
    if (s_scr != NULL) {
        return true;
    }
    esp_err_t err = display_lcd_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "wake screen: %s", esp_err_to_name(err));
        return false;
    }
    s_prev = lv_screen_active();
    s_scr = lv_obj_create(NULL);
    lv_obj_remove_flag(s_scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(s_scr, lv_color_hex(DM_RGB_BG), 0);
    lv_obj_set_style_bg_opa(s_scr, LV_OPA_COVER, 0);
    lv_obj_t *sym = label(&lv_font_montserrat_40, DM_RGB_MUTED, 60);
    lv_label_set_text(sym, DM_SYM_POWER);
    s_title = label(&lv_font_montserrat_20, DM_RGB_TEXT, 116);
    s_line1 = label(&lv_font_montserrat_14, DM_RGB_TEXT, 184);
    s_line2 = label(&lv_font_montserrat_14, DM_RGB_TEXT, 200);
    lv_screen_load(s_scr);
    return true;
}

static void show(const char *title, const char *line1, const char *line2)
{
    lv_label_set_text(s_title, title);
    lv_label_set_text(s_line1, line1);
    lv_label_set_text(s_line2, line2);
    display_lcd_show_now();
}

void display_wake_feedback(power_wake_step_t step)
{
    switch (step) {
    case POWER_WAKE_HOLDING:
        if (screen_up()) {
            show("Keep holding", "", "");
        }
        break;
    case POWER_WAKE_LET_GO:
        if (screen_up()) {
            show("Off", "Hold " DM_SYM_POWER " for 2 s to", "turn it on.");
            vTaskDelay(pdMS_TO_TICKS(LET_GO_SHOW_MS));
            display_lcd_prepare_deep_sleep();
        }
        break;
    case POWER_WAKE_ON:
        if (s_scr != NULL) {
            show("Turning on", "", "");
        }
        break;
    }
}

void display_wake_done(void)
{
    if (s_scr == NULL) {
        return;
    }
    // The panel keeps showing "Turning on" until the first status frame.
    lv_screen_load(s_prev);
    lv_obj_delete(s_scr);
    s_scr = NULL;
}
