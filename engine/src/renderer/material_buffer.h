#pragma once
#include "defines.h"

// The values of all materials. Multi-draw reads them from one storage buffer: material_buffer in shader.wgsl. Draws one by
// one get the part of their material as a uniform, which is faster on the Quest. A material has a place in it, and a
// draw only stores that. This is the CPU's copy. It knows what changed when, so that backends upload only that, also when
// they have a copy for every frame in flight.

/** @brief Places are multiples of this many bytes, one vec4u of the shader. */
#define MATERIAL_BUFFER_UNIT 16
#define MATERIAL_BUFFER_UNIT_COUNT (16 * 1024)
#define MATERIAL_BUFFER_SIZE (MATERIAL_BUFFER_UNIT_COUNT * MATERIAL_BUFFER_UNIT)

typedef struct RENDER_MATERIAL_BUFFER {
    u8 bytes[MATERIAL_BUFFER_SIZE];
    /** @brief When each unit last changed. */
    u64 revisions[MATERIAL_BUFFER_UNIT_COUNT];
    /** @brief The highest one. */
    u64 revision;
    /** @brief No unit from here on was ever used. */
    u32 end;
    b8 taken[MATERIAL_BUFFER_UNIT_COUNT];
} RENDER_MATERIAL_BUFFER;

/**
 * @brief Finds room for a material's data and fills it with zeros.
 * @param size In bytes.
 * @param out_place In units, not bytes.
 */
YAPI b8 material_buffer_acquire(RENDER_MATERIAL_BUFFER* buffer, u32 size, u32* out_place);
YAPI void material_buffer_release(RENDER_MATERIAL_BUFFER* buffer, u32 place, u32 size);

/** @brief Changes a part of a material's data. Costs nothing on the GPU if it is the same as before. */
YAPI void material_buffer_write(RENDER_MATERIAL_BUFFER* buffer, u32 place, u32 offset, const void* data, u32 size);

YINLINE const void* material_buffer_read(const RENDER_MATERIAL_BUFFER* buffer, u32 place) {
    return buffer->bytes + (u64)place * MATERIAL_BUFFER_UNIT;
}

/**
 * @brief Finds the next part that changed after a revision. For a loop over all of them, start with both at 0.
 *
 * @param offset In: where the last part began. Out: where this one begins, in bytes.
 * @param size In: the size of the last part. Out: that of this one.
 * @return False if there are no more.
 */
YAPI b8 material_buffer_next_change(const RENDER_MATERIAL_BUFFER* buffer, u64 revision, u64* offset, u64* size);
