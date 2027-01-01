#pragma once
// Editor Animation Graph Panel (`editor_lib/src/panel_anim_graph.{h,c}`).
// Visual node-graph authoring for .y_anim_graph assets built on ywmaa_ui's ui_graph.c,
// with Pose DAG + State Machine views, Parameters/Masks/Graph sidebar, Context Inspector,
// 1D/2D blend visualizers, live preview highlighting, canonical ytext saving, and yundo.

#include <defines.h>
#include <assets/asset_handle.h>
#include <assets/asset_registry.h>
#include <io/vfs.h>
#include <math/math_types.h>

struct EDITOR;

#ifdef YUI_YWMAA
#include <animation/yanim_graph.h>
#include <core/yundo.h>
#include <ui/ui_graph.h>

#include "anim_graph_doc.h"

typedef struct PANEL_ANIM_GRAPH_STATE {
    char path[VFS_PATH_MAX];
    ASSET_ID asset_id;
    ANIM_GRAPH_HANDLE handle;
    ANIM_GRAPH_DOC* doc;
    char* current_text;
    char* saved_text;
    char* drag_before_text;
    b8 was_dragging_pose;
    b8 was_dragging_sm;
    b8 is_dirty;

    YUNDO* undo;
    u32 undo_type;

    b8 in_sm_view;
    u32 active_sm_node;
    UI_GRAPH_STATE pose_graph_ui;
    UI_GRAPH_STATE sm_graph_ui;
    b8 needs_frame_all;
    Vector2 frame_all_size;

    i32 selected_node;
    i32 selected_state;
    i32 selected_transition;
    i32 selected_mask;
    u32 left_tab;  // 0 = Parameters, 1 = Masks, 2 = Graph

    Vector2 add_menu_pos;
    Vector2 add_world_pos;
    b8 add_menu_requested;
    b8 add_at_pointer;
    b8 add_on_wire;  // at add_world_pos: the menu has a reroute
    b8 is_asking_arrange;
    b8 has_pending_drop;
    b8 pending_drop_is_sm;
    UI_GRAPH_LINK_DROP pending_drop;
    b8 is_valid;
    char status_msg[160];
    b8 is_hovered;

    // Text-input sync buffers for renaming selected entities cleanly.
    i32 rename_synced_node;
    char node_name_buf[ANIM_DOC_NAME_MAX];
    i32 rename_synced_state;
    char state_name_buf[ANIM_DOC_NAME_MAX];
    i32 rename_synced_mask;
    char mask_name_buf[ANIM_DOC_NAME_MAX];
    char param_name_bufs[ANIM_DOC_MAX_PARAMS][ANIM_DOC_NAME_MAX];
    b8 param_bufs_dirty;
    char new_marker_buf[ANIM_DOC_NAME_MAX];
    char add_filter[64];
} PANEL_ANIM_GRAPH_STATE;

void panel_anim_graph_init(PANEL_ANIM_GRAPH_STATE* state);
void panel_anim_graph_reset(PANEL_ANIM_GRAPH_STATE* state);
void panel_anim_graph_destroy(PANEL_ANIM_GRAPH_STATE* state);

b8 panel_anim_graph_open_path(struct EDITOR* editor, const char* path);
b8 panel_anim_graph_open_id(struct EDITOR* editor, ASSET_ID id);
b8 panel_anim_graph_file_new(struct EDITOR* editor, const char* folder, char out_path[VFS_PATH_MAX]);
b8 panel_anim_graph_save(struct EDITOR* editor);
b8 panel_anim_graph_undo(struct EDITOR* editor);
b8 panel_anim_graph_redo(struct EDITOR* editor);
b8 panel_anim_graph_is_unsaved(const struct EDITOR* editor);
b8 panel_anim_graph_wants_shortcuts(const struct EDITOR* editor);
void panel_anim_graph_code_unload(struct EDITOR* editor);
void panel_anim_graph_code_load(struct EDITOR* editor);
void panel_anim_graph_build(struct EDITOR* editor);

#else

typedef struct PANEL_ANIM_GRAPH_STATE {
    u8 unused;
} PANEL_ANIM_GRAPH_STATE;

static inline void panel_anim_graph_init(PANEL_ANIM_GRAPH_STATE* state) { (void)state; }
static inline void panel_anim_graph_reset(PANEL_ANIM_GRAPH_STATE* state) { (void)state; }
static inline void panel_anim_graph_destroy(PANEL_ANIM_GRAPH_STATE* state) { (void)state; }
static inline b8 panel_anim_graph_open_path(struct EDITOR* editor, const char* path) { (void)editor; (void)path; return false; }
static inline b8 panel_anim_graph_open_id(struct EDITOR* editor, ASSET_ID id) { (void)editor; (void)id; return false; }
static inline b8 panel_anim_graph_file_new(struct EDITOR* editor, const char* folder, char out_path[VFS_PATH_MAX]) { (void)editor; (void)folder; (void)out_path; return false; }
static inline b8 panel_anim_graph_save(struct EDITOR* editor) { (void)editor; return false; }
static inline b8 panel_anim_graph_undo(struct EDITOR* editor) { (void)editor; return false; }
static inline b8 panel_anim_graph_redo(struct EDITOR* editor) { (void)editor; return false; }
static inline b8 panel_anim_graph_is_unsaved(const struct EDITOR* editor) { (void)editor; return false; }
static inline b8 panel_anim_graph_wants_shortcuts(const struct EDITOR* editor) { (void)editor; return false; }
static inline void panel_anim_graph_code_unload(struct EDITOR* editor) { (void)editor; }
static inline void panel_anim_graph_code_load(struct EDITOR* editor) { (void)editor; }
static inline void panel_anim_graph_build(struct EDITOR* editor) { (void)editor; }

#endif

