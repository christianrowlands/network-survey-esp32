// Counts distinct 48-bit addresses (access points, clients, BLE devices) in a
// fixed open-addressing table. Pure logic, no ESP-IDF includes, so host tests
// can drive it. Not thread-safe: the caller locks.
//
// Each slot holds the address, a used bit and the epoch it was added in.
// heard_clear only starts a new epoch, so it is O(1) however big the table:
// slots from older epochs count as empty.
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint64_t *slots;  // cap entries
    uint32_t cap;     // power of two
    uint32_t count;
    uint32_t epoch;   // 1 to HEARD_EPOCHS - 1
    bool full;        // stopped adding at 3/4 load; count is a lower bound
} heard_set_t;

#define HEARD_EPOCHS (1u << 15)

// slots must hold cap entries; cap must be a power of two (at least 4).
void heard_init(heard_set_t *set, uint64_t *slots, uint32_t cap);
void heard_clear(heard_set_t *set);

// Adds mac. True if it was not in the set before.
bool heard_add(heard_set_t *set, const uint8_t mac[6]);
