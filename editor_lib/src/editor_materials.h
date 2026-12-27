#pragma once
// Materials for single parts of a model. The model names its materials, such as "Fur", and an entity can have another one in place
// of each: MeshMaterials (scene/builtin_components.h). Without one, or with only one in the model, MeshInstance.material_override
// is enough. Every change can be undone.

#include <defines.h>
#include <assets/asset_registry.h>
#include <core/yname.h>
#include <scene/scene_tree.h>

struct EDITOR;
struct EDITOR_PLACE;

typedef struct EDITOR_MATERIAL_SLOT {
    yname slot;        // "mat:Fur"
    const char* name;  // "Fur", stays as long as the registry's revision
} EDITOR_MATERIAL_SLOT;

/** @brief Those of the model that was asked for last, so that not all assets are looked at in every frame. */
typedef struct EDITOR_MATERIALS {
    ASSET_ID mesh;
    u64 revision;
    EDITOR_MATERIAL_SLOT* slots;  // darray
} EDITOR_MATERIALS;

void editor_materials_destroy(EDITOR_MATERIALS* materials);
/** @brief The materials that a model has, by name. @param out_slots Until the next call. */
u32 editor_materials_slots(struct EDITOR* editor, ASSET_ID mesh, const EDITOR_MATERIAL_SLOT** out_slots);
/** @brief The one that an entity has in place of the model's own, or ASSET_ID_NONE. */
ASSET_ID editor_materials_get(const struct EDITOR* editor, ENTITY_HANDLE entity, yname slot);
/**
 * @brief Gives an entity's mesh another material.
 * @param slot YNAME_NONE: all of it, and single parts have none of their own anymore.
 * @param material ASSET_ID_NONE: the model's own.
 */
b8 editor_materials_set(struct EDITOR* editor, ENTITY_HANDLE entity, yname slot, ASSET_ID material);
/** @brief What a material is for that is dropped there: the part under the pointer, or YNAME_NONE if the model has only one material. */
yname editor_materials_slot_at(struct EDITOR* editor, const struct EDITOR_PLACE* place);
