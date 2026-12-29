#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "threading_determinism_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <core/logger.h>
#include <core/plugin_loader.h>
#include <core/plugin_schedule.h>
#include <core/thread_profiler.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <math/ymath.h>
#include <memory/scratch_arena.h>
#include <physics/yphysics.h>
#include <platform/cpu_topology.h>
#include <platform/platform.h>
#include <renderer/render_extract.h>
#include <scene/builtin_components.h>
#include <scene/scene_tree.h>
#include <scene/yworld.h>
#include <scene/yworld_jobs.h>
#include <systems/animation_system.h>
#include <systems/job_system.h>

#include <stdio.h>
#include <string.h>

#ifndef YPHYSICS_NONE
#include <physics_jolt_plugin_main.h>
#endif

#if !defined(YMEMORY_NO_THREADS) && !defined(YPLATFORM_NONE) && !(defined(YPLATFORM_WEB) && !defined(YJOB_WEB_THREADS))
#define YDET_THREADED 1
#if defined(YPLATFORM_LINUX)
#include <time.h>
#endif
#else
#define YDET_THREADED 0
#endif

static PFN_DETERMINISM_EXTRA_STAGE g_extra_hook = 0;
static void* g_extra_hook_ctx = 0;

void threading_determinism_set_extra_hook(PFN_DETERMINISM_EXTRA_STAGE hook, void* user_data) {
    g_extra_hook = hook;
    g_extra_hook_ctx = user_data;
}

static u64 fnv1a_bytes(u64 hash, const void* data, u64 size) {
    const u8* p = (const u8*)data;
    for (u64 i = 0ULL; i < size; ++i) {
        hash ^= (u64)p[i];
        hash *= 1099511628211ULL;
    }
    return hash;
}

static u64 fnv1a_init(void) {
    return 14695981039346656037ULL;
}

static void* det_jobs_start(u8 frame_workers, u8 io_workers, b8 single_threaded) {
    JOB_SYSTEM_CONFIG cfg = {0};
    cfg.frame_worker_count = frame_workers;
    cfg.io_worker_count = io_workers;
    cfg.single_threaded = single_threaded;
    u64 size = 0ULL;
    if (!job_system_init(&size, 0, &cfg)) {
        return 0;
    }
    void* state = yallocate_aligned(size, 64, MEMORY_TAG_JOB);
    if (!state) {
        return 0;
    }
    if (!job_system_init(&size, state, &cfg)) {
        yfree(state);
        return 0;
    }
    return state;
}

static void det_jobs_stop(void* state) {
    if (!state) {
        return;
    }
    job_system_shutdown(state);
    yfree(state);
}

// ============================================================================
// Test 1: Hybrid PC + Android/Quest big.LITTLE CPU Topology & Budgeting
// ============================================================================

static u8 test_cpu_topology_and_core_budgeting(void) {
    CPU_CORE_INFO raw[32];
    CPU_TOPOLOGY topo;
    CPU_WORKER_BUDGET budget;

    // 1. Android MediaTek Dimensity 7200-Ultra (2P + 6E, cpu_capacity).
    yzero_memory(raw, sizeof(raw));
    for (u32 i = 0; i < 6; ++i) {
        raw[i].cpu_id = (u16)i;
        raw[i].cluster_id = 0U;
        raw[i].max_freq_khz = 2000000U;
        raw[i].capacity = 400U;
        raw[i].online = true;
    }
    for (u32 i = 6; i < 8; ++i) {
        raw[i].cpu_id = (u16)i;
        raw[i].cluster_id = 1U;
        raw[i].max_freq_khz = 2800000U;
        raw[i].capacity = 1024U;
        raw[i].online = true;
    }
    cpu_topology_classify_from_table(raw, 8, &topo);
    expect_should_be(8U, topo.total_core_count);
    expect_should_be(2U, topo.p_core_count);
    expect_should_be(6U, topo.e_core_count);
    expect_to_be_true(topo.is_heterogeneous);
    expect_should_be(2U, topo.cluster_count);
    expect_to_be_true(cpu_affinity_mask_test(&topo.p_core_mask, 6));
    expect_to_be_true(cpu_affinity_mask_test(&topo.e_core_mask, 0));

    cpu_topology_compute_budget(&topo, -1, false, false, &budget);
    expect_should_be(1U, budget.frame_worker_count);
    expect_should_be(2U, budget.io_worker_count);
    expect_to_be_false(budget.single_threaded);
    expect_to_be_true(budget.pin_frame_workers);
    expect_to_be_true(budget.pin_io_workers);
#if YDET_THREADED
    // On 2P+6E mobile SoCs (Mali-G610 findings), AUTO resolves to 0-lag to avoid P-core contention.
    expect_should_be(RENDER_EXTRACT_MODE_ZERO_LAG, render_extract_resolve_mode_for_topology(RENDER_THREAD_MODE_AUTO, false, false, &topo));
    expect_should_be(RENDER_EXTRACT_MODE_OVERLAPPED, render_extract_resolve_mode_for_topology(RENDER_THREAD_MODE_ON, false, false, &topo));
#endif

    // 2. SELinux freq-only fallback (capacity=0, 2 @ 2.8GHz + 6 @ 2.0GHz).
    for (u32 i = 0; i < 8; ++i) {
        raw[i].capacity = 0U;
    }
    cpu_topology_classify_from_table(raw, 8, &topo);
    expect_should_be(2U, topo.p_core_count);
    expect_should_be(6U, topo.e_core_count);
    expect_to_be_true(topo.is_heterogeneous);

    // 3. Snapdragon 3-tier (1 Prime + 3 Gold + 4 Silver).
    yzero_memory(raw, sizeof(raw));
    for (u32 i = 0; i < 4; ++i) {
        raw[i].cpu_id = (u16)i;
        raw[i].cluster_id = 0U;
        raw[i].capacity = 380U;
        raw[i].max_freq_khz = 1800000U;
        raw[i].online = true;
    }
    for (u32 i = 4; i < 7; ++i) {
        raw[i].cpu_id = (u16)i;
        raw[i].cluster_id = 1U;
        raw[i].capacity = 880U;
        raw[i].max_freq_khz = 2600000U;
        raw[i].online = true;
    }
    raw[7].cpu_id = 7U;
    raw[7].cluster_id = 2U;
    raw[7].capacity = 1024U;
    raw[7].max_freq_khz = 3000000U;
    raw[7].online = true;
    cpu_topology_classify_from_table(raw, 8, &topo);
    expect_should_be(4U, topo.p_core_count);
    expect_should_be(4U, topo.e_core_count);
    expect_to_be_true(topo.is_heterogeneous);
    cpu_topology_compute_budget(&topo, -1, false, true, &budget);
    expect_should_be(3U, budget.frame_worker_count);
    expect_should_be(2U, budget.io_worker_count);
    expect_to_be_true(budget.pin_render_thread);
    cpu_topology_compute_budget(&topo, -1, true, false, &budget);
    expect_should_be(3U, budget.frame_worker_count);
    expect_should_be(1U, budget.io_worker_count);
#if YDET_THREADED
    expect_should_be(RENDER_EXTRACT_MODE_OVERLAPPED, render_extract_resolve_mode_for_topology(RENDER_THREAD_MODE_AUTO, false, false, &topo));
    expect_should_be(RENDER_EXTRACT_MODE_ZERO_LAG, render_extract_resolve_mode_for_topology(RENDER_THREAD_MODE_AUTO, true, false, &topo));
#endif

    // 4. Intel hybrid desktop (16 P-threads + 8 E-cores via explicit PMU class).
    yzero_memory(raw, sizeof(raw));
    for (u32 i = 0; i < 16; ++i) {
        raw[i].cpu_id = (u16)i;
        raw[i].cluster_id = 0U;
        raw[i].max_freq_khz = 5600000U;
        raw[i].core_class = CPU_CORE_CLASS_PERFORMANCE;
        raw[i].online = true;
    }
    for (u32 i = 16; i < 24; ++i) {
        raw[i].cpu_id = (u16)i;
        raw[i].cluster_id = 1U;
        raw[i].max_freq_khz = 4300000U;
        raw[i].core_class = CPU_CORE_CLASS_EFFICIENCY;
        raw[i].online = true;
    }
    cpu_topology_classify_from_table(raw, 24, &topo);
    expect_should_be(16U, topo.p_core_count);
    expect_should_be(8U, topo.e_core_count);
    expect_to_be_true(topo.is_heterogeneous);
    cpu_topology_compute_budget(&topo, -1, false, true, &budget);
    expect_should_be(14U, budget.frame_worker_count);
    expect_should_be(2U, budget.io_worker_count);
    expect_to_be_true(budget.pin_frame_workers);
    expect_to_be_true(budget.pin_io_workers);
    expect_to_be_true(budget.pin_render_thread);

    // 5. AMD Zen 4c/5c CPPC highest_perf fallback (8P + 4E).
    yzero_memory(raw, sizeof(raw));
    for (u32 i = 0; i < 8; ++i) {
        raw[i].cpu_id = (u16)i;
        raw[i].cppc_highest_perf = 200U;
        raw[i].online = true;
    }
    for (u32 i = 8; i < 12; ++i) {
        raw[i].cpu_id = (u16)i;
        raw[i].cppc_highest_perf = 140U;
        raw[i].online = true;
    }
    cpu_topology_classify_from_table(raw, 12, &topo);
    expect_should_be(8U, topo.p_core_count);
    expect_should_be(4U, topo.e_core_count);
    expect_to_be_true(topo.is_heterogeneous);

    // 6. Windows EfficiencyClass (4P eff=1 + 4E eff=0, e.g. Apple/Snapdragon/Intel).
    yzero_memory(raw, sizeof(raw));
    for (u32 i = 0; i < 4; ++i) {
        raw[i].cpu_id = (u16)i;
        raw[i].efficiency_class = 1U;
        raw[i].online = true;
    }
    for (u32 i = 4; i < 8; ++i) {
        raw[i].cpu_id = (u16)i;
        raw[i].efficiency_class = 0U;
        raw[i].online = true;
    }
    cpu_topology_classify_from_table(raw, 8, &topo);
    expect_should_be(4U, topo.p_core_count);
    expect_should_be(4U, topo.e_core_count);
    expect_to_be_true(topo.is_heterogeneous);

    // 7. Homogeneous 16-core desktop.
    yzero_memory(raw, sizeof(raw));
    for (u32 i = 0; i < 16; ++i) {
        raw[i].cpu_id = (u16)i;
        raw[i].max_freq_khz = 4400000U;
        raw[i].online = true;
    }
    cpu_topology_classify_from_table(raw, 16, &topo);
    expect_should_be(16U, topo.p_core_count);
    expect_should_be(0U, topo.e_core_count);
    expect_to_be_false(topo.is_heterogeneous);
    cpu_topology_compute_budget(&topo, -1, false, true, &budget);
    expect_should_be(13U, budget.frame_worker_count);
    expect_should_be(2U, budget.io_worker_count);
    expect_to_be_false(budget.pin_frame_workers);
    expect_to_be_false(budget.pin_io_workers);
    expect_to_be_false(budget.pin_render_thread);
#if YDET_THREADED
    expect_should_be(RENDER_EXTRACT_MODE_OVERLAPPED, render_extract_resolve_mode_for_topology(RENDER_THREAD_MODE_AUTO, false, false, &topo));
#endif

    // 8. Explicit overrides (--job-threads=0, --job-threads=6) and 1-core host.
    cpu_topology_compute_budget(&topo, 0, false, false, &budget);
    expect_to_be_true(budget.single_threaded);
    cpu_topology_compute_budget(&topo, 6, false, false, &budget);
    expect_should_be(4U, budget.frame_worker_count);
    expect_should_be(2U, budget.io_worker_count);
    expect_to_be_false(budget.single_threaded);
    cpu_topology_classify_from_table(raw, 1, &topo);
    cpu_topology_compute_budget(&topo, -1, false, false, &budget);
    expect_to_be_true(budget.single_threaded);
#if YDET_THREADED
    expect_should_be(RENDER_EXTRACT_MODE_ZERO_LAG, render_extract_resolve_mode_for_topology(RENDER_THREAD_MODE_AUTO, false, false, &topo));
#endif

    // 9. Live hardware probe (must be zero-alloc and valid).
    MEMORY_HEAP_STATS before, after;
    ymemory_heap_stats(&before);
    const CPU_TOPOLOGY* live = cpu_topology_get();
    ymemory_heap_stats(&after);
    expect_to_be_true(live != 0);
    expect_to_be_true(live->total_core_count >= 1U);
    expect_should_be(live->total_core_count, live->p_core_count + live->e_core_count);
    expect_should_be(before.total_allocations, after.total_allocations);
    PRINT_INFO("[CPU] Live host probe: %u cores (%uP + %uE, clusters=%u, hetero=%u, hw=%u)",
               live->total_core_count, live->p_core_count, live->e_core_count,
               live->cluster_count, (u32)live->is_heterogeneous, (u32)live->detected_from_hw);
    return true;
}

// ============================================================================
// Test 2: Bit-Exact 1-Thread vs N-Thread Multi-Subsystem Determinism
// ============================================================================

#define DET_TICKS 60U
#define DET_ENTITIES 512U
#define DET_PHYSICS_BOXES 128U
#define DET_ANIM_CHARS 64U
#define DET_ANIM_JOINTS_SMALL 24U
#define DET_ANIM_JOINTS_LARGE 192U

typedef struct DET_VEL {
    f32 vx, vy, vz;
} DET_VEL;

typedef struct DET_SCORE {
    u64 value;
} DET_SCORE;

typedef struct DET_SIM_CTX {
    COMPONENT_ID transform;
    COMPONENT_ID velocity;
    COMPONENT_ID score;
    COMPONENT_ID tag_boost;
    SCENE_TREE* tree;
    ENTITY_HANDLE entities[DET_ENTITIES];
#ifndef YPHYSICS_NONE
    YPHYSICS_WORLD phys_world;
    YPHYS_BODY_HANDLE phys_bodies[DET_PHYSICS_BOXES];
#endif
    b8 single_threaded;
    u32 worker_count;
    u64 tick;
} DET_SIM_CTX;

typedef struct DET_CHECKSUMS {
    u64 world_hash;
    u64 tree_hash;
    u64 physics_hash;
    u64 anim_hash;
    u64 extra_hash;
    u64 combined_hash;
    Matrice4 final_matrices[DET_ENTITIES];
#ifndef YPHYSICS_NONE
    YPHYS_BODY_STATE final_bodies[DET_PHYSICS_BOXES];
#endif
    Matrice4 final_skin_small[DET_ANIM_JOINTS_SMALL];
    Matrice4 final_skin_large[DET_ANIM_JOINTS_LARGE];
} DET_CHECKSUMS;

static void det_move_chunk(YQUERY_CHUNK* chunk, void* user_data) {
    DET_SIM_CTX* s = (DET_SIM_CTX*)user_data;
    TRANSFORM_COMP* xf = (TRANSFORM_COMP*)yquery_chunk_column_write(chunk, s->transform);
    const DET_VEL* vel = (const DET_VEL*)yquery_chunk_column_read(chunk, s->velocity);
    DET_SCORE* sc = (DET_SCORE*)yquery_chunk_column_write(chunk, s->score);
    const f32 dt = 1.0f / 60.0f;
    for (u32 i = 0U; i < chunk->count; ++i) {
        xf[i].position.x += vel[i].vx * dt;
        xf[i].position.y += vel[i].vy * dt;
        xf[i].position.z += vel[i].vz * dt;
        sc[i].value += (u64)(i + chunk->chunk_index * 17U + s->tick);
    }
    if ((s->tick % 5U) == 0U && (chunk->chunk_index & 1U) == 0U) {
        yquery_chunk_tag_add(chunk, s->tag_boost);
    } else if ((s->tick % 5U) == 3U) {
        yquery_chunk_tag_remove(chunk, s->tag_boost);
    }
}

static void det_sys_move(const PLUGIN_SCHEDULE_CONTEXT* ctx, void* user_data) {
    (void)ctx;
    DET_SIM_CTX* s = (DET_SIM_CTX*)user_data;
    YQUERY_PARALLEL_DESC desc = {0};
    desc.query.with[0] = s->transform;
    desc.query.with[1] = s->velocity;
    desc.query.with[2] = s->score;
    desc.reads[0] = s->velocity;
    desc.writes[0] = s->transform;
    desc.writes[1] = s->score;
    desc.writes[2] = s->tag_boost;
    desc.grain = 1U;
    yworld_query_parallel(s->tree->world, &desc, det_move_chunk, s);
}

static void det_sys_mark_dirty(const PLUGIN_SCHEDULE_CONTEXT* ctx, void* user_data) {
    (void)ctx;
    DET_SIM_CTX* s = (DET_SIM_CTX*)user_data;
    for (u32 i = 0U; i < DET_ENTITIES; ++i) {
        yworld_add(s->tree->world, s->entities[i], s->tree->dirty, 0);
    }
}

static void det_sys_physics(const PLUGIN_SCHEDULE_CONTEXT* ctx, void* user_data) {
    (void)ctx;
    DET_SIM_CTX* s = (DET_SIM_CTX*)user_data;
#ifndef YPHYSICS_NONE
    yphysics_world_step(s->phys_world, 1.0f / 60.0f, 1U);
#else
    (void)s;
#endif
}

static void det_sys_tree_update(const PLUGIN_SCHEDULE_CONTEXT* ctx, void* user_data) {
    (void)ctx;
    DET_SIM_CTX* s = (DET_SIM_CTX*)user_data;
    scene_tree_update(s->tree);
}

static SKELETON* det_build_skeleton(u32 joint_count) {
    SKELETON* skel = yallocate_aligned(sizeof(SKELETON), 8, MEMORY_TAG_ARRAY);
    if (!skel) {
        return 0;
    }
    yzero_memory(skel, sizeof(*skel));
    skel->joint_count = joint_count;
    skel->joints = yallocate_aligned(sizeof(SKELETON_JOINT) * joint_count, 16, MEMORY_TAG_ARRAY);
    skel->clip_count = 2U;
    skel->clips = yallocate_aligned(sizeof(ANIMATION_CLIP) * 2U, 16, MEMORY_TAG_ARRAY);
    if (!skel->joints || !skel->clips) {
        skeleton_destroy(skel);
        return 0;
    }
    yzero_memory(skel->joints, sizeof(SKELETON_JOINT) * joint_count);
    yzero_memory(skel->clips, sizeof(ANIMATION_CLIP) * 2U);

    for (u32 j = 0U; j < joint_count; ++j) {
        skel->joints[j].parent = (j == 0U) ? -1 : (i32)(j - 1U);
        skel->joints[j].parent_offset = Matrice4_identity();
        skel->joints[j].inverse_bind = Matrice4_identity();
        skel->joints[j].translation = (Vector3){{{0.0f, 0.25f, 0.0f}}};
        skel->joints[j].rotation = Quaternion_identity();
        skel->joints[j].scale = (Vector3){{{1.0f, 1.0f, 1.0f}}};
    }

    for (u32 c = 0U; c < 2U; ++c) {
        ANIMATION_CLIP* clip = &skel->clips[c];
        clip->duration = 1.0f;
        clip->channel_count = 3U;
        clip->channels = yallocate_aligned(sizeof(ANIMATION_CHANNEL) * 3U, 8, MEMORY_TAG_ARRAY);
        yzero_memory(clip->channels, sizeof(ANIMATION_CHANNEL) * 3U);

        // Channel 0: linear rotation on joint 1.
        clip->channels[0].joint = 1U;
        clip->channels[0].path = ANIMATION_PATH_ROTATION;
        clip->channels[0].interpolation = ANIMATION_INTERPOLATION_LINEAR;
        clip->channels[0].key_count = 2U;
        clip->channels[0].times = yallocate_aligned(sizeof(f32) * 2U, 8, MEMORY_TAG_ARRAY);
        clip->channels[0].values = yallocate_aligned(sizeof(f32) * 8U, 8, MEMORY_TAG_ARRAY);
        clip->channels[0].times[0] = 0.0f;
        clip->channels[0].times[1] = 1.0f;
        Quaternion q0 = Quaternion_identity();
        Quaternion q1 = Quaternion_from_axis_angle((Vector3){{{0.0f, 0.0f, 1.0f}}}, c == 0U ? 0.6f : -0.8f, true);
        ycopy_memory(&clip->channels[0].values[0], q0.elements, sizeof(f32) * 4U);
        ycopy_memory(&clip->channels[0].values[4], q1.elements, sizeof(f32) * 4U);

        // Channel 1: step translation on joint 0.
        clip->channels[1].joint = 0U;
        clip->channels[1].path = ANIMATION_PATH_TRANSLATION;
        clip->channels[1].interpolation = ANIMATION_INTERPOLATION_STEP;
        clip->channels[1].key_count = 2U;
        clip->channels[1].times = yallocate_aligned(sizeof(f32) * 2U, 8, MEMORY_TAG_ARRAY);
        clip->channels[1].values = yallocate_aligned(sizeof(f32) * 6U, 8, MEMORY_TAG_ARRAY);
        clip->channels[1].times[0] = 0.0f;
        clip->channels[1].times[1] = 0.5f;
        f32 tvals[6] = {0.0f, 0.25f, 0.0f, c == 0U ? 0.4f : -0.3f, 0.5f, 0.1f};
        ycopy_memory(clip->channels[1].values, tvals, sizeof(tvals));

        // Channel 2: cubic spline scale on joint 2.
        clip->channels[2].joint = joint_count > 2U ? 2U : 0U;
        clip->channels[2].path = ANIMATION_PATH_SCALE;
        clip->channels[2].interpolation = ANIMATION_INTERPOLATION_CUBIC;
        clip->channels[2].key_count = 2U;
        clip->channels[2].times = yallocate_aligned(sizeof(f32) * 2U, 8, MEMORY_TAG_ARRAY);
        clip->channels[2].values = yallocate_aligned(sizeof(f32) * 18U, 8, MEMORY_TAG_ARRAY);
        clip->channels[2].times[0] = 0.0f;
        clip->channels[2].times[1] = 1.0f;
        f32 svals[18] = {
            0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 0.2f, 0.2f, 0.2f,
            0.1f, 0.1f, 0.1f, c == 0U ? 1.3f : 0.8f, 1.1f, 1.0f, 0.0f, 0.0f, 0.0f
        };
        ycopy_memory(clip->channels[2].values, svals, sizeof(svals));
    }
    return skel;
}

static b8 run_determinism_config(b8 single_threaded, u8 frame_workers, u8 io_workers, DET_CHECKSUMS* out_sums) {
    yzero_memory(out_sums, sizeof(*out_sums));

    void* jobs = det_jobs_start(frame_workers, io_workers, single_threaded);
    if (!jobs) {
        return false;
    }

    b8 ok = true;
    SCENE_TREE* tree = scene_tree_create(0);
    PLUGIN_SCHEDULE* sched = plugin_schedule_create(&(PLUGIN_SCHEDULE_CONFIG){.single_threaded = single_threaded});
    if (!tree || !sched) {
        ok = false;
        goto cleanup;
    }

    DET_SIM_CTX ctx;
    yzero_memory(&ctx, sizeof(ctx));
    ctx.tree = tree;
    ctx.transform = tree->transform;
    ctx.velocity = yworld_component_register(tree->world, &COMPONENT_DESC_OF(DET_VEL));
    ctx.score = yworld_component_register(tree->world, &COMPONENT_DESC_OF(DET_SCORE));
    ctx.tag_boost = yworld_component_register(tree->world, &COMPONENT_DESC_SPARSE_TAG(DetBoost));
    ctx.single_threaded = single_threaded;
    ctx.worker_count = frame_workers;

    // 512 entities in 3-level parent-child hierarchies.
    for (u32 i = 0U; i < DET_ENTITIES; ++i) {
        TRANSFORM_COMP tf = TRANSFORM_COMP_DEFAULT;
        tf.position = (Vector3){{{(f32)(i % 16U) * 0.5f, (f32)(i / 16U) * 0.25f, (f32)(i % 7U) * 0.3f}}};
        DET_VEL v = {(f32)((i % 5U) + 1U) * 0.1f, (f32)((i % 3U) - 1) * 0.05f, (f32)((i % 4U) + 1U) * 0.07f};
        DET_SCORE sc = {(u64)i * 3ULL};
        COMPONENT_VALUE vals[3] = {
            {ctx.transform, &tf},
            {ctx.velocity, &v},
            {ctx.score, &sc},
        };
        ctx.entities[i] = yworld_spawn(tree->world, vals, 3);
        if ((i % 8U) != 0U) {
            u32 parent_idx = (i / 8U) * 8U;
            if ((i % 8U) >= 4U) {
                parent_idx += 1U;
            }
            scene_tree_parent_set(tree, ctx.entities[i], ctx.entities[parent_idx]);
        }
    }
    yworld_flush(tree->world);

#ifndef YPHYSICS_NONE
    {
        YPHYSICS_WORLD_CONFIG pcfg = {.max_bodies = 256U, .max_shapes = 8U, .single_threaded = single_threaded};
        ok = ok && yphysics_world_create(&pcfg, &ctx.phys_world);
        YPHYS_SHAPE_HANDLE floor_shape, box_shape;
        YPHYS_BODY_HANDLE floor_body;
        ok = ok && yphysics_shape_create(ctx.phys_world, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = {{{50.0f, 1.0f, 50.0f}}}}, &floor_shape);
        ok = ok && yphysics_body_create(ctx.phys_world, &(YPHYS_BODY_DESC){.type = YPHYS_BODY_TYPE_STATIC, .shape = floor_shape, .position = {{{0.0f, -1.0f, 0.0f}}}, .friction = 0.5f}, &floor_body);
        ok = ok && yphysics_shape_create(ctx.phys_world, &(YPHYS_SHAPE_DESC){.type = YPHYS_SHAPE_TYPE_BOX, .half_extents = {{{0.5f, 0.5f, 0.5f}}}}, &box_shape);
        for (u32 i = 0U; ok && i < DET_PHYSICS_BOXES; ++i) {
            u32 layer = i / 16U;
            YPHYS_BODY_DESC bd = {
                .type = YPHYS_BODY_TYPE_DYNAMIC,
                .shape = box_shape,
                .position = {{{(f32)(i % 4U) * 1.15f + (f32)layer * 0.1f, 1.0f + (f32)layer * 1.2f, (f32)((i / 4U) % 4U) * 1.15f}}},
                .friction = 0.5f,
            };
            ok = yphysics_body_create(ctx.phys_world, &bd, &ctx.phys_bodies[i]);
        }
    }
#endif

    // Register declarative multi-stage schedule.
    plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "det_move",
        .stage = STAGE_PRE_PHYSICS,
        .fn = det_sys_move,
        .user_data = &ctx,
        .reads = {ctx.velocity},
        .writes = {ctx.transform, ctx.score, ctx.tag_boost},
    });
    plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "det_dirty",
        .stage = STAGE_PRE_PHYSICS,
        .fn = det_sys_mark_dirty,
        .user_data = &ctx,
        .after = {"det_move"},
        .flags = PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD,
    });
    plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "det_physics",
        .stage = STAGE_PHYSICS,
        .fn = det_sys_physics,
        .user_data = &ctx,
        .flags = PLUGIN_SCHEDULE_FLAG_MAIN_THREAD_ONLY,
    });
    plugin_schedule_add(sched, &(PLUGIN_SCHEDULE_SYSTEM_DESC){
        .name = "det_tree",
        .stage = STAGE_TRANSFORM,
        .fn = det_sys_tree_update,
        .user_data = &ctx,
        .flags = PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD,
    });
    ok = ok && plugin_schedule_build(sched);

    // Prepare 64 animated characters (half 24-joint stack path, half 192-joint scratch_arena path).
    SKELETON* skel_small = det_build_skeleton(DET_ANIM_JOINTS_SMALL);
    SKELETON* skel_large = det_build_skeleton(DET_ANIM_JOINTS_LARGE);
    ok = ok && skel_small != 0 && skel_large != 0;
    ANIMATION_PLAYER players[DET_ANIM_CHARS];
    Matrice4* skin_bufs[DET_ANIM_CHARS];
    ANIMATION_BATCH_ITEM anim_items[DET_ANIM_CHARS];
    yzero_memory(skin_bufs, sizeof(skin_bufs));
    yzero_memory(anim_items, sizeof(anim_items));
    for (u32 i = 0U; ok && i < DET_ANIM_CHARS; ++i) {
        const SKELETON* sk = (i & 1U) ? skel_large : skel_small;
        animation_player_init(&players[i]);
        animation_player_play(&players[i], sk, (i32)(i & 1U), true, 0.0f);
        animation_player_play(&players[i], sk, (i32)((i + 1U) & 1U), true, 0.35f);
        skin_bufs[i] = yallocate_aligned(sizeof(Matrice4) * sk->joint_count, 16, MEMORY_TAG_ARRAY);
        if (!skin_bufs[i]) {
            ok = false;
            break;
        }
        anim_items[i].skeleton = sk;
        anim_items[i].player = &players[i];
        anim_items[i].out_skin_matrices = skin_bufs[i];
        anim_items[i].force_evaluate = true;
    }

    // Warm up caches/arenas before locking heap for steady ticks.
    u64 extra_hash = fnv1a_init();
    for (u32 t = 0U; ok && t < DET_TICKS; ++t) {
        ctx.tick = t;
        PLUGIN_SCHEDULE_RUN_PARAMS rparams = {.world = tree->world, .delta_time = 1.0 / 60.0, .frame_index = t};

        if (t >= 30U) {
            MEMORY_HEAP_STATS hb, ha;
            if (single_threaded) {
                ymemory_heap_stats(&hb);
                memory_system_lock(true);
            }
            ok = ok && plugin_schedule_run_stage(sched, STAGE_INPUT, &rparams);
            ok = ok && plugin_schedule_run_stage(sched, STAGE_PRE_PHYSICS, &rparams);
            if (single_threaded) {
                memory_system_lock(false);
                ymemory_heap_stats(&ha);
                if (hb.total_allocations != ha.total_allocations) {
                    PRINT_ERROR("Determinism steady tick %u pre-physics allocated memory (%llu -> %llu).", t,
                                (unsigned long long)hb.total_allocations, (unsigned long long)ha.total_allocations);
                    ok = false;
                }
            }

            // Jolt broadphase rebuild allocates and frees transient blocks per step: check net count invariance.
            u64 phys_allocs_before = get_memory_alloc_count();
            ok = ok && plugin_schedule_run_stage(sched, STAGE_PHYSICS, &rparams);
            if (t >= 40U && get_memory_alloc_count() != phys_allocs_before) {
                PRINT_ERROR("Determinism steady tick %u physics kept memory (%llu -> %llu).", t,
                            (unsigned long long)phys_allocs_before, (unsigned long long)get_memory_alloc_count());
                ok = false;
            }

            ymemory_heap_stats(&hb);
            memory_system_lock(true);
            ok = ok && plugin_schedule_run_stage(sched, STAGE_POST_PHYSICS, &rparams);
            ok = ok && plugin_schedule_run_stage(sched, STAGE_TRANSFORM, &rparams);
            ok = ok && plugin_schedule_run_stage(sched, STAGE_PRE_RENDER, &rparams);
            ok = ok && plugin_schedule_run_stage(sched, STAGE_RENDER_EXTRACT, &rparams);
            animation_batch_evaluate(anim_items, DET_ANIM_CHARS, 1.0f / 60.0f, 1U, ANIMATION_JOB_OWNER_TAG);
            memory_system_lock(false);
            ymemory_heap_stats(&ha);
            if (hb.total_allocations != ha.total_allocations) {
                PRINT_ERROR("Determinism steady tick %u post-physics/anim allocated memory (%llu -> %llu).", t,
                            (unsigned long long)hb.total_allocations, (unsigned long long)ha.total_allocations);
                ok = false;
            }
        } else {
            ok = ok && plugin_schedule_run_frame(sched, &rparams);
            animation_batch_evaluate(anim_items, DET_ANIM_CHARS, 1.0f / 60.0f, 1U, ANIMATION_JOB_OWNER_TAG);
        }

        if (g_extra_hook) {
            u64 eh = g_extra_hook(t, single_threaded, frame_workers, g_extra_hook_ctx);
            extra_hash = fnv1a_bytes(extra_hash, &eh, sizeof(eh));
        }
    }

    // Compute bit-exact per-subsystem checksums & capture final state buffers.
    u64 wh = fnv1a_init();
    u64 th = fnv1a_init();
    for (u32 i = 0U; ok && i < DET_ENTITIES; ++i) {
        const TRANSFORM_COMP* tf = yworld_get(tree->world, ctx.entities[i], ctx.transform);
        const DET_SCORE* sc = yworld_get(tree->world, ctx.entities[i], ctx.score);
        const WORLD_TRANSFORM_COMP* wtf = yworld_get(tree->world, ctx.entities[i], tree->world_transform);
        if (tf) wh = fnv1a_bytes(wh, tf, sizeof(*tf));
        if (sc) wh = fnv1a_bytes(wh, sc, sizeof(*sc));
        b8 boosted = yworld_has(tree->world, ctx.entities[i], ctx.tag_boost);
        wh = fnv1a_bytes(wh, &boosted, sizeof(boosted));
        if (wtf) {
            out_sums->final_matrices[i] = wtf->matrix;
            th = fnv1a_bytes(th, &wtf->matrix, sizeof(wtf->matrix));
        }
    }

    u64 ph = fnv1a_init();
#ifndef YPHYSICS_NONE
    expect_to_be_true(yphysics_is_deterministic());
    for (u32 i = 0U; ok && i < DET_PHYSICS_BOXES; ++i) {
        ok = ok && yphysics_body_state_get(ctx.phys_world, ctx.phys_bodies[i], &out_sums->final_bodies[i]);
        ph = fnv1a_bytes(ph, &out_sums->final_bodies[i], sizeof(YPHYS_BODY_STATE));
    }
    u64 snap_hash = 0;
    ok = ok && yphysics_world_snapshot_hash(ctx.phys_world, &snap_hash);
    ph = fnv1a_bytes(ph, &snap_hash, sizeof(snap_hash));
    yphysics_world_destroy(ctx.phys_world);
#endif

    u64 ah = fnv1a_init();
    for (u32 i = 0U; i < DET_ANIM_CHARS; ++i) {
        if (skin_bufs[i]) {
            ah = fnv1a_bytes(ah, skin_bufs[i], sizeof(Matrice4) * anim_items[i].skeleton->joint_count);
        }
    }
    if (skin_bufs[0]) {
        ycopy_memory(out_sums->final_skin_small, skin_bufs[0], sizeof(out_sums->final_skin_small));
    }
    if (skin_bufs[1]) {
        ycopy_memory(out_sums->final_skin_large, skin_bufs[1], sizeof(out_sums->final_skin_large));
    }

    out_sums->world_hash = wh;
    out_sums->tree_hash = th;
    out_sums->physics_hash = ph;
    out_sums->anim_hash = ah;
    out_sums->extra_hash = extra_hash;
    out_sums->combined_hash = fnv1a_init();
    out_sums->combined_hash = fnv1a_bytes(out_sums->combined_hash, &wh, sizeof(wh));
    out_sums->combined_hash = fnv1a_bytes(out_sums->combined_hash, &th, sizeof(th));
    out_sums->combined_hash = fnv1a_bytes(out_sums->combined_hash, &ph, sizeof(ph));
    out_sums->combined_hash = fnv1a_bytes(out_sums->combined_hash, &ah, sizeof(ah));
    out_sums->combined_hash = fnv1a_bytes(out_sums->combined_hash, &extra_hash, sizeof(extra_hash));

    for (u32 i = 0U; i < DET_ANIM_CHARS; ++i) {
        if (skin_bufs[i]) yfree(skin_bufs[i]);
    }
    if (skel_small) skeleton_destroy(skel_small);
    if (skel_large) skeleton_destroy(skel_large);

cleanup:
    if (sched) plugin_schedule_destroy(sched);
    if (tree) scene_tree_destroy(tree);
    det_jobs_stop(jobs);
    scratch_arena_shutdown();
    return ok;
}

static u8 test_multi_subsystem_determinism_1_vs_N(void) {
    static DET_CHECKSUMS ref_sums;
    static DET_CHECKSUMS run_sums;

    expect_to_be_true(run_determinism_config(true, 0, 0, &ref_sums));
    PRINT_INFO("[DET] 1T ref: world=%016llx tree=%016llx phys=%016llx anim=%016llx",
               (unsigned long long)ref_sums.world_hash,
               (unsigned long long)ref_sums.tree_hash,
               (unsigned long long)ref_sums.physics_hash,
               (unsigned long long)ref_sums.anim_hash);

#if YDET_THREADED
    const u8 worker_counts[3] = {2U, 4U, 8U};
    for (u32 i = 0U; i < 3U; ++i) {
        u8 w = worker_counts[i];
        expect_to_be_true(run_determinism_config(false, w, 1U, &run_sums));
        expect_should_be(ref_sums.world_hash, run_sums.world_hash);
        expect_should_be(ref_sums.tree_hash, run_sums.tree_hash);
        expect_should_be(ref_sums.physics_hash, run_sums.physics_hash);
        expect_should_be(ref_sums.anim_hash, run_sums.anim_hash);
        expect_should_be(ref_sums.extra_hash, run_sums.extra_hash);
        expect_should_be(ref_sums.combined_hash, run_sums.combined_hash);
        expect_should_be(0, memcmp(ref_sums.final_matrices, run_sums.final_matrices, sizeof(ref_sums.final_matrices)));
#ifndef YPHYSICS_NONE
        expect_should_be(0, memcmp(ref_sums.final_bodies, run_sums.final_bodies, sizeof(ref_sums.final_bodies)));
#endif
        expect_should_be(0, memcmp(ref_sums.final_skin_small, run_sums.final_skin_small, sizeof(ref_sums.final_skin_small)));
        expect_should_be(0, memcmp(ref_sums.final_skin_large, run_sums.final_skin_large, sizeof(ref_sums.final_skin_large)));
        PRINT_INFO("[DET] %uW match: bit-exact 1T == %uW (combined=%016llx)", w, w, (unsigned long long)run_sums.combined_hash);
    }
#else
    expect_to_be_true(run_determinism_config(true, 0, 0, &run_sums));
    expect_should_be(ref_sums.combined_hash, run_sums.combined_hash);
#endif
    return true;
}

// ============================================================================
// Test 3: Combined Zero-Spin Idle Verification & Thread Profiler Telemetry
// ============================================================================

static void idle_noop_range(u32 start, u32 end, void* ctx, u32 worker_index) {
    (void)worker_index;
    u64* out = (u64*)ctx;
    u64 acc = 0ULL;
    for (u32 i = start; i < end; ++i) {
        acc += i;
    }
    if (start == 0U && out) {
        *out = acc;
    }
}

static b8 idle_render_cb(RENDER_EXTRACT_FRAME* frame, void* ctx) {
    (void)frame;
    if (ctx) {
        (*(u64*)ctx)++;
    }
    return true;
}

#if YDET_THREADED
static f64 det_process_cpu_ms(void) {
#if defined(YPLATFORM_LINUX)
    struct timespec ts;
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) == 0) {
        return (f64)ts.tv_sec * 1000.0 + (f64)ts.tv_nsec * 1e-6;
    }
#endif
    return 0.0;
}
#endif

static u8 test_combined_zero_spin_idle_and_profiler(void) {
    thread_profiler_reset();
    thread_profiler_track_register(THREAD_TRACK_MAIN, THREAD_TRACK_KIND_MAIN, CPU_CORE_CLASS_PERFORMANCE, false, "Main");

    void* jobs = det_jobs_start(4U, 2U, false);
    expect_to_be_true(jobs != 0);

    u64 rendered = 0ULL;
    RENDER_EXTRACT_PIPELINE pipeline;
    E_RENDER_EXTRACT_MODE mode = render_extract_resolve_mode(RENDER_THREAD_MODE_ON, false, false, 8);
    expect_to_be_true(render_extract_pipeline_init(&pipeline, mode, idle_render_cb, &rendered));

    // Warm up both pools + Render Thread.
    u64 sink = 0ULL;
    for (u32 f = 0U; f < 10U; ++f) {
        thread_profiler_work_begin(THREAD_TRACK_MAIN);
        job_parallel_for(256U, 8U, idle_noop_range, &sink, YJOB_OWNER_NONE);
        RENDER_EXTRACT_FRAME* slot = render_extract_pipeline_begin_slot(&pipeline);
        expect_to_be_true(render_extract_pipeline_submit(&pipeline, slot, false));
        thread_profiler_work_end(THREAD_TRACK_MAIN, 1ULL, 0ULL);
        thread_profiler_frame_end(0.016);
    }
    job_system_drain();
    render_extract_pipeline_flush(&pipeline);

    // Zero steady-state allocation check across 50 active frames with profiler running.
    MEMORY_HEAP_STATS before, after;
    ymemory_heap_stats(&before);
    memory_system_lock(true);
    for (u32 f = 0U; f < 50U; ++f) {
        thread_profiler_work_begin(THREAD_TRACK_MAIN);
        job_parallel_for(256U, 8U, idle_noop_range, &sink, YJOB_OWNER_NONE);
        RENDER_EXTRACT_FRAME* slot = render_extract_pipeline_begin_slot(&pipeline);
        expect_to_be_true(render_extract_pipeline_submit(&pipeline, slot, false));
        thread_profiler_work_end(THREAD_TRACK_MAIN, 1ULL, 0ULL);
        thread_profiler_frame_end(0.002);
    }
    job_system_drain();
    render_extract_pipeline_flush(&pipeline);
    memory_system_lock(false);
    ymemory_heap_stats(&after);
    expect_should_be(before.total_allocations, after.total_allocations);
    expect_should_be(60ULL, rendered);

#if YDET_THREADED
    // Allow OS scheduler to settle all workers onto futex/condvar park.
    platform_sleep(10);
    thread_profiler_frame_end(0.010);

    f64 cpu_before = det_process_cpu_ms();
    platform_sleep(100);
    f64 cpu_after = det_process_cpu_ms();
    thread_profiler_frame_end(0.100);
    f64 cpu_used = cpu_after - cpu_before;

    THREAD_PROFILER_SNAPSHOT snap;
    thread_profiler_snapshot(&snap);
    PRINT_INFO("[IDLE] Combined job_system(4F+2IO) + Render Thread: CPU=%.3f ms / 100 ms wall, tracks=%u, idle_park=%.1f%%",
               cpu_used, snap.active_track_count, snap.idle_park_ratio_pct);
#if defined(YPLATFORM_LINUX)
    expect_to_be_true(cpu_used < 5.0);
#endif
    expect_should_be(8U, snap.active_track_count);  // Main + Render + 4 Frame + 2 I/O
    expect_to_be_true(snap.idle_park_ratio_pct >= 90.0f);
#endif

    render_extract_pipeline_shutdown(&pipeline);
    det_jobs_stop(jobs);
    thread_profiler_track_unregister(THREAD_TRACK_MAIN);
    return true;
}

void threading_determinism_register_tests(void) {
#ifndef YPHYSICS_NONE
    plugin_builtin_register("physics_jolt", physics_jolt_create);
#endif
    test_manager_register_test(test_cpu_topology_and_core_budgeting, "CPU topology classification & hybrid/big.LITTLE budgeting");
    test_manager_register_test(test_multi_subsystem_determinism_1_vs_N, "Determinism 1T vs 2W/4W/8W (YWORLD + schedule + tree + anim + physics)");
    test_manager_register_test(test_combined_zero_spin_idle_and_profiler, "Combined zero-spin idle & thread profiler telemetry (job_system + Render Thread)");
}
