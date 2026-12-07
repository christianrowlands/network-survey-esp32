// Tiny check macros shared by the display host test files.
#pragma once

#include <stdio.h>
#include <string.h>

extern int g_failures;
extern int g_checks;

#define CHECK(cond)                                                                  \
    do {                                                                             \
        g_checks++;                                                                  \
        if (!(cond)) {                                                               \
            g_failures++;                                                            \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                            \
    } while (0)

#define CHECK_EQ(a, b) CHECK((long long)(a) == (long long)(b))
#define CHECK_STR(a, b)                                                                 \
    do {                                                                                \
        g_checks++;                                                                     \
        if (strcmp((a), (b)) != 0) {                                                    \
            g_failures++;                                                               \
            fprintf(stderr, "%s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, (a), (b)); \
        }                                                                               \
    } while (0)

void test_format(void);
void test_stats(void);
void test_panels(void);       // test_power.c
void test_power_screens(void);
void test_wake(void);
void test_heard(void);        // test_heard.c
