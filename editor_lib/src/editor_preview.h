#pragma once
// What the scene would look like if the dragged assets were dropped now. Nothing of it is in the scene: scenes and models are in a
// tree of their own that is drawn with it, and a material is only shown. So there is nothing to undo, and it can't be saved.

#include <defines.h>
#include <core/uuid.h>
#include <core/yname.h>
#include <math/math_types.h>
#include <scene/scene_tree.h>

struct EDITOR;

typedef struct PREVIEW_LAMP {
    ENTITY_HANDLE entity;
    POINT_LIGHT_COMP light;
} PREVIEW_LAMP;

typedef struct PREVIEW_MATERIAL {
    ENTITY_HANDLE entity;  // invalid: none
    yname slot;
    ASSET_ID material;
} PREVIEW_MATERIAL;

typedef struct EDITOR_PREVIEW {
    PREVIEW_MATERIAL wanted, shown;  // the wanted one is asked for again in every frame

    SCENE_TREE* tree;  // 0: nothing was dragged over the scene yet
    ENTITY_HANDLE above;
    ENTITY_HANDLE* roots;    // darrays. For each dragged asset, invalid if it is another kind
    ENTITY_HANDLE* meshes;   // what isn't hidden
    PREVIEW_LAMP* lamps;
    b8 is_hidden;
    u32 frames_left;
} EDITOR_PREVIEW;

/** @brief Shows a material on an entity in this frame. @param slot YNAME_NONE: all of its mesh. */
void editor_preview_material(struct EDITOR* editor, ENTITY_HANDLE entity, yname slot, ASSET_ID material);
/** @brief Every frame, after the scene was updated: shows what is dragged at EDITOR_ASSETS.place, or nothing. */
void editor_preview_update(struct EDITOR* editor);
/** @brief Before the scene, or the library with its component types, goes. */
void editor_preview_close(struct EDITOR* editor);
