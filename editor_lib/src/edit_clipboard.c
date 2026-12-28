#include "edit_context.h"

#ifdef YUI_YWMAA
#include <core/engine.h>
#include <core/yname.h>
#include <data_structures/darray.h>
#include <ui/ui_widgets.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const HIERARCHY_COMP* links_get(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    return yworld_get(tree->world, entity, tree->hierarchy);
}

static ENTITY_HANDLE parent_of(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    const HIERARCHY_COMP* links = links_get(tree, entity);
    return links ? links->parent : ENTITY_HANDLE_INVALID;
}

static ENTITY_HANDLE next_of(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    const HIERARCHY_COMP* links = links_get(tree, entity);
    return links ? links->next_sibling : ENTITY_HANDLE_INVALID;
}

static b8 is_scene_root(const EDIT_CONTEXT* context, ENTITY_HANDLE entity) {
    return entity_handle_is_valid(context->root) && entity_handle_equals(entity, context->root);
}

static b8 has_more_than_root(const EDIT_CONTEXT* context) {
    for (u32 i = 0; i < context->selection.count; ++i) if (!is_scene_root(context, context->selection.entities[i])) return true;
    return false;
}

// The entities at the top that have something selected in them. The context's scene has one, a game's can have many. A darray.
static ENTITY_HANDLE* roots_find(const EDIT_CONTEXT* context) {
    ENTITY_HANDLE* roots = darray_create(ENTITY_HANDLE);
    for (u32 i = 0; i < context->selection.count; ++i) {
        ENTITY_HANDLE root = context->selection.entities[i];
        if (!yworld_is_alive(context->tree->world, root)) continue;
        for (ENTITY_HANDLE above = root; entity_handle_is_valid(above); above = parent_of(context->tree, above)) root = above;
        b8 is_known = false;
        for (u32 k = 0; k < darray_length(roots) && !is_known; ++k) is_known = entity_handle_equals(roots[k], root);
        if (!is_known) darray_push(roots, root);
    }
    return roots;
}

// Selected ones that aren't below another one, in the order of the scene, as SCENE_COPY has them. A darray.
static ENTITY_HANDLE* tops_find(const EDIT_CONTEXT* context, ENTITY_HANDLE root, b8 with_root) {
    ENTITY_HANDLE* tops = darray_create(ENTITY_HANDLE);
    const SCENE_TREE* tree = context->tree;
    for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity); entity = scene_tree_next(tree, root, entity)) {
        if (!edit_selection_contains(context, entity) || (!with_root && is_scene_root(context, entity))) continue;
        // Without the scene's first entity, what is below it counts.
        b8 is_below = false;
        for (ENTITY_HANDLE above = parent_of(tree, entity); entity_handle_is_valid(above) && !is_below; above = parent_of(tree, above)) {
            is_below = edit_selection_contains(context, above) && (with_root || !is_scene_root(context, above));
        }
        if (!is_below) darray_push(tops, entity);
    }
    return tops;
}

static b8 has_sibling_named(const SCENE_TREE* tree, ENTITY_HANDLE entity, const char* wanted) {
    const HIERARCHY_COMP* parent = links_get(tree, parent_of(tree, entity));
    if (!parent) {
        // In a running game the scene has no first entity, so the others beside it are all those without a parent.
        b8 found = false;
        YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->name}});
        while (yquery_next(&query)) {
            const NAME_COMP* names = yquery_column(&query, tree->name);
            for (u32 i = 0; i < query.count && !found; ++i) {
                found = names[i].name != YNAME_NONE && !entity_handle_equals(query.entities[i], entity) && strcmp(yname_string(names[i].name), wanted) == 0 && !entity_handle_is_valid(parent_of(tree, query.entities[i]));
            }
        }
        return found;
    }
    for (ENTITY_HANDLE other = parent->first_child; entity_handle_is_valid(other); other = next_of(tree, other)) {
        const NAME_COMP* name = entity_handle_equals(other, entity) ? 0 : yworld_get(tree->world, other, tree->name);
        if (name && name->name != YNAME_NONE && strcmp(yname_string(name->name), wanted) == 0) return true;
    }
    return false;
}

// "Crate" and "Crate 2" are followed by "Crate 3". The start of the name, and the number to begin with.
u32 edit_name_split(const char* name, u64 length, char out_start[EDIT_NAME_SIZE]) {
    u64 end = length;
    while (end && name[end - 1] >= '0' && name[end - 1] <= '9') --end;
    const b8 has_number = end < length && length - end < 9 && end > 1 && name[end - 1] == ' ';
    snprintf(out_start, EDIT_NAME_SIZE, "%.*s", (int)(has_number ? end - 1 : length), name);
    char digits[16] = {0};
    if (has_number) memcpy(digits, name + end, length - end);
    return has_number ? (u32)strtoul(digits, 0, 10) + 1 : 2;
}

static void name_number(SCENE_TREE* tree, ENTITY_HANDLE entity) {
    NAME_COMP* name = yworld_get(tree->world, entity, tree->name);
    const char* now = name && name->name != YNAME_NONE ? yname_string(name->name) : "";
    if (!now[0] || !has_sibling_named(tree, entity, now)) return;
    char start[EDIT_NAME_SIZE], next[EDIT_NAME_SIZE + 16];
    u32 number = edit_name_split(now, strlen(now), start);
    do snprintf(next, sizeof(next), "%s %u", start, number++);
    while (has_sibling_named(tree, entity, next));
    name->name = yname_create(next);
}

typedef struct PASTE {
    const char* label;
    ENTITY_HANDLE parent, before;
    // For duplicating: for each copy a darray of what it was made of. Each one goes behind its own.
    ENTITY_HANDLE** first;
} PASTE;

static b8 entities_paste(EDIT_CONTEXT* context, SCENE_COPY** copies, const PASTE* paste) {
    SCENE_TREE* tree = context->tree;
    edit_finish(context);
    edit_host_event(context, EDIT_EVENT_PASTE_BEGINS, 0);
    u32 count = 0;
    for (u32 i = 0; i < darray_length(copies); ++i) count += scene_copy_count(copies[i]);
    if (!count) return false;
    ENTITY_HANDLE* pasted = darray_reserve(ENTITY_HANDLE, count);
    b8 ok = true;
    for (u32 i = 0, at = 0; ok && i < darray_length(copies); ++i) {
        const u32 own = scene_copy_count(copies[i]);
        const ENTITY_HANDLE none = ENTITY_HANDLE_INVALID;
        ok = scene_copy_paste(copies[i], tree, paste->first ? none : paste->parent, paste->first ? none : paste->before, pasted + at);
        if (!ok) break;
        at += own;
        darray_length_set(pasted, at);
        for (u32 k = 0; paste->first && k < own && ok; ++k) {
            const ENTITY_HANDLE parent = parent_of(tree, paste->first[i][k]), next = next_of(tree, paste->first[i][k]), entity = pasted[at - own + k];
            if (!entity_handle_is_valid(parent)) continue;
            ok = entity_handle_is_valid(next) ? scene_tree_parent_set_before(tree, entity, parent, next) : scene_tree_parent_set(tree, entity, parent);
        }
    }
    for (u32 i = 0; ok && i < darray_length(pasted); ++i) name_number(tree, pasted[i]);
    // Such as a scene in itself.
    ok = ok && (!context->host.can_paste || context->host.can_paste(context, context->host.user));
    if (!ok) {
        for (u32 i = 0; i < darray_length(pasted); ++i) yworld_despawn(tree->world, pasted[i]);
        darray_destroy(pasted);
        const char* text = "That can't be pasted here.";
        if (context->host.event) edit_host_event(context, EDIT_EVENT_PASTE_FAILED, text);
        else ui_toast(UI_TOAST_ERROR, text, 0.0f);
        return false;
    }
    yundo_group_begin(context->journal, paste->label);
    for (u32 i = 0; i < count; ++i) scene_undo_spawned(context->undo, pasted[i]);
    yundo_group_end(context->journal);
    edit_selection_set(context, pasted[0]);
    for (u32 i = 1; i < count; ++i) edit_selection_add(context, pasted[i]);
    darray_destroy(pasted);
    edit_host_event(context, EDIT_EVENT_PASTED, 0);
    engine_request_redraw();
    return true;
}

// darrays, empty if nothing could be copied. @param out_first As in PASTE, or 0.
static SCENE_COPY** entities_copy(EDIT_CONTEXT* context, b8 with_root, ENTITY_HANDLE*** out_first) {
    SCENE_COPY** copies = darray_create(SCENE_COPY*);
    ENTITY_HANDLE* roots = roots_find(context);
    for (u32 i = 0; i < darray_length(roots); ++i) {
        ENTITY_HANDLE* tops = tops_find(context, roots[i], with_root);
        SCENE_COPY* copy = scene_copy_create(context->tree, roots[i], tops, (u32)darray_length(tops));
        if (copy) darray_push(copies, copy);
        if (copy && out_first) {
            darray_push(*out_first, tops);
        } else {
            darray_destroy(tops);
        }
    }
    darray_destroy(roots);
    return copies;
}

static b8 entities_duplicate(EDIT_CONTEXT* context) {
    edit_finish(context);
    PASTE paste = {.label = "Duplicate", .first = darray_create(ENTITY_HANDLE*)};
    SCENE_COPY** copies = entities_copy(context, false, &paste.first);
    const b8 ok = entities_paste(context, copies, &paste);
    for (u32 i = 0; i < darray_length(copies); ++i) {
        scene_copy_destroy(copies[i]);
        darray_destroy(paste.first[i]);
    }
    darray_destroy(copies);
    darray_destroy(paste.first);
    return ok;
}

//START What menus and keys do
static b8 has_entities(const EDIT_CONTEXT* context) {
    return context->tree && context->undo && context->selection.count > 0;
}

b8 edit_can_copy(const EDIT_CONTEXT* context) {
    return has_entities(context);
}

b8 edit_can_cut(const EDIT_CONTEXT* context) {
    return has_entities(context) && !edit_selection_contains(context, context->root);
}

b8 edit_can_paste(const EDIT_CONTEXT* context) {
    return context->copied && darray_length(context->copied) && context->tree && context->undo;
}

b8 edit_can_duplicate(const EDIT_CONTEXT* context) {
    return has_entities(context) && has_more_than_root(context);
}

void edit_copied_clear(EDIT_CONTEXT* context) {
    for (u32 i = 0; context->copied && i < darray_length(context->copied); ++i) scene_copy_destroy(context->copied[i]);
    if (context->copied) darray_clear(context->copied);
}

b8 edit_copy(EDIT_CONTEXT* context) {
    if (!edit_can_copy(context)) return false;
    edit_finish(context);
    SCENE_COPY** copies = entities_copy(context, true, 0);
    if (!darray_length(copies)) {
        darray_destroy(copies);
        return false;
    }
    edit_copied_clear(context);
    if (context->copied) darray_destroy(context->copied);
    context->copied = copies;
    return true;
}

b8 edit_cut(EDIT_CONTEXT* context) {
    if (!edit_can_cut(context) || !edit_copy(context)) return false;
    yundo_group_begin(context->journal, "Cut");
    edit_selection_delete(context);
    yundo_group_end(context->journal);
    return true;
}

b8 edit_paste(EDIT_CONTEXT* context) {
    if (!edit_can_paste(context)) return false;
    PASTE paste = {.label = "Paste", .parent = context->root};
    const ENTITY_HANDLE chosen = context->selection.primary;
    if (yworld_is_alive(context->tree->world, chosen) && !is_scene_root(context, chosen)) {
        paste.parent = parent_of(context->tree, chosen);
        paste.before = next_of(context->tree, chosen);
    }
    return entities_paste(context, context->copied, &paste);
}

b8 edit_paste_below(EDIT_CONTEXT* context, ENTITY_HANDLE parent) {
    if (!edit_can_paste(context) || !yworld_is_alive(context->tree->world, parent)) return false;
    return entities_paste(context, context->copied, &(PASTE){.label = "Paste", .parent = parent});
}

b8 edit_duplicate(EDIT_CONTEXT* context) {
    return edit_can_duplicate(context) && entities_duplicate(context);
}
//END What menus and keys do
#endif  // YUI_YWMAA
