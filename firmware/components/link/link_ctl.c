// Event queue and Control write rules (link_ctl.h). Pure C, host tested.

#include "link_ctl.h"

#include "ns_board.pb.h"
#include "pb_decode.h"

bool link_ev_lifecycle(link_event_type_t type)
{
    switch (type) {
    case LINK_EV_CONNECTED:
    case LINK_EV_DISCONNECTED:
    case LINK_EV_SUBSCRIBED:
    case LINK_EV_INDICATE_DONE:
        return true;
    default:
        return false;
    }
}

bool link_ev_may_post(link_event_type_t type, unsigned spaces)
{
    return link_ev_lifecycle(type) ? spaces > 0 : spaces > LINK_EV_RESERVE;
}

bool link_ctl_no_response(const uint8_t *data, size_t len)
{
    // The command is the last oneof field in the write (protobuf: the last
    // one wins), which is how link_control_handle decodes it.
    pb_istream_t is = pb_istream_from_buffer(data, len);
    pb_wire_type_t wire;
    uint32_t tag;
    uint32_t command = 0;
    bool eof;
    while (pb_decode_tag(&is, &wire, &tag, &eof)) {
        if (tag >= ns_board_v1_ControlRequest_hello_tag && tag <= ns_board_v1_ControlRequest_ack_records_tag &&
            wire == PB_WT_STRING) {
            command = tag;
        }
        if (!pb_skip_field(&is, wire)) {
            return false;  // truncated: it does not decode, and gets an error response
        }
    }
    return eof && command == ns_board_v1_ControlRequest_ack_records_tag;
}
