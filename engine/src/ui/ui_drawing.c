#include "ui_drawing.h"

#include "core/ymemory.h"

#include <stdint.h>

static const UI_DRAW_DATA nothing = {0};

static u64 vertex_size_get(const UI_DRAW_DATA* data) {
    return data->format == UI_VERTEX_FORMAT_BOX ? sizeof(UI_VERTEX) : sizeof(UI_MESH_VERTEX);
}

static u64 hash_mix(u64 hash, u64 value) {
    hash = (hash ^ value) * 0x9E3779B97F4A7C15ull;
    return hash ^ (hash >> 29);
}

static u64 hash_bytes(u64 hash, const void* data, u64 size) {
    const u8* bytes = data;
    for (; size >= 8; size -= 8, bytes += 8) {
        u64 word;
        ycopy_memory(&word, bytes, 8);
        hash = hash_mix(hash, word);
    }
    u64 rest = 0;
    if (size) ycopy_memory(&rest, bytes, size);
    return hash_mix(hash, rest);
}

u64 ui_drawing_hash(const UI_DRAW_DATA* data) {
    if (!data) data = &nothing;
    u64 hash = hash_mix(data->vertex_count, data->command_count);
    hash = hash_bytes(hash, data->vertices, vertex_size_get(data) * data->vertex_count);
    if (data->indices) hash = hash_bytes(hash, data->indices, sizeof(u32) * (u64)data->index_count);
    for (u32 i = 0; i < data->command_count; ++i) {  // one by one: they have unused bytes
        const UI_DRAW_COMMAND* command = &data->commands[i];
        hash = hash_mix(hash, (u64)(uintptr_t)command->texture);
        hash = hash_bytes(hash, &command->scissor, sizeof(UI_RECT));
        hash = hash_mix(hash, ((u64)command->vertex_offset << 32) | command->first_index);
        hash = hash_mix(hash, command->index_count);
    }
    return hash;
}

b8 ui_drawing_copy(const UI_HOST_API* api, UI_DRAWING* drawing, const UI_DRAW_DATA* data) {
    if (!data) data = &nothing;
    const u64 vertex_size = vertex_size_get(data);
    const u64 vertex_bytes = (vertex_size * data->vertex_count + 15) & ~(u64)15;
    const u64 index_bytes = data->indices ? (sizeof(u32) * (u64)data->index_count + 15) & ~(u64)15 : 0;
    const u64 size = vertex_bytes + index_bytes + sizeof(UI_DRAW_COMMAND) * data->command_count + 16;
    if (size > drawing->capacity) {
        ui_drawing_free(api, drawing);
        drawing->memory = api->allocate(size + size / 4);
        if (!drawing->memory) return false;
        drawing->capacity = size + size / 4;
    }
    u8* memory = drawing->memory;
    drawing->data = *data;
    if (data->vertex_count) ycopy_memory(memory, data->vertices, vertex_size * data->vertex_count);
    drawing->data.vertices = memory;
    if (data->indices) {
        ycopy_memory(memory + vertex_bytes, data->indices, sizeof(u32) * (u64)data->index_count);
        drawing->data.indices = (const u32*)(memory + vertex_bytes);
    }
    if (data->command_count) ycopy_memory(memory + vertex_bytes + index_bytes, data->commands, sizeof(UI_DRAW_COMMAND) * data->command_count);
    drawing->data.commands = (const UI_DRAW_COMMAND*)(memory + vertex_bytes + index_bytes);
    return true;
}

void ui_drawing_free(const UI_HOST_API* api, UI_DRAWING* drawing) {
    if (drawing->memory) api->free(drawing->memory);
    *drawing = (UI_DRAWING){0};
}
