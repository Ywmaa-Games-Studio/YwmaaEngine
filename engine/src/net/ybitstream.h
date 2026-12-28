#pragma once

#include "defines.h"
#include "math/math_types.h"

#if defined(YPLATFORM_NONE) && !defined(YNET_DISABLED)
#define YNET_DISABLED 1
#endif

/**
 * @brief Endian-safe (always wire little-endian), bounds-checked, overflow-safe bitstream.
 *        Uses LSB-first bit ordering with a sticky error flag on truncated/malformed input.
 */
typedef struct YBITSTREAM {
    u8* data;
    const u8* read_data;
    u32 capacity_bytes;
    u32 capacity_bits;
    u32 bit_pos;
    b8 is_writer;
    b8 error;
} YBITSTREAM;

// Lifecycle & queries.
YAPI b8 ybitstream_writer_init(YBITSTREAM* bs, void* buffer, u32 capacity_bytes);
YAPI b8 ybitstream_reader_init(YBITSTREAM* bs, const void* buffer, u32 size_bytes);
YAPI b8 ybitstream_reader_init_bits(YBITSTREAM* bs, const void* buffer, u32 size_bits);
YAPI b8 ybitstream_has_error(const YBITSTREAM* bs);
YAPI u32 ybitstream_bits_used(const YBITSTREAM* bs);
YAPI u32 ybitstream_bytes_used(const YBITSTREAM* bs);
YAPI u32 ybitstream_bits_remaining(const YBITSTREAM* bs);
YAPI b8 ybitstream_align_byte(YBITSTREAM* bs);

// Bit-level & primitives (LSB-first, wire little-endian, zero unaligned UB).
YAPI b8 ybitstream_write_bits(YBITSTREAM* bs, u64 value, u32 num_bits);
YAPI b8 ybitstream_read_bits(YBITSTREAM* bs, u32 num_bits, u64* out_value);

YAPI b8 ybitstream_write_bool(YBITSTREAM* bs, b8 value);
YAPI b8 ybitstream_read_bool(YBITSTREAM* bs, b8* out_value);

YAPI b8 ybitstream_write_u8(YBITSTREAM* bs, u8 value);
YAPI b8 ybitstream_read_u8(YBITSTREAM* bs, u8* out_value);
YAPI b8 ybitstream_write_u16(YBITSTREAM* bs, u16 value);
YAPI b8 ybitstream_read_u16(YBITSTREAM* bs, u16* out_value);
YAPI b8 ybitstream_write_u32(YBITSTREAM* bs, u32 value);
YAPI b8 ybitstream_read_u32(YBITSTREAM* bs, u32* out_value);
YAPI b8 ybitstream_write_u64(YBITSTREAM* bs, u64 value);
YAPI b8 ybitstream_read_u64(YBITSTREAM* bs, u64* out_value);

YAPI b8 ybitstream_write_i8(YBITSTREAM* bs, i8 value);
YAPI b8 ybitstream_read_i8(YBITSTREAM* bs, i8* out_value);
YAPI b8 ybitstream_write_i16(YBITSTREAM* bs, i16 value);
YAPI b8 ybitstream_read_i16(YBITSTREAM* bs, i16* out_value);
YAPI b8 ybitstream_write_i32(YBITSTREAM* bs, i32 value);
YAPI b8 ybitstream_read_i32(YBITSTREAM* bs, i32* out_value);
YAPI b8 ybitstream_write_i64(YBITSTREAM* bs, i64 value);
YAPI b8 ybitstream_read_i64(YBITSTREAM* bs, i64* out_value);

YAPI b8 ybitstream_write_f32(YBITSTREAM* bs, f32 value);
YAPI b8 ybitstream_read_f32(YBITSTREAM* bs, f32* out_value);
YAPI b8 ybitstream_write_f64(YBITSTREAM* bs, f64 value);
YAPI b8 ybitstream_read_f64(YBITSTREAM* bs, f64* out_value);

YAPI b8 ybitstream_write_bytes(YBITSTREAM* bs, const void* src, u32 size);
YAPI b8 ybitstream_read_bytes(YBITSTREAM* bs, void* dst, u32 size);

YAPI b8 ybitstream_write_string(YBITSTREAM* bs, const char* str);
YAPI b8 ybitstream_read_string(YBITSTREAM* bs, char* out_buf, u32 out_capacity, u32* out_len);

YAPI b8 ybitstream_write_dirty_mask(YBITSTREAM* bs, u64 mask, u32 field_count);
YAPI b8 ybitstream_read_dirty_mask(YBITSTREAM* bs, u32 field_count, u64* out_mask);

// Varints & zig-zag signed varints (LEB128, strict overflow checks).
YAPI b8 ybitstream_write_varuint32(YBITSTREAM* bs, u32 value);
YAPI b8 ybitstream_read_varuint32(YBITSTREAM* bs, u32* out_value);
YAPI b8 ybitstream_write_varuint64(YBITSTREAM* bs, u64 value);
YAPI b8 ybitstream_read_varuint64(YBITSTREAM* bs, u64* out_value);
YAPI b8 ybitstream_write_varint32(YBITSTREAM* bs, i32 value);
YAPI b8 ybitstream_read_varint32(YBITSTREAM* bs, i32* out_value);
YAPI b8 ybitstream_write_varint64(YBITSTREAM* bs, i64 value);
YAPI b8 ybitstream_read_varint64(YBITSTREAM* bs, i64* out_value);

// Bounded float/vec3 quantization, smallest-three quaternion, and octahedral unit vector packing.
YAPI b8 ybitstream_write_float_quantized(YBITSTREAM* bs, f32 value, f32 min_val, f32 max_val, u32 bits);
YAPI b8 ybitstream_read_float_quantized(YBITSTREAM* bs, f32 min_val, f32 max_val, u32 bits, f32* out_value);

YAPI b8 ybitstream_write_vec3_quantized(YBITSTREAM* bs, Vector3 v, Vector3 min_val, Vector3 max_val, u32 bits_per_axis);
YAPI b8 ybitstream_read_vec3_quantized(YBITSTREAM* bs, Vector3 min_val, Vector3 max_val, u32 bits_per_axis, Vector3* out_v);

/** @brief Smallest-three quaternion packing (bits_per_component in [7, 16]; 9 => 29 bits, 10 => 32 bits). */
YAPI b8 ybitstream_write_quat_smallest_three(YBITSTREAM* bs, Quaternion q, u32 bits_per_component);
YAPI b8 ybitstream_read_quat_smallest_three(YBITSTREAM* bs, u32 bits_per_component, Quaternion* out_q);

/** @brief Unit-vector octahedral packing (bits_per_axis in [4, 16]; total bits = 2 * bits_per_axis). */
YAPI b8 ybitstream_write_unit_vec3_oct(YBITSTREAM* bs, Vector3 v, u32 bits_per_axis);
YAPI b8 ybitstream_read_unit_vec3_oct(YBITSTREAM* bs, u32 bits_per_axis, Vector3* out_v);
