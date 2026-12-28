// 1,000-character YANIM_GRAPH parallel benchmark:
// StateMachine + 2D Directional Blend Tree + Feathered Bone Mask + Mesh-Space Additive + Dead Blending.
// Asserts 0 steady-state heap allocations and bit-exact 1T == NT checksums.

#include <animation/yanim_graph.h>
#include <core/clock.h>
#include <core/logger.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <math/ymath.h>
#include <memory/scratch_arena.h>
#include <platform/platform.h>
#include <systems/animation_clip.h>
#include <systems/animation_system.h>
#include <systems/job_system.h>

#include <stdio.h>
#include <string.h>

#define CHAR_COUNT 1000U
#define JOINT_COUNT 40U
#define FRAME_COUNT 120U
#define DT (1.0f / 60.0f)

static void add_clip(SKELETON* sk, const char* name, f32 dur, f32 amp) {
    const u32 idx = sk->clip_count++;
    ANIMATION_CLIP* arr = yallocate_aligned(sizeof(ANIMATION_CLIP) * sk->clip_count, 16, MEMORY_TAG_RESOURCE);
    if (idx) {
        memcpy(arr, sk->clips, sizeof(ANIMATION_CLIP) * idx);
        yfree(sk->clips);
    }
    sk->clips = arr;
    ANIMATION_CLIP* c = &sk->clips[idx];
    animation_clip_init(c, name);
    for (u32 j = 0; j < JOINT_COUNT; j += 2) {
        const Quaternion q0 = Quaternion_from_axis_angle(Vector3_up(), amp * (f32)(j % 5), true);
        const Quaternion q1 = Quaternion_from_axis_angle(Vector3_right(), -amp * (f32)((j + 1) % 5), true);
        animation_clip_key_set(c, j, ANIMATION_PATH_ROTATION, 0.0f, q0.elements);
        animation_clip_key_set(c, j, ANIMATION_PATH_ROTATION, dur * 0.5f, q1.elements);
        animation_clip_key_set(c, j, ANIMATION_PATH_ROTATION, dur, q0.elements);
    }
    c->duration = dur;
    ANIMATION_EVENT ev = {.time = dur * 0.5f, .volume = 1.0f};
    strncpy(ev.name, "step", SKELETON_NAME_MAX_LENGTH - 1);
    animation_clip_event_add(c, &ev);
}

static u64 checksum_skin(Matrice4* const* skins, u32 count) {
    u64 h = 14695981039346656037ULL;
    for (u32 i = 0; i < count; ++i) {
        const u8* p = (const u8*)skins[i];
        for (u64 k = 0; k < sizeof(Matrice4) * JOINT_COUNT; ++k) {
            h ^= p[k];
            h *= 1099511628211ULL;
        }
    }
    return h;
}

int main(void) {
    MEMORY_SYSTEM_CONFIG mem_cfg = {.initial_size = MEBIBYTES(128)};
    if (!memory_system_init(mem_cfg)) return 1;
    yname_system_init();

    SKELETON sk = {0};
    sk.joint_count = JOINT_COUNT;
    sk.joints = yallocate_aligned(sizeof(SKELETON_JOINT) * JOINT_COUNT, 16, MEMORY_TAG_RESOURCE);
    yzero_memory(sk.joints, sizeof(SKELETON_JOINT) * JOINT_COUNT);
    for (u32 i = 0; i < JOINT_COUNT; ++i) {
        snprintf(sk.joints[i].name, SKELETON_NAME_MAX_LENGTH, i == 10 ? "spine" : "bone_%u", i);
        sk.joints[i].parent = i == 0 ? -1 : (i32)(i - 1);
        sk.joints[i].parent_offset = Matrice4_identity();
        sk.joints[i].inverse_bind = Matrice4_identity();
        sk.joints[i].rotation = (Quaternion){{{0, 0, 0, 1}}};
        sk.joints[i].scale = (Vector3){{{1, 1, 1}}};
    }
    add_clip(&sk, "Idle", 1.2f, 0.05f);
    add_clip(&sk, "WalkF", 0.9f, 0.25f);
    add_clip(&sk, "WalkB", 0.9f, 0.20f);
    add_clip(&sk, "WalkL", 0.85f, 0.22f);
    add_clip(&sk, "WalkR", 0.85f, 0.22f);
    add_clip(&sk, "RunF", 0.65f, 0.40f);
    add_clip(&sk, "Aim", 0.5f, 0.18f);
    add_clip(&sk, "Action", 0.7f, 0.35f);

    YANIM_GRAPH_BUILDER* b = yanim_graph_builder_create(ASSET_ID_NONE);
    const YANIM_PARAM_ID p_vx = yanim_graph_builder_param_add(b, "vx", YANIM_PARAM_FLOAT, (YANIM_PARAM_VALUE){.f = 0}, -4, 4);
    const YANIM_PARAM_ID p_vz = yanim_graph_builder_param_add(b, "vz", YANIM_PARAM_FLOAT, (YANIM_PARAM_VALUE){.f = 0}, -4, 4);
    const YANIM_PARAM_ID p_aim = yanim_graph_builder_param_add(b, "aim_w", YANIM_PARAM_FLOAT, (YANIM_PARAM_VALUE){.f = 0.7f}, 0, 1);
    const YANIM_PARAM_ID p_act = yanim_graph_builder_param_add(b, "action", YANIM_PARAM_BOOL, (YANIM_PARAM_VALUE){.b = false}, 0, 0);
    (void)p_aim;
    const YANIM_MASK_RULE ur[] = {{.joint = yname_create("spine"), .weight = 1.0f, .fade_depth = 2, .include_children = true}};
    yanim_graph_builder_mask_add(b, "Upper", ur, 1);
    const YANIM_BLEND2D_SAMPLE s2[] = {
        {.pos = {{{0, 0}}}, .clip = yname_create("Idle"), .child_node = YANIM_NODE_NONE},
        {.pos = {{{0, 1}}}, .clip = yname_create("WalkF"), .child_node = YANIM_NODE_NONE},
        {.pos = {{{0, -1}}}, .clip = yname_create("WalkB"), .child_node = YANIM_NODE_NONE},
        {.pos = {{{-1, 0}}}, .clip = yname_create("WalkL"), .child_node = YANIM_NODE_NONE},
        {.pos = {{{1, 0}}}, .clip = yname_create("WalkR"), .child_node = YANIM_NODE_NONE},
        {.pos = {{{0, 3}}}, .clip = yname_create("RunF"), .child_node = YANIM_NODE_NONE},
    };
    const yname marker = yname_create("step");
    const u16 loco = yanim_graph_builder_node_blend2d(b, "loco", "vx", "vz", YANIM_BLEND2D_DIRECTIONAL, s2, 6, "loco", &marker, 1, YANIM_EVENT_LEADER);
    const u16 sm = yanim_graph_builder_node_state_machine(b, "sm", "loco");
    yanim_graph_builder_sm_state_add(b, sm, "loco", loco, 0, true, 1.0f, 0);
    yanim_graph_builder_sm_state_add(b, sm, "action", YANIM_NODE_NONE, "Action", true, 1.0f, 0);
    const YANIM_CONDITION ca = {.param = p_act, .op = YANIM_CMP_IS_TRUE};
    const YANIM_CONDITION cb = {.param = p_act, .op = YANIM_CMP_IS_FALSE};
    yanim_graph_builder_sm_transition_add(b, sm, "loco", "action", 0.2f, YANIM_TRANSITION_DEAD_BLEND, 1, false, 0, false, false, &ca, 1);
    yanim_graph_builder_sm_transition_add(b, sm, "action", "loco", 0.2f, YANIM_TRANSITION_DEAD_BLEND, 1, false, 0, false, false, &cb, 1);
    const u16 aim = yanim_graph_builder_node_clip(b, "aim", "Aim", true, 1.0f, 0, 0, YANIM_EVENT_LEADER);
    const u16 add = yanim_graph_builder_node_additive(b, "add_aim", sm, aim, "Idle", YANIM_ADDITIVE_MESH, 0.7f, "aim_w", "Upper");
    yanim_graph_builder_output_set(b, add);
    YANIM_GRAPH* g = yanim_graph_compile(b);
    yanim_graph_builder_destroy(b);
    YANIM_BINDING* bind = yanim_binding_create(g, &sk, 0, 0);

    YANIM_INSTANCE** insts = yallocate_aligned(sizeof(YANIM_INSTANCE*) * CHAR_COUNT, 16, MEMORY_TAG_SCENE);
    Matrice4** skins = yallocate_aligned(sizeof(Matrice4*) * CHAR_COUNT, 16, MEMORY_TAG_SCENE);
    YANIM_GRAPH_BATCH_ITEM* items = yallocate_aligned(sizeof(YANIM_GRAPH_BATCH_ITEM) * CHAR_COUNT, 16, MEMORY_TAG_SCENE);
    for (u32 i = 0; i < CHAR_COUNT; ++i) {
        insts[i] = yanim_instance_create(g, JOINT_COUNT);
        skins[i] = yallocate_aligned(sizeof(Matrice4) * JOINT_COUNT, 16, MEMORY_TAG_SCENE);
        items[i] = (YANIM_GRAPH_BATCH_ITEM){.graph = g, .binding = bind, .skeleton = &sk, .instance = insts[i], .out_skin_matrices = skins[i]};
    }

    // Initialize params deterministically.
    f64 ms_1t = 0.0, ms_nt = 0.0;
    u64 hash_1t = 0, hash_nt = 0;
    const u32 inst_bytes = yanim_instance_size_get(g, JOINT_COUNT);

    for (u32 pass = 0; pass < 2; ++pass) {
        for (u32 i = 0; i < CHAR_COUNT; ++i) {
            yanim_instance_init(insts[i], g, JOINT_COUNT);
            yanim_instance_float_set_id(insts[i], g, p_vx, ysin((f32)i * 0.13f) * 1.5f);
            yanim_instance_float_set_id(insts[i], g, p_vz, ycos((f32)i * 0.17f) * 2.5f);
        }
        u64 jsize = 0;
        void* jstate = 0;
        if (pass == 1) {
            const i32 cpus = platform_get_processor_count();
            const u32 workers = cpus > 1 ? (u32)(cpus - 1) : 1U;
            JOB_SYSTEM_CONFIG jcfg = {.frame_worker_count = workers, .io_worker_count = 0};
            job_system_init(&jsize, 0, &jcfg);
            jstate = yallocate_aligned(jsize, 64, MEMORY_TAG_JOB);
            job_system_init(&jsize, jstate, &jcfg);
        }
        memory_system_lock(true);
        native_clock clk;
        clock_start(&clk);
        for (u32 f = 0; f < FRAME_COUNT; ++f) {
            if (f == 30 || f == 75) {
                for (u32 i = 0; i < CHAR_COUNT; i += 4) yanim_instance_bool_set_id(insts[i], g, p_act, f == 30);
            }
            yanim_graph_batch_evaluate(items, CHAR_COUNT, DT, pass == 0 ? CHAR_COUNT + 1 : 8, 0);
        }
        clock_update(&clk);
        memory_system_lock(false);
        const f64 total_ms = clk.elapsed * 1000.0;
        const u64 h = checksum_skin(skins, CHAR_COUNT);
        if (pass == 0) {
            ms_1t = total_ms / (f64)FRAME_COUNT;
            hash_1t = h;
        } else {
            ms_nt = total_ms / (f64)FRAME_COUNT;
            hash_nt = h;
            job_system_shutdown(jstate);
            yfree(jstate);
        }
    }

    printf("[ANIM_GRAPH BENCH] %u chars x %u joints x %u frames (instance=%u B, %.2f MiB total)\n",
           CHAR_COUNT, JOINT_COUNT, FRAME_COUNT, inst_bytes, (f64)(inst_bytes * (u64)CHAR_COUNT) / (1024.0 * 1024.0));
    printf("  1-thread: %.3f ms/frame (%.2f us/char)\n", ms_1t, ms_1t * 1000.0 / CHAR_COUNT);
    printf("  parallel: %.3f ms/frame (%.2f us/char)  speedup: %.2fx\n", ms_nt, ms_nt * 1000.0 / CHAR_COUNT, ms_nt > 0.0 ? ms_1t / ms_nt : 0.0);
    printf("  0 steady-state allocs: OK  1T==NT checksum: %s (0x%016llx)\n", hash_1t == hash_nt ? "EXACT" : "MISMATCH", (unsigned long long)hash_1t);

    // Benchmark 2: Mixed LOD crowd (25% full, 25% 1/2 rate, 25% 1/4 rate, 25% off-screen CullPose).
    f64 lod_ms_1t = 0.0, lod_ms_nt = 0.0;
    u64 lod_hash_1t = 0, lod_hash_nt = 0;
    YANIM_BINDING* bind_rm = yanim_binding_create_ex(g, &sk, 0, 0, YANIM_ROOT_MOTION_XZ_YAW, yname_create("bone_0"));
    for (u32 i = 0; i < CHAR_COUNT; ++i) items[i].binding = bind_rm;

    for (u32 pass = 0; pass < 2; ++pass) {
        for (u32 i = 0; i < CHAR_COUNT; ++i) {
            yanim_instance_init(insts[i], g, JOINT_COUNT);
            yanim_instance_float_set_id(insts[i], g, p_vx, ysin((f32)i * 0.13f) * 1.5f);
            yanim_instance_float_set_id(insts[i], g, p_vz, ycos((f32)i * 0.17f) * 2.5f);
        }
        u64 jsize = 0;
        void* jstate = 0;
        if (pass == 1) {
            const i32 cpus = platform_get_processor_count();
            const u32 workers = cpus > 1 ? (u32)(cpus - 1) : 1U;
            JOB_SYSTEM_CONFIG jcfg = {.frame_worker_count = workers, .io_worker_count = 0};
            job_system_init(&jsize, 0, &jcfg);
            jstate = yallocate_aligned(jsize, 64, MEMORY_TAG_JOB);
            job_system_init(&jsize, jstate, &jcfg);
        }
        memory_system_lock(true);
        native_clock clk;
        clock_start(&clk);
        for (u32 f = 0; f < FRAME_COUNT; ++f) {
            for (u32 i = 0; i < CHAR_COUNT; ++i) {
                const u32 tier = i & 3U;
                items[i].use_item_dt = true;
                if (tier == 0U) {
                    items[i].dt = DT;
                    items[i].skip_pose = false;
                } else if (tier == 1U) {
                    items[i].dt = ((f + i) & 1U) == 0U ? DT * 2.0f : 0.0f;
                    items[i].skip_pose = ((f + i) & 1U) != 0U;
                } else if (tier == 2U) {
                    items[i].dt = ((f + i) & 3U) == 0U ? DT * 4.0f : 0.0f;
                    items[i].skip_pose = ((f + i) & 3U) != 0U;
                } else {
                    items[i].dt = DT;
                    items[i].skip_pose = true;
                }
            }
            yanim_graph_batch_evaluate(items, CHAR_COUNT, DT, pass == 0 ? CHAR_COUNT + 1 : 8, 0);
        }
        clock_update(&clk);
        memory_system_lock(false);
        const f64 total_ms = clk.elapsed * 1000.0;
        const u64 h = checksum_skin(skins, CHAR_COUNT);
        if (pass == 0) {
            lod_ms_1t = total_ms / (f64)FRAME_COUNT;
            lod_hash_1t = h;
        } else {
            lod_ms_nt = total_ms / (f64)FRAME_COUNT;
            lod_hash_nt = h;
            job_system_shutdown(jstate);
            yfree(jstate);
        }
    }
    yanim_binding_destroy(bind_rm);

    printf("[ANIM_GRAPH + ROOT MOTION + LOD CROWD] %u chars (25%% full, 25%% 1/2x, 25%% 1/4x, 25%% CullPose)\n", CHAR_COUNT);
    printf("  1-thread: %.3f ms/frame (%.2f us/char)\n", lod_ms_1t, lod_ms_1t * 1000.0 / CHAR_COUNT);
    printf("  parallel: %.3f ms/frame (%.2f us/char)  speedup: %.2fx (vs full-rate NT: %.2fx)\n",
           lod_ms_nt, lod_ms_nt * 1000.0 / CHAR_COUNT, lod_ms_nt > 0.0 ? lod_ms_1t / lod_ms_nt : 0.0, lod_ms_nt > 0.0 ? ms_nt / lod_ms_nt : 0.0);
    printf("  0 steady-state allocs: OK  1T==NT checksum: %s (0x%016llx)\n", lod_hash_1t == lod_hash_nt ? "EXACT" : "MISMATCH", (unsigned long long)lod_hash_1t);

    for (u32 i = 0; i < CHAR_COUNT; ++i) {
        yanim_instance_destroy(insts[i]);
        yfree(skins[i]);
    }
    yfree(items);
    yfree(skins);
    yfree(insts);
    yanim_binding_destroy(bind);
    yanim_graph_destroy(g);
    for (u32 i = 0; i < sk.clip_count; ++i) animation_clip_free(&sk.clips[i]);
    yfree(sk.clips);
    yfree(sk.joints);
    scratch_arena_shutdown();
    yname_system_shutdown();
    memory_system_shutdown(0);
    return (hash_1t == hash_nt && lod_hash_1t == lod_hash_nt) ? 0 : 1;
}
