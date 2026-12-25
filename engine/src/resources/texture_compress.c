#include "texture_compress.h"

#include "core/ymemory.h"
#include "resources/image_mips.h"

#define BLOCK_PIXELS 16u
#define REFINE_COUNT 3u

// Which values a format can store: endpoints[c] has the nearest one it can have for each 8-bit value, and weights go from 0 to 64.
typedef struct BLOCK_KIND {
    const u8* weights;
    u32 weight_count;
    u32 channels;
    // Rounds an endpoint to what can be stored, and returns it as the decoder will read it.
    void (*endpoint_round)(const f32 color[4], u32 channels, u8 out_color[4]);
} BLOCK_KIND;

typedef struct BLOCK_FIT {
    u8 endpoints[2][4];
    u8 indices[BLOCK_PIXELS];
    u32 error;
} BLOCK_FIT;

//START Bits
typedef struct BIT_WRITER {
    u8* bytes;
    u32 position;
} BIT_WRITER;

static void bits_write(BIT_WRITER* writer, u32 value, u32 count) {
    for (u32 i = 0; i < count; ++i, ++writer->position) {
        writer->bytes[writer->position >> 3] |= (u8)(((value >> i) & 1u) << (writer->position & 7u));
    }
}
//END Bits

//START Fitting two colors to a block
static f32 f32_abs(f32 value) {
    return value < 0.0f ? -value : value;
}

static f32 color_clamp(f32 value) {
    return YCLAMP(value, 0.0f, 255.0f);
}

static void indices_find(const BLOCK_KIND* kind, const u8 pixels[64], BLOCK_FIT* fit) {
    // The nearest point on the line between both colors, then the best of the weights around it.
    f32 axis[4], length_squared = 0.0f;
    for (u32 c = 0; c < 4; ++c) {
        axis[c] = (f32)fit->endpoints[1][c] - (f32)fit->endpoints[0][c];
        length_squared += axis[c] * axis[c];
    }
    u8 palette[16][4];
    for (u32 w = 0; w < kind->weight_count; ++w) {
        for (u32 c = 0; c < 4; ++c) {
            palette[w][c] = (u8)((fit->endpoints[0][c] * (64u - kind->weights[w]) + fit->endpoints[1][c] * kind->weights[w] + 32u) >> 6);
        }
    }
    fit->error = 0;
    for (u32 p = 0; p < BLOCK_PIXELS; ++p) {
        const u8* pixel = &pixels[p * 4];
        f32 t = 0.0f;
        for (u32 c = 0; c < 4; ++c) t += ((f32)pixel[c] - (f32)fit->endpoints[0][c]) * axis[c];
        t = length_squared > 0.0f ? t / length_squared : 0.0f;
        t = YCLAMP(t, 0.0f, 1.0f);
        i32 middle = (i32)(t * (f32)(kind->weight_count - 1) + 0.5f);
        u32 best_error = 0xFFFFFFFFu;
        for (i32 w = YMAX(middle - 1, 0); w <= YMIN(middle + 1, (i32)kind->weight_count - 1); ++w) {
            u32 error = 0;
            for (u32 c = 0; c < kind->channels; ++c) {
                i32 difference = (i32)pixel[c] - (i32)palette[w][c];
                error += (u32)(difference * difference);
            }
            if (error < best_error) {
                best_error = error;
                fit->indices[p] = (u8)w;
            }
        }
        fit->error += best_error;
    }
}

// The two colors with the least error for the weights the pixels have now. False if they all have the same.
static b8 endpoints_solve(const BLOCK_KIND* kind, const u8 pixels[64], const u8 indices[BLOCK_PIXELS], f32 out_colors[2][4]) {
    f32 aa = 0.0f, ab = 0.0f, bb = 0.0f;
    f32 a_color[4] = {0}, b_color[4] = {0};
    for (u32 p = 0; p < BLOCK_PIXELS; ++p) {
        f32 b = (f32)kind->weights[indices[p]] / 64.0f, a = 1.0f - b;
        aa += a * a;
        ab += a * b;
        bb += b * b;
        for (u32 c = 0; c < 4; ++c) {
            a_color[c] += a * pixels[p * 4 + c];
            b_color[c] += b * pixels[p * 4 + c];
        }
    }
    f32 determinant = aa * bb - ab * ab;
    if (determinant < 1e-4f) {
        return false;
    }
    for (u32 c = 0; c < 4; ++c) {
        out_colors[0][c] = color_clamp((a_color[c] * bb - b_color[c] * ab) / determinant);
        out_colors[1][c] = color_clamp((b_color[c] * aa - a_color[c] * ab) / determinant);
    }
    return true;
}

static void block_fit(const BLOCK_KIND* kind, const u8 pixels[64], BLOCK_FIT* out_fit) {
    f32 mean[4] = {0};
    for (u32 i = 0; i < 64; ++i) mean[i & 3] += pixels[i] / (f32)BLOCK_PIXELS;
    f32 covariance[4][4] = {0};
    f32 low[4], high[4];
    for (u32 c = 0; c < 4; ++c) {
        low[c] = 255.0f;
        high[c] = 0.0f;
    }
    for (u32 p = 0; p < BLOCK_PIXELS; ++p) {
        for (u32 r = 0; r < 4; ++r) {
            f32 value = pixels[p * 4 + r];
            low[r] = YMIN(low[r], value);
            high[r] = YMAX(high[r], value);
            for (u32 c = 0; c < 4; ++c) covariance[r][c] += (value - mean[r]) * (pixels[p * 4 + c] - mean[c]);
        }
    }

    // The direction in which the pixels differ most, by multiplying with the covariance until only that is left. It starts with
    // the row of the channel that differs most, because its signs are right.
    u32 widest = 0;
    for (u32 c = 1; c < 4; ++c) {
        if (covariance[c][c] > covariance[widest][widest]) widest = c;
    }
    f32 axis[4];
    for (u32 c = 0; c < 4; ++c) axis[c] = covariance[widest][c];
    for (u32 i = 0; i < 6; ++i) {
        f32 next[4] = {0}, largest = 0.0f;
        for (u32 r = 0; r < 4; ++r) {
            for (u32 c = 0; c < 4; ++c) next[r] += covariance[r][c] * axis[c];
            largest = YMAX(largest, f32_abs(next[r]));
        }
        if (largest < 1e-6f) break;
        for (u32 c = 0; c < 4; ++c) axis[c] = next[c] / largest;
    }
    f32 length_squared = 0.0f;
    for (u32 c = 0; c < 4; ++c) length_squared += axis[c] * axis[c];

    f32 t_min = 0.0f, t_max = 0.0f;
    if (length_squared > 1e-6f) {
        for (u32 p = 0; p < BLOCK_PIXELS; ++p) {
            f32 t = 0.0f;
            for (u32 c = 0; c < 4; ++c) t += (pixels[p * 4 + c] - mean[c]) * axis[c];
            t /= length_squared;
            t_min = YMIN(t_min, t);
            t_max = YMAX(t_max, t);
        }
    }
    f32 colors[2][4];
    for (u32 c = 0; c < 4; ++c) {
        colors[0][c] = color_clamp(mean[c] + axis[c] * t_min);
        colors[1][c] = color_clamp(mean[c] + axis[c] * t_max);
    }

    out_fit->error = 0xFFFFFFFFu;
    for (u32 i = 0; i <= REFINE_COUNT; ++i) {
        BLOCK_FIT fit;
        kind->endpoint_round(colors[0], kind->channels, fit.endpoints[0]);
        kind->endpoint_round(colors[1], kind->channels, fit.endpoints[1]);
        indices_find(kind, pixels, &fit);
        if (fit.error >= out_fit->error) {
            break;
        }
        *out_fit = fit;
        if (fit.error == 0 || !endpoints_solve(kind, pixels, fit.indices, colors)) {
            break;
        }
    }
}

static void fit_swap(BLOCK_FIT* fit, u32 weight_count) {
    for (u32 c = 0; c < 4; ++c) {
        u8 color = fit->endpoints[0][c];
        fit->endpoints[0][c] = fit->endpoints[1][c];
        fit->endpoints[1][c] = color;
    }
    for (u32 p = 0; p < BLOCK_PIXELS; ++p) fit->indices[p] = (u8)(weight_count - 1 - fit->indices[p]);
}

// One channel apart from the others, with weights of its own. Normal maps need this, as their directions don't lie on a line.
typedef struct BLOCK_FIT_APART {
    BLOCK_FIT others;
    BLOCK_FIT single;  // in the first channel
    u32 channel;
} BLOCK_FIT_APART;

// Weights with 2 bits are the same in both formats.
static const u8 weights_4[4] = {0, 21, 43, 64};

// If one color line leaves less than this, about 2 levels per channel, a second try isn't worth the time.
#define APART_MIN_ERROR (BLOCK_PIXELS * 3u * 4u)

// Returns false if no channel apart is better than max_error. The other channels are fitted with rest where the channel was.
static b8 block_fit_apart(const BLOCK_KIND* others, const BLOCK_KIND* single, const u8 pixels[64], b8 rest_is_alpha, u32 max_error, BLOCK_FIT_APART* out_fit) {
    b8 found = false;
    for (u32 channel = 0; channel < 3; ++channel) {
        u8 other_pixels[64], single_pixels[64] = {0};
        ycopy_memory(other_pixels, pixels, 64);
        for (u32 p = 0; p < BLOCK_PIXELS; ++p) {
            single_pixels[p * 4] = pixels[p * 4 + channel];
            other_pixels[p * 4 + channel] = rest_is_alpha ? pixels[p * 4 + 3] : 0;
            other_pixels[p * 4 + 3] = 0;
        }
        BLOCK_FIT_APART fit;
        fit.channel = channel;
        block_fit(others, other_pixels, &fit.others);
        if (fit.others.error >= max_error) {
            continue;
        }
        block_fit(single, single_pixels, &fit.single);
        if (fit.others.error + fit.single.error < max_error) {
            max_error = fit.others.error + fit.single.error;
            *out_fit = fit;
            found = true;
        }
    }
    return found;
}
//END Fitting two colors to a block

//START BC7
static const u8 bc7_weights[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

// Seven bits per channel, and the lowest bit is the same for all four.
static void bc7_endpoint_round(const f32 color[4], u32 channels, u8 out_color[4]) {
    (void)channels;
    f32 best_error = 1e30f;
    for (u32 low_bit = 0; low_bit < 2; ++low_bit) {
        u8 rounded[4];
        f32 error = 0.0f;
        for (u32 c = 0; c < 4; ++c) {
            i32 high_bits = (i32)((color[c] - (f32)low_bit) * 0.5f + 0.5f);
            high_bits = YCLAMP(high_bits, 0, 127);
            rounded[c] = (u8)((u32)high_bits << 1 | low_bit);
            error += (color[c] - rounded[c]) * (color[c] - rounded[c]);
        }
        if (error < best_error) {
            best_error = error;
            ycopy_memory(out_color, rounded, 4);
        }
    }
}

static void bc7_endpoint_round_7_bits(const f32 color[4], u32 channels, u8 out_color[4]) {
    out_color[3] = 0;
    for (u32 c = 0; c < channels; ++c) {
        u32 high_bits = (u32)(color[c] * 127.0f / 255.0f + 0.5f);
        out_color[c] = (u8)(high_bits << 1 | high_bits >> 6);
    }
}

static void bc7_endpoint_round_8_bits(const f32 color[4], u32 channels, u8 out_color[4]) {
    yzero_memory(out_color, 4);
    for (u32 c = 0; c < channels; ++c) out_color[c] = (u8)(color[c] + 0.5f);
}

// Mode 5: the channel apart is stored as alpha, and alpha in its place.
static void bc7_block_write_apart(BLOCK_FIT_APART* fit, u8 out_block[TEXTURE_BLOCK_SIZE]) {
    if (fit->others.indices[0] & 2u) fit_swap(&fit->others, 4);
    if (fit->single.indices[0] & 2u) fit_swap(&fit->single, 4);
    BIT_WRITER writer = {out_block, 0};
    bits_write(&writer, 1u << 5, 6);
    bits_write(&writer, fit->channel + 1, 2);
    for (u32 c = 0; c < 3; ++c) {
        bits_write(&writer, fit->others.endpoints[0][c] >> 1, 7);
        bits_write(&writer, fit->others.endpoints[1][c] >> 1, 7);
    }
    bits_write(&writer, fit->single.endpoints[0][0], 8);
    bits_write(&writer, fit->single.endpoints[1][0], 8);
    for (u32 p = 0; p < BLOCK_PIXELS; ++p) bits_write(&writer, fit->others.indices[p], p == 0 ? 1 : 2);
    for (u32 p = 0; p < BLOCK_PIXELS; ++p) bits_write(&writer, fit->single.indices[p], p == 0 ? 1 : 2);
}

static void bc7_block_write(const u8 pixels[64], u8 out_block[TEXTURE_BLOCK_SIZE]) {
    static const BLOCK_KIND kind = {bc7_weights, 16, 4, bc7_endpoint_round};
    BLOCK_FIT fit;
    block_fit(&kind, pixels, &fit);
    if (fit.error > APART_MIN_ERROR) {
        static const BLOCK_KIND others = {weights_4, 4, 3, bc7_endpoint_round_7_bits};
        static const BLOCK_KIND single = {weights_4, 4, 1, bc7_endpoint_round_8_bits};
        BLOCK_FIT_APART apart;
        if (block_fit_apart(&others, &single, pixels, true, fit.error, &apart)) {
            bc7_block_write_apart(&apart, out_block);
            return;
        }
    }
    // The highest bit of the first index isn't stored, and has to be 0.
    if (fit.indices[0] & 8u) {
        fit_swap(&fit, 16);
    }
    BIT_WRITER writer = {out_block, 0};
    bits_write(&writer, 1u << 6, 7);  // mode 6
    for (u32 c = 0; c < 4; ++c) {
        bits_write(&writer, fit.endpoints[0][c] >> 1, 7);
        bits_write(&writer, fit.endpoints[1][c] >> 1, 7);
    }
    bits_write(&writer, fit.endpoints[0][0] & 1u, 1);
    bits_write(&writer, fit.endpoints[1][0] & 1u, 1);
    for (u32 p = 0; p < BLOCK_PIXELS; ++p) bits_write(&writer, fit.indices[p], p == 0 ? 3 : 4);
}
//END BC7

//START ASTC
// Weights have a bit pattern repeated to 6 bits, and 1 more from the middle on.
static const u8 astc_weights_16[16] = {0, 4, 8, 12, 17, 21, 25, 29, 35, 39, 43, 47, 52, 56, 60, 64};
static const u8 astc_weights_8[8] = {0, 9, 18, 27, 37, 46, 55, 64};

// Endpoints have 192 levels: a number from 0 to 2 (a trit) and 6 bits. As the decoder reads it, 0 to 255.
static u8 astc_color_read(u32 trit, u32 bits) {
    u32 a = (bits & 1u) ? 0x1FFu : 0u;
    u32 high = bits >> 1;  // fedcb
    u32 b = high << 4 | high >> 4;
    u32 value = (trit * 5u + b) ^ a;
    return (u8)((a & 0x80u) | (value >> 2));
}

static u32 astc_color_nearest(f32 color, u8* out_value) {
    // The levels aren't in order, so look at all of them. They are close to value * 0.75 in some order that has 6 cases.
    u32 best = 0;
    f32 best_error = 1e30f;
    for (u32 trit = 0; trit < 3; ++trit) {
        for (u32 low_bit = 0; low_bit < 2; ++low_bit) {
            // With the low bit set, everything is counted from the other end.
            f32 wanted = (low_bit ? 255.0f - color : color) * 4.0f - (f32)trit * 5.0f;
            i32 middle = (i32)(wanted / 16.5f);
            for (i32 high = YMAX(middle - 1, 0); high <= YMIN(middle + 1, 31); ++high) {
                u32 bits = (u32)high << 1 | low_bit;
                f32 difference = f32_abs(color - (f32)astc_color_read(trit, bits));
                if (difference < best_error) {
                    best_error = difference;
                    best = trit << 6 | bits;
                }
            }
        }
    }
    *out_value = astc_color_read(best >> 6, best & 63u);
    return best;
}

static void astc_endpoint_round(const f32 color[4], u32 channels, u8 out_color[4]) {
    out_color[3] = 255;
    for (u32 c = 0; c < channels; ++c) astc_color_nearest(color[c], &out_color[c]);
}

static void astc_endpoint_round_exact(const f32 color[4], u32 channels, u8 out_color[4]) {
    out_color[3] = 255;
    for (u32 c = 0; c < channels; ++c) out_color[c] = (u8)(color[c] + 0.5f);
}

// Five trits are stored in 8 bits. This is the decoder's side, from the specification.
static void astc_trits_read(u32 packed, u8 out_trits[5]) {
    u32 c;
    if ((packed >> 2 & 7u) == 7u) {
        c = (packed >> 5 & 7u) << 2 | (packed & 3u);
        out_trits[4] = out_trits[3] = 2;
    } else {
        c = packed & 31u;
        if ((packed >> 5 & 3u) == 3u) {
            out_trits[4] = 2;
            out_trits[3] = (u8)(packed >> 7 & 1u);
        } else {
            out_trits[4] = (u8)(packed >> 7 & 1u);
            out_trits[3] = (u8)(packed >> 5 & 3u);
        }
    }
    if ((c & 3u) == 3u) {
        out_trits[2] = 2;
        out_trits[1] = (u8)(c >> 4 & 1u);
        out_trits[0] = (u8)((c >> 3 & 1u) << 1 | ((c >> 2 & 1u) & ~(c >> 3 & 1u)));
    } else if ((c >> 2 & 3u) == 3u) {
        out_trits[2] = 2;
        out_trits[1] = 2;
        out_trits[0] = (u8)(c & 3u);
    } else {
        out_trits[2] = (u8)(c >> 4 & 1u);
        out_trits[1] = (u8)(c >> 2 & 3u);
        out_trits[0] = (u8)((c >> 1 & 1u) << 1 | ((c & 1u) & ~(c >> 1 & 1u)));
    }
}

static u32 astc_trits_pack(const u8 trits[5]) {
    for (u32 packed = 0; packed < 256; ++packed) {
        u8 read[5];
        astc_trits_read(packed, read);
        if (read[0] == trits[0] && read[1] == trits[1] && read[2] == trits[2] && read[3] == trits[3] && read[4] == trits[4]) {
            return packed;
        }
    }
    return 0;
}

// With 160 levels: a number from 0 to 4 (a quint) and 5 bits.
static u8 astc_color_read_160(u32 quint, u32 bits) {
    u32 a = (bits & 1u) ? 0x1FFu : 0u;
    u32 high = bits >> 1;  // edcb
    u32 b = high << 5 | high >> 3;
    u32 value = (quint * 6u + b) ^ a;
    return (u8)((a & 0x80u) | (value >> 2));
}

static u32 astc_color_nearest_160(f32 color, u8* out_value) {
    u32 best = 0;
    f32 best_error = 1e30f;
    for (u32 quint = 0; quint < 5; ++quint) {
        for (u32 low_bit = 0; low_bit < 2; ++low_bit) {
            f32 wanted = (low_bit ? 255.0f - color : color) * 4.0f - (f32)quint * 6.0f;
            i32 middle = (i32)(wanted / 32.1f);
            for (i32 high = YMAX(middle - 1, 0); high <= YMIN(middle + 1, 15); ++high) {
                u32 bits = (u32)high << 1 | low_bit;
                f32 difference = f32_abs(color - (f32)astc_color_read_160(quint, bits));
                if (difference < best_error) {
                    best_error = difference;
                    best = quint << 5 | bits;
                }
            }
        }
    }
    *out_value = astc_color_read_160(best >> 5, best & 31u);
    return best;
}

static void astc_endpoint_round_160(const f32 color[4], u32 channels, u8 out_color[4]) {
    yzero_memory(out_color, 4);
    for (u32 c = 0; c < channels; ++c) astc_color_nearest_160(color[c], &out_color[c]);
}

// Three quints are stored in 7 bits. This is the decoder's side, from the specification.
static void astc_quints_read(u32 packed, u8 out_quints[3]) {
    u32 low = packed & 1u;
    if ((packed >> 1 & 3u) == 3u && (packed >> 5 & 3u) == 0u) {
        out_quints[0] = out_quints[1] = 4;
        out_quints[2] = (u8)(low << 2 | ((packed >> 4 & 1u) & ~low) << 1 | ((packed >> 3 & 1u) & ~low));
        return;
    }
    u32 c;
    if ((packed >> 1 & 3u) == 3u) {
        out_quints[2] = 4;
        c = (packed >> 3 & 3u) << 3 | (~(packed >> 5) & 3u) << 1 | low;
    } else {
        out_quints[2] = (u8)(packed >> 5 & 3u);
        c = packed & 31u;
    }
    if ((c & 7u) == 5u) {
        out_quints[1] = 4;
        out_quints[0] = (u8)(c >> 3 & 3u);
    } else {
        out_quints[1] = (u8)(c >> 3 & 3u);
        out_quints[0] = (u8)(c & 7u);
    }
}

static u32 astc_quints_pack(const u8 quints[3]) {
    for (u32 packed = 0; packed < 128; ++packed) {
        u8 read[3];
        astc_quints_read(packed, read);
        if (read[0] == quints[0] && read[1] == quints[1] && read[2] == quints[2]) {
            return packed;
        }
    }
    return 0;
}

static void astc_block_write_apart(BLOCK_FIT_APART* fit, u8 out_block[TEXTURE_BLOCK_SIZE]) {
    // Both sets of weights share the order of the two colors.
    u8 endpoints[2][3];
    u32 sums[2] = {0};
    for (u32 e = 0; e < 2; ++e) {
        for (u32 c = 0; c < 3; ++c) {
            endpoints[e][c] = c == fit->channel ? fit->single.endpoints[e][0] : fit->others.endpoints[e][c];
            sums[e] += endpoints[e][c];
        }
    }
    u32 first = sums[1] < sums[0] ? 1 : 0;

    BIT_WRITER writer = {out_block, 0};
    bits_write(&writer, 0x442u, 11);  // 4x4 weights with 2 bits, twice
    bits_write(&writer, 0, 2);
    bits_write(&writer, 8, 4);
    u32 levels[6];
    u8 value;
    for (u32 i = 0; i < 6; ++i) levels[i] = astc_color_nearest_160(endpoints[(i & 1u) ^ first][i >> 1], &value);
    for (u32 i = 0; i < 6; i += 3) {
        u8 quints[3] = {(u8)(levels[i] >> 5), (u8)(levels[i + 1] >> 5), (u8)(levels[i + 2] >> 5)};
        u32 packed = astc_quints_pack(quints);
        static const u8 quint_bits[3] = {3, 2, 2};
        for (u32 j = 0; j < 3; ++j) {
            bits_write(&writer, levels[i + j] & 31u, 5);
            bits_write(&writer, packed, quint_bits[j]);
            packed >>= quint_bits[j];
        }
    }
    writer.position = 128u - 64u - 2u;
    bits_write(&writer, fit->channel, 2);
    for (u32 i = 0; i < BLOCK_PIXELS * 2; ++i) {
        u32 index = (i & 1u) ? fit->single.indices[i >> 1] : fit->others.indices[i >> 1];
        index = first ? 3 - index : index;
        for (u32 bit = 0; bit < 2; ++bit) {
            u32 position = 127u - (i * 2 + bit);
            out_block[position >> 3] |= (u8)((index >> bit & 1u) << (position & 7u));
        }
    }
}

static void astc_block_write(const u8 pixels[64], u8 out_block[TEXTURE_BLOCK_SIZE]) {
    // One color for all has a kind of its own.
    b8 is_solid = true;
    for (u32 i = 4; i < 64 && is_solid; ++i) is_solid = pixels[i] == pixels[i & 3u];
    if (is_solid) {
        yset_memory(out_block, 0xFF, 8);
        out_block[0] = 0xFC;
        out_block[1] = 0xFD;
        for (u32 c = 0; c < 4; ++c) out_block[8 + c * 2] = out_block[9 + c * 2] = pixels[c];
        return;
    }

    // Without alpha there is room for 4 bits per weight instead of 3.
    b8 has_alpha = false;
    for (u32 p = 0; p < BLOCK_PIXELS; ++p) has_alpha |= pixels[p * 4 + 3] != 255;
    static const BLOCK_KIND opaque_kind = {astc_weights_16, 16, 3, astc_endpoint_round};
    static const BLOCK_KIND alpha_kind = {astc_weights_8, 8, 4, astc_endpoint_round};
    const BLOCK_KIND* kind = has_alpha ? &alpha_kind : &opaque_kind;
    BLOCK_FIT fit;
    block_fit(kind, pixels, &fit);
    b8 is_exact = false;
    if (!has_alpha && fit.error > 0) {
        // Or 3 bits per weight and colors that aren't rounded, which is better if the pixels are nearly the same.
        static const BLOCK_KIND exact_kind = {astc_weights_8, 8, 3, astc_endpoint_round_exact};
        BLOCK_FIT exact_fit;
        block_fit(&exact_kind, pixels, &exact_fit);
        if (exact_fit.error < fit.error) {
            is_exact = true;
            kind = &exact_kind;
            fit = exact_fit;
        }
    }

    if (!has_alpha && fit.error > APART_MIN_ERROR) {
        static const BLOCK_KIND others = {weights_4, 4, 3, astc_endpoint_round_160};
        static const BLOCK_KIND single = {weights_4, 4, 1, astc_endpoint_round_160};
        BLOCK_FIT_APART apart;
        if (block_fit_apart(&others, &single, pixels, false, fit.error, &apart)) {
            astc_block_write_apart(&apart, out_block);
            return;
        }
    }

    // If the second color is darker, the decoder takes them for something else.
    u32 sums[2] = {0};
    for (u32 e = 0; e < 2; ++e) {
        for (u32 c = 0; c < 3; ++c) sums[e] += fit.endpoints[e][c];
    }
    if (sums[1] < sums[0]) {
        fit_swap(&fit, kind->weight_count);
    }

    BIT_WRITER writer = {out_block, 0};
    b8 has_8_weights = has_alpha || is_exact;
    bits_write(&writer, has_8_weights ? 0x053u : 0x242u, 11);  // 4x4 weights with 3 or 4 bits
    bits_write(&writer, 0, 2);                             // one pair of colors
    bits_write(&writer, has_alpha ? 12u : 8u, 4);          // which are RGBA or RGB

    u32 levels[10] = {0};
    u32 level_count = kind->channels * 2;
    for (u32 i = 0; i < level_count; ++i) {
        u8 value;
        levels[i] = astc_color_nearest(fit.endpoints[i & 1u][i >> 1], &value);
    }
    for (u32 i = 0; i < level_count && is_exact; ++i) bits_write(&writer, fit.endpoints[i & 1u][i >> 1], 8);
    for (u32 first = 0; first < level_count && !is_exact; first += 5) {
        u8 trits[5];
        for (u32 i = 0; i < 5; ++i) trits[i] = (u8)(levels[first + i] >> 6);
        u32 packed = astc_trits_pack(trits);
        static const u8 trit_bits[5] = {2, 2, 1, 2, 1};
        for (u32 i = 0; i < 5 && first + i < level_count; ++i) {
            bits_write(&writer, levels[first + i] & 63u, 6);
            bits_write(&writer, packed, trit_bits[i]);
            packed >>= trit_bits[i];
        }
    }

    // Weights start at the block's end and go backwards.
    u32 weight_bits = has_8_weights ? 3 : 4;
    for (u32 p = 0; p < BLOCK_PIXELS; ++p) {
        for (u32 i = 0; i < weight_bits; ++i) {
            u32 position = 127u - (p * weight_bits + i);
            out_block[position >> 3] |= (u8)((fit.indices[p] >> i & 1u) << (position & 7u));
        }
    }
}
//END ASTC

u64 texture_format_level_size(E_TEXTURE_FORMAT format, u32 width, u32 height) {
    if (format == TEXTURE_FORMAT_RGBA8) {
        return (u64)width * height * 4;
    }
    return (u64)((width + 3) / TEXTURE_BLOCK_DIMENSION) * ((height + 3) / TEXTURE_BLOCK_DIMENSION) * TEXTURE_BLOCK_SIZE;
}

u64 texture_format_chain_size(E_TEXTURE_FORMAT format, u32 width, u32 height, u32 mip_count) {
    u64 size = 0;
    for (u32 level = 0; level < mip_count; ++level) {
        size += texture_format_level_size(format, image_mip_dimension(width, level), image_mip_dimension(height, level));
    }
    return size;
}

void texture_compress_block(E_TEXTURE_FORMAT format, const u8 pixels[64], u8 out_block[TEXTURE_BLOCK_SIZE]) {
    yzero_memory(out_block, TEXTURE_BLOCK_SIZE);
    if (format == TEXTURE_FORMAT_BC7) {
        bc7_block_write(pixels, out_block);
    } else if (format == TEXTURE_FORMAT_ASTC_4X4) {
        astc_block_write(pixels, out_block);
    }
}

void texture_compress(E_TEXTURE_FORMAT format, const u8* pixels, u32 width, u32 height, u32 mip_count, u8* out_blocks) {
    if (format == TEXTURE_FORMAT_RGBA8) {
        ycopy_memory(out_blocks, pixels, texture_format_chain_size(format, width, height, mip_count));
        return;
    }
    for (u32 level = 0; level < mip_count; ++level) {
        u32 level_width = image_mip_dimension(width, level), level_height = image_mip_dimension(height, level);
        for (u32 y = 0; y < level_height; y += TEXTURE_BLOCK_DIMENSION) {
            for (u32 x = 0; x < level_width; x += TEXTURE_BLOCK_DIMENSION) {
                // Blocks that reach over the edge repeat its pixels.
                u8 block[64];
                for (u32 i = 0; i < BLOCK_PIXELS; ++i) {
                    u32 pixel_x = YMIN(x + (i & 3u), level_width - 1), pixel_y = YMIN(y + (i >> 2), level_height - 1);
                    ycopy_memory(&block[i * 4], &pixels[((u64)pixel_y * level_width + pixel_x) * 4], 4);
                }
                texture_compress_block(format, block, out_blocks);
                out_blocks += TEXTURE_BLOCK_SIZE;
            }
        }
        pixels += (u64)level_width * level_height * 4;
    }
}
