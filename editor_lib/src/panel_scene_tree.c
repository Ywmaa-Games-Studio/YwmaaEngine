#include "panel_scene_tree.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <data_structures/darray.h>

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

#define TREE_ROW_HEIGHT 24.0f
#define TREE_INDENT 16.0f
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

static b8 is_ancestor(const SCENE_TREE* tree, ENTITY_HANDLE maybe_ancestor, ENTITY_HANDLE entity) {
    ENTITY_HANDLE cur = entity;
    while (entity_handle_is_valid(cur)) {
        if (entity_handle_equals(cur, maybe_ancestor)) return true;
        const HIERARCHY_COMP* h = yworld_get(tree->world, cur, tree->hierarchy);
        cur = h ? h->parent : ENTITY_HANDLE_INVALID;
    }
    return false;
}

static b8 has_selected_ancestor(const EDITOR* editor, ENTITY_HANDLE entity) {
    const HIERARCHY_COMP* h = yworld_get(editor->scene_tree->world, entity, editor->scene_tree->hierarchy);
    ENTITY_HANDLE cur = h ? h->parent : ENTITY_HANDLE_INVALID;
    while (entity_handle_is_valid(cur)) {
        if (editor_selection_contains(editor, cur)) return true;
        h = yworld_get(editor->scene_tree->world, cur, editor->scene_tree->hierarchy);
        cur = h ? h->parent : ENTITY_HANDLE_INVALID;
    }
    return false;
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

void panel_scene_tree_reset(PANEL_SCENE_TREE_STATE* state) {
    state->row_count = 0;
    state->collapsed_count = 0;
    state->rename_entity = ENTITY_HANDLE_INVALID;
    state->rename_active = false;
    state->rename_focus_pending = false;
    state->rename_buf[0] = 0;
    state->pending_spawn = false;
    state->pending_reparent = false;
    state->pending_toggle_vis = false;
    state->pending_unparent = false;
    state->pending_delete = false;
    state->pending_revert = ENTITY_HANDLE_INVALID;
    state->pending_add[0] = 0;
}

void panel_scene_tree_destroy(PANEL_SCENE_TREE_STATE* state) {
    if (state->rows) yfree(state->rows);
    if (state->row_parents) yfree(state->row_parents);
    if (state->stack) yfree(state->stack);
    if (state->roots) yfree(state->roots);
    if (state->match_flags) yfree(state->match_flags);
    if (state->action_buf) yfree(state->action_buf);
    if (state->collapsed) yfree(state->collapsed);
    yzero_memory(state, sizeof(*state));
}

void panel_scene_tree_remap(PANEL_SCENE_TREE_STATE* state, const SCENE_UNDO* undo) {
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
//END Lifecycle

//START Actions
static const char* const preset_names[EDITOR_PRESET_COUNT] = {
    "Empty",
    "Mesh",
    "Directional Light",
    "Point Light",
    "Camera",
    "Sound",
};

static const char* const preset_undo_labels[EDITOR_PRESET_COUNT] = {
    "Create Empty",
    "Create Mesh",
    "Create Directional Light",
    "Create Point Light",
    "Create Camera",
    "Create Sound",
};

ENTITY_HANDLE panel_scene_tree_spawn_preset(EDITOR* editor, E_EDITOR_PRESET preset, ENTITY_HANDLE parent) {
    if (!editor || !editor->scene_tree || !editor->scene_undo || !editor->undo_journal) return ENTITY_HANDLE_INVALID;
    if ((u32)preset >= EDITOR_PRESET_COUNT) return ENTITY_HANDLE_INVALID;
    SCENE_TREE* tree = editor->scene_tree;
    YWORLD* world = tree->world;
    if (entity_handle_is_valid(parent) && !yworld_is_alive(world, parent)) parent = ENTITY_HANDLE_INVALID;
    // Next to the scene's first entity, it wouldn't be saved.
    if (editor->owns_scene && !entity_handle_is_valid(parent)) parent = editor->scene_root;

    TRANSFORM_COMP transform = TRANSFORM_COMP_DEFAULT;
    NAME_COMP name = {yname_create(preset_names[preset])};
    COMPONENT_VALUE values[4] = {
        {tree->name, &name},
        {tree->transform, &transform},
        {tree->world_transform, 0},
    };
    u32 count = 3;
    MESH_INSTANCE_COMP mesh = {.mesh = SCENE_BOX_MESH};
    DIRECTIONAL_LIGHT_COMP dir_light = DIRECTIONAL_LIGHT_COMP_DEFAULT;
    POINT_LIGHT_COMP point_light = POINT_LIGHT_COMP_DEFAULT;
    CAMERA_COMP camera = CAMERA_COMP_DEFAULT;

    switch (preset) {
        case EDITOR_PRESET_EMPTY: break;
        case EDITOR_PRESET_MESH: values[count++] = (COMPONENT_VALUE){tree->mesh_instance, &mesh}; break;
        case EDITOR_PRESET_DIR_LIGHT: values[count++] = (COMPONENT_VALUE){tree->directional_light, &dir_light}; break;
        case EDITOR_PRESET_POINT_LIGHT: values[count++] = (COMPONENT_VALUE){tree->point_light, &point_light}; break;
        case EDITOR_PRESET_CAMERA: values[count++] = (COMPONENT_VALUE){tree->camera, &camera}; break;
        case EDITOR_PRESET_SOUND: values[count++] = (COMPONENT_VALUE){tree->audio_source, 0}; break;
        default: break;
    }

    yundo_group_begin(editor->undo_journal, preset_undo_labels[preset]);
    ENTITY_HANDLE entity = yworld_spawn(world, values, count);
    if (entity_handle_is_valid(entity)) {
        if (entity_handle_is_valid(parent)) scene_tree_parent_set(tree, entity, parent);
        scene_undo_spawned(editor->scene_undo, entity);
        editor_selection_set(editor, entity);
    }
    yundo_group_end(editor->undo_journal);
    return entity;
}

b8 panel_scene_tree_rename_commit(EDITOR* editor, ENTITY_HANDLE entity, const char* new_name) {
    if (!editor || !editor->scene_tree || !editor->scene_undo || !editor->undo_journal) return false;
    if (!new_name || !new_name[0]) return false;
    SCENE_TREE* tree = editor->scene_tree;
    YWORLD* world = tree->world;
    if (!yworld_is_alive(world, entity)) return false;

    const NAME_COMP* cur = yworld_get(world, entity, tree->name);
    if (cur && cur->name != YNAME_NONE && strings_equal(yname_string(cur->name), new_name)) return true;

    const yname name_id = yname_create(new_name);
    if (name_id == YNAME_NONE) return false;

    yundo_group_begin(editor->undo_journal, "Rename");
    b8 ok = false;
    if (cur) {
        ok = scene_undo_property_set(editor->scene_undo, entity, tree->name, yname_hash("name"), &name_id);
    } else {
        NAME_COMP comp = {.name = name_id};
        ok = scene_undo_component_add(editor->scene_undo, entity, tree->name, &comp);
    }
    yundo_group_end(editor->undo_journal);
    return ok;
}

void panel_scene_tree_rename_begin(EDITOR* editor, ENTITY_HANDLE entity) {
    if (!editor || !editor->scene_tree || !entity_handle_is_valid(entity)) return;
    if (!yworld_is_alive(editor->scene_tree->world, entity)) return;
    PANEL_SCENE_TREE_STATE* state = &editor->scene_tree_panel;
    state->rename_entity = entity;
    state->rename_active = true;
    state->rename_focus_pending = true;
    editor_entity_display_name(editor->scene_tree, entity, state->rename_buf, sizeof(state->rename_buf));
}

b8 panel_scene_tree_toggle_visibility(EDITOR* editor, ENTITY_HANDLE entity) {
    if (!editor || !editor->scene_tree || !editor->scene_undo || !editor->undo_journal) return false;
    SCENE_TREE* tree = editor->scene_tree;
    YWORLD* world = tree->world;
    if (!yworld_is_alive(world, entity)) return false;

    const yname hidden_prop = yname_hash("is_hidden");
    const MESH_INSTANCE_COMP* own = yworld_get(world, entity, tree->mesh_instance);
    if (own) {
        b8 next = !own->is_hidden;
        yundo_group_begin(editor->undo_journal, "Toggle Visibility");
        b8 ok = scene_undo_property_set(editor->scene_undo, entity, tree->mesh_instance, hidden_prop, &next);
        yundo_group_end(editor->undo_journal);
        return ok;
    }

    // Folder entity: if any descendant mesh is visible, hide all; otherwise show all.
    b8 any_visible = false;
    b8 any_mesh = false;
    for (ENTITY_HANDLE e = scene_tree_next(tree, entity, entity); entity_handle_is_valid(e); e = scene_tree_next(tree, entity, e)) {
        const MESH_INSTANCE_COMP* mesh = yworld_get(world, e, tree->mesh_instance);
        if (!mesh) continue;
        any_mesh = true;
        if (!mesh->is_hidden) any_visible = true;
    }
    if (!any_mesh) return false;
    b8 next = any_visible;
    yundo_group_begin(editor->undo_journal, "Toggle Visibility");
    for (ENTITY_HANDLE e = scene_tree_next(tree, entity, entity); entity_handle_is_valid(e); e = scene_tree_next(tree, entity, e)) {
        if (yworld_has(world, e, tree->mesh_instance)) {
            scene_undo_property_set(editor->scene_undo, e, tree->mesh_instance, hidden_prop, &next);
        }
    }
    yundo_group_end(editor->undo_journal);
    return true;
}

b8 panel_scene_tree_reparent(EDITOR* editor, ENTITY_HANDLE dragged, ENTITY_HANDLE target_parent, ENTITY_HANDLE before_sibling) {
    if (!editor || !editor->scene_tree || !editor->scene_undo || !editor->undo_journal) return false;
    SCENE_TREE* tree = editor->scene_tree;
    YWORLD* world = tree->world;
    PANEL_SCENE_TREE_STATE* state = &editor->scene_tree_panel;

    if (!yworld_is_alive(world, dragged)) return false;
    // Next to the scene's first entity, it wouldn't be saved.
    if (editor->owns_scene && !entity_handle_is_valid(target_parent)) target_parent = editor->scene_root;
    if (entity_handle_is_valid(target_parent) && !yworld_is_alive(world, target_parent)) return false;
    if (entity_handle_is_valid(before_sibling) && !yworld_is_alive(world, before_sibling)) before_sibling = ENTITY_HANDLE_INVALID;

    u32 count = 0;
    if (editor_selection_contains(editor, dragged) && editor->selection.count > 1u) {
        for (u32 i = 0; i < editor->selection.count; ++i) {
            ENTITY_HANDLE e = editor->selection.entities[i];
            if (!yworld_is_alive(world, e) || has_selected_ancestor(editor, e)) continue;
            if (!grow_buf((void**)&state->action_buf, &state->action_capacity, count + 1u, sizeof(ENTITY_HANDLE))) return false;
            state->action_buf[count++] = e;
        }
    } else {
        if (!grow_buf((void**)&state->action_buf, &state->action_capacity, 1u, sizeof(ENTITY_HANDLE))) return false;
        state->action_buf[count++] = dragged;
    }

    b8 moved_any = false;
    yundo_group_begin(editor->undo_journal, "Reparent");
    for (u32 i = 0; i < count; ++i) {
        ENTITY_HANDLE e = state->action_buf[i];
        if (entity_handle_is_valid(target_parent) && is_ancestor(tree, e, target_parent)) continue;
        if (entity_handle_is_valid(before_sibling) && entity_handle_equals(e, before_sibling)) continue;
        b8 ok = entity_handle_is_valid(before_sibling) && entity_handle_is_valid(target_parent)
                    ? scene_undo_parent_set_before(editor->scene_undo, e, target_parent, before_sibling)
                    : scene_undo_parent_set(editor->scene_undo, e, target_parent);
        if (ok) moved_any = true;
    }
    yundo_group_end(editor->undo_journal);
    return moved_any;
}

void panel_scene_tree_delete_selection(EDITOR* editor) {
    if (!editor || !editor->scene_tree || !editor->scene_undo || !editor->undo_journal) return;
    if (editor->selection.count == 0u) return;
    YWORLD* world = editor->scene_tree->world;
    PANEL_SCENE_TREE_STATE* state = &editor->scene_tree_panel;

    u32 count = 0;
    for (u32 i = 0; i < editor->selection.count; ++i) {
        ENTITY_HANDLE e = editor->selection.entities[i];
        if (!yworld_is_alive(world, e) || has_selected_ancestor(editor, e)) continue;
        if (entity_handle_equals(e, editor->scene_root)) continue;
        if (!grow_buf((void**)&state->action_buf, &state->action_capacity, count + 1u, sizeof(ENTITY_HANDLE))) return;
        state->action_buf[count++] = e;
    }
    if (count == 0u) return;

    yundo_group_begin(editor->undo_journal, "Delete");
    for (u32 i = 0; i < count; ++i) {
        if (yworld_is_alive(world, state->action_buf[i])) {
            scene_undo_despawn(editor->scene_undo, state->action_buf[i]);
        }
    }
    yundo_group_end(editor->undo_journal);
    editor_selection_clear(editor);
}
//END Actions

//START Flattening & filtering
void panel_scene_tree_refresh(PANEL_SCENE_TREE_STATE* state, const SCENE_TREE* tree, ENTITY_HANDLE scene_root) {
    state->row_count = 0;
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
            const b8 has_children = h && entity_handle_is_valid(h->first_child);
            const MESH_INSTANCE_COMP* mesh = yworld_get(world, item.entity, tree->mesh_instance);

            const u32 row_idx = full_count++;
            state->rows[row_idx] = (SCENE_TREE_ROW){
                .entity = item.entity,
                .parent = item.parent,
                .depth = item.depth,
                .has_children = has_children,
                .is_collapsed = has_children && is_collapsed(state, item.entity),
                .has_mesh = mesh != 0,
                .is_hidden = mesh ? mesh->is_hidden : true,
            };
            state->row_parents[row_idx] = item.parent_row;

            if (has_children) {
                // Push children in reverse order so first_child is popped first.
                ENTITY_HANDLE child = h->last_child;
                while (entity_handle_is_valid(child)) {
                    if (!grow_buf((void**)&state->stack, &state->stack_capacity, sp + 1u, sizeof(SCENE_TREE_STACK_ITEM))) return;
                    state->stack[sp++] = (SCENE_TREE_STACK_ITEM){.entity = child, .parent = item.entity, .depth = item.depth + 1u, .parent_row = row_idx};
                    const HIERARCHY_COMP* ch = yworld_get(world, child, tree->hierarchy);
                    child = ch ? ch->prev_sibling : ENTITY_HANDLE_INVALID;
                }
            }
        }
    }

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
            editor_entity_display_name(tree, state->rows[i].entity, name_buf, sizeof(name_buf));
            state->match_flags[i] = editor_text_has(name_buf, state->search) ? 1u : 0u;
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
    return UI_ICON_CIRCLE_DOT;
}

static void preset_menu_items_build(PANEL_SCENE_TREE_STATE* state, ENTITY_HANDLE parent) {
    for (u32 i = 0; i < EDITOR_PRESET_COUNT; ++i) {
        const char* icon = UI_ICON_CIRCLE_DOT;
        if (i == EDITOR_PRESET_MESH) icon = UI_ICON_BOX;
        else if (i == EDITOR_PRESET_DIR_LIGHT) icon = UI_ICON_SUN;
        else if (i == EDITOR_PRESET_POINT_LIGHT) icon = UI_ICON_LIGHTBULB;
        else if (i == EDITOR_PRESET_CAMERA) icon = UI_ICON_CAMERA;
        else if (i == EDITOR_PRESET_SOUND) icon = UI_ICON_VOLUME_2;
        if (ui_menu_item_ex(preset_names[i], &(UI_MENU_ITEM_CONFIG){.icon = icon})) {
            state->pending_spawn = true;
            state->pending_preset = (E_EDITOR_PRESET)i;
            state->pending_spawn_parent = parent;
        }
    }
}

static void scene_add_menu_build(EDITOR* editor, ENTITY_HANDLE parent) {
    if (!editor->has_project || !ui_submenu_begin("Scene or Model")) return;
    PANEL_SCENE_TREE_STATE* state = &editor->scene_tree_panel;
    if (!editor->dialog) editor->dialog_entity = parent;
    const char* path = editor_scene_items_build(editor, EDITOR_DIALOG_SCENE_ADD);
    if (path) {
        string_ncopy(state->pending_add, path, sizeof(state->pending_add) - 1);
        state->pending_add_parent = parent;
    }
    ui_submenu_end();
}

// What can be done with an entity that comes from another scene, or could become one.
static void instance_menu_build(EDITOR* editor, ENTITY_HANDLE entity) {
    SCENE_TREE* tree = editor->scene_tree;
    const ENTITY_HANDLE root = scene_instance_root(tree, editor->scene_root, entity);
    if (entity_handle_is_valid(root)) {
        const char* path = scene_instance_path(tree, editor->scene_root, entity);
        const u64 length = strlen(path), ending = sizeof(EDITOR_SCENE_ENDING) - 1;
        const b8 is_scene = length > ending && strings_equal(path + length - ending, EDITOR_SCENE_ENDING);
        if (is_scene && ui_menu_item_ex("Open Its Scene", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_FOLDER_OPEN})) editor_request(editor, EDITOR_REQUEST_SCENE_OPEN, path);
        if (ui_menu_item_ex("Revert All Changes", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_ROTATE_CCW})) editor->scene_tree_panel.pending_revert = root;
    }
    const b8 is_own_scene = entity_handle_equals(entity, editor->scene_root) || asset_id_is_valid(scene_file_id_get(tree, entity));
    if (!is_own_scene && ui_menu_item_ex("Save as Scene...", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_PACKAGE_PLUS})) {
        if (!editor->dialog) editor->dialog_entity = entity;
        editor_dialog_open(editor, EDITOR_DIALOG_BRANCH_SAVE);
    }
    ui_separator(0);
}

static void range_select(EDITOR* editor, ENTITY_HANDLE clicked) {
    const PANEL_SCENE_TREE_STATE* state = &editor->scene_tree_panel;
    i32 a = -1, b = -1;
    for (u32 i = 0; i < state->row_count; ++i) {
        if (entity_handle_equals(state->rows[i].entity, editor->selection.primary)) a = (i32)i;
        if (entity_handle_equals(state->rows[i].entity, clicked)) b = (i32)i;
    }
    if (a < 0 || b < 0) {
        editor_selection_set(editor, clicked);
        return;
    }
    const i32 lo = a < b ? a : b;
    const i32 hi = a < b ? b : a;
    editor_selection_clear(editor);
    editor->assets.is_active = false;
    for (i32 i = lo; i <= hi; ++i) editor_selection_add(editor, state->rows[i].entity);
    editor->selection.primary = clicked;
}

static Color color_lerp(Color a, Color b, f32 t) {
    return (Color){{{
        a.r + (b.r - a.r) * t,
        a.g + (b.g - a.g) * t,
        a.b + (b.b - a.b) * t,
        a.a + (b.a - a.a) * t,
    }}};
}

typedef enum E_TREE_EDIT { TREE_EDIT_NONE = 0, TREE_EDIT_CUT, TREE_EDIT_COPY, TREE_EDIT_PASTE, TREE_EDIT_PASTE_BELOW, TREE_EDIT_DUPLICATE } E_TREE_EDIT;

static void copy_menu_build(EDITOR* editor, ENTITY_HANDLE entity) {
    PANEL_SCENE_TREE_STATE* state = &editor->scene_tree_panel;
    const b8 can_paste = editor_can_paste(editor) && darray_length(editor->clipboard.entities);
    u32 edit = TREE_EDIT_NONE;
    if (ui_menu_item_ex("Cut", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_SCISSORS, .shortcut = "Ctrl+X", .is_disabled = !editor_can_cut(editor)})) edit = TREE_EDIT_CUT;
    if (ui_menu_item_ex("Copy", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_COPY, .shortcut = "Ctrl+C", .is_disabled = !editor_can_copy(editor)})) edit = TREE_EDIT_COPY;
    if (ui_menu_item_ex("Paste", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_CLIPBOARD_PASTE, .shortcut = "Ctrl+V", .is_disabled = !can_paste})) edit = TREE_EDIT_PASTE;
    if (ui_menu_item_ex("Paste as Child", &(UI_MENU_ITEM_CONFIG){.is_disabled = !can_paste})) edit = TREE_EDIT_PASTE_BELOW;
    if (ui_menu_item_ex("Duplicate", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_COPY_PLUS, .shortcut = "Ctrl+D", .is_disabled = !editor_can_duplicate(editor)})) edit = TREE_EDIT_DUPLICATE;
    if (edit == TREE_EDIT_NONE) return;
    state->pending_edit = edit;
    state->pending_edit_entity = entity;
}

static void execute_pending_actions(EDITOR* editor) {
    PANEL_SCENE_TREE_STATE* state = &editor->scene_tree_panel;
    const E_TREE_EDIT edit = (E_TREE_EDIT)state->pending_edit;
    state->pending_edit = TREE_EDIT_NONE;
    if (edit == TREE_EDIT_CUT) editor_cut(editor);
    else if (edit == TREE_EDIT_COPY) editor_copy(editor);
    else if (edit == TREE_EDIT_PASTE) editor_paste(editor);
    else if (edit == TREE_EDIT_PASTE_BELOW) editor_paste_below(editor, state->pending_edit_entity);
    else if (edit == TREE_EDIT_DUPLICATE) editor_duplicate(editor);
    if (state->pending_spawn) {
        state->pending_spawn = false;
        panel_scene_tree_spawn_preset(editor, state->pending_preset, state->pending_spawn_parent);
    }
    if (state->pending_toggle_vis) {
        state->pending_toggle_vis = false;
        panel_scene_tree_toggle_visibility(editor, state->pending_vis_entity);
    }
    if (state->pending_reparent) {
        state->pending_reparent = false;
        panel_scene_tree_reparent(editor, state->pending_dragged, state->pending_target_parent, state->pending_before_sibling);
    }
    if (state->pending_unparent) {
        state->pending_unparent = false;
        panel_scene_tree_reparent(editor, state->pending_unparent_entity, editor->scene_root, ENTITY_HANDLE_INVALID);
    }
    if (state->pending_delete) {
        state->pending_delete = false;
        panel_scene_tree_delete_selection(editor);
    }
    if (entity_handle_is_valid(state->pending_revert)) {
        const ENTITY_HANDLE entity = state->pending_revert;
        state->pending_revert = ENTITY_HANDLE_INVALID;
        editor_instance_revert(editor, entity);
    }
    if (state->pending_add[0]) {
        editor_scene_add(editor, state->pending_add, state->pending_add_parent);
        state->pending_add[0] = 0;
    }
    if (state->pending_drop) {
        state->pending_drop = false;
        editor_assets_drop(editor, state->pending_drop_parent, state->pending_drop_before, 0, (Vector3){0});
    }
}

// What was selected somewhere else, such as in the Viewport or by creating it, comes into view.
static void selection_unfold(EDITOR* editor) {
    PANEL_SCENE_TREE_STATE* state = &editor->scene_tree_panel;
    const SCENE_TREE* tree = editor->scene_tree;
    const HIERARCHY_COMP* node = yworld_get(tree->world, editor->selection.primary, tree->hierarchy);
    while (node && entity_handle_is_valid(node->parent)) {
        if (is_collapsed(state, node->parent)) toggle_collapsed(state, node->parent);
        node = yworld_get(tree->world, node->parent, tree->hierarchy);
    }
}

static void selection_scroll_to(EDITOR* editor) {
    const PANEL_SCENE_TREE_STATE* state = &editor->scene_tree_panel;
    UI_BOX* list = ui_box_from_id(ui_id_from_label("scene_vlist"));
    if (!list || list->rect.h <= 0.0f) return;
    for (u32 i = 0; i < state->row_count; ++i) {
        if (!entity_handle_equals(state->rows[i].entity, editor->selection.primary)) continue;
        const f32 top = (f32)i * TREE_ROW_HEIGHT, scroll = list->scroll[UI_AXIS_Y];
        // One row more, so that one sees that the list goes on. Layout keeps it inside.
        if (top < scroll) ui_scroll_set(list, 0.0f, top - TREE_ROW_HEIGHT);
        else if (top + TREE_ROW_HEIGHT > scroll + list->rect.h) ui_scroll_set(list, 0.0f, top + 2.0f * TREE_ROW_HEIGHT - list->rect.h);
        return;
    }
}

void panel_scene_tree_build(EDITOR* editor) {
    PANEL_SCENE_TREE_STATE* state = &editor->scene_tree_panel;
    SCENE_TREE* tree = editor->scene_tree;
    if (!tree) {
        ui_label("No scene is open.")->style.text_color = ui_theme_get()->text_muted;
        return;
    }

    const b8 has_new_selection = editor->selection.count > 0 && !entity_handle_equals(state->shown_selection, editor->selection.primary);
    state->shown_selection = editor->selection.count > 0 ? editor->selection.primary : ENTITY_HANDLE_INVALID;
    if (has_new_selection) selection_unfold(editor);
    panel_scene_tree_refresh(state, tree, editor->scene_root);

    UI_BOX* root = ui_column_begin("scene_tree");
    root->size[UI_AXIS_X] = root->size[UI_AXIS_Y] = UI_GROW(1);
    root->layout.gap = 4.0f;

    // Toolbar: '+' preset button, search box, entity count.
    UI_BOX* bar = ui_row_begin("##tree_toolbar");
    bar->size[UI_AXIS_X] = UI_GROW(1);
    bar->layout.cross_align = UI_ALIGN_CENTER;
    bar->layout.gap = 4.0f;
    if (ui_button(UI_ICON_PLUS "##tree_add")) {
        UI_BOX* btn = ui_last_box();
        if (btn) state->add_popup_anchor = (Vector2){{{btn->rect.x, btn->rect.y + btn->rect.h + 2.0f}}};
        ui_popup_open(ui_id_from_label("##tree_add_menu"));
    }
    ui_tooltip("Create Entity");
    ui_accessible_name("Create entity");
    if (ui_menu_begin("##tree_add_menu", state->add_popup_anchor)) {
        ENTITY_HANDLE parent = editor->selection.count == 1u ? editor->selection.primary : editor->scene_root;
        preset_menu_items_build(state, parent);
        scene_add_menu_build(editor, parent);
        ui_menu_end();
    }

    ui_label(UI_ICON_SEARCH)->style.text_color = ui_theme_get()->text_muted;
    ui_text_input("##scene_search", state->search, sizeof(state->search));
    ui_accessible_name("Search entities");
    if (state->search[0]) {
        if (ui_button(UI_ICON_X "##scene_search_clear")) state->search[0] = 0;
        ui_tooltip("Clear search");
    }
    char count_buf[24];
    YWORLD_STATS stats;
    yworld_stats(tree->world, &stats);
    string_format(count_buf, "%u", stats.entity_count);
    ui_label(count_buf)->style.text_color = ui_theme_get()->text_muted;
    ui_row_end();

    // Virtualized entity list.
    const UI_THEME* theme = ui_theme_get();
    const Color accent = theme->accent;
    char name_buf[128];
    if (has_new_selection) selection_scroll_to(editor);
    const UI_VLIST_RANGE range = ui_vlist_begin("scene_vlist", state->row_count, TREE_ROW_HEIGHT, 0.0f);
    for (u32 i = range.first; i < range.last; ++i) {
        const SCENE_TREE_ROW row = state->rows[i];
        const b8 is_selected = editor_selection_contains(editor, row.entity);
        const b8 is_renaming = state->rename_active && entity_handle_equals(state->rename_entity, row.entity);
        editor_entity_display_name(tree, row.entity, name_buf, sizeof(name_buf));

        ui_push_id_u64(editor_pack_entity(row.entity));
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
            row_box->layout.gap = 4.0f;
            row_box->size[UI_AXIS_X] = UI_GROW(1);
            row_box->size[UI_AXIS_Y] = UI_FIXED(TREE_ROW_HEIGHT);
            row_box->layout.padding = (UI_EDGES){6.0f + (f32)row.depth * TREE_INDENT, 0.0f, 6.0f, 0.0f};
            row_box->style.background = is_selected ? ui_selected_background() : (sig.hovered ? theme->button_hot : (Color){{{0, 0, 0, 0}}});
            row_box->style.corner_radius = 3.0f;

            // Drop visual feedback.
            b8 drop_before = false;
            if (ui_drop_target_is_over(row_box, EDITOR_DRAG_ENTITY) || (ui_drop_target_is_over(row_box, EDITOR_DRAG_ASSET) && editor_assets_dragged_fits_scene(editor))) {
                const Vector2 local = ui_box_local_pointer(row_box);
                drop_before = local.y < row_box->rect.h * 0.25f;
                row_box->style.border_color = accent;
                row_box->style.border_width = drop_before ? 2.0f : 1.5f;
                if (drop_before) {
                    row_box->style.background = color_lerp(row_box->style.background, accent, 0.12f);
                }
            }

            // Expand/collapse chevron or spacer.
            b8 chevron_clicked = false;
            if (row.has_children) {
                UI_BOX* chev = ui_box_make("##chev", UI_BOX_FLAG_CLICKABLE);
                if (chev) {
                    UI_SIGNAL csig = ui_box_signal(chev);
                    chev->role = UI_ROLE_BUTTON;
                    chev->size[UI_AXIS_X] = UI_FIXED(16.0f);
                    chev->size[UI_AXIS_Y] = UI_FIXED(18.0f);
                    chev->style.font_size = 12.0f;
                    chev->style.text_color = theme->text_muted;
                    chev->style.text_align = UI_TEXT_ALIGN_CENTER;
                    ui_box_text_set(chev, row.is_collapsed ? UI_ICON_CHEVRON_RIGHT : UI_ICON_CHEVRON_DOWN);
                    if (csig.clicked) {
                        toggle_collapsed(state, row.entity);
                        chevron_clicked = true;
                    }
                }
            } else {
                UI_BOX* spacer = ui_box_make("##chev_sp", 0);
                if (spacer) {
                    spacer->size[UI_AXIS_X] = UI_FIXED(16.0f);
                    spacer->size[UI_AXIS_Y] = UI_FIXED(1.0f);
                }
            }

            // Entity type icon.
            // The first entity of another scene has its own.
            const b8 is_instance = editor->owns_scene && entity_handle_equals(scene_instance_root(tree, editor->scene_root, row.entity), row.entity);
            UI_BOX* icon_box = ui_label(is_instance ? UI_ICON_PACKAGE : entity_icon(tree, row.entity));
            if (is_instance) ui_tooltip(scene_instance_path(tree, editor->scene_root, row.entity));
            if (icon_box) {
                icon_box->style.font_size = 13.0f;
                icon_box->style.text_color = is_selected ? theme->button_text : theme->text_muted;
            }

            // Name or inline rename field.
            if (is_renaming) {
                const u32 res = ui_text_input("##rename", state->rename_buf, sizeof(state->rename_buf));
                UI_BOX* input = ui_last_box();
                if (input) {
                    input->size[UI_AXIS_Y] = UI_FIXED(20.0f);
                    input->style.font_size = 13.0f;
                    if (state->rename_focus_pending) {
                        ui_focus_set(input->id);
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
                        } else if ((res & UI_TEXT_INPUT_SUBMITTED) || (ui_focus_get() != input->id)) {
                            panel_scene_tree_rename_commit(editor, row.entity, state->rename_buf);
                            state->rename_active = false;
                            state->rename_entity = ENTITY_HANDLE_INVALID;
                        }
                    }
                }
            } else {
                UI_BOX* label = ui_label(name_buf);
                if (label) {
                    label->size[UI_AXIS_X] = UI_GROW(1);
                    label->style.font_size = 13.0f;
                    label->style.text_max_lines = 1;
                    label->style.text_color = is_selected ? theme->button_text : (row.has_mesh && row.is_hidden ? theme->text_muted : theme->text);
                }
            }

            // Visibility eye toggle.
            b8 eye_clicked = false;
            if (row.has_mesh) {
                UI_BOX* eye = ui_box_make("##eye", UI_BOX_FLAG_CLICKABLE);
                if (eye) {
                    UI_SIGNAL esig = ui_box_signal(eye);
                    eye->role = UI_ROLE_BUTTON;
                    eye->size[UI_AXIS_X] = UI_FIXED(20.0f);
                    eye->size[UI_AXIS_Y] = UI_FIXED(18.0f);
                    eye->style.font_size = 13.0f;
                    eye->style.text_color = row.is_hidden ? theme->text_muted : (is_selected ? theme->button_text : theme->text);
                    eye->style.text_align = UI_TEXT_ALIGN_CENTER;
                    ui_box_text_set(eye, row.is_hidden ? UI_ICON_EYE_OFF : UI_ICON_EYE);
                    ui_tooltip(row.is_hidden ? "Show" : "Hide");
                    ui_accessible_name(row.is_hidden ? "Show" : "Hide");
                    if (esig.clicked) {
                        state->pending_toggle_vis = true;
                        state->pending_vis_entity = row.entity;
                        eye_clicked = true;
                    }
                }
            }

            // Row click selection & double-click rename.
            if (!chevron_clicked && !eye_clicked && !is_renaming) {
                if (sig.double_clicked) {
                    panel_scene_tree_rename_begin(editor, row.entity);
                } else if (sig.clicked) {
                    const b8 ctrl = input_is_key_pressed(KEY_LCONTROL) || input_is_key_pressed(KEY_RCONTROL);
                    const b8 shift = input_is_key_pressed(KEY_LSHIFT) || input_is_key_pressed(KEY_RSHIFT);
                    if (shift && entity_handle_is_valid(editor->selection.primary)) {
                        range_select(editor, row.entity);
                    } else if (ctrl) {
                        editor_selection_toggle(editor, row.entity);
                    } else {
                        editor_selection_set(editor, row.entity);
                    }
                } else if (sig.right_clicked) {
                    if (!is_selected) editor_selection_set(editor, row.entity);
                    editor->assets.is_active = false;  // the menu is for entities
                }
            }

            // Drag & drop reparenting.
            if (!is_renaming) {
                ui_drag_source(row_box, EDITOR_DRAG_ENTITY, editor_pack_entity(row.entity), name_buf);
                u64 dropped_id = 0;
                if (ui_drop_target(row_box, EDITOR_DRAG_ENTITY, &dropped_id)) {
                    const Vector2 local = ui_box_local_pointer(row_box);
                    const b8 before = local.y < row_box->rect.h * 0.25f;
                    state->pending_reparent = true;
                    state->pending_dragged = editor_unpack_entity(dropped_id);
                    if (before && entity_handle_is_valid(row.parent)) {
                        state->pending_target_parent = row.parent;
                        state->pending_before_sibling = row.entity;
                    } else if (before && !entity_handle_is_valid(row.parent)) {
                        state->pending_target_parent = ENTITY_HANDLE_INVALID;
                        state->pending_before_sibling = ENTITY_HANDLE_INVALID;
                    } else {
                        state->pending_target_parent = row.entity;
                        state->pending_before_sibling = ENTITY_HANDLE_INVALID;
                    }
                }
            }

            ASSET_INFO over;
            if (ui_drop_target_is_over(row_box, EDITOR_DRAG_ASSET) && editor_assets_dragged_find(editor, ASSET_TYPE_MATERIAL, &over)) editor_preview_material(editor, row.entity, YNAME_NONE, over.id);

            // Scenes and models from the Asset Browser go below an entity or before it, a material on it.
            u64 dropped_asset = 0;
            if (ui_drop_target(row_box, EDITOR_DRAG_ASSET, &dropped_asset)) {
                const b8 before = ui_box_local_pointer(row_box).y < row_box->rect.h * 0.25f && entity_handle_is_valid(row.parent);
                ASSET_INFO info;
                const b8 is_material = editor_assets_dragged_find(editor, ASSET_TYPE_MATERIAL, &info);
                state->pending_drop = true;
                state->pending_drop_parent = before && !is_material ? row.parent : row.entity;
                state->pending_drop_before = before && !is_material ? row.entity : ENTITY_HANDLE_INVALID;
            }

            // Right-click context menu.
            if (ui_context_menu_begin("##entity_ctx", row_box)) {
                if (ui_submenu_begin("Create Child")) {
                    preset_menu_items_build(state, row.entity);
                    scene_add_menu_build(editor, row.entity);
                    ui_submenu_end();
                }
                ui_separator(0);
                if (editor->owns_scene) instance_menu_build(editor, row.entity);
                if (ui_menu_item_ex("Rename", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_PENCIL, .shortcut = "F2", .is_disabled = editor->selection.count != 1u})) {
                    panel_scene_tree_rename_begin(editor, row.entity);
                }
                copy_menu_build(editor, row.entity);
                const b8 is_top = !entity_handle_is_valid(row.parent) || entity_handle_equals(row.parent, editor->scene_root);
                if (ui_menu_item_ex("Unparent", &(UI_MENU_ITEM_CONFIG){.is_disabled = is_top || entity_handle_equals(row.entity, editor->scene_root)})) {
                    state->pending_unparent = true;
                    state->pending_unparent_entity = row.entity;
                }
                if (ui_menu_item_ex("Delete", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_TRASH_2, .shortcut = "Del", .is_disabled = entity_handle_equals(row.entity, editor->scene_root)})) {
                    state->pending_delete = true;
                }
                ui_menu_end();
            }
        }
        ui_box_end();
        ui_pop_id();
    }
    ui_vlist_end();

    // Empty-area drop target (reparents to scene root) and root context menu.
    UI_BOX* empty_drop = ui_box_make("##tree_root_drop", UI_BOX_FLAG_CLICKABLE);
    if (empty_drop) {
        empty_drop->size[UI_AXIS_X] = UI_GROW(1);
        empty_drop->size[UI_AXIS_Y] = UI_FIXED(28.0f);
        if (ui_drop_target_is_over(empty_drop, EDITOR_DRAG_ENTITY) || (ui_drop_target_is_over(empty_drop, EDITOR_DRAG_ASSET) && editor_assets_dragged_fits_scene(editor))) {
            empty_drop->style.border_color = accent;
            empty_drop->style.border_width = 1.0f;
            empty_drop->style.background = color_lerp((Color){{{0, 0, 0, 0}}}, accent, 0.12f);
        }
        u64 dropped_id = 0;
        if (ui_drop_target(empty_drop, EDITOR_DRAG_ENTITY, &dropped_id)) {
            state->pending_reparent = true;
            state->pending_dragged = editor_unpack_entity(dropped_id);
            state->pending_target_parent = editor->scene_root;
            state->pending_before_sibling = ENTITY_HANDLE_INVALID;
        }
        if (ui_drop_target(empty_drop, EDITOR_DRAG_ASSET, &dropped_id)) {
            state->pending_drop = true;
            state->pending_drop_parent = editor->scene_root;
            state->pending_drop_before = ENTITY_HANDLE_INVALID;
        }
        if (ui_context_menu_begin("##tree_empty_ctx", empty_drop)) {
            preset_menu_items_build(state, editor->scene_root);
            scene_add_menu_build(editor, editor->scene_root);
            const b8 can_paste = editor_can_paste(editor) && darray_length(editor->clipboard.entities);
            ui_separator(0);
            if (ui_menu_item_ex("Paste", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_CLIPBOARD_PASTE, .is_disabled = !can_paste})) {
                // At the end of the scene.
                state->pending_edit = entity_handle_is_valid(editor->scene_root) ? TREE_EDIT_PASTE_BELOW : TREE_EDIT_PASTE;
                state->pending_edit_entity = editor->scene_root;
            }
            ui_menu_end();
        }
    }

    ui_column_end();

    execute_pending_actions(editor);
}
//END Building
#endif  // YUI_YWMAA
