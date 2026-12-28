#pragma once
// What the editor does with the project's assets, apart from how it looks: what is selected, moving, deleting, dragging them into the
// scene, and where they appear in it. The files themselves are the engine's work (assets/asset_files.h). None of this can be undone,
// apart from what happens to the scene: a deleted file is in the system's trash.

#include <defines.h>
#include <assets/asset_files.h>
#include <io/vfs.h>
#include <math/math_types.h>
#include <scene/scene_tree.h>

struct EDITOR;
struct EDITOR_VIEW;
struct PLACE_MODEL;
struct UI_BOX;

/** @brief Where the pointer's ray meets the scene. */
typedef struct EDITOR_PLACE {
    Vector3 position;
    Vector3 normal;
    ENTITY_HANDLE entity;  // whose mesh it is, or none: the ground, or somewhere in front of the camera
    f32 room;              // from the camera to it
    yname slot;            // the material of the model that this part of it has, "mat:Fur", or YNAME_NONE
} EDITOR_PLACE;

typedef struct EDITOR_ASSETS {
    b8 can_change;  // files can be moved, deleted and get IDs: res:// is the project's own folder
    b8 can_import;  // the importers are in this program
    b8 had_focus;
    u64 revision;   // of the registry, when the scenes were listed

    /** @brief Files and folders, a darray of paths. The last one is what the Inspector shows, if it is a file. */
    char** selected;
    /** @brief An asset was clicked last, not an entity: the Inspector shows it, and F2 and Delete are for it. */
    b8 is_active;

    b8 is_dragging;
    char** dragged;  // darray, stays until the next drag begins

    /** @brief Geometry for finding places, while something is dragged. A darray. */
    struct PLACE_MODEL* models;
    // Shown in the Viewport in this frame.
    b8 has_place;
    EDITOR_PLACE place;
    Vector3 sideways;  // see editor_assets_drop
} EDITOR_ASSETS;

void editor_assets_init(struct EDITOR* editor);
void editor_assets_destroy(struct EDITOR* editor);
/** @brief After a project was opened. */
void editor_assets_project_opened(struct EDITOR* editor);
/** @brief Every frame, before the panes. Looks for changed files when the window gets the focus. */
void editor_assets_update(struct EDITOR* editor);

//START Selection
void editor_assets_select(struct EDITOR* editor, const char* path);
void editor_assets_select_toggle(struct EDITOR* editor, const char* path);
void editor_assets_select_add(struct EDITOR* editor, const char* path);
void editor_assets_select_clear(struct EDITOR* editor);
b8 editor_assets_is_selected(const struct EDITOR* editor, const char* path);
u32 editor_assets_selected_count(const struct EDITOR* editor);
/** @brief The file that the Inspector shows, or 0. */
const char* editor_assets_shown_get(const struct EDITOR* editor);
//END Selection

//START Files
/** @brief Moves them, and everything in the editor that knows their paths. Says it in a toast if that isn't possible. */
b8 editor_assets_move(struct EDITOR* editor, const ASSET_MOVE* moves, u32 count);
b8 editor_assets_remove(struct EDITOR* editor, const char* const* paths, u32 count, b8 to_trash);
/** @brief Gives files that are copies their own IDs. */
b8 editor_assets_ids_renew(struct EDITOR* editor, const char* const* paths, u32 count);
//END Files

//START Dragging
/** @brief For a row that stands for a file or folder: with it, everything else that is selected is dragged. */
void editor_assets_drag_source(struct EDITOR* editor, struct UI_BOX* box, const char* path);
/** @brief The dragged one that can go where only this type may, or 0. @param type ASSET_TYPE_NONE: any file. */
b8 editor_assets_dragged_find(const struct EDITOR* editor, E_ASSET_TYPE type, ASSET_INFO* out_info);
/** @brief Whether a scene, a model or a material is among them. */
b8 editor_assets_dragged_fits_scene(const struct EDITOR* editor);
/**
 * @brief Puts what was dragged into the scene, as one step for undo.
 * @param parent Of scenes and models. The one that gets a material.
 * @param before The sibling after them, or none.
 * @param place Can be 0: then they are where their parent is. Materials go to its entity, and only for its slot if that has one.
 * @param sideways The direction in which several of them are next to each other.
 */
b8 editor_assets_drop(struct EDITOR* editor, ENTITY_HANDLE parent, ENTITY_HANDLE before, const EDITOR_PLACE* place, Vector3 sideways);
/** @brief Scenes and models have a place in the scene, other assets don't. */
b8 editor_assets_is_placed(E_ASSET_TYPE type);
/** @brief Where the next one of the dragged ones is, in the world. @param way How far aside, 0 before the first one. */
Vector3 editor_assets_place_next(struct EDITOR* editor, const ASSET_INFO* asset, const EDITOR_PLACE* place, Vector3 sideways, f32* way);
//END Dragging

//START Places
/** @brief Finds the triangle under a point of the picture, or the ground. */
EDITOR_PLACE editor_place_find(struct EDITOR* editor, const struct EDITOR_VIEW* view, Vector2 point, b8 snaps);
/** @brief The box of a model. False if it isn't known, as it was never cooked. */
b8 editor_place_box_get(struct EDITOR* editor, ASSET_ID model, Extents3D* out_box);
/** @brief Where a model has to be to stand on a place and not in it. */
Vector3 editor_place_stand(const EDITOR_PLACE* place, const Extents3D* box);
/** @brief What a material is for that is dropped there: the part under the pointer, or YNAME_NONE if the model has only one material. */
yname editor_place_slot(struct EDITOR* editor, const EDITOR_PLACE* place);
void editor_place_models_free(struct EDITOR* editor);
//END Places

/** @brief "fox.glb" of "res://models/fox.glb", and "Assets" of "res://". */
const char* editor_assets_name(const char* path);
/** @brief The folder that a file or folder is in, without a '/' at the end apart from "res://". */
void editor_assets_folder_of(const char* path, char out_folder[VFS_PATH_MAX]);
/** @brief "res://models" and "fox.glb". False if it is too long. */
b8 editor_assets_path_join(const char* folder, const char* name, char out_path[VFS_PATH_MAX]);
b8 editor_assets_is_inside(const char* path, const char* folder);
const char* editor_assets_icon(E_ASSET_TYPE type);
#ifdef YUI_YWMAA
/** @brief Of that icon, if the theme has colors for them. */
Color editor_assets_icon_color(E_ASSET_TYPE type, Color otherwise);
#endif
E_ASSET_TYPE editor_assets_type(const char* path);
