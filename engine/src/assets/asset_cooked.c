#include "asset_cooked.h"

#include "assets/asset_registry.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "data_structures/darray.h"
#include "io/filesystem.h"
#include "io/vfs_pak.h"
#include "resources/image_mips.h"
#include "resources/texture_compress.h"

#include <stdio.h>
#include <string.h>

#define TEXTURE_MAX_DIMENSION 16384u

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
        snprintf(out_path, VFS_PATH_MAX, ASSET_COOKED_MOUNT "://%s.%s" ASSET_COOKED_TEXTURE_EXTENSION, text, asset_target_name(target));
    } else if (type == ASSET_TYPE_MATERIAL) {
        snprintf(out_path, VFS_PATH_MAX, ASSET_COOKED_MOUNT "://%s.y_material", text);
    } else {
        snprintf(out_path, VFS_PATH_MAX, ASSET_COOKED_MOUNT "://%s.%s" ASSET_COOKED_EXTENSION, text, asset_target_name(target));
    }
}

void asset_cooked_texture_name(ASSET_ID id, char* out_path) {
    char text[UUID_TEXT_SIZE];
    asset_id_to_string(id, text);
    snprintf(out_path, VFS_PATH_MAX, ASSET_COOKED_MOUNT "://%s", text);
}

b8 asset_cooked_mount(void) {
    if (vfs_pak_has_mount("res") && !vfs_mount_has_folder("res")) {
        if (!vfs_pak_has_mount(ASSET_COOKED_MOUNT)) vfs_pak_mirror_submount("res", ASSET_COOKED_MOUNT, "cooked/");
        return true;
    }
    const b8 is_app = filesystem_exists(ASSET_INDEX_PATH);
    char folder[VFS_PATH_MAX];
    if (!vfs_mounts_same("cache", "cache") && !is_app) return vfs_mount(ASSET_COOKED_MOUNT, ".ywmaa/cache/assets", false), false;
    if (vfs_resolve(is_app ? "res://cooked" : "cache://assets", true, folder, sizeof(folder))) vfs_mount(ASSET_COOKED_MOUNT, folder, false);
    return is_app;
}

void asset_footprint_add(ASSET_MEMORY_FOOTPRINT* footprint, const ASSET_MEMORY_FOOTPRINT* added) {
    footprint->cpu_persistent_bytes += added->cpu_persistent_bytes;
    footprint->cpu_load_scratch_bytes = YMAX(footprint->cpu_load_scratch_bytes, added->cpu_load_scratch_bytes);
    footprint->gpu_vertex_bytes += added->gpu_vertex_bytes;
    footprint->gpu_index_bytes += added->gpu_index_bytes;
    footprint->gpu_skinning_bytes += added->gpu_skinning_bytes;
    footprint->gpu_texture_bytes += added->gpu_texture_bytes;
    footprint->geometry_count += added->geometry_count;
    footprint->material_count += added->material_count;
    footprint->texture_count += added->texture_count;
    footprint->skeleton_count += added->skeleton_count;
    footprint->bone_count += added->bone_count;
    footprint->light_count += added->light_count;
}

//START File
static u64 lists_size(const COOKED_HEADER* header) {
    return sizeof(COOKED_HEADER) + sizeof(COOKED_SOURCE) * (u64)header->source_count + sizeof(COOKED_CHUNK) * (u64)header->chunk_count +
           sizeof(u32) * (u64)header->output_count + header->text_size;
}

static b8 header_is_right(const COOKED_HEADER* header, u64 file_size) {
    return header->resource.magic_number == RESOURCE_MAGIC && (header->resource.resource_type == RESOURCE_TYPE_MESH || header->resource.resource_type == RESOURCE_TYPE_IMAGE) &&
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

const COOKED_TEXTURE* asset_cooked_texture(const COOKED_FILE* file, const u8** out_bytes) {
    if (file->header->chunk_count != 1 || file->chunks[0].kind != COOKED_CHUNK_TEXTURE || file->chunks[0].size < sizeof(COOKED_TEXTURE)) return 0;
    const COOKED_TEXTURE* texture = (const COOKED_TEXTURE*)(file->bytes + file->chunks[0].offset);
    if (texture->format >= TEXTURE_FORMAT_COUNT || !texture->width || texture->width > TEXTURE_MAX_DIMENSION || !texture->height || texture->height > TEXTURE_MAX_DIMENSION ||
        !texture->mip_levels || texture->mip_levels > image_mip_count(texture->width, texture->height) || texture->size > file->chunks[0].size - sizeof(COOKED_TEXTURE)) return 0;
    const u64 size = texture_format_chain_size(texture->format, texture->width, texture->height, texture->mip_levels);
    if (texture->size && !(texture->flags & COOKED_TEXTURE_FILE) && texture->size != size) return 0;
    *out_bytes = (const u8*)(texture + 1);
    return texture;
}

b8 asset_cooked_copy(const char* from, const char* to) {
    u64 size = 0;
    u8* bytes = filesystem_read_file(from, &size);
    if (!bytes) return false;
    COOKED_HEADER header;
    if (size >= sizeof(header)) {
        memcpy(&header, bytes, sizeof(header));
        // Others, such as materials, have no such list.
        COOKED_SOURCE* sources = (COOKED_SOURCE*)(bytes + sizeof(header));
        for (u32 i = 0; header_is_right(&header, size) && i < header.source_count; ++i) sources[i].modified = 0;
    }
    const b8 result = filesystem_write_file(to, bytes, size);
    yfree(bytes);
    return result;
}
//END File
