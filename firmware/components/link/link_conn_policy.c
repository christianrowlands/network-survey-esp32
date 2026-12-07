// Connection interval policy (link_conn_policy.h). Pure C.

#include "link_conn_policy.h"

#include <string.h>

#define ENTER_BYTES (16 * 1024)
#define LEAVE_BYTES (2 * 1024)

void lcp_config_default(lcp_config_t *cfg, size_t ring_cap)
{
    cfg->enter_bytes = ring_cap / 4 < ENTER_BYTES ? ring_cap / 4 : ENTER_BYTES;
    cfg->leave_bytes = ring_cap / 16 < LEAVE_BYTES ? ring_cap / 16 : LEAVE_BYTES;
    cfg->leave_ms = 10000;
    cfg->start_ms = 5000;
    cfg->settle_ms = 2000;
    cfg->min_gap_ms = 5000;
    cfg->answer_ms = 45000;  // past the 40 s LL procedure timeout
    cfg->retry_ms = 10000;
    cfg->max_refusals = 3;
}

void lcp_init(lcp_state_t *s, int64_t now_ms, const lcp_config_t *cfg)
{
    memset(s, 0, sizeof(*s));
    s->mode = LCP_LIVE;
    s->last_request_ms = INT64_MIN / 2;
    s->quiet_until_ms = now_ms + cfg->start_ms;
    s->below_since_ms = -1;
}

bool lcp_satisfied(lcp_mode_t mode, uint16_t itvl)
{
    return mode == LCP_FAST ? itvl <= LCP_FAST_MAX : itvl >= LCP_LIVE_MIN;
}

static void refused(lcp_state_t *s, const lcp_config_t *cfg, lcp_mode_t mode, int64_t now_ms)
{
    if (s->refusals[mode] < UINT8_MAX) {
        s->refusals[mode]++;
    }
    unsigned shift = s->refusals[mode] - 1u;
    if (shift > 6) {
        shift = 6;
    }
    s->retry_at_ms[mode] = now_ms + ((int64_t)cfg->retry_ms << shift);
}

static void choose_mode(lcp_state_t *s, const lcp_config_t *cfg, int64_t now_ms, size_t backlog, bool raw_on)
{
    lcp_mode_t was = s->mode;
    if (raw_on || backlog >= cfg->enter_bytes) {
        s->mode = LCP_FAST;
        s->below_since_ms = -1;
    } else if (s->mode == LCP_FAST) {
        if (backlog > cfg->leave_bytes) {
            s->below_since_ms = -1;
        } else if (s->below_since_ms < 0) {
            s->below_since_ms = now_ms;
        } else if (now_ms - s->below_since_ms >= (int64_t)cfg->leave_ms) {
            s->mode = LCP_LIVE;
            s->below_since_ms = -1;
        }
    }
    if (s->mode != was) {
        s->granted = false;
    }
}

bool lcp_step(lcp_state_t *s, const lcp_config_t *cfg, int64_t now_ms, size_t backlog_bytes, bool raw_on,
              uint16_t itvl, lcp_request_t *req)
{
    if (s->pending && now_ms - s->pending_since_ms >= (int64_t)cfg->answer_ms) {
        s->pending = false;  // never answered: treat as refused
        refused(s, cfg, s->asked, now_ms);
    }
    choose_mode(s, cfg, now_ms, backlog_bytes, raw_on);
    lcp_mode_t m = s->mode;
    if (s->pending || itvl == 0 || lcp_satisfied(m, itvl) || now_ms < s->quiet_until_ms ||
        now_ms - s->last_request_ms < (int64_t)cfg->min_gap_ms || s->refusals[m] >= cfg->max_refusals ||
        now_ms < s->retry_at_ms[m]) {
        return false;
    }
    s->pending = true;
    s->asked = m;
    s->pending_since_ms = now_ms;
    s->last_request_ms = now_ms;
    req->mode = m;
    req->itvl_min = m == LCP_FAST ? LCP_FAST_MIN : LCP_LIVE_MIN;
    req->itvl_max = m == LCP_FAST ? LCP_FAST_MAX : LCP_LIVE_MAX;
    req->latency = LCP_LATENCY;
    req->timeout = LCP_TIMEOUT;
    return true;
}

void lcp_on_update(lcp_state_t *s, const lcp_config_t *cfg, int64_t now_ms, int status, uint16_t itvl)
{
    if (status == 0) {
        s->quiet_until_ms = now_ms + cfg->settle_ms > s->quiet_until_ms ? now_ms + cfg->settle_ms : s->quiet_until_ms;
    }
    if (s->pending) {
        s->pending = false;
        if (status == 0 && lcp_satisfied(s->asked, itvl)) {
            s->granted = s->asked == s->mode;
        } else {
            refused(s, cfg, s->asked, now_ms);
        }
        return;
    }
    // The phone's own update: leaving an interval it granted is a refusal.
    if (status == 0 && s->granted && !lcp_satisfied(s->mode, itvl)) {
        s->granted = false;
        refused(s, cfg, s->mode, now_ms);
    }
}
