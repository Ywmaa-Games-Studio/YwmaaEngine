// Standalone plugin_schedule test runner (threaded + -DYMEMORY_NO_THREADS, ReleaseSafe + Debug).

#include "../memory/platform.h"
#include "../src/core/plugin_schedule_tests.h"
#include "../src/test_manager.h"

#include <core/logger.h>
#include <core/ymemory.h>
#include <stdio.h>

#define MAX_TESTS 64

static struct {
    PFN_test run;
    const char* description;
} s_tests[MAX_TESTS];
static u32 s_test_count;

void test_manager_register_test(PFN_test run, char* description) {
    if (s_test_count < MAX_TESTS) {
        s_tests[s_test_count].run = run;
        s_tests[s_test_count].description = description;
    }
    ++s_test_count;
}

int main(void) {
    if (!memory_system_init((MEMORY_SYSTEM_CONFIG){0})) return 1;
    plugin_schedule_register_tests();
    log_errors = false;

    u32 failed = s_test_count > MAX_TESTS;
    for (u32 i = 0; i < s_test_count && i < MAX_TESTS; ++i) {
        const YMEMORY_CHECKPOINT checkpoint = ymemory_checkpoint_begin();
        b8 ok = s_tests[i].run() == true;
        if (ok && (!ymemory_checkpoint_end(&checkpoint, s_tests[i].description) || !ymemory_check())) {
            printf("It leaked, or wrote where it shouldn't.\n");
            ok = false;
        }
        if (ok) continue;
        ++failed;
        printf("[FAILED]: %s\n", s_tests[i].description);
        log_errors = true;
        s_tests[i].run();
        log_errors = false;
    }
    printf("Schedule, %u-bit%s%s: %u of %u tests passed.\n",
           (u32)sizeof(void*) * 8,
           YMEMORY_DEBUG ? ", Debug" : "",
#ifdef YMEMORY_NO_THREADS
           ", no-threads",
#else
           "",
#endif
           s_test_count - failed, s_test_count);
    memory_system_shutdown(0);
    return failed != 0;
}
