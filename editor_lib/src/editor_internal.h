#pragma once

#include "edit_context.h"
#include "editor.h"
#include "editor_animation.h"
#include "editor_assets.h"
#include "editor_clipboard.h"
#include "editor_code.h"
#include "editor_code_files.h"
#include "editor_console.h"
#include "editor_game_lib.h"
#include "editor_gizmo.h"
#include "editor_keys.h"
#include "editor_materials.h"
#include "editor_memory_overlay.h"
#include "editor_new_project.h"
#include "editor_play.h"
#include "editor_preview.h"
#include "editor_scene_io.h"
#include "editor_scene_tabs.h"
#include "editor_scripts.h"
#include "editor_settings.h"
#include "editor_text_editor.h"
#include "editor_theme.h"
#include "editor_graph_add_menu.h"
#include "editor_graph_look.h"
#include "panel_anim_graph.h"
#include "panel_script_graph.h"
#include "panel_asset_browser.h"
#include "panel_asset_inspector.h"
#include "panel_export.h"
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
    EDITOR_PANE_EXPORT,
    EDITOR_PANE_ANIM_GRAPH,
    EDITOR_PANE_SCRIPT_GRAPH,
    EDITOR_PANE_SCRIPT_CODE,
    EDITOR_PANE_COUNT
} E_EDITOR_PANE;

#define EDITOR_DRAG_SCENE_TAB 0x53434E54u  // "SCNT": its place among the tabs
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
    EDITOR_NEW_PROJECT new_project;
    EDITOR_CODE_FILES code_files;
    EDITOR_TEXT_EDITOR_MENU text_editor_menu;

    EDIT_CONTEXT edit;  // the open scene, its own (is_document) or that of the game around it
    EDITOR_SCENE_IO scene_io;
    EDITOR_SCENE_TABS scene_tabs;  // the other scenes that are open
    EDITOR_GAME_LIB game_lib;
    EDITOR_SCRIPTS scripts;
    EDITOR_PLAY play;
    EDITOR_ASSETS assets;
    EDITOR_ANIMATION animation;
    EDITOR_PREVIEW preview;
    EDITOR_MATERIALS materials;
    SCENE_SURROUNDINGS surroundings;  // only for a scene of its own, not in a game
    char** copied_files;  // darray, see editor_clipboard.h
    EDITOR_COPY_QUESTION copy_question;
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
    u64 key_panes[EDITOR_KEY_PLACES];  // the boxes of editor_pane_key_get

    EDITOR_CONSOLE console;
    EDITOR_MEMORY_OVERLAY_STATE memory_overlay;
    PANEL_PROFILER_STATE profiler;
    PANEL_SCENE_TREE_STATE scene_tree_panel;
    PANEL_INSPECTOR_STATE inspector_panel;
    PANEL_ASSET_BROWSER_STATE asset_browser;
    PANEL_ASSET_INSPECTOR_STATE asset_inspector;
    PANEL_VIEWPORT_STATE viewport;
    PANEL_HELP_STATE help;
    PANEL_EXPORT_STATE export_panel;
    PANEL_ANIM_GRAPH_STATE anim_graph;
    PANEL_SCRIPT_GRAPH_STATE script_graph;
    EDITOR_GIZMO gizmo;
    b8 about_open;
    struct {
        b8 is_open;
        E_YVERSION_COMPAT compat;
        char project_version[YVERSION_STRING_MAX];
    } version_modal;
};

void editor_project_pane_build(EDITOR* editor);
/** @brief Makes a project in a folder and opens it. */
void editor_project_create(EDITOR* editor, const char* folder);
/** @brief Writes project.yproj if something in it changed. */
void editor_project_save(EDITOR* editor);
void editor_title_update(EDITOR* editor);
/** @brief Closes the one that is shown, without another one. See editor_scene_tab_close. */
void editor_scene_close(EDITOR* editor);
/** @brief If the scene that is open is the entry scene: looks at it from where it was seen last. */
void editor_entry_view_load(EDITOR* editor);
/** @brief Asks for a file. False if there is no dialog now. */
b8 editor_dialog_open(EDITOR* editor, E_EDITOR_DIALOG kind);
/** @brief The project's scenes as menu items, and one that opens the dialog. @returns The path that was chosen, or 0. */
const char* editor_scene_items_build(EDITOR* editor, E_EDITOR_DIALOG dialog);
void editor_scenes_find(EDITOR* editor);
void editor_scenes_clear(EDITOR* editor);

/** @brief Whether keys go to a text field. */
b8 editor_is_typing(void);
/** @brief How much of a game's window the editor covers on the left, in UI units. */
f32 editor_game_panel_width(const EDITOR* editor);

b8 editor_undo(EDITOR* editor);
b8 editor_redo(EDITOR* editor);

//START The panes for the scene, with what only the editor has (editor_context.c)
/** @brief What its EDIT_CONTEXT can ask for. */
void editor_context_init(EDITOR* editor);
void editor_scene_tree_pane_build(EDITOR* editor);
/** @brief The Inspector, of the asset or the entities that were chosen last. */
void editor_inspector_pane_build(EDITOR* editor);
void editor_inspector_popups_build(EDITOR* editor);
//END The panes for the scene
