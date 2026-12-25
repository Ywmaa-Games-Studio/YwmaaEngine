#pragma once
#include "defines.h"

#include <stddef.h>

#include "renderer/renderer_types.inl"
#include "systems/light_system.h"

// Which point lights reach which part of the view. What can be seen is divided into cells: tiles on the screen, and
// slices in depth that get thicker with the distance. The world shader only calculates the lights of a pixel's cell.

// Also in shader.wgsl.
#define LIGHT_GRID_TILES_X 16
#define LIGHT_GRID_TILES_Y 9
#define LIGHT_GRID_SLICES 24
#define LIGHT_GRID_CELL_COUNT (LIGHT_GRID_TILES_X * LIGHT_GRID_TILES_Y * LIGHT_GRID_SLICES)
/** @brief With fewer, every pixel looks at all of them, which is faster (measured on a phone). The cells aren't filled then. */
#define LIGHT_GRID_MIN_LIGHTS 5
/** @brief Of all cells together. If this isn't enough, the fullest cells lose lights. */
#define LIGHT_GRID_MAX_INDICES (64 * 1024)

/** @brief A light as the shader reads it: first only where it is and how far it reaches, the rest if it reaches the pixel. */
typedef struct LIGHT_GRID_LIGHT {
    /** @brief w: 1 / range². */
    Vector4 position;
    Vector4 color;
    /** @brief Constant, linear and quadratic. */
    Vector4 falloff;
} LIGHT_GRID_LIGHT;

/** @brief Exact std430 match with light_grid_data in shader.wgsl. */
typedef struct RENDER_LIGHT_GRID {
    /** @brief x, y and w: as a projection gives them, over the whole grid. z: the depth, away from the viewer. */
    Matrice4 from_world;
    u32 light_count;
    // slice = floor(log2(depth) * slice_scale + slice_bias), at least 0. No light reaches the slices after the last one.
    f32 slice_scale;
    f32 slice_bias;
    /** @brief Used part of indices. Not for the shader. */
    u32 index_count;
    /** @brief Where a cell's lights are in indices (lowest 20 bits) and how many it has (the others). */
    u32 cells[LIGHT_GRID_CELL_COUNT];
    LIGHT_GRID_LIGHT lights[MAX_POINT_LIGHTS];
    u16 indices[LIGHT_GRID_MAX_INDICES];
} RENDER_LIGHT_GRID;

/**
 * @brief Fills the grid with the lights that reach into what is seen. With two eyes, it covers what both see.
 *
 * @param light_count At most MAX_POINT_LIGHTS, more are ignored.
 */
YAPI void light_grid_build(RENDER_LIGHT_GRID* grid, const RENDER_EYES* eyes, const POINT_LIGHT_DATA* lights, u32 light_count);

/** @brief The cell of a position, as the shader finds it. LIGHT_GRID_CELL_COUNT if no light reaches that far. */
YAPI u32 light_grid_cell_at(const RENDER_LIGHT_GRID* grid, Vector3 position);

/** @brief Of the grid's bytes, what the GPU needs besides indices: everything up to the end of the last light. */
YINLINE u64 light_grid_lights_end(const RENDER_LIGHT_GRID* grid) {
    return grid->light_count > 0 ? offsetof(RENDER_LIGHT_GRID, lights) + grid->light_count * sizeof(LIGHT_GRID_LIGHT) : offsetof(RENDER_LIGHT_GRID, cells);
}
