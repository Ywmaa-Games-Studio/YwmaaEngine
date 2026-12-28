#include "../expect.h"
#include "../test_manager.h"

#include <net/ybitstream.h>

#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

#ifndef YNET_DISABLED

static u8 should_pack_bits_little_endian_across_boundaries(void) {
    u8 buf[16];
    memset(buf, 0xAA, sizeof(buf));

    YBITSTREAM w;
    expect_to_be_true(ybitstream_writer_init(&w, buf, sizeof(buf)));
    expect_to_be_true(ybitstream_write_bits(&w, 0x5ULL, 3U));     // bits 0..2 = 101
    expect_to_be_true(ybitstream_write_bits(&w, 0x1F2ULL, 9U));   // bits 3..11
    expect_to_be_true(ybitstream_write_bits(&w, 0x123456789ABCDEF0ULL, 64U));
    expect_to_be_true(ybitstream_write_bits(&w, 0x7ULL, 3U));
    expect_to_be_false(ybitstream_has_error(&w));
    expect_should_be(79, (i64)ybitstream_bits_used(&w));
    expect_should_be(10, (i64)ybitstream_bytes_used(&w));

    // Exact LSB-first wire bytes for the first 12 bits: 0x05 | (0x1F2 << 3) = 0x0F95.
    expect_should_be(0x95, (i64)buf[0]);
    expect_should_be(0x0F, (i64)(buf[1] & 0x0FU));
    // Trailing unused bit in byte 9 must be zeroed by write_bits.
    expect_should_be(0, (i64)(buf[9] & 0x80U));
    // Bytes past bytes_used must remain untouched.
    expect_should_be(0xAA, (i64)buf[10]);

    YBITSTREAM r;
    expect_to_be_true(ybitstream_reader_init_bits(&r, buf, ybitstream_bits_used(&w)));
    u64 v = 0;
    expect_to_be_true(ybitstream_read_bits(&r, 3U, &v));
    expect_should_be(0x5, (i64)v);
    expect_to_be_true(ybitstream_read_bits(&r, 9U, &v));
    expect_should_be(0x1F2, (i64)v);
    expect_to_be_true(ybitstream_read_bits(&r, 64U, &v));
    expect_to_be_true(v == 0x123456789ABCDEF0ULL);
    expect_to_be_true(ybitstream_read_bits(&r, 3U, &v));
    expect_should_be(0x7, (i64)v);
    expect_should_be(0, (i64)ybitstream_bits_remaining(&r));
    expect_to_be_false(ybitstream_has_error(&r));
    return true;
}

static u8 should_round_trip_unaligned_primitives(void) {
    for (u32 offset = 0; offset < 8U; ++offset) {
        u8 buf[128];
        memset(buf, 0xCC, sizeof(buf));

        const u8 payload[5] = {0xDE, 0xAD, 0xBE, 0xEF, 0x42};
        const char* msg = "hello net";

        YBITSTREAM w;
        expect_to_be_true(ybitstream_writer_init(&w, buf, sizeof(buf)));
        if (offset > 0) {
            expect_to_be_true(ybitstream_write_bits(&w, (1ULL << offset) - 1ULL, offset));
        }
        expect_to_be_true(ybitstream_write_bool(&w, true));
        expect_to_be_true(ybitstream_write_bool(&w, false));
        expect_to_be_true(ybitstream_write_u8(&w, 0xB7U));
        expect_to_be_true(ybitstream_write_u16(&w, 0xC35AU));
        expect_to_be_true(ybitstream_write_u32(&w, 0x89ABCDEFU));
        expect_to_be_true(ybitstream_write_u64(&w, 0xFEDCBA9876543210ULL));
        expect_to_be_true(ybitstream_write_i8(&w, -123));
        expect_to_be_true(ybitstream_write_i16(&w, -32001));
        expect_to_be_true(ybitstream_write_i32(&w, -2000000001));
        expect_to_be_true(ybitstream_write_i64(&w, -9000000000000000001LL));
        expect_to_be_true(ybitstream_write_f32(&w, -123.45678f));
        expect_to_be_true(ybitstream_write_f64(&w, 987654321.1234567));
        expect_to_be_true(ybitstream_write_dirty_mask(&w, 0x1A5A5ULL, 17U));
        expect_to_be_true(ybitstream_write_bytes(&w, payload, sizeof(payload)));
        expect_to_be_true(ybitstream_align_byte(&w));
        expect_to_be_true(ybitstream_write_string(&w, msg));
        expect_to_be_false(ybitstream_has_error(&w));

        u32 bytes_used = ybitstream_bytes_used(&w);
        YBITSTREAM r;
        expect_to_be_true(ybitstream_reader_init(&r, buf, bytes_used));
        if (offset > 0) {
            u64 pad = 0;
            expect_to_be_true(ybitstream_read_bits(&r, offset, &pad));
            expect_to_be_true(pad == ((1ULL << offset) - 1ULL));
        }

        b8 b0 = false, b1 = true;
        u8 ru8 = 0;
        u16 ru16 = 0;
        u32 ru32 = 0;
        u64 ru64 = 0;
        i8 ri8 = 0;
        i16 ri16 = 0;
        i32 ri32 = 0;
        i64 ri64 = 0;
        f32 rf32 = 0.0f;
        f64 rf64 = 0.0;
        u64 mask = 0;
        u8 out_payload[5] = {0};
        char out_msg[32] = {0};
        u32 out_len = 0;

        expect_to_be_true(ybitstream_read_bool(&r, &b0) && b0 == true);
        expect_to_be_true(ybitstream_read_bool(&r, &b1) && b1 == false);
        expect_to_be_true(ybitstream_read_u8(&r, &ru8) && ru8 == 0xB7U);
        expect_to_be_true(ybitstream_read_u16(&r, &ru16) && ru16 == 0xC35AU);
        expect_to_be_true(ybitstream_read_u32(&r, &ru32) && ru32 == 0x89ABCDEFU);
        expect_to_be_true(ybitstream_read_u64(&r, &ru64) && ru64 == 0xFEDCBA9876543210ULL);
        expect_to_be_true(ybitstream_read_i8(&r, &ri8) && ri8 == -123);
        expect_to_be_true(ybitstream_read_i16(&r, &ri16) && ri16 == -32001);
        expect_to_be_true(ybitstream_read_i32(&r, &ri32) && ri32 == -2000000001);
        expect_to_be_true(ybitstream_read_i64(&r, &ri64) && ri64 == -9000000000000000001LL);
        expect_to_be_true(ybitstream_read_f32(&r, &rf32) && rf32 == -123.45678f);
        expect_to_be_true(ybitstream_read_f64(&r, &rf64) && rf64 == 987654321.1234567);
        expect_to_be_true(ybitstream_read_dirty_mask(&r, 17U, &mask) && mask == 0x1A5A5ULL);
        expect_to_be_true(ybitstream_read_bytes(&r, out_payload, sizeof(out_payload)));
        expect_should_be(0, (i64)memcmp(payload, out_payload, sizeof(payload)));
        expect_to_be_true(ybitstream_align_byte(&r));
        expect_to_be_true(ybitstream_read_string(&r, out_msg, sizeof(out_msg), &out_len));
        expect_should_be((i64)strlen(msg), (i64)out_len);
        expect_should_be(0, (i64)strcmp(msg, out_msg));
        expect_to_be_false(ybitstream_has_error(&r));
    }
    return true;
}

static u8 should_encode_varints_and_zigzag_boundaries(void) {
    const u32 u32_vals[] = {0U, 1U, 127U, 128U, 16383U, 16384U, 2097151U, 2097152U, 268435455U, 268435456U, UINT32_MAX};
    const u32 u32_lens[] = {1U, 1U, 1U, 2U, 2U, 3U, 3U, 4U, 4U, 5U, 5U};

    for (u32 i = 0; i < (u32)(sizeof(u32_vals) / sizeof(u32_vals[0])); ++i) {
        u8 buf[8];
        YBITSTREAM w, r;
        expect_to_be_true(ybitstream_writer_init(&w, buf, sizeof(buf)));
        expect_to_be_true(ybitstream_write_varuint32(&w, u32_vals[i]));
        expect_should_be((i64)u32_lens[i], (i64)ybitstream_bytes_used(&w));
        expect_to_be_true(ybitstream_reader_init(&r, buf, ybitstream_bytes_used(&w)));
        u32 out = 0;
        expect_to_be_true(ybitstream_read_varuint32(&r, &out));
        expect_to_be_true(out == u32_vals[i]);
        expect_should_be(0, (i64)ybitstream_bits_remaining(&r));
    }

    const u64 u64_vals[] = {0ULL, 127ULL, 128ULL, 0xFFFFFFFFULL, 0x7FFFFFFFFFFFFFFFULL, UINT64_MAX};
    const u32 u64_lens[] = {1U, 1U, 2U, 5U, 9U, 10U};
    for (u32 i = 0; i < (u32)(sizeof(u64_vals) / sizeof(u64_vals[0])); ++i) {
        u8 buf[16];
        YBITSTREAM w, r;
        expect_to_be_true(ybitstream_writer_init(&w, buf, sizeof(buf)));
        expect_to_be_true(ybitstream_write_varuint64(&w, u64_vals[i]));
        expect_should_be((i64)u64_lens[i], (i64)ybitstream_bytes_used(&w));
        expect_to_be_true(ybitstream_reader_init(&r, buf, ybitstream_bytes_used(&w)));
        u64 out = 0;
        expect_to_be_true(ybitstream_read_varuint64(&r, &out));
        expect_to_be_true(out == u64_vals[i]);
        expect_should_be(0, (i64)ybitstream_bits_remaining(&r));
    }

    const i32 i32_vals[] = {0, -1, 1, -2, 2, -64, 63, 64, -65, INT32_MIN, INT32_MAX};
    for (u32 i = 0; i < (u32)(sizeof(i32_vals) / sizeof(i32_vals[0])); ++i) {
        u8 buf[8];
        YBITSTREAM w, r;
        expect_to_be_true(ybitstream_writer_init(&w, buf, sizeof(buf)));
        expect_to_be_true(ybitstream_write_varint32(&w, i32_vals[i]));
        if (i32_vals[i] == -1 || i32_vals[i] == 1) {
            expect_should_be(1, (i64)ybitstream_bytes_used(&w));
        }
        expect_to_be_true(ybitstream_reader_init(&r, buf, ybitstream_bytes_used(&w)));
        i32 out = 0;
        expect_to_be_true(ybitstream_read_varint32(&r, &out));
        expect_should_be((i64)i32_vals[i], (i64)out);
    }

    const i64 i64_vals[] = {0, -1, 1, -64, 63, -1000000000000LL, 1000000000000LL, INT64_MIN, INT64_MAX};
    for (u32 i = 0; i < (u32)(sizeof(i64_vals) / sizeof(i64_vals[0])); ++i) {
        u8 buf[16];
        YBITSTREAM w, r;
        expect_to_be_true(ybitstream_writer_init(&w, buf, sizeof(buf)));
        expect_to_be_true(ybitstream_write_varint64(&w, i64_vals[i]));
        expect_to_be_true(ybitstream_reader_init(&r, buf, ybitstream_bytes_used(&w)));
        i64 out = 0;
        expect_to_be_true(ybitstream_read_varint64(&r, &out));
        expect_to_be_true(out == i64_vals[i]);
    }
    return true;
}

static u8 should_respect_float_and_vec3_quantization_bounds(void) {
    const f32 min_v = -100.0f;
    const f32 max_v = 250.0f;
    const u32 bit_counts[] = {8U, 10U, 12U, 16U};

    for (u32 bi = 0; bi < (u32)(sizeof(bit_counts) / sizeof(bit_counts[0])); ++bi) {
        u32 bits = bit_counts[bi];
        f64 max_step_err = 0.5 * ((f64)max_v - (f64)min_v) / (f64)((1ULL << bits) - 1ULL) + 1e-4;
        for (u32 i = 0; i <= 200U; ++i) {
            f32 t = (f32)i / 200.0f;
            f32 val = min_v + t * (max_v - min_v);
            u8 buf[16];
            YBITSTREAM w, r;
            expect_to_be_true(ybitstream_writer_init(&w, buf, sizeof(buf)));
            expect_to_be_true(ybitstream_write_float_quantized(&w, val, min_v, max_v, bits));
            expect_should_be((i64)bits, (i64)ybitstream_bits_used(&w));
            expect_to_be_true(ybitstream_reader_init_bits(&r, buf, bits));
            f32 out = 0.0f;
            expect_to_be_true(ybitstream_read_float_quantized(&r, min_v, max_v, bits, &out));
            expect_to_be_true(fabs((f64)out - (f64)val) <= max_step_err);
        }
    }

    // Clamping, NaN, and Inf handling.
    {
        u8 buf[16];
        YBITSTREAM w, r;
        expect_to_be_true(ybitstream_writer_init(&w, buf, sizeof(buf)));
        expect_to_be_true(ybitstream_write_float_quantized(&w, -9999.0f, -10.0f, 10.0f, 8U));
        expect_to_be_true(ybitstream_write_float_quantized(&w, 9999.0f, -10.0f, 10.0f, 8U));
        expect_to_be_true(ybitstream_write_float_quantized(&w, (f32)NAN, -10.0f, 10.0f, 8U));
        expect_to_be_true(ybitstream_write_float_quantized(&w, (f32)INFINITY, -10.0f, 10.0f, 8U));
        expect_to_be_true(ybitstream_write_float_quantized(&w, (f32)(-INFINITY), -10.0f, 10.0f, 8U));

        expect_to_be_true(ybitstream_reader_init(&r, buf, ybitstream_bytes_used(&w)));
        f32 a, b, c, d, e;
        expect_to_be_true(ybitstream_read_float_quantized(&r, -10.0f, 10.0f, 8U, &a) && fabsf(a - (-10.0f)) < 1e-4f);
        expect_to_be_true(ybitstream_read_float_quantized(&r, -10.0f, 10.0f, 8U, &b) && fabsf(b - 10.0f) < 1e-4f);
        expect_to_be_true(ybitstream_read_float_quantized(&r, -10.0f, 10.0f, 8U, &c) && isfinite(c));
        expect_to_be_true(ybitstream_read_float_quantized(&r, -10.0f, 10.0f, 8U, &d) && fabsf(d - 10.0f) < 1e-4f);
        expect_to_be_true(ybitstream_read_float_quantized(&r, -10.0f, 10.0f, 8U, &e) && fabsf(e - (-10.0f)) < 1e-4f);
    }

    // Vec3 round-trip.
    {
        Vector3 vmin = {-50.0f, -10.0f, -50.0f};
        Vector3 vmax = {50.0f, 30.0f, 50.0f};
        Vector3 src = {12.345f, 7.89f, -41.23f};
        Vector3 dst = {0};
        u8 buf[16];
        YBITSTREAM w, r;
        expect_to_be_true(ybitstream_writer_init(&w, buf, sizeof(buf)));
        expect_to_be_true(ybitstream_write_vec3_quantized(&w, src, vmin, vmax, 14U));
        expect_should_be(42, (i64)ybitstream_bits_used(&w));
        expect_to_be_true(ybitstream_reader_init_bits(&r, buf, 42U));
        expect_to_be_true(ybitstream_read_vec3_quantized(&r, vmin, vmax, 14U, &dst));
        expect_to_be_true(fabsf(dst.x - src.x) <= 0.01f);
        expect_to_be_true(fabsf(dst.y - src.y) <= 0.005f);
        expect_to_be_true(fabsf(dst.z - src.z) <= 0.01f);
    }
    return true;
}

static f64 quat_angular_error_deg(Quaternion a, Quaternion b) {
    f64 dot = fabs((f64)a.x * (f64)b.x + (f64)a.y * (f64)b.y + (f64)a.z * (f64)b.z + (f64)a.w * (f64)b.w);
    if (dot > 1.0) dot = 1.0;
    return 2.0 * acos(dot) * (180.0 / 3.14159265358979323846);
}

static u8 should_pack_smallest_three_quaternions_accurately(void) {
    const u32 configs[2] = {9U, 10U};  // 29-bit and 32-bit total
    // Theoretical worst-case smallest-three angular error at c=(0.5,0.5,0.5,0.5):
    // 2 * sqrt(12) * ((1/sqrt(2)) / (2^bits - 1)) rad => ~0.55 deg (9-bit), ~0.275 deg (10-bit).
    const f64 limits_deg[2] = {0.56, 0.28};

    for (u32 ci = 0; ci < 2U; ++ci) {
        u32 bits = configs[ci];
        u32 expected_total = 2U + 3U * bits;
        f64 max_err = 0.0;
        u32 seen_largest_mask = 0;

        for (u32 i = 0; i < 400U; ++i) {
            // Deterministic quasi-uniform unit quaternions across all axes and hemispheres.
            f64 t = (f64)(i + 1U) / 401.0;
            f64 u1 = t;
            f64 u2 = fmod((f64)i * 0.6180339887498949, 1.0);
            f64 u3 = fmod((f64)i * 0.3819660112501051, 1.0);
            f64 s1 = sqrt(1.0 - u1);
            f64 s2 = sqrt(u1);
            f64 th1 = 2.0 * 3.14159265358979323846 * u2;
            f64 th2 = 2.0 * 3.14159265358979323846 * u3;
            f64 sign = (i & 1U) ? -1.0 : 1.0;
            Quaternion q = {
                (f32)(sign * s1 * sin(th1)),
                (f32)(sign * s1 * cos(th1)),
                (f32)(sign * s2 * sin(th2)),
                (f32)(sign * s2 * cos(th2)),
            };

            u8 buf[8];
            YBITSTREAM w, r;
            expect_to_be_true(ybitstream_writer_init(&w, buf, sizeof(buf)));
            expect_to_be_true(ybitstream_write_quat_smallest_three(&w, q, bits));
            expect_should_be((i64)expected_total, (i64)ybitstream_bits_used(&w));
            seen_largest_mask |= (1U << (buf[0] & 3U));

            expect_to_be_true(ybitstream_reader_init_bits(&r, buf, expected_total));
            Quaternion out = {0};
            expect_to_be_true(ybitstream_read_quat_smallest_three(&r, bits, &out));
            f64 len = sqrt((f64)out.x * out.x + (f64)out.y * out.y + (f64)out.z * out.z + (f64)out.w * out.w);
            expect_to_be_true(fabs(len - 1.0) < 1e-4);
            f64 err = quat_angular_error_deg(q, out);
            if (err > max_err) max_err = err;
        }

        // Verify all 4 largest-component branches were exercised.
        expect_should_be(0xF, (i64)seen_largest_mask);
        expect_to_be_true(max_err < limits_deg[ci]);
    }

    // Degenerate zero & NaN quaternion decode cleanly to identity.
    {
        u8 buf[8];
        YBITSTREAM w, r;
        expect_to_be_true(ybitstream_writer_init(&w, buf, sizeof(buf)));
        expect_to_be_true(ybitstream_write_quat_smallest_three(&w, (Quaternion){0, 0, 0, 0}, 10U));
        expect_to_be_true(ybitstream_write_quat_smallest_three(&w, (Quaternion){(f32)NAN, 0, 0, 1}, 10U));
        expect_to_be_true(ybitstream_reader_init(&r, buf, ybitstream_bytes_used(&w)));
        Quaternion a, b;
        expect_to_be_true(ybitstream_read_quat_smallest_three(&r, 10U, &a));
        expect_to_be_true(ybitstream_read_quat_smallest_three(&r, 10U, &b));
        expect_to_be_true(quat_angular_error_deg(a, (Quaternion){0, 0, 0, 1}) < 0.15);
        expect_to_be_true(quat_angular_error_deg(b, (Quaternion){0, 0, 0, 1}) < 0.15);
    }
    return true;
}

static u8 should_pack_unit_vectors_octahedrally(void) {
    const u32 bit_counts[3] = {8U, 10U, 12U};
    const f64 limits_deg[3] = {1.0, 0.25, 0.06};
    const Vector3 cardinals[6] = {
        {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1},
    };

    for (u32 bi = 0; bi < 3U; ++bi) {
        u32 bits = bit_counts[bi];
        u32 total_bits = bits * 2U;
        f64 max_err = 0.0;

        for (u32 i = 0; i < 506U; ++i) {
            Vector3 v;
            if (i < 6U) {
                v = cardinals[i];
            } else {
                // Fibonacci sphere covering upper, equatorial, and lower-hemisphere fold seams.
                u32 k = i - 6U;
                f64 n = 500.0;
                f64 y = 1.0 - (2.0 * ((f64)k + 0.5) / n);
                f64 radius = sqrt(1.0 - y * y);
                f64 phi = (f64)k * 2.399963229728653;
                v = (Vector3){(f32)(cos(phi) * radius), (f32)y, (f32)(sin(phi) * radius)};
            }

            u8 buf[8];
            YBITSTREAM w, r;
            expect_to_be_true(ybitstream_writer_init(&w, buf, sizeof(buf)));
            expect_to_be_true(ybitstream_write_unit_vec3_oct(&w, v, bits));
            expect_should_be((i64)total_bits, (i64)ybitstream_bits_used(&w));
            expect_to_be_true(ybitstream_reader_init_bits(&r, buf, total_bits));
            Vector3 out = {0};
            expect_to_be_true(ybitstream_read_unit_vec3_oct(&r, bits, &out));

            f64 len = sqrt((f64)out.x * out.x + (f64)out.y * out.y + (f64)out.z * out.z);
            expect_to_be_true(fabs(len - 1.0) < 1e-4);
            f64 dot = (f64)v.x * out.x + (f64)v.y * out.y + (f64)v.z * out.z;
            if (dot > 1.0) dot = 1.0;
            if (dot < -1.0) dot = -1.0;
            f64 err = acos(dot) * (180.0 / 3.14159265358979323846);
            if (err > max_err) max_err = err;
        }

        expect_to_be_true(max_err < limits_deg[bi]);
    }
    return true;
}

static u8 should_reject_malformed_and_truncated_packets(void) {
    // 1. Writer overflow leaves canary bytes untouched and sets sticky error.
    {
        u8 buf[8];
        memset(buf, 0xEE, sizeof(buf));
        YBITSTREAM w;
        expect_to_be_true(ybitstream_writer_init(&w, buf, 4U));
        expect_to_be_true(ybitstream_write_bits(&w, 0xFFFFFFULL, 24U));
        expect_to_be_false(ybitstream_write_u16(&w, 0x1234U));  // Needs 16 bits, only 8 left.
        expect_to_be_true(ybitstream_has_error(&w));
        // Sticky error: subsequent writes also fail.
        expect_to_be_false(ybitstream_write_u8(&w, 1U));
        expect_should_be(0xEE, (i64)buf[4]);
        expect_should_be(0xEE, (i64)buf[5]);
    }

    // 2. Truncated bit and byte reads set sticky error.
    {
        u8 buf[2] = {0x12, 0x34};
        YBITSTREAM r;
        expect_to_be_true(ybitstream_reader_init(&r, buf, sizeof(buf)));
        u32 u32_out = 99U;
        expect_to_be_false(ybitstream_read_u32(&r, &u32_out));
        expect_to_be_true(ybitstream_has_error(&r));
        expect_should_be(0, (i64)u32_out);
        u8 b = 7U;
        expect_to_be_false(ybitstream_read_u8(&r, &b));
    }

    // 3. Overlong varuint32 (> 5 bytes and 5th byte overflow 0x10).
    {
        const u8 bad_cont[6] = {0x80, 0x80, 0x80, 0x80, 0x80, 0x00};
        const u8 bad_overflow[5] = {0xFF, 0xFF, 0xFF, 0xFF, 0x10};
        YBITSTREAM r;
        u32 v = 1U;
        expect_to_be_true(ybitstream_reader_init(&r, bad_cont, sizeof(bad_cont)));
        expect_to_be_false(ybitstream_read_varuint32(&r, &v));
        expect_to_be_true(ybitstream_has_error(&r));

        expect_to_be_true(ybitstream_reader_init(&r, bad_overflow, sizeof(bad_overflow)));
        expect_to_be_false(ybitstream_read_varuint32(&r, &v));
        expect_to_be_true(ybitstream_has_error(&r));
    }

    // 4. Overlong varuint64 (> 10 bytes and 10th byte overflow 0x02).
    {
        const u8 bad64[10] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x02};
        YBITSTREAM r;
        u64 v = 1ULL;
        expect_to_be_true(ybitstream_reader_init(&r, bad64, sizeof(bad64)));
        expect_to_be_false(ybitstream_read_varuint64(&r, &v));
        expect_to_be_true(ybitstream_has_error(&r));
    }

    // 5. Malformed string length exceeding remaining bytes or output buffer.
    {
        u8 buf[8];
        YBITSTREAM w, r;
        expect_to_be_true(ybitstream_writer_init(&w, buf, sizeof(buf)));
        expect_to_be_true(ybitstream_write_varuint32(&w, 10000U));  // Lies about length.
        expect_to_be_true(ybitstream_write_u8(&w, 'A'));
        char out[16];
        u32 len = 99U;
        expect_to_be_true(ybitstream_reader_init(&r, buf, ybitstream_bytes_used(&w)));
        expect_to_be_false(ybitstream_read_string(&r, out, sizeof(out), &len));
        expect_to_be_true(ybitstream_has_error(&r));
        expect_should_be(0, (i64)len);
        expect_should_be('\0', (i64)out[0]);

        // Valid wire length, output buffer too small.
        expect_to_be_true(ybitstream_writer_init(&w, buf, sizeof(buf)));
        expect_to_be_true(ybitstream_write_string(&w, "hello"));
        char tiny[4];
        expect_to_be_true(ybitstream_reader_init(&r, buf, ybitstream_bytes_used(&w)));
        expect_to_be_false(ybitstream_read_string(&r, tiny, sizeof(tiny), &len));
        expect_to_be_true(ybitstream_has_error(&r));
        expect_should_be('\0', (i64)tiny[0]);
    }

    // 6. Invalid API arguments rejected cleanly.
    {
        u8 buf[8];
        YBITSTREAM bs;
        expect_to_be_false(ybitstream_writer_init(&bs, 0, 16U));
        expect_to_be_false(ybitstream_writer_init(&bs, buf, UINT32_MAX));
        expect_to_be_true(ybitstream_writer_init(&bs, buf, sizeof(buf)));
        expect_to_be_false(ybitstream_write_bits(&bs, 1ULL, 0U));
        expect_to_be_true(ybitstream_writer_init(&bs, buf, sizeof(buf)));
        expect_to_be_false(ybitstream_write_bits(&bs, 1ULL, 65U));
        expect_to_be_true(ybitstream_writer_init(&bs, buf, sizeof(buf)));
        expect_to_be_false(ybitstream_write_float_quantized(&bs, 0.0f, 5.0f, 5.0f, 8U));
        expect_to_be_true(ybitstream_writer_init(&bs, buf, sizeof(buf)));
        expect_to_be_false(ybitstream_write_quat_smallest_three(&bs, (Quaternion){0, 0, 0, 1}, 6U));
        expect_to_be_true(ybitstream_writer_init(&bs, buf, sizeof(buf)));
        expect_to_be_false(ybitstream_write_unit_vec3_oct(&bs, (Vector3){0, 0, 1}, 3U));
    }
    return true;
}

void ybitstream_register_tests(void) {
    test_manager_register_test(should_pack_bits_little_endian_across_boundaries, "Net: ybitstream packs bits little-endian across boundaries");
    test_manager_register_test(should_round_trip_unaligned_primitives, "Net: ybitstream round-trips unaligned primitives");
    test_manager_register_test(should_encode_varints_and_zigzag_boundaries, "Net: ybitstream encodes varints and zig-zag boundaries");
    test_manager_register_test(should_respect_float_and_vec3_quantization_bounds, "Net: ybitstream respects float and vec3 quantization bounds");
    test_manager_register_test(should_pack_smallest_three_quaternions_accurately, "Net: ybitstream smallest-three quaternion packing");
    test_manager_register_test(should_pack_unit_vectors_octahedrally, "Net: ybitstream octahedral unit vector packing");
    test_manager_register_test(should_reject_malformed_and_truncated_packets, "Net: ybitstream rejects malformed and truncated packets");
}

#endif
