#include "debug_lines_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <core/logger.h>
#include <defines.h>
#include <math/transform.h>
#include <math/ymath.h>
#include <renderer/debug_lines.h>

static const DEBUG_LINE_STYLE hidden = {.color = {{{1.0f, 0.5f, 0.0f, 2.0f}}}};
static const DEBUG_LINE_STYLE overlay = {.width = 3.0f, .overlay = true};

static u8 test_debug_lines_list(void) {
    debug_lines_clear();
    expect_should_be(0, debug_lines_count());
    debug_line(Vector3_zero(), Vector3_up(), &overlay);
    expect_should_be(1, debug_lines_count());
    expect_to_be_false(debug_lines_need_depth());
    debug_line(Vector3_right(), Vector3_up(), &hidden);
    expect_should_be(2, debug_lines_count());
    expect_to_be_true(debug_lines_need_depth());

    const DEBUG_LINE_VERTEX* vertices = debug_lines_vertices();
    for (u32 i = 0; i < 4; ++i) {
        expect_should_be(3 * 256 + DEBUG_LINE_STYLE_OVERLAY_BIT, vertices[i].style);
        expect_should_be(256 + 128, vertices[4 + i].style);  // 1.5 pixels if no width is given.
        expect_should_be(0xFF0080FFu, vertices[4 + i].color);
        expect_float_to_be(1.0f, vertices[4 + i].from.x);
        expect_float_to_be(1.0f, vertices[4 + i].to.y);
    }
    debug_lines_clear();
    expect_should_be(0, debug_lines_count());
    expect_to_be_false(debug_lines_need_depth());
    return true;
}

static u8 test_debug_lines_shapes(void) {
    debug_lines_clear();
    // Twice as large and moved by 10: every edge is 2 long and every corner is in 3 of them.
    Transform transform = transform_from_position_rotation_scale((Vector3){{{10.0f, 0.0f, 0.0f}}}, Quaternion_identity(), (Vector3){{{2.0f, 2.0f, 2.0f}}});
    Matrice4 matrix = transform_local_get(&transform);
    debug_box((Extents3D){.min = {{{-0.5f, -0.5f, -0.5f}}}, .max = {{{0.5f, 0.5f, 0.5f}}}}, &matrix, &hidden);
    expect_should_be(12, debug_lines_count());
    const DEBUG_LINE_VERTEX* vertices = debug_lines_vertices();
    u32 at_first_corner = 0;
    for (u32 i = 0; i < 12; ++i) {
        const DEBUG_LINE_VERTEX* line = &vertices[i * 4];
        expect_float_to_be(2.0f, Vector3_distance(line->from, line->to));
        expect_float_to_be(1.0f, yabs(line->from.x - 10.0f));
        at_first_corner += Vector3_distance(line->from, (Vector3){{{9.0f, -1.0f, -1.0f}}}) < 0.001f;
    }
    expect_should_be(3, at_first_corner);

    // A closed circle, all of it as far from the center as asked for, at a right angle to where it faces.
    debug_lines_clear();
    Vector3 normal = {{{0.0f, 5.0f, 0.0f}}};
    debug_circle(Vector3_right(), normal, 3.0f, &hidden);
    u32 count = debug_lines_count();
    expect_to_be_true(count > 8);
    for (u32 i = 0; i < count; ++i) {
        expect_float_to_be(3.0f, Vector3_distance(vertices[i * 4].from, Vector3_right()));
        expect_float_to_be(0.0f, vertices[i * 4].from.y);
        expect_float_to_be(0.0f, Vector3_distance(vertices[i * 4].to, vertices[(i + 1) % count * 4].from));
    }
    // No direction, so nothing to draw, and nothing that isn't a number.
    debug_lines_clear();
    debug_circle(Vector3_right(), Vector3_zero(), 3.0f, &hidden);
    expect_should_be(0, debug_lines_count());
    debug_arrow(Vector3_right(), Vector3_right(), &hidden);
    expect_should_be(1, debug_lines_count());

    debug_lines_clear();
    debug_axes(&matrix, 7.0f, &overlay);
    expect_float_to_be(17.0f, vertices[0].to.x);  // As long as asked for, also with a scale.
    expect_to_be_false(debug_lines_need_depth());
    debug_lines_clear();
    return true;
}

static u8 test_debug_lines_limit(void) {
    debug_lines_clear();
    for (u32 i = 0; i < DEBUG_LINES_MAX - 1; ++i) debug_line(Vector3_zero(), Vector3_up(), &overlay);
    PRINT_DEBUG("Note: the following warning is intentionally caused by this test.");
    debug_sphere(Vector3_zero(), 1.0f, &hidden);
    expect_should_be(DEBUG_LINES_MAX, debug_lines_count());
    debug_lines_clear();
    debug_line(Vector3_zero(), Vector3_up(), &overlay);
    expect_should_be(1, debug_lines_count());
    debug_lines_clear();
    return true;
}

void debug_lines_register_tests(void) {
    test_manager_register_test(test_debug_lines_list, "Debug lines: as the shader needs them, and gone in the next frame");
    test_manager_register_test(test_debug_lines_shapes, "Debug lines: boxes, circles, arrows and axes");
    test_manager_register_test(test_debug_lines_limit, "Debug lines: too many");
}
