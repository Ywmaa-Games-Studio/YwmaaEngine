#include "yanim_curve_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <animation/yanim_clip.h>
#include <animation/yanim_curve.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <math/ymath.h>
#include <systems/animation_clip.h>
#include <systems/animation_system.h>

#include <math.h>
#include <string.h>

static u8 curve_step_linear_ease(void) {
    const f32 times[] = {0.0f, 1.0f, 2.0f};
    const f32 vals[] = {0.0f, 10.0f, 20.0f};
    const u8 eases[] = {YANIM_EASE_QUAD_IN, YANIM_EASE_LINEAR, YANIM_EASE_LINEAR};
    f32 out = 0.0f;
    u32 hint = 0U;

    yanim_curve_eval_floats(YANIM_INTERP_STEP, times, vals, 0, 3U, 1U, 0.9f, &hint, &out);
    expect_float_to_be(0.0f, out);
    yanim_curve_eval_floats(YANIM_INTERP_STEP, times, vals, 0, 3U, 1U, 1.0f, &hint, &out);
    expect_float_to_be(10.0f, out);

    yanim_curve_eval_floats(YANIM_INTERP_LINEAR, times, vals, 0, 3U, 1U, 0.5f, &hint, &out);
    expect_float_to_be(5.0f, out);
    yanim_curve_eval_floats(YANIM_INTERP_LINEAR, times, vals, eases, 3U, 1U, 0.5f, &hint, &out);
    expect_float_to_be(2.5f, out);

    expect_float_to_be(0.0f, yanim_ease(YANIM_EASE_QUAD_IN_OUT, 0.0f));
    expect_float_to_be(0.5f, yanim_ease(YANIM_EASE_QUAD_IN_OUT, 0.5f));
    expect_float_to_be(1.0f, yanim_ease(YANIM_EASE_QUAD_IN_OUT, 1.0f));
    expect_to_be_true(yanim_ease(YANIM_EASE_BACK_OUT, 0.7f) > 1.0f);
    expect_float_to_be(1.0f, yanim_ease(YANIM_EASE_BOUNCE_OUT, 1.0f));
    expect_float_to_be(1.0f, yanim_ease(YANIM_EASE_ELASTIC_OUT, 1.0f));
    return true;
}

static u8 curve_hermite_and_bezier(void) {
    // Hermite linear slope: v(t) = 2t on [0, 1].
    const f32 times[] = {0.0f, 1.0f};
    const f32 hermite_vals[] = {
        2.0f, 0.0f, 2.0f,  // key 0: in=2, v=0, out=2
        2.0f, 2.0f, 2.0f,  // key 1: in=2, v=2, out=2
    };
    f32 out = 0.0f;
    yanim_curve_eval_floats(YANIM_INTERP_HERMITE, times, hermite_vals, 0, 2U, 1U, 0.25f, 0, &out);
    expect_to_be_true(fabsf(out - 0.5f) < 1e-4f);
    yanim_curve_eval_floats(YANIM_INTERP_HERMITE, times, hermite_vals, 0, 2U, 1U, 0.75f, 0, &out);
    expect_to_be_true(fabsf(out - 1.5f) < 1e-4f);

    // 2D Cubic Bezier straight line.
    const f32 bv = yanim_curve_eval_bezier_2d(0.0f, 0.0f, 1.0f / 3.0f, 2.0f / 3.0f, 1.0f, 2.0f, -1.0f / 3.0f, -2.0f / 3.0f, 0.5f);
    expect_to_be_true(fabsf(bv - 1.0f) < 1e-3f);

    // Zero steady-state allocations under memory_system_lock.
    memory_system_lock(true);
    for (u32 i = 0; i < 1000U; ++i) {
        const f32 t = (f32)i * 0.001f;
        yanim_curve_eval_floats(YANIM_INTERP_CUBIC_BEZIER, times, hermite_vals, 0, 2U, 1U, t, 0, &out);
    }
    memory_system_lock(false);
    return true;
}

static u8 clip_ytext_roundtrip(void) {
    const char* src =
        "!version = 1\n"
        "duration = 2\n"
        "id = \"a1b2c3d4-1111-4222-8333-444455556666\"\n"
        "name = \"test_clip\"\n"
        "\n[joint name=\"hips\" path=\"translation\"]\n"
        "keys = [{ t = 0, v = [0, 1, 0] }, { t = 1, v = [0, 1, 2] }]\n"
        "\n[property component=\"Transform\" field=\"position\"]\n"
        "type = \"vec3\"\n"
        "keys = [{ ease = \"quad_in_out\", t = 0, v = [0, 0, 0] }, { t = 2, v = [0, 3, 0] }]\n"
        "\n[event name=\"step\"]\n"
        "time = 0.5\n";

    YANIM_CLIP_ASSET* a = yanim_clip_parse(src, strlen(src), "test_clip.y_anim");
    expect_to_be_true(a != 0);
    expect_should_be(1U, a->skeletal_track_count);
    expect_should_be(1U, a->property_track_count);
    expect_should_be(1U, a->event_count);
    expect_float_to_be(2.0f, a->duration);

    u64 len1 = 0, len2 = 0;
    char* w1 = yanim_clip_write(a, &len1);
    expect_to_be_true(w1 != 0);
    YANIM_CLIP_ASSET* b = yanim_clip_parse(w1, len1, "roundtrip.y_anim");
    expect_to_be_true(b != 0);
    char* w2 = yanim_clip_write(b, &len2);
    expect_to_be_true(w2 != 0);
    // Canonical serialization must be idempotent.
    expect_should_be(len1, len2);
    expect_to_be_true(memcmp(w1, w2, len1) == 0);

    yfree(w1);
    yfree(w2);
    yanim_clip_destroy(a);
    yanim_clip_destroy(b);
    return true;
}

static u8 clip_code_interop(void) {
    SKELETON sk = {0};
    SKELETON_JOINT joints[2] = {0};
    strcpy(joints[0].name, "root");
    joints[0].parent = -1;
    joints[0].rotation = Quaternion_identity();
    joints[0].scale = Vector3_one();
    strcpy(joints[1].name, "arm");
    joints[1].parent = 0;
    joints[1].rotation = Quaternion_identity();
    joints[1].scale = Vector3_one();
    sk.joint_count = 2U;
    sk.joints = joints;

    ANIMATION_CLIP code_clip;
    animation_clip_init(&code_clip, "Wave");
    const f32 p0[3] = {0.0f, 0.0f, 0.0f};
    const f32 p1[3] = {1.0f, 2.0f, 3.0f};
    expect_to_be_true(animation_clip_key_set(&code_clip, 1U, ANIMATION_PATH_TRANSLATION, 0.0f, p0));
    expect_to_be_true(animation_clip_key_set(&code_clip, 1U, ANIMATION_PATH_TRANSLATION, 1.0f, p1));
    expect_to_be_true(animation_clip_event_add(&code_clip, &(ANIMATION_EVENT){.time = 0.5f, .volume = 1.0f, .name = "hi"}));

    YANIM_CLIP_ASSET* asset = yanim_clip_from_skeleton_clip(&sk, &code_clip, ASSET_ID_NONE);
    expect_to_be_true(asset != 0);
    ANIMATION_CLIP restored;
    expect_to_be_true(yanim_clip_to_skeleton_clip(asset, &sk, &restored));
    expect_should_be(1U, restored.channel_count);
    expect_should_be(1U, restored.event_count);
    expect_float_to_be(1.0f, restored.duration);

    JOINT_POSE pose[2];
    animation_clip_sample(&sk, &restored, 0.5f, pose);
    expect_to_be_true(fabsf(pose[1].translation.x - 0.5f) < 1e-4f);
    expect_to_be_true(fabsf(pose[1].translation.y - 1.0f) < 1e-4f);
    expect_to_be_true(fabsf(pose[1].translation.z - 1.5f) < 1e-4f);

    animation_clip_free(&code_clip);
    animation_clip_free(&restored);
    yanim_clip_destroy(asset);
    return true;
}

void yanim_curve_register_tests(void) {
    test_manager_register_test(curve_step_linear_ease, "yanim_curve: step, linear, and easing functions");
    test_manager_register_test(curve_hermite_and_bezier, "yanim_curve: Hermite & 2D Cubic Bezier with 0 steady-state allocs");
    test_manager_register_test(clip_ytext_roundtrip, "yanim_clip: canonical .y_anim ytext parse/write idempotency");
    test_manager_register_test(clip_code_interop, "yanim_clip: code-created ANIMATION_CLIP <-> .y_anim round-trip");
}
