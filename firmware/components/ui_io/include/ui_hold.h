// Button press timestamps shared between tasks (pure, host-tested in
// test/host/ui_hold). A press start is one 32-bit word so other tasks read it
// atomically; 0 means released. Unsigned subtraction keeps the held time
// right when the 32-bit millisecond count wraps (every 49.7 days), where a
// signed start would turn negative after 24.8 days and read as a long hold.

#pragma once

#include <stdint.h>

// The stored start for a press at uptime t_ms: its low 32 bits, never 0.
static inline uint32_t ui_hold_stamp(int64_t t_ms)
{
    uint32_t stamp = (uint32_t)t_ms;
    return stamp != 0 ? stamp : 1;
}

// How long a press that started at stamp has been held at uptime now_ms. A
// difference past 2^31 can only be a reader whose clock sample came before
// the press it saw: it reads as just pressed, never as a long hold.
static inline uint32_t ui_hold_elapsed(uint32_t stamp, int64_t now_ms)
{
    uint32_t held = (uint32_t)now_ms - stamp;
    return held < 0x80000000u ? held : 0;
}
