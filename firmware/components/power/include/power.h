// Soft-off: the board turns itself off into deep sleep and back on with a
// hold of the second button (T-Display C5: IO0), which wakes it through ext1.
// This module owns the boot-time wake check, the shutdown of the radios and
// the link, and the deep sleep itself. When to turn off (the button hold, no
// phone, an empty battery) is the display task's call, with power_policy.h.
//
// Without CONFIG_NS_POWER_OFF (boards without a wake-capable second button)
// power_boot_check does nothing and power_off_supported() is false.
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    POWER_REASON_NONE,      // cold start: power-on, Reset, battery connected
    POWER_REASON_MANUAL,    // the power button hold
    POWER_REASON_NO_PHONE,  // automatic off: no phone for CONFIG_NS_AUTO_OFF_MIN
    POWER_REASON_BATTERY,   // automatic off: critical battery
    POWER_REASON_STUCK,     // the power button stayed down (bag, pocket)
} power_reason_t;

// CONFIG_NS_POWER_OFF is on and the second button can wake the chip.
bool power_off_supported(void);

// First call in app_main, before any radio or the screen starts. After a
// wake from soft-off it polls the button: let go before
// CONFIG_NS_POWER_ON_HOLD_MS and the board goes straight back to sleep (this
// function does not return); still held and it returns, and the board starts.
// A cold start returns at once.
void power_boot_check(void);

// The reason of the soft-off this boot woke from; NONE after a cold start.
power_reason_t power_last_off_reason(void);

// True when the hold that turned the board on is still down
// PWR_STUCK_AT_WAKE_MS after the wake: a stuck button. The display task then
// turns off with POWER_REASON_STUCK, which sleeps until the button is let go.
bool power_on_hold_stuck(void);

// Shutdown before the deep sleep, blocking for about 4 s at most: stops an
// active survey, sends buffered records to a connected phone for up to 3 s,
// sends Status with BOARD_STATE_OFF, stops advertising, disconnects every
// phone and stops GPS records. The board keeps running (the screen can show
// "Turning off"); only power_enter_deep_sleep follows. Not from the link,
// NimBLE host or ui_io tasks.
void power_shutdown_prepare(power_reason_t reason);

// Enters soft-off and never returns. The caller has already run
// power_shutdown_prepare and put the screen to sleep with its pins held.
// Waits for the power button to be let go (a hold past PWR_STUCK_HOLD_MS, or
// any hold with POWER_REASON_STUCK, is stuck: the board then wakes when it is
// let go and goes back to sleep), stores the reason for the next start, arms
// the ext1 wake and starts deep sleep. Without power_off_supported() the board
// sleeps with no wake source: Reset or a power cycle starts it.
void power_enter_deep_sleep(power_reason_t reason) __attribute__((noreturn));

const char *power_reason_name(power_reason_t reason);

#ifdef __cplusplus
}
#endif
