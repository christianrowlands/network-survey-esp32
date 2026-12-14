// Screen task: samples the board's state (display_sample.c), lets the screen
// controller (screen_ctl.c) decide what the buttons do and whether the screen
// is lit, dimmed or dark, feeds the power policy (display_power.c), and hands
// the page from display_model.c to display_view.c. While dark on battery it
// flashes the heartbeat (display_heartbeat.c), and it runs the turn-off
// sequence. It is the only task that touches LVGL or the panel.

#include "display.h"

#include "display_internal.h"
#include "display_sample.h"
#include "display_view.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "heartbeat_model.h"
#include "link.h"
#include "lvgl.h"
#include "power.h"
#include "power_trace.h"
#include "screen_ctl.h"

static const char *TAG = "display";

#define TASK_STACK 6144
#define TASK_PRIO 2  // below capture and link (5) on the single core
#define ON_TICK_MS 200
#define OFF_TICK_MS 500
#define EVENT_QUEUE_LEN 16
// "Turning off" stays up at least this long: long enough to read after a
// hold, longer when the board decided on its own.
#define OFF_SHOW_MANUAL_MS 1500
#define OFF_SHOW_AUTO_MS 3000

#ifdef CONFIG_NS_POWER_OFF_HOLD_MS
#define OFF_HOLD_MS CONFIG_NS_POWER_OFF_HOLD_MS
#else
#define OFF_HOLD_MS DM_OFF_HOLD_MS  // no soft-off: never reached
#endif

static QueueHandle_t s_events;

// Screen task only. Static, off the task stack.
static dm_input_t s_prev, s_cur;
static dm_view_t s_view;  // about 3.5 KB
static screen_ctl_t s_ctl;
static sc_light_t s_shown = SC_DARK;  // what the panel shows: asleep after init
static uint64_t s_dark_since_ms, s_last_flash_ms;

void display_on_button(ui_button_event_t event)
{
    sc_event_t ev;
    switch (event) {
    case UI_BUTTON_NEXT_PRESSED:
        ev = SC_EV_NEXT_DOWN;
        break;
    case UI_BUTTON_NEXT:
        ev = SC_EV_NEXT_PRESS;
        break;
    case UI_BUTTON_NEXT_RELEASED:
        ev = SC_EV_NEXT_UP;
        break;
    case UI_BUTTON_PRESSED:
        ev = SC_EV_BOOT_DOWN;
        break;
    case UI_BUTTON_SHORT_PRESS:
        ev = SC_EV_BOOT_PRESS;
        break;
    default:
        return;  // BOOT holds belong to pairing_cmds.c
    }
    if (s_events != NULL) {
        uint8_t e = (uint8_t)ev;
        // Order matters (down, press, up), so a queue rather than flag bits.
        // Full only if the task is stuck; then a lost event is the least of it.
        (void)xQueueSend(s_events, &e, 0);
    }
}

static const char *light_name(sc_light_t light)
{
    return light == SC_LIT ? "on" : light == SC_AMBIENT ? "ambient" : "off";
}

static hb_input_t heartbeat_input(const dm_input_t *in)
{
    bool surveying = in->state == DM_STATE_SURVEYING;
    return (hb_input_t){
        .error = in->error,
        .surveying = surveying,
        .phone_away = surveying && in->orphan_left_ms > 0,
        .ota_no_phone = in->state == DM_STATE_OTA && in->connections == 0,
        .connected = in->connections > 0,
        .battery_low = !in->on_external_power && in->battery_percent >= 0 &&
                       in->battery_percent <= DM_BATTERY_LOW_PERCENT,
        .on_external_power = in->on_external_power,
        .pairing_or_ota_screen_on = dm_keep_on(in),
    };
}

// Draws the current page and finishes the frame, so the backlight never
// shows a half-drawn one.
static void render(void)
{
    dm_build(&s_cur, s_ctl.page, &s_view);
    display_view_update(&s_view);
    lv_timer_handler();
    lv_refr_now(NULL);
}

// Brings the panel and backlight to the controller's light, and draws the
// page while the screen is lit or dimmed.
static void show(uint64_t now)
{
    if (s_ctl.light == SC_DARK) {
        if (s_shown != SC_DARK) {
            display_lcd_backlight_level(0);
            // The dot frame goes into panel memory while the backlight is off.
            hb_input_t hb = heartbeat_input(&s_cur);
            hb_pattern_t p = hb_pattern_for(&hb);
            if (p.flash) {
                display_heartbeat_prepare(p.rgb);
            }
            display_lcd_panel_awake(false);
            s_dark_since_ms = now;
            s_last_flash_ms = 0;
            s_shown = SC_DARK;
            ESP_LOGI(TAG, "screen off");
        }
        return;
    }
    if (s_shown == SC_DARK) {
        // Leaves the heartbeat frame (fully invalidated) and sleeps out.
        display_lcd_panel_awake(true);
    }
    render();
    display_lcd_backlight_level(sc_backlight_step(&s_ctl, CONFIG_NS_DISPLAY_BRIGHTNESS));
    if (s_shown != s_ctl.light) {
        ESP_LOGI(TAG, "screen %s", light_name(s_ctl.light));
        s_shown = s_ctl.light;
    }
}

// Dark on battery: one heartbeat flash when it is due. Blocks for the flash,
// about 125 ms (single) or 375 ms (double).
static void heartbeat(uint64_t now)
{
    hb_input_t hb = heartbeat_input(&s_cur);
    hb_pattern_t p = hb_pattern_for(&hb);
    if (hb_due(&p, now, s_last_flash_ms, s_dark_since_ms)) {
        display_heartbeat_prepare(p.rgb);  // redraws only when the color changed
        display_heartbeat_flash(p.twice);
        s_last_flash_ms = now;
    }
}

// Diagnostic power trail (power_trace.h): an alive note every 5 min and the
// start of the auto-off countdown, so a board that would not turn back on
// shows how far it got. Each note rewrites the trail in NVS; every 5 min
// keeps that to about 300 small writes a day.
#define ALIVE_EVERY_MS (5 * 60 * 1000)

static void trace_power(uint64_t now)
{
    static uint64_t last_alive;
    static bool warned;
    uint32_t a = (uint32_t)s_ctl.light | ((uint32_t)(s_cur.connections & 0xFF) << 8) |
                 ((uint32_t)s_cur.state << 16) | ((uint32_t)s_cur.on_external_power << 24);
    uint32_t b = (uint32_t)(s_cur.battery_percent & 0xFF) | (s_cur.battery_mv << 8);
    bool warn = s_cur.auto_off_left_ms > 0;
    if (warn && !warned) {
        power_trace_note(PT_WARN, a, b);
    }
    warned = warn;
    if (last_alive == 0 || now - last_alive >= ALIVE_EVERY_MS) {
        last_alive = now;
        power_trace_note(PT_ALIVE, a, b);
    }
}

// Shows "Turning off" while the link flushes and BLE and GPS stop, then puts
// the panel to sleep with its pins held and enters soft-off.
static void __attribute__((noreturn)) turn_off(void)
{
    dm_off_reason_t reason = s_ctl.off_reason;
    s_ctl.light = SC_LIT;
    show(link_mono_ms());
    uint64_t start = link_mono_ms();
    power_trace_note(PT_OFF_BEGIN, (uint32_t)reason, 0);
    power_shutdown_prepare((power_reason_t)reason);
    power_trace_note(PT_OFF_PREPARED, (uint32_t)reason, 0);
    uint64_t until = start + (reason == DM_OFF_MANUAL ? OFF_SHOW_MANUAL_MS : OFF_SHOW_AUTO_MS);
    uint64_t now = link_mono_ms();
    if (now < until) {
        vTaskDelay(pdMS_TO_TICKS(until - now) + 1);
    }
    display_lcd_prepare_deep_sleep();
    power_enter_deep_sleep((power_reason_t)reason);
}

static void task(void *arg)
{
    (void)arg;
    uint64_t now = link_mono_ms();
    s_prev.battery_percent = -1;
    display_power_init(now);
    sc_config_t cfg = {
        .timeout_ms = CONFIG_NS_DISPLAY_TIMEOUT_S * 1000u,
        .ambient_step = CONFIG_NS_DISPLAY_AMBIENT_BRIGHTNESS,
        .can_power_off = power_off_supported(),
        .off_hold_ms = OFF_HOLD_MS,
        .confirm_ms = DM_CONFIRM_MS,
    };
    // Lit for one timeout after power-up: the user just plugged the Scout in,
    // reset it or turned it on.
    sc_init(&s_ctl, &cfg, now);
    bool fresh = display_sample(&s_cur, &s_prev, true);
    (void)display_power_update(&s_cur, fresh, now);
    s_prev = s_cur;

    for (;;) {
        uint32_t tick = s_ctl.light == SC_DARK ? OFF_TICK_MS : ON_TICK_MS;
        uint8_t ev;
        bool got = xQueueReceive(s_events, &ev, pdMS_TO_TICKS(tick)) == pdTRUE;
        now = link_mono_ms();
        while (got) {
            display_power_button(now);  // any button keeps the board on
            sc_event(&s_ctl, (sc_event_t)ev, &s_prev, now);
            got = xQueueReceive(s_events, &ev, 0) == pdTRUE;
        }

        fresh = display_sample(&s_cur, &s_prev, s_ctl.light != SC_DARK);
        sc_world_t w = {.prev = &s_prev, .cur = &s_cur};
        w.power_off = display_power_update(&s_cur, fresh, now);
        w.auto_off_left_ms = s_cur.auto_off_left_ms;
        w.next_held = ui_io_next_hold(&w.next_held_ms);
        sc_tick(&s_ctl, &w, now);
        sc_fill(&s_ctl, &s_cur, now);

        trace_power(now);
        if (s_ctl.turning_off) {
            turn_off();
        }
        show(now);
        if (s_ctl.light == SC_DARK) {
            heartbeat(now);
        } else {
            static bool stack_logged;
            if (!stack_logged) {
                stack_logged = true;
                ESP_LOGI(TAG, "stack: %u bytes never used", (unsigned)uxTaskGetStackHighWaterMark(NULL));
            }
        }
        display_power_log(&s_cur, light_name(s_ctl.light), now);
        s_prev = s_cur;
    }
}

esp_err_t display_early_init(void)
{
    // A wake from soft-off has already done this in power_boot_check.
    return display_lcd_init();
}

esp_err_t display_init(void)
{
    esp_err_t err = display_lcd_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "screen unavailable: %s", esp_err_to_name(err));
        return err;
    }
    display_wake_done();
    err = display_sample_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "sample lock: %u B internal free", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
        return err;
    }
    display_view_init();
    ESP_LOGI(TAG, "screen built, %u B internal free", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    display_heartbeat_init();  // after the view, whose screen stays the active one
    s_events = xQueueCreate(EVENT_QUEUE_LEN, sizeof(uint8_t));
    if (s_events == NULL) {
        ESP_LOGE(TAG, "event queue: %u B internal free", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
        return ESP_ERR_NO_MEM;
    }
    if (xTaskCreate(task, "display", TASK_STACK, NULL, TASK_PRIO, NULL) != pdPASS) {
        ESP_LOGE(TAG, "task: %u B internal free, %u B largest", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
