#include "heard.h"

#include <string.h>

// Slot layout: address in bits 0 to 47, epoch in bits 49 to 63. A slot whose
// epoch is not the current one is free. Epoch 0 marks a never-used slot.
#define EPOCH_SHIFT 49

static uint64_t mix(uint64_t x)
{
    // splitmix64 finalizer
    x ^= x >> 30;
    x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27;
    x *= 0x94d049bb133111ebULL;
    x ^= x >> 31;
    return x;
}

static void wipe(heard_set_t *set)
{
    if (set->slots != NULL) {
        memset(set->slots, 0, sizeof(set->slots[0]) * set->cap);
    }
    set->epoch = 1;
}

void heard_init(heard_set_t *set, uint64_t *slots, uint32_t cap)
{
    set->slots = slots;
    set->cap = slots != NULL ? cap : 0;
    wipe(set);
    set->count = 0;
    set->full = false;
}

void heard_clear(heard_set_t *set)
{
    if (++set->epoch >= HEARD_EPOCHS) {
        wipe(set);  // once every 32767 clears
    }
    set->count = 0;
    set->full = false;
}

bool heard_add(heard_set_t *set, const uint8_t mac[6])
{
    if (set->cap == 0) {
        return false;
    }
    uint64_t addr = 0;
    for (int i = 0; i < 6; i++) {
        addr |= (uint64_t)mac[i] << (8 * i);
    }
    uint64_t key = addr | ((uint64_t)set->epoch << EPOCH_SHIFT);
    uint32_t mask = set->cap - 1;
    for (uint32_t i = (uint32_t)mix(addr) & mask, n = 0; n < set->cap; i = (i + 1) & mask, n++) {
        uint64_t slot = set->slots[i];
        if (slot == key) {
            return false;
        }
        if ((uint32_t)(slot >> EPOCH_SHIFT) != set->epoch) {
            // Free in this epoch. Every key of this epoch was put in the first
            // free slot of its probe run, so it cannot be further along.
            if (set->count >= set->cap / 4 * 3) {
                set->full = true;
                return false;
            }
            set->slots[i] = key;
            set->count++;
            return true;
        }
    }
    set->full = true;
    return false;
}
