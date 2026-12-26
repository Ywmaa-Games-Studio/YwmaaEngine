#include "asset_cooked.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "data_structures/darray.h"
#include "io/filesystem.h"

#include <stdio.h>
#include <string.h>

static const char* const target_names[ASSET_TARGET_COUNT] = {"pc", "android", "quest", "web", "headless"};

const char* asset_target_name(E_ASSET_TARGET target) {
    return (u32)target < ASSET_TARGET_COUNT ? target_names[target] : target_names[0];
}

b8 asset_target_from_name(const char* name, E_ASSET_TARGET* out_target) {
    for (u32 i = 0; i < ASSET_TARGET_COUNT; ++i) {
        if (strcmp(name, target_names[i]) != 0) continue;
        *out_target = (E_ASSET_TARGET)i;
        return true;
    }
    return false;
}

E_ASSET_TARGET asset_target_current(void) {
#if defined(YASSET_TARGET_QUEST)
    return ASSET_TARGET_QUEST;
#elif defined(YPLATFORM_ANDROID)
    return ASSET_TARGET_ANDROID;
#elif defined(YPLATFORM_WEB)
    return ASSET_TARGET_WEB;
#elif defined(YPLATFORM_NONE)
    return ASSET_TARGET_HEADLESS;
#else
    return ASSET_TARGET_PC;
#endif
}

void asset_cooked_path(ASSET_ID id, E_ASSET_TYPE type, E_ASSET_TARGET target, char* out_path) {
    char text[UUID_TEXT_SIZE];
    asset_id_to_string(id, text);
    if (type == ASSET_TYPE_TEXTURE) {
        snprintf(out_path, VFS_PATH_MAX, ASSET_COOKED_MOUNT "://%s", text);
    } else if (type == ASSET_TYPE_MATERIAL) {
        snprintf(out_path, VFS_PATH_MAX, ASSET_COOKED_MOUNT "://%s.y_material", text);
    } else {
        snprintf(out_path, VFS_PATH_MAX, ASSET_COOKED_MOUNT "://%s.%s" ASSET_COOKED_EXTENSION, text, asset_target_name(target));
    }
}

//START File
static u64 lists_size(const COOKED_HEADER* header) {
    return sizeof(COOKED_HEADER) + sizeof(COOKED_SOURCE) * (u64)header->source_count + sizeof(COOKED_CHUNK) * (u64)header->chunk_count +
           sizeof(u32) * (u64)header->output_count + header->text_size;
}

static b8 header_is_right(const COOKED_HEADER* header, u64 file_size) {
    return header->resource.magic_number == RESOURCE_MAGIC && header->resource.resource_type == RESOURCE_TYPE_MESH &&
           header->resource.version == ASSET_COOKED_VERSION && header->file_size == file_size && header->text_size && lists_size(header) <= file_size;
}

b8 asset_cooked_open(const char* path, b8 lists_only, COOKED_FILE* out_file) {
    *out_file = (COOKED_FILE){0};
    FILE_HANDLE file;
    if (!filesystem_exists(path) || !filesystem_open(path, FILE_MODE_READ, true, &file)) return false;
    COOKED_HEADER header;
    u64 file_size = 0, bytes_read = 0;
    u8* bytes = 0;
    b8 result = filesystem_size(&file, &file_size) && file_size >= sizeof(header) && filesystem_read(&file, sizeof(header), &header, &bytes_read) &&
                header_is_right(&header, file_size);
    if (result) {
        const u64 size = lists_only ? lists_size(&header) : file_size;
        bytes = yallocate_aligned(size, 16, MEMORY_TAG_RESOURCE);
        memcpy(bytes, &header, sizeof(header));
        result = size == sizeof(header) || filesystem_read(&file, size - sizeof(header), bytes + sizeof(header), &bytes_read);
    }
    filesystem_close(&file);
    if (result) {
        // The lists with 8 byte numbers are first, so that each is where it has to be.
        out_file->bytes = bytes;
        out_file->header = (const COOKED_HEADER*)bytes;
        out_file->sources = (const COOKED_SOURCE*)(bytes + sizeof(header));
        out_file->chunks = (const COOKED_CHUNK*)(out_file->sources + header.source_count);
        out_file->outputs = (const u32*)(out_file->chunks + header.chunk_count);
        out_file->texts = (const char*)(out_file->outputs + header.output_count);
        result = out_file->texts[header.text_size - 1] == 0;
        for (u32 i = 0; i < header.chunk_count; ++i) {
            const COOKED_CHUNK* chunk = &out_file->chunks[i];
            result = result && chunk->offset <= file_size && chunk->size <= file_size - chunk->offset && chunk->offset % 16 == 0;
        }
    }
    if (!result) {
        if (bytes) yfree(bytes);
        *out_file = (COOKED_FILE){0};
    }
    return result;
}

void asset_cooked_close(COOKED_FILE* file) {
    if (file->bytes) yfree(file->bytes);
    *file = (COOKED_FILE){0};
}

const char* asset_cooked_text(const COOKED_FILE* file, u32 place) {
    return place < file->header->text_size ? file->texts + place : "";
}
//END File
