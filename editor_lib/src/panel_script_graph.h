#pragma once
// Editor Visual Script Graph Panel (`editor_lib/src/panel_script_graph.{h,c}`).
// Live bi-directional visual node-graph view over `.yscript` assets built on ywmaa_ui's ui_graph.c
// and engine/src/scripting/yscript_graph_bridge.h.
// Never introduces a separate logic file: graph edits emit canonical `.yscript` live, and text or
// external edits rebuild/diff the graph live with lossless Code/Expression fallback nodes, compact
// `# @layout` metadata, color-coded flow vs. data sockets, live execution highlighting, and yundo.

#include <defines.h>
#include <assets/asset_handle.h>
#include <assets/asset_registry.h>
#include <io/vfs.h>
#include <math/math_types.h>
#include <scripting/yscript_graph_bridge.h>

struct EDITOR;
struct SCRIPT_HOST;

#if defined(YUI_YWMAA) && defined(YSCRIPT_GRAPH_ENABLED) && YSCRIPT_GRAPH_ENABLED
#include <core/yundo.h>
#include <ui/ui_graph.h>

typedef struct PANEL_SCRIPT_GRAPH_STATE {
    char path[VFS_PATH_MAX];
    ASSET_ID asset_id;
    u32 file_watch;

    YSCRIPT_GRAPH* graph;
    char* current_text;
    char* saved_text;
    char* drag_before_text;
    b8 is_dirty;
    b8 was_dragging;
    b8 is_hovered;
    b8 needs_frame_all;
    b8 show_code_view;

    YUNDO* undo;
    u32 undo_type;

    UI_GRAPH_STATE graph_ui;
    u32 selected_node_id;
    i32 selected_var;

    Vector2 add_menu_pos;
    Vector2 add_world_pos;
    b8 add_menu_requested;
    b8 add_at_pointer;
    char status_msg[192];

    // Live split Code View edit buffer synced bi-directionally with the graph.
    char* code_buf;
    u32 code_buf_cap;
    b8 code_buf_dirty;

    // Inspector sync buffers for the currently selected node & new variable form.
    u32 synced_node_id;
    char node_name_buf[YSGRAPH_NAME_MAX];
    char node_code_buf[512];
    char pin_default_bufs[YSGRAPH_MAX_PINS][128];
    char new_var_name[YSGRAPH_NAME_MAX];
    char new_var_init[64];
    i32 new_var_type;

    // Live execution highlighting state.
    struct SCRIPT_HOST* live_host;
    u64 last_trace_seq;
    u64 last_test_fuel;
    char last_test_msg[160];
} PANEL_SCRIPT_GRAPH_STATE;

void panel_script_graph_init(PANEL_SCRIPT_GRAPH_STATE* state);
void panel_script_graph_reset(PANEL_SCRIPT_GRAPH_STATE* state);
void panel_script_graph_destroy(PANEL_SCRIPT_GRAPH_STATE* state);

b8 panel_script_graph_open_path(struct EDITOR* editor, const char* path);
b8 panel_script_graph_open_id(struct EDITOR* editor, ASSET_ID id);
b8 panel_script_graph_save(struct EDITOR* editor);
b8 panel_script_graph_undo(struct EDITOR* editor);
b8 panel_script_graph_redo(struct EDITOR* editor);
b8 panel_script_graph_is_unsaved(const struct EDITOR* editor);
b8 panel_script_graph_wants_shortcuts(const struct EDITOR* editor);
void panel_script_graph_file_changed(struct EDITOR* editor, u32 watch);

/** @brief Applies updated `.yscript` text live to the open graph (with optional yundo step). */
b8 panel_script_graph_apply_source(struct EDITOR* editor, const char* source, u64 length, b8 record_undo, const char* undo_label, u64 join_key);
/** @brief Sets an optional running SCRIPT_HOST to poll for live execution highlighting. */
void panel_script_graph_live_host_set(struct EDITOR* editor, struct SCRIPT_HOST* host);
/** @brief Runs one sandboxed VM tick on the current `.yscript` with fuel guard and highlights executed nodes/wires. */
b8 panel_script_graph_test_tick(struct EDITOR* editor, f32 dt);

void panel_script_graph_code_unload(struct EDITOR* editor);
void panel_script_graph_code_load(struct EDITOR* editor);
void panel_script_graph_build(struct EDITOR* editor);

#else

typedef struct PANEL_SCRIPT_GRAPH_STATE {
    u8 unused;
} PANEL_SCRIPT_GRAPH_STATE;

static inline void panel_script_graph_init(PANEL_SCRIPT_GRAPH_STATE* state) { (void)state; }
static inline void panel_script_graph_reset(PANEL_SCRIPT_GRAPH_STATE* state) { (void)state; }
static inline void panel_script_graph_destroy(PANEL_SCRIPT_GRAPH_STATE* state) { (void)state; }
static inline b8 panel_script_graph_open_path(struct EDITOR* editor, const char* path) { (void)editor; (void)path; return false; }
static inline b8 panel_script_graph_open_id(struct EDITOR* editor, ASSET_ID id) { (void)editor; (void)id; return false; }
static inline b8 panel_script_graph_save(struct EDITOR* editor) { (void)editor; return false; }
static inline b8 panel_script_graph_undo(struct EDITOR* editor) { (void)editor; return false; }
static inline b8 panel_script_graph_redo(struct EDITOR* editor) { (void)editor; return false; }
static inline b8 panel_script_graph_is_unsaved(const struct EDITOR* editor) { (void)editor; return false; }
static inline b8 panel_script_graph_wants_shortcuts(const struct EDITOR* editor) { (void)editor; return false; }
static inline void panel_script_graph_file_changed(struct EDITOR* editor, u32 watch) { (void)editor; (void)watch; }
static inline b8 panel_script_graph_apply_source(struct EDITOR* editor, const char* source, u64 length, b8 record_undo, const char* undo_label, u64 join_key) {
    (void)editor; (void)source; (void)length; (void)record_undo; (void)undo_label; (void)join_key;
    return false;
}
static inline void panel_script_graph_live_host_set(struct EDITOR* editor, struct SCRIPT_HOST* host) { (void)editor; (void)host; }
static inline b8 panel_script_graph_test_tick(struct EDITOR* editor, f32 dt) { (void)editor; (void)dt; return false; }
static inline void panel_script_graph_code_unload(struct EDITOR* editor) { (void)editor; }
static inline void panel_script_graph_code_load(struct EDITOR* editor) { (void)editor; }
static inline void panel_script_graph_build(struct EDITOR* editor) { (void)editor; }

#endif
