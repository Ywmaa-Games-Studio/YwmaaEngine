#include "panel_scene_tree.h"

#ifdef YUI_YWMAA
#include "editor_theme.h"

#include <core/engine.h>
#include <math.h>
#include <stdio.h>
#include <core/ymemory.h>
#include <core/ystring.h>
#include <input/input.h>
#include <scene/scene_file.h>
#include <scene/scene_inherit.h>
#include <scene/scene_undo.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#include <string.h>

#define TREE_INVALID_ROW 0xFFFFFFFFu

//START Memory helpers
static b8 grow_buf(void** ptr, u32* capacity, u32 needed, u64 elem_size) {
    if (needed <= *capacity) return true;
    u32 new_cap = *capacity ? *capacity * 2u : 64u;
    while (new_cap < needed) new_cap *= 2u;
    void* grown = yreallocate(*ptr, (u64)(*capacity) * elem_size, (u64)new_cap * elem_size, MEMORY_TAG_GAME);
    if (!grown) return false;
    *ptr = grown;
    *capacity = new_cap;
    return true;
}

static b8 grow_rows(PANEL_SCENE_TREE_STATE* state, u32 needed) {
    if (needed <= state->row_capacity) return true;
    u32 new_cap = state->row_capacity ? state->row_capacity * 2u : 64u;
    while (new_cap < needed) new_cap *= 2u;
    SCENE_TREE_ROW* rows = yallocate((u64)new_cap * sizeof(SCENE_TREE_ROW), MEMORY_TAG_GAME);
    u32* parents = yallocate((u64)new_cap * sizeof(u32), MEMORY_TAG_GAME);
    u8* flags = yallocate((u64)new_cap * sizeof(u8), MEMORY_TAG_GAME);
    if (!rows || !parents || !flags) {
        yfree(rows);
        yfree(parents);
        yfree(flags);
        return false;
    }
    if (state->rows && state->row_capacity) ycopy_memory(rows, state->rows, (u64)state->row_capacity * sizeof(SCENE_TREE_ROW));
    if (state->row_parents && state->row_capacity) ycopy_memory(parents, state->row_parents, (u64)state->row_capacity * sizeof(u32));
    if (state->match_flags && state->match_capacity) ycopy_memory(flags, state->match_flags, (u64)state->match_capacity * sizeof(u8));
    yfree(state->rows);
    yfree(state->row_parents);
    yfree(state->match_flags);
    state->rows = rows;
    state->row_parents = parents;
    state->match_flags = flags;
    state->match_capacity = new_cap;
    state->row_capacity = new_cap;
    return true;
}

static void sort_roots(ENTITY_HANDLE* arr, u32 count) {
    // Heapsort by entity index: O(n log n), zero allocations.
    if (count < 2u) return;
    for (u32 start = count / 2u; start > 0u;) {
        --start;
        u32 root = start;
        for (;;) {
            u32 child = root * 2u + 1u;
            if (child >= count) break;
            if (child + 1u < count && arr[child].index < arr[child + 1u].index) ++child;
            if (arr[root].index >= arr[child].index) break;
            ENTITY_HANDLE tmp = arr[root];
            arr[root] = arr[child];
            arr[child] = tmp;
            root = child;
        }
    }
    for (u32 end = count - 1u; end > 0u; --end) {
        ENTITY_HANDLE tmp = arr[end];
        arr[end] = arr[0];
        arr[0] = tmp;
        u32 root = 0;
        for (;;) {
            u32 child = root * 2u + 1u;
            if (child >= end) break;
            if (child + 1u < end && arr[child].index < arr[child + 1u].index) ++child;
            if (arr[root].index >= arr[child].index) break;
            tmp = arr[root];
            arr[root] = arr[child];
            arr[child] = tmp;
            root = child;
        }
    }
}
//END Memory helpers

//START Collapse state
static b8 is_collapsed(const PANEL_SCENE_TREE_STATE* state, ENTITY_HANDLE entity) {
    for (u32 i = 0; i < state->collapsed_count; ++i) {
        if (entity_handle_equals(state->collapsed[i], entity)) return true;
    }
    return false;
}

static void toggle_collapsed(PANEL_SCENE_TREE_STATE* state, ENTITY_HANDLE entity) {
    for (u32 i = 0; i < state->collapsed_count; ++i) {
        if (!entity_handle_equals(state->collapsed[i], entity)) continue;
        state->collapsed[i] = state->collapsed[--state->collapsed_count];
        return;
    }
    if (grow_buf((void**)&state->collapsed, &state->collapsed_capacity, state->collapsed_count + 1u, sizeof(ENTITY_HANDLE))) {
        state->collapsed[state->collapsed_count++] = entity;
    }
}

void panel_scene_tree_collapse(PANEL_SCENE_TREE_STATE* state, ENTITY_HANDLE entity) {
    if (!is_collapsed(state, entity)) toggle_collapsed(state, entity);
}
//END Collapse state

//START Lifecycle
void panel_scene_tree_init(PANEL_SCENE_TREE_STATE* state) {
    yzero_memory(state, sizeof(*state));
}

static void state_reset(PANEL_SCENE_TREE_STATE* state) {
    state->row_count = 0;
    state->collapsed_count = 0;
    state->rename_entity = ENTITY_HANDLE_INVALID;
    state->rename_active = false;
    state->rename_focus_pending = false;
    state->rename_buf[0] = 0;
    state->shown_selection = ENTITY_HANDLE_INVALID;
    state->pending = (SCENE_TREE_PENDING){0};
}

void panel_scene_tree_destroy(PANEL_SCENE_TREE_STATE* state) {
    if (state->rows) yfree(state->rows);
    if (state->row_parents) yfree(state->row_parents);
    if (state->stack) yfree(state->stack);
    if (state->roots) yfree(state->roots);
    if (state->match_flags) yfree(state->match_flags);
    if (state->collapsed) yfree(state->collapsed);
    yzero_memory(state, sizeof(*state));
}

static void state_remap(PANEL_SCENE_TREE_STATE* state, const SCENE_UNDO* undo) {
    if (!undo) return;
    u32 out = 0;
    for (u32 i = 0; i < state->collapsed_count; ++i) {
        ENTITY_HANDLE now = scene_undo_entity_now(undo, state->collapsed[i]);
        if (entity_handle_is_valid(now)) state->collapsed[out++] = now;
    }
    state->collapsed_count = out;
    state->shown_selection = scene_undo_entity_now(undo, state->shown_selection);
    if (state->rename_active) {
        state->rename_entity = scene_undo_entity_now(undo, state->rename_entity);
        if (!entity_handle_is_valid(state->rename_entity)) {
            state->rename_active = false;
            state->rename_focus_pending = false;
        }
    }
}

void panel_scene_tree_sync(const EDIT_CONTEXT* context, PANEL_SCENE_TREE_STATE* state) {
    if (state->scene_revision != context->scene_revision) state_reset(state);
    else if (state->undo_revision != context->undo_revision) state_remap(state, context->undo);
    state->scene_revision = context->scene_revision;
    state->undo_revision = context->undo_revision;
}

void panel_scene_tree_rename_begin(const EDIT_CONTEXT* context, PANEL_SCENE_TREE_STATE* state, ENTITY_HANDLE entity) {
    if (!context->tree || !yworld_is_alive(context->tree->world, entity)) return;
    state->rename_entity = entity;
    state->rename_active = true;
    state->rename_focus_pending = true;
    edit_entity_name(context->tree, entity, state->rename_buf, sizeof(state->rename_buf));
}
//END Lifecycle

//START Flattening & filtering
void panel_scene_tree_refresh(EDIT_CONTEXT* context, PANEL_SCENE_TREE_STATE* state, const PANEL_SCENE_TREE_CONFIG* config) {
    const SCENE_TREE* tree = context->tree;
    const ENTITY_HANDLE scene_root = context->root;
    state->row_count = state->total_count = 0;
    if (!tree || !tree->world) return;
    YWORLD* world = tree->world;

    // 1. Collect all roots.
    u32 root_count = 0;
    const b8 has_scene_root = entity_handle_is_valid(scene_root) && yworld_is_alive(world, scene_root);
    YQUERY query = yquery_begin(world, &(YQUERY_DESC){0});
    while (yquery_next(&query)) {
        const HIERARCHY_COMP* links = yquery_column(&query, tree->hierarchy);
        for (u32 i = 0; i < query.count; ++i) {
            if (links && entity_handle_is_valid(links[i].parent)) continue;
            ENTITY_HANDLE e = query.entities[i];
            if (has_scene_root && entity_handle_equals(e, scene_root)) continue;
            if (!grow_buf((void**)&state->roots, &state->root_capacity, root_count + 1u, sizeof(ENTITY_HANDLE))) {
                yquery_end(&query);
                return;
            }
            state->roots[root_count++] = e;
        }
    }
    sort_roots(state->roots, root_count);

    // 2. Iterative DFS over all entities (parents before children, siblings in order).
    u32 full_count = 0;
    const u32 total_roots = root_count + (has_scene_root ? 1u : 0u);
    for (u32 r = 0; r < total_roots; ++r) {
        ENTITY_HANDLE root_entity = has_scene_root ? (r == 0u ? scene_root : state->roots[r - 1u]) : state->roots[r];
        u32 sp = 0;
        if (!grow_buf((void**)&state->stack, &state->stack_capacity, sp + 1u, sizeof(SCENE_TREE_STACK_ITEM))) return;
        state->stack[sp++] = (SCENE_TREE_STACK_ITEM){.entity = root_entity, .parent = ENTITY_HANDLE_INVALID, .depth = 0u, .parent_row = TREE_INVALID_ROW};

        while (sp > 0u) {
            SCENE_TREE_STACK_ITEM item = state->stack[--sp];
            if (!grow_rows(state, full_count + 1u)) return;
            const HIERARCHY_COMP* h = yworld_get(world, item.entity, tree->hierarchy);
            // One that is filtered out has no row. What is below it moves up in the list, not in the scene.
            const b8 is_shown = !config->shows_entity || config->shows_entity(context, item.entity, config->user);
            u32 row_idx = item.parent_row;
            if (is_shown) {
                const MESH_INSTANCE_COMP* mesh = yworld_get(world, item.entity, tree->mesh_instance);
                row_idx = full_count++;
                state->rows[row_idx] = (SCENE_TREE_ROW){
                    .entity = item.entity,
                    .parent = item.parent,
                    .depth = item.depth,
                    .has_mesh = mesh != 0,
                    .is_hidden = mesh ? mesh->is_hidden : true,
                };
                state->row_parents[row_idx] = item.parent_row;
                if (item.parent_row != TREE_INVALID_ROW) state->rows[item.parent_row].has_children = true;
            }

            if (h && entity_handle_is_valid(h->first_child)) {
                // Push children in reverse order so first_child is popped first.
                ENTITY_HANDLE child = h->last_child;
                while (entity_handle_is_valid(child)) {
                    if (!grow_buf((void**)&state->stack, &state->stack_capacity, sp + 1u, sizeof(SCENE_TREE_STACK_ITEM))) return;
                    state->stack[sp++] = (SCENE_TREE_STACK_ITEM){.entity = child, .parent = item.entity, .depth = item.depth + (is_shown ? 1u : 0u), .parent_row = row_idx};
                    const HIERARCHY_COMP* ch = yworld_get(world, child, tree->hierarchy);
                    child = ch ? ch->prev_sibling : ENTITY_HANDLE_INVALID;
                }
            }
        }
    }

    state->total_count = full_count;
    for (u32 i = 0; i < full_count; ++i) state->rows[i].is_collapsed = state->rows[i].has_children && is_collapsed(state, state->rows[i].entity);

    // 3. Propagate mesh visibility upward so folder entities show an accurate eye toggle.
    for (u32 i = full_count; i-- > 0u;) {
        u32 p = state->row_parents[i];
        if (p == TREE_INVALID_ROW || !state->rows[i].has_mesh) continue;
        if (!state->rows[p].has_mesh) {
            state->rows[p].has_mesh = true;
            state->rows[p].is_hidden = state->rows[i].is_hidden;
        } else if (!state->rows[i].is_hidden) {
            // Only let descendants override folder state (own MeshInstance already wins if present).
            if (!yworld_has(world, state->rows[p].entity, tree->mesh_instance)) {
                state->rows[p].is_hidden = false;
            }
        }
    }

    // 4. Filter by search (revealing ancestors of matches) or by collapsed state.
    if (state->search[0]) {
        char name_buf[128];
        for (u32 i = 0; i < full_count; ++i) {
            edit_entity_name(tree, state->rows[i].entity, name_buf, sizeof(name_buf));
            state->match_flags[i] = edit_text_has(name_buf, state->search) ? 1u : 0u;
        }
        for (u32 i = full_count; i-- > 0u;) {
            u32 p = state->row_parents[i];
            if (state->match_flags[i] && p != TREE_INVALID_ROW) state->match_flags[p] = 1u;
        }
    } else {
        for (u32 i = 0; i < full_count; ++i) {
            u32 p = state->row_parents[i];
            if (p == TREE_INVALID_ROW) {
                state->match_flags[i] = 1u;
            } else {
                state->match_flags[i] = (state->match_flags[p] && !state->rows[p].is_collapsed) ? 1u : 0u;
            }
        }
    }

    u32 out = 0;
    for (u32 i = 0; i < full_count; ++i) {
        if (!state->match_flags[i]) continue;
        state->rows[out] = state->rows[i];
        state->row_parents[out] = state->row_parents[i];
        ++out;
    }
    state->row_count = out;
    u32 below = 0;
    for (u32 i = out; i-- > 0u;) state->rows[i].lines = editor_tree_lines_next(&below, state->rows[i].depth);
}
//END Flattening & filtering

//START Building
static const char* entity_icon(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    YWORLD* world = tree->world;
    if (yworld_has(world, entity, tree->camera)) return UI_ICON_CAMERA;
    if (yworld_has(world, entity, tree->directional_light)) return UI_ICON_SUN;
    if (yworld_has(world, entity, tree->point_light)) return UI_ICON_LIGHTBULB;
    if (yworld_has(world, entity, tree->mesh_instance)) return UI_ICON_BOX;
    if (yworld_has(world, entity, tree->sky)) return UI_ICON_CLOUD_SUN;
    if (yworld_has(world, entity, tree->audio_source)) return UI_ICON_VOLUME_2;
    if (yworld_has(world, entity, tree->picture_effect)) return UI_ICON_WAND_SPARKLES;
    if (yworld_has(world, entity, tree->text)) return UI_ICON_TEXT;
    if (yworld_has(world, entity, tree->area_switch)) return UI_ICON_TOGGLE_LEFT;
    return UI_ICON_CIRCLE_DOT;
}

void panel_scene_tree_add_open(PANEL_SCENE_TREE_STATE* state) { state->wants_add = true; }
void panel_scene_tree_selection_show(PANEL_SCENE_TREE_STATE* state) { state->wants_selection_shown = true; }

b8 panel_scene_tree_presets_build(u32 presets, E_EDIT_PRESET* out_preset) {
    static const char* const icons[EDIT_PRESET_COUNT] = {
        [EDIT_PRESET_EMPTY] = UI_ICON_CIRCLE_DOT, [EDIT_PRESET_MESH] = UI_ICON_BOX, [EDIT_PRESET_DIR_LIGHT] = UI_ICON_SUN,
        [EDIT_PRESET_POINT_LIGHT] = UI_ICON_LIGHTBULB, [EDIT_PRESET_CAMERA] = UI_ICON_CAMERA, [EDIT_PRESET_SOUND] = UI_ICON_VOLUME_2, [EDIT_PRESET_TEXT] = UI_ICON_TEXT,
    };
    b8 is_chosen = false;
    for (u32 i = 0; i < EDIT_PRESET_COUNT; ++i) {
        if (presets && !(presets & EDIT_PRESET_BIT(i))) continue;
        if (!ui_menu_item_ex(edit_preset_name((E_EDIT_PRESET)i), &(UI_MENU_ITEM_CONFIG){.icon = icons[i]})) continue;
        *out_preset = (E_EDIT_PRESET)i;
        is_chosen = true;
    }
    return is_chosen;
}

static void create_menu_items_build(EDIT_CONTEXT* context, PANEL_SCENE_TREE_STATE* state, const PANEL_SCENE_TREE_CONFIG* config, ENTITY_HANDLE parent) {
    E_EDIT_PRESET preset;
    if (panel_scene_tree_presets_build(config->presets, &preset)) {
        state->pending.creates = true;
        state->pending.preset = preset;
        state->pending.create_parent = parent;
    }
    if (config->create_menu_build) config->create_menu_build(context, parent, config->user);
}

// What can be done with an entity that comes from another scene, or could become one.
static void instance_menu_build(EDIT_CONTEXT* context, PANEL_SCENE_TREE_STATE* state, ENTITY_HANDLE entity) {
    SCENE_TREE* tree = context->tree;
    const ENTITY_HANDLE root = scene_instance_root(tree, context->root, entity);
    b8 has_items = false;
    if (entity_handle_is_valid(root)) {
        const char* path = scene_instance_path(tree, context->root, entity);
        const u64 length = strlen(path), ending = sizeof(EDIT_SCENE_ENDING) - 1;
        const b8 is_scene = length > ending && strings_equal(path + length - ending, EDIT_SCENE_ENDING);
        if (is_scene && edit_host_can(context, EDIT_REQUEST_SCENE_OPEN) && ui_menu_item_ex("Open Its Scene", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_FOLDER_OPEN})) {
            edit_host_request(context, (EDIT_REQUEST){.kind = EDIT_REQUEST_SCENE_OPEN, .path = path, .entity = entity});
        }
        if (ui_menu_item_ex("Revert All Changes", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_ROTATE_CCW})) state->pending.revert = root;
        has_items = true;
    }
    const b8 is_own_scene = entity_handle_equals(entity, context->root) || asset_id_is_valid(scene_file_id_get(tree, entity));
    if (edit_host_can(context, EDIT_REQUEST_SCENE_MAKE)) {
        if (!is_own_scene && ui_menu_item_ex("Save as Scene...", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_PACKAGE_PLUS})) edit_host_request(context, (EDIT_REQUEST){.kind = EDIT_REQUEST_SCENE_MAKE, .entity = entity});
        has_items = true;
    }
    if (has_items) ui_separator(0);
}

static void range_select(EDIT_CONTEXT* context, const PANEL_SCENE_TREE_STATE* state, ENTITY_HANDLE clicked) {
    i32 a = -1, b = -1;
    for (u32 i = 0; i < state->row_count; ++i) {
        if (entity_handle_equals(state->rows[i].entity, context->selection.primary)) a = (i32)i;
        if (entity_handle_equals(state->rows[i].entity, clicked)) b = (i32)i;
    }
    edit_selection_set(context, clicked);
    if (a < 0 || b < 0) return;
    const i32 lo = a < b ? a : b;
    const i32 hi = a < b ? b : a;
    edit_selection_clear(context);
    for (i32 i = lo; i <= hi; ++i) edit_selection_add(context, state->rows[i].entity);
    context->selection.primary = clicked;
}

//START Dropping
// As in Godot 4.8.
#define UNFOLD_SECONDS 1.0

typedef struct DROP_MARK {
    b8 is_shown;
    b8 changes_nothing;
    SCENE_TREE_DROP drop;
    ENTITY_HANDLE dragged;
} DROP_MARK;

static f32 arrow_width(void) { return YMIN(editor_sizes()->icon_button_size, editor_sizes()->control_height); }

static u32 row_find(const PANEL_SCENE_TREE_STATE* state, ENTITY_HANDLE entity) {
    u32 i = 0;
    while (i < state->row_count && !entity_handle_equals(state->rows[i].entity, entity)) ++i;
    return i;
}

// Behind the last one of those that are shown below it.
static u32 row_end(const PANEL_SCENE_TREE_STATE* state, u32 index) {
    u32 end = index + 1;
    while (end < state->row_count && state->rows[end].depth > state->rows[index].depth) ++end;
    return end;
}

static ENTITY_HANDLE next_get(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    const HIERARCHY_COMP* links = yworld_get(tree->world, entity, tree->hierarchy);
    return links ? links->next_sibling : ENTITY_HANDLE_INVALID;
}

// Between which entities, for the part of the row that the pointer is over.
static SCENE_TREE_DROP drop_find(const EDIT_CONTEXT* context, const PANEL_SCENE_TREE_STATE* state, u32 index, UI_BOX* box) {
    const SCENE_TREE* tree = context->tree;
    const SCENE_TREE_ROW* row = &state->rows[index];
    SCENE_TREE_DROP drop = {.box = box, .entity = row->entity, .parent = row->entity, .before = ENTITY_HANDLE_INVALID};
    const Vector2 at = ui_box_local_pointer(box);
    const f32 indent = YMAX(editor_sizes()->indent, 1.0f), y = at.y / YMAX(box->rect.h, 1.0f), x = ui_box_is_rtl(box) ? box->rect.w - at.x : at.x;
    // Left of the row's own arrow, the pointer is over the lines of what it is in: below one of those.
    const u32 depth = x > 0.0f ? (u32)(x / indent) + 1u : 1u;
    if (depth < row->depth) {
        while (index && state->rows[index].depth > depth) --index;
        drop.at = SCENE_TREE_DROP_BELOW;
        drop.parent = state->rows[index].parent;
        drop.before = next_get(tree, state->rows[index].entity);
        return drop;
    }
    // Beside the first entity of a scene, it wouldn't be saved.
    const b8 can_be_beside = !context->is_document || entity_handle_is_valid(row->parent);
    const f32 name_x = (f32)row->depth * indent + (row->has_children ? 0.0f : arrow_width());
    const f32 edge = x < name_x && row->depth ? 0.5f : 0.25f;
    if (y < edge && can_be_beside) {
        drop.at = SCENE_TREE_DROP_ABOVE;
        drop.parent = row->parent;
        drop.before = entity_handle_is_valid(row->parent) ? row->entity : ENTITY_HANDLE_INVALID;
    } else if (y >= 1.0f - edge && row->has_children && edge < 0.5f) {
        // Between it and its first child.
        const HIERARCHY_COMP* links = yworld_get(tree->world, row->entity, tree->hierarchy);
        drop.at = SCENE_TREE_DROP_BELOW;
        drop.before = links ? links->first_child : ENTITY_HANDLE_INVALID;
    } else if (y >= 1.0f - edge && can_be_beside) {
        drop.at = SCENE_TREE_DROP_BELOW;
        drop.parent = row->parent;
        drop.before = entity_handle_is_valid(row->parent) ? next_get(tree, row->entity) : ENTITY_HANDLE_INVALID;
    }
    return drop;
}

// It is there already.
static b8 drop_changes_nothing(const EDIT_CONTEXT* context, const SCENE_TREE_DROP* drop, ENTITY_HANDLE dragged) {
    const SCENE_TREE* tree = context->tree;
    if (!yworld_is_alive(tree->world, dragged) || entity_handle_equals(dragged, context->root)) return false;
    if (context->selection.count > 1u && edit_selection_contains(context, dragged)) return false;
    const HIERARCHY_COMP* links = yworld_get(tree->world, dragged, tree->hierarchy);
    if (entity_handle_equals(drop->entity, dragged) && (entity_handle_equals(drop->parent, dragged) || (links && entity_handle_equals(drop->parent, links->parent)))) return true;
    return links && entity_handle_equals(drop->parent, links->parent) && (entity_handle_equals(drop->before, dragged) || entity_handle_equals(drop->before, links->next_sibling));
}

// Of an entity that is dragged. What comes from elsewhere is for drop_build.
static void drop_look(const EDIT_CONTEXT* context, const SCENE_TREE_DROP* drop, DROP_MARK* mark) {
    if (!ui_drop_target_is_over(drop->box, edit_drag_type(context))) return;
    const ENTITY_HANDLE dragged = edit_entity_unpack(ui_drag_active()->id);
    const b8 changes_nothing = drop_changes_nothing(context, drop, dragged);
    if (!changes_nothing && !edit_can_reparent(context, dragged, drop->parent)) return;
    *mark = (DROP_MARK){.is_shown = true, .changes_nothing = changes_nothing, .drop = *drop, .dragged = dragged};
}

static void drop_take(const EDIT_CONTEXT* context, PANEL_SCENE_TREE_STATE* state, const SCENE_TREE_DROP* drop) {
    u64 dropped = 0;
    if (!ui_drop_target(drop->box, edit_drag_type(context), &dropped)) return;
    const ENTITY_HANDLE dragged = edit_entity_unpack(dropped);
    if (drop_changes_nothing(context, drop, dragged) || !edit_can_reparent(context, dragged, drop->parent)) return;
    state->pending.moves = true;
    state->pending.moved = dragged;
    state->pending.new_parent = drop->parent;
    state->pending.new_before = drop->before;
}

static UI_BOX* mark_box_make(const char* key, f32 x, f32 y, f32 width, f32 height) {
    UI_BOX* box = ui_box_make(key, UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_PASS_THROUGH);
    box->layout.float_offset = (Vector2){{{x, y}}};
    box->size[UI_AXIS_X] = UI_FIXED(YMAX(width, 1.0f));
    box->size[UI_AXIS_Y] = UI_FIXED(YMAX(height, 1.0f));
    return box;
}

// Around the entity that gets it. A box of its own, since a border would move what is in the row.
static void drop_frame_build(const UI_BOX* row, u32 depth) {
    const f32 x = (f32)depth * editor_sizes()->indent + arrow_width();
    UI_BOX* frame = mark_box_make("##drop_frame", x, 0.0f, row->rect.w - x, row->rect.h);
    frame->style.border_color = ui_theme_get()->accent;
    frame->style.border_width = 1.0f;
}

// A line that comes out of the new parent and turns to where it goes. It is in the column around the list, over the rows.
static void drop_line_build(const PANEL_SCENE_TREE_STATE* state, const DROP_MARK* mark, const UI_BOX* column, const UI_BOX* list, UI_RECT rows) {
    const SCENE_TREE_DROP* drop = &mark->drop;
    const UI_THEME* sizes = editor_sizes();
    const f32 height = sizes->control_height, arrow = arrow_width();
    const u32 dragged = mark->changes_nothing ? row_find(state, mark->dragged) : state->row_count;
    const b8 is_there = dragged < state->row_count;
    if (mark->changes_nothing && !is_there) return;
    const u32 parent = row_find(state, is_there ? state->rows[dragged].parent : drop->parent);
    const u32 before = entity_handle_is_valid(drop->before) ? row_find(state, drop->before) : state->row_count;
    const b8 has_parent = parent < state->row_count;

    f32 y, right = rows.w;
    if (is_there) {
        // To its arrow, or to its icon.
        const SCENE_TREE_ROW* row = &state->rows[dragged];
        y = ((f32)dragged + 0.5f) * height;
        right = (f32)row->depth * sizes->indent + arrow * (row->has_children ? 0.2f : 0.85f);
    } else {
        y = (f32)(before < state->row_count ? before : has_parent ? row_end(state, parent) : state->row_count) * height;
    }
    const f32 x = has_parent ? floorf((f32)state->rows[parent].depth * sizes->indent + arrow * 0.5f) : 0.0f;
    // From the lower edge of the parent. Close to it only a short piece, which is in its row.
    f32 from = has_parent ? (f32)(parent + 1u) * height : y;
    if (has_parent && y - from < 1.0f) from = y - floorf(sizes->icon_size * 0.35f);

    // What is scrolled away isn't shown.
    const f32 left = rows.x - column->rect.x, top = list->rect.y - column->rect.y, bottom = top + list->rect.h;
    y = floorf(y + rows.y - column->rect.y);
    from = YMAX(floorf(from + rows.y - column->rect.y), top);
    Color color = ui_theme_get()->button_text;
    color.a = 0.9f;
    const f32 to = YMIN(y, bottom);
    if (has_parent && to > from) mark_box_make("##drop_way", left + x, from, 1.0f, to - from)->style.background = color;
    if (y >= top && y <= bottom) mark_box_make("##drop_line", left + x, YMIN(y, bottom - 1.0f), right - x, 1.0f)->style.background = color;
}

// It opens after a while, so that something can go between what is in it.
static void drop_unfold(PANEL_SCENE_TREE_STATE* state, const DROP_MARK* mark) {
    const ENTITY_HANDLE over = mark->is_shown && mark->drop.at != SCENE_TREE_DROP_ON && !mark->changes_nothing ? mark->drop.parent : ENTITY_HANDLE_INVALID;
    const u32 index = entity_handle_is_valid(over) ? row_find(state, over) : state->row_count;
    if (index == state->row_count || !state->rows[index].is_collapsed || !state->rows[index].has_children) {
        state->drop_over = ENTITY_HANDLE_INVALID;
        return;
    }
    const f64 now = ui_context_get_current()->time;
    if (!entity_handle_equals(state->drop_over, over)) {
        state->drop_over = over;
        state->drop_over_since = now;
    } else if (now - state->drop_over_since >= UNFOLD_SECONDS) {
        toggle_collapsed(state, over);
        state->drop_over = ENTITY_HANDLE_INVALID;
    }
    engine_request_redraw();
}
//END Dropping

//START Hiding and showing
static void eyes_end(EDIT_CONTEXT* context, PANEL_SCENE_TREE_STATE* state) {
    if (!state->eye) return;
    if (ui_edit_is_active(state->eye)) ui_edit_commit(state->eye);
    if (context->drag_box == state->eye) edit_drag_end(context);
    state->eye = 0;
}

// The first eye that is pressed says whether all of them are hidden or shown. It is one step for undo.
static void eye_build(EDIT_CONTEXT* context, PANEL_SCENE_TREE_STATE* state, const SCENE_TREE_ROW* row, const UI_BOX* row_box, Color color) {
    const UI_CONTEXT* ui = ui_context_get_current();
    const b8 is_clicked = editor_row_button("##eye", row->is_hidden ? UI_ICON_EYE_OFF : UI_ICON_EYE, color);
    const UI_BOX* eye = ui_last_box();
    const char* tip = row->is_hidden ? "Show. Drag over others to show them too" : "Hide. Drag over others to hide them too";
    ui_tooltip(tip);
    ui_accessible_name(row->is_hidden ? "Show" : "Hide");
    const UI_SIGNAL signal = ui_box_signal(eye);
    // A finger that is pulled scrolls the list.
    if (ui_pointer_drags_content(&ui->pointer) || signal.activated) {
        if (!is_clicked) return;
        state->pending.toggles_visibility = true;
        state->pending.visibility_entity = row->entity;
        return;
    }
    if (signal.press_started) {
        edit_finish(context);
        state->eye = eye->id;
        state->eye_hides = !row->is_hidden;
        state->eye_y = ui->pointer.position.y;
        ui_edit_begin(eye->id);
        edit_drag_begin(context, eye->id, state->eye_hides ? "Hide" : "Show");
    }
    if (!state->eye) return;
    // Also those that a quick pointer has jumped over.
    const f32 now = ui->pointer.position.y, top = YMIN(now, state->eye_y), bottom = YMAX(now, state->eye_y);
    if (row_box->rect.y <= bottom && row_box->rect.y + row_box->rect.h > top) edit_visibility_set(context, row->entity, state->eye_hides);
}
//END Hiding and showing

// Opens the scene that an entity comes from.
static b8 scene_button_build(EDIT_CONTEXT* context, ENTITY_HANDLE entity, Color color) {
    const char* path = scene_instance_path(context->tree, context->root, entity);
    const u64 length = strlen(path), ending = sizeof(EDIT_SCENE_ENDING) - 1;
    if (length <= ending || !strings_equal(path + length - ending, EDIT_SCENE_ENDING) || !edit_host_can(context, EDIT_REQUEST_SCENE_OPEN)) return false;
    const b8 is_clicked = editor_row_button("##open_scene", UI_ICON_CLAPPERBOARD, color);
    char tip[320];
    snprintf(tip, sizeof(tip), "Open %s", path);
    ui_tooltip(tip);
    ui_accessible_name("Open its scene");
    if (is_clicked) edit_host_request(context, (EDIT_REQUEST){.kind = EDIT_REQUEST_SCENE_OPEN, .path = path, .entity = entity});
    return is_clicked;
}

typedef enum E_TREE_EDIT { TREE_EDIT_NONE = 0, TREE_EDIT_CUT, TREE_EDIT_COPY, TREE_EDIT_PASTE, TREE_EDIT_PASTE_BELOW, TREE_EDIT_DUPLICATE } E_TREE_EDIT;

static void copy_menu_build(EDIT_CONTEXT* context, PANEL_SCENE_TREE_STATE* state, ENTITY_HANDLE entity) {
    const b8 can_paste = edit_can_paste(context);
    u32 edit = TREE_EDIT_NONE;
    if (ui_menu_item_ex("Cut", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_SCISSORS, .shortcut = "Ctrl+X", .is_disabled = !edit_can_cut(context)})) edit = TREE_EDIT_CUT;
    if (ui_menu_item_ex("Copy", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_COPY, .shortcut = "Ctrl+C", .is_disabled = !edit_can_copy(context)})) edit = TREE_EDIT_COPY;
    if (ui_menu_item_ex("Paste", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_CLIPBOARD_PASTE, .shortcut = "Ctrl+V", .is_disabled = !can_paste})) edit = TREE_EDIT_PASTE;
    if (ui_menu_item_ex("Paste as Child", &(UI_MENU_ITEM_CONFIG){.is_disabled = !can_paste})) edit = TREE_EDIT_PASTE_BELOW;
    if (ui_menu_item_ex("Duplicate", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_COPY_PLUS, .shortcut = "Ctrl+D", .is_disabled = !edit_can_duplicate(context)})) edit = TREE_EDIT_DUPLICATE;
    if (edit == TREE_EDIT_NONE) return;
    state->pending.edit = edit;
    state->pending.edit_entity = entity;
}

// After the list, which would otherwise show entities that are gone.
static void pending_execute(EDIT_CONTEXT* context, PANEL_SCENE_TREE_STATE* state) {
    const SCENE_TREE_PENDING pending = state->pending;
    state->pending = (SCENE_TREE_PENDING){0};
    if (pending.edit == TREE_EDIT_CUT) edit_cut(context);
    else if (pending.edit == TREE_EDIT_COPY) edit_copy(context);
    else if (pending.edit == TREE_EDIT_PASTE) edit_paste(context);
    else if (pending.edit == TREE_EDIT_PASTE_BELOW) edit_paste_below(context, pending.edit_entity);
    else if (pending.edit == TREE_EDIT_DUPLICATE) edit_duplicate(context);
    if (pending.creates) edit_create(context, (E_EDIT_PRESET)pending.preset, pending.create_parent);
    if (pending.toggles_visibility) edit_visibility_toggle(context, pending.visibility_entity);
    if (pending.moves) edit_reparent(context, pending.moved, pending.new_parent, pending.new_before);
    if (pending.deletes) edit_selection_delete(context);
    if (entity_handle_is_valid(pending.revert)) edit_instance_revert(context, pending.revert);
}

// What was selected somewhere else, such as in the Viewport or by creating it, comes into view.
static void selection_unfold(const EDIT_CONTEXT* context, PANEL_SCENE_TREE_STATE* state) {
    const SCENE_TREE* tree = context->tree;
    const HIERARCHY_COMP* node = yworld_get(tree->world, context->selection.primary, tree->hierarchy);
    while (node && entity_handle_is_valid(node->parent)) {
        if (is_collapsed(state, node->parent)) toggle_collapsed(state, node->parent);
        node = yworld_get(tree->world, node->parent, tree->hierarchy);
    }
}

static void selection_scroll_to(const EDIT_CONTEXT* context, const PANEL_SCENE_TREE_STATE* state) {
    UI_BOX* list = ui_box_from_id(ui_id_from_label("scene_vlist"));
    if (!list || list->rect.h <= 0.0f) return;
    const f32 height = editor_sizes()->control_height;
    for (u32 i = 0; i < state->row_count; ++i) {
        if (!entity_handle_equals(state->rows[i].entity, context->selection.primary)) continue;
        const f32 top = (f32)i * height, scroll = list->scroll[UI_AXIS_Y];
        // One row more, so that one sees that the list goes on. Layout keeps it inside.
        if (top < scroll) ui_scroll_set(list, 0.0f, top - height);
        else if (top + height > scroll + list->rect.h) ui_scroll_set(list, 0.0f, top + 2.0f * height - list->rect.h);
        return;
    }
}

static void entity_menu_build(EDIT_CONTEXT* context, PANEL_SCENE_TREE_STATE* state, const PANEL_SCENE_TREE_CONFIG* config, const SCENE_TREE_ROW* row) {
    if (ui_submenu_begin("Create Child")) {
        create_menu_items_build(context, state, config, row->entity);
        ui_submenu_end();
    }
    ui_separator(0);
    if (context->is_document) instance_menu_build(context, state, row->entity);
    if (ui_menu_item_ex("Rename", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_PENCIL, .shortcut = "F2", .is_disabled = context->selection.count != 1u})) {
        panel_scene_tree_rename_begin(context, state, row->entity);
    }
    copy_menu_build(context, state, row->entity);
    const b8 is_top = !entity_handle_is_valid(row->parent) || entity_handle_equals(row->parent, context->root);
    if (ui_menu_item_ex("Unparent", &(UI_MENU_ITEM_CONFIG){.is_disabled = is_top || entity_handle_equals(row->entity, context->root)})) {
        state->pending.moves = true;
        state->pending.moved = row->entity;
        state->pending.new_parent = context->root;
        state->pending.new_before = ENTITY_HANDLE_INVALID;
    }
    if (ui_menu_item_ex("Delete", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_TRASH_2, .shortcut = "Del", .is_disabled = entity_handle_equals(row->entity, context->root)})) {
        state->pending.deletes = true;
    }
}

// The arrows go from row to row, and close and open them.
static void keys_update(EDIT_CONTEXT* context, PANEL_SCENE_TREE_STATE* state, const PANEL_SCENE_TREE_CONFIG* config, b8 can_change) {
    UI_BOX* list = ui_box_from_id(ui_id_from_label("scene_vlist"));
    b8 is_adding;
    const E_UI_KEY key = ui_list_key(list, config->keys_by_pointer, &is_adding);
    if (key == UI_KEY_NONE || !state->row_count || config->ignores_keys) return;
    u32 at = 0;
    while (at < state->row_count && !(context->selection.count && entity_handle_equals(state->rows[at].entity, context->selection.primary))) ++at;
    const SCENE_TREE_ROW* row = at < state->row_count ? &state->rows[at] : 0;
    u32 to = at;
    if (key == UI_KEY_ENTER) {
        if (row && can_change && !is_adding) panel_scene_tree_rename_begin(context, state, row->entity);
        return;
    } else if (row && key == UI_KEY_LEFT) {
        if (row->has_children && !row->is_collapsed) toggle_collapsed(state, row->entity);
        else for (u32 i = at; i-- > 0;) if (state->rows[i].depth < row->depth) {
            to = i;
            break;
        }
    } else if (row && key == UI_KEY_RIGHT) {
        if (row->has_children && row->is_collapsed) toggle_collapsed(state, row->entity);
        else if (row->has_children && at + 1 < state->row_count) to = at + 1;
    } else {
        to = ui_list_step(key, at, state->row_count, 1, (u32)(list->rect.h / editor_sizes()->control_height));
    }
    engine_request_redraw();
    if (to == at) return;
    if (!is_adding || !row || key == UI_KEY_LEFT || key == UI_KEY_RIGHT) {
        edit_selection_set(context, state->rows[to].entity);
        return;
    }
    // Back over rows that are selected takes them away again.
    for (u32 i = at; i != to;) {
        const u32 next = i < to ? i + 1 : i - 1;
        if (edit_selection_contains(context, state->rows[next].entity)) edit_selection_toggle(context, state->rows[i].entity);
        edit_selection_add(context, state->rows[next].entity);
        i = next;
    }
    edit_host_event(context, EDIT_EVENT_CHOSEN, 0);
}

static void tree_build(EDIT_CONTEXT* context, PANEL_SCENE_TREE_STATE* state, const PANEL_SCENE_TREE_CONFIG* config) {
    SCENE_TREE* tree = context->tree;
    if (!tree) {
        editor_muted(ui_label("No scene is open."));
        return;
    }

    panel_scene_tree_sync(context, state);
    edit_selection_prune(context);
    const b8 can_change = !config->is_readonly && context->undo;
    const b8 has_new_selection = context->selection.count > 0 && (state->wants_selection_shown || !entity_handle_equals(state->shown_selection, context->selection.primary));
    state->wants_selection_shown = false;
    state->shown_selection = context->selection.count > 0 ? context->selection.primary : ENTITY_HANDLE_INVALID;
    if (has_new_selection) selection_unfold(context, state);
    panel_scene_tree_refresh(context, state, config);

    UI_BOX* root = ui_column_begin("scene_tree");
    root->size[UI_AXIS_X] = root->size[UI_AXIS_Y] = UI_GROW(1);
    const UI_THEME* sizes = editor_sizes();
    root->layout.gap = sizes->gap_small;

    // Toolbar: '+' preset button, search box, entity count.
    UI_BOX* bar = ui_row_begin("##tree_toolbar");
    bar->size[UI_AXIS_X] = UI_GROW(1);
    bar->layout.cross_align = UI_ALIGN_CENTER;
    bar->layout.gap = sizes->gap_small;
    if (can_change && editor_icon_button("##tree_add", UI_ICON_PLUS, "Create Entity")) {
        UI_BOX* btn = ui_last_box();
        if (btn) state->add_popup_anchor = (Vector2){{{btn->rect.x, btn->rect.y + btn->rect.h + 2.0f}}};
        ui_popup_open(ui_id_from_label("##tree_add_menu"));
    }
    if (state->wants_add && can_change) {
        const Vector2 at = ui_box_local_pointer(root);
        state->add_popup_anchor = (Vector2){{{root->rect.x + at.x, root->rect.y + at.y}}};
        ui_popup_open(ui_id_from_label("##tree_add_menu"));
    }
    state->wants_add = false;

    if (can_change && ui_menu_begin("##tree_add_menu", state->add_popup_anchor)) {
        ENTITY_HANDLE parent = context->selection.count == 1u ? context->selection.primary : context->root;
        create_menu_items_build(context, state, config, parent);
        ui_menu_end();
    }

    editor_search_build("##scene_search", state->search, sizeof(state->search), "Search entities");
    if (state->search[0] && editor_icon_button("##scene_search_clear", UI_ICON_X, "Clear search")) state->search[0] = 0;
    char count_buf[24];
    YWORLD_STATS stats;
    yworld_stats(tree->world, &stats);
    string_format(count_buf, "%u", config->shows_entity ? state->total_count : stats.entity_count);
    editor_muted(ui_label(count_buf));
    ui_row_end();

    keys_update(context, state, config, can_change);

    // Virtualized entity list.
    const UI_THEME* theme = ui_theme_get();
    const u32 drag_type = edit_drag_type(context);
    char name_buf[128];
    DROP_MARK mark = {0};
    UI_RECT rows = {0};  // of the first one in the window, also if it is scrolled away
    if (!ui_context_get_current()->pointer_down) eyes_end(context, state);
    if (has_new_selection) selection_scroll_to(context, state);
    const UI_ID list_id = ui_id_from_label("scene_vlist");
    const UI_VLIST_RANGE range = ui_vlist_begin("scene_vlist", state->row_count, sizes->control_height, 0.0f);
    UI_BOX* rows_box = ui_box_parent();
    if (rows_box) {
        rows_box->aria = UI_ARIA_TREE;
        rows_box->aria_label = "Scene Tree";
        rows_box->flags |= UI_BOX_FLAG_CLICKABLE;
        editor_tree_style(rows_box);
    }
    for (u32 i = range.first; i < range.last; ++i) {
        const SCENE_TREE_ROW row = state->rows[i];
        if (!yworld_is_alive(tree->world, row.entity)) continue;  // something in a row before removed it
        const b8 is_selected = edit_selection_contains(context, row.entity);
        const b8 is_active = is_selected && entity_handle_equals(context->selection.primary, row.entity);
        const b8 is_renaming = state->rename_active && entity_handle_equals(state->rename_entity, row.entity);
        edit_entity_name(tree, row.entity, name_buf, sizeof(name_buf));

        ui_push_id_u64(edit_entity_pack(row.entity));
        UI_BOX* row_box = ui_box_begin("##entity_row", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
        if (row_box) {
            UI_SIGNAL sig = ui_box_signal(row_box);
            row_box->role = UI_ROLE_NONE;
            row_box->aria = UI_ARIA_TREE_ITEM;
            row_box->aria_index = row.depth + 1u;
            row_box->aria_state = UI_ARIA_CAN_SELECT | (is_selected ? UI_ARIA_SELECTED : 0) |
                                  (row.has_children ? (UI_ARIA_CAN_EXPAND | (row.is_collapsed ? 0 : UI_ARIA_EXPANDED)) : 0);
            row_box->layout.axis = UI_AXIS_X;
            row_box->layout.cross_align = UI_ALIGN_CENTER;
            row_box->layout.gap = sizes->gap_small;
            row_box->size[UI_AXIS_X] = UI_GROW(1);
            row_box->size[UI_AXIS_Y] = UI_FIXED(sizes->control_height);
            row_box->layout.padding = (UI_EDGES){(f32)row.depth * sizes->indent, 0.0f, sizes->gap_small, 0.0f};
            editor_tree_row_style(row_box, is_selected, is_active, sig.hovered && !ui_drag_active());

            // Where something that is dragged would go.
            SCENE_TREE_DROP drop = drop_find(context, state, i, row_box);
            DROP_MARK here = {0};
            if (can_change && config->drop_build && config->drop_build(context, &drop, config->user)) here = (DROP_MARK){.is_shown = true, .drop = drop};
            else if (can_change) drop_look(context, &drop, &here);
            if (here.is_shown) mark = here;
            if (here.is_shown && drop.at == SCENE_TREE_DROP_ON) drop_frame_build(row_box, row.depth);
            // It gets an arrow with its first child.
            const b8 gets_arrow = here.is_shown && !here.changes_nothing && drop.at == SCENE_TREE_DROP_INTO && !row.has_children;
            rows = row_box->rect;
            rows.y -= (f32)i * sizes->control_height;

            editor_tree_lines_build(row.depth, row.lines, row.has_children || gets_arrow);
            // Expand/collapse chevron or spacer.
            b8 chevron_clicked = false;
            if (editor_row_button(row.has_children || gets_arrow ? "##chev" : 0, row.is_collapsed ? UI_ICON_CHEVRON_RIGHT : UI_ICON_CHEVRON_DOWN, is_selected ? theme->button_text : theme->text_muted)) {
                toggle_collapsed(state, row.entity);
                chevron_clicked = true;
            }

            // Entity type icon.
            // The first entity of another scene has its own.
            const b8 is_instance = context->is_document && entity_handle_equals(scene_instance_root(tree, context->root, row.entity), row.entity);
            editor_row_icon(is_instance ? UI_ICON_PACKAGE : entity_icon(tree, row.entity), editor_icon_color(EDITOR_ICON_ENTITY, is_selected ? theme->button_text : theme->text_muted));
            if (is_instance) ui_tooltip(scene_instance_path(tree, context->root, row.entity));


            // Name or inline rename field.
            if (is_renaming) {
                const u32 res = ui_text_input("##rename", state->rename_buf, sizeof(state->rename_buf));
                UI_BOX* input = ui_last_box();
                if (input) {
                    input->size[UI_AXIS_Y] = UI_FIXED(sizes->control_height);
                    if (state->rename_focus_pending) {
                        ui_text_focus_all(input);
                        state->rename_focus_pending = false;
                    } else {
                        b8 escaped = false;
                        u32 kcount = 0;
                        const UI_KEY_EVENT* keys = ui_key_events_get(&kcount);
                        for (u32 k = 0; k < kcount; ++k) {
                            if (keys[k].type == UI_KEY_EVENT_KEY && keys[k].key == UI_KEY_ESCAPE) escaped = true;
                        }
                        if (escaped) {
                            state->rename_active = false;
                            state->rename_entity = ENTITY_HANDLE_INVALID;
                            ui_list_focus_set(list_id);  // the arrows go on from here
                        } else if ((res & UI_TEXT_INPUT_SUBMITTED) || (ui_focus_get() != input->id)) {
                            edit_rename(context, row.entity, state->rename_buf);
                            if (res & UI_TEXT_INPUT_SUBMITTED) ui_list_focus_set(list_id);
                            state->rename_active = false;
                            state->rename_entity = ENTITY_HANDLE_INVALID;
                        }
                    }
                }
            } else {
                editor_row_name(name_buf, !is_selected && row.has_mesh && row.is_hidden ? theme->text_muted : editor_tree_text_color(is_selected, is_active));
            }

            b8 eye_clicked = is_instance && scene_button_build(context, row.entity, is_selected ? theme->button_text : theme->text_muted);
            if (row.has_mesh && can_change) {
                eye_build(context, state, &row, row_box, is_selected ? theme->button_text : row.is_hidden ? theme->text_muted : theme->text);
            }
            if (config->row_build && config->row_build(context, row.entity, config->user)) eye_clicked = true;

            // Row click selection & double-click rename.
            if (!chevron_clicked && !eye_clicked && !is_renaming) {
                if (sig.double_clicked && can_change) {
                    panel_scene_tree_rename_begin(context, state, row.entity);
                } else if (sig.clicked) {
                    const b8 ctrl = input_is_key_pressed(KEY_LCONTROL) || input_is_key_pressed(KEY_RCONTROL);
                    const b8 shift = input_is_key_pressed(KEY_LSHIFT) || input_is_key_pressed(KEY_RSHIFT);
                    if (shift && entity_handle_is_valid(context->selection.primary)) {
                        range_select(context, state, row.entity);
                    } else if (ctrl) {
                        edit_selection_toggle(context, row.entity);
                    } else {
                        edit_selection_set(context, row.entity);
                    }
                } else if (sig.right_clicked) {
                    if (!is_selected) edit_selection_set(context, row.entity);
                    edit_host_event(context, EDIT_EVENT_CHOSEN, 0);  // the menu is for entities
                }
            }

            // Drag & drop reparenting.
            if (!is_renaming && can_change) {
                ui_drag_source(row_box, drag_type, edit_entity_pack(row.entity), name_buf);
                drop_take(context, state, &drop);
            }

            // Right-click context menu.
            if ((can_change || config->entity_menu_build) && ui_context_menu_begin("##entity_ctx", row_box)) {
                if (config->entity_menu_build) config->entity_menu_build(context, row.entity, config->user);
                if (config->entity_menu_build && can_change) ui_separator(0);
                if (can_change) entity_menu_build(context, state, config, &row);
                ui_menu_end();
            }
        }
        ui_box_end();
        ui_pop_id();
    }
    ui_vlist_end();
    // Beside or below the rows: nothing is selected anymore. Enter in the list is no click.
    const UI_SIGNAL rows_signal = ui_box_signal(rows_box);
    b8 is_nothing_clicked = rows_signal.clicked && !rows_signal.activated;

    // Empty-area drop target (reparents to scene root) and root context menu.
    UI_BOX* empty_drop = !can_change ? 0 : ui_box_make("##tree_root_drop", UI_BOX_FLAG_CLICKABLE);
    if (empty_drop) {
        empty_drop->size[UI_AXIS_X] = UI_GROW(1);
        empty_drop->size[UI_AXIS_Y] = UI_FIXED(sizes->control_height);
        // Also below the last row, inside the list.
        UI_BOX* list = ui_box_from_id(list_id);
        is_nothing_clicked |= ui_box_signal(empty_drop).clicked;
        SCENE_TREE_DROP drop = {.box = empty_drop, .parent = context->root};
        const b8 is_in_list = list && ui_box_local_pointer(list).y + list->scroll[UI_AXIS_Y] > (f32)state->row_count * sizes->control_height + sizes->gap_small * 2.0f;
        if (is_in_list && (ui_drop_target_is_over(list, drag_type) || ui_box_local_pointer(list).y < list->rect.h)) drop.box = list;
        if (config->drop_build && config->drop_build(context, &drop, config->user)) mark = (DROP_MARK){.is_shown = true, .drop = drop};
        else drop_look(context, &drop, &mark);
        drop_take(context, state, &drop);
        if (ui_context_menu_begin("##tree_empty_ctx", empty_drop)) {
            create_menu_items_build(context, state, config, context->root);
            ui_separator(0);
            if (ui_menu_item_ex("Paste", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_CLIPBOARD_PASTE, .is_disabled = !edit_can_paste(context)})) {
                // At the end of the scene.
                state->pending.edit = entity_handle_is_valid(context->root) ? TREE_EDIT_PASTE_BELOW : TREE_EDIT_PASTE;
                state->pending.edit_entity = context->root;
            }
            ui_menu_end();
        }
    }

    if (is_nothing_clicked) edit_selection_clear(context);

    const UI_BOX* list_box = ui_box_from_id(list_id);
    if (mark.is_shown && mark.drop.at != SCENE_TREE_DROP_ON && list_box) drop_line_build(state, &mark, root, list_box, state->row_count ? rows : list_box->rect);
    drop_unfold(state, &mark);
    ui_column_end();
    state->eye_y = ui_context_get_current()->pointer.position.y;
}

void panel_scene_tree_build(EDIT_CONTEXT* context, PANEL_SCENE_TREE_STATE* state, const PANEL_SCENE_TREE_CONFIG* config) {
    static const PANEL_SCENE_TREE_CONFIG as_in_editor = {0};
    if (!config) config = &as_in_editor;
    if (config->key) ui_push_id_str(config->key);
    tree_build(context, state, config);
    if (config->key) ui_pop_id();
    pending_execute(context, state);
}
//END Building
#endif  // YUI_YWMAA
