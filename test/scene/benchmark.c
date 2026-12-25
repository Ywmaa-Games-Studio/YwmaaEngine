// What a world with 100,000 entities costs: zig build scene-benchmark. The numbers are in docs/scenes-history.md; run
// it with nothing else running. Each number is the median of several rounds, for one thread.
#include "../memory/platform.h"
#include "engine_mock.h"

#include <core/ymemory.h>
#include <memory/yheap.h>
#include <scene/scene_tree.h>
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

// ---- Scene trees ----

typedef enum MOVED {
    MOVED_ALL,
    MOVED_ONE_PERCENT,
    MOVED_NONE,
    MOVED_COUNT,
} MOVED;

static const char* moved_names[MOVED_COUNT] = {"all", "1%", "none"};

static f64 median_of(f64* values) {
    qsort(values, ROUNDS, sizeof(f64), compare);
    return values[ROUNDS / 2];
}

static void moved_mark(SCENE_TREE* tree, MOVED moved) {
    if (moved == MOVED_ALL) {
        YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->transform}});
        while (yquery_next(&query)) yquery_tag_add(&query, tree->dirty);
    } else if (moved == MOVED_ONE_PERCENT) {
        for (u32 i = 0; i < COUNT / 100; ++i) yworld_add(tree->world, entities[order[i]], tree->dirty, 0);
    }
}

// scene_tree_update with 100,000 entities: roots, or groups of 10 on 3 levels. Drawn by something that only takes the calls.
static void scene_tree_measure(b8 has_parents, MOCK_RENDER_SCENE* scene) {
    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = scene});
    static f64 measured[MOVED_COUNT][ROUNDS];
    const MESH_INSTANCE_COMP mesh = {.mesh = SCENE_BOX_MESH};
    const COMPONENT_VALUE values[] = {{tree->transform, 0}, {tree->world_transform, 0}, {tree->mesh_instance, &mesh}, {tree->hierarchy, 0}};
    for (u32 i = 0; i < COUNT; ++i) entities[i] = yworld_spawn(tree->world, values, has_parents ? 4 : 3);
    if (has_parents) {
        const f64 start = now();
        for (u32 i = 0; i < COUNT; ++i) {
            const u32 place = i % 10;  // 0, then its children 1 to 3, then two of each of those.
            if (place) scene_tree_parent_set(tree, entities[i], entities[i - place + (place < 4 ? 0 : (place - 4) / 2 + 1)]);
        }
        if (!scene) printf("| give an entity a parent | %.3f ms | %.1f ns |\n", (now() - start) / 1e6, (now() - start) / (COUNT * 0.9));
    }
    const f64 start = now();
    scene_tree_update(tree);
    const f64 first = now() - start;
    YWORLD_STATS before, after;
    for (u32 round = 0; round < ROUNDS + 1; ++round) {
        for (u32 moved = 0; moved < MOVED_COUNT; ++moved) {
            moved_mark(tree, moved);
            const u64 calls = scene ? scene->calls : 0;
            const f64 update_start = now();
            scene_tree_update(tree);
            if (round) measured[moved][round - 1] = now() - update_start;
            if (scene && moved == MOVED_NONE && scene->calls != calls) printf("There were calls although nothing moved.\n");
        }
        if (round == 0) yworld_stats(tree->world, &before);
    }
    yworld_stats(tree->world, &after);
    const char* shape = has_parents ? "groups of 10" : "no parents";
    const char* drawn = scene ? "with calls" : "nothing drawn";
    for (u32 moved = 0; moved < MOVED_COUNT; ++moved) {
        printf("| %s, %s: %s | %.3f ms | %.1f ns |\n", shape, drawn, moved_names[moved], median_of(measured[moved]) / 1e6, median_of(measured[moved]) / COUNT);
    }
    printf("| %s, %s: the first update | %.3f ms | %.1f ns |\n", shape, drawn, first / 1e6, first / COUNT);
    if (after.allocation_count != before.allocation_count) printf("There were allocations after the first round.\n");
    scene_tree_destroy(tree);
}

int main(void) {
    if (!memory_system_init((MEMORY_SYSTEM_CONFIG){0}) || !yname_system_init()) return 1;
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

    printf("\nscene_tree_update, by how many entities moved\n\n| | Time | Per entity |\n|---|---|---|\n");
    for (u32 has_parents = 0; has_parents < 2; ++has_parents) {
        scene_tree_measure(has_parents, 0);
        MOCK_RENDER_SCENE* scene = mock_render_scene_create(true);
        scene_tree_measure(has_parents, scene);
        if (scene->instance_count || scene->errors) printf("Something stayed in the RENDER_SCENE.\n");
        mock_render_scene_destroy(scene);
    }
    yname_system_shutdown();
    memory_system_shutdown(0);
    return 0;
}
