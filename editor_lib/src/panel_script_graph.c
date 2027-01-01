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
#define SG_NODE_WIDTH 228.0f
#define SG_NODE_WIDTH_TOUCH 252.0f
#define SG_SIDEBAR_LEFT_W 204.0f
#define SG_SIDEBAR_RIGHT_W 260.0f
#define SG_CODE_MIN_CAP 4096U
#define SG_CODE_UNDO_KEY 0x5953434F4445ULL
#define SG_TEST_FUEL_BUDGET 50000ULL
#define SG_DRAG_VAR 0x59535652u

static b8 sg_is_touch(const PANEL_SCRIPT_GRAPH_STATE* state) {
    if (state && state->graph_ui.preset == UI_GRAPH_PRESET_TOUCH) return true;
    if (state && state->graph_ui.preset == UI_GRAPH_PRESET_BLENDER) return false;
    return editor_sizes()->control_height >= 44.0f;
}

static f32 sg_node_width(const PANEL_SCRIPT_GRAPH_STATE* state) {
    return sg_is_touch(state) ? SG_NODE_WIDTH_TOUCH : SG_NODE_WIDTH;
}

static f32 sg_node_height(const PANEL_SCRIPT_GRAPH_STATE* state, const YSGRAPH_NODE* n) {
    return ui_graph_node_height(&state->graph_ui, n->collapsed ? 0 : n->input_count + n->output_count);
}

static void sg_select_only(PANEL_SCRIPT_GRAPH_STATE* state, u32 node_id) {
    if (!state || !state->graph) return;
    for (u32 i = 0; i < state->graph->node_count; ++i) {
        state->graph->nodes[i].selected = (state->graph->nodes[i].id == node_id);
    }
    for (u32 i = 0; i < state->graph->reroute_count; ++i) state->graph->reroutes[i].selected = false;
    state->selected_node_id = node_id;
}

static E_EDITOR_GRAPH_NODE sg_node_look(E_YSGRAPH_NODE_KIND kind) {
    switch (kind) {
        case YSGRAPH_NODE_EVENT:     return EDITOR_GRAPH_NODE_EVENT;
        case YSGRAPH_NODE_BRANCH:    return EDITOR_GRAPH_NODE_BRANCH;
        case YSGRAPH_NODE_WHILE:     return EDITOR_GRAPH_NODE_LOOP;
        case YSGRAPH_NODE_RETURN:    return EDITOR_GRAPH_NODE_RETURN;
        case YSGRAPH_NODE_CALL:      return EDITOR_GRAPH_NODE_CALL;
        case YSGRAPH_NODE_SET_VAR:
        case YSGRAPH_NODE_LOCAL_VAR: return EDITOR_GRAPH_NODE_SET_VARIABLE;
        case YSGRAPH_NODE_GET_VAR:   return EDITOR_GRAPH_NODE_GET_VARIABLE;
        case YSGRAPH_NODE_CONST:     return EDITOR_GRAPH_NODE_CONSTANT;
        case YSGRAPH_NODE_MATH:      return EDITOR_GRAPH_NODE_MATH;
        case YSGRAPH_NODE_MAKE_VEC:  return EDITOR_GRAPH_NODE_VECTOR;
        case YSGRAPH_NODE_PURE_CALL: return EDITOR_GRAPH_NODE_PURE_CALL;
        case YSGRAPH_NODE_CODE:
        case YSGRAPH_NODE_EXPR:
        default:                     return EDITOR_GRAPH_NODE_CODE;
    }
}

static Color sg_header_color(const YSGRAPH_NODE* n) {
    Color c = editor_graph_node_color(sg_node_look(n->kind));
    if (n->is_ghost) {
        c.r = c.r * 0.45f + 0.14f;
        c.g = c.g * 0.45f + 0.14f;
        c.b = c.b * 0.45f + 0.16f;
    }
    if (n->is_debug_current) {
        c.r = c.r + (0.96f - c.r) * 0.65f;
        c.g = c.g + (0.74f - c.g) * 0.65f;
        c.b = c.b + (0.16f - c.b) * 0.65f;
    } else if (n->exec_highlight > 0.0f) {
        f32 t = n->exec_highlight > 1.0f ? 1.0f : n->exec_highlight;
        c.r = c.r + (0.18f - c.r) * (0.55f * t);
        c.g = c.g + (0.86f - c.g) * (0.55f * t);
        c.b = c.b + (0.48f - c.b) * (0.55f * t);
    }
    return c;
}

static Color sg_socket_color(E_YSGRAPH_SOCKET_TYPE t) {
    switch (t) {
        case YSGRAPH_SOCK_FLOW:   return editor_graph_pin_color(EDITOR_GRAPH_PIN_FLOW);
        case YSGRAPH_SOCK_BOOL:   return editor_graph_pin_color(EDITOR_GRAPH_PIN_BOOL);
        case YSGRAPH_SOCK_INT:    return editor_graph_pin_color(EDITOR_GRAPH_PIN_INT);
        case YSGRAPH_SOCK_FLOAT:  return editor_graph_pin_color(EDITOR_GRAPH_PIN_FLOAT);
        case YSGRAPH_SOCK_VEC:    return editor_graph_pin_color(EDITOR_GRAPH_PIN_VECTOR);
        case YSGRAPH_SOCK_COLOR:  return editor_graph_pin_color(EDITOR_GRAPH_PIN_COLOR);
        case YSGRAPH_SOCK_STRING: return editor_graph_pin_color(EDITOR_GRAPH_PIN_STRING);
        case YSGRAPH_SOCK_ENTITY: return editor_graph_pin_color(EDITOR_GRAPH_PIN_ENTITY);
        case YSGRAPH_SOCK_NAME:   return editor_graph_pin_color(EDITOR_GRAPH_PIN_NAME);
        default:                  return editor_graph_pin_color(EDITOR_GRAPH_PIN_ANY);
    }
}

static E_UI_SOCKET_TYPE sg_ui_socket_type(E_YSGRAPH_SOCKET_TYPE t) {
    if (t == YSGRAPH_SOCK_FLOW) return UI_SOCKET_EXEC;
    if (t == YSGRAPH_SOCK_BOOL) return UI_SOCKET_BOOL;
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

static b8 str_eq_opt(const char* a, const char* b) {
    const char* sa = a ? a : "";
    const char* sb = b ? b : "";
    return strcmp(sa, sb) == 0;
}

static i32 sg_var_type_index(const char* type_name) {
    if (!type_name || !type_name[0]) return 0;
    for (u32 i = 0; i < sg_var_type_count; ++i) {
        if (strcmp(sg_var_types[i], type_name) == 0) return (i32)i;
    }
    return 0;
}

static char* read_text_file(const char* path, u64* out_size) {
    if (out_size) *out_size = 0;
    if (!path || !path[0] || !filesystem_exists(path)) return 0;
    u64 size = 0;
    char* raw = filesystem_read_file(path, &size);
    if (!raw) return 0;
    char* text = yallocate_aligned(size + 1U, 8, MEMORY_TAG_STRING);
    if (!text) {
        yfree(raw);
        return 0;
    }
    if (size) memcpy(text, raw, (size_t)size);
    text[size] = '\0';
    yfree(raw);
    if (out_size) *out_size = size;
    return text;
}

static char* snapshot_sidecar(const PANEL_SCRIPT_GRAPH_STATE* state) {
    if (!state->graph) return 0;
    u64 len = 0;
    return yscript_graph_sidecar_to_text(state->graph, 0, &len);
}

static char* snapshot_graph(const PANEL_SCRIPT_GRAPH_STATE* state) {
    if (!state->graph) return 0;
    u64 len = 0;
    return yscript_graph_to_source(state->graph, 0, &len);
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
    panel_script_code_on_source_changed(&state->code, s, len);
}

static void refresh_dirty_and_status(PANEL_SCRIPT_GRAPH_STATE* state) {
    b8 text_dirty = !str_eq_opt(state->current_text, state->saved_text);
    b8 sidecar_dirty = false;
    if (state->graph) {
        char* cur_sc = snapshot_sidecar(state);
        sidecar_dirty = !str_eq_opt(cur_sc, state->saved_sidecar);
        if (cur_sc) yfree(cur_sc);
    }
    state->is_dirty = text_dirty || sidecar_dirty;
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
    state->synced_var_idx = -1;
    state->insp_name_active = state->insp_name_dirty = false;
    for (u32 i = 0; i < YSGRAPH_MAX_PINS; ++i) {
        state->insp_pin_active[i] = false;
        state->insp_pin_dirty[i] = false;
    }
}

static b8 has_escape_key(void) {
    u32 kcount = 0;
    const UI_KEY_EVENT* keys = ui_key_events_get(&kcount);
    for (u32 k = 0; k < kcount; ++k) {
        if (keys[k].type == UI_KEY_EVENT_KEY && keys[k].key == UI_KEY_ESCAPE) return true;
    }
    return false;
}

static b8 node_is_single_line_raw(const YSGRAPH_NODE* n) {
    if (!n || (n->kind != YSGRAPH_NODE_CONST && n->kind != YSGRAPH_NODE_EXPR && n->kind != YSGRAPH_NODE_CODE)) return false;
    if (!n->raw_code) return true;
    return strchr(n->raw_code, '\n') == 0;
}
//END Constants & palette

//START Undo (stores both .yscript text and .yscript.graph sidecar)
typedef struct SCRIPT_GRAPH_UNDO_STEP {
    u32 text_len;
    u32 sidecar_len;
    char payload[];  // text\0 followed by sidecar\0
} SCRIPT_GRAPH_UNDO_STEP;

static SCRIPT_GRAPH_UNDO_STEP* make_undo_step(YUNDO* undo, const char* text, const char* sidecar, u64* out_size) {
    const char* t = text ? text : "";
    const char* sc = sidecar ? sidecar : "";
    const u32 tlen = (u32)strlen(t);
    const u32 slen = (u32)strlen(sc);
    const u64 size = sizeof(SCRIPT_GRAPH_UNDO_STEP) + (u64)tlen + 1U + (u64)slen + 1U;
    SCRIPT_GRAPH_UNDO_STEP* st = yundo_allocate(undo, size);
    if (!st) return 0;
    st->text_len = tlen;
    st->sidecar_len = slen;
    memcpy(st->payload, t, tlen + 1U);
    memcpy(st->payload + tlen + 1U, sc, slen + 1U);
    if (out_size) *out_size = size;
    return st;
}

static E_YUNDO_RESULT sg_undo_apply(YUNDO* undo, YUNDO_STEP* step, E_YUNDO_DIRECTION direction, void* user_data) {
    (void)direction;
    PANEL_SCRIPT_GRAPH_STATE* state = user_data;
    const SCRIPT_GRAPH_UNDO_STEP* other = step->data;
    if (!state->current_text || !state->graph) return YUNDO_NOTHING;

    char* cur_sc = snapshot_sidecar(state);
    u64 swap_size = 0;
    SCRIPT_GRAPH_UNDO_STEP* swap = make_undo_step(undo, state->current_text, cur_sc ? cur_sc : "", &swap_size);
    if (cur_sc) yfree(cur_sc);
    if (!swap) return YUNDO_FAILED;

    const char* other_text = other->payload;
    const char* other_sc = other->payload + other->text_len + 1U;

    YSCRIPT_GRAPH* next_g = yscript_graph_from_source(other_text, other->text_len, &state->graph->allocator);
    if (next_g) {
        if (other->sidecar_len > 0) (void)yscript_graph_sidecar_apply_text(next_g, other_sc, other->sidecar_len);
        yscript_graph_destroy(state->graph);
        state->graph = next_g;
    } else {
        (void)yscript_graph_sync_from_source_ex(state->graph, other_text, other->text_len, state->auto_layout_on_sync);
    }

    str_dup_replace(&state->current_text, other_text);
    code_buf_set(state, other_text);
    yundo_free(undo, step->data, step->size);
    *step = (YUNDO_STEP){.data = swap, .size = swap_size};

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

static void push_undo_snapshot(PANEL_SCRIPT_GRAPH_STATE* state, const char* before_text, const char* before_sidecar, const char* label, u64 join_key) {
    if (!state->undo || !state->undo_type || !before_text) return;
    const char* sc = before_sidecar ? before_sidecar : "";
    const u32 tlen = (u32)strlen(before_text);
    const u32 slen = (u32)strlen(sc);
    const u64 size = sizeof(SCRIPT_GRAPH_UNDO_STEP) + (u64)tlen + 1U + (u64)slen + 1U;
    if (join_key) yundo_group_begin_joined(state->undo, label, join_key);
    else yundo_group_begin(state->undo, label);
    if (!yundo_has(state->undo, state->undo_type, 1U)) {
        SCRIPT_GRAPH_UNDO_STEP* st = yundo_push(state->undo, state->undo_type, 1U, 0, size);
        if (st) {
            st->text_len = tlen;
            st->sidecar_len = slen;
            memcpy(st->payload, before_text, tlen + 1U);
            memcpy(st->payload + tlen + 1U, sc, slen + 1U);
        }
    }
    yundo_group_end(state->undo);
}

static void commit_graph_change_ex(PANEL_SCRIPT_GRAPH_STATE* state, const char* before_text, const char* before_sidecar, const char* label, u64 join_key) {
    if (!state->graph) return;
    u64 len = 0;
    char* after = yscript_graph_to_source(state->graph, 0, &len);
    if (!after) return;
    char* after_sc = snapshot_sidecar(state);
    const b8 text_changed = !before_text || strcmp(after, before_text) != 0;
    const b8 sc_changed = !str_eq_opt(after_sc, before_sidecar);
    if (text_changed || sc_changed) {
        if (before_text) push_undo_snapshot(state, before_text, before_sidecar, label, join_key);
        if (text_changed) {
            str_dup_replace(&state->current_text, after);
            code_buf_set(state, after);
        }
        refresh_dirty_and_status(state);
        engine_request_redraw();
    }
    if (after_sc) yfree(after_sc);
    yfree(after);
}

//END Undo

//START Lifecycle
void panel_script_graph_init(PANEL_SCRIPT_GRAPH_STATE* state) {
    if (!state) return;
    yzero_memory(state, sizeof(*state));
    ui_graph_init(&state->graph_ui);
    state->selected_node_id = YSGRAPH_NONE;
    state->selected_var = -1;
    state->var_drop_index = -1;
    state->synced_node_id = YSGRAPH_NONE;
    state->synced_var_idx = -1;
    state->inline_edit_node_id = YSGRAPH_NONE;
    state->inline_edit_pin = YSGRAPH_NONE;
    state->show_inspector = true;
    state->auto_layout_on_sync = true;
    snprintf(state->new_var_name, sizeof(state->new_var_name), "speed");
    snprintf(state->new_var_init, sizeof(state->new_var_init), "1.0");
    panel_script_code_init(&state->code);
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
    str_dup_replace(&state->saved_sidecar, 0);
    str_dup_replace(&state->drag_before_text, 0);
    str_dup_replace(&state->drag_before_sidecar, 0);
    str_dup_replace(&state->external_disk_text, 0);
    str_dup_replace(&state->external_disk_sidecar, 0);
    if (state->code_buf) state->code_buf[0] = '\0';
    state->code_buf_dirty = false;
    if (state->undo) yundo_clear(state->undo);
    state->path[0] = '\0';
    state->asset_id = ASSET_ID_NONE;
    state->is_dirty = false;
    state->was_dragging = false;
    state->was_key_moving = false;
    state->external_conflict = false;
    state->has_pending_drop = false;
    state->var_drop_requested = false;
    state->var_drop_index = -1;
    state->add_filter[0] = '\0';
    state->inline_edit_active = false;
    state->inline_edit_dirty = false;
    state->inline_edit_node_id = YSGRAPH_NONE;
    state->inline_edit_pin = YSGRAPH_NONE;
    state->status_msg[0] = '\0';
    state->last_test_msg[0] = '\0';
    state->last_test_fuel = 0;
    state->last_trace_seq = 0;
    state->selected_node_id = YSGRAPH_NONE;
    state->selected_var = -1;
    state->var_drop_index = -1;
    state->synced_node_id = YSGRAPH_NONE;
    state->synced_var_idx = -1;
    ui_graph_init(&state->graph_ui);
    panel_script_code_reset(&state->code);
}

void panel_script_graph_destroy(PANEL_SCRIPT_GRAPH_STATE* state) {
    if (!state) return;
    panel_script_code_destroy(&state->code);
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

//START Open, Save, Live Sync, External Changes, Undo, Execution
static void load_sidecar_if_present(YSCRIPT_GRAPH* g, const char* script_path, char** out_sidecar_text) {
    if (out_sidecar_text) *out_sidecar_text = 0;
    char sc_path[VFS_PATH_MAX];
    if (!yscript_graph_sidecar_path(script_path, sc_path, sizeof(sc_path))) return;
    u64 sc_size = 0;
    char* sc_text = read_text_file(sc_path, &sc_size);
    if (!sc_text) return;
    (void)yscript_graph_sidecar_apply_text(g, sc_text, sc_size);
    if (out_sidecar_text) *out_sidecar_text = sc_text;
    else yfree(sc_text);
}

b8 panel_script_graph_open_path(EDITOR* editor, const char* path) {
    if (!editor || !path || !path[0]) return false;
    u64 size = 0;
    char* text = read_text_file(path, &size);
    if (!text) {
        ui_toast(UI_TOAST_ERROR, "Couldn't read script file.", 6.0f);
        return false;
    }

    YSCRIPT_GRAPH* g = yscript_graph_from_source(text, size, 0);
    if (!g) {
        yfree(text);
        ui_toast(UI_TOAST_ERROR, "Couldn't parse script into graph.", 6.0f);
        return false;
    }

    char* sc_text = 0;
    load_sidecar_if_present(g, path, &sc_text);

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

    // Keep exact disk text so unformatted scripts open clean (!is_dirty) until edited.
    str_dup_replace(&state->current_text, text);
    str_dup_replace(&state->saved_text, text);
    code_buf_set(state, text);
    yfree(text);

    char* canon_sc = snapshot_sidecar(state);
    str_dup_replace(&state->saved_sidecar, canon_sc ? canon_sc : "");
    if (canon_sc) yfree(canon_sc);
    if (sc_text) yfree(sc_text);

    if (state->undo) yundo_saved_set(state->undo);
    state->needs_frame_all = true;
    state->is_dirty = false;
    state->external_conflict = false;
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
        char* cur_sc = snapshot_sidecar(state);
        push_undo_snapshot(state, state->current_text, cur_sc ? cur_sc : "", undo_label ? undo_label : "Edit Script Text", join_key);
        if (cur_sc) yfree(cur_sc);
    }

    const b8 ok = yscript_graph_sync_from_source_ex(state->graph, copy, length, state->auto_layout_on_sync);
    if (ok) {
        str_dup_replace(&state->current_text, copy);
        if (!state->code_is_focused) code_buf_set(state, copy);
        else if (state->code_buf && strcmp(state->code_buf, copy) != 0) code_buf_set(state, copy);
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
    u64 size = 0;
    char* disk_text = read_text_file(state->path, &size);
    if (!disk_text) return;

    char sc_path[VFS_PATH_MAX];
    char* disk_sc = 0;
    if (yscript_graph_sidecar_path(state->path, sc_path, sizeof(sc_path))) {
        u64 sc_size = 0;
        disk_sc = read_text_file(sc_path, &sc_size);
    }

    // Ignore spurious events when disk matches our current buffer (e.g. our own save).
    if (str_eq_opt(disk_text, state->current_text) && (!disk_sc || str_eq_opt(disk_sc, state->saved_sidecar))) {
        yfree(disk_text);
        if (disk_sc) yfree(disk_sc);
        return;
    }

    if (state->is_dirty) {
        str_dup_replace(&state->external_disk_text, disk_text);
        str_dup_replace(&state->external_disk_sidecar, disk_sc ? disk_sc : "");
        state->external_conflict = true;
        snprintf(state->status_msg, sizeof(state->status_msg), "Changed on disk.");
        yfree(disk_text);
        if (disk_sc) yfree(disk_sc);
        engine_request_redraw();
        return;
    }

    // Clean editor buffer: auto-reload silently from disk.
    YSCRIPT_GRAPH* next_g = yscript_graph_from_source(disk_text, size, &state->graph->allocator);
    if (next_g) {
        if (disk_sc && disk_sc[0]) (void)yscript_graph_sidecar_apply_text(next_g, disk_sc, strlen(disk_sc));
        yscript_graph_destroy(state->graph);
        state->graph = next_g;
    } else {
        (void)yscript_graph_sync_from_source_ex(state->graph, disk_text, size, state->auto_layout_on_sync);
    }
    str_dup_replace(&state->current_text, disk_text);
    str_dup_replace(&state->saved_text, disk_text);
    code_buf_set(state, disk_text);
    char* cur_sc = snapshot_sidecar(state);
    str_dup_replace(&state->saved_sidecar, cur_sc ? cur_sc : "");
    if (cur_sc) yfree(cur_sc);
    yfree(disk_text);
    if (disk_sc) yfree(disk_sc);
    state->external_conflict = false;
    str_dup_replace(&state->external_disk_text, 0);
    str_dup_replace(&state->external_disk_sidecar, 0);
    if (state->undo) yundo_clear(state->undo);
    if (yscript_graph_node_find(state->graph, state->selected_node_id) < 0) state->selected_node_id = YSGRAPH_NONE;
    sync_node_buffers(state);
    refresh_dirty_and_status(state);
    engine_request_redraw();
}

b8 panel_script_graph_reload_from_disk(EDITOR* editor) {
    if (!editor || !editor->script_graph.graph || !editor->script_graph.path[0]) return false;
    PANEL_SCRIPT_GRAPH_STATE* state = &editor->script_graph;

    char* disk_text = state->external_disk_text ? string_duplicate(state->external_disk_text) : read_text_file(state->path, 0);
    if (!disk_text) return false;
    char* disk_sc = state->external_disk_sidecar ? string_duplicate(state->external_disk_sidecar) : 0;
    if (!disk_sc) {
        char sc_path[VFS_PATH_MAX];
        if (yscript_graph_sidecar_path(state->path, sc_path, sizeof(sc_path))) {
            disk_sc = read_text_file(sc_path, 0);
        }
    }

    // Push current editor version onto Undo so reloading from disk is recoverable with Ctrl+Z.
    char* cur_sc = snapshot_sidecar(state);
    push_undo_snapshot(state, state->current_text ? state->current_text : "", cur_sc ? cur_sc : "", "Reload Script from Disk", 0);
    if (cur_sc) yfree(cur_sc);

    YSCRIPT_GRAPH* next_g = yscript_graph_from_source(disk_text, strlen(disk_text), &state->graph->allocator);
    if (next_g) {
        if (disk_sc && disk_sc[0]) (void)yscript_graph_sidecar_apply_text(next_g, disk_sc, strlen(disk_sc));
        yscript_graph_destroy(state->graph);
        state->graph = next_g;
    }
    str_dup_replace(&state->current_text, disk_text);
    str_dup_replace(&state->saved_text, disk_text);
    code_buf_set(state, disk_text);
    char* saved_sc = snapshot_sidecar(state);
    str_dup_replace(&state->saved_sidecar, saved_sc ? saved_sc : "");
    if (saved_sc) yfree(saved_sc);
    yfree(disk_text);
    if (disk_sc) yfree(disk_sc);

    state->external_conflict = false;
    str_dup_replace(&state->external_disk_text, 0);
    str_dup_replace(&state->external_disk_sidecar, 0);
    if (state->file_watch) file_watch_accept(state->file_watch);
    if (yscript_graph_node_find(state->graph, state->selected_node_id) < 0) state->selected_node_id = YSGRAPH_NONE;
    sync_node_buffers(state);
    refresh_dirty_and_status(state);
    engine_request_redraw();
    return true;
}

void panel_script_graph_keep_editor(EDITOR* editor) {
    if (!editor) return;
    PANEL_SCRIPT_GRAPH_STATE* state = &editor->script_graph;
    state->external_conflict = false;
    str_dup_replace(&state->external_disk_text, 0);
    str_dup_replace(&state->external_disk_sidecar, 0);
    if (state->file_watch) file_watch_accept(state->file_watch);
    refresh_dirty_and_status(state);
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
    if (state->file_watch) file_watch_accept(state->file_watch);

    // Write or delete companion `.yscript.graph` sidecar.
    char sc_path[VFS_PATH_MAX];
    char* sc_text = 0;
    if (yscript_graph_sidecar_path(state->path, sc_path, sizeof(sc_path))) {
        if (yscript_graph_has_sidecar_data(state->graph)) {
            u64 sc_len = 0;
            sc_text = yscript_graph_sidecar_to_text(state->graph, 0, &sc_len);
            if (sc_text && sc_len > 0) {
                (void)filesystem_write_file(sc_path, sc_text, sc_len);
            }
        } else if (filesystem_exists(sc_path)) {
            (void)filesystem_remove(sc_path);
        }
    }

    str_dup_replace(&state->current_text, text);
    str_dup_replace(&state->saved_text, text);
    str_dup_replace(&state->saved_sidecar, sc_text ? sc_text : "");
    code_buf_set(state, text);
    yfree(text);
    if (sc_text) yfree(sc_text);

    state->external_conflict = false;
    str_dup_replace(&state->external_disk_text, 0);
    str_dup_replace(&state->external_disk_sidecar, 0);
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
    return editor && editor->script_graph.graph && (editor->script_graph.is_hovered || editor->script_graph.code_is_hovered);
}

b8 panel_script_graph_wants_save(const EDITOR* editor) {
    if (!editor || !editor->script_graph.graph) return false;
    const PANEL_SCRIPT_GRAPH_STATE* st = &editor->script_graph;
    return st->is_hovered || st->code_is_hovered || st->code_is_focused || st->inline_edit_active;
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
//END Open, Save, Live Sync, External Changes, Undo, Execution

//START Conflict Banner & Empty State
static void conflict_banner_build(EDITOR* editor, PANEL_SCRIPT_GRAPH_STATE* state) {
    if (!state->external_conflict) return;
    const UI_THEME* sizes = editor_sizes();
    UI_BOX* banner = ui_row_begin("##sg_conflict");
    banner->size[UI_AXIS_X] = UI_GROW(1);
    banner->layout.gap = sizes->gap_small;
    banner->layout.padding = (UI_EDGES){sizes->gap, sizes->gap_small, sizes->gap, sizes->gap_small};
    banner->layout.cross_align = UI_ALIGN_CENTER;
    banner->style.background = (Color){{{0.42f, 0.28f, 0.10f, 1.0f}}};
    ui_label("File changed on disk.");
    if (ui_button("Reload from Disk")) (void)panel_script_graph_reload_from_disk(editor);
    if (ui_button("Keep Editor")) panel_script_graph_keep_editor(editor);
    ui_row_end();
}

static void empty_state_build(EDITOR* editor, const char* key, const char* heading, const char* body) {
    const UI_THEME* sizes = editor_sizes();
    UI_BOX* box = ui_scroll_begin(key, 0.0f);
    box->size[UI_AXIS_X] = box->size[UI_AXIS_Y] = UI_GROW(1);
    UI_BOX* col = ui_column_begin("##sg_empty_col");
    col->size[UI_AXIS_X] = UI_GROW(1);
    col->layout.padding = UI_EDGES_ALL(sizes->padding * 2.0f);
    col->layout.gap = sizes->gap;

    ui_heading(heading);
    editor_muted(ui_paragraph(body));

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
//END Conflict Banner & Empty State

//START Canvas, Wire Drawing & Searchable Add / Drop Menu
typedef struct SG_WIRES {
    UI_GRAPH_WIRE* wires;
    YSGRAPH_LINK* links;  // of each wire
    u32 count;
} SG_WIRES;

// For this frame, and until reroutes or links are added or removed.
static SG_WIRES sg_wires_get(PANEL_SCRIPT_GRAPH_STATE* state) {
    YSCRIPT_GRAPH* g = state->graph;
    SG_WIRES out = {0};
    if (!g->link_count) return out;
    out.wires = ui_frame_allocate(g->link_count * sizeof(UI_GRAPH_WIRE));
    out.links = ui_frame_allocate(g->link_count * sizeof(YSGRAPH_LINK));
    UI_GRAPH_REROUTE* reroutes = g->reroute_count ? ui_frame_allocate(g->reroute_count * sizeof(UI_GRAPH_REROUTE)) : 0;
    if (!out.wires || !out.links) return (SG_WIRES){0};
    u32 reroute_count = 0;
    const f32 nw = sg_node_width(state);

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
        const u32 first = reroute_count;
        for (u32 r = 0; reroutes && r < g->reroute_count; ++r) {
            YSGRAPH_REROUTE* reroute = &g->reroutes[r];
            if (reroute->link.from_node != lk->from_node || reroute->link.from_pin != lk->from_pin || reroute->link.to_node != lk->to_node || reroute->link.to_pin != lk->to_pin) continue;
            if (reroute_count < g->reroute_count) reroutes[reroute_count++] = (UI_GRAPH_REROUTE){.position = &reroute->pos, .is_selected = &reroute->selected};
        }
        out.links[out.count] = *lk;
        out.wires[out.count++] = (UI_GRAPH_WIRE){
            .from_node = lk->from_node, .from_socket = YSGRAPH_MAX_PINS + lk->from_pin, .from = a, .to = b, .thickness = thick, .color = col,
            .reroutes = reroutes ? reroutes + first : 0, .reroute_count = reroute_count - first};
    }
    return out;
}

static void draw_wires_into(UI_PAINT_LIST* paint, PANEL_SCRIPT_GRAPH_STATE* state, const SG_WIRES* wires) {
    if (!paint || !state || !state->graph) return;
    ui_graph_draw_grid(paint, &state->graph_ui, state->graph_ui.viewport_rect);
    ui_graph_draw_watermark(paint, &state->graph_ui, "SCRIPT");
    ui_graph_wires_draw(paint, &state->graph_ui, wires->wires, wires->count);
    ui_graph_link_draw_preview(paint, &state->graph_ui);
    ui_graph_draw_selection_box(paint, &state->graph_ui);
}

static void sg_reroutes_add(PANEL_SCRIPT_GRAPH_STATE* state, const SG_WIRES* wires, const UI_GRAPH_REROUTE_PLACE* places, u32 count) {
    if (!count) return;
    char* snap = snapshot_graph(state);
    char* snap_sc = snapshot_sidecar(state);
    sg_select_only(state, YSGRAPH_NONE);
    for (u32 i = 0; i < count; ++i) (void)yscript_graph_reroute_insert(state->graph, &wires->links[places[i].wire], places[i].index, places[i].position);
    sync_node_buffers(state);
    commit_graph_change_ex(state, snap, snap_sc, "Add Reroute", 0);
    if (snap) yfree(snap);
    if (snap_sc) yfree(snap_sc);
}

// Connects, and if the wire began at a reroute, it goes through the same ones up to there.
static b8 sg_connect(PANEL_SCRIPT_GRAPH_STATE* state, const UI_GRAPH_LINK* event, char* err, u32 err_size) {
    YSCRIPT_GRAPH* g = state->graph;
    const YSGRAPH_LINK link = {.from_node = event->from_node, .from_pin = event->from_socket >= YSGRAPH_MAX_PINS ? event->from_socket - YSGRAPH_MAX_PINS : event->from_socket,
                               .to_node = event->to_node, .to_pin = event->to_socket};
    // Before connecting, as that can take the other wire away.
    Vector2 points[32];
    u32 point_count = 0;
    for (u32 end = 0; event->is_through && end < g->reroute_count; ++end) {
        const YSGRAPH_REROUTE* last = &g->reroutes[end];
        if (last->link.from_node != link.from_node || last->link.from_pin != link.from_pin || last->pos.x != event->through.x || last->pos.y != event->through.y) continue;
        for (u32 i = 0; i <= end && point_count < 32; ++i) {
            if (g->reroutes[i].link.from_node == link.from_node && g->reroutes[i].link.from_pin == link.from_pin && g->reroutes[i].link.to_node == last->link.to_node && g->reroutes[i].link.to_pin == last->link.to_pin) points[point_count++] = g->reroutes[i].pos;
        }
        break;
    }
    if (!yscript_graph_link_connect(g, link.from_node, link.from_pin, link.to_node, link.to_pin, err, err_size)) return false;
    for (u32 i = 0; i < g->reroute_count; ++i) {
        const YSGRAPH_LINK* other = &g->reroutes[i].link;
        if (other->from_node == link.from_node && other->from_pin == link.from_pin && other->to_node == link.to_node && other->to_pin == link.to_pin) return true;  // the wire that it was
    }
    for (u32 i = 0; i < point_count; ++i) (void)yscript_graph_reroute_insert(g, &link, i, points[i]);
    return true;
}

static void frame_all_nodes(PANEL_SCRIPT_GRAPH_STATE* state) {
    if (!state->graph || state->graph->node_count == 0) {
        state->graph_ui.pan = (Vector2){{{40.0f, 40.0f}}};
        state->graph_ui.zoom = 1.0f;
        return;
    }
    const f32 nw = sg_node_width(state);
    f32 min_x = state->graph->nodes[0].pos.x;
    f32 min_y = state->graph->nodes[0].pos.y;
    f32 max_x = min_x + nw;
    f32 max_y = min_y + sg_node_height(state, &state->graph->nodes[0]);
    for (u32 i = 1; i < state->graph->node_count; ++i) {
        const YSGRAPH_NODE* n = &state->graph->nodes[i];
        if (n->pos.x < min_x) min_x = n->pos.x;
        if (n->pos.y < min_y) min_y = n->pos.y;
        if (n->pos.x + nw > max_x) max_x = n->pos.x + nw;
        const f32 bottom = n->pos.y + sg_node_height(state, n);
        if (bottom > max_y) max_y = bottom;
    }
    ui_graph_show(&state->graph_ui, (UI_RECT){min_x, min_y, max_x - min_x, max_y - min_y});
    if (sg_is_touch(state) && state->graph_ui.zoom < 1.0f) {
        state->graph_ui.zoom = 1.0f;
        state->graph_ui.pan.x = 24.0f - min_x;
        state->graph_ui.pan.y = 24.0f - min_y;
    }
}

typedef struct SG_ADD_SPEC {
    const char* category;
    u32 group;
    const char* label;
    const char* keywords;
    E_YSGRAPH_NODE_KIND kind;
    const char* name;
    b8 has_flow_in;
    b8 has_flow_out;
    E_YSGRAPH_SOCKET_TYPE data_in;   // YSGRAPH_SOCK_FLOW means none
    E_YSGRAPH_SOCKET_TYPE data_out;  // YSGRAPH_SOCK_FLOW means none
} SG_ADD_SPEC;

static const SG_ADD_SPEC sg_add_specs[] = {
    // Group 0: Control flow & functions
    {"Flow",      0, "If / Branch",         "branch if",        YSGRAPH_NODE_BRANCH,    "",                            true,  true,  YSGRAPH_SOCK_BOOL,   YSGRAPH_SOCK_FLOW},
    {"Flow",      0, "While",               "loop",             YSGRAPH_NODE_WHILE,     "",                            true,  true,  YSGRAPH_SOCK_BOOL,   YSGRAPH_SOCK_FLOW},
    {"Flow",      0, "Return",              "",                 YSGRAPH_NODE_RETURN,    "",                            true,  true,  YSGRAPH_SOCK_ANY,    YSGRAPH_SOCK_FLOW},
    {"Function",  0, "Custom Function",     "func custom event",YSGRAPH_NODE_EVENT,     "helper_fn",                   false, true,  YSGRAPH_SOCK_FLOW,   YSGRAPH_SOCK_FLOW},
    // Group 1: Engine APIs
    {"Transform", 1, "Translate",           "translate move",   YSGRAPH_NODE_CALL,      "translate",                   true,  true,  YSGRAPH_SOCK_VEC,    YSGRAPH_SOCK_FLOW},
    {"Transform", 1, "Set Position",        "set_position",     YSGRAPH_NODE_CALL,      "set_position",                true,  true,  YSGRAPH_SOCK_VEC,    YSGRAPH_SOCK_FLOW},
    {"Transform", 1, "Get Position",        "get_position",     YSGRAPH_NODE_PURE_CALL, "get_position",                false, false, YSGRAPH_SOCK_FLOW,   YSGRAPH_SOCK_VEC},
    {"Transform", 1, "Rotate Axis",         "rotate_axis_angle",YSGRAPH_NODE_CALL,      "rotate_axis_angle",           true,  true,  YSGRAPH_SOCK_FLOAT,  YSGRAPH_SOCK_FLOW},
    {"Transform", 1, "Set Scale",           "set_scale",        YSGRAPH_NODE_CALL,      "set_scale",                   true,  true,  YSGRAPH_SOCK_VEC,    YSGRAPH_SOCK_FLOW},
    {"Input",     1, "Action Down",         "action_down",      YSGRAPH_NODE_PURE_CALL, "Input.action_down",           false, false, YSGRAPH_SOCK_STRING, YSGRAPH_SOCK_BOOL},
    {"Input",     1, "Action Just Pressed", "action_just_pressed", YSGRAPH_NODE_PURE_CALL, "Input.action_just_pressed", false, false, YSGRAPH_SOCK_STRING, YSGRAPH_SOCK_BOOL},
    {"Input",     1, "Action Value",        "action_value",     YSGRAPH_NODE_PURE_CALL, "Input.action_value",          false, false, YSGRAPH_SOCK_STRING, YSGRAPH_SOCK_FLOAT},
    {"Input",     1, "Action Vector2",      "action_vector2",   YSGRAPH_NODE_PURE_CALL, "Input.action_vector2",        false, false, YSGRAPH_SOCK_STRING, YSGRAPH_SOCK_VEC},
    {"Physics",   1, "Add Force",           "add_force",        YSGRAPH_NODE_CALL,      "Physics.add_force",           true,  true,  YSGRAPH_SOCK_VEC,    YSGRAPH_SOCK_FLOW},
    {"Physics",   1, "Add Impulse",         "add_impulse",      YSGRAPH_NODE_CALL,      "Physics.add_impulse",         true,  true,  YSGRAPH_SOCK_VEC,    YSGRAPH_SOCK_FLOW},
    {"Physics",   1, "Set Velocity",        "set_velocity",     YSGRAPH_NODE_CALL,      "Physics.set_velocity",        true,  true,  YSGRAPH_SOCK_VEC,    YSGRAPH_SOCK_FLOW},
    {"Audio",     1, "Play",                "audio play",       YSGRAPH_NODE_CALL,      "Audio.play",                  true,  true,  YSGRAPH_SOCK_FLOW,   YSGRAPH_SOCK_FLOW},
    {"Audio",     1, "Stop",                "audio stop",       YSGRAPH_NODE_CALL,      "Audio.stop",                  true,  true,  YSGRAPH_SOCK_FLOW,   YSGRAPH_SOCK_FLOW},
    {"Entity",    1, "Spawn",               "entity spawn",     YSGRAPH_NODE_CALL,      "Entity.spawn",                true,  true,  YSGRAPH_SOCK_STRING, YSGRAPH_SOCK_FLOW},
    {"Entity",    1, "Despawn",             "entity despawn",   YSGRAPH_NODE_CALL,      "Entity.despawn",              true,  true,  YSGRAPH_SOCK_ENTITY, YSGRAPH_SOCK_FLOW},
    {"Entity",    1, "Find",                "entity find",      YSGRAPH_NODE_PURE_CALL, "Entity.find",                 false, false, YSGRAPH_SOCK_STRING, YSGRAPH_SOCK_ENTITY},
    {"Events",    1, "Emit",                "events emit",      YSGRAPH_NODE_CALL,      "Events.emit",                 true,  true,  YSGRAPH_SOCK_NAME,   YSGRAPH_SOCK_FLOW},
    // Group 2: Variables & math
    {"Variables", 2, "Set Variable",        "var set",          YSGRAPH_NODE_SET_VAR,   "x",                           true,  true,  YSGRAPH_SOCK_ANY,    YSGRAPH_SOCK_FLOW},
    {"Variables", 2, "Get Variable",        "var get",          YSGRAPH_NODE_GET_VAR,   "x",                           false, false, YSGRAPH_SOCK_FLOW,   YSGRAPH_SOCK_ANY},
    {"Variables", 2, "Local Variable",      "var local",        YSGRAPH_NODE_LOCAL_VAR, "tmp",                         true,  true,  YSGRAPH_SOCK_FLOAT,  YSGRAPH_SOCK_FLOW},
    {"Math",      2, "Add (+)",             "plus",             YSGRAPH_NODE_MATH,      "+",                           false, false, YSGRAPH_SOCK_ANY,    YSGRAPH_SOCK_ANY},
    {"Math",      2, "Subtract (-)",        "minus",            YSGRAPH_NODE_MATH,      "-",                           false, false, YSGRAPH_SOCK_ANY,    YSGRAPH_SOCK_ANY},
    {"Math",      2, "Multiply (*)",        "mul",              YSGRAPH_NODE_MATH,      "*",                           false, false, YSGRAPH_SOCK_ANY,    YSGRAPH_SOCK_ANY},
    {"Math",      2, "Divide (/)",          "div",              YSGRAPH_NODE_MATH,      "/",                           false, false, YSGRAPH_SOCK_ANY,    YSGRAPH_SOCK_ANY},
    {"Math",      2, "Compare (==)",        "eq equal",         YSGRAPH_NODE_MATH,      "==",                          false, false, YSGRAPH_SOCK_ANY,    YSGRAPH_SOCK_BOOL},
    {"Math",      2, "Greater (>)",         "gt",               YSGRAPH_NODE_MATH,      ">",                           false, false, YSGRAPH_SOCK_ANY,    YSGRAPH_SOCK_BOOL},
    {"Math",      2, "Less (<)",            "lt",               YSGRAPH_NODE_MATH,      "<",                           false, false, YSGRAPH_SOCK_ANY,    YSGRAPH_SOCK_BOOL},
    {"Math",      2, "Vector3",             "vec make",         YSGRAPH_NODE_MAKE_VEC,  "Vector3",                     false, false, YSGRAPH_SOCK_FLOAT,  YSGRAPH_SOCK_VEC},
    {"Math",      2, "Const",               "constant literal", YSGRAPH_NODE_CONST,     "0.0",                         false, false, YSGRAPH_SOCK_FLOW,   YSGRAPH_SOCK_ANY},
    // Group 3: Debug & fallback code
    {"Debug",     3, "Log",                 "call log",         YSGRAPH_NODE_CALL,      "log",                         true,  true,  YSGRAPH_SOCK_STRING, YSGRAPH_SOCK_FLOW},
    {"Debug",     3, "Print",               "call print",       YSGRAPH_NODE_CALL,      "print",                       true,  true,  YSGRAPH_SOCK_ANY,    YSGRAPH_SOCK_FLOW},
    {"Code",      3, "Code Block",          "fallback code",    YSGRAPH_NODE_CODE,      "# custom code",               true,  true,  YSGRAPH_SOCK_FLOW,   YSGRAPH_SOCK_FLOW},
    {"Code",      3, "Expression",          "fallback expr",    YSGRAPH_NODE_EXPR,      "0.0",                         false, false, YSGRAPH_SOCK_FLOW,   YSGRAPH_SOCK_ANY},
};

static b8 add_spec_matches_drop(const PANEL_SCRIPT_GRAPH_STATE* state, b8 has_flow_in, b8 has_flow_out, E_YSGRAPH_SOCKET_TYPE data_in, E_YSGRAPH_SOCKET_TYPE data_out) {
    if (!state->has_pending_drop) return true;
    const E_YSGRAPH_SOCKET_TYPE t = state->pending_drop_type;
    if (state->pending_drop.from_is_output) {
        if (t == YSGRAPH_SOCK_FLOW) return has_flow_in;
        return data_in != YSGRAPH_SOCK_FLOW && yscript_graph_sockets_compatible(t, data_in);
    } else {
        if (t == YSGRAPH_SOCK_FLOW) return has_flow_out;
        return data_out != YSGRAPH_SOCK_FLOW && yscript_graph_sockets_compatible(data_out, t);
    }
}

static void spawn_node_and_maybe_connect(PANEL_SCRIPT_GRAPH_STATE* state, E_YSGRAPH_NODE_KIND kind, const char* name) {
    char* snap = snapshot_graph(state);
    char* snap_sc = snapshot_sidecar(state);
    u32 nid = yscript_graph_node_add(state->graph, kind, name, state->add_world_pos);
    if (nid != YSGRAPH_NONE) {
        if (state->has_pending_drop) {
            const UI_GRAPH_LINK_DROP* d = &state->pending_drop;
            const i32 new_idx = yscript_graph_node_find(state->graph, nid);
            if (new_idx >= 0) {
                const YSGRAPH_NODE* nn = &state->graph->nodes[new_idx];
                const E_YSGRAPH_SOCKET_TYPE dt = state->pending_drop_type;
                if (d->from_is_output) {
                    u32 from_pin = d->from_socket >= YSGRAPH_MAX_PINS ? (d->from_socket - YSGRAPH_MAX_PINS) : d->from_socket;
                    for (u32 p = 0; p < nn->input_count; ++p) {
                        if (yscript_graph_sockets_compatible(dt, nn->inputs[p].type)) {
                            (void)yscript_graph_link_connect(state->graph, d->from_node, from_pin, nid, p, 0, 0);
                            break;
                        }
                    }
                } else {
                    for (u32 p = 0; p < nn->output_count; ++p) {
                        if (yscript_graph_sockets_compatible(nn->outputs[p].type, dt)) {
                            (void)yscript_graph_link_connect(state->graph, nid, p, d->from_node, d->from_socket, 0, 0);
                            break;
                        }
                    }
                }
            }
        }
        sg_select_only(state, nid);
        state->selected_var = -1;
        sync_node_buffers(state);
        commit_graph_change_ex(state, snap, snap_sc, "Add Script Node", 0);
    }
    if (snap) yfree(snap);
    if (snap_sc) yfree(snap_sc);
    state->has_pending_drop = false;
    state->var_drop_requested = false;
    state->var_drop_index = -1;
    state->add_filter[0] = '\0';
    if (ui_focus_get() == ui_id_from_label("##sg_add_filter")) ui_focus_set(UI_ID_NONE);
}

#define SG_ADD_MAX_VARS 64U
#define SG_ADD_REROUTE YSGRAPH_NONE

static void add_node_menu_build(PANEL_SCRIPT_GRAPH_STATE* state, b8 just_opened) {
    if (!state || !state->graph) return;
    const u32 spec_count = (u32)(sizeof(sg_add_specs) / sizeof(sg_add_specs[0]));
    const u32 var_count = YMIN(state->graph->var_count, SG_ADD_MAX_VARS);
    EDITOR_GRAPH_ADD_ITEM items[(sizeof(sg_add_specs) / sizeof(sg_add_specs[0])) + SG_ADD_MAX_VARS * 2U + 1U];
    char var_labels[SG_ADD_MAX_VARS * 2U][96];
    u32 item_count = 0;

    if (state->add_on_wire && !state->has_pending_drop) {
        items[item_count++] = (EDITOR_GRAPH_ADD_ITEM){.category = "Wire", .label = "Reroute", .keywords = "dot organize", .tooltip = "A point that the wire goes through. Double click on a wire adds one too", .icon = UI_ICON_CIRCLE_DOT, .group = 100, .is_direct = true, .user_index = SG_ADD_REROUTE};
    }

    // Built-in node specs (lifecycle hooks are always present as ghost stubs, never spawnable).
    for (u32 i = 0; i < spec_count; ++i) {
        const SG_ADD_SPEC* sp = &sg_add_specs[i];
        if (!add_spec_matches_drop(state, sp->has_flow_in, sp->has_flow_out, sp->data_in, sp->data_out)) continue;
        items[item_count++] = (EDITOR_GRAPH_ADD_ITEM){
            .category = sp->category,
            .label = sp->label,
            .keywords = sp->keywords,
            .group = sp->group,
            .icon = editor_graph_node_icon(sg_node_look(sp->kind)),
            .user_index = i,
        };
    }

    // Dynamic Get/Set entries for script variables placed under Variables.
    for (u32 i = 0; i < var_count; ++i) {
        const YSGRAPH_VAR* v = &state->graph->vars[i];
        if (add_spec_matches_drop(state, false, false, YSGRAPH_SOCK_FLOW, YSGRAPH_SOCK_ANY)) {
            char* glbl = var_labels[i * 2U];
            snprintf(glbl, sizeof(var_labels[0]), "Get %s", v->name);
            items[item_count++] = (EDITOR_GRAPH_ADD_ITEM){
                .category = "Variables",
                .label = glbl,
                .keywords = v->name,
                .group = 2,
                .icon = editor_graph_node_icon(EDITOR_GRAPH_NODE_GET_VARIABLE),
                .user_index = spec_count + i * 2U,
            };
        }
        if (add_spec_matches_drop(state, true, true, YSGRAPH_SOCK_ANY, YSGRAPH_SOCK_FLOW)) {
            char* slbl = var_labels[i * 2U + 1U];
            snprintf(slbl, sizeof(var_labels[0]), "Set %s", v->name);
            items[item_count++] = (EDITOR_GRAPH_ADD_ITEM){
                .category = "Variables",
                .label = slbl,
                .keywords = v->name,
                .group = 2,
                .icon = editor_graph_node_icon(EDITOR_GRAPH_NODE_SET_VARIABLE),
                .user_index = spec_count + i * 2U + 1U,
            };
        }
    }

    const EDITOR_GRAPH_ADD_MENU_DESC desc = {
        .menu_key = "##sg_add_menu",
        .filter_key = "##sg_add_filter",
        .title = "Add",
        .anchor = state->add_menu_pos,
        .filter_buf = state->add_filter,
        .filter_cap = sizeof(state->add_filter),
        .just_opened = just_opened,
        .force_flat_results = state->has_pending_drop,
        .is_touch = sg_is_touch(state),
        .items = items,
        .item_count = item_count,
    };

    b8 picked = false;
    u32 picked_idx = 0;
    if (!editor_graph_add_menu_build(&desc, &picked, &picked_idx)) {
        state->has_pending_drop = false;
        return;
    }
    if (!picked) return;
    if (picked_idx == SG_ADD_REROUTE) {
        const SG_WIRES wires = sg_wires_get(state);
        UI_GRAPH_REROUTE_PLACE place;
        if (ui_graph_wire_find(&state->graph_ui, wires.wires, wires.count, state->add_world_pos, &place)) sg_reroutes_add(state, &wires, &place, 1);
    } else if (picked_idx < spec_count) {
        const SG_ADD_SPEC* sp = &sg_add_specs[picked_idx];
        spawn_node_and_maybe_connect(state, sp->kind, sp->name);
    } else {
        const u32 rel = picked_idx - spec_count;
        const u32 vidx = rel / 2U;
        if (vidx < state->graph->var_count) {
            const YSGRAPH_VAR* v = &state->graph->vars[vidx];
            spawn_node_and_maybe_connect(state, (rel & 1U) ? YSGRAPH_NODE_SET_VAR : YSGRAPH_NODE_GET_VAR, v->name);
        }
    }
}
//END Canvas, Wire Drawing & Searchable Add / Drop Menu

//START Inline Node Value Editing
static void inline_edit_commit_and_clear(PANEL_SCRIPT_GRAPH_STATE* state) {
    if (!state->inline_edit_active) return;
    if (state->inline_edit_dirty && state->graph) {
        char* snap = snapshot_graph(state);
        char* snap_sc = snapshot_sidecar(state);
        if (state->inline_edit_pin == YSGRAPH_NONE) {
            (void)yscript_graph_node_set_code(state->graph, state->inline_edit_node_id, state->inline_edit_buf);
            commit_graph_change_ex(state, snap, snap_sc, "Edit Node Value", (u64)(uintptr_t)state->inline_edit_buf);
        } else {
            (void)yscript_graph_pin_set_default(state->graph, state->inline_edit_node_id, state->inline_edit_pin, state->inline_edit_buf);
            commit_graph_change_ex(state, snap, snap_sc, "Edit Socket Default", (u64)(uintptr_t)state->inline_edit_buf);
        }
        if (snap) yfree(snap);
        if (snap_sc) yfree(snap_sc);
    }
    state->inline_edit_active = false;
    state->inline_edit_dirty = false;
    state->inline_edit_node_id = YSGRAPH_NONE;
    state->inline_edit_pin = YSGRAPH_NONE;
}

static void draw_inline_text_editor(PANEL_SCRIPT_GRAPH_STATE* state, u32 node_id, u32 pin_idx, const char* current_text, const char* key, f32 z) {
    const b8 editing_this = state->inline_edit_active && state->inline_edit_node_id == node_id && state->inline_edit_pin == pin_idx;
    char display[128];
    if (editing_this) {
        state->inline_edit_seen = true;
    } else {
        snprintf(display, sizeof(display), "%s", current_text ? current_text : "");
    }
    char* buf = editing_this ? state->inline_edit_buf : display;
    const u32 res = ui_text_input(key, buf, sizeof(state->inline_edit_buf));
    UI_BOX* box = ui_last_box();
    if (box) {
        box->size[UI_AXIS_X] = UI_GROW(1);
        editor_graph_field_style(z, sg_is_touch(state));
    }
    const b8 has_focus = box && ui_focus_get() == box->id;
    if (!editing_this && has_focus) {
        inline_edit_commit_and_clear(state);
        state->inline_edit_active = true;
        state->inline_edit_seen = true;
        state->inline_edit_dirty = (res & UI_TEXT_INPUT_CHANGED) != 0;
        state->inline_edit_node_id = node_id;
        state->inline_edit_pin = pin_idx;
        snprintf(state->inline_edit_buf, sizeof(state->inline_edit_buf), "%s", buf);
        return;
    }
    if (!editing_this) return;
    if (res & UI_TEXT_INPUT_CHANGED) state->inline_edit_dirty = true;
    if (has_escape_key()) {
        state->inline_edit_active = false;
        state->inline_edit_dirty = false;
        state->inline_edit_node_id = YSGRAPH_NONE;
        state->inline_edit_pin = YSGRAPH_NONE;
        ui_focus_set(UI_ID_NONE);
    } else if ((res & UI_TEXT_INPUT_SUBMITTED) || !has_focus) {
        inline_edit_commit_and_clear(state);
    }
}
//END Inline Node Value Editing

//START Left Sidebar & Right Inspector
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
        char* snap_sc = snapshot_sidecar(state);
        if (yscript_graph_var_add(g, state->new_var_name, sg_var_types[state->new_var_type], state->new_var_init, false) >= 0) {
            commit_graph_change_ex(state, snap, snap_sc, "Add Script Variable", 0);
        }
        if (snap) yfree(snap);
        if (snap_sc) yfree(snap_sc);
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
        if (ui_button_key("##sg_vsel", lbl)) {
            state->selected_var = (i32)i;
            state->selected_node_id = YSGRAPH_NONE;
            state->synced_var_idx = -1;
        }
        UI_BOX* vbtn = ui_last_box();
        if (vbtn) {
            vbtn->size[UI_AXIS_X] = UI_GROW(1);
            vbtn->style.text_max_lines = 1;
            (void)ui_drag_source(vbtn, SG_DRAG_VAR, (u64)i, g->vars[i].name);
        }
        if (ui_button_key("##sg_vget", "G")) {
            char* snap = snapshot_graph(state);
            char* snap_sc = snapshot_sidecar(state);
            Vector2 pos = {{{80.0f - state->graph_ui.pan.x, 120.0f - state->graph_ui.pan.y}}};
            u32 nid = yscript_graph_node_add(g, YSGRAPH_NODE_GET_VAR, g->vars[i].name, pos);
            if (nid != YSGRAPH_NONE) {
                sg_select_only(state, nid);
                state->selected_var = -1;
                commit_graph_change_ex(state, snap, snap_sc, "Add Get Variable", 0);
            }
            if (snap) yfree(snap);
            if (snap_sc) yfree(snap_sc);
        }
        if (ui_button_key("##sg_vset", "S")) {
            char* snap = snapshot_graph(state);
            char* snap_sc = snapshot_sidecar(state);
            Vector2 pos = {{{110.0f - state->graph_ui.pan.x, 150.0f - state->graph_ui.pan.y}}};
            u32 nid = yscript_graph_node_add(g, YSGRAPH_NODE_SET_VAR, g->vars[i].name, pos);
            if (nid != YSGRAPH_NONE) {
                sg_select_only(state, nid);
                state->selected_var = -1;
                commit_graph_change_ex(state, snap, snap_sc, "Add Set Variable", 0);
            }
            if (snap) yfree(snap);
            if (snap_sc) yfree(snap_sc);
        }
        if (editor_icon_button("##sg_vdel", UI_ICON_TRASH_2, "Delete Variable")) del_var = (i32)i;
        ui_row_end();
        ui_pop_id();
    }
    if (del_var >= 0) {
        char* snap = snapshot_graph(state);
        char* snap_sc = snapshot_sidecar(state);
        if (yscript_graph_var_delete(g, (u32)del_var)) {
            if (state->selected_var == del_var) { state->selected_var = -1; state->synced_var_idx = -1; }
            commit_graph_change_ex(state, snap, snap_sc, "Delete Script Variable", 0);
        }
        if (snap) yfree(snap);
        if (snap_sc) yfree(snap_sc);
    }

    ui_separator("Events");
    for (u32 i = 0; i < g->node_count; ++i) {
        const YSGRAPH_NODE* n = &g->nodes[i];
        if (n->kind != YSGRAPH_NODE_EVENT) continue;
        ui_push_id_u64(10000U + n->id);
        char elbl[96];
        snprintf(elbl, sizeof(elbl), "%s%s", n->name, n->is_ghost ? " (idle)" : "");
        const b8 ev_clicked = ui_button_key("##sg_ev", elbl);
        UI_BOX* evb = ui_last_box();
        if (evb) {
            evb->size[UI_AXIS_X] = UI_GROW(1);
            if (n->is_ghost) evb->style.text_color = ui_theme_get()->text_muted;
        }
        if (ev_clicked) {
            sg_select_only(state, n->id);
            state->selected_var = -1;
            ui_graph_show(&state->graph_ui, (UI_RECT){n->pos.x - 40.0f, n->pos.y - 40.0f, sg_node_width(state) + 260.0f, 220.0f});
        }
        ui_pop_id();
    }
    ui_column_end();
}

static void inspector_commit_node_name(PANEL_SCRIPT_GRAPH_STATE* state, YSGRAPH_NODE* n) {
    char* snap = snapshot_graph(state);
    char* snap_sc = snapshot_sidecar(state);
    snprintf(n->name, sizeof(n->name), "%s", state->node_name_buf);
    if (n->kind == YSGRAPH_NODE_EVENT) snprintf(n->title, sizeof(n->title), "%s", n->name);
    else if (n->kind == YSGRAPH_NODE_GET_VAR) snprintf(n->title, sizeof(n->title), "Get %s", n->name);
    else if (n->kind == YSGRAPH_NODE_SET_VAR) snprintf(n->title, sizeof(n->title), "Set %s", n->name);
    else if (n->kind == YSGRAPH_NODE_LOCAL_VAR) snprintf(n->title, sizeof(n->title), "Local %s", n->name);
    else snprintf(n->title, sizeof(n->title), "%s", n->name);
    commit_graph_change_ex(state, snap, snap_sc, "Rename Script Node", 0);
    if (snap) yfree(snap);
    if (snap_sc) yfree(snap_sc);
}

void panel_script_graph_conflict_banner_build(EDITOR* editor) {
    if (!editor) return;
    conflict_banner_build(editor, &editor->script_graph);
}

void panel_script_graph_empty_state_build(EDITOR* editor, const char* key, const char* heading, const char* body) {
    if (!editor) return;
    empty_state_build(editor, key, heading, body);
}

static void inspector_panel_build(EDITOR* editor) {
    PANEL_SCRIPT_GRAPH_STATE* state = &editor->script_graph;
    const UI_THEME* sizes = editor_sizes();
    UI_BOX* side = ui_column_begin("##sg_insp");
    side->size[UI_AXIS_X] = UI_FIXED(SG_SIDEBAR_RIGHT_W);
    side->size[UI_AXIS_Y] = UI_GROW(1);
    side->layout.padding = UI_EDGES_ALL(sizes->padding);
    side->layout.gap = sizes->gap_small;

    // Variable Inspector when a variable is selected.
    if (state->selected_var >= 0 && (u32)state->selected_var < state->graph->var_count) {
        YSGRAPH_VAR* v = &state->graph->vars[state->selected_var];
        if (state->synced_var_idx != state->selected_var) {
            state->synced_var_idx = state->selected_var;
            snprintf(state->var_name_buf, sizeof(state->var_name_buf), "%s", v->name);
            snprintf(state->var_init_buf, sizeof(state->var_init_buf), "%s", v->init_expr ? v->init_expr : "");
            state->var_type_idx = sg_var_type_index(v->type_name);
            state->var_is_const = v->is_const;
        }
        ui_separator("Variable Inspector");
        editor_muted(ui_label("Name"));
        b8 commit = (ui_text_input("##sg_vinsp_name", state->var_name_buf, sizeof(state->var_name_buf)) & UI_TEXT_INPUT_SUBMITTED) != 0;
        editor_muted(ui_label("Type"));
        commit |= ui_dropdown("##sg_vinsp_type", &state->var_type_idx, sg_var_types, sg_var_type_count);
        editor_muted(ui_label("Default Value"));
        commit |= (ui_text_input("##sg_vinsp_init", state->var_init_buf, sizeof(state->var_init_buf)) & UI_TEXT_INPUT_SUBMITTED) != 0;
        commit |= ui_checkbox("Const", &state->var_is_const);
        if (ui_button("Apply Variable") || commit) {
            char* snap = snapshot_graph(state);
            char* snap_sc = snapshot_sidecar(state);
            if (yscript_graph_var_update(state->graph, (u32)state->selected_var, state->var_name_buf,
                                         sg_var_types[state->var_type_idx], state->var_init_buf, state->var_is_const)) {
                commit_graph_change_ex(state, snap, snap_sc, "Edit Script Variable", 0);
            }
            if (snap) yfree(snap);
            if (snap_sc) yfree(snap_sc);
        }
        if (state->last_test_msg[0]) {
            ui_separator("Last Test Run");
            ui_paragraph(state->last_test_msg);
        }
        ui_column_end();
        return;
    }

    ui_separator("Node Inspector");
    const i32 sel_idx = yscript_graph_node_find(state->graph, state->selected_node_id);
    if (sel_idx < 0) {
        editor_muted(ui_paragraph("Select a node or variable to edit its properties. Defaults can also be edited directly on nodes."));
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
        state->insp_name_active = state->insp_name_dirty = false;
        snprintf(state->node_name_buf, sizeof(state->node_name_buf), "%s", n->name);
        snprintf(state->node_code_buf, sizeof(state->node_code_buf), "%s", n->raw_code ? n->raw_code : "");
        for (u32 i = 0; i < n->input_count && i < YSGRAPH_MAX_PINS; ++i) {
            state->insp_pin_active[i] = false;
            state->insp_pin_dirty[i] = false;
            snprintf(state->pin_default_bufs[i], sizeof(state->pin_default_bufs[i]), "%s", n->inputs[i].default_expr ? n->inputs[i].default_expr : "");
        }
    }

    ui_label(n->title);
    if (n->is_lifecycle) {
        editor_muted(ui_label(n->is_ghost ? "Built-in hook (unused)" : "Built-in hook (active)"));
    } else if (n->kind == YSGRAPH_NODE_EVENT || n->kind == YSGRAPH_NODE_CALL || n->kind == YSGRAPH_NODE_SET_VAR ||
               n->kind == YSGRAPH_NODE_GET_VAR || n->kind == YSGRAPH_NODE_LOCAL_VAR || n->kind == YSGRAPH_NODE_PURE_CALL) {
        editor_muted(ui_label("Name"));
        const u32 nres = ui_text_input("##sg_nname", state->node_name_buf, sizeof(state->node_name_buf));
        UI_BOX* nbox = ui_last_box();
        const b8 nfocus = nbox && ui_focus_get() == nbox->id;
        if (nres & UI_TEXT_INPUT_CHANGED) state->insp_name_dirty = true;
        if (nfocus) state->insp_name_active = true;
        if ((nres & UI_TEXT_INPUT_SUBMITTED) || (state->insp_name_active && !nfocus && state->insp_name_dirty)) {
            inspector_commit_node_name(state, n);
            state->insp_name_dirty = false;
            state->insp_name_active = nfocus;
        }
    }

    if (n->kind == YSGRAPH_NODE_CODE || n->kind == YSGRAPH_NODE_EXPR || n->kind == YSGRAPH_NODE_CONST) {
        editor_muted(ui_label("Raw YScript"));
        if (ui_text_area("##sg_ncode", state->node_code_buf, sizeof(state->node_code_buf), 120.0f) & UI_TEXT_INPUT_CHANGED) {
            char* snap = snapshot_graph(state);
            char* snap_sc = snapshot_sidecar(state);
            (void)yscript_graph_node_set_code(state->graph, n->id, state->node_code_buf);
            commit_graph_change_ex(state, snap, snap_sc, "Edit Raw Code Node", (u64)(uintptr_t)state->node_code_buf);
            if (snap) yfree(snap);
            if (snap_sc) yfree(snap_sc);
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
        const u32 pres = ui_text_input("##sg_pdef", state->pin_default_bufs[i], sizeof(state->pin_default_bufs[i]));
        UI_BOX* pbox = ui_last_box();
        const b8 pfocus = pbox && ui_focus_get() == pbox->id;
        if (pres & UI_TEXT_INPUT_CHANGED) state->insp_pin_dirty[i] = true;
        if (pfocus) state->insp_pin_active[i] = true;
        if ((pres & UI_TEXT_INPUT_SUBMITTED) || (state->insp_pin_active[i] && !pfocus && state->insp_pin_dirty[i])) {
            char* snap = snapshot_graph(state);
            char* snap_sc = snapshot_sidecar(state);
            (void)yscript_graph_pin_set_default(state->graph, n->id, i, state->pin_default_bufs[i]);
            commit_graph_change_ex(state, snap, snap_sc, "Edit Socket Default", 0);
            if (snap) yfree(snap);
            if (snap_sc) yfree(snap_sc);
            state->insp_pin_dirty[i] = false;
            state->insp_pin_active[i] = pfocus;
        }
        ui_pop_id();
    }

    if (!n->is_ghost && n->source_line > 0) {
        if (ui_button_key("sg_bp_toggle", n->has_breakpoint ? "Remove Breakpoint" : "Add Breakpoint")) {
            (void)yscript_graph_breakpoint_toggle_node(state->graph, n->id);
            panel_script_code_debug_sync_breakpoints(editor);
        }
    }

    if (ui_button(n->is_lifecycle ? (UI_ICON_TRASH_2 " Clear Event") : (UI_ICON_TRASH_2 " Delete Node"))) {
        char* snap = snapshot_graph(state);
        char* snap_sc = snapshot_sidecar(state);
        if (yscript_graph_node_delete(state->graph, n->id)) {
            if (!n->is_lifecycle) state->selected_node_id = YSGRAPH_NONE;
            sync_node_buffers(state);
            commit_graph_change_ex(state, snap, snap_sc, n->is_lifecycle ? "Clear Script Event" : "Delete Script Node", 0);
        }
        if (snap) yfree(snap);
        if (snap_sc) yfree(snap_sc);
    }

    if (state->last_test_msg[0]) {
        ui_separator("Last Test Run");
        ui_paragraph(state->last_test_msg);
    }
    ui_column_end();
}
//END Left Sidebar & Right Inspector

static void var_drop_menu_build(PANEL_SCRIPT_GRAPH_STATE* state) {
    if (!ui_menu_begin("##sg_var_drop_menu", state->var_drop_menu_pos)) return;
    if (state->var_drop_index < 0 || (u32)state->var_drop_index >= state->graph->var_count) {
        ui_menu_end();
        return;
    }
    const char* vname = state->graph->vars[state->var_drop_index].name;
    char glbl[96], slbl[96];
    snprintf(glbl, sizeof(glbl), "Get %s", vname);
    snprintf(slbl, sizeof(slbl), "Set %s", vname);
    if (ui_menu_item(glbl)) {
        char* snap = snapshot_graph(state);
        char* snap_sc = snapshot_sidecar(state);
        u32 nid = yscript_graph_node_add(state->graph, YSGRAPH_NODE_GET_VAR, vname, state->var_drop_world_pos);
        if (nid != YSGRAPH_NONE) {
            state->selected_node_id = nid;
            state->selected_var = -1;
            sync_node_buffers(state);
            commit_graph_change_ex(state, snap, snap_sc, "Add Get Variable", 0);
        }
        if (snap) yfree(snap);
        if (snap_sc) yfree(snap_sc);
        state->var_drop_index = -1;
        ui_popup_close();
    } else if (ui_menu_item(slbl)) {
        char* snap = snapshot_graph(state);
        char* snap_sc = snapshot_sidecar(state);
        u32 nid = yscript_graph_node_add(state->graph, YSGRAPH_NODE_SET_VAR, vname, state->var_drop_world_pos);
        if (nid != YSGRAPH_NONE) {
            state->selected_node_id = nid;
            state->selected_var = -1;
            sync_node_buffers(state);
            commit_graph_change_ex(state, snap, snap_sc, "Add Set Variable", 0);
        }
        if (snap) yfree(snap);
        if (snap_sc) yfree(snap_sc);
        state->var_drop_index = -1;
        ui_popup_close();
    }
    ui_menu_end();
}

//START Main Script Graph Panel Build
void panel_script_graph_build(EDITOR* editor) {
    if (!editor) return;
    PANEL_SCRIPT_GRAPH_STATE* state = &editor->script_graph;
    if (!state->graph) {
        empty_state_build(editor, "##sg_empty", "Script Graph", "Open a .yscript file to edit it visually. Open Script Code from View or the toolbar to edit text side by side.");
        return;
    }

    state->inline_edit_seen = false;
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
        state->has_pending_drop = false;
        state->add_on_wire = false;
        state->add_filter[0] = '\0';
        state->add_menu_requested = true;
        state->add_menu_pos = (Vector2){{{bar->rect.x + 120.0f, bar->rect.y + bar->rect.h}}};
        state->add_world_pos = (Vector2){{{120.0f - state->graph_ui.pan.x, 120.0f - state->graph_ui.pan.y}}};
    }
    const b8 is_auto_layout = editor_icon_button("##sg_auto_layout", UI_ICON_WAND_SPARKLES, state->auto_layout_on_sync ? "Arrange new nodes by themselves: on" : "Arrange new nodes by themselves: off");
    if (state->auto_layout_on_sync && ui_last_box()) ui_last_box()->style.text_color = ui_theme_get()->accent;
    if (is_auto_layout) state->auto_layout_on_sync = !state->auto_layout_on_sync;
    if (editor_icon_button("##sg_layout", UI_ICON_NETWORK, "Arrange All Nodes")) state->is_asking_arrange = true;
    if (editor_icon_button("##sg_frame", UI_ICON_SCAN, "Show All Nodes")) state->needs_frame_all = true;
    const E_UI_GRAPH_PRESET resolved_preset = ui_graph_preset_resolve(&state->graph_ui);
    const char* preset_tip = state->graph_ui.preset == UI_GRAPH_PRESET_AUTO
                                 ? (resolved_preset == UI_GRAPH_PRESET_TOUCH ? "Input: Auto (Touch)" : "Input: Auto (Blender)")
                                 : (state->graph_ui.preset == UI_GRAPH_PRESET_TOUCH ? "Input: Touch" : "Input: Blender");
    if (editor_icon_button("##sg_preset", resolved_preset == UI_GRAPH_PRESET_TOUCH ? UI_ICON_HAND : UI_ICON_MOUSE_POINTER, preset_tip)) {
        const E_UI_GRAPH_PRESET next = state->graph_ui.preset == UI_GRAPH_PRESET_AUTO ? UI_GRAPH_PRESET_BLENDER :
                                       state->graph_ui.preset == UI_GRAPH_PRESET_BLENDER ? UI_GRAPH_PRESET_TOUCH : UI_GRAPH_PRESET_AUTO;
        ui_graph_preset_set(&state->graph_ui, next);
    }
    const b8 is_inspector_toggled = editor_icon_button("##sg_insp_toggle", UI_ICON_PANEL_RIGHT, state->show_inspector ? "Hide the Node Inspector" : "Show the Node Inspector");
    if (state->show_inspector && ui_last_box()) ui_last_box()->style.text_color = ui_theme_get()->accent;
    if (is_inspector_toggled) state->show_inspector = !state->show_inspector;
    if (editor_icon_button("##sg_code_open", UI_ICON_FILE_CODE, "Show the Code")) {
        const u32 code_dock = ui_dock_find(&editor->dock, EDITOR_PANE_SCRIPT_CODE);
        const u32 graph_dock = ui_dock_find(&editor->dock, EDITOR_PANE_SCRIPT_GRAPH);
        if (code_dock == UI_DOCK_NONE && graph_dock != UI_DOCK_NONE) {
            if (!ui_dock_place(&editor->dock, EDITOR_PANE_SCRIPT_CODE, graph_dock, UI_DOCK_RIGHT, 0)) {
                (void)ui_dock_show(&editor->dock, EDITOR_PANE_SCRIPT_CODE);
            }
        } else {
            (void)ui_dock_show(&editor->dock, EDITOR_PANE_SCRIPT_CODE);
        }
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

    conflict_banner_build(editor, state);

    // Workspace split: Left sidebar | Node Canvas | Optional Right Inspector
    UI_BOX* body = ui_row_begin("##sg_body");
    body->size[UI_AXIS_X] = body->size[UI_AXIS_Y] = UI_GROW(1);

    left_sidebar_build(state);

    UI_BOX* canvas = ui_graph_begin("##sg_canvas", &state->graph_ui, 0.0f, 0.0f);
    if (canvas) {
        if (editor_graph_show_all_poll(canvas, &state->needs_frame_all, &state->frame_all_size)) frame_all_nodes(state);
        const f32 nw = sg_node_width(state);

        // Snapshot before G-move begins so completing G-move commits one Undo + layout step.
        if (state->graph_ui.is_moving && !state->was_key_moving) {
            str_dup_replace(&state->drag_before_text, state->current_text);
            char* sc = snapshot_sidecar(state);
            str_dup_replace(&state->drag_before_sidecar, sc ? sc : "");
            if (sc) yfree(sc);
        }

        // Right-click / long-press / Menu-key context menu opens searchable Add menu.
        Vector2 ctx_pt = {0}, ctx_world = {0};
        if (ui_graph_context_menu_poll(&state->graph_ui, &ctx_pt, &ctx_world)) {
            state->has_pending_drop = false;
            state->add_filter[0] = '\0';
            state->add_menu_requested = true;
            state->add_menu_pos = ctx_pt;
            state->add_world_pos = ctx_world;
            const SG_WIRES wires = sg_wires_get(state);
            state->add_on_wire = ui_graph_wire_find(&state->graph_ui, wires.wires, wires.count, ctx_world, 0);
        }

        // Keyboard shortcuts (A, G/X/Y, Shift+A, Shift+D, X/Delete, F, Home) and box select.
        const u32 ncount = state->graph->node_count, rcount = state->graph->reroute_count;
        UI_GRAPH_NODE* key_nodes = ncount ? ui_frame_allocate((ncount + rcount) * sizeof(UI_GRAPH_NODE)) : 0;
        if (key_nodes) {
            for (u32 i = 0; i < ncount; ++i) {
                YSGRAPH_NODE* n = &state->graph->nodes[i];
                key_nodes[i] = (UI_GRAPH_NODE){
                    .position = &n->pos,
                    .size = {{{nw, 110.0f}}},
                    .is_selected = &n->selected,
                };
            }
            for (u32 i = 0; i < rcount; ++i) key_nodes[ncount + i] = (UI_GRAPH_NODE){.position = &state->graph->reroutes[i].pos, .is_selected = &state->graph->reroutes[i].selected};
            E_UI_GRAPH_KEY key = ui_graph_keys(&state->graph_ui, canvas, key_nodes, ncount + rcount);
            if (key == UI_GRAPH_KEY_ADD) {
                state->has_pending_drop = false;
                state->add_on_wire = false;
                state->add_filter[0] = '\0';
                state->add_menu_requested = true;
                state->add_menu_pos = ui_ctx ? ui_ctx->pointer.position : (Vector2){{{200.0f, 200.0f}}};
                state->add_world_pos = ui_graph_pointer_world(&state->graph_ui);
            } else if (key == UI_GRAPH_KEY_SELECTED) {
                state->selected_node_id = YSGRAPH_NONE;
                for (u32 i = 0; i < state->graph->node_count; ++i) {
                    if (state->graph->nodes[i].selected) {
                        state->selected_node_id = state->graph->nodes[i].id;
                        break;
                    }
                }
                state->selected_var = -1;
                sync_node_buffers(state);
            } else if (key == UI_GRAPH_KEY_MOVED) {
                for (u32 i = 0; i < state->graph->node_count; ++i) {
                    if (state->graph->nodes[i].selected) state->graph->nodes[i].has_explicit_layout = true;
                }
                commit_graph_change_ex(state, state->drag_before_text, state->drag_before_sidecar, "Move Script Node", 0);
                str_dup_replace(&state->drag_before_text, 0);
                str_dup_replace(&state->drag_before_sidecar, 0);
            } else if (key == UI_GRAPH_KEY_DELETE) {
                u32* del_ids = ui_frame_allocate(ncount * sizeof(u32));
                u32 del_count = 0;
                if (del_ids) {
                    for (u32 i = 0; i < ncount; ++i) {
                        if (state->graph->nodes[i].selected) del_ids[del_count++] = state->graph->nodes[i].id;
                    }
                }
                b8 has_reroute = false;
                for (u32 i = 0; i < rcount; ++i) has_reroute |= state->graph->reroutes[i].selected;
                if (del_ids && !del_count && !has_reroute && state->selected_node_id != YSGRAPH_NONE) del_ids[del_count++] = state->selected_node_id;
                if (del_count > 0 || has_reroute) {
                    char* snap = snapshot_graph(state);
                    char* snap_sc = snapshot_sidecar(state);
                    b8 deleted = yscript_graph_reroutes_remove(state->graph, true);
                    for (u32 d = 0; d < del_count; ++d) {
                        if (yscript_graph_node_delete(state->graph, del_ids[d])) deleted = true;
                    }
                    if (deleted) {
                        if (yscript_graph_node_find(state->graph, state->selected_node_id) < 0) state->selected_node_id = YSGRAPH_NONE;
                        sync_node_buffers(state);
                        commit_graph_change_ex(state, snap, snap_sc, del_count ? "Delete Script Node" : "Delete Reroute", 0);
                    }
                    if (snap) yfree(snap);
                    if (snap_sc) yfree(snap_sc);
                }
            } else if (key == UI_GRAPH_KEY_DUPLICATE) {
                u32* src_ids = ui_frame_allocate(ncount * sizeof(u32));
                u32* dup_ids = ui_frame_allocate(ncount * sizeof(u32));
                u32 src_count = 0, dup_count = 0;
                if (src_ids && dup_ids) {
                    for (u32 i = 0; i < ncount; ++i) {
                        if (state->graph->nodes[i].selected) src_ids[src_count++] = state->graph->nodes[i].id;
                    }
                    if (!src_count && state->selected_node_id != YSGRAPH_NONE) src_ids[src_count++] = state->selected_node_id;
                    if (src_count > 0) {
                        char* snap = snapshot_graph(state);
                        char* snap_sc = snapshot_sidecar(state);
                        for (u32 s = 0; s < src_count; ++s) {
                            u32 dup = yscript_graph_node_duplicate(state->graph, src_ids[s], (Vector2){{{32.0f, 32.0f}}});
                            if (dup != YSGRAPH_NONE) dup_ids[dup_count++] = dup;
                        }
                        if (dup_count > 0) {
                            sg_select_only(state, YSGRAPH_NONE);
                            for (u32 d = 0; d < dup_count; ++d) {
                                const i32 idx = yscript_graph_node_find(state->graph, dup_ids[d]);
                                if (idx >= 0) state->graph->nodes[idx].selected = true;
                            }
                            state->selected_node_id = dup_ids[0];
                            state->selected_var = -1;
                            sync_node_buffers(state);
                            commit_graph_change_ex(state, snap, snap_sc, "Duplicate Script Node", 0);
                            ui_graph_move_begin(&state->graph_ui);
                        }
                        if (snap) yfree(snap);
                        if (snap_sc) yfree(snap_sc);
                    }
                }
            }
        }
        state->was_key_moving = state->graph_ui.is_moving;

        // Single-layer grid & wires.
        SG_WIRES wires = sg_wires_get(state);
        UI_GRAPH_REROUTE_PLACE places[64];
        const u32 place_count = ui_graph_reroutes_poll(&state->graph_ui, canvas, wires.wires, wires.count, places, 64);
        if (place_count) {
            sg_reroutes_add(state, &wires, places, place_count);
            wires = sg_wires_get(state);
        }
        UI_PAINT_LIST* wire_paint = ui_paint_list_begin(1024);
        draw_wires_into(wire_paint, state, &wires);
        UI_BOX* wire_layer = ui_custom_canvas("##sg_wires", "Script Graph Wires", 0.0f, 0.0f, wire_paint);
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
            char* sc = snapshot_sidecar(state);
            str_dup_replace(&state->drag_before_sidecar, sc ? sc : "");
            if (sc) yfree(sc);
        }

        const f32 z = state->graph_ui.zoom > 0.0f ? state->graph_ui.zoom : 1.0f;
        for (u32 i = 0; i < state->graph->node_count; ++i) {
            YSGRAPH_NODE* n = &state->graph->nodes[i];
            char display_title[YSGRAPH_NAME_MAX + 24];
            snprintf(display_title, sizeof(display_title), n->is_ghost ? "%s (Unused)" : "%s", n->title);

            b8 clicked = false;
            const UI_GRAPH_NODE_DESC desc = {
                .id = n->id, .title = display_title, .icon = editor_graph_node_icon(sg_node_look(n->kind)),
                .status_icon = n->is_debug_current ? UI_ICON_CIRCLE_PLAY : n->has_breakpoint ? UI_ICON_CIRCLE_DOT : 0,
                .status_color = n->is_debug_current ? (Color){{{1.0f, 0.86f, 0.30f, 1.0f}}} : (Color){{{1.0f, 0.34f, 0.32f, 1.0f}}},
                .color = sg_header_color(n), .position = &n->pos, .width = nw, .is_collapsed = &n->collapsed,
                .is_selected = n->selected, .is_active = state->selected_node_id == n->id};
            if (!ui_graph_node_begin_ex(&state->graph_ui, &desc, &clicked)) {
                continue;
            }
            if (clicked) {
                const b8 shift_held = ui_ctx && (ui_ctx->input.modifiers & UI_MODIFIER_SHIFT) != 0;
                if (shift_held) {
                    n->selected = !n->selected;
                    if (n->selected) state->selected_node_id = n->id;
                    else if (state->selected_node_id == n->id) {
                        state->selected_node_id = YSGRAPH_NONE;
                        for (u32 k = 0; k < state->graph->node_count; ++k) {
                            if (state->graph->nodes[k].selected) { state->selected_node_id = state->graph->nodes[k].id; break; }
                        }
                    }
                } else {
                    sg_select_only(state, n->id);
                }
                state->selected_var = -1;
                sync_node_buffers(state);
            }

            // Input sockets (with inline default editors when unlinked).
            for (u32 p = 0; p < n->input_count; ++p) {
                const YSGRAPH_PIN* pin = &n->inputs[p];
                b8 linked = false;
                for (u32 li = 0; li < state->graph->link_count; ++li) {
                    if (state->graph->links[li].to_node == n->id && state->graph->links[li].to_pin == p) { linked = true; break; }
                }
                if (!linked && pin->type != YSGRAPH_SOCK_FLOW) {
                    if (ui_graph_socket_row_begin(&state->graph_ui, n->id, p, false, sg_ui_socket_type(pin->type), sg_socket_color(pin->type), pin->name, false, 0)) {
                        if (pin->type == YSGRAPH_SOCK_BOOL) {
                            b8 val = pin->default_expr && strcmp(pin->default_expr, "true") == 0;
                            const b8 is_toggled = ui_checkbox("##sg_pin_bool", &val);
                            UI_BOX* check = ui_last_box();
                            if (check && !sg_is_touch(state)) {
                                check->size[UI_AXIS_Y] = UI_FIXED(16.0f * z);
                                check->value.mark_size = 14.0f * z;
                            }
                            if (is_toggled) {
                                char* snap = snapshot_graph(state);
                                char* snap_sc = snapshot_sidecar(state);
                                (void)yscript_graph_pin_set_default(state->graph, n->id, p, val ? "true" : "false");
                                commit_graph_change_ex(state, snap, snap_sc, "Toggle Socket Default", 0);
                                if (snap) yfree(snap);
                                if (snap_sc) yfree(snap_sc);
                            }
                        } else {
                            draw_inline_text_editor(state, n->id, p, pin->default_expr, "##sg_pin_val", z);
                        }
                        ui_graph_socket_row_end();
                    }
                } else {
                    (void)ui_graph_socket(&state->graph_ui, n->id, p, false, sg_ui_socket_type(pin->type), sg_socket_color(pin->type), pin->name, linked, 0);
                }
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

            // Inline editor / compact preview for Code, Expression, and Const nodes.
            if (!n->collapsed && (n->kind == YSGRAPH_NODE_CODE || n->kind == YSGRAPH_NODE_EXPR || n->kind == YSGRAPH_NODE_CONST)) {
                if (node_is_single_line_raw(n)) {
                    ui_push_id_u64(70000U + n->id);
                    draw_inline_text_editor(state, n->id, YSGRAPH_NONE, n->raw_code, "##sg_raw_val", z);
                    ui_pop_id();
                } else if (n->raw_code && n->raw_code[0]) {
                    char preview[40];
                    snprintf(preview, sizeof(preview), "%.34s", n->raw_code);
                    for (char* ch = preview; *ch; ++ch) {
                        if (*ch == '\n' || *ch == '\r') *ch = ' ';
                    }
                    editor_muted(ui_label(preview));
                    editor_graph_text_style(z, sg_is_touch(state));
                }
            }

            ui_graph_node_end();
        }

        // Changes of values don't add or remove links, but the nodes may have been moved.
        wires = sg_wires_get(state);
        if (ui_graph_reroutes_build(&state->graph_ui, wires.wires, wires.count)) {
            for (u32 i = 0; i < state->graph->node_count; ++i) state->graph->nodes[i].selected = false;
            state->selected_node_id = YSGRAPH_NONE;
            state->selected_var = -1;
            sync_node_buffers(state);
        }

        if (!dragging_now && state->was_dragging) {
            const i32 moved_idx = yscript_graph_node_find(state->graph, state->graph_ui.drag_node_id);
            if (moved_idx >= 0) state->graph->nodes[moved_idx].has_explicit_layout = true;
            commit_graph_change_ex(state, state->drag_before_text, state->drag_before_sidecar, "Move Script Node", 0);
            str_dup_replace(&state->drag_before_text, 0);
            str_dup_replace(&state->drag_before_sidecar, 0);
        }
        state->was_dragging = dragging_now;

        UI_GRAPH_LINK link_ev;
        while (ui_graph_link_poll(&state->graph_ui, &link_ev)) {
            char* snap = snapshot_graph(state);
            char* snap_sc = snapshot_sidecar(state);
            if (link_ev.disconnected) {
                if (yscript_graph_link_disconnect_input(state->graph, link_ev.to_node, link_ev.to_socket)) {
                    commit_graph_change_ex(state, snap, snap_sc, "Disconnect Script Wire", 0);
                }
            } else {
                char err[128] = {0};
                if (sg_connect(state, &link_ev, err, sizeof(err))) {
                    commit_graph_change_ex(state, snap, snap_sc, "Connect Script Wire", 0);
                } else if (err[0]) {
                    snprintf(state->status_msg, sizeof(state->status_msg), "%s", err);
                }
            }
            if (snap) yfree(snap);
            if (snap_sc) yfree(snap_sc);
        }

        // Dragging a wire onto empty canvas opens the searchable compatible-node menu.
        UI_GRAPH_LINK_DROP drop_ev;
        while (ui_graph_link_drop_poll(&state->graph_ui, &drop_ev)) {
            const i32 fidx = yscript_graph_node_find(state->graph, drop_ev.from_node);
            E_YSGRAPH_SOCKET_TYPE dt = YSGRAPH_SOCK_ANY;
            if (fidx >= 0) {
                const YSGRAPH_NODE* fn = &state->graph->nodes[fidx];
                if (drop_ev.from_is_output) {
                    u32 fp = drop_ev.from_socket >= YSGRAPH_MAX_PINS ? (drop_ev.from_socket - YSGRAPH_MAX_PINS) : drop_ev.from_socket;
                    if (fp < fn->output_count) dt = fn->outputs[fp].type;
                } else {
                    if (drop_ev.from_socket < fn->input_count) dt = fn->inputs[drop_ev.from_socket].type;
                }
            }
            state->has_pending_drop = true;
            state->pending_drop = drop_ev;
            state->pending_drop_type = dt;
            state->add_filter[0] = '\0';
            state->add_menu_pos = drop_ev.drop_screen_pos;
            state->add_world_pos = drop_ev.drop_world_pos;
            state->add_menu_requested = true;
        }

        // Blueprint-style drag variable from Variables sidebar onto canvas -> choose Get / Set.
        u64 dropped_var = 0;
        if (ui_drop_target(canvas, SG_DRAG_VAR, &dropped_var) && dropped_var < state->graph->var_count) {
            state->var_drop_index = (i32)dropped_var;
            state->var_drop_menu_pos = ui_ctx ? ui_ctx->pointer.position : (Vector2){{{200.0f, 200.0f}}};
            state->var_drop_world_pos = ui_graph_pointer_world(&state->graph_ui);
            state->var_drop_requested = true;
        }

        ui_graph_end();
    }

    if (state->show_inspector) inspector_panel_build(editor);
    ui_row_end();     // body
    ui_column_end();  // root

    if (state->inline_edit_active && !state->inline_edit_seen) {
        inline_edit_commit_and_clear(state);
    }

    const b8 add_just_opened = state->add_menu_requested;
    if (state->add_menu_requested) {
        state->add_menu_requested = false;
        ui_popup_open(ui_id_from_label("##sg_add_menu"));
        engine_request_redraw();
    }
    add_node_menu_build(state, add_just_opened);

    if (state->var_drop_requested) {
        state->var_drop_requested = false;
        ui_popup_open(ui_id_from_label("##sg_var_drop_menu"));
        engine_request_redraw();
    }
    var_drop_menu_build(state);
    if (editor_graph_arrange_ask(&state->is_asking_arrange, state->graph->reroute_count > 0)) {
        char* snap = snapshot_graph(state);
        char* snap_sc = snapshot_sidecar(state);
        yscript_graph_auto_layout(state->graph, true);
        commit_graph_change_ex(state, snap, snap_sc, "Auto Layout Script Graph", 0);
        if (snap) yfree(snap);
        if (snap_sc) yfree(snap_sc);
        state->needs_frame_all = true;
    }
}
//END Main Script Graph Panel Build

#endif  // YUI_YWMAA && YSCRIPT_GRAPH_ENABLED
