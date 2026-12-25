#include "light_grid.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "math/ymath.h"

STATIC_ASSERT(MAX_POINT_LIGHTS <= 256, "A light's place in the grid needs more bits.");

// The first slice is everything that is nearer than this.
#define FIRST_SLICE_END 1.0f
#define NEAREST_DEPTH 0.001f
#define CELL_COUNT_SHIFT 20u

// The tiles a light reaches in one slice: some rows, and from where to where in each of them (nowhere if min > max).
typedef struct LIGHT_TILES {
    u8 min_y, max_y;
    u8 min_x[LIGHT_GRID_TILES_Y], max_x[LIGHT_GRID_TILES_Y];
} LIGHT_TILES;

typedef struct LIGHT_SLICES {
    u32 first, end;  // empty if they are the same
    LIGHT_TILES tiles[LIGHT_GRID_SLICES];
} LIGHT_SLICES;

// How the grid's x or y goes over the screen: (scale * position + by_depth * depth + offset) / w.
typedef struct GRID_AXIS {
    f32 scale, by_depth, offset;
} GRID_AXIS;

typedef struct GRID_VIEW {
    Matrice4 view;
    GRID_AXIS x, y;
    f32 w_by_depth, w_offset;
} GRID_VIEW;

// Where a slice is, and where each row of tiles is in it: from where to where, at any depth of the slice.
typedef struct GRID_SLICE {
    f32 start, end;
    f32 row_min[LIGHT_GRID_TILES_Y], row_max[LIGHT_GRID_TILES_Y];
} GRID_SLICE;

static f32 axis_at(const GRID_AXIS* axis, f32 position, f32 depth) {
    return axis->scale * position + axis->by_depth * depth + axis->offset;
}

static GRID_VIEW grid_view_single(const RENDER_EYES* eyes) {
    const f32* p = eyes->projections[0].data;
    return (GRID_VIEW){
        .view = eyes->views[0],
        .x = {p[0], -p[8], p[12]},
        .y = {p[5], -p[9], p[13]},
        .w_by_depth = -p[11],
        .w_offset = p[15]};
}

// Looks like the first eye, from a bit behind, so that everything each eye sees is inside.
static GRID_VIEW grid_view_eyes(const RENDER_EYES* eyes) {
    f32 min_x = -0.01f, max_x = 0.01f, min_y = -0.01f, max_y = 0.01f;  // how far they look to the sides, per depth
    Vector3 positions[RENDER_MAX_EYES];
    for (u32 eye = 0; eye < eyes->count; ++eye) {
        const f32* p = eyes->projections[eye].data;
        Matrice4 to_first = Matrice4_multiply(Matrice4_inverse(eyes->views[eye]), eyes->views[0]);
        const f32* m = to_first.data;
        positions[eye] = (Vector3){{{m[12], m[13], m[14]}}};
        for (u32 corner = 0; corner < 4; ++corner) {
            f32 x = ((corner & 1 ? 1.0f : -1.0f) + p[8]) / p[0];
            f32 y = ((corner & 2 ? 1.0f : -1.0f) + p[9]) / p[5];
            f32 depth = YMAX(-(x * m[2] + y * m[6] - m[10]), 0.05f);
            f32 to_x = (x * m[0] + y * m[4] - m[8]) / depth;
            f32 to_y = (x * m[1] + y * m[5] - m[9]) / depth;
            min_x = YMIN(min_x, to_x);
            max_x = YMAX(max_x, to_x);
            min_y = YMIN(min_y, to_y);
            max_y = YMAX(max_y, to_y);
        }
    }

    f32 behind = 0.0f;
    for (u32 eye = 0; eye < eyes->count; ++eye) {
        Vector3 at = positions[eye];
        f32 sides = YMAX(YMAX(at.x / max_x, at.x / min_x), YMAX(at.y / max_y, at.y / min_y));
        behind = YMAX(behind, at.z + sides);
    }

    GRID_VIEW result = {.view = eyes->views[0], .w_by_depth = 1.0f};
    result.view.data[14] -= behind;
    result.x.scale = 2.0f / (max_x - min_x);
    result.x.by_depth = 1.0f - result.x.scale * max_x;
    result.y.scale = 2.0f / (max_y - min_y);
    result.y.by_depth = 1.0f - result.y.scale * max_y;
    return result;
}

static GRID_SLICE grid_slice_make(const GRID_VIEW* view, f32 start, f32 end) {
    GRID_SLICE slice = {.start = start, .end = end};
    f32 depths[2] = {start, end};
    for (u32 row = 0; row < LIGHT_GRID_TILES_Y; ++row) {
        for (u32 i = 0; i < 4; ++i) {
            f32 edge = (f32)(row + (i & 1)) * 2.0f / (f32)LIGHT_GRID_TILES_Y - 1.0f;
            f32 w = view->w_by_depth * depths[i / 2] + view->w_offset;
            f32 at = (edge * w - view->y.by_depth * depths[i / 2] - view->y.offset) / view->y.scale;
            slice.row_min[row] = i == 0 ? at : YMIN(slice.row_min[row], at);
            slice.row_max[row] = i == 0 ? at : YMAX(slice.row_max[row], at);
        }
    }
    return slice;
}

// False if the light doesn't reach the screen between these depths.
static b8 tiles_find(const GRID_AXIS* axis, const f32 per_w[2], const f32 depths[2], f32 center, f32 radius, u32 tile_count, u8* out_min, u8* out_max) {
    f32 min = 0.0f, max = 0.0f;
    for (u32 i = 0; i < 4; ++i) {
        f32 at = axis_at(axis, center + (i & 1 ? radius : -radius), depths[i / 2]) * per_w[i / 2];
        min = i == 0 ? at : YMIN(min, at);
        max = i == 0 ? at : YMAX(max, at);
    }
    // A bit more, because the shader may round differently.
    const f32 margin = 0.002f;
    if (max < -1.0f - margin || min > 1.0f + margin) {
        return false;
    }
    min = (YMAX(min - margin, -1.0f) * 0.5f + 0.5f) * (f32)tile_count;
    max = (YMIN(max + margin, 1.0f) * 0.5f + 0.5f) * (f32)tile_count;
    *out_min = (u8)YMIN((u32)YMAX(min, 0.0f), tile_count - 1);
    *out_max = (u8)YMIN((u32)YMAX(max, 0.0f), tile_count - 1);
    return true;
}

static void light_slices_find(const GRID_VIEW* view, const GRID_SLICE grid_slices[LIGHT_GRID_SLICES], Vector3 center, f32 depth, f32 range, LIGHT_SLICES* out) {
    b8 perspective = view->w_by_depth != 0.0f;
    out->first = out->end = 0;
    for (u32 slice = 0; slice < LIGHT_GRID_SLICES; ++slice) {
        // Without perspective, the first slice also has what is behind the camera.
        f32 start = slice > 0 || perspective ? grid_slices[slice].start : depth - range;
        f32 depths[2] = {YMAX(start, depth - range), YMIN(grid_slices[slice].end, depth + range)};
        if (depths[0] > depths[1]) {
            if (out->end > 0) {
                return;
            }
            continue;
        }
        if (out->end == 0) {
            out->first = slice;
        }
        out->end = slice + 1;

        // The sphere's widest part between the two depths.
        f32 beside = depth < depths[0] ? depths[0] - depth : (depth > depths[1] ? depth - depths[1] : 0.0f);
        f32 radius = ysqrt(YMAX(range * range - beside * beside, 0.0f));
        f32 per_w[2] = {1.0f / (view->w_by_depth * depths[0] + view->w_offset), 1.0f / (view->w_by_depth * depths[1] + view->w_offset)};
        LIGHT_TILES* tiles = &out->tiles[slice];
        if (!tiles_find(&view->y, per_w, depths, center.y, radius, LIGHT_GRID_TILES_Y, &tiles->min_y, &tiles->max_y)) {
            tiles->min_y = 1;
            tiles->max_y = 0;
        }
        for (u32 y = tiles->min_y; y <= tiles->max_y; ++y) {
            // The sphere's widest part in this row, and a bit more because of rounding.
            f32 row_min = grid_slices[slice].row_min[y], row_max = grid_slices[slice].row_max[y];
            f32 above = center.y < row_min ? row_min - center.y : (center.y > row_max ? center.y - row_max : 0.0f);
            f32 row_radius = ysqrt(YMAX(radius * radius - above * above, 0.0f)) + radius * 0.01f;
            if (!tiles_find(&view->x, per_w, depths, center.x, row_radius, LIGHT_GRID_TILES_X, &tiles->min_x[y], &tiles->max_x[y])) {
                tiles->min_x[y] = 1;
                tiles->max_x[y] = 0;
            }
        }
    }
}

void light_grid_build(RENDER_LIGHT_GRID* grid, const RENDER_EYES* eyes, const POINT_LIGHT_DATA* lights, u32 light_count) {
    grid->light_count = 0;
    grid->index_count = 0;
    if (light_count == 0) {
        return;  // The shader doesn't look at the rest then.
    }
    light_count = YMIN(light_count, MAX_POINT_LIGHTS);

    GRID_VIEW view = eyes->count > 1 ? grid_view_eyes(eyes) : grid_view_single(eyes);
    Matrice4 projection = {0};
    projection.data[0] = view.x.scale;
    projection.data[5] = view.y.scale;
    projection.data[8] = -view.x.by_depth;
    projection.data[9] = -view.y.by_depth;
    projection.data[10] = -1.0f;
    projection.data[11] = -view.w_by_depth;
    projection.data[12] = view.x.offset;
    projection.data[13] = view.y.offset;
    projection.data[15] = view.w_offset;
    grid->from_world = Matrice4_multiply(view.view, projection);

    // The lights in front, and how far they reach. The slices end there.
    Vector3 centers[MAX_POINT_LIGHTS];
    f32 ranges[MAX_POINT_LIGHTS];
    f32 far_depth = FIRST_SLICE_END * 2.0f;
    for (u32 i = 0; i < light_count; ++i) {
        const POINT_LIGHT_DATA* light = &lights[i];
        const Vector4 position = light->position;
        f32 range = light_system_point_range(light);
        Vector3 center = Vector3_transform((Vector3){{{position.x, position.y, position.z}}}, view.view);
        f32 end = -center.z + range;
        if (range <= 0.0f || (view.w_by_depth != 0.0f && end < NEAREST_DEPTH)) {
            continue;
        }
        far_depth = YMAX(far_depth, end);
        centers[grid->light_count] = center;
        ranges[grid->light_count] = range;
        grid->lights[grid->light_count++] = (LIGHT_GRID_LIGHT){
            .position = {{{position.x, position.y, position.z, 1.0f / (range * range)}}},
            .color = light->color,
            .falloff = {{{light->constant_f, light->linear, light->quadratic, 0.0f}}}};
    }
    if (grid->light_count < LIGHT_GRID_MIN_LIGHTS) {
        return;
    }

    f32 doublings = ylog2(far_depth / FIRST_SLICE_END);
    grid->slice_scale = (f32)(LIGHT_GRID_SLICES - 1) / doublings;
    grid->slice_bias = 1.0f - ylog2(FIRST_SLICE_END) * grid->slice_scale;
    GRID_SLICE grid_slices[LIGHT_GRID_SLICES];
    f32 slice_start = NEAREST_DEPTH;
    for (u32 i = 0; i < LIGHT_GRID_SLICES; ++i) {
        f32 slice_end = i + 1 < LIGHT_GRID_SLICES ? FIRST_SLICE_END * ypow(2.0f, doublings * (f32)i / (f32)(LIGHT_GRID_SLICES - 1)) : far_depth;
        grid_slices[i] = grid_slice_make(&view, slice_start, slice_end);
        slice_start = slice_end;
    }

    static LIGHT_SLICES slices[MAX_POINT_LIGHTS];
    u16 counts[LIGHT_GRID_CELL_COUNT];
    yzero_memory(counts, sizeof(counts));
    for (u32 i = 0; i < grid->light_count; ++i) {
        light_slices_find(&view, grid_slices, centers[i], -centers[i].z, ranges[i], &slices[i]);
        for (u32 slice = slices[i].first; slice < slices[i].end; ++slice) {
            const LIGHT_TILES* tiles = &slices[i].tiles[slice];
            for (u32 y = tiles->min_y; y <= tiles->max_y; ++y) {
                for (u32 x = tiles->min_x[y]; x <= tiles->max_x[y]; ++x) {
                    counts[(slice * LIGHT_GRID_TILES_Y + y) * LIGHT_GRID_TILES_X + x]++;
                }
            }
        }
    }

    u32 total = 0;
    for (u32 i = 0; i < LIGHT_GRID_CELL_COUNT; ++i) {
        total += counts[i];
    }
    u32 most = MAX_POINT_LIGHTS;
    if (total > LIGHT_GRID_MAX_INDICES) {
        static b8 warned = false;
        if (!warned) {
            PRINT_WARNING("Too many point lights reach the same places, some are left out there. Give them a smaller range.");
            warned = true;
        }
        most = LIGHT_GRID_MAX_INDICES / LIGHT_GRID_CELL_COUNT;
    }
    for (u32 i = 0; i < LIGHT_GRID_CELL_COUNT; ++i) {
        grid->cells[i] = grid->index_count;  // the lights are counted again below
        grid->index_count += YMIN(counts[i], most);
    }
    for (u32 i = 0; i < grid->light_count; ++i) {
        for (u32 slice = slices[i].first; slice < slices[i].end; ++slice) {
            const LIGHT_TILES* tiles = &slices[i].tiles[slice];
            for (u32 y = tiles->min_y; y <= tiles->max_y; ++y) {
                for (u32 x = tiles->min_x[y]; x <= tiles->max_x[y]; ++x) {
                    u32* cell = &grid->cells[(slice * LIGHT_GRID_TILES_Y + y) * LIGHT_GRID_TILES_X + x];
                    u32 count = *cell >> CELL_COUNT_SHIFT;
                    if (count < most) {
                        grid->indices[(*cell & ((1u << CELL_COUNT_SHIFT) - 1u)) + count] = (u16)i;
                        *cell += 1u << CELL_COUNT_SHIFT;
                    }
                }
            }
        }
    }
}

u32 light_grid_cell_at(const RENDER_LIGHT_GRID* grid, Vector3 position) {
    Vector4 at = Vector4_multiply_Matrice4((Vector4){{{position.x, position.y, position.z, 1.0f}}}, grid->from_world);
    f32 slice = ylog2(YMAX(at.z, 1e-6f)) * grid->slice_scale + grid->slice_bias;
    if (slice >= (f32)LIGHT_GRID_SLICES) {
        return LIGHT_GRID_CELL_COUNT;
    }
    f32 x = (at.x / at.w * 0.5f + 0.5f) * (f32)LIGHT_GRID_TILES_X;
    f32 y = (at.y / at.w * 0.5f + 0.5f) * (f32)LIGHT_GRID_TILES_Y;
    u32 tile_x = (u32)YCLAMP(x, 0.0f, (f32)(LIGHT_GRID_TILES_X - 1));
    u32 tile_y = (u32)YCLAMP(y, 0.0f, (f32)(LIGHT_GRID_TILES_Y - 1));
    return ((u32)YMAX(slice, 0.0f) * LIGHT_GRID_TILES_Y + tile_y) * LIGHT_GRID_TILES_X + tile_x;
}
