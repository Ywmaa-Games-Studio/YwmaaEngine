// Standalone multi-subsystem determinism, CPU topology, and combined zero-spin idle test runner.

#include "../src/core/threading_determinism_tests.h"
#include "../src/scene/yworld_snapshot_tests.h"
#include "../src/test_manager.h"

#include <core/logger.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <platform/platform.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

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
    if (!yname_system_init()) return 1;
    threading_determinism_register_tests();
    yworld_snapshot_register_tests();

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
    printf("Determinism, %u-bit%s%s: %u of %u tests passed.\n",
           (u32)sizeof(void*) * 8,
           YMEMORY_DEBUG ? ", Debug" : "",
#ifdef YMEMORY_NO_THREADS
           ", no-threads",
#else
           "",
#endif
           s_test_count - failed, s_test_count);
    yname_system_shutdown();
    memory_system_shutdown(0);
    return failed != 0;
}

// Builtin physics plugin is linked directly into this binary.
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

// Minimal string helpers not provided by test/memory/platform.c (avoids duplicating string_duplicate).
u64 string_length(const char* str) {
    return str ? (u64)strlen(str) : 0ULL;
}

b8 strings_equal(const char* str0, const char* str1) {
    if (!str0 || !str1) {
        return str0 == str1;
    }
    return strcmp(str0, str1) == 0;
}

char* string_ncopy(char* dest, const char* source, i64 length) {
    return strncpy(dest, source, (size_t)length);
}

i32 string_format(char* dest, const char* format, ...) {
    if (!dest) {
        return -1;
    }
    va_list args;
    va_start(args, format);
    i32 written = vsprintf(dest, format, args);
    va_end(args);
    return written;
}
