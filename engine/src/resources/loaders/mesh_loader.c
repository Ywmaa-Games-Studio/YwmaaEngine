#include "mesh_loader.h"

#include "assets/asset_cooked.h"
#include "assets/asset_cooker.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "data_structures/darray.h"
#include "io/filesystem.h"
#include "io/vfs.h"
#include "loader_utils.h"
#include "resources/resource_types.h"
#include "systems/animation_system.h"
#include "systems/geometry_system.h"
#include "systems/resource_system.h"

// The model with this name. In the order in which they win if there are several.
static b8 model_find(const RESOURCE_LOADER* self, const char* name, char* out_path) {
    static const char* const extensions[] = {".obj", ".glb", ".gltf"};
    for (u32 i = 0; i < sizeof(extensions) / sizeof(extensions[0]); ++i) {
        if (resource_path_find(self, name, extensions[i], out_path) && filesystem_exists(out_path)) return true;
    }
    return false;
}

static b8 mesh_loader_load(struct RESOURCE_LOADER* self, const char* name, void* params, RESOURCE* out_resource) {
    if (!self || !name || !out_resource) {
        return false;
    }

    out_resource->full_path = 0;
    out_resource->data = 0;
    out_resource->data_size = 0;
    char path[VFS_PATH_MAX];
    if (!model_find(self, name, path)) {
        PRINT_ERROR("There is no model called '%s'.", name);
        return false;
    }
    // Several instances of a new model, each loaded by its own job, wait here for the first one that cooks it.
    ASSET_COOK_RESULT cooked = {0};
    GEOMETRY_CONFIG* geometries = 0;
    SKELETON* skeleton = 0;
    out_resource->full_path = string_duplicate(path);
    if (!asset_cook_path(resource_system_cooker(), path, &cooked) || !asset_cooked_model_load(cooked.path, &geometries, &skeleton)) {
        PRINT_ERROR("Failed to load the model '%s'.", path);
        return false;
    }

    // Every mesh file ends up here, so this is where the engine learns about the mesh.
    const u32 geometry_count = (u32)darray_length(geometries);
    for (u32 i = 0; i < geometry_count; ++i) {
        geometry_config_analyze(&geometries[i]);
    }

    MESH_RESOURCE_PARAMS* mesh_params = (MESH_RESOURCE_PARAMS*)params;
    if (mesh_params) {
        mesh_params->out_skeleton = skeleton;
    } else {
        skeleton_destroy(skeleton);
    }

    out_resource->data = geometries;
    // Use the data size as a count.
    out_resource->data_size = geometry_count;
    return true;
}

static void mesh_loader_unload(struct RESOURCE_LOADER* self, RESOURCE* resource) {
    (void)self;
    if (resource->full_path) yfree(resource->full_path);
    resource->full_path = 0;
    if (!resource->data) return;  // It failed to load.
    const u32 count = (u32)darray_length(resource->data);
    for (u32 i = 0; i < count; ++i) {
        geometry_system_config_dispose(&((GEOMETRY_CONFIG*)resource->data)[i]);
    }
    darray_destroy(resource->data);
    resource->data = 0;
    resource->data_size = 0;
}

RESOURCE_LOADER mesh_resource_loader_create(void) {
    RESOURCE_LOADER loader;
    loader.type = RESOURCE_TYPE_MESH;
    loader.custom_type = 0;
    loader.load = mesh_loader_load;
    loader.unload = mesh_loader_unload;
    loader.type_path = "models";

    return loader;
}
