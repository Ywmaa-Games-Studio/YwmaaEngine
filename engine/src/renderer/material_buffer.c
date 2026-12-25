#include "material_buffer.h"

#include "core/ymemory.h"

#include <string.h>

static u32 units_for(u32 size) {
    return (u32)(get_aligned(size, MATERIAL_BUFFER_UNIT) / MATERIAL_BUFFER_UNIT);
}

b8 material_buffer_acquire(RENDER_MATERIAL_BUFFER* buffer, u32 size, u32* out_place) {
    const u32 count = units_for(size);
    u32 free_count = 0;
    for (u32 i = 0; count > 0 && i < MATERIAL_BUFFER_UNIT_COUNT; ++i) {
        free_count = buffer->taken[i] ? 0 : free_count + 1;
        if (free_count < count) {
            continue;
        }
        // Changed even if it was zero before: what the GPU has there is unknown.
        ++buffer->revision;
        for (u32 unit = i + 1 - count; unit <= i; ++unit) {
            buffer->taken[unit] = true;
            buffer->revisions[unit] = buffer->revision;
        }
        *out_place = i + 1 - count;
        yzero_memory(buffer->bytes + (u64)*out_place * MATERIAL_BUFFER_UNIT, (u64)count * MATERIAL_BUFFER_UNIT);
        buffer->end = YMAX(buffer->end, i + 1);
        return true;
    }
    return false;
}

void material_buffer_release(RENDER_MATERIAL_BUFFER* buffer, u32 place, u32 size) {
    yzero_memory(buffer->taken + place, units_for(size) * sizeof(b8));
}

void material_buffer_write(RENDER_MATERIAL_BUFFER* buffer, u32 place, u32 offset, const void* data, u32 size) {
    const u64 start = (u64)place * MATERIAL_BUFFER_UNIT + offset;
    const u64 end = start + size;
    b8 changed = false;
    for (u64 at = start; at < end;) {
        const u64 unit = at / MATERIAL_BUFFER_UNIT;
        const u64 part = YMIN((unit + 1) * MATERIAL_BUFFER_UNIT, end) - at;
        const u8* source = (const u8*)data + (at - start);
        if (memcmp(buffer->bytes + at, source, part) != 0) {
            ycopy_memory(buffer->bytes + at, source, part);
            buffer->revisions[unit] = buffer->revision + 1;
            changed = true;
        }
        at += part;
    }
    buffer->revision += changed;
}

b8 material_buffer_next_change(const RENDER_MATERIAL_BUFFER* buffer, u64 revision, u64* offset, u64* size) {
    u64 first = (*offset + *size) / MATERIAL_BUFFER_UNIT;
    while (first < buffer->end && buffer->revisions[first] <= revision) {
        ++first;
    }
    u64 end = first;
    while (end < buffer->end && buffer->revisions[end] > revision) {
        ++end;
    }
    *offset = first * MATERIAL_BUFFER_UNIT;
    *size = (end - first) * MATERIAL_BUFFER_UNIT;
    return end > first;
}
