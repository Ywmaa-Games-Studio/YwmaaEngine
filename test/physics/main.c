// Physics without the engine: threaded and with -DYMEMORY_NO_THREADS, ReleaseSafe and Debug.

#include "../src/physics/yphysics_tests.h"
#include "../src/physics/yphysics_character_tests.h"
#include "../src/physics/yphysics_snapshot_tests.h"
#include "../src/test_manager.h"

#include <core/logger.h>
#include <core/ymemory.h>
#include <platform/platform.h>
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
    yphysics_register_tests();
    yphysics_character_register_tests();
    yphysics_snapshot_register_tests();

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
    }
    printf("Physics, %u-bit%s%s: %u of %u tests passed.\n",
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

// The plugin is part of the program, so the loader never needs these.
b8 platform_dynamic_library_load(const char* name, DYNAMIC_LIBRARY* out_library) {
    (void)name;
    (void)out_library;
    return false;
}

b8 platform_dynamic_library_load_function(const char* name, DYNAMIC_LIBRARY* library) {
    (void)name;
    (void)library;
    return false;
}

b8 platform_dynamic_library_unload(DYNAMIC_LIBRARY* library) {
    (void)library;
    return false;
}
