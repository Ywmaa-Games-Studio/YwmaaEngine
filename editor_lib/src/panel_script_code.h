#pragma once
// Godot-style built-in `.yscript` Code Editor pane (`EDITOR_PANE_SCRIPT_CODE`).
// Provides lexer-based syntax highlighting, line numbers, clickable breakpoint gutter synced
// bi-directionally with Script Graph nodes, inline diagnostics, forgiving AST/IR + YPROPERTY_DESC /
// `.ywmaa/yscript_api.json` autocomplete, hover docs, signature help, and an interactive register
// bytecode VM debugger (pause/step/continue, call stack, live locals/globals, watch expressions).

#include <defines.h>
#include <io/file_watch.h>
#include <io/vfs.h>
#include <math/math_types.h>
#include <scripting/script_yscript.h>
#include <scripting/yscript_analysis.h>
#include <scripting/yscript_backend.h>

struct EDITOR;
struct SCENE_TREE;
struct YSCRIPT_RUNTIME;

#if defined(YUI_YWMAA) && defined(YSCRIPT_GRAPH_ENABLED) && YSCRIPT_GRAPH_ENABLED
#include <ui/ui_types.h>

#define SC_MAX_COMPLETIONS 64U
#define SC_COMPLETION_ROWS 10U  // shown at once
#define SC_MAX_WATCHES     16U
#define SC_WATCH_EXPR_MAX  128U

typedef enum E_SCRIPT_CODE_BAR {
    SCRIPT_CODE_BAR_NONE = 0,
    SCRIPT_CODE_BAR_FIND,
    SCRIPT_CODE_BAR_REPLACE,
    SCRIPT_CODE_BAR_LINE,
    SCRIPT_CODE_BAR_FUNCTION,
    SCRIPT_CODE_BAR_RENAME
} E_SCRIPT_CODE_BAR;

typedef struct PANEL_SCRIPT_DEBUG_SESSION {
    struct YSCRIPT_RUNTIME* rt;
    struct SCENE_TREE* tree;
    YSCRIPT_WORLD_HANDLE world;
    ENTITY_HANDLE entity;
    YSCRIPT_MODULE_HANDLE mod;
    YSCRIPT_INSTANCE_HANDLE inst;
    b8 active;
    b8 on_create_done;
    u32 selected_frame;
    char status[160];
} PANEL_SCRIPT_DEBUG_SESSION;

typedef struct PANEL_SCRIPT_CODE_STATE {
    u32 code_font;
    b8 code_font_tried;

    // Cached lexer highlight spans & forgiving AST/IR analysis.
    YSCRIPT_DOC_ANALYSIS* analysis;
    u64 analysis_hash;
    YSCRIPT_HIGHLIGHT_SPAN* hl_spans;
    u32 hl_span_count;
    u32 hl_span_cap;

    // External API catalog (YWORLD YPROPERTY_DESC + .ywmaa/yscript_api.json).
    YSCRIPT_API_CATALOG api_catalog;
    b8 api_loaded;
    u32 last_world_comp_count;
    FILE_LOOK api_json_look;

    // Autocomplete popup state.
    b8 ac_open;
    b8 ac_dismissed;
    YSCRIPT_COMPLETION ac_items[SC_MAX_COMPLETIONS];
    u32 ac_count;
    i32 ac_selected;
    u32 ac_top;  // the first one that is shown
    UI_ID list_id;
    u32 ac_replace_start;
    u32 ac_replace_end;
    u32 ac_trigger_cursor;

    // Signature help & hover docs state.
    b8 has_sig_help;
    YSCRIPT_SIGNATURE_HELP sig_help;
    b8 has_hover;
    YSCRIPT_HOVER_INFO hover_info;
    char hover_diag[192];

    // Interactive sandboxed VM debug session.
    PANEL_SCRIPT_DEBUG_SESSION dbg;

    // Watch expressions & bottom drawer.
    char watches[SC_MAX_WATCHES][SC_WATCH_EXPR_MAX];
    u32 watch_count;
    char new_watch_buf[SC_WATCH_EXPR_MAX];
    b8 show_drawer;
    i32 drawer_tab;  // 0=Problems, 1=Locals, 2=Watch, 3=Call Stack

    // Editor widget tracking.
    UI_ID area_id;
    u32 last_cursor;
    u32 pending_caret_offset;
    u32 pending_anchor_offset;  // the other end of what is selected then
    b8 has_pending_caret;
    b8 wants_reveal;  // what was found, or else the caret
    b8 skips_char;
    u8 command;       // of the keys of this frame
    f32 font_scale;   // 0: 1

    // The bar above the text: Find, Replace and where to go.
    u8 bar;  // E_SCRIPT_CODE_BAR
    b8 bar_is_new;
    UI_ID bar_id;  // its field with the keys
    b8 find_matches_case;
    char find_buf[128];
    char replace_buf[128];
    char bar_buf[64];
    char rename_from[64];
    u32 found_start, found_end;
} PANEL_SCRIPT_CODE_STATE;

void panel_script_code_init(PANEL_SCRIPT_CODE_STATE* state);
void panel_script_code_reset(PANEL_SCRIPT_CODE_STATE* state);
void panel_script_code_destroy(PANEL_SCRIPT_CODE_STATE* state);
void panel_script_code_on_source_changed(PANEL_SCRIPT_CODE_STATE* state, const char* source, u64 length);
void panel_script_code_refresh_api(struct EDITOR* editor, b8 force);

/** @brief Applies the selected completion item into the Script Code buffer and syncs the graph. */
b8 panel_script_code_apply_completion(struct EDITOR* editor, u32 item_index);

// Interactive bytecode VM debugger controls.
b8 panel_script_code_debug_start(struct EDITOR* editor, b8 pause_on_entry, f32 dt);
b8 panel_script_code_debug_continue(struct EDITOR* editor, f32 dt);
b8 panel_script_code_debug_pause(struct EDITOR* editor);
b8 panel_script_code_debug_step(struct EDITOR* editor, E_YSCRIPT_DEBUG_STEP mode);
void panel_script_code_debug_stop(struct EDITOR* editor);
void panel_script_code_debug_sync_breakpoints(struct EDITOR* editor);

b8 panel_script_code_watch_add(struct EDITOR* editor, const char* expr);
void panel_script_code_watch_remove(struct EDITOR* editor, u32 index);

// Shared panel builders implemented in panel_script_graph.c.
void panel_script_graph_conflict_banner_build(struct EDITOR* editor);
void panel_script_graph_empty_state_build(struct EDITOR* editor, const char* key, const char* heading, const char* body);

/** @brief Whether the text has the keys now. */
b8 panel_script_code_has_keys(const struct EDITOR* editor);
void panel_script_code_build(struct EDITOR* editor);

#else

typedef struct PANEL_SCRIPT_CODE_STATE {
    u8 unused;
} PANEL_SCRIPT_CODE_STATE;

static inline void panel_script_code_init(PANEL_SCRIPT_CODE_STATE* state) { (void)state; }
static inline void panel_script_code_reset(PANEL_SCRIPT_CODE_STATE* state) { (void)state; }
static inline void panel_script_code_destroy(PANEL_SCRIPT_CODE_STATE* state) { (void)state; }
static inline void panel_script_code_on_source_changed(PANEL_SCRIPT_CODE_STATE* state, const char* source, u64 length) { (void)state; (void)source; (void)length; }
static inline void panel_script_code_refresh_api(struct EDITOR* editor, b8 force) { (void)editor; (void)force; }
static inline b8 panel_script_code_apply_completion(struct EDITOR* editor, u32 item_index) { (void)editor; (void)item_index; return false; }
static inline b8 panel_script_code_debug_start(struct EDITOR* editor, b8 pause_on_entry, f32 dt) { (void)editor; (void)pause_on_entry; (void)dt; return false; }
static inline b8 panel_script_code_debug_continue(struct EDITOR* editor, f32 dt) { (void)editor; (void)dt; return false; }
static inline b8 panel_script_code_debug_pause(struct EDITOR* editor) { (void)editor; return false; }
static inline b8 panel_script_code_debug_step(struct EDITOR* editor, E_YSCRIPT_DEBUG_STEP mode) { (void)editor; (void)mode; return false; }
static inline void panel_script_code_debug_stop(struct EDITOR* editor) { (void)editor; }
static inline void panel_script_code_debug_sync_breakpoints(struct EDITOR* editor) { (void)editor; }
static inline b8 panel_script_code_watch_add(struct EDITOR* editor, const char* expr) { (void)editor; (void)expr; return false; }
static inline void panel_script_code_watch_remove(struct EDITOR* editor, u32 index) { (void)editor; (void)index; }
static inline b8 panel_script_code_has_keys(const struct EDITOR* editor) { (void)editor; return false; }
static inline void panel_script_code_build(struct EDITOR* editor) { (void)editor; }

#endif
