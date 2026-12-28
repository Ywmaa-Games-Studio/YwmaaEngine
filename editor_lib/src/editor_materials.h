#pragma once
// Materials that are edited here. Changes show at once in everything that uses the material, are steps for undo in the same journal
// as those of the scene, and are written together with it: Ctrl+S saves both, and nothing is written before.
//
// A material that was changed is kept as the text that its file will get. The engine reads that text in place of the file
// (material_file_text_set), and single numbers go into the loaded material directly, so that dragging one doesn't load anything.

#include <defines.h>
#include <assets/asset_registry.h>
#include <core/ytext.h>
#include <io/vfs.h>
#include <math/math_types.h>
#include <renderer/camera.h>
#include <renderer/material_shader.h>
#include <resources/resource_types.h>

#ifdef YUI_YWMAA
#include <ui/ui_color_picker.h>

struct CAMERA_TEXTURE;
struct EDITOR;
struct RENDER_SCENE;

/** @brief A material that somebody looks at, or that isn't saved. */
typedef struct EDITOR_MATERIAL {
    ASSET_ID id;
    char path[VFS_PATH_MAX];
    char* text;     // as it is now, in the one form that ytext_write() has
    char* saved;    // what is in the file, in the same form
    YTEXT* values;  // of `text`
    u64 file_size;
    i64 file_modified;
    b8 is_changed_outside;  // by another program, while there are changes here
    u32 unused_frames;

    MATERIAL_HANDLE handle;
    const MATERIAL* shown;  // the one that was loaded last
    b8 is_loading, is_outdated;  // is_outdated: changed while it was loading

    //START Of a shader of its own
    char shader[VFS_PATH_MAX];  // "" for the engine's
    i64 shader_modified;
    MATERIAL_SHADER_INFO* shader_info;  // 0 if it can't be read, and shader_error says why
    char shader_error[MATERIAL_SHADER_ERROR_MAX];
    //END Of a shader of its own
} EDITOR_MATERIAL;

/** @brief The ball in the Inspector that shows a material. */
typedef struct EDITOR_MATERIAL_BALL {
    struct RENDER_SCENE* scene;  // 0 until it is needed
    struct CAMERA_TEXTURE* texture;
    Camera camera;
    ASSET_ID shown;
} EDITOR_MATERIAL_BALL;

typedef struct EDITOR_MATERIALS {
    EDITOR_MATERIAL** open;  // darray
    u32 undo_type;           // in the journal of the scene that is open, or 0
    u64* unfolded;           // darray: fields of entities whose material is shown below them
    EDITOR_MATERIAL_BALL ball;

    //START The color window
    b8 is_color_open;
    ASSET_ID color_id;
    char color_key[MATERIAL_VALUE_NAME_MAX_LENGTH];
    char color_title[64];
    u32 color_count;  // 3 without an alpha, or 4
    Color color_default, color_now;
    Vector2 color_position;
    UI_COLOR_PICKER_STATE color_picker;
    u64 color_box;
    //END The color window
} EDITOR_MATERIALS;

//START Lifecycle
void editor_materials_init(struct EDITOR* editor);
/** @brief Forgets all of them, also what isn't saved. For another project. */
void editor_materials_clear(struct EDITOR* editor);
void editor_materials_destroy(struct EDITOR* editor);
/** @brief After another journal is there, or none. */
void editor_materials_journal_set(struct EDITOR* editor);
/** @brief Once per frame, before the panes. */
void editor_materials_update(struct EDITOR* editor);
/** @brief The editor itself wrote a file, because something that is named in it has moved. */
void editor_materials_file_corrected(struct EDITOR* editor, const char* path);
//END Lifecycle

/** @brief The material of a file, with what isn't saved yet. 0 if the ID is of something else, such as a part of a model, or the file can't be read. Only for this frame. */
EDITOR_MATERIAL* editor_material_get(struct EDITOR* editor, ASSET_ID id);
b8 editor_material_can_change(const struct EDITOR* editor, const EDITOR_MATERIAL* material);
b8 editor_material_is_unsaved(const EDITOR_MATERIAL* material);

//START Changes, each a step for undo with this label, or part of the group that is open
/** @brief @param count 1: a number. More: a list. */
b8 editor_material_numbers_set(struct EDITOR* editor, ASSET_ID id, const char* key, const f32* numbers, u32 count, const char* label);
b8 editor_material_whole_number_set(struct EDITOR* editor, ASSET_ID id, const char* key, i64 number, const char* label);
b8 editor_material_text_set(struct EDITOR* editor, ASSET_ID id, const char* key, const char* text, const char* label);
b8 editor_material_switch_set(struct EDITOR* editor, ASSET_ID id, const char* key, b8 is_on, const char* label);
/** @brief A texture, or for "shader" a shader: then what only the one before had goes away. ASSET_ID_NONE: none. */
b8 editor_material_asset_set(struct EDITOR* editor, ASSET_ID id, const char* key, ASSET_ID asset, const char* label);
/** @brief Back to the default. */
b8 editor_material_value_remove(struct EDITOR* editor, ASSET_ID id, const char* key, const char* label);
/** @brief Everything as in the file. */
b8 editor_material_revert(struct EDITOR* editor, ASSET_ID id);
//END Changes

/** @brief What a key names, also if it does so with a name or a path. ASSET_ID_NONE if nothing. */
ASSET_ID editor_material_asset_get(const EDITOR_MATERIAL* material, const char* key);

//START Files
b8 editor_materials_are_unsaved(const struct EDITOR* editor);
/** @brief Writes all that were changed. False if one of them can't be written, and says it. */
b8 editor_materials_save(struct EDITOR* editor);
b8 editor_material_save(struct EDITOR* editor, ASSET_ID id);
/** @brief All as in their files, without a step for undo: "Don't Save". */
void editor_materials_forget_changes(struct EDITOR* editor);
/** @brief Makes a file with a white material in a folder of res://. Says it in a toast if that isn't possible. */
b8 editor_material_file_new(struct EDITOR* editor, const char* folder, char out_path[VFS_PATH_MAX]);
//END Files

//START Building (editor_material_fields.c)
/** @brief The values of a material, and buttons to save. */
void editor_material_build(struct EDITOR* editor, ASSET_ID id);
/** @brief The ball. Nothing where there is no renderer, inside a game, and for materials of a PictureEffect. */
void editor_material_ball_build(struct EDITOR* editor, ASSET_ID id);
/** @brief Below the field of an entity: the same values, folded at first. @param key Of the field. */
void editor_material_below_field_build(struct EDITOR* editor, u64 key, ASSET_ID id);
/** @brief The color window. After all panels. */
void editor_material_popups_build(struct EDITOR* editor);
void editor_material_ball_destroy(struct EDITOR* editor);
//END Building
#endif  // YUI_YWMAA
