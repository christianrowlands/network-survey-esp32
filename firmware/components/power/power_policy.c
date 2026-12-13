// Soft-off policy (power_policy.h). Pure C, host tested.

#include "power_policy.h"

#include <string.h>

// --- Power button around deep sleep ---

void pwr_release_init(pwr_release_t *r)
{
    memset(r, 0, sizeof(*r));
}

bool pwr_release_poll(pwr_release_t *r, bool held, uint32_t now_ms)
{
    if (held) {
        r->up = false;
        return false;
    }
    if (!r->up) {
        r->up = true;
        r->up_since_ms = now_ms;
    }
    return now_ms - r->up_since_ms >= PWR_RELEASE_MS;
}

pwr_wake_t pwr_wake_poll(pwr_release_t *r, bool held, uint32_t since_wake_ms, uint32_t on_hold_ms)
{
    if (pwr_release_poll(r, held, since_wake_ms)) {
        return PWR_WAKE_SLEEP;
    }
    // A bounce at the threshold is not a release yet; wait for it to settle.
    return held && since_wake_ms >= on_hold_ms ? PWR_WAKE_BOOT : PWR_WAKE_WAIT;
}

// --- On USB or on battery ---

void pwr_source_init(pwr_source_t *s)
{
    memset(s, 0, sizeof(*s));
}

void pwr_source_add(pwr_source_t *s, int current_ma)
{
    s->ma[0] = s->ma[1];
    s->ma[1] = current_ma;
    if (s->count < 2) {
        s->count++;
    }
}

bool pwr_on_external_power(const pwr_source_t *s, bool has_battery)
{
    if (!has_battery || s->count == 0) {
        return true;
    }
    // Twice the average against twice the threshold: no rounding.
    int twice = s->count == 1 ? 2 * s->ma[1] : s->ma[0] + s->ma[1];
    return twice >= 2 * PWR_ON_BATTERY_MA;
}

// --- Automatic off ---

static void restart_idle(pwr_auto_off_state_t *a, uint64_t now_ms)
{
    a->idle_since_ms = now_ms;
    a->started = true;
}

void pwr_auto_off_init(pwr_auto_off_state_t *a, uint64_t now_ms)
{
    restart_idle(a, now_ms);
    a->holding = false;
    a->hold_since_ms = 0;
}

void pwr_auto_off_reset(pwr_auto_off_state_t *a, uint64_t now_ms)
{
    restart_idle(a, now_ms);
}

// Held records keep the board on for hold_ms from when the hold began: the
// first held tick after the last survey. Each survey (and so each stop) gets
// one window. Holding that drops for a while and comes back without a survey
// in between (an update attempt, a phone that changes) does not start a new
// one, so the window stays bounded however often it flaps.
static bool hold_active(pwr_auto_off_state_t *a, const pwr_activity_t *act, uint64_t now_ms, uint32_t hold_ms)
{
    if (act->surveying) {
        // A new stop is coming, and with it a fresh window.
        a->holding = false;
        return false;
    }
    if (!act->holding_records) {
        return false;
    }
    if (!a->holding) {
        a->holding = true;
        a->hold_since_ms = now_ms;
    }
    return now_ms < a->hold_since_ms || now_ms - a->hold_since_ms < hold_ms;
}

pwr_auto_off_t pwr_auto_off_tick(pwr_auto_off_state_t *a, const pwr_activity_t *act, uint64_t now_ms,
                                 uint32_t timeout_ms, uint32_t hold_ms, uint32_t *left_ms)
{
    uint32_t left = 0;
    pwr_auto_off_t out = PWR_AUTO_OFF_NONE;
    bool hold = hold_active(a, act, now_ms, hold_ms);
    bool busy =
        act->on_external_power || act->connected || act->surveying || act->pairing_window || act->ota || hold;
    if (busy || timeout_ms == 0) {
        // The idle time counts from the moment nothing keeps the board on.
        restart_idle(a, now_ms);
    } else {
        if (!a->started) {
            restart_idle(a, now_ms);
        }
        uint64_t idle = now_ms > a->idle_since_ms ? now_ms - a->idle_since_ms : 0;
        if (idle >= timeout_ms) {
            out = PWR_AUTO_OFF_NOW;
        } else {
            left = (uint32_t)(timeout_ms - idle);
            out = left <= PWR_AUTO_OFF_WARN_MS ? PWR_AUTO_OFF_WARN : PWR_AUTO_OFF_NONE;
        }
    }
    if (left_ms != NULL) {
        *left_ms = left;
    }
    return out;
}

// --- Critical battery ---

void pwr_critical_init(pwr_critical_t *c)
{
    c->low_reads = 0;
}

bool pwr_critical_add(pwr_critical_t *c, bool on_external_power, int percent, uint32_t mv, int critical_percent)
{
    bool low_percent = percent >= 0 && percent <= critical_percent;
    bool low_mv = mv != 0 && mv < PWR_CRITICAL_MV;
    if (on_external_power || !(low_percent || low_mv)) {
        c->low_reads = 0;
        return false;
    }
    if (c->low_reads < 2) {
        c->low_reads++;
    }
    return c->low_reads >= 2;
}

bool pwr_critical_waits_for_update(bool updating, uint32_t mv)
{
    return updating && (mv == 0 || mv >= PWR_UPDATE_FLOOR_MV);
}

// --- Battery time left ---

void pwr_drain_init(pwr_drain_t *d)
{
    memset(d, 0, sizeof(*d));
}

void pwr_drain_add(pwr_drain_t *d, uint64_t now_ms, int current_ma, bool on_external_power)
{
    if (on_external_power) {
        pwr_drain_init(d);
        return;
    }
    if (!d->running) {
        d->running = true;
        d->since_ms = now_ms;
    }
    uint32_t slot = (uint32_t)(now_ms / PWR_DRAIN_BUCKET_MS);
    int i = (int)(slot % PWR_DRAIN_BUCKETS);
    if (d->reads[i] == 0 || d->slot[i] != slot) {
        d->sum_ma[i] = 0;
        d->reads[i] = 0;
        d->slot[i] = slot;
    }
    d->sum_ma[i] += current_ma;
    if (d->reads[i] < UINT16_MAX) {
        d->reads[i]++;
    }
}

bool pwr_drain_avg_ma(const pwr_drain_t *d, uint64_t now_ms, int *drain_ma)
{
    if (!d->running || now_ms < d->since_ms || now_ms - d->since_ms < PWR_DRAIN_MIN_MS) {
        return false;
    }
    uint32_t now_slot = (uint32_t)(now_ms / PWR_DRAIN_BUCKET_MS);
    int64_t sum = 0;  // of the bucket means
    int buckets = 0;
    for (int i = 0; i < PWR_DRAIN_BUCKETS; i++) {
        if (d->reads[i] == 0 || d->slot[i] > now_slot || now_slot - d->slot[i] >= PWR_DRAIN_BUCKETS) {
            continue;
        }
        // Bucket mean in 1/1000 mA, so the average of means keeps precision.
        sum += (int64_t)d->sum_ma[i] * 1000 / d->reads[i];
        buckets++;
    }
    if (buckets == 0) {
        return false;
    }
    int64_t avg_milli = sum / buckets;  // negative while draining
    if (avg_milli >= 0) {
        return false;
    }
    int64_t drain = (-avg_milli + 500) / 1000;
    *drain_ma = drain > 0 ? (int)drain : 1;
    return true;
}

uint32_t pwr_time_left_min(int percent, uint32_t capacity_mah, int drain_ma)
{
    if (percent < 0 || capacity_mah == 0 || drain_ma <= 0) {
        return 0;
    }
    if (percent > 100) {
        percent = 100;
    }
    uint64_t min = (uint64_t)percent * capacity_mah * 60u / (100u * (uint64_t)drain_ma);
    if (min < 60) {
        uint64_t r = (min + 5) / 10 * 10;
        return r < 10 ? 10 : (uint32_t)r;
    }
    uint64_t r = (min + 30) / 60 * 60;
    return r > UINT32_MAX ? UINT32_MAX : (uint32_t)r;
}
