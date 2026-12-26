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

static const RESOURCE_LOADER mesh_loader;

b8 mesh_loader_file_find(const char* name, char* out_path, char* out_cooked_path) {
    static const char* const extensions[] = {".obj", ".glb", ".gltf"};
    if (!resource_source_find(&mesh_loader, name, extensions, 3, out_path, out_cooked_path)) {
        PRINT_ERROR("There is no model called '%s'.", name);
        out_path[0] = 0;
        return false;
    }
#ifndef YASSETS_COOKED_ONLY
    // Whoever else needs it now waits here for the first one that cooks it.
    ASSET_COOK_RESULT cooked = {0};
    if (!out_cooked_path[0] && asset_cook_path(resource_system_cooker(), out_path, &cooked)) string_copy(out_cooked_path, cooked.path);
#endif
    if (!out_cooked_path[0]) PRINT_ERROR("Failed to load the model '%s'.", out_path);
    return out_cooked_path[0] != 0;
}

b8 mesh_loader_file_load(const char* cooked_path, GEOMETRY_CONFIG** out_geometries, SKELETON** out_skeleton) {
    if (!asset_cooked_model_load(cooked_path, out_geometries, out_skeleton)) return false;
    const u32 count = (u32)darray_length(*out_geometries);
    for (u32 i = 0; i < count; ++i) geometry_config_analyze(&(*out_geometries)[i]);
    return true;
}

static b8 mesh_loader_load(struct RESOURCE_LOADER* self, const char* name, void* params, RESOURCE* out_resource) {
    if (!self || !name || !out_resource) {
        return false;
    }

    out_resource->full_path = 0;
    out_resource->data = 0;
    out_resource->data_size = 0;
    char path[VFS_PATH_MAX], cooked_path[VFS_PATH_MAX];
    GEOMETRY_CONFIG* geometries = 0;
    SKELETON* skeleton = 0;
    if (!mesh_loader_file_find(name, path, cooked_path) || !mesh_loader_file_load(cooked_path, &geometries, &skeleton)) return false;
    out_resource->full_path = string_duplicate(path);
    const u32 geometry_count = (u32)darray_length(geometries);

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

static const RESOURCE_LOADER mesh_loader = {.type = RESOURCE_TYPE_MESH, .load = mesh_loader_load, .unload = mesh_loader_unload, .type_path = "models"};

RESOURCE_LOADER mesh_resource_loader_create(void) {
    return mesh_loader;
}
