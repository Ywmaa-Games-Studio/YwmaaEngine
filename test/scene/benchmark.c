// What a world with 100,000 entities costs: zig build scene-benchmark. The numbers are in docs/scenes-history.md; run
// it with nothing else running. Each number is the median of several rounds, for one thread.
#include "../memory/platform.h"

#include <core/ymemory.h>
#include <memory/yheap.h>
#include <scene/yworld.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define COUNT 100000
#define ROUNDS 31
#define SELECTED_COUNT 5000

typedef struct POSITION {
    f32 x, y, z;
} POSITION;
typedef struct VELOCITY {
    f32 x, y, z;
} VELOCITY;
typedef struct HEALTH {
    f32 value, max;
} HEALTH;
typedef struct BURNING {
    f32 seconds;
} BURNING;

typedef enum MEASURE {
    SPAWN,
    SPAWN_WAITING,
    ITERATE,
    ITERATE_WITHOUT_TAG,
    GET,
    ADD,
    REMOVE,
    ADD_WAITING,
    REMOVE_WAITING,
    TAG_ON,
    TAG_OFF,
    TAG_QUERY,
    DESPAWN,
    MEASURE_COUNT,
} MEASURE;

static const char* names[MEASURE_COUNT] = {
    [SPAWN] = "spawn with 3 components",
    [SPAWN_WAITING] = "the same with yworld_cmd_spawn and a flush",
    [ITERATE] = "iterate: position += velocity * dt",
    [ITERATE_WITHOUT_TAG] = "the same, without 5% that have a sparse tag",
    [GET] = "yworld_get in random order",
    [ADD] = "add a component",
    [REMOVE] = "remove a component",
    [ADD_WAITING] = "add in a query",
    [REMOVE_WAITING] = "remove in a query",
    [TAG_ON] = "set a sparse tag",
    [TAG_OFF] = "remove a sparse tag",
    [TAG_QUERY] = "find 5,000 with a sparse tag",
    [DESPAWN] = "despawn in random order",
};
static const u32 counts[MEASURE_COUNT] = {[TAG_QUERY] = SELECTED_COUNT};  // 0: COUNT

static f64 times[MEASURE_COUNT][ROUNDS];
static ENTITY_HANDLE entities[COUNT];
static u32 order[COUNT];
static volatile f32 sink;

static f64 now(void) {
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (f64)time.tv_sec * 1e9 + (f64)time.tv_nsec;
}

static int compare(const void* a, const void* b) {
    const f64 x = *(const f64*)a, y = *(const f64*)b;
    return (x > y) - (x < y);
}

static void move_all(YWORLD* world, COMPONENT_ID position, COMPONENT_ID velocity, COMPONENT_ID without) {
    YQUERY query = yquery_begin(world, &(YQUERY_DESC){.with = {position, velocity}, .without = {without}});
    while (yquery_next(&query)) {
        POSITION* restrict positions = yquery_column(&query, position);
        const VELOCITY* restrict velocities = yquery_column(&query, velocity);
        for (u32 i = 0; i < query.count; ++i) {
            positions[i].x += velocities[i].x * 0.016f;
            positions[i].y += velocities[i].y * 0.016f;
            positions[i].z += velocities[i].z * 0.016f;
        }
    }
}

#define MEASURED(what, ...)                     \
    do {                                        \
        const f64 start = now();                \
        __VA_ARGS__;                            \
        times[what][round] = now() - start;     \
    } while (0)

int main(void) {
    if (!memory_system_init((MEMORY_SYSTEM_CONFIG){0})) return 1;
    YHEAP heap;
    if (!yheap_create(&(YHEAP_CONFIG){.name = "world", .initial_size = MEBIBYTES(32)}, &heap)) return 1;
    YWORLD* world = yworld_create(&(YWORLD_CONFIG){.allocator = allocator_yheap(&heap, 0)});
    const COMPONENT_ID position = yworld_component_register(world, &COMPONENT_DESC_OF(POSITION));
    const COMPONENT_ID velocity = yworld_component_register(world, &COMPONENT_DESC_OF(VELOCITY));
    const COMPONENT_ID health = yworld_component_register(world, &COMPONENT_DESC_OF(HEALTH));
    const COMPONENT_ID burning = yworld_component_register(world, &COMPONENT_DESC_OF(BURNING));
    const COMPONENT_ID selected = yworld_component_register(world, &COMPONENT_DESC_SPARSE_TAG(SELECTED));

    u32 seed = 1;
    for (u32 i = 0; i < COUNT; ++i) order[i] = i;
    for (u32 i = COUNT - 1; i > 0; --i) {
        seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
        const u32 k = seed % (i + 1), swapped = order[i];
        order[i] = order[k];
        order[k] = swapped;
    }

    const POSITION p = {1, 2, 3};
    const VELOCITY v = {1, 1, 1};
    const HEALTH h = {100, 100};
    const BURNING b = {3};
    const COMPONENT_VALUE values[] = {{position, &p}, {velocity, &v}, {health, &h}};
    YWORLD_STATS stats, steady = {0};
    YHEAP_STATS heap_stats;

    // The first round is only to get the memory, and isn't counted.
    for (i32 round = -1; round < ROUNDS; ++round) {
        if (round < 0) {
            for (u32 i = 0; i < COUNT; ++i) entities[i] = yworld_cmd_spawn(world, values, 3);
            yworld_flush(world);
            YQUERY warm = yquery_begin(world, &(YQUERY_DESC){.with = {position}});
            while (yquery_next(&warm)) {
                for (u32 i = 0; i < warm.count; ++i) yworld_add(world, warm.entities[i], burning, &b);
            }
            yheap_stats(&heap, &heap_stats);
            for (u32 i = 0; i < COUNT; ++i) yworld_despawn(world, entities[order[i]]);
            yworld_stats(world, &steady);
            continue;
        }
        MEASURED(SPAWN_WAITING, {
            for (u32 i = 0; i < COUNT; ++i) entities[i] = yworld_cmd_spawn(world, values, 3);
            yworld_flush(world);
        });
        for (u32 i = 0; i < COUNT; ++i) yworld_despawn(world, entities[i]);
        MEASURED(SPAWN, for (u32 i = 0; i < COUNT; ++i) entities[i] = yworld_spawn(world, values, 3));

        MEASURED(ITERATE, move_all(world, position, velocity, 0));
        MEASURED(GET, {
            f32 sum = 0;
            for (u32 i = 0; i < COUNT; ++i) sum += ((POSITION*)yworld_get(world, entities[order[i]], position))->x;
            sink = sum;
        });

        MEASURED(TAG_ON, for (u32 i = 0; i < COUNT; ++i) yworld_add(world, entities[i], selected, 0));
        MEASURED(TAG_OFF, for (u32 i = 0; i < COUNT; ++i) yworld_remove(world, entities[i], selected));
        for (u32 i = 0; i < SELECTED_COUNT; ++i) yworld_add(world, entities[order[i]], selected, 0);
        MEASURED(ITERATE_WITHOUT_TAG, move_all(world, position, velocity, selected));
        MEASURED(TAG_QUERY, {
            f32 sum = 0;
            YQUERY query = yquery_begin(world, &(YQUERY_DESC){.with = {selected, position}});
            while (yquery_next(&query)) {
                const POSITION* positions = yquery_column(&query, position);
                for (u32 i = 0; i < query.count; ++i) sum += positions[i].x;
            }
            sink = sum;
        });
        yworld_tag_clear(world, selected);

        MEASURED(ADD, for (u32 i = 0; i < COUNT; ++i) yworld_add(world, entities[i], burning, &b));
        MEASURED(REMOVE, for (u32 i = 0; i < COUNT; ++i) yworld_remove(world, entities[i], burning));
        MEASURED(ADD_WAITING, {
            YQUERY query = yquery_begin(world, &(YQUERY_DESC){.with = {position}});
            while (yquery_next(&query)) {
                for (u32 i = 0; i < query.count; ++i) yworld_add(world, query.entities[i], burning, &b);
            }
        });
        MEASURED(REMOVE_WAITING, {
            YQUERY query = yquery_begin(world, &(YQUERY_DESC){.with = {burning}});
            while (yquery_next(&query)) {
                for (u32 i = 0; i < query.count; ++i) yworld_remove(world, query.entities[i], burning);
            }
        });
        MEASURED(DESPAWN, for (u32 i = 0; i < COUNT; ++i) yworld_despawn(world, entities[order[i]]));
    }

    printf("%u entities, median of %u rounds\n\n| | Time | Per entity |\n|---|---|---|\n", COUNT, ROUNDS);
    for (u32 i = 0; i < MEASURE_COUNT; ++i) {
        qsort(times[i], ROUNDS, sizeof(f64), compare);
        const f64 median = times[i][ROUNDS / 2];
        printf("| %s | %.3f ms | %.1f ns |\n", names[i], median / 1e6, median / (counts[i] ? counts[i] : COUNT));
    }
    yworld_stats(world, &stats);
    printf("\nAllocations after the first round: %llu. Heap at most: %.2f MiB.\n", stats.allocation_count - steady.allocation_count, (f64)heap_stats.used_peak / (1024 * 1024));
    yworld_destroy(world);
    yheap_destroy(&heap);
    memory_system_shutdown(0);
    return 0;
}
