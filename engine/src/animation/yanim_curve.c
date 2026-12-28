#include "yanim_curve.h"

#include "math/ymath.h"

#include <math.h>
#include <string.h>

static f32 clamp01(f32 u) {
    if (u <= 0.0f) return 0.0f;
    if (u >= 1.0f) return 1.0f;
    return u;
}

static f32 bounce_out(f32 u) {
    const f32 n1 = 7.5625f;
    const f32 d1 = 2.75f;
    if (u < 1.0f / d1) {
        return n1 * u * u;
    } else if (u < 2.0f / d1) {
        u -= 1.5f / d1;
        return n1 * u * u + 0.75f;
    } else if (u < 2.5f / d1) {
        u -= 2.25f / d1;
        return n1 * u * u + 0.9375f;
    }
    u -= 2.625f / d1;
    return n1 * u * u + 0.984375f;
}

f32 yanim_ease(E_YANIM_EASING easing, f32 u) {
    u = clamp01(u);
    switch (easing) {
        case YANIM_EASE_LINEAR: return u;
        case YANIM_EASE_QUAD_IN: return u * u;
        case YANIM_EASE_QUAD_OUT: return 1.0f - (1.0f - u) * (1.0f - u);
        case YANIM_EASE_QUAD_IN_OUT:
            return u < 0.5f ? 2.0f * u * u : 1.0f - ((-2.0f * u + 2.0f) * (-2.0f * u + 2.0f)) * 0.5f;
        case YANIM_EASE_CUBIC_IN: return u * u * u;
        case YANIM_EASE_CUBIC_OUT: {
            const f32 t = 1.0f - u;
            return 1.0f - t * t * t;
        }
        case YANIM_EASE_CUBIC_IN_OUT: {
            if (u < 0.5f) return 4.0f * u * u * u;
            const f32 t = -2.0f * u + 2.0f;
            return 1.0f - (t * t * t) * 0.5f;
        }
        case YANIM_EASE_SINE_IN: return 1.0f - cosf((u * Y_PI) * 0.5f);
        case YANIM_EASE_SINE_OUT: return sinf((u * Y_PI) * 0.5f);
        case YANIM_EASE_SINE_IN_OUT: return -(cosf(Y_PI * u) - 1.0f) * 0.5f;
        case YANIM_EASE_EXPO_IN: return u <= 0.0f ? 0.0f : powf(2.0f, 10.0f * u - 10.0f);
        case YANIM_EASE_EXPO_OUT: return u >= 1.0f ? 1.0f : 1.0f - powf(2.0f, -10.0f * u);
        case YANIM_EASE_EXPO_IN_OUT:
            if (u <= 0.0f) return 0.0f;
            if (u >= 1.0f) return 1.0f;
            return u < 0.5f ? powf(2.0f, 20.0f * u - 10.0f) * 0.5f : (2.0f - powf(2.0f, -20.0f * u + 10.0f)) * 0.5f;
        case YANIM_EASE_BACK_IN: {
            const f32 c1 = 1.70158f;
            const f32 c3 = c1 + 1.0f;
            return c3 * u * u * u - c1 * u * u;
        }
        case YANIM_EASE_BACK_OUT: {
            const f32 c1 = 1.70158f;
            const f32 c3 = c1 + 1.0f;
            const f32 t = u - 1.0f;
            return 1.0f + c3 * t * t * t + c1 * t * t;
        }
        case YANIM_EASE_BACK_IN_OUT: {
            const f32 c1 = 1.70158f;
            const f32 c2 = c1 * 1.525f;
            if (u < 0.5f) {
                const f32 t = 2.0f * u;
                return (t * t * ((c2 + 1.0f) * t - c2)) * 0.5f;
            }
            const f32 t = 2.0f * u - 2.0f;
            return (t * t * ((c2 + 1.0f) * t + c2) + 2.0f) * 0.5f;
        }
        case YANIM_EASE_ELASTIC_OUT: {
            if (u <= 0.0f) return 0.0f;
            if (u >= 1.0f) return 1.0f;
            const f32 c4 = (2.0f * Y_PI) / 3.0f;
            return powf(2.0f, -10.0f * u) * sinf((u * 10.0f - 0.75f) * c4) + 1.0f;
        }
        case YANIM_EASE_BOUNCE_OUT: return bounce_out(u);
        default: return u;
    }
}

static const char* const easing_names[YANIM_EASE_COUNT] = {
    "linear",
    "quad_in",
    "quad_out",
    "quad_in_out",
    "cubic_in",
    "cubic_out",
    "cubic_in_out",
    "sine_in",
    "sine_out",
    "sine_in_out",
    "expo_in",
    "expo_out",
    "expo_in_out",
    "back_in",
    "back_out",
    "back_in_out",
    "elastic_out",
    "bounce_out",
};

const char* yanim_ease_name(E_YANIM_EASING easing) {
    return (u32)easing < YANIM_EASE_COUNT ? easing_names[easing] : easing_names[0];
}

E_YANIM_EASING yanim_ease_parse(const char* name) {
    if (!name || !name[0]) return YANIM_EASE_LINEAR;
    for (u32 i = 0; i < YANIM_EASE_COUNT; ++i) {
        if (strcmp(name, easing_names[i]) == 0) return (E_YANIM_EASING)i;
    }
    return YANIM_EASE_LINEAR;
}

const char* yanim_interp_name(E_YANIM_INTERP interp) {
    switch (interp) {
        case YANIM_INTERP_LINEAR: return "linear";
        case YANIM_INTERP_STEP: return "step";
        case YANIM_INTERP_HERMITE: return "hermite";
        case YANIM_INTERP_CUBIC_BEZIER: return "cubic_bezier";
    }
    return "linear";
}

E_YANIM_INTERP yanim_interp_parse(const char* name) {
    if (!name || !name[0]) return YANIM_INTERP_LINEAR;
    if (strcmp(name, "step") == 0) return YANIM_INTERP_STEP;
    if (strcmp(name, "hermite") == 0 || strcmp(name, "cubic") == 0) return YANIM_INTERP_HERMITE;
    if (strcmp(name, "cubic_bezier") == 0 || strcmp(name, "bezier") == 0) return YANIM_INTERP_CUBIC_BEZIER;
    return YANIM_INTERP_LINEAR;
}

u32 yanim_curve_find_segment(const f32* times, u32 key_count, f32 time, u32* io_hint) {
    if (key_count <= 1U) {
        if (io_hint) *io_hint = 0U;
        return 0U;
    }
    if (time <= times[0]) {
        if (io_hint) *io_hint = 0U;
        return 0U;
    }
    if (time >= times[key_count - 1U]) {
        const u32 idx = key_count - 1U;
        if (io_hint) *io_hint = idx;
        return idx;
    }

    if (io_hint && *io_hint + 1U < key_count) {
        const u32 h = *io_hint;
        if (times[h] <= time && time < times[h + 1U]) {
            return h;
        }
        if (h + 2U < key_count && times[h + 1U] <= time && time < times[h + 2U]) {
            *io_hint = h + 1U;
            return h + 1U;
        }
    }

    u32 first = 0U;
    u32 last = key_count - 1U;
    while (first < last) {
        const u32 middle = (first + last + 1U) / 2U;
        if (times[middle] <= time) {
            first = middle;
        } else {
            last = middle - 1U;
        }
    }
    if (io_hint) *io_hint = first;
    return first;
}

f32 yanim_curve_eval_bezier_2d(
    f32 t0, f32 v0, f32 out_dt, f32 out_dv,
    f32 t1, f32 v1, f32 in_dt, f32 in_dv,
    f32 t) {
    const f32 span = t1 - t0;
    if (span <= 1e-8f || t <= t0) return v0;
    if (t >= t1) return v1;

    // Clamp handle times monotonically into [t0, t1] so x(s) is non-decreasing.
    const f32 x1 = YCLAMP(t0 + out_dt, t0, t1);
    const f32 x2 = YCLAMP(t1 + in_dt, t0, t1);
    const f32 y1 = v0 + out_dv;
    const f32 y2 = v1 + in_dv;

    f32 lo = 0.0f;
    f32 hi = 1.0f;
    f32 s = (t - t0) / span;

    for (u32 iter = 0; iter < 8U; ++iter) {
        const f32 inv = 1.0f - s;
        const f32 inv2 = inv * inv;
        const f32 s2 = s * s;
        const f32 bx = inv2 * inv * t0 + 3.0f * inv2 * s * x1 + 3.0f * inv * s2 * x2 + s2 * s * t1;
        const f32 err = bx - t;
        if (fabsf(err) <= 1e-6f * YMAX(1.0f, span)) break;
        if (err < 0.0f) lo = s;
        else hi = s;

        const f32 dbx = 3.0f * inv2 * (x1 - t0) + 6.0f * inv * s * (x2 - x1) + 3.0f * s2 * (t1 - x2);
        if (fabsf(dbx) > 1e-6f) {
            const f32 next = s - err / dbx;
            s = (next > lo && next < hi) ? next : (lo + hi) * 0.5f;
        } else {
            s = (lo + hi) * 0.5f;
        }
    }

    const f32 inv = 1.0f - s;
    const f32 inv2 = inv * inv;
    const f32 s2 = s * s;
    return inv2 * inv * v0 + 3.0f * inv2 * s * y1 + 3.0f * inv * s2 * y2 + s2 * s * v1;
}

void yanim_curve_eval_floats(
    E_YANIM_INTERP interp,
    const f32* times,
    const f32* values,
    const u8* easings,
    u32 key_count,
    u32 components,
    f32 time,
    u32* io_hint,
    f32* out_values) {
    if (!key_count || !components) return;
    const b8 cubic = (interp == YANIM_INTERP_HERMITE || interp == YANIM_INTERP_CUBIC_BEZIER);
    const u32 stride = cubic ? components * 3U : components;
    const f32* base_values = values + (cubic ? components : 0U);

    const u32 first = yanim_curve_find_segment(times, key_count, time, io_hint);
    const f32* v0 = base_values + (u64)first * stride;
    if (first + 1U >= key_count || time <= times[first] || interp == YANIM_INTERP_STEP) {
        for (u32 i = 0; i < components; ++i) out_values[i] = v0[i];
        return;
    }

    const f32* v1 = v0 + stride;
    const f32 t0 = times[first];
    const f32 t1 = times[first + 1U];
    const f32 span = t1 - t0;
    if (span <= 1e-8f) {
        for (u32 i = 0; i < components; ++i) out_values[i] = v1[i];
        return;
    }
    f32 s = (time - t0) / span;

    if (interp == YANIM_INTERP_HERMITE) {
        const f32 s2 = s * s;
        const f32 s3 = s2 * s;
        const f32 h00 = 2.0f * s3 - 3.0f * s2 + 1.0f;
        const f32 h10 = span * (s3 - 2.0f * s2 + s);
        const f32 h01 = -2.0f * s3 + 3.0f * s2;
        const f32 h11 = span * (s3 - s2);
        for (u32 i = 0; i < components; ++i) {
            const f32 out_tangent = v0[components + i];
            const f32 in_tangent = *(v1 + i - components);
            out_values[i] = h00 * v0[i] + h10 * out_tangent + h01 * v1[i] + h11 * in_tangent;
        }
        return;
    }
    if (interp == YANIM_INTERP_CUBIC_BEZIER) {
        const f32 third = span * (1.0f / 3.0f);
        for (u32 i = 0; i < components; ++i) {
            const f32 out_dv = v0[components + i] * third;
            const f32 in_dv = *(v1 + i - components) * (-third);
            out_values[i] = yanim_curve_eval_bezier_2d(t0, v0[i], third, out_dv, t1, v1[i], -third, in_dv, time);
        }
        return;
    }

    if (easings && easings[first] != YANIM_EASE_LINEAR) {
        s = yanim_ease((E_YANIM_EASING)easings[first], s);
    }
    for (u32 i = 0; i < components; ++i) {
        out_values[i] = v0[i] + (v1[i] - v0[i]) * s;
    }
}

Quaternion yanim_curve_eval_quat(
    E_YANIM_INTERP interp,
    const f32* times,
    const f32* values,
    const u8* easings,
    u32 key_count,
    f32 time,
    u32* io_hint) {
    if (!key_count) return Quaternion_identity();
    const b8 cubic = (interp == YANIM_INTERP_HERMITE || interp == YANIM_INTERP_CUBIC_BEZIER);
    const u32 stride = cubic ? 12U : 4U;
    const f32* base_values = values + (cubic ? 4U : 0U);

    const u32 first = yanim_curve_find_segment(times, key_count, time, io_hint);
    const f32* v0 = base_values + (u64)first * stride;
    if (first + 1U >= key_count || time <= times[first] || interp == YANIM_INTERP_STEP) {
        return Quaternion_normalize((Quaternion){{{v0[0], v0[1], v0[2], v0[3]}}});
    }

    const f32* v1 = v0 + stride;
    if (cubic) {
        f32 out[4];
        yanim_curve_eval_floats(interp, times, values, easings, key_count, 4U, time, io_hint, out);
        return Quaternion_normalize((Quaternion){{{out[0], out[1], out[2], out[3]}}});
    }

    const f32 span = times[first + 1U] - times[first];
    if (span <= 1e-8f) {
        return Quaternion_normalize((Quaternion){{{v1[0], v1[1], v1[2], v1[3]}}});
    }
    f32 s = (time - times[first]) / span;
    if (easings && easings[first] != YANIM_EASE_LINEAR) {
        s = yanim_ease((E_YANIM_EASING)easings[first], s);
    }
    const Quaternion q0 = {{{v0[0], v0[1], v0[2], v0[3]}}};
    const Quaternion q1 = {{{v1[0], v1[1], v1[2], v1[3]}}};
    return Quaternion_slerp(q0, q1, s);
}
