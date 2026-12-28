#pragma once
// Scene Tree panel: displays a SCENE_TREE's Hierarchy with expand/collapse, search filter,
// visibility eye toggle, drag-and-drop reparenting, inline rename, multi-selection, and preset creation.

#include <defines.h>
#include <io/vfs.h>
#include <scene/scene_tree.h>

struct EDITOR;
struct SCENE_UNDO;

typedef enum E_EDITOR_PRESET {
    EDITOR_PRESET_EMPTY = 0,
    EDITOR_PRESET_MESH,
    EDITOR_PRESET_DIR_LIGHT,
    EDITOR_PRESET_POINT_LIGHT,
    EDITOR_PRESET_CAMERA,
    EDITOR_PRESET_SOUND,
    EDITOR_PRESET_TEXT,
    EDITOR_PRESET_COUNT
} E_EDITOR_PRESET;

typedef struct SCENE_TREE_ROW {
    ENTITY_HANDLE entity;
    ENTITY_HANDLE parent;
    u32 depth;
    b8 has_children;
    b8 is_collapsed;
    b8 has_mesh;
    b8 is_hidden;
} SCENE_TREE_ROW;

typedef struct SCENE_TREE_STACK_ITEM {
    ENTITY_HANDLE entity;
    ENTITY_HANDLE parent;
    u32 depth;
    u32 parent_row;
} SCENE_TREE_STACK_ITEM;

typedef struct PANEL_SCENE_TREE_STATE {
    char search[128];

    // Persistent flattened row list (zero steady-state allocations).
    SCENE_TREE_ROW* rows;
    u32* row_parents;
    u32 row_count;
    u32 row_capacity;

    // Persistent DFS/filter scratch buffers.
    SCENE_TREE_STACK_ITEM* stack;
    u32 stack_capacity;
    ENTITY_HANDLE* roots;
    u32 root_capacity;
    u8* match_flags;
    u32 match_capacity;
    ENTITY_HANDLE* action_buf;
    u32 action_capacity;

    // Collapsed entity handles (default expanded).
    ENTITY_HANDLE* collapsed;
    u32 collapsed_count;
    u32 collapsed_capacity;

    // Inline rename state.
    ENTITY_HANDLE rename_entity;
    char rename_buf[128];
    b8 rename_focus_pending;
    b8 rename_active;

    // Deferred structural actions executed after the virtualized list loop.
    b8 pending_spawn;
    E_EDITOR_PRESET pending_preset;
    ENTITY_HANDLE pending_spawn_parent;

    b8 pending_reparent;
    ENTITY_HANDLE pending_dragged;
    ENTITY_HANDLE pending_target_parent;
    ENTITY_HANDLE pending_before_sibling;

    b8 pending_toggle_vis;
    ENTITY_HANDLE pending_vis_entity;

    b8 pending_unparent;
    ENTITY_HANDLE pending_unparent_entity;

    b8 pending_delete;

    // Scenes in this one, or to make one of a part of it.
    ENTITY_HANDLE pending_revert;
    char pending_add[VFS_PATH_MAX];
    ENTITY_HANDLE pending_add_parent;
    u32 pending_edit;  // an E_TREE_EDIT
    ENTITY_HANDLE pending_edit_entity;
    b8 pending_drop;  // of assets
    ENTITY_HANDLE pending_drop_parent, pending_drop_before;

    // The selected entity that the list was last scrolled to.
    ENTITY_HANDLE shown_selection;

    // Add popup anchor (updated when '+' button is clicked).
    Vector2 add_popup_anchor;
} PANEL_SCENE_TREE_STATE;

void panel_scene_tree_init(PANEL_SCENE_TREE_STATE* state);
void panel_scene_tree_reset(PANEL_SCENE_TREE_STATE* state);
void panel_scene_tree_destroy(PANEL_SCENE_TREE_STATE* state);
void panel_scene_tree_remap(PANEL_SCENE_TREE_STATE* state, const struct SCENE_UNDO* undo);

void panel_scene_tree_collapse(PANEL_SCENE_TREE_STATE* state, ENTITY_HANDLE entity);

void panel_scene_tree_rename_begin(struct EDITOR* editor, ENTITY_HANDLE entity);
void panel_scene_tree_delete_selection(struct EDITOR* editor);
ENTITY_HANDLE panel_scene_tree_spawn_preset(struct EDITOR* editor, E_EDITOR_PRESET preset, ENTITY_HANDLE parent);
b8 panel_scene_tree_toggle_visibility(struct EDITOR* editor, ENTITY_HANDLE entity);
b8 panel_scene_tree_reparent(struct EDITOR* editor, ENTITY_HANDLE dragged, ENTITY_HANDLE target_parent, ENTITY_HANDLE before_sibling);
b8 panel_scene_tree_rename_commit(struct EDITOR* editor, ENTITY_HANDLE entity, const char* new_name);

// Exposed for headless tests to rebuild rows directly.
void panel_scene_tree_refresh(PANEL_SCENE_TREE_STATE* state, const SCENE_TREE* tree, ENTITY_HANDLE scene_root);
void panel_scene_tree_build(struct EDITOR* editor);
