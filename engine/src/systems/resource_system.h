#pragma once

#include "resources/resource_types.h"

typedef struct RESOURCE_SYSTEM_CONFIG {
    u32 max_loader_count;
    // The folder that engine:// shows (io/vfs.h), and res:// until resource_system_assets_folder_set.
    const char* asset_base_path;
} RESOURCE_SYSTEM_CONFIG;

typedef struct RESOURCE_LOADER {
    u32 id;
    E_RESOURCE_TYPE type;
    const char* custom_type;
    const char* type_path;
    b8 (*load)(struct RESOURCE_LOADER* self, const char* name, void* params, RESOURCE* out_resource);
    void (*unload)(struct RESOURCE_LOADER* self, RESOURCE* resource);
} RESOURCE_LOADER;

YAPI b8 resource_system_init(u64* memory_requirement, void* state, void* config);
YAPI void resource_system_shutdown(void* state);

/** @brief Which assets there are, and where (assets/asset_registry.h). 0 while the system isn't running. */
YAPI struct ASSET_REGISTRY* resource_system_registry(void);
/** @brief Makes the cooked files (assets/asset_cooker.h). 0 while the system isn't running, and in programs without importers. */
YAPI struct ASSET_COOKER* resource_system_cooker(void);
/** @brief Whether what is cooked counts as it is: in apps, and in programs without importers. Elsewhere the cooker looks first. */
b8 resource_system_assets_are_final(void);

/**
 * @brief Makes res:// show another folder, and looks which assets are in it. engine:// stays. For the editor, when it opens a
 * project: nothing may be loading, and what is loaded already stays as it is.
 * @returns False, and nothing changed, if the folder can't be read.
 */
YAPI b8 resource_system_assets_folder_set(const char* folder);

YAPI b8 resource_system_loader_register(RESOURCE_LOADER loader);

/**
 * @brief Loads a file of the type's folder in res://, or in engine:// if it isn't there.
 * @param name The file's name in that folder, for most types without extension. It can also be a whole path without
 * the extension, such as "engine://shaders/shader.builtin.ui", which is only looked for there.
 */
YAPI b8 resource_system_load(const char* name, E_RESOURCE_TYPE type, void* params, RESOURCE* out_resource);
YAPI b8 resource_system_load_custom(const char* name, const char* custom_type, void* params, RESOURCE* out_resource);

YAPI void resource_system_unload(RESOURCE* resource);
