#include "yanim_graph_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <animation/yanim_blend.h>
#include <animation/yanim_graph.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <math/ymath.h>
#include <systems/animation_clip.h>
#include <systems/animation_system.h>
#include <systems/job_system.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

//START Procedural test skeleton: root -> hips -> spine -> chest -> head, arm_l
enum { B_ROOT = 0, B_HIPS, B_SPINE, B_CHEST, B_HEAD, B_ARM_L, B_COUNT };

static SKELETON make_test_skeleton(void) {
    static const char* const names[B_COUNT] = {"root", "hips", "spine", "chest", "head", "arm_l"};
    static const i32 parents[B_COUNT] = {-1, B_ROOT, B_HIPS, B_SPINE, B_CHEST, B_CHEST};
    SKELETON sk = {0};
    sk.joint_count = B_COUNT;
    sk.joints = yallocate_aligned(sizeof(SKELETON_JOINT) * B_COUNT, 16, MEMORY_TAG_RESOURCE);
    yzero_memory(sk.joints, sizeof(SKELETON_JOINT) * B_COUNT);
    for (u32 i = 0; i < B_COUNT; ++i) {
        strncpy(sk.joints[i].name, names[i], SKELETON_NAME_MAX_LENGTH - 1);
        sk.joints[i].parent = parents[i];
        sk.joints[i].parent_offset = Matrice4_identity();
        sk.joints[i].inverse_bind = Matrice4_identity();
        sk.joints[i].rotation = (Quaternion){{{0, 0, 0, 1}}};
        sk.joints[i].scale = (Vector3){{{1, 1, 1}}};
    }
    return sk;
}

static void add_rot_clip(SKELETON* sk, const char* name, u32 joint, Vector3 axis, f32 angle0, f32 angle1, f32 duration, b8 with_step_events, f32 step0, f32 step1) {
    const u32 idx = sk->clip_count++;
    ANIMATION_CLIP* clips = yallocate_aligned(sizeof(ANIMATION_CLIP) * sk->clip_count, 16, MEMORY_TAG_RESOURCE);
    if (idx) {
        memcpy(clips, sk->clips, sizeof(ANIMATION_CLIP) * idx);
        yfree(sk->clips);
    }
    sk->clips = clips;
    ANIMATION_CLIP* c = &sk->clips[idx];
    animation_clip_init(c, name);
    const Quaternion q0 = Quaternion_from_axis_angle(axis, angle0, true);
    const Quaternion q1 = Quaternion_from_axis_angle(axis, angle1, true);
    animation_clip_key_set(c, joint, ANIMATION_PATH_ROTATION, 0.0f, q0.elements);
    animation_clip_key_set(c, joint, ANIMATION_PATH_ROTATION, duration, q1.elements);
    c->duration = duration;
    if (with_step_events) {
        ANIMATION_EVENT e0 = {.time = step0, .volume = 1.0f};
        ANIMATION_EVENT e1 = {.time = step1, .volume = 1.0f};
        strncpy(e0.name, "step", SKELETON_NAME_MAX_LENGTH - 1);
        strncpy(e1.name, "step", SKELETON_NAME_MAX_LENGTH - 1);
        animation_clip_event_add(c, &e0);
        animation_clip_event_add(c, &e1);
    }
}

static void add_pos_clip(SKELETON* sk, const char* name, u32 joint, Vector3 p0, Vector3 p1, f32 duration) {
    const u32 idx = sk->clip_count++;
    ANIMATION_CLIP* clips = yallocate_aligned(sizeof(ANIMATION_CLIP) * sk->clip_count, 16, MEMORY_TAG_RESOURCE);
    if (idx) {
        memcpy(clips, sk->clips, sizeof(ANIMATION_CLIP) * idx);
        yfree(sk->clips);
    }
    sk->clips = clips;
    ANIMATION_CLIP* c = &sk->clips[idx];
    animation_clip_init(c, name);
    animation_clip_key_set(c, joint, ANIMATION_PATH_TRANSLATION, 0.0f, p0.elements);
    animation_clip_key_set(c, joint, ANIMATION_PATH_TRANSLATION, duration, p1.elements);
    c->duration = duration;
}

static void free_test_skeleton(SKELETON* sk) {
    for (u32 i = 0; i < sk->clip_count; ++i) animation_clip_free(&sk->clips[i]);
    if (sk->clips) yfree(sk->clips);
    if (sk->joints) yfree(sk->joints);
    *sk = (SKELETON){0};
}

static u64 hash_poses(const JOINT_POSE* p, u32 count) {
    u64 h = 14695981039346656037ULL;
    const u8* bytes = (const u8*)p;
    for (u64 i = 0; i < sizeof(JOINT_POSE) * count; ++i) {
        h ^= bytes[i];
        h *= 1099511628211ULL;
    }
    return h;
}
//END Procedural test skeleton

static u8 test_blend1d_and_2d_gradient_bands(void) {
    // 1D sorted, clamped, and duplicate x.
    const f32 pts1[] = {0.0f, 1.0f, 1.0f, 3.0f};
    YANIM_BLEND_WEIGHT w1[2];
    u32 wc1 = 0;
    yanim_blend1d_weights(pts1, 4, -2.0f, w1, &wc1);
    expect_should_be(1U, wc1);
    expect_should_be(0U, w1[0].index);
    expect_float_to_be(1.0f, w1[0].weight);

    yanim_blend1d_weights(pts1, 4, 0.25f, w1, &wc1);
    expect_should_be(2U, wc1);
    expect_float_to_be(0.75f, w1[0].weight);
    expect_float_to_be(0.25f, w1[1].weight);

    yanim_blend1d_weights(pts1, 4, 1.0f, w1, &wc1);
    expect_should_be(1U, wc1);
    expect_float_to_be(1.0f, w1[0].weight);

    yanim_blend1d_weights(pts1, 4, 2.0f, w1, &wc1);
    expect_should_be(2U, wc1);
    expect_float_to_be(0.5f, w1[0].weight);
    expect_float_to_be(0.5f, w1[1].weight);

    // 2D Cartesian (collinear points + center + exact hit).
    const Vector2 cart[] = {{{0, 0}}, {{1, 0}}, {{2, 0}}, {{0, 1}}, {{-1, 0}}, {{0, -1}}};
    YANIM_BLEND_WEIGHT w2[YANIM_BLEND2D_MAX_ACTIVE];
    u32 wc2 = 0;
    yanim_blend2d_weights(cart, 6, (Vector2){{{1, 0}}}, YANIM_BLEND2D_CARTESIAN, w2, &wc2);
    expect_should_be(1U, wc2);
    expect_should_be(1U, w2[0].index);
    expect_float_to_be(1.0f, w2[0].weight);

    yanim_blend2d_weights(cart, 6, (Vector2){{{0.5f, 0.5f}}}, YANIM_BLEND2D_CARTESIAN, w2, &wc2);
    expect_to_be_true(wc2 >= 2U && wc2 <= YANIM_BLEND2D_MAX_ACTIVE);
    f32 sum = 0.0f;
    for (u32 i = 0; i < wc2; ++i) sum += w2[i].weight;
    expect_float_to_be(1.0f, sum);

    // 2D Directional (8-way ring + center idle).
    const Vector2 dir[] = {{{0, 0}}, {{0, 1}}, {{1, 0}}, {{0, -1}}, {{-1, 0}}, {{0, 2}}, {{2, 0}}};
    yanim_blend2d_weights(dir, 7, (Vector2){{{0.7f, 0.7f}}}, YANIM_BLEND2D_DIRECTIONAL, w2, &wc2);
    expect_to_be_true(wc2 >= 2U && wc2 <= YANIM_BLEND2D_MAX_ACTIVE);
    sum = 0.0f;
    for (u32 i = 0; i < wc2; ++i) sum += w2[i].weight;
    expect_float_to_be(1.0f, sum);

    // Exact directional match on outer ring.
    yanim_blend2d_weights(dir, 7, (Vector2){{{0, 2}}}, YANIM_BLEND2D_DIRECTIONAL, w2, &wc2);
    expect_should_be(1U, wc2);
    expect_should_be(5U, w2[0].index);
    expect_float_to_be(1.0f, w2[0].weight);
    return true;
}

static u8 test_feathered_mask_and_sync_markers(void) {
    SKELETON sk = make_test_skeleton();
    // Fade depth 1 starting at spine -> spine=0.5, chest=1.0, head=1.0, arm_l=1.0; root=0, hips=0.
    const YANIM_MASK_RULE rules[] = {{.joint = yname_create("spine"), .weight = 1.0f, .fade_depth = 1, .include_children = true}};
    f32 weights[B_COUNT];
    u64 bits[1];
    YANIM_BONE_MASK mask;
    yanim_bone_mask_build(&sk, rules, 1, weights, bits, &mask);
    expect_should_be(4U, mask.active_count);
    expect_to_be_false(yanim_bone_mask_is_active(&mask, B_ROOT));
    expect_to_be_false(yanim_bone_mask_is_active(&mask, B_HIPS));
    expect_to_be_true(yanim_bone_mask_is_active(&mask, B_SPINE));
    expect_float_to_be(0.5f, weights[B_SPINE]);
    expect_float_to_be(1.0f, weights[B_CHEST]);
    expect_float_to_be(1.0f, weights[B_HEAD]);
    expect_float_to_be(1.0f, weights[B_ARM_L]);

    // Child override disables head.
    const YANIM_MASK_RULE rules2[] = {
        {.joint = yname_create("spine"), .weight = 1.0f, .fade_depth = 0, .include_children = true},
        {.joint = yname_create("head"), .weight = 0.0f, .fade_depth = 0, .include_children = false},
    };
    yanim_bone_mask_build(&sk, rules2, 2, weights, bits, &mask);
    expect_should_be(3U, mask.active_count);
    expect_to_be_false(yanim_bone_mask_is_active(&mask, B_HEAD));

    // Sync markers: walk has steps at 0.2 and 0.7 (dur 1.0), run at 0.1 and 0.6 (dur 0.8).
    add_rot_clip(&sk, "Walk", B_HIPS, Vector3_up(), 0, 1, 1.0f, true, 0.2f, 0.7f);
    add_rot_clip(&sk, "Run", B_HIPS, Vector3_up(), 0, 1, 0.8f, true, 0.1f, 0.6f);
    const yname marker = yname_create("step");
    // Halfway between walk step 0 (0.2) and step 1 (0.7) is 0.45 -> halfway between run 0.1 and 0.6 is 0.35.
    const f32 synced = yanim_sync_time_from_leader(&sk.clips[0], 0.45f, &sk.clips[1], &marker, 1);
    expect_float_to_be(0.35f, synced);
    // Fallback without markers: normalized phase (0.5 / 1.0) * 0.8 = 0.4.
    const f32 fallback = yanim_sync_time_from_leader(&sk.clips[0], 0.5f, &sk.clips[1], 0, 0);
    expect_float_to_be(0.4f, fallback);

    free_test_skeleton(&sk);
    return true;
}

static u8 test_mesh_space_vs_local_additive(void) {
    SKELETON sk = make_test_skeleton();
    JOINT_POSE rest[B_COUNT], base[B_COUNT], add_p[B_COUNT], out_local[B_COUNT], out_mesh[B_COUNT];
    animation_pose_rest(&sk, rest);
    animation_pose_rest(&sk, base);
    animation_pose_rest(&sk, add_p);

    // Base twists spine 90° around Y.
    base[B_SPINE].rotation = Quaternion_from_axis_angle(Vector3_up(), Y_HALF_PI, true);
    // Additive pitches head 30° around X (relative to rest).
    const f32 pitch = deg_to_rad(30.0f);
    add_p[B_HEAD].rotation = Quaternion_from_axis_angle(Vector3_right(), pitch, true);

    yanim_pose_apply_additive(&sk, base, add_p, rest, 1.0f, YANIM_ADDITIVE_LOCAL, 0, out_local);
    yanim_pose_apply_additive(&sk, base, add_p, rest, 1.0f, YANIM_ADDITIVE_MESH, 0, out_mesh);

    Matrice4 jm_local[B_COUNT], jm_mesh[B_COUNT];
    animation_pose_matrices(&sk, out_local, jm_local, 0);
    animation_pose_matrices(&sk, out_mesh, jm_mesh, 0);

    // Forward (-Z) rotated by mesh-space Rx(30°) on top of Ry(90°) yields a different world up tilt than local Rx(30°).
    // Check world Z axis of head: mesh-space applies Rx(30°) in mesh space, so world X component stays cos(30°) rotated...
    // Verify via forward vector (0, 0, 1):
    // Ry(90°) * (0,0,1) = (1, 0, 0). Then Rx(30°) * (1, 0, 0) = (1, 0, 0)! (Pitch around mesh X doesn't tip a side-facing bone!)
    // Whereas local Rx(30°) * (0,0,1) = (0, -sin30, cos30), then Ry(90°) = (cos30, -sin30, 0) (tips down!).
    const Vector3 local_fwd = Vector3_multiply_Matrice4((Vector3){{{0, 0, 1}}}, jm_local[B_HEAD]);
    const Vector3 mesh_fwd = Vector3_multiply_Matrice4((Vector3){{{0, 0, 1}}}, jm_mesh[B_HEAD]);
    expect_float_to_be(1.0f, mesh_fwd.x);
    expect_float_to_be(0.0f, mesh_fwd.y);
    expect_to_be_true(fabsf(local_fwd.y) > 0.4f);

    free_test_skeleton(&sk);
    return true;
}

static u8 test_graph_roundtrip_and_cycle_reject(void) {
    const char* src =
        "!version = 1\n"
        "id = \"11111111-2222-4333-8444-555555555555\"\n"
        "output = \"upper_slot\"\n"
        "\n"
        "[param name=\"speed\"]\n"
        "type = \"float\"\n"
        "min = 0\n"
        "max = 6\n"
        "\n"
        "[param name=\"jump\"]\n"
        "type = \"trigger\"\n"
        "\n"
        "[mask name=\"Upper\"]\n"
        "rules = [{ fade_depth = 1, include_children = true, joint = \"spine\", weight = 1 }]\n"
        "\n"
        "[node name=\"loco\" type=\"blend_1d\"]\n"
        "param = \"speed\"\n"
        "samples = [{ clip = \"Idle\", x = 0 }, { clip = \"Walk\", x = 2 }]\n"
        "\n"
        "[node name=\"sm\" type=\"state_machine\"]\n"
        "entry = \"ground\"\n"
        "\n"
        "[node name=\"upper_slot\" type=\"slot\"]\n"
        "blend_in = 0.1\n"
        "blend_out = 0.15\n"
        "mask = \"Upper\"\n"
        "slot = \"Upper\"\n"
        "source = \"sm\"\n"
        "\n"
        "[state machine=\"sm\" name=\"ground\"]\n"
        "node = \"loco\"\n"
        "\n"
        "[state machine=\"sm\" name=\"jump\"]\n"
        "clip = \"Jump\"\n"
        "loop = false\n"
        "\n"
        "[transition machine=\"sm\" from=\"*\" to=\"jump\"]\n"
        "conditions = [{ op = \"triggered\", param = \"jump\" }]\n"
        "duration = 0.1\n"
        "priority = 5\n";

    YANIM_GRAPH* g1 = yanim_graph_parse(src, strlen(src), "test_rt.y_anim_graph");
    expect_to_be_true(g1 != 0);
    expect_to_be_true(g1->is_compiled);
    expect_should_be(2U, g1->param_count);
    expect_should_be(1U, g1->mask_count);
    expect_should_be(3U, g1->node_count);

    u64 len1 = 0, len2 = 0;
    char* w1 = yanim_graph_write(g1, &len1);
    expect_to_be_true(w1 != 0 && len1 > 0);
    YANIM_GRAPH* g2 = yanim_graph_parse(w1, len1, "test_rt2.y_anim_graph");
    expect_to_be_true(g2 != 0);
    char* w2 = yanim_graph_write(g2, &len2);
    expect_to_be_true(w2 != 0 && len2 == len1 && strcmp(w1, w2) == 0);
    yfree(w1);
    yfree(w2);
    yanim_graph_destroy(g1);
    yanim_graph_destroy(g2);

    // Cycle detection must reject safely.
    const char* cyclic =
        "!version = 1\n"
        "output = \"a\"\n"
        "[node name=\"a\" type=\"layered\"]\nbase = \"b\"\noverlay = \"b\"\n"
        "[node name=\"b\" type=\"layered\"]\nbase = \"a\"\noverlay = \"a\"\n";
    YANIM_GRAPH* gc = yanim_graph_parse(cyclic, strlen(cyclic), "cycle.y_anim_graph");
    expect_to_be_true(gc == 0);
    return true;
}

static u8 test_dead_blend_slot_overrides_snapshot_and_zero_alloc(void) {
    SKELETON sk = make_test_skeleton();
    add_pos_clip(&sk, "A", B_HIPS, (Vector3){{{0, 0, 0}}}, (Vector3){{{10, 0, 0}}}, 1.0f);
    add_pos_clip(&sk, "B", B_HIPS, (Vector3){{{0, 5, 0}}}, (Vector3){{{0, 5, 0}}}, 1.0f);
    add_pos_clip(&sk, "B_Alt", B_HIPS, (Vector3){{{0, 9, 0}}}, (Vector3){{{0, 9, 0}}}, 1.0f);
    add_rot_clip(&sk, "Cheer", B_ARM_L, Vector3_forward(), 0.0f, Y_HALF_PI, 0.5f, false, 0, 0);

    YANIM_GRAPH_BUILDER* b = yanim_graph_builder_create(ASSET_ID_NONE);
    const YANIM_PARAM_ID p_go = yanim_graph_builder_param_add(b, "go", YANIM_PARAM_BOOL, (YANIM_PARAM_VALUE){.b = false}, 0, 0);
    const YANIM_MASK_RULE ur[] = {{.joint = yname_create("chest"), .weight = 1.0f, .fade_depth = 0, .include_children = true}};
    yanim_graph_builder_mask_add(b, "Upper", ur, 1);
    const u16 sm = yanim_graph_builder_node_state_machine(b, "sm", "a");
    yanim_graph_builder_sm_state_add(b, sm, "a", YANIM_NODE_NONE, "A", true, 1.0f, 0);
    yanim_graph_builder_sm_state_add(b, sm, "b", YANIM_NODE_NONE, "B", true, 1.0f, 0);
    const YANIM_CONDITION cond_go = {.param = p_go, .op = YANIM_CMP_IS_TRUE};
    const YANIM_CONDITION cond_back = {.param = p_go, .op = YANIM_CMP_IS_FALSE};
    yanim_graph_builder_sm_transition_add(b, sm, "a", "b", 0.25f, YANIM_TRANSITION_DEAD_BLEND, 1, false, 0, false, false, &cond_go, 1);
    yanim_graph_builder_sm_transition_add(b, sm, "b", "a", 0.25f, YANIM_TRANSITION_CROSSFADE, 1, false, 0, false, false, &cond_back, 1);
    const u16 slot = yanim_graph_builder_node_slot(b, "slot_node", "Upper", sm, "Upper", 0.05f, 0.05f, YANIM_ADDITIVE_NONE, YANIM_REF_REST);
    yanim_graph_builder_output_set(b, slot);
    YANIM_GRAPH* g = yanim_graph_compile(b);
    yanim_graph_builder_destroy(b);
    expect_to_be_true(g != 0);

    YANIM_BINDING* bind = yanim_binding_create(g, &sk, 0, 0);
    YANIM_INSTANCE* inst = yanim_instance_create(g, B_COUNT);
    JOINT_POSE pose[B_COUNT];
    JOINT_POSE pose2[B_COUNT];

    // Zero steady-state heap allocations during evaluation!
    memory_system_lock(true);
    yanim_graph_evaluate(g, bind, &sk, inst, 0.0f, pose, 0, 0, 0, 0);
    yanim_graph_evaluate(g, bind, &sk, inst, 0.1f, pose, 0, 0, 0, 0);
    yanim_graph_evaluate(g, bind, &sk, inst, 0.1f, pose, 0, 0, 0, 0);
    memory_system_lock(false);
    expect_float_to_be(2.0f, pose[B_HIPS].translation.x);

    // Trigger dead-blend transition A -> B, verify smooth continuity (no jump to y=5 on first frame).
    memory_system_lock(true);
    yanim_instance_bool_set_id(inst, g, p_go, true);
    yanim_graph_evaluate(g, bind, &sk, inst, 0.016f, pose, 0, 0, 0, 0);
    memory_system_lock(false);
    expect_should_be(yname_hash("b"), yanim_instance_sm_state_get(inst, g, yname_hash("sm")));
    expect_to_be_true(pose[B_HIPS].translation.y < 1.0f && pose[B_HIPS].translation.x > 1.9f);

    // Snapshot & restore determinism via plain memcpy.
    u8* snap = yallocate_aligned(inst->total_bytes, 16, MEMORY_TAG_SCENE);
    yanim_instance_snapshot_copy(snap, inst);
    const u64 h_snap = yanim_instance_hash(inst);

    memory_system_lock(true);
    for (u32 i = 0; i < 10; ++i) yanim_graph_evaluate(g, bind, &sk, inst, 0.02f, pose, 0, 0, 0, 0);
    // Restore and re-run -> bit-exact match.
    memcpy(inst, snap, inst->total_bytes);
    const u64 h_restored = yanim_instance_hash(inst);
    for (u32 i = 0; i < 10; ++i) yanim_graph_evaluate(g, bind, &sk, inst, 0.02f, pose2, 0, 0, 0, 0);
    memory_system_lock(false);
    expect_should_be(h_snap, h_restored);
    expect_should_be(hash_poses(pose, B_COUNT), hash_poses(pose2, B_COUNT));
    expect_to_be_true(pose[B_HIPS].translation.y > 4.0f);

    // Finish the A->B dead-blend transition so hips settles at B (y=5.0), then test slot isolation.
    memory_system_lock(true);
    yanim_graph_evaluate(g, bind, &sk, inst, 0.1f, pose, 0, 0, 0, 0);
    const f32 hips_y_before = pose[B_HIPS].translation.y;
    const b8 slot_started = yanim_instance_slot_play(inst, g, &sk, yname_hash("Upper"), "Cheer", 0.05f, 0.05f, 1.0f);
    yanim_graph_evaluate(g, bind, &sk, inst, 0.2f, pose, 0, 0, 0, 0);
    const b8 slot_active = yanim_instance_slot_is_playing(inst, g, yname_hash("Upper"));
    memory_system_lock(false);
    expect_float_to_be(5.0f, hips_y_before);
    expect_to_be_true(slot_started);
    expect_float_to_be(hips_y_before, pose[B_HIPS].translation.y);
    expect_to_be_true(fabsf(pose[B_ARM_L].rotation.z) > 0.1f);
    expect_to_be_true(slot_active);

    // Dynamic clip override swaps B -> B_Alt without resetting playback.
    const YANIM_CLIP_OVERRIDE ov = {.clip = yname_create("B"), .replacement = yname_create("B_Alt")};
    yanim_binding_rebind(bind, g, &sk, &ov, 1);
    memory_system_lock(true);
    yanim_graph_evaluate(g, bind, &sk, inst, 0.05f, pose, 0, 0, 0, 0);
    memory_system_lock(false);
    expect_float_to_be(9.0f, pose[B_HIPS].translation.y);

    // Crossfade transition back to A: starts seamlessly at B_Alt (9.0), midpoint at dt=0.125s is 4.5.
    memory_system_lock(true);
    yanim_instance_bool_set_id(inst, g, p_go, false);
    yanim_graph_evaluate(g, bind, &sk, inst, 0.016f, pose, 0, 0, 0, 0);
    const f32 crossfade_start_y = pose[B_HIPS].translation.y;
    yanim_graph_evaluate(g, bind, &sk, inst, 0.125f, pose, 0, 0, 0, 0);
    memory_system_lock(false);
    expect_float_to_be(9.0f, crossfade_start_y);
    expect_to_be_true(pose[B_HIPS].translation.y > 2.0f && pose[B_HIPS].translation.y < 7.0f);

    // Rapid chained dead-blend interrupts (A -> B -> A mid-transition) remain continuous and finite with zero allocs.
    memory_system_lock(true);
    yanim_instance_bool_set_id(inst, g, p_go, true);
    yanim_graph_evaluate(g, bind, &sk, inst, 0.016f, pose, 0, 0, 0, 0);
    yanim_instance_bool_set_id(inst, g, p_go, false);
    yanim_graph_evaluate(g, bind, &sk, inst, 0.016f, pose, 0, 0, 0, 0);
    yanim_instance_bool_set_id(inst, g, p_go, true);
    yanim_graph_evaluate(g, bind, &sk, inst, 0.016f, pose, 0, 0, 0, 0);
    memory_system_lock(false);
    for (u32 j = 0; j < B_COUNT; ++j) {
        expect_to_be_true(isfinite(pose[j].translation.x) && isfinite(pose[j].translation.y) && isfinite(pose[j].translation.z));
        expect_to_be_true(isfinite(pose[j].rotation.x) && isfinite(pose[j].rotation.y) && isfinite(pose[j].rotation.z) && isfinite(pose[j].rotation.w));
    }

    yfree(snap);
    yanim_instance_destroy(inst);
    yanim_binding_destroy(bind);
    yanim_graph_destroy(g);
    free_test_skeleton(&sk);
    return true;
}

static u8 test_parallel_batch_determinism(void) {
    SKELETON sk = make_test_skeleton();
    add_rot_clip(&sk, "Idle", B_SPINE, Vector3_up(), 0, 0.2f, 1.0f, false, 0, 0);
    add_rot_clip(&sk, "Walk", B_SPINE, Vector3_up(), 0, 1.0f, 1.0f, true, 0.2f, 0.7f);
    add_rot_clip(&sk, "Run", B_SPINE, Vector3_up(), 0, 2.0f, 0.6f, true, 0.1f, 0.4f);

    YANIM_GRAPH_BUILDER* b = yanim_graph_builder_create(ASSET_ID_NONE);
    const YANIM_PARAM_ID p_spd = yanim_graph_builder_param_add(b, "speed", YANIM_PARAM_FLOAT, (YANIM_PARAM_VALUE){.f = 0}, 0, 5);
    const YANIM_BLEND1D_SAMPLE s[] = {{.x = 0, .clip = yname_create("Idle"), .child_node = YANIM_NODE_NONE}, {.x = 1, .clip = yname_create("Walk"), .child_node = YANIM_NODE_NONE}, {.x = 4, .clip = yname_create("Run"), .child_node = YANIM_NODE_NONE}};
    const yname marker = yname_create("step");
    const u16 loco = yanim_graph_builder_node_blend1d(b, "loco", "speed", s, 3, "loco", &marker, 1, YANIM_EVENT_LEADER);
    yanim_graph_builder_output_set(b, loco);
    YANIM_GRAPH* g = yanim_graph_compile(b);
    yanim_graph_builder_destroy(b);
    YANIM_BINDING* bind = yanim_binding_create(g, &sk, 0, 0);

    const u32 N = 64;
    YANIM_INSTANCE* inst_1t[64];
    YANIM_INSTANCE* inst_nt[64];
    JOINT_POSE poses_1t[64][B_COUNT];
    JOINT_POSE poses_nt[64][B_COUNT];
    YANIM_GRAPH_BATCH_ITEM items_1t[64];
    YANIM_GRAPH_BATCH_ITEM items_nt[64];
    for (u32 i = 0; i < N; ++i) {
        inst_1t[i] = yanim_instance_create(g, B_COUNT);
        inst_nt[i] = yanim_instance_create(g, B_COUNT);
        yanim_instance_float_set_id(inst_1t[i], g, p_spd, (f32)i * 0.07f);
        yanim_instance_float_set_id(inst_nt[i], g, p_spd, (f32)i * 0.07f);
        items_1t[i] = (YANIM_GRAPH_BATCH_ITEM){.graph = g, .binding = bind, .skeleton = &sk, .instance = inst_1t[i], .out_pose = poses_1t[i]};
        items_nt[i] = (YANIM_GRAPH_BATCH_ITEM){.graph = g, .binding = bind, .skeleton = &sk, .instance = inst_nt[i], .out_pose = poses_nt[i]};
    }

    // 1-thread baseline (inline).
    for (u32 t = 0; t < 10; ++t) yanim_graph_batch_evaluate(items_1t, N, 0.03f, N + 1, 0);

    // Parallel run.
    u64 jsize = 0;
    JOB_SYSTEM_CONFIG jcfg = {.frame_worker_count = 3, .io_worker_count = 0};
    job_system_init(&jsize, 0, &jcfg);
    void* jstate = yallocate_aligned(jsize, 64, MEMORY_TAG_JOB);
    expect_to_be_true(job_system_init(&jsize, jstate, &jcfg));
    for (u32 t = 0; t < 10; ++t) yanim_graph_batch_evaluate(items_nt, N, 0.03f, 4, 0);
    job_system_shutdown(jstate);
    yfree(jstate);

    for (u32 i = 0; i < N; ++i) {
        expect_should_be(hash_poses(poses_1t[i], B_COUNT), hash_poses(poses_nt[i], B_COUNT));
        expect_should_be(items_1t[i].event_count, items_nt[i].event_count);
        yanim_instance_destroy(inst_1t[i]);
        yanim_instance_destroy(inst_nt[i]);
    }
    yanim_binding_destroy(bind);
    yanim_graph_destroy(g);
    free_test_skeleton(&sk);
    return true;
}

void yanim_graph_register_tests(void) {
    test_manager_register_test(test_blend1d_and_2d_gradient_bands, "yanim_graph: 1D & 2D gradient band weights");
    test_manager_register_test(test_feathered_mask_and_sync_markers, "yanim_graph: feathered bone mask & event sync markers");
    test_manager_register_test(test_mesh_space_vs_local_additive, "yanim_graph: mesh-space vs local-space additive");
    test_manager_register_test(test_graph_roundtrip_and_cycle_reject, "yanim_graph: ytext round-trip & cycle reject");
    test_manager_register_test(test_dead_blend_slot_overrides_snapshot_and_zero_alloc, "yanim_graph: dead-blend, slot, overrides, snapshot & zero alloc");
    test_manager_register_test(test_parallel_batch_determinism, "yanim_graph: parallel batch 1T == NT determinism");
}
