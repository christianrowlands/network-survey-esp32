// Host tests for the distinct-address counter behind the counts (heard.h).

#include <string.h>

#include "check.h"
#include "heard.h"

void test_heard(void)
{
    uint64_t slots[16];
    heard_set_t set;
    heard_init(&set, slots, 16);
    uint8_t mac[6] = {0};
    CHECK(heard_add(&set, mac));  // the all-zero address counts
    CHECK(!heard_add(&set, mac));
    for (int i = 1; i < 30; i++) {
        mac[5] = (uint8_t)i;
        heard_add(&set, mac);
    }
    CHECK_EQ(set.count, 12);  // stops at 3/4 load
    CHECK(set.full);
    mac[5] = 1;
    CHECK(!heard_add(&set, mac));  // still a known address
    heard_clear(&set);
    CHECK_EQ(set.count, 0);
    CHECK(!set.full);
    CHECK(heard_add(&set, mac));

    // Addresses that differ only in the first byte are distinct.
    static uint64_t big[4096];
    heard_init(&set, big, 4096);
    for (int i = 0; i < 3000; i++) {
        uint8_t m[6] = {(uint8_t)i, (uint8_t)(i >> 8), 0xaa, 0xbb, 0xcc, 0xdd};
        CHECK(heard_add(&set, m));
    }
    CHECK_EQ(set.count, 3000);
    CHECK(!set.full);

    // Clearing starts a new epoch: old entries no longer count, the same
    // addresses count again, and probe runs through stale slots still work.
    heard_init(&set, slots, 16);
    for (int i = 0; i < 10; i++) {
        mac[5] = (uint8_t)i;
        CHECK(heard_add(&set, mac));
    }
    heard_clear(&set);
    for (int i = 5; i < 15; i++) {
        mac[5] = (uint8_t)i;
        CHECK(heard_add(&set, mac));
        CHECK(!heard_add(&set, mac));
    }
    CHECK_EQ(set.count, 10);
    // Epoch wrap wipes the table.
    for (uint32_t i = 0; i < HEARD_EPOCHS; i++) {
        heard_clear(&set);
    }
    CHECK(set.epoch >= 1 && set.epoch < HEARD_EPOCHS);
    CHECK_EQ(set.count, 0);
    mac[5] = 7;
    CHECK(heard_add(&set, mac));
    CHECK(!heard_add(&set, mac));

    heard_set_t none;
    heard_init(&none, NULL, 0);
    CHECK(!heard_add(&none, mac));
}
