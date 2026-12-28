#include "yanim_root_motion_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <animation/yanim_graph.h>
#include <animation/yanim_root_motion.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <math/ymath.h>
#include <systems/animation_clip.h>
#include <systems/animation_system.h>
#include <systems/job_system.h>

#include <math.h>
#include <string.h>

static void make_rm_skeleton(SKELETON* sk, SKELETON_JOINT joints[3]) {
    memset(sk, 0, sizeof(*sk));
    memset(joints, 0, sizeof(SKELETON_JOINT) * 3U);
    strcpy(joints[0].name, "root");
    joints[0].parent = -1;
    joints[0].parent_offset = Matrice4_identity();
    joints[0].inverse_bind = Matrice4_identity();
    joints[0].rotation = Quaternion_identity();
    joints[0].scale = Vector3_one();
    strcpy(joints[1].name, "spine");
    joints[1].parent = 0;
    joints[1].parent_offset = Matrice4_identity();
    joints[1].inverse_bind = Matrice4_identity();
    joints[1].rotation = Quaternion_identity();
    joints[1].scale = Vector3_one();
    strcpy(joints[2].name, "hand");
    joints[2].parent = 1;
    joints[2].parent_offset = Matrice4_identity();
    joints[2].inverse_bind = Matrice4_identity();
    joints[2].rotation = Quaternion_identity();
    joints[2].scale = Vector3_one();
    sk->joint_count = 3U;
    sk->joints = joints;
}

static void add_linear_walk_clip(ANIMATION_CLIP* c, const char* name, f32 dur, f32 dist_z, f32 bob_y) {
    animation_clip_init(c, name);
    const f32 p0[3] = {0.0f, 0.0f, 0.0f};
    const f32 p1[3] = {0.0f, bob_y, dist_z * 0.5f};
    const f32 p2[3] = {0.0f, 0.0f, dist_z};
    animation_clip_key_set(c, 0U, ANIMATION_PATH_TRANSLATION, 0.0f, p0);
    animation_clip_key_set(c, 0U, ANIMATION_PATH_TRANSLATION, dur * 0.5f, p1);
    animation_clip_key_set(c, 0U, ANIMATION_PATH_TRANSLATION, dur, p2);
    c->duration = dur;
}

static u8 root_motion_xz_yaw_and_strip(void) {
    SKELETON sk;
    SKELETON_JOINT joints[3];
    make_rm_skeleton(&sk, joints);
    ANIMATION_CLIP walk;
    add_linear_walk_clip(&walk, "Walk", 1.0f, 4.0f, 0.2f);
    // Add yaw + pitch to root joint at t=0.5.
    const Quaternion yaw = Quaternion_from_axis_angle(Vector3_up(), 0.6f, true);
    const Quaternion tilt = Quaternion_from_axis_angle(Vector3_right(), 0.3f, true);
    // q = tilt * yaw in row-vector convention -> Quaternion_multiply(yaw, tilt).
    const Quaternion combined = Quaternion_normalize(Quaternion_multiply(yaw, tilt));
    Quaternion dec_yaw, dec_tilt;
    yanim_quat_decompose_yaw(combined, &dec_yaw, &dec_tilt);
    expect_to_be_true(fabsf(dec_yaw.y - yaw.y) < 1e-4f && fabsf(dec_yaw.w - yaw.w) < 1e-4f);
    expect_to_be_true(fabsf(dec_tilt.x - tilt.x) < 1e-4f && fabsf(dec_tilt.w - tilt.w) < 1e-4f);

    JOINT_POSE pose[3];
    animation_clip_sample(&sk, &walk, 0.5f, pose);
    pose[0].rotation = combined;
    yanim_pose_strip_root(&sk, 0U, YANIM_ROOT_MOTION_XZ_YAW, pose);
    expect_float_to_be(0.0f, pose[0].translation.x);
    expect_float_to_be(0.0f, pose[0].translation.z);
    // Y hip bob preserved in XZ_YAW mode!
    expect_to_be_true(fabsf(pose[0].translation.y - 0.2f) < 1e-4f);
    // Tilt preserved, yaw stripped!
    expect_to_be_true(fabsf(pose[0].rotation.x - tilt.x) < 1e-4f);
    expect_to_be_true(fabsf(pose[0].rotation.y) < 1e-4f);

    animation_clip_free(&walk);
    return true;
}

static u8 root_motion_loop_wrap_continuity(void) {
    SKELETON sk;
    SKELETON_JOINT joints[3];
    make_rm_skeleton(&sk, joints);
    ANIMATION_CLIP walk;
    add_linear_walk_clip(&walk, "Walk", 1.0f, 4.0f, 0.0f);

    // Forward wrap: t_from=0.9 -> t_to=0.1 (dt=+0.2) should give +0.8 m forward, NEVER -3.2 m backward!
    YANIM_ROOT_DELTA d;
    yanim_clip_root_delta(&sk, &walk, 0U, YANIM_ROOT_MOTION_XZ_YAW, 0.9f, 0.1f, 0.2f, true, &d);
    expect_to_be_true(fabsf(d.translation.z - 0.8f) < 1e-4f);

    // Multi-loop step: dt=+2.25 from t=0.0 -> 2*4.0 + 1.0 = 9.0 m.
    yanim_clip_root_delta(&sk, &walk, 0U, YANIM_ROOT_MOTION_XZ_YAW, 0.0f, 0.25f, 2.25f, true, &d);
    expect_to_be_true(fabsf(d.translation.z - 9.0f) < 1e-4f);

    // Reverse loop wrap: t_from=0.1 -> t_to=0.9 (dt=-0.2) should give -0.8 m!
    yanim_clip_root_delta(&sk, &walk, 0U, YANIM_ROOT_MOTION_XZ_YAW, 0.1f, 0.9f, -0.2f, true, &d);
    expect_to_be_true(fabsf(d.translation.z + 0.8f) < 1e-4f);

    // Non-loop clamped end gives zero delta.
    yanim_clip_root_delta(&sk, &walk, 0U, YANIM_ROOT_MOTION_XZ_YAW, 1.0f, 1.0f, 0.1f, false, &d);
    expect_to_be_true(fabsf(d.translation.z) < 1e-5f);

    animation_clip_free(&walk);
    return true;
}

static u8 trajectory_distance_matching_and_horizon(void) {
    SKELETON sk;
    SKELETON_JOINT joints[3];
    make_rm_skeleton(&sk, joints);
    ANIMATION_CLIP walk;
    add_linear_walk_clip(&walk, "Walk", 1.0f, 4.0f, 0.5f);

    const u32 n = yanim_root_trajectory_sample_count(walk.duration);
    Vector3 pos[64];
    Quaternion rot[64];
    f32 xz[64], d3[64], h[64];
    YANIM_ROOT_TRAJECTORY traj;
    yanim_root_trajectory_build(&sk, &walk, 0U, YANIM_ROOT_MOTION_XZ_YAW, pos, rot, xz, d3, h, &traj);
    expect_to_be_true(n <= 64U);

    expect_to_be_true(fabsf(yanim_root_trajectory_distance_at_time(&traj, 0.5f, false) - 2.0f) < 1e-3f);
    expect_to_be_true(fabsf(yanim_root_trajectory_remaining_distance(&traj, 0.25f, false) - 3.0f) < 1e-3f);
    expect_to_be_true(fabsf(yanim_root_trajectory_time_for_distance(&traj, 3.0f, false) - 0.75f) < 1e-3f);
    expect_to_be_true(fabsf(yanim_root_trajectory_time_for_remaining_distance(&traj, 1.0f, false) - 0.75f) < 1e-3f);
    expect_to_be_true(fabsf(yanim_root_trajectory_time_for_height(&traj, 0.25f, 0.0f) - 0.25f) < 0.04f);

    // Distance advance across loop wrap.
    const f32 next_t = yanim_root_trajectory_advance_by_distance(&traj, 0.9f, 0.8f, 0.2f, 0.0f, 0.0f, true);
    expect_to_be_true(fabsf(next_t - 0.1f) < 0.02f);

    // Future-horizon sampling across loop wrap (Motion Matching foundation).
    Vector3 hp;
    Quaternion hr;
    yanim_root_trajectory_sample_relative(&traj, 0.8f, 0.5f, true, &hp, &hr);
    expect_to_be_true(fabsf(hp.z - 2.0f) < 0.05f);
    yanim_root_trajectory_sample_relative(&traj, 0.2f, -0.5f, true, &hp, &hr);
    expect_to_be_true(fabsf(hp.z + 2.0f) < 0.05f);

    animation_clip_free(&walk);
    return true;
}

static u8 graph_root_motion_blending_and_determinism(void) {
    SKELETON sk;
    SKELETON_JOINT joints[3];
    make_rm_skeleton(&sk, joints);
    ANIMATION_CLIP clips[3];
    add_linear_walk_clip(&clips[0], "Walk", 1.0f, 2.0f, 0.0f);
    add_linear_walk_clip(&clips[1], "Run", 1.0f, 6.0f, 0.0f);
    add_linear_walk_clip(&clips[2], "Wave", 1.0f, 20.0f, 0.0f);  // Upper-body slot should NOT move root!
    sk.clips = clips;
    sk.clip_count = 3U;

    YANIM_GRAPH_BUILDER* b = yanim_graph_builder_create(ASSET_ID_NONE);
    yanim_graph_builder_root_motion_set(b, YANIM_ROOT_MOTION_XZ_YAW, "root");
    yanim_graph_builder_param_add(b, "speed", YANIM_PARAM_FLOAT, (YANIM_PARAM_VALUE){.f = 0.5f}, 0.0f, 1.0f);
    const YANIM_MASK_RULE ur[] = {{.joint = yname_create("spine"), .weight = 1.0f, .fade_depth = 0, .include_children = true}};
    yanim_graph_builder_mask_add(b, "Upper", ur, 1U);
    const YANIM_BLEND1D_SAMPLE bs[] = {
        {.x = 0.0f, .clip = yname_create("Walk"), .child_node = YANIM_NODE_NONE},
        {.x = 1.0f, .clip = yname_create("Run"), .child_node = YANIM_NODE_NONE},
    };
    const u16 loco = yanim_graph_builder_node_blend1d(b, "loco", "speed", bs, 2U, 0, 0, 0, YANIM_EVENT_LEADER);
    const u16 slot = yanim_graph_builder_node_slot(b, "upper", "Upper", loco, "Upper", 0.0f, 0.1f, YANIM_ADDITIVE_NONE, YANIM_REF_REST);
    yanim_graph_builder_output_set(b, slot);
    YANIM_GRAPH* g = yanim_graph_compile(b);
    yanim_graph_builder_destroy(b);
    expect_to_be_true(g != 0);

    YANIM_BINDING* bind = yanim_binding_create(g, &sk, 0, 0);
    YANIM_INSTANCE* inst = yanim_instance_create(g, sk.joint_count);
    expect_to_be_true(bind && inst);

    // Play upper-body masked Wave slot (whose root moves 20 m/s!).
    expect_to_be_true(yanim_instance_slot_play(inst, g, &sk, yname_hash("Upper"), "Wave", 0.0f, 0.1f, 1.0f));

    JOINT_POSE pose[3];
    YANIM_ROOT_DELTA rd;
    memory_system_lock(true);
    yanim_graph_evaluate_ex(g, bind, &sk, inst, 0.1f, pose, 0, 0, &rd, 0, 0);
    memory_system_lock(false);
    // Midpoint of Walk (2 m/s) and Run (6 m/s) = 4 m/s * 0.1s = 0.4 m. Wave MUST be masked out of root motion!
    expect_to_be_true(fabsf(rd.translation.z - 0.4f) < 0.02f);

    // CullPose (skip_pose=true) must produce identical root motion delta.
    YANIM_INSTANCE* inst_np = yanim_instance_create(g, sk.joint_count);
    yanim_instance_snapshot_copy(inst_np, inst);
    YANIM_ROOT_DELTA rd_full, rd_np;
    yanim_graph_evaluate_ex(g, bind, &sk, inst, 0.1f, pose, 0, 0, &rd_full, 0, 0);
    yanim_graph_advance_no_pose(g, bind, &sk, inst_np, 0.1f, &rd_np, 0, 0);
    expect_to_be_true(fabsf(rd_full.translation.z - rd_np.translation.z) < 1e-5f);

    yanim_instance_destroy(inst_np);
    yanim_instance_destroy(inst);
    yanim_binding_destroy(bind);
    yanim_graph_destroy(g);
    for (u32 i = 0; i < 3U; ++i) animation_clip_free(&clips[i]);
    return true;
}

void yanim_root_motion_register_tests(void) {
    test_manager_register_test(root_motion_xz_yaw_and_strip, "yanim_root_motion: XZ+Yaw decomposition and hip-bob preservation");
    test_manager_register_test(root_motion_loop_wrap_continuity, "yanim_root_motion: forward/reverse/multi-loop wrap continuity");
    test_manager_register_test(trajectory_distance_matching_and_horizon, "yanim_root_motion: trajectory distance matching & future horizon");
    test_manager_register_test(graph_root_motion_blending_and_determinism, "yanim_root_motion: graph blend, mask isolation, CullPose parity & 0 allocs");
}
