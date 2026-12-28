#include "net/ybitstream.h"

#ifdef YNET_DISABLED

static b8 bs_stub_fail(YBITSTREAM* bs) {
    if (bs) bs->error = true;
    return false;
}

b8 ybitstream_writer_init(YBITSTREAM* bs, void* buffer, u32 capacity_bytes) {
    (void)buffer;
    (void)capacity_bytes;
    if (bs) *bs = (YBITSTREAM){.error = true};
    return false;
}
b8 ybitstream_reader_init(YBITSTREAM* bs, const void* buffer, u32 size_bytes) {
    (void)buffer;
    (void)size_bytes;
    if (bs) *bs = (YBITSTREAM){.error = true};
    return false;
}
b8 ybitstream_reader_init_bits(YBITSTREAM* bs, const void* buffer, u32 size_bits) {
    (void)buffer;
    (void)size_bits;
    if (bs) *bs = (YBITSTREAM){.error = true};
    return false;
}
b8 ybitstream_has_error(const YBITSTREAM* bs) { return !bs || bs->error; }
u32 ybitstream_bits_used(const YBITSTREAM* bs) { (void)bs; return 0; }
u32 ybitstream_bytes_used(const YBITSTREAM* bs) { (void)bs; return 0; }
u32 ybitstream_bits_remaining(const YBITSTREAM* bs) { (void)bs; return 0; }
b8 ybitstream_align_byte(YBITSTREAM* bs) { return bs_stub_fail(bs); }

b8 ybitstream_write_bits(YBITSTREAM* bs, u64 value, u32 num_bits) { (void)value; (void)num_bits; return bs_stub_fail(bs); }
b8 ybitstream_read_bits(YBITSTREAM* bs, u32 num_bits, u64* out_value) { (void)num_bits; if (out_value) *out_value = 0; return bs_stub_fail(bs); }
b8 ybitstream_write_bool(YBITSTREAM* bs, b8 value) { (void)value; return bs_stub_fail(bs); }
b8 ybitstream_read_bool(YBITSTREAM* bs, b8* out_value) { if (out_value) *out_value = false; return bs_stub_fail(bs); }
b8 ybitstream_write_u8(YBITSTREAM* bs, u8 value) { (void)value; return bs_stub_fail(bs); }
b8 ybitstream_read_u8(YBITSTREAM* bs, u8* out_value) { if (out_value) *out_value = 0; return bs_stub_fail(bs); }
b8 ybitstream_write_u16(YBITSTREAM* bs, u16 value) { (void)value; return bs_stub_fail(bs); }
b8 ybitstream_read_u16(YBITSTREAM* bs, u16* out_value) { if (out_value) *out_value = 0; return bs_stub_fail(bs); }
b8 ybitstream_write_u32(YBITSTREAM* bs, u32 value) { (void)value; return bs_stub_fail(bs); }
b8 ybitstream_read_u32(YBITSTREAM* bs, u32* out_value) { if (out_value) *out_value = 0; return bs_stub_fail(bs); }
b8 ybitstream_write_u64(YBITSTREAM* bs, u64 value) { (void)value; return bs_stub_fail(bs); }
b8 ybitstream_read_u64(YBITSTREAM* bs, u64* out_value) { if (out_value) *out_value = 0; return bs_stub_fail(bs); }
b8 ybitstream_write_i8(YBITSTREAM* bs, i8 value) { (void)value; return bs_stub_fail(bs); }
b8 ybitstream_read_i8(YBITSTREAM* bs, i8* out_value) { if (out_value) *out_value = 0; return bs_stub_fail(bs); }
b8 ybitstream_write_i16(YBITSTREAM* bs, i16 value) { (void)value; return bs_stub_fail(bs); }
b8 ybitstream_read_i16(YBITSTREAM* bs, i16* out_value) { if (out_value) *out_value = 0; return bs_stub_fail(bs); }
b8 ybitstream_write_i32(YBITSTREAM* bs, i32 value) { (void)value; return bs_stub_fail(bs); }
b8 ybitstream_read_i32(YBITSTREAM* bs, i32* out_value) { if (out_value) *out_value = 0; return bs_stub_fail(bs); }
b8 ybitstream_write_i64(YBITSTREAM* bs, i64 value) { (void)value; return bs_stub_fail(bs); }
b8 ybitstream_read_i64(YBITSTREAM* bs, i64* out_value) { if (out_value) *out_value = 0; return bs_stub_fail(bs); }
b8 ybitstream_write_f32(YBITSTREAM* bs, f32 value) { (void)value; return bs_stub_fail(bs); }
b8 ybitstream_read_f32(YBITSTREAM* bs, f32* out_value) { if (out_value) *out_value = 0.0f; return bs_stub_fail(bs); }
b8 ybitstream_write_f64(YBITSTREAM* bs, f64 value) { (void)value; return bs_stub_fail(bs); }
b8 ybitstream_read_f64(YBITSTREAM* bs, f64* out_value) { if (out_value) *out_value = 0.0; return bs_stub_fail(bs); }
b8 ybitstream_write_bytes(YBITSTREAM* bs, const void* src, u32 size) { (void)src; (void)size; return bs_stub_fail(bs); }
b8 ybitstream_read_bytes(YBITSTREAM* bs, void* dst, u32 size) { (void)dst; (void)size; return bs_stub_fail(bs); }
b8 ybitstream_write_string(YBITSTREAM* bs, const char* str) { (void)str; return bs_stub_fail(bs); }
b8 ybitstream_read_string(YBITSTREAM* bs, char* out_buf, u32 out_capacity, u32* out_len) {
    if (out_buf && out_capacity > 0) out_buf[0] = '\0';
    if (out_len) *out_len = 0;
    return bs_stub_fail(bs);
}
b8 ybitstream_write_dirty_mask(YBITSTREAM* bs, u64 mask, u32 field_count) { (void)mask; (void)field_count; return bs_stub_fail(bs); }
b8 ybitstream_read_dirty_mask(YBITSTREAM* bs, u32 field_count, u64* out_mask) { (void)field_count; if (out_mask) *out_mask = 0; return bs_stub_fail(bs); }
b8 ybitstream_write_varuint32(YBITSTREAM* bs, u32 value) { (void)value; return bs_stub_fail(bs); }
b8 ybitstream_read_varuint32(YBITSTREAM* bs, u32* out_value) { if (out_value) *out_value = 0; return bs_stub_fail(bs); }
b8 ybitstream_write_varuint64(YBITSTREAM* bs, u64 value) { (void)value; return bs_stub_fail(bs); }
b8 ybitstream_read_varuint64(YBITSTREAM* bs, u64* out_value) { if (out_value) *out_value = 0; return bs_stub_fail(bs); }
b8 ybitstream_write_varint32(YBITSTREAM* bs, i32 value) { (void)value; return bs_stub_fail(bs); }
b8 ybitstream_read_varint32(YBITSTREAM* bs, i32* out_value) { if (out_value) *out_value = 0; return bs_stub_fail(bs); }
b8 ybitstream_write_varint64(YBITSTREAM* bs, i64 value) { (void)value; return bs_stub_fail(bs); }
b8 ybitstream_read_varint64(YBITSTREAM* bs, i64* out_value) { if (out_value) *out_value = 0; return bs_stub_fail(bs); }
b8 ybitstream_write_float_quantized(YBITSTREAM* bs, f32 value, f32 min_val, f32 max_val, u32 bits) {
    (void)value; (void)min_val; (void)max_val; (void)bits;
    return bs_stub_fail(bs);
}
b8 ybitstream_read_float_quantized(YBITSTREAM* bs, f32 min_val, f32 max_val, u32 bits, f32* out_value) {
    (void)min_val; (void)max_val; (void)bits;
    if (out_value) *out_value = 0.0f;
    return bs_stub_fail(bs);
}
b8 ybitstream_write_vec3_quantized(YBITSTREAM* bs, Vector3 v, Vector3 min_val, Vector3 max_val, u32 bits_per_axis) {
    (void)v; (void)min_val; (void)max_val; (void)bits_per_axis;
    return bs_stub_fail(bs);
}
b8 ybitstream_read_vec3_quantized(YBITSTREAM* bs, Vector3 min_val, Vector3 max_val, u32 bits_per_axis, Vector3* out_v) {
    (void)min_val; (void)max_val; (void)bits_per_axis;
    if (out_v) *out_v = (Vector3){0};
    return bs_stub_fail(bs);
}
b8 ybitstream_write_quat_smallest_three(YBITSTREAM* bs, Quaternion q, u32 bits_per_component) {
    (void)q; (void)bits_per_component;
    return bs_stub_fail(bs);
}
b8 ybitstream_read_quat_smallest_three(YBITSTREAM* bs, u32 bits_per_component, Quaternion* out_q) {
    (void)bits_per_component;
    if (out_q) *out_q = (Quaternion){0, 0, 0, 1};
    return bs_stub_fail(bs);
}
b8 ybitstream_write_unit_vec3_oct(YBITSTREAM* bs, Vector3 v, u32 bits_per_axis) {
    (void)v; (void)bits_per_axis;
    return bs_stub_fail(bs);
}
b8 ybitstream_read_unit_vec3_oct(YBITSTREAM* bs, u32 bits_per_axis, Vector3* out_v) {
    (void)bits_per_axis;
    if (out_v) *out_v = (Vector3){0, 0, 1};
    return bs_stub_fail(bs);
}

#else  // !YNET_DISABLED

#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

static b8 bs_fail(YBITSTREAM* bs) {
    if (bs) bs->error = true;
    return false;
}

b8 ybitstream_writer_init(YBITSTREAM* bs, void* buffer, u32 capacity_bytes) {
    if (!bs) return false;
    *bs = (YBITSTREAM){0};
    if ((!buffer && capacity_bytes > 0) || capacity_bytes > (UINT32_MAX / 8U)) {
        bs->error = true;
        return false;
    }
    bs->data = (u8*)buffer;
    bs->read_data = (const u8*)buffer;
    bs->capacity_bytes = capacity_bytes;
    bs->capacity_bits = capacity_bytes * 8U;
    bs->is_writer = true;
    return true;
}

b8 ybitstream_reader_init(YBITSTREAM* bs, const void* buffer, u32 size_bytes) {
    if (!bs) return false;
    *bs = (YBITSTREAM){0};
    if ((!buffer && size_bytes > 0) || size_bytes > (UINT32_MAX / 8U)) {
        bs->error = true;
        return false;
    }
    bs->read_data = (const u8*)buffer;
    bs->capacity_bytes = size_bytes;
    bs->capacity_bits = size_bytes * 8U;
    bs->is_writer = false;
    return true;
}

b8 ybitstream_reader_init_bits(YBITSTREAM* bs, const void* buffer, u32 size_bits) {
    if (!bs) return false;
    *bs = (YBITSTREAM){0};
    if (!buffer && size_bits > 0) {
        bs->error = true;
        return false;
    }
    u32 bytes = (size_bits / 8U) + ((size_bits & 7U) ? 1U : 0U);
    bs->read_data = (const u8*)buffer;
    bs->capacity_bytes = bytes;
    bs->capacity_bits = size_bits;
    bs->is_writer = false;
    return true;
}

b8 ybitstream_has_error(const YBITSTREAM* bs) {
    return !bs || bs->error;
}

u32 ybitstream_bits_used(const YBITSTREAM* bs) {
    return bs ? bs->bit_pos : 0;
}

u32 ybitstream_bytes_used(const YBITSTREAM* bs) {
    if (!bs) return 0;
    return (bs->bit_pos / 8U) + ((bs->bit_pos & 7U) ? 1U : 0U);
}

u32 ybitstream_bits_remaining(const YBITSTREAM* bs) {
    if (!bs || bs->error || bs->bit_pos >= bs->capacity_bits) return 0;
    return bs->capacity_bits - bs->bit_pos;
}

b8 ybitstream_align_byte(YBITSTREAM* bs) {
    if (!bs || bs->error) return false;
    u32 rem = bs->bit_pos & 7U;
    if (rem == 0) return true;
    u32 pad = 8U - rem;
    if (pad > bs->capacity_bits - bs->bit_pos) {
        return bs_fail(bs);
    }
    // Unused trailing bits in the current byte are already zeroed by write_bits.
    bs->bit_pos += pad;
    return true;
}

b8 ybitstream_write_bits(YBITSTREAM* bs, u64 value, u32 num_bits) {
    if (!bs || bs->error || !bs->is_writer) return bs_fail(bs);
    if (num_bits == 0 || num_bits > 64U) return bs_fail(bs);
    if (num_bits > bs->capacity_bits - bs->bit_pos) return bs_fail(bs);

    u64 mask = (num_bits == 64U) ? ~0ULL : ((1ULL << num_bits) - 1ULL);
    u64 v = value & mask;
    u32 bits_left = num_bits;

    while (bits_left > 0) {
        u32 byte_idx = bs->bit_pos >> 3;
        u32 bit_off = bs->bit_pos & 7U;
        if (bit_off == 0) {
            bs->data[byte_idx] = 0;
        }
        u32 space = 8U - bit_off;
        u32 take = bits_left < space ? bits_left : space;
        u32 chunk_mask = (1U << take) - 1U;
        bs->data[byte_idx] |= (u8)((v & (u64)chunk_mask) << bit_off);
        v >>= take;
        bs->bit_pos += take;
        bits_left -= take;
    }
    return true;
}

b8 ybitstream_read_bits(YBITSTREAM* bs, u32 num_bits, u64* out_value) {
    if (out_value) *out_value = 0;
    if (!bs || bs->error || bs->is_writer || !out_value) return bs_fail(bs);
    if (num_bits == 0 || num_bits > 64U) return bs_fail(bs);
    if (num_bits > bs->capacity_bits - bs->bit_pos) return bs_fail(bs);

    u64 result = 0;
    u32 shift = 0;
    u32 bits_left = num_bits;

    while (bits_left > 0) {
        u32 byte_idx = bs->bit_pos >> 3;
        u32 bit_off = bs->bit_pos & 7U;
        u32 avail = 8U - bit_off;
        u32 take = bits_left < avail ? bits_left : avail;
        u32 chunk_mask = (1U << take) - 1U;
        u64 chunk = (u64)((bs->read_data[byte_idx] >> bit_off) & chunk_mask);
        result |= (chunk << shift);
        shift += take;
        bs->bit_pos += take;
        bits_left -= take;
    }

    *out_value = result;
    return true;
}

b8 ybitstream_write_bool(YBITSTREAM* bs, b8 value) {
    return ybitstream_write_bits(bs, value ? 1ULL : 0ULL, 1U);
}

b8 ybitstream_read_bool(YBITSTREAM* bs, b8* out_value) {
    if (out_value) *out_value = false;
    u64 v = 0;
    if (!ybitstream_read_bits(bs, 1U, &v)) return false;
    if (out_value) *out_value = (v != 0);
    return true;
}

b8 ybitstream_write_u8(YBITSTREAM* bs, u8 value) { return ybitstream_write_bits(bs, (u64)value, 8U); }
b8 ybitstream_write_u16(YBITSTREAM* bs, u16 value) { return ybitstream_write_bits(bs, (u64)value, 16U); }
b8 ybitstream_write_u32(YBITSTREAM* bs, u32 value) { return ybitstream_write_bits(bs, (u64)value, 32U); }
b8 ybitstream_write_u64(YBITSTREAM* bs, u64 value) { return ybitstream_write_bits(bs, value, 64U); }

b8 ybitstream_read_u8(YBITSTREAM* bs, u8* out_value) {
    if (out_value) *out_value = 0;
    u64 v = 0;
    if (!ybitstream_read_bits(bs, 8U, &v) || !out_value) return bs_fail(bs);
    *out_value = (u8)v;
    return true;
}

b8 ybitstream_read_u16(YBITSTREAM* bs, u16* out_value) {
    if (out_value) *out_value = 0;
    u64 v = 0;
    if (!ybitstream_read_bits(bs, 16U, &v) || !out_value) return bs_fail(bs);
    *out_value = (u16)v;
    return true;
}

b8 ybitstream_read_u32(YBITSTREAM* bs, u32* out_value) {
    if (out_value) *out_value = 0;
    u64 v = 0;
    if (!ybitstream_read_bits(bs, 32U, &v) || !out_value) return bs_fail(bs);
    *out_value = (u32)v;
    return true;
}

b8 ybitstream_read_u64(YBITSTREAM* bs, u64* out_value) {
    return ybitstream_read_bits(bs, 64U, out_value);
}

b8 ybitstream_write_i8(YBITSTREAM* bs, i8 value) { return ybitstream_write_u8(bs, (u8)value); }
b8 ybitstream_write_i16(YBITSTREAM* bs, i16 value) { return ybitstream_write_u16(bs, (u16)value); }
b8 ybitstream_write_i32(YBITSTREAM* bs, i32 value) { return ybitstream_write_u32(bs, (u32)value); }
b8 ybitstream_write_i64(YBITSTREAM* bs, i64 value) { return ybitstream_write_u64(bs, (u64)value); }

b8 ybitstream_read_i8(YBITSTREAM* bs, i8* out_value) {
    u8 v = 0;
    if (!ybitstream_read_u8(bs, &v) || !out_value) return false;
    *out_value = (i8)v;
    return true;
}

b8 ybitstream_read_i16(YBITSTREAM* bs, i16* out_value) {
    u16 v = 0;
    if (!ybitstream_read_u16(bs, &v) || !out_value) return false;
    *out_value = (i16)v;
    return true;
}

b8 ybitstream_read_i32(YBITSTREAM* bs, i32* out_value) {
    u32 v = 0;
    if (!ybitstream_read_u32(bs, &v) || !out_value) return false;
    *out_value = (i32)v;
    return true;
}

b8 ybitstream_read_i64(YBITSTREAM* bs, i64* out_value) {
    u64 v = 0;
    if (!ybitstream_read_u64(bs, &v) || !out_value) return false;
    *out_value = (i64)v;
    return true;
}

b8 ybitstream_write_f32(YBITSTREAM* bs, f32 value) {
    u32 bits = 0;
    memcpy(&bits, &value, sizeof(bits));
    return ybitstream_write_u32(bs, bits);
}

b8 ybitstream_read_f32(YBITSTREAM* bs, f32* out_value) {
    if (out_value) *out_value = 0.0f;
    u32 bits = 0;
    if (!ybitstream_read_u32(bs, &bits) || !out_value) return false;
    memcpy(out_value, &bits, sizeof(*out_value));
    return true;
}

b8 ybitstream_write_f64(YBITSTREAM* bs, f64 value) {
    u64 bits = 0;
    memcpy(&bits, &value, sizeof(bits));
    return ybitstream_write_u64(bs, bits);
}

b8 ybitstream_read_f64(YBITSTREAM* bs, f64* out_value) {
    if (out_value) *out_value = 0.0;
    u64 bits = 0;
    if (!ybitstream_read_u64(bs, &bits) || !out_value) return false;
    memcpy(out_value, &bits, sizeof(*out_value));
    return true;
}

b8 ybitstream_write_bytes(YBITSTREAM* bs, const void* src, u32 size) {
    if (!bs || bs->error || !bs->is_writer) return bs_fail(bs);
    if (size == 0) return true;
    if (!src) return bs_fail(bs);
    u32 rem_bits = bs->capacity_bits - bs->bit_pos;
    if (size > rem_bits / 8U) return bs_fail(bs);

    if ((bs->bit_pos & 7U) == 0) {
        memcpy(bs->data + (bs->bit_pos >> 3), src, (size_t)size);
        bs->bit_pos += size * 8U;
        return true;
    }

    const u8* bytes = (const u8*)src;
    for (u32 i = 0; i < size; ++i) {
        if (!ybitstream_write_bits(bs, (u64)bytes[i], 8U)) return false;
    }
    return true;
}

b8 ybitstream_read_bytes(YBITSTREAM* bs, void* dst, u32 size) {
    if (!bs || bs->error || bs->is_writer) return bs_fail(bs);
    if (size == 0) return true;
    if (!dst) return bs_fail(bs);
    u32 rem_bits = bs->capacity_bits - bs->bit_pos;
    if (size > rem_bits / 8U) return bs_fail(bs);

    if ((bs->bit_pos & 7U) == 0) {
        memcpy(dst, bs->read_data + (bs->bit_pos >> 3), (size_t)size);
        bs->bit_pos += size * 8U;
        return true;
    }

    u8* bytes = (u8*)dst;
    for (u32 i = 0; i < size; ++i) {
        u64 v = 0;
        if (!ybitstream_read_bits(bs, 8U, &v)) return false;
        bytes[i] = (u8)v;
    }
    return true;
}

b8 ybitstream_write_dirty_mask(YBITSTREAM* bs, u64 mask, u32 field_count) {
    if (field_count == 0 || field_count > 64U) return bs_fail(bs);
    return ybitstream_write_bits(bs, mask, field_count);
}

b8 ybitstream_read_dirty_mask(YBITSTREAM* bs, u32 field_count, u64* out_mask) {
    if (out_mask) *out_mask = 0;
    if (field_count == 0 || field_count > 64U) return bs_fail(bs);
    return ybitstream_read_bits(bs, field_count, out_mask);
}

// ---------------------------------------------------------------------------
// LEB128 varints & zig-zag signed varints
// ---------------------------------------------------------------------------

b8 ybitstream_write_varuint32(YBITSTREAM* bs, u32 value) {
    if (!bs || bs->error || !bs->is_writer) return bs_fail(bs);
    do {
        u8 byte = (u8)(value & 0x7FU);
        value >>= 7;
        if (value != 0) byte |= 0x80U;
        if (!ybitstream_write_u8(bs, byte)) return false;
    } while (value != 0);
    return true;
}

b8 ybitstream_read_varuint32(YBITSTREAM* bs, u32* out_value) {
    if (out_value) *out_value = 0;
    if (!bs || bs->error || bs->is_writer || !out_value) return bs_fail(bs);
    u32 result = 0;
    u32 shift = 0;
    for (u32 i = 0; i < 5U; ++i) {
        u8 byte = 0;
        if (!ybitstream_read_u8(bs, &byte)) return false;
        if (i == 4U && (byte & 0xF0U) != 0) {
            return bs_fail(bs);  // Overflows u32 or has illegal continuation bit.
        }
        result |= ((u32)(byte & 0x7FU) << shift);
        if ((byte & 0x80U) == 0) {
            *out_value = result;
            return true;
        }
        shift += 7U;
    }
    return bs_fail(bs);
}

b8 ybitstream_write_varuint64(YBITSTREAM* bs, u64 value) {
    if (!bs || bs->error || !bs->is_writer) return bs_fail(bs);
    do {
        u8 byte = (u8)(value & 0x7FU);
        value >>= 7;
        if (value != 0) byte |= 0x80U;
        if (!ybitstream_write_u8(bs, byte)) return false;
    } while (value != 0);
    return true;
}

b8 ybitstream_read_varuint64(YBITSTREAM* bs, u64* out_value) {
    if (out_value) *out_value = 0;
    if (!bs || bs->error || bs->is_writer || !out_value) return bs_fail(bs);
    u64 result = 0;
    u32 shift = 0;
    for (u32 i = 0; i < 10U; ++i) {
        u8 byte = 0;
        if (!ybitstream_read_u8(bs, &byte)) return false;
        if (i == 9U && byte > 0x01U) {
            return bs_fail(bs);  // Overflows u64 or has illegal continuation bit.
        }
        result |= ((u64)(byte & 0x7FU) << shift);
        if ((byte & 0x80U) == 0) {
            *out_value = result;
            return true;
        }
        shift += 7U;
    }
    return bs_fail(bs);
}

b8 ybitstream_write_varint32(YBITSTREAM* bs, i32 value) {
    u32 u = (u32)value;
    u32 zigzag = (u << 1) ^ (0U - (u >> 31));
    return ybitstream_write_varuint32(bs, zigzag);
}

b8 ybitstream_read_varint32(YBITSTREAM* bs, i32* out_value) {
    if (out_value) *out_value = 0;
    u32 zigzag = 0;
    if (!ybitstream_read_varuint32(bs, &zigzag) || !out_value) return false;
    u32 u = (zigzag >> 1) ^ (0U - (zigzag & 1U));
    *out_value = (i32)u;
    return true;
}

b8 ybitstream_write_varint64(YBITSTREAM* bs, i64 value) {
    u64 u = (u64)value;
    u64 zigzag = (u << 1) ^ (0ULL - (u >> 63));
    return ybitstream_write_varuint64(bs, zigzag);
}

b8 ybitstream_read_varint64(YBITSTREAM* bs, i64* out_value) {
    if (out_value) *out_value = 0;
    u64 zigzag = 0;
    if (!ybitstream_read_varuint64(bs, &zigzag) || !out_value) return false;
    u64 u = (zigzag >> 1) ^ (0ULL - (zigzag & 1ULL));
    *out_value = (i64)u;
    return true;
}

b8 ybitstream_write_string(YBITSTREAM* bs, const char* str) {
    if (!bs || bs->error || !bs->is_writer || !str) return bs_fail(bs);
    size_t slen = strlen(str);
    if (slen > (size_t)UINT32_MAX) return bs_fail(bs);
    u32 len = (u32)slen;
    if (!ybitstream_write_varuint32(bs, len)) return false;
    return ybitstream_write_bytes(bs, str, len);
}

b8 ybitstream_read_string(YBITSTREAM* bs, char* out_buf, u32 out_capacity, u32* out_len) {
    if (out_buf && out_capacity > 0) out_buf[0] = '\0';
    if (out_len) *out_len = 0;
    if (!bs || bs->error || bs->is_writer || !out_buf || out_capacity == 0) return bs_fail(bs);

    u32 len = 0;
    if (!ybitstream_read_varuint32(bs, &len)) return false;
    if (len >= out_capacity) return bs_fail(bs);
    if (len > ybitstream_bits_remaining(bs) / 8U) return bs_fail(bs);
    if (!ybitstream_read_bytes(bs, out_buf, len)) return false;
    out_buf[len] = '\0';
    if (out_len) *out_len = len;
    return true;
}

// ---------------------------------------------------------------------------
// Quantization: bounded float, vec3, smallest-three quaternion, octahedral vec3
// ---------------------------------------------------------------------------

static b8 validate_float_range(f32 min_val, f32 max_val, u32 bits) {
    return bits >= 1U && bits <= 32U && isfinite(min_val) && isfinite(max_val) && max_val > min_val;
}

b8 ybitstream_write_float_quantized(YBITSTREAM* bs, f32 value, f32 min_val, f32 max_val, u32 bits) {
    if (!validate_float_range(min_val, max_val, bits)) return bs_fail(bs);
    f64 v = isfinite(value) ? (f64)value : (isnan(value) ? (f64)min_val : (value < 0.0f ? (f64)min_val : (f64)max_val));
    f64 fmin = (f64)min_val;
    f64 fmax = (f64)max_val;
    if (v < fmin) v = fmin;
    if (v > fmax) v = fmax;
    u64 max_q = (bits == 32U) ? 0xFFFFFFFFULL : ((1ULL << bits) - 1ULL);
    f64 norm = (v - fmin) / (fmax - fmin);
    f64 scaled = norm * (f64)max_q + 0.5;
    if (scaled < 0.0) scaled = 0.0;
    if (scaled > (f64)max_q) scaled = (f64)max_q;
    u64 q = (u64)scaled;
    return ybitstream_write_bits(bs, q, bits);
}

b8 ybitstream_read_float_quantized(YBITSTREAM* bs, f32 min_val, f32 max_val, u32 bits, f32* out_value) {
    if (out_value) *out_value = min_val;
    if (!out_value || !validate_float_range(min_val, max_val, bits)) return bs_fail(bs);
    u64 q = 0;
    if (!ybitstream_read_bits(bs, bits, &q)) return false;
    u64 max_q = (bits == 32U) ? 0xFFFFFFFFULL : ((1ULL << bits) - 1ULL);
    f64 fmin = (f64)min_val;
    f64 fmax = (f64)max_val;
    f64 norm = (f64)q / (f64)max_q;
    *out_value = (f32)(fmin + norm * (fmax - fmin));
    return true;
}

b8 ybitstream_write_vec3_quantized(YBITSTREAM* bs, Vector3 v, Vector3 min_val, Vector3 max_val, u32 bits_per_axis) {
    return ybitstream_write_float_quantized(bs, v.x, min_val.x, max_val.x, bits_per_axis) &&
           ybitstream_write_float_quantized(bs, v.y, min_val.y, max_val.y, bits_per_axis) &&
           ybitstream_write_float_quantized(bs, v.z, min_val.z, max_val.z, bits_per_axis);
}

b8 ybitstream_read_vec3_quantized(YBITSTREAM* bs, Vector3 min_val, Vector3 max_val, u32 bits_per_axis, Vector3* out_v) {
    if (out_v) *out_v = min_val;
    if (!out_v) return bs_fail(bs);
    return ybitstream_read_float_quantized(bs, min_val.x, max_val.x, bits_per_axis, &out_v->x) &&
           ybitstream_read_float_quantized(bs, min_val.y, max_val.y, bits_per_axis, &out_v->y) &&
           ybitstream_read_float_quantized(bs, min_val.z, max_val.z, bits_per_axis, &out_v->z);
}

#define QUAT_SMALLEST_RANGE 0.70710678118654752440  // 1 / sqrt(2)

b8 ybitstream_write_quat_smallest_three(YBITSTREAM* bs, Quaternion q, u32 bits_per_component) {
    if (bits_per_component < 7U || bits_per_component > 16U) return bs_fail(bs);

    f64 c[4] = {(f64)q.x, (f64)q.y, (f64)q.z, (f64)q.w};
    f64 len_sq = c[0] * c[0] + c[1] * c[1] + c[2] * c[2] + c[3] * c[3];
    if (!isfinite(len_sq) || len_sq < 1e-12) {
        c[0] = 0.0;
        c[1] = 0.0;
        c[2] = 0.0;
        c[3] = 1.0;
    } else {
        f64 inv_len = 1.0 / sqrt(len_sq);
        for (u32 i = 0; i < 4U; ++i) c[i] *= inv_len;
    }

    u32 largest = 0;
    f64 largest_abs = fabs(c[0]);
    for (u32 i = 1U; i < 4U; ++i) {
        f64 a = fabs(c[i]);
        if (a > largest_abs) {
            largest_abs = a;
            largest = i;
        }
    }

    // Ensure dropped largest component is non-negative (q and -q represent the same rotation).
    if (c[largest] < 0.0) {
        for (u32 i = 0; i < 4U; ++i) c[i] = -c[i];
    }

    if (!ybitstream_write_bits(bs, (u64)largest, 2U)) return false;

    u64 max_q = (1ULL << bits_per_component) - 1ULL;
    for (u32 i = 0; i < 4U; ++i) {
        if (i == largest) continue;
        f64 norm = (c[i] + QUAT_SMALLEST_RANGE) / (2.0 * QUAT_SMALLEST_RANGE);
        if (norm < 0.0) norm = 0.0;
        if (norm > 1.0) norm = 1.0;
        u64 quantized = (u64)(norm * (f64)max_q + 0.5);
        if (quantized > max_q) quantized = max_q;
        if (!ybitstream_write_bits(bs, quantized, bits_per_component)) return false;
    }
    return true;
}

b8 ybitstream_read_quat_smallest_three(YBITSTREAM* bs, u32 bits_per_component, Quaternion* out_q) {
    if (out_q) *out_q = (Quaternion){0.0f, 0.0f, 0.0f, 1.0f};
    if (!out_q || bits_per_component < 7U || bits_per_component > 16U) return bs_fail(bs);

    u64 largest_u64 = 0;
    if (!ybitstream_read_bits(bs, 2U, &largest_u64)) return false;
    u32 largest = (u32)largest_u64;

    f64 c[4] = {0.0, 0.0, 0.0, 0.0};
    f64 sum_sq = 0.0;
    u64 max_q = (1ULL << bits_per_component) - 1ULL;

    for (u32 i = 0; i < 4U; ++i) {
        if (i == largest) continue;
        u64 quantized = 0;
        if (!ybitstream_read_bits(bs, bits_per_component, &quantized)) return false;
        f64 norm = (f64)quantized / (f64)max_q;
        c[i] = norm * (2.0 * QUAT_SMALLEST_RANGE) - QUAT_SMALLEST_RANGE;
        sum_sq += c[i] * c[i];
    }

    f64 rem = 1.0 - sum_sq;
    c[largest] = (rem > 0.0) ? sqrt(rem) : 0.0;

    f64 len_sq = c[0] * c[0] + c[1] * c[1] + c[2] * c[2] + c[3] * c[3];
    if (!isfinite(len_sq) || len_sq < 1e-12) {
        *out_q = (Quaternion){0.0f, 0.0f, 0.0f, 1.0f};
    } else {
        f64 inv_len = 1.0 / sqrt(len_sq);
        out_q->x = (f32)(c[0] * inv_len);
        out_q->y = (f32)(c[1] * inv_len);
        out_q->z = (f32)(c[2] * inv_len);
        out_q->w = (f32)(c[3] * inv_len);
    }
    return true;
}

static f64 sign_not_zero(f64 v) {
    return (v >= 0.0) ? 1.0 : -1.0;
}

b8 ybitstream_write_unit_vec3_oct(YBITSTREAM* bs, Vector3 v, u32 bits_per_axis) {
    if (bits_per_axis < 4U || bits_per_axis > 16U) return bs_fail(bs);

    f64 x = (f64)v.x;
    f64 y = (f64)v.y;
    f64 z = (f64)v.z;
    f64 len_sq = x * x + y * y + z * z;
    if (!isfinite(len_sq) || len_sq < 1e-12) {
        x = 0.0;
        y = 0.0;
        z = 1.0;
    } else {
        f64 inv_len = 1.0 / sqrt(len_sq);
        x *= inv_len;
        y *= inv_len;
        z *= inv_len;
    }

    f64 l1 = fabs(x) + fabs(y) + fabs(z);
    f64 ox = x / l1;
    f64 oy = y / l1;
    if (z < 0.0) {
        f64 old_ox = ox;
        f64 old_oy = oy;
        ox = (1.0 - fabs(old_oy)) * sign_not_zero(old_ox);
        oy = (1.0 - fabs(old_ox)) * sign_not_zero(old_oy);
    }

    // Map [-1, 1] -> [0, max_q].
    u64 max_q = (1ULL << bits_per_axis) - 1ULL;
    f64 nx = (ox * 0.5) + 0.5;
    f64 ny = (oy * 0.5) + 0.5;
    if (nx < 0.0) nx = 0.0;
    if (nx > 1.0) nx = 1.0;
    if (ny < 0.0) ny = 0.0;
    if (ny > 1.0) ny = 1.0;
    u64 qx = (u64)(nx * (f64)max_q + 0.5);
    u64 qy = (u64)(ny * (f64)max_q + 0.5);
    if (qx > max_q) qx = max_q;
    if (qy > max_q) qy = max_q;
    return ybitstream_write_bits(bs, qx, bits_per_axis) &&
           ybitstream_write_bits(bs, qy, bits_per_axis);
}

b8 ybitstream_read_unit_vec3_oct(YBITSTREAM* bs, u32 bits_per_axis, Vector3* out_v) {
    if (out_v) *out_v = (Vector3){0.0f, 0.0f, 1.0f};
    if (!out_v || bits_per_axis < 4U || bits_per_axis > 16U) return bs_fail(bs);

    u64 qx = 0;
    u64 qy = 0;
    if (!ybitstream_read_bits(bs, bits_per_axis, &qx) || !ybitstream_read_bits(bs, bits_per_axis, &qy)) {
        return false;
    }

    u64 max_q = (1ULL << bits_per_axis) - 1ULL;
    f64 ox = ((f64)qx / (f64)max_q) * 2.0 - 1.0;
    f64 oy = ((f64)qy / (f64)max_q) * 2.0 - 1.0;
    f64 z = 1.0 - fabs(ox) - fabs(oy);
    f64 x = ox;
    f64 y = oy;
    if (z < 0.0) {
        f64 old_x = x;
        f64 old_y = y;
        x = (1.0 - fabs(old_y)) * sign_not_zero(old_x);
        y = (1.0 - fabs(old_x)) * sign_not_zero(old_y);
    }

    f64 len_sq = x * x + y * y + z * z;
    if (!isfinite(len_sq) || len_sq < 1e-12) {
        *out_v = (Vector3){0.0f, 0.0f, 1.0f};
    } else {
        f64 inv_len = 1.0 / sqrt(len_sq);
        out_v->x = (f32)(x * inv_len);
        out_v->y = (f32)(y * inv_len);
        out_v->z = (f32)(z * inv_len);
    }
    return true;
}

#endif  // !YNET_DISABLED
