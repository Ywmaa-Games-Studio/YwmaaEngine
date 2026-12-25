#include "sky_loader.h"

#include "assets/asset_registry.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "core/ytext.h"
#include "io/vfs.h"
#include "loader_utils.h"
#include "systems/resource_system.h"

#include <stdio.h>
#include <string.h>

// In the order of SKY_CONFIG.
static const char* const face_keys[6] = {"right", "left", "up", "down", "front", "back"};

static b8 sky_loader_load(RESOURCE_LOADER* self, const char* name, void* params, RESOURCE* out_resource) {
    (void)params;
    if (!self || !name || !out_resource) return false;
    char path[VFS_PATH_MAX];
    if (!resource_path_find(self, name, ".y_sky", path)) return false;
    YTEXT* text = ytext_load(path, false);
    if (!text) return false;

    const YTEXT_TABLE* root = ytext_root(text);
    for (u32 i = 0; i < root->count; ++i) {
        b8 is_known = strcmp(root->entries[i].key, "id") == 0;
        for (u32 k = 0; k < 6; ++k) is_known = is_known || strcmp(root->entries[i].key, face_keys[k]) == 0;
        if (!is_known) PRINT_WARNING("'%s': skies have no '%s'.", path, root->entries[i].key);
    }
    SKY_CONFIG* config = yallocate_aligned(sizeof(SKY_CONFIG), 8, MEMORY_TAG_RESOURCE);
    yzero_memory(config, sizeof(SKY_CONFIG));
    b8 ok = true;
    for (u32 i = 0; i < 6; ++i) {
        YTEXT_ASSET asset;
        char picture[VFS_PATH_MAX];
        const YTEXT_VALUE* value = ytext_get(root, face_keys[i]);
        if (value && ytext_value_asset(text, value, &asset) && asset_registry_resolve(resource_system_registry(), asset, picture) &&
            resource_name_from_path("textures", picture, config->faces[i], TEXTURE_NAME_MAX_LENGTH)) continue;
        PRINT_ERROR("'%s': the picture of '%s' is unknown.", path, face_keys[i]);
        ok = false;
    }
    ytext_destroy(text);
    if (!ok) {
        yfree(config);
        return false;
    }
    out_resource->full_path = string_duplicate(path);
    out_resource->data = config;
    out_resource->data_size = sizeof(SKY_CONFIG);
    out_resource->name = name;
    return true;
}

static void sky_loader_unload(RESOURCE_LOADER* self, RESOURCE* resource) {
    resource_unload(self, resource, MEMORY_TAG_RESOURCE);
}

RESOURCE_LOADER sky_resource_loader_create(void) {
    return (RESOURCE_LOADER){.type = RESOURCE_TYPE_SKY, .load = sky_loader_load, .unload = sky_loader_unload, .type_path = "skies"};
}
