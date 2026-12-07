// The soft-off steps of the link task (link_shut.h). Pure C.

#include "link_shut.h"

#include <string.h>

void link_shut_init(link_shut_t *s)
{
    memset((void *)s, 0, sizeof(*s));
}

void link_shut_request(link_shut_t *s, uint32_t flush_ms)
{
    if (s->state == LINK_SHUT_NONE) {
        s->flush_ms = flush_ms;  // before the state, which the link task reads first
        s->state = LINK_SHUT_REQUESTED;
    }
}

link_shut_act_t link_shut_step(link_shut_t *s, int64_t now_ms, bool records_empty, bool phone_takes_records,
                               bool status_due)
{
    switch (s->state) {
    case LINK_SHUT_REQUESTED:
        s->deadline_ms = now_ms + s->flush_ms;
        s->state = LINK_SHUT_FLUSHING;
        return LINK_SHUT_ACT_BEGIN;
    case LINK_SHUT_FLUSHING:
        // Records only drain while a phone takes them: with none, waiting
        // out the deadline would only delay the turn-off.
        if (records_empty || !phone_takes_records || now_ms >= s->deadline_ms) {
            s->flushed = records_empty;
            s->state = LINK_SHUT_OFF;
            return LINK_SHUT_ACT_SET_OFF;
        }
        return LINK_SHUT_ACT_NONE;
    case LINK_SHUT_OFF:
        // The Status of the change went out this tick, or met a full stack
        // and stays due for the next one.
        if (!status_due) {
            s->state = LINK_SHUT_DONE;
        }
        return LINK_SHUT_ACT_NONE;
    default:
        return LINK_SHUT_ACT_NONE;
    }
}

bool link_shut_done(const link_shut_t *s)
{
    return s->state == LINK_SHUT_DONE;
}
