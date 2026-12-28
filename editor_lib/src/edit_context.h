#pragma once
// What panes for editing a scene share: the scene, what is selected in it, and undo. The editor has one, and any program can have
// one too, for a level builder in a game or a tool of its own. Then it takes the panes that it needs, such as panel_scene_tree.h
// and panel_inspector.h, without the rest of the editor:
//
//     EDIT_CONTEXT edit = {0};
//     edit_context_open(&edit, tree, ENTITY_HANDLE_INVALID, false);
//     ...
//     panel_scene_tree_build(&edit, &tree_panel, 0);      // every frame, each inside a box of the program's UI
//     panel_inspector_build(&edit, &inspector, 0);
//     panel_inspector_popups_build(&edit, &inspector, 0); // after all panels
//     if (ctrl_z) edit_undo(&edit);
//     ...
//     edit_context_close(&edit);    // before the tree goes
//     edit_context_destroy(&edit);
//
// They need the ywmaa UI. Everything here belongs to the thread that builds the UI. At first this is only for programs that are
// built together with this version of the engine: the structs can change.

#include <core/yundo.h>
#include <defines.h>
#include <scene/scene_copy.h>
#include <scene/scene_tree.h>
#include <scene/scene_undo.h>

#include "edit_assets.h"

struct UI_BOX;
typedef struct EDIT_CONTEXT EDIT_CONTEXT;

#define EDIT_SCENE_ENDING ".y_scene"

typedef struct EDIT_SELECTION {
    ENTITY_HANDLE* entities;
    u32 count;
    u32 capacity;
    ENTITY_HANDLE primary;  // the last one
} EDIT_SELECTION;

//START What the program around it can do
typedef enum E_EDIT_REQUEST {
    EDIT_REQUEST_SCENE_OPEN = 1 << 0,  // path: the scene that an entity comes from
    EDIT_REQUEST_SCENE_MAKE = 1 << 1,  // entity: becomes a scene of its own
    EDIT_REQUEST_ASSET_SHOW = 1 << 2,  // path
    EDIT_REQUEST_HELP = 1 << 3,        // component
} E_EDIT_REQUEST;

typedef struct EDIT_REQUEST {
    E_EDIT_REQUEST kind;
    const char* path;  // only during the call
    ENTITY_HANDLE entity;
    COMPONENT_ID component;
} EDIT_REQUEST;

typedef enum E_EDIT_EVENT {
    EDIT_EVENT_CHOSEN,        // somebody chose entities, maybe the same ones again
    EDIT_EVENT_FINISH,        // something else begins: end what is being dragged
    EDIT_EVENT_PASTE_BEGINS,
    EDIT_EVENT_PASTED,        // there are new entities, maybe of other scenes
    EDIT_EVENT_PASTE_FAILED,  // text says it for people. Without this callback a toast shows it
} E_EDIT_EVENT;

/** @brief All 0 is fine: then the panes have no buttons for what only a whole editor can do. */
typedef struct EDIT_HOST {
    u32 requests;  // bits of E_EDIT_REQUEST that it can do
    void (*request)(EDIT_CONTEXT* context, const EDIT_REQUEST* request, void* user);
    void (*event)(EDIT_CONTEXT* context, E_EDIT_EVENT event, const char* text, void* user);
    /** @brief Asked when copies are in their place. False takes them away again, such as a scene in itself. */
    b8 (*can_paste)(EDIT_CONTEXT* context, void* user);
    /** @brief For the field of an asset, after it was built: something of the program's own that is dragged onto it. True if id is another one now. */
    b8 (*asset_drop)(EDIT_CONTEXT* context, struct UI_BOX* box, const ASSET_SLOT* slot, ASSET_ID* id, void* user);
    /** @brief Below the field of an entity's material, such as for its values. @param key Another one for each field. */
    void (*material_below_build)(EDIT_CONTEXT* context, u64 key, ASSET_ID material, void* user);
    void* user;
} EDIT_HOST;
//END What the program around it can do

struct EDIT_CONTEXT {
    SCENE_TREE* tree;    // 0: no scene is open
    ENTITY_HANDLE root;  // new entities are below it. None in a running game, where they are at the top
    b8 is_document;      // the tree is one scene, as in a file, with everything below root. What comes from other scenes can go back to them
    YUNDO* journal;
    SCENE_UNDO* undo;
    EDIT_SELECTION selection;
    SCENE_COPY** copied;  // entities, a darray. They stay while other scenes are opened
    EDIT_ASSETS assets;
    EDIT_HOST host;

    /** @brief The box whose slider or number is being dragged. The journal has one group open for it, whichever pane it is in. */
    u64 drag_box;
    //START Panes compare them with their own, and forget what is old
    u32 scene_revision, undo_revision, finish_revision;
    //END Panes compare them with their own
};

/**
 * @brief Begins to edit a tree, which stays the program's. What was open before is closed.
 * @param root Can be none.
 * @returns False if the tree has undo already, as only one context can be open for it.
 */
b8 edit_context_open(EDIT_CONTEXT* context, SCENE_TREE* tree, ENTITY_HANDLE root, b8 is_document);
/** @brief Before the tree goes. Ends undo and forgets the selection, but not what was copied. */
void edit_context_close(EDIT_CONTEXT* context);
/** @brief Closes it and frees everything. */
void edit_context_destroy(EDIT_CONTEXT* context);

//START Undo
b8 edit_undo(EDIT_CONTEXT* context);
b8 edit_redo(EDIT_CONTEXT* context);
/** @brief Ends what is being dragged or typed in all panes. Before anything that is a step of its own. */
void edit_finish(EDIT_CONTEXT* context);
/** @brief Only the group of drag_box. */
void edit_drag_end(EDIT_CONTEXT* context);
//START For panes: what is changed while a slider or number is held is one step
void edit_drag_begin(EDIT_CONTEXT* context, u64 box, const char* label);
/** @brief After a slider or number was built. @returns Whether its group is open, so that a change goes into it. */
b8 edit_drag_continue(EDIT_CONTEXT* context, const struct UI_BOX* box, const char* label);
/** @brief After its change: ends the group if it was let go. */
void edit_drag_commit(EDIT_CONTEXT* context, const struct UI_BOX* box);
/** @brief After all of them: ends a group whose box isn't held anymore, such as when it is gone. */
void edit_drag_end_if_over(EDIT_CONTEXT* context);
//END For panes
//END Undo

//START Selection
void edit_selection_clear(EDIT_CONTEXT* context);
/** @brief Only this one. An invalid handle: none. */
void edit_selection_set(EDIT_CONTEXT* context, ENTITY_HANDLE entity);
void edit_selection_add(EDIT_CONTEXT* context, ENTITY_HANDLE entity);
void edit_selection_toggle(EDIT_CONTEXT* context, ENTITY_HANDLE entity);
b8 edit_selection_contains(const EDIT_CONTEXT* context, ENTITY_HANDLE entity);
/** @brief Forgets entities that are gone. The panes do it in every frame. */
void edit_selection_prune(EDIT_CONTEXT* context);
//END Selection

//START Changes, each as one step for undo
typedef enum E_EDIT_PRESET {
    EDIT_PRESET_EMPTY = 0,
    EDIT_PRESET_MESH,
    EDIT_PRESET_DIR_LIGHT,
    EDIT_PRESET_POINT_LIGHT,
    EDIT_PRESET_CAMERA,
    EDIT_PRESET_SOUND,
    EDIT_PRESET_TEXT,
    EDIT_PRESET_COUNT
} E_EDIT_PRESET;
const char* edit_preset_name(E_EDIT_PRESET preset);

/** @brief Makes an entity and selects it. @param parent None: below root. */
ENTITY_HANDLE edit_create(EDIT_CONTEXT* context, E_EDIT_PRESET preset, ENTITY_HANDLE parent);
/** @param position In the world. 0: where its parent is. */
ENTITY_HANDLE edit_create_at(EDIT_CONTEXT* context, E_EDIT_PRESET preset, ENTITY_HANDLE parent, const Vector3* position);
/** @brief Everything selected, without root. */
void edit_selection_delete(EDIT_CONTEXT* context);
b8 edit_rename(EDIT_CONTEXT* context, ENTITY_HANDLE entity, const char* name);
/** @brief Shows or hides its mesh, or without one all below it. */
b8 edit_visibility_toggle(EDIT_CONTEXT* context, ENTITY_HANDLE entity);
/** @brief The same, but says which. For several at once, inside a group. */
b8 edit_visibility_set(EDIT_CONTEXT* context, ENTITY_HANDLE entity, b8 is_hidden);
/** @brief If it is one of the selected ones, all of them. @param before The sibling after it, or none. */
b8 edit_reparent(EDIT_CONTEXT* context, ENTITY_HANDLE entity, ENTITY_HANDLE parent, ENTITY_HANDLE before);
/** @brief Whether edit_reparent would move anything there: not into itself. */
b8 edit_can_reparent(const EDIT_CONTEXT* context, ENTITY_HANDLE entity, ENTITY_HANDLE parent);
/** @brief Everything as in the scene that the entity comes from. Only in a document. */
b8 edit_instance_revert(EDIT_CONTEXT* context, ENTITY_HANDLE instance_root);
//END Changes

//START Copy, cut, paste and duplicate, of the selected entities (edit_clipboard.c)
b8 edit_can_copy(const EDIT_CONTEXT* context);
b8 edit_can_cut(const EDIT_CONTEXT* context);
b8 edit_can_paste(const EDIT_CONTEXT* context);
b8 edit_can_duplicate(const EDIT_CONTEXT* context);
b8 edit_copy(EDIT_CONTEXT* context);
b8 edit_cut(EDIT_CONTEXT* context);
/** @brief Next to the selected one, or at the end of the scene. */
b8 edit_paste(EDIT_CONTEXT* context);
b8 edit_paste_below(EDIT_CONTEXT* context, ENTITY_HANDLE parent);
/** @brief Each copy right behind the first one. */
b8 edit_duplicate(EDIT_CONTEXT* context);
void edit_copied_clear(EDIT_CONTEXT* context);
//END Copy, cut, paste and duplicate

//START For panes
b8 edit_host_can(const EDIT_CONTEXT* context, E_EDIT_REQUEST kind);
void edit_host_request(EDIT_CONTEXT* context, EDIT_REQUEST request);
void edit_host_event(EDIT_CONTEXT* context, E_EDIT_EVENT event, const char* text);
/** @brief Its name, or what it is if it has none. */
void edit_entity_name(const SCENE_TREE* tree, ENTITY_HANDLE entity, char* out_name, u32 capacity);
/** @brief Of dragged entities, whose number is edit_entity_pack. Another one for each tree, so that they can't be dropped in the wrong one. */
u32 edit_drag_type(const EDIT_CONTEXT* context);
#define EDIT_NAME_SIZE 256
/** @brief "Crate" and "Crate 2" are followed by "Crate 3": the start of a name, and the number to begin with. */
u32 edit_name_split(const char* name, u64 length, char out_start[EDIT_NAME_SIZE]);
/** @brief Whether a part is in a text, without looking at the case of letters. An empty one always is. */
b8 edit_text_has(const char* text, const char* part);

static inline u64 edit_entity_pack(ENTITY_HANDLE entity) {
    return ((u64)entity.generation << 32) | (u64)entity.index;
}

static inline ENTITY_HANDLE edit_entity_unpack(u64 packed) {
    return (ENTITY_HANDLE){.index = (u32)(packed & 0xFFFFFFFFu), .generation = (u32)(packed >> 32)};
}
//END For panes
