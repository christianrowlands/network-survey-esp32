// The soft-off steps of the link task (link_shutdown): stop the survey, let
// the buffered records drain while a phone takes them (up to a deadline),
// enter BOARD_STATE_OFF, then wait for that Status to be sent. Another task
// requests it; the link task steps it. Pure C, host-testable.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LINK_SHUT_NONE,
    LINK_SHUT_REQUESTED,
    LINK_SHUT_FLUSHING,  // survey stopped, records still going out
    LINK_SHUT_OFF,       // state OFF, its Status not sent yet
    LINK_SHUT_DONE,
} link_shut_state_t;

typedef struct {
    volatile uint8_t state;  // link_shut_state_t, read by the requesting task
    volatile uint32_t flush_ms;
    volatile bool flushed;  // every record went out before OFF
    int64_t deadline_ms;    // link task only
} link_shut_t;

// What the link task does after a step.
typedef enum {
    LINK_SHUT_ACT_NONE,
    LINK_SHUT_ACT_BEGIN,    // stop the survey and refuse Start, Configure, OTA
    LINK_SHUT_ACT_SET_OFF,  // enter BOARD_STATE_OFF (its Status follows)
} link_shut_act_t;

void link_shut_init(link_shut_t *s);

// Requesting task: asks for the soft-off, giving the records up to flush_ms
// to drain. A second request changes nothing.
void link_shut_request(link_shut_t *s, uint32_t flush_ms);

// Link task, once per tick. records_empty: nothing buffered or half sent.
// phone_takes_records: a phone is subscribed to Records. status_due: a
// Status is still waiting to be sent.
link_shut_act_t link_shut_step(link_shut_t *s, int64_t now_ms, bool records_empty, bool phone_takes_records,
                               bool status_due);

// The OFF Status went out.
bool link_shut_done(const link_shut_t *s);

#ifdef __cplusplus
}
#endif
