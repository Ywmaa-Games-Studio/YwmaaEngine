#include "debug_lines_demo.h"

#include <math/transform.h>
#include <math/ymath.h>
#include <renderer/debug_lines.h>

static Vector3 at(f32 x, f32 y, f32 z) {
    return (Vector3){{{x, y, z}}};
}

void debug_lines_demo(void) {
    const DEBUG_LINE_STYLE grid = {.color = {{{0.8f, 0.8f, 0.8f, 0.5f}}}, .width = 1.0f};
    const DEBUG_LINE_STYLE yellow = {.color = {{{1.0f, 0.8f, 0.1f, 1.0f}}}, .width = 2.0f};
    const DEBUG_LINE_STYLE blue = {.color = {{{0.2f, 0.7f, 1.0f, 1.0f}}}};
    const DEBUG_LINE_STYLE overlay = {.width = 4.0f, .overlay = true};
    const DEBUG_LINE_STYLE overlay_red = {.color = {{{1.0f, 0.3f, 0.3f, 0.8f}}}, .width = 2.0f, .overlay = true};
    const Extents3D unit = {.min = at(-0.5f, -0.5f, -0.5f), .max = at(0.5f, 0.5f, 0.5f)};

    // Large ones, partly behind walls.
    debug_grid(at(0.0f, 1.0f, 0.0f), 10.0f, 40, &grid);
    debug_sphere(at(-20.0f, 85.0f, 20.0f), 18.0f, &blue);
    Transform transform = transform_from_position_rotation_scale(at(30.0f, 70.0f, 0.0f), Quaternion_from_axis_angle(Vector3_up(), 0.6f, true), at(30.0f, 20.0f, 40.0f));
    Matrice4 turned = transform_local_get(&transform);
    debug_box(unit, &turned, &yellow);
    debug_arrow(at(-60.0f, 60.0f, -40.0f), at(-60.0f, 100.0f, -40.0f), &yellow);
    // Over everything.
    debug_axes(&turned, 25.0f, &overlay);
    debug_box((Extents3D){.min = at(-120.0f, 0.0f, -60.0f), .max = at(110.0f, 80.0f, 55.0f)}, 0, &overlay_red);
    // Seen from inside.
    debug_circle(at(20.0f, 1.0f, 0.0f), Vector3_up(), 8.0f, &yellow);
    debug_box((Extents3D){.min = at(15.0f, 1.0f, -5.0f), .max = at(25.0f, 11.0f, 5.0f)}, 0, &blue);
}
