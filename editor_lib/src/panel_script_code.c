#include "panel_script_code.h"

#if defined(YUI_YWMAA) && defined(YSCRIPT_GRAPH_ENABLED) && YSCRIPT_GRAPH_ENABLED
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
#include <string.h>

#define SC_GUTTER_WIDTH     56.0f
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

static b8 sc_is_light_theme(const UI_THEME* theme) {
    return theme && (theme->panel_background.r + theme->panel_background.g + theme->panel_background.b) > 1.5f;
}

static Color sc_hl_color(E_YSCRIPT_HIGHLIGHT_KIND kind, const UI_THEME* theme) {
    if (sc_is_light_theme(theme)) {
        switch (kind) {
            case YSCRIPT_HL_COMMENT:   return (Color){{{0.38f, 0.44f, 0.40f, 1.0f}}};
            case YSCRIPT_HL_KEYWORD:   return (Color){{{0.72f, 0.14f, 0.36f, 1.0f}}};
            case YSCRIPT_HL_TYPE:      return (Color){{{0.08f, 0.42f, 0.56f, 1.0f}}};
            case YSCRIPT_HL_BUILTIN:   return (Color){{{0.46f, 0.24f, 0.68f, 1.0f}}};
            case YSCRIPT_HL_FUNCTION:  return (Color){{{0.12f, 0.34f, 0.72f, 1.0f}}};
            case YSCRIPT_HL_NUMBER:    return (Color){{{0.12f, 0.52f, 0.30f, 1.0f}}};
            case YSCRIPT_HL_STRING:    return (Color){{{0.68f, 0.38f, 0.08f, 1.0f}}};
            case YSCRIPT_HL_ATTRIBUTE: return (Color){{{0.62f, 0.22f, 0.64f, 1.0f}}};
            case YSCRIPT_HL_OPERATOR:  return (Color){{{0.36f, 0.36f, 0.42f, 1.0f}}};
            case YSCRIPT_HL_ERROR:     return (Color){{{0.82f, 0.14f, 0.14f, 1.0f}}};
            default:                   return theme->text;
        }
    }
    // Dark Godot-inspired palette.
    switch (kind) {
        case YSCRIPT_HL_COMMENT:   return (Color){{{0.48f, 0.53f, 0.58f, 1.0f}}};
        case YSCRIPT_HL_KEYWORD:   return (Color){{{0.96f, 0.46f, 0.54f, 1.0f}}};
        case YSCRIPT_HL_TYPE:      return (Color){{{0.36f, 0.82f, 0.88f, 1.0f}}};
        case YSCRIPT_HL_BUILTIN:   return (Color){{{0.78f, 0.62f, 0.96f, 1.0f}}};
        case YSCRIPT_HL_FUNCTION:  return (Color){{{0.42f, 0.74f, 0.98f, 1.0f}}};
        case YSCRIPT_HL_NUMBER:    return (Color){{{0.62f, 0.90f, 0.68f, 1.0f}}};
        case YSCRIPT_HL_STRING:    return (Color){{{0.96f, 0.80f, 0.46f, 1.0f}}};
        case YSCRIPT_HL_ATTRIBUTE: return (Color){{{0.96f, 0.66f, 0.38f, 1.0f}}};
        case YSCRIPT_HL_OPERATOR:  return (Color){{{0.76f, 0.80f, 0.86f, 1.0f}}};
        case YSCRIPT_HL_ERROR:     return (Color){{{0.98f, 0.34f, 0.34f, 1.0f}}};
        default:                   return theme->text;
    }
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

// ---- Autocomplete Application ----

b8 panel_script_code_apply_completion(EDITOR* editor, u32 item_index) {
    if (!editor || !editor->script_graph.graph || !editor->script_graph.code_buf) return false;
    PANEL_SCRIPT_GRAPH_STATE* st = &editor->script_graph;
    PANEL_SCRIPT_CODE_STATE* code = &st->code;
    if (item_index >= code->ac_count) return false;

    const YSCRIPT_COMPLETION* item = &code->ac_items[item_index];
    const u32 cur_len = (u32)strlen(st->code_buf);
    const u32 rs = code->ac_replace_start <= cur_len ? code->ac_replace_start : cur_len;
    const u32 re = code->ac_replace_end <= cur_len ? code->ac_replace_end : cur_len;
    const u32 ins_len = (u32)strlen(item->insert_text);
    const u32 new_len = rs + ins_len + (cur_len - re);
    if (new_len + 1U >= st->code_buf_cap) return false;

    memmove(st->code_buf + rs + ins_len, st->code_buf + re, (size_t)(cur_len - re) + 1U);
    memcpy(st->code_buf + rs, item->insert_text, ins_len);

    code->ac_open = false;
    code->ac_dismissed = true;
    code->ac_count = 0;
    code->pending_caret_offset = rs + ins_len;
    code->has_pending_caret = true;

    (void)panel_script_graph_apply_source(editor, st->code_buf, new_len, true, "Apply Completion", SC_CODE_UNDO_KEY);
    return true;
}

// ---- Syntax Highlight Runs (strictly sorted, non-overlapping) ----

static void build_editor_runs(UI_BOX* area, const PANEL_SCRIPT_CODE_STATE* code, u64 text_len, const UI_THEME* theme) {
    if (!area || !code || text_len == 0) return;
    const YSCRIPT_ANALYSIS_DIAG* diags = 0;
    const u32 diag_count = code->analysis ? yscript_analysis_diagnostics(code->analysis, &diags) : 0;
    const u32 max_runs = code->hl_span_count + diag_count * 2U;
    if (max_runs == 0) return;

    UI_TEXT_RUN* runs = ui_frame_allocate(sizeof(UI_TEXT_RUN) * max_runs);
    if (!runs) return;

    const Color err_color = (Color){{{0.98f, 0.30f, 0.30f, 1.0f}}};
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
                Color col = in_hl ? sc_hl_color(code->hl_spans[hi].kind, theme) : err_color;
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

static f32 gutter_line_y(UI_CONTEXT* ui_ctx, const UI_BOX* area, const char* text, u64 text_len, u32 ln, f32 pad_top, f32 scroll_y, f32 line_h, f32* out_h) {
    f32 y = pad_top + (f32)(ln - 1U) * line_h - scroll_y;
    f32 h = line_h;
    if (ui_ctx && ui_ctx->config.text_query && area && area->rect.w > 0.0f) {
        const u32 off = line_start_offset(text, text_len, ln);
        UI_TEXT_QUERY q = {
            .kind = UI_TEXT_QUERY_CARET,
            .text = {
                .text = text,
                .length = (u32)text_len,
                .font_size = area->style.font_size,
                .font = area->style.font,
                .is_editable = true,
            },
            .align = UI_TEXT_ALIGN_START,
            .content_width = area->rect.w - area->style.border_width * 2.0f - area->layout.padding.left - area->layout.padding.right,
            .offset = off,
        };
        ui_ctx->config.text_query(ui_ctx->config.platform_user_data, &q);
        if (q.height > 0.0f) {
            y = pad_top + q.y - scroll_y;
            h = q.height;
        }
    }
    if (out_h) *out_h = h;
    return y;
}

static u32 gutter_line_at_y(UI_CONTEXT* ui_ctx, const UI_BOX* area, const char* text, u64 text_len, u32 line_count, f32 local_y, f32 pad_top, f32 scroll_y, f32 line_h) {
    if (line_count == 0) return 1U;
    if (local_y < pad_top) return 1U;
    for (u32 ln = 1U; ln <= line_count; ++ln) {
        f32 rh = line_h;
        const f32 y = gutter_line_y(ui_ctx, area, text, text_len, ln, pad_top, scroll_y, line_h, &rh);
        f32 next_y = y + rh;
        if (ln < line_count) {
            f32 next_h = line_h;
            const f32 ny = gutter_line_y(ui_ctx, area, text, text_len, ln + 1U, pad_top, scroll_y, line_h, &next_h);
            if (ny > y) next_y = ny;
        }
        if (local_y < next_y) return ln;
    }
    return line_count;
}

static void gutter_draw_and_handle(EDITOR* editor, const UI_BOX* area, const char* text, u64 text_len, u32 caret_line, u32 paused_line) {
    PANEL_SCRIPT_GRAPH_STATE* st = &editor->script_graph;
    PANEL_SCRIPT_CODE_STATE* code = &st->code;
    UI_CONTEXT* ui_ctx = ui_context_get_current();
    const UI_THEME* theme = ui_theme_get();
    const f32 line_h = (area ? area->style.font_size : theme->font_size) * 1.5f;
    const f32 pad_top = area ? (area->style.border_width + area->layout.padding.top) : theme->padding * 0.5f;
    const f32 scroll_y = area ? area->scroll[UI_AXIS_Y] : 0.0f;
    const f32 gutter_h = area && area->rect.h > 0.0f ? area->rect.h : 260.0f;
    const u32 line_count = count_lines_in_text(text, text_len);
    const f32 fsize = theme->font_size_small > 0.0f ? theme->font_size_small : theme->font_size * 0.88f;

    UI_PAINT_LIST* paint = ui_paint_list_begin(512);
    if (paint) {
        const Color bg = sc_is_light_theme(theme) ? (Color){{{0.90f, 0.91f, 0.93f, 1.0f}}} : (Color){{{0.09f, 0.10f, 0.12f, 1.0f}}};
        ui_paint_rect(paint, 0.0f, 0.0f, SC_GUTTER_WIDTH, gutter_h, 0.0f, bg);
        ui_paint_line(paint, SC_GUTTER_WIDTH - 1.0f, 0.0f, SC_GUTTER_WIDTH - 1.0f, gutter_h, 1.0f, theme->panel_border);

        const UI_BOX* prev_gutter = ui_box_from_id(ui_id_from_label("##sc_gutter"));
        Vector2 local_ptr = {0};
        b8 hover_valid = false;
        if (prev_gutter && ui_ctx && prev_gutter->rect.w > 0.0f) {
            local_ptr = ui_box_local_pointer(prev_gutter);
            hover_valid = local_ptr.x >= 0.0f && local_ptr.x <= prev_gutter->rect.w && local_ptr.y >= 0.0f && local_ptr.y <= prev_gutter->rect.h;
        }
        const u32 hover_line = hover_valid ? gutter_line_at_y(ui_ctx, area, text, text_len, line_count, local_ptr.y, pad_top, scroll_y, line_h) : 0;

        for (u32 ln = 1U; ln <= line_count; ++ln) {
            f32 rh = line_h;
            const f32 y = gutter_line_y(ui_ctx, area, text, text_len, ln, pad_top, scroll_y, line_h, &rh);
            if (y + rh < 0.0f || y > gutter_h) continue;

            if (paused_line == ln) {
                ui_paint_rect(paint, 0.0f, y, SC_GUTTER_WIDTH - 1.0f, rh, 0.0f, (Color){{{0.58f, 0.42f, 0.10f, 0.45f}}});
                ui_paint_text(paint, 3.0f, y + (rh - fsize) * 0.5f, fsize, (Color){{{0.98f, 0.80f, 0.24f, 1.0f}}}, ">");
            } else if (caret_line == ln) {
                ui_paint_rect(paint, 0.0f, y, SC_GUTTER_WIDTH - 1.0f, rh, 0.0f, (Color){{{1.0f, 1.0f, 1.0f, 0.06f}}});
            }

            if (yscript_graph_breakpoint_has_line(st->graph, ln)) {
                ui_paint_circle(paint, 12.0f, y + rh * 0.5f, 4.8f, (Color){{{0.92f, 0.24f, 0.24f, 1.0f}}});
            } else if (hover_line == ln) {
                ui_paint_circle(paint, 12.0f, y + rh * 0.5f, 4.0f, (Color){{{0.92f, 0.24f, 0.24f, 0.28f}}});
            }

            const YSCRIPT_ANALYSIS_DIAG* dg = first_diag_on_line(code, ln);
            if (dg) {
                ui_paint_circle(paint, 22.0f, y + rh * 0.5f, 3.4f, (Color){{{0.98f, 0.42f, 0.18f, 1.0f}}});
            }

            char num[16];
            snprintf(num, sizeof(num), "%u", ln);
            const Color tc = (ln == caret_line || ln == paused_line) ? theme->text : theme->text_muted;
            const f32 nx = SC_GUTTER_WIDTH - 8.0f - (f32)strlen(num) * (fsize * 0.58f);
            ui_paint_text(paint, nx > 24.0f ? nx : 24.0f, y + (rh - fsize) * 0.5f, fsize, tc, num);
        }
    }

    UI_BOX* gbox = ui_custom_canvas("##sc_gutter", "Script Line Numbers and Breakpoints", SC_GUTTER_WIDTH, 0.0f, paint);
    if (!gbox) return;
    gbox->size[UI_AXIS_X] = UI_FIXED(SC_GUTTER_WIDTH);
    gbox->size[UI_AXIS_Y] = UI_GROW(1);
    gbox->style.border_width = 0.0f;
    gbox->style.cursor = UI_CURSOR_HAND;

    Vector2 pos = {0};
    b8 down = false, pressed = false, released = false;
    if (ui_custom_pointer(gbox, &pos, &down, &pressed, &released) && pressed) {
        const u32 clicked_line = gutter_line_at_y(ui_ctx, area, text, text_len, line_count, pos.y, pad_top, scroll_y, line_h);
        (void)yscript_graph_breakpoint_toggle_line(st->graph, clicked_line);
        panel_script_code_debug_sync_breakpoints(editor);
        engine_request_redraw();
    }
    if (ui_box_signal(gbox).hovered) {
        const Vector2 lp = ui_box_local_pointer(gbox);
        const u32 hline = gutter_line_at_y(ui_ctx, area, text, text_len, line_count, lp.y, pad_top, scroll_y, line_h);
        const YSCRIPT_ANALYSIS_DIAG* dg = first_diag_on_line(code, hline);
        if (dg) ui_tooltip(dg->message);
    }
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
                    code->pending_caret_offset = diags[i].offset;
                    code->has_pending_caret = true;
                    if (code->area_id != UI_ID_NONE) ui_focus_set(code->area_id);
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

// ---- Main Script Code Pane Build ----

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

    if (!st->code_buf) {
        // Ensure code_buf exists even if a test sets state->graph directly without open_path.
        const char* init = st->current_text ? st->current_text : "";
        const u32 len = (u32)strlen(init);
        const u32 cap = len + 4096U;
        st->code_buf = yallocate_aligned(cap, 8, MEMORY_TAG_STRING);
        if (st->code_buf) {
            st->code_buf_cap = cap;
            memcpy(st->code_buf, init, len + 1U);
        }
    }
    const char* text = st->code_buf ? st->code_buf : "";
    const u64 text_len = strlen(text);
    panel_script_code_on_source_changed(code, text, text_len);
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

    if (ui_button(UI_ICON_GIT_BRANCH " Graph")) ui_dock_show(&editor->dock, EDITOR_PANE_SCRIPT_GRAPH);
    if (editor_icon_button("##sc_undo", UI_ICON_UNDO_2, "Undo")) panel_script_graph_undo(editor);
    if (editor_icon_button("##sc_redo", UI_ICON_REDO_2, "Redo")) panel_script_graph_redo(editor);
    if (editor_icon_button("##sc_save", UI_ICON_SAVE, "Save Script")) panel_script_graph_save(editor);
    if (editor_icon_button("##sc_fmt", UI_ICON_SPARKLES, "Format Script")) {
        u64 flen = 0;
        char* fmt = script_yscript_format_source(text, text_len, 0, &flen);
        if (fmt) {
            (void)panel_script_graph_apply_source(editor, fmt, flen, true, "Format Script", 0);
            yfree(fmt);
        }
    }
    if (editor_icon_button("##sc_ac_btn", UI_ICON_CODE, "Trigger Autocomplete (Ctrl+Space)")) {
        u32 cur = (ui_ctx && ui_focus_get() == code->area_id) ? ui_ctx->focus_edit.cursor : code->last_cursor;
        code->ac_count = yscript_analysis_complete(code->analysis, &code->api_catalog, cur, code->ac_items, SC_MAX_COMPLETIONS, &code->ac_replace_start, &code->ac_replace_end);
        code->ac_open = code->ac_count > 0;
        code->ac_dismissed = false;
        code->ac_selected = 0;
        code->ac_trigger_cursor = cur;
    }

    ui_separator(0);
    if (!code->dbg.active && !ds.paused) {
        if (editor_icon_button("##sc_dbg_start", UI_ICON_BUG_PLAY, "Debug Script")) (void)panel_script_code_debug_start(editor, false, 0.016f);
    } else if (ds.paused) {
        if (editor_icon_button("##sc_dbg_cont", UI_ICON_PLAY, "Continue")) (void)panel_script_code_debug_continue(editor, 0.016f);
        if (ui_button_key("sc_step_over", "Over")) (void)panel_script_code_debug_step(editor, YSCRIPT_DEBUG_STEP_OVER);
        if (ui_button_key("sc_step_into", "Into")) (void)panel_script_code_debug_step(editor, YSCRIPT_DEBUG_STEP_INTO);
        if (ui_button_key("sc_step_out", "Out")) (void)panel_script_code_debug_step(editor, YSCRIPT_DEBUG_STEP_OUT);
        if (editor_icon_button("##sc_dbg_stop", UI_ICON_BUG_STOP, "Stop Debugger")) panel_script_code_debug_stop(editor);
    } else {
        if (editor_icon_button("##sc_dbg_pause", UI_ICON_PAUSE, "Pause")) (void)panel_script_code_debug_pause(editor);
        if (editor_icon_button("##sc_dbg_stop", UI_ICON_BUG_STOP, "Stop Debugger")) panel_script_code_debug_stop(editor);
    }

    const YSCRIPT_ANALYSIS_DIAG* diags = 0;
    const u32 diag_count = code->analysis ? yscript_analysis_diagnostics(code->analysis, &diags) : 0;
    char drawer_lbl[48];
    snprintf(drawer_lbl, sizeof(drawer_lbl), diag_count ? "Errors (%u)" : "Panel", diag_count);
    if (ui_button_key("sc_drawer_toggle", drawer_lbl)) code->show_drawer = !code->show_drawer;

    if (code->dbg.status[0]) {
        UI_BOX* dmsg = ui_label(code->dbg.status);
        dmsg->style.text_color = ds.paused ? (Color){{{0.96f, 0.78f, 0.24f, 1.0f}}} : theme->accent;
    } else if (st->status_msg[0]) {
        UI_BOX* msg = ui_label(st->status_msg);
        msg->style.text_color = theme->accent;
    }
    ui_row_end();

    panel_script_graph_conflict_banner_build(editor);

    // Pre-compute caret line for gutter highlight.
    u32 caret_offset = code->last_cursor;
    if (ui_ctx && code->area_id != UI_ID_NONE && ui_focus_get() == code->area_id) {
        caret_offset = ui_ctx->focus_edit.cursor;
    }
    const u32 caret_line = line_at_byte(text, text_len, caret_offset);

    // Main editor row: Gutter | Syntax-highlighted code area
    UI_BOX* body = ui_row_begin("##sc_editor_row");
    body->size[UI_AXIS_X] = body->size[UI_AXIS_Y] = UI_GROW(1);
    body->layout.gap = 0.0f;

    UI_BOX* prev_area = code->area_id != UI_ID_NONE ? ui_box_from_id(code->area_id) : 0;
    gutter_draw_and_handle(editor, prev_area, text, text_len, caret_line, ds.paused ? ds.paused_line : 0);

    const u32 mono = sc_code_font_get(code);
    const u32 res = ui_text_area_styled("##sg_code_edit", st->code_buf, st->code_buf_cap, 0.0f, UI_BOX_FLAG_ACCEPT_TAB, mono);
    UI_BOX* area = ui_last_box();
    st->code_is_focused = area && ui_focus_get() == area->id;
    if (area) {
        code->area_id = area->id;
        area->size[UI_AXIS_X] = area->size[UI_AXIS_Y] = UI_GROW(1);
        // Apply syntax highlight + diagnostic underline runs when not IME-composing.
        if (!(ui_ctx && ui_ctx->composition_length && st->code_is_focused)) {
            build_editor_runs(area, code, text_len, theme);
        }
    }

    if (code->has_pending_caret && ui_ctx && area) {
        ui_focus_set(area->id);
        u32 off = code->pending_caret_offset <= strlen(st->code_buf) ? code->pending_caret_offset : (u32)strlen(st->code_buf);
        ui_ctx->focus_edit = (UI_TEXT_EDIT_STATE){.cursor = off, .anchor = off};
        code->has_pending_caret = false;
        code->last_cursor = off;
        st->code_is_focused = true;
    }

    if (res & UI_TEXT_INPUT_CHANGED) {
        const u64 new_len = strlen(st->code_buf);
        (void)panel_script_graph_apply_source(editor, st->code_buf, new_len, true, "Edit Script Text", SC_CODE_UNDO_KEY);
        panel_script_code_on_source_changed(code, st->code_buf, new_len);
        code->ac_dismissed = false;
    }

    if (st->code_is_focused && ui_ctx) {
        const u32 cur = ui_ctx->focus_edit.cursor;
        const char* cur_txt = st->code_buf;
        const u64 cur_len = strlen(cur_txt);
        code->last_cursor = cur;

        // Check keyboard triggers for Ctrl+Space autocomplete.
        u32 key_count = 0;
        const UI_KEY_EVENT* events = ui_key_events_get(&key_count);
        for (u32 i = 0; i < key_count; ++i) {
            if (events[i].type == UI_KEY_EVENT_KEY && events[i].key == UI_KEY_SPACE && (events[i].modifiers & UI_MODIFIER_SHORTCUT)) {
                code->ac_count = yscript_analysis_complete(code->analysis, &code->api_catalog, cur, code->ac_items, SC_MAX_COMPLETIONS, &code->ac_replace_start, &code->ac_replace_end);
                code->ac_open = code->ac_count > 0;
                code->ac_dismissed = false;
                code->ac_selected = 0;
                code->ac_trigger_cursor = cur;
            }
        }

        if ((res & UI_TEXT_INPUT_CHANGED) && !code->ac_dismissed) {
            char prev = cur > 0 && cur <= cur_len ? cur_txt[cur - 1U] : '\0';
            if (prev == '.' || prev == '@' || sc_is_ident_char(prev)) {
                code->ac_count = yscript_analysis_complete(code->analysis, &code->api_catalog, cur, code->ac_items, SC_MAX_COMPLETIONS, &code->ac_replace_start, &code->ac_replace_end);
                code->ac_open = code->ac_count > 0;
                if (code->ac_selected >= (i32)code->ac_count) code->ac_selected = 0;
                code->ac_trigger_cursor = cur;
            } else {
                code->ac_open = false;
            }
        } else if (code->ac_open && cur != code->ac_trigger_cursor) {
            code->ac_open = false;
        }

        code->has_sig_help = yscript_analysis_signature_help(code->analysis, &code->api_catalog, cur, &code->sig_help);
    } else {
        code->has_sig_help = false;
    }

    ui_row_end();  // body

    // Inline diagnostic strip for the caret's current line.
    const YSCRIPT_ANALYSIS_DIAG* caret_diag = first_diag_on_line(code, caret_line);
    if (caret_diag) {
        UI_BOX* db = ui_row_begin("##sc_inline_diag");
        db->size[UI_AXIS_X] = UI_GROW(1);
        db->layout.padding = (UI_EDGES){sizes->gap, sizes->gap_small * 0.5f, sizes->gap, sizes->gap_small * 0.5f};
        db->style.background = (Color){{{0.36f, 0.12f, 0.12f, 0.92f}}};
        char dtxt[200];
        snprintf(dtxt, sizeof(dtxt), "Line %u: %s", caret_diag->line, caret_diag->message);
        UI_BOX* dl = ui_label(dtxt);
        dl->style.text_color = (Color){{{0.98f, 0.80f, 0.78f, 1.0f}}};
        ui_row_end();
    }

    // Collapsible bottom drawer (Problems / Locals / Watch / Call Stack).
    drawer_build(editor);
    ui_column_end();  // root

    // Floating signature help above caret.
    if (code->has_sig_help && st->code_is_focused && ui_ctx && ui_ctx->caret_rect.h > 0.0f) {
        UI_BOX* sig = ui_overlay_begin("##sc_sig_help");
        if (sig) {
            sig->layout.float_offset = (Vector2){{{ui_ctx->caret_rect.x, ui_ctx->caret_rect.y - 34.0f > 4.0f ? ui_ctx->caret_rect.y - 34.0f : 4.0f}}};
            sig->style.background = theme->tooltip_bg;
            sig->style.border_color = theme->panel_border;
            sig->style.border_width = theme->border_width;
            sig->style.corner_radius = theme->corner_radius;
            sig->layout.padding = UI_EDGES_ALL(sizes->gap_small);
            ui_label(code->sig_help.signature);
            ui_overlay_end();
        }
    }

    // Floating clickable autocomplete list below caret.
    if (code->ac_open && code->ac_count > 0 && area && ui_ctx) {
        ui_root_scope_begin();
        UI_BOX* pop = ui_column_begin("##sc_ac_popup");
        if (pop) {
            pop->flags |= UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_TOPMOST;
            pop->layout.float_anchor = UI_FLOAT_WINDOW;
            pop->layout.float_offset = (Vector2){{{
                ui_ctx->caret_rect.h > 0.0f ? ui_ctx->caret_rect.x : area->rect.x + 16.0f,
                ui_ctx->caret_rect.h > 0.0f ? ui_ctx->caret_rect.y + ui_ctx->caret_rect.h + 4.0f : area->rect.y + 32.0f
            }}};
            pop->size[UI_AXIS_X] = UI_FIXED(300.0f);
            pop->style.background = theme->tooltip_bg;
            pop->style.border_color = theme->panel_border;
            pop->style.border_width = theme->border_width;
            pop->style.corner_radius = theme->corner_radius;
            pop->layout.padding = UI_EDGES_ALL(sizes->gap_small * 0.5f);
            pop->layout.gap = 1.0f;

            const u32 shown = code->ac_count > 8U ? 8U : code->ac_count;
            for (u32 i = 0; i < shown; ++i) {
                ui_push_id_u64(i);
                char lbl[160];
                if (code->ac_items[i].detail[0]) snprintf(lbl, sizeof(lbl), "%s  (%s)", code->ac_items[i].label, code->ac_items[i].detail);
                else snprintf(lbl, sizeof(lbl), "%s", code->ac_items[i].label);
                if (ui_button(lbl)) {
                    (void)panel_script_code_apply_completion(editor, i);
                }
                ui_pop_id();
            }
            ui_column_end();
        }
        ui_root_scope_end();
    }

    // Hover docs overlay via UI_TEXT_QUERY_HIT.
    code->has_hover = false;
    code->hover_diag[0] = '\0';
    if (area && ui_ctx && ui_ctx->config.text_query && area->rect.w > 0.0f) {
        const Vector2 lp = ui_box_local_pointer(area);
        if (lp.x >= 0.0f && lp.x <= area->rect.w && lp.y >= 0.0f && lp.y <= area->rect.h) {
            UI_TEXT_QUERY q = {
                .kind = UI_TEXT_QUERY_HIT,
                .text = {
                    .text = st->code_buf,
                    .length = (u32)strlen(st->code_buf),
                    .font_size = area->style.font_size,
                    .font = area->style.font,
                    .is_editable = true,
                },
                .align = UI_TEXT_ALIGN_START,
                .content_width = area->rect.w - area->style.border_width * 2.0f - area->layout.padding.left - area->layout.padding.right,
                .x = lp.x - area->style.border_width - area->layout.padding.left,
                .y = lp.y - area->style.border_width - area->layout.padding.top + area->scroll[UI_AXIS_Y],
            };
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
                    hov->layout.float_offset = (Vector2){{{ui_ctx->pointer.position.x + 12.0f, ui_ctx->pointer.position.y + 16.0f}}};
                    hov->style.background = theme->tooltip_bg;
                    hov->style.border_color = theme->panel_border;
                    hov->style.border_width = theme->border_width;
                    hov->style.corner_radius = theme->corner_radius;
                    hov->layout.padding = UI_EDGES_ALL(sizes->gap_small);
                    if (code->hover_diag[0]) ui_label(code->hover_diag);
                    if (code->has_hover) {
                        ui_label(code->hover_info.title);
                        if (code->hover_info.doc[0]) editor_muted(ui_label(code->hover_info.doc));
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
