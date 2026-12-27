// The world and its entities. They run with the engine, and in small programs of their own (test/scene/main.c): also
// as a 32-bit one and with the heap's checks (YMEMORY_DEBUG).

#include "yworld_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <core/ymemory.h>
#include <memory/linear_allocator.h>
#include <memory/yheap.h>
#include <scene/yworld.h>
#include <string.h>

typedef struct POSITION {
    f32 x, y, z;
} POSITION;

typedef struct VELOCITY {
    f32 x, y, z;
} VELOCITY;

typedef struct HEALTH {
    u32 value;
} HEALTH;

// As SIMD types are.
typedef struct WIDE {
    _Alignas(32) f32 lanes[8];
} WIDE;

typedef struct CACHE_LINE {
    _Alignas(64) u64 numbers[16];
} CACHE_LINE;

typedef struct SMALL {
    u8 value;
} SMALL;

typedef struct HUGE_COMPONENT {
    u64 numbers[5000];  // More than a chunk.
} HUGE_COMPONENT;

// ---- Memory that is counted, and can run out ----

typedef struct TEST_MEMORY {
    u32 blocks;
    i32 fail_after;  // -1: never
} TEST_MEMORY;

static void* test_allocate(void* context, u64 size, u64 alignment, u8 tag) {
    TEST_MEMORY* memory = context;
    if (memory->fail_after == 0) return 0;
    if (memory->fail_after > 0) --memory->fail_after;
    void* block = yallocate_aligned(size, (u16)alignment, (E_MEMORY_TAG)tag);
    if (block) ++memory->blocks;
    return block;
}

static void test_free(void* context, void* block, u64 size) {
    (void)size;
    --((TEST_MEMORY*)context)->blocks;
    yfree(block);
}

static const ALLOCATOR_VTABLE test_memory_vtable = {.allocate = test_allocate, .free = test_free};

static ALLOCATOR test_allocator(TEST_MEMORY* memory) {
    memory->blocks = 0;
    memory->fail_after = -1;
    return (ALLOCATOR){.vtable = &test_memory_vtable, .context = memory};
}

// ---- A component that owns something ----

// Which owned things there are. init makes one, drop frees it. Both 0 and freeing twice are noticed.
typedef struct OWNERS {
    u8 is_owned[4096];
    u32 next;
    u32 alive;
    u32 errors;
} OWNERS;

typedef struct OWNER {
    u32 id;
} OWNER;

static u32 owner_make(OWNERS* owners) {
    owners->next = owners->next % 4095 + 1;
    while (owners->is_owned[owners->next]) owners->next = owners->next % 4095 + 1;
    owners->is_owned[owners->next] = 1;
    ++owners->alive;
    return owners->next;
}

static void owner_free(OWNERS* owners, u32 id) {
    if (!id || id > 4095 || !owners->is_owned[id]) {
        ++owners->errors;
        return;
    }
    owners->is_owned[id] = 0;
    --owners->alive;
}

static void owner_init(void* components, u32 count, void* user_data) {
    OWNER* owner = components;
    for (u32 i = 0; i < count; ++i) {
        if (owner[i].id) ++((OWNERS*)user_data)->errors;  // Not cleared.
        owner[i].id = owner_make(user_data);
    }
}

static void owner_drop(void* components, u32 count, void* user_data) {
    for (u32 i = 0; i < count; ++i) owner_free(user_data, ((OWNER*)components)[i].id);
}

static u32 query_count(YWORLD* world, YQUERY_DESC desc) {
    u32 count = 0;
    YQUERY query = yquery_begin(world, &desc);
    while (yquery_next(&query)) {
        for (u32 i = 0; i < query.count; ++i) {
            // Every entity it gives is alive and has what was asked for.
            if (!yworld_is_alive(world, query.entities[i])) return INVALID_ID;
            for (u32 k = 0; k < YQUERY_MAX_TERMS; ++k) {
                if (desc.with[k] && !yworld_has(world, query.entities[i], desc.with[k])) return INVALID_ID;
                if (desc.without[k] && yworld_has(world, query.entities[i], desc.without[k])) return INVALID_ID;
            }
        }
        count += query.count;
    }
    return count;
}

static u64 moves(const YWORLD* world) {
    YWORLD_STATS stats;
    yworld_stats(world, &stats);
    return stats.archetype_moves;
}

// ---- Tests ----

static u8 yworld_handles(void) {
    TEST_MEMORY memory;
    YWORLD* world = yworld_create(&(YWORLD_CONFIG){.allocator = test_allocator(&memory)});
    expect_to_be_true(world != 0);
    const COMPONENT_ID health = yworld_component_register(world, &COMPONENT_DESC_OF(HEALTH));

    expect_to_be_false(yworld_is_alive(world, ENTITY_HANDLE_INVALID));
    expect_to_be_false(yworld_is_alive(world, ((ENTITY_HANDLE){0, 1})));
    const ENTITY_HANDLE first = yworld_spawn(world, 0, 0);
    expect_to_be_true(yworld_is_alive(world, first));
    expect_to_be_true(yworld_add(world, first, health, &(HEALTH){7}));
    expect_to_be_true(yworld_despawn(world, first));
    expect_to_be_false(yworld_despawn(world, first));

    // The slot is used again, and the old handle must not reach the new entity.
    ENTITY_HANDLE old = first;
    for (u32 i = 0; i < 1000; ++i) {
        const ENTITY_HANDLE entity = yworld_spawn(world, &(COMPONENT_VALUE){health, &(HEALTH){i}}, 1);
        expect_to_be_true(entity.index == first.index);
        expect_to_be_false(entity_handle_equals(entity, old));
        expect_to_be_false(yworld_is_alive(world, old));
        expect_to_be_false(yworld_is_alive(world, first));
        expect_to_be_true(yworld_get(world, old, health) == 0);
        expect_to_be_false(yworld_has(world, old, health));
        expect_to_be_false(yworld_add(world, old, health, &(HEALTH){99}));
        expect_to_be_false(yworld_add_now(world, old, health, &(HEALTH){99}));
        expect_to_be_false(yworld_cmd_add(world, old, health, &(HEALTH){99}));
        expect_to_be_false(yworld_remove(world, old, health));
        expect_to_be_false(yworld_despawn(world, old));
        expect_to_be_false(yworld_cmd_despawn(world, old));
        expect_should_be(i, ((HEALTH*)yworld_get(world, entity, health))->value);
        expect_to_be_true(yworld_despawn(world, entity));
        old = entity;
    }
    // Handles that never existed.
    expect_to_be_false(yworld_is_alive(world, ((ENTITY_HANDLE){5, 1})));
    expect_to_be_false(yworld_is_alive(world, ((ENTITY_HANDLE){0xFFFFFFFFU, 1})));
    expect_to_be_false(yworld_despawn(world, ((ENTITY_HANDLE){0xFFFFFFFFU, 0xFFFFFFFFU})));

    // A wrong component is refused.
    const ENTITY_HANDLE entity = yworld_spawn(world, 0, 0);
    expect_to_be_false(yworld_add(world, entity, COMPONENT_ID_INVALID, 0));
    expect_to_be_false(yworld_add(world, entity, health + 1, 0));
    expect_to_be_false(entity_handle_is_valid(yworld_spawn(world, &(COMPONENT_VALUE){health + 1, 0}, 1)));

    yworld_destroy(world);
    expect_should_be(0, memory.blocks);
    return true;
}

static u8 yworld_transitions(void) {
    TEST_MEMORY memory;
    YWORLD* world = yworld_create(&(YWORLD_CONFIG){.allocator = test_allocator(&memory), .chunk_size = 1024});
    const COMPONENT_ID position = yworld_component_register(world, &COMPONENT_DESC_OF(POSITION));
    const COMPONENT_ID wide = yworld_component_register(world, &COMPONENT_DESC_OF(WIDE));
    const COMPONENT_ID small = yworld_component_register(world, &COMPONENT_DESC_OF(SMALL));
    const COMPONENT_ID line = yworld_component_register(world, &COMPONENT_DESC_OF(CACHE_LINE));
    const COMPONENT_ID frozen = yworld_component_register(world, &COMPONENT_DESC_TAG(FROZEN));

    // Many, so that they fill several chunks and gaps are filled from others.
    enum { COUNT = 500 };
    ENTITY_HANDLE entities[COUNT];
    for (u32 i = 0; i < COUNT; ++i) {
        entities[i] = yworld_spawn(world, &(COMPONENT_VALUE){position, &(POSITION){(f32)i, 1, 2}}, 1);
        expect_to_be_true(entity_handle_is_valid(entities[i]));
    }
    for (u32 i = 0; i < COUNT; i += 2) {
        WIDE value = {{(f32)i}};
        expect_to_be_true(yworld_add(world, entities[i], wide, &value));
        expect_to_be_true(yworld_add(world, entities[i], small, &(SMALL){(u8)i}));
    }
    for (u32 i = 0; i < COUNT; i += 3) {
        CACHE_LINE value = {{i}};
        expect_to_be_true(yworld_add(world, entities[i], line, &value));
        expect_to_be_true(yworld_add(world, entities[i], frozen, 0));
    }
    for (u32 i = 0; i < COUNT; i += 5) expect_to_be_true(yworld_remove(world, entities[i], small));

    for (u32 i = 0; i < COUNT; ++i) {
        const POSITION* p = yworld_get(world, entities[i], position);
        const WIDE* w = yworld_get(world, entities[i], wide);
        const SMALL* s = yworld_get(world, entities[i], small);
        const CACHE_LINE* l = yworld_get(world, entities[i], line);
        expect_to_be_true(p && p->x == (f32)i && p->y == 1 && p->z == 2);
        expect_to_be_true((w != 0) == (i % 2 == 0) && (!w || w->lanes[0] == (f32)i));
        expect_to_be_true((s != 0) == (i % 2 == 0 && i % 5 != 0) && (!s || s->value == (u8)i));
        expect_to_be_true((l != 0) == (i % 3 == 0) && (!l || (l->numbers[0] == i && l->numbers[15] == 0)));
        expect_should_be(0, (size_t)w % 32);
        expect_should_be(0, (size_t)l % 64);
        expect_to_be_true(yworld_has(world, entities[i], frozen) == (i % 3 == 0));
        expect_to_be_true(yworld_get(world, entities[i], frozen) == 0);
    }

    // Adding what is there replaces the value and moves nothing. Without a value nothing changes.
    const u64 before = moves(world);
    expect_to_be_true(yworld_add(world, entities[1], position, &(POSITION){5, 6, 7}));
    expect_to_be_true(yworld_add(world, entities[1], position, 0));
    expect_float_to_be(6.0f, ((POSITION*)yworld_get(world, entities[1], position))->y);
    expect_to_be_true(yworld_remove(world, entities[1], wide));  // It has none.
    expect_should_be(before, moves(world));

    // A value can be a component in the world, also of an entity that is moved meanwhile: the last one fills the gap.
    const ENTITY_HANDLE a = yworld_spawn(world, &(COMPONENT_VALUE){small, &(SMALL){1}}, 1);
    const ENTITY_HANDLE b = yworld_spawn(world, (COMPONENT_VALUE[]){{small, &(SMALL){2}}, {position, &(POSITION){9, 9, 9}}}, 2);
    expect_to_be_true(yworld_add(world, a, position, yworld_get(world, b, position)));
    expect_float_to_be(9.0f, ((POSITION*)yworld_get(world, a, position))->x);
    expect_to_be_true(yworld_add(world, a, position, yworld_get(world, a, position)));
    expect_float_to_be(9.0f, ((POSITION*)yworld_get(world, a, position))->x);

    // Without a value it is all zeros, although the chunk was used before.
    for (u32 i = 0; i < COUNT; ++i) expect_to_be_true(yworld_despawn(world, entities[i]));
    for (u32 i = 0; i < COUNT; ++i) {
        entities[i] = yworld_spawn(world, (COMPONENT_VALUE[]){{line, 0}, {position, 0}}, 2);
        const CACHE_LINE* l = yworld_get(world, entities[i], line);
        for (u32 k = 0; k < 16; ++k) expect_should_be(0, l->numbers[k]);
        expect_float_to_be(0.0f, ((POSITION*)yworld_get(world, entities[i], position))->x);
    }
    yworld_destroy(world);
    expect_should_be(0, memory.blocks);
    return true;
}

static u8 yworld_large_components(void) {
    TEST_MEMORY memory;
    YWORLD* world = yworld_create(&(YWORLD_CONFIG){.allocator = test_allocator(&memory)});
    const COMPONENT_ID huge = yworld_component_register(world, &COMPONENT_DESC_OF(HUGE_COMPONENT));
    const COMPONENT_ID health = yworld_component_register(world, &COMPONENT_DESC_OF(HEALTH));
    static HUGE_COMPONENT value;
    ENTITY_HANDLE entities[5];
    for (u32 i = 0; i < 5; ++i) {
        value.numbers[4999] = i;
        // Waiting changes can be large too.
        entities[i] = i % 2 ? yworld_spawn(world, &(COMPONENT_VALUE){huge, &value}, 1) : yworld_cmd_spawn(world, &(COMPONENT_VALUE){huge, &value}, 1);
    }
    expect_to_be_true(yworld_flush(world));
    expect_to_be_true(yworld_add(world, entities[2], health, &(HEALTH){3}));
    expect_to_be_true(yworld_despawn(world, entities[0]));
    for (u32 i = 1; i < 5; ++i) expect_should_be(i, ((HUGE_COMPONENT*)yworld_get(world, entities[i], huge))->numbers[4999]);
    YWORLD_STATS stats;
    yworld_stats(world, &stats);
    expect_should_be(4, stats.chunk_count);
    expect_to_be_true(stats.free_chunk_count > 0);
    yworld_trim(world);
    yworld_stats(world, &stats);
    expect_should_be(0, stats.free_chunk_count);
    yworld_destroy(world);
    expect_should_be(0, memory.blocks);
    return true;
}

static u8 yworld_queries(void) {
    TEST_MEMORY memory;
    YWORLD* world = yworld_create(&(YWORLD_CONFIG){.allocator = test_allocator(&memory)});
    const COMPONENT_ID position = yworld_component_register(world, &COMPONENT_DESC_OF(POSITION));
    const COMPONENT_ID velocity = yworld_component_register(world, &COMPONENT_DESC_OF(VELOCITY));
    const COMPONENT_ID health = yworld_component_register(world, &COMPONENT_DESC_OF(HEALTH));
    const COMPONENT_ID enemy = yworld_component_register(world, &COMPONENT_DESC_TAG(ENEMY));
    expect_should_be(0, query_count(world, (YQUERY_DESC){0}));

    enum { COUNT = 3000 };
    for (u32 i = 0; i < COUNT; ++i) {
        COMPONENT_VALUE values[4];
        u32 count = 0;
        values[count++] = (COMPONENT_VALUE){position, &(POSITION){(f32)i, 0, 0}};
        if (i % 2 == 0) values[count++] = (COMPONENT_VALUE){velocity, &(VELOCITY){1, 2, 3}};
        if (i % 3 == 0) values[count++] = (COMPONENT_VALUE){health, &(HEALTH){i}};
        if (i % 5 == 0) values[count++] = (COMPONENT_VALUE){enemy, 0};
        yworld_spawn(world, values, count);
    }
    expect_should_be(COUNT, query_count(world, (YQUERY_DESC){0}));
    expect_should_be(COUNT, query_count(world, (YQUERY_DESC){.with = {position}}));
    expect_should_be(COUNT / 2, query_count(world, (YQUERY_DESC){.with = {position, velocity}}));
    expect_should_be(COUNT / 6, query_count(world, (YQUERY_DESC){.with = {health, velocity}}));
    expect_should_be(COUNT / 2 - COUNT / 6, query_count(world, (YQUERY_DESC){.with = {velocity}, .without = {health}}));
    expect_should_be(COUNT / 5, query_count(world, (YQUERY_DESC){.with = {enemy}}));
    expect_should_be(0, query_count(world, (YQUERY_DESC){.with = {enemy}, .without = {enemy}}));
    expect_should_be(0, query_count(world, (YQUERY_DESC){.with = {99}}));  // An error in the log.

    // Columns belong to the entities beside them.
    YQUERY query = yquery_begin(world, &(YQUERY_DESC){.with = {position, velocity}});
    while (yquery_next(&query)) {
        POSITION* positions = yquery_column(&query, position);
        const VELOCITY* velocities = yquery_column(&query, velocity);
        const HEALTH* healths = yquery_column(&query, health);
        expect_to_be_true(yquery_column(&query, enemy) == 0);
        for (u32 i = 0; i < query.count; ++i) {
            expect_to_be_true(yworld_get(world, query.entities[i], position) == &positions[i]);
            expect_to_be_true((healths ? &healths[i] : 0) == yworld_get(world, query.entities[i], health));
            positions[i].y += velocities[i].y;
        }
    }
    expect_to_be_false(yquery_next(&query));
    expect_to_be_true(yquery_column(&query, position) == 0);

    f32 sum = 0;
    query = yquery_begin(world, &(YQUERY_DESC){.with = {position}});
    while (yquery_next(&query)) {
        const POSITION* positions = yquery_column(&query, position);
        for (u32 i = 0; i < query.count; ++i) sum += positions[i].y;
    }
    expect_float_to_be((f32)COUNT, sum);
    yworld_destroy(world);
    expect_should_be(0, memory.blocks);
    return true;
}

static u8 yworld_sparse_tags(void) {
    TEST_MEMORY memory;
    YWORLD* world = yworld_create(&(YWORLD_CONFIG){.allocator = test_allocator(&memory)});
    const COMPONENT_ID position = yworld_component_register(world, &COMPONENT_DESC_OF(POSITION));
    const COMPONENT_ID velocity = yworld_component_register(world, &COMPONENT_DESC_OF(VELOCITY));
    const COMPONENT_ID selected = yworld_component_register(world, &COMPONENT_DESC_SPARSE_TAG(SELECTED));
    enum { COUNT = 5000 };
    static ENTITY_HANDLE entities[COUNT];
    for (u32 i = 0; i < COUNT; ++i) {
        entities[i] = yworld_spawn(world, (COMPONENT_VALUE[]){{position, &(POSITION){(f32)i, 0, 0}}, {velocity, 0}}, i % 4 ? 1 : 2);
    }
    // Registered after there are entities.
    const COMPONENT_ID stunned = yworld_component_register(world, &COMPONENT_DESC_SPARSE_TAG(STUNNED));

    YWORLD_STATS before, after;
    yworld_stats(world, &before);
    const void* place = yworld_get(world, entities[COUNT - 1], position);
    for (u32 round = 0; round < 10; ++round) {
        for (u32 i = 0; i < COUNT; ++i) {
            expect_to_be_true(yworld_add(world, entities[i], selected, 0));
            if (i % 3 == 0) expect_to_be_true(yworld_add_now(world, entities[i], stunned, 0));
        }
        expect_should_be(COUNT, query_count(world, (YQUERY_DESC){.with = {selected}}));
        expect_should_be((COUNT + 2) / 3, query_count(world, (YQUERY_DESC){.with = {selected, stunned}}));
        expect_should_be(COUNT - (COUNT + 2) / 3, query_count(world, (YQUERY_DESC){.with = {selected}, .without = {stunned}}));
        expect_should_be(COUNT - (COUNT + 2) / 3, query_count(world, (YQUERY_DESC){.with = {position}, .without = {stunned}}));
        expect_should_be(COUNT / 4, query_count(world, (YQUERY_DESC){.with = {velocity, selected}}));
        expect_should_be(0, query_count(world, (YQUERY_DESC){.without = {selected}}));
        for (u32 i = 0; i < COUNT; ++i) {
            if (i % 7) expect_to_be_true(yworld_remove(world, entities[i], selected));
        }
        expect_should_be((COUNT + 6) / 7, query_count(world, (YQUERY_DESC){.with = {selected}}));
        yworld_tag_clear(world, selected);
        yworld_tag_clear(world, stunned);
        expect_should_be(0, query_count(world, (YQUERY_DESC){.with = {selected}}));
    }
    // Nothing moved and nothing was allocated.
    yworld_stats(world, &after);
    expect_should_be(before.archetype_moves, after.archetype_moves);
    expect_should_be(before.archetype_count, after.archetype_count);
    expect_should_be(before.allocation_count, after.allocation_count);
    expect_to_be_true(place == yworld_get(world, entities[COUNT - 1], position));

    // A tag can change while a query goes through it, also for entities that come later.
    for (u32 i = 0; i < COUNT; ++i) yworld_add(world, entities[i], selected, 0);
    u32 seen = 0;
    YQUERY query = yquery_begin(world, &(YQUERY_DESC){.with = {selected}});
    while (yquery_next(&query)) {
        for (u32 i = 0; i < query.count; ++i) {
            ++seen;
            expect_to_be_true(yworld_remove(world, query.entities[i], selected));
        }
        yworld_remove(world, entities[COUNT - 1], selected);
    }
    expect_should_be(COUNT - 1, seen);
    expect_should_be(0, query_count(world, (YQUERY_DESC){.with = {selected}}));

    // The next entity in a slot doesn't have the tags of the one before.
    yworld_add(world, entities[10], stunned, 0);
    yworld_despawn(world, entities[10]);
    const ENTITY_HANDLE reused = yworld_spawn(world, 0, 0);
    expect_to_be_true(reused.index == entities[10].index);
    expect_to_be_false(yworld_has(world, reused, stunned));
    expect_should_be(0, query_count(world, (YQUERY_DESC){.with = {stunned}}));
    yworld_destroy(world);
    expect_should_be(0, memory.blocks);
    return true;
}

static u8 yworld_changes_in_queries(void) {
    TEST_MEMORY memory;
    YWORLD* world = yworld_create(&(YWORLD_CONFIG){.allocator = test_allocator(&memory)});
    const COMPONENT_ID health = yworld_component_register(world, &COMPONENT_DESC_OF(HEALTH));
    const COMPONENT_ID wide = yworld_component_register(world, &COMPONENT_DESC_OF(WIDE));
    const COMPONENT_ID hit = yworld_component_register(world, &COMPONENT_DESC_SPARSE_TAG(HIT));
    enum { COUNT = 2000 };
    static ENTITY_HANDLE entities[COUNT], children[COUNT];
    for (u32 i = 0; i < COUNT; ++i) entities[i] = yworld_spawn(world, &(COMPONENT_VALUE){health, &(HEALTH){i}}, 1);

    // The usual functions wait until the outermost query ends.
    u32 seen = 0;
    YQUERY query = yquery_begin(world, &(YQUERY_DESC){.with = {health}});
    while (yquery_next(&query)) {
        const HEALTH* healths = yquery_column(&query, health);
        for (u32 i = 0; i < query.count; ++i, ++seen) {
            const u32 value = healths[i].value;
            const ENTITY_HANDLE entity = query.entities[i];
            children[value] = yworld_spawn(world, 0, 0);
            expect_to_be_true(entity_handle_is_valid(children[value]));
            expect_to_be_false(yworld_is_alive(world, children[value]));
            // The entity isn't alive yet, but can be given more. The tag has to wait too.
            WIDE lanes = {{(f32)value}};
            expect_to_be_true(yworld_add(world, children[value], wide, &lanes));
            expect_to_be_true(yworld_add(world, children[value], hit, 0));
            expect_to_be_false(yworld_has(world, children[value], hit));
            if (value % 2) expect_to_be_true(yworld_despawn(world, entity));
            expect_to_be_true(yworld_add(world, entity, wide, 0));  // Too late for those.
            expect_to_be_true(yworld_is_alive(world, entity));
            expect_to_be_false(yworld_has(world, entity, wide));
        }
        // One inside doesn't apply them.
        expect_should_be(0, query_count(world, (YQUERY_DESC){.with = {wide}}));
        expect_should_be(COUNT, query_count(world, (YQUERY_DESC){.with = {health}}));
    }
    expect_should_be(COUNT, seen);
    YWORLD_STATS stats;
    yworld_stats(world, &stats);
    expect_should_be(COUNT + COUNT / 2, stats.entity_count);
    expect_should_be(COUNT / 2, stats.skipped_command_count);
    for (u32 i = 0; i < COUNT; ++i) {
        expect_to_be_true(yworld_is_alive(world, entities[i]) == (i % 2 == 0));
        expect_to_be_true(yworld_is_alive(world, children[i]) && yworld_has(world, children[i], hit));
        expect_float_to_be((f32)i, ((WIDE*)yworld_get(world, children[i], wide))->lanes[0]);
    }

    // The ones that act at once are refused, and yworld_cmd_* waits longer.
    query = yquery_begin(world, &(YQUERY_DESC){.with = {health}});
    expect_to_be_true(yquery_next(&query));
    const ENTITY_HANDLE entity = query.entities[0];
    expect_to_be_false(yworld_despawn_now(world, entity));
    expect_to_be_false(yworld_remove_now(world, entity, health));
    expect_to_be_false(yworld_add_now(world, entity, health, &(HEALTH){1}));
    expect_to_be_false(entity_handle_is_valid(yworld_spawn_now(world, 0, 0)));
    expect_to_be_false(yworld_flush(world));
    expect_to_be_true(yworld_add_now(world, entity, hit, 0));  // A sparse tag never waits.
    expect_to_be_true(yworld_has(world, entity, hit));
    expect_to_be_true(yworld_cmd_despawn(world, entity));
    expect_to_be_true(yworld_remove(world, entity, health));
    yquery_end(&query);  // Left early.
    yquery_end(&query);
    expect_to_be_true(yworld_is_alive(world, entity));
    expect_to_be_false(yworld_has(world, entity, health));
    expect_to_be_true(yworld_flush(world));
    expect_to_be_false(yworld_is_alive(world, entity));
    yworld_destroy(world);
    expect_should_be(0, memory.blocks);
    return true;
}

static u8 yworld_command_order(void) {
    TEST_MEMORY memory;
    YWORLD* world = yworld_create(&(YWORLD_CONFIG){.allocator = test_allocator(&memory)});
    const COMPONENT_ID health = yworld_component_register(world, &COMPONENT_DESC_OF(HEALTH));
    const COMPONENT_ID small = yworld_component_register(world, &COMPONENT_DESC_OF(SMALL));

    const ENTITY_HANDLE a = yworld_spawn(world, 0, 0);
    yworld_cmd_add(world, a, health, &(HEALTH){1});
    yworld_cmd_remove(world, a, health);
    yworld_cmd_add(world, a, health, &(HEALTH){2});
    yworld_cmd_add(world, a, health, &(HEALTH){3});  // The last one counts.
    const ENTITY_HANDLE b = yworld_cmd_spawn(world, &(COMPONENT_VALUE){small, &(SMALL){4}}, 1);
    yworld_cmd_add(world, b, health, &(HEALTH){5});
    yworld_cmd_remove(world, b, small);
    const ENTITY_HANDLE c = yworld_cmd_spawn(world, &(COMPONENT_VALUE){small, &(SMALL){6}}, 1);
    yworld_cmd_despawn(world, c);
    yworld_cmd_add(world, c, health, &(HEALTH){7});
    // The usual ones reach an entity whose spawn waits, by waiting with it. The immediate ones don't.
    expect_to_be_true(yworld_add(world, b, small, &(SMALL){8}));
    expect_to_be_false(yworld_add_now(world, b, small, &(SMALL){9}));
    expect_to_be_false(yworld_is_alive(world, b));
    expect_to_be_false(yworld_has(world, a, health));

    // Also when a query ends before the flush.
    YQUERY query = yquery_begin(world, &(YQUERY_DESC){0});
    expect_to_be_true(yworld_add(world, b, health, &(HEALTH){10}));
    yquery_end(&query);
    expect_to_be_false(yworld_is_alive(world, b));

    expect_to_be_true(yworld_flush(world));
    expect_should_be(3, ((HEALTH*)yworld_get(world, a, health))->value);
    expect_should_be(10, ((HEALTH*)yworld_get(world, b, health))->value);
    expect_should_be(8, ((SMALL*)yworld_get(world, b, small))->value);
    expect_to_be_false(yworld_is_alive(world, c));
    YWORLD_STATS stats;
    yworld_stats(world, &stats);
    expect_should_be(2, stats.entity_count);
    expect_should_be(1, stats.skipped_command_count);
    expect_to_be_true(yworld_flush(world));  // Nothing is applied twice.
    expect_should_be(2, query_count(world, (YQUERY_DESC){0}));
    yworld_destroy(world);
    expect_should_be(0, memory.blocks);
    return true;
}

static u32 next_random(u32* seed) {
    *seed ^= *seed << 13;
    *seed ^= *seed >> 17;
    *seed ^= *seed << 5;
    return *seed;
}

// The same changes in two worlds give the same order, and a simple copy of the world always agrees with it.
#define MODEL_COUNT 300
typedef struct MODEL {
    ENTITY_HANDLE handle;
    b8 has_health, has_owner, has_tag, has_wide;
    u32 health;
} MODEL;

static u8 yworld_random_changes(void) {
    static OWNERS owners[2];
    static MODEL models[2][MODEL_COUNT];
    memset(owners, 0, sizeof(owners));
    memset(models, 0, sizeof(models));
    TEST_MEMORY memory[2];
    YWORLD* worlds[2];
    COMPONENT_ID health = 0, owner = 0, tag = 0, wide = 0;
    for (u32 w = 0; w < 2; ++w) {
        worlds[w] = yworld_create(&(YWORLD_CONFIG){.allocator = test_allocator(&memory[w]), .chunk_size = 512});
        health = yworld_component_register(worlds[w], &COMPONENT_DESC_OF(HEALTH));
        owner = yworld_component_register(worlds[w], &COMPONENT_DESC_OF(OWNER, .init = owner_init, .drop = owner_drop, .user_data = &owners[w]));
        tag = yworld_component_register(worlds[w], &COMPONENT_DESC_SPARSE_TAG(TAG));
        wide = yworld_component_register(worlds[w], &COMPONENT_DESC_OF(WIDE));
        u32 seed = 77;
        for (u32 round = 0; round < 400; ++round) {
            YWORLD* world = worlds[w];
            const u32 form = round % 3;  // At once, in a query, or with a flush.
            YQUERY query = {0};
            if (form == 1) {
                query = yquery_begin(world, &(YQUERY_DESC){0});
                yquery_next(&query);
            }
            for (u32 step = 0; step < 30; ++step) {
                MODEL* model = &models[w][next_random(&seed) % MODEL_COUNT];
                const u32 action = next_random(&seed) % 10;
                const u32 value = next_random(&seed);
                const b8 waits = form == 2;
                if (!model->handle.generation) {
                    const COMPONENT_VALUE values[] = {{health, &value}, {owner, 0}};
                    const u32 count = action % 3;
                    model->handle = waits ? yworld_cmd_spawn(world, values, count) : yworld_spawn(world, values, count);
                    expect_to_be_true(entity_handle_is_valid(model->handle));
                    model->has_health = count > 0;
                    model->health = value;
                    model->has_owner = count > 1;
                    continue;
                }
                const ENTITY_HANDLE handle = model->handle;
                b8 ok = true;
                if (action == 0) {
                    ok = waits ? yworld_cmd_despawn(world, handle) : yworld_despawn(world, handle);
                    *model = (MODEL){0};
                } else if (action <= 2) {
                    ok = waits ? yworld_cmd_add(world, handle, health, &value) : yworld_add(world, handle, health, &value);
                    model->has_health = true;
                    model->health = value;
                } else if (action == 3) {
                    ok = waits ? yworld_cmd_remove(world, handle, health) : yworld_remove(world, handle, health);
                    model->has_health = false;
                } else if (action == 4) {
                    ok = waits ? yworld_cmd_add(world, handle, owner, 0) : yworld_add(world, handle, owner, 0);
                    model->has_owner = true;
                } else if (action == 5) {
                    const OWNER made = {owner_make(&owners[w])};  // Belongs to the world from now on.
                    ok = waits ? yworld_cmd_add(world, handle, owner, &made) : yworld_add(world, handle, owner, &made);
                    model->has_owner = true;
                } else if (action == 6) {
                    ok = waits ? yworld_cmd_remove(world, handle, owner) : yworld_remove(world, handle, owner);
                    model->has_owner = false;
                } else if (action == 7) {
                    ok = waits ? yworld_cmd_add(world, handle, tag, 0) : yworld_add(world, handle, tag, 0);
                    model->has_tag = true;
                } else if (action == 8) {
                    ok = waits ? yworld_cmd_remove(world, handle, tag) : yworld_remove(world, handle, tag);
                    model->has_tag = false;
                } else {
                    ok = model->has_wide ? (waits ? yworld_cmd_remove(world, handle, wide) : yworld_remove(world, handle, wide))
                                         : (waits ? yworld_cmd_add(world, handle, wide, 0) : yworld_add(world, handle, wide, 0));
                    model->has_wide = !model->has_wide;
                }
                expect_to_be_true(ok);
            }
            if (form == 1) yquery_end(&query);
            if (form == 2) expect_to_be_true(yworld_flush(world));

            u32 alive = 0, with_owner = 0, with_tag = 0;
            for (u32 i = 0; i < MODEL_COUNT; ++i) {
                const MODEL* model = &models[w][i];
                if (!model->handle.generation) continue;
                ++alive;
                with_owner += model->has_owner;
                with_tag += model->has_tag;
                const HEALTH* h = yworld_get(world, model->handle, health);
                expect_to_be_true(yworld_is_alive(world, model->handle));
                expect_to_be_true((h != 0) == model->has_health && (!h || h->value == model->health));
                expect_to_be_true(yworld_has(world, model->handle, owner) == model->has_owner);
                expect_to_be_true(yworld_has(world, model->handle, tag) == model->has_tag);
                expect_to_be_true(yworld_has(world, model->handle, wide) == model->has_wide);
            }
            expect_should_be(alive, query_count(world, (YQUERY_DESC){0}));
            expect_should_be(with_owner, query_count(world, (YQUERY_DESC){.with = {owner}}));
            expect_should_be(with_owner, owners[w].alive);
            expect_should_be(with_tag, query_count(world, (YQUERY_DESC){.with = {tag}}));
            expect_should_be(alive - with_tag, query_count(world, (YQUERY_DESC){.without = {tag}}));
            expect_should_be(0, owners[w].errors);
        }
    }

    YQUERY a = yquery_begin(worlds[0], &(YQUERY_DESC){0}), b = yquery_begin(worlds[1], &(YQUERY_DESC){0});
    while (yquery_next(&a)) {
        expect_to_be_true(yquery_next(&b));
        expect_should_be(a.count, b.count);
        expect_to_be_true(memcmp(a.entities, b.entities, a.count * sizeof(ENTITY_HANDLE)) == 0);
    }
    expect_to_be_false(yquery_next(&b));

    // What waits is dropped with the world.
    const OWNER made = {owner_make(&owners[0])};
    expect_to_be_true(entity_handle_is_valid(yworld_cmd_spawn(worlds[0], &(COMPONENT_VALUE){owner, &made}, 1)));
    for (u32 w = 0; w < 2; ++w) {
        yworld_destroy(worlds[w]);
        expect_should_be(0, owners[w].alive);
        expect_should_be(0, owners[w].errors);
        expect_should_be(0, memory[w].blocks);
    }
    return true;
}

// ---- init and drop that change the world ----

typedef struct SPAWNER {
    ENTITY_HANDLE child;
} SPAWNER;

typedef struct CALLBACK_WORLD {
    YWORLD* world;
    COMPONENT_ID health;
    u32 refused;
} CALLBACK_WORLD;

static void spawner_init(void* components, u32 count, void* user_data) {
    CALLBACK_WORLD* data = user_data;
    for (u32 i = 0; i < count; ++i) {
        if (!entity_handle_is_valid(yworld_spawn_now(data->world, 0, 0))) ++data->refused;
        ((SPAWNER*)components)[i].child = yworld_spawn(data->world, &(COMPONENT_VALUE){data->health, &(HEALTH){42}}, 1);
    }
}

static void spawner_drop(void* components, u32 count, void* user_data) {
    CALLBACK_WORLD* data = user_data;
    for (u32 i = 0; i < count; ++i) yworld_despawn(data->world, ((SPAWNER*)components)[i].child);
}

static u8 yworld_callbacks(void) {
    TEST_MEMORY memory;
    YWORLD* world = yworld_create(&(YWORLD_CONFIG){.allocator = test_allocator(&memory)});
    CALLBACK_WORLD data = {.world = world, .health = yworld_component_register(world, &COMPONENT_DESC_OF(HEALTH))};
    const COMPONENT_ID spawner = yworld_component_register(world, &COMPONENT_DESC_OF(SPAWNER, .init = spawner_init, .drop = spawner_drop, .user_data = &data));

    ENTITY_HANDLE entities[100];
    for (u32 i = 0; i < 100; ++i) {
        entities[i] = i % 2 ? yworld_spawn(world, &(COMPONENT_VALUE){spawner, 0}, 1) : yworld_cmd_spawn(world, &(COMPONENT_VALUE){spawner, 0}, 1);
    }
    expect_to_be_true(yworld_flush(world));
    expect_should_be(100, data.refused);
    expect_should_be(100, query_count(world, (YQUERY_DESC){.with = {data.health}}));
    for (u32 i = 0; i < 50; ++i) {
        const SPAWNER* s = yworld_get(world, entities[i], spawner);
        expect_should_be(42, ((HEALTH*)yworld_get(world, s->child, data.health))->value);
        expect_to_be_true(i % 3 ? yworld_despawn(world, entities[i]) : yworld_remove(world, entities[i], spawner));
    }
    expect_should_be(50, query_count(world, (YQUERY_DESC){.with = {data.health}}));
    yworld_destroy(world);
    expect_should_be(0, memory.blocks);
    return true;
}

static u8 yworld_component_identity(void) {
    TEST_MEMORY memory[2];
    YWORLD* a = yworld_create(&(YWORLD_CONFIG){.allocator = test_allocator(&memory[0])});
    YWORLD* b = yworld_create(&(YWORLD_CONFIG){.allocator = test_allocator(&memory[1])});
    // Another order gives other IDs, but the names find the same types.
    const COMPONENT_ID a_health = yworld_component_register(a, &COMPONENT_DESC_OF(HEALTH));
    const COMPONENT_ID a_position = yworld_component_register(a, &COMPONENT_DESC_OF(POSITION));
    const COMPONENT_ID b_position = yworld_component_register(b, &COMPONENT_DESC_OF(POSITION));
    const COMPONENT_ID b_health = yworld_component_register(b, &COMPONENT_DESC_OF(HEALTH));
    expect_to_be_true(a_health != b_health);
    expect_to_be_true(yworld_component_find(a, yname_hash("HEALTH")) == a_health);
    expect_to_be_true(yworld_component_find(b, yname_hash("HEALTH")) == b_health);
    expect_to_be_true(yworld_component_find(b, yname_hash("POSITION")) == b_position);
    expect_to_be_true(yworld_component_find(a, yname_hash("VELOCITY")) == COMPONENT_ID_INVALID);
    expect_to_be_true(yworld_component_find(a, YNAME_NONE) == COMPONENT_ID_INVALID);
    expect_should_be(2, yworld_component_count(a));

    // As after reloading a library: its texts are gone, and its functions are elsewhere.
    static OWNERS old_owners, new_owners;
    memset(&old_owners, 0, sizeof(old_owners));
    memset(&new_owners, 0, sizeof(new_owners));
    char name[] = "OWNER", description[] = "Has something";
    COMPONENT_DESC desc = COMPONENT_DESC_OF(OWNER, .init = owner_init, .drop = owner_drop, .user_data = &old_owners);
    desc.name = name;
    desc.description = description;
    const COMPONENT_ID owner = yworld_component_register(a, &desc);
    memset(name, 'x', 5);
    memset(description, 'x', 5);
    expect_to_be_true(strcmp(yworld_component_desc(a, owner)->name, "OWNER") == 0 && strcmp(yworld_component_desc(a, owner)->description, "Has something") == 0);
    const ENTITY_HANDLE entity = yworld_spawn(a, &(COMPONENT_VALUE){owner, 0}, 1);
    expect_should_be(1, old_owners.alive);
    new_owners = old_owners;
    desc.name = "OWNER";
    desc.description = 0;
    desc.user_data = &new_owners;
    expect_to_be_true(yworld_component_register(a, &desc) == owner && !yworld_component_desc(a, owner)->description);
    expect_should_be(3, yworld_component_count(a));
    expect_to_be_true(yworld_remove(a, entity, owner));
    expect_should_be(1, old_owners.alive);
    expect_should_be(0, new_owners.alive);

    // Another size only fits while nobody has the old one, not even a change that waits.
    COMPONENT_DESC larger = COMPONENT_DESC_OF(WIDE);
    larger.name = "HEALTH";
    const ENTITY_HANDLE first = yworld_spawn(a, &(COMPONENT_VALUE){a_health, 0}, 1);
    expect_to_be_true(yworld_component_register(a, &larger) == COMPONENT_ID_INVALID);
    yworld_despawn(a, first);
    const ENTITY_HANDLE second = yworld_cmd_spawn(a, &(COMPONENT_VALUE){a_health, &(HEALTH){1}}, 1);
    expect_to_be_true(yworld_component_register(a, &larger) == COMPONENT_ID_INVALID);
    expect_to_be_true(yworld_flush(a) && yworld_despawn(a, second));
    expect_to_be_true(yworld_component_register(a, &larger) == a_health);
    for (u32 i = 0; i < 1000; ++i) {
        const WIDE value = {{(f32)i, 0, 0, 0, 0, 0, 0, 8}};
        const ENTITY_HANDLE e = yworld_spawn(a, (COMPONENT_VALUE[]){{a_health, &value}, {a_position, 0}}, 1 + i % 2);
        expect_to_be_true(memcmp(yworld_get(a, e, a_health), &value, sizeof(value)) == 0);
    }

    // Wrong ones are refused, with an error in the log.
    expect_to_be_true(yworld_component_register(a, &(COMPONENT_DESC){.size = 4, .alignment = 4}) == COMPONENT_ID_INVALID);
    expect_to_be_true(yworld_component_register(a, &(COMPONENT_DESC){.name = "a", .size = 4, .alignment = 3}) == COMPONENT_ID_INVALID);
    expect_to_be_true(yworld_component_register(a, &(COMPONENT_DESC){.name = "a", .size = 6, .alignment = 4}) == COMPONENT_ID_INVALID);
    expect_to_be_true(yworld_component_register(a, &(COMPONENT_DESC){.name = "a", .size = 128, .alignment = 128}) == COMPONENT_ID_INVALID);
    expect_to_be_true(yworld_component_register(a, &(COMPONENT_DESC){.name = "a", .size = 4, .alignment = 4, .flags = COMP_FLAG_SPARSE_TAG}) == COMPONENT_ID_INVALID);
    expect_to_be_true(yworld_component_register(a, &(COMPONENT_DESC){.name = "POSITION"}) == COMPONENT_ID_INVALID);

    // As many as fit, and one more.
    for (u32 i = yworld_component_count(b); i < YWORLD_MAX_COMPONENTS; ++i) {
        char tag[] = {'t', (char)('a' + i / 16), (char)('a' + i % 16), 0};
        const COMPONENT_ID id = yworld_component_register(b, &(COMPONENT_DESC){.name = tag, .flags = i % 2 ? COMP_FLAG_SPARSE_TAG : 0});
        expect_should_be(i + 1, id);
    }
    expect_to_be_true(yworld_component_register(b, &COMPONENT_DESC_TAG(ONE_TOO_MANY)) == COMPONENT_ID_INVALID);
    const ENTITY_HANDLE last = yworld_spawn(b, 0, 0);
    for (COMPONENT_ID id = 1; id <= YWORLD_MAX_COMPONENTS; ++id) expect_to_be_true(yworld_add(b, last, id, 0));
    for (COMPONENT_ID id = 1; id <= YWORLD_MAX_COMPONENTS; ++id) expect_to_be_true(yworld_has(b, last, id));
    yworld_destroy(a);
    yworld_destroy(b);
    expect_should_be(0, memory[0].blocks);
    expect_should_be(0, memory[1].blocks);
    return true;
}

typedef struct GAME_WORLD {
    YWORLD* world;
    COMPONENT_ID position, velocity, health, dirty;
} GAME_WORLD;

static b8 game_create(GAME_WORLD* game, ALLOCATOR allocator) {
    game->world = yworld_create(&(YWORLD_CONFIG){.allocator = allocator});
    if (!game->world) return false;
    game->position = yworld_component_register(game->world, &COMPONENT_DESC_OF(POSITION));
    game->velocity = yworld_component_register(game->world, &COMPONENT_DESC_OF(VELOCITY));
    game->health = yworld_component_register(game->world, &COMPONENT_DESC_OF(HEALTH));
    game->dirty = yworld_component_register(game->world, &COMPONENT_DESC_SPARSE_TAG(DIRTY));
    return game->position && game->velocity && game->health && game->dirty;
}

// A tick with everything a game does: entities come and go, and components change. False if something failed.
static b8 game_tick(GAME_WORLD* game, u32 tick) {
    YWORLD* world = game->world;
    b8 ok = true;
    YQUERY query = yquery_begin(world, &(YQUERY_DESC){.with = {game->position, game->velocity}});
    while (yquery_next(&query)) {
        POSITION* positions = yquery_column(&query, game->position);
        for (u32 i = 0; i < query.count; ++i) {
            positions[i].x += 1;
            if ((query.entities[i].index + tick) % 5 == 0) ok &= yworld_remove(world, query.entities[i], game->velocity);
            if ((query.entities[i].index + tick) % 7 == 0) ok &= yworld_add(world, query.entities[i], game->dirty, 0);
        }
    }
    query = yquery_begin(world, &(YQUERY_DESC){.with = {game->position}, .without = {game->velocity}});
    while (yquery_next(&query)) {
        for (u32 i = 0; i < query.count; ++i) ok &= yworld_cmd_add(world, query.entities[i], game->velocity, &(VELOCITY){1, 1, 1});
    }
    ok &= yworld_flush(world);
    query = yquery_begin(world, &(YQUERY_DESC){.with = {game->dirty}});
    while (yquery_next(&query)) {
        for (u32 i = 0; i < query.count; ++i) {
            ok &= yworld_despawn(world, query.entities[i]);
            ok &= entity_handle_is_valid(yworld_spawn(world, (COMPONENT_VALUE[]){{game->position, 0}, {game->velocity, 0}, {game->health, &(HEALTH){tick}}}, 2 + tick % 2));
        }
    }
    return ok;
}

static b8 game_fill(GAME_WORLD* game, u32 count) {
    for (u32 i = 0; i < count; ++i) {
        if (!entity_handle_is_valid(yworld_spawn(game->world, (COMPONENT_VALUE[]){{game->position, 0}, {game->velocity, 0}}, 2))) return false;
    }
    return true;
}

static u8 yworld_steady_and_separate(void) {
    // Two worlds, each in a heap of its own.
    YHEAP heaps[2];
    GAME_WORLD games[2];
    for (u32 i = 0; i < 2; ++i) {
        expect_to_be_true(yheap_create(&(YHEAP_CONFIG){.name = i ? "second world" : "first world", .initial_size = MEBIBYTES(4)}, &heaps[i]));
        expect_to_be_true(game_create(&games[i], allocator_yheap(&heaps[i], 0)));
        expect_to_be_true(game_fill(&games[i], 5000));
    }
    for (u32 tick = 0; tick < 40; ++tick) expect_to_be_true(game_tick(&games[0], tick) && game_tick(&games[1], tick + 1));
    // From now on nothing may be allocated.
    YWORLD_STATS before, after;
    yworld_stats(games[0].world, &before);
    yheap_lock(&heaps[0], true);
    for (u32 tick = 40; tick < 200; ++tick) expect_to_be_true(game_tick(&games[0], tick));
    yheap_lock(&heaps[0], false);
    yworld_stats(games[0].world, &after);
    expect_should_be(before.allocation_count, after.allocation_count);
    expect_should_be(5000, after.entity_count);
    expect_to_be_true(after.archetype_moves > before.archetype_moves);

    YHEAP_STATS stats;
    yworld_destroy(games[0].world);
    yheap_stats(&heaps[0], &stats);
    expect_should_be(0, stats.used);
    expect_should_be(0, stats.alloc_count);
    expect_to_be_true(yheap_check(&heaps[0]));
    yheap_destroy(&heaps[0]);
    // The other one goes on.
    expect_to_be_true(game_tick(&games[1], 3));
    expect_should_be(5000, query_count(games[1].world, (YQUERY_DESC){.with = {games[1].position}}));
    expect_to_be_true(yheap_check(&heaps[1]));
    yworld_destroy(games[1].world);
    yheap_stats(&heaps[1], &stats);
    expect_should_be(0, stats.alloc_count);
    yheap_destroy(&heaps[1]);

    // In an arena, which can't free single blocks: forgetting the world and rewinding is enough.
    LINEAR_ALLOCATOR arena;
    linear_allocator_create_growable(MEBIBYTES(1), MEBIBYTES(1), &arena);
    for (u32 level = 0; level < 3; ++level) {
        GAME_WORLD game;
        expect_to_be_true(game_create(&game, allocator_linear(&arena)));
        expect_to_be_true(game_fill(&game, 5000));
        for (u32 tick = 0; tick < 40; ++tick) expect_to_be_true(game_tick(&game, tick));
        const u64 used = linear_allocator_allocated(&arena);
        for (u32 tick = 40; tick < 100; ++tick) expect_to_be_true(game_tick(&game, tick));
        expect_should_be(used, linear_allocator_allocated(&arena));
        linear_allocator_free_all(&arena);
    }
    linear_allocator_destroy(&arena);
    return true;
}

static u8 yworld_out_of_memory(void) {
    // Every single allocation fails once. The world stays usable, and nothing leaks.
    static OWNERS owners;
    b8 is_done = false;
    for (i32 fail_after = 0; !is_done; ++fail_after) {
        expect_to_be_true(fail_after < 1000);
        memset(&owners, 0, sizeof(owners));
        TEST_MEMORY memory;
        const ALLOCATOR allocator = test_allocator(&memory);
        memory.fail_after = fail_after;
        GAME_WORLD game = {0};
        const b8 is_created = game_create(&game, allocator);
        if (game.world && is_created) {
            const COMPONENT_ID owner = yworld_component_register(game.world, &COMPONENT_DESC_OF(OWNER, .init = owner_init, .drop = owner_drop, .user_data = &owners));
            b8 ok = owner && game_fill(&game, 1500);
            for (u32 tick = 0; tick < 3; ++tick) ok &= game_tick(&game, tick);
            for (u32 i = 0; i < 100 && owner; ++i) {
                const OWNER made = {owner_make(&owners)};
                const COMPONENT_VALUE values[] = {{owner, &made}, {game.position, 0}};
                ENTITY_HANDLE entity = i % 2 ? yworld_spawn(game.world, values, 1 + i % 3 / 2) : yworld_cmd_spawn(game.world, values, 1 + i % 3 / 2);
                if (!entity_handle_is_valid(entity)) {
                    owner_free(&owners, made.id);  // It still belongs to us.
                    ok = false;
                } else if (i % 3 == 0) {
                    ok &= yworld_remove(game.world, entity, owner);
                }
            }
            ok &= yworld_flush(game.world);
            // With memory again, it works as before.
            const b8 failed = memory.fail_after == 0;
            memory.fail_after = -1;
            expect_to_be_true(ok || failed);
            expect_to_be_true(game_tick(&game, 1));
            YWORLD_STATS stats;
            yworld_stats(game.world, &stats);
            expect_should_be(stats.entity_count, query_count(game.world, (YQUERY_DESC){0}));
            expect_should_be(owners.alive, owner ? query_count(game.world, (YQUERY_DESC){.with = {owner}}) : 0);
            is_done = !failed;
        }
        yworld_destroy(game.world);
        expect_should_be(0, owners.alive);
        expect_should_be(0, owners.errors);
        expect_should_be(0, memory.blocks);
    }
    return true;
}

// A spawn that waits is recorded with all its components, or not at all.
static u8 yworld_spawn_whole(void) {
    static OWNERS owners;
    static HUGE_COMPONENT large;
    memset(&owners, 0, sizeof(owners));
    TEST_MEMORY memory;
    YWORLD* world = yworld_create(&(YWORLD_CONFIG){.allocator = test_allocator(&memory)});
    const COMPONENT_ID owner = yworld_component_register(world, &COMPONENT_DESC_OF(OWNER, .init = owner_init, .drop = owner_drop, .user_data = &owners));
    const COMPONENT_ID huge = yworld_component_register(world, &COMPONENT_DESC_OF(HUGE_COMPONENT));
    for (u32 round = 0; round < 3; ++round) {
        const OWNER made = {owner_make(&owners)};
        const COMPONENT_VALUE values[] = {{owner, &made}, {huge, &large}};
        if (round) expect_to_be_true(entity_handle_is_valid(yworld_cmd_spawn(world, &(COMPONENT_VALUE){owner, 0}, 1)));
        // The first component still fits, the second one needs another block.
        memory.fail_after = round ? 0 : 1;
        expect_to_be_false(entity_handle_is_valid(yworld_cmd_spawn(world, values, 2)));
        memory.fail_after = -1;
        owner_free(&owners, made.id);  // It still belongs to us.
        expect_to_be_true(yworld_flush(world));
        expect_should_be(round, query_count(world, (YQUERY_DESC){.with = {owner}}));
        expect_should_be(round, owners.alive);
        expect_should_be(0, owners.errors);
    }
    YWORLD_STATS stats;
    yworld_stats(world, &stats);
    expect_should_be(0, stats.skipped_command_count);
    yworld_destroy(world);
    expect_should_be(0, owners.alive);
    expect_should_be(0, memory.blocks);
    return true;
}

void yworld_register_tests(void) {
    test_manager_register_test(yworld_spawn_whole, "World: a spawn that waits is recorded as a whole or not at all");
    test_manager_register_test(yworld_handles, "World: handles of entities that are gone never reach new ones");
    test_manager_register_test(yworld_transitions, "World: components keep their values and alignment when others are added and removed");
    test_manager_register_test(yworld_large_components, "World: components larger than a chunk");
    test_manager_register_test(yworld_queries, "World: queries with several components");
    test_manager_register_test(yworld_sparse_tags, "World: sparse tags move nothing");
    test_manager_register_test(yworld_changes_in_queries, "World: changes in a query wait until it ends");
    test_manager_register_test(yworld_command_order, "World: waiting changes are applied in order");
    test_manager_register_test(yworld_random_changes, "World: random changes, the same in two worlds");
    test_manager_register_test(yworld_callbacks, "World: init and drop can spawn and despawn");
    test_manager_register_test(yworld_component_identity, "World: component types are found by name, also after a reload");
    test_manager_register_test(yworld_steady_and_separate, "World: nothing is allocated in steady use, nothing stays after destroying");
    test_manager_register_test(yworld_out_of_memory, "World: running out of memory loses nothing else");
}
