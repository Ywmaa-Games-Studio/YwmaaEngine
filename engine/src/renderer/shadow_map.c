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

Matrice4 shadow_map_compute_light_space(Vector3 light_direction, Vector3 focus_center, const SHADOW_MAP_CONFIG* config) {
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
    Vector3 z_axis = dir;
    Vector3 x_axis = Vector3_normalized(Vector3_cross(z_axis, up));
    Vector3 y_axis = Vector3_cross(x_axis, z_axis);

    f32 texel_size = (2.0f * cfg.ortho_half_extent) / (f32)(cfg.resolution > 0 ? cfg.resolution : 2048);
    f32 lx = shadow_floorf(Vector3_dot(focus_center, x_axis) / texel_size) * texel_size;
    f32 ly = shadow_floorf(Vector3_dot(focus_center, y_axis) / texel_size) * texel_size;
    f32 lz = shadow_floorf(Vector3_dot(focus_center, z_axis) / texel_size) * texel_size;
    Vector3 snapped_center = Vector3_add(
        Vector3_add(Vector3_multiply_scalar(x_axis, lx), Vector3_multiply_scalar(y_axis, ly)),
        Vector3_multiply_scalar(z_axis, lz));

    Vector3 eye = Vector3_sub(snapped_center, Vector3_multiply_scalar(dir, cfg.far_clip * 0.5f));
    Matrice4 light_view = Matrice4_look_at(eye, snapped_center, up);
    f32 e = cfg.ortho_half_extent;
    Matrice4 light_proj = shadow_map_orthographic_zo(-e, e, -e, e, cfg.near_clip, cfg.far_clip);
    return Matrice4_multiply(light_view, light_proj);
}
