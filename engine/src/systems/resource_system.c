#include "resource_system.h"

#include "core/engine.h"
#include "core/logger.h"
#include "core/ystring.h"
#include "assets/asset_cooker.h"
#include "assets/asset_registry.h"
#include "io/filesystem.h"
#include "io/vfs.h"
#include "io/vfs_pak.h"

// Known resource loaders.
#include "resources/loaders/text_loader.h"
#include "resources/loaders/binary_loader.h"
#include "resources/loaders/image_loader.h"
#include "resources/loaders/material_loader.h"
#include "resources/loaders/shader_loader.h"
#include "resources/loaders/mesh_loader.h"
#include "resources/loaders/system_font_loader.h"
#include "resources/loaders/sky_loader.h"

typedef struct RESOURCE_SYSTEM_STATE {
    RESOURCE_SYSTEM_CONFIG config;
    RESOURCE_LOADER* registered_loaders;
    ASSET_REGISTRY* registry;
    ASSET_COOKER* cooker;
    VFS_PAK* game_pak;
    b8 is_app;
} RESOURCE_SYSTEM_STATE;

static RESOURCE_SYSTEM_STATE* state_ptr = 0;

static b8 load(const char* name, RESOURCE_LOADER* loader, void* params, RESOURCE* out_resource);

// Apps have a finished list of their assets. Everywhere else the folder may have changed since the last start.
static b8 registry_fill(ASSET_REGISTRY* registry) {
    if (filesystem_exists(ASSET_INDEX_PATH)) return asset_registry_index_read(registry, ASSET_INDEX_PATH);
    ASSET_SCAN_RESULT result;
    if (!asset_registry_scan(registry, false, &result)) return false;
    PRINT_INFO("Assets: %u files with an ID, with %u parts.", result.file_count, result.part_count);
    if (result.missing_count) PRINT_WARNING("%u assets have no ID yet, so nothing can refer to them. `zig build assets` gives them one.", result.missing_count);
    return true;
}

// Where the assets are changed, so the registry and the cooker have to look again.
static void assets_use(void) {
    state_ptr->is_app = asset_cooked_mount();
    // Without the registry everything still loads by its path.
    if (!state_ptr->registry || !registry_fill(state_ptr->registry)) PRINT_ERROR("The IDs of the assets are unknown.");
#ifndef YASSETS_COOKED_ONLY
    asset_cooker_destroy(state_ptr->cooker);
    state_ptr->cooker = asset_cooker_create(&(ASSET_COOKER_CONFIG){.registry = state_ptr->registry, .target = asset_target_current(), .is_app = state_ptr->is_app});
#endif
}

b8 resource_system_init(u64* memory_requirement, void* state, void* config) {
    RESOURCE_SYSTEM_CONFIG* typed_config = (RESOURCE_SYSTEM_CONFIG*)config;
    if (typed_config->max_loader_count == 0) {
        PRINT_ERROR("resource_system_init failed because typed_config->max_loader_count==0.");
        return false;
    }

    *memory_requirement = sizeof(RESOURCE_SYSTEM_STATE) + (sizeof(RESOURCE_LOADER) * typed_config->max_loader_count);

    if (!state) {
        return true;
    }

    const char* pak_path = engine_pak_get();
    if (pak_path && pak_path[0]) {
        VFS_PAK* pak = 0;
        if (!vfs_pak_mount_game(pak_path, 0, &pak)) {
            PRINT_ERROR("Failed to mount game archive '%s'.", pak_path);
            return false;
        }
        state_ptr = state;
        state_ptr->config = *typed_config;
        state_ptr->game_pak = pak;
    } else {
        if (!vfs_mount("res", typed_config->asset_base_path, false) || !vfs_mount("engine", typed_config->asset_base_path, true)) {
            return false;
        }
        state_ptr = state;
        state_ptr->config = *typed_config;
    }

    void* array_block = state + sizeof(RESOURCE_SYSTEM_STATE);
    state_ptr->registered_loaders = array_block;

    // Invalidate all loaders
    u32 count = typed_config->max_loader_count;
    for (u32 i = 0; i < count; ++i) {
        state_ptr->registered_loaders[i].id = INVALID_ID;
    }

    // NOTE: Auto-register known loader types here.
    resource_system_loader_register(text_resource_loader_create());
    resource_system_loader_register(binary_resource_loader_create());
    resource_system_loader_register(image_resource_loader_create());
    resource_system_loader_register(material_resource_loader_create());
    resource_system_loader_register(shader_resource_loader_create());
    resource_system_loader_register(mesh_resource_loader_create());
    resource_system_loader_register(system_font_resource_loader_create());
    resource_system_loader_register(sky_resource_loader_create());

    state_ptr->registry = asset_registry_create();
    state_ptr->cooker = 0;
    assets_use();

    PRINT_INFO("Resource system initialized with base path '%s'.", typed_config->asset_base_path);

    return true;
}

void resource_system_shutdown(void* state) {
    if (state_ptr) {
#ifndef YASSETS_COOKED_ONLY
        asset_cooker_destroy(state_ptr->cooker);
#endif
        asset_registry_destroy(state_ptr->registry);
        if (state_ptr->game_pak) {
            vfs_pak_unmount(state_ptr->game_pak);
            state_ptr->game_pak = 0;
        }
        vfs_unmount("res");
        vfs_unmount("engine");
        vfs_unmount(ASSET_COOKED_MOUNT);
        state_ptr = 0;
    }
}

static void entry_ignore(const char* name, b8 is_folder, void* user) {
    (void)name;
    (void)is_folder;
    (void)user;
}

b8 resource_system_assets_folder_set(const char* folder) {
    if (!state_ptr || !folder || !filesystem_list(folder, entry_ignore, 0)) {
        PRINT_ERROR("The assets folder '%s' can't be read.", folder ? folder : "");
        return false;
    }
    if (!vfs_mount("res", folder, false)) return false;
    assets_use();
    return true;
}

ASSET_COOKER* resource_system_cooker(void) {
    return state_ptr ? state_ptr->cooker : 0;
}

b8 resource_system_assets_are_final(void) {
    return state_ptr && (state_ptr->is_app || !state_ptr->cooker);
}

ASSET_REGISTRY* resource_system_registry(void) {
    return state_ptr ? state_ptr->registry : 0;
}

b8 resource_system_loader_register(RESOURCE_LOADER loader) {
    if (state_ptr) {
        u32 count = state_ptr->config.max_loader_count;
        // Ensure no loaders for the given type already exist
        for (u32 i = 0; i < count; ++i) {
            RESOURCE_LOADER* l = &state_ptr->registered_loaders[i];
            if (l->id != INVALID_ID) {
                if (l->type == loader.type) {
                    PRINT_ERROR("resource_system_loader_register - Loader of type %d already exists and will not be registered.", loader.type);
                    return false;
                } else if (loader.custom_type && string_length(loader.custom_type) > 0 && strings_equali(l->custom_type, loader.custom_type)) {
                    PRINT_ERROR("resource_system_loader_register - Loader of custom type %s already exists and will not be registered.", loader.custom_type);
                    return false;
                }
            }
        }
        for (u32 i = 0; i < count; ++i) {
            if (state_ptr->registered_loaders[i].id == INVALID_ID) {
                state_ptr->registered_loaders[i] = loader;
                state_ptr->registered_loaders[i].id = i;
                PRINT_TRACE("Loader registered.");
                return true;
            }
        }
    }

    return false;
}

b8 resource_system_load(const char* name, E_RESOURCE_TYPE type, void* params, RESOURCE* out_resource) {
    if (state_ptr && type != RESOURCE_TYPE_CUSTOM) {
        // Select loader.
        u32 count = state_ptr->config.max_loader_count;
        for (u32 i = 0; i < count; ++i) {
            RESOURCE_LOADER* l = &state_ptr->registered_loaders[i];
            if (l->id != INVALID_ID && l->type == type) {
                return load(name, l, params, out_resource);
            }
        }
    }

    out_resource->loader_id = INVALID_ID;
    PRINT_ERROR("resource_system_load - No loader for type %d was found.", type);
    return false;
}

b8 resource_system_load_custom(const char* name, const char* custom_type, void* params, RESOURCE* out_resource) {
    if (state_ptr && custom_type && string_length(custom_type) > 0) {
        // Select loader.
        u32 count = state_ptr->config.max_loader_count;
        for (u32 i = 0; i < count; ++i) {
            RESOURCE_LOADER* l = &state_ptr->registered_loaders[i];
            if (l->id != INVALID_ID && l->type == RESOURCE_TYPE_CUSTOM && strings_equali(l->custom_type, custom_type)) {
                return load(name, l, params, out_resource);
            }
        }
    }

    out_resource->loader_id = INVALID_ID;
    PRINT_ERROR("resource_system_load_custom - No loader for type %s was found.", custom_type);
    return false;
}

void resource_system_unload(RESOURCE* resource) {
    if (state_ptr && resource) {
        if (resource->loader_id != INVALID_ID) {
            RESOURCE_LOADER* l = &state_ptr->registered_loaders[resource->loader_id];
            if (l->id != INVALID_ID && l->unload) {
                l->unload(l, resource);
            }
        }
    }
}

static b8 load(const char* name, RESOURCE_LOADER* loader, void* params, RESOURCE* out_resource) {
    if (!name || !loader || !loader->load || !out_resource) {
        if (out_resource) {
            out_resource->loader_id = INVALID_ID;
        }
        return false;
    }

    out_resource->loader_id = loader->id;
    return loader->load(loader, name, params, out_resource);
}
