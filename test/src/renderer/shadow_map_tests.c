#include "shadow_map_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <defines.h>
#include <math/ymath.h>
#include <renderer/shadow_map.h>

static u8 test_shadow_cascades_splits_and_snapping(void) {
    SHADOW_MAP_CONFIG cfg = shadow_map_config_default();
    Vector3 light_dir = (Vector3){{{-0.5f, -1.0f, -0.5f}}};
    Vector3 cam_pos = (Vector3){{{10.0f, 5.0f, 9.5f}}};
    Vector3 cam_fwd = (Vector3){{{0.0f, 0.0f, -1.0f}}};

    SHADOW_CASCADE_DATA c0 = {0};
    shadow_map_compute_cascades(light_dir, cam_pos, cam_fwd, &cfg, &c0);

    // Splits must be strictly increasing positive view-space distances.
    expect_to_be_true(c0.split_depths.x > 0.0f);
    expect_to_be_true(c0.split_depths.y > c0.split_depths.x);
    expect_to_be_true(c0.split_depths.z > c0.split_depths.y);
    expect_to_be_true(c0.split_depths.w > c0.split_depths.z);

    // Tiny sub-texel camera jitter must keep every cascade's snapped light matrix identical.
    Vector3 jittered_pos = (Vector3){{{10.001f, 5.001f, 9.501f}}};
    SHADOW_CASCADE_DATA c1 = {0};
    shadow_map_compute_cascades(light_dir, jittered_pos, cam_fwd, &cfg, &c1);

    for (u32 c = 0; c < SHADOW_MAP_CASCADE_COUNT; ++c) {
        for (u32 k = 0; k < 16; ++k) {
            expect_float_to_be(c0.light_spaces[c].data[k], c1.light_spaces[c].data[k]);
        }
    }

    return true;
}

static u8 test_shadow_aabb_light_space_culling(void) {
    Matrice4 id = Matrice4_identity();

    // Inside clip cube [-1, 1] x [-1, 1] x [0, 1].
    expect_to_be_true(shadow_map_aabb_intersects_light_space(
        &id,
        (Vector3){{{-0.2f, -0.2f, 0.2f}}},
        (Vector3){{{0.2f, 0.2f, 0.8f}}}));

    // Outside X (-), X (+), Y (-), Y (+), Z (< 0), Z (> 1).
    expect_to_be_false(shadow_map_aabb_intersects_light_space(
        &id,
        (Vector3){{{-3.0f, -0.2f, 0.2f}}},
        (Vector3){{{-1.5f, 0.2f, 0.8f}}}));
    expect_to_be_false(shadow_map_aabb_intersects_light_space(
        &id,
        (Vector3){{{1.5f, -0.2f, 0.2f}}},
        (Vector3){{{3.0f, 0.2f, 0.8f}}}));
    expect_to_be_false(shadow_map_aabb_intersects_light_space(
        &id,
        (Vector3){{{-0.2f, -3.0f, 0.2f}}},
        (Vector3){{{0.2f, -1.5f, 0.8f}}}));
    expect_to_be_false(shadow_map_aabb_intersects_light_space(
        &id,
        (Vector3){{{-0.2f, 1.5f, 0.2f}}},
        (Vector3){{{0.2f, 3.0f, 0.8f}}}));
    expect_to_be_false(shadow_map_aabb_intersects_light_space(
        &id,
        (Vector3){{{-0.2f, -0.2f, -2.0f}}},
        (Vector3){{{0.2f, 0.2f, -0.2f}}}));
    expect_to_be_false(shadow_map_aabb_intersects_light_space(
        &id,
        (Vector3){{{-0.2f, -0.2f, 1.2f}}},
        (Vector3){{{0.2f, 0.2f, 2.0f}}}));

    // Rotated 45° around Z: square of half-size 0.8 centered at (2.0, 0.0, 0.5) has corner at x = 2.0 - 0.8*sqrt(2) ~= 0.869 <= 1.0.
    Matrice4 rot_z = Matrice4_euler_z(deg_to_rad(45.0f));
    Matrice4 trans = Matrice4_translation((Vector3){{{2.0f, 0.0f, 0.5f}}});
    Matrice4 rot_mvp = Matrice4_multiply(rot_z, trans);
    expect_to_be_true(shadow_map_aabb_intersects_light_space(
        &rot_mvp,
        (Vector3){{{-0.8f, -0.8f, -0.2f}}},
        (Vector3){{{0.8f, 0.8f, 0.2f}}}));

    // Degenerate zero-extent procedural mesh and invalid inverted extents must never be culled.
    Matrice4 far_away = Matrice4_translation((Vector3){{{100.0f, 100.0f, 100.0f}}});
    expect_to_be_true(shadow_map_aabb_intersects_light_space(
        &far_away,
        Vector3_zero(),
        Vector3_zero()));
    expect_to_be_true(shadow_map_aabb_intersects_light_space(
        &far_away,
        (Vector3){{{1.0f, 1.0f, 1.0f}}},
        (Vector3){{{-1.0f, -1.0f, -1.0f}}}));

    return true;
}

static u8 test_shadow_cache_is_current(void) {
    Vector3 sun = (Vector3){{{-0.5f, -1.0f, -0.5f}}};
    Vector3 position = (Vector3){{{10.0f, 5.0f, 9.5f}}};
    Vector3 forward = (Vector3){{{0.0f, 0.0f, -1.0f}}};
    SHADOW_CASCADE_DATA cascades;
    shadow_map_compute_cascades(sun, position, forward, 0, &cascades);

    // Zeroed: nothing was drawn yet, whatever the scene looks like.
    SHADOW_CACHE cache = {0};
    expect_to_be_false(shadow_cache_is_current(&cache, &cascades, 0));

    cache = (SHADOW_CACHE){.valid = true, .objects_revision = 7, .cascades = cascades};
    expect_to_be_true(shadow_cache_is_current(&cache, &cascades, 7));
    expect_to_be_false(shadow_cache_is_current(&cache, &cascades, 8));

    // Moving less than a texel needs no new shadows, but more, turning around, or another sun do.
    SHADOW_CASCADE_DATA other;
    shadow_map_compute_cascades(sun, (Vector3){{{10.001f, 5.001f, 9.501f}}}, forward, 0, &other);
    expect_to_be_true(shadow_cache_is_current(&cache, &other, 7));
    shadow_map_compute_cascades(sun, (Vector3){{{10.1f, 5.0f, 9.5f}}}, forward, 0, &other);
    expect_to_be_false(shadow_cache_is_current(&cache, &other, 7));
    shadow_map_compute_cascades(sun, position, (Vector3){{{1.0f, 0.0f, 0.0f}}}, 0, &other);
    expect_to_be_false(shadow_cache_is_current(&cache, &other, 7));
    shadow_map_compute_cascades((Vector3){{{-0.5f, -1.0f, -0.501f}}}, position, forward, 0, &other);
    expect_to_be_false(shadow_cache_is_current(&cache, &other, 7));

    cache.valid = false;
    expect_to_be_false(shadow_cache_is_current(&cache, &cascades, 7));
    return true;
}

void shadow_map_register_tests(void) {
    test_manager_register_test(test_shadow_cascades_splits_and_snapping, "Shadow map: 4-cascade splits are ordered and texel-snapped under sub-texel jitter");
    test_manager_register_test(test_shadow_aabb_light_space_culling, "Shadow map: light-space AABB culling handles inside, outside, rotated, and degenerate bounds");
    test_manager_register_test(test_shadow_cache_is_current, "Shadow cache: out of date after the sun, the camera or an object changed");
}
