#pragma once
// What the Inspector shows for a file of the project: how it is imported, its parts and their overrides, what it takes in memory,
// and what uses it. Changes wait until "Reimport" writes them to the .import file and cooks it once. Without one, the file isn't
// touched.

#include <defines.h>
#include <assets/asset_import.h>
#include <assets/asset_registry.h>
#include <core/ytext.h>
#include <io/vfs.h>
#include <scene/yworld.h>
#include <systems/asset_system.h>

struct EDITOR;

typedef enum E_ASSET_EDIT {
    ASSET_EDIT_SETTING,
    ASSET_EDIT_MATERIAL,
    ASSET_EDIT_EVENTS
} E_ASSET_EDIT;

/** @brief A change that isn't in the .import file yet. */
typedef struct ASSET_EDIT {
    ASSET_ID asset;
    E_ASSET_EDIT kind;
    char* key;         // of a setting, or of a part whose material or events are other ones
    b8 is_default;     // the line goes away
    f64 number;        // of a setting, as in ASSET_SETTING.default_value
    ASSET_ID material;
    ANIMATION_EVENT* events;  // darray, in the order that they are shown in. 0 for the other kinds
} ASSET_EDIT;

typedef struct ASSET_PART {
    char* key;
    ASSET_ID id;
    E_ASSET_TYPE type;
} ASSET_PART;

typedef struct PANEL_ASSET_INSPECTOR_STATE {
    //START Of the file that is shown, read again only when something changed
    char path[VFS_PATH_MAX];
    b8 is_known;
    ASSET_ID id;
    E_ASSET_TYPE type;
    u64 revision;
    u32 import_state;  // E_ASSET_IMPORT
    YTEXT* import;     // the .import file, 0 if it has none or is broken
    u64 file_size;
    ASSET_PART* parts;  // darrays
    char** users;
    char** uses;
    ASSET_MEMORY_FOOTPRINT pc, quest;
    b8 has_pc, has_quest;
    b8 is_other;  // than in the last frame: it starts at its top
    //END Of the file that is shown

    ASSET_EDIT* edits;  // darray, of all files
    ASSET_ID waits_for;  // the last Reimport
    b8 shows_parts, shows_users, shows_uses, shows_animations;
    u64 open_animation;  // hash of the key of the one whose events are shown
} PANEL_ASSET_INSPECTOR_STATE;

void panel_asset_inspector_init(PANEL_ASSET_INSPECTOR_STATE* state);
void panel_asset_inspector_destroy(PANEL_ASSET_INSPECTOR_STATE* state);
/** @brief Forgets what isn't imported yet, for another project. */
void panel_asset_inspector_reset(PANEL_ASSET_INSPECTOR_STATE* state);
/** @brief Inside the Inspector's pane, if an asset was clicked last. */
void panel_asset_inspector_build(struct EDITOR* editor);

//START For the file that is shown
/** @brief A setting, with what isn't imported yet. For a choice its index, or -1 if nothing is chosen. */
f64 panel_asset_inspector_setting_get(PANEL_ASSET_INSPECTOR_STATE* state, const char* key);
/** @brief @param number As above. */
void panel_asset_inspector_setting_set(PANEL_ASSET_INSPECTOR_STATE* state, const char* key, f64 number);
/** @brief The material in place of one in the model. ASSET_ID_NONE: the model's own. @param part "mat:Fur" */
void panel_asset_inspector_material_set(PANEL_ASSET_INSPECTOR_STATE* state, const char* part, ASSET_ID material);
/** @brief The events of an animation, with what isn't imported yet. @param part "anim:Walk" @returns How many there are. */
u32 panel_asset_inspector_events_get(PANEL_ASSET_INSPECTOR_STATE* state, const char* part, ANIMATION_EVENT out_events[ASSET_EVENTS_MAX]);
void panel_asset_inspector_events_set(PANEL_ASSET_INSPECTOR_STATE* state, const char* part, const ANIMATION_EVENT* events, u32 count);
b8 panel_asset_inspector_is_changed(const PANEL_ASSET_INSPECTOR_STATE* state);
void panel_asset_inspector_revert(PANEL_ASSET_INSPECTOR_STATE* state);
/** @brief Writes the changes, if there are some, and imports the file again. */
b8 panel_asset_inspector_import(struct EDITOR* editor);
/** @brief Reads what is shown again, if it is old. */
void panel_asset_inspector_refresh(struct EDITOR* editor);
//END For the file that is shown
