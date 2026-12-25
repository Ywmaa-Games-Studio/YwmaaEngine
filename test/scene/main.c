// The world's tests (test/src/scene) without the engine, so that they also run as a 32-bit program and with the heap's
// checks: zig build test-scene, which is part of `zig build test`.

#include "test_manager.h"
#include "scene/scene_tree_tests.h"
#include "scene/yworld_tests.h"
#include "engine_mock.h"
#include "scene_sync_tests.h"
#include "../memory/platform.h"

#include <core/logger.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <scene/yecs.h>
#include <stdio.h>

#define MAX_TESTS 64

// The engine's test_manager.c needs the engine.
static struct {
    PFN_test run;
    const char* description;
} tests[MAX_TESTS];
static u32 test_count;

void test_manager_register_test(PFN_test run, char* description) {
    if (test_count < MAX_TESTS) {
        tests[test_count].run = run;
        tests[test_count].description = description;
    }
    ++test_count;
}

// A slot whose generations are used up isn't used again. Too many entities to get there with a world.
static u8 last_generation(void) {
    ECS_STORAGE storage = {.chunk_size = 1024};
    if (!ecs_storage_create(&storage)) return false;
    const ENTITY_HANDLE first = ecs_slot_take(&storage, ECS_SLOT_ALIVE);
    ecs_slot_at(&storage, first.index)->generation = 0xFFFFFFFFU;
    const ENTITY_HANDLE last = {first.index, 0xFFFFFFFFU};
    b8 ok = ecs_slot(&storage, last) != 0 && !ecs_slot(&storage, first);
    ecs_slot_free(&storage, last.index);
    const ENTITY_HANDLE next = ecs_slot_take(&storage, ECS_SLOT_ALIVE);
    ok = ok && next.index != first.index && !ecs_slot(&storage, last) && !ecs_slot(&storage, first);
    ok = ok && !ecs_slot(&storage, (ENTITY_HANDLE){first.index, 0});
    ecs_storage_destroy(&storage);
    return ok;
}

int main(void) {
    if (!memory_system_init((MEMORY_SYSTEM_CONFIG){0}) || !yname_system_init()) return 1;
    yname_create("Foxy");  // Names are kept, so a test that makes one would leak.
    yworld_register_tests();
    scene_tree_register_tests();
    scene_sync_register_tests();
    test_manager_register_test(last_generation, "World: a slot without generations left is given up");
    log_errors = false;  // Many of them are what the tests want. A test that fails is run again with them.

    u32 failed = test_count > MAX_TESTS;
    if (failed) printf("Raise MAX_TESTS to %u.\n", test_count);
    for (u32 i = 0; i < test_count && i < MAX_TESTS; ++i) {
        const YMEMORY_CHECKPOINT checkpoint = ymemory_checkpoint_begin();
        b8 ok = tests[i].run() == true;
        if (ok && (!ymemory_checkpoint_end(&checkpoint, tests[i].description) || !ymemory_check())) {
            printf("It leaked, or wrote where it shouldn't.\n");
            ok = false;
        }
        if (ok) continue;
        ++failed;
        printf("[FAILED]: %s\n", tests[i].description);
        log_errors = true;
        tests[i].run();
        log_errors = false;
    }
    printf("Worlds, %u-bit%s: %u of %u tests passed.\n", (u32)sizeof(void*) * 8, YMEMORY_DEBUG ? ", with the heap's checks" : "", test_count - failed, test_count);
    yname_system_shutdown();
    memory_system_shutdown(0);
    return failed != 0;
}
