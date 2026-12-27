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

#define ALL_CASCADES ((1u << SHADOW_MAP_CASCADE_COUNT) - 1u)

static const Vector3 cache_sun = {{{-0.5f, -1.0f, -0.5f}}};
static const Vector3 cache_position = {{{10.0f, 5.0f, 9.5f}}};
static const Vector3 cache_forward = {{{0.0f, 0.0f, -1.0f}}};

static void shadow_cache_draw(SHADOW_CACHE* cache, const SHADOW_CASCADE_DATA* cascades, u32 which) {
    for (u32 c = 0; c < SHADOW_MAP_CASCADE_COUNT; ++c) {
        if (which & (1u << c)) {
            cache->cascades[c] = (SHADOW_CASCADE_CACHE){
                .valid = true,
                .light_direction = cascades->light_direction,
                .light_space = cascades->light_spaces[c]};
        }
    }
}

// The ones that can't be used any more, because they don't reach as far as the camera needs.
static u32 cascades_not_covered(const SHADOW_CACHE* cache, const SHADOW_CASCADE_DATA* cascades) {
    u32 which = 0;
    for (u32 c = 0; c < SHADOW_MAP_CASCADE_COUNT; ++c) {
        Vector4 window = shadow_map_window(&cache->cascades[c].light_space, &cascades->needed_spaces[c]);
        which |= shadow_map_window_margin_used(window) > 1.0f ? 1u << c : 0u;
    }
    return which;
}

static u8 test_shadow_cache_scene_changes(void) {
    SHADOW_CASCADE_DATA cascades;
    shadow_map_compute_cascades(cache_sun, cache_position, cache_forward, 0, &cascades);

    // Zeroed: nothing was drawn yet, whatever the scene looks like.
    SHADOW_CACHE cache = {0};
    expect_should_be(ALL_CASCADES, shadow_cache_outdated_cascades(&cache, &cascades, true));

    shadow_cache_draw(&cache, &cascades, ALL_CASCADES);
    expect_should_be(0, shadow_cache_outdated_cascades(&cache, &cascades, true));

    SHADOW_CASCADE_DATA other;
    shadow_map_compute_cascades((Vector3){{{-0.5f, -1.0f, -0.501f}}}, cache_position, cache_forward, 0, &other);
    expect_should_be(ALL_CASCADES, shadow_cache_outdated_cascades(&cache, &other, true));

    // Only the ones that are out of date.
    cache.cascades[2].valid = false;
    expect_should_be(1u << 2, shadow_cache_outdated_cascades(&cache, &cascades, true));
    return true;
}

static u8 test_shadow_cache_boxes(void) {
    // Beside the camera, at right angles to the light, so only the distance decides which cascades show a box.
    SHADOW_CASCADE_DATA cascades;
    shadow_map_compute_cascades(cache_sun, cache_position, cache_forward, 0, &cascades);
    Vector3 light_x = Vector3_normalized(Vector3_cross(cache_sun, (Vector3){{{0.0f, 1.0f, 0.0f}}}));
    const Vector3 half = {{{0.5f, 0.5f, 0.5f}}};
    const struct {
        f32 distance;
        u32 cascades;
    } boxes[] = {{0.0f, ALL_CASCADES}, {40.0f, 0xE}, {80.0f, 0xC}, {140.0f, 0x8}, {400.0f, 0}};
    for (u32 i = 0; i < sizeof(boxes) / sizeof(boxes[0]); ++i) {
        SHADOW_CACHE cache = {0};
        shadow_cache_draw(&cache, &cascades, ALL_CASCADES);
        shadow_cache_box_changed(&cache, Vector3_add(cache_position, Vector3_multiply_scalar(light_x, boxes[i].distance)), half);
        // The second eye never draws for objects. The first one has already done so.
        expect_should_be(boxes[i].cascades, shadow_cache_outdated_cascades(&cache, &cascades, false));
        shadow_cache_draw(&cache, &cascades, boxes[i].cascades);
        expect_should_be(0, shadow_cache_outdated_cascades(&cache, &cascades, false));
    }

    // An object without bounds is everywhere.
    SHADOW_CACHE cache = {0};
    shadow_cache_draw(&cache, &cascades, ALL_CASCADES);
    shadow_cache_box_changed(&cache, Vector3_zero(), (Vector3){{{1e6f, 1e6f, 1e6f}}});
    expect_should_be(ALL_CASCADES, shadow_cache_outdated_cascades(&cache, &cascades, false));
    return true;
}

// What waves in the wind is never late, also where other changes may be, and nothing else is drawn for it.
static u8 test_shadow_cache_animated(void) {
    SHADOW_CASCADE_DATA cascades;
    shadow_map_compute_cascades(cache_sun, cache_position, cache_forward, 0, &cascades);
    const Vector3 light_x = Vector3_normalized(Vector3_cross(cache_sun, (Vector3){{{0.0f, 1.0f, 0.0f}}})), half = {{{0.5f, 0.5f, 0.5f}}};
    const struct {
        f32 distance;
        u32 cascades;
    } boxes[] = {{0.0f, ALL_CASCADES}, {40.0f, 0xE}, {140.0f, 0x8}, {400.0f, 0}};
    for (u32 i = 0; i < sizeof(boxes) / sizeof(boxes[0]); ++i) {
        SHADOW_CACHE cache = {0};
        shadow_cache_draw(&cache, &cascades, ALL_CASCADES);
        for (u32 frame = 0; frame < 5; ++frame) {
            shadow_cache_box_animated(&cache, Vector3_add(cache_position, Vector3_multiply_scalar(light_x, boxes[i].distance)), half);
            const u32 outdated = shadow_cache_outdated_cascades(&cache, &cascades, true);
            expect_should_be(boxes[i].cascades, outdated);
            shadow_cache_draw(&cache, &cascades, outdated);
        }
        // The time stands still.
        expect_should_be(0, shadow_cache_outdated_cascades(&cache, &cascades, true));
    }
    // Others that wait still get their turn.
    SHADOW_CACHE cache = {0};
    shadow_cache_draw(&cache, &cascades, ALL_CASCADES);
    cache.cascades[0].is_animated = true;
    cache.cascades[3].objects_changed = true;
    expect_should_be(0x9, shadow_cache_outdated_cascades(&cache, &cascades, true));
    return true;
}

static u8 test_shadow_cache_lag(void) {
    SHADOW_CASCADE_DATA cascades;
    shadow_map_compute_cascades(cache_sun, cache_position, cache_forward, 0, &cascades);
    const Vector3 half = {{{0.5f, 0.5f, 0.5f}}};
    const u32 max_late[SHADOW_MAP_CASCADE_COUNT] = {0, 1, SHADOW_MAP_CACHE_MAX_FRAMES_LATE, SHADOW_MAP_CACHE_MAX_FRAMES_LATE};

    // An object that moves all the time next to the camera.
    SHADOW_CACHE cache = {0};
    shadow_cache_draw(&cache, &cascades, ALL_CASCADES);
    u32 late[SHADOW_MAP_CASCADE_COUNT] = {0};
    u32 draws = 0;
    for (u32 frame = 0; frame < 400; ++frame) {
        shadow_cache_box_changed(&cache, cache_position, half);
        u32 outdated = shadow_cache_outdated_cascades(&cache, &cascades, true);
        shadow_cache_draw(&cache, &cascades, outdated);
        for (u32 c = 0; c < SHADOW_MAP_CASCADE_COUNT; ++c) {
            b8 is_drawn = (outdated >> c) & 1u;
            draws += is_drawn;
            late[c] = is_drawn ? 0 : late[c] + 1;
            expect_to_be_true(late[c] <= max_late[c]);
        }
    }
    expect_to_be_true(draws <= 810);

    // One change: all of them show it in time, each is drawn once, and then nothing is.
    shadow_cache_draw(&cache, &cascades, ALL_CASCADES);
    shadow_cache_box_changed(&cache, cache_position, half);
    u32 drawn = 0;
    for (u32 frame = 0; frame <= SHADOW_MAP_CACHE_MAX_FRAMES_LATE; ++frame) {
        u32 outdated = shadow_cache_outdated_cascades(&cache, &cascades, true);
        expect_should_be(0, outdated & drawn);
        shadow_cache_draw(&cache, &cascades, outdated);
        drawn |= outdated;
    }
    expect_should_be(ALL_CASCADES, drawn);
    expect_should_be(0, shadow_cache_outdated_cascades(&cache, &cascades, true));
    return true;
}

static u8 test_shadow_cache_camera_moves(void) {
    SHADOW_CASCADE_DATA start, moved;
    shadow_map_compute_cascades(cache_sun, cache_position, cache_forward, 0, &start);
    SHADOW_CACHE cache = {0};
    shadow_cache_draw(&cache, &start, ALL_CASCADES);

    // The first cascade reaches 16 units and is drawn with a quarter more, so 4 units along one of the light's axes.
    Vector3 light_x = Vector3_normalized(Vector3_cross(cache_sun, (Vector3){{{0.0f, 1.0f, 0.0f}}}));
    const struct {
        f32 distance;
        u32 due, early;
    } steps[] = {
        {0.01f, 0, 0},
        {2.0f, 0, 0},
        {3.0f, 0, 1u << 0},
        {4.1f, 1u << 0, 1u << 0},
        {-4.1f, 1u << 0, 1u << 0},
        {9.5f, 1u << 0, 1u << 0},
        {10.2f, (1u << 0) | (1u << 1), (1u << 0) | (1u << 1)},
        {40.0f, ALL_CASCADES, ALL_CASCADES},
    };
    for (u32 i = 0; i < sizeof(steps) / sizeof(steps[0]); ++i) {
        Vector3 position = Vector3_add(cache_position, Vector3_multiply_scalar(light_x, steps[i].distance));
        shadow_map_compute_cascades(cache_sun, position, cache_forward, 0, &moved);
        expect_should_be(steps[i].due, cascades_not_covered(&cache, &moved));
        expect_should_be(steps[i].early, shadow_cache_outdated_cascades(&cache, &moved, true));
    }

    // Turning around moves all of them, as they are in front of the camera.
    shadow_map_compute_cascades(cache_sun, cache_position, (Vector3){{{0.0f, 0.0f, 1.0f}}}, 0, &moved);
    expect_should_be(ALL_CASCADES, shadow_cache_outdated_cascades(&cache, &moved, true));

    // Each cascade that isn't due covers all that is needed: a corner of the needed box is in the drawn one.
    Vector3 along_light = Vector3_add(cache_position, Vector3_multiply_scalar(Vector3_normalized(cache_sun), 30.0f));
    shadow_map_compute_cascades(cache_sun, along_light, cache_forward, 0, &moved);
    expect_should_be(0, cascades_not_covered(&cache, &moved));
    along_light = Vector3_add(cache_position, Vector3_multiply_scalar(Vector3_normalized(cache_sun), 51.0f));
    shadow_map_compute_cascades(cache_sun, along_light, cache_forward, 0, &moved);
    expect_should_be(ALL_CASCADES, cascades_not_covered(&cache, &moved));
    return true;
}

static u8 test_shadow_cache_settles(void) {
    // Walk and turn like a player would, and stop at every tenth step: after that, each frame may draw only one cascade,
    // and soon none.
    SHADOW_CACHE cache = {0};
    u32 draws = 0;
    for (u32 step = 0; step <= 200; ++step) {
        f32 angle = (f32)step * 0.03f;
        Vector3 position = Vector3_add(cache_position, (Vector3){{{(f32)step * 0.2f, 0.0f, ysin(angle) * 3.0f}}});
        SHADOW_CASCADE_DATA cascades;
        shadow_map_compute_cascades(cache_sun, position, (Vector3){{{ysin(angle), 0.0f, -ycos(angle)}}}, 0, &cascades);
        u32 frames = step % 10 == 0 ? 6 : 1;
        for (u32 frame = 0; frame < frames; ++frame) {
            u32 outdated = shadow_cache_outdated_cascades(&cache, &cascades, true);
            shadow_cache_draw(&cache, &cascades, outdated);
            u32 count = 0;
            for (u32 c = 0; c < SHADOW_MAP_CASCADE_COUNT; ++c) {
                count += (outdated >> c) & 1u;
                Vector4 window = shadow_map_window(&cache.cascades[c].light_space, &cascades.needed_spaces[c]);
                expect_to_be_true(shadow_map_window_margin_used(window) <= 1.0f);
            }
            draws += count;
            if (frame > 0) {
                expect_to_be_true(count <= 1);
            }
            if (frame == 5) {
                expect_should_be(0, count);
            }
        }
    }
    // Drawing all of them for every step would be 804.
    expect_to_be_true(draws > SHADOW_MAP_CASCADE_COUNT && draws < 200);
    return true;
}

static u8 test_shadow_window(void) {
    // Whenever a cascade was drawn, its window has to give the same place in the needed box.
    SHADOW_CASCADE_DATA drawn, now;
    shadow_map_compute_cascades(cache_sun, cache_position, cache_forward, 0, &drawn);
    shadow_map_compute_cascades(cache_sun, Vector3_add(cache_position, (Vector3){{{1.5f, 0.5f, -2.0f}}}), cache_forward, 0, &now);
    const Vector3 point = {{{12.0f, 3.0f, 1.0f}}};
    for (u32 c = 0; c < SHADOW_MAP_CASCADE_COUNT; ++c) {
        expect_float_to_be(0.0f, shadow_map_window_margin_used(shadow_map_window(&drawn.light_spaces[c], &drawn.needed_spaces[c])));
        Vector4 window = shadow_map_window(&drawn.light_spaces[c], &now.needed_spaces[c]);
        for (u32 axis = 0; axis < 3; ++axis) {
            const f32* d = drawn.light_spaces[c].data;
            const f32* n = now.needed_spaces[c].data;
            f32 in_drawn = point.x * d[axis] + point.y * d[4 + axis] + point.z * d[8 + axis] + d[12 + axis];
            f32 in_needed = point.x * n[axis] + point.y * n[4 + axis] + point.z * n[8 + axis] + n[12 + axis];
            expect_to_be_true(yabs(in_drawn * window.w + window.elements[axis] - in_needed) < 1e-4f);
        }
    }
    return true;
}

void shadow_map_register_tests(void) {
    test_manager_register_test(test_shadow_cascades_splits_and_snapping, "Shadow map: 4-cascade splits are ordered and texel-snapped under sub-texel jitter");
    test_manager_register_test(test_shadow_aabb_light_space_culling, "Shadow map: light-space AABB culling handles inside, outside, rotated, and degenerate bounds");
    test_manager_register_test(test_shadow_cache_scene_changes, "Shadow cache: all cascades are out of date after the sun turned");
    test_manager_register_test(test_shadow_cache_boxes, "Shadow cache: a changed object outdates only the cascades that show it");
    test_manager_register_test(test_shadow_cache_animated, "Shadow cache: what moves with the time is never late");
    test_manager_register_test(test_shadow_cache_lag, "Shadow cache: with lag, distant cascades take turns and are never too late");
    test_manager_register_test(test_shadow_cache_camera_moves, "Shadow cache: cascades are out of date once the camera leaves their margin");
    test_manager_register_test(test_shadow_cache_settles, "Shadow cache: cascades take turns while the camera moves, and settle when it stops");
    test_manager_register_test(test_shadow_window, "Shadow cache: windows map drawn shadows to the box needed now");
}
