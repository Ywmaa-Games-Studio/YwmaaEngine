// What a world with 100,000 entities costs: zig build scene-benchmark. The numbers are in docs/scenes-history.md; run
// it with nothing else running. Each number is the median of several rounds, for one thread.
#include "../memory/platform.h"
#include "engine_mock.h"

#include <core/ymemory.h>
#include <io/filesystem.h>
#include <memory/yheap.h>
#include <platform/platform.h>
#include <scene/scene_file.h>
#include <scene/scene_undo.h>
#include <scene/scene_tree.h>
#include <scene/yworld_internal.h>
#include <scene/yworld_jobs.h>
#include <systems/job_system.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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

// 100,000 entities in groups of 10, each with a name, a Transform and a mesh.
static void scene_file_measure(void) {
    const u32 rounds = 5;
    f64 written[5], read[5];
    u64 length = 0;
    SCENE_TREE* tree = scene_tree_create(0);
    const ENTITY_HANDLE root = yworld_spawn(tree->world, 0, 0);
    ENTITY_HANDLE group = root;
    for (u32 i = 0; i < COUNT; ++i) {
        TRANSFORM_COMP place = TRANSFORM_COMP_DEFAULT;
        place.position = (Vector3){{{(f32)i * 0.37f, 1.0f, (f32)i * -0.11f}}};
        const ENTITY_HANDLE entity = yworld_spawn(tree->world, (COMPONENT_VALUE[]){
            {tree->transform, &place}, {tree->name, &(NAME_COMP){yname_create("house")}}, {tree->mesh_instance, &(MESH_INSTANCE_COMP){.mesh = {i % 200 + 1, 7}}}}, 3);
        scene_tree_parent_set(tree, entity, i % 10 ? group : root);
        if (i % 10 == 0) group = entity;
    }
    yfree(scene_file_write(tree, root, 0));  // Makes the IDs.
    for (u32 round = 0; round < rounds; ++round) {
        f64 start = now();
        char* text = scene_file_write(tree, root, &length);
        written[round] = now() - start;
        SCENE_TREE* other = scene_tree_create(0);
        start = now();
        if (!entity_handle_is_valid(scene_file_read(other, text, length, "benchmark", ENTITY_HANDLE_INVALID))) printf("The scene could not be read.\n");
        read[round] = now() - start;
        scene_tree_destroy(other);
        yfree(text);
    }
    scene_tree_destroy(tree);
    qsort(written, rounds, sizeof(f64), compare);
    qsort(read, rounds, sizeof(f64), compare);
    printf("\nA scene as text, %.1f MiB: write %.1f ms (%.0f ns per entity), read %.1f ms (%.0f ns per entity)\n", (f64)length / (1024 * 1024),
        written[rounds / 2] / 1e6, written[rounds / 2] / COUNT, read[rounds / 2] / 1e6, read[rounds / 2] / COUNT);
}

// 10,000 copies of a scene with 5 entities, such as enemies or houses.
static void scene_copies_measure(void) {
    static const char* path = ".zig-cache/benchmark_copy.y_scene";
    static const char* text = "!version = 1\nid = \"9b2a4c10-7e31-4f8a-9c12-3d4e5f607182\"\n\n[entity id=\"1\" name=\"house\"]\nTransform = {}\n"
        "\n[entity id=\"2\" name=\"door\" parent=\"1\"]\nTransform = { position = [1.0, 0.0, 0.0] }\n\n[entity id=\"3\" name=\"lamp\" parent=\"1\"]\nPointLight = { range = 5.0 }\nTransform = {}\n"
        "\n[entity id=\"4\" name=\"roof\" parent=\"1\"]\nTransform = {}\n\n[entity id=\"5\" name=\"smoke\" parent=\"4\"]\nTransform = {}\n";
    enum { COPIES = 10000, COPY_ROUNDS = 5 };
    f64 spawned[COPY_ROUNDS], written[COPY_ROUNDS], read[COPY_ROUNDS];
    u64 length = 0;
    filesystem_write_file(path, text, strlen(text));
    for (u32 round = 0; round < COPY_ROUNDS; ++round) {
        SCENE_TREE* tree = scene_tree_create(0);
        const ENTITY_HANDLE root = yworld_spawn(tree->world, 0, 0);
        f64 start = now();
        for (u32 i = 0; i < COPIES; ++i) {
            const ENTITY_HANDLE copy = scene_file_load(tree, path, root);
            yworld_property_set(tree->world, copy, tree->transform, yname_hash("position"), &(Vector3){{{(f32)i, 0, 0}}});
        }
        spawned[round] = now() - start;
        yfree(scene_file_write(tree, root, 0));  // Makes the IDs.
        start = now();
        char* level = scene_file_write(tree, root, &length);
        written[round] = now() - start;
        SCENE_TREE* other = scene_tree_create(0);
        start = now();
        scene_file_read(other, level, length, "benchmark", ENTITY_HANDLE_INVALID);
        read[round] = now() - start;
        scene_tree_destroy(other);
        yfree(level);
        scene_tree_destroy(tree);
    }
    filesystem_remove(path);
    qsort(spawned, COPY_ROUNDS, sizeof(f64), compare);
    qsort(written, COPY_ROUNDS, sizeof(f64), compare);
    qsort(read, COPY_ROUNDS, sizeof(f64), compare);
    printf("10,000 copies of a scene with 5 entities: load each %.0f ns; a level with them, %.1f MiB: write %.1f ms (%.0f ns per copy), read %.1f ms (%.0f ns per copy)\n",
        spawned[2] / COPIES, (f64)length / (1024 * 1024), written[2] / 1e6, written[2] / COPIES, read[2] / 1e6, read[2] / COPIES);
}

// 10,000 selected entities: dragging them, removing them, and going back.
static void undo_measure(void) {
    enum { SELECTED = 10000, FRAMES = 20 };
    enum { DRAG, WATCH, UNDO_MOVE, REMOVE_ALL, UNDO_REMOVE, REDO_REMOVE, UNDO_COUNT };
    static const char* const what[UNDO_COUNT] = {"dragged, per frame", "watched, for a whole group", "undo moving", "remove", "undo removing", "redo removing"};
    static f64 measured[UNDO_COUNT][ROUNDS];
    SCENE_TREE* tree = scene_tree_create(0);
    YUNDO* journal = yundo_create(0);
    SCENE_UNDO* undo = scene_undo_create(tree, journal);
    const ENTITY_HANDLE root = yworld_spawn(tree->world, 0, 0);
    ENTITY_HANDLE* selected = yallocate_aligned(sizeof(ENTITY_HANDLE) * SELECTED, 8, MEMORY_TAG_SCENE);
    for (u32 i = 0; i < SELECTED; ++i) {
        selected[i] = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->transform, 0}, {tree->point_light, 0}}, 2);
        scene_tree_parent_set(tree, selected[i], root);
    }
    const yname position = yname_hash("position");
    u64 move_bytes = 0, remove_bytes = 0;
    for (u32 round = 0; round < ROUNDS; ++round) {
        yundo_clear(journal);
        yundo_group_begin(journal, 0);
        f64 start = now();
        for (u32 frame = 1; frame <= FRAMES; ++frame) {
            for (u32 i = 0; i < SELECTED; ++i) scene_undo_property_set(undo, selected[i], tree->transform, position, &(Vector3){.x = (f32)frame, .y = (f32)round});
        }
        measured[DRAG][round] = (now() - start) / FRAMES;
        yundo_group_end(journal);
        move_bytes = yundo_bytes(journal);
        start = now();
        yundo_undo(journal);
        measured[UNDO_MOVE][round] = now() - start;
        start = now();
        yundo_group_begin(journal, 0);
        for (u32 i = 0; i < SELECTED; ++i) scene_undo_watch(undo, selected[i]);
        for (u32 i = 0; i < SELECTED; ++i) ((TRANSFORM_COMP*)yworld_get(tree->world, selected[i], tree->transform))->position.z += 1;
        yundo_group_end(journal);
        measured[WATCH][round] = now() - start;
        // All of them are below one entity.
        const ENTITY_HANDLE parent = ((const HIERARCHY_COMP*)yworld_get(tree->world, selected[0], tree->hierarchy))->parent;
        start = now();
        scene_undo_despawn(undo, parent);
        measured[REMOVE_ALL][round] = now() - start;
        start = now();
        yundo_undo(journal);
        measured[UNDO_REMOVE][round] = now() - start;
        start = now();
        yundo_redo(journal);
        measured[REDO_REMOVE][round] = now() - start;
        remove_bytes = yundo_bytes(journal) - move_bytes;
        yundo_undo(journal);
        for (u32 i = 0; i < SELECTED; ++i) selected[i] = scene_undo_entity_now(undo, selected[i]);
    }
    printf("\nUndo for 10,000 entities with a Transform and a PointLight: moving keeps %llu bytes for each, removing %llu\n\n| | Time | Per entity |\n|---|---|---|\n",
        (unsigned long long)(move_bytes / SELECTED), (unsigned long long)(remove_bytes / SELECTED));
    for (u32 i = 0; i < UNDO_COUNT; ++i) printf("| %s | %.3f ms | %.0f ns |\n", what[i], median_of(measured[i]) / 1e6, median_of(measured[i]) / SELECTED);
    yfree(selected);
    scene_tree_destroy(tree);
    yundo_destroy(journal);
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

// ---- Parallel scaling benchmark (1 thread vs N threads, 100,000 entities) ----

typedef struct PAR_MOVE_CTX {
    COMPONENT_ID position;
    COMPONENT_ID velocity;
    COMPONENT_ID selected;
    COMPONENT_ID extra;
    u32 tick;
    b8 with_cmds;
} PAR_MOVE_CTX;

static void par_move_chunk(YQUERY_CHUNK* chunk, void* user_data) {
    const PAR_MOVE_CTX* ctx = user_data;
    POSITION* restrict positions = yquery_chunk_column_write(chunk, ctx->position);
    const VELOCITY* restrict velocities = yquery_chunk_column_read(chunk, ctx->velocity);
    for (u32 i = 0; i < chunk->count; ++i) {
        positions[i].x += velocities[i].x * 0.016f;
        positions[i].y += velocities[i].y * 0.016f;
        positions[i].z += velocities[i].z * 0.016f;
    }
    if (ctx->with_cmds) {
        for (u32 i = 0; i < chunk->count; ++i) {
            const u32 idx = chunk->entities[i].index;
            if (((idx + ctx->tick) & 15U) == 0U) yworld_add(chunk->world, chunk->entities[i], ctx->selected, 0);
            else if (((idx + ctx->tick) & 31U) == 1U) yworld_remove(chunk->world, chunk->entities[i], ctx->selected);
            if (i == 0 && chunk->chunk_index < 16U) {
                const ENTITY_HANDLE e = chunk->entities[0];
                if (yworld_has(chunk->world, e, ctx->extra)) {
                    yworld_cmd_remove(chunk->world, e, ctx->extra);
                } else {
                    const BURNING b = {(f32)ctx->tick};
                    yworld_cmd_add(chunk->world, e, ctx->extra, &b);
                }
            }
        }
    }
}

static void bench_fnv(u64* h, const void* data, u64 size) {
    const u8* b = data;
    u64 v = *h;
    for (u64 i = 0; i < size; ++i) {
        v ^= (u64)b[i];
        v *= 0x100000001B3ULL;
    }
    *h = v;
}

static u64 bench_world_checksum(YWORLD* world, COMPONENT_ID position) {
    u64 hash = 0xCBF29CE484222325ULL;
    const ECS_STORAGE* storage = yworld_storage(world);
    for (u32 a = 0; a < storage->archetype_count; ++a) {
        const ECS_ARCHETYPE* arch = storage->archetypes[a];
        const ECS_COLUMN* col = ecs_column(arch, position);
        if (!col) continue;
        for (u32 r = 0; r < arch->entity_count; ++r) {
            const u32 c = r / arch->chunk_capacity;
            const u32 row = r % arch->chunk_capacity;
            bench_fnv(&hash, arch->chunks[c] + col->offset + (size_t)row * col->size, col->size);
        }
    }
    const u32 words = (storage->slot_count + 63U) / 64U;
    for (u32 t = 0; t < storage->tag_count; ++t) {
        const COMPONENT_ID id = storage->tag_ids[t];
        for (u32 w = 0; w < words; ++w) bench_fnv(&hash, &storage->tags[id].bits[w], sizeof(u64));
    }
    return hash;
}

static u64 bench_tree_checksum(SCENE_TREE* tree) {
    u64 hash = 0xCBF29CE484222325ULL;
    const ECS_STORAGE* storage = yworld_storage(tree->world);
    for (u32 i = 0; i < storage->slot_count; ++i) {
        const ECS_SLOT* slot = ecs_slot_at(storage, i);
        if (slot->state != ECS_SLOT_ALIVE) continue;
        const WORLD_TRANSFORM_COMP* wt = yworld_get(tree->world, (ENTITY_HANDLE){i, slot->generation}, tree->world_transform);
        if (wt) bench_fnv(&hash, wt->matrix.data, sizeof(wt->matrix.data));
    }
    return hash;
}

static void* bench_jobs_start(u8 frame_workers, b8 single_threaded) {
    JOB_SYSTEM_CONFIG cfg = {.frame_worker_count = frame_workers, .io_worker_count = 1, .single_threaded = single_threaded};
    u64 mem_req = 0;
    if (!job_system_init(&mem_req, 0, &cfg)) return 0;
    void* state = yallocate_aligned(mem_req, 64, MEMORY_TAG_ENGINE);
    if (!state || !job_system_init(&mem_req, state, &cfg)) {
        yfree(state);
        return 0;
    }
    return state;
}

static void bench_parallel_scaling(void) {
    const i32 cpus = platform_get_processor_count();
    u8 workers = (cpus > 1) ? (u8)(cpus - 1) : 1;
    if (workers > 8) workers = 8;

    enum { P_CASES = 5 };
    static const char* case_names[P_CASES] = {
        "yworld_query_parallel: position += velocity * dt",
        "yworld_query_parallel: without 5% sparse tag",
        "yworld_query_parallel: move + sparse tags + yworld_cmd_* + flush",
        "scene_tree_update: no parents, all move",
        "scene_tree_update: groups of 10, all move",
    };
    f64 medians[2][P_CASES] = {0};
    u64 checksums[2][P_CASES] = {0};
    u64 alloc_deltas[2][P_CASES] = {0};

    for (u32 mode = 0; mode < 2; ++mode) {
        void* job_state = bench_jobs_start(mode ? workers : 0, mode == 0);
        if (!job_state) return;

        // ECS parallel cases.
        {
            YHEAP heap;
            yheap_create(&(YHEAP_CONFIG){.name = "pbench", .initial_size = MEBIBYTES(32)}, &heap);
            YWORLD* world = yworld_create(&(YWORLD_CONFIG){.allocator = allocator_yheap(&heap, 0)});
            const COMPONENT_ID pos = yworld_component_register(world, &COMPONENT_DESC_OF(POSITION));
            const COMPONENT_ID vel = yworld_component_register(world, &COMPONENT_DESC_OF(VELOCITY));
            const COMPONENT_ID hp = yworld_component_register(world, &COMPONENT_DESC_OF(HEALTH));
            const COMPONENT_ID burn = yworld_component_register(world, &COMPONENT_DESC_OF(BURNING));
            const COMPONENT_ID sel = yworld_component_register(world, &COMPONENT_DESC_SPARSE_TAG(SELECTED));
            const POSITION p = {1, 2, 3};
            const VELOCITY v = {1, 1, 1};
            const HEALTH h = {100, 100};
            for (u32 i = 0; i < COUNT; ++i) {
                entities[i] = yworld_spawn(world, (COMPONENT_VALUE[]){{pos, &p}, {vel, &v}, {hp, &h}}, 3);
            }
            for (u32 i = 0; i < SELECTED_COUNT; ++i) yworld_add(world, entities[order[i]], sel, 0);

            for (u32 c = 0; c < 3; ++c) {
                static f64 samples[ROUNDS];
                YWORLD_STATS before, after;
                PAR_MOVE_CTX ctx = {.position = pos, .velocity = vel, .selected = sel, .extra = burn, .with_cmds = (c == 2)};
                for (i32 r = -16; r < ROUNDS; ++r) {
                    if (r == 0) {
                        yworld_stats(world, &before);
                    }
                    ctx.tick = (u32)(r + 16);
                    const f64 t0 = now();
                    yworld_query_parallel(world, &(YQUERY_PARALLEL_DESC){
                        .query = {.with = {pos, vel}, .without = {c == 1 ? sel : 0}},
                        .reads = {vel},
                        .writes = {pos},
                    }, par_move_chunk, &ctx);
                    if (c == 2) yworld_flush(world);
                    const f64 elapsed = now() - t0;
                    if (r >= 0) samples[r] = elapsed;
                }
                yworld_stats(world, &after);
                medians[mode][c] = median_of(samples);
                checksums[mode][c] = bench_world_checksum(world, pos);
                alloc_deltas[mode][c] = after.allocation_count - before.allocation_count;
            }
            yworld_destroy(world);
            yheap_destroy(&heap);
        }

        // Parallel scene_tree_update cases (headless, no RENDER_SCENE).
        for (u32 has_parents = 0; has_parents < 2; ++has_parents) {
            YHEAP heap;
            yheap_create(&(YHEAP_CONFIG){.name = "ptree", .initial_size = MEBIBYTES(48)}, &heap);
            SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.allocator = allocator_yheap(&heap, 0)});
            const COMPONENT_VALUE vals[] = {{tree->transform, 0}, {tree->world_transform, 0}, {tree->hierarchy, 0}};
            for (u32 i = 0; i < COUNT; ++i) entities[i] = yworld_spawn(tree->world, vals, has_parents ? 3 : 2);
            if (has_parents) {
                for (u32 i = 0; i < COUNT; ++i) {
                    const u32 place = i % 10;
                    if (place) scene_tree_parent_set(tree, entities[i], entities[i - place + (place < 4 ? 0 : (place - 4) / 2 + 1)]);
                }
            }
            scene_tree_update(tree);
            static f64 samples[ROUNDS];
            YWORLD_STATS before, after;
            for (i32 r = -2; r < ROUNDS; ++r) {
                moved_mark(tree, MOVED_ALL);
                if (r == 0) yworld_stats(tree->world, &before);
                const f64 t0 = now();
                scene_tree_update(tree);
                const f64 elapsed = now() - t0;
                if (r >= 0) samples[r] = elapsed;
            }
            yworld_stats(tree->world, &after);
            const u32 c = 3 + has_parents;
            medians[mode][c] = median_of(samples);
            checksums[mode][c] = bench_tree_checksum(tree);
            alloc_deltas[mode][c] = after.allocation_count - before.allocation_count;
            scene_tree_destroy(tree);
            yheap_destroy(&heap);
        }

        job_system_shutdown(job_state);
        yfree(job_state);
    }

    printf("\nParallel scaling (%u entities, median of %u rounds, 1 thread vs %u workers)\n\n", COUNT, ROUNDS, workers);
    printf("| Case | 1 thread | %u workers | Speedup | Checksum | Steady allocs |\n|---|---:|---:|---:|---|---:|\n", workers);
    for (u32 c = 0; c < P_CASES; ++c) {
        const f64 t1 = medians[0][c] / 1e6;
        const f64 tn = medians[1][c] / 1e6;
        const b8 match = checksums[0][c] == checksums[1][c];
        printf("| %s | %.3f ms | %.3f ms | %.2fx | %s | %llu |\n",
               case_names[c], t1, tn, tn > 0.0 ? t1 / tn : 0.0, match ? "MATCH" : "MISMATCH",
               alloc_deltas[0][c] + alloc_deltas[1][c]);
    }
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
    scene_file_measure();
    scene_copies_measure();
    undo_measure();
    bench_parallel_scaling();
    yname_system_shutdown();
    memory_system_shutdown(0);
    return 0;
}
