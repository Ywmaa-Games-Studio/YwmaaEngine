#pragma once
// Assets in the panes of an EDIT_CONTEXT (edit_context.h): a field to choose one, the materials for single parts of a model, and the
// names of its animations. All of it comes from the asset registry, so it works in every program that has one.

#include <assets/asset_registry.h>
#include <core/yname.h>
#include <defines.h>
#include <io/vfs.h>
#include <scene/scene_tree.h>

struct EDIT_CONTEXT;

/** @brief The assets of a type, for choosing one. */
typedef struct ASSET_CHOICES {
    E_ASSET_TYPE type;
    b8 has_box;
    const char* none;
    u64 revision;
    const char** paths;  // darrays. The registry's texts, 0 for what isn't a file
    char** names;        // as edit_asset_name() writes them
    char** folders;
    ASSET_ID* ids;
} ASSET_CHOICES;

typedef struct EDIT_MATERIAL_SLOT {
    yname slot;        // "mat:Fur"
    const char* name;  // "Fur", stays as long as the registry's revision
} EDIT_MATERIAL_SLOT;

/** @brief Lists that were asked for, so that not all assets are looked at in every frame. */
typedef struct EDIT_ASSETS {
    ASSET_CHOICES* choices;  // darray
    //START Of the model that was asked for last
    ASSET_ID materials_mesh, clips_mesh;
    u64 materials_revision, clips_revision;
    EDIT_MATERIAL_SLOT* materials;  // darrays
    const char** clips;
    //END Of the model that was asked for last
} EDIT_ASSETS;

void edit_assets_destroy(EDIT_ASSETS* assets);

/**
 * @brief How a file is called in lists: the name first, which is where it differs from others, and its folder beside it.
 * "res://materials/hazard.y_material" is "hazard" in "materials", and "engine://models/ball.obj" is "ball.obj" in "Engine/models".
 */
void edit_asset_name(const char* path, char out_name[VFS_PATH_MAX], char out_folder[VFS_PATH_MAX]);

/** @brief A field for an asset. */
typedef struct ASSET_SLOT {
    const char* key;
    const char* label;  // for screen readers
    E_ASSET_TYPE type;  // ASSET_TYPE_NONE: any
    b8 has_box;         // SCENE_BOX_MESH can be chosen
    const char* none;   // what no asset is called, a literal
    b8 is_mixed;
    b8 is_readonly;
    ENTITY_HANDLE shown_on;  // while a material is dragged over the field: the entity that shows it, or none
    yname shown_slot;        // only this part of it, or YNAME_NONE
} ASSET_SLOT;
/** @returns True when another one was chosen. */
b8 edit_asset_field_build(struct EDIT_CONTEXT* context, const ASSET_SLOT* slot, ASSET_ID* id);

//START Materials for single parts of a model
// The model names its materials, such as "Fur", and an entity can have another one in place of each: MeshMaterials
// (scene/builtin_components.h). Without one, or with only one in the model, MeshInstance.material_override is enough.

/** @brief The materials that a model has, by name. @param out_slots Until the next call. */
u32 edit_materials_slots(struct EDIT_CONTEXT* context, ASSET_ID mesh, const EDIT_MATERIAL_SLOT** out_slots);
/** @brief The one that an entity has in place of the model's own, or ASSET_ID_NONE. */
ASSET_ID edit_materials_get(const struct EDIT_CONTEXT* context, ENTITY_HANDLE entity, yname slot);
/**
 * @brief Gives an entity's mesh another material, with undo.
 * @param slot YNAME_NONE: all of it, and single parts have none of their own anymore.
 * @param material ASSET_ID_NONE: the model's own.
 */
b8 edit_materials_set(struct EDIT_CONTEXT* context, ENTITY_HANDLE entity, yname slot, ASSET_ID material);
//END Materials for single parts of a model

/** @brief The names of a model's animations. @param out_names Until the next call. */
u32 edit_clips(struct EDIT_CONTEXT* context, ASSET_ID mesh, const char* const** out_names);
