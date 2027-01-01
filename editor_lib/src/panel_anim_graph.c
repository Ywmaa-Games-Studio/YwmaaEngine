#include "panel_anim_graph.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <animation/yanim_graph_system.h>
#include <assets/asset_registry.h>
#include <core/engine.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <core/ystring.h>
#include <io/filesystem.h>
#include <scene/scene_animation.h>
#include <systems/asset_system.h>
#include <systems/resource_system.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_paint.h>
#include <ui/ui_widgets.h>

#include <stdio.h>
#include <string.h>

//START Constants & palette
#define GRAPH_NODE_WIDTH 196.0f
#define GRAPH_STATE_WIDTH 184.0f
#define GRAPH_SIDEBAR_LEFT_FRAC 0.22f
#define GRAPH_SIDEBAR_RIGHT_FRAC 0.26f

static f32 pose_node_width(const PANEL_ANIM_GRAPH_STATE* state) {
    const b8 is_touch = (state && state->pose_graph_ui.preset == UI_GRAPH_PRESET_TOUCH) ||
                        ((!state || state->pose_graph_ui.preset == UI_GRAPH_PRESET_AUTO) && editor_sizes()->control_height >= 44.0f);
    return is_touch ? 228.0f : GRAPH_NODE_WIDTH;
}

static E_EDITOR_GRAPH_NODE node_look(E_YANIM_NODE_TYPE type) {
    switch (type) {
        case YANIM_NODE_CLIP:          return EDITOR_GRAPH_NODE_CLIP;
        case YANIM_NODE_BLEND_1D:      return EDITOR_GRAPH_NODE_BLEND_1D;
        case YANIM_NODE_BLEND_2D:      return EDITOR_GRAPH_NODE_BLEND_2D;
        case YANIM_NODE_STATE_MACHINE: return EDITOR_GRAPH_NODE_STATE_MACHINE;
        case YANIM_NODE_LAYERED:       return EDITOR_GRAPH_NODE_LAYERED;
        case YANIM_NODE_ADDITIVE:      return EDITOR_GRAPH_NODE_ADDITIVE;
        case YANIM_NODE_SLOT:          return EDITOR_GRAPH_NODE_SLOT;
    }
    return EDITOR_GRAPH_NODE_CLIP;
}

static Color pose_wire_color(void) { return editor_graph_pin_color(EDITOR_GRAPH_PIN_POSE); }
static Color trans_color_normal(void)  { return ui_theme_get()->text_muted; }
static Color trans_color_sel(void) {
    const UI_THEME* theme = ui_theme_get();
    return theme->graph_node_selected.a > 0.0f ? theme->graph_node_selected : theme->accent;
}
static Color trans_color_active(void)  { return editor_graph_playing_color(); }

static const char* const param_type_labels[] = {"Float", "Bool", "Int", "Trigger"};
static const char* const blend2d_mode_labels[] = {"Directional", "Cartesian"};
static const char* const event_policy_labels[] = {"Leader", "All"};
static const char* const additive_space_labels[] = {"None", "Local", "Mesh"};
static const char* const additive_only_labels[] = {"Local", "Mesh"};
static const char* const ref_pose_labels[] = {"Rest", "Clip Start"};
static const char* const root_motion_labels[] = {"Off", "XZ + Yaw", "Full 3D"};
static const char* const dist_mode_labels[] = {"None", "Advance", "From Start", "To End", "Height"};
static const char* const trans_blend_labels[] = {"Dead Blend", "Crossfade"};
static const char* const cmp_op_labels[] = {"==", "!=", ">", ">=", "<", "<=", "Is True", "Is False", "Triggered"};
//END constants

//START Helpers & Undo
static void str_dup_replace(char** slot, const char* src) {
    if (*slot) string_free(*slot);
    *slot = src ? string_duplicate(src) : 0;
}

static void selection_clamp(PANEL_ANIM_GRAPH_STATE* state) {
    if (!state->doc) {
        state->selected_node = -1;
        state->selected_state = -1;
        state->selected_transition = -1;
        state->selected_mask = -1;
        state->in_sm_view = false;
        return;
    }
    if (state->selected_node >= (i32)state->doc->node_count) state->selected_node = -1;
    if (state->selected_mask >= (i32)state->doc->mask_count) state->selected_mask = state->doc->mask_count ? 0 : -1;
    if (state->in_sm_view) {
        if (state->active_sm_node >= state->doc->node_count || state->doc->nodes[state->active_sm_node].type != YANIM_NODE_STATE_MACHINE) {
            state->in_sm_view = false;
            state->selected_state = -1;
            state->selected_transition = -1;
        } else {
            const ANIM_DOC_NODE* sm = &state->doc->nodes[state->active_sm_node];
            if (state->selected_state >= (i32)sm->sm.state_count) state->selected_state = -1;
            if (state->selected_transition >= (i32)sm->sm.transition_count) state->selected_transition = -1;
        }
    }
}

static void sync_bufs_mark_dirty(PANEL_ANIM_GRAPH_STATE* state) {
    state->rename_synced_node = -999;
    state->rename_synced_state = -999;
    state->rename_synced_mask = -999;
    state->param_bufs_dirty = true;
}

static void refresh_dirty_and_validation(PANEL_ANIM_GRAPH_STATE* state) {
    if (!state->doc) {
        state->is_valid = false;
        state->status_msg[0] = 0;
        state->is_dirty = false;
        return;
    }
    state->is_valid = anim_graph_doc_validate(state->doc, state->status_msg, sizeof(state->status_msg));
    state->is_dirty = state->current_text && state->saved_text ? (strcmp(state->current_text, state->saved_text) != 0) : false;
}

typedef struct GRAPH_UNDO_STEP {
    char text[];
} GRAPH_UNDO_STEP;

static E_YUNDO_RESULT graph_undo_apply(YUNDO* undo, YUNDO_STEP* step, E_YUNDO_DIRECTION direction, void* user_data) {
    (void)direction;
    PANEL_ANIM_GRAPH_STATE* state = user_data;
    const GRAPH_UNDO_STEP* other = step->data;
    if (!state->current_text) return YUNDO_NOTHING;
    ANIM_GRAPH_DOC* next_doc = anim_graph_doc_parse(other->text, strlen(other->text), state->path[0] ? state->path : "anim_graph");
    if (!next_doc) return YUNDO_NOTHING;

    const u64 cur_len = strlen(state->current_text) + 1;
    const u64 step_size = sizeof(GRAPH_UNDO_STEP) + cur_len;
    GRAPH_UNDO_STEP* swap = yundo_allocate(undo, step_size);
    if (!swap) {
        anim_graph_doc_destroy(next_doc);
        return YUNDO_FAILED;
    }
    memcpy(swap->text, state->current_text, cur_len);
    str_dup_replace(&state->current_text, other->text);
    anim_graph_doc_destroy(state->doc);
    state->doc = next_doc;
    yundo_free(undo, step->data, step->size);
    *step = (YUNDO_STEP){.data = swap, .size = step_size};
    selection_clamp(state);
    sync_bufs_mark_dirty(state);
    refresh_dirty_and_validation(state);
    engine_request_redraw();
    return YUNDO_DONE;
}

static void undo_register(PANEL_ANIM_GRAPH_STATE* state) {
    if (!state->undo) state->undo = yundo_create(0);
    if (state->undo && !state->undo_type) {
        state->undo_type = yundo_type_register(state->undo, &(YUNDO_TYPE_DESC){.name = "anim_graph", .apply = graph_undo_apply, .user_data = state});
    }
}

static void push_undo_text(PANEL_ANIM_GRAPH_STATE* state, const char* before_text, const char* label, u64 join_key) {
    if (!state->undo || !state->undo_type || !before_text) return;
    const u64 len = strlen(before_text) + 1;
    if (join_key) yundo_group_begin_joined(state->undo, label, join_key);
    else yundo_group_begin(state->undo, label);
    if (!yundo_has(state->undo, state->undo_type, 1U)) {
        GRAPH_UNDO_STEP* st = yundo_push(state->undo, state->undo_type, 1U, 0, sizeof(GRAPH_UNDO_STEP) + len);
        if (st) memcpy(st->text, before_text, len);
    }
    yundo_group_end(state->undo);
}

static void commit_doc_change(PANEL_ANIM_GRAPH_STATE* state, const char* before_text, const char* label, u64 join_key) {
    if (!state->doc) return;
    anim_graph_doc_reroutes_update(state->doc);
    u64 len = 0;
    char* after = anim_graph_doc_write(state->doc, true, &len);
    if (!after) return;
    if (!before_text || strcmp(after, before_text) != 0) {
        if (before_text) push_undo_text(state, before_text, label, join_key);
        str_dup_replace(&state->current_text, after);
        refresh_dirty_and_validation(state);
        engine_request_redraw();
    }
    yfree(after);
}

static char* snapshot_doc(const PANEL_ANIM_GRAPH_STATE* state) {
    if (!state->doc) return 0;
    u64 len = 0;
    return anim_graph_doc_write(state->doc, true, &len);
}
//END Helpers & Undo

//START Lifecycle
void panel_anim_graph_init(PANEL_ANIM_GRAPH_STATE* state) {
    if (!state) return;
    yzero_memory(state, sizeof(*state));
    ui_graph_init(&state->pose_graph_ui);
    ui_graph_init(&state->sm_graph_ui);
    state->selected_node = -1;
    state->selected_state = -1;
    state->selected_transition = -1;
    state->selected_mask = -1;
    sync_bufs_mark_dirty(state);
}

void panel_anim_graph_reset(PANEL_ANIM_GRAPH_STATE* state) {
    if (!state) return;
    if (asset_handle_is_set(state->handle.asset)) anim_graph_release(state->handle);
    state->handle = (ANIM_GRAPH_HANDLE){0};
    anim_graph_doc_destroy(state->doc);
    state->doc = 0;
    str_dup_replace(&state->current_text, 0);
    str_dup_replace(&state->saved_text, 0);
    str_dup_replace(&state->drag_before_text, 0);
    if (state->undo) yundo_clear(state->undo);
    state->path[0] = 0;
    state->asset_id = ASSET_ID_NONE;
    state->is_dirty = false;
    state->is_valid = false;
    state->status_msg[0] = 0;
    state->in_sm_view = false;
    state->active_sm_node = 0;
    state->selected_node = -1;
    state->selected_state = -1;
    state->selected_transition = -1;
    state->selected_mask = -1;
    state->was_dragging_pose = false;
    state->was_dragging_sm = false;
    state->has_pending_drop = false;
    state->pending_drop_is_sm = false;
    ui_graph_init(&state->pose_graph_ui);
    ui_graph_init(&state->sm_graph_ui);
    sync_bufs_mark_dirty(state);
}

void panel_anim_graph_destroy(PANEL_ANIM_GRAPH_STATE* state) {
    if (!state) return;
    panel_anim_graph_reset(state);
    if (state->undo) {
        yundo_destroy(state->undo);
        state->undo = 0;
        state->undo_type = 0;
    }
}

void panel_anim_graph_code_unload(EDITOR* editor) {
    PANEL_ANIM_GRAPH_STATE* state = &editor->anim_graph;
    if (state->undo && state->undo_type) yundo_type_remove(state->undo, state->undo_type);
    state->undo_type = 0;
}

void panel_anim_graph_code_load(EDITOR* editor) {
    undo_register(&editor->anim_graph);
}
//END Lifecycle

//START Open, New, Save, Undo
b8 panel_anim_graph_open_path(EDITOR* editor, const char* path) {
    if (!editor || !path || !path[0]) return false;
    u64 size = 0;
    char* raw = filesystem_read_file(path, &size);
    if (!raw) {
        ui_toast(UI_TOAST_ERROR, "Couldn't read animation graph file.", 6.0f);
        return false;
    }
    char* text = yallocate_aligned(size + 1, 8, MEMORY_TAG_STRING);
    if (!text) {
        yfree(raw);
        return false;
    }
    if (size) memcpy(text, raw, size);
    text[size] = 0;
    yfree(raw);

    ANIM_GRAPH_DOC* doc = anim_graph_doc_parse(text, size, path);
    yfree(text);
    if (!doc) {
        ui_toast(UI_TOAST_ERROR, "Couldn't parse animation graph file.", 6.0f);
        return false;
    }

    PANEL_ANIM_GRAPH_STATE* state = &editor->anim_graph;
    panel_anim_graph_reset(state);
    undo_register(state);
    state->doc = doc;
    snprintf(state->path, sizeof(state->path), "%s", path);
    ASSET_INFO info;
    if (resource_system_registry() && asset_registry_find(resource_system_registry(), path, "", &info)) {
        state->asset_id = info.id;
    } else {
        state->asset_id = doc->id;
    }
    if (asset_id_is_valid(state->asset_id) && !asset_id_is_valid(doc->id)) doc->id = state->asset_id;
    state->handle = anim_graph_acquire(path);

    u64 canon_len = 0;
    char* canon = anim_graph_doc_write(doc, true, &canon_len);
    str_dup_replace(&state->current_text, canon ? canon : "");
    str_dup_replace(&state->saved_text, canon ? canon : "");
    if (canon) yfree(canon);

    if (state->undo) yundo_saved_set(state->undo);
    state->selected_mask = doc->mask_count ? 0 : -1;
    state->needs_frame_all = true;
    refresh_dirty_and_validation(state);
    sync_bufs_mark_dirty(state);
    if (editor->has_project || editor->edit.tree) ui_dock_show(&editor->dock, EDITOR_PANE_ANIM_GRAPH);
    engine_request_redraw();
    return true;
}

b8 panel_anim_graph_open_id(EDITOR* editor, ASSET_ID id) {
    ASSET_REGISTRY* reg = resource_system_registry();
    ASSET_INFO info;
    if (!editor || !reg || !asset_id_is_valid(id)) return false;
    if (!asset_registry_get(reg, id, &info) || info.type != ASSET_TYPE_ANIM_GRAPH || !info.path || !info.path[0]) return false;
    return panel_anim_graph_open_path(editor, info.path);
}

b8 panel_anim_graph_file_new(EDITOR* editor, const char* folder, char out_path[VFS_PATH_MAX]) {
    if (!editor || !folder || !folder[0]) return false;
    char target[VFS_PATH_MAX];
    for (u32 num = 1; num < 1000; ++num) {
        char name[64];
        if (num == 1) snprintf(name, sizeof(name), "new_anim_graph.y_anim_graph");
        else snprintf(name, sizeof(name), "new_anim_graph_%u.y_anim_graph", num);
        if (!editor_assets_path_join(folder, name, target)) return false;
        if (filesystem_exists(target)) continue;
        ANIM_GRAPH_DOC* doc = anim_graph_doc_create_default(asset_id_generate());
        if (!doc) return false;
        u64 len = 0;
        char* text = anim_graph_doc_write(doc, true, &len);
        anim_graph_doc_destroy(doc);
        if (!text) return false;
        const b8 ok = filesystem_write_file(target, text, len);
        yfree(text);
        if (!ok) {
            ui_toast(UI_TOAST_ERROR, "The animation graph can't be written there.", 8.0f);
            return false;
        }
        if (resource_system_registry()) asset_registry_scan(resource_system_registry(), false, 0);
        if (out_path) snprintf(out_path, VFS_PATH_MAX, "%s", target);
        return true;
    }
    return false;
}

b8 panel_anim_graph_save(EDITOR* editor) {
    if (!editor) return false;
    PANEL_ANIM_GRAPH_STATE* state = &editor->anim_graph;
    if (!state->doc || !state->path[0]) return false;
    u64 len = 0;
    char* text = anim_graph_doc_write(state->doc, true, &len);
    if (!text) return false;
    const b8 ok = filesystem_write_file(state->path, text, len);
    if (!ok) {
        yfree(text);
        ui_toast(UI_TOAST_ERROR, "Failed to save animation graph.", 6.0f);
        return false;
    }
    str_dup_replace(&state->current_text, text);
    str_dup_replace(&state->saved_text, text);
    yfree(text);
    if (state->undo) yundo_saved_set(state->undo);
    if (asset_handle_is_set(state->handle.asset)) asset_system_reload(state->handle.asset);
    refresh_dirty_and_validation(state);
    engine_request_redraw();
    return true;
}

b8 panel_anim_graph_undo(EDITOR* editor) {
    PANEL_ANIM_GRAPH_STATE* state = editor ? &editor->anim_graph : 0;
    return state && state->undo && yundo_undo(state->undo);
}

b8 panel_anim_graph_redo(EDITOR* editor) {
    PANEL_ANIM_GRAPH_STATE* state = editor ? &editor->anim_graph : 0;
    return state && state->undo && yundo_redo(state->undo);
}

b8 panel_anim_graph_is_unsaved(const EDITOR* editor) {
    return editor && editor->anim_graph.doc && editor->anim_graph.is_dirty;
}

b8 panel_anim_graph_wants_shortcuts(const EDITOR* editor) {
    return editor && editor->anim_graph.doc && editor->anim_graph.is_hovered;
}
//END Open, New, Save, Undo

//START Live Preview Helpers
static ENTITY_HANDLE preview_entity_get(const EDITOR* editor, const PANEL_ANIM_GRAPH_STATE* state, const YANIM_GRAPH** out_graph) {
    if (out_graph) *out_graph = 0;
    if (!editor->animation.scene || !entity_handle_is_valid(editor->animation.entity) || !editor->edit.tree) return ENTITY_HANDLE_INVALID;
    const ANIMATOR_COMP* animator = yworld_get(editor->edit.tree->world, editor->animation.entity, editor->edit.tree->animator);
    if (!animator || !asset_id_is_valid(animator->graph) || !asset_id_equal(animator->graph, state->asset_id)) return ENTITY_HANDLE_INVALID;
    if (out_graph) *out_graph = scene_animation_graph_get(editor->animation.scene, editor->animation.entity);
    return editor->animation.entity;
}

static u32 preview_clips_get(EDITOR* editor, ENTITY_HANDLE preview_ent, const char* const** out_names) {
    *out_names = 0;
    if (!entity_handle_is_valid(preview_ent) || !editor->edit.tree) return 0;
    const MESH_INSTANCE_COMP* mesh = yworld_get(editor->edit.tree->world, preview_ent, editor->edit.tree->mesh_instance);
    if (!mesh) return 0;
    return edit_clips(&editor->edit, mesh->mesh, out_names);
}

// Editable text field with an optional clip picker combo when a preview skeleton is active.
static b8 clip_field_build(EDITOR* editor, ENTITY_HANDLE preview_ent, const char* key, char buf[ANIM_DOC_NAME_MAX], const char* label_undo, PANEL_ANIM_GRAPH_STATE* state) {
    const char* const* clip_names = 0;
    const u32 clip_count = preview_clips_get(editor, preview_ent, &clip_names);
    b8 changed = false;
    char before_copy[1];
    before_copy[0] = 0;
    (void)before_copy;

    ui_push_id_str(key);
    UI_BOX* row = ui_row_begin("##clip_row");
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->layout.gap = editor_sizes()->gap_small;
    row->layout.cross_align = UI_ALIGN_CENTER;
    char* snap = snapshot_doc(state);
    const u32 res = ui_text_input("##clip_txt", buf, ANIM_DOC_NAME_MAX);
    if (ui_last_box()) ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
    if (res & UI_TEXT_INPUT_CHANGED) {
        commit_doc_change(state, snap, label_undo, (u64)(uintptr_t)buf);
        changed = true;
    }
    if (clip_count > 0) {
        i32 cur = -1;
        for (u32 i = 0; i < clip_count; ++i) {
            if (strcmp(clip_names[i], buf) == 0) { cur = (i32)i; break; }
        }
        if (ui_combo("##clip_pick", &cur, clip_names, clip_count) && cur >= 0) {
            snprintf(buf, ANIM_DOC_NAME_MAX, "%s", clip_names[cur]);
            commit_doc_change(state, snap, label_undo, 0);
            changed = true;
        }
        if (ui_last_box()) ui_last_box()->size[UI_AXIS_X] = UI_FIXED(editor_sizes()->control_height * 2.2f);
    }
    if (snap) yfree(snap);
    ui_row_end();
    ui_pop_id();
    return changed;
}

static b8 node_ref_combo(PANEL_ANIM_GRAPH_STATE* state, const char* key, char field[ANIM_DOC_NAME_MAX], const char* self_name, const char* label_undo) {
    const ANIM_GRAPH_DOC* doc = state->doc;
    const char* items[ANIM_DOC_MAX_NODES + 1];
    items[0] = "(None)";
    u32 count = 1;
    i32 cur = 0;
    for (u32 i = 0; i < doc->node_count; ++i) {
        if (self_name && strcmp(doc->nodes[i].name, self_name) == 0) continue;
        if (strcmp(doc->nodes[i].name, field) == 0) cur = (i32)count;
        items[count++] = doc->nodes[i].name;
    }
    if (ui_dropdown(key, &cur, items, count)) {
        char* snap = snapshot_doc(state);
        snprintf(field, ANIM_DOC_NAME_MAX, "%s", cur > 0 ? items[cur] : "");
        commit_doc_change(state, snap, label_undo, 0);
        if (snap) yfree(snap);
        return true;
    }
    return false;
}

static b8 param_ref_combo(PANEL_ANIM_GRAPH_STATE* state, const char* key, char field[ANIM_DOC_NAME_MAX], b8 float_only, const char* label_undo) {
    const ANIM_GRAPH_DOC* doc = state->doc;
    const char* items[ANIM_DOC_MAX_PARAMS + 1];
    items[0] = "(None)";
    u32 count = 1;
    i32 cur = 0;
    for (u32 i = 0; i < doc->param_count; ++i) {
        if (float_only && doc->params[i].type != YANIM_PARAM_FLOAT) continue;
        if (strcmp(doc->params[i].name, field) == 0) cur = (i32)count;
        items[count++] = doc->params[i].name;
    }
    if (ui_dropdown(key, &cur, items, count)) {
        char* snap = snapshot_doc(state);
        snprintf(field, ANIM_DOC_NAME_MAX, "%s", cur > 0 ? items[cur] : "");
        commit_doc_change(state, snap, label_undo, 0);
        if (snap) yfree(snap);
        return true;
    }
    return false;
}

static b8 mask_ref_combo(PANEL_ANIM_GRAPH_STATE* state, const char* key, char field[ANIM_DOC_NAME_MAX], const char* label_undo) {
    const ANIM_GRAPH_DOC* doc = state->doc;
    const char* items[ANIM_DOC_MAX_MASKS + 1];
    items[0] = "(Full Body)";
    u32 count = 1;
    i32 cur = 0;
    for (u32 i = 0; i < doc->mask_count; ++i) {
        if (strcmp(doc->masks[i].name, field) == 0) cur = (i32)count;
        items[count++] = doc->masks[i].name;
    }
    if (ui_dropdown(key, &cur, items, count)) {
        char* snap = snapshot_doc(state);
        snprintf(field, ANIM_DOC_NAME_MAX, "%s", cur > 0 ? items[cur] : "");
        commit_doc_change(state, snap, label_undo, 0);
        if (snap) yfree(snap);
        return true;
    }
    return false;
}
//END Live Preview Helpers

//START Empty State
static void empty_state_build(EDITOR* editor) {
    const UI_THEME* sizes = editor_sizes();
    UI_BOX* box = ui_scroll_begin("##ag_empty", 0.0f);
    box->size[UI_AXIS_X] = box->size[UI_AXIS_Y] = UI_GROW(1);
    UI_BOX* col = ui_column_begin("##ag_empty_col");
    col->size[UI_AXIS_X] = UI_GROW(1);
    col->layout.padding = UI_EDGES_ALL(sizes->padding * 2.0f);
    col->layout.gap = sizes->gap;

    ui_heading("Animation Graph");
    editor_muted(ui_paragraph("Open a .y_anim_graph file from the Asset Browser or choose one below."));

    if (editor->assets.can_change && ui_button(UI_ICON_PLUS " New Animation Graph")) {
        char created[VFS_PATH_MAX];
        if (panel_anim_graph_file_new(editor, "res://animations", created)) {
            panel_anim_graph_open_path(editor, created);
        }
    }

    ASSET_REGISTRY* reg = resource_system_registry();
    if (reg) {
        ui_separator("Project Animation Graphs");
        const u32 count = asset_registry_count(reg);
        u32 found = 0;
        for (u32 i = 0; i < count; ++i) {
            ASSET_INFO info;
            if (!asset_registry_at(reg, i, &info)) continue;
            if (info.type != ASSET_TYPE_ANIM_GRAPH || !info.path || !info.path[0] || (info.key && info.key[0])) continue;
            ++found;
            ui_push_id_u64(i);
            if (ui_button(info.path)) panel_anim_graph_open_path(editor, info.path);
            ui_pop_id();
        }
        if (!found) editor_muted(ui_label("No .y_anim_graph files in the project yet."));
    }
    ui_column_end();
    ui_scroll_end();
}
//END Empty State

//START Left Sidebar (Parameters / Masks / Graph)
static void left_params_build(EDITOR* editor, PANEL_ANIM_GRAPH_STATE* state, ENTITY_HANDLE preview_ent, const YANIM_GRAPH* live_graph) {
    ANIM_GRAPH_DOC* doc = state->doc;
    const UI_THEME* sizes = editor_sizes();

    if (state->param_bufs_dirty) {
        for (u32 i = 0; i < doc->param_count; ++i) snprintf(state->param_name_bufs[i], ANIM_DOC_NAME_MAX, "%s", doc->params[i].name);
        state->param_bufs_dirty = false;
    }

    UI_BOX* add_row = ui_row_begin("##ag_param_add");
    add_row->size[UI_AXIS_X] = UI_GROW(1);
    add_row->layout.gap = sizes->gap_small;
    static i32 new_param_type = 0;
    ui_dropdown("##new_ptype", &new_param_type, param_type_labels, 4);
    if (ui_last_box()) ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
    if (editor_icon_button("##add_param", UI_ICON_PLUS, "Add Parameter")) {
        char* snap = snapshot_doc(state);
        if (anim_graph_doc_param_add(doc, (E_YANIM_PARAM_TYPE)new_param_type, param_type_labels[new_param_type]) >= 0) {
            commit_doc_change(state, snap, "Add parameter", 0);
            sync_bufs_mark_dirty(state);
        }
        if (snap) yfree(snap);
    }
    ui_row_end();

    if (entity_handle_is_valid(preview_ent) && live_graph) {
        ui_separator("Live Preview Active");
    }

    i32 delete_idx = -1;
    for (u32 i = 0; i < doc->param_count; ++i) {
        ANIM_DOC_PARAM* p = &doc->params[i];
        ui_push_id_u64(i);
        UI_BOX* card = ui_column_begin("##pcard");
        card->size[UI_AXIS_X] = UI_GROW(1);
        card->layout.padding = UI_EDGES_ALL(sizes->gap_small);
        card->layout.gap = sizes->gap_small * 0.5f;
        card->style.background = editor_card_color();
        card->style.corner_radius = ui_theme_get()->corner_radius;

        UI_BOX* hdr = ui_row_begin("##phdr");
        hdr->size[UI_AXIS_X] = UI_GROW(1);
        hdr->layout.gap = sizes->gap_small * 0.5f;
        hdr->layout.cross_align = UI_ALIGN_CENTER;
        const u32 r = ui_text_input("##pname", state->param_name_bufs[i], ANIM_DOC_NAME_MAX);
        if (ui_last_box()) ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
        if (r & UI_TEXT_INPUT_SUBMITTED) {
            char* snap = snapshot_doc(state);
            if (anim_graph_doc_param_rename(doc, i, state->param_name_bufs[i])) {
                commit_doc_change(state, snap, "Rename parameter", 0);
            } else {
                snprintf(state->param_name_bufs[i], ANIM_DOC_NAME_MAX, "%s", p->name);
            }
            if (snap) yfree(snap);
        }
        if (editor_icon_button("##pdel", UI_ICON_TRASH_2, "Delete parameter")) delete_idx = (i32)i;
        ui_row_end();

        // Type + default/range
        editor_muted(ui_label(param_type_labels[p->type]));
        if (p->type == YANIM_PARAM_FLOAT) {
            UI_BOX* rng = ui_row_begin("##prng");
            rng->size[UI_AXIS_X] = UI_GROW(1);
            rng->layout.gap = sizes->gap_small * 0.5f;
            char* snap = snapshot_doc(state);
            b8 ch = false;
            ch |= ui_number_input("##pmin", &p->min, -1000.0f, 1000.0f, 0.1f);
            if (ui_last_box()) ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
            ch |= ui_number_input("##pmax", &p->max, -1000.0f, 1000.0f, 0.1f);
            if (ui_last_box()) ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
            if (ch) commit_doc_change(state, snap, "Edit parameter range", (u64)(uintptr_t)p);
            if (snap) yfree(snap);
            ui_row_end();
        } else if (p->type == YANIM_PARAM_BOOL) {
            char* snap = snapshot_doc(state);
            if (ui_checkbox("Default", &p->default_value.b)) commit_doc_change(state, snap, "Edit parameter default", 0);
            if (snap) yfree(snap);
        } else if (p->type == YANIM_PARAM_INT) {
            char* snap = snapshot_doc(state);
            if (ui_number_input_i32("##pdef_i", &p->default_value.i, -99999, 99999)) commit_doc_change(state, snap, "Edit parameter default", (u64)(uintptr_t)p);
            if (snap) yfree(snap);
        }

        // Live preview control when Animator.graph matches this asset
        if (entity_handle_is_valid(preview_ent) && live_graph) {
            if (p->type == YANIM_PARAM_FLOAT) {
                f32 v = scene_animation_float_get(editor->animation.scene, preview_ent, p->name);
                const b8 ch = (p->max > p->min) ? ui_slider("##live_f", &v, p->min, p->max) : ui_number_input("##live_f", &v, -1e6f, 1e6f, 0.05f);
                if (ch) {
                    scene_animation_float_set(editor->animation.scene, preview_ent, p->name, v);
                    engine_request_redraw();
                }
            } else if (p->type == YANIM_PARAM_BOOL) {
                b8 v = scene_animation_bool_get(editor->animation.scene, preview_ent, p->name);
                if (ui_checkbox("Live", &v)) {
                    scene_animation_bool_set(editor->animation.scene, preview_ent, p->name, v);
                    engine_request_redraw();
                }
            } else if (p->type == YANIM_PARAM_INT) {
                i32 v = scene_animation_int_get(editor->animation.scene, preview_ent, p->name);
                if (ui_number_input_i32("##live_i", &v, -99999, 99999)) {
                    scene_animation_int_set(editor->animation.scene, preview_ent, p->name, v);
                    engine_request_redraw();
                }
            } else if (p->type == YANIM_PARAM_TRIGGER) {
                if (ui_button("Fire Trigger")) {
                    scene_animation_trigger_set(editor->animation.scene, preview_ent, p->name);
                    engine_request_redraw();
                }
            }
        }
        ui_column_end();
        ui_pop_id();
    }
    if (delete_idx >= 0) {
        char* snap = snapshot_doc(state);
        anim_graph_doc_param_delete(doc, (u32)delete_idx);
        commit_doc_change(state, snap, "Delete parameter", 0);
        sync_bufs_mark_dirty(state);
        if (snap) yfree(snap);
    }
}

static void left_masks_build(PANEL_ANIM_GRAPH_STATE* state) {
    ANIM_GRAPH_DOC* doc = state->doc;
    const UI_THEME* sizes = editor_sizes();

    if (ui_button(UI_ICON_PLUS " Add Mask")) {
        char* snap = snapshot_doc(state);
        const i32 idx = anim_graph_doc_mask_add(doc, "UpperBody");
        if (idx >= 0) {
            state->selected_mask = idx;
            commit_doc_change(state, snap, "Add bone mask", 0);
            sync_bufs_mark_dirty(state);
        }
        if (snap) yfree(snap);
    }

    for (u32 i = 0; i < doc->mask_count; ++i) {
        ui_push_id_u64(i);
        UI_BOX* row = ui_row_begin("##mrow");
        row->size[UI_AXIS_X] = UI_GROW(1);
        row->layout.gap = sizes->gap_small * 0.5f;
        const b8 sel = state->selected_mask == (i32)i;
        if (ui_button_key("##msel", doc->masks[i].name)) state->selected_mask = (i32)i;
        if (ui_last_box()) {
            ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
            if (sel) ui_last_box()->style.background = ui_selected_background();
        }
        if (editor_icon_button("##mdel", UI_ICON_TRASH_2, "Delete mask")) {
            char* snap = snapshot_doc(state);
            anim_graph_doc_mask_delete(doc, i);
            commit_doc_change(state, snap, "Delete bone mask", 0);
            selection_clamp(state);
            sync_bufs_mark_dirty(state);
            if (snap) yfree(snap);
            ui_row_end();
            ui_pop_id();
            break;
        }
        ui_row_end();
        ui_pop_id();
    }

    if (state->selected_mask >= 0 && state->selected_mask < (i32)doc->mask_count) {
        ANIM_DOC_MASK* m = &doc->masks[state->selected_mask];
        if (state->rename_synced_mask != state->selected_mask) {
            snprintf(state->mask_name_buf, ANIM_DOC_NAME_MAX, "%s", m->name);
            state->rename_synced_mask = state->selected_mask;
        }
        ui_separator("Mask Rules");
        const u32 r = ui_text_input("##mname", state->mask_name_buf, ANIM_DOC_NAME_MAX);
        if (r & UI_TEXT_INPUT_SUBMITTED) {
            char* snap = snapshot_doc(state);
            if (anim_graph_doc_mask_rename(doc, (u32)state->selected_mask, state->mask_name_buf)) {
                commit_doc_change(state, snap, "Rename mask", 0);
            }
            if (snap) yfree(snap);
        }
        i32 del_rule = -1;
        for (u32 k = 0; k < m->rule_count; ++k) {
            ANIM_DOC_MASK_RULE* rl = &m->rules[k];
            ui_push_id_u64(1000U + k);
            UI_BOX* card = ui_column_begin("##rcard");
            card->size[UI_AXIS_X] = UI_GROW(1);
            card->layout.padding = UI_EDGES_ALL(sizes->gap_small * 0.5f);
            card->style.background = editor_card_color();
            card->style.corner_radius = ui_theme_get()->corner_radius;
            char* snap = snapshot_doc(state);
            UI_BOX* jrow = ui_row_begin("##jrow");
            jrow->size[UI_AXIS_X] = UI_GROW(1);
            jrow->layout.gap = sizes->gap_small * 0.5f;
            if (ui_text_input("##rjoint", rl->joint, ANIM_DOC_NAME_MAX) & UI_TEXT_INPUT_CHANGED) {
                commit_doc_change(state, snap, "Edit mask joint", (u64)(uintptr_t)rl);
            }
            if (ui_last_box()) ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
            if (editor_icon_button("##rdel", UI_ICON_X, "Remove rule")) del_rule = (i32)k;
            ui_row_end();
            b8 ch = false;
            ch |= ui_slider("##rw", &rl->weight, 0.0f, 1.0f);
            i32 fd = (i32)rl->fade_depth;
            if (ui_number_input_i32("##rfd", &fd, 0, 16)) { rl->fade_depth = (u8)fd; ch = true; }
            ch |= ui_checkbox("Children", &rl->include_children);
            if (ch) commit_doc_change(state, snap, "Edit mask rule", (u64)(uintptr_t)rl);
            if (snap) yfree(snap);
            ui_column_end();
            ui_pop_id();
        }
        if (del_rule >= 0) {
            char* snap = snapshot_doc(state);
            for (u32 k = (u32)del_rule + 1; k < m->rule_count; ++k) m->rules[k - 1] = m->rules[k];
            m->rule_count--;
            commit_doc_change(state, snap, "Remove mask rule", 0);
            if (snap) yfree(snap);
        }
        if (m->rule_count < ANIM_DOC_MAX_MASK_RULES && ui_button(UI_ICON_PLUS " Add Rule")) {
            char* snap = snapshot_doc(state);
            ANIM_DOC_MASK_RULE* rl = &m->rules[m->rule_count++];
            snprintf(rl->joint, ANIM_DOC_NAME_MAX, "spine");
            rl->weight = 1.0f;
            rl->fade_depth = 1;
            rl->include_children = true;
            commit_doc_change(state, snap, "Add mask rule", 0);
            if (snap) yfree(snap);
        }
    }
}

static void left_graph_build(EDITOR* editor, PANEL_ANIM_GRAPH_STATE* state) {
    ANIM_GRAPH_DOC* doc = state->doc;
    editor_muted(ui_label("Output Node"));
    node_ref_combo(state, "##g_out", doc->output_node, 0, "Set output node");

    editor_muted(ui_label("Root Motion"));
    i32 rm = (i32)doc->root_motion_mode;
    if (ui_dropdown("##g_rm", &rm, root_motion_labels, 3)) {
        char* snap = snapshot_doc(state);
        doc->root_motion_mode = (E_YANIM_ROOT_MOTION_MODE)rm;
        commit_doc_change(state, snap, "Set root motion", 0);
        if (snap) yfree(snap);
    }

    editor_muted(ui_label("Root Joint"));
    char* snap = snapshot_doc(state);
    if (ui_text_input("##g_rj", doc->root_joint, ANIM_DOC_NAME_MAX) & UI_TEXT_INPUT_CHANGED) {
        commit_doc_change(state, snap, "Set root joint", (u64)(uintptr_t)doc->root_joint);
    }
    if (snap) yfree(snap);

    ui_separator("Other Graphs");
    ASSET_REGISTRY* reg = resource_system_registry();
    if (reg) {
        const u32 count = asset_registry_count(reg);
        for (u32 i = 0; i < count; ++i) {
            ASSET_INFO info;
            if (!asset_registry_at(reg, i, &info)) continue;
            if (info.type != ASSET_TYPE_ANIM_GRAPH || !info.path || !info.path[0] || (info.key && info.key[0])) continue;
            ui_push_id_u64(5000U + i);
            if (ui_button(editor_assets_name(info.path))) {
                panel_anim_graph_open_path(editor, info.path);
                ui_pop_id();
                return;
            }
            ui_pop_id();
        }
    }
}

static void left_sidebar_build(EDITOR* editor, PANEL_ANIM_GRAPH_STATE* state, f32 width, ENTITY_HANDLE preview_ent, const YANIM_GRAPH* live_graph) {
    const UI_THEME* sizes = editor_sizes();
    UI_BOX* side = ui_column_begin("##ag_left");
    side->size[UI_AXIS_X] = UI_FIXED(width);
    side->size[UI_AXIS_Y] = UI_GROW(1);
    side->layout.gap = sizes->gap_small;
    side->layout.padding = UI_EDGES_ALL(sizes->gap_small);
    side->style.background = ui_theme_get()->panel_background;

    UI_BOX* tabs = ui_row_begin("##ag_ltabs");
    tabs->size[UI_AXIS_X] = UI_GROW(1);
    tabs->layout.gap = 2.0f;
    static const char* const tab_labels[3] = {"Params", "Masks", "Graph"};
    for (u32 t = 0; t < 3; ++t) {
        if (ui_button(tab_labels[t])) state->left_tab = t;
        if (ui_last_box()) {
            ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
            ui_last_box()->style.text_max_lines = 1;
            if (state->left_tab == t) ui_last_box()->style.background = ui_selected_background();
        }
    }
    ui_row_end();

    UI_BOX* scroll = ui_scroll_begin("##ag_lscroll", 0.0f);
    scroll->size[UI_AXIS_X] = scroll->size[UI_AXIS_Y] = UI_GROW(1);
    if (state->left_tab == 0) left_params_build(editor, state, preview_ent, live_graph);
    else if (state->left_tab == 1) left_masks_build(state);
    else left_graph_build(editor, state);
    ui_scroll_end();
    ui_column_end();
}
//END Left Sidebar

//START Blend Visualizers
static void blend1d_preview_build(EDITOR* editor, ENTITY_HANDLE preview_ent, const ANIM_DOC_NODE* n) {
    if (!n->blend1d.sample_count) return;
    f32 lo = n->blend1d.samples[0].x, hi = lo;
    for (u32 i = 1; i < n->blend1d.sample_count; ++i) {
        if (n->blend1d.samples[i].x < lo) lo = n->blend1d.samples[i].x;
        if (n->blend1d.samples[i].x > hi) hi = n->blend1d.samples[i].x;
    }
    if (hi - lo < 0.001f) { lo -= 0.5f; hi += 0.5f; }
    const f32 w = 220.0f, h = 44.0f;
    UI_PAINT_LIST* pl = ui_paint_list_begin(64);
    ui_paint_rect(pl, 0, 0, w, h, 4.0f, (Color){{{0.10f, 0.11f, 0.13f, 1.0f}}});
    ui_paint_line(pl, 12.0f, 22.0f, w - 12.0f, 22.0f, 2.0f, (Color){{{0.45f, 0.50f, 0.58f, 1.0f}}});
    for (u32 i = 0; i < n->blend1d.sample_count; ++i) {
        const f32 t = (n->blend1d.samples[i].x - lo) / (hi - lo);
        const f32 x = 12.0f + t * (w - 24.0f);
        ui_paint_circle(pl, x, 22.0f, 5.0f, (Color){{{0.30f, 0.72f, 0.85f, 1.0f}}});
    }
    if (entity_handle_is_valid(preview_ent) && n->blend1d.param[0]) {
        const f32 cur = scene_animation_float_get(editor->animation.scene, preview_ent, n->blend1d.param);
        f32 t = (cur - lo) / (hi - lo);
        if (t < 0.0f) t = 0.0f;
        if (t > 1.0f) t = 1.0f;
        const f32 x = 12.0f + t * (w - 24.0f);
        ui_paint_line(pl, x, 6.0f, x, h - 6.0f, 2.0f, (Color){{{0.96f, 0.62f, 0.18f, 1.0f}}});
    }
    ui_custom_canvas("##b1d_viz", "1D Blend Space", w, h, pl);
}

static void blend2d_preview_build(EDITOR* editor, ENTITY_HANDLE preview_ent, const ANIM_DOC_NODE* n) {
    if (!n->blend2d.sample_count) return;
    f32 min_x = -1.0f, max_x = 1.0f, min_y = -1.0f, max_y = 1.0f;
    for (u32 i = 0; i < n->blend2d.sample_count; ++i) {
        if (n->blend2d.samples[i].x < min_x) min_x = n->blend2d.samples[i].x;
        if (n->blend2d.samples[i].x > max_x) max_x = n->blend2d.samples[i].x;
        if (n->blend2d.samples[i].y < min_y) min_y = n->blend2d.samples[i].y;
        if (n->blend2d.samples[i].y > max_y) max_y = n->blend2d.samples[i].y;
    }
    const f32 sz = 160.0f;
    UI_PAINT_LIST* pl = ui_paint_list_begin(96);
    ui_paint_rect(pl, 0, 0, sz, sz, 4.0f, (Color){{{0.10f, 0.11f, 0.13f, 1.0f}}});
    const f32 rx = (max_x - min_x) > 0.001f ? (max_x - min_x) : 1.0f;
    const f32 ry = (max_y - min_y) > 0.001f ? (max_y - min_y) : 1.0f;
    const f32 ox = 12.0f + ((0.0f - min_x) / rx) * (sz - 24.0f);
    const f32 oy = sz - 12.0f - ((0.0f - min_y) / ry) * (sz - 24.0f);
    ui_paint_line(pl, 8.0f, oy, sz - 8.0f, oy, 1.0f, (Color){{{0.35f, 0.38f, 0.44f, 0.8f}}});
    ui_paint_line(pl, ox, 8.0f, ox, sz - 8.0f, 1.0f, (Color){{{0.35f, 0.38f, 0.44f, 0.8f}}});
    for (u32 i = 0; i < n->blend2d.sample_count; ++i) {
        const f32 px = 12.0f + ((n->blend2d.samples[i].x - min_x) / rx) * (sz - 24.0f);
        const f32 py = sz - 12.0f - ((n->blend2d.samples[i].y - min_y) / ry) * (sz - 24.0f);
        ui_paint_circle(pl, px, py, 5.0f, (Color){{{0.28f, 0.80f, 0.56f, 1.0f}}});
    }
    if (entity_handle_is_valid(preview_ent) && n->blend2d.param_x[0] && n->blend2d.param_y[0]) {
        const f32 cx = scene_animation_float_get(editor->animation.scene, preview_ent, n->blend2d.param_x);
        const f32 cy = scene_animation_float_get(editor->animation.scene, preview_ent, n->blend2d.param_y);
        f32 px = 12.0f + ((cx - min_x) / rx) * (sz - 24.0f);
        f32 py = sz - 12.0f - ((cy - min_y) / ry) * (sz - 24.0f);
        if (px < 6.0f) px = 6.0f;
        if (px > sz - 6.0f) px = sz - 6.0f;
        if (py < 6.0f) py = 6.0f;
        if (py > sz - 6.0f) py = sz - 6.0f;
        ui_paint_line(pl, px - 6.0f, py, px + 6.0f, py, 2.0f, (Color){{{0.96f, 0.62f, 0.18f, 1.0f}}});
        ui_paint_line(pl, px, py - 6.0f, px, py + 6.0f, 2.0f, (Color){{{0.96f, 0.62f, 0.18f, 1.0f}}});
    }
    ui_custom_canvas("##b2d_viz", "2D Blend Space", sz, sz, pl);
}
//END Blend Visualizers

//START Right Inspector Sidebar
static void inspector_pose_node_build(EDITOR* editor, PANEL_ANIM_GRAPH_STATE* state, u32 node_idx, ENTITY_HANDLE preview_ent) {
    ANIM_GRAPH_DOC* doc = state->doc;
    ANIM_DOC_NODE* n = &doc->nodes[node_idx];
    const UI_THEME* sizes = editor_sizes();

    if (state->rename_synced_node != (i32)node_idx) {
        snprintf(state->node_name_buf, ANIM_DOC_NAME_MAX, "%s", n->name);
        state->rename_synced_node = (i32)node_idx;
    }
    ui_heading(anim_graph_doc_node_type_label(n->type));
    editor_muted(ui_label("Name"));
    if (ui_text_input("##nname", state->node_name_buf, ANIM_DOC_NAME_MAX) & UI_TEXT_INPUT_SUBMITTED) {
        char* snap = snapshot_doc(state);
        if (anim_graph_doc_node_rename(doc, node_idx, state->node_name_buf)) commit_doc_change(state, snap, "Rename node", 0);
        else snprintf(state->node_name_buf, ANIM_DOC_NAME_MAX, "%s", n->name);
        if (snap) yfree(snap);
    }

    UI_BOX* act = ui_row_begin("##nact");
    act->size[UI_AXIS_X] = UI_GROW(1);
    act->layout.gap = sizes->gap_small;
    if (ui_button("Set Output")) {
        char* snap = snapshot_doc(state);
        snprintf(doc->output_node, ANIM_DOC_NAME_MAX, "%s", n->name);
        commit_doc_change(state, snap, "Set output node", 0);
        if (snap) yfree(snap);
    }
    if (editor_icon_button("##ndup", UI_ICON_COPY, "Duplicate node")) {
        char* snap = snapshot_doc(state);
        const i32 dup = anim_graph_doc_node_duplicate(doc, node_idx);
        if (dup >= 0) { state->selected_node = dup; commit_doc_change(state, snap, "Duplicate node", 0); sync_bufs_mark_dirty(state); }
        if (snap) yfree(snap);
    }
    if (editor_icon_button("##ndel", UI_ICON_TRASH_2, "Delete node")) {
        char* snap = snapshot_doc(state);
        anim_graph_doc_node_delete(doc, node_idx);
        commit_doc_change(state, snap, "Delete node", 0);
        selection_clamp(state);
        sync_bufs_mark_dirty(state);
        if (snap) yfree(snap);
        ui_row_end();
        return;
    }
    ui_row_end();

    ui_separator("Settings");
    switch (n->type) {
        case YANIM_NODE_CLIP: {
            editor_muted(ui_label("Clip"));
            clip_field_build(editor, preview_ent, "##nc_clip", n->clip.clip, "Edit clip", state);
            char* snap = snapshot_doc(state);
            b8 ch = ui_checkbox("Loop", &n->clip.loop);
            editor_muted(ui_label("Speed"));
            ch |= ui_number_input("##nc_spd", &n->clip.speed, -10.0f, 10.0f, 0.05f);
            if (ch) commit_doc_change(state, snap, "Edit clip node", (u64)(uintptr_t)n);
            if (snap) yfree(snap);
            editor_muted(ui_label("Speed Param"));
            param_ref_combo(state, "##nc_sp", n->clip.speed_param, true, "Set speed param");
            editor_muted(ui_label("Distance Match"));
            i32 dm = (i32)n->clip.distance_mode;
            if (ui_dropdown("##nc_dm", &dm, dist_mode_labels, 5)) {
                char* s2 = snapshot_doc(state);
                n->clip.distance_mode = (E_YANIM_DISTANCE_MATCH_MODE)dm;
                commit_doc_change(state, s2, "Set distance match", 0);
                if (s2) yfree(s2);
            }
            if (n->clip.distance_mode != YANIM_DIST_MATCH_NONE) {
                param_ref_combo(state, "##nc_dp", n->clip.distance_param, true, "Set distance param");
            }
            break;
        }
        case YANIM_NODE_BLEND_1D: {
            editor_muted(ui_label("Parameter"));
            param_ref_combo(state, "##b1_param", n->blend1d.param, true, "Set blend parameter");
            blend1d_preview_build(editor, preview_ent, n);
            ui_separator("Samples");
            i32 del_s = -1;
            for (u32 k = 0; k < n->blend1d.sample_count; ++k) {
                ANIM_DOC_BLEND1D_SAMPLE* s = &n->blend1d.samples[k];
                ui_push_id_u64(k);
                UI_BOX* card = ui_column_begin("##b1s");
                card->size[UI_AXIS_X] = UI_GROW(1);
                card->layout.padding = UI_EDGES_ALL(sizes->gap_small * 0.5f);
                card->style.background = editor_card_color();
                card->style.corner_radius = ui_theme_get()->corner_radius;
                char* snap = snapshot_doc(state);
                UI_BOX* top = ui_row_begin("##b1top");
                top->size[UI_AXIS_X] = UI_GROW(1);
                if (ui_number_input("##b1x", &s->x, -100.0f, 100.0f, 0.1f)) commit_doc_change(state, snap, "Edit sample X", (u64)(uintptr_t)s);
                if (ui_last_box()) ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
                if (editor_icon_button("##b1del", UI_ICON_X, "Remove sample")) del_s = (i32)k;
                ui_row_end();
                if (!s->node[0]) clip_field_build(editor, preview_ent, "##b1clip", s->clip, "Edit sample clip", state);
                else editor_muted(ui_label(s->node));
                if (snap) yfree(snap);
                ui_column_end();
                ui_pop_id();
            }
            if (del_s >= 0) {
                char* snap = snapshot_doc(state);
                for (u32 k = (u32)del_s + 1; k < n->blend1d.sample_count; ++k) n->blend1d.samples[k - 1] = n->blend1d.samples[k];
                n->blend1d.sample_count--;
                commit_doc_change(state, snap, "Remove blend sample", 0);
                if (snap) yfree(snap);
            }
            if (n->blend1d.sample_count < ANIM_DOC_MAX_SAMPLES && ui_button(UI_ICON_PLUS " Add Sample")) {
                char* snap = snapshot_doc(state);
                ANIM_DOC_BLEND1D_SAMPLE* s = &n->blend1d.samples[n->blend1d.sample_count++];
                yzero_memory(s, sizeof(*s));
                s->x = n->blend1d.sample_count > 1 ? n->blend1d.samples[n->blend1d.sample_count - 2].x + 1.0f : 0.0f;
                s->speed = 1.0f;
                commit_doc_change(state, snap, "Add blend sample", 0);
                if (snap) yfree(snap);
            }
            break;
        }
        case YANIM_NODE_BLEND_2D: {
            editor_muted(ui_label("Mode"));
            i32 md = (i32)n->blend2d.mode;
            if (ui_dropdown("##b2_mode", &md, blend2d_mode_labels, 2)) {
                char* snap = snapshot_doc(state);
                n->blend2d.mode = (E_YANIM_BLEND2D_MODE)md;
                commit_doc_change(state, snap, "Set blend 2D mode", 0);
                if (snap) yfree(snap);
            }
            editor_muted(ui_label("Param X"));
            param_ref_combo(state, "##b2_px", n->blend2d.param_x, true, "Set blend X param");
            editor_muted(ui_label("Param Y"));
            param_ref_combo(state, "##b2_py", n->blend2d.param_y, true, "Set blend Y param");
            blend2d_preview_build(editor, preview_ent, n);
            ui_separator("Samples");
            i32 del_s = -1;
            for (u32 k = 0; k < n->blend2d.sample_count; ++k) {
                ANIM_DOC_BLEND2D_SAMPLE* s = &n->blend2d.samples[k];
                ui_push_id_u64(k);
                UI_BOX* card = ui_column_begin("##b2s");
                card->size[UI_AXIS_X] = UI_GROW(1);
                card->layout.padding = UI_EDGES_ALL(sizes->gap_small * 0.5f);
                card->style.background = editor_card_color();
                card->style.corner_radius = ui_theme_get()->corner_radius;
                char* snap = snapshot_doc(state);
                UI_BOX* top = ui_row_begin("##b2top");
                top->size[UI_AXIS_X] = UI_GROW(1);
                b8 ch = ui_number_input("##b2x", &s->x, -100.0f, 100.0f, 0.1f);
                if (ui_last_box()) ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
                ch |= ui_number_input("##b2y", &s->y, -100.0f, 100.0f, 0.1f);
                if (ui_last_box()) ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
                if (ch) commit_doc_change(state, snap, "Edit sample pos", (u64)(uintptr_t)s);
                if (editor_icon_button("##b2del", UI_ICON_X, "Remove sample")) del_s = (i32)k;
                ui_row_end();
                if (!s->node[0]) clip_field_build(editor, preview_ent, "##b2clip", s->clip, "Edit sample clip", state);
                else editor_muted(ui_label(s->node));
                if (snap) yfree(snap);
                ui_column_end();
                ui_pop_id();
            }
            if (del_s >= 0) {
                char* snap = snapshot_doc(state);
                for (u32 k = (u32)del_s + 1; k < n->blend2d.sample_count; ++k) n->blend2d.samples[k - 1] = n->blend2d.samples[k];
                n->blend2d.sample_count--;
                commit_doc_change(state, snap, "Remove blend sample", 0);
                if (snap) yfree(snap);
            }
            if (n->blend2d.sample_count < ANIM_DOC_MAX_SAMPLES && ui_button(UI_ICON_PLUS " Add Sample")) {
                char* snap = snapshot_doc(state);
                ANIM_DOC_BLEND2D_SAMPLE* s = &n->blend2d.samples[n->blend2d.sample_count++];
                yzero_memory(s, sizeof(*s));
                s->speed = 1.0f;
                commit_doc_change(state, snap, "Add blend sample", 0);
                if (snap) yfree(snap);
            }
            break;
        }
        case YANIM_NODE_STATE_MACHINE: {
            if (ui_button(UI_ICON_GIT_BRANCH " Edit States")) {
                state->in_sm_view = true;
                state->active_sm_node = node_idx;
                state->selected_state = -1;
                state->selected_transition = -1;
                state->needs_frame_all = true;
            }
            if (n->sm.states && n->sm.state_count) {
                editor_muted(ui_label("Entry State"));
                const char* snames[ANIM_DOC_MAX_STATES];
                i32 cur = 0;
                for (u32 s = 0; s < n->sm.state_count; ++s) {
                    snames[s] = n->sm.states[s].name;
                    if (strcmp(n->sm.states[s].name, n->sm.entry_state) == 0) cur = (i32)s;
                }
                if (ui_dropdown("##sm_entry", &cur, snames, n->sm.state_count)) {
                    char* snap = snapshot_doc(state);
                    snprintf(n->sm.entry_state, ANIM_DOC_NAME_MAX, "%s", snames[cur]);
                    commit_doc_change(state, snap, "Set entry state", 0);
                    if (snap) yfree(snap);
                }
            }
            break;
        }
        case YANIM_NODE_LAYERED: {
            editor_muted(ui_label("Base"));
            node_ref_combo(state, "##ly_base", n->layered.base_node, n->name, "Set layer base");
            editor_muted(ui_label("Overlay"));
            node_ref_combo(state, "##ly_ov", n->layered.overlay_node, n->name, "Set layer overlay");
            editor_muted(ui_label("Mask"));
            mask_ref_combo(state, "##ly_mask", n->layered.mask, "Set layer mask");
            char* snap = snapshot_doc(state);
            if (ui_slider("##ly_w", &n->layered.weight, 0.0f, 1.0f)) commit_doc_change(state, snap, "Set layer weight", (u64)(uintptr_t)n);
            if (snap) yfree(snap);
            param_ref_combo(state, "##ly_wp", n->layered.weight_param, true, "Set weight param");
            i32 add_sp = (i32)n->layered.additive_space;
            if (ui_dropdown("##ly_add", &add_sp, additive_space_labels, 3)) {
                char* s2 = snapshot_doc(state);
                n->layered.additive_space = (E_YANIM_ADDITIVE_SPACE)add_sp;
                commit_doc_change(state, s2, "Set layer additive", 0);
                if (s2) yfree(s2);
            }
            i32 rp = (i32)n->layered.ref_pose;
            if (ui_dropdown("##ly_rp", &rp, ref_pose_labels, 2)) {
                char* s2 = snapshot_doc(state);
                n->layered.ref_pose = (E_YANIM_REF_POSE)rp;
                commit_doc_change(state, s2, "Set ref pose", 0);
                if (s2) yfree(s2);
            }
            break;
        }
        case YANIM_NODE_ADDITIVE: {
            editor_muted(ui_label("Base"));
            node_ref_combo(state, "##ad_base", n->additive.base_node, n->name, "Set additive base");
            editor_muted(ui_label("Additive"));
            node_ref_combo(state, "##ad_add", n->additive.additive_node, n->name, "Set additive pose");
            editor_muted(ui_label("Ref Clip"));
            clip_field_build(editor, preview_ent, "##ad_rc", n->additive.ref_clip, "Set ref clip", state);
            i32 sp = n->additive.space == YANIM_ADDITIVE_MESH ? 1 : 0;
            if (ui_dropdown("##ad_sp", &sp, additive_only_labels, 2)) {
                char* s2 = snapshot_doc(state);
                n->additive.space = sp == 1 ? YANIM_ADDITIVE_MESH : YANIM_ADDITIVE_LOCAL;
                commit_doc_change(state, s2, "Set additive space", 0);
                if (s2) yfree(s2);
            }
            char* snap = snapshot_doc(state);
            if (ui_slider("##ad_w", &n->additive.weight, 0.0f, 1.0f)) commit_doc_change(state, snap, "Set additive weight", (u64)(uintptr_t)n);
            if (snap) yfree(snap);
            param_ref_combo(state, "##ad_wp", n->additive.weight_param, true, "Set weight param");
            mask_ref_combo(state, "##ad_mask", n->additive.mask, "Set additive mask");
            break;
        }
        case YANIM_NODE_SLOT: {
            editor_muted(ui_label("Slot Name"));
            char* snap = snapshot_doc(state);
            if (ui_text_input("##sl_name", n->slot.slot_name, ANIM_DOC_NAME_MAX) & UI_TEXT_INPUT_CHANGED) {
                commit_doc_change(state, snap, "Edit slot name", (u64)(uintptr_t)n);
            }
            editor_muted(ui_label("Source"));
            node_ref_combo(state, "##sl_src", n->slot.source_node, n->name, "Set slot source");
            editor_muted(ui_label("Mask"));
            mask_ref_combo(state, "##sl_mask", n->slot.mask, "Set slot mask");
            editor_muted(ui_label("Blend In / Out"));
            b8 ch = ui_number_input("##sl_bi", &n->slot.blend_in, 0.0f, 5.0f, 0.02f);
            ch |= ui_number_input("##sl_bo", &n->slot.blend_out, 0.0f, 5.0f, 0.02f);
            if (ch) commit_doc_change(state, snap, "Edit slot blends", (u64)(uintptr_t)n);
            if (snap) yfree(snap);
            if (entity_handle_is_valid(preview_ent)) {
                const char* const* clip_names = 0;
                const u32 cc = preview_clips_get(editor, preview_ent, &clip_names);
                if (cc) {
                    static i32 sel_clip = 0;
                    if (sel_clip < 0 || (u32)sel_clip >= cc) sel_clip = 0;
                    ui_separator("Preview Slot");
                    ui_combo("##sl_pclip", &sel_clip, clip_names, cc);
                    if (ui_button(UI_ICON_PLAY " Play Slot")) {
                        scene_animation_slot_play(editor->animation.scene, preview_ent, n->slot.slot_name[0] ? n->slot.slot_name : n->name, clip_names[sel_clip], -1.0f, -1.0f, 1.0f);
                        engine_request_redraw();
                    }
                }
            }
            break;
        }
    }

    // Shared sync & event metadata
    ui_separator("Sync & Events");
    char* snap = snapshot_doc(state);
    editor_muted(ui_label("Sync Group"));
    if (ui_text_input("##sg", n->sync_group, ANIM_DOC_NAME_MAX) & UI_TEXT_INPUT_CHANGED) {
        commit_doc_change(state, snap, "Edit sync group", (u64)(uintptr_t)n->sync_group);
    }
    i32 evp = (i32)n->event_policy;
    if (ui_dropdown("##evp", &evp, event_policy_labels, 2)) {
        n->event_policy = (E_YANIM_EVENT_POLICY)evp;
        commit_doc_change(state, snap, "Set event policy", 0);
    }
    if (snap) yfree(snap);
    for (u32 k = 0; k < n->marker_count; ++k) {
        ui_push_id_u64(2000U + k);
        UI_BOX* mr = ui_row_begin("##mkrow");
        mr->size[UI_AXIS_X] = UI_GROW(1);
        ui_label(n->markers[k])->size[UI_AXIS_X] = UI_GROW(1);
        if (editor_icon_button("##mkdel", UI_ICON_X, "Remove marker")) {
            char* s2 = snapshot_doc(state);
            for (u32 j = k + 1; j < n->marker_count; ++j) memcpy(n->markers[j - 1], n->markers[j], ANIM_DOC_NAME_MAX);
            n->marker_count--;
            commit_doc_change(state, s2, "Remove sync marker", 0);
            if (s2) yfree(s2);
            ui_row_end();
            ui_pop_id();
            break;
        }
        ui_row_end();
        ui_pop_id();
    }
    if (n->marker_count < ANIM_DOC_MAX_MARKERS) {
        UI_BOX* ar = ui_row_begin("##mkadd");
        ar->size[UI_AXIS_X] = UI_GROW(1);
        ar->layout.gap = sizes->gap_small * 0.5f;
        ui_text_input("##mknew", state->new_marker_buf, ANIM_DOC_NAME_MAX);
        if (ui_last_box()) ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
        if (editor_icon_button("##mkbtn", UI_ICON_PLUS, "Add marker") && state->new_marker_buf[0]) {
            char* s2 = snapshot_doc(state);
            snprintf(n->markers[n->marker_count++], ANIM_DOC_NAME_MAX, "%s", state->new_marker_buf);
            state->new_marker_buf[0] = 0;
            commit_doc_change(state, s2, "Add sync marker", 0);
            if (s2) yfree(s2);
        }
        ui_row_end();
    }
}

static void inspector_state_build(EDITOR* editor, PANEL_ANIM_GRAPH_STATE* state, ANIM_DOC_NODE* sm, u32 st_idx, ENTITY_HANDLE preview_ent) {
    ANIM_DOC_STATE* st = &sm->sm.states[st_idx];
    if (state->rename_synced_state != (i32)st_idx) {
        snprintf(state->state_name_buf, ANIM_DOC_NAME_MAX, "%s", st->name);
        state->rename_synced_state = (i32)st_idx;
    }
    ui_heading("State");
    if (ui_text_input("##sname", state->state_name_buf, ANIM_DOC_NAME_MAX) & UI_TEXT_INPUT_SUBMITTED) {
        char* snap = snapshot_doc(state);
        if (anim_graph_doc_sm_state_rename(sm, st_idx, state->state_name_buf)) commit_doc_change(state, snap, "Rename state", 0);
        else snprintf(state->state_name_buf, ANIM_DOC_NAME_MAX, "%s", st->name);
        if (snap) yfree(snap);
    }

    UI_BOX* act = ui_row_begin("##sact");
    act->size[UI_AXIS_X] = UI_GROW(1);
    act->layout.gap = editor_sizes()->gap_small;
    if (ui_button("Set Entry")) {
        char* snap = snapshot_doc(state);
        snprintf(sm->sm.entry_state, ANIM_DOC_NAME_MAX, "%s", st->name);
        commit_doc_change(state, snap, "Set entry state", 0);
        if (snap) yfree(snap);
    }
    if (editor_icon_button("##sdel", UI_ICON_TRASH_2, "Delete state")) {
        char* snap = snapshot_doc(state);
        anim_graph_doc_sm_state_delete(sm, st_idx);
        commit_doc_change(state, snap, "Delete state", 0);
        selection_clamp(state);
        sync_bufs_mark_dirty(state);
        if (snap) yfree(snap);
        ui_row_end();
        return;
    }
    ui_row_end();

    editor_muted(ui_label("Pose Node (overrides clip)"));
    node_ref_combo(state, "##st_node", st->node, sm->name, "Set state node");
    if (!st->node[0]) {
        editor_muted(ui_label("Clip"));
        clip_field_build(editor, preview_ent, "##st_clip", st->clip, "Edit state clip", state);
    }
    char* snap = snapshot_doc(state);
    b8 ch = ui_checkbox("Loop", &st->loop);
    editor_muted(ui_label("Speed"));
    ch |= ui_number_input("##st_spd", &st->speed, -10.0f, 10.0f, 0.05f);
    editor_muted(ui_label("Sync Group"));
    ch |= (ui_text_input("##st_sg", st->sync_group, ANIM_DOC_NAME_MAX) & UI_TEXT_INPUT_CHANGED) != 0;
    if (ch) commit_doc_change(state, snap, "Edit state", (u64)(uintptr_t)st);
    if (snap) yfree(snap);

    i32 dm = (i32)st->distance_mode;
    editor_muted(ui_label("Distance Match"));
    if (ui_dropdown("##st_dm", &dm, dist_mode_labels, 5)) {
        char* s2 = snapshot_doc(state);
        st->distance_mode = (E_YANIM_DISTANCE_MATCH_MODE)dm;
        commit_doc_change(state, s2, "Set distance match", 0);
        if (s2) yfree(s2);
    }
    if (st->distance_mode != YANIM_DIST_MATCH_NONE) {
        param_ref_combo(state, "##st_dp", st->distance_param, true, "Set distance param");
    }

    ui_separator("Outgoing Transitions");
    for (u32 t = 0; sm->sm.transitions && t < sm->sm.transition_count; ++t) {
        const ANIM_DOC_TRANSITION* tr = &sm->sm.transitions[t];
        if (strcmp(tr->from_state, st->name) != 0 && strcmp(tr->from_state, "*") != 0) continue;
        char lbl[128];
        snprintf(lbl, sizeof(lbl), "%s -> %s", tr->from_state, tr->to_state);
        ui_push_id_u64(3000U + t);
        if (ui_button(lbl)) {
            state->selected_transition = (i32)t;
            state->selected_state = -1;
        }
        ui_pop_id();
    }
    if (sm->sm.state_count > 0 && ui_button(UI_ICON_PLUS " Add Transition")) {
        const char* to_name = sm->sm.states[(st_idx + 1) % sm->sm.state_count].name;
        char* s2 = snapshot_doc(state);
        const i32 ti = anim_graph_doc_sm_transition_add(sm, st->name, to_name);
        if (ti >= 0) {
            state->selected_transition = ti;
            state->selected_state = -1;
            commit_doc_change(state, s2, "Add transition", 0);
        }
        if (s2) yfree(s2);
    }
}

static void inspector_transition_build(PANEL_ANIM_GRAPH_STATE* state, ANIM_DOC_NODE* sm, u32 tr_idx) {
    ANIM_GRAPH_DOC* doc = state->doc;
    ANIM_DOC_TRANSITION* tr = &sm->sm.transitions[tr_idx];
    const UI_THEME* sizes = editor_sizes();

    ui_heading("Transition");
    const char* from_items[ANIM_DOC_MAX_STATES + 1];
    from_items[0] = "*";
    i32 from_cur = 0;
    for (u32 s = 0; s < sm->sm.state_count; ++s) {
        from_items[s + 1] = sm->sm.states[s].name;
        if (strcmp(sm->sm.states[s].name, tr->from_state) == 0) from_cur = (i32)(s + 1);
    }
    editor_muted(ui_label("From"));
    if (ui_dropdown("##tr_from", &from_cur, from_items, sm->sm.state_count + 1)) {
        char* snap = snapshot_doc(state);
        snprintf(tr->from_state, ANIM_DOC_NAME_MAX, "%s", from_items[from_cur]);
        commit_doc_change(state, snap, "Edit transition from", 0);
        if (snap) yfree(snap);
    }

    const char* to_items[ANIM_DOC_MAX_STATES];
    i32 to_cur = 0;
    for (u32 s = 0; s < sm->sm.state_count; ++s) {
        to_items[s] = sm->sm.states[s].name;
        if (strcmp(sm->sm.states[s].name, tr->to_state) == 0) to_cur = (i32)s;
    }
    editor_muted(ui_label("To"));
    if (sm->sm.state_count && ui_dropdown("##tr_to", &to_cur, to_items, sm->sm.state_count)) {
        char* snap = snapshot_doc(state);
        snprintf(tr->to_state, ANIM_DOC_NAME_MAX, "%s", to_items[to_cur]);
        commit_doc_change(state, snap, "Edit transition to", 0);
        if (snap) yfree(snap);
    }

    char* snap = snapshot_doc(state);
    b8 ch = false;
    editor_muted(ui_label("Duration (s)"));
    ch |= ui_number_input("##tr_dur", &tr->duration, 0.0f, 5.0f, 0.02f);
    i32 bm = (i32)tr->blend_mode;
    editor_muted(ui_label("Blend Mode"));
    if (ui_dropdown("##tr_bm", &bm, trans_blend_labels, 2)) { tr->blend_mode = (E_YANIM_TRANSITION_BLEND)bm; ch = true; }
    i32 prio = (i32)tr->priority;
    editor_muted(ui_label("Priority"));
    if (ui_number_input_i32("##tr_prio", &prio, -100, 100)) { tr->priority = (i16)prio; ch = true; }
    ch |= ui_checkbox("Has Exit Time", &tr->has_exit_time);
    if (tr->has_exit_time) ch |= ui_slider("##tr_exit", &tr->exit_time, 0.0f, 1.0f);
    ch |= ui_checkbox("Sync Phase", &tr->sync_phase);
    ch |= ui_checkbox("Can Self-Transition", &tr->can_transition_to_self);
    if (ch) commit_doc_change(state, snap, "Edit transition", (u64)(uintptr_t)tr);
    if (snap) yfree(snap);

    ui_separator("Conditions");
    i32 del_c = -1;
    for (u32 k = 0; k < tr->cond_count; ++k) {
        ANIM_DOC_COND* c = &tr->conds[k];
        ui_push_id_u64(4000U + k);
        UI_BOX* card = ui_column_begin("##ccard");
        card->size[UI_AXIS_X] = UI_GROW(1);
        card->layout.padding = UI_EDGES_ALL(sizes->gap_small * 0.5f);
        card->style.background = editor_card_color();
        card->style.corner_radius = ui_theme_get()->corner_radius;

        UI_BOX* top = ui_row_begin("##ctop");
        top->size[UI_AXIS_X] = UI_GROW(1);
        if (doc->param_count) {
            const char* pnames[ANIM_DOC_MAX_PARAMS];
            i32 pcur = 0;
            for (u32 p = 0; p < doc->param_count; ++p) {
                pnames[p] = doc->params[p].name;
                if (strcmp(doc->params[p].name, c->param) == 0) pcur = (i32)p;
            }
            if (ui_dropdown("##cparam", &pcur, pnames, doc->param_count)) {
                char* s2 = snapshot_doc(state);
                snprintf(c->param, ANIM_DOC_NAME_MAX, "%s", pnames[pcur]);
                commit_doc_change(state, s2, "Edit condition", 0);
                if (s2) yfree(s2);
            }
            if (ui_last_box()) ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
        }
        if (editor_icon_button("##cdel", UI_ICON_X, "Remove condition")) del_c = (i32)k;
        ui_row_end();

        char* s2 = snapshot_doc(state);
        i32 op = (i32)c->op;
        b8 cch = ui_dropdown("##cop", &op, cmp_op_labels, 9);
        if (cch) c->op = (E_YANIM_COMPARE_OP)op;
        const i32 pid = anim_graph_doc_param_find(doc, c->param);
        if (c->op != YANIM_CMP_TRIGGERED && c->op != YANIM_CMP_IS_TRUE && c->op != YANIM_CMP_IS_FALSE && pid >= 0) {
            if (doc->params[pid].type == YANIM_PARAM_FLOAT) cch |= ui_number_input("##cval_f", &c->value.f, -1000.0f, 1000.0f, 0.05f);
            else if (doc->params[pid].type == YANIM_PARAM_INT) cch |= ui_number_input_i32("##cval_i", &c->value.i, -99999, 99999);
            else if (doc->params[pid].type == YANIM_PARAM_BOOL) cch |= ui_checkbox("Value", &c->value.b);
        }
        if (cch) commit_doc_change(state, s2, "Edit condition", (u64)(uintptr_t)c);
        if (s2) yfree(s2);
        ui_column_end();
        ui_pop_id();
    }
    if (del_c >= 0) {
        char* s2 = snapshot_doc(state);
        for (u32 k = (u32)del_c + 1; k < tr->cond_count; ++k) tr->conds[k - 1] = tr->conds[k];
        tr->cond_count--;
        commit_doc_change(state, s2, "Remove condition", 0);
        if (s2) yfree(s2);
    }
    if (doc->param_count && tr->cond_count < ANIM_DOC_MAX_CONDS && ui_button(UI_ICON_PLUS " Add Condition")) {
        char* s2 = snapshot_doc(state);
        ANIM_DOC_COND* c = &tr->conds[tr->cond_count++];
        yzero_memory(c, sizeof(*c));
        snprintf(c->param, ANIM_DOC_NAME_MAX, "%s", doc->params[0].name);
        c->op = doc->params[0].type == YANIM_PARAM_TRIGGER ? YANIM_CMP_TRIGGERED :
                doc->params[0].type == YANIM_PARAM_BOOL ? YANIM_CMP_IS_TRUE : YANIM_CMP_GT;
        commit_doc_change(state, s2, "Add condition", 0);
        if (s2) yfree(s2);
    }

    ui_separator(0);
    if (ui_button(UI_ICON_TRASH_2 " Delete Transition")) {
        char* s2 = snapshot_doc(state);
        anim_graph_doc_sm_transition_delete(sm, tr_idx);
        commit_doc_change(state, s2, "Delete transition", 0);
        selection_clamp(state);
        if (s2) yfree(s2);
    }
}

static void right_sidebar_build(EDITOR* editor, PANEL_ANIM_GRAPH_STATE* state, f32 width, ENTITY_HANDLE preview_ent) {
    const UI_THEME* sizes = editor_sizes();
    UI_BOX* side = ui_column_begin("##ag_right");
    side->size[UI_AXIS_X] = UI_FIXED(width);
    side->size[UI_AXIS_Y] = UI_GROW(1);
    side->layout.padding = UI_EDGES_ALL(sizes->gap_small);
    side->style.background = ui_theme_get()->panel_background;

    UI_BOX* scroll = ui_scroll_begin("##ag_rscroll", 0.0f);
    scroll->size[UI_AXIS_X] = scroll->size[UI_AXIS_Y] = UI_GROW(1);
    if (state->in_sm_view && state->active_sm_node < state->doc->node_count) {
        ANIM_DOC_NODE* sm = &state->doc->nodes[state->active_sm_node];
        if (state->selected_transition >= 0 && sm->sm.transitions && state->selected_transition < (i32)sm->sm.transition_count) {
            inspector_transition_build(state, sm, (u32)state->selected_transition);
        } else if (state->selected_state >= 0 && sm->sm.states && state->selected_state < (i32)sm->sm.state_count) {
            inspector_state_build(editor, state, sm, (u32)state->selected_state, preview_ent);
        } else {
            ui_heading(sm->name);
            editor_muted(ui_paragraph("Select a state or transition, or drag from a Transition socket to an In socket to connect states."));
        }
    } else if (state->selected_node >= 0 && state->selected_node < (i32)state->doc->node_count) {
        inspector_pose_node_build(editor, state, (u32)state->selected_node, preview_ent);
    } else {
        editor_muted(ui_paragraph("Select a node to edit its settings, or right-click / press Shift+A to add one."));
    }
    ui_scroll_end();
    ui_column_end();
}
//END Right Inspector Sidebar

//START Pose Graph Canvas
// Whether the pose of a node goes to another one or to the output.
static b8 pose_node_is_used(const ANIM_GRAPH_DOC* doc, const ANIM_DOC_NODE* node) {
    if (strcmp(doc->output_node, node->name) == 0) return true;
    for (u32 i = 0; i < doc->node_count; ++i) {
        const u32 count = anim_graph_doc_input_count(&doc->nodes[i]);
        for (u32 s = 0; s < count; ++s) {
            if (strcmp(anim_graph_doc_input_target(&doc->nodes[i], s), node->name) == 0) return true;
        }
    }
    return false;
}

static void pose_graph_frame_all(PANEL_ANIM_GRAPH_STATE* state) {
    ANIM_GRAPH_DOC* doc = state->doc;
    const f32 nw = pose_node_width(state);
    f32 min_x = doc->output_pos.x, min_y = doc->output_pos.y;
    f32 max_x = doc->output_pos.x + nw, max_y = doc->output_pos.y + 120.0f;
    for (u32 i = 0; i < doc->node_count; ++i) {
        const Vector2 p = doc->nodes[i].pos;
        if (p.x < min_x) min_x = p.x;
        if (p.y < min_y) min_y = p.y;
        if (p.x + nw > max_x) max_x = p.x + nw;
        if (p.y + 140.0f > max_y) max_y = p.y + 140.0f;
    }
    ui_graph_show(&state->pose_graph_ui, (UI_RECT){min_x, min_y, max_x - min_x, max_y - min_y});
}

static void request_add_menu(PANEL_ANIM_GRAPH_STATE* state, Vector2 screen_pos, b8 at_pointer, Vector2 world_pos) {
    state->has_pending_drop = false;
    state->pending_drop_is_sm = false;
    state->add_menu_requested = true;
    state->add_on_wire = false;
    state->add_menu_pos = screen_pos;
    state->add_at_pointer = at_pointer;
    state->add_world_pos = world_pos;
    state->add_filter[0] = '\0';
    engine_request_redraw();
}

static b8 pointer_over_box(const UI_BOX* box) {
    if (!box || box->rect.w <= 0.0f || box->rect.h <= 0.0f) return false;
    const Vector2 lp = ui_box_local_pointer(box);
    return lp.x >= 0.0f && lp.y >= 0.0f && lp.x <= box->rect.w && lp.y <= box->rect.h;
}

static void request_add_menu_for_drop(PANEL_ANIM_GRAPH_STATE* state, const UI_GRAPH_LINK_DROP* drop_ev, b8 is_sm) {
    state->has_pending_drop = true;
    state->pending_drop_is_sm = is_sm;
    state->pending_drop = *drop_ev;
    state->add_menu_requested = true;
    state->add_menu_pos = drop_ev->drop_screen_pos;
    state->add_at_pointer = true;
    state->add_world_pos = drop_ev->drop_world_pos;
    state->add_filter[0] = '\0';
    engine_request_redraw();
}

typedef struct POSE_WIRES {
    UI_GRAPH_WIRE* wires;
    ANIM_DOC_REROUTE* links;  // of each wire, with a reroute's names and socket
    u32 count;
} POSE_WIRES;

// For this frame, and until reroutes or wires are added or removed.
static POSE_WIRES pose_wires_get(PANEL_ANIM_GRAPH_STATE* state) {
    ANIM_GRAPH_DOC* doc = state->doc;
    const UI_GRAPH_STATE* ui = &state->pose_graph_ui;
    const f32 nw = pose_node_width(state);
    u32 capacity = 1;
    for (u32 i = 0; i < doc->node_count; ++i) capacity += anim_graph_doc_input_count(&doc->nodes[i]);
    POSE_WIRES out = {.wires = ui_frame_allocate(capacity * sizeof(UI_GRAPH_WIRE)), .links = ui_frame_allocate(capacity * sizeof(ANIM_DOC_REROUTE))};
    UI_GRAPH_REROUTE* reroutes = doc->reroute_count ? ui_frame_allocate(doc->reroute_count * sizeof(UI_GRAPH_REROUTE)) : 0;
    if (!out.wires || !out.links) return (POSE_WIRES){0};
    u32 reroute_count = 0;
    for (u32 i = 0; i <= doc->node_count; ++i) {
        const ANIM_DOC_NODE* dst = i < doc->node_count ? &doc->nodes[i] : 0;  // after the nodes, the output
        const u32 input_count = dst ? anim_graph_doc_input_count(dst) : 1;
        for (u32 s = 0; s < input_count; ++s) {
            const i32 si = anim_graph_doc_node_find(doc, dst ? anim_graph_doc_input_target(dst, s) : doc->output_node);
            if (si < 0) continue;
            const ANIM_DOC_NODE* src = &doc->nodes[si];
            const Vector2 from = {{{src->pos.x + nw, ui_graph_socket_anchor_y(ui, src->pos.y, src->collapsed, 0)}}};
            const Vector2 to = dst ? (Vector2){{{dst->pos.x, ui_graph_socket_anchor_y(ui, dst->pos.y, dst->collapsed, 1 + s)}}}
                                   : (Vector2){{{doc->output_pos.x, ui_graph_socket_anchor_y(ui, doc->output_pos.y, false, 0)}}};
            ANIM_DOC_REROUTE* link = &out.links[out.count];
            *link = (ANIM_DOC_REROUTE){.to_socket = s, .selected = true};
            snprintf(link->from, sizeof(link->from), "%s", src->name);
            if (dst) snprintf(link->to, sizeof(link->to), "%s", dst->name);
            const u32 first = reroute_count;
            for (u32 r = 0; reroutes && r < doc->reroute_count && reroute_count < doc->reroute_count; ++r) {
                ANIM_DOC_REROUTE* reroute = &doc->reroutes[r];
                if (reroute->to_socket != s || strcmp(reroute->to, link->to) != 0 || strcmp(reroute->from, link->from) != 0) continue;
                reroutes[reroute_count++] = (UI_GRAPH_REROUTE){.position = &reroute->pos, .is_selected = &reroute->selected};
            }
            out.wires[out.count++] = (UI_GRAPH_WIRE){
                .from_node = (u32)si, .from_socket = 0, .from = from, .to = to, .thickness = 3.0f, .color = pose_wire_color(),
                .reroutes = reroutes ? reroutes + first : 0, .reroute_count = reroute_count - first};
        }
    }
    return out;
}

static void pose_select_none(PANEL_ANIM_GRAPH_STATE* state) {
    ANIM_GRAPH_DOC* doc = state->doc;
    for (u32 i = 0; i < doc->node_count; ++i) doc->nodes[i].selected = false;
    for (u32 i = 0; i < doc->reroute_count; ++i) doc->reroutes[i].selected = false;
    doc->output_selected = false;
    state->selected_node = -1;
    sync_bufs_mark_dirty(state);
}

static void pose_reroutes_add(PANEL_ANIM_GRAPH_STATE* state, const POSE_WIRES* wires, const UI_GRAPH_REROUTE_PLACE* places, u32 count) {
    if (!count) return;
    char* snap = snapshot_doc(state);
    pose_select_none(state);
    for (u32 i = 0; i < count; ++i) {
        ANIM_DOC_REROUTE reroute = wires->links[places[i].wire];
        reroute.pos = places[i].position;
        (void)anim_graph_doc_reroute_insert(state->doc, &reroute, places[i].index);
    }
    commit_doc_change(state, snap, "Add reroute", 0);
    if (snap) yfree(snap);
}

// Connects, and if the wire began at a reroute, it goes through the same ones up to there.
static b8 pose_connect(PANEL_ANIM_GRAPH_STATE* state, const UI_GRAPH_LINK* event) {
    ANIM_GRAPH_DOC* doc = state->doc;
    if (!anim_graph_doc_wire_connect(doc, event->from_node, event->to_node, event->to_socket)) return false;
    anim_graph_doc_reroutes_update(doc);
    if (event->is_through && event->from_node < doc->node_count) {
        const char* from = doc->nodes[event->from_node].name;
        ANIM_DOC_REROUTE added = {.to_socket = event->to_socket};
        snprintf(added.from, sizeof(added.from), "%s", from);
        if (event->to_node < doc->node_count) snprintf(added.to, sizeof(added.to), "%s", doc->nodes[event->to_node].name);
        ANIM_DOC_REROUTE last = {0};
        for (u32 i = 0; i < doc->reroute_count && !last.from[0]; ++i) {
            if (strcmp(doc->reroutes[i].from, from) == 0 && doc->reroutes[i].pos.x == event->through.x && doc->reroutes[i].pos.y == event->through.y) last = doc->reroutes[i];
        }
        Vector2 points[ANIM_DOC_MAX_REROUTES];
        u32 count = 0;
        for (u32 i = 0; i < doc->reroute_count && last.from[0]; ++i) {
            const ANIM_DOC_REROUTE* reroute = &doc->reroutes[i];
            if (strcmp(reroute->from, last.from) != 0 || strcmp(reroute->to, last.to) != 0 || reroute->to_socket != last.to_socket) continue;
            points[count++] = reroute->pos;
            if (reroute->pos.x == event->through.x && reroute->pos.y == event->through.y) break;
        }
        if (strcmp(last.to, added.to) == 0 && last.to_socket == added.to_socket) count = 0;  // the wire that it was
        for (u32 i = 0; i < count; ++i) {
            added.pos = points[i];
            (void)anim_graph_doc_reroute_insert(doc, &added, i);
        }
    }
    return true;
}

static void pose_canvas_build(EDITOR* editor, PANEL_ANIM_GRAPH_STATE* state, ENTITY_HANDLE preview_ent) {
    ANIM_GRAPH_DOC* doc = state->doc;
    UI_GRAPH_STATE* ui = &state->pose_graph_ui;
    const f32 nw = pose_node_width(state);
    UI_BOX* graph = ui_graph_begin("##ag_pose_canvas", ui, 0.0f, 0.0f);
    if (!graph) return;
    if (editor_graph_show_all_poll(graph, &state->needs_frame_all, &state->frame_all_size)) pose_graph_frame_all(state);

    // Keyboard shortcuts (A, G/X/Y, Shift+A, Shift+D, X/Del, F, Home) and box select.
    UI_GRAPH_NODE gnodes[ANIM_DOC_MAX_NODES + 1 + ANIM_DOC_MAX_REROUTES];
    for (u32 i = 0; i < doc->node_count; ++i) {
        gnodes[i] = (UI_GRAPH_NODE){.position = &doc->nodes[i].pos, .size = {{{nw, 110.0f}}}, .is_selected = &doc->nodes[i].selected};
    }
    gnodes[doc->node_count] = (UI_GRAPH_NODE){.position = &doc->output_pos, .size = {{{nw, 80.0f}}}, .is_selected = &doc->output_selected};
    for (u32 i = 0; i < doc->reroute_count; ++i) gnodes[doc->node_count + 1 + i] = (UI_GRAPH_NODE){.position = &doc->reroutes[i].pos, .is_selected = &doc->reroutes[i].selected};
    const E_UI_GRAPH_KEY gkey = ui_graph_keys(ui, graph, gnodes, doc->node_count + 1 + doc->reroute_count);
    Vector2 ctx_pt = {0}, ctx_world = {0};
    if (gkey == UI_GRAPH_KEY_ADD || (pointer_over_box(graph) && editor_pane_key_pressed(editor) == PANE_KEY_ADD)) {
        Vector2 screen_ptr = ui_box_local_pointer(graph);
        screen_ptr.x += graph->rect.x;
        screen_ptr.y += graph->rect.y;
        request_add_menu(state, screen_ptr, true, ui_graph_pointer_world(ui));
    } else if (ui_graph_context_menu_poll(ui, &ctx_pt, &ctx_world)) {
        request_add_menu(state, ctx_pt, true, ctx_world);
        const POSE_WIRES pose_wires = pose_wires_get(state);
        state->add_on_wire = ui_graph_wire_find(ui, pose_wires.wires, pose_wires.count, ctx_world, 0);
    } else if (gkey == UI_GRAPH_KEY_SELECTED) {
        state->selected_node = -1;
        for (u32 i = 0; i < doc->node_count; ++i) {
            if (doc->nodes[i].selected) {
                state->selected_node = (i32)i;
                break;
            }
        }
        sync_bufs_mark_dirty(state);
    } else if (gkey == UI_GRAPH_KEY_MOVED) {
        commit_doc_change(state, state->current_text, "Move nodes", 0);
    } else if (gkey == UI_GRAPH_KEY_DUPLICATE && state->selected_node >= 0) {
        char* snap = snapshot_doc(state);
        const i32 dup = anim_graph_doc_node_duplicate(doc, (u32)state->selected_node);
        if (dup >= 0) {
            state->selected_node = dup;
            commit_doc_change(state, snap, "Duplicate node", 0);
            sync_bufs_mark_dirty(state);
            ui_graph_move_begin(ui);
        }
        if (snap) yfree(snap);
    } else if (gkey == UI_GRAPH_KEY_DELETE) {
        char* snap = snapshot_doc(state);
        const b8 deletes_reroutes = anim_graph_doc_reroutes_remove(doc, true);
        b8 deletes_nodes = false;
        for (i32 i = (i32)doc->node_count - 1; i >= 0; --i) {
            if (doc->nodes[i].selected) {
                anim_graph_doc_node_delete(doc, (u32)i);
                deletes_nodes = true;
            }
        }
        if (deletes_nodes || deletes_reroutes) {
            commit_doc_change(state, snap, deletes_nodes ? "Delete node" : "Delete reroute", 0);
            selection_clamp(state);
            sync_bufs_mark_dirty(state);
        }
        if (snap) yfree(snap);
    }

    // Track header drag start/end for undo
    if (ui->dragging_node && !state->was_dragging_pose) {
        if (state->drag_before_text) string_free(state->drag_before_text);
        state->drag_before_text = snapshot_doc(state);
    } else if (!ui->dragging_node && state->was_dragging_pose) {
        if (state->drag_before_text) {
            commit_doc_change(state, state->drag_before_text, "Move node", 0);
            string_free(state->drag_before_text);
            state->drag_before_text = 0;
        }
    }
    state->was_dragging_pose = ui->dragging_node;

    POSE_WIRES pose_wires = pose_wires_get(state);
    UI_GRAPH_REROUTE_PLACE places[64];
    const u32 place_count = ui_graph_reroutes_poll(ui, graph, pose_wires.wires, pose_wires.count, places, 64);
    if (place_count) {
        pose_reroutes_add(state, &pose_wires, places, place_count);
        pose_wires = pose_wires_get(state);
    }

    // Background grid + wires layer
    UI_PAINT_LIST* wires = ui_paint_list_begin(1024);
    ui_graph_draw_grid(wires, ui, ui->viewport_rect);
    ui_graph_draw_watermark(wires, ui, "ANIMATION");
    ui_graph_wires_draw(wires, ui, pose_wires.wires, pose_wires.count);
    ui_graph_link_draw_preview(wires, ui);
    ui_graph_draw_selection_box(wires, ui);
    UI_BOX* wire_layer = ui_custom_canvas("##ag_pwires", "Animation Graph Wires", 0.0f, 0.0f, wires);
    if (wire_layer) {
        wire_layer->flags = UI_BOX_FLAG_FLOATING;
        wire_layer->layout.float_offset = (Vector2){{{0.0f, 0.0f}}};
        wire_layer->size[UI_AXIS_X] = wire_layer->size[UI_AXIS_Y] = UI_GROW(1);
        wire_layer->style.background = (Color){{{0, 0, 0, 0}}};
        wire_layer->style.border_width = 0.0f;
    }

    // Pose DAG nodes
    i32 enter_sm = -1;
    for (u32 i = 0; i < doc->node_count; ++i) {
        ANIM_DOC_NODE* n = &doc->nodes[i];
        char title[96];
        snprintf(title, sizeof(title), "%s", n->name);
        b8 is_playing = false;
        yname live_st = YNAME_NONE;
        if (n->type == YANIM_NODE_STATE_MACHINE && entity_handle_is_valid(preview_ent)) {
            live_st = scene_animation_graph_state_get(editor->animation.scene, preview_ent, n->name);
            is_playing = live_st != YNAME_NONE;
        }
        b8 clicked = false;
        const UI_GRAPH_NODE_DESC desc = {
            .id = i, .title = title, .icon = editor_graph_node_icon(node_look(n->type)), .color = editor_graph_node_color(node_look(n->type)),
            .status_icon = is_playing ? UI_ICON_CIRCLE_PLAY : 0, .status_color = editor_graph_playing_color(), .outline = is_playing ? editor_graph_playing_color() : (Color){0},
            .position = &n->pos, .width = nw, .is_collapsed = &n->collapsed, .is_selected = n->selected, .is_active = state->selected_node == (i32)i};
        if (!ui_graph_node_begin_ex(ui, &desc, &clicked)) continue;
        if (clicked) {
            UI_CONTEXT* ui_ctx = ui_context_get_current();
            const b8 shift_held = ui_ctx && (ui_ctx->input.modifiers & UI_MODIFIER_SHIFT) != 0;
            if (shift_held) {
                n->selected = !n->selected;
                if (n->selected) state->selected_node = (i32)i;
                else if (state->selected_node == (i32)i) {
                    state->selected_node = -1;
                    for (u32 k = 0; k < doc->node_count; ++k) {
                        if (doc->nodes[k].selected) { state->selected_node = (i32)k; break; }
                    }
                }
            } else {
                pose_select_none(state);
                n->selected = true;
                state->selected_node = (i32)i;
            }
        }
        // Output pose socket (row 0)
        ui_graph_socket(ui, i, 0, true, UI_SOCKET_POSE, pose_wire_color(), "Pose", pose_node_is_used(doc, n), 0);

        // Input sockets (row 1+)
        const u32 ic = anim_graph_doc_input_count(n);
        for (u32 s = 0; s < ic; ++s) {
            char slbl[64];
            if (n->type == YANIM_NODE_LAYERED) snprintf(slbl, sizeof(slbl), "%s", s == 0 ? "Base" : "Overlay");
            else if (n->type == YANIM_NODE_ADDITIVE) snprintf(slbl, sizeof(slbl), "%s", s == 0 ? "Base" : "Additive");
            else if (n->type == YANIM_NODE_SLOT) snprintf(slbl, sizeof(slbl), "Source");
            else if (n->type == YANIM_NODE_BLEND_1D) snprintf(slbl, sizeof(slbl), "x=%.2g", (f64)n->blend1d.samples[s].x);
            else if (n->type == YANIM_NODE_BLEND_2D) snprintf(slbl, sizeof(slbl), "(%.2g,%.2g)", (f64)n->blend2d.samples[s].x, (f64)n->blend2d.samples[s].y);
            else snprintf(slbl, sizeof(slbl), "%s", n->sm.states[s].name);
            const b8 linked = anim_graph_doc_input_target(n, s)[0] != 0;
            ui_graph_socket(ui, i, s, false, UI_SOCKET_POSE, pose_wire_color(), slbl, linked, 0);
        }

        if (!n->collapsed && n->type == YANIM_NODE_STATE_MACHINE) {
            if (live_st != YNAME_NONE) {
                char stlbl[96];
                snprintf(stlbl, sizeof(stlbl), "Active: %s", yname_string(live_st));
                editor_muted(ui_label(stlbl));
                editor_graph_text_style(ui->zoom, ui_graph_preset_resolve(ui) == UI_GRAPH_PRESET_TOUCH);
            }
            if (ui_button("Edit States")) enter_sm = (i32)i;
            if (ui_last_box()) {
                ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
                ui_last_box()->style.text_max_lines = 1;
                editor_graph_text_style(ui->zoom, ui_graph_preset_resolve(ui) == UI_GRAPH_PRESET_TOUCH);
            }
        } else if (!n->collapsed && n->type == YANIM_NODE_CLIP && n->clip.clip[0]) {
            editor_muted(ui_label(n->clip.clip));
            editor_graph_text_style(ui->zoom, ui_graph_preset_resolve(ui) == UI_GRAPH_PRESET_TOUCH);
        }
        ui_graph_node_end();
    }

    // Virtual Output Pose sink node
    {
        b8 clicked = false;
        const UI_GRAPH_NODE_DESC desc = {
            .id = ANIM_DOC_OUTPUT_NODE_ID, .title = "Output Pose", .icon = editor_graph_node_icon(EDITOR_GRAPH_NODE_OUTPUT), .color = editor_graph_node_color(EDITOR_GRAPH_NODE_OUTPUT),
            .position = &doc->output_pos, .width = nw, .is_selected = doc->output_selected, .is_active = state->selected_node < 0};
        if (ui_graph_node_begin_ex(ui, &desc, &clicked)) {
            if (clicked) {
                pose_select_none(state);
                doc->output_selected = true;
                state->selected_node = -1;
            }
            ui_graph_socket(ui, ANIM_DOC_OUTPUT_NODE_ID, 0, false, UI_SOCKET_POSE, pose_wire_color(), "Final Pose", doc->output_node[0] != 0, 0);
            ui_graph_node_end();
        }
    }

    pose_wires = pose_wires_get(state);
    if (ui_graph_reroutes_build(ui, pose_wires.wires, pose_wires.count)) {
        for (u32 i = 0; i < doc->node_count; ++i) doc->nodes[i].selected = false;
        doc->output_selected = false;
        state->selected_node = -1;
        sync_bufs_mark_dirty(state);
    }

    if (enter_sm >= 0) {
        state->in_sm_view = true;
        state->active_sm_node = (u32)enter_sm;
        state->selected_state = -1;
        state->selected_transition = -1;
        state->needs_frame_all = true;
    }

    // Process wire events
    UI_GRAPH_LINK ev;
    while (ui_graph_link_poll(ui, &ev)) {
        char* snap = snapshot_doc(state);
        if (ev.disconnected) {
            if (anim_graph_doc_wire_disconnect(doc, ev.to_node, ev.to_socket)) {
                commit_doc_change(state, snap, "Disconnect wire", 0);
            }
        } else {
            if (pose_connect(state, &ev)) {
                commit_doc_change(state, snap, "Connect wire", 0);
            }
        }
        if (snap) yfree(snap);
    }

    // Dragging a wire onto empty canvas opens the Add menu and auto-wires the new node.
    UI_GRAPH_LINK_DROP drop_ev;
    while (ui_graph_link_drop_poll(ui, &drop_ev)) {
        request_add_menu_for_drop(state, &drop_ev, false);
    }

    ui_graph_end();
}
//END Pose Graph Canvas

//START State Machine Canvas
static void sm_graph_frame_all(PANEL_ANIM_GRAPH_STATE* state, const ANIM_DOC_NODE* sm) {
    f32 min_x = sm->sm.any_state_pos.x, min_y = sm->sm.any_state_pos.y;
    f32 max_x = min_x + GRAPH_STATE_WIDTH, max_y = min_y + 100.0f;
    for (u32 i = 0; sm->sm.states && i < sm->sm.state_count; ++i) {
        const Vector2 p = sm->sm.states[i].pos;
        if (p.x < min_x) min_x = p.x;
        if (p.y < min_y) min_y = p.y;
        if (p.x + GRAPH_STATE_WIDTH > max_x) max_x = p.x + GRAPH_STATE_WIDTH;
        if (p.y + 120.0f > max_y) max_y = p.y + 120.0f;
    }
    ui_graph_show(&state->sm_graph_ui, (UI_RECT){min_x, min_y, max_x - min_x, max_y - min_y});
}

static void sm_canvas_build(EDITOR* editor, PANEL_ANIM_GRAPH_STATE* state, ENTITY_HANDLE preview_ent) {
    ANIM_DOC_NODE* sm = &state->doc->nodes[state->active_sm_node];
    UI_GRAPH_STATE* ui = &state->sm_graph_ui;
    UI_BOX* graph = ui_graph_begin("##ag_sm_canvas", ui, 0.0f, 0.0f);
    if (!graph) return;
    if (editor_graph_show_all_poll(graph, &state->needs_frame_all, &state->frame_all_size)) sm_graph_frame_all(state, sm);

    // Keyboard shortcuts (A, G/X/Y, Shift+A, X/Del, F, Home) and right-click add
    const u32 sc = sm->sm.states ? sm->sm.state_count : 0;
    UI_GRAPH_NODE gnodes[ANIM_DOC_MAX_STATES + 1];
    b8 any_sel = false;
    for (u32 i = 0; i < sc; ++i) {
        gnodes[i] = (UI_GRAPH_NODE){.position = &sm->sm.states[i].pos, .size = {{{GRAPH_STATE_WIDTH, 100.0f}}}, .is_selected = &sm->sm.states[i].selected};
    }
    gnodes[sc] = (UI_GRAPH_NODE){.position = &sm->sm.any_state_pos, .size = {{{GRAPH_STATE_WIDTH, 80.0f}}}, .is_selected = &any_sel};
    const E_UI_GRAPH_KEY gkey = ui_graph_keys(ui, graph, gnodes, sc + 1);
    Vector2 ctx_pt = {0}, ctx_world = {0};
    if (gkey == UI_GRAPH_KEY_ADD || (pointer_over_box(graph) && editor_pane_key_pressed(editor) == PANE_KEY_ADD)) {
        Vector2 screen_ptr = ui_box_local_pointer(graph);
        screen_ptr.x += graph->rect.x;
        screen_ptr.y += graph->rect.y;
        request_add_menu(state, screen_ptr, true, ui_graph_pointer_world(ui));
    } else if (ui_graph_context_menu_poll(ui, &ctx_pt, &ctx_world)) {
        request_add_menu(state, ctx_pt, true, ctx_world);
    } else if (gkey == UI_GRAPH_KEY_SELECTED) {
        state->selected_state = -1;
        for (u32 i = 0; i < sc; ++i) {
            if (sm->sm.states[i].selected) {
                state->selected_state = (i32)i;
                break;
            }
        }
        state->selected_transition = -1;
        sync_bufs_mark_dirty(state);
    } else if (ui_box_signal(graph).clicked && !ui->panning && state->selected_transition >= 0) {
        state->selected_transition = -1;
    } else if (gkey == UI_GRAPH_KEY_MOVED) {
        commit_doc_change(state, state->current_text, "Move states", 0);
    } else if (gkey == UI_GRAPH_KEY_DELETE && sm->sm.states) {
        char* snap = snapshot_doc(state);
        b8 deleted = false;
        for (i32 i = (i32)sm->sm.state_count - 1; i >= 0; --i) {
            if (sm->sm.states[i].selected) {
                anim_graph_doc_sm_state_delete(sm, (u32)i);
                deleted = true;
            }
        }
        if (deleted) {
            commit_doc_change(state, snap, "Delete state", 0);
            selection_clamp(state);
            sync_bufs_mark_dirty(state);
        }
        if (snap) yfree(snap);
    }

    // Track drags for undo
    if (ui->dragging_node && !state->was_dragging_sm) {
        if (state->drag_before_text) string_free(state->drag_before_text);
        state->drag_before_text = snapshot_doc(state);
    } else if (!ui->dragging_node && state->was_dragging_sm) {
        if (state->drag_before_text) {
            commit_doc_change(state, state->drag_before_text, "Move state", 0);
            string_free(state->drag_before_text);
            state->drag_before_text = 0;
        }
    }
    state->was_dragging_sm = ui->dragging_node;

    // Live active state name
    const yname live_st = entity_handle_is_valid(preview_ent) ? scene_animation_graph_state_get(editor->animation.scene, preview_ent, sm->name) : YNAME_NONE;
    const char* live_name = live_st != YNAME_NONE ? yname_string(live_st) : 0;

    // Draw grid + directed transition arrows
    UI_PAINT_LIST* wires = ui_paint_list_begin(1024);
    ui_graph_draw_grid(wires, ui, ui->viewport_rect);
    ui_graph_draw_watermark(wires, ui, "STATES");
    for (u32 t = 0; sm->sm.transitions && t < sm->sm.transition_count; ++t) {
        const ANIM_DOC_TRANSITION* tr = &sm->sm.transitions[t];
        const i32 ti = anim_graph_doc_sm_state_find(sm, tr->to_state);
        if (ti < 0) continue;
        Vector2 from_p;
        if (strcmp(tr->from_state, "*") == 0) {
            from_p = (Vector2){{{sm->sm.any_state_pos.x + GRAPH_STATE_WIDTH, ui_graph_socket_anchor_y(ui, sm->sm.any_state_pos.y, false, 0)}}};
        } else {
            const i32 fi = anim_graph_doc_sm_state_find(sm, tr->from_state);
            if (fi < 0) continue;
            from_p = (Vector2){{{sm->sm.states[fi].pos.x + GRAPH_STATE_WIDTH, ui_graph_socket_anchor_y(ui, sm->sm.states[fi].pos.y, false, 1)}}};
        }
        const Vector2 to_p = {{{sm->sm.states[ti].pos.x, ui_graph_socket_anchor_y(ui, sm->sm.states[ti].pos.y, false, 0)}}};
        b8 has_rev = false;
        if (strcmp(tr->from_state, "*") != 0) {
            for (u32 r = 0; r < sm->sm.transition_count; ++r) {
                if (strcmp(sm->sm.transitions[r].from_state, tr->to_state) == 0 && strcmp(sm->sm.transitions[r].to_state, tr->from_state) == 0) {
                    has_rev = true;
                    break;
                }
            }
        }
        Color col = trans_color_normal();
        f32 thick = 2.0f;
        if (state->selected_transition == (i32)t) { col = trans_color_sel(); thick = 3.0f; }
        else if (live_name && strcmp(tr->from_state, live_name) == 0) { col = trans_color_active(); thick = 2.5f; }
        ui_graph_arrow(wires, ui, from_p, to_p, thick, col, has_rev ? 28.0f : 0.0f);
    }
    ui_graph_link_draw_preview(wires, ui);
    ui_graph_draw_selection_box(wires, ui);
    UI_BOX* wire_layer = ui_custom_canvas("##ag_swires", "State Transitions", 0.0f, 0.0f, wires);
    if (wire_layer) {
        wire_layer->flags = UI_BOX_FLAG_FLOATING;
        wire_layer->layout.float_offset = (Vector2){{{0.0f, 0.0f}}};
        wire_layer->size[UI_AXIS_X] = wire_layer->size[UI_AXIS_Y] = UI_GROW(1);
        wire_layer->style.background = (Color){{{0, 0, 0, 0}}};
        wire_layer->style.border_width = 0.0f;
    }

    // * Any State node
    {
        b8 clicked = false, has_out = false;
        for (u32 t = 0; sm->sm.transitions && t < sm->sm.transition_count; ++t) has_out = has_out || strcmp(sm->sm.transitions[t].from_state, "*") == 0;
        const UI_GRAPH_NODE_DESC desc = {
            .id = ANIM_DOC_ANY_STATE_ID, .title = "Any State", .icon = editor_graph_node_icon(EDITOR_GRAPH_NODE_ANY_STATE), .color = editor_graph_node_color(EDITOR_GRAPH_NODE_ANY_STATE),
            .position = &sm->sm.any_state_pos, .width = GRAPH_STATE_WIDTH};
        if (ui_graph_node_begin_ex(ui, &desc, &clicked)) {
            ui_graph_socket(ui, ANIM_DOC_ANY_STATE_ID, 0, true, UI_SOCKET_CUSTOM, trans_color_normal(), "Transition", has_out, 0);
            ui_graph_node_end();
        }
    }

    // State nodes
    for (u32 s = 0; sm->sm.states && s < sm->sm.state_count; ++s) {
        ANIM_DOC_STATE* st = &sm->sm.states[s];
        const b8 is_active = live_name && strcmp(live_name, st->name) == 0;
        const b8 is_entry = strcmp(sm->sm.entry_state, st->name) == 0;
        b8 clicked = false;
        char title[96];
        snprintf(title, sizeof(title), "%s", st->name);
        const Color status = is_active ? editor_graph_playing_color() : is_entry ? editor_graph_entry_color() : (Color){0};
        const UI_GRAPH_NODE_DESC desc = {
            .id = s, .title = title, .icon = editor_graph_node_icon(EDITOR_GRAPH_NODE_STATE), .color = editor_graph_node_color(EDITOR_GRAPH_NODE_STATE),
            .status_icon = is_active ? UI_ICON_CIRCLE_PLAY : is_entry ? UI_ICON_FLAG : 0, .status_color = status, .outline = status,
            .position = &st->pos, .width = GRAPH_STATE_WIDTH, .is_selected = st->selected || state->selected_state == (i32)s, .is_active = state->selected_state == (i32)s};
        if (!ui_graph_node_begin_ex(ui, &desc, &clicked)) continue;
        if (clicked) {
            UI_CONTEXT* ui_ctx = ui_context_get_current();
            const b8 shift_held = ui_ctx && (ui_ctx->input.modifiers & UI_MODIFIER_SHIFT) != 0;
            if (shift_held) {
                st->selected = !st->selected;
                if (st->selected) state->selected_state = (i32)s;
                else if (state->selected_state == (i32)s) {
                    state->selected_state = -1;
                    for (u32 k = 0; k < sm->sm.state_count; ++k) {
                        if (sm->sm.states[k].selected) { state->selected_state = (i32)k; break; }
                    }
                }
            } else {
                for (u32 k = 0; k < sm->sm.state_count; ++k) sm->sm.states[k].selected = (k == s);
                state->selected_state = (i32)s;
            }
            state->selected_transition = -1;
        }
        b8 has_in = false, has_out = false;
        for (u32 t = 0; sm->sm.transitions && t < sm->sm.transition_count; ++t) {
            has_in = has_in || strcmp(sm->sm.transitions[t].to_state, st->name) == 0;
            has_out = has_out || strcmp(sm->sm.transitions[t].from_state, st->name) == 0;
        }
        ui_graph_socket(ui, s, 0, false, UI_SOCKET_CUSTOM, trans_color_normal(), "In", has_in, 0);
        ui_graph_socket(ui, s, 0, true, UI_SOCKET_CUSTOM, trans_color_normal(), "Transition", has_out, 0);
        if (st->node[0] || st->clip[0]) {
            editor_muted(ui_label(st->node[0] ? st->node : st->clip));
            editor_graph_text_style(ui->zoom, ui_graph_preset_resolve(ui) == UI_GRAPH_PRESET_TOUCH);
        }
        ui_graph_node_end();
    }

    // Connect Transition -> In to add a new transition
    UI_GRAPH_LINK ev;
    while (ui_graph_link_poll(ui, &ev)) {
        if (!ev.disconnected && ev.to_node < sm->sm.state_count) {
            const char* from_name = ev.from_node == ANIM_DOC_ANY_STATE_ID ? "*" :
                                    (ev.from_node < sm->sm.state_count ? sm->sm.states[ev.from_node].name : 0);
            if (from_name) {
                char* snap = snapshot_doc(state);
                const i32 ti = anim_graph_doc_sm_transition_add(sm, from_name, sm->sm.states[ev.to_node].name);
                if (ti >= 0) {
                    state->selected_transition = ti;
                    state->selected_state = -1;
                    commit_doc_change(state, snap, "Add transition", 0);
                }
                if (snap) yfree(snap);
            }
        }
    }

    // Dragging a transition socket onto empty canvas opens the Add menu to create & link a new state.
    UI_GRAPH_LINK_DROP drop_ev;
    while (ui_graph_link_drop_poll(ui, &drop_ev)) {
        request_add_menu_for_drop(state, &drop_ev, true);
    }

    ui_graph_end();
}
//END State Machine Canvas

//START Toolbar & Add Menu
#define ADD_REROUTE 100U

static void add_node_menu_build(PANEL_ANIM_GRAPH_STATE* state, b8 just_opened) {
    if (!state || !state->doc) return;
    const b8 is_touch = (state->pose_graph_ui.preset == UI_GRAPH_PRESET_TOUCH) ||
                        (state->pose_graph_ui.preset == UI_GRAPH_PRESET_AUTO && editor_sizes()->control_height >= 44.0f);
    const b8 is_sm = state->in_sm_view && state->active_sm_node < state->doc->node_count;

    static const E_YANIM_NODE_TYPE pose_types[7] = {
        YANIM_NODE_CLIP, YANIM_NODE_BLEND_1D, YANIM_NODE_BLEND_2D,
        YANIM_NODE_LAYERED, YANIM_NODE_ADDITIVE, YANIM_NODE_STATE_MACHINE, YANIM_NODE_SLOT};
    static const char* const pose_cats[7] = {
        "Source", "Blending", "Blending", "Blending", "Blending", "Flow", "Override"};
    static const u32 pose_groups[7] = {0, 1, 1, 1, 1, 2, 2};

    EDITOR_GRAPH_ADD_ITEM items[8];
    u32 item_count = 0;
    if (is_sm) {
        items[item_count++] = (EDITOR_GRAPH_ADD_ITEM){
            .category = "State",
            .label = "New State",
            .keywords = "state",
            .icon = editor_graph_node_icon(EDITOR_GRAPH_NODE_STATE),
            .group = 0,
            .user_index = 0,
        };
    } else {
        if (state->add_on_wire && !state->has_pending_drop) {
            items[item_count++] = (EDITOR_GRAPH_ADD_ITEM){.category = "Wire", .label = "Reroute", .keywords = "dot organize", .tooltip = "A point that the wire goes through. Double click on a wire adds one too", .icon = UI_ICON_CIRCLE_DOT, .group = 100, .is_direct = true, .user_index = ADD_REROUTE};
        }
        for (u32 i = 0; i < 7; ++i) {
            // Clip nodes have no pose inputs, so hide them when dragging from an output socket.
            if (state->has_pending_drop && !state->pending_drop_is_sm && state->pending_drop.from_is_output && pose_types[i] == YANIM_NODE_CLIP) {
                continue;
            }
            items[item_count++] = (EDITOR_GRAPH_ADD_ITEM){
                .category = pose_cats[i],
                .label = anim_graph_doc_node_type_label(pose_types[i]),
                .keywords = 0,
                .icon = editor_graph_node_icon(node_look(pose_types[i])),
                .group = pose_groups[i],
                .user_index = i,
            };
        }
    }

    const EDITOR_GRAPH_ADD_MENU_DESC desc = {
        .menu_key = "##ag_add_menu",
        .filter_key = "##ag_add_filter",
        .title = "Add",
        .anchor = state->add_menu_pos,
        .filter_buf = state->add_filter,
        .filter_cap = sizeof(state->add_filter),
        .just_opened = just_opened,
        .force_flat_results = state->has_pending_drop,
        .is_touch = is_touch,
        .items = items,
        .item_count = item_count,
    };

    b8 picked = false;
    u32 picked_idx = 0;
    if (!editor_graph_add_menu_build(&desc, &picked, &picked_idx)) {
        state->has_pending_drop = false;
        state->pending_drop_is_sm = false;
        return;
    }
    if (!picked) return;

    if (is_sm) {
        ANIM_DOC_NODE* sm = &state->doc->nodes[state->active_sm_node];
        char* snap = snapshot_doc(state);
        Vector2 pos = state->add_world_pos;
        if (!state->add_at_pointer) {
            pos = (Vector2){{{120.0f + (f32)(sm->sm.state_count * 28U), 120.0f + (f32)((sm->sm.state_count % 4U) * 32U)}}};
            if (state->sm_graph_ui.viewport_rect.w > 0.0f) {
                const f32 z = state->sm_graph_ui.zoom > 0.0f ? state->sm_graph_ui.zoom : 1.0f;
                pos = (Vector2){{{(state->sm_graph_ui.viewport_rect.w * 0.5f - state->sm_graph_ui.pan.x) / z - GRAPH_STATE_WIDTH * 0.5f,
                                  (state->sm_graph_ui.viewport_rect.h * 0.5f - state->sm_graph_ui.pan.y) / z - 40.0f}}};
            }
        }
        const i32 si = anim_graph_doc_sm_state_add(sm, "state", pos);
        if (si >= 0) {
            for (u32 k = 0; sm->sm.states && k < sm->sm.state_count; ++k) sm->sm.states[k].selected = (k == (u32)si);
            state->selected_state = si;
            state->selected_transition = -1;
            if (state->has_pending_drop && state->pending_drop_is_sm) {
                const UI_GRAPH_LINK_DROP* d = &state->pending_drop;
                if (d->from_is_output) {
                    const char* from_name = d->from_node == ANIM_DOC_ANY_STATE_ID ? "*" :
                                            (d->from_node < sm->sm.state_count ? sm->sm.states[d->from_node].name : 0);
                    if (from_name) {
                        const i32 ti = anim_graph_doc_sm_transition_add(sm, from_name, sm->sm.states[si].name);
                        if (ti >= 0) {
                            state->selected_transition = ti;
                            state->selected_state = -1;
                        }
                    }
                } else if (d->from_node < sm->sm.state_count) {
                    const i32 ti = anim_graph_doc_sm_transition_add(sm, sm->sm.states[si].name, sm->sm.states[d->from_node].name);
                    if (ti >= 0) {
                        state->selected_transition = ti;
                        state->selected_state = -1;
                    }
                }
            }
            commit_doc_change(state, snap, "Add state", 0);
            sync_bufs_mark_dirty(state);
        }
        if (snap) yfree(snap);
    } else if (picked_idx == ADD_REROUTE) {
        const POSE_WIRES pose_wires = pose_wires_get(state);
        UI_GRAPH_REROUTE_PLACE place;
        if (ui_graph_wire_find(&state->pose_graph_ui, pose_wires.wires, pose_wires.count, state->add_world_pos, &place)) pose_reroutes_add(state, &pose_wires, &place, 1);
    } else if (picked_idx < 7) {
        const E_YANIM_NODE_TYPE chosen_type = pose_types[picked_idx];
        char* snap = snapshot_doc(state);
        Vector2 pos = state->add_world_pos;
        if (!state->add_at_pointer) {
            pos = (Vector2){{{120.0f + (f32)(state->doc->node_count * 24U), 120.0f + (f32)((state->doc->node_count % 4U) * 32U)}}};
            if (state->pose_graph_ui.viewport_rect.w > 0.0f) {
                const f32 z = state->pose_graph_ui.zoom > 0.0f ? state->pose_graph_ui.zoom : 1.0f;
                pos = (Vector2){{{(state->pose_graph_ui.viewport_rect.w * 0.5f - state->pose_graph_ui.pan.x) / z - pose_node_width(state) * 0.5f,
                                  (state->pose_graph_ui.viewport_rect.h * 0.5f - state->pose_graph_ui.pan.y) / z - 40.0f}}};
            }
        }
        const i32 ni = anim_graph_doc_node_add(state->doc, chosen_type, 0, pos);
        if (ni >= 0) {
            pose_select_none(state);
            state->doc->nodes[ni].selected = true;
            state->selected_node = ni;
            if (state->has_pending_drop && !state->pending_drop_is_sm) {
                const UI_GRAPH_LINK_DROP* d = &state->pending_drop;
                ANIM_DOC_NODE* nn = &state->doc->nodes[ni];
                if (d->from_is_output) {
                    if (nn->type == YANIM_NODE_BLEND_1D && nn->blend1d.sample_count == 0) {
                        ANIM_DOC_BLEND1D_SAMPLE* s = &nn->blend1d.samples[nn->blend1d.sample_count++];
                        yzero_memory(s, sizeof(*s));
                        s->x = 0.0f;
                        s->speed = 1.0f;
                    } else if (nn->type == YANIM_NODE_BLEND_2D && nn->blend2d.sample_count == 0) {
                        ANIM_DOC_BLEND2D_SAMPLE* s = &nn->blend2d.samples[nn->blend2d.sample_count++];
                        yzero_memory(s, sizeof(*s));
                        s->x = 0.0f;
                        s->y = 0.0f;
                        s->speed = 1.0f;
                    } else if (nn->type == YANIM_NODE_STATE_MACHINE && nn->sm.state_count == 0) {
                        (void)anim_graph_doc_sm_state_add(nn, "state", (Vector2){{{220.0f, 80.0f}}});
                    }
                    (void)anim_graph_doc_wire_connect(state->doc, d->from_node, (u32)ni, 0);
                } else {
                    (void)anim_graph_doc_wire_connect(state->doc, (u32)ni, d->from_node, d->from_socket);
                }
            }
            commit_doc_change(state, snap, "Add node", 0);
            sync_bufs_mark_dirty(state);
        }
        if (snap) yfree(snap);
    }

    state->has_pending_drop = false;
    state->pending_drop_is_sm = false;
    state->add_filter[0] = '\0';
}

static void toolbar_build(EDITOR* editor, PANEL_ANIM_GRAPH_STATE* state) {
    const UI_THEME* sizes = editor_sizes();
    UI_BOX* bar = ui_row_begin("##ag_toolbar");
    bar->size[UI_AXIS_X] = UI_GROW(1);
    bar->layout.gap = sizes->gap_small;
    bar->layout.cross_align = UI_ALIGN_CENTER;
    bar->layout.padding = (UI_EDGES){sizes->gap_small, sizes->gap_small * 0.5f, sizes->gap_small, sizes->gap_small * 0.5f};

    char title[VFS_PATH_MAX + 8];
    snprintf(title, sizeof(title), "%s%s", editor_assets_name(state->path), state->is_dirty ? "*" : "");
    ui_label(title);

    if (state->in_sm_view && state->active_sm_node < state->doc->node_count) {
        if (ui_button("Pose Graph")) {
            state->in_sm_view = false;
            state->selected_state = -1;
            state->selected_transition = -1;
        }
        char sm_lbl[96];
        snprintf(sm_lbl, sizeof(sm_lbl), "/ %s", state->doc->nodes[state->active_sm_node].name);
        editor_muted(ui_label(sm_lbl));
    }

    if (ui_button(UI_ICON_PLUS " Add")) {
        UI_BOX* add_btn = ui_last_box();
        const Vector2 anchor = add_btn ? (Vector2){{{add_btn->rect.x, add_btn->rect.y + add_btn->rect.h}}} : (Vector2){{{120.0f, 60.0f}}};
        request_add_menu(state, anchor, false, (Vector2){{{0.0f, 0.0f}}});
    }
    if (editor_icon_button("##ag_undo", UI_ICON_UNDO_2, "Undo")) panel_anim_graph_undo(editor);
    if (editor_icon_button("##ag_redo", UI_ICON_REDO_2, "Redo")) panel_anim_graph_redo(editor);
    if (editor_icon_button("##ag_save", UI_ICON_SAVE, "Save Animation Graph")) panel_anim_graph_save(editor);
    if (editor_icon_button("##ag_layout", UI_ICON_NETWORK, "Arrange All Nodes")) state->is_asking_arrange = true;
    if (editor_icon_button("##ag_frame", UI_ICON_SCAN, "Show All Nodes")) state->needs_frame_all = true;
    const E_UI_GRAPH_PRESET resolved_preset = ui_graph_preset_resolve(&state->pose_graph_ui);
    const char* preset_tip = state->pose_graph_ui.preset == UI_GRAPH_PRESET_AUTO
                                 ? (resolved_preset == UI_GRAPH_PRESET_TOUCH ? "Input: Auto (Touch)" : "Input: Auto (Blender)")
                                 : (state->pose_graph_ui.preset == UI_GRAPH_PRESET_TOUCH ? "Input: Touch" : "Input: Blender");
    if (editor_icon_button("##ag_preset", resolved_preset == UI_GRAPH_PRESET_TOUCH ? UI_ICON_HAND : UI_ICON_MOUSE_POINTER, preset_tip)) {
        const E_UI_GRAPH_PRESET next = state->pose_graph_ui.preset == UI_GRAPH_PRESET_AUTO ? UI_GRAPH_PRESET_BLENDER :
                                       state->pose_graph_ui.preset == UI_GRAPH_PRESET_BLENDER ? UI_GRAPH_PRESET_TOUCH : UI_GRAPH_PRESET_AUTO;
        ui_graph_preset_set(&state->pose_graph_ui, next);
        ui_graph_preset_set(&state->sm_graph_ui, next);
    }

    UI_BOX* spacer = ui_box_make("##ag_sp", 0);
    if (spacer) spacer->size[UI_AXIS_X] = UI_GROW(1);

    UI_BOX* status = ui_label(state->is_valid ? "Valid" : state->status_msg);
    if (status) {
        status->style.text_color = state->is_valid ? (Color){{{0.30f, 0.80f, 0.48f, 1.0f}}} : (Color){{{0.94f, 0.36f, 0.34f, 1.0f}}};
    }
    ui_row_end();
}
//END Toolbar & Add Menu

//START Main Build
void panel_anim_graph_build(EDITOR* editor) {
    if (!editor) return;
    PANEL_ANIM_GRAPH_STATE* state = &editor->anim_graph;
    if (!state->doc) {
        state->is_hovered = false;
        empty_state_build(editor);
        return;
    }

    UI_BOX* root = ui_column_begin("##ag_root");
    root->size[UI_AXIS_X] = root->size[UI_AXIS_Y] = UI_GROW(1);
    root->layout.gap = 0.0f;
    const Vector2 ptr = ui_box_local_pointer(root);
    state->is_hovered = root->rect.w > 0.0f && ptr.x >= 0.0f && ptr.y >= 0.0f && ptr.x <= root->rect.w && ptr.y <= root->rect.h;

    const YANIM_GRAPH* live_graph = 0;
    const ENTITY_HANDLE preview_ent = preview_entity_get(editor, state, &live_graph);

    toolbar_build(editor, state);

    const f32 total_w = root->rect.w > 200.0f ? root->rect.w : 1000.0f;
    const f32 min_h = editor_sizes()->control_height * 5.0f;
    const f32 min_f = editor_sizes()->font_size * 15.5f;
    const f32 min_side = min_h > min_f ? min_h : min_f;
    f32 left_w = total_w * GRAPH_SIDEBAR_LEFT_FRAC;
    f32 right_w = total_w * GRAPH_SIDEBAR_RIGHT_FRAC;
    if (left_w < min_side) left_w = min_side;
    if (right_w < min_side) right_w = min_side;

    UI_BOX* body = ui_row_begin("##ag_body");
    body->size[UI_AXIS_X] = body->size[UI_AXIS_Y] = UI_GROW(1);
    body->layout.gap = 2.0f;
    left_sidebar_build(editor, state, left_w, preview_ent, live_graph);
    if (state->in_sm_view && state->active_sm_node < state->doc->node_count) {
        sm_canvas_build(editor, state, preview_ent);
    } else {
        pose_canvas_build(editor, state, preview_ent);
    }
    right_sidebar_build(editor, state, right_w, preview_ent);
    ui_row_end();

    const b8 add_just_opened = state->add_menu_requested;
    if (state->add_menu_requested) {
        state->add_menu_requested = false;
        ui_popup_open(ui_id_from_label("##ag_add_menu"));
        engine_request_redraw();
    }
    add_node_menu_build(state, add_just_opened);
    ui_column_end();
    if (editor_graph_arrange_ask(&state->is_asking_arrange, !state->in_sm_view && state->doc->reroute_count > 0)) {
        char* snap = snapshot_doc(state);
        if (state->in_sm_view && state->active_sm_node < state->doc->node_count) {
            anim_graph_doc_sm_auto_layout(&state->doc->nodes[state->active_sm_node]);
        } else {
            anim_graph_doc_auto_layout(state->doc);
        }
        commit_doc_change(state, snap, "Auto layout", 0);
        state->needs_frame_all = true;
        if (snap) yfree(snap);
    }
}
//END Main Build
#endif  // YUI_YWMAA

