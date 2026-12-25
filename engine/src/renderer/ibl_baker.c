#include "ibl_baker.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "math/ymath.h"
#include "platform/platform.h"
#include "systems/resource_system.h"

#include <math.h>

#define IBL_SRC_ENV_SIZE 32
#define IBL_CONVOLUTION_SAMPLES 64

static f32 ibl_radical_inverse_vdc(u32 bits) {
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return (f32)bits * 2.3283064365386963e-10f;  // / 0x100000000
}

static Vector2 ibl_hammersley(u32 i, u32 n) {
    return (Vector2){{{(f32)i / (f32)n, ibl_radical_inverse_vdc(i)}}};
}

static void ibl_build_basis(Vector3 n, Vector3* out_tangent, Vector3* out_bitangent) {
    Vector3 up = (yabs(n.y) < 0.999f)
        ? (Vector3){{{0.0f, 1.0f, 0.0f}}}
        : (Vector3){{{1.0f, 0.0f, 0.0f}}};
    *out_tangent = Vector3_normalized(Vector3_cross(up, n));
    *out_bitangent = Vector3_cross(n, *out_tangent);
}

static Vector3 ibl_importance_sample_ggx(Vector2 xi, Vector3 n, f32 roughness) {
    f32 a = roughness * roughness;
    f32 phi = Y_2PI * xi.x;
    f32 denom = 1.0f + (a * a - 1.0f) * xi.y;
    f32 cos_theta = ysqrt(YMAX((1.0f - xi.y) / YMAX(denom, 1e-6f), 0.0f));
    f32 sin_theta = ysqrt(YMAX(1.0f - cos_theta * cos_theta, 0.0f));

    Vector3 h_local = {{{
        ycos(phi) * sin_theta,
        ysin(phi) * sin_theta,
        cos_theta}}};

    Vector3 tangent, bitangent;
    ibl_build_basis(n, &tangent, &bitangent);
    Vector3 h = Vector3_add(
        Vector3_add(
            Vector3_multiply_scalar(tangent, h_local.x),
            Vector3_multiply_scalar(bitangent, h_local.y)),
        Vector3_multiply_scalar(n, h_local.z));
    return Vector3_normalized(h);
}

static f32 ibl_geometry_schlick_ggx(f32 ndotv, f32 roughness) {
    f32 a = roughness;
    f32 k = (a * a) * 0.5f;
    return ndotv / YMAX(ndotv * (1.0f - k) + k, 1e-5f);
}

static f32 ibl_geometry_smith(f32 ndotv, f32 ndotl, f32 roughness) {
    return ibl_geometry_schlick_ggx(ndotv, roughness) * ibl_geometry_schlick_ggx(ndotl, roughness);
}

static f32 ibl_clampf(f32 v, f32 lo, f32 hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static u8 ibl_float_to_u8(f32 v) {
    f32 c = ibl_clampf(v, 0.0f, 1.0f);
    return (u8)(c * 255.0f + 0.5f);
}

static f32 ibl_srgb_to_linear(f32 s) {
    return powf(ibl_clampf(s, 0.0f, 1.0f), 2.2f);
}

static f32 ibl_linear_to_srgb(f32 l) {
    return powf(ibl_clampf(l, 0.0f, 1.0f), 1.0f / 2.2f);
}

// Converts cubemap face index + normalized face coordinates (u, v in [-1, 1], row 0 => v = -1) to a unit direction.
static Vector3 ibl_face_uv_to_dir(u32 face, f32 u, f32 v) {
    Vector3 d;
    switch (face) {
        case 0: d = (Vector3){{{ 1.0f, -v, -u}}}; break;  // +X right
        case 1: d = (Vector3){{{-1.0f, -v,  u}}}; break;  // -X left
        case 2: d = (Vector3){{{    u, 1.0f,  v}}}; break;  // +Y up
        case 3: d = (Vector3){{{    u, -1.0f, -v}}}; break; // -Y down
        case 4: d = (Vector3){{{    u, -v, 1.0f}}}; break;  // +Z front
        default: d = (Vector3){{{-u, -v, -1.0f}}}; break; // -Z back
    }
    return Vector3_normalized(d);
}

// Samples a linear RGB float cubemap (size x size x 6, 3 floats/texel) using bilinear filtering within the resolved face.
static Vector3 ibl_sample_env_linear(const f32* env_rgb, u32 env_size, Vector3 dir) {
    f32 ax = yabs(dir.x);
    f32 ay = yabs(dir.y);
    f32 az = yabs(dir.z);
    u32 face = 0;
    f32 sc = 0.0f, tc = 0.0f, ma = 1.0f;

    if (ax >= ay && ax >= az) {
        ma = YMAX(ax, 1e-6f);
        if (dir.x > 0.0f) {
            face = 0; sc = -dir.z; tc = -dir.y;
        } else {
            face = 1; sc = dir.z; tc = -dir.y;
        }
    } else if (ay >= ax && ay >= az) {
        ma = YMAX(ay, 1e-6f);
        if (dir.y > 0.0f) {
            face = 2; sc = dir.x; tc = dir.z;
        } else {
            face = 3; sc = dir.x; tc = -dir.z;
        }
    } else {
        ma = YMAX(az, 1e-6f);
        if (dir.z > 0.0f) {
            face = 4; sc = dir.x; tc = -dir.y;
        } else {
            face = 5; sc = -dir.x; tc = -dir.y;
        }
    }

    f32 fu = ibl_clampf((sc / ma) * 0.5f + 0.5f, 0.0f, 1.0f) * (f32)(env_size - 1);
    f32 fv = ibl_clampf((tc / ma) * 0.5f + 0.5f, 0.0f, 1.0f) * (f32)(env_size - 1);
    u32 x0 = (u32)fu;
    u32 y0 = (u32)fv;
    u32 x1 = (x0 + 1 < env_size) ? (x0 + 1) : x0;
    u32 y1 = (y0 + 1 < env_size) ? (y0 + 1) : y0;
    f32 tx = fu - (f32)x0;
    f32 ty = fv - (f32)y0;

    const f32* face_ptr = env_rgb + (u64)face * env_size * env_size * 3;
    const f32* p00 = face_ptr + ((u64)y0 * env_size + x0) * 3;
    const f32* p10 = face_ptr + ((u64)y0 * env_size + x1) * 3;
    const f32* p01 = face_ptr + ((u64)y1 * env_size + x0) * 3;
    const f32* p11 = face_ptr + ((u64)y1 * env_size + x1) * 3;

    f32 w00 = (1.0f - tx) * (1.0f - ty);
    f32 w10 = tx * (1.0f - ty);
    f32 w01 = (1.0f - tx) * ty;
    f32 w11 = tx * ty;

    return (Vector3){{{
        p00[0] * w00 + p10[0] * w10 + p01[0] * w01 + p11[0] * w11,
        p00[1] * w00 + p10[1] * w10 + p01[1] * w01 + p11[1] * w11,
        p00[2] * w00 + p10[2] * w10 + p01[2] * w01 + p11[2] * w11}}};
}

void ibl_bake_brdf_lut(u32 size, u32 sample_count, u8* out_rgba8) {
    if (!out_rgba8 || size == 0 || sample_count == 0) {
        return;
    }

    const Vector3 n = {{{0.0f, 0.0f, 1.0f}}};
    for (u32 y = 0; y < size; ++y) {
        f32 roughness = ibl_clampf(((f32)y + 0.5f) / (f32)size, 0.02f, 1.0f);
        for (u32 x = 0; x < size; ++x) {
            f32 ndotv = ibl_clampf(((f32)x + 0.5f) / (f32)size, 0.001f, 1.0f);
            Vector3 v = {{{ysqrt(YMAX(1.0f - ndotv * ndotv, 0.0f)), 0.0f, ndotv}}};

            f32 a_sum = 0.0f;
            f32 b_sum = 0.0f;
            for (u32 i = 0; i < sample_count; ++i) {
                Vector2 xi = ibl_hammersley(i, sample_count);
                Vector3 h = ibl_importance_sample_ggx(xi, n, roughness);
                f32 vdoth = YMAX(Vector3_dot(v, h), 0.0f);
                Vector3 l = Vector3_sub(Vector3_multiply_scalar(h, 2.0f * vdoth), v);

                f32 ndotl = YMAX(l.z, 0.0f);
                f32 ndoth = YMAX(h.z, 0.0f);
                if (ndotl > 0.0f) {
                    f32 g = ibl_geometry_smith(ndotv, ndotl, roughness);
                    f32 g_vis = (g * vdoth) / YMAX(ndoth * ndotv, 1e-5f);
                    f32 fc = powf(1.0f - ibl_clampf(vdoth, 0.0f, 1.0f), 5.0f);
                    a_sum += (1.0f - fc) * g_vis;
                    b_sum += fc * g_vis;
                }
            }

            f32 inv_n = 1.0f / (f32)sample_count;
            u64 idx = ((u64)y * size + x) * 4;
            out_rgba8[idx + 0] = ibl_float_to_u8(a_sum * inv_n);
            out_rgba8[idx + 1] = ibl_float_to_u8(b_sum * inv_n);
            out_rgba8[idx + 2] = 0;
            out_rgba8[idx + 3] = 255;
        }
    }
}

b8 ibl_bake_cubemaps_from_faces(
    const u8* const faces_rgba8[6],
    u32 src_w,
    u32 src_h,
    u8 src_channels,
    u32 irr_size,
    u32 pref_size,
    f32 pref_roughness,
    u8* out_irr_rgba8,
    u8* out_pref_rgba8) {
    if (!faces_rgba8 || src_w == 0 || src_h == 0 || src_channels < 3) {
        return false;
    }
    if ((irr_size > 0 && !out_irr_rgba8) || (pref_size > 0 && !out_pref_rgba8)) {
        return false;
    }
    for (u32 f = 0; f < 6; ++f) {
        if (!faces_rgba8[f]) {
            return false;
        }
    }

    const u32 env_size = IBL_SRC_ENV_SIZE;
    u64 env_floats = (u64)6 * env_size * env_size * 3;
    f32* env_rgb = (f32*)yallocate(env_floats * sizeof(f32), MEMORY_TAG_ARRAY);
    if (!env_rgb) {
        return false;
    }

    // Downsample source faces into a compact linear float cubemap for fast convolution.
    for (u32 f = 0; f < 6; ++f) {
        const u8* src = faces_rgba8[f];
        f32* dst_face = env_rgb + (u64)f * env_size * env_size * 3;
        for (u32 y = 0; y < env_size; ++y) {
            u32 sy0 = (y * src_h) / env_size;
            u32 sy1 = ((y + 1) * src_h) / env_size;
            if (sy1 <= sy0) sy1 = sy0 + 1;
            if (sy1 > src_h) sy1 = src_h;

            for (u32 x = 0; x < env_size; ++x) {
                u32 sx0 = (x * src_w) / env_size;
                u32 sx1 = ((x + 1) * src_w) / env_size;
                if (sx1 <= sx0) sx1 = sx0 + 1;
                if (sx1 > src_w) sx1 = src_w;

                f32 r = 0.0f, g = 0.0f, b = 0.0f;
                u32 count = 0;
                for (u32 sy = sy0; sy < sy1; ++sy) {
                    for (u32 sx = sx0; sx < sx1; ++sx) {
                        u64 si = ((u64)sy * src_w + sx) * src_channels;
                        r += ibl_srgb_to_linear((f32)src[si + 0] / 255.0f);
                        g += ibl_srgb_to_linear((f32)src[si + 1] / 255.0f);
                        b += ibl_srgb_to_linear((f32)src[si + 2] / 255.0f);
                        count++;
                    }
                }
                f32 inv = (count > 0) ? (1.0f / (f32)count) : 1.0f;
                u64 di = ((u64)y * env_size + x) * 3;
                dst_face[di + 0] = r * inv;
                dst_face[di + 1] = g * inv;
                dst_face[di + 2] = b * inv;
            }
        }
    }

    // Bake diffuse irradiance cubemap using cosine-weighted hemisphere Hammersley samples.
    if (irr_size > 0 && out_irr_rgba8) {
        for (u32 f = 0; f < 6; ++f) {
            u8* dst_face = out_irr_rgba8 + (u64)f * irr_size * irr_size * 4;
            for (u32 y = 0; y < irr_size; ++y) {
                f32 v = ((f32)y + 0.5f) / (f32)irr_size * 2.0f - 1.0f;
                for (u32 x = 0; x < irr_size; ++x) {
                    f32 u = ((f32)x + 0.5f) / (f32)irr_size * 2.0f - 1.0f;
                    Vector3 n = ibl_face_uv_to_dir(f, u, v);
                    Vector3 tangent, bitangent;
                    ibl_build_basis(n, &tangent, &bitangent);

                    f32 sum_r = 0.0f, sum_g = 0.0f, sum_b = 0.0f;
                    for (u32 i = 0; i < IBL_CONVOLUTION_SAMPLES; ++i) {
                        Vector2 xi = ibl_hammersley(i, IBL_CONVOLUTION_SAMPLES);
                        // Cosine-weighted hemisphere sampling: pdf = cos(theta)/pi, so E/pi = average(L(wi)).
                        f32 phi = Y_2PI * xi.x;
                        f32 r_disc = ysqrt(YMAX(xi.y, 0.0f));
                        f32 lx = r_disc * ycos(phi);
                        f32 ly = r_disc * ysin(phi);
                        f32 lz = ysqrt(YMAX(1.0f - xi.y, 0.0f));
                        Vector3 wi = Vector3_normalized(Vector3_add(
                            Vector3_add(
                                Vector3_multiply_scalar(tangent, lx),
                                Vector3_multiply_scalar(bitangent, ly)),
                            Vector3_multiply_scalar(n, lz)));
                        Vector3 sample = ibl_sample_env_linear(env_rgb, env_size, wi);
                        sum_r += sample.x;
                        sum_g += sample.y;
                        sum_b += sample.z;
                    }
                    f32 inv = 1.0f / (f32)IBL_CONVOLUTION_SAMPLES;
                    u64 di = ((u64)y * irr_size + x) * 4;
                    dst_face[di + 0] = ibl_float_to_u8(ibl_linear_to_srgb(sum_r * inv));
                    dst_face[di + 1] = ibl_float_to_u8(ibl_linear_to_srgb(sum_g * inv));
                    dst_face[di + 2] = ibl_float_to_u8(ibl_linear_to_srgb(sum_b * inv));
                    dst_face[di + 3] = 255;
                }
            }
        }
    }

    // Bake prefiltered specular cubemap using GGX importance sampling weighted by NdotL.
    if (pref_size > 0 && out_pref_rgba8) {
        f32 roughness = ibl_clampf(pref_roughness, 0.05f, 1.0f);
        for (u32 f = 0; f < 6; ++f) {
            u8* dst_face = out_pref_rgba8 + (u64)f * pref_size * pref_size * 4;
            for (u32 y = 0; y < pref_size; ++y) {
                f32 v = ((f32)y + 0.5f) / (f32)pref_size * 2.0f - 1.0f;
                for (u32 x = 0; x < pref_size; ++x) {
                    f32 u = ((f32)x + 0.5f) / (f32)pref_size * 2.0f - 1.0f;
                    Vector3 n = ibl_face_uv_to_dir(f, u, v);
                    Vector3 refl = n;
                    Vector3 view = n;

                    f32 sum_r = 0.0f, sum_g = 0.0f, sum_b = 0.0f;
                    f32 total_weight = 0.0f;
                    for (u32 i = 0; i < IBL_CONVOLUTION_SAMPLES; ++i) {
                        Vector2 xi = ibl_hammersley(i, IBL_CONVOLUTION_SAMPLES);
                        Vector3 h = ibl_importance_sample_ggx(xi, n, roughness);
                        f32 vdoth = YMAX(Vector3_dot(view, h), 0.0f);
                        Vector3 l = Vector3_normalized(Vector3_sub(Vector3_multiply_scalar(h, 2.0f * vdoth), view));
                        f32 ndotl = Vector3_dot(refl, l);
                        if (ndotl > 0.0f) {
                            Vector3 sample = ibl_sample_env_linear(env_rgb, env_size, l);
                            sum_r += sample.x * ndotl;
                            sum_g += sample.y * ndotl;
                            sum_b += sample.z * ndotl;
                            total_weight += ndotl;
                        }
                    }
                    f32 inv = (total_weight > 1e-5f) ? (1.0f / total_weight) : 1.0f;
                    u64 di = ((u64)y * pref_size + x) * 4;
                    dst_face[di + 0] = ibl_float_to_u8(ibl_linear_to_srgb(sum_r * inv));
                    dst_face[di + 1] = ibl_float_to_u8(ibl_linear_to_srgb(sum_g * inv));
                    dst_face[di + 2] = ibl_float_to_u8(ibl_linear_to_srgb(sum_b * inv));
                    dst_face[di + 3] = 255;
                }
            }
        }
    }

    yfree(env_rgb);
    return true;
}

const u8* ibl_brdf_lut_get(void) {
    static u8 pixels[IBL_BRDF_LUT_SIZE * IBL_BRDF_LUT_SIZE * 4];
    static b8 baked = false;
    if (!baked) {
        f64 start = platform_get_absolute_time();
        ibl_bake_brdf_lut(IBL_BRDF_LUT_SIZE, 64, pixels);
        baked = true;
        PRINT_INFO("IBL BRDF integration LUT baked (%ux%u) in %.1f ms.", IBL_BRDF_LUT_SIZE, IBL_BRDF_LUT_SIZE, (platform_get_absolute_time() - start) * 1000.0);
    }
    return pixels;
}

static b8 sky_light_bake(const char* cubemap_name, IBL_SKY_LIGHT* out_light) {
    RESOURCE sky;
    if (!resource_system_load(cubemap_name, RESOURCE_TYPE_SKY, 0, &sky)) return false;
    const SKY_CONFIG* config = sky.data;
    RESOURCE faces[6];
    yzero_memory(faces, sizeof(faces));
    const u8* face_pixels[6] = {0};
    const IMAGE_RESOURCE_DATA* first = 0;
    b8 ok = true;
    for (u32 f = 0; f < 6 && ok; ++f) {
        IMAGE_RESOURCE_PARAMS params = {.flip_y = false};
        ok = resource_system_load(config->faces[f], RESOURCE_TYPE_IMAGE, &params, &faces[f]) && faces[f].data;
        if (!ok) break;
        const IMAGE_RESOURCE_DATA* image = (const IMAGE_RESOURCE_DATA*)faces[f].data;
        if (!first) first = image;
        ok = image->width == first->width && image->height == first->height && image->channel_count == first->channel_count;
        face_pixels[f] = image->pixels;
    }
    ok = ok && ibl_bake_cubemaps_from_faces(face_pixels, first->width, first->height, first->channel_count, IBL_IRRADIANCE_SIZE, IBL_PREFILTER_SIZE, 0.45f, out_light->irradiance, out_light->prefilter);
    for (u32 f = 0; f < 6; ++f) {
        if (faces[f].data) resource_system_unload(&faces[f]);
    }
    resource_system_unload(&sky);
    return ok;
}

const IBL_SKY_LIGHT* ibl_sky_light_get(const char* cubemap_name) {
    static IBL_SKY_LIGHT kept;
    if (!cubemap_name || !cubemap_name[0]) return 0;
    if (strings_equal(kept.cubemap_name, cubemap_name)) return &kept;

    f64 start = platform_get_absolute_time();
    kept.cubemap_name[0] = 0;
    if (!sky_light_bake(cubemap_name, &kept)) return 0;
    string_ncopy(kept.cubemap_name, cubemap_name, TEXTURE_NAME_MAX_LENGTH);
    PRINT_INFO("IBL cubemaps baked for skybox '%s' (irradiance %ux%u, prefilter %ux%u) in %.1f ms.", cubemap_name, IBL_IRRADIANCE_SIZE, IBL_IRRADIANCE_SIZE,
               IBL_PREFILTER_SIZE, IBL_PREFILTER_SIZE, (platform_get_absolute_time() - start) * 1000.0);
    return &kept;
}
