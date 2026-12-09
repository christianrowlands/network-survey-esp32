// Soft-off (power.h): the wake check at boot, the shutdown of the link and
// the radios, and deep sleep with an ext1 wake on the power button.

#include "power.h"

#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "esp_attr.h"
#include "esp_bit_defs.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "gatt_server.h"
#include "gps.h"
#include "link.h"
#include "power_policy.h"
#include "power_trace.h"
#include "sdkconfig.h"
#include "ui_io.h"

static const char *TAG = "power";

#define FLUSH_MS 3000       // records to a connected phone before the OFF status
#define DISCONNECT_MS 500   // for the phones' links to close
#define OFF_SEND_MIN_MS 60  // at least a few connection events for the OFF Status
#define OFF_SEND_MAX_MS 300
#define POLL_MS 10

#if CONFIG_NS_POWER_OFF
#define BUTTON_GPIO ((gpio_num_t)CONFIG_NS_BOARD_NEXT_BUTTON_GPIO)

// Why the board went to sleep, kept through deep sleep in LP memory (not
// cleared at boot). The magic and check tell a value written here from what
// a power-on leaves in the memory; only a deep-sleep wake reads it.
#define RTC_MAGIC 0x4F464631u  // "OFF1"

typedef struct {
    uint32_t magic;
    uint32_t reason;
    uint32_t bump_wakes;  // wakes that went back to sleep since this off
    uint32_t wake_high;   // armed for the release of a stuck button, not a press
    uint32_t check;
} rtc_off_t;

static RTC_NOINIT_ATTR rtc_off_t s_rtc;
static bool s_woke_held;  // this boot came from a hold of the power button
#endif

static power_reason_t s_last_reason = POWER_REASON_NONE;
static unsigned s_wake_bumps;

unsigned power_wake_bumps(void)
{
    return s_wake_bumps;
}

const char *power_reason_name(power_reason_t reason)
{
    switch (reason) {
    case POWER_REASON_NONE: return "none";
    case POWER_REASON_MANUAL: return "button";
    case POWER_REASON_NO_PHONE: return "no phone";
    case POWER_REASON_BATTERY: return "battery empty";
    case POWER_REASON_STUCK: return "button stuck";
    }
    return "?";
}

static uint32_t uptime_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

bool power_off_supported(void)
{
#if CONFIG_NS_POWER_OFF
    return rtc_gpio_is_valid_gpio(BUTTON_GPIO);
#else
    return false;
#endif
}

power_reason_t power_last_off_reason(void)
{
    return s_last_reason;
}

#if CONFIG_NS_POWER_OFF

static uint32_t rtc_check(const rtc_off_t *r)
{
    return ~(r->magic ^ r->reason ^ (r->bump_wakes * 2654435761u) ^ (r->wake_high << 31));
}

static void rtc_store(power_reason_t reason, uint32_t bump_wakes, bool wake_high)
{
    s_rtc.magic = RTC_MAGIC;
    s_rtc.reason = (uint32_t)reason;
    s_rtc.bump_wakes = bump_wakes;
    s_rtc.wake_high = wake_high ? 1 : 0;
    s_rtc.check = rtc_check(&s_rtc);
}

static bool rtc_valid(void)
{
    return s_rtc.magic == RTC_MAGIC && s_rtc.check == rtc_check(&s_rtc) && s_rtc.reason <= POWER_REASON_STUCK &&
           s_rtc.wake_high <= 1;
}

static bool button_held(void)
{
    return gpio_get_level(BUTTON_GPIO) == 0;
}

// The button as a plain input. After a wake the pad is still routed to the
// LP IO mux (and held when the RTC peripherals were off); gpio_config hands it
// back to the digital GPIO matrix. No internal pulls: the board's pull-up.
static void button_input(void)
{
    gpio_hold_dis(BUTTON_GPIO);
    const gpio_config_t io = {
        .pin_bit_mask = 1ULL << BUTTON_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
    };
    gpio_config(&io);
}

// Arms the wake on the power button and sleeps. wake_high: the button is
// down (stuck), so wake when it is let go; the wake check then sleeps again,
// armed for a press. The level-triggered wake would otherwise fire at once
// and loop.
static void __attribute__((noreturn)) sleep_now(bool wake_high, bool trace, power_reason_t reason)
{
    // The external 10 kOhm pull-up holds the line high in sleep; an internal
    // pull would only add current while the button is down.
    gpio_pullup_dis(BUTTON_GPIO);
    gpio_pulldown_dis(BUTTON_GPIO);
    rtc_gpio_pullup_dis(BUTTON_GPIO);
    rtc_gpio_pulldown_dis(BUTTON_GPIO);
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    esp_err_t err = esp_sleep_enable_ext1_wakeup_io(1ULL << BUTTON_GPIO,
                                                    wake_high ? ESP_EXT1_WAKEUP_ANY_HIGH : ESP_EXT1_WAKEUP_ANY_LOW);
    if (err != ESP_OK) {
        // Sleeping without a wake source is still off: Reset starts it.
        ESP_LOGE(TAG, "ext1 wake on GPIO%d: %s", BUTTON_GPIO, esp_err_to_name(err));
    }
    if (trace) {
        power_trace_note(PT_SLEEP, (uint32_t)reason | ((uint32_t)wake_high << 8) | ((uint32_t)button_held() << 9),
                         (uint32_t)err);
    }
    // VDD_SPI (flash and PSRAM), the modem and the CPU power down in deep
    // sleep regardless; LP memory stays on and keeps the reason.
    esp_deep_sleep_start();
}

void power_boot_check(power_wake_feedback_t feedback)
{
    bool deep_sleep_wake = esp_reset_reason() == ESP_RST_DEEPSLEEP;
    bool from_off = deep_sleep_wake && rtc_valid();
    power_reason_t stored = from_off ? (power_reason_t)s_rtc.reason : POWER_REASON_NONE;
    uint32_t bump_wakes = from_off ? s_rtc.bump_wakes : 0;
    if (!from_off || (esp_sleep_get_wakeup_causes() & BIT(ESP_SLEEP_WAKEUP_EXT1)) == 0) {
        // Cold start (power-on, Reset, battery connected): no hold needed.
        s_rtc.magic = 0;
        return;
    }
    button_input();
    // The release of a stuck button is not someone trying to turn the board
    // on: no screen for that one.
    if (s_rtc.wake_high) {
        feedback = NULL;
    }
    bool holding_shown = false;
    pwr_release_t rel;
    pwr_release_init(&rel);
    for (;;) {
        // Uptime stands in for the time since the wake: it leaves out the
        // bootloader, which only adds margin to the on-hold. The screen
        // coming up takes a few hundred ms of it, during which the button is
        // not read; a release then still counts once it is read.
        bool held = button_held();
        pwr_wake_t w = pwr_wake_poll(&rel, held, uptime_ms(), CONFIG_NS_POWER_ON_HOLD_MS);
        if (w == PWR_WAKE_BOOT) {
            if (feedback != NULL) {
                feedback(POWER_WAKE_ON);
            }
            break;
        }
        if (w == PWR_WAKE_SLEEP) {
            // A bump, a press too short, or the release after a stuck button:
            // back to sleep with the same reason. A press gets the screen
            // saying how to turn on, even one let go before this code ran.
            // No log: the console may not be there to read it.
            if (feedback != NULL) {
                feedback(POWER_WAKE_LET_GO);
            }
            rtc_store(stored, bump_wakes + 1, false);
            sleep_now(false, false, stored);
        }
        if (held && !holding_shown && feedback != NULL) {
            holding_shown = true;
            feedback(POWER_WAKE_HOLDING);
            continue;  // that took a while: read the button again at once
        }
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    }
    s_last_reason = stored;
    s_woke_held = true;
    s_wake_bumps = bump_wakes;
    s_rtc.magic = 0;  // a later reboot is not a wake from this off
    ESP_LOGI(TAG, "turned on with the button (off: %s, %u wakes let go while off)", power_reason_name(stored),
             (unsigned)bump_wakes);
}

bool power_on_hold_stuck(void)
{
    return s_woke_held && ui_io_next_power_on_hold() && uptime_ms() >= PWR_STUCK_AT_WAKE_MS;
}

#else  // !CONFIG_NS_POWER_OFF

void power_boot_check(power_wake_feedback_t feedback)
{
    (void)feedback;
}

bool power_on_hold_stuck(void)
{
    return false;
}

#endif

void power_shutdown_prepare(power_reason_t reason)
{
    ESP_LOGW(TAG, "turning off: %s", power_reason_name(reason));
    // Stops the survey (and with it GPS records and BLE scanning), flushes and
    // tells the phone this disconnect is a turn-off, not a lost link.
    bool flushed = link_shutdown(FLUSH_MS);
    if (!flushed) {
        ESP_LOGW(TAG, "records still buffered at turn-off: %u%%", (unsigned)link_buffered_percent());
    }
    // link_shutdown returns once the OFF Status is queued, not sent. Let it go
    // out before the disconnect, which could otherwise overtake it and leave
    // the phone with a plain lost link.
    uint32_t start = uptime_ms();
    while (gatt_server_connection_count() > 0) {
        uint32_t waited = uptime_ms() - start;
        if (waited >= OFF_SEND_MAX_MS || (waited >= OFF_SEND_MIN_MS && gatt_server_tx_idle())) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    }
    // Nothing reconnects while the screen shows "Turning off".
    gatt_server_shutdown();
    start = uptime_ms();
    while (gatt_server_connection_count() > 0 && uptime_ms() - start < DISCONNECT_MS) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    }
    gps_set_active(false);
}

void power_enter_deep_sleep(power_reason_t reason)
{
#if CONFIG_NS_POWER_OFF
    if (power_off_supported()) {
        // Wait for the button to be let go: the low-level wake would fire at
        // once while it is down, and the wake check would then start the board
        // again. A hold that never ends is stuck: sleep until it ends instead.
        uint32_t held_before = 0;
        (void)ui_io_next_hold(&held_before);
        uint32_t start = uptime_ms();
        pwr_release_t rel;
        pwr_release_init(&rel);
        bool stuck = false;
        for (;;) {
            uint32_t now = uptime_ms();
            bool held = button_held();
            if (pwr_release_poll(&rel, held, now)) {
                break;
            }
            if (held && (reason == POWER_REASON_STUCK || held_before + (now - start) >= PWR_STUCK_HOLD_MS)) {
                stuck = true;
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        }
        power_reason_t stored = stuck ? POWER_REASON_STUCK : reason;
        ESP_LOGI(TAG, "deep sleep (%s), wake on GPIO%d %s", power_reason_name(stored), BUTTON_GPIO,
                 stuck ? "release" : "press");
        rtc_store(stored, 0, stuck);
        sleep_now(stuck, true, stored);
    }
#endif
    (void)reason;
    ESP_LOGW(TAG, "deep sleep with no wake button: Reset starts the board");
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    esp_deep_sleep_start();
}
