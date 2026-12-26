#pragma once
#include "defines.h"
#include "math/math_types.h"

// Lines and simple shapes in the world, for tools and to see what code does: boxes, ranges, paths, gizmos.
// They only last for one frame: whoever wants to see them adds them again in every update. Only for the main thread.
// Their colours are exactly as given, without light, tonemapping or bloom, and their width is in pixels.
// UI panels in the world are always in front of them.

#define DEBUG_LINES_MAX 16384

typedef struct DEBUG_LINE_STYLE {
    /** @brief As on the screen (sRGB), 0 to 1. With alpha. */
    Vector4 color;
    /** @brief In pixels, up to 64. 0: 1.5 pixels. */
    f32 width;
    /** @brief Shown over everything. Otherwise the world hides what is behind it. */
    b8 overlay;
} DEBUG_LINE_STYLE;

/** @brief If more than DEBUG_LINES_MAX are added in a frame, the rest is left out, with a warning. */
YAPI void debug_line(Vector3 from, Vector3 to, const DEBUG_LINE_STYLE* style);
/** @param transform Of the box. Can be null. */
YAPI void debug_box(Extents3D box, const Matrice4* transform, const DEBUG_LINE_STYLE* style);
/** @param normal The direction the circle faces. Doesn't have to be normalized. */
YAPI void debug_circle(Vector3 center, Vector3 normal, f32 radius, const DEBUG_LINE_STYLE* style);
/** @brief Three circles. */
YAPI void debug_sphere(Vector3 center, f32 radius, const DEBUG_LINE_STYLE* style);
YAPI void debug_arrow(Vector3 from, Vector3 to, const DEBUG_LINE_STYLE* style);
/** @brief Arrows for x (red), y (green) and z (blue). Only the style's width and overlay count. */
YAPI void debug_axes(const Matrice4* transform, f32 length, const DEBUG_LINE_STYLE* style);
/** @brief Squares on the ground (x and z) around a center, with cells_per_side of them in each direction. */
YAPI void debug_grid(Vector3 center, f32 cell_size, u32 cells_per_side, const DEBUG_LINE_STYLE* style);

/** @brief A line as the vertex shader gets it, once for each of the four corners it makes of it. */
typedef struct DEBUG_LINE_VERTEX {
    Vector3 from;
    u32 color;  // RGBA8, red in the lowest bits
    Vector3 to;
    u32 style;  // lowest 16 bits: width in 1/256 pixels, then 1 bit for overlay
} DEBUG_LINE_VERTEX;
#define DEBUG_LINE_STYLE_OVERLAY_BIT 0x10000u

/** @brief Called by the engine before every update. */
YAPI void debug_lines_clear(void);
YAPI u32 debug_lines_count(void);
/** @brief Whether any line of this frame can be hidden by the world, which needs its depth buffer for that. */
YAPI b8 debug_lines_need_depth(void);
/** @brief Four for each line. */
YAPI const DEBUG_LINE_VERTEX* debug_lines_vertices(void);
/** @brief Reads the Main Thread's live debug line buffer (for STAGE_RENDER_EXTRACT snapshotting). */
YAPI void debug_lines_raw_snapshot(u32* out_count, b8* out_needs_depth, const DEBUG_LINE_VERTEX** out_vertices);
