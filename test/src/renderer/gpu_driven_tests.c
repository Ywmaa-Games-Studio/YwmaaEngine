#include "gpu_driven_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <defines.h>
#include <math/ymath.h>
#include <renderer/gpu_driven.h>
#include <renderer/renderer_frontend.h>
#include <systems/geometry_system.h>

static u8 test_gpu_driven_struct_alignment(void) {
    expect_should_be(20, sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND));
    expect_should_be(112, sizeof(GPU_INSTANCE_DATA));
    expect_should_be(0, sizeof(GPU_INSTANCE_DATA) % 16);
    expect_should_be(192, sizeof(GPU_FRUSTUM_UNIFORM));
    expect_should_be(0, sizeof(GPU_FRUSTUM_UNIFORM) % 16);
    expect_should_be(192, sizeof(GPU_CUBE_CULL_UNIFORM));
    expect_should_be(0, sizeof(GPU_CUBE_CULL_UNIFORM) % 16);
    expect_should_be(16, sizeof(GPU_HIZ_BUILD_UNIFORM));
    expect_should_be(0, (GPU_HIZ_SLOT_FLOATS * sizeof(f32)) % 256);
    return true;
}

static u8 test_gpu_driven_cull_cpu_buckets(void) {
    Vector3 cam_pos = {{{0.0f, 0.0f, 0.0f}}};
    Vector3 forward = {{{0.0f, 0.0f, -1.0f}}};
    Vector3 right = {{{1.0f, 0.0f, 0.0f}}};
    Vector3 up = {{{0.0f, 1.0f, 0.0f}}};
    Frustum f = frustum_create(&cam_pos, &forward, &right, &up, 16.0f / 9.0f, deg_to_rad(60.0f), 0.1f, 100.0f);

    GPU_DRAW_BUCKET buckets[2] = {
        {.index_count = 36, .first_index = 0, .vertex_offset = 0, .first_instance = 0, .max_instances = 4},
        {.index_count = 12, .first_index = 36, .vertex_offset = 8, .first_instance = 4, .max_instances = 4},
    };

    GPU_INSTANCE_DATA instances[4] = {0};
    // 0: bucket 0, inside frustum
    instances[0].bounds_center_radius = (Vector4){{{0.0f, 0.0f, -10.0f, 1.0f}}};
    instances[0].bounds_extents_pad = (Vector4){{{1.0f, 1.0f, 1.0f, 0.0f}}};
    instances[0].bucket_index = 0;
    instances[0].flags = GPU_INSTANCE_FLAG_ACTIVE | GPU_INSTANCE_FLAG_VISIBLE;

    // 1: bucket 0, behind camera (culled)
    instances[1].bounds_center_radius = (Vector4){{{0.0f, 0.0f, 15.0f, 1.0f}}};
    instances[1].bounds_extents_pad = (Vector4){{{1.0f, 1.0f, 1.0f, 0.0f}}};
    instances[1].bucket_index = 0;
    instances[1].flags = GPU_INSTANCE_FLAG_ACTIVE | GPU_INSTANCE_FLAG_VISIBLE;

    // 2: bucket 1, outside right plane (culled)
    instances[2].bounds_center_radius = (Vector4){{{50.0f, 0.0f, -10.0f, 1.0f}}};
    instances[2].bounds_extents_pad = (Vector4){{{1.0f, 1.0f, 1.0f, 0.0f}}};
    instances[2].bucket_index = 1;
    instances[2].flags = GPU_INSTANCE_FLAG_ACTIVE | GPU_INSTANCE_FLAG_VISIBLE;

    // 3: bucket 1, inside frustum
    instances[3].bounds_center_radius = (Vector4){{{2.0f, 1.0f, -20.0f, 1.0f}}};
    instances[3].bounds_extents_pad = (Vector4){{{1.0f, 1.0f, 1.0f, 0.0f}}};
    instances[3].bucket_index = 1;
    instances[3].flags = GPU_INSTANCE_FLAG_ACTIVE | GPU_INSTANCE_FLAG_VISIBLE;

    GPU_FRUSTUM_UNIFORM uf;
    gpu_driven_frustum_pack(&f, 4, 2, &uf);

    RHI_DRAW_INDEXED_INDIRECT_COMMAND cmds[2] = {0};
    u32 visible_indices[8] = {0};
    u32 total = gpu_driven_cull_cpu(&uf, instances, 4, buckets, 2, cmds, visible_indices, 8);

    expect_should_be(2, total);
    expect_should_be(1, cmds[0].instance_count);
    expect_should_be(36, cmds[0].index_count);
    expect_should_be(0, cmds[0].first_instance);
    expect_should_be(0, visible_indices[0]);

    expect_should_be(1, cmds[1].instance_count);
    expect_should_be(12, cmds[1].index_count);
    expect_should_be(4, cmds[1].first_instance);
    expect_should_be(3, visible_indices[4]);
    return true;
}

static u8 test_gpu_driven_bucket_overflow_clamp(void) {
    Vector3 cam_pos = {{{0.0f, 0.0f, 0.0f}}};
    Vector3 forward = {{{0.0f, 0.0f, -1.0f}}};
    Vector3 right = {{{1.0f, 0.0f, 0.0f}}};
    Vector3 up = {{{0.0f, 1.0f, 0.0f}}};
    Frustum f = frustum_create(&cam_pos, &forward, &right, &up, 1.0f, deg_to_rad(60.0f), 0.1f, 100.0f);

    GPU_DRAW_BUCKET bucket = {.index_count = 6, .first_index = 0, .vertex_offset = 0, .first_instance = 0, .max_instances = 2};
    GPU_INSTANCE_DATA instances[3] = {0};
    for (u32 i = 0; i < 3; ++i) {
        instances[i].bounds_center_radius = (Vector4){{{0.0f, 0.0f, -10.0f, 1.0f}}};
        instances[i].bounds_extents_pad = (Vector4){{{1.0f, 1.0f, 1.0f, 0.0f}}};
        instances[i].bucket_index = 0;
        instances[i].flags = GPU_INSTANCE_FLAG_ACTIVE | GPU_INSTANCE_FLAG_VISIBLE;
    }

    GPU_FRUSTUM_UNIFORM uf;
    gpu_driven_frustum_pack(&f, 3, 1, &uf);

    RHI_DRAW_INDEXED_INDIRECT_COMMAND cmd = {0};
    u32 visible_indices[3] = {99, 99, 99};
    u32 total = gpu_driven_cull_cpu(&uf, instances, 3, &bucket, 1, &cmd, visible_indices, 3);

    expect_should_be(2, total);
    expect_should_be(2, cmd.instance_count);
    expect_should_be(0, visible_indices[0]);
    expect_should_be(1, visible_indices[1]);
    expect_should_be(99, visible_indices[2]);
    return true;
}

static u8 test_culling_auto_resolution(void) {
    RENDERER_GRAPHICS_SETTINGS s = renderer_graphics_settings_default();
    expect_to_be_true(s.culling_auto);
    expect_to_be_false(s.gpu_culling_enabled);

    s.cube_stress_count = RENDERER_AUTO_GPU_CULL_MIN_INSTANCES;
    renderer_graphics_settings_resolve_culling(&s, 0);
    expect_to_be_true(s.gpu_culling_enabled);
    expect_to_be_true(s.hiz_occlusion_enabled);

    s.cube_stress_count = RENDERER_AUTO_GPU_CULL_MIN_INSTANCES - 1u;
    renderer_graphics_settings_resolve_culling(&s, 0);
    expect_to_be_false(s.gpu_culling_enabled);
    expect_to_be_false(s.hiz_occlusion_enabled);

    // Scene geometries count together with the cubes.
    SCENE_ANALYSIS scene = {0};
    scene.geometry_count = 1u;
    renderer_graphics_settings_resolve_culling(&s, &scene);
    expect_to_be_true(s.gpu_culling_enabled);
    s.cube_stress_count = 0;
    scene.geometry_count = 400u;
    renderer_graphics_settings_resolve_culling(&s, &scene);
    expect_to_be_false(s.gpu_culling_enabled);

    // Manual choices are never overridden.
    s.culling_auto = false;
    s.cube_stress_count = 1000000u;
    renderer_graphics_settings_resolve_culling(&s, 0);
    expect_to_be_false(s.gpu_culling_enabled);
    s.gpu_culling_enabled = true;
    s.cube_stress_count = 0;
    renderer_graphics_settings_resolve_culling(&s, 0);
    expect_to_be_true(s.gpu_culling_enabled);
    expect_to_be_false(s.hiz_occlusion_enabled);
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

void gpu_driven_register_tests(void) {
    test_manager_register_test(test_scene_analysis, "Scene analysis: geometry facts are gathered and summed");
    test_manager_register_test(test_culling_auto_resolution, "GPU-driven: automatic culling follows the workload and respects manual choices");
    test_manager_register_test(test_gpu_driven_struct_alignment, "GPU-driven: indirect command and std430/WGSL struct alignment");
    test_manager_register_test(test_gpu_driven_cull_cpu_buckets, "GPU-driven: CPU bucket culling compacts visible indices");
    test_manager_register_test(test_gpu_driven_bucket_overflow_clamp, "GPU-driven: bucket max_instances clamp prevents overflow");
}
