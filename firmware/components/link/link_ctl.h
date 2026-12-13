// Rules for what the GATT callbacks hand the link task, with no ESP-IDF
// dependency so the host tests cover them: which events may use the last
// places of the event queue, and which Control writes never get a response.
//
// Pure C, host tested in test/host/link.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LINK_EV_CONNECTED,
    LINK_EV_DISCONNECTED,
    LINK_EV_SUBSCRIBED,
    LINK_EV_INDICATE_DONE,
    LINK_EV_OTA_ACK,
    LINK_EV_WAKE,  // a Control write or a connection update is waiting
} link_event_type_t;

// Queue places only lifecycle events may take (connections, subscriptions,
// indication confirmations): losing one leaves per-connection state wrong
// until the link task's once-a-second check repairs it.
#define LINK_EV_RESERVE 16

// Lifecycle events (never dropped while the queue has room).
bool link_ev_lifecycle(link_event_type_t type);

// An event of type may be queued with spaces free places: lifecycle events
// while any place is free, the others only above LINK_EV_RESERVE.
bool link_ev_may_post(link_event_type_t type, unsigned spaces);

// A Control write (an encoded ControlRequest) that gets no ControlResponse,
// found from its top-level fields without decoding it: AckRecords. The link
// task runs these even while a Control indication awaits confirmation.
bool link_ctl_no_response(const uint8_t *data, size_t len);

#ifdef __cplusplus
}
#endif
