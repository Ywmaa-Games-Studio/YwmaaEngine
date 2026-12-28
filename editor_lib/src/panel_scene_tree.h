#pragma once
// The entities of an EDIT_CONTEXT (edit_context.h) as a tree: folding, searching, showing and hiding, moving by dragging, renaming,
// selecting several, and making new ones. The editor's pane, and one for any other program, which can say in a config what is
// shown and add things of its own.

#include <defines.h>
#include <scene/scene_tree.h>

#include "edit_context.h"

typedef struct SCENE_TREE_ROW {
    ENTITY_HANDLE entity;
    ENTITY_HANDLE parent;  // in the scene. It has no row itself if it is filtered out
    u32 depth;
    b8 has_children;
    b8 is_collapsed;
    b8 has_mesh;
    b8 is_hidden;
    u32 lines;  // editor_tree_lines_next
} SCENE_TREE_ROW;

typedef struct SCENE_TREE_STACK_ITEM {
    ENTITY_HANDLE entity;
    ENTITY_HANDLE parent;
    u32 depth;
    u32 parent_row;
} SCENE_TREE_STACK_ITEM;

/** @brief What a menu or a drop wants, done after the list. */
typedef struct SCENE_TREE_PENDING {
    b8 creates, moves, toggles_visibility, deletes;
    u32 preset;  // an E_EDIT_PRESET
    ENTITY_HANDLE create_parent;
    ENTITY_HANDLE moved, new_parent, new_before;
    ENTITY_HANDLE visibility_entity;
    ENTITY_HANDLE revert;
    u32 edit;  // cut, copy, paste and duplicate
    ENTITY_HANDLE edit_entity;
} SCENE_TREE_PENDING;

/** @brief Each pane has its own. All 0 at the start. */
typedef struct PANEL_SCENE_TREE_STATE {
    char search[128];
    u32 scene_revision, undo_revision;  // of the EDIT_CONTEXT, when it was looked at last

    //START Kept from frame to frame, so that nothing is allocated while nothing changes
    SCENE_TREE_ROW* rows;
    u32* row_parents;
    u32 row_count;
    u32 row_capacity;
    u32 total_count;  // also those that are folded or not searched for
    SCENE_TREE_STACK_ITEM* stack;
    u32 stack_capacity;
    ENTITY_HANDLE* roots;
    u32 root_capacity;
    u8* match_flags;
    u32 match_capacity;
    //END Kept from frame to frame

    ENTITY_HANDLE* collapsed;  // the others are unfolded
    u32 collapsed_count;
    u32 collapsed_capacity;

    ENTITY_HANDLE rename_entity;
    char rename_buf[128];
    b8 rename_focus_pending;
    b8 rename_active;

    SCENE_TREE_PENDING pending;
    ENTITY_HANDLE shown_selection;  // the selected entity that the list was last scrolled to
    Vector2 add_popup_anchor;
    b8 wants_add, wants_selection_shown;
    //START A closed entity that something is held over opens
    ENTITY_HANDLE drop_over;
    f64 drop_over_since;  // UI_CONTEXT.time
    //END A closed entity that something is held over opens
    //START Hiding and showing several, by pulling over their eyes
    u64 eye;  // the box where it began, 0: none
    b8 eye_hides;
    f32 eye_y;  // the pointer in the last frame
    //END Hiding and showing several
} PANEL_SCENE_TREE_STATE;

typedef enum E_SCENE_TREE_DROP_AT {
    SCENE_TREE_DROP_INTO = 0,  // the middle of a row: its last child. Also the empty place
    SCENE_TREE_DROP_ABOVE,     // its upper edge
    SCENE_TREE_DROP_BELOW,     // its lower edge, or left of its name: below one of those that it is in
    SCENE_TREE_DROP_ON         // for the entity itself, such as a material. Only drop_build sets it
} E_SCENE_TREE_DROP_AT;

/** @brief Something of the program's own is dragged over a row, or over the empty place below them. */
typedef struct SCENE_TREE_DROP {
    struct UI_BOX* box;    // for ui_drop_target
    ENTITY_HANDLE entity;  // of the row. None: the empty place
    E_SCENE_TREE_DROP_AT at;  // what is shown
    ENTITY_HANDLE parent;  // where it goes
    ENTITY_HANDLE before;  // the sibling after it, or none: at the end
} SCENE_TREE_DROP;

#define EDIT_PRESET_BIT(preset) (1u << (preset))

/** @brief 0, for all of it or for a part, is as in the editor. The functions may change the scene at once. */
typedef struct PANEL_SCENE_TREE_CONFIG {
    const char* key;  // another one for each, if there are several in one box of the UI
    /**
     * @brief False filters it out. What is below it is still shown, and moves up in the list. The scene stays as it is.
     * Moving, copying and deleting an entity still takes everything below it along, also what is filtered out.
     */
    b8 (*shows_entity)(EDIT_CONTEXT* context, ENTITY_HANDLE entity, void* user);
    u32 presets;  // EDIT_PRESET_BIT of those that can be made. 0: all
    /** @brief More items for making something, such as with ui_menu_item. @param parent Where it goes, or none. */
    void (*create_menu_build)(EDIT_CONTEXT* context, ENTITY_HANDLE parent, void* user);
    /** @brief Items at the top of the menu of an entity. */
    void (*entity_menu_build)(EDIT_CONTEXT* context, ENTITY_HANDLE entity, void* user);
    /** @brief Buttons at the end of a row: editor_row_button (editor_theme.h) has the right size. True if one was pressed. */
    b8 (*row_build)(EDIT_CONTEXT* context, ENTITY_HANDLE entity, void* user);
    /** @brief Takes what is dropped. True while something is over it that fits: it is marked then. */
    b8 (*drop_build)(EDIT_CONTEXT* context, SCENE_TREE_DROP* drop, void* user);
    b8 keys_by_pointer;  // the arrows are for it while the pointer is over it, not only after a click
    b8 ignores_keys;     // in this frame: they mean something else, with Alt
    b8 is_readonly;  // only looking and selecting
    void* user;
} PANEL_SCENE_TREE_CONFIG;

void panel_scene_tree_init(PANEL_SCENE_TREE_STATE* state);
void panel_scene_tree_destroy(PANEL_SCENE_TREE_STATE* state);
/** @brief Every frame. It fills the box that it is in. @param config Can be 0. */
void panel_scene_tree_build(EDIT_CONTEXT* context, PANEL_SCENE_TREE_STATE* state, const PANEL_SCENE_TREE_CONFIG* config);

/** @brief Menu items for making an entity. @param presets EDIT_PRESET_BIT of those that are shown, 0: all. @returns True when one was chosen. */
b8 panel_scene_tree_presets_build(u32 presets, E_EDIT_PRESET* out_preset);

/** @brief Opens the menu of "+" at the pointer, with the next frame of the pane. */
void panel_scene_tree_add_open(PANEL_SCENE_TREE_STATE* state);
/** @brief Unfolds what the selected entity is in, and scrolls to it. */
void panel_scene_tree_selection_show(PANEL_SCENE_TREE_STATE* state);
void panel_scene_tree_collapse(PANEL_SCENE_TREE_STATE* state, ENTITY_HANDLE entity);
void panel_scene_tree_rename_begin(const EDIT_CONTEXT* context, PANEL_SCENE_TREE_STATE* state, ENTITY_HANDLE entity);
/** @brief Notices another scene, and entities that came back by undo. panel_scene_tree_build does it, too. */
void panel_scene_tree_sync(const EDIT_CONTEXT* context, PANEL_SCENE_TREE_STATE* state);
/** @brief Only the rows, without UI, for tests. */
void panel_scene_tree_refresh(EDIT_CONTEXT* context, PANEL_SCENE_TREE_STATE* state, const PANEL_SCENE_TREE_CONFIG* config);
