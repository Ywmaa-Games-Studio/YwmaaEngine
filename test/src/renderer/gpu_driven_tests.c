#include "gpu_driven_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <stddef.h>

#include <defines.h>
#include <math/ymath.h>
#include <renderer/gpu_driven.h>
#include <renderer/render_objects.h>
#include <renderer/shadow_map.h>
#include <renderer/renderer_frontend.h>
#include <renderer/views/render_view_pick.h>
#include <systems/geometry_system.h>

static u8 test_gpu_driven_struct_alignment(void) {
    expect_should_be(20, sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND));
    expect_should_be(48, sizeof(GPU_CULL_OBJECT));
    expect_should_be(24768, sizeof(GPU_CULL_VISIBILITY));
    expect_should_be(1424, sizeof(GPU_CULL_UNIFORM));
    expect_should_be(0, sizeof(GPU_CULL_UNIFORM) % 16);
    expect_should_be(256, sizeof(GPU_CUBE_CULL_UNIFORM));
    expect_should_be(208, sizeof(GPU_CUBE_DRAW_UNIFORM));
    expect_should_be(GPU_CUBE_DRAW_UNIFORM_ONE_EYE_SIZE, offsetof(GPU_CUBE_DRAW_UNIFORM, view_proj_right));
    expect_should_be(0, sizeof(GPU_CUBE_CULL_UNIFORM) % 16);
    expect_should_be(16, sizeof(GPU_HIZ_BUILD_UNIFORM));
    expect_should_be(0, (GPU_HIZ_SLOT_FLOATS * sizeof(f32)) % 256);
    return true;
}

static u8 test_gpu_driven_cull_cpu(void) {
    Vector3 cam_pos = {{{0.0f, 0.0f, 0.0f}}};
    Vector3 forward = {{{0.0f, 0.0f, -1.0f}}};
    Vector3 right = {{{1.0f, 0.0f, 0.0f}}};
    Vector3 up = {{{0.0f, 1.0f, 0.0f}}};
    Frustum f = frustum_create(&cam_pos, &forward, &right, &up, 16.0f / 9.0f, deg_to_rad(60.0f), 0.1f, 100.0f);

    const Vector3 one = {{{1.0f, 1.0f, 1.0f}}};
    const u32 both = GPU_CULL_OBJECT_FLAG_CAMERA | GPU_CULL_OBJECT_FLAG_SHADOW;
    GPU_CULL_OBJECT objects[4] = {
        {{{{0.0f, 0.0f, -10.0f}}}, both, one, 30, 100, -5},                         // in front
        {{{{0.0f, 0.0f, 15.0f}}}, both, one, 33, 200, 6},                          // behind the camera
        {{{{50.0f, 0.0f, -10.0f}}}, both, one, 36, 300, 7},                        // far to the right
        {{{{2.0f, 1.0f, -20.0f}}}, GPU_CULL_OBJECT_FLAG_SHADOW, one, 39, 400, 8},  // in front, but only casts shadows
    };

    GPU_CULL_UNIFORM uniform = {0};
    uniform.object_count = 4;
    uniform.view_count = 2;
    uniform.command_stride = 5;
    gpu_driven_frustum_planes(&f, uniform.planes);
    // The second view is a light looking down on everything within 20 units of the origin.
    SHADOW_MAP_CONFIG light = shadow_map_config_default();
    light.ortho_half_extent = 20.0f;
    Matrice4 light_space = shadow_map_compute_light_space((Vector3){{{0.0f, -1.0f, 0.0f}}}, Vector3_zero(), &light);
    shadow_map_cull_planes(&light_space, &uniform.planes[6]);

    RHI_DRAW_INDEXED_INDIRECT_COMMAND commands[10] = {0};
    for (u32 i = 0; i < 10; ++i) {
        commands[i].index_count = 36;
        commands[i].instance_count = 7;
    }
    expect_should_be(4, gpu_driven_cull_cpu(&uniform, objects, commands, 0));
    const u32 expected[10] = {1, 0, 0, 0, 7, 1, 1, 0, 1, 7};  // 7: not a command of any object
    for (u32 i = 0; i < 10; ++i) {
        expect_should_be(expected[i], commands[i].instance_count);
        expect_should_be(36, commands[i].index_count);
    }

    // Packed: only the visible objects, in order, then commands without instances.
    u32 counts[GPU_CULL_MAX_LISTS];
    uniform.pack_commands = 1;
    gpu_driven_lists_set(&uniform, (const u32[]){3, 0, 0, 0}, 4, (const u32[]){4, 0}, 2);
    expect_should_be(4, gpu_driven_cull_cpu(&uniform, objects, commands, counts));
    expect_should_be(1, counts[0]);
    expect_should_be(3, counts[gpu_cull_first_list(1, 4, 2)]);
    expect_should_be(0, counts[gpu_cull_first_list(2, 4, 2)]);
    const u32 packed[10] = {1, 0, 0, 0, 7, 1, 1, 1, 0, 7};
    for (u32 i = 0; i < 10; ++i) {
        expect_should_be(packed[i], commands[i].instance_count);
    }
    expect_should_be(30, commands[0].index_count);
    expect_should_be(3, commands[7].first_instance);
    expect_should_be(39, commands[7].index_count);
    expect_should_be(400, commands[7].first_index);
    expect_should_be(8, commands[7].vertex_offset);
    return true;
}

// Objects that need the same pipeline are drawn together, and those lists don't get in each other's way.
static u8 test_gpu_driven_lists(void) {
    const Vector3 one = {{{1.0f, 1.0f, 1.0f}}};
    const u32 camera_lists[6] = {1, 0, 2, 3, 0, 1}, shadow_lists[6] = {1, 0, 0, 1, 0, 1};
    GPU_CULL_OBJECT objects[6];
    GPU_CULL_UNIFORM uniform = {.object_count = 6, .view_count = 2, .command_stride = 6, .pack_commands = 1};
    for (u32 i = 0; i < 6; ++i) {
        objects[i] = (GPU_CULL_OBJECT){{{{i == 4 ? 100.0f : 0.0f, 0.0f, 0.0f}}}, GPU_CULL_OBJECT_FLAG_CAMERA | GPU_CULL_OBJECT_FLAG_SHADOW | (camera_lists[i] << GPU_CULL_OBJECT_CAMERA_LIST_SHIFT) | (shadow_lists[i] << GPU_CULL_OBJECT_SHADOW_LIST_SHIFT), one, 3, i, 0, 0, 0};
    }
    // Both views see what is left of x = 50.
    uniform.planes[0] = uniform.planes[6] = (Vector4){{{-1.0f, 0.0f, 0.0f, -50.0f}}};
    gpu_driven_lists_set(&uniform, (const u32[]){2, 2, 1, 1}, 4, (const u32[]){3, 3}, 2);

    RHI_DRAW_INDEXED_INDIRECT_COMMAND commands[12];
    for (u32 i = 0; i < 12; ++i) commands[i] = (RHI_DRAW_INDEXED_INDIRECT_COMMAND){.instance_count = 7, .first_instance = 99};
    u32 counts[GPU_CULL_MAX_LISTS];
    expect_should_be(10, gpu_driven_cull_cpu(&uniform, objects, commands, counts));
    const u32 expected_counts[GPU_CULL_MAX_LISTS] = {1, 2, 1, 1, 2, 3};
    for (u32 i = 0; i < GPU_CULL_MAX_LISTS; ++i) expect_should_be(expected_counts[i], counts[i]);
    // The camera's, then the shadow casters without and with holes. 99: nothing is drawn there.
    const u32 expected[12] = {1, 99, 0, 5, 2, 3, 1, 2, 99, 0, 3, 5};
    for (u32 i = 0; i < 12; ++i) {
        expect_should_be(expected[i], commands[i].first_instance);
        expect_should_be(expected[i] == 99 ? 0 : 1, commands[i].instance_count);
    }
    return true;
}

static u8 test_view_planes_match_frustum(void) {
    // The same camera both ways: turned to the left, away from the origin.
    Vector3 position = {{{4.0f, 2.0f, -3.0f}}};
    Vector3 forward = {{{-0.6f, 0.0f, -0.8f}}};
    Vector3 right = {{{0.8f, 0.0f, -0.6f}}};
    Vector3 up = {{{0.0f, 1.0f, 0.0f}}};
    Frustum f = frustum_create(&position, &forward, &right, &up, 1.5f, deg_to_rad(60.0f), 0.1f, 40.0f);
    Matrice4 view = Matrice4_look_at(position, Vector3_add(position, forward), up);
    Matrice4 view_projection = Matrice4_multiply(view, Matrice4_perspective(deg_to_rad(60.0f), 1.5f, 0.1f, 40.0f));
    Vector4 expected[6];
    Vector4 planes[6];
    gpu_driven_frustum_planes(&f, expected);
    gpu_driven_view_planes(&view_projection, planes);
    u32 inside = 0;
    for (i32 x = -8; x <= 8; ++x) {
        for (i32 y = -4; y <= 4; ++y) {
            for (i32 z = -8; z <= 8; ++z) {
                Vector3 center = {{{x * 6.1f, y * 5.3f, z * 6.7f}}};
                Vector3 half = {{{1.0f, 2.0f, 0.5f}}};
                b8 visible = gpu_driven_aabb_in_planes(expected, center, half);
                expect_should_be(visible, gpu_driven_aabb_in_planes(planes, center, half));
                inside += visible;
            }
        }
    }
    expect_to_be_true(inside > 20 && inside < 1000);

    // An XR eye that sees 50 degrees to the left but only 40 to the right.
    f32 tan_left = -ytan(deg_to_rad(50.0f));
    f32 tan_right = ytan(deg_to_rad(40.0f));
    Matrice4 eye = Matrice4_perspective(deg_to_rad(90.0f), 1.0f, 0.1f, 40.0f);
    eye.data[0] = 2.0f / (tan_right - tan_left);
    eye.data[8] = (tan_right + tan_left) / (tan_right - tan_left);
    gpu_driven_view_planes(&eye, planes);
    Vector3 dot = {{{0.01f, 0.01f, 0.01f}}};
    expect_to_be_true(gpu_driven_aabb_in_planes(planes, (Vector3){{{-11.0f, 0.0f, -10.0f}}}, dot));
    expect_to_be_false(gpu_driven_aabb_in_planes(planes, (Vector3){{{-12.5f, 0.0f, -10.0f}}}, dot));
    expect_to_be_true(gpu_driven_aabb_in_planes(planes, (Vector3){{{8.0f, 0.0f, -10.0f}}}, dot));
    expect_to_be_false(gpu_driven_aabb_in_planes(planes, (Vector3){{{9.0f, 0.0f, -10.0f}}}, dot));
    expect_to_be_false(gpu_driven_aabb_in_planes(planes, (Vector3){{{0.0f, 0.0f, 10.0f}}}, dot));
    return true;
}

// How an XR eye sees: at a position, turned around the vertical axis, with its own angles to the left and right.
static Matrice4 eye_view_projection(Vector3 position, f32 turn_degrees, f32 left_degrees, f32 right_degrees) {
    f32 turn = deg_to_rad(turn_degrees);
    Vector3 forward = {{{ysin(turn), 0.0f, -ycos(turn)}}};
    Matrice4 view = Matrice4_look_at(position, Vector3_add(position, forward), (Vector3){{{0.0f, 1.0f, 0.0f}}});
    f32 tan_left = -ytan(deg_to_rad(left_degrees)), tan_right = ytan(deg_to_rad(right_degrees));
    Matrice4 projection = Matrice4_perspective(deg_to_rad(90.0f), 1.0f, 0.1f, 40.0f);
    projection.data[0] = 2.0f / (tan_right - tan_left);
    projection.data[8] = (tan_right + tan_left) / (tan_right - tan_left);
    return Matrice4_multiply(view, projection);
}

static u8 test_eyes_planes(void) {
    const struct {
        f32 turn, outer, inner;  // in degrees: each eye turned outwards, and what it sees to the outside and to the nose
        f32 max_kept;            // how much more than what the eyes see. Eyes that aren't parallel need it, mostly far away.
    } headsets[] = {{0.0f, 50.0f, 40.0f, 1.01f}, {0.0f, 45.0f, 45.0f, 1.01f}, {8.0f, 50.0f, 40.0f, 1.5f}, {-4.0f, 48.0f, 42.0f, 1.25f}};
    const Vector3 left_position = {{{2.968f, 1.6f, 5.0f}}}, right_position = {{{3.032f, 1.6f, 5.0f}}};
    for (u32 h = 0; h < sizeof(headsets) / sizeof(headsets[0]); ++h) {
        Matrice4 eyes[2] = {
            eye_view_projection(left_position, -headsets[h].turn, headsets[h].outer, headsets[h].inner),
            eye_view_projection(right_position, headsets[h].turn, headsets[h].inner, headsets[h].outer)};
        Vector4 planes[2][6], both[6];
        gpu_driven_view_planes(&eyes[0], planes[0]);
        gpu_driven_view_planes(&eyes[1], planes[1]);
        gpu_driven_eyes_planes(eyes, 2, both);
        u32 seen = 0, kept = 0, only_left = 0, only_right = 0;
        for (i32 x = -40; x <= 40; ++x) {
            for (i32 y = -10; y <= 10; ++y) {
                for (i32 z = -45; z <= 10; ++z) {
                    Vector3 center = {{{x * 1.07f, y * 3.9f, z * 0.97f}}};
                    Vector3 half = {{{0.02f, 0.02f, 0.02f}}};
                    b8 left = gpu_driven_aabb_in_planes(planes[0], center, half);
                    b8 right = gpu_driven_aabb_in_planes(planes[1], center, half);
                    b8 in_both = gpu_driven_aabb_in_planes(both, center, half);
                    expect_to_be_true(in_both || !(left || right));
                    seen += left || right;
                    kept += in_both;
                    only_left += left && !right;
                    only_right += right && !left;
                }
            }
        }
        expect_to_be_true(seen > 1000 && only_left > 0 && only_right > 0);
        expect_to_be_true((f32)kept <= (f32)seen * headsets[h].max_kept);
    }

    // One eye: exactly its own planes.
    Matrice4 eye = eye_view_projection(left_position, 0.0f, 50.0f, 40.0f);
    Vector4 expected[6], planes[6];
    gpu_driven_view_planes(&eye, expected);
    gpu_driven_eyes_planes(&eye, 1, planes);
    for (u32 i = 0; i < 6; ++i) {
        expect_float_to_be(expected[i].x, planes[i].x);
        expect_float_to_be(expected[i].w, planes[i].w);
    }
    return true;
}

static u8 test_shadow_planes_match_light_space(void) {
    SHADOW_CASCADE_DATA cascades;
    shadow_map_compute_cascades((Vector3){{{-0.5f, -1.0f, -0.3f}}}, (Vector3){{{3.0f, 2.0f, 5.0f}}}, (Vector3){{{0.6f, 0.0f, -0.8f}}}, 0, &cascades);
    Vector4 planes[6];
    shadow_map_cull_planes(&cascades.light_spaces[0], planes);
    // Unrotated boxes, so testing them in light space or against the planes has to agree.
    u32 inside = 0;
    for (i32 x = -5; x <= 5; ++x) {
        for (i32 y = -5; y <= 5; ++y) {
            for (i32 z = -5; z <= 5; ++z) {
                Vector3 center = {{{x * 7.0f, y * 7.0f, z * 7.0f}}};
                Vector3 half = {{{1.0f, 2.0f, 0.5f}}};
                b8 expected = shadow_map_aabb_intersects_light_space(&cascades.light_spaces[0], Vector3_sub(center, half), Vector3_add(center, half));
                expect_should_be(expected, gpu_driven_aabb_in_planes(planes, center, half));
                inside += expected;
            }
        }
    }
    expect_to_be_true(inside > 20 && inside < 1000);
    return true;
}

static GEOMETRY test_box(f32 half) {
    GEOMETRY g = {0};
    g.extents.min = (Vector3){{{-half, -half, -half}}};
    g.extents.max = (Vector3){{{half, half, half}}};
    return g;
}

static GEOMETRY_RENDER_DATA test_draw(GEOMETRY* g, u32 id, f32 x) {
    GEOMETRY_RENDER_DATA draw = {0};
    draw.model = Matrice4_translation((Vector3){{{x, 0.0f, 0.0f}}});
    draw.geometry = g;
    draw.unique_id = id;
    return draw;
}

static void test_list_fill(RENDER_OBJECT_LIST* list, GEOMETRY* g, u32 count, b8 mark_all) {
    render_object_list_begin(list, mark_all);
    for (u32 i = 0; i < count; ++i) {
        GEOMETRY_RENDER_DATA draw = test_draw(g, i + 1, (f32)i * 10.0f);
        render_object_list_push(list, &draw, i % 3 == 2);
    }
    render_object_list_end(list);
}

static u8 test_object_list_revisions(void) {
    GEOMETRY g = test_box(1.0f);
    RENDER_OBJECT_LIST list = {0};
    test_list_fill(&list, &g, 300, false);
    expect_should_be(300, list.count);
    expect_should_be(100, list.transparent_count);
    expect_should_be(5, list.transparent_indices[1]);
    u64 first = list.revision;
    expect_to_be_true(first > 0);

    // Refilling with the same objects changes nothing.
    test_list_fill(&list, &g, 300, false);
    expect_to_be_true(list.revision == first);
    Matrice4 same = list.objects[4].draw.model;
    render_object_list_model_set(&list, 4, &same);
    expect_to_be_true(list.revision == first);

    // Moving one object only marks that one.
    Matrice4 moved = Matrice4_translation((Vector3){{{1.0f, 2.0f, 3.0f}}});
    render_object_list_model_set(&list, 4, &moved);
    expect_to_be_true(list.revision > first);
    expect_to_be_true(list.objects[4].revision == list.revision);
    expect_to_be_true(list.objects[3].revision == first && list.objects[5].revision == first);
    expect_float_to_be(2.0f, list.objects[4].center.y);

    // Removing objects from the end changes the list but not the objects. Ones that come back count as new.
    u64 before = list.revision;
    test_list_fill(&list, &g, 10, false);
    expect_to_be_true(list.revision > before);
    expect_to_be_true(list.objects[9].revision == first);
    before = list.revision;
    test_list_fill(&list, &g, 12, false);
    expect_to_be_true(list.objects[11].revision > before);
    expect_to_be_true(list.objects[9].revision == first);

    // A changed material or texture marks everything.
    before = list.revision;
    test_list_fill(&list, &g, 12, true);
    expect_to_be_true(list.objects[0].revision > before);

    // A new pose marks one object, and its box follows the geometry's.
    g = test_box(2.0f);
    before = list.revision;
    render_object_list_shape_changed(&list, 3);
    render_object_list_shape_changed(&list, 12);  // There is none.
    expect_to_be_true(list.objects[3].revision == list.revision && list.revision > before);
    expect_to_be_true(list.objects[2].revision <= before);
    expect_float_to_be(2.0f, list.objects[3].half_extents.y);
    expect_float_to_be(30.0f, list.objects[3].center.x);
    expect_float_to_be(1.0f, list.objects[2].half_extents.y);

    // Another list's objects are always newer than anything seen before.
    RENDER_OBJECT_LIST other = {0};
    test_list_fill(&other, &g, 1, false);
    expect_to_be_true(other.objects[0].revision > list.revision);
    render_object_list_destroy(&other);
    render_object_list_destroy(&list);
    expect_to_be_true(list.objects == 0);
    return true;
}

// The box has room for what vertex() can do, whatever the object's size, and follows the material's value.
static u8 test_object_moves(void) {
    GEOMETRY g = test_box(1.0f);
    MATERIAL material = {.move_max = 0.5f}, still = {0};
    RENDER_OBJECT_LIST list = {0};
    for (u32 pass = 0; pass < 2; ++pass) {
        render_object_list_begin(&list, false);
        for (u32 i = 0; i < 2; ++i) {
            GEOMETRY_RENDER_DATA draw = test_draw(&g, i + 1, 0.0f);
            draw.model = Matrice4_scale((Vector3){{{3.0f, 1.0f, 1.0f}}});
            draw.material = i ? &still : &material;
            render_object_list_push(&list, &draw, false);
        }
        render_object_list_end(&list);
        expect_float_to_be(pass ? 5.0f : 3.5f, list.objects[0].half_extents.x);
        expect_float_to_be(pass ? 3.0f : 1.5f, list.objects[0].half_extents.y);
        expect_float_to_be(1.0f, list.objects[1].half_extents.y);
        material.move_max = 2.0f;
    }
    const u64 before = list.revision;
    render_object_list_moves_refresh(&list);
    expect_to_be_true(list.revision == before);
    material.move_max = 0.0f;
    render_object_list_moves_refresh(&list);
    expect_float_to_be(1.0f, list.objects[0].half_extents.y);
    expect_to_be_true(list.objects[0].revision > before && list.objects[1].revision <= before);
    render_object_list_destroy(&list);
    return true;
}

static u8 test_object_bounds_and_ray(void) {
    // A long box turned by 45 degrees needs a box around it that is wide in both directions.
    GEOMETRY g = {0};
    g.extents.min = (Vector3){{{-10.0f, -1.0f, -1.0f}}};
    g.extents.max = (Vector3){{{10.0f, 1.0f, 1.0f}}};
    Matrice4 model = Matrice4_multiply(
        Quaternion_to_Matrice4(Quaternion_from_axis_angle((Vector3){{{0.0f, 1.0f, 0.0f}}}, deg_to_rad(45.0f), false)),
        Matrice4_translation((Vector3){{{0.0f, 0.0f, -30.0f}}}));
    RENDER_OBJECT object = {0};
    render_object_bounds(&g, &model, &object.center, &object.half_extents);
    expect_float_to_be(-30.0f, object.center.z);
    expect_to_be_true(yabs(object.half_extents.x - 7.778f) < 0.01f);
    expect_to_be_true(yabs(object.half_extents.z - 7.778f) < 0.01f);
    expect_float_to_be(1.0f, object.half_extents.y);

    const Vector3 origin = Vector3_zero();
    expect_to_be_true(render_object_hit_by_ray(&object, origin, (Vector3){{{0.0f, 0.0f, -1.0f}}}, 0.0f));
    expect_to_be_true(render_object_hit_by_ray(&object, origin, (Vector3){{{0.3f, 0.0f, -1.0f}}}, 0.0f));
    expect_to_be_false(render_object_hit_by_ray(&object, origin, (Vector3){{{0.0f, 0.0f, 1.0f}}}, 0.0f));
    expect_to_be_false(render_object_hit_by_ray(&object, origin, (Vector3){{{0.0f, 0.1f, -1.0f}}}, 0.0f));
    expect_to_be_true(render_object_hit_by_ray(&object, origin, (Vector3){{{0.0f, 0.1f, -1.0f}}}, 0.1f));

    // Geometry without bounds is never culled.
    GEOMETRY unbounded = {0};
    render_object_bounds(&unbounded, &model, &object.center, &object.half_extents);
    expect_to_be_true(render_object_hit_by_ray(&object, origin, (Vector3){{{0.0f, 0.0f, 1.0f}}}, 0.0f));
    return true;
}

static u8 test_culling_auto_resolution(void) {
    RENDERER_GRAPHICS_SETTINGS s = renderer_graphics_settings_default();
    expect_to_be_true(s.culling_auto);
    expect_to_be_false(s.gpu_culling_enabled);

    s.cube_stress_count = RENDERER_AUTO_GPU_CULL_MIN_INSTANCES;
    renderer_graphics_settings_resolve_culling(&s, 0, 0);
    expect_to_be_true(s.gpu_culling_enabled);
    expect_to_be_true(s.hiz_occlusion_enabled);

    s.cube_stress_count = RENDERER_AUTO_GPU_CULL_MIN_INSTANCES - 1u;
    renderer_graphics_settings_resolve_culling(&s, 0, 0);
    expect_to_be_false(s.gpu_culling_enabled);
    expect_to_be_false(s.hiz_occlusion_enabled);

    // Scene geometries count together with the cubes.
    SCENE_ANALYSIS scene = {0};
    scene.geometry_count = 1u;
    renderer_graphics_settings_resolve_culling(&s, &scene, 0);
    expect_to_be_true(s.gpu_culling_enabled);
    s.cube_stress_count = 0;
    scene.geometry_count = 400u;
    renderer_graphics_settings_resolve_culling(&s, &scene, 0);
    expect_to_be_false(s.gpu_culling_enabled);

    // With multi-draw, scene geometries alone are enough.
    RHI_CAPABILITIES caps = {0};
    scene.geometry_count = RENDERER_AUTO_GPU_CULL_MIN_MULTI_DRAW_GEOMETRIES;
    renderer_graphics_settings_resolve_culling(&s, &scene, &caps);
    expect_to_be_false(s.gpu_culling_enabled);
    caps.supports_bindless = true;
    caps.supports_multi_draw_indirect = true;
    renderer_graphics_settings_resolve_culling(&s, &scene, &caps);
    expect_to_be_true(s.gpu_culling_enabled);
    s.bindless_mdi_enabled = false;
    renderer_graphics_settings_resolve_culling(&s, &scene, &caps);
    expect_to_be_false(s.gpu_culling_enabled);

    // Manual choices are never overridden.
    s.culling_auto = false;
    s.cube_stress_count = 1000000u;
    renderer_graphics_settings_resolve_culling(&s, 0, 0);
    expect_to_be_false(s.gpu_culling_enabled);
    s.gpu_culling_enabled = true;
    s.cube_stress_count = 0;
    renderer_graphics_settings_resolve_culling(&s, 0, 0);
    expect_to_be_true(s.gpu_culling_enabled);
    expect_to_be_false(s.hiz_occlusion_enabled);
    return true;
}

static u8 test_multi_draw_choice(void) {
    RENDERER_GRAPHICS_SETTINGS s = renderer_graphics_settings_default();
    RHI_CAPABILITIES caps = {0};
    expect_to_be_false(renderer_graphics_settings_multi_draw(&s, 0));
    expect_to_be_false(renderer_graphics_settings_multi_draw(&s, &caps));
    caps.supports_bindless = true;
    caps.supports_multi_draw_indirect = true;
    expect_to_be_true(renderer_graphics_settings_multi_draw(&s, &caps));

    // On a Quest, only scenes that are large enough for GPU culling, which starts later there.
    caps.prefers_single_draws = true;
    SCENE_ANALYSIS scene = {0};
    scene.geometry_count = RENDERER_AUTO_GPU_CULL_MIN_MULTI_DRAW_GEOMETRIES_SINGLE_DRAWS - 1u;
    renderer_graphics_settings_resolve_culling(&s, &scene, &caps);
    expect_to_be_false(s.gpu_culling_enabled);
    expect_to_be_false(renderer_graphics_settings_multi_draw(&s, &caps));
    scene.geometry_count = RENDERER_AUTO_GPU_CULL_MIN_MULTI_DRAW_GEOMETRIES_SINGLE_DRAWS;
    renderer_graphics_settings_resolve_culling(&s, &scene, &caps);
    expect_to_be_true(s.gpu_culling_enabled);
    expect_to_be_true(renderer_graphics_settings_multi_draw(&s, &caps));

    // Manual choices are never overridden.
    s.culling_auto = false;
    s.gpu_culling_enabled = false;
    expect_to_be_true(renderer_graphics_settings_multi_draw(&s, &caps));
    s.bindless_mdi_enabled = false;
    expect_to_be_false(renderer_graphics_settings_multi_draw(&s, &caps));
    return true;
}

static u8 test_scene_analysis(void) {
    GEOMETRY_CONFIG small = {0};
    small.vertex_count = 4;
    small.index_count = 6;
    GEOMETRY_CONFIG large = {0};
    large.vertex_count = 500;
    large.index_count = 3000;
    geometry_config_analyze(&small);
    geometry_config_analyze(&large);
    expect_should_be(4, small.analysis.vertex_count);
    expect_should_be(2, small.analysis.triangle_count);

    SCENE_ANALYSIS scene = {0};
    scene_analysis_add_geometry(&scene, &large.analysis);
    scene_analysis_add_geometry(&scene, &small.analysis);
    expect_should_be(2, scene.geometry_count);
    expect_should_be(1002, scene.triangle_count);
    expect_should_be(1000, scene.max_geometry_triangles);
    return true;
}

static u8 test_pick_pixel(void) {
    const Vector4 window = {0};
    u16 x = 0, y = 0;
    // Without a viewport it is the pointer, kept inside the picture.
    expect_to_be_true(render_view_pick_pixel_get(window, 640, 360, 1280, 720, &x, &y));
    expect_should_be(640, x);
    expect_should_be(360, y);
    expect_to_be_true(render_view_pick_pixel_get(window, -3, 9000, 1280, 720, &x, &y));
    expect_should_be(0, x);
    expect_should_be(719, y);
    expect_to_be_false(render_view_pick_pixel_get(window, 0, 0, 0, 720, &x, &y));

    // A picture at a quarter of its width: the corners are inside, one pixel further is outside.
    const Vector4 panel = {{{100.0f, 50.0f, 320.0f, 180.0f}}};
    expect_to_be_true(render_view_pick_pixel_get(panel, 100, 50, 1280, 720, &x, &y));
    expect_should_be(2, x);
    expect_should_be(2, y);
    expect_to_be_true(render_view_pick_pixel_get(panel, 419, 229, 1280, 720, &x, &y));
    expect_should_be(1278, x);
    expect_should_be(718, y);
    expect_to_be_false(render_view_pick_pixel_get(panel, 99, 50, 1280, 720, &x, &y));
    expect_to_be_false(render_view_pick_pixel_get(panel, 420, 50, 1280, 720, &x, &y));
    expect_to_be_false(render_view_pick_pixel_get(panel, 100, 49, 1280, 720, &x, &y));
    expect_to_be_false(render_view_pick_pixel_get(panel, 100, 230, 1280, 720, &x, &y));

    // One that is shown larger than it is.
    const Vector4 large = {{{0.0f, 0.0f, 640.0f, 400.0f}}};
    expect_to_be_true(render_view_pick_pixel_get(large, 639, 399, 64, 40, &x, &y));
    expect_should_be(63, x);
    expect_should_be(39, y);
    return true;
}

void gpu_driven_register_tests(void) {
    test_manager_register_test(test_scene_analysis, "Scene analysis: geometry facts are gathered and summed");
    test_manager_register_test(test_culling_auto_resolution, "GPU-driven: automatic culling follows the workload and respects manual choices");
    test_manager_register_test(test_multi_draw_choice, "GPU-driven: single draws where a GPU prefers them, multi-draw for large scenes");
    test_manager_register_test(test_gpu_driven_struct_alignment, "GPU-driven: indirect command and std430/WGSL struct alignment");
    test_manager_register_test(test_gpu_driven_cull_cpu, "GPU-driven: culling switches each view's draw commands on and off");
    test_manager_register_test(test_gpu_driven_lists, "GPU-driven: draw commands are in lists by what their materials need");
    test_manager_register_test(test_view_planes_match_frustum, "GPU-driven: planes from a view projection match the camera frustum, also for XR eyes");
    test_manager_register_test(test_eyes_planes, "GPU-driven: planes for both XR eyes keep what one of them sees, and little else");
    test_manager_register_test(test_shadow_planes_match_light_space, "GPU-driven: shadow cascade planes agree with the light-space test");
    test_manager_register_test(test_object_list_revisions, "World objects: only what changed gets a new revision");
    test_manager_register_test(test_object_moves, "World objects: boxes have room for vertex()");
    test_manager_register_test(test_object_bounds_and_ray, "World objects: rotated bounds and picking rays");
    test_manager_register_test(test_pick_pixel, "Picking: the pointer on a picture that is shown in a part of the window");
}
