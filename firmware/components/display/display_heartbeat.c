// Heartbeat flash while the screen is dark on battery: a separate LVGL screen
// (black, one colored dot) is drawn into panel memory while the backlight is
// off, and each flash wakes the panel, lights the backlight for 100 ms and
// puts the panel back to sleep. heartbeat_model.c picks the color and rhythm;
// display.c decides when to flash. Runs only in the display task.

#include "display_internal.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "heartbeat_model.h"
#include "lvgl.h"
#include "sdkconfig.h"

static const char *TAG = "heartbeat";

#ifndef CONFIG_NS_DISPLAY_HEARTBEAT_BRIGHTNESS
#define CONFIG_NS_DISPLAY_HEARTBEAT_BRIGHTNESS 8  // heartbeat off: never used
#endif

#define DOT_D 48
#define DOT_X 61  // centered: (170 - 48) / 2
#define DOT_Y 16  // at the top end, the part that shows out of a pocket

static lv_obj_t *s_screen;  // the flash frame
static lv_obj_t *s_dot;
static lv_obj_t *s_main;    // the screen to go back to
static uint32_t s_rgb;
static bool s_in_gram;      // panel memory holds the flash frame in s_rgb

void display_heartbeat_init(void)
{
    // Off (the default): no flash frame. prepare, leave and flash all return
    // early while s_screen is NULL.
#if CONFIG_NS_DISPLAY_HEARTBEAT
    s_screen = lv_obj_create(NULL);
    lv_obj_remove_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(s_screen, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_screen, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(s_screen, 0, 0);
    lv_obj_set_style_pad_all(s_screen, 0, 0);

    s_dot = lv_obj_create(s_screen);
    lv_obj_remove_flag(s_dot, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_dot, DOT_D, DOT_D);
    lv_obj_set_style_radius(s_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(s_dot, 0, 0);
    lv_obj_set_style_pad_all(s_dot, 0, 0);
    lv_obj_set_style_bg_opa(s_dot, LV_OPA_COVER, 0);
#if CONFIG_NS_DISPLAY_FLIP
    // The panel is mirrored on both axes, so the board's top end is at the
    // bottom of the frame.
    lv_obj_set_pos(s_dot, DISPLAY_W - DOT_X - DOT_D, DISPLAY_H - DOT_Y - DOT_D);
#else
    lv_obj_set_pos(s_dot, DOT_X, DOT_Y);
#endif
#endif  // CONFIG_NS_DISPLAY_HEARTBEAT
}

void display_heartbeat_prepare(uint32_t rgb)
{
    if (s_screen == NULL) {
        return;
    }
    lv_obj_t *active = lv_screen_active();
    if (s_in_gram && active == s_screen && rgb == s_rgb) {
        return;  // already in panel memory
    }
    if (active != s_screen) {
        s_main = active;
    }
    s_rgb = rgb;
    lv_obj_set_style_bg_color(s_dot, lv_color_hex(rgb), 0);
    lv_screen_load(s_screen);  // invalidates the whole frame
    // The ST7789 keeps taking memory writes in sleep in mode, so this works
    // with the panel awake or asleep. The backlight must be off.
    lv_refr_now(NULL);
    s_in_gram = true;
}

void display_heartbeat_leave(void)
{
    if (s_screen == NULL || lv_screen_active() != s_screen) {
        return;
    }
    s_in_gram = false;
    if (s_main != NULL) {
        lv_screen_load(s_main);
        // The load invalidates it already; say so here too, since the next
        // frame must cover every pixel of the dot frame.
        lv_obj_invalidate(s_main);
    }
}

// vTaskDelay(n) can return up to a tick early; one more tick makes ms a
// minimum (ticks are 10 ms here).
static void delay_at_least_ms(uint32_t ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms) + 1);
}

static void lit(void)
{
    display_lcd_backlight_level(CONFIG_NS_DISPLAY_HEARTBEAT_BRIGHTNESS);
    delay_at_least_ms(HB_ON_MS);
    display_lcd_backlight_level(0);
}

void display_heartbeat_flash(bool twice)
{
    if (!s_in_gram || lv_screen_active() != s_screen) {
        // Panel memory holds something else (a stale status frame): showing
        // it for 100 ms would look like a glitch.
        ESP_LOGW(TAG, "flash skipped: frame not prepared");
        return;
    }
    display_lcd_flash_sleep(false);  // waits the panel's 5 ms
    delay_at_least_ms(HB_SETTLE_MS - 5);  // at least one frame scanned out
    lit();
    if (twice) {
        delay_at_least_ms(HB_GAP_MS);
        lit();
    }
    display_lcd_flash_sleep(true);  // holds off to 120 ms after sleep out if needed
}
