
#include "test_manager.h"

#include <data_structures/darray.h>
#include <core/logger.h>
#include <core/ystring.h>
#include <core/clock.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct test_entry {
    PFN_test func;
    char* desc;
} test_entry;

static test_entry* tests;

void test_manager_init(void) {
    tests = darray_create(test_entry);
}

static u32 part_number = 1, part_count = 1;

b8 test_manager_part_set(const char* argument) {
    u32 number, count;
    if (sscanf(argument, "--part=%u/%u", &number, &count) != 2 || !count) return false;
    part_number = number;
    part_count = count;
    return true;
}

void test_manager_group(void (*register_tests)(void)) {
    static u32 group;
    const u32 first = darray_length(tests);
    register_tests();
    if (group++ % part_count != part_number - 1) darray_length_set(tests, first);
}

void test_manager_register_test(u8 (*PFN_test)(void), char* desc) {
    // While working on something: YTEST_ONLY=Editor zig build test-unit
    const char* only = getenv("YTEST_ONLY");
    if (only && !strstr(desc, only)) return;
    test_entry e;
    e.func = PFN_test;
    e.desc = desc;
    darray_push(tests, e);
}

u32 test_manager_run_tests(void) {
    u32 passed = 0;
    u32 failed = 0;
    u32 skipped = 0;

    u32 count = darray_length(tests);

    native_clock total_time;
    clock_start(&total_time);

    for (u32 i = 0; i < count; ++i) {
        native_clock test_time;
        clock_start(&test_time);
        u8 result = tests[i].func();
        clock_update(&test_time);

        if (result == true) {
            ++passed;
        } else if (result == BYPASS) {
            PRINT_WARNING("[SKIPPED]: %s", tests[i].desc);
            ++skipped;
        } else {
            PRINT_ERROR("[FAILED]: %s", tests[i].desc);
            ++failed;
        }
        char status[20];
        string_format(status, failed ? "*** %d FAILED ***" : "SUCCESS", failed);
        clock_update(&total_time);
        PRINT_INFO("Executed %d of %d (skipped %d) %s (%.6f sec / %.6f sec total", i + 1, count, skipped, status, test_time.elapsed, total_time.elapsed);
    }

    clock_stop(&total_time);

    PRINT_INFO("Results: %d passed, %d failed, %d skipped.", passed, failed, skipped);
    return failed;
}