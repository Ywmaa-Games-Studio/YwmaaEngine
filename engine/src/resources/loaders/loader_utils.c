#include "loader_utils.h"

#include "assets/asset_cooked.h"
#include "assets/asset_import.h"
#include "assets/asset_registry.h"
#include "core/ymemory.h"
#include "core/logger.h"
#include "core/ystring.h"
#include "io/filesystem.h"
#include "io/vfs.h"
#include "systems/asset_system.h"
#include "systems/resource_system.h"

#include <stdio.h>
#include <string.h>

static const char by_id[] = "asset://";

static b8 path_build(const char* mount, const RESOURCE_LOADER* self, const char* name, const char* extension, char* out_path) {
    char path[VFS_PATH_MAX];
    const u64 name_length = strlen(name), extension_length = strlen(extension);
    if (!mount && name_length > extension_length && strcmp(name + name_length - extension_length, extension) == 0) extension = "";
    const i32 length = mount ? snprintf(path, sizeof(path), "%s://%s/%s%s", mount, self->type_path, name, extension)
                             : snprintf(path, sizeof(path), "%s%s", name, extension);
    if (length < 0 || length >= (i32)sizeof(path) || !vfs_path_normalize(path, out_path, VFS_PATH_MAX)) {
        PRINT_ERROR("The path of resource '%s' is wrong or too long.", name);
        return false;
    }
    return true;
}

b8 resource_path_find(const RESOURCE_LOADER* self, const char* name, const char* extension, char* out_path) {
    if (strncmp(name, by_id, sizeof(by_id) - 1) == 0) {
        ASSET_ID id;
        ASSET_INFO info;
        ASSET_REGISTRY* registry = resource_system_registry();
        if (registry && asset_id_from_string(name + sizeof(by_id) - 1, &id) && asset_registry_get(registry, id, &info) && !info.key[0]) {
            snprintf(out_path, VFS_PATH_MAX, "%s", info.path);
            return true;
        }
        PRINT_ERROR("There is no file for the asset '%s'.", name);
        return false;
    }
    if (vfs_path_is(name)) return path_build(0, self, name, extension, out_path);
    if (!path_build("res", self, name, extension, out_path)) return false;
    if (vfs_mounts_same("res", "engine") || filesystem_exists(out_path)) return true;

    char engine_path[VFS_PATH_MAX];
    if (path_build("engine", self, name, extension, engine_path) && filesystem_exists(engine_path)) {
        ycopy_memory(out_path, engine_path, VFS_PATH_MAX);
    }
    return true;
}

b8 resource_source_find(const RESOURCE_LOADER* self, const char* name, const char* const* extensions, u32 extension_count, char* out_path, char* out_cooked_path) {
    out_cooked_path[0] = 0;
    ASSET_REGISTRY* registry = resource_system_assets_are_final() ? resource_system_registry() : 0;
    for (u32 i = 0; i < extension_count; ++i) {
        if (!resource_path_find(self, name, extensions[i], out_path)) return false;
        ASSET_INFO info;
        if (registry && asset_registry_find(registry, out_path, "", &info) && info.cooked_path[0]) {
            snprintf(out_cooked_path, VFS_PATH_MAX, "%s", info.cooked_path);
            return true;
        }
        if (filesystem_exists(out_path)) return true;
    }
    return false;
}

b8 resource_name_from_path(const char* type_path, const char* path, char* out_name, u64 size) {
    char folder[VFS_PATH_MAX];
    const i32 folder_length = snprintf(folder, sizeof(folder), "res://%s/", type_path);
    if (folder_length > 0 && strncmp(path, folder, (u64)folder_length) == 0) path += folder_length;
    const char* dot = strrchr(path, '.');
    const char* slash = strrchr(path, '/');
    const u64 length = dot && (!slash || dot > slash) ? (u64)(dot - path) : strlen(path);
    if (!length || length >= size) {
        PRINT_ERROR("'%s' is too long or not a file.", path);
        return false;
    }
    memcpy(out_name, path, length);
    out_name[length] = 0;
    return true;
}

b8 resource_name_from_asset(const char* type_path, YTEXT_ASSET asset, char* out_name, u64 size) {
    ASSET_INFO info;
    ASSET_REGISTRY* registry = resource_system_registry();
    if (registry && asset_id_is_valid(asset.id) && asset_registry_get(registry, asset.id, &info) && !info.key[0] && size >= sizeof(by_id) - 1 + UUID_TEXT_SIZE) {
        memcpy(out_name, by_id, sizeof(by_id));
        asset_id_to_string(asset.id, out_name + sizeof(by_id) - 1);
        return true;
    }
    char path[VFS_PATH_MAX];
    return asset_registry_resolve(registry, asset, path) && resource_name_from_path(type_path, path, out_name, size);
}

void resource_sources_add(ASSET_LOAD* load, const char* path, const char* cooked_path) {
    // Parts of models change with the model.
    if (!asset_system_is_watching() || !vfs_path_is(path) || strncmp(path, ASSET_COOKED_MOUNT "://", sizeof(ASSET_COOKED_MOUNT "://") - 1) == 0) return;
    char import_path[VFS_PATH_MAX];
    asset_load_source_add(load, path);
    if (asset_import_path(path, import_path)) asset_load_source_add(load, import_path);
    COOKED_FILE cooked;
    if (!cooked_path || !cooked_path[0] || !asset_cooked_open(cooked_path, true, &cooked)) return;
    for (u32 i = 0; i < cooked.header->source_count; ++i) asset_load_source_add(load, asset_cooked_text(&cooked, cooked.sources[i].path));
    asset_cooked_close(&cooked);
}

b8 resource_path_with_extension(const char* path, const char* extension, const char* new_extension, char* out_path) {
    const i32 length = snprintf(out_path, VFS_PATH_MAX, "%.*s%s", (i32)(string_length(path) - string_length(extension)), path, new_extension);
    if (length >= 0 && length < VFS_PATH_MAX) return true;
    PRINT_ERROR("The path of '%s' with the extension '%s' is too long.", path, new_extension);
    return false;
}

b8 resource_unload(struct RESOURCE_LOADER* self, RESOURCE* resource, E_MEMORY_TAG tag) {
    if (!self || !resource) {
        PRINT_WARNING("resource_unload called with nullptr for self or resource.");
        return false;
    }

    if (resource->full_path) {
        u32 path_length = string_length(resource->full_path);
        if (path_length) {
            yfree(resource->full_path);
        }
    }

    if (resource->data) {
        yfree(resource->data);
        resource->data = 0;
        resource->data_size = 0;
        resource->loader_id = INVALID_ID;
    }

    return true;
}
