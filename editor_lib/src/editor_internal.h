#pragma once

#include "editor.h"
#include "editor_animation.h"
#include "editor_assets.h"
#include "editor_clipboard.h"
#include "editor_console.h"
#include "editor_game_lib.h"
#include "editor_gizmo.h"
#include "editor_materials.h"
#include "editor_memory_overlay.h"
#include "editor_play.h"
#include "editor_preview.h"
#include "editor_scene_io.h"
#include "editor_settings.h"
#include "editor_theme.h"
#include "panel_asset_browser.h"
#include "panel_asset_inspector.h"
#include "panel_help.h"
#include "panel_inspector.h"
#include "panel_profiler.h"
#include "panel_scene_tree.h"
#include "panel_viewport.h"

#include <core/yundo.h>
#include <input/input.h>
#include <scene/scene_surroundings.h>
#include <scene/scene_tree.h>
#include <scene/scene_undo.h>
#include <ui/ui_dock.h>

// Saved in layouts: a pane keeps its number, and new ones go at the end.
typedef enum E_EDITOR_PANE {
    EDITOR_PANE_PROJECT = 0,
    EDITOR_PANE_CONSOLE,
    EDITOR_PANE_PROFILER,
    EDITOR_PANE_SCENE_TREE,
    EDITOR_PANE_INSPECTOR,
    EDITOR_PANE_VIEWPORT,  // not inside a game, which shows its own view
    EDITOR_PANE_ASSETS,
    EDITOR_PANE_HELP,
    EDITOR_PANE_COUNT
} E_EDITOR_PANE;

#define EDITOR_DRAG_ENTITY 0x454E5454u  // "ENTT"
#define EDITOR_DRAG_ASSET 0x41535354u   // "ASST": files and folders, see EDITOR_ASSETS.dragged

typedef enum E_EDITOR_DIALOG {
    EDITOR_DIALOG_PROJECT_OPEN = 0,
    EDITOR_DIALOG_PROJECT_NEW,
    EDITOR_DIALOG_SCENE_OPEN,
    EDITOR_DIALOG_SCENE_INHERIT,
    EDITOR_DIALOG_SCENE_ADD,
    EDITOR_DIALOG_SCENE_SAVE,
    EDITOR_DIALOG_BRANCH_SAVE,
} E_EDITOR_DIALOG;

typedef struct EDITOR_SCENE_LIST {
    char** paths;  // darrays
    ASSET_ID* ids;
} EDITOR_SCENE_LIST;

typedef struct EDITOR_SELECTION {
    ENTITY_HANDLE* entities;
    u32 count;
    u32 capacity;
    ENTITY_HANDLE primary;
} EDITOR_SELECTION;

struct EDITOR {
    b8 is_embedded;
    b8 is_open;
    EDITOR_SETTINGS settings;
    EDITOR_SETTINGS settings_saved;
    //START Its own look, see theme_update
    b8 is_theme_set;
    b8 is_light;  // what the system wants
    E_EDITOR_THEME theme_shown;
    E_EDITOR_DENSITY density_shown;
    UI_THEME theme;
    Color backdrop;  // behind the panes
    //END Its own look
    char message[256];  // on the start screen

    b8 has_project;
    PROJECT project;
    PROJECT project_saved;
    EDITOR_SCENE_LIST scenes;

    SCENE_TREE* scene_tree;
    b8 owns_scene;
    ENTITY_HANDLE scene_root;
    YUNDO* undo_journal;
    SCENE_UNDO* scene_undo;
    EDITOR_SELECTION selection;
    EDITOR_SCENE_IO scene_io;
    EDITOR_GAME_LIB game_lib;
    EDITOR_PLAY play;
    EDITOR_ASSETS assets;
    EDITOR_MATERIALS materials;
    EDITOR_ANIMATION animation;
    EDITOR_PREVIEW preview;
    SCENE_SURROUNDINGS surroundings;  // only for a scene of its own, not in a game
    EDITOR_CLIPBOARD clipboard;
    char title[VFS_PATH_MAX];  // the window's, as it is shown

    UI_DOCK_SPACE dock;
    UI_DOCK_SPACE dock_seen;  // to notice changes cheaply
    char layout_saved[EDITOR_LAYOUT_MAX];

    u32 dialog;  // the file dialog that is open, or 0
    E_EDITOR_DIALOG dialog_kind;
    ENTITY_HANDLE dialog_entity;  // where a scene is added, or what becomes one
    b8 is_answered;
    char pending_path[VFS_PATH_MAX];  // what it answered, "" if it was cancelled

    E_KEYS shortcut;  // pressed with Ctrl since the last frame, or 0
    b8 shortcut_shift;
    b8 key_shift, key_control, key_alt;  // when the last key went down: by the next frame they can be up again

    EDITOR_CONSOLE console;
    EDITOR_MEMORY_OVERLAY_STATE memory_overlay;
    PANEL_PROFILER_STATE profiler;
    PANEL_SCENE_TREE_STATE scene_tree_panel;
    PANEL_INSPECTOR_STATE inspector_panel;
    PANEL_ASSET_BROWSER_STATE asset_browser;
    PANEL_ASSET_INSPECTOR_STATE asset_inspector;
    PANEL_VIEWPORT_STATE viewport;
    PANEL_HELP_STATE help;
    EDITOR_GIZMO gizmo;
};

void editor_project_pane_build(EDITOR* editor);
/** @brief Makes a project in a folder and opens it. */
void editor_project_create(EDITOR* editor, const char* folder);
/** @brief Writes project.yproj if something in it changed. */
void editor_project_save(EDITOR* editor);
void editor_title_update(EDITOR* editor);
void editor_scene_close(EDITOR* editor);
/** @brief Asks for a file. False if there is no dialog now. */
b8 editor_dialog_open(EDITOR* editor, E_EDITOR_DIALOG kind);
/** @brief The project's scenes as menu items, and one that opens the dialog. @returns The path that was chosen, or 0. */
const char* editor_scene_items_build(EDITOR* editor, E_EDITOR_DIALOG dialog);
void editor_scenes_find(EDITOR* editor);
void editor_scenes_clear(EDITOR* editor);

// Selection helpers.
void editor_selection_clear(EDITOR* editor);
void editor_selection_set(EDITOR* editor, ENTITY_HANDLE entity);
void editor_selection_add(EDITOR* editor, ENTITY_HANDLE entity);
void editor_selection_toggle(EDITOR* editor, ENTITY_HANDLE entity);
b8 editor_selection_contains(const EDITOR* editor, ENTITY_HANDLE entity);
void editor_selection_prune(EDITOR* editor);
void editor_selection_remap(EDITOR* editor);
void editor_selection_destroy(EDITOR* editor);

/** @brief Whether keys go to a text field. */
b8 editor_is_typing(void);
/** @brief How much of a game's window the editor covers on the left, in UI units. */
f32 editor_game_panel_width(const EDITOR* editor);


// Undo/redo & shared scene actions.
b8 editor_undo(EDITOR* editor);
b8 editor_redo(EDITOR* editor);
void editor_entity_display_name(const SCENE_TREE* tree, ENTITY_HANDLE entity, char* out_buf, u32 capacity);
void editor_selection_delete(EDITOR* editor);
void editor_selection_rename_begin(EDITOR* editor);
/** @brief Everything as in the scene that the entity comes from, with undo. */
b8 editor_instance_revert(EDITOR* editor, ENTITY_HANDLE instance_root);

static inline u64 editor_pack_entity(ENTITY_HANDLE entity) {
    return ((u64)entity.generation << 32) | (u64)entity.index;
}

static inline ENTITY_HANDLE editor_unpack_entity(u64 packed) {
    return (ENTITY_HANDLE){.index = (u32)(packed & 0xFFFFFFFFu), .generation = (u32)(packed >> 32)};
}
