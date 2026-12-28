#pragma once
// The scenes that are open, each in a tab over the Viewport. EDITOR has the one that is shown; everything of the others is kept
// here: the scene itself, its undo, what is selected and folded, and where the camera was. They stay in memory but are switched
// off, so they aren't drawn, and another tab is there at once. Those from the last time are only loaded when they are chosen.
// Inside a game there are none.

#include <defines.h>
#include <renderer/camera.h>

#include "edit_context.h"
#include "editor_scene_io.h"
#include "panel_scene_tree.h"

struct EDITOR;

typedef struct EDITOR_SCENE_TAB {
    b8 is_discarded;  // "Don't Save" was the answer, and what comes after the question hasn't happened yet

    //START Nothing for the tab that is shown: EDITOR has it then
    SCENE_TREE* tree;  // 0: only its file is known
    ENTITY_HANDLE root;
    YUNDO* journal;
    SCENE_UNDO* undo;
    EDIT_SELECTION selection;
    EDITOR_SCENE_IO io;
    PANEL_SCENE_TREE_STATE panel;
    Camera camera;
    f32 distance, fly_speed;
    b8 has_view, is_orthographic, is_from_axis;
    u32 material_undo_type;
    //END Nothing for the tab that is shown
} EDITOR_SCENE_TAB;

typedef struct EDITOR_SCENE_TABS {
    EDITOR_SCENE_TAB* items;  // darray. At least one while a project is open
    u32 shown;
    i32 wanted;     // chosen in this frame, or -1
    b8 wants_close; // the wanted one closes
    i32 back_to;    // shown again when a request that goes through the tabs is done, or -1
    i32 kept;       // all others are being closed, or -1
    char* saved;    // what is in .ywmaa/local.cfg
} EDITOR_SCENE_TABS;

/** @brief What a tab has, wherever it is. The pointers are for now only. */
typedef struct EDITOR_SCENE_OPEN {
    EDITOR_SCENE_IO* io;
    SCENE_TREE* tree;  // 0: not loaded
    ENTITY_HANDLE root;
    YUNDO* journal;
} EDITOR_SCENE_OPEN;

void editor_scene_tabs_init(struct EDITOR* editor);
void editor_scene_tabs_destroy(struct EDITOR* editor);
u32 editor_scene_tabs_count(const struct EDITOR* editor);
EDITOR_SCENE_OPEN editor_scene_tab_get(struct EDITOR* editor, u32 index);
/** @brief The tab with this file, or -1. */
i32 editor_scene_tab_find(struct EDITOR* editor, const char* path);
b8 editor_scene_tab_is_unsaved(struct EDITOR* editor, u32 index);
/** @brief Whether any scene, or a material, would lose something. */
b8 editor_scene_tabs_are_unsaved(struct EDITOR* editor);

//START At once, without asking. Not while panes are built: they hold on to the scene
/** @brief False: its file can't be read. The one before stays then. */
b8 editor_scene_tab_show(struct EDITOR* editor, u32 index);
/** @brief In a tab of its own, or the one where it is open already. A new scene that nobody has touched makes room. */
b8 editor_scene_tab_open(struct EDITOR* editor, const char* path);
b8 editor_scene_tab_new(struct EDITOR* editor);
b8 editor_scene_tab_inherit(struct EDITOR* editor, const char* path);
/** @brief The one that is shown. Without another one, a new scene takes its place. */
void editor_scene_tab_close(struct EDITOR* editor);
/** @brief All of them. Nothing is open then, until another project comes. */
void editor_scene_tabs_close_all(struct EDITOR* editor);
void editor_scene_tab_move(struct EDITOR* editor, u32 from, u32 to);
/** @brief Calls something for each loaded scene, while EDITOR has it. */
void editor_scene_tabs_each(struct EDITOR* editor, void (*visit)(struct EDITOR* editor, void* user), void* user);
/** @brief Those of the last time. False: there were none, or none can be read. */
b8 editor_scene_tabs_restore(struct EDITOR* editor);
//END At once, without asking

/** @brief The next or the one before, after the panes. */
void editor_scene_tabs_step(struct EDITOR* editor, i32 step);
void editor_scene_tabs_build(struct EDITOR* editor);
/** @brief Every frame, after the panes: does what was chosen, and keeps in mind what is open. */
void editor_scene_tabs_update(struct EDITOR* editor);
