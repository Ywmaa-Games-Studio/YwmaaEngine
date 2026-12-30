#pragma STDC FP_CONTRACT OFF

#include "ysim_math.h"

#include "core/logger.h"

#include <string.h>

#if !defined(YMEMORY_NO_THREADS) && !defined(YPLATFORM_NONE)
#include <stdatomic.h>
#define YSIM_THREADED 1
#else
#define YSIM_THREADED 0
#endif

// ---- IEEE-754 bit helpers (strict-aliasing safe) ----

#define YSIM_F32_QNAN 0x7FC00000U
#define YSIM_F32_PINF 0x7F800000U
#define YSIM_F32_NINF 0xFF800000U
#define YSIM_F32_SIGN 0x80000000U
#define YSIM_F32_ABS_MASK 0x7FFFFFFFU
#define YSIM_F32_EXP_MASK 0x7F800000U
#define YSIM_F32_MANT_MASK 0x007FFFFFU

#define YSIM_F64_QNAN 0x7FF8000000000000ULL
#define YSIM_F64_SIGN 0x8000000000000000ULL
#define YSIM_F64_EXP_MASK 0x7FF0000000000000ULL
#define YSIM_F64_MANT_MASK 0x000FFFFFFFFFFFFFULL

static inline u32 f32_to_bits(f32 x) {
    u32 u;
    memcpy(&u, &x, sizeof(u));
    return u;
}

static inline f32 bits_to_f32(u32 u) {
    f32 x;
    memcpy(&x, &u, sizeof(x));
    return x;
}

static inline u64 f64_to_bits(f64 x) {
    u64 u;
    memcpy(&u, &x, sizeof(u));
    return u;
}

static inline f64 bits_to_f64(u64 u) {
    f64 x;
    memcpy(&x, &u, sizeof(x));
    return x;
}

static inline b8 f32_is_nan_bits(u32 u) {
    return (u & YSIM_F32_ABS_MASK) > YSIM_F32_PINF;
}

static inline b8 f32_is_inf_bits(u32 u) {
    return (u & YSIM_F32_ABS_MASK) == YSIM_F32_PINF;
}

static inline b8 f32_is_zero_bits(u32 u) {
    return (u & YSIM_F32_ABS_MASK) == 0U;
}

static inline f32 ysim_qnan_f32(void) {
    return bits_to_f32(YSIM_F32_QNAN);
}

// ---- Exact mathematical constants ----

static const f64 YSIM_PI = 3.1415926535897932384626433832795;
static const f64 YSIM_PIO2_1 = 1.57079632673412561417e+00;  // 33 significant bits (20 trailing zero bits)
static const f64 YSIM_PIO2_2 = 6.07710050650619224932e-11;
static const f64 YSIM_PIO2_3 = 3.52155986518320018165e-27;
static const f64 YSIM_INV_PIO2 = 6.36619772367581382433e-01;
static const f64 YSIM_PIO2 = 1.57079632679489661923;
static const f64 YSIM_PIO6 = 0.52359877559829887308;
static const f64 YSIM_LN2 = 6.93147180559945286227e-01;
static const f64 YSIM_INV_LN2 = 1.44269504088896338700e+00;
static const f64 YSIM_SQRT2 = 1.41421356237309514547e+00;
static const f64 YSIM_SQRT3 = 1.73205080756887719318e+00;
static const f64 YSIM_TAN_PI12 = 2.67949192431122695801e-01;

// 320 bits of 2/pi: word[i] holds bits 2^(-32*(i+1)) .. 2^(-32*i - 1).
static const u32 YSIM_TWO_OVER_PI[10] = {
    0xA2F9836EU, 0x4E441529U, 0xFC2757D1U, 0xF534DDC0U, 0xDB629599U,
    0x3C439041U, 0xFE5163ABU, 0xDEBBC561U, 0xB7246E3AU, 0x424DD2E0U,
};

// ---- Canonicalization ----

f32 ysim_canonicalize_f32(f32 x) {
    const u32 u = f32_to_bits(x);
    if (f32_is_nan_bits(u)) return bits_to_f32(YSIM_F32_QNAN);
    if (f32_is_zero_bits(u)) return bits_to_f32(0U);
    return x;
}

f64 ysim_canonicalize_f64(f64 x) {
    const u64 u = f64_to_bits(x);
    if ((u & ~YSIM_F64_SIGN) > YSIM_F64_EXP_MASK) return bits_to_f64(YSIM_F64_QNAN);
    if ((u & ~YSIM_F64_SIGN) == 0ULL) return bits_to_f64(0ULL);
    return x;
}

// ---- Basic & rounding (pure IEEE-754 integer bit ops) ----

f32 ysim_abs(f32 x) {
    const u32 u = f32_to_bits(x);
    if (f32_is_nan_bits(u)) return ysim_qnan_f32();
    return bits_to_f32(u & YSIM_F32_ABS_MASK);
}

f32 ysim_trunc(f32 x) {
    const u32 u = f32_to_bits(x);
    const i32 exp = (i32)((u >> 23) & 0xFFU) - 127;
    if (f32_is_nan_bits(u)) return ysim_qnan_f32();
    if (exp >= 23) return x;  // Already integer or Inf.
    if (exp < 0) return bits_to_f32(u & YSIM_F32_SIGN);
    const u32 mask = 0x007FFFFFU >> exp;
    return bits_to_f32(u & ~mask);
}

f32 ysim_floor(f32 x) {
    const u32 u = f32_to_bits(x);
    const i32 exp = (i32)((u >> 23) & 0xFFU) - 127;
    if (f32_is_nan_bits(u)) return ysim_qnan_f32();
    if (exp >= 23) return x;
    if (exp < 0) {
        if (f32_is_zero_bits(u)) return x;
        return (u & YSIM_F32_SIGN) ? -1.0f : 0.0f;
    }
    const u32 mask = 0x007FFFFFU >> exp;
    if ((u & mask) == 0U) return x;
    u32 r = u;
    if (r & YSIM_F32_SIGN) r += mask + 1U;
    return bits_to_f32(r & ~mask);
}

f32 ysim_ceil(f32 x) {
    const u32 u = f32_to_bits(x);
    const i32 exp = (i32)((u >> 23) & 0xFFU) - 127;
    if (f32_is_nan_bits(u)) return ysim_qnan_f32();
    if (exp >= 23) return x;
    if (exp < 0) {
        if (f32_is_zero_bits(u)) return x;
        return (u & YSIM_F32_SIGN) ? bits_to_f32(YSIM_F32_SIGN) : 1.0f;
    }
    const u32 mask = 0x007FFFFFU >> exp;
    if ((u & mask) == 0U) return x;
    u32 r = u;
    if (!(r & YSIM_F32_SIGN)) r += mask + 1U;
    return bits_to_f32(r & ~mask);
}

// Round half away from zero (matching libm roundf).
f32 ysim_round(f32 x) {
    const u32 u = f32_to_bits(x);
    const i32 exp = (i32)((u >> 23) & 0xFFU) - 127;
    if (f32_is_nan_bits(u)) return ysim_qnan_f32();
    if (exp >= 23) return x;
    if (exp < -1) return bits_to_f32(u & YSIM_F32_SIGN);
    if (exp == -1) return (u & YSIM_F32_SIGN) ? -1.0f : 1.0f;
    const u32 half = 0x00400000U >> exp;
    const u32 mask = 0x007FFFFFU >> exp;
    return bits_to_f32((u + half) & ~mask);
}

// Round f64 to nearest integer (for range reduction).
static f64 ysim_rint_f64(f64 x) {
    const u64 u = f64_to_bits(x);
    const i32 exp = (i32)((u >> 52) & 0x7FFU) - 1023;
    if (exp >= 52) return x;
    if (exp < 0) {
        const f64 ax = bits_to_f64(u & ~YSIM_F64_SIGN);
        if (ax > 0.5) return (u & YSIM_F64_SIGN) ? -1.0 : 1.0;
        return bits_to_f64(u & YSIM_F64_SIGN);
    }
    const f64 magic = 4503599627370496.0;  // 2^52
    return (u & YSIM_F64_SIGN) ? (x - magic) + magic : (x + magic) - magic;
}

static i32 ysim_f32_normalize(u32 mant, i32* io_exp) {
    while ((mant & 0x00800000U) == 0U) {
        mant <<= 1;
        (*io_exp)--;
    }
    return (i32)mant;
}

f32 ysim_fmod(f32 x, f32 y) {
    u32 ux = f32_to_bits(x);
    u32 uy = f32_to_bits(y);
    const u32 sx = ux & YSIM_F32_SIGN;
    ux &= YSIM_F32_ABS_MASK;
    uy &= YSIM_F32_ABS_MASK;

    if (uy == 0U || ux >= YSIM_F32_PINF || uy > YSIM_F32_PINF) {
        return ysim_qnan_f32();
    }
    if (ux <= uy) {
        if (ux < uy) return x;
        return bits_to_f32(sx);  // |x| == |y| -> +/-0 with sign of x.
    }
    if (uy == YSIM_F32_PINF) return x;

    i32 ex = (i32)(ux >> 23);
    i32 ey = (i32)(uy >> 23);
    u32 mx = ux & YSIM_F32_MANT_MASK;
    u32 my = uy & YSIM_F32_MANT_MASK;
    if (ex == 0) {
        mx = (u32)ysim_f32_normalize(mx, &ex);
        ex += 1;
    } else {
        mx |= 0x00800000U;
    }
    if (ey == 0) {
        my = (u32)ysim_f32_normalize(my, &ey);
        ey += 1;
    } else {
        my |= 0x00800000U;
    }

    // Binary long division on exact 24-bit significands.
    while (ex > ey) {
        if (mx >= my) mx -= my;
        mx <<= 1;
        --ex;
    }
    if (mx >= my) mx -= my;
    if (mx == 0U) return bits_to_f32(sx);

    while ((mx & 0x00800000U) == 0U) {
        mx <<= 1;
        --ex;
    }
    if (ex > 0) {
        return bits_to_f32(sx | ((u32)ex << 23) | (mx & YSIM_F32_MANT_MASK));
    }
    // Subnormal result.
    mx >>= (1 - ex);
    return bits_to_f32(sx | mx);
}

// Exact IEEE-754 round-to-nearest-even sqrt for f32 using pure integer bit algorithm.
f32 ysim_sqrt(f32 x) {
    u32 u = f32_to_bits(x);
    if (f32_is_nan_bits(u)) return ysim_qnan_f32();
    if (f32_is_zero_bits(u)) return x;  // Preserves +0.0 / -0.0 per IEEE-754.
    if (u & YSIM_F32_SIGN) return ysim_qnan_f32();
    if (u == YSIM_F32_PINF) return x;

    i32 exp = (i32)(u >> 23);
    u32 m = u & YSIM_F32_MANT_MASK;
    if (exp == 0) {
        m = (u32)ysim_f32_normalize(m, &exp);
        exp += 1;
    } else {
        m |= 0x00800000U;
    }
    exp -= 127;
    if (exp & 1) {
        m <<= 1;
        exp -= 1;
    }
    exp = (exp >> 1) + 127;

    // Shift significand so digit-by-digit sqrt yields 25 quotient bits (24 + round bit).
    // If exp was even, m is in [2^23, 2^24); if odd (shifted), m is in [2^24, 2^25).
    // Shift left by 1 => n is in [2^24, 2^26), so wait: to get 25 bits of root (2^24 .. 2^25-1),
    // we need n = m * 2^25, i.e. root = floor(sqrt(m * 2^25)).
    u64 rem = 0ULL;
    u64 q = 0ULL;
    u64 n = (u64)m << 25;
    // Standard restoring bit-by-bit square root over 26 iterations (25 root bits + check).
    u64 bit = 1ULL << 50;
    while (bit > n) bit >>= 2;
    (void)rem;
    while (bit != 0ULL) {
        if (n >= q + bit) {
            n -= q + bit;
            q = (q >> 1) + bit;
        } else {
            q >>= 1;
        }
        bit >>= 2;
    }
    // q is now 25 bits: bit 24 is hidden 1, bits 23..1 are mantissa, bit 0 is round bit, n > 0 is sticky!
    u32 round_bit = (u32)(q & 1ULL);
    u32 sticky = (n != 0ULL) ? 1U : 0U;
    u32 mant = (u32)(q >> 1);
    if (round_bit && (sticky || (mant & 1U))) {
        mant += 1U;
        if (mant == 0x01000000U) {
            mant >>= 1;
            exp += 1;
        }
    }
    return bits_to_f32(((u32)exp << 23) | (mant & YSIM_F32_MANT_MASK));
}

// Exact IEEE-754 f64 sqrt for positive finite inputs (pure integer bit ops, 0 ULP).
static f64 ysim_sqrt_f64_pos(f64 x) {
    u64 u = f64_to_bits(x);
    if (u == 0ULL) return 0.0;
    i32 exp = (i32)((u >> 52) & 0x7FFU);
    u64 m = u & YSIM_F64_MANT_MASK;
    if (exp == 0) {
        while ((m & (1ULL << 52)) == 0ULL) {
            m <<= 1;
            --exp;
        }
        exp += 1;
    } else {
        m |= (1ULL << 52);
    }
    exp -= 1023;
    if (exp & 1) {
        m <<= 1;
        exp -= 1;
    }
    exp = (exp >> 1) + 1023;

    // 128-bit restoring sqrt simulated via two-step digit-by-digit on (m * 2^54) => 54 root bits.
    // We extract the 54-bit root bit-by-bit starting from bit 53 down to 0 without overflowing u64:
    // Maintain remainder r = (m << 1) shifted left by 2 per step? Simpler: shift top 2 bits of
    // (m << 1) (55 bits total) and 0s into r!
    u64 rem = 0ULL;
    u64 q = 0ULL;
    u64 src = m;  // In [2^52, 2^54), so floor(sqrt(src * 2^54)) gives exact 54-bit root (hidden + 52 + round).
    for (i32 i = 53; i >= 0; --i) {
        u64 top2 = 0ULL;
        const i32 shift = (i - 27) * 2;
        if (shift >= 0 && shift < 64) {
            top2 = (src >> shift) & 3ULL;
        }
        rem = (rem << 2) | top2;
        const u64 cand = (q << 2) | 1ULL;
        if (rem >= cand) {
            rem -= cand;
            q = (q << 1) | 1ULL;
        } else {
            q <<= 1;
        }
    }
    // q has 54 bits: bit 53 is hidden 1, bits 52..1 are mantissa, bit 0 is round bit, rem != 0 is sticky.
    const u64 round_bit = q & 1ULL;
    const u64 sticky = (rem != 0ULL) ? 1ULL : 0ULL;
    u64 mant = q >> 1;
    if (round_bit && (sticky || (mant & 1ULL))) {
        mant += 1ULL;
        if (mant == (1ULL << 53)) {
            mant >>= 1;
            exp += 1;
        }
    }
    return bits_to_f64(((u64)exp << 52) | (mant & YSIM_F64_MANT_MASK));
}

// ---- Range reduction & Trigonometry ----

static f64 ysim_sin_poly(f64 r) {
    const f64 r2 = r * r;
    const f64 p = -1.66666666666666657415e-01 + r2 * (
                   8.33333333333333321769e-03 + r2 * (
                  -1.98412698412698412526e-04 + r2 * (
                   2.75573192239858925114e-06 + r2 * (
                  -2.50521083854417202242e-08 + r2 * (
                   1.60590438368216143067e-10 + r2 * (
                  -7.64716373181981641470e-13))))));
    return r + r * r2 * p;
}

static f64 ysim_cos_poly(f64 r) {
    const f64 r2 = r * r;
    const f64 p =  4.16666666666666643537e-02 + r2 * (
                  -1.38888888888888894189e-03 + r2 * (
                   2.48015873015873015658e-05 + r2 * (
                  -2.75573192239858882765e-07 + r2 * (
                   2.08767569878681001868e-09 + r2 * (
                  -1.14707455977297245051e-11 + r2 * (
                   4.77947733238738529743e-14))))));
    return 1.0 - 0.5 * r2 + r2 * r2 * p;
}

static void ysim_rem_pio2_large(u32 ux_abs, u32* out_quad, f64* out_r) {
    const i32 exp = (i32)(ux_abs >> 23) - 127;
    const u32 m = (ux_abs & YSIM_F32_MANT_MASK) | 0x00800000U;

    // 160-bit accumulator: res[0] = integer bits [2^0..2^31], res[1..4] = fractional bits [2^-128..2^-1].
    u32 res[5] = {0, 0, 0, 0, 0};
    for (i32 i = 0; i < 10; ++i) {
        const u64 p = (u64)m * (u64)YSIM_TWO_OVER_PI[i];
        const i32 pos = exp - 23 - 32 * (i + 1) + 128;
        if (pos >= 130) continue;
        if (pos <= -64) continue;

        // Add p * 2^pos into res[0..4] (little-endian bit index, big-endian word array).
        u32 word_idx;
        i32 bit_shift;
        if (pos >= 0) {
            word_idx = (u32)(4 - (pos / 32));
            bit_shift = pos % 32;
        } else {
            const i32 neg = -pos;
            if (neg >= 64) continue;
            const u64 p_shifted = p >> neg;
            u64 carry = p_shifted;
            for (i32 w = 4; w >= 0 && carry != 0ULL; --w) {
                const u64 sum = (u64)res[w] + (carry & 0xFFFFFFFFULL);
                res[w] = (u32)sum;
                carry = (carry >> 32) + (sum >> 32);
            }
            continue;
        }
        const u64 lo_part = p << bit_shift;
        const u64 hi_part = (bit_shift == 0) ? 0ULL : (p >> (64 - bit_shift));
        u64 carry = lo_part;
        for (i32 w = (i32)word_idx; w >= 0 && carry != 0ULL; --w) {
            const u64 sum = (u64)res[w] + (carry & 0xFFFFFFFFULL);
            res[w] = (u32)sum;
            carry = (carry >> 32) + (sum >> 32);
        }
        if (hi_part != 0ULL && word_idx >= 2U) {
            carry = hi_part;
            for (i32 w = (i32)word_idx - 2; w >= 0 && carry != 0ULL; --w) {
                const u64 sum = (u64)res[w] + (carry & 0xFFFFFFFFULL);
                res[w] = (u32)sum;
                carry = (carry >> 32) + (sum >> 32);
            }
        }
    }

    u32 quad = res[0] & 3U;
    b8 neg = false;
    if (res[1] & 0x80000000U) {
        quad = (quad + 1U) & 3U;
        neg = true;
        // Two's complement of 128-bit fraction res[1..4].
        u64 borrow = 0ULL;
        for (i32 w = 4; w >= 1; --w) {
            const u64 inv = (u64)(~res[w]);
            const u64 sum = inv + (w == 4 ? 1ULL : borrow);
            res[w] = (u32)sum;
            borrow = sum >> 32;
        }
    }

    const f64 mag = (f64)res[1] * 2.3283064365386962890625e-10 +  // 2^-32
                    (f64)res[2] * 5.4210108624275221700373e-20 +  // 2^-64
                    (f64)res[3] * 1.2621774483536188886588e-29;   // 2^-96
    const f64 smag = neg ? -mag : mag;
    *out_quad = quad;
    *out_r = smag * YSIM_PIO2_1 + smag * YSIM_PIO2_2;
}

static void ysim_rem_pio2_f32(f32 x, u32* out_quad, f64* out_r) {
    const u32 ux = f32_to_bits(x);
    const u32 ux_abs = ux & YSIM_F32_ABS_MASK;
    const b8 is_neg = (ux & YSIM_F32_SIGN) != 0U;

    if (ux_abs <= 0x3F490FDBU) {  // |x| <= pi/4
        *out_quad = 0U;
        *out_r = (f64)x;
        return;
    }

    u32 quad;
    f64 r;
    if (ux_abs <= 0x49000000U) {  // |x| <= 2^19 (524288.0f)
        const f64 ax = (f64)bits_to_f32(ux_abs);
        const f64 fn = ysim_rint_f64(ax * YSIM_INV_PIO2);
        const i32 n = (i32)fn;
        f64 t = ax - fn * YSIM_PIO2_1;
        f64 w = fn * YSIM_PIO2_2;
        r = t - w;
        const f64 corr = (t - r) - w;
        r = r + corr - fn * YSIM_PIO2_3;
        quad = (u32)(n & 3);
    } else {
        ysim_rem_pio2_large(ux_abs, &quad, &r);
    }

    if (is_neg) {
        r = -r;
        quad = (4U - quad) & 3U;
    }
    *out_quad = quad;
    *out_r = r;
}

void ysim_sincos(f32 x, f32* out_sin, f32* out_cos) {
    const u32 u = f32_to_bits(x);
    if (f32_is_nan_bits(u) || f32_is_inf_bits(u)) {
        const f32 q = ysim_qnan_f32();
        if (out_sin) *out_sin = q;
        if (out_cos) *out_cos = q;
        return;
    }
    if (f32_is_zero_bits(u)) {
        if (out_sin) *out_sin = x;
        if (out_cos) *out_cos = 1.0f;
        return;
    }

    u32 quad = 0U;
    f64 r = 0.0;
    ysim_rem_pio2_f32(x, &quad, &r);
    const f64 s = ysim_sin_poly(r);
    const f64 c = ysim_cos_poly(r);

    f64 rs, rc;
    switch (quad & 3U) {
        case 0U: rs = s;  rc = c;  break;
        case 1U: rs = c;  rc = -s; break;
        case 2U: rs = -s; rc = -c; break;
        default: rs = -c; rc = s;  break;
    }
    if (out_sin) *out_sin = ysim_canonicalize_f32((f32)rs);
    if (out_cos) *out_cos = ysim_canonicalize_f32((f32)rc);
}

f32 ysim_sin(f32 x) {
    f32 s;
    ysim_sincos(x, &s, 0);
    return s;
}

f32 ysim_cos(f32 x) {
    f32 c;
    ysim_sincos(x, 0, &c);
    return c;
}

f32 ysim_tan(f32 x) {
    const u32 u = f32_to_bits(x);
    if (f32_is_nan_bits(u) || f32_is_inf_bits(u)) return ysim_qnan_f32();
    if (f32_is_zero_bits(u)) return x;

    u32 quad = 0U;
    f64 r = 0.0;
    ysim_rem_pio2_f32(x, &quad, &r);
    const f64 s = ysim_sin_poly(r);
    const f64 c = ysim_cos_poly(r);
    const f64 t = (quad & 1U) ? (-c / s) : (s / c);
    return ysim_canonicalize_f32((f32)t);
}

static f64 ysim_atan_f64(f64 x) {
    b8 neg = false;
    if (x < 0.0) {
        neg = true;
        x = -x;
    }
    b8 inv = false;
    if (x > 1.0) {
        inv = true;
        x = 1.0 / x;
    }
    b8 shift = false;
    if (x > YSIM_TAN_PI12) {
        shift = true;
        x = (x * YSIM_SQRT3 - 1.0) / (YSIM_SQRT3 + x);
    }

    const f64 x2 = x * x;
    const f64 p = -1.0 / 3.0 + x2 * (
                   1.0 / 5.0 + x2 * (
                  -1.0 / 7.0 + x2 * (
                   1.0 / 9.0 + x2 * (
                  -1.0 / 11.0 + x2 * (
                   1.0 / 13.0 + x2 * (
                  -1.0 / 15.0 + x2 * (
                   1.0 / 17.0 + x2 * (
                  -1.0 / 19.0 + x2 * (
                   1.0 / 21.0)))))))));
    f64 r = x + x * x2 * p;
    if (shift) r += YSIM_PIO6;
    if (inv) r = YSIM_PIO2 - r;
    if (neg) r = -r;
    return r;
}

f32 ysim_atan(f32 x) {
    const u32 u = f32_to_bits(x);
    if (f32_is_nan_bits(u)) return ysim_qnan_f32();
    if (f32_is_zero_bits(u)) return x;
    if (f32_is_inf_bits(u)) return (u & YSIM_F32_SIGN) ? (f32)(-YSIM_PIO2) : (f32)YSIM_PIO2;
    return ysim_canonicalize_f32((f32)ysim_atan_f64((f64)x));
}

f32 ysim_atan2(f32 y, f32 x) {
    const u32 uy = f32_to_bits(y);
    const u32 ux = f32_to_bits(x);
    if (f32_is_nan_bits(uy) || f32_is_nan_bits(ux)) return ysim_qnan_f32();

    const b8 y_neg = (uy & YSIM_F32_SIGN) != 0U;
    const b8 x_neg = (ux & YSIM_F32_SIGN) != 0U;
    const b8 y_zero = f32_is_zero_bits(uy);
    const b8 x_zero = f32_is_zero_bits(ux);
    const b8 y_inf = f32_is_inf_bits(uy);
    const b8 x_inf = f32_is_inf_bits(ux);

    if (y_zero) {
        if (x_neg) return y_neg ? (f32)(-YSIM_PI) : (f32)YSIM_PI;
        return 0.0f;
    }
    if (x_zero) return y_neg ? (f32)(-YSIM_PIO2) : (f32)YSIM_PIO2;
    if (y_inf) {
        if (x_inf) {
            const f64 v = x_neg ? (3.0 * YSIM_PIO2 * 0.5) : (YSIM_PIO2 * 0.5);
            return (f32)(y_neg ? -v : v);
        }
        return y_neg ? (f32)(-YSIM_PIO2) : (f32)YSIM_PIO2;
    }
    if (x_inf) {
        if (x_neg) return y_neg ? (f32)(-YSIM_PI) : (f32)YSIM_PI;
        return 0.0f;
    }

    const f64 r = ysim_atan_f64((f64)y / (f64)x);
    if (x_neg) {
        return ysim_canonicalize_f32((f32)(y_neg ? r - YSIM_PI : r + YSIM_PI));
    }
    return ysim_canonicalize_f32((f32)r);
}

f32 ysim_asin(f32 x) {
    const u32 u = f32_to_bits(x);
    if (f32_is_nan_bits(u)) return ysim_qnan_f32();
    const f64 ax = (f64)bits_to_f32(u & YSIM_F32_ABS_MASK);
    if (ax > 1.0) return ysim_qnan_f32();
    if (ax == 0.0) return 0.0f;
    const f64 r = (ax == 1.0) ? YSIM_PIO2 : ysim_atan_f64(ax / ysim_sqrt_f64_pos(1.0 - ax * ax));
    return ysim_canonicalize_f32((f32)((u & YSIM_F32_SIGN) ? -r : r));
}

f32 ysim_acos(f32 x) {
    const u32 u = f32_to_bits(x);
    if (f32_is_nan_bits(u)) return ysim_qnan_f32();
    const f64 d = (f64)x;
    if (d < -1.0 || d > 1.0) return ysim_qnan_f32();
    if (d == 1.0) return 0.0f;
    if (d == -1.0) return (f32)YSIM_PI;
    const f64 s = ysim_sqrt_f64_pos(1.0 - d * d);
    const f64 r = (d >= 0.0) ? ysim_atan_f64(s / d) : (YSIM_PI - ysim_atan_f64(s / (-d)));
    return ysim_canonicalize_f32((f32)r);
}

// ---- Exponential / Logarithmic / Power ----

static f64 ysim_exp2_f64(f64 x) {
    if (x > 1024.0) return bits_to_f64(YSIM_F64_EXP_MASK);  // +Inf
    if (x < -1075.0) return 0.0;

    const f64 fk = ysim_rint_f64(x);
    const i32 k = (i32)fk;
    const f64 r = x - fk;
    const f64 t = r * YSIM_LN2;

    // Degree-14 Taylor polynomial on |t| <= 0.3466 (error < 1e-19).
    f64 p = 1.0 / 87178291200.0;
    p = 1.0 / 6227020800.0 + t * p;
    p = 1.0 / 479001600.0 + t * p;
    p = 1.0 / 39916800.0 + t * p;
    p = 1.0 / 3628800.0 + t * p;
    p = 1.0 / 362880.0 + t * p;
    p = 1.0 / 40320.0 + t * p;
    p = 1.0 / 5040.0 + t * p;
    p = 1.0 / 720.0 + t * p;
    p = 1.0 / 120.0 + t * p;
    p = 1.0 / 24.0 + t * p;
    p = 1.0 / 6.0 + t * p;
    p = 1.0 / 2.0 + t * p;
    p = 1.0 + t * p;
    const f64 e = 1.0 + t * p;

    if (k >= 1024) return bits_to_f64(YSIM_F64_EXP_MASK);
    if (k < -1022) {
        const f64 scale = bits_to_f64(((u64)(1023 + k + 52)) << 52);
        return (e * scale) * bits_to_f64(((u64)(1023 - 52)) << 52);
    }
    return e * bits_to_f64(((u64)(1023 + k)) << 52);
}

static f64 ysim_log2_f64_pos(f64 x) {
    u64 u = f64_to_bits(x);
    i32 exp = (i32)((u >> 52) & 0x7FFU);
    u64 mant = u & YSIM_F64_MANT_MASK;
    if (exp == 0) {
        while ((mant & (1ULL << 52)) == 0ULL) {
            mant <<= 1;
            --exp;
        }
        exp += 1;
    }
    exp -= 1023;
    f64 m = bits_to_f64((1023ULL << 52) | (mant & YSIM_F64_MANT_MASK));
    if (m > YSIM_SQRT2) {
        m *= 0.5;
        exp += 1;
    }
    const f64 v = (m - 1.0) / (m + 1.0);
    const f64 v2 = v * v;
    const f64 p = 1.0 + v2 * (
                  1.0 / 3.0 + v2 * (
                  1.0 / 5.0 + v2 * (
                  1.0 / 7.0 + v2 * (
                  1.0 / 9.0 + v2 * (
                  1.0 / 11.0 + v2 * (
                  1.0 / 13.0 + v2 * (
                  1.0 / 15.0 + v2 * (
                  1.0 / 17.0))))))));
    return (f64)exp + (2.0 * v * p) * YSIM_INV_LN2;
}

f32 ysim_exp2(f32 x) {
    const u32 u = f32_to_bits(x);
    if (f32_is_nan_bits(u)) return ysim_qnan_f32();
    if (f32_is_inf_bits(u)) return (u & YSIM_F32_SIGN) ? 0.0f : bits_to_f32(YSIM_F32_PINF);
    if (f32_is_zero_bits(u)) return 1.0f;
    return ysim_canonicalize_f32((f32)ysim_exp2_f64((f64)x));
}

f32 ysim_exp(f32 x) {
    const u32 u = f32_to_bits(x);
    if (f32_is_nan_bits(u)) return ysim_qnan_f32();
    if (f32_is_inf_bits(u)) return (u & YSIM_F32_SIGN) ? 0.0f : bits_to_f32(YSIM_F32_PINF);
    if (f32_is_zero_bits(u)) return 1.0f;
    return ysim_canonicalize_f32((f32)ysim_exp2_f64((f64)x * YSIM_INV_LN2));
}

f32 ysim_log2(f32 x) {
    const u32 u = f32_to_bits(x);
    if (f32_is_nan_bits(u)) return ysim_qnan_f32();
    if (f32_is_zero_bits(u)) return bits_to_f32(YSIM_F32_NINF);
    if (u & YSIM_F32_SIGN) return ysim_qnan_f32();
    if (u == YSIM_F32_PINF) return bits_to_f32(YSIM_F32_PINF);
    return ysim_canonicalize_f32((f32)ysim_log2_f64_pos((f64)x));
}

f32 ysim_log(f32 x) {
    const u32 u = f32_to_bits(x);
    if (f32_is_nan_bits(u)) return ysim_qnan_f32();
    if (f32_is_zero_bits(u)) return bits_to_f32(YSIM_F32_NINF);
    if (u & YSIM_F32_SIGN) return ysim_qnan_f32();
    if (u == YSIM_F32_PINF) return bits_to_f32(YSIM_F32_PINF);
    return ysim_canonicalize_f32((f32)(ysim_log2_f64_pos((f64)x) * YSIM_LN2));
}

static b8 ysim_is_int_f32(f32 x, b8* out_is_odd) {
    const u32 u = f32_to_bits(x) & YSIM_F32_ABS_MASK;
    const i32 exp = (i32)(u >> 23) - 127;
    if (exp < 0) {
        *out_is_odd = false;
        return false;
    }
    if (exp >= 24) {
        *out_is_odd = false;
        return true;
    }
    if (exp == 23) {
        *out_is_odd = (u & 1U) != 0U;
        return true;
    }
    const u32 mask = 0x007FFFFFU >> exp;
    if (u & mask) {
        *out_is_odd = false;
        return false;
    }
    const u32 bit = 0x00800000U >> exp;
    *out_is_odd = (u & bit) != 0U;
    return true;
}

f32 ysim_pow(f32 base, f32 exponent) {
    const u32 ub = f32_to_bits(base);
    const u32 ue = f32_to_bits(exponent);

    if (f32_is_zero_bits(ue)) return 1.0f;
    if (ub == 0x3F800000U) return 1.0f;  // 1^y == 1
    if (f32_is_nan_bits(ub) || f32_is_nan_bits(ue)) return ysim_qnan_f32();

    const b8 b_neg = (ub & YSIM_F32_SIGN) != 0U;
    const b8 b_zero = f32_is_zero_bits(ub);
    const b8 b_inf = f32_is_inf_bits(ub);
    const b8 e_neg = (ue & YSIM_F32_SIGN) != 0U;
    const b8 e_inf = f32_is_inf_bits(ue);

    if (b_zero) {
        b8 odd = false;
        const b8 is_int = ysim_is_int_f32(exponent, &odd);
        (void)is_int;
        if (e_neg) return bits_to_f32(YSIM_F32_PINF);
        return (b_neg && odd) ? bits_to_f32(YSIM_F32_SIGN) : 0.0f;
    }
    if (e_inf) {
        const u32 ab = ub & YSIM_F32_ABS_MASK;
        if (ab == 0x3F800000U) return 1.0f;
        const b8 lt1 = ab < 0x3F800000U;
        if (e_neg) return lt1 ? bits_to_f32(YSIM_F32_PINF) : 0.0f;
        return lt1 ? 0.0f : bits_to_f32(YSIM_F32_PINF);
    }
    if (b_inf) {
        b8 odd = false;
        const b8 is_odd = b_neg && ysim_is_int_f32(exponent, &odd) && odd;
        if (e_neg) return is_odd ? bits_to_f32(YSIM_F32_SIGN) : 0.0f;
        return is_odd ? bits_to_f32(YSIM_F32_NINF) : bits_to_f32(YSIM_F32_PINF);
    }

    b8 exp_odd = false;
    b8 neg_result = false;
    if (b_neg) {
        if (!ysim_is_int_f32(exponent, &exp_odd)) return ysim_qnan_f32();
        neg_result = exp_odd;
    }

    const f64 ab = (f64)bits_to_f32(ub & YSIM_F32_ABS_MASK);
    const f64 r = ysim_exp2_f64((f64)exponent * ysim_log2_f64_pos(ab));
    return ysim_canonicalize_f32((f32)(neg_result ? -r : r));
}

// ---- Vector / Quaternion helpers ----

Vector3 ysim_vec3_normalize(Vector3 v) {
    const f32 len2 = v.x * v.x + v.y * v.y + v.z * v.z;
    const f32 len = ysim_sqrt(len2);
    if (len <= 0.0f) return (Vector3){{{0.0f, 0.0f, 0.0f}}};
    return (Vector3){{{
        ysim_canonicalize_f32(v.x / len),
        ysim_canonicalize_f32(v.y / len),
        ysim_canonicalize_f32(v.z / len),
    }}};
}

Quaternion ysim_quat_from_axis_angle(Vector3 axis, f32 angle) {
    const Vector3 n = ysim_vec3_normalize(axis);
    f32 s = 0.0f, c = 1.0f;
    ysim_sincos(angle * 0.5f, &s, &c);
    return (Quaternion){
        ysim_canonicalize_f32(n.x * s),
        ysim_canonicalize_f32(n.y * s),
        ysim_canonicalize_f32(n.z * s),
        ysim_canonicalize_f32(c),
    };
}

Quaternion ysim_quat_slerp(Quaternion a, Quaternion b, f32 t) {
    f32 dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (dot < 0.0f) {
        b.x = -b.x; b.y = -b.y; b.z = -b.z; b.w = -b.w;
        dot = -dot;
    }
    Quaternion q;
    if (dot > 0.9995f) {
        q.x = a.x + (b.x - a.x) * t;
        q.y = a.y + (b.y - a.y) * t;
        q.z = a.z + (b.z - a.z) * t;
        q.w = a.w + (b.w - a.w) * t;
    } else {
        if (dot > 1.0f) dot = 1.0f;
        const f32 theta_0 = ysim_acos(dot);
        const f32 theta = theta_0 * t;
        const f32 sin_theta_0 = ysim_sin(theta_0);
        const f32 sin_theta = ysim_sin(theta);
        const f32 s0 = ysim_cos(theta) - dot * (sin_theta / sin_theta_0);
        const f32 s1 = sin_theta / sin_theta_0;
        q.x = s0 * a.x + s1 * b.x;
        q.y = s0 * a.y + s1 * b.y;
        q.z = s0 * a.z + s1 * b.z;
        q.w = s0 * a.w + s1 * b.w;
    }
    const f32 len = ysim_sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (len <= 0.0f) return (Quaternion){0.0f, 0.0f, 0.0f, 1.0f};
    return (Quaternion){
        ysim_canonicalize_f32(q.x / len),
        ysim_canonicalize_f32(q.y / len),
        ysim_canonicalize_f32(q.z / len),
        ysim_canonicalize_f32(q.w / len),
    };
}

// ---- Deterministic PRNG (PCG-XSH-RR-32) ----

void ysim_rng_seed(YSIM_RNG* rng, u64 seed, u64 stream) {
    if (!rng) return;
    rng->state = 0ULL;
    rng->inc = (stream << 1) | 1ULL;
    (void)ysim_rng_u32(rng);
    rng->state += seed;
    (void)ysim_rng_u32(rng);
}

u32 ysim_rng_u32(YSIM_RNG* rng) {
    if (!rng) return 0U;
    const u64 oldstate = rng->state;
    rng->state = oldstate * 6364136223846793005ULL + rng->inc;
    const u32 xorshifted = (u32)(((oldstate >> 18U) ^ oldstate) >> 27U);
    const u32 rot = (u32)(oldstate >> 59U);
    return (xorshifted >> rot) | (xorshifted << ((0U - rot) & 31U));
}

u64 ysim_rng_u64(YSIM_RNG* rng) {
    const u64 hi = (u64)ysim_rng_u32(rng);
    const u64 lo = (u64)ysim_rng_u32(rng);
    return (hi << 32) | lo;
}

u32 ysim_rng_range_u32(YSIM_RNG* rng, u32 bound) {
    if (!rng || bound == 0U) return 0U;
    const u32 threshold = (0U - bound) % bound;
    for (;;) {
        const u32 r = ysim_rng_u32(rng);
        if (r >= threshold) return r % bound;
    }
}

i32 ysim_rng_range_i32(YSIM_RNG* rng, i32 min, i32 max) {
    if (!rng || max <= min) return min;
    const u64 span = (u64)((i64)max - (i64)min) + 1ULL;
    if (span >= 0x100000000ULL) return (i32)ysim_rng_u32(rng);
    return (i32)((i64)min + (i64)ysim_rng_range_u32(rng, (u32)span));
}

f32 ysim_rng_f32(YSIM_RNG* rng) {
    return (f32)(ysim_rng_u32(rng) >> 8) * (1.0f / 16777216.0f);
}

f32 ysim_rng_range_f32(YSIM_RNG* rng, f32 min, f32 max) {
    return ysim_canonicalize_f32(min + ysim_rng_f32(rng) * (max - min));
}

f64 ysim_rng_f64(YSIM_RNG* rng) {
    return (f64)(ysim_rng_u64(rng) >> 11) * (1.0 / 9007199254740992.0);
}

Vector3 ysim_rng_unit_vec3(YSIM_RNG* rng) {
    const f32 z = ysim_rng_f32(rng) * 2.0f - 1.0f;
    const f32 theta = ysim_rng_f32(rng) * 6.28318530717958647692f;
    const f32 r = ysim_sqrt(z * z >= 1.0f ? 0.0f : (1.0f - z * z));
    f32 s = 0.0f, c = 1.0f;
    ysim_sincos(theta, &s, &c);
    return (Vector3){{{ysim_canonicalize_f32(r * c), ysim_canonicalize_f32(r * s), ysim_canonicalize_f32(z)}}};
}

// ---- Debug forbidden-calls guard ----

#if defined(_DEBUG) || YMEMORY_DEBUG

#if YSIM_THREADED
static _Atomic u32 s_tick_guard_depth = 0U;
static _Atomic u64 s_tick_guard_violations = 0ULL;
static _Atomic(PFN_YSIM_FORBIDDEN_CALLBACK) s_tick_guard_cb = 0;
static _Atomic(void*) s_tick_guard_cb_data = 0;
static _Thread_local u32 s_tick_guard_suspend_depth = 0U;

void ysim_tick_guard_begin(void) {
    atomic_fetch_add_explicit(&s_tick_guard_depth, 1U, memory_order_acq_rel);
}

void ysim_tick_guard_end(void) {
    const u32 prev = atomic_load_explicit(&s_tick_guard_depth, memory_order_acquire);
    if (prev > 0U) atomic_fetch_sub_explicit(&s_tick_guard_depth, 1U, memory_order_acq_rel);
}

b8 ysim_tick_guard_active(void) {
    return atomic_load_explicit(&s_tick_guard_depth, memory_order_acquire) > 0U && s_tick_guard_suspend_depth == 0U;
}

void ysim_tick_guard_suspend(void) {
    ++s_tick_guard_suspend_depth;
}

void ysim_tick_guard_resume(void) {
    if (s_tick_guard_suspend_depth > 0U) --s_tick_guard_suspend_depth;
}

b8 ysim_tick_guard_check(const char* call_name, const char* replacement) {
    if (atomic_load_explicit(&s_tick_guard_depth, memory_order_acquire) == 0U || s_tick_guard_suspend_depth > 0U) {
        return false;
    }
    atomic_fetch_add_explicit(&s_tick_guard_violations, 1ULL, memory_order_relaxed);
    const PFN_YSIM_FORBIDDEN_CALLBACK cb = atomic_load_explicit(&s_tick_guard_cb, memory_order_acquire);
    void* ud = atomic_load_explicit(&s_tick_guard_cb_data, memory_order_acquire);
    if (cb) {
        cb(call_name, replacement, ud);
    }
    PRINT_ERROR("Forbidden call '%s' during a deterministic simulation tick. Use %s instead.", call_name, replacement);
    return true;
}

u64 ysim_tick_guard_violation_count(void) {
    return atomic_load_explicit(&s_tick_guard_violations, memory_order_relaxed);
}

void ysim_tick_guard_reset_violations(void) {
    atomic_store_explicit(&s_tick_guard_violations, 0ULL, memory_order_relaxed);
}

void ysim_tick_guard_set_callback(PFN_YSIM_FORBIDDEN_CALLBACK cb, void* user_data) {
    atomic_store_explicit(&s_tick_guard_cb_data, user_data, memory_order_release);
    atomic_store_explicit(&s_tick_guard_cb, cb, memory_order_release);
}
#else
static u32 s_tick_guard_depth = 0U;
static u64 s_tick_guard_violations = 0ULL;
static PFN_YSIM_FORBIDDEN_CALLBACK s_tick_guard_cb = 0;
static void* s_tick_guard_cb_data = 0;
static u32 s_tick_guard_suspend_depth = 0U;

void ysim_tick_guard_begin(void) { ++s_tick_guard_depth; }
void ysim_tick_guard_end(void) { if (s_tick_guard_depth > 0U) --s_tick_guard_depth; }
b8 ysim_tick_guard_active(void) { return s_tick_guard_depth > 0U && s_tick_guard_suspend_depth == 0U; }
void ysim_tick_guard_suspend(void) { ++s_tick_guard_suspend_depth; }
void ysim_tick_guard_resume(void) { if (s_tick_guard_suspend_depth > 0U) --s_tick_guard_suspend_depth; }

b8 ysim_tick_guard_check(const char* call_name, const char* replacement) {
    if (s_tick_guard_depth == 0U || s_tick_guard_suspend_depth > 0U) return false;
    ++s_tick_guard_violations;
    if (s_tick_guard_cb) s_tick_guard_cb(call_name, replacement, s_tick_guard_cb_data);
    PRINT_ERROR("Forbidden call '%s' during a deterministic simulation tick. Use %s instead.", call_name, replacement);
    return true;
}

u64 ysim_tick_guard_violation_count(void) { return s_tick_guard_violations; }
void ysim_tick_guard_reset_violations(void) { s_tick_guard_violations = 0ULL; }
void ysim_tick_guard_set_callback(PFN_YSIM_FORBIDDEN_CALLBACK cb, void* user_data) {
    s_tick_guard_cb = cb;
    s_tick_guard_cb_data = user_data;
}
#endif

#else

void ysim_tick_guard_begin(void) {}
void ysim_tick_guard_end(void) {}
b8 ysim_tick_guard_active(void) { return false; }
void ysim_tick_guard_suspend(void) {}
void ysim_tick_guard_resume(void) {}
b8 ysim_tick_guard_check(const char* call_name, const char* replacement) {
    (void)call_name;
    (void)replacement;
    return false;
}
u64 ysim_tick_guard_violation_count(void) { return 0ULL; }
void ysim_tick_guard_reset_violations(void) {}
void ysim_tick_guard_set_callback(PFN_YSIM_FORBIDDEN_CALLBACK cb, void* user_data) {
    (void)cb;
    (void)user_data;
}

#endif
