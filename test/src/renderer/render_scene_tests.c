#include "render_scene_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <defines.h>
#include <core/ymemory.h>
#include <core/ystring.h>
#include <math/transform.h>
#include <math/ymath.h>
#include <renderer/render_scene.h>

static u8 test_render_scene_instance_handles_and_generations(void) {
    struct RENDER_SCENE* scene = render_scene_create(false);
    expect_to_be_true(scene != 0);

    Transform t1 = transform_from_position((Vector3){{{1.0f, 2.0f, 3.0f}}});
    RENDER_INSTANCE_HANDLE h1 = render_scene_instance_add(scene, "box_a", "cube", 0, t1);
    expect_to_be_true(render_instance_handle_is_valid(h1));

    RENDER_INSTANCE_HANDLE found = render_scene_instance_find(scene, "box_a");
    expect_should_be(h1.index, found.index);
    expect_should_be(h1.generation, found.generation);

    RENDER_INSTANCE_HANDLE first = render_scene_instance_first(scene);
    expect_should_be(h1.index, first.index);
    expect_should_be(h1.generation, first.generation);

    Transform out_t;
    expect_to_be_true(render_scene_instance_transform_get(scene, h1, &out_t));
    expect_float_to_be(1.0f, out_t.position.x);
    expect_float_to_be(2.0f, out_t.position.y);
    expect_float_to_be(3.0f, out_t.position.z);

    Transform t2 = transform_from_position((Vector3){{{4.0f, 5.0f, 6.0f}}});
    expect_to_be_true(render_scene_instance_transform_set(scene, h1, t2));
    expect_to_be_true(render_scene_instance_transform_get(scene, h1, &out_t));
    expect_float_to_be(4.0f, out_t.position.x);

    expect_to_be_true(render_scene_instance_visible_set(scene, h1, false));
    expect_to_be_true(render_scene_instance_material_override_set(scene, h1, "cobblestone"));

    // Remove and verify stale handle is rejected.
    expect_to_be_true(render_scene_instance_remove(scene, h1));
    expect_to_be_false(render_scene_instance_transform_get(scene, h1, &out_t));
    expect_to_be_false(render_scene_instance_remove(scene, h1));

    // Re-add reuses slot index with incremented generation.
    RENDER_INSTANCE_HANDLE h2 = render_scene_instance_add(scene, "box_b", "cube", 0, t1);
    expect_to_be_true(render_instance_handle_is_valid(h2));
    expect_should_be(h1.index, h2.index);
    expect_to_be_true(h2.generation != h1.generation);
    expect_to_be_false(render_scene_instance_transform_get(scene, h1, &out_t));
    expect_to_be_true(render_scene_instance_transform_get(scene, h2, &out_t));

    render_scene_destroy(scene);
    return true;
}

static u8 test_render_scene_lights_and_ui_quads(void) {
    struct RENDER_SCENE* scene = render_scene_create(false);
    expect_to_be_true(scene != 0);

    // Directional light.
    expect_to_be_false(render_scene_directional_light_direction_set(scene, (Vector4){{{0.0f, -1.0f, 0.0f, 0.0f}}}));
    RENDER_LIGHT_HANDLE dir_h = render_scene_directional_light_set(
        scene,
        "sun",
        (Vector4){{{1.0f, 0.9f, 0.8f, 1.0f}}},
        (Vector4){{{-0.5f, -0.5f, -0.5f, 0.0f}}});
    expect_to_be_true(render_light_handle_is_valid(dir_h));
    expect_to_be_true(render_scene_directional_light_direction_set(scene, (Vector4){{{0.0f, -1.0f, 0.0f, 0.0f}}}));
    expect_to_be_true(render_scene_directional_light_color_set(scene, (Vector4){{{1.0f, 1.0f, 1.0f, 1.0f}}}));

    // Point lights.
    RENDER_POINT_LIGHT_DESC pl = {
        .color = (Vector4){{{1.0f, 0.2f, 0.1f, 1.0f}}},
        .position = (Vector4){{{2.0f, 3.0f, 4.0f, 1.0f}}},
        .constant_f = 1.0f,
        .linear = 0.35f,
        .quadratic = 0.44f};
    RENDER_LIGHT_HANDLE pl_h = render_scene_point_light_add(scene, "pt_1", pl);
    expect_to_be_true(render_light_handle_is_valid(pl_h));

    RENDER_LIGHT_HANDLE found = render_scene_point_light_find(scene, "pt_1");
    expect_should_be(pl_h.index, found.index);
    expect_should_be(pl_h.generation, found.generation);

    pl.position.x = 9.0f;
    expect_to_be_true(render_scene_point_light_update(scene, pl_h, pl));
    RENDER_POINT_LIGHT_DESC out_pl = {0};
    expect_to_be_true(render_scene_point_light_get(scene, pl_h, &out_pl));
    expect_float_to_be(9.0f, out_pl.position.x);

    expect_to_be_true(render_scene_point_light_remove(scene, pl_h));
    expect_to_be_false(render_scene_point_light_get(scene, pl_h, &out_pl));
    expect_to_be_false(render_scene_point_light_update(scene, pl_h, pl));

    // UI quads.
    Transform q_t = transform_from_position((Vector3){{{10.0f, 20.0f, 0.0f}}});
    RENDER_UI_QUAD_HANDLE q_h = render_scene_ui_quad_add(scene, "logo", "test_ui_material", 128.0f, 32.0f, q_t);
    expect_to_be_true(render_ui_quad_handle_is_valid(q_h));

    Transform q_t2 = transform_from_position((Vector3){{{30.0f, 40.0f, 0.0f}}});
    expect_to_be_true(render_scene_ui_quad_transform_set(scene, q_h, q_t2));
    expect_to_be_true(render_scene_ui_quad_remove(scene, q_h));
    expect_to_be_false(render_scene_ui_quad_transform_set(scene, q_h, q_t));
    expect_to_be_false(render_scene_ui_quad_remove(scene, q_h));

    render_scene_destroy(scene);
    return true;
}

static u8 test_render_scene_gpu_release_rebuild_preserves_state(void) {
    u64 before_scene_bytes = ymemory_get_tag_usage(MEMORY_TAG_SCENE);

    struct RENDER_SCENE* scene = render_scene_create(false);
    expect_to_be_true(scene != 0);

    Transform t = transform_from_position((Vector3){{{7.0f, 8.0f, 9.0f}}});
    RENDER_INSTANCE_HANDLE inst_h = render_scene_instance_add(scene, "hero", "falcon", 0, t);
    RENDER_SKYBOX_HANDLE sb_h = render_scene_skybox_set(scene, "sky", "skybox");
    RENDER_LIGHT_HANDLE dir_h = render_scene_directional_light_set(
        scene,
        "sun",
        (Vector4){{{0.5f, 0.5f, 0.5f, 1.0f}}},
        (Vector4){{{-0.5f, -0.5f, -0.5f, 0.0f}}});
    RENDER_POINT_LIGHT_DESC pl = {
        .color = (Vector4){{{0.0f, 1.0f, 0.0f, 1.0f}}},
        .position = (Vector4){{{5.0f, 1.0f, -5.0f, 1.0f}}},
        .constant_f = 1.0f,
        .linear = 0.2f,
        .quadratic = 0.1f};
    RENDER_LIGHT_HANDLE pl_h = render_scene_point_light_add(scene, "lamp", pl);
    RENDER_UI_QUAD_HANDLE q_h = render_scene_ui_quad_add(scene, "quad", "test_ui_material", 64.0f, 64.0f, transform_create());

    expect_to_be_true(render_instance_handle_is_valid(inst_h));
    expect_to_be_true(render_skybox_handle_is_valid(sb_h));
    expect_to_be_true(render_light_handle_is_valid(dir_h));
    expect_to_be_true(render_light_handle_is_valid(pl_h));
    expect_to_be_true(render_ui_quad_handle_is_valid(q_h));

    // Simulate GPU teardown and re-hydration; CPU handles and state must stay intact.
    render_scene_gpu_release(scene);
    expect_to_be_true(render_scene_gpu_rebuild(scene));

    Transform out_t;
    expect_to_be_true(render_scene_instance_transform_get(scene, inst_h, &out_t));
    expect_float_to_be(7.0f, out_t.position.x);
    expect_float_to_be(8.0f, out_t.position.y);
    expect_float_to_be(9.0f, out_t.position.z);

    RENDER_POINT_LIGHT_DESC out_pl = {0};
    expect_to_be_true(render_scene_point_light_get(scene, pl_h, &out_pl));
    expect_float_to_be(5.0f, out_pl.position.x);
    expect_float_to_be(1.0f, out_pl.color.y);

    expect_to_be_true(render_scene_directional_light_direction_set(scene, (Vector4){{{0.0f, -1.0f, 0.0f, 0.0f}}}));
    expect_to_be_true(render_scene_ui_quad_transform_set(scene, q_h, t));

    render_scene_destroy(scene);
    expect_should_be(before_scene_bytes, ymemory_get_tag_usage(MEMORY_TAG_SCENE));
    return true;
}

// What scene trees use (scene/scene_tree.h).
static u8 test_render_scene_matrices_and_removed_sun(void) {
    struct RENDER_SCENE* scene = render_scene_create(false);
    expect_to_be_true(scene != 0);
    expect_to_be_false(render_scene_has_gpu(scene));
    expect_to_be_false(render_scene_has_gpu(0));
    expect_to_be_false(render_scene_is_world_loaded(scene));
    render_scene_world_loaded_set(scene);
    expect_to_be_true(render_scene_is_world_loaded(scene));

    const RENDER_INSTANCE_HANDLE box = render_scene_instance_add(scene, "box", RENDER_SCENE_BOX_RESOURCE_NAME, 0, transform_create());
    Matrice4 matrix = Matrice4_identity();
    matrix.data[4] = 0.5f;  // Skewed, which no Transform can be.
    matrix.data[12] = 3.0f;
    expect_to_be_true(render_scene_instance_matrix_set(scene, box, &matrix));
    Transform transform;
    expect_to_be_true(render_scene_instance_transform_get(scene, box, &transform));
    expect_float_to_be(3.0f, transform.position.x);
    const Matrice4 local = transform_local_get(&transform);
    for (u32 i = 0; i < 16; ++i) expect_float_to_be(matrix.data[i], local.data[i]);
    expect_to_be_true(render_scene_instance_remove(scene, box));
    expect_to_be_false(render_scene_instance_matrix_set(scene, box, &matrix));

    const Vector4 down = {{{0.0f, -1.0f, 0.0f, 0.0f}}};
    const RENDER_LIGHT_HANDLE first = render_scene_directional_light_set(scene, "first", (Vector4){{{1, 1, 1, 1}}}, down);
    expect_to_be_true(render_scene_directional_light_remove(scene, first));
    expect_to_be_false(render_scene_directional_light_remove(scene, first));
    expect_to_be_false(render_scene_directional_light_direction_set(scene, down));
    const RENDER_LIGHT_HANDLE second = render_scene_directional_light_set(scene, "second", (Vector4){{{1, 1, 1, 1}}}, down);
    expect_to_be_false(render_scene_directional_light_remove(scene, first));
    expect_to_be_true(render_scene_directional_light_remove(scene, second));

    render_scene_destroy(scene);
    return true;
}

static u8 test_quaternion_from_direction(void) {
    const Vector3 directions[] = {{{{0, 0, -1}}}, {{{0, 0, 1}}}, {{{0, -1, 0}}}, {{{1, 0, 0}}}, {{{-0.57735f, -0.57735f, -0.57735f}}}, {{{3, -4, 5}}}};
    for (u32 i = 0; i < sizeof(directions) / sizeof(directions[0]); ++i) {
        const Matrice4 matrix = Quaternion_to_Matrice4(Quaternion_from_direction(directions[i]));
        const Vector3 expected = Vector3_normalized(directions[i]);
        expect_float_to_be(expected.x, -matrix.data[8]);
        expect_float_to_be(expected.y, -matrix.data[9]);
        expect_float_to_be(expected.z, -matrix.data[10]);
    }
    return true;
}

// Quaternions turn as in glTF and as the Matrice4_euler_* functions do, and the right one of a product turns first.
static u8 test_quaternion_direction_of_rotation(void) {
    const Quaternion x = Quaternion_from_axis_angle((Vector3){{{1, 0, 0}}}, 0.3f, false);
    const Quaternion y = Quaternion_from_axis_angle((Vector3){{{0, 1, 0}}}, 0.7f, false);
    const Quaternion z = Quaternion_from_axis_angle((Vector3){{{0, 0, 1}}}, -1.1f, false);
    const Matrice4 expected = Matrice4_euler_xyz(0.3f, 0.7f, -1.1f);
    Transform turned = transform_from_rotation(x);
    transform_rotate(&turned, y);
    transform_translate_rotate(&turned, Vector3_zero(), z);
    Transform read;
    expect_to_be_true(string_to_transform("0 0 0 17.188734 40.107046 -63.025357 1 1 1", &read));
    const Matrice4 pairs[][2] = {
        {Matrice4_euler_x(0.3f), Quaternion_to_Matrice4(x)},
        {Matrice4_euler_y(0.7f), Quaternion_to_Matrice4(y)},
        {Matrice4_euler_z(-1.1f), Quaternion_to_Matrice4(z)},
        {expected, Quaternion_to_Matrice4(Quaternion_multiply(z, Quaternion_multiply(y, x)))},
        {expected, transform_local_get(&turned)},
        {expected, transform_local_get(&read)},
    };
    for (u32 i = 0; i < sizeof(pairs) / sizeof(pairs[0]); ++i) {
        for (u32 k = 0; k < 16; ++k) expect_to_be_true(yabs(pairs[i][0].data[k] - pairs[i][1].data[k]) < 0.0001f);
    }
    return true;
}

void render_scene_register_tests(void) {
    test_manager_register_test(test_render_scene_instance_handles_and_generations, "Render scene: instance handles, transforms, and generation bumps");
    test_manager_register_test(test_render_scene_lights_and_ui_quads, "Render scene: lights and UI quad handle lifecycle");
    test_manager_register_test(test_render_scene_gpu_release_rebuild_preserves_state, "Render scene: GPU release/rebuild preserves CPU handles with zero leaks");
    test_manager_register_test(test_render_scene_matrices_and_removed_sun, "Render scene: matrices, and removing the sun");
    test_manager_register_test(test_quaternion_from_direction, "Quaternions: from a direction");
    test_manager_register_test(test_quaternion_direction_of_rotation, "Quaternions: direction and order of rotation");
}
