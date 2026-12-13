// Clock source rules (link_time.h). Pure C, host tested.

#include "link_time.h"

bool link_clock_accept_gps(link_clock_source_t source, uint32_t fix_quality, uint64_t fix_time_ms)
{
    return source == LINK_CLOCK_NONE && fix_quality >= 1 && fix_quality <= 5 && link_unix_ms_valid(fix_time_ms);
}
