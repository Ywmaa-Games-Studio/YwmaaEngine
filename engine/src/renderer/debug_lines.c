#include "debug_lines.h"

#include "core/logger.h"
#include "math/ymath.h"
#include "renderer/render_extract.h"

#define CIRCLE_SEGMENTS 32
#define DEFAULT_WIDTH 1.5f
#define MAX_WIDTH 64.0f

static DEBUG_LINE_VERTEX vertices[DEBUG_LINES_MAX * 4];
static u32 line_count;
static b8 needs_depth;
static b8 has_warned;

void debug_lines_clear(void) {
    line_count = 0;
    needs_depth = false;
}

void debug_lines_raw_snapshot(u32* out_count, b8* out_needs_depth, const DEBUG_LINE_VERTEX** out_vertices) {
    if (out_count) *out_count = line_count;
    if (out_needs_depth) *out_needs_depth = needs_depth;
    if (out_vertices) *out_vertices = vertices;
}

u32 debug_lines_count(void) {
    const RENDER_EXTRACT_FRAME* active = render_extract_active_get();
    return active ? active->debug_lines.line_count : line_count;
}

b8 debug_lines_need_depth(void) {
    const RENDER_EXTRACT_FRAME* active = render_extract_active_get();
    return active ? active->debug_lines.needs_depth : needs_depth;
}

const DEBUG_LINE_VERTEX* debug_lines_vertices(void) {
    const RENDER_EXTRACT_FRAME* active = render_extract_active_get();
    return active ? active->debug_lines.vertices : vertices;
}

static u32 color_pack(Vector4 color) {
    u32 packed = 0;
    for (u32 i = 0; i < 4; ++i) {
        packed |= (u32)(YMAX(0.0f, YMIN(color.elements[i], 1.0f)) * 255.0f + 0.5f) << (i * 8);
    }
    return packed;
}

void debug_line(Vector3 from, Vector3 to, const DEBUG_LINE_STYLE* style) {
    if (line_count == DEBUG_LINES_MAX) {
        if (!has_warned) PRINT_WARNING("More than %u debug lines in one frame, the rest isn't drawn.", DEBUG_LINES_MAX);
        has_warned = true;
        return;
    }
    f32 width = style->width > 0.0f ? YMIN(style->width, MAX_WIDTH) : DEFAULT_WIDTH;
    DEBUG_LINE_VERTEX vertex = {
        .from = from,
        .to = to,
        .color = color_pack(style->color),
        .style = (u32)(width * 256.0f) | (style->overlay ? DEBUG_LINE_STYLE_OVERLAY_BIT : 0u)};
    for (u32 i = 0; i < 4; ++i) vertices[line_count * 4 + i] = vertex;
    ++line_count;
    needs_depth |= !style->overlay;
}

void debug_box(Extents3D box, const Matrice4* transform, const DEBUG_LINE_STYLE* style) {
    Vector3 corners[8];
    for (u32 i = 0; i < 8; ++i) {
        corners[i] = (Vector3){{{i & 1u ? box.max.x : box.min.x, i & 2u ? box.max.y : box.min.y, i & 4u ? box.max.z : box.min.z}}};
        if (transform) corners[i] = Vector3_transform(corners[i], *transform);
    }
    // Each corner to those that differ in one direction.
    for (u32 i = 0; i < 8; ++i) {
        for (u32 bit = 1; bit < 8; bit <<= 1u) {
            if (!(i & bit)) debug_line(corners[i], corners[i | bit], style);
        }
    }
}

// Two directions at a right angle to one, and to each other.
static void sides_get(Vector3 direction, Vector3* out_a, Vector3* out_b) {
    Vector3 other = yabs(direction.y) < 0.9f ? Vector3_up() : Vector3_right();
    *out_a = Vector3_normalized(Vector3_cross(direction, other));
    *out_b = Vector3_cross(direction, *out_a);
}

void debug_circle(Vector3 center, Vector3 normal, f32 radius, const DEBUG_LINE_STYLE* style) {
    if (Vector3_length_squared(normal) < 1e-12f) return;
    Vector3 a, b;
    sides_get(Vector3_normalized(normal), &a, &b);
    Vector3 last = Vector3_add(center, Vector3_multiply_scalar(a, radius));
    for (u32 i = 1; i <= CIRCLE_SEGMENTS; ++i) {
        f32 angle = Y_2PI * (f32)(i % CIRCLE_SEGMENTS) / (f32)CIRCLE_SEGMENTS;
        Vector3 next = Vector3_add(center, Vector3_add(Vector3_multiply_scalar(a, ycos(angle) * radius), Vector3_multiply_scalar(b, ysin(angle) * radius)));
        debug_line(last, next, style);
        last = next;
    }
}

void debug_sphere(Vector3 center, f32 radius, const DEBUG_LINE_STYLE* style) {
    debug_circle(center, Vector3_right(), radius, style);
    debug_circle(center, Vector3_up(), radius, style);
    debug_circle(center, Vector3_forward(), radius, style);
}

void debug_arrow(Vector3 from, Vector3 to, const DEBUG_LINE_STYLE* style) {
    debug_line(from, to, style);
    Vector3 along = Vector3_sub(to, from);
    f32 length = Vector3_length(along);
    if (length < 1e-6f) return;
    Vector3 a, b;
    sides_get(Vector3_multiply_scalar(along, 1.0f / length), &a, &b);
    Vector3 neck = Vector3_sub(to, Vector3_multiply_scalar(along, 0.15f));
    f32 half = length * 0.06f;
    debug_line(to, Vector3_add(neck, Vector3_multiply_scalar(a, half)), style);
    debug_line(to, Vector3_sub(neck, Vector3_multiply_scalar(a, half)), style);
    debug_line(to, Vector3_add(neck, Vector3_multiply_scalar(b, half)), style);
    debug_line(to, Vector3_sub(neck, Vector3_multiply_scalar(b, half)), style);
}

void debug_axes(const Matrice4* transform, f32 length, const DEBUG_LINE_STYLE* style) {
    static const Vector4 colors[3] = {{{{0.95f, 0.25f, 0.25f, 1.0f}}}, {{{0.35f, 0.85f, 0.3f, 1.0f}}}, {{{0.3f, 0.5f, 1.0f, 1.0f}}}};
    Vector3 center = Vector3_transform(Vector3_zero(), *transform);
    for (u32 i = 0; i < 3; ++i) {
        Vector3 end = Vector3_zero();
        end.elements[i] = 1.0f;
        // As long as asked for, whatever the scale.
        Vector3 direction = Vector3_sub(Vector3_transform(end, *transform), center);
        if (Vector3_length_squared(direction) < 1e-12f) continue;
        DEBUG_LINE_STYLE axis = {.color = colors[i], .width = style->width, .overlay = style->overlay};
        debug_arrow(center, Vector3_add(center, Vector3_multiply_scalar(Vector3_normalized(direction), length)), &axis);
    }
}

void debug_grid(Vector3 center, f32 cell_size, u32 cells_per_side, const DEBUG_LINE_STYLE* style) {
    f32 half = cell_size * (f32)cells_per_side * 0.5f;
    for (u32 i = 0; i <= cells_per_side; ++i) {
        f32 at = (f32)i * cell_size - half;
        debug_line((Vector3){{{center.x + at, center.y, center.z - half}}}, (Vector3){{{center.x + at, center.y, center.z + half}}}, style);
        debug_line((Vector3){{{center.x - half, center.y, center.z + at}}}, (Vector3){{{center.x + half, center.y, center.z + at}}}, style);
    }
}
