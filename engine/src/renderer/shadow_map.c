#include "shadow_map.h"

#include "math/ymath.h"

SHADOW_MAP_CONFIG shadow_map_config_default(void) {
    SHADOW_MAP_CONFIG config;
    config.resolution = 2048;
    config.ortho_half_extent = 35.0f;
    config.near_clip = 0.1f;
    config.far_clip = 150.0f;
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

    Vector3 eye = Vector3_sub(focus_center, Vector3_multiply_scalar(dir, cfg.far_clip * 0.5f));
    Matrice4 light_view = Matrice4_look_at(eye, focus_center, up);
    f32 e = cfg.ortho_half_extent;
    Matrice4 light_proj = shadow_map_orthographic_zo(-e, e, -e, e, cfg.near_clip, cfg.far_clip);
    return Matrice4_multiply(light_view, light_proj);
}
