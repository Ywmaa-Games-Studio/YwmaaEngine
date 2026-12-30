#include "panel_script_graph.h"

#if defined(YUI_YWMAA) && defined(YSCRIPT_GRAPH_ENABLED) && YSCRIPT_GRAPH_ENABLED
#include "editor_internal.h"

#include <assets/asset_registry.h>
#include <core/engine.h>
#include <core/logger.h>
#include <core/ymemory.h>
#include <core/ystring.h>
#include <io/file_watch.h>
#include <io/filesystem.h>
#include <scene/scene_tree.h>
#include <scripting/script_host.h>
#include <scripting/script_yscript.h>
#include <scripting/yhost_api.h>
#include <scripting/yscript_backend.h>
#include <systems/resource_system.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_paint.h>
#include <ui/ui_widgets.h>

#include <stdio.h>
#include <string.h>

//START Constants & palette
#define SG_NODE_WIDTH 204.0f
#define SG_SIDEBAR_LEFT_W 196.0f
#define SG_SIDEBAR_RIGHT_W 260.0f
#define SG_CODE_PANEL_W 340.0f
#define SG_CODE_MIN_CAP 4096U
#define SG_TEST_FUEL_BUDGET 50000ULL

static f32 sg_node_width(void) {
    return editor_sizes()->control_height >= 44.0f ? 236.0f : SG_NODE_WIDTH;
}

static Color sg_header_color(const YSGRAPH_NODE* n) {
    Color c;
    switch (n->kind) {
        case YSGRAPH_NODE_EVENT:     c = (Color){{{0.68f, 0.22f, 0.26f, 1.0f}}}; break;  // crimson
        case YSGRAPH_NODE_BRANCH:
        case YSGRAPH_NODE_WHILE:
        case YSGRAPH_NODE_RETURN:    c = (Color){{{0.34f, 0.30f, 0.66f, 1.0f}}}; break;  // indigo
        case YSGRAPH_NODE_CALL:      c = (Color){{{0.16f, 0.48f, 0.56f, 1.0f}}}; break;  // teal
        case YSGRAPH_NODE_SET_VAR:
        case YSGRAPH_NODE_LOCAL_VAR: c = (Color){{{0.42f, 0.50f, 0.22f, 1.0f}}}; break;  // olive
        case YSGRAPH_NODE_GET_VAR:
        case YSGRAPH_NODE_CONST:
        case YSGRAPH_NODE_MATH:
        case YSGRAPH_NODE_MAKE_VEC:
        case YSGRAPH_NODE_PURE_CALL: c = (Color){{{0.24f, 0.40f, 0.62f, 1.0f}}}; break;  // slate-blue
        case YSGRAPH_NODE_CODE:
        case YSGRAPH_NODE_EXPR:
        default:                     c = (Color){{{0.68f, 0.44f, 0.16f, 1.0f}}}; break;  // amber
    }
    if (n->exec_highlight > 0.0f) {
        f32 t = n->exec_highlight > 1.0f ? 1.0f : n->exec_highlight;
        c.r = c.r + (0.18f - c.r) * (0.55f * t);
        c.g = c.g + (0.86f - c.g) * (0.55f * t);
        c.b = c.b + (0.48f - c.b) * (0.55f * t);
    }
    return c;
}

static Color sg_socket_color(E_YSGRAPH_SOCKET_TYPE t) {
    switch (t) {
        case YSGRAPH_SOCK_FLOW:   return (Color){{{0.96f, 0.96f, 0.98f, 1.0f}}};  // crisp white
        case YSGRAPH_SOCK_BOOL:   return (Color){{{0.86f, 0.34f, 0.42f, 1.0f}}};  // rose
        case YSGRAPH_SOCK_INT:    return (Color){{{0.22f, 0.72f, 0.66f, 1.0f}}};  // teal
        case YSGRAPH_SOCK_FLOAT:  return (Color){{{0.54f, 0.80f, 0.36f, 1.0f}}};  // lime
        case YSGRAPH_SOCK_VEC:    return (Color){{{0.92f, 0.72f, 0.24f, 1.0f}}};  // gold
        case YSGRAPH_SOCK_COLOR:  return (Color){{{0.90f, 0.48f, 0.86f, 1.0f}}};  // magenta
        case YSGRAPH_SOCK_STRING: return (Color){{{0.92f, 0.56f, 0.26f, 1.0f}}};  // orange
        case YSGRAPH_SOCK_ENTITY: return (Color){{{0.36f, 0.64f, 0.96f, 1.0f}}};  // sky blue
        case YSGRAPH_SOCK_NAME:   return (Color){{{0.68f, 0.52f, 0.92f, 1.0f}}};  // violet
        default:                  return (Color){{{0.72f, 0.74f, 0.78f, 1.0f}}};  // light gray
    }
}

static E_UI_SOCKET_TYPE sg_ui_socket_type(E_YSGRAPH_SOCKET_TYPE t) {
    (void)t;
    return UI_SOCKET_CUSTOM;
}

static const char* const sg_var_types[] = {"float", "int", "bool", "string", "Vector3", "Vector2", "Color", "Entity", "Name"};
static const u32 sg_var_type_count = (u32)(sizeof(sg_var_types) / sizeof(sg_var_types[0]));

static b8 ends_with_ci(const char* path, const char* ending) {
    const u64 length = strlen(path), ending_length = strlen(ending);
    if (length < ending_length) return false;
    for (u64 i = 0; i < ending_length; ++i) {
        char c = path[length - ending_length + i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (c != ending[i]) return false;
    }
    return true;
}

static void str_dup_replace(char** slot, const char* src) {
    if (*slot) string_free(*slot);
    *slot = src ? string_duplicate(src) : 0;
}

static void code_buf_set(PANEL_SCRIPT_GRAPH_STATE* state, const char* text) {
    const char* s = text ? text : "";
    const u32 len = (u32)strlen(s);
    const u32 need = len + 1024U;
    if (!state->code_buf || need > state->code_buf_cap) {
        u32 ncap = state->code_buf_cap ? state->code_buf_cap * 2U : SG_CODE_MIN_CAP;
        while (ncap < need) ncap *= 2U;
        char* next = yallocate_aligned(ncap, 8, MEMORY_TAG_STRING);
        if (!next) return;
        if (state->code_buf) yfree(state->code_buf);
        state->code_buf = next;
        state->code_buf_cap = ncap;
    }
    if (len > 0) memcpy(state->code_buf, s, len);
    state->code_buf[len] = '\0';
    state->code_buf_dirty = false;
}

static void refresh_dirty_and_status(PANEL_SCRIPT_GRAPH_STATE* state) {
    state->is_dirty = (state->current_text && state->saved_text) ? (strcmp(state->current_text, state->saved_text) != 0) : false;
    if (!state->graph) {
        state->status_msg[0] = '\0';
    } else if (state->graph->has_errors && state->graph->diagnostic_count > 0) {
        const YSGRAPH_DIAG* d = &state->graph->diagnostics[0];
        snprintf(state->status_msg, sizeof(state->status_msg), "Line %u: %s", d->line, d->message);
    } else {
        state->status_msg[0] = '\0';
    }
}

static void sync_node_buffers(PANEL_SCRIPT_GRAPH_STATE* state) {
    state->synced_node_id = YSGRAPH_NONE;
}
//END Constants & palette

//START Undo
typedef struct SCRIPT_GRAPH_UNDO_STEP {
    char text[];
} SCRIPT_GRAPH_UNDO_STEP;

static E_YUNDO_RESULT sg_undo_apply(YUNDO* undo, YUNDO_STEP* step, E_YUNDO_DIRECTION direction, void* user_data) {
    (void)direction;
    PANEL_SCRIPT_GRAPH_STATE* state = user_data;
    const SCRIPT_GRAPH_UNDO_STEP* other = step->data;
    if (!state->current_text || !state->graph) return YUNDO_NOTHING;

    const u64 cur_len = strlen(state->current_text) + 1U;
    const u64 step_size = sizeof(SCRIPT_GRAPH_UNDO_STEP) + cur_len;
    SCRIPT_GRAPH_UNDO_STEP* swap = yundo_allocate(undo, step_size);
    if (!swap) return YUNDO_FAILED;
    memcpy(swap->text, state->current_text, cur_len);

    const u64 next_len = strlen(other->text);
    (void)yscript_graph_sync_from_source(state->graph, other->text, next_len);
    str_dup_replace(&state->current_text, other->text);
    code_buf_set(state, other->text);
    yundo_free(undo, step->data, step->size);
    *step = (YUNDO_STEP){.data = swap, .size = step_size};

    if (yscript_graph_node_find(state->graph, state->selected_node_id) < 0) state->selected_node_id = YSGRAPH_NONE;
    sync_node_buffers(state);
    refresh_dirty_and_status(state);
    engine_request_redraw();
    return YUNDO_DONE;
}

static void undo_register(PANEL_SCRIPT_GRAPH_STATE* state) {
    if (!state->undo) state->undo = yundo_create(0);
    if (state->undo && !state->undo_type) {
        state->undo_type = yundo_type_register(state->undo, &(YUNDO_TYPE_DESC){.name = "script_graph", .apply = sg_undo_apply, .user_data = state});
    }
}

static void push_undo_text(PANEL_SCRIPT_GRAPH_STATE* state, const char* before_text, const char* label, u64 join_key) {
    if (!state->undo || !state->undo_type || !before_text) return;
    const u64 len = strlen(before_text) + 1U;
    if (join_key) yundo_group_begin_joined(state->undo, label, join_key);
    else yundo_group_begin(state->undo, label);
    if (!yundo_has(state->undo, state->undo_type, 1U)) {
        SCRIPT_GRAPH_UNDO_STEP* st = yundo_push(state->undo, state->undo_type, 1U, 0, sizeof(SCRIPT_GRAPH_UNDO_STEP) + len);
        if (st) memcpy(st->text, before_text, len);
    }
    yundo_group_end(state->undo);
}

static void commit_graph_change(PANEL_SCRIPT_GRAPH_STATE* state, const char* before_text, const char* label, u64 join_key) {
    if (!state->graph) return;
    u64 len = 0;
    char* after = yscript_graph_to_source(state->graph, 0, &len);
    if (!after) return;
    if (!before_text || strcmp(after, before_text) != 0) {
        if (before_text) push_undo_text(state, before_text, label, join_key);
        str_dup_replace(&state->current_text, after);
        code_buf_set(state, after);
        refresh_dirty_and_status(state);
        engine_request_redraw();
    }
    yfree(after);
}

static char* snapshot_graph(const PANEL_SCRIPT_GRAPH_STATE* state) {
    if (!state->graph) return 0;
    u64 len = 0;
    return yscript_graph_to_source(state->graph, 0, &len);
}
//END Undo

//START Lifecycle
void panel_script_graph_init(PANEL_SCRIPT_GRAPH_STATE* state) {
    if (!state) return;
    yzero_memory(state, sizeof(*state));
    ui_graph_init(&state->graph_ui);
    state->selected_node_id = YSGRAPH_NONE;
    state->selected_var = -1;
    state->synced_node_id = YSGRAPH_NONE;
    snprintf(state->new_var_name, sizeof(state->new_var_name), "speed");
    snprintf(state->new_var_init, sizeof(state->new_var_init), "1.0");
}

void panel_script_graph_reset(PANEL_SCRIPT_GRAPH_STATE* state) {
    if (!state) return;
    if (state->file_watch) {
        file_watch_remove(state->file_watch);
        state->file_watch = 0;
    }
    yscript_graph_destroy(state->graph);
    state->graph = 0;
    str_dup_replace(&state->current_text, 0);
    str_dup_replace(&state->saved_text, 0);
    str_dup_replace(&state->drag_before_text, 0);
    if (state->code_buf) state->code_buf[0] = '\0';
    state->code_buf_dirty = false;
    if (state->undo) yundo_clear(state->undo);
    state->path[0] = '\0';
    state->asset_id = ASSET_ID_NONE;
    state->is_dirty = false;
    state->was_dragging = false;
    state->status_msg[0] = '\0';
    state->last_test_msg[0] = '\0';
    state->last_test_fuel = 0;
    state->last_trace_seq = 0;
    state->selected_node_id = YSGRAPH_NONE;
    state->selected_var = -1;
    state->synced_node_id = YSGRAPH_NONE;
    ui_graph_init(&state->graph_ui);
}

void panel_script_graph_destroy(PANEL_SCRIPT_GRAPH_STATE* state) {
    if (!state) return;
    panel_script_graph_reset(state);
    if (state->code_buf) {
        yfree(state->code_buf);
        state->code_buf = 0;
        state->code_buf_cap = 0;
    }
    if (state->undo) {
        yundo_destroy(state->undo);
        state->undo = 0;
        state->undo_type = 0;
    }
}

void panel_script_graph_code_unload(EDITOR* editor) {
    PANEL_SCRIPT_GRAPH_STATE* state = &editor->script_graph;
    if (state->undo && state->undo_type) yundo_type_remove(state->undo, state->undo_type);
    state->undo_type = 0;
}

void panel_script_graph_code_load(EDITOR* editor) {
    undo_register(&editor->script_graph);
}
//END Lifecycle

//START Open, Save, Live Sync, Undo, Execution
b8 panel_script_graph_open_path(EDITOR* editor, const char* path) {
    if (!editor || !path || !path[0]) return false;
    u64 size = 0;
    char* raw = filesystem_read_file(path, &size);
    if (!raw) {
        ui_toast(UI_TOAST_ERROR, "Couldn't read script file.", 6.0f);
        return false;
    }
    char* text = yallocate_aligned(size + 1U, 8, MEMORY_TAG_STRING);
    if (!text) {
        yfree(raw);
        return false;
    }
    if (size) memcpy(text, raw, size);
    text[size] = '\0';
    yfree(raw);

    YSCRIPT_GRAPH* g = yscript_graph_from_source(text, size, 0);
    if (!g) {
        yfree(text);
        ui_toast(UI_TOAST_ERROR, "Couldn't parse script into graph.", 6.0f);
        return false;
    }

    PANEL_SCRIPT_GRAPH_STATE* state = &editor->script_graph;
    panel_script_graph_reset(state);
    undo_register(state);
    state->graph = g;
    snprintf(state->path, sizeof(state->path), "%s", path);
    if (!editor->is_embedded) state->file_watch = file_watch_add(path);

    ASSET_INFO info;
    if (resource_system_registry() && asset_registry_find(resource_system_registry(), path, "", &info)) {
        state->asset_id = info.id;
    }

    u64 canon_len = 0;
    char* canon = yscript_graph_to_source(g, 0, &canon_len);
    const char* init_text = canon ? canon : text;
    str_dup_replace(&state->current_text, init_text);
    str_dup_replace(&state->saved_text, text);
    code_buf_set(state, init_text);
    if (canon) yfree(canon);
    yfree(text);

    if (state->undo) yundo_saved_set(state->undo);
    state->needs_frame_all = true;
    state->is_dirty = false;  // Opening an existing unformatted file isn't unsaved until edited.
    if (g->has_errors && g->diagnostic_count > 0) {
        snprintf(state->status_msg, sizeof(state->status_msg), "Line %u: %s", g->diagnostics[0].line, g->diagnostics[0].message);
    }
    sync_node_buffers(state);
    if (editor->has_project || editor->edit.tree) ui_dock_show(&editor->dock, EDITOR_PANE_SCRIPT_GRAPH);
    engine_request_redraw();
    return true;
}

b8 panel_script_graph_open_id(EDITOR* editor, ASSET_ID id) {
    ASSET_REGISTRY* reg = resource_system_registry();
    ASSET_INFO info;
    if (!editor || !reg || !asset_id_is_valid(id)) return false;
    if (!asset_registry_get(reg, id, &info) || info.type != ASSET_TYPE_SCRIPT || !info.path || !info.path[0] || !ends_with_ci(info.path, ".yscript")) return false;
    return panel_script_graph_open_path(editor, info.path);
}

b8 panel_script_graph_apply_source(EDITOR* editor, const char* source, u64 length, b8 record_undo, const char* undo_label, u64 join_key) {
    if (!editor || !editor->script_graph.graph || !source) return false;
    PANEL_SCRIPT_GRAPH_STATE* state = &editor->script_graph;
    char* copy = yallocate_aligned(length + 1U, 8, MEMORY_TAG_STRING);
    if (!copy) return false;
    if (length > 0) memcpy(copy, source, (size_t)length);
    copy[length] = '\0';

    if (record_undo && state->current_text && strcmp(state->current_text, copy) != 0) {
        push_undo_text(state, state->current_text, undo_label ? undo_label : "Edit Script Text", join_key);
    }

    const b8 ok = yscript_graph_sync_from_source(state->graph, copy, length);
    if (ok) {
        str_dup_replace(&state->current_text, copy);
        code_buf_set(state, copy);
        if (yscript_graph_node_find(state->graph, state->selected_node_id) < 0) state->selected_node_id = YSGRAPH_NONE;
        sync_node_buffers(state);
        refresh_dirty_and_status(state);
        engine_request_redraw();
    }
    yfree(copy);
    return ok;
}

void panel_script_graph_file_changed(EDITOR* editor, u32 watch) {
    if (!editor || !watch) return;
    PANEL_SCRIPT_GRAPH_STATE* state = &editor->script_graph;
    if (!state->graph || !state->path[0] || state->file_watch != watch) return;
    if (state->is_dirty) {
        snprintf(state->status_msg, sizeof(state->status_msg), "File changed on disk (unsaved graph edits kept).");
        engine_request_redraw();
        return;
    }
    u64 size = 0;
    char* raw = filesystem_read_file(state->path, &size);
    if (!raw) return;
    (void)panel_script_graph_apply_source(editor, raw, size, false, 0, 0);
    str_dup_replace(&state->saved_text, state->current_text);
    state->is_dirty = false;
    yfree(raw);
    engine_request_redraw();
}

b8 panel_script_graph_save(EDITOR* editor) {
    if (!editor) return false;
    PANEL_SCRIPT_GRAPH_STATE* state = &editor->script_graph;
    if (!state->graph || !state->path[0]) return false;
    u64 len = 0;
    char* text = yscript_graph_to_source(state->graph, 0, &len);
    if (!text) return false;
    const b8 ok = filesystem_write_file(state->path, text, len);
    if (!ok) {
        yfree(text);
        ui_toast(UI_TOAST_ERROR, "Failed to save script.", 6.0f);
        return false;
    }
    str_dup_replace(&state->current_text, text);
    str_dup_replace(&state->saved_text, text);
    code_buf_set(state, text);
    yfree(text);
    if (state->undo) yundo_saved_set(state->undo);
    refresh_dirty_and_status(state);
    engine_request_redraw();
    return true;
}

b8 panel_script_graph_undo(EDITOR* editor) {
    PANEL_SCRIPT_GRAPH_STATE* state = editor ? &editor->script_graph : 0;
    return state && state->undo && yundo_undo(state->undo);
}

b8 panel_script_graph_redo(EDITOR* editor) {
    PANEL_SCRIPT_GRAPH_STATE* state = editor ? &editor->script_graph : 0;
    return state && state->undo && yundo_redo(state->undo);
}

b8 panel_script_graph_is_unsaved(const EDITOR* editor) {
    return editor && editor->script_graph.graph && editor->script_graph.is_dirty;
}

b8 panel_script_graph_wants_shortcuts(const EDITOR* editor) {
    return editor && editor->script_graph.graph && editor->script_graph.is_hovered;
}

void panel_script_graph_live_host_set(EDITOR* editor, SCRIPT_HOST* host) {
    if (!editor) return;
    editor->script_graph.live_host = host;
    editor->script_graph.last_trace_seq = 0;
}

b8 panel_script_graph_test_tick(EDITOR* editor, f32 dt) {
    if (!editor || !editor->script_graph.graph || !editor->script_graph.current_text) return false;
    PANEL_SCRIPT_GRAPH_STATE* state = &editor->script_graph;
    if (!script_yscript_is_available()) {
        snprintf(state->last_test_msg, sizeof(state->last_test_msg), "YScript backend disabled.");
        return false;
    }

    // Re-emit source so line numbers on every node match the exact compiled buffer.
    u64 src_len = 0;
    char* src = yscript_graph_to_source(state->graph, 0, &src_len);
    if (!src) return false;

    YSCRIPT_RUNTIME* rt = yscript_runtime_create(0);
    YSCRIPT_BACKEND_ID bid = YSCRIPT_BACKEND_ID_INVALID;
    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){0});
    if (!rt || !tree || script_yscript_backend_register(rt, 0, &bid) != YSCRIPT_OK) {
        if (tree) scene_tree_destroy(tree);
        if (rt) yscript_runtime_destroy(rt);
        yfree(src);
        snprintf(state->last_test_msg, sizeof(state->last_test_msg), "Failed to initialize sandbox.");
        return false;
    }

    YSCRIPT_WORLD_HANDLE wh = yhost_world_register(rt, &(YHOST_WORLD_BINDING){.world = tree->world, .tree = tree});
    const ENTITY_HANDLE ent = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->transform, 0}}, 1);
    YSCRIPT_MODULE_HANDLE mod = YSCRIPT_MODULE_HANDLE_INVALID;
    E_YSCRIPT_STATUS st = yscript_module_load(rt, bid, &(YSCRIPT_MODULE_DESC){
        .name = state->path[0] ? state->path : "script_graph.yscript",
        .bytes = (const u8*)src,
        .byte_size = src_len,
        .capabilities = YSCRIPT_CAP_SAFE_DEFAULT,
        .tick_fuel_budget = SG_TEST_FUEL_BUDGET,
    }, &mod);
    yfree(src);

    b8 ok = false;
    if (st == YSCRIPT_OK) {
        YSCRIPT_INSTANCE_HANDLE inst = YSCRIPT_INSTANCE_HANDLE_INVALID;
        st = yscript_instance_create(rt, mod, ent, &inst);
        if (st == YSCRIPT_OK) {
            (void)yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_CREATE, &(YSCRIPT_CALL_ARGS){.entity = ent, .world = wh});
            u32 lines_c[64], lines_u[64];
            u64 seq = 0;
            u32 nc = script_yscript_instance_exec_trace(rt, inst, lines_c, 64U, &seq);
            st = yscript_instance_call(rt, inst, YSCRIPT_LIFECYCLE_ON_UPDATE, &(YSCRIPT_CALL_ARGS){.entity = ent, .world = wh, .delta_time = dt > 0.0f ? dt : 0.016f, .fuel_budget = SG_TEST_FUEL_BUDGET});
            u32 nu = script_yscript_instance_exec_trace(rt, inst, lines_u, 64U, &seq);
            state->last_test_fuel = script_yscript_instance_last_fuel_used(rt, inst);
            yscript_graph_mark_active_lines(state->graph, lines_c, nc, 1.0f);
            yscript_graph_mark_active_lines(state->graph, lines_u, nu, 1.0f);
            if (st == YSCRIPT_OK) {
                snprintf(state->last_test_msg, sizeof(state->last_test_msg), "Ran (%llu fuel)", (unsigned long long)state->last_test_fuel);
                ok = true;
            } else {
                snprintf(state->last_test_msg, sizeof(state->last_test_msg), "Stopped: %s (%llu fuel)", yscript_status_name(st), (unsigned long long)state->last_test_fuel);
            }
        }
    } else {
        snprintf(state->last_test_msg, sizeof(state->last_test_msg), "Compile failed: %s", yscript_status_name(st));
    }

    (void)yhost_world_unregister(wh);
    yscript_runtime_destroy(rt);
    scene_tree_destroy(tree);
    engine_request_redraw();
    return ok;
}
//END Open, Save, Live Sync, Undo, Execution

//START Empty State
static void empty_state_build(EDITOR* editor) {
    const UI_THEME* sizes = editor_sizes();
    UI_BOX* box = ui_scroll_begin("##sg_empty", 0.0f);
    box->size[UI_AXIS_X] = box->size[UI_AXIS_Y] = UI_GROW(1);
    UI_BOX* col = ui_column_begin("##sg_empty_col");
    col->size[UI_AXIS_X] = UI_GROW(1);
    col->layout.padding = UI_EDGES_ALL(sizes->padding * 2.0f);
    col->layout.gap = sizes->gap;

    ui_heading("Script Graph");
    editor_muted(ui_paragraph("Open a .yscript file to edit it visually and as text side by side. Changes round-trip live."));

    if (editor->assets.can_change && ui_button(UI_ICON_PLUS " New Script")) {
        char created[VFS_PATH_MAX];
        if (editor_scripts_file_new(editor, "res://scripts", created)) {
            panel_script_graph_open_path(editor, created);
        }
    }

    ASSET_REGISTRY* reg = resource_system_registry();
    if (reg) {
        ui_separator("Project Scripts");
        const u32 count = asset_registry_count(reg);
        u32 found = 0;
        for (u32 i = 0; i < count; ++i) {
            ASSET_INFO info;
            if (!asset_registry_at(reg, i, &info)) continue;
            if (info.type != ASSET_TYPE_SCRIPT || !info.path || !info.path[0] || !ends_with_ci(info.path, ".yscript")) continue;
            ++found;
            ui_push_id_u64(i);
            if (ui_button(info.path)) panel_script_graph_open_path(editor, info.path);
            ui_pop_id();
        }
        if (!found) editor_muted(ui_label("No .yscript files in the project yet."));
    }
    ui_column_end();
    ui_scroll_end();
}
//END Empty State

//START Canvas & Wire Drawing
static void draw_wires_into(UI_PAINT_LIST* paint, PANEL_SCRIPT_GRAPH_STATE* state) {
    if (!paint || !state || !state->graph) return;
    ui_graph_draw_grid(paint, &state->graph_ui, state->graph_ui.viewport_rect);
    const YSCRIPT_GRAPH* g = state->graph;
    const f32 nw = sg_node_width();

    for (u32 i = 0; i < g->link_count; ++i) {
        const YSGRAPH_LINK* lk = &g->links[i];
        const i32 fi = yscript_graph_node_find(g, lk->from_node);
        const i32 ti = yscript_graph_node_find(g, lk->to_node);
        if (fi < 0 || ti < 0) continue;
        const YSGRAPH_NODE* fn = &g->nodes[fi];
        const YSGRAPH_NODE* tn = &g->nodes[ti];
        if (lk->from_pin >= fn->output_count || lk->to_pin >= tn->input_count) continue;

        const u32 from_row = fn->input_count + lk->from_pin;
        const u32 to_row = lk->to_pin;
        const Vector2 a = {{{fn->pos.x + nw, ui_graph_socket_anchor_y(&state->graph_ui, fn->pos.y, fn->collapsed, from_row)}}};
        const Vector2 b = {{{tn->pos.x, ui_graph_socket_anchor_y(&state->graph_ui, tn->pos.y, tn->collapsed, to_row)}}};

        const b8 active = yscript_graph_link_is_active(g, i);
        Color col = active ? (Color){{{0.24f, 0.94f, 0.56f, 1.0f}}} : sg_socket_color(fn->outputs[lk->from_pin].type);
        f32 thick = lk->is_flow ? (active ? 4.0f : 3.0f) : (active ? 3.0f : 2.0f);
        ui_graph_wire(paint, &state->graph_ui, a, b, thick, col);
    }

    ui_graph_link_draw_preview(paint, &state->graph_ui);
}

static void frame_all_nodes(PANEL_SCRIPT_GRAPH_STATE* state) {
    if (!state->graph || state->graph->node_count == 0) {
        state->graph_ui.pan = (Vector2){{{40.0f, 40.0f}}};
        state->graph_ui.zoom = 1.0f;
        return;
    }
    const f32 nw = sg_node_width();
    const f32 nh = editor_sizes()->control_height >= 44.0f ? 260.0f : 160.0f;
    f32 min_x = state->graph->nodes[0].pos.x;
    f32 min_y = state->graph->nodes[0].pos.y;
    f32 max_x = min_x + nw;
    f32 max_y = min_y + nh;
    for (u32 i = 1; i < state->graph->node_count; ++i) {
        const YSGRAPH_NODE* n = &state->graph->nodes[i];
        if (n->pos.x < min_x) min_x = n->pos.x;
        if (n->pos.y < min_y) min_y = n->pos.y;
        if (n->pos.x + nw > max_x) max_x = n->pos.x + nw;
        if (n->pos.y + nh > max_y) max_y = n->pos.y + nh;
    }
    ui_graph_show(&state->graph_ui, (UI_RECT){min_x, min_y, max_x - min_x, max_y - min_y});
    if (editor_sizes()->control_height >= 44.0f && state->graph_ui.zoom < 1.0f) {
        state->graph_ui.zoom = 1.0f;
        state->graph_ui.pan.x = 24.0f - min_x;
        state->graph_ui.pan.y = 24.0f - min_y;
    }
}

static void add_node_menu_build(PANEL_SCRIPT_GRAPH_STATE* state) {
    if (!ui_menu_begin("##sg_add_menu", state->add_menu_pos)) return;
    static const struct { const char* label; E_YSGRAPH_NODE_KIND kind; const char* name; } items[] = {
        {"Event: OnCreate",        YSGRAPH_NODE_EVENT,     "on_create"},
        {"Event: OnUpdate",        YSGRAPH_NODE_EVENT,     "on_update"},
        {"Event: OnFixedUpdate",   YSGRAPH_NODE_EVENT,     "on_fixed_update"},
        {"Event: OnTriggerEnter",  YSGRAPH_NODE_EVENT,     "on_trigger_enter"},
        {"Event: OnEvent",         YSGRAPH_NODE_EVENT,     "on_event"},
        {"Flow: If / Branch",      YSGRAPH_NODE_BRANCH,    ""},
        {"Flow: While",            YSGRAPH_NODE_WHILE,     ""},
        {"Flow: Return",           YSGRAPH_NODE_RETURN,    ""},
        {"Call: Log",              YSGRAPH_NODE_CALL,      "yhost_log"},
        {"Call: Translate",        YSGRAPH_NODE_CALL,      "yhost_translate"},
        {"Call: Rotate Axis",      YSGRAPH_NODE_CALL,      "yhost_rotate_axis_angle"},
        {"Call: Emit Event",       YSGRAPH_NODE_CALL,      "yhost_event_emit"},
        {"Call: Play Audio",       YSGRAPH_NODE_CALL,      "yhost_audio_play"},
        {"Var: Set Variable",      YSGRAPH_NODE_SET_VAR,   "x"},
        {"Var: Get Variable",      YSGRAPH_NODE_GET_VAR,   "x"},
        {"Var: Local Variable",    YSGRAPH_NODE_LOCAL_VAR, "tmp"},
        {"Math: Add (+)",          YSGRAPH_NODE_MATH,      "+"},
        {"Math: Multiply (*)",     YSGRAPH_NODE_MATH,      "*"},
        {"Math: Compare (==)",     YSGRAPH_NODE_MATH,      "=="},
        {"Math: Vector3",          YSGRAPH_NODE_MAKE_VEC,  "Vector3"},
        {"Fallback: Code",         YSGRAPH_NODE_CODE,      "# custom code"},
        {"Fallback: Expression",   YSGRAPH_NODE_EXPR,      "0.0"},
    };
    const u32 count = (u32)(sizeof(items) / sizeof(items[0]));
    for (u32 i = 0; i < count; ++i) {
        if (ui_menu_item(items[i].label)) {
            char* snap = snapshot_graph(state);
            u32 nid = yscript_graph_node_add(state->graph, items[i].kind, items[i].name, state->add_world_pos);
            if (nid != YSGRAPH_NONE) {
                state->selected_node_id = nid;
                commit_graph_change(state, snap, "Add Script Node", 0);
            }
            if (snap) yfree(snap);
            ui_popup_close();
            break;
        }
    }
    ui_menu_end();
}
//END Canvas & Wire Drawing

//START Sidebars & Inspector
static void left_sidebar_build(PANEL_SCRIPT_GRAPH_STATE* state) {
    YSCRIPT_GRAPH* g = state->graph;
    const UI_THEME* sizes = editor_sizes();

    UI_BOX* side = ui_column_begin("##sg_left");
    side->size[UI_AXIS_X] = UI_FIXED(SG_SIDEBAR_LEFT_W);
    side->size[UI_AXIS_Y] = UI_GROW(1);
    side->layout.padding = UI_EDGES_ALL(sizes->padding);
    side->layout.gap = sizes->gap_small;

    ui_separator("Variables");
    ui_text_input("##sg_new_vname", state->new_var_name, sizeof(state->new_var_name));
    if (ui_last_box()) ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
    UI_BOX* row = ui_row_begin("##sg_new_vrow");
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->layout.gap = sizes->gap_small;
    ui_dropdown("##sg_new_vtype", &state->new_var_type, sg_var_types, sg_var_type_count);
    if (ui_last_box()) ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
    if (editor_icon_button("##sg_add_var", UI_ICON_PLUS, "Add Variable") && state->new_var_name[0]) {
        char* snap = snapshot_graph(state);
        if (yscript_graph_var_add(g, state->new_var_name, sg_var_types[state->new_var_type], state->new_var_init, false) >= 0) {
            commit_graph_change(state, snap, "Add Script Variable", 0);
        }
        if (snap) yfree(snap);
    }
    ui_row_end();

    i32 del_var = -1;
    for (u32 i = 0; i < g->var_count; ++i) {
        ui_push_id_u64(i);
        UI_BOX* vrow = ui_row_begin("##sg_vrow");
        vrow->size[UI_AXIS_X] = UI_GROW(1);
        vrow->layout.gap = sizes->gap_small * 0.5f;
        char lbl[96];
        snprintf(lbl, sizeof(lbl), "%s: %s", g->vars[i].name, g->vars[i].type_name[0] ? g->vars[i].type_name : "any");
        if (ui_button_key("##sg_vsel", lbl)) state->selected_var = (i32)i;
        if (ui_last_box()) ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
        if (editor_icon_button("##sg_vdel", UI_ICON_TRASH_2, "Delete Variable")) del_var = (i32)i;
        ui_row_end();
        ui_pop_id();
    }
    if (del_var >= 0) {
        char* snap = snapshot_graph(state);
        if (yscript_graph_var_delete(g, (u32)del_var)) {
            if (state->selected_var == del_var) state->selected_var = -1;
            commit_graph_change(state, snap, "Delete Script Variable", 0);
        }
        if (snap) yfree(snap);
    }

    ui_separator("Events");
    for (u32 i = 0; i < g->node_count; ++i) {
        const YSGRAPH_NODE* n = &g->nodes[i];
        if (n->kind != YSGRAPH_NODE_EVENT) continue;
        ui_push_id_u64(10000U + n->id);
        if (ui_button_key("##sg_ev", n->name)) {
            state->selected_node_id = n->id;
            ui_graph_show(&state->graph_ui, (UI_RECT){n->pos.x - 40.0f, n->pos.y - 40.0f, sg_node_width() + 260.0f, 220.0f});
        }
        if (ui_last_box()) ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
        ui_pop_id();
    }
    ui_column_end();
}

static void right_panel_build(EDITOR* editor, PANEL_SCRIPT_GRAPH_STATE* state) {
    const UI_THEME* sizes = editor_sizes();
    if (state->show_code_view) {
        UI_BOX* side = ui_column_begin("##sg_code_side");
        side->size[UI_AXIS_X] = UI_FIXED(SG_CODE_PANEL_W);
        side->size[UI_AXIS_Y] = UI_GROW(1);
        side->layout.padding = UI_EDGES_ALL(sizes->padding);
        side->layout.gap = sizes->gap_small;
        ui_label(".yscript Source (Live)");
        if (!state->code_buf) code_buf_set(state, state->current_text);
        const u32 res = ui_text_area("##sg_code_edit", state->code_buf, state->code_buf_cap, 360.0f);
        if (ui_last_box()) {
            ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
            ui_last_box()->size[UI_AXIS_Y] = UI_GROW(1);
        }
        if (res & UI_TEXT_INPUT_CHANGED) {
            (void)panel_script_graph_apply_source(editor, state->code_buf, strlen(state->code_buf), true, "Edit Script Text", (u64)(uintptr_t)state->code_buf);
        }
        ui_column_end();
        return;
    }

    UI_BOX* side = ui_column_begin("##sg_insp");
    side->size[UI_AXIS_X] = UI_FIXED(SG_SIDEBAR_RIGHT_W);
    side->size[UI_AXIS_Y] = UI_GROW(1);
    side->layout.padding = UI_EDGES_ALL(sizes->padding);
    side->layout.gap = sizes->gap_small;

    ui_separator("Node Inspector");
    const i32 sel_idx = yscript_graph_node_find(state->graph, state->selected_node_id);
    if (sel_idx < 0) {
        editor_muted(ui_paragraph("Select a node to edit its inputs, name, or inline code."));
        if (state->last_test_msg[0]) {
            ui_separator("Last Test Run");
            ui_paragraph(state->last_test_msg);
        }
        ui_column_end();
        return;
    }

    YSGRAPH_NODE* n = &state->graph->nodes[sel_idx];
    if (state->synced_node_id != n->id) {
        state->synced_node_id = n->id;
        snprintf(state->node_name_buf, sizeof(state->node_name_buf), "%s", n->name);
        snprintf(state->node_code_buf, sizeof(state->node_code_buf), "%s", n->raw_code ? n->raw_code : "");
        for (u32 i = 0; i < n->input_count && i < YSGRAPH_MAX_PINS; ++i) {
            snprintf(state->pin_default_bufs[i], sizeof(state->pin_default_bufs[i]), "%s", n->inputs[i].default_expr ? n->inputs[i].default_expr : "");
        }
    }

    ui_label(n->title);
    if (n->kind == YSGRAPH_NODE_EVENT || n->kind == YSGRAPH_NODE_CALL || n->kind == YSGRAPH_NODE_SET_VAR ||
        n->kind == YSGRAPH_NODE_GET_VAR || n->kind == YSGRAPH_NODE_LOCAL_VAR || n->kind == YSGRAPH_NODE_PURE_CALL) {
        editor_muted(ui_label("Name"));
        if (ui_text_input("##sg_nname", state->node_name_buf, sizeof(state->node_name_buf)) & UI_TEXT_INPUT_SUBMITTED) {
            char* snap = snapshot_graph(state);
            snprintf(n->name, sizeof(n->name), "%s", state->node_name_buf);
            if (n->kind == YSGRAPH_NODE_EVENT) snprintf(n->title, sizeof(n->title), "%s", n->name);
            else if (n->kind == YSGRAPH_NODE_GET_VAR) snprintf(n->title, sizeof(n->title), "Get %s", n->name);
            else if (n->kind == YSGRAPH_NODE_SET_VAR) snprintf(n->title, sizeof(n->title), "Set %s", n->name);
            else if (n->kind == YSGRAPH_NODE_LOCAL_VAR) snprintf(n->title, sizeof(n->title), "Local %s", n->name);
            else snprintf(n->title, sizeof(n->title), "%s", n->name);
            commit_graph_change(state, snap, "Rename Script Node", 0);
            if (snap) yfree(snap);
        }
    }

    if (n->kind == YSGRAPH_NODE_CODE || n->kind == YSGRAPH_NODE_EXPR || n->kind == YSGRAPH_NODE_CONST) {
        editor_muted(ui_label("Raw YScript"));
        if (ui_text_area("##sg_ncode", state->node_code_buf, sizeof(state->node_code_buf), 120.0f) & UI_TEXT_INPUT_CHANGED) {
            char* snap = snapshot_graph(state);
            (void)yscript_graph_node_set_code(state->graph, n->id, state->node_code_buf);
            commit_graph_change(state, snap, "Edit Raw Code Node", (u64)(uintptr_t)state->node_code_buf);
            if (snap) yfree(snap);
        }
        if (ui_last_box()) {
            ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
            ui_last_box()->size[UI_AXIS_Y] = UI_FIXED(120.0f);
        }
    }

    for (u32 i = 0; i < n->input_count && i < YSGRAPH_MAX_PINS; ++i) {
        if (n->inputs[i].type == YSGRAPH_SOCK_FLOW) continue;
        ui_push_id_u64(i);
        editor_muted(ui_label(n->inputs[i].name));
        if (ui_text_input("##sg_pdef", state->pin_default_bufs[i], sizeof(state->pin_default_bufs[i])) & UI_TEXT_INPUT_SUBMITTED) {
            char* snap = snapshot_graph(state);
            (void)yscript_graph_pin_set_default(state->graph, n->id, i, state->pin_default_bufs[i]);
            commit_graph_change(state, snap, "Edit Socket Default", 0);
            if (snap) yfree(snap);
        }
        ui_pop_id();
    }

    if (ui_button(UI_ICON_TRASH_2 " Delete Node")) {
        char* snap = snapshot_graph(state);
        if (yscript_graph_node_delete(state->graph, n->id)) {
            state->selected_node_id = YSGRAPH_NONE;
            sync_node_buffers(state);
            commit_graph_change(state, snap, "Delete Script Node", 0);
        }
        if (snap) yfree(snap);
    }

    if (state->last_test_msg[0]) {
        ui_separator("Last Test Run");
        ui_paragraph(state->last_test_msg);
    }
    ui_column_end();
}
//END Sidebars & Inspector

//START Main Panel Build
void panel_script_graph_build(EDITOR* editor) {
    if (!editor) return;
    PANEL_SCRIPT_GRAPH_STATE* state = &editor->script_graph;
    if (!state->graph) {
        empty_state_build(editor);
        return;
    }

    const UI_THEME* sizes = editor_sizes();
    UI_CONTEXT* ui_ctx = ui_context_get_current();
    const f32 dt = ui_ctx ? ui_ctx->animation_delta : 0.016f;
    yscript_graph_highlight_decay(state->graph, dt);

    // Poll optional live SCRIPT_HOST for execution trace highlighting.
    if (state->live_host && asset_id_is_valid(state->asset_id)) {
        u32 lines[64];
        u64 seq = 0;
        const u32 n = script_host_exec_trace(state->live_host, state->asset_id, lines, 64U, &seq);
        if (n > 0 && seq != state->last_trace_seq) {
            state->last_trace_seq = seq;
            yscript_graph_mark_active_lines(state->graph, lines, n, 0.55f);
            engine_request_redraw();
        }
    }

    UI_BOX* root = ui_column_begin("##sg_root");
    root->size[UI_AXIS_X] = root->size[UI_AXIS_Y] = UI_GROW(1);
    const Vector2 ptr = ui_box_local_pointer(root);
    state->is_hovered = root->rect.w > 0.0f && ptr.x >= 0.0f && ptr.y >= 0.0f && ptr.x <= root->rect.w && ptr.y <= root->rect.h;

    // Toolbar
    UI_BOX* bar = ui_row_begin("##sg_bar");
    bar->size[UI_AXIS_X] = UI_GROW(1);
    bar->layout.gap = sizes->gap_small;
    bar->layout.padding = (UI_EDGES){sizes->gap_small, sizes->gap_small, sizes->gap_small, sizes->gap_small};
    bar->layout.cross_align = UI_ALIGN_CENTER;

    char title_buf[VFS_PATH_MAX + 8];
    const char* base = state->path[0] ? editor_assets_name(state->path) : "script.yscript";
    snprintf(title_buf, sizeof(title_buf), "%s%s", base, state->is_dirty ? "*" : "");
    ui_label(title_buf);

    if (ui_button(UI_ICON_PLUS " Add")) {
        state->add_menu_requested = true;
        state->add_menu_pos = (Vector2){{{bar->rect.x + 120.0f, bar->rect.y + bar->rect.h}}};
        state->add_world_pos = (Vector2){{{120.0f - state->graph_ui.pan.x, 120.0f - state->graph_ui.pan.y}}};
    }
    if (ui_button("Auto Layout")) {
        char* snap = snapshot_graph(state);
        yscript_graph_auto_layout(state->graph, true);
        commit_graph_change(state, snap, "Auto Layout Script Graph", 0);
        if (snap) yfree(snap);
        state->needs_frame_all = true;
    }
    if (ui_button("Frame")) state->needs_frame_all = true;
    if (ui_button_key("sg_code_toggle", state->show_code_view ? "Inspector" : "Code View")) {
        state->show_code_view = !state->show_code_view;
    }
    if (ui_button(UI_ICON_PLAY " Test")) (void)panel_script_graph_test_tick(editor, 0.016f);
    if (editor_icon_button("##sg_undo", UI_ICON_UNDO_2, "Undo")) panel_script_graph_undo(editor);
    if (editor_icon_button("##sg_redo", UI_ICON_REDO_2, "Redo")) panel_script_graph_redo(editor);
    if (editor_icon_button("##sg_save", UI_ICON_SAVE, "Save Script")) panel_script_graph_save(editor);
    if (state->status_msg[0]) {
        UI_BOX* msg = ui_label(state->status_msg);
        msg->style.text_color = ui_theme_get()->accent;
    }
    ui_row_end();

    // Workspace split: Left sidebar | Node Canvas | Right Inspector / Code View
    UI_BOX* body = ui_row_begin("##sg_body");
    body->size[UI_AXIS_X] = body->size[UI_AXIS_Y] = UI_GROW(1);

    left_sidebar_build(state);

    UI_BOX* canvas = ui_graph_begin("##sg_canvas", &state->graph_ui, 0.0f, 0.0f);
    if (canvas) {
        if (state->needs_frame_all) {
            frame_all_nodes(state);
            state->needs_frame_all = false;
        }
        const f32 nw = sg_node_width();

        // Keyboard shortcuts (A, G, Shift+A, Shift+D, X/Delete, F, Home).
        const u32 ncount = state->graph->node_count;
        UI_GRAPH_NODE* key_nodes = ncount ? ui_frame_allocate(ncount * sizeof(UI_GRAPH_NODE)) : 0;
        if (key_nodes) {
            for (u32 i = 0; i < ncount; ++i) {
                YSGRAPH_NODE* n = &state->graph->nodes[i];
                key_nodes[i] = (UI_GRAPH_NODE){
                    .position = &n->pos,
                    .size = {{{nw, 110.0f}}},
                    .is_selected = &n->selected,
                };
            }
            E_UI_GRAPH_KEY key = ui_graph_keys(&state->graph_ui, canvas, key_nodes, ncount);
            if (key == UI_GRAPH_KEY_ADD) {
                state->add_menu_requested = true;
                state->add_menu_pos = ui_ctx ? ui_ctx->pointer.position : (Vector2){{{200.0f, 200.0f}}};
                state->add_world_pos = ui_graph_pointer_world(&state->graph_ui);
            } else if (key == UI_GRAPH_KEY_DELETE && state->selected_node_id != YSGRAPH_NONE) {
                char* snap = snapshot_graph(state);
                if (yscript_graph_node_delete(state->graph, state->selected_node_id)) {
                    state->selected_node_id = YSGRAPH_NONE;
                    sync_node_buffers(state);
                    commit_graph_change(state, snap, "Delete Script Node", 0);
                }
                if (snap) yfree(snap);
            } else if (key == UI_GRAPH_KEY_DUPLICATE && state->selected_node_id != YSGRAPH_NONE) {
                char* snap = snapshot_graph(state);
                u32 dup = yscript_graph_node_duplicate(state->graph, state->selected_node_id, (Vector2){{{32.0f, 32.0f}}});
                if (dup != YSGRAPH_NONE) {
                    state->selected_node_id = dup;
                    commit_graph_change(state, snap, "Duplicate Script Node", 0);
                }
                if (snap) yfree(snap);
            }
        }

        // Single-layer grid & wires.
        UI_PAINT_LIST* wires = ui_paint_list_begin(512);
        draw_wires_into(wires, state);
        UI_BOX* wire_layer = ui_custom_canvas("##sg_wires", "Script Graph Wires", 0.0f, 0.0f, wires);
        if (wire_layer) {
            wire_layer->flags = UI_BOX_FLAG_FLOATING;
            wire_layer->layout.float_offset = (Vector2){{{0.0f, 0.0f}}};
            wire_layer->size[UI_AXIS_X] = wire_layer->size[UI_AXIS_Y] = UI_GROW(1);
            wire_layer->style.background = (Color){{{0, 0, 0, 0}}};
            wire_layer->style.border_width = 0.0f;
        }

        // Snapshot before node drag starts so dragging commits a single undo step on release.
        const b8 dragging_now = state->graph_ui.dragging_node;
        if (dragging_now && !state->was_dragging) {
            str_dup_replace(&state->drag_before_text, state->current_text);
        }

        for (u32 i = 0; i < state->graph->node_count; ++i) {
            YSGRAPH_NODE* n = &state->graph->nodes[i];
            n->selected = (n->id == state->selected_node_id);
            b8 clicked = false;
            if (!ui_graph_node_begin(&state->graph_ui, n->id, n->title, sg_header_color(n), &n->pos, nw, &n->collapsed, n->selected, &clicked)) {
                continue;
            }
            if (clicked) {
                state->selected_node_id = n->id;
                sync_node_buffers(state);
            }

            // Input sockets
            for (u32 p = 0; p < n->input_count; ++p) {
                const YSGRAPH_PIN* pin = &n->inputs[p];
                b8 linked = false;
                for (u32 li = 0; li < state->graph->link_count; ++li) {
                    if (state->graph->links[li].to_node == n->id && state->graph->links[li].to_pin == p) { linked = true; break; }
                }
                char lbl[96];
                if (!linked && pin->type != YSGRAPH_SOCK_FLOW && pin->default_expr && pin->default_expr[0]) {
                    snprintf(lbl, sizeof(lbl), "%s: %.24s", pin->name, pin->default_expr);
                } else {
                    snprintf(lbl, sizeof(lbl), "%s", pin->name);
                }
                (void)ui_graph_socket(&state->graph_ui, n->id, p, false, sg_ui_socket_type(pin->type), sg_socket_color(pin->type), lbl, linked, 0);
            }

            // Output sockets
            for (u32 p = 0; p < n->output_count; ++p) {
                const YSGRAPH_PIN* pin = &n->outputs[p];
                b8 linked = false;
                for (u32 li = 0; li < state->graph->link_count; ++li) {
                    if (state->graph->links[li].from_node == n->id && state->graph->links[li].from_pin == p) { linked = true; break; }
                }
                const u32 sock_id = YSGRAPH_MAX_PINS + p;
                (void)ui_graph_socket(&state->graph_ui, n->id, sock_id, true, sg_ui_socket_type(pin->type), sg_socket_color(pin->type), pin->name, linked, 0);
            }

            // Compact inline code preview for fallback Code / Expression / Const nodes.
            if (!n->collapsed && (n->kind == YSGRAPH_NODE_CODE || n->kind == YSGRAPH_NODE_EXPR || n->kind == YSGRAPH_NODE_CONST) && n->raw_code && n->raw_code[0]) {
                char preview[40];
                snprintf(preview, sizeof(preview), "%.34s", n->raw_code);
                for (char* ch = preview; *ch; ++ch) {
                    if (*ch == '\n' || *ch == '\r') *ch = ' ';
                }
                editor_muted(ui_label(preview));
            }

            ui_graph_node_end();
        }

        if (!dragging_now && state->was_dragging) {
            const i32 moved_idx = yscript_graph_node_find(state->graph, state->graph_ui.drag_node_id);
            if (moved_idx >= 0) state->graph->nodes[moved_idx].has_explicit_layout = true;
            commit_graph_change(state, state->drag_before_text, "Move Script Node", 0);
            str_dup_replace(&state->drag_before_text, 0);
        }
        state->was_dragging = dragging_now;

        UI_GRAPH_LINK link_ev;
        while (ui_graph_link_poll(&state->graph_ui, &link_ev)) {
            char* snap = snapshot_graph(state);
            if (link_ev.disconnected) {
                if (yscript_graph_link_disconnect_input(state->graph, link_ev.to_node, link_ev.to_socket)) {
                    commit_graph_change(state, snap, "Disconnect Script Wire", 0);
                }
            } else {
                const u32 from_pin = link_ev.from_socket >= YSGRAPH_MAX_PINS ? (link_ev.from_socket - YSGRAPH_MAX_PINS) : link_ev.from_socket;
                char err[128] = {0};
                if (yscript_graph_link_connect(state->graph, link_ev.from_node, from_pin, link_ev.to_node, link_ev.to_socket, err, sizeof(err))) {
                    commit_graph_change(state, snap, "Connect Script Wire", 0);
                } else if (err[0]) {
                    snprintf(state->status_msg, sizeof(state->status_msg), "%s", err);
                }
            }
            if (snap) yfree(snap);
        }

        ui_graph_end();
    }

    right_panel_build(editor, state);
    ui_row_end();  // body
    ui_column_end();  // root

    if (state->add_menu_requested) {
        state->add_menu_requested = false;
        ui_popup_open(ui_id_from_label("##sg_add_menu"));
        engine_request_redraw();
    }
    add_node_menu_build(state);
}
//END Main Panel Build

#endif  // YUI_YWMAA && YSCRIPT_GRAPH_ENABLED
