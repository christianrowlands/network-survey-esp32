// Heartbeat pattern per board state (see heartbeat_model.h). The Kconfig
// values come from sdkconfig.h in the firmware; the host tests pass them as
// -D flags instead.

#include "heartbeat_model.h"

#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

#ifndef CONFIG_NS_DISPLAY_HEARTBEAT_ACTIVE_S
#define CONFIG_NS_DISPLAY_HEARTBEAT_ACTIVE_S 5
#endif
#ifndef CONFIG_NS_DISPLAY_HEARTBEAT_IDLE_S
#define CONFIG_NS_DISPLAY_HEARTBEAT_IDLE_S 10
#endif

// The ST7789 needs this long between sleep out and the next sleep in.
#define SLPOUT_TO_SLPIN_MS 120u

#define ACTIVE_MS (CONFIG_NS_DISPLAY_HEARTBEAT_ACTIVE_S * 1000u)
#define IDLE_MS (CONFIG_NS_DISPLAY_HEARTBEAT_IDLE_S * 1000u)

hb_pattern_t hb_pattern_for(const hb_input_t *in)
{
    hb_pattern_t p = {0};
#ifndef CONFIG_NS_DISPLAY_HEARTBEAT
    (void)in;
    return p;
#else
    if (in->on_external_power || in->pairing_or_ota_screen_on) {
        return p;
    }
    p.flash = true;
    if (in->error) {
        p.rgb = HB_RGB_ERROR;
        p.twice = true;
        p.period_ms = ACTIVE_MS;
    } else if (in->surveying && in->phone_away) {
        p.rgb = HB_RGB_AWAY;
        p.twice = true;
        p.period_ms = ACTIVE_MS;
    } else if (in->surveying) {
        p.rgb = HB_RGB_SURVEY;
        p.period_ms = ACTIVE_MS;
    } else if (in->ota_no_phone) {
        p.rgb = HB_RGB_OTA;
        p.period_ms = ACTIVE_MS;
    } else if (in->connected) {
        p.rgb = HB_RGB_CONNECTED;
        p.period_ms = IDLE_MS;
    } else {
        p.rgb = HB_RGB_NO_PHONE;
        p.period_ms = IDLE_MS;
    }
    // Red means "look at it", whatever the board is doing; the rhythm still
    // tells the states apart.
    if (in->battery_low) {
        p.rgb = HB_RGB_ERROR;
    }
    return p;
#endif
}

uint32_t hb_awake_ms(const hb_pattern_t *p)
{
    if (!p->flash) {
        return 0;
    }
    uint32_t ms = HB_SETTLE_MS + HB_ON_MS;
    if (p->twice) {
        ms += HB_GAP_MS + HB_ON_MS;
    }
    return ms < SLPOUT_TO_SLPIN_MS ? SLPOUT_TO_SLPIN_MS : ms;
}

bool hb_due(const hb_pattern_t *p, uint64_t now_ms, uint64_t last_ms, uint64_t dark_since_ms)
{
    if (!p->flash || p->period_ms == 0) {
        return false;
    }
    // A flash from an earlier dark spell does not count.
    uint64_t from = last_ms > dark_since_ms ? last_ms : dark_since_ms;
    return now_ms >= from + p->period_ms;
}
