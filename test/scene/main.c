// The world's tests (test/src/scene) without the engine, so that they also run as a 32-bit program and with the heap's
// checks: zig build test-scene, which is part of `zig build test`.

#include "test_manager.h"
#include "core/yreflect_tests.h"
#include "scene/property_tests.h"
#include "scene/scene_file_tests.h"
#include "scene/scene_inherit_tests.h"
#include "scene/scene_undo_tests.h"
#include "core/yundo_tests.h"
#include "scene/scene_tree_tests.h"
#include "scene/yworld_jobs_tests.h"
#include "scene/yworld_snapshot_tests.h"
#include "scene/yworld_tests.h"
#include "engine_mock.h"
#include "reload_tests.h"
#include "scene_sync_tests.h"
#include "../memory/platform.h"

#include <core/logger.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <core/yreflect.h>
#include <scene/yecs.h>
#include <scene/yworld_internal.h>
#include <stdio.h>

#define MAX_TESTS 128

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

// ---- Components that get another size ----

static i32 allocations_left;  // -1: no limit

static void* limited_allocate(void* context, u64 size, u64 alignment, u8 tag) {
    (void)context;
    if (allocations_left == 0) return 0;
    if (allocations_left > 0) --allocations_left;
    return yallocate_aligned(size, (u16)alignment, (E_MEMORY_TAG)tag);
}

static void limited_free(void* context, void* block, u64 size) {
    (void)context, (void)size;
    yfree(block);
}

static void widen(void* context, const void* old_component, void* new_component) {
    (void)context;
    *(u64*)new_component = *(const u32*)old_component;
}

// Without memory for it, a component keeps its size, also for archetypes that are made later.
static u8 size_stays_without_memory(void) {
    static const ALLOCATOR_VTABLE vtable = {.allocate = limited_allocate, .free = limited_free};
    allocations_left = -1;
    ECS_STORAGE storage = {.memory.allocator.vtable = &vtable, .chunk_size = 1024};
    if (!ecs_storage_create(&storage)) return false;
    storage.component_sizes[1] = sizeof(u32);
    COMPONENT_SET components = {0};
    component_set_add(&components, 1);
    ECS_ARCHETYPE* archetype = ecs_archetype_get(&storage, &components);
    b8 ok = archetype != 0;
    for (u32 i = 0; i < 500 && ok; ++i) {
        ok = ecs_row_add(&storage, archetype, ecs_slot_take(&storage, ECS_SLOT_WAITS_FOR_QUERY));
        if (ok) *(u32*)ecs_component_at(archetype, ecs_column(archetype, 1), i) = i;
    }
    u32 failures = 0;
    while (ok) {
        ecs_storage_trim(&storage);
        allocations_left = (i32)failures;
        const b8 is_converted = ecs_component_convert(&storage, 1, sizeof(u64), widen, 0);
        allocations_left = -1;
        archetype = ecs_archetype_get(&storage, &components);
        ok = storage.component_sizes[1] == (is_converted ? sizeof(u64) : sizeof(u32)) && archetype->entity_count == 500;
        for (u32 i = 0; i < 500 && ok; ++i) {
            const void* value = ecs_component_at(archetype, ecs_column(archetype, 1), i);
            ok = is_converted ? *(const u64*)value == i : *(const u32*)value == i;
        }
        if (is_converted) break;
        ++failures;
    }
    ecs_storage_destroy(&storage);
    return ok && failures > 5;
}

// ---- A property that is written in a callback ----

typedef struct LINK {
    ENTITY_HANDLE other;
    u32 value;
} LINK;
YPROPERTY_STRUCT(LINK, ((LINK){0}), YPROPERTY_ENTITY_HANDLE(LINK, other, 0), YPROPERTY_U32(LINK, value, 0));

typedef struct LINKS {
    YWORLD* world;
    COMPONENT_ID link;
    ENTITY_HANDLE removed, changed;
    b8 ok;
} LINKS;

static void link_changed(void* components, u32 count, void* user_data) {
    (void)components, (void)count;
    LINKS* links = user_data;
    b8 is_despawning;
    links->ok = entity_handle_equals(yworld_callback_entity(links->world, &is_despawning), links->changed) && !is_despawning;
}

static void link_drop(void* components, u32 count, void* user_data) {
    (void)count;
    LINKS* links = user_data;
    const LINK* link = components;
    if (!yworld_is_alive(links->world, link->other)) return;
    b8 is_despawning;
    links->changed = link->other;
    yworld_property_set(links->world, link->other, links->link, yname_hash("value"), &(u32){1});
    // Still in the first one.
    links->ok = links->ok && entity_handle_equals(yworld_callback_entity(links->world, &is_despawning), links->removed) && is_despawning;
}

static u8 callback_in_callback(void) {
    LINKS links = {.world = yworld_create(0)};
    links.link = yworld_component_register(links.world, &COMPONENT_DESC_OF(LINK, .properties = YSTRUCT_OF(LINK), .drop = link_drop, .changed = link_changed, .user_data = &links));
    const ENTITY_HANDLE other = yworld_spawn(links.world, &(COMPONENT_VALUE){links.link, 0}, 1);
    links.removed = yworld_spawn(links.world, &(COMPONENT_VALUE){links.link, &(LINK){.other = other}}, 1);
    const b8 ok = yworld_despawn(links.world, links.removed) && links.ok;
    yworld_destroy(links.world);
    return ok;
}

int main(int argc, char** argv) {
    if (!memory_system_init((MEMORY_SYSTEM_CONFIG){0}) || !yname_system_init()) return 1;
    yname_create("Foxy");  // Names are kept, so a test that makes one would leak.
    yreflect_register_tests();
    yworld_register_tests();
    yworld_jobs_register_tests();
    yworld_snapshot_register_tests();
    property_register_tests();
    reload_register_tests(argc > 1 ? argv[1] : 0, argc > 2 ? argv[2] : 0);
    scene_tree_register_tests();
    scene_file_register_tests();
    scene_inherit_register_tests();
    yundo_register_tests();
    scene_undo_register_tests();
    scene_sync_register_tests();
    test_manager_register_test(last_generation, "World: a slot without generations left is given up");
    test_manager_register_test(size_stays_without_memory, "World: a component keeps its size without memory for another");
    test_manager_register_test(callback_in_callback, "Properties: one that is written in a drop");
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
