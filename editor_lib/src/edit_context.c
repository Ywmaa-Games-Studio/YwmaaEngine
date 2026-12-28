#include "edit_context.h"

#ifdef YUI_YWMAA
#include <core/engine.h>
#include <core/logger.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <core/ystring.h>
#include <data_structures/darray.h>
#include <math/ymath.h>
#include <ui/ui_core.h>

#include <ctype.h>

//START Opening and closing
b8 edit_context_open(EDIT_CONTEXT* context, SCENE_TREE* tree, ENTITY_HANDLE root, b8 is_document) {
    edit_context_close(context);
    if (!tree) return false;
    if (tree->undo) {
        PRINT_ERROR("Only one EDIT_CONTEXT at a time can edit a scene tree.");
        return false;
    }
    YUNDO* journal = yundo_create(0);
    SCENE_UNDO* undo = journal ? scene_undo_create(tree, journal) : 0;
    if (!undo) {
        if (journal) yundo_destroy(journal);
        PRINT_ERROR("Failed to attach undo journal to the scene tree.");
        return false;
    }
    context->tree = tree;
    context->root = root;
    context->is_document = is_document;
    context->journal = journal;
    context->undo = undo;
    yundo_saved_set(journal);
    return true;
}

void edit_context_close(EDIT_CONTEXT* context) {
    if (context->tree) edit_finish(context);
    for (u32 i = 0; context->copied && i < darray_length(context->copied); ++i) scene_copy_tree_forget(context->copied[i]);
    // Before its journal and its tree, which would touch it.
    if (context->undo) scene_undo_destroy(context->undo);
    if (context->journal) yundo_destroy(context->journal);
    context->undo = 0;
    context->journal = 0;
    context->tree = 0;
    context->root = ENTITY_HANDLE_INVALID;
    context->is_document = false;
    edit_selection_clear(context);
    ++context->scene_revision;
}

void edit_context_destroy(EDIT_CONTEXT* context) {
    edit_context_close(context);
    edit_copied_clear(context);
    if (context->copied) darray_destroy(context->copied);
    if (context->selection.entities) yfree(context->selection.entities);
    edit_assets_destroy(&context->assets);
    *context = (EDIT_CONTEXT){0};
}
//END Opening and closing

//START Selection
void edit_selection_clear(EDIT_CONTEXT* context) {
    context->selection.count = 0;
    context->selection.primary = ENTITY_HANDLE_INVALID;
}

b8 edit_selection_contains(const EDIT_CONTEXT* context, ENTITY_HANDLE entity) {
    if (!entity_handle_is_valid(entity)) return false;
    for (u32 i = 0; i < context->selection.count; ++i) {
        if (entity_handle_equals(context->selection.entities[i], entity)) return true;
    }
    return false;
}

static b8 selection_reserve(EDIT_SELECTION* selection, u32 needed) {
    if (needed <= selection->capacity) return true;
    u32 capacity = selection->capacity ? selection->capacity * 2u : 16u;
    while (capacity < needed) capacity *= 2u;
    ENTITY_HANDLE* grown = yreallocate(selection->entities, (u64)selection->capacity * sizeof(ENTITY_HANDLE), (u64)capacity * sizeof(ENTITY_HANDLE), MEMORY_TAG_GAME);
    if (!grown) return false;
    selection->entities = grown;
    selection->capacity = capacity;
    return true;
}

void edit_selection_add(EDIT_CONTEXT* context, ENTITY_HANDLE entity) {
    if (!entity_handle_is_valid(entity) || !context->tree || !yworld_is_alive(context->tree->world, entity)) return;
    if (!edit_selection_contains(context, entity)) {
        if (!selection_reserve(&context->selection, context->selection.count + 1u)) return;
        context->selection.entities[context->selection.count++] = entity;
    }
    context->selection.primary = entity;
}

void edit_selection_set(EDIT_CONTEXT* context, ENTITY_HANDLE entity) {
    edit_selection_clear(context);
    edit_selection_add(context, entity);
    edit_host_event(context, EDIT_EVENT_CHOSEN, 0);
}

void edit_selection_toggle(EDIT_CONTEXT* context, ENTITY_HANDLE entity) {
    if (!entity_handle_is_valid(entity)) return;
    EDIT_SELECTION* selection = &context->selection;
    u32 at = 0;
    while (at < selection->count && !entity_handle_equals(selection->entities[at], entity)) ++at;
    if (at == selection->count) {
        edit_selection_add(context, entity);
    } else {
        for (u32 i = at + 1u; i < selection->count; ++i) selection->entities[i - 1u] = selection->entities[i];
        --selection->count;
        if (entity_handle_equals(selection->primary, entity)) selection->primary = selection->count ? selection->entities[selection->count - 1u] : ENTITY_HANDLE_INVALID;
    }
    edit_host_event(context, EDIT_EVENT_CHOSEN, 0);
}

void edit_selection_prune(EDIT_CONTEXT* context) {
    if (!context->tree) {
        edit_selection_clear(context);
        return;
    }
    const YWORLD* world = context->tree->world;
    EDIT_SELECTION* selection = &context->selection;
    u32 out = 0;
    for (u32 i = 0; i < selection->count; ++i) {
        if (yworld_is_alive(world, selection->entities[i])) selection->entities[out++] = selection->entities[i];
    }
    selection->count = out;
    if (!yworld_is_alive(world, selection->primary)) selection->primary = out ? selection->entities[out - 1u] : ENTITY_HANDLE_INVALID;
}

// Entities that were removed and came back have other handles.
static void selection_remap(EDIT_CONTEXT* context) {
    EDIT_SELECTION* selection = &context->selection;
    const u32 count = selection->count;
    const ENTITY_HANDLE primary = scene_undo_entity_now(context->undo, selection->primary);
    selection->count = 0;
    for (u32 i = 0; i < count; ++i) {
        const ENTITY_HANDLE now = scene_undo_entity_now(context->undo, selection->entities[i]);
        if (entity_handle_is_valid(now) && !edit_selection_contains(context, now)) selection->entities[selection->count++] = now;
    }
    selection->primary = entity_handle_is_valid(primary) ? primary : selection->count ? selection->entities[selection->count - 1u] : ENTITY_HANDLE_INVALID;
}
//END Selection

//START Undo
void edit_drag_end(EDIT_CONTEXT* context) {
    if (context->drag_box && context->journal && yundo_is_in_group(context->journal)) yundo_group_end(context->journal);
    context->drag_box = 0;
}

void edit_drag_begin(EDIT_CONTEXT* context, u64 box, const char* label) {
    if (context->drag_box != box) edit_drag_end(context);
    if (!context->journal) return;
    yundo_group_begin(context->journal, label);
    context->drag_box = box;
}

b8 edit_drag_continue(EDIT_CONTEXT* context, const UI_BOX* box, const char* label) {
    if (!box) return false;
    if (ui_box_signal(box).edit_started) edit_drag_begin(context, box->id, label);
    return context->drag_box == box->id && context->journal && yundo_is_in_group(context->journal);
}

void edit_drag_commit(EDIT_CONTEXT* context, const UI_BOX* box) {
    if (box && context->drag_box == box->id && ui_box_signal(box).edit_committed) edit_drag_end(context);
}

void edit_drag_end_if_over(EDIT_CONTEXT* context) {
    if (context->drag_box && !ui_edit_is_active((UI_ID)context->drag_box)) edit_drag_end(context);
}

void edit_finish(EDIT_CONTEXT* context) {
    edit_host_event(context, EDIT_EVENT_FINISH, 0);
    edit_drag_end(context);
    ++context->finish_revision;
}

static b8 undo_or_redo(EDIT_CONTEXT* context, b8 is_redo) {
    if (!context->journal || !context->undo) return false;
    edit_finish(context);
    if (!(is_redo ? yundo_redo(context->journal) : yundo_undo(context->journal))) return false;
    if (entity_handle_is_valid(context->root)) context->root = scene_undo_entity_now(context->undo, context->root);
    selection_remap(context);
    ++context->undo_revision;
    engine_request_redraw();
    return true;
}

b8 edit_undo(EDIT_CONTEXT* context) {
    return undo_or_redo(context, false);
}

b8 edit_redo(EDIT_CONTEXT* context) {
    return undo_or_redo(context, true);
}
//END Undo

//START Changes
static b8 can_change(const EDIT_CONTEXT* context) {
    return context && context->tree && context->undo && context->journal;
}

static const HIERARCHY_COMP* links_get(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    return yworld_get(tree->world, entity, tree->hierarchy);
}

static b8 is_ancestor(const SCENE_TREE* tree, ENTITY_HANDLE ancestor, ENTITY_HANDLE entity) {
    while (entity_handle_is_valid(entity)) {
        if (entity_handle_equals(entity, ancestor)) return true;
        const HIERARCHY_COMP* links = links_get(tree, entity);
        entity = links ? links->parent : ENTITY_HANDLE_INVALID;
    }
    return false;
}

static b8 has_selected_ancestor(const EDIT_CONTEXT* context, ENTITY_HANDLE entity) {
    const HIERARCHY_COMP* links = links_get(context->tree, entity);
    while (links && entity_handle_is_valid(links->parent)) {
        if (edit_selection_contains(context, links->parent)) return true;
        links = links_get(context->tree, links->parent);
    }
    return false;
}

// Those that aren't below another one. Free it with yfree.
static ENTITY_HANDLE* selected_tops(const EDIT_CONTEXT* context, u32* out_count) {
    ENTITY_HANDLE* tops = yallocate(sizeof(ENTITY_HANDLE) * (context->selection.count + 1u), MEMORY_TAG_GAME);
    *out_count = 0;
    for (u32 i = 0; tops && i < context->selection.count; ++i) {
        const ENTITY_HANDLE entity = context->selection.entities[i];
        if (yworld_is_alive(context->tree->world, entity) && !has_selected_ancestor(context, entity)) tops[(*out_count)++] = entity;
    }
    return tops;
}

static const char* const preset_names[EDIT_PRESET_COUNT] = {
    "Empty",
    "Mesh",
    "Directional Light",
    "Point Light",
    "Camera",
    "Sound",
    "Text",
};

static const char* const preset_undo_labels[EDIT_PRESET_COUNT] = {
    "Create Empty",
    "Create Mesh",
    "Create Directional Light",
    "Create Point Light",
    "Create Camera",
    "Create Sound",
    "Create Text",
};

const char* edit_preset_name(E_EDIT_PRESET preset) {
    return (u32)preset < EDIT_PRESET_COUNT ? preset_names[preset] : "";
}

ENTITY_HANDLE edit_create(EDIT_CONTEXT* context, E_EDIT_PRESET preset, ENTITY_HANDLE parent) {
    return edit_create_at(context, preset, parent, 0);
}

ENTITY_HANDLE edit_create_at(EDIT_CONTEXT* context, E_EDIT_PRESET preset, ENTITY_HANDLE parent, const Vector3* position) {
    if (!can_change(context)) return ENTITY_HANDLE_INVALID;
    if ((u32)preset >= EDIT_PRESET_COUNT) return ENTITY_HANDLE_INVALID;
    SCENE_TREE* tree = context->tree;
    YWORLD* world = tree->world;
    if (entity_handle_is_valid(parent) && !yworld_is_alive(world, parent)) parent = ENTITY_HANDLE_INVALID;
    // Next to the scene's first entity, it wouldn't be saved.
    if (context->is_document && !entity_handle_is_valid(parent)) parent = context->root;

    TRANSFORM_COMP transform = TRANSFORM_COMP_DEFAULT;
    if (position) {
        const WORLD_TRANSFORM_COMP* above = entity_handle_is_valid(parent) ? yworld_get(world, parent, tree->world_transform) : 0;
        transform.position = above ? Vector3_transform(*position, Matrice4_inverse(above->matrix)) : *position;
    }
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
    // So that there is something to see.
    TEXT_COMP text = TEXT_COMP_DEFAULT;
    string_ncopy(text.text, "Text", sizeof(text.text) - 1);

    switch (preset) {
        case EDIT_PRESET_EMPTY: break;
        case EDIT_PRESET_MESH: values[count++] = (COMPONENT_VALUE){tree->mesh_instance, &mesh}; break;
        case EDIT_PRESET_DIR_LIGHT: values[count++] = (COMPONENT_VALUE){tree->directional_light, &dir_light}; break;
        case EDIT_PRESET_POINT_LIGHT: values[count++] = (COMPONENT_VALUE){tree->point_light, &point_light}; break;
        case EDIT_PRESET_CAMERA: values[count++] = (COMPONENT_VALUE){tree->camera, &camera}; break;
        case EDIT_PRESET_SOUND: values[count++] = (COMPONENT_VALUE){tree->audio_source, 0}; break;
        case EDIT_PRESET_TEXT: values[count++] = (COMPONENT_VALUE){tree->text, &text}; break;
        default: break;
    }

    yundo_group_begin(context->journal, preset_undo_labels[preset]);
    ENTITY_HANDLE entity = yworld_spawn(world, values, count);
    if (entity_handle_is_valid(entity)) {
        if (entity_handle_is_valid(parent)) scene_tree_parent_set(tree, entity, parent);
        scene_undo_spawned(context->undo, entity);
        edit_selection_set(context, entity);
    }
    yundo_group_end(context->journal);
    return entity;
}

b8 edit_rename(EDIT_CONTEXT* context, ENTITY_HANDLE entity, const char* name) {
    if (!can_change(context)) return false;
    if (!name || !name[0]) return false;
    SCENE_TREE* tree = context->tree;
    YWORLD* world = tree->world;
    if (!yworld_is_alive(world, entity)) return false;

    const NAME_COMP* cur = yworld_get(world, entity, tree->name);
    if (cur && cur->name != YNAME_NONE && strings_equal(yname_string(cur->name), name)) return true;

    const yname name_id = yname_create(name);
    if (name_id == YNAME_NONE) return false;

    yundo_group_begin(context->journal, "Rename");
    b8 ok = false;
    if (cur) {
        ok = scene_undo_property_set(context->undo, entity, tree->name, yname_hash("name"), &name_id);
    } else {
        NAME_COMP comp = {.name = name_id};
        ok = scene_undo_component_add(context->undo, entity, tree->name, &comp);
    }
    yundo_group_end(context->journal);
    return ok;
}

b8 edit_visibility_set(EDIT_CONTEXT* context, ENTITY_HANDLE entity, b8 is_hidden) {
    if (!can_change(context)) return false;
    SCENE_TREE* tree = context->tree;
    YWORLD* world = tree->world;
    if (!yworld_is_alive(world, entity)) return false;
    const yname hidden_prop = yname_hash("is_hidden");
    const b8 is_own = yworld_has(world, entity, tree->mesh_instance);
    b8 has_any = false;
    yundo_group_begin(context->journal, is_hidden ? "Hide" : "Show");
    for (ENTITY_HANDLE e = is_own ? entity : scene_tree_next(tree, entity, entity); entity_handle_is_valid(e); e = is_own ? ENTITY_HANDLE_INVALID : scene_tree_next(tree, entity, e)) {
        const MESH_INSTANCE_COMP* mesh = yworld_get(world, e, tree->mesh_instance);
        if (mesh && mesh->is_hidden != is_hidden) has_any |= scene_undo_property_set(context->undo, e, tree->mesh_instance, hidden_prop, &is_hidden);
    }
    yundo_group_end(context->journal);
    return has_any;
}

b8 edit_visibility_toggle(EDIT_CONTEXT* context, ENTITY_HANDLE entity) {
    if (!can_change(context) || !yworld_is_alive(context->tree->world, entity)) return false;
    const SCENE_TREE* tree = context->tree;
    const MESH_INSTANCE_COMP* own = yworld_get(tree->world, entity, tree->mesh_instance);
    if (own) return edit_visibility_set(context, entity, !own->is_hidden);
    // Without a mesh: if anything below it is visible, all are hidden, otherwise all shown.
    b8 any_visible = false;
    for (ENTITY_HANDLE e = scene_tree_next(tree, entity, entity); entity_handle_is_valid(e); e = scene_tree_next(tree, entity, e)) {
        const MESH_INSTANCE_COMP* mesh = yworld_get(tree->world, e, tree->mesh_instance);
        any_visible |= mesh && !mesh->is_hidden;
    }
    return edit_visibility_set(context, entity, any_visible);
}

b8 edit_can_reparent(const EDIT_CONTEXT* context, ENTITY_HANDLE entity, ENTITY_HANDLE parent) {
    if (!can_change(context) || !yworld_is_alive(context->tree->world, entity) || entity_handle_equals(entity, context->root)) return false;
    const b8 has_several = context->selection.count > 1u && edit_selection_contains(context, entity);
    // One of several that can go there is enough.
    for (u32 i = 0; i < (has_several ? context->selection.count : 1u); ++i) {
        const ENTITY_HANDLE one = has_several ? context->selection.entities[i] : entity;
        if (!entity_handle_is_valid(parent) || (!entity_handle_equals(one, parent) && !is_ancestor(context->tree, one, parent))) return true;
    }
    return false;
}

b8 edit_reparent(EDIT_CONTEXT* context, ENTITY_HANDLE entity, ENTITY_HANDLE parent, ENTITY_HANDLE before) {
    if (!can_change(context)) return false;
    SCENE_TREE* tree = context->tree;
    YWORLD* world = tree->world;
    if (!yworld_is_alive(world, entity)) return false;
    // Next to the scene's first entity, it wouldn't be saved.
    if (context->is_document && !entity_handle_is_valid(parent)) parent = context->root;
    if (entity_handle_is_valid(parent) && !yworld_is_alive(world, parent)) return false;
    if (entity_handle_is_valid(before) && !yworld_is_alive(world, before)) before = ENTITY_HANDLE_INVALID;

    u32 count = 1;
    ENTITY_HANDLE* all = context->selection.count > 1u && edit_selection_contains(context, entity) ? selected_tops(context, &count) : 0;
    // The first one after them that stays where it is.
    for (u32 i = 0; i < count && entity_handle_is_valid(before);) {
        const HIERARCHY_COMP* links = entity_handle_equals(all ? all[i] : entity, before) ? yworld_get(world, before, tree->hierarchy) : 0;
        if (links) before = links->next_sibling;
        i = links ? 0 : i + 1;
    }
    b8 is_moved = false;
    yundo_group_begin(context->journal, "Reparent");
    for (u32 i = 0; i < count; ++i) {
        const ENTITY_HANDLE one = all ? all[i] : entity;
        if (entity_handle_is_valid(parent) && is_ancestor(tree, one, parent)) continue;
        if (entity_handle_is_valid(before) && entity_handle_equals(one, before)) continue;
        is_moved |= entity_handle_is_valid(before) && entity_handle_is_valid(parent) ? scene_undo_parent_set_before(context->undo, one, parent, before) : scene_undo_parent_set(context->undo, one, parent);
    }
    yundo_group_end(context->journal);
    if (all) yfree(all);
    return is_moved;
}

void edit_selection_delete(EDIT_CONTEXT* context) {
    if (!can_change(context) || !context->selection.count) return;
    u32 count = 0, removed = 0;
    ENTITY_HANDLE* all = selected_tops(context, &count);
    if (!all) return;
    for (u32 i = 0; i < count; ++i) if (!entity_handle_equals(all[i], context->root)) all[removed++] = all[i];
    if (removed) {
        yundo_group_begin(context->journal, "Delete");
        for (u32 i = 0; i < removed; ++i) if (yworld_is_alive(context->tree->world, all[i])) scene_undo_despawn(context->undo, all[i]);
        yundo_group_end(context->journal);
        edit_selection_clear(context);
    }
    yfree(all);
}

b8 edit_instance_revert(EDIT_CONTEXT* context, ENTITY_HANDLE instance_root) {
    if (!can_change(context) || !context->is_document) return false;
    edit_finish(context);
    yundo_group_begin(context->journal, "Revert All");
    const b8 ok = scene_undo_instance_revert(context->undo, context->root, instance_root);
    yundo_group_end(context->journal);
    ++context->undo_revision;
    edit_selection_prune(context);
    return ok;
}
//END Changes

//START For panes
b8 edit_host_can(const EDIT_CONTEXT* context, E_EDIT_REQUEST kind) {
    return context->host.request && (context->host.requests & kind) != 0;
}

void edit_host_request(EDIT_CONTEXT* context, EDIT_REQUEST request) {
    if (edit_host_can(context, request.kind)) context->host.request(context, &request, context->host.user);
}

void edit_host_event(EDIT_CONTEXT* context, E_EDIT_EVENT event, const char* text) {
    if (context->host.event) context->host.event(context, event, text, context->host.user);
}

u32 edit_drag_type(const EDIT_CONTEXT* context) {
    const u64 mixed = (u64)context->tree * 0x9E3779B97F4A7C15ull;
    return (u32)(mixed >> 32) | 1u;  // 0 is no type
}

b8 edit_text_has(const char* text, const char* part) {
    if (!part[0]) return true;
    for (; *text; ++text) {
        u32 i = 0;
        while (part[i] && tolower((u8)text[i]) == tolower((u8)part[i])) ++i;
        if (!part[i]) return true;
    }
    return false;
}

void edit_entity_name(const SCENE_TREE* tree, ENTITY_HANDLE entity, char* out_name, u32 capacity) {
    if (!out_name || capacity == 0) return;
    out_name[0] = 0;
    if (!tree || !entity_handle_is_valid(entity) || !yworld_is_alive(tree->world, entity)) return;
    const NAME_COMP* name = yworld_get(tree->world, entity, tree->name);
    if (name && name->name != YNAME_NONE) {
        const char* str = yname_string(name->name);
        if (str && str[0]) {
            string_ncopy(out_name, str, capacity - 1u);
            out_name[capacity - 1u] = 0;
            return;
        }
    }
    const char* fallback = 0;
    if (yworld_has(tree->world, entity, tree->camera)) fallback = "Camera";
    else if (yworld_has(tree->world, entity, tree->directional_light)) fallback = "Directional Light";
    else if (yworld_has(tree->world, entity, tree->point_light)) fallback = "Point Light";
    else if (yworld_has(tree->world, entity, tree->mesh_instance)) fallback = "Mesh";
    else if (yworld_has(tree->world, entity, tree->sky)) fallback = "Sky";
    else if (yworld_has(tree->world, entity, tree->audio_source)) fallback = "Sound";
    else if (yworld_has(tree->world, entity, tree->picture_effect)) fallback = "Picture Effect";
    else if (yworld_has(tree->world, entity, tree->text)) fallback = "Text";
    else if (yworld_has(tree->world, entity, tree->area_switch)) fallback = "Area Switch";
    if (fallback) {
        string_ncopy(out_name, fallback, capacity - 1u);
        out_name[capacity - 1u] = 0;
    } else {
        string_format(out_name, "Entity %u", entity.index);
    }
}
//END For panes
#endif  // YUI_YWMAA
