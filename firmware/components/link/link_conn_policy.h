// The connection interval the board asks the phone for: short while records
// are backlogged (or Raw is on), longer when the stream is live. Pure C with
// no ESP-IDF includes, so the host tests cover it; link_conn.c runs it.
//
// The requests follow Apple's accessory rules for connection parameters, so
// iOS accepts them: Interval Min a multiple of 15 ms and at least 15 ms;
// Interval Max at least Interval Min + 15 ms, or both 15 ms; latency at most
// 30; Interval Max * (latency + 1) at most 2 s; and the supervision timeout
// more than 3 times that. The timeout is 6 s: Apple's QA1931 gives 2 to 6 s,
// and some later guideline releases are quoted as 6 to 18 s; 6 s meets both.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Connection intervals in the Bluetooth unit of 1.25 ms.
#define LCP_FAST_MIN 12  // 15 ms
#define LCP_FAST_MAX 12  // 15 ms
#define LCP_LIVE_MIN 24  // 30 ms
#define LCP_LIVE_MAX 36  // 45 ms
#define LCP_LATENCY 0
#define LCP_TIMEOUT 600  // 6 s, in 10 ms units

typedef enum {
    LCP_LIVE,  // records go out as they come: a longer interval saves airtime for Wi-Fi capture
    LCP_FAST,  // a backlog to drain, or Raw on: the shortest interval iOS grants
    LCP_MODES,
} lcp_mode_t;

typedef struct {
    size_t enter_bytes;     // backlog at or above this: fast
    size_t leave_bytes;     // back to live once the backlog stays at or below this...
    uint32_t leave_ms;      // ...for this long (hysteresis)
    uint32_t start_ms;      // no request this soon after the data connection starts
    uint32_t settle_ms;     // nor this soon after any parameter update
    uint32_t min_gap_ms;    // between two requests
    uint32_t answer_ms;     // a request with no answer this long counts as refused
    uint32_t retry_ms;      // wait after the first refusal of a mode; doubles each time
    uint8_t max_refusals;   // per mode and connection; then the board stops asking for it
} lcp_config_t;

typedef struct {
    lcp_mode_t mode;
    bool pending;           // a request awaits its update event
    lcp_mode_t asked;       // mode of the pending request
    bool granted;           // the phone gave the current mode's interval after a request
    int64_t pending_since_ms;
    int64_t last_request_ms;
    int64_t quiet_until_ms;     // start_ms or settle_ms
    int64_t below_since_ms;     // backlog at or below leave_bytes since, -1 when not
    int64_t retry_at_ms[LCP_MODES];
    uint8_t refusals[LCP_MODES];
} lcp_state_t;

typedef struct {
    lcp_mode_t mode;
    uint16_t itvl_min;
    uint16_t itvl_max;
    uint16_t latency;
    uint16_t timeout;  // 10 ms units
} lcp_request_t;

// Defaults for a record ring of ring_cap bytes: fast from 16 KiB of backlog
// (about 2 s of dense production at 7.5 KB/s) or a quarter of a smaller ring,
// live again after 10 s at or below 2 KiB (or a sixteenth of the ring).
void lcp_config_default(lcp_config_t *cfg, size_t ring_cap);

// A new data connection starts the policy afresh.
void lcp_init(lcp_state_t *s, int64_t now_ms, const lcp_config_t *cfg);

// The interval (1.25 ms units) satisfies a mode: at most 15 ms for fast, at
// least 30 ms for live (a slower link is left alone until it falls behind).
bool lcp_satisfied(lcp_mode_t mode, uint16_t itvl);

// One step, about every 20 ms. itvl is the current interval (0: unknown).
// Returns true and fills req when the board should send a request now; the
// caller then reports the outcome with lcp_on_update.
bool lcp_step(lcp_state_t *s, const lcp_config_t *cfg, int64_t now_ms, size_t backlog_bytes, bool raw_on,
              uint16_t itvl, lcp_request_t *req);

// A parameter update finished, ours or the phone's: status 0 with the
// interval now in use, or the error of a request (refused by the phone, timed
// out, or not sent by the stack). A pending request is granted when status is
// 0 and the interval satisfies the mode asked for; anything else counts as a
// refusal and backs off. An update the phone starts itself that leaves a
// granted interval also counts as a refusal, so the board never fights the
// phone for longer than max_refusals rounds.
void lcp_on_update(lcp_state_t *s, const lcp_config_t *cfg, int64_t now_ms, int status, uint16_t itvl);

#ifdef __cplusplus
}
#endif
