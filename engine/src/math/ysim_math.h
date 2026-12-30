#pragma once
// Deterministic, cross-platform simulation math, PCG32 PRNG, and Debug forbidden-call guard.
//
// All ysim_* functions avoid system libm transcendentals, disable FP contraction (#pragma STDC FP_CONTRACT OFF),
// and canonicalize NaN outputs so x86_64, ARM64, and WebAssembly produce identical bits.

#include "defines.h"
#include "math/math_types.h"

// ---- Canonicalization ----

YAPI f32 ysim_canonicalize_f32(f32 x);
YAPI f64 ysim_canonicalize_f64(f64 x);

// ---- Basic & rounding (pure IEEE-754 integer bit ops) ----

YAPI f32 ysim_abs(f32 x);
YAPI f32 ysim_floor(f32 x);
YAPI f32 ysim_ceil(f32 x);
YAPI f32 ysim_trunc(f32 x);
YAPI f32 ysim_round(f32 x);
YAPI f32 ysim_fmod(f32 x, f32 y);
YAPI f32 ysim_sqrt(f32 x);

// ---- Trigonometry ----

YAPI void ysim_sincos(f32 x, f32* out_sin, f32* out_cos);
YAPI f32 ysim_sin(f32 x);
YAPI f32 ysim_cos(f32 x);
YAPI f32 ysim_tan(f32 x);
YAPI f32 ysim_atan(f32 x);
YAPI f32 ysim_atan2(f32 y, f32 x);
YAPI f32 ysim_asin(f32 x);
YAPI f32 ysim_acos(f32 x);

// ---- Exponential / Logarithmic / Power ----

YAPI f32 ysim_exp2(f32 x);
YAPI f32 ysim_exp(f32 x);
YAPI f32 ysim_log2(f32 x);
YAPI f32 ysim_log(f32 x);
YAPI f32 ysim_pow(f32 base, f32 exponent);

// ---- Vector / Quaternion helpers ----

YAPI Vector3 ysim_vec3_normalize(Vector3 v);
YAPI Quaternion ysim_quat_from_axis_angle(Vector3 axis, f32 angle);
YAPI Quaternion ysim_quat_slerp(Quaternion a, Quaternion b, f32 t);

// ---- Deterministic PRNG (PCG-XSH-RR-32) ----

typedef struct YSIM_RNG {
    u64 state;
    u64 inc;
} YSIM_RNG;

YAPI void ysim_rng_seed(YSIM_RNG* rng, u64 seed, u64 stream);
YAPI u32 ysim_rng_u32(YSIM_RNG* rng);
YAPI u64 ysim_rng_u64(YSIM_RNG* rng);
YAPI u32 ysim_rng_range_u32(YSIM_RNG* rng, u32 bound);
YAPI i32 ysim_rng_range_i32(YSIM_RNG* rng, i32 min, i32 max);
YAPI f32 ysim_rng_f32(YSIM_RNG* rng);
YAPI f32 ysim_rng_range_f32(YSIM_RNG* rng, f32 min, f32 max);
YAPI f64 ysim_rng_f64(YSIM_RNG* rng);
YAPI Vector3 ysim_rng_unit_vec3(YSIM_RNG* rng);

// ---- Debug forbidden-calls guard ----

typedef void (*PFN_YSIM_FORBIDDEN_CALLBACK)(const char* call_name, const char* replacement, void* user_data);

YAPI void ysim_tick_guard_begin(void);
YAPI void ysim_tick_guard_end(void);
YAPI b8 ysim_tick_guard_active(void);
YAPI void ysim_tick_guard_suspend(void);
YAPI void ysim_tick_guard_resume(void);
YAPI b8 ysim_tick_guard_check(const char* call_name, const char* replacement);
YAPI u64 ysim_tick_guard_violation_count(void);
YAPI void ysim_tick_guard_reset_violations(void);
YAPI void ysim_tick_guard_set_callback(PFN_YSIM_FORBIDDEN_CALLBACK cb, void* user_data);
