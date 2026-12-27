#include "shadow_map.h"

#include "math/ymath.h"

static f32 shadow_floorf(f32 x) {
    i64 i = (i64)x;
    return (f32)(x < (f32)i ? i - 1 : i);
}

SHADOW_MAP_CONFIG shadow_map_config_default(void) {
    SHADOW_MAP_CONFIG config;
    config.resolution = 2048;
    config.ortho_half_extent = 110.0f;
    config.near_clip = 0.5f;
    config.far_clip = 400.0f;
    config.depth_bias = 0.002f;
    return config;
}

Matrice4 shadow_map_orthographic_zo(f32 left, f32 right, f32 bottom, f32 top, f32 near_clip, f32 far_clip) {
    Matrice4 out_matrix = Matrice4_identity();
    out_matrix.data[0] = 2.0f / (right - left);
    out_matrix.data[5] = 2.0f / (top - bottom);
    out_matrix.data[10] = -1.0f / (far_clip - near_clip);
    out_matrix.data[12] = -(right + left) / (right - left);
    out_matrix.data[13] = -(top + bottom) / (top - bottom);
    out_matrix.data[14] = -near_clip / (far_clip - near_clip);
    out_matrix.data[15] = 1.0f;
    return out_matrix;
}

// The box around the focus is margin times larger than config says, but still snapped to config's texels.
static Matrice4 light_space_compute(Vector3 light_direction, Vector3 focus_center, const SHADOW_MAP_CONFIG* config, f32 margin) {
    SHADOW_MAP_CONFIG cfg = config ? *config : shadow_map_config_default();

    f32 len_sq = Vector3_length_squared(light_direction);
    Vector3 dir = (len_sq < 1e-6f)
        ? (Vector3){{{0.0f, -1.0f, 0.0f}}}
        : Vector3_normalized(light_direction);

    Vector3 up = (Vector3){{{0.0f, 1.0f, 0.0f}}};
    if (yabs(Vector3_dot(dir, up)) > 0.99f) {
        up = (Vector3){{{0.0f, 0.0f, 1.0f}}};
    }

    // Snap focus center to light-space texel increments so shadows stay static on world geometry.
    Vector3 x_axis = Vector3_normalized(Vector3_cross(dir, up));
    Vector3 y_axis = Vector3_cross(x_axis, dir);

    f32 texel_size = (2.0f * cfg.ortho_half_extent) / (f32)(cfg.resolution > 0 ? cfg.resolution : 2048);
    f32 lx = shadow_floorf(Vector3_dot(focus_center, x_axis) / texel_size) * texel_size;
    f32 ly = shadow_floorf(Vector3_dot(focus_center, y_axis) / texel_size) * texel_size;
    f32 lz = shadow_floorf(Vector3_dot(focus_center, dir) / texel_size) * texel_size;

    // Not from Matrice4_look_at(): the rounding of its axes would depend on the focus, and shadows drawn at different
    // times have to match.
    Matrice4 light_view = Matrice4_identity();
    const Vector3 axes[3] = {x_axis, y_axis, Vector3_multiply_scalar(dir, -1.0f)};
    for (u32 a = 0; a < 3; ++a) {
        light_view.data[a] = axes[a].x;
        light_view.data[4 + a] = axes[a].y;
        light_view.data[8 + a] = axes[a].z;
    }
    light_view.data[12] = -lx;
    light_view.data[13] = -ly;
    light_view.data[14] = lz - cfg.far_clip * 0.5f;  // The light is that far away from the focus.

    f32 e = cfg.ortho_half_extent * margin;
    f32 depth_center = (cfg.far_clip + cfg.near_clip) * 0.5f;
    f32 depth_half = (cfg.far_clip - cfg.near_clip) * 0.5f * margin;
    Matrice4 light_proj = shadow_map_orthographic_zo(-e, e, -e, e, depth_center - depth_half, depth_center + depth_half);
    return Matrice4_multiply(light_view, light_proj);
}

Matrice4 shadow_map_compute_light_space(Vector3 light_direction, Vector3 focus_center, const SHADOW_MAP_CONFIG* config) {
    return light_space_compute(light_direction, focus_center, config, 1.0f);
}

static u32 cascade_needed_resolution(const SHADOW_MAP_CONFIG* config) {
    u32 resolution = config ? config->resolution : shadow_map_config_default().resolution;
    return resolution >= 2 ? resolution / 2 : 1024;
}

u32 shadow_map_cascade_resolution(const SHADOW_MAP_CONFIG* config) {
    return (u32)((f32)cascade_needed_resolution(config) * SHADOW_MAP_CACHE_MARGIN);
}

void shadow_map_compute_cascades(Vector3 light_direction, Vector3 camera_pos, Vector3 camera_forward, const SHADOW_MAP_CONFIG* config, SHADOW_CASCADE_DATA* out_cascades) {
    if (!out_cascades) {
        return;
    }

    SHADOW_MAP_CONFIG cfg = config ? *config : shadow_map_config_default();

    f32 fwd_len_sq = Vector3_length_squared(camera_forward);
    Vector3 fwd = (fwd_len_sq < 1e-6f)
        ? (Vector3){{{0.0f, 0.0f, -1.0f}}}
        : Vector3_normalized(camera_forward);

    const f32 extents[SHADOW_MAP_CASCADE_COUNT] = {16.0f, 40.0f, 85.0f, 150.0f};
    const f32 splits[SHADOW_MAP_CASCADE_COUNT] = {18.0f, 48.0f, 105.0f, 220.0f};

    out_cascades->light_direction = light_direction;
    out_cascades->split_depths = (Vector4){{{splits[0], splits[1], splits[2], splits[3]}}};

    for (u32 c = 0; c < SHADOW_MAP_CASCADE_COUNT; ++c) {
        f32 focus_offset = (c == 0) ? (extents[c] * 0.45f) : (extents[c] * 0.55f);
        Vector3 focus = Vector3_add(camera_pos, Vector3_multiply_scalar(fwd, focus_offset));

        SHADOW_MAP_CONFIG cascade_cfg = cfg;
        cascade_cfg.resolution = cascade_needed_resolution(&cfg);
        cascade_cfg.ortho_half_extent = extents[c];
        cascade_cfg.near_clip = 0.5f;
        cascade_cfg.far_clip = 400.0f;

        out_cascades->needed_spaces[c] = light_space_compute(light_direction, focus, &cascade_cfg, 1.0f);
        out_cascades->light_spaces[c] = light_space_compute(light_direction, focus, &cascade_cfg, SHADOW_MAP_CACHE_MARGIN);
    }
}

b8 shadow_map_aabb_intersects_light_space(const Matrice4* light_mvp, Vector3 local_min, Vector3 local_max) {
    if (!light_mvp) {
        return true;
    }

    // Never cull invalid or uninitialized zero-extent meshes (e.g. procedural geometry without bounds).
    if (local_max.x < local_min.x || local_max.y < local_min.y || local_max.z < local_min.z) {
        return true;
    }
    b8 all_zero =
        yabs(local_min.x) < 1e-6f && yabs(local_min.y) < 1e-6f && yabs(local_min.z) < 1e-6f &&
        yabs(local_max.x) < 1e-6f && yabs(local_max.y) < 1e-6f && yabs(local_max.z) < 1e-6f;
    if (all_zero) {
        return true;
    }

    Vector3 center = (Vector3){{{
        (local_min.x + local_max.x) * 0.5f,
        (local_min.y + local_max.y) * 0.5f,
        (local_min.z + local_max.z) * 0.5f}}};
    Vector3 half = (Vector3){{{
        (local_max.x - local_min.x) * 0.5f,
        (local_max.y - local_min.y) * 0.5f,
        (local_max.z - local_min.z) * 0.5f}}};

    const f32* m = light_mvp->data;
    // Row-vector convention matching Matrice4_multiply(): p' = p * M.
    f32 cx = center.x * m[0] + center.y * m[4] + center.z * m[8] + m[12];
    f32 cy = center.x * m[1] + center.y * m[5] + center.z * m[9] + m[13];
    f32 cz = center.x * m[2] + center.y * m[6] + center.z * m[10] + m[14];

    // Arvo's absolute-column sum gives exact projected clip-space half-extents for an orthographic MVP.
    f32 hx = yabs(m[0]) * half.x + yabs(m[4]) * half.y + yabs(m[8]) * half.z;
    f32 hy = yabs(m[1]) * half.x + yabs(m[5]) * half.y + yabs(m[9]) * half.z;
    f32 hz = yabs(m[2]) * half.x + yabs(m[6]) * half.y + yabs(m[10]) * half.z;

    return (cx + hx >= -1.0f && cx - hx <= 1.0f) &&
           (cy + hy >= -1.0f && cy - hy <= 1.0f) &&
           (cz + hz >= 0.0f && cz - hz <= 1.0f);
}

void shadow_map_cull_planes(const Matrice4* light_space, Vector4 out_planes[6]) {
    const f32* m = light_space->data;
    // Row vectors (p' = p * M): each column maps a point to one light-space axis. x and y go from -1 to 1, z from 0 to 1.
    for (u32 axis = 0; axis < 3; ++axis) {
        Vector3 n = {{{m[axis], m[4 + axis], m[8 + axis]}}};
        f32 offset = m[12 + axis];
        f32 lowest = axis == 2 ? 0.0f : -1.0f;
        out_planes[axis * 2] = (Vector4){{{n.x, n.y, n.z, lowest - offset}}};
        out_planes[axis * 2 + 1] = (Vector4){{{-n.x, -n.y, -n.z, offset - 1.0f}}};
    }
}

Vector4 shadow_map_window(const Matrice4* drawn_space, const Matrice4* needed_space) {
    // Both have the same axes, only their scale and position differ.
    const f32 scale = SHADOW_MAP_CACHE_MARGIN;
    return (Vector4){{{
        needed_space->data[12] - drawn_space->data[12] * scale,
        needed_space->data[13] - drawn_space->data[13] * scale,
        needed_space->data[14] - drawn_space->data[14] * scale,
        scale}}};
}

f32 shadow_map_window_margin_used(Vector4 window) {
    // x and y go from -1 to 1. z goes from 0 to 1, so right after drawing its offset is half of what the margin adds.
    const f32 margin = window.w - 1.0f;
    f32 xy = YMAX(yabs(window.x), yabs(window.y));
    f32 z = yabs(window.z + margin * 0.5f) * 2.0f;
    return YMAX(xy, z) / margin;
}

void shadow_cache_box_changed(SHADOW_CACHE* cache, Vector3 center, Vector3 half_extents) {
    Vector3 min = Vector3_sub(center, half_extents);
    Vector3 max = Vector3_add(center, half_extents);
    for (u32 c = 0; c < SHADOW_MAP_CASCADE_COUNT; ++c) {
        SHADOW_CASCADE_CACHE* drawn = &cache->cascades[c];
        if (drawn->valid && !drawn->objects_changed && shadow_map_aabb_intersects_light_space(&drawn->light_space, min, max)) {
            drawn->objects_changed = true;
        }
    }
}

void shadow_cache_box_animated(SHADOW_CACHE* cache, Vector3 center, Vector3 half_extents) {
    const Vector3 min = Vector3_sub(center, half_extents), max = Vector3_add(center, half_extents);
    for (u32 c = 0; c < SHADOW_MAP_CASCADE_COUNT; ++c) {
        SHADOW_CASCADE_CACHE* drawn = &cache->cascades[c];
        if (drawn->valid && !drawn->is_animated) drawn->is_animated = shadow_map_aabb_intersects_light_space(&drawn->light_space, min, max);
    }
}

u32 shadow_cache_outdated_cascades(SHADOW_CACHE* cache, const SHADOW_CASCADE_DATA* cascades, b8 allow_lag) {
    // If everything moves, this makes two cascades per frame: the nearest one and one of the others.
    static const u32 max_frames_late[SHADOW_MAP_CASCADE_COUNT] = {0, 1, SHADOW_MAP_CACHE_MAX_FRAMES_LATE, SHADOW_MAP_CACHE_MAX_FRAMES_LATE};
    u32 outdated = 0;
    b8 turn_taken = false;
    u32 next = 0;
    f32 next_urgency = 0.0f;  // 1 is when it has to be drawn.
    for (u32 c = 0; c < SHADOW_MAP_CASCADE_COUNT; ++c) {
        SHADOW_CASCADE_CACHE* drawn = &cache->cascades[c];
        f32 margin_used = drawn->valid ? shadow_map_window_margin_used(shadow_map_window(&drawn->light_space, &cascades->needed_spaces[c])) : 0.0f;
        if (!drawn->valid || margin_used > 1.0f ||
            drawn->light_direction.x != cascades->light_direction.x ||
            drawn->light_direction.y != cascades->light_direction.y ||
            drawn->light_direction.z != cascades->light_direction.z) {
            outdated |= 1u << c;
            turn_taken = true;
            continue;
        }
        if (drawn->is_animated) {
            // Not a turn, or the others would never get one.
            outdated |= 1u << c;
            continue;
        }
        f32 urgency = margin_used > SHADOW_MAP_CACHE_EARLY ? margin_used : 0.0f;
        if (drawn->objects_changed) {
            drawn->frames_waited++;
            if (!allow_lag || drawn->frames_waited > max_frames_late[c]) {
                outdated |= 1u << c;
                // The nearest one can need this in every frame, which must not hold up the others.
                turn_taken = turn_taken || c > 0;
                continue;
            }
            urgency = YMAX(urgency, (f32)drawn->frames_waited / (f32)(max_frames_late[c] + 1));
        }
        if (urgency > 0.0f && urgency >= next_urgency) {
            next_urgency = urgency;
            next = 1u << c;
        }
    }
    return turn_taken ? outdated : outdated | next;
}
