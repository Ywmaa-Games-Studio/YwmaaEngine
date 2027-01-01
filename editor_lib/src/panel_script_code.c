#include "panel_script_code.h"

#if defined(YUI_YWMAA) && defined(YSCRIPT_GRAPH_ENABLED) && YSCRIPT_GRAPH_ENABLED
#include "editor_code_keys.h"
#include "editor_code_look.h"
#include "editor_internal.h"

#include <core/engine.h>
#include <core/ymemory.h>
#include <io/filesystem.h>
#include <scene/scene_tree.h>
#include <scripting/script_host.h>
#include <scripting/yhost_api.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_paint.h>
#include <ui/ui_widgets.h>
#include <ywmaa_ui_plugin_main.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SC_CODE_UNDO_KEY    0x5953434F4445ULL
#define SC_DEBUG_FUEL       200000ULL
#define SC_DRAWER_HEIGHT    168.0f

// ---- Utilities ----

static u64 fnv1a_bytes(const char* data, u64 len) {
    u64 h = 14695981039346656037ULL;
    for (u64 i = 0; i < len; ++i) {
        h ^= (u8)data[i];
        h *= 1099511628211ULL;
    }
    return h ? h : 1ULL;
}

static b8 sc_is_ident_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

static u32 sc_code_font_get(PANEL_SCRIPT_CODE_STATE* code) {
    if (!code->code_font_tried) {
        code->code_font_tried = true;
        if (ui_system_fonts_get()) {
            const u32 f = ui_system_font_add(&(UI_FONT_CONFIG){.name = "JetBrainsMono", .web_family = "monospace"});
            if (f != INVALID_ID) code->code_font = f;
        }
    }
    return code->code_font;
}

static u32 count_lines_in_text(const char* text, u64 len) {
    u32 lines = 1U;
    for (u64 i = 0; i < len; ++i) {
        if (text[i] == '\n') ++lines;
    }
    return lines;
}

static u32 line_start_offset(const char* text, u64 len, u32 target_line) {
    u32 line = 1U;
    for (u64 i = 0; i < len && line < target_line; ++i) {
        if (text[i] == '\n') {
            ++line;
            if (line == target_line) return (u32)(i + 1U);
        }
    }
    return line == target_line ? 0 : (u32)len;
}

static u32 line_at_byte(const char* text, u64 len, u32 offset) {
    u32 line = 1U;
    for (u64 i = 0; i < len && i < (u64)offset; ++i) {
        if (text[i] == '\n') ++line;
    }
    return line;
}

static const YSCRIPT_ANALYSIS_DIAG* first_diag_on_line(const PANEL_SCRIPT_CODE_STATE* code, u32 line) {
    if (!code || !code->analysis) return 0;
    const YSCRIPT_ANALYSIS_DIAG* diags = 0;
    const u32 dcount = yscript_analysis_diagnostics(code->analysis, &diags);
    for (u32 i = 0; i < dcount; ++i) {
        if (diags[i].line == line) return &diags[i];
    }
    return 0;
}

// ---- Lifecycle & Cached Analysis ----

void panel_script_code_init(PANEL_SCRIPT_CODE_STATE* state) {
    if (!state) return;
    yzero_memory(state, sizeof(*state));
    yscript_api_catalog_init(&state->api_catalog, 0);
    state->show_drawer = false;
    state->drawer_tab = 0;
}

static void debug_session_free(PANEL_SCRIPT_DEBUG_SESSION* dbg) {
    if (!dbg) return;
    if (yscript_world_handle_is_valid(dbg->world)) {
        (void)yhost_world_unregister(dbg->world);
        dbg->world = YSCRIPT_WORLD_HANDLE_INVALID;
    }
    if (dbg->rt) {
        yscript_runtime_destroy(dbg->rt);
        dbg->rt = 0;
    }
    if (dbg->tree) {
        scene_tree_destroy(dbg->tree);
        dbg->tree = 0;
    }
    dbg->mod = YSCRIPT_MODULE_HANDLE_INVALID;
    dbg->inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    dbg->entity = ENTITY_HANDLE_INVALID;
    dbg->active = false;
    dbg->on_create_done = false;
    dbg->selected_frame = 0;
}

void panel_script_code_reset(PANEL_SCRIPT_CODE_STATE* state) {
    if (!state) return;
    debug_session_free(&state->dbg);
    state->dbg.status[0] = '\0';
    if (state->analysis) {
        yscript_analysis_destroy(state->analysis);
        state->analysis = 0;
    }
    state->analysis_hash = 0;
    state->hl_span_count = 0;
    state->ac_open = false;
    state->ac_dismissed = false;
    state->ac_count = 0;
    state->ac_selected = 0;
    state->has_sig_help = false;
    state->has_hover = false;
    state->hover_diag[0] = '\0';
    state->last_cursor = 0;
    state->has_pending_caret = false;
    state->bar = SCRIPT_CODE_BAR_NONE;
    state->found_start = state->found_end = 0;
}

void panel_script_code_destroy(PANEL_SCRIPT_CODE_STATE* state) {
    if (!state) return;
    panel_script_code_reset(state);
    if (state->hl_spans) {
        yfree(state->hl_spans);
        state->hl_spans = 0;
        state->hl_span_cap = 0;
    }
    yscript_api_catalog_destroy(&state->api_catalog);
    state->api_loaded = false;
}

void panel_script_code_on_source_changed(PANEL_SCRIPT_CODE_STATE* state, const char* source, u64 length) {
    if (!state) return;
    const char* s = source ? source : "";
    const u64 h = fnv1a_bytes(s, length);
    if (state->analysis && state->analysis_hash == h) return;
    state->analysis_hash = h;

    if (state->analysis) {
        yscript_analysis_destroy(state->analysis);
        state->analysis = 0;
    }
    state->analysis = yscript_analysis_create(s, length, 0);

    const u32 needed = yscript_analysis_tokenize(s, length, 0, 0);
    if (needed > state->hl_span_cap) {
        u32 ncap = state->hl_span_cap ? state->hl_span_cap * 2U : 128U;
        while (ncap < needed) ncap *= 2U;
        YSCRIPT_HIGHLIGHT_SPAN* next = yallocate_aligned((u64)ncap * sizeof(YSCRIPT_HIGHLIGHT_SPAN), _Alignof(YSCRIPT_HIGHLIGHT_SPAN), MEMORY_TAG_GAME);
        if (!next) {
            state->hl_span_count = 0;
            return;
        }
        if (state->hl_spans) yfree(state->hl_spans);
        state->hl_spans = next;
        state->hl_span_cap = ncap;
    }
    state->hl_span_count = needed ? yscript_analysis_tokenize(s, length, state->hl_spans, state->hl_span_cap) : 0;
}

void panel_script_code_refresh_api(EDITOR* editor, b8 force) {
    if (!editor) return;
    PANEL_SCRIPT_CODE_STATE* code = &editor->script_graph.code;
    char json_path[VFS_PATH_MAX] = {0};
    if (editor->project.folder[0]) {
        snprintf(json_path, sizeof(json_path), "%s/.ywmaa/yscript_api.json", editor->project.folder);
    }
    const FILE_LOOK now = json_path[0] ? file_look_get(json_path) : (FILE_LOOK){0};
    const u32 world_comps = (editor->edit.tree && editor->edit.tree->world) ? yworld_component_count(editor->edit.tree->world) : 0;

    if (!force && code->api_loaded && world_comps == code->last_world_comp_count && file_look_is_same(now, code->api_json_look)) {
        return;
    }
    yscript_api_catalog_clear(&code->api_catalog);
    if (editor->edit.tree && editor->edit.tree->world) {
        (void)yscript_api_catalog_load_world(&code->api_catalog, editor->edit.tree->world);
    }
    if (json_path[0] && now.exists) {
        (void)yscript_api_catalog_load_file(&code->api_catalog, json_path);
    }
    code->api_loaded = true;
    code->last_world_comp_count = world_comps;
    code->api_json_look = now;
}

// ---- Active VM Helper (sandbox debug session OR live host) ----

static void active_vm_get(const EDITOR* editor, const YSCRIPT_RUNTIME** out_rt, YSCRIPT_INSTANCE_HANDLE* out_inst, b8* out_is_sandbox) {
    const PANEL_SCRIPT_GRAPH_STATE* st = &editor->script_graph;
    if (st->code.dbg.active && st->code.dbg.rt && yscript_instance_handle_is_valid(st->code.dbg.inst)) {
        if (out_rt) *out_rt = st->code.dbg.rt;
        if (out_inst) *out_inst = st->code.dbg.inst;
        if (out_is_sandbox) *out_is_sandbox = true;
        return;
    }
    if (st->live_host && asset_id_is_valid(st->asset_id)) {
        YSCRIPT_INSTANCE_HANDLE h = script_host_first_instance(st->live_host, st->asset_id);
        if (yscript_instance_handle_is_valid(h)) {
            if (out_rt) *out_rt = script_host_runtime(st->live_host);
            if (out_inst) *out_inst = h;
            if (out_is_sandbox) *out_is_sandbox = false;
            return;
        }
    }
    if (out_rt) *out_rt = 0;
    if (out_inst) *out_inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    if (out_is_sandbox) *out_is_sandbox = false;
}

static void sync_debug_line_to_graph(EDITOR* editor) {
    PANEL_SCRIPT_GRAPH_STATE* st = &editor->script_graph;
    const YSCRIPT_RUNTIME* rt = 0;
    YSCRIPT_INSTANCE_HANDLE inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    active_vm_get(editor, &rt, &inst, 0);
    YSCRIPT_DEBUG_STATE ds = {0};
    if (rt && yscript_instance_handle_is_valid(inst) && script_yscript_debug_state_get(rt, inst, &ds) && ds.paused) {
        yscript_graph_debug_set_current_line(st->graph, ds.paused_line);
    } else {
        yscript_graph_debug_set_current_line(st->graph, 0);
    }
}

void panel_script_code_debug_sync_breakpoints(EDITOR* editor) {
    if (!editor || !editor->script_graph.graph) return;
    PANEL_SCRIPT_GRAPH_STATE* st = &editor->script_graph;
    u32 lines[YSCRIPT_DEBUG_MAX_BREAKPOINTS];
    const u32 count = yscript_graph_breakpoint_lines(st->graph, lines, YSCRIPT_DEBUG_MAX_BREAKPOINTS);
    if (st->code.dbg.active && st->code.dbg.rt && yscript_instance_handle_is_valid(st->code.dbg.inst)) {
        (void)script_yscript_debug_set_breakpoints(st->code.dbg.rt, st->code.dbg.inst, lines, count);
    }
    if (st->live_host && asset_id_is_valid(st->asset_id)) {
        (void)script_host_debug_sync_breakpoints(st->live_host, st->asset_id, lines, count);
    }
}

// ---- Interactive Bytecode VM Debugger ----

static void debug_update_status_from_vm(PANEL_SCRIPT_CODE_STATE* code, E_YSCRIPT_STATUS st) {
    YSCRIPT_DEBUG_STATE ds = {0};
    if (code->dbg.rt && yscript_instance_handle_is_valid(code->dbg.inst)) {
        (void)script_yscript_debug_state_get(code->dbg.rt, code->dbg.inst, &ds);
    }
    if (st == YSCRIPT_STATUS_PAUSED && ds.paused) {
        snprintf(code->dbg.status, sizeof(code->dbg.status), "Paused at line %u (%s)", ds.paused_line, ds.paused_func[0] ? ds.paused_func : "script");
        code->show_drawer = true;
        if (code->drawer_tab == 0) code->drawer_tab = 1;  // jump to Locals
    } else if (st == YSCRIPT_OK) {
        snprintf(code->dbg.status, sizeof(code->dbg.status), "Finished (%llu fuel)", (unsigned long long)ds.fuel_used);
    } else {
        snprintf(code->dbg.status, sizeof(code->dbg.status), "Stopped: %s", yscript_status_name(st));
    }
}

b8 panel_script_code_debug_start(EDITOR* editor, b8 pause_on_entry, f32 dt) {
    if (!editor || !editor->script_graph.graph) return false;
    PANEL_SCRIPT_GRAPH_STATE* st = &editor->script_graph;
    PANEL_SCRIPT_CODE_STATE* code = &st->code;
    if (!script_yscript_is_available()) {
        snprintf(code->dbg.status, sizeof(code->dbg.status), "YScript backend disabled.");
        return false;
    }

    debug_session_free(&code->dbg);
    const char* src = st->code_buf ? st->code_buf : (st->current_text ? st->current_text : "");
    const u64 src_len = strlen(src);

    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){0});
    YSCRIPT_BACKEND_ID bid = YSCRIPT_BACKEND_ID_INVALID;
    if (!rt || !tree || script_yscript_backend_register(rt, 0, &bid) != YSCRIPT_OK) {
        if (tree) scene_tree_destroy(tree);
        if (rt) yscript_runtime_destroy(rt);
        snprintf(code->dbg.status, sizeof(code->dbg.status), "Failed to start debug VM.");
        return false;
    }

    YSCRIPT_WORLD_HANDLE wh = yhost_world_register(rt, &(YHOST_WORLD_BINDING){.world = tree->world, .tree = tree});
    const ENTITY_HANDLE ent = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->transform, 0}}, 1);
    YSCRIPT_MODULE_HANDLE mod = YSCRIPT_MODULE_HANDLE_INVALID;
    E_YSCRIPT_STATUS est = yscript_module_load(rt, bid, &(YSCRIPT_MODULE_DESC){
        .name = st->path[0] ? st->path : "script.yscript",
        .bytes = (const u8*)src,
        .byte_size = src_len,
        .capabilities = YSCRIPT_CAP_SAFE_DEFAULT,
        .tick_fuel_budget = SC_DEBUG_FUEL,
    }, &mod);
    if (est != YSCRIPT_OK) {
        (void)yhost_world_unregister(wh);
        yscript_runtime_destroy(rt);
        scene_tree_destroy(tree);
        snprintf(code->dbg.status, sizeof(code->dbg.status), "Compile error: %s", yscript_status_name(est));
        return false;
    }

    YSCRIPT_INSTANCE_HANDLE inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    est = yscript_instance_create(rt, mod, ent, &inst);
    if (est != YSCRIPT_OK) {
        (void)yhost_world_unregister(wh);
        yscript_runtime_destroy(rt);
        scene_tree_destroy(tree);
        snprintf(code->dbg.status, sizeof(code->dbg.status), "Instance error: %s", yscript_status_name(est));
        return false;
    }

    code->dbg.rt = rt;
    code->dbg.tree = tree;
    code->dbg.world = wh;
    code->dbg.entity = ent;
    code->dbg.mod = mod;
    code->dbg.inst = inst;
    code->dbg.active = true;
    code->dbg.on_create_done = false;
    code->dbg.selected_frame = 0;

    (void)script_yscript_debug_set_enabled(rt, inst, true);
    panel_script_code_debug_sync_breakpoints(editor);
    if (pause_on_entry) (void)script_yscript_debug_request_pause(rt, inst);

    YSCRIPT_CALL_ARGS cargs = {.entity = ent, .world = wh, .delta_time = dt > 0.0f ? dt : 0.016f, .fuel_budget = SC_DEBUG_FUEL};
    est = yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_CREATE, &cargs);
    if (est == YSCRIPT_OK) {
        code->dbg.on_create_done = true;
        est = yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_UPDATE, &cargs);
    }
    debug_update_status_from_vm(code, est);
    sync_debug_line_to_graph(editor);
    engine_request_redraw();
    return est == YSCRIPT_OK || est == YSCRIPT_STATUS_PAUSED;
}

b8 panel_script_code_debug_continue(EDITOR* editor, f32 dt) {
    if (!editor || !editor->script_graph.graph) return false;
    PANEL_SCRIPT_GRAPH_STATE* st = &editor->script_graph;
    PANEL_SCRIPT_CODE_STATE* code = &st->code;
    const YSCRIPT_RUNTIME* rt_c = 0;
    YSCRIPT_INSTANCE_HANDLE inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    b8 is_sandbox = false;
    active_vm_get(editor, &rt_c, &inst, &is_sandbox);
    if (!rt_c || !yscript_instance_handle_is_valid(inst)) return panel_script_code_debug_start(editor, false, dt);

    YSCRIPT_RUNTIME* rt = (YSCRIPT_RUNTIME*)rt_c;
    YSCRIPT_DEBUG_STATE ds = {0};
    (void)script_yscript_debug_state_get(rt, inst, &ds);
    E_YSCRIPT_STATUS est = YSCRIPT_OK;
    if (ds.paused) {
        est = script_yscript_debug_resume(rt, inst, YSCRIPT_DEBUG_CONTINUE);
        if (is_sandbox && est == YSCRIPT_OK && !code->dbg.on_create_done) {
            code->dbg.on_create_done = true;
            YSCRIPT_CALL_ARGS cargs = {.entity = code->dbg.entity, .world = code->dbg.world, .delta_time = dt > 0.0f ? dt : 0.016f, .fuel_budget = SC_DEBUG_FUEL};
            est = yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_UPDATE, &cargs);
        }
    } else if (is_sandbox) {
        YSCRIPT_CALL_ARGS cargs = {.entity = code->dbg.entity, .world = code->dbg.world, .delta_time = dt > 0.0f ? dt : 0.016f, .fuel_budget = SC_DEBUG_FUEL};
        est = yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_UPDATE, &cargs);
    }
    code->dbg.selected_frame = 0;
    debug_update_status_from_vm(code, est);
    sync_debug_line_to_graph(editor);
    engine_request_redraw();
    return est == YSCRIPT_OK || est == YSCRIPT_STATUS_PAUSED;
}

b8 panel_script_code_debug_pause(EDITOR* editor) {
    if (!editor || !editor->script_graph.graph) return false;
    const YSCRIPT_RUNTIME* rt_c = 0;
    YSCRIPT_INSTANCE_HANDLE inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    active_vm_get(editor, &rt_c, &inst, 0);
    if (!rt_c || !yscript_instance_handle_is_valid(inst)) {
        return panel_script_code_debug_start(editor, true, 0.016f);
    }
    b8 ok = script_yscript_debug_request_pause((YSCRIPT_RUNTIME*)rt_c, inst);
    if (ok) snprintf(editor->script_graph.code.dbg.status, sizeof(editor->script_graph.code.dbg.status), "Pause requested...");
    return ok;
}

b8 panel_script_code_debug_step(EDITOR* editor, E_YSCRIPT_DEBUG_STEP mode) {
    if (!editor || !editor->script_graph.graph) return false;
    PANEL_SCRIPT_CODE_STATE* code = &editor->script_graph.code;
    const YSCRIPT_RUNTIME* rt_c = 0;
    YSCRIPT_INSTANCE_HANDLE inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    b8 is_sandbox = false;
    active_vm_get(editor, &rt_c, &inst, &is_sandbox);
    if (!rt_c || !yscript_instance_handle_is_valid(inst)) return false;

    YSCRIPT_RUNTIME* rt = (YSCRIPT_RUNTIME*)rt_c;
    YSCRIPT_DEBUG_STATE ds = {0};
    if (!script_yscript_debug_state_get(rt, inst, &ds) || !ds.paused) return false;

    E_YSCRIPT_STATUS est = script_yscript_debug_resume(rt, inst, mode);
    if (is_sandbox && est == YSCRIPT_OK && !code->dbg.on_create_done) {
        code->dbg.on_create_done = true;
    }
    code->dbg.selected_frame = 0;
    debug_update_status_from_vm(code, est);
    sync_debug_line_to_graph(editor);
    engine_request_redraw();
    return est == YSCRIPT_OK || est == YSCRIPT_STATUS_PAUSED;
}

void panel_script_code_debug_stop(EDITOR* editor) {
    if (!editor) return;
    PANEL_SCRIPT_GRAPH_STATE* st = &editor->script_graph;
    if (st->live_host && asset_id_is_valid(st->asset_id)) {
        YSCRIPT_INSTANCE_HANDLE h = script_host_first_instance(st->live_host, st->asset_id);
        if (yscript_instance_handle_is_valid(h)) (void)script_yscript_debug_abort(script_host_runtime(st->live_host), h);
    }
    debug_session_free(&st->code.dbg);
    st->code.dbg.status[0] = '\0';
    if (st->graph) yscript_graph_debug_set_current_line(st->graph, 0);
    engine_request_redraw();
}

// ---- Watch List ----

b8 panel_script_code_watch_add(EDITOR* editor, const char* expr) {
    if (!editor || !expr || !expr[0]) return false;
    PANEL_SCRIPT_CODE_STATE* code = &editor->script_graph.code;
    if (code->watch_count >= SC_MAX_WATCHES) return false;
    snprintf(code->watches[code->watch_count++], SC_WATCH_EXPR_MAX, "%s", expr);
    code->show_drawer = true;
    code->drawer_tab = 2;
    return true;
}

void panel_script_code_watch_remove(EDITOR* editor, u32 index) {
    if (!editor) return;
    PANEL_SCRIPT_CODE_STATE* code = &editor->script_graph.code;
    if (index >= code->watch_count) return;
    for (u32 i = index; i + 1U < code->watch_count; ++i) {
        memcpy(code->watches[i], code->watches[i + 1U], SC_WATCH_EXPR_MAX);
    }
    --code->watch_count;
}

// ---- Syntax Highlight Runs (strictly sorted, non-overlapping) ----

static b8 is_control(const char* word, u32 length) {
    static const char* const words[] = {"if", "else", "elif", "while", "for", "return", "break", "continue", "match"};
    for (u32 i = 0; i < sizeof(words) / sizeof(words[0]); ++i) if (strlen(words[i]) == length && strncmp(words[i], word, length) == 0) return true;
    return false;
}

static Color highlight_color(const EDITOR_CODE_LOOK* look, const YSCRIPT_HIGHLIGHT_SPAN* span, const char* text) {
    if (span->kind == YSCRIPT_HL_KEYWORD && is_control(text + span->offset, span->length)) return editor_code_control_color(look);
    return (u32)span->kind < EDITOR_CODE_KINDS && look->kinds[span->kind].a > 0.0f ? look->kinds[span->kind] : look->text;
}

static void build_editor_runs(UI_BOX* area, const PANEL_SCRIPT_CODE_STATE* code, const EDITOR_CODE_LOOK* look, const char* text, u64 text_len) {
    if (!area || !code || text_len == 0) return;
    const YSCRIPT_ANALYSIS_DIAG* diags = 0;
    const u32 diag_count = code->analysis ? yscript_analysis_diagnostics(code->analysis, &diags) : 0;
    const u32 max_runs = code->hl_span_count + diag_count * 2U;
    if (max_runs == 0) return;

    UI_TEXT_RUN* runs = ui_frame_allocate(sizeof(UI_TEXT_RUN) * max_runs);
    if (!runs) return;

    const Color err_color = look->error;
    u32 out = 0;
    u32 hi = 0;
    u32 di = 0;
    u32 pos = 0;

    while (hi < code->hl_span_count || di < diag_count) {
        u32 next_start = (u32)text_len;
        if (hi < code->hl_span_count && code->hl_spans[hi].offset < next_start) next_start = code->hl_spans[hi].offset;
        if (di < diag_count && diags[di].offset < next_start) next_start = diags[di].offset;
        if (next_start < pos) next_start = pos;

        while (hi < code->hl_span_count && code->hl_spans[hi].offset + code->hl_spans[hi].length <= next_start) ++hi;
        while (di < diag_count && diags[di].offset + diags[di].length <= next_start) ++di;

        if (hi >= code->hl_span_count && di >= diag_count) break;

        u32 seg_start = (u32)text_len;
        if (hi < code->hl_span_count && code->hl_spans[hi].offset <= next_start) seg_start = next_start;
        else if (hi < code->hl_span_count && code->hl_spans[hi].offset < seg_start) seg_start = code->hl_spans[hi].offset;
        if (di < diag_count && diags[di].offset <= next_start) seg_start = next_start;
        else if (di < diag_count && diags[di].offset < seg_start) seg_start = diags[di].offset;
        if (seg_start >= (u32)text_len) break;

        u32 seg_end = (u32)text_len;
        b8 in_hl = (hi < code->hl_span_count && code->hl_spans[hi].offset <= seg_start && code->hl_spans[hi].offset + code->hl_spans[hi].length > seg_start);
        b8 in_dg = (di < diag_count && diags[di].offset <= seg_start && diags[di].offset + diags[di].length > seg_start);

        if (in_hl) {
            u32 e = code->hl_spans[hi].offset + code->hl_spans[hi].length;
            if (e < seg_end) seg_end = e;
        } else if (hi < code->hl_span_count && code->hl_spans[hi].offset > seg_start && code->hl_spans[hi].offset < seg_end) {
            seg_end = code->hl_spans[hi].offset;
        }
        if (in_dg) {
            u32 e = diags[di].offset + diags[di].length;
            if (e < seg_end) seg_end = e;
        } else if (di < diag_count && diags[di].offset > seg_start && diags[di].offset < seg_end) {
            seg_end = diags[di].offset;
        }

        if (seg_end > seg_start && out < max_runs) {
            if (in_hl || in_dg) {
                Color col = in_hl ? highlight_color(look, &code->hl_spans[hi], text) : err_color;
                u32 flags = in_dg ? UI_TEXT_RUN_FLAG_UNDERLINE : 0U;
                runs[out++] = (UI_TEXT_RUN){.start = seg_start, .end = seg_end, .color = col, .flags = flags};
            }
        }
        pos = seg_end > pos ? seg_end : pos + 1U;
    }

    if (out > 0) {
        area->runs = runs;
        area->run_count = out;
    }
}

// ---- Left Gutter (line numbers, clickable breakpoints, error markers, paused arrow) ----

typedef struct CODE_CARET {
    f32 x, y, h;  // in the area, with its scrolling
} CODE_CARET;

static UI_TEXT_QUERY code_query_get(const UI_BOX* area, const char* text, u32 length) {
    return (UI_TEXT_QUERY){
        .kind = UI_TEXT_QUERY_CARET,
        .text = {.text = text, .length = length, .font_size = area->style.font_size, .font = area->style.font, .is_editable = true},
        .align = UI_TEXT_ALIGN_START,
        .content_width = area->rect.w - area->style.border_width * 2.0f - area->layout.padding.left - area->layout.padding.right,
    };
}

static CODE_CARET code_caret_get(UI_CONTEXT* ui, const UI_BOX* area, const char* text, u32 length, u32 offset) {
    const f32 left = area->style.border_width + area->layout.padding.left, top = area->style.border_width + area->layout.padding.top;
    const f32 line_h = area->style.font_size * 1.5f;
    if (ui && ui->config.text_query && area->rect.w > 0.0f) {
        UI_TEXT_QUERY query = code_query_get(area, text, length);
        query.offset = offset;
        ui->config.text_query(ui->config.platform_user_data, &query);
        if (query.height > 0.0f) return (CODE_CARET){.x = left + query.x, .y = top + query.y - area->scroll[UI_AXIS_Y], .h = query.height};
    }
    return (CODE_CARET){.x = left, .y = top + (f32)(line_at_byte(text, length, offset) - 1U) * line_h - area->scroll[UI_AXIS_Y], .h = line_h};
}

static u32 gutter_line_at_y(UI_CONTEXT* ui, const UI_BOX* area, const char* text, u32 length, u32 line_count, f32 y) {
    // Halving: each place asks for the layout of the whole text.
    u32 first = 1U, last = line_count ? line_count : 1U;
    while (first < last) {
        const u32 middle = (first + last + 1U) / 2U;
        if (code_caret_get(ui, area, text, length, line_start_offset(text, length, middle)).y <= y) first = middle;
        else last = middle - 1U;
    }
    return first;
}

// Returns how wide it is.
static f32 gutter_draw_and_handle(EDITOR* editor, const UI_BOX* area, const EDITOR_CODE_LOOK* look, f32 font, const char* text, u32 length, u32 caret_line, u32 paused_line) {
    PANEL_SCRIPT_GRAPH_STATE* st = &editor->script_graph;
    PANEL_SCRIPT_CODE_STATE* code = &st->code;
    UI_CONTEXT* ui = ui_context_get_current();
    const u32 line_count = count_lines_in_text(text, length);
    u32 digits = 2U;
    for (u32 n = line_count; n >= 100U; n /= 10U) ++digits;
    const f32 digit = font * 0.58f, signs = font * 1.5f;
    const f32 width = signs + digit * (f32)digits + font * 0.9f;
    const f32 height = area && area->rect.h > 0.0f ? area->rect.h : 0.0f;

    UI_PAINT_LIST* paint = ui_paint_list_begin(512);
    const UI_BOX* before = ui_box_from_id(ui_id_from_label("##sc_gutter"));
    u32 hover_line = 0;
    if (before && area && height > 0.0f) {
        const Vector2 at = ui_box_local_pointer(before);
        if (at.x >= 0.0f && at.y >= 0.0f && at.x < before->rect.w && at.y < before->rect.h) hover_line = gutter_line_at_y(ui, area, text, length, line_count, at.y);
    }
    if (paint && area && height > 0.0f) {
        if (look->gutter.a > 0.0f) ui_paint_rect(paint, 0.0f, 0.0f, width, height, 0.0f, look->gutter);
        for (u32 ln = gutter_line_at_y(ui, area, text, length, line_count, 0.0f); ln <= line_count; ++ln) {
            const CODE_CARET at = code_caret_get(ui, area, text, length, line_start_offset(text, length, ln));
            if (at.y > height) break;
            const f32 middle = at.y + at.h * 0.5f, sign = font * 0.85f;
            const f32 top = at.y > 0.0f ? at.y : 0.0f, bottom = at.y + at.h < height ? at.y + at.h : height;
            if (bottom <= top) continue;
            if (paused_line == ln) ui_paint_rect(paint, 0.0f, top, width, bottom - top, 0.0f, (Color){{{look->executing.r, look->executing.g, look->executing.b, 0.18f}}});
            else if (caret_line == ln) ui_paint_rect(paint, 0.0f, top, width, bottom - top, 0.0f, look->line);
            // A sign that only fits partly would be over what is above or below.
            if (at.y < -at.h * 0.5f || at.y + at.h * 0.5f > height) continue;

            const b8 has_breakpoint = yscript_graph_breakpoint_has_line(st->graph, ln);
            const YSCRIPT_ANALYSIS_DIAG* diag = first_diag_on_line(code, ln);
            if (has_breakpoint || hover_line == ln) {
                Color color = look->breakpoint;
                if (!has_breakpoint) color.a = 0.35f;
                ui_paint_circle(paint, sign, middle, font * 0.36f, color);
            } else if (diag) {
                ui_paint_text(paint, sign - font * 0.45f, middle - font * 0.62f, font * 0.9f, diag->is_warning ? look->warning : look->error, diag->is_warning ? UI_ICON_TRIANGLE_ALERT : UI_ICON_CIRCLE_ALERT);
            }
            if (paused_line == ln) {
                // An arrow, also over a breakpoint.
                const f32 size = font * 0.34f;
                for (u32 i = 0; i < 2; ++i) ui_paint_line(paint, sign - size * 0.6f, middle + (i ? size : -size), sign + size * 0.8f, middle, font * 0.17f, look->executing);
            }

            char number[16];
            const i32 count = snprintf(number, sizeof(number), "%u", ln);
            ui_paint_text(paint, signs + digit * (f32)((i32)digits - count), middle - font * 0.68f, font, ln == caret_line || ln == paused_line ? look->number_active : look->number, number);
        }
    }

    UI_BOX* gbox = ui_custom_canvas("##sc_gutter", "Script Line Numbers and Breakpoints", width, 0.0f, paint);
    if (!gbox) return width;
    gbox->size[UI_AXIS_X] = UI_FIXED(width);
    gbox->size[UI_AXIS_Y] = UI_GROW(1);
    gbox->style.background = look->gutter.a > 0.0f ? look->gutter : look->background;
    gbox->style.border_width = 0.0f;
    gbox->style.corner_radius = 0.0f;
    gbox->style.cursor = UI_CURSOR_HAND;
    if (!area) return width;

    Vector2 pos = {0};
    b8 down = false, pressed = false, released = false;
    if (ui_custom_pointer(gbox, &pos, &down, &pressed, &released) && pressed) {
        (void)yscript_graph_breakpoint_toggle_line(st->graph, gutter_line_at_y(ui, area, text, length, line_count, pos.y));
        panel_script_code_debug_sync_breakpoints(editor);
        engine_request_redraw();
    }
    if (hover_line) {
        const YSCRIPT_ANALYSIS_DIAG* diag = first_diag_on_line(code, hover_line);
        if (diag) ui_tooltip(diag->message);
    }
    return width;
}

// ---- Bottom Drawer (Problems, Locals, Watch, Call Stack) ----

static void drawer_build(EDITOR* editor) {
    PANEL_SCRIPT_GRAPH_STATE* st = &editor->script_graph;
    PANEL_SCRIPT_CODE_STATE* code = &st->code;
    if (!code->show_drawer) return;

    const UI_THEME* sizes = editor_sizes();
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* drawer = ui_column_begin("##sc_drawer");
    drawer->size[UI_AXIS_X] = UI_GROW(1);
    drawer->size[UI_AXIS_Y] = UI_FIXED(SC_DRAWER_HEIGHT);
    drawer->style.background = editor_card_color();
    drawer->style.border_color = theme->panel_border;
    drawer->style.border_width = theme->border_width;
    drawer->layout.gap = sizes->gap_small;
    drawer->layout.padding = UI_EDGES_ALL(sizes->gap_small);

    const char* const tabs[] = {"Problems", "Locals", "Watch", "Call Stack"};
    (void)ui_tabs("##sc_drawer_tabs", &code->drawer_tab, tabs, 4U);

    const YSCRIPT_RUNTIME* rt = 0;
    YSCRIPT_INSTANCE_HANDLE inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    active_vm_get(editor, &rt, &inst, 0);

    UI_BOX* body = ui_scroll_begin("##sc_drawer_body", 0.0f);
    body->size[UI_AXIS_X] = body->size[UI_AXIS_Y] = UI_GROW(1);

    if (code->drawer_tab == 0) {
        const YSCRIPT_ANALYSIS_DIAG* diags = 0;
        const u32 dcount = code->analysis ? yscript_analysis_diagnostics(code->analysis, &diags) : 0;
        if (dcount == 0) {
            editor_muted(ui_label("No problems detected."));
        } else {
            for (u32 i = 0; i < dcount; ++i) {
                ui_push_id_u64(i);
                char line_buf[220];
                snprintf(line_buf, sizeof(line_buf), "Line %u:%u  %s", diags[i].line, diags[i].column, diags[i].message);
                if (ui_button(line_buf)) {
                    code->pending_anchor_offset = code->pending_caret_offset = diags[i].offset;
                    code->has_pending_caret = true;
                }
                ui_pop_id();
            }
        }
    } else if (code->drawer_tab == 1) {
        if (!rt || !yscript_instance_handle_is_valid(inst)) {
            editor_muted(ui_label("Start debugging (or hit a breakpoint) to inspect locals and globals."));
        } else {
            YSCRIPT_DEBUG_VAR vars[64];
            const u32 lc = script_yscript_debug_locals_get(rt, inst, code->dbg.selected_frame, vars, 64U);
            if (lc > 0) {
                ui_separator("Frame Locals");
                for (u32 i = 0; i < lc; ++i) {
                    char row[240];
                    snprintf(row, sizeof(row), "%s %s: %s = %s", vars[i].is_param ? "[param]" : (vars[i].is_const ? "[const]" : "[local]"), vars[i].name, vars[i].type_name, vars[i].value);
                    ui_label(row);
                }
            }
            const u32 gc = script_yscript_debug_globals_get(rt, inst, vars, 64U);
            if (gc > 0) {
                ui_separator("Script Globals");
                for (u32 i = 0; i < gc; ++i) {
                    char row[240];
                    snprintf(row, sizeof(row), "%s: %s = %s", vars[i].name, vars[i].type_name, vars[i].value);
                    ui_label(row);
                }
            }
            if (lc == 0 && gc == 0) editor_muted(ui_label("No variables in scope."));
        }
    } else if (code->drawer_tab == 2) {
        UI_BOX* add_row = ui_row_begin("##sc_watch_add");
        add_row->size[UI_AXIS_X] = UI_GROW(1);
        add_row->layout.gap = sizes->gap_small;
        const u32 wres = ui_text_input("##sc_watch_input", code->new_watch_buf, sizeof(code->new_watch_buf));
        if ((wres & UI_TEXT_INPUT_SUBMITTED) || ui_button(UI_ICON_PLUS " Add Watch")) {
            if (panel_script_code_watch_add(editor, code->new_watch_buf)) code->new_watch_buf[0] = '\0';
        }
        ui_row_end();

        if (code->watch_count == 0) {
            editor_muted(ui_label("Add expressions like speed * dt or pos.x to evaluate live while paused."));
        } else {
            for (u32 i = 0; i < code->watch_count; ++i) {
                ui_push_id_u64(i);
                UI_BOX* wr = ui_row_begin("##sc_watch_row");
                wr->size[UI_AXIS_X] = UI_GROW(1);
                wr->layout.gap = sizes->gap_small;
                wr->layout.cross_align = UI_ALIGN_CENTER;
                char val[128] = "<not paused>";
                char typ[32] = "";
                if (rt && yscript_instance_handle_is_valid(inst)) {
                    (void)script_yscript_debug_eval_watch(rt, inst, code->dbg.selected_frame, code->watches[i], val, sizeof(val), typ, sizeof(typ));
                }
                char row[320];
                if (typ[0]) snprintf(row, sizeof(row), "%s = %s : %s", code->watches[i], val, typ);
                else snprintf(row, sizeof(row), "%s = %s", code->watches[i], val);
                UI_BOX* lbl = ui_label(row);
                lbl->size[UI_AXIS_X] = UI_GROW(1);
                if (editor_icon_button("##sc_watch_del", UI_ICON_X, "Remove Watch")) {
                    panel_script_code_watch_remove(editor, i);
                    ui_row_end();
                    ui_pop_id();
                    break;
                }
                ui_row_end();
                ui_pop_id();
            }
        }
    } else {
        if (!rt || !yscript_instance_handle_is_valid(inst)) {
            editor_muted(ui_label("No active call stack."));
        } else {
            YSCRIPT_DEBUG_FRAME frames[32];
            const u32 fc = script_yscript_debug_callstack_get(rt, inst, frames, 32U);
            if (fc == 0) {
                editor_muted(ui_label("Not paused."));
            } else {
                for (u32 i = 0; i < fc; ++i) {
                    ui_push_id_u64(i);
                    char row[128];
                    snprintf(row, sizeof(row), "%s#%u  %s  (line %u)", i == code->dbg.selected_frame ? "> " : "  ", i, frames[i].func_name[0] ? frames[i].func_name : "<script>", frames[i].line);
                    if (ui_button(row)) code->dbg.selected_frame = i;
                    ui_pop_id();
                }
            }
        }
    }

    ui_scroll_end();
    ui_column_end();
}

// ---- Keys & Commands ----

// What a key asks for that can't be done while the text area has the text. Runs after it.
typedef enum E_CODE_COMMAND {
    CODE_COMMAND_NONE = 0,
    CODE_COMMAND_COMPLETE,
    CODE_COMMAND_FIND,
    CODE_COMMAND_REPLACE,
    CODE_COMMAND_LINE,
    CODE_COMMAND_FUNCTION,
    CODE_COMMAND_RENAME,
    CODE_COMMAND_BAR_CLOSE,
    CODE_COMMAND_FIND_NEXT,
    CODE_COMMAND_FIND_PREVIOUS,
    CODE_COMMAND_BREAKPOINT,
    CODE_COMMAND_BREAKPOINTS_CLEAR,
    CODE_COMMAND_BREAKPOINT_NEXT,
    CODE_COMMAND_BREAKPOINT_PREVIOUS,
    CODE_COMMAND_STEP_OVER,
    CODE_COMMAND_STEP_INTO,
    CODE_COMMAND_CONTINUE,
    CODE_COMMAND_RUN,
    CODE_COMMAND_LARGER,
    CODE_COMMAND_SMALLER,
    CODE_COMMAND_SIZE_RESET,
    CODE_COMMAND_SCROLL_UP,
    CODE_COMMAND_SCROLL_DOWN,
    CODE_COMMAND_UNDO,
    CODE_COMMAND_REDO
} E_CODE_COMMAND;

// The shortcuts of Godot's script editor (script_text_editor.cpp).
static E_CODE_COMMAND command_from_key(const EDITOR* editor, const UI_KEY_EVENT* event) {
    const b8 shift = (event->modifiers & UI_MODIFIER_SHIFT) != 0, ctrl = (event->modifiers & UI_MODIFIER_SHORTCUT) != 0, alt = (event->modifiers & UI_MODIFIER_ALT) != 0;
    const UI_CONTEXT* ui = ui_context_get_current();
    if (ctrl && alt) return event->key == UI_KEY_F ? CODE_COMMAND_FUNCTION : CODE_COMMAND_NONE;
    if (alt) return CODE_COMMAND_NONE;
    if (ctrl && shift) {
        if (event->key == UI_KEY_F9) return CODE_COMMAND_BREAKPOINTS_CLEAR;
        if (event->key == UI_KEY_X) return CODE_COMMAND_RUN;
        if (event->key == UI_KEY_EQUAL) return CODE_COMMAND_LARGER;  // the plus
        if (event->key == UI_KEY_Z && ui && ui->history.position == ui->history.count) return CODE_COMMAND_REDO;
        return CODE_COMMAND_NONE;
    }
    if (ctrl) {
        switch (event->key) {
            case UI_KEY_SPACE: return CODE_COMMAND_COMPLETE;
            case UI_KEY_F: return CODE_COMMAND_FIND;
            case UI_KEY_R: return CODE_COMMAND_REPLACE;
            case UI_KEY_G: return CODE_COMMAND_LINE;
            case UI_KEY_PERIOD: return CODE_COMMAND_BREAKPOINT_NEXT;
            case UI_KEY_COMMA: return CODE_COMMAND_BREAKPOINT_PREVIOUS;
            case UI_KEY_EQUAL: return CODE_COMMAND_LARGER;
            case UI_KEY_MINUS: return CODE_COMMAND_SMALLER;
            case UI_KEY_0: return CODE_COMMAND_SIZE_RESET;
            case UI_KEY_UP: return CODE_COMMAND_SCROLL_UP;
            case UI_KEY_DOWN: return CODE_COMMAND_SCROLL_DOWN;
            // The text area only knows what was typed in it. Before that come the steps of the graph.
            case UI_KEY_Z: return ui && ui->history.position == 0 ? CODE_COMMAND_UNDO : CODE_COMMAND_NONE;
            case UI_KEY_Y: return ui && ui->history.position == ui->history.count ? CODE_COMMAND_REDO : CODE_COMMAND_NONE;
            default: return CODE_COMMAND_NONE;
        }
    }
    if (event->key == UI_KEY_F3) return shift ? CODE_COMMAND_FIND_PREVIOUS : CODE_COMMAND_FIND_NEXT;
    if (shift) return CODE_COMMAND_NONE;
    if (event->key == UI_KEY_F2) return CODE_COMMAND_RENAME;
    if (event->key == UI_KEY_F9) return CODE_COMMAND_BREAKPOINT;
    if (event->key == UI_KEY_F10) return CODE_COMMAND_STEP_OVER;
    if (event->key == UI_KEY_F11) return CODE_COMMAND_STEP_INTO;
    if (event->key == UI_KEY_F12) return CODE_COMMAND_CONTINUE;
    if (event->key == UI_KEY_ESCAPE && editor->script_graph.code.bar) return CODE_COMMAND_BAR_CLOSE;
    return CODE_COMMAND_NONE;
}

// Puts the chosen completion where its beginning was typed. replaces_word: what comes after the caret goes too, as with Tab in Godot.
static b8 completion_insert(const PANEL_SCRIPT_CODE_STATE* code, UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state, u32 index, b8 replaces_word) {
    if (index >= code->ac_count) return false;
    const YSCRIPT_COMPLETION* item = &code->ac_items[index];
    u32 start = code->ac_replace_start, end = state->cursor;
    if (start > end) start = end;
    for (u32 i = end; i > start; --i) if (!sc_is_ident_char(edit->text[i - 1U])) start = i;
    while (replaces_word && end < edit->length && sc_is_ident_char(edit->text[end])) ++end;
    const b8 is_call = (item->kind == YSCRIPT_SYM_FUNC || item->kind == YSCRIPT_SYM_BUILTIN) && edit->text[end] != '(' && !sc_is_ident_char(edit->text[end]);
    char text[sizeof(item->insert_text) + 2];
    snprintf(text, sizeof(text), "%s%s", item->insert_text, is_call ? "()" : "");
    const u32 length = (u32)strlen(text);
    if (!editor_code_replace(edit, 0, start, end, text, length)) return false;
    // Between the parentheses, if something goes there.
    const b8 has_arguments = is_call && !strstr(item->detail, "()");
    state->cursor = state->anchor = start + length - (has_arguments ? 1U : 0);
    return true;
}

static void completion_close(PANEL_SCRIPT_CODE_STATE* code) {
    code->ac_open = false;
    code->ac_count = 0;
    code->ac_selected = 0;
    code->ac_top = 0;
}

static u32 completion_rows(const PANEL_SCRIPT_CODE_STATE* code) { return code->ac_count < SC_COMPLETION_ROWS ? code->ac_count : SC_COMPLETION_ROWS; }

// Returns whether the key was for the list.
static b8 completion_key(PANEL_SCRIPT_CODE_STATE* code, const UI_KEY_EVENT* event, UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state, b8* out_changed) {
    if (!code->ac_open || !code->ac_count || event->type != UI_KEY_EVENT_KEY || event->modifiers) return false;
    const i32 count = (i32)code->ac_count, page = (i32)completion_rows(code);
    i32 selected = code->ac_selected;
    switch (event->key) {
        case UI_KEY_UP: selected = selected > 0 ? selected - 1 : count - 1; break;
        case UI_KEY_DOWN: selected = selected + 1 < count ? selected + 1 : 0; break;
        case UI_KEY_PAGE_UP: selected = selected > page ? selected - page : 0; break;
        case UI_KEY_PAGE_DOWN: selected = selected + page < count ? selected + page : count - 1; break;
        case UI_KEY_HOME: selected = 0; break;
        case UI_KEY_END: selected = count - 1; break;
        case UI_KEY_ENTER:
        case UI_KEY_TAB:
            *out_changed = completion_insert(code, edit, state, (u32)selected, event->key == UI_KEY_TAB);
            completion_close(code);
            code->ac_dismissed = true;
            return true;
        case UI_KEY_ESCAPE:
            completion_close(code);
            code->ac_dismissed = true;
            return true;
        default: return false;
    }
    code->ac_selected = selected;
    if (selected < (i32)code->ac_top) code->ac_top = (u32)selected;
    if (selected >= (i32)code->ac_top + page) code->ac_top = (u32)(selected - page + 1);
    return true;
}

static b8 code_key(void* user, const UI_KEY_EVENT* event, UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state, b8* out_changed) {
    EDITOR* editor = user;
    PANEL_SCRIPT_CODE_STATE* code = &editor->script_graph.code;
    // Alt and a letter also types it on Linux.
    const b8 is_typed_again = code->skips_char && event->type == UI_KEY_EVENT_CHAR;
    code->skips_char = false;
    if (is_typed_again) return true;
    if (completion_key(code, event, edit, state, out_changed)) return true;
    b8 is_used = false;
    if (event->type == UI_KEY_EVENT_KEY) {
        const E_CODE_COMMAND command = command_from_key(editor, event);
        if (command != CODE_COMMAND_NONE) {
            code->command = command;
            is_used = true;
        } else if (event->key == UI_KEY_C && (event->modifiers & UI_MODIFIER_SHORTCUT) && !(event->modifiers & (UI_MODIFIER_SHIFT | UI_MODIFIER_ALT)) && !ui_text_edit_selection(state, 0, 0)) {
            // Without a selection, the whole line.
            const UI_CONTEXT* ui = ui_context_get_current();
            u32 start, end;
            editor_code_line_get(edit, state->cursor, &start, &end);
            if (end < edit->length) ++end;
            if (ui->config.clipboard_set && end > start) ui->config.clipboard_set(ui->config.platform_user_data, edit->text + start, end - start);
            is_used = true;
        }
    }
    if (!is_used) {
        const E_EDITOR_CODE_KEY result = editor_code_key_apply(edit, state, event);
        *out_changed = result == EDITOR_CODE_KEY_CHANGED;
        is_used = result != EDITOR_CODE_KEY_NONE;
    }
    code->skips_char = is_used && event->type == UI_KEY_EVENT_KEY && (event->modifiers & UI_MODIFIER_ALT);
    return is_used;
}

// In the fields of the bar.
static b8 bar_key(void* user, const UI_KEY_EVENT* event, UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state, b8* out_changed) {
    (void)edit;
    (void)state;
    (void)out_changed;
    if (event->type != UI_KEY_EVENT_KEY) return false;
    EDITOR* editor = user;
    PANEL_SCRIPT_CODE_STATE* code = &editor->script_graph.code;
    const E_CODE_COMMAND command = command_from_key(editor, event);
    switch (command) {
        case CODE_COMMAND_FIND:
        case CODE_COMMAND_REPLACE:
        case CODE_COMMAND_LINE:
        case CODE_COMMAND_FUNCTION:
        case CODE_COMMAND_BAR_CLOSE:
        case CODE_COMMAND_FIND_NEXT:
        case CODE_COMMAND_FIND_PREVIOUS: code->command = command; return true;
        default: return false;
    }
}

static void caret_set(PANEL_SCRIPT_CODE_STATE* code, u32 anchor, u32 cursor) {
    code->pending_anchor_offset = anchor;
    code->pending_caret_offset = cursor;
    code->has_pending_caret = true;
}

static void completion_open(PANEL_SCRIPT_CODE_STATE* code, const char* text, u32 cursor, b8 is_asked) {
    completion_close(code);
    const u32 length = (u32)strlen(text);
    if (cursor > length) cursor = length;
    b8 is_string = false, is_comment = false;
    editor_code_place_get(text, cursor, &is_string, &is_comment);
    if (is_comment) return;
    const u32 count = yscript_analysis_complete(code->analysis, &code->api_catalog, cursor, code->ac_items, SC_MAX_COMPLETIONS, &code->ac_replace_start, &code->ac_replace_end);
    const u32 typed = cursor - code->ac_replace_start;
    const char first = typed ? text[code->ac_replace_start] : 0;
    if (!count || (first >= '0' && first <= '9')) return;
    if (is_string && code->ac_items[0].kind != YSCRIPT_SYM_COMPONENT && code->ac_items[0].kind != YSCRIPT_SYM_PROPERTY) return;
    // All of it is there already.
    if (!is_asked && count == 1 && strlen(code->ac_items[0].insert_text) == typed && strncmp(code->ac_items[0].insert_text, text + code->ac_replace_start, typed) == 0) return;
    code->ac_count = count;
    code->ac_open = true;
    code->ac_dismissed = false;
    code->ac_trigger_cursor = cursor;
}

// To the next place, from what is found or from the caret.
static void find_step(EDITOR* editor, b8 is_backwards, b8 stays) {
    PANEL_SCRIPT_GRAPH_STATE* st = &editor->script_graph;
    PANEL_SCRIPT_CODE_STATE* code = &st->code;
    const UI_CONTEXT* ui = ui_context_get_current();
    u32 start = 0;
    if (ui && st->code_is_focused) {
        // From what is selected, which is what was found last.
        const UI_TEXT_EDIT_STATE at = ui->focus_edit;
        code->found_start = at.cursor < at.anchor ? at.cursor : at.anchor;
        code->found_end = at.cursor < at.anchor ? at.anchor : at.cursor;
    }
    const u32 length = (u32)strlen(st->code_buf), before = code->found_end > code->found_start ? code->found_start : code->last_cursor;
    const b8 has = editor_code_find(st->code_buf, length, code->find_buf, is_backwards || stays ? before : before + (code->found_end > code->found_start), is_backwards, code->find_matches_case, &start);
    code->found_start = has ? start : before;
    code->found_end = has ? start + (u32)strlen(code->find_buf) : before;
    code->wants_reveal = has;
    if (has && st->code_is_focused) caret_set(code, code->found_start, code->found_end);
}

static void bar_open(EDITOR* editor, E_SCRIPT_CODE_BAR bar) {
    PANEL_SCRIPT_GRAPH_STATE* st = &editor->script_graph;
    PANEL_SCRIPT_CODE_STATE* code = &st->code;
    const UI_CONTEXT* ui = ui_context_get_current();
    UI_TEXT_EDIT_BUFFER edit = {.text = st->code_buf, .length = (u32)strlen(st->code_buf), .capacity = st->code_buf_cap, .is_multiline = true};
    UI_TEXT_EDIT_STATE state = {code->last_cursor, code->last_cursor};
    if (ui && st->code_is_focused) state = ui->focus_edit;
    ui_text_edit_clamp(&edit, &state);
    u32 start = 0, end = 0;
    if (bar == SCRIPT_CODE_BAR_RENAME) {
        if (!editor_code_word_get(&edit, state.cursor, &start, &end) || end - start >= sizeof(code->rename_from)) return;
        snprintf(code->rename_from, sizeof(code->rename_from), "%.*s", (int)(end - start), edit.text + start);
        snprintf(code->bar_buf, sizeof(code->bar_buf), "%s", code->rename_from);
    } else if (bar == SCRIPT_CODE_BAR_LINE || bar == SCRIPT_CODE_BAR_FUNCTION) {
        code->bar_buf[0] = 0;
    } else {
        // What is selected, as long as it is in one line.
        if (ui_text_edit_selection(&state, &start, &end) && end - start < sizeof(code->find_buf) && !memchr(edit.text + start, '\n', end - start)) {
            snprintf(code->find_buf, sizeof(code->find_buf), "%.*s", (int)(end - start), edit.text + start);
        }
        code->found_start = start;
        code->found_end = start + (u32)strlen(code->find_buf);
        if (start == end) code->found_start = code->found_end = state.cursor;
    }
    code->bar = (u8)bar;
    code->bar_is_new = true;
    completion_close(code);
}

static void bar_close(PANEL_SCRIPT_CODE_STATE* code) {
    if (code->bar == SCRIPT_CODE_BAR_FIND || code->bar == SCRIPT_CODE_BAR_REPLACE) caret_set(code, code->found_start, code->found_end);
    else caret_set(code, code->last_cursor, code->last_cursor);
    code->bar = SCRIPT_CODE_BAR_NONE;
}

static void breakpoint_step(PANEL_SCRIPT_GRAPH_STATE* st, u32 line, b8 is_back) {
    u32 lines[YSCRIPT_DEBUG_MAX_BREAKPOINTS];
    const u32 count = yscript_graph_breakpoint_lines(st->graph, lines, YSCRIPT_DEBUG_MAX_BREAKPOINTS);
    u32 best = 0, edge = 0;
    for (u32 i = 0; i < count; ++i) {
        if (is_back ? lines[i] < line && lines[i] > best : lines[i] > line && (!best || lines[i] < best)) best = lines[i];
        if (!edge || (is_back ? lines[i] > edge : lines[i] < edge)) edge = lines[i];
    }
    if (!best) best = edge;
    if (!best) return;
    const u32 at = line_start_offset(st->code_buf, strlen(st->code_buf), best);
    caret_set(&st->code, at, at);
}

static void command_run(EDITOR* editor, E_CODE_COMMAND command, UI_BOX* area, b8 is_paused) {
    PANEL_SCRIPT_GRAPH_STATE* st = &editor->script_graph;
    PANEL_SCRIPT_CODE_STATE* code = &st->code;
    const u32 line = line_at_byte(st->code_buf, strlen(st->code_buf), code->last_cursor);
    const f32 scale = code->font_scale > 0.0f ? code->font_scale : 1.0f;
    switch (command) {
        case CODE_COMMAND_NONE: return;
        case CODE_COMMAND_COMPLETE: completion_open(code, st->code_buf, code->last_cursor, true); break;
        case CODE_COMMAND_FIND: bar_open(editor, SCRIPT_CODE_BAR_FIND); break;
        case CODE_COMMAND_REPLACE: bar_open(editor, SCRIPT_CODE_BAR_REPLACE); break;
        case CODE_COMMAND_LINE: bar_open(editor, SCRIPT_CODE_BAR_LINE); break;
        case CODE_COMMAND_FUNCTION: bar_open(editor, SCRIPT_CODE_BAR_FUNCTION); break;
        case CODE_COMMAND_RENAME: bar_open(editor, SCRIPT_CODE_BAR_RENAME); break;
        case CODE_COMMAND_BAR_CLOSE: bar_close(code); break;
        case CODE_COMMAND_FIND_NEXT:
        case CODE_COMMAND_FIND_PREVIOUS: find_step(editor, command == CODE_COMMAND_FIND_PREVIOUS, false); break;
        case CODE_COMMAND_BREAKPOINT:
            (void)yscript_graph_breakpoint_toggle_line(st->graph, line);
            panel_script_code_debug_sync_breakpoints(editor);
            break;
        case CODE_COMMAND_BREAKPOINTS_CLEAR: {
            u32 lines[YSCRIPT_DEBUG_MAX_BREAKPOINTS];
            const u32 count = yscript_graph_breakpoint_lines(st->graph, lines, YSCRIPT_DEBUG_MAX_BREAKPOINTS);
            for (u32 i = 0; i < count; ++i) (void)yscript_graph_breakpoint_toggle_line(st->graph, lines[i]);
            panel_script_code_debug_sync_breakpoints(editor);
        } break;
        case CODE_COMMAND_BREAKPOINT_NEXT:
        case CODE_COMMAND_BREAKPOINT_PREVIOUS: breakpoint_step(st, line, command == CODE_COMMAND_BREAKPOINT_PREVIOUS); break;
        case CODE_COMMAND_STEP_OVER: if (is_paused) (void)panel_script_code_debug_step(editor, YSCRIPT_DEBUG_STEP_OVER); break;
        case CODE_COMMAND_STEP_INTO: if (is_paused) (void)panel_script_code_debug_step(editor, YSCRIPT_DEBUG_STEP_INTO); break;
        case CODE_COMMAND_CONTINUE: if (is_paused) (void)panel_script_code_debug_continue(editor, 0.016f); break;
        case CODE_COMMAND_RUN: if (is_paused) (void)panel_script_code_debug_continue(editor, 0.016f); else (void)panel_script_code_debug_start(editor, false, 0.016f); break;
        case CODE_COMMAND_LARGER: code->font_scale = scale * 1.1f < 3.0f ? scale * 1.1f : 3.0f; break;
        case CODE_COMMAND_SMALLER: code->font_scale = scale / 1.1f > 0.5f ? scale / 1.1f : 0.5f; break;
        case CODE_COMMAND_SIZE_RESET: code->font_scale = 1.0f; break;
        case CODE_COMMAND_SCROLL_UP:
        case CODE_COMMAND_SCROLL_DOWN:
            if (!area) break;
            area->scroll[UI_AXIS_Y] += area->style.font_size * (command == CODE_COMMAND_SCROLL_UP ? -1.5f : 1.5f);
            if (area->scroll[UI_AXIS_Y] < 0.0f) area->scroll[UI_AXIS_Y] = 0.0f;
            break;
        case CODE_COMMAND_UNDO: panel_script_graph_undo(editor); break;
        case CODE_COMMAND_REDO: panel_script_graph_redo(editor); break;
    }
    engine_request_redraw();
}

b8 panel_script_code_apply_completion(EDITOR* editor, u32 item_index) {
    if (!editor || !editor->script_graph.graph || !editor->script_graph.code_buf) return false;
    PANEL_SCRIPT_GRAPH_STATE* st = &editor->script_graph;
    PANEL_SCRIPT_CODE_STATE* code = &st->code;
    UI_TEXT_EDIT_BUFFER edit = {.text = st->code_buf, .length = (u32)strlen(st->code_buf), .capacity = st->code_buf_cap, .is_multiline = true};
    UI_TEXT_EDIT_STATE state = {code->ac_replace_end, code->ac_replace_end};
    ui_text_edit_clamp(&edit, &state);
    if (!completion_insert(code, &edit, &state, item_index, false)) return false;
    completion_close(code);
    code->ac_dismissed = true;
    caret_set(code, state.cursor, state.cursor);
    (void)panel_script_graph_apply_source(editor, st->code_buf, edit.length, true, "Apply Completion", SC_CODE_UNDO_KEY);
    return true;
}

// ---- Bar: Find, Replace, Go to Line, Go to Function, Rename ----

static u32 bar_field(EDITOR* editor, const char* key, const char* name, char* text, u32 capacity, b8 is_first) {
    PANEL_SCRIPT_CODE_STATE* code = &editor->script_graph.code;
    ui_text_keys_filter(bar_key, editor);
    const u32 result = ui_text_input(key, text, capacity);
    ui_text_keys_filter(0, 0);
    UI_BOX* field = ui_last_box();
    ui_accessible_name(name);
    if (field) {
        field->size[UI_AXIS_X] = UI_GROW(1);
        if (ui_focus_get() == field->id) code->bar_id = field->id;
        if (is_first && code->bar_is_new) {
            code->bar_is_new = false;
            ui_text_focus_all(field);
        }
    }
    return result;
}

static void source_replace(EDITOR* editor, UI_TEXT_EDIT_BUFFER* edit, const char* label) {
    PANEL_SCRIPT_GRAPH_STATE* st = &editor->script_graph;
    (void)panel_script_graph_apply_source(editor, st->code_buf, edit->length, true, label, 0);
    panel_script_code_on_source_changed(&st->code, st->code_buf, strlen(st->code_buf));
}

static void bar_build(EDITOR* editor) {
    PANEL_SCRIPT_GRAPH_STATE* st = &editor->script_graph;
    PANEL_SCRIPT_CODE_STATE* code = &st->code;
    if (!code->bar) return;
    const UI_THEME* sizes = editor_sizes();
    const UI_THEME* theme = ui_theme_get();
    const UI_CONTEXT* ui = ui_context_get_current();
    const b8 shift = ui && (ui->input.modifiers & UI_MODIFIER_SHIFT) != 0;
    UI_TEXT_EDIT_BUFFER edit = {.text = st->code_buf, .length = (u32)strlen(st->code_buf), .capacity = st->code_buf_cap, .is_multiline = true};
    UI_BOX* column = ui_column_begin("##sc_find_bar");
    column->size[UI_AXIS_X] = UI_GROW(1);
    column->layout.gap = sizes->gap_small;
    column->layout.padding = (UI_EDGES){sizes->gap_small, 0.0f, sizes->gap_small, sizes->gap_small};
    UI_BOX* row = ui_row_begin("##sc_find_row");
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->layout.gap = sizes->gap_small;
    row->layout.cross_align = UI_ALIGN_CENTER;
    b8 is_done = false;
    if (code->bar == SCRIPT_CODE_BAR_FIND || code->bar == SCRIPT_CODE_BAR_REPLACE) {
        editor_row_icon(UI_ICON_SEARCH, theme->text_muted);
        const u32 result = bar_field(editor, "##sc_find", "Find", code->find_buf, sizeof(code->find_buf), true);
        if (result & UI_TEXT_INPUT_CHANGED) find_step(editor, false, true);
        if (result & UI_TEXT_INPUT_SUBMITTED) find_step(editor, shift, false);
        if (code->find_buf[0]) {
            u32 index = 0;
            const u32 count = editor_code_find_count(st->code_buf, edit.length, code->find_buf, code->find_matches_case, code->found_start, &index);
            char text[48];
            if (!count) snprintf(text, sizeof(text), "No match");
            else if (index) snprintf(text, sizeof(text), "%u of %u", index, count);
            else snprintf(text, sizeof(text), count == 1 ? "%u match" : "%u matches", count);
            UI_BOX* label = editor_muted(ui_label(text));
            if (label && !count) label->style.text_color = editor_code_look_get().error;
        }
        if (editor_icon_button("##sc_find_up", UI_ICON_CHEVRON_UP, "Previous (Shift+F3)")) find_step(editor, true, false);
        if (editor_icon_button("##sc_find_down", UI_ICON_CHEVRON_DOWN, "Next (F3)")) find_step(editor, false, false);
        const b8 is_case = editor_icon_button("##sc_find_case", UI_ICON_CASE_SENSITIVE, code->find_matches_case ? "Upper and lower case matter: on" : "Upper and lower case matter: off");
        if (code->find_matches_case && ui_last_box()) ui_last_box()->style.text_color = theme->accent;
        if (is_case) {
            code->find_matches_case = !code->find_matches_case;
            find_step(editor, false, true);
        }
    } else {
        const b8 is_line = code->bar == SCRIPT_CODE_BAR_LINE, is_rename = code->bar == SCRIPT_CODE_BAR_RENAME;
        ui_label(is_line ? "Go to line" : is_rename ? "Rename to" : "Go to function");
        const u32 result = bar_field(editor, "##sc_bar_text", is_line ? "Line" : is_rename ? "New name" : "Function", code->bar_buf, sizeof(code->bar_buf), true);
        if ((result & UI_TEXT_INPUT_SUBMITTED) && is_line) {
            const u32 wanted = (u32)strtoul(code->bar_buf, 0, 10);
            if (wanted) code->last_cursor = line_start_offset(st->code_buf, edit.length, wanted);
            is_done = true;
        } else if ((result & UI_TEXT_INPUT_SUBMITTED) && is_rename) {
            b8 is_name = code->bar_buf[0] && !(code->bar_buf[0] >= '0' && code->bar_buf[0] <= '9');
            for (const char* c = code->bar_buf; *c; ++c) is_name &= sc_is_ident_char(*c);
            if (!is_name) {
                ui_toast(UI_TOAST_WARNING, "A name has only letters, digits and underscores, and no digit at its start.", 0.0f);
            } else {
                UI_TEXT_EDIT_STATE state = {code->last_cursor, code->last_cursor};
                if (strcmp(code->rename_from, code->bar_buf) != 0 && editor_code_name_replace(&edit, &state, code->rename_from, code->bar_buf)) source_replace(editor, &edit, "Rename");
                code->last_cursor = state.cursor;
                is_done = true;
            }
        } else if (!is_line && !is_rename) {
            const YSCRIPT_SYMBOL* symbols = 0;
            const u32 count = yscript_analysis_symbols(code->analysis, &symbols);
            b8 takes_first = (result & UI_TEXT_INPUT_SUBMITTED) != 0;
            ui_row_end();
            row = ui_row_begin("##sc_functions");
            row->layout.wrap = 1;
            row->size[UI_AXIS_X] = UI_GROW(1);
            row->layout.gap = sizes->gap_small;
            for (u32 i = 0; i < count && !is_done; ++i) {
                u32 at;
                if (symbols[i].kind != YSCRIPT_SYM_FUNC || (code->bar_buf[0] && !editor_code_find(symbols[i].name, (u32)strlen(symbols[i].name), code->bar_buf, 0, false, false, &at))) continue;
                ui_push_id_u64(i);
                if (ui_button(symbols[i].name) || takes_first) {
                    code->last_cursor = symbols[i].decl_offset;
                    is_done = true;
                }
                ui_pop_id();
            }
            if (takes_first) is_done = true;
        }
    }
    if (code->bar != SCRIPT_CODE_BAR_FUNCTION && editor_icon_button("##sc_bar_close", UI_ICON_X, "Close (Esc)")) is_done = true;
    ui_row_end();

    if (code->bar == SCRIPT_CODE_BAR_REPLACE) {
        row = ui_row_begin("##sc_replace_row");
        row->size[UI_AXIS_X] = UI_GROW(1);
        row->layout.gap = sizes->gap_small;
        row->layout.cross_align = UI_ALIGN_CENTER;
        editor_row_icon(UI_ICON_REPLACE, theme->text_muted);
        const u32 result = bar_field(editor, "##sc_replace", "Replace with", code->replace_buf, sizeof(code->replace_buf), false);
        const b8 is_one = ui_button("Replace") || (result & UI_TEXT_INPUT_SUBMITTED), is_all = ui_button("Replace All");
        UI_TEXT_EDIT_STATE state = {code->last_cursor, code->last_cursor};
        u32 index = 0;
        (void)editor_code_find_count(st->code_buf, edit.length, code->find_buf, code->find_matches_case, code->found_start, &index);
        if (is_all) {
            const u32 count = editor_code_replace_all(&edit, &state, code->find_buf, code->replace_buf, code->find_matches_case);
            if (count) source_replace(editor, &edit, "Replace All");
            code->found_start = code->found_end = code->last_cursor = state.cursor;
        } else if (is_one && index) {
            const u32 length = (u32)strlen(code->replace_buf);
            if (editor_code_replace(&edit, &state, code->found_start, code->found_end, code->replace_buf, length)) {
                code->last_cursor = code->found_start + length;
                code->found_start = code->found_end = code->last_cursor;
                source_replace(editor, &edit, "Replace");
                find_step(editor, false, true);
            }
        } else if (is_one) {
            find_step(editor, false, true);
        }
        ui_row_end();
    }
    ui_column_end();
    if (is_done) bar_close(code);
}

// ---- Over the Text: the caret's line, what was found, the completions ----

static void overlay_build(const PANEL_SCRIPT_GRAPH_STATE* st, UI_CONTEXT* ui, const UI_BOX* area, const EDITOR_CODE_LOOK* look, f32 left, u32 caret_line, u32 paused_line) {
    const PANEL_SCRIPT_CODE_STATE* code = &st->code;
    if (!area || area->rect.w <= 0.0f || area->rect.h <= 0.0f) return;
    const char* text = st->code_buf;
    const u32 length = (u32)strlen(text);
    const f32 w = area->rect.w, h = area->rect.h;
    UI_PAINT_LIST* paint = ui_paint_list_begin(256);
    if (!paint) return;
    const u32 lines[2] = {paused_line, caret_line == paused_line ? 0 : caret_line};
    for (u32 i = 0; i < 2; ++i) {
        if (!lines[i]) continue;
        const CODE_CARET at = code_caret_get(ui, area, text, length, line_start_offset(text, length, lines[i]));
        const f32 top = at.y > 0.0f ? at.y : 0.0f, bottom = at.y + at.h < h ? at.y + at.h : h;
        const Color color = i ? look->line : (Color){{{look->executing.r, look->executing.g, look->executing.b, 0.18f}}};
        if (bottom > top) ui_paint_rect(paint, 0.0f, top, w, bottom - top, 0.0f, color);
    }
    const u32 found = (u32)strlen(code->find_buf);
    if ((code->bar == SCRIPT_CODE_BAR_FIND || code->bar == SCRIPT_CODE_BAR_REPLACE) && found) {
        u32 shown = 0;
        for (u32 from = 0, at = 0; from + found <= length && shown < 200; from = at + found) {
            if (!editor_code_find(text, length, code->find_buf, from, false, code->find_matches_case, &at) || at < from) break;
            const CODE_CARET start = code_caret_get(ui, area, text, length, at), end = code_caret_get(ui, area, text, length, at + found);
            if (start.y > h) break;
            if (start.y + start.h < 0.0f) continue;
            const f32 top = start.y > 0.0f ? start.y : 0.0f, bottom = start.y + start.h < h ? start.y + start.h : h;
            ui_paint_rect(paint, start.x, top, (end.y > start.y ? w : end.x) - start.x, bottom - top, 2.0f, at == code->found_start ? look->found_active : look->found);
            ++shown;
        }
    }
    UI_BOX* over = ui_custom_canvas("##sc_over", "", w, h, paint);
    if (!over) return;
    over->flags = UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_PASS_THROUGH;
    over->layout.float_offset = (Vector2){{{left, 0.0f}}};
    over->size[UI_AXIS_X] = UI_FIXED(w);
    over->size[UI_AXIS_Y] = UI_FIXED(h);
    over->style.background = (Color){0};
    over->style.border_width = 0.0f;
}

static void completions_build(EDITOR* editor, UI_CONTEXT* ui, const UI_BOX* area, const EDITOR_CODE_LOOK* look) {
    PANEL_SCRIPT_GRAPH_STATE* st = &editor->script_graph;
    PANEL_SCRIPT_CODE_STATE* code = &st->code;
    if (!code->ac_open || !code->ac_count || !area || !ui) return;
    const UI_THEME* sizes = editor_sizes();
    const UI_THEME* theme = ui_theme_get();
    const f32 font = area->style.font_size;
    const f32 row_height = sizes->control_height >= 44.0f ? sizes->control_height : font * 1.7f;  // large enough for fingers
    const u32 rows = completion_rows(code);
    const f32 inside = 3.0f, height = row_height * (f32)rows + inside * 2.0f;
    const UI_BOX* screen = ui_box_root();
    const f32 screen_w = screen ? screen->size[UI_AXIS_X].value : 0.0f, screen_h = screen ? screen->size[UI_AXIS_Y].value : 0.0f;
    f32 width = font * 34.0f;
    if (screen_w > 0.0f && width > screen_w - 16.0f) width = screen_w - 16.0f;
    // The names are below each other: the list begins where the word does.
    const CODE_CARET at = code_caret_get(ui, area, st->code_buf, (u32)strlen(st->code_buf), code->ac_replace_start);
    f32 x = area->rect.x + at.x - font * 2.0f, y = area->rect.y + at.y + at.h + 2.0f;
    if (screen_w > 0.0f && x + width > screen_w - 8.0f) x = screen_w - 8.0f - width;
    if (x < 8.0f) x = 8.0f;
    if (screen_h > 0.0f && y + height > screen_h - 8.0f && area->rect.y + at.y - height > 8.0f) y = area->rect.y + at.y - height - 2.0f;

    i32 picked = -1;
    ui_root_scope_begin();
    UI_BOX* list = ui_box_begin("##sc_ac_popup", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_TOPMOST | UI_BOX_FLAG_CLIP);
    if (list) {
        code->list_id = list->id;
        list->layout.axis = UI_AXIS_Y;
        list->layout.float_anchor = UI_FLOAT_WINDOW;
        list->layout.float_offset = (Vector2){{{x, y}}};
        list->layout.padding = UI_EDGES_ALL(inside);
        list->size[UI_AXIS_X] = UI_FIXED(width);
        list->size[UI_AXIS_Y] = UI_FIXED(height);
        list->style.background = look->list;
        list->style.border_color = theme->panel_border;
        list->style.border_width = theme->border_width;
        list->style.corner_radius = theme->corner_radius;
        list->style.shadow = theme->window_shadow;
        list->aria_label = "Completions";
        if (code->ac_top + rows > code->ac_count) code->ac_top = code->ac_count - rows;
        for (u32 i = code->ac_top; i < code->ac_top + rows; ++i) {
            const YSCRIPT_COMPLETION* item = &code->ac_items[i];
            ui_push_id_u64(i);
            UI_BOX* row = ui_box_begin("##sc_ac_row", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_CLIP);
            const UI_SIGNAL signal = ui_box_signal(row);
            row->role = UI_ROLE_BUTTON;
            row->aria_label = item->label;
            row->layout.cross_align = UI_ALIGN_CENTER;
            row->layout.gap = font * 0.5f;
            row->layout.padding = (UI_EDGES){font * 0.4f, 0.0f, font * 0.6f, 0.0f};
            row->size[UI_AXIS_X] = UI_GROW(1);
            row->size[UI_AXIS_Y] = UI_FIXED(row_height);
            row->style.corner_radius = theme->corner_radius * 0.5f;
            if ((i32)i == code->ac_selected) row->style.background = look->list_active;
            else if (signal.hovered) row->style.background = look->line;
            UI_BOX* icon = ui_label(editor_code_symbol_icon(item->kind));
            icon->style.text_color = editor_code_symbol_color(look, item->kind);
            icon->style.font_size = font;
            UI_BOX* name = ui_label(item->label);
            name->style.text_color = look->text;
            name->style.font = area->style.font;
            name->style.font_size = font;
            name->style.text_max_lines = 1;
            UI_BOX* detail = ui_label(item->detail);
            detail->size[UI_AXIS_X] = UI_GROW(1);
            detail->style.text_color = (i32)i == code->ac_selected ? look->text : look->number;
            detail->style.font_size = font * 0.85f;
            detail->style.text_align = UI_TEXT_ALIGN_END;
            detail->style.text_max_lines = 1;
            ui_box_end();
            ui_pop_id();
            if (signal.clicked) picked = (i32)i;
        }
        // Where in the list it is, if not all of it is shown.
        if (code->ac_count > rows) {
            const f32 track = height - inside * 2.0f, part = track / (f32)code->ac_count;
            UI_PAINT_LIST* paint = ui_paint_list_begin(1);
            if (paint) ui_paint_rect(paint, 0.0f, part * (f32)code->ac_top, 3.0f, part * (f32)rows, 1.5f, look->number);
            UI_BOX* bar = ui_custom_canvas("##sc_ac_bar", "", 3.0f, track, paint);
            if (bar) {
                bar->flags = UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_PASS_THROUGH;
                bar->layout.float_offset = (Vector2){{{width - 5.0f, inside}}};
                bar->size[UI_AXIS_X] = UI_FIXED(3.0f);
                bar->size[UI_AXIS_Y] = UI_FIXED(track);
                bar->style.background = (Color){0};
                bar->style.border_width = 0.0f;
            }
        }
        ui_box_end();
    }
    ui_root_scope_end();
    if (picked >= 0) (void)panel_script_code_apply_completion(editor, (u32)picked);
}

// ---- Main Script Code Pane Build ----

b8 panel_script_code_has_keys(const EDITOR* editor) {
    const PANEL_SCRIPT_CODE_STATE* code = &editor->script_graph.code;
    const UI_ID focus = ui_focus_get();
    return focus != UI_ID_NONE && (focus == code->area_id || (code->bar && focus == code->bar_id));
}

void panel_script_code_build(EDITOR* editor) {
    if (!editor) return;
    PANEL_SCRIPT_GRAPH_STATE* st = &editor->script_graph;
    PANEL_SCRIPT_CODE_STATE* code = &st->code;
    if (!st->graph) {
        panel_script_graph_empty_state_build(editor, "##sc_empty", "Script Code", "Open a .yscript file to edit it with syntax highlighting, diagnostics, autocomplete, and live debugging.");
        return;
    }

    const UI_THEME* sizes = editor_sizes();
    const UI_THEME* theme = ui_theme_get();
    UI_CONTEXT* ui_ctx = ui_context_get_current();
    const EDITOR_CODE_LOOK look = editor_code_look_get();

    if (!st->code_buf) {
        // Ensure code_buf exists even if a test sets state->graph directly without open_path.
        const char* init = st->current_text ? st->current_text : "";
        const u32 len = (u32)strlen(init);
        const u32 cap = len + 4096U;
        st->code_buf = yallocate_aligned(cap, 8, MEMORY_TAG_STRING);
        if (!st->code_buf) return;
        st->code_buf_cap = cap;
        memcpy(st->code_buf, init, len + 1U);
    }
    panel_script_code_on_source_changed(code, st->code_buf, strlen(st->code_buf));
    panel_script_code_refresh_api(editor, false);

    const YSCRIPT_RUNTIME* act_rt = 0;
    YSCRIPT_INSTANCE_HANDLE act_inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
    active_vm_get(editor, &act_rt, &act_inst, 0);
    YSCRIPT_DEBUG_STATE ds = {0};
    if (act_rt && yscript_instance_handle_is_valid(act_inst)) {
        (void)script_yscript_debug_state_get(act_rt, act_inst, &ds);
    }

    UI_BOX* root = ui_column_begin("##sc_root");
    root->size[UI_AXIS_X] = root->size[UI_AXIS_Y] = UI_GROW(1);
    const Vector2 ptr = ui_box_local_pointer(root);
    st->code_is_hovered = root->rect.w > 0.0f && ptr.x >= 0.0f && ptr.y >= 0.0f && ptr.x <= root->rect.w && ptr.y <= root->rect.h;

    // Toolbar
    UI_BOX* bar = ui_row_begin("##sc_bar");
    bar->size[UI_AXIS_X] = UI_GROW(1);
    bar->layout.gap = sizes->gap_small;
    bar->layout.padding = (UI_EDGES){sizes->gap_small, sizes->gap_small, sizes->gap_small, sizes->gap_small};
    bar->layout.cross_align = UI_ALIGN_CENTER;

    char title_buf[VFS_PATH_MAX + 8];
    const char* base = st->path[0] ? editor_assets_name(st->path) : "script.yscript";
    snprintf(title_buf, sizeof(title_buf), "%s%s", base, st->is_dirty ? "*" : "");
    ui_label(title_buf);

    if (editor_icon_button("##sc_graph", UI_ICON_WORKFLOW, "Show the Graph")) ui_dock_show(&editor->dock, EDITOR_PANE_SCRIPT_GRAPH);
    if (editor_icon_button("##sc_undo", UI_ICON_UNDO_2, "Undo")) panel_script_graph_undo(editor);
    if (editor_icon_button("##sc_redo", UI_ICON_REDO_2, "Redo")) panel_script_graph_redo(editor);
    if (editor_icon_button("##sc_save", UI_ICON_SAVE, "Save Script")) panel_script_graph_save(editor);
    if (editor_icon_button("##sc_find_open", UI_ICON_SEARCH, "Find and Replace (Ctrl+F, Ctrl+R)")) {
        if (code->bar) bar_close(code);
        else bar_open(editor, SCRIPT_CODE_BAR_REPLACE);
    }
    if (code->bar && ui_last_box()) ui_last_box()->style.text_color = theme->accent;
    if (editor_icon_button("##sc_fmt", UI_ICON_SPARKLES, "Format Script")) {
        u64 flen = 0;
        char* fmt = script_yscript_format_source(st->code_buf, strlen(st->code_buf), 0, &flen);
        if (fmt) {
            (void)panel_script_graph_apply_source(editor, fmt, flen, true, "Format Script", 0);
            yfree(fmt);
        }
    }
    if (editor_icon_button("##sc_ac_btn", UI_ICON_CODE, "Complete (Ctrl+Space)")) {
        caret_set(code, code->last_cursor, code->last_cursor);
        completion_open(code, st->code_buf, code->last_cursor, true);
    }

    ui_separator(0);
    if (!code->dbg.active && !ds.paused) {
        if (editor_icon_button("##sc_dbg_start", UI_ICON_BUG_PLAY, "Debug Script (Ctrl+Shift+X)")) (void)panel_script_code_debug_start(editor, false, 0.016f);
    } else if (ds.paused) {
        if (editor_icon_button("##sc_dbg_cont", UI_ICON_PLAY, "Continue (F12)")) (void)panel_script_code_debug_continue(editor, 0.016f);
        if (editor_icon_button("##sc_step_over", UI_ICON_REDO_DOT, "Step Over (F10)")) (void)panel_script_code_debug_step(editor, YSCRIPT_DEBUG_STEP_OVER);
        if (editor_icon_button("##sc_step_into", UI_ICON_ARROW_DOWN_TO_DOT, "Step Into (F11)")) (void)panel_script_code_debug_step(editor, YSCRIPT_DEBUG_STEP_INTO);
        if (editor_icon_button("##sc_step_out", UI_ICON_ARROW_UP_FROM_DOT, "Step Out")) (void)panel_script_code_debug_step(editor, YSCRIPT_DEBUG_STEP_OUT);
        if (editor_icon_button("##sc_dbg_stop", UI_ICON_BUG_STOP, "Stop Debugger")) panel_script_code_debug_stop(editor);
    } else {
        if (editor_icon_button("##sc_dbg_pause", UI_ICON_PAUSE, "Pause")) (void)panel_script_code_debug_pause(editor);
        if (editor_icon_button("##sc_dbg_stop", UI_ICON_BUG_STOP, "Stop Debugger")) panel_script_code_debug_stop(editor);
    }

    const YSCRIPT_ANALYSIS_DIAG* diags = 0;
    const u32 diag_count = code->analysis ? yscript_analysis_diagnostics(code->analysis, &diags) : 0;
    const b8 is_drawer_toggled = editor_icon_button("##sc_drawer_toggle", UI_ICON_PANEL_BOTTOM, code->show_drawer ? "Hide Problems and Variables" : "Show Problems and Variables");
    if (code->show_drawer && ui_last_box()) ui_last_box()->style.text_color = theme->accent;
    if (is_drawer_toggled) code->show_drawer = !code->show_drawer;
    if (diag_count) {
        char text[32];
        snprintf(text, sizeof(text), UI_ICON_CIRCLE_ALERT " %u", diag_count);
        UI_BOX* label = ui_label(text);
        label->style.text_color = look.error;
    }

    if (code->dbg.status[0]) {
        UI_BOX* dmsg = ui_label(code->dbg.status);
        dmsg->style.text_color = ds.paused ? look.executing : theme->accent;
    } else if (st->status_msg[0]) {
        UI_BOX* msg = ui_label(st->status_msg);
        msg->style.text_color = theme->accent;
    }
    ui_row_end();

    panel_script_graph_conflict_banner_build(editor);
    bar_build(editor);

    const char* text = st->code_buf;
    u32 text_len = (u32)strlen(text);
    u32 caret_offset = code->last_cursor;
    if (ui_ctx && code->area_id != UI_ID_NONE && ui_focus_get() == code->area_id) caret_offset = ui_ctx->focus_edit.cursor;
    const u32 caret_line = line_at_byte(text, text_len, caret_offset), paused_line = ds.paused ? ds.paused_line : 0;

    // Main editor row: numbers of lines | the text
    UI_BOX* body = ui_row_begin("##sc_editor_row");
    body->size[UI_AXIS_X] = body->size[UI_AXIS_Y] = UI_GROW(1);
    body->layout.gap = 0.0f;
    body->style.background = look.background;

    const f32 font = theme->font_size * (code->font_scale > 0.0f ? code->font_scale : 1.0f);
    UI_BOX* prev_area = code->area_id != UI_ID_NONE ? ui_box_from_id(code->area_id) : 0;
    const f32 gutter = gutter_draw_and_handle(editor, prev_area, &look, font, text, text_len, caret_line, paused_line);

    // The area measures its text while it handles keys: everything about it has to be right before.
    UI_THEME code_theme = *theme;
    code_theme.font_size = font;
    code_theme.text = look.text;
    code_theme.input = look.background;
    code_theme.border_width = 0.0f;
    code_theme.corner_radius = 0.0f;
    ui_theme_push(&code_theme);
    ui_text_keys_filter(code_key, editor);
    const u32 res = ui_text_area_styled("##sg_code_edit", st->code_buf, st->code_buf_cap, 0.0f, UI_BOX_FLAG_ACCEPT_TAB, sc_code_font_get(code));
    ui_text_keys_filter(0, 0);
    ui_theme_pop();
    UI_BOX* area = ui_last_box();
    ui_accessible_name("Script Code");
    if (area) {
        code->area_id = area->id;
        area->size[UI_AXIS_X] = area->size[UI_AXIS_Y] = UI_GROW(1);
    }
    st->code_is_focused = area && ui_focus_get() == area->id;
    if (st->code_is_focused && ui_ctx) code->last_cursor = ui_ctx->focus_edit.cursor;

    if (res & UI_TEXT_INPUT_CHANGED) {
        (void)panel_script_graph_apply_source(editor, st->code_buf, strlen(st->code_buf), true, "Edit Script Text", SC_CODE_UNDO_KEY);
        panel_script_code_on_source_changed(code, st->code_buf, strlen(st->code_buf));
    }
    if (st->code_is_focused && ui_ctx) {
        const u32 cur = code->last_cursor;
        if ((res & UI_TEXT_INPUT_CHANGED) && !code->ac_dismissed) {
            const char prev = cur > 0 && cur <= strlen(st->code_buf) ? st->code_buf[cur - 1U] : '\0';
            if (prev == '.' || prev == '@' || sc_is_ident_char(prev)) completion_open(code, st->code_buf, cur, false);
            else completion_close(code);
        } else if (code->ac_open && cur != code->ac_trigger_cursor) {
            completion_close(code);
        }
        if (res & UI_TEXT_INPUT_CHANGED) code->ac_dismissed = false;
    } else if (code->ac_open && !code->has_pending_caret) {
        // Not while one of them is pressed: that takes the focus.
        const UI_BOX* list = ui_box_from_id(code->list_id);
        const Vector2 at = list ? ui_box_local_pointer(list) : (Vector2){{{-1.0f, -1.0f}}};
        if (!list || at.x < 0.0f || at.y < 0.0f || at.x > list->rect.w || at.y > list->rect.h) completion_close(code);
    }

    // After the keys: it can change the text, and with it where the buffer is.
    command_run(editor, (E_CODE_COMMAND)code->command, area, ds.paused);
    code->command = CODE_COMMAND_NONE;

    text = st->code_buf;
    text_len = (u32)strlen(text);
    if (code->has_pending_caret && ui_ctx && area) {
        const u32 cursor = code->pending_caret_offset < text_len ? code->pending_caret_offset : text_len;
        const u32 anchor = code->pending_anchor_offset < text_len ? code->pending_anchor_offset : text_len;
        ui_focus_set(area->id);
        ui_ctx->focus_edit = (UI_TEXT_EDIT_STATE){.cursor = cursor, .anchor = anchor};
        code->has_pending_caret = false;
        code->last_cursor = cursor;
        code->wants_reveal = true;
        code->found_start = anchor < cursor ? anchor : cursor;
        code->found_end = anchor < cursor ? cursor : anchor;
        st->code_is_focused = true;
        engine_request_redraw();
    } else if (st->code_is_focused && ui_ctx && !code->bar) {
        code->found_start = code->found_end = code->last_cursor;
    }
    if (area) {
        if (!(ui_ctx && ui_ctx->composition_length && st->code_is_focused)) {
            ui_box_text_set_n(area, text, text_len);
            build_editor_runs(area, code, &look, text, text_len);
        }
        if (code->wants_reveal && area->rect.h > 0.0f) {
            code->wants_reveal = false;
            const CODE_CARET at = code_caret_get(ui_ctx, area, text, text_len, code->found_end > code->found_start ? code->found_start : code->last_cursor);
            if (at.y < at.h || at.y + at.h * 2.0f > area->rect.h) {
                area->scroll[UI_AXIS_Y] += at.y - area->rect.h * 0.4f;
                if (area->scroll[UI_AXIS_Y] < 0.0f) area->scroll[UI_AXIS_Y] = 0.0f;
            }
        }
    }
    code->has_sig_help = st->code_is_focused && yscript_analysis_signature_help(code->analysis, &code->api_catalog, code->last_cursor, &code->sig_help);
    overlay_build(st, ui_ctx, area, &look, gutter, caret_line, paused_line);

    ui_row_end();  // body

    // What is wrong in the caret's line, below the text as in Godot.
    const YSCRIPT_ANALYSIS_DIAG* caret_diag = first_diag_on_line(code, caret_line);
    if (caret_diag) {
        UI_BOX* db = ui_row_begin("##sc_inline_diag");
        db->size[UI_AXIS_X] = UI_GROW(1);
        db->layout.padding = (UI_EDGES){sizes->gap, sizes->gap_small, sizes->gap, sizes->gap_small};
        db->style.background = look.gutter.a > 0.0f ? look.gutter : look.background;
        char dtxt[220];
        snprintf(dtxt, sizeof(dtxt), UI_ICON_CIRCLE_ALERT " Line %u: %s", caret_diag->line, caret_diag->message);
        UI_BOX* dl = ui_label(dtxt);
        dl->style.text_color = caret_diag->is_warning ? look.warning : look.error;
        ui_row_end();
    }

    // Collapsible bottom drawer (Problems / Locals / Watch / Call Stack).
    drawer_build(editor);
    ui_column_end();  // root

    // Signature help above the caret, with the parameter that is typed now in the color of functions.
    if (code->has_sig_help && !code->ac_open && ui_ctx && ui_ctx->caret_rect.h > 0.0f) {
        UI_BOX* sig = ui_overlay_begin("##sc_sig_help");
        if (sig) {
            const f32 above = ui_ctx->caret_rect.y - theme->font_size * 1.6f - sizes->gap_small * 2.0f;
            sig->layout.float_offset = (Vector2){{{ui_ctx->caret_rect.x, above > 4.0f ? above : 4.0f}}};
            sig->style.background = look.list;
            sig->style.border_color = theme->panel_border;
            sig->style.border_width = theme->border_width;
            sig->style.corner_radius = theme->corner_radius;
            sig->layout.padding = UI_EDGES_ALL(sizes->gap_small);
            UI_BOX* label = ui_label(code->sig_help.signature);
            label->style.text_color = look.text;
            const char* active = code->sig_help.active_param < code->sig_help.param_count ? code->sig_help.param_labels[code->sig_help.active_param] : "";
            const char* found = active[0] ? strstr(code->sig_help.signature, active) : 0;
            UI_TEXT_RUN* run = found ? ui_frame_allocate(sizeof(UI_TEXT_RUN)) : 0;
            if (run) {
                *run = (UI_TEXT_RUN){.start = (u32)(found - code->sig_help.signature), .end = (u32)(found - code->sig_help.signature + strlen(active)), .color = look.kinds[YSCRIPT_HL_FUNCTION]};
                label->runs = run;
                label->run_count = 1;
            }
            ui_overlay_end();
        }
    }

    completions_build(editor, ui_ctx, area, &look);

    // Hover docs overlay via UI_TEXT_QUERY_HIT.
    code->has_hover = false;
    code->hover_diag[0] = '\0';
    if (area && ui_ctx && ui_ctx->config.text_query && area->rect.w > 0.0f && !code->ac_open && !code->has_sig_help) {
        const Vector2 lp = ui_box_local_pointer(area);
        if (lp.x >= 0.0f && lp.x <= area->rect.w && lp.y >= 0.0f && lp.y <= area->rect.h) {
            UI_TEXT_QUERY q = code_query_get(area, st->code_buf, (u32)strlen(st->code_buf));
            q.kind = UI_TEXT_QUERY_HIT;
            q.x = lp.x - area->style.border_width - area->layout.padding.left;
            q.y = lp.y - area->style.border_width - area->layout.padding.top + area->scroll[UI_AXIS_Y];
            ui_ctx->config.text_query(ui_ctx->config.platform_user_data, &q);
            const u32 hline = line_at_byte(st->code_buf, q.text.length, q.offset);
            const YSCRIPT_ANALYSIS_DIAG* hd = first_diag_on_line(code, hline);
            if (hd && q.offset >= hd->offset && q.offset <= hd->offset + hd->length) {
                snprintf(code->hover_diag, sizeof(code->hover_diag), "%s", hd->message);
            }
            code->has_hover = yscript_analysis_hover(code->analysis, &code->api_catalog, q.offset, &code->hover_info);
            if (code->has_hover || code->hover_diag[0]) {
                UI_BOX* hov = ui_overlay_begin("##sc_hover_doc");
                if (hov) {
                    hov->layout.axis = UI_AXIS_Y;
                    hov->layout.float_offset = (Vector2){{{ui_ctx->pointer.position.x + 12.0f, ui_ctx->pointer.position.y + 16.0f}}};
                    hov->style.background = look.list;
                    hov->style.border_color = theme->panel_border;
                    hov->style.border_width = theme->border_width;
                    hov->style.corner_radius = theme->corner_radius;
                    hov->layout.padding = UI_EDGES_ALL(sizes->gap_small);
                    if (code->hover_diag[0]) ui_label(code->hover_diag)->style.text_color = look.error;
                    if (code->has_hover) {
                        ui_label(code->hover_info.title)->style.text_color = look.text;
                        if (code->hover_info.doc[0]) ui_label(code->hover_info.doc)->style.text_color = look.number;
                    }
                    ui_overlay_end();
                }
            }
        }
    }
}

#else
typedef int panel_script_code_disabled_tu_;
#endif
