// The physics of scenes without the engine: threaded and with -DYMEMORY_NO_THREADS, ReleaseSafe and Debug, and without a backend.

#include "../src/scene/scene_physics_tests.h"
#include "../src/test_manager.h"

#include <core/logger.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <platform/platform.h>
#include <systems/geometry_system.h>
#include <systems/resource_system.h>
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
    scene_physics_register_tests();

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
    printf("Physics of scenes, %u-bit%s%s: %u of %u tests passed.\n",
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

// A wedge as the model of MOCK_MODEL (test/scene/engine_mock.h): 2 wide and deep, 1 high at x = -1, and flat at x = 1.
b8 resource_system_load(const char* name, E_RESOURCE_TYPE resource_type, void* params, RESOURCE* out_resource) {
    static Vertex3D vertices[6];
    static u32 indices[] = {0, 1, 3, 0, 3, 2, 0, 2, 5, 0, 5, 4, 1, 4, 5, 1, 5, 3, 0, 4, 1, 2, 3, 5};
    static const Vector3 points[6] = {{{{-1, 0, -1}}}, {{{1, 0, -1}}}, {{{-1, 0, 1}}}, {{{1, 0, 1}}}, {{{-1, 1, -1}}}, {{{-1, 1, 1}}}};
    static GEOMETRY_CONFIG geometry;
    (void)params;
    if (resource_type != RESOURCE_TYPE_MESH || !name[0]) return false;
    for (u32 i = 0; i < 6; ++i) vertices[i].position = points[i];
    geometry = (GEOMETRY_CONFIG){.vertex_size = sizeof(Vertex3D), .vertex_count = 6, .vertices = vertices, .index_size = sizeof(u32), .index_count = 24, .indices = indices};
    *out_resource = (RESOURCE){.data = &geometry, .data_size = 1};
    return true;
}

void resource_system_unload(RESOURCE* resource) {
    *resource = (RESOURCE){0};
}
