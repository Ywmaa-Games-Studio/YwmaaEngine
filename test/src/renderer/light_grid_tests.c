#include "light_grid_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <stddef.h>

#include <defines.h>
#include <math/ymath.h>
#include <renderer/light_grid.h>

static RENDER_LIGHT_GRID grid;
static POINT_LIGHT_DATA lights[MAX_POINT_LIGHTS];

// The same numbers in every run.
static u32 seed;
static f32 number_between(f32 min, f32 max) {
    seed = seed * 1664525u + 1013904223u;
    return min + (max - min) * (f32)(seed >> 8) / 16777216.0f;
}

static void lights_make(u32 count, f32 min_range, f32 max_range) {
    seed = 7;
    for (u32 i = 0; i < count; ++i) {
        lights[i] = (POINT_LIGHT_DATA){
            .color = {{{1.0f, 1.0f, 1.0f, 1.0f}}},
            .position = {{{number_between(-40.0f, 40.0f), number_between(-5.0f, 20.0f), number_between(-40.0f, 40.0f), 0.0f}}},
            .constant_f = 1.0f,
            .range = number_between(min_range, max_range)};
    }
}

static b8 cell_has_light(u32 cell, u32 light) {
    u32 first = grid.cells[cell] & 0xfffffu;
    for (u32 i = 0; i < grid.cells[cell] >> 20u; ++i) {
        if (grid.indices[first + i] == light) {
            return true;
        }
    }
    return false;
}

// Looks at random places that an eye sees. Each needs all the lights that reach it. Returns how many too many the cells
// have, per light that is needed, or -1.
static f32 grid_check(const RENDER_EYES* eyes, u32 light_count, f32 farthest) {
    light_grid_build(&grid, eyes, lights, light_count);
    u32 needed = 0, there = 0;
    for (u32 n = 0; n < 20000; ++n) {
        const u32 eye = n % eyes->count;
        // From close to the eye to the end, more of them close by.
        f32 part = number_between(0.0f, 1.0f);
        Matrice4 to_world = Matrice4_inverse(Matrice4_multiply(eyes->views[eye], eyes->projections[eye]));
        f32 x = number_between(-1.0f, 1.0f), y = number_between(-1.0f, 1.0f);
        Vector4 near_point = Vector4_multiply_Matrice4((Vector4){{{x, y, -1.0f, 1.0f}}}, to_world);
        Vector4 far_point = Vector4_multiply_Matrice4((Vector4){{{x, y, 1.0f, 1.0f}}}, to_world);
        Vector3 from = {{{near_point.x / near_point.w, near_point.y / near_point.w, near_point.z / near_point.w}}};
        Vector3 to = {{{far_point.x / far_point.w, far_point.y / far_point.w, far_point.z / far_point.w}}};
        Vector3 at = Vector3_add(from, Vector3_multiply_scalar(Vector3_sub(to, from), part * part * farthest));

        u32 cell = light_grid_cell_at(&grid, at);
        there += cell < LIGHT_GRID_CELL_COUNT ? grid.cells[cell] >> 20u : 0;
        for (u32 i = 0; i < grid.light_count; ++i) {
            Vector3 center = {{{grid.lights[i].position.x, grid.lights[i].position.y, grid.lights[i].position.z}}};
            // Light is almost gone at the end of the range, so rounding doesn't matter there.
            if (Vector3_distance(at, center) < ysqrt(1.0f / grid.lights[i].position.w) * 0.999f) {
                ++needed;
                if (cell == LIGHT_GRID_CELL_COUNT || !cell_has_light(cell, i)) {
                    PRINT_ERROR("Light %u is missing in cell %u.", i, cell);
                    return -1.0f;
                }
            }
        }
    }
    return needed > 0 ? (f32)(there - needed) / (f32)needed : -1.0f;
}

static RENDER_EYES camera_make(Matrice4 projection) {
    Vector3 position = {{{3.0f, 4.0f, 10.0f}}};
    Matrice4 view = Matrice4_look_at(position, (Vector3){{{-6.0f, 2.0f, -8.0f}}}, Vector3_up());
    return render_eyes_single(projection, view, position);
}

static u8 test_light_grid_layout(void) {
    // As in shader.wgsl.
    expect_should_be(64, offsetof(RENDER_LIGHT_GRID, light_count));
    expect_should_be(80, offsetof(RENDER_LIGHT_GRID, cells));
    expect_should_be(80 + 4 * 16 * 9 * 24, offsetof(RENDER_LIGHT_GRID, lights));
    expect_should_be(0, offsetof(RENDER_LIGHT_GRID, lights) % 16);
    expect_should_be(48, sizeof(LIGHT_GRID_LIGHT));
    expect_should_be(0, offsetof(RENDER_LIGHT_GRID, indices) % 4);
    return true;
}

static u8 test_light_grid_perspective(void) {
    RENDER_EYES eyes = camera_make(Matrice4_perspective(deg_to_rad(60.0f), 16.0f / 9.0f, 0.1f, 1000.0f));
    lights_make(256, 2.0f, 8.0f);
    f32 extra = grid_check(&eyes, 256, 0.08f);
    expect_to_be_true(extra >= 0.0f);
    expect_to_be_true(extra < 3.5f);

    // A few that reach far, and one around the camera.
    lights_make(10, 30.0f, 60.0f);
    lights[0].position = eyes.positions[0];
    expect_to_be_true(grid_check(&eyes, 10, 0.2f) >= 0.0f);
    return true;
}

static u8 test_light_grid_eyes(void) {
    // Sees more to one side, as the eyes of a headset do. They look a little outwards.
    RENDER_EYES eyes = {.count = 2};
    for (u32 i = 0; i < 2; ++i) {
        f32 side = i == 0 ? -1.0f : 1.0f;
        eyes.projections[i] = Matrice4_perspective(deg_to_rad(95.0f), 0.95f, 0.05f, 1000.0f);
        eyes.projections[i].data[8] = side * 0.2f;
        eyes.projections[i].data[9] = -0.1f;
        Vector3 position = {{{3.0f + side * 0.034f, 4.0f, 10.0f}}};
        eyes.views[i] = Matrice4_look_at(position, (Vector3){{{3.0f + side * 1.5f, 3.0f, -5.0f}}}, Vector3_up());
        eyes.positions[i] = (Vector4){{{position.x, position.y, position.z, 0.0f}}};
    }
    lights_make(256, 1.0f, 8.0f);
    lights[0].position = eyes.positions[1];
    f32 extra = grid_check(&eyes, 256, 0.08f);
    expect_to_be_true(extra >= 0.0f);
    expect_to_be_true(extra < 3.5f);
    return true;
}

static u8 test_light_grid_orthographic(void) {
    RENDER_EYES eyes = camera_make(Matrice4_orthographic(-20.0f, 20.0f, -12.0f, 12.0f, -30.0f, 100.0f));
    lights_make(256, 2.0f, 8.0f);
    expect_to_be_true(grid_check(&eyes, 256, 1.0f) >= 0.0f);
    return true;
}

static u8 test_light_grid_limits(void) {
    RENDER_EYES eyes = camera_make(Matrice4_perspective(deg_to_rad(60.0f), 16.0f / 9.0f, 0.1f, 1000.0f));
    light_grid_build(&grid, &eyes, lights, 0);
    expect_should_be(0, grid.light_count);

    // Behind the camera.
    lights_make(1, 2.0f, 2.0f);
    lights[0].position = (Vector4){{{12.0f, 4.0f, 28.0f, 0.0f}}};
    light_grid_build(&grid, &eyes, lights, 1);
    expect_should_be(0, grid.light_count);

    // Everywhere, which is too many for the indices: every cell in front keeps some.
    lights_make(256, 500.0f, 500.0f);
    light_grid_build(&grid, &eyes, lights, 256);
    expect_to_be_true(grid.index_count <= LIGHT_GRID_MAX_INDICES);
    for (u32 i = 0; i < LIGHT_GRID_CELL_COUNT / 2; ++i) {
        expect_to_be_true((grid.cells[i] >> 20u) >= 10);
    }
    return true;
}

static u8 test_light_range(void) {
    POINT_LIGHT_DATA light = {.color = {{{1.0f, 0.5f, 0.0f, 1.0f}}}, .constant_f = 1.0f, .linear = 0.35f, .quadratic = 0.44f};
    f32 range = light_system_point_range(&light);
    f32 left = 1.0f / (1.0f + 0.35f * range + 0.44f * range * range);
    expect_to_be_true(left > 0.0024f && left < 0.0026f);
    light.color.r = 10.0f;
    expect_to_be_true(light_system_point_range(&light) > range * 2.0f);
    light.range = 3.0f;
    expect_float_to_be(3.0f, light_system_point_range(&light));
    light = (POINT_LIGHT_DATA){.constant_f = 1.0f};
    expect_float_to_be(0.0f, light_system_point_range(&light));  // It is off.
    return true;
}

void light_grid_register_tests(void) {
    test_manager_register_test(test_light_grid_layout, "Light grid: laid out as in the shader");
    test_manager_register_test(test_light_grid_perspective, "Light grid: every place gets the lights that reach it, and few others");
    test_manager_register_test(test_light_grid_eyes, "Light grid: one grid for both XR eyes");
    test_manager_register_test(test_light_grid_orthographic, "Light grid: orthographic cameras");
    test_manager_register_test(test_light_grid_limits, "Light grid: no lights, lights behind the camera, and too many");
    test_manager_register_test(test_light_range, "Light grid: how far a light without a range reaches");
}
