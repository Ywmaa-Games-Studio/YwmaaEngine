#include "editor_clipboard.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <assets/asset_files.h>
#include <assets/asset_import.h>
#include <core/engine.h>
#include <core/ystring.h>
#include <data_structures/darray.h>
#include <io/filesystem.h>
#include <systems/resource_system.h>
#include <ui/ui_core.h>
#include <ui/ui_widgets.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NAME_SIZE 256

//START Clipboard
static void clear(EDITOR_CLIPBOARD* clipboard) {
    for (u32 i = 0; clipboard->entities && i < darray_length(clipboard->entities); ++i) scene_copy_destroy(clipboard->entities[i]);
    for (u32 i = 0; clipboard->files && i < darray_length(clipboard->files); ++i) string_free(clipboard->files[i]);
    if (clipboard->entities) darray_clear(clipboard->entities);
    if (clipboard->files) darray_clear(clipboard->files);
}

void editor_clipboard_destroy(EDITOR* editor) {
    EDITOR_CLIPBOARD* clipboard = &editor->clipboard;
    clear(clipboard);
    if (clipboard->entities) darray_destroy(clipboard->entities);
    if (clipboard->files) darray_destroy(clipboard->files);
    *clipboard = (EDITOR_CLIPBOARD){0};
}

void editor_clipboard_scene_forget(EDITOR* editor) {
    SCENE_COPY** entities = editor->clipboard.entities;
    for (u32 i = 0; entities && i < darray_length(entities); ++i) scene_copy_tree_forget(entities[i]);
}

void editor_clipboard_moved(EDITOR* editor, const char* from, const char* to) {
    char** files = editor->clipboard.files;
    for (u32 i = 0; files && i < darray_length(files); ++i) {
        char path[VFS_PATH_MAX];
        if (!editor_assets_is_inside(files[i], from) || snprintf(path, sizeof(path), "%s%s", to, files[i] + strlen(from)) >= (int)sizeof(path)) continue;
        string_free(files[i]);
        files[i] = string_duplicate(path);
    }
}
//END Clipboard

//START Entities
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

static b8 is_scene_root(const EDITOR* editor, ENTITY_HANDLE entity) {
    return entity_handle_is_valid(editor->scene_root) && entity_handle_equals(entity, editor->scene_root);
}

static b8 has_more_than_root(const EDITOR* editor) {
    for (u32 i = 0; i < editor->selection.count; ++i) if (!is_scene_root(editor, editor->selection.entities[i])) return true;
    return false;
}

// The entities at the top that have something selected in them. The editor's scene has one, a game's can have many. A darray.
static ENTITY_HANDLE* roots_find(const EDITOR* editor) {
    ENTITY_HANDLE* roots = darray_create(ENTITY_HANDLE);
    for (u32 i = 0; i < editor->selection.count; ++i) {
        ENTITY_HANDLE root = editor->selection.entities[i];
        if (!yworld_is_alive(editor->scene_tree->world, root)) continue;
        for (ENTITY_HANDLE above = root; entity_handle_is_valid(above); above = parent_of(editor->scene_tree, above)) root = above;
        b8 is_known = false;
        for (u32 k = 0; k < darray_length(roots) && !is_known; ++k) is_known = entity_handle_equals(roots[k], root);
        if (!is_known) darray_push(roots, root);
    }
    return roots;
}

// Selected ones that aren't below another one, in the order of the scene, as SCENE_COPY has them. A darray.
static ENTITY_HANDLE* tops_find(const EDITOR* editor, ENTITY_HANDLE root, b8 with_root) {
    ENTITY_HANDLE* tops = darray_create(ENTITY_HANDLE);
    const SCENE_TREE* tree = editor->scene_tree;
    for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity); entity = scene_tree_next(tree, root, entity)) {
        if (!editor_selection_contains(editor, entity) || (!with_root && is_scene_root(editor, entity))) continue;
        // Without the scene's first entity, what is below it counts.
        b8 is_below = false;
        for (ENTITY_HANDLE above = parent_of(tree, entity); entity_handle_is_valid(above) && !is_below; above = parent_of(tree, above)) {
            is_below = editor_selection_contains(editor, above) && (with_root || !is_scene_root(editor, above));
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
static u32 name_split(const char* name, u64 length, char out_start[NAME_SIZE]) {
    u64 end = length;
    while (end && name[end - 1] >= '0' && name[end - 1] <= '9') --end;
    const b8 has_number = end < length && length - end < 9 && end > 1 && name[end - 1] == ' ';
    snprintf(out_start, NAME_SIZE, "%.*s", (int)(has_number ? end - 1 : length), name);
    char digits[16] = {0};
    if (has_number) memcpy(digits, name + end, length - end);
    return has_number ? (u32)strtoul(digits, 0, 10) + 1 : 2;
}

static void name_number(SCENE_TREE* tree, ENTITY_HANDLE entity) {
    NAME_COMP* name = yworld_get(tree->world, entity, tree->name);
    const char* now = name && name->name != YNAME_NONE ? yname_string(name->name) : "";
    if (!now[0] || !has_sibling_named(tree, entity, now)) return;
    char start[NAME_SIZE], next[NAME_SIZE + 16];
    u32 number = name_split(now, strlen(now), start);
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

static b8 entities_paste(EDITOR* editor, SCENE_COPY** copies, const PASTE* paste) {
    SCENE_TREE* tree = editor->scene_tree;
    editor_edits_finish(editor);
    editor_error_begin(editor);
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
    ok = ok && editor_scene_can_be_saved(editor);
    if (!ok) {
        for (u32 i = 0; i < darray_length(pasted); ++i) yworld_despawn(tree->world, pasted[i]);
        darray_destroy(pasted);
        return editor_error_end(editor, "That can't be pasted here.");
    }
    yundo_group_begin(editor->undo_journal, paste->label);
    for (u32 i = 0; i < count; ++i) scene_undo_spawned(editor->scene_undo, pasted[i]);
    yundo_group_end(editor->undo_journal);
    editor_selection_set(editor, pasted[0]);
    for (u32 i = 1; i < count; ++i) editor_selection_add(editor, pasted[i]);
    darray_destroy(pasted);
    editor_scene_files_update(editor);
    engine_request_redraw();
    return true;
}

// darrays, empty if nothing could be copied. @param out_first As in PASTE, or 0.
static SCENE_COPY** entities_copy(EDITOR* editor, b8 with_root, ENTITY_HANDLE*** out_first) {
    SCENE_COPY** copies = darray_create(SCENE_COPY*);
    ENTITY_HANDLE* roots = roots_find(editor);
    for (u32 i = 0; i < darray_length(roots); ++i) {
        ENTITY_HANDLE* tops = tops_find(editor, roots[i], with_root);
        SCENE_COPY* copy = scene_copy_create(editor->scene_tree, roots[i], tops, (u32)darray_length(tops));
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

static b8 entities_duplicate(EDITOR* editor) {
    editor_edits_finish(editor);
    PASTE paste = {.label = "Duplicate", .first = darray_create(ENTITY_HANDLE*)};
    SCENE_COPY** copies = entities_copy(editor, false, &paste.first);
    const b8 ok = entities_paste(editor, copies, &paste);
    for (u32 i = 0; i < darray_length(copies); ++i) {
        scene_copy_destroy(copies[i]);
        darray_destroy(paste.first[i]);
    }
    darray_destroy(copies);
    darray_destroy(paste.first);
    return ok;
}
//END Entities

//START Files
static b8 is_free(const char* path, char** taken) {
    char import_path[VFS_PATH_MAX];
    if (filesystem_exists(path) || (asset_file_type(path) && asset_import_path(path, import_path) && filesystem_exists(import_path))) return false;
    for (u32 i = 0; i < darray_length(taken); ++i) if (strcmp(taken[i], path) == 0) return false;
    return true;
}

// "fox.glb", or "fox 2.glb" if that is there already.
static b8 path_find(const char* path, const char* folder, char** taken, char out_path[VFS_PATH_MAX]) {
    const char* name = editor_assets_name(path);
    if (!editor_assets_path_join(folder, name, out_path)) return false;
    if (is_free(out_path, taken)) return true;
    const char* ending = asset_file_type(path) ? strrchr(name, '.') : 0;
    if (!ending) ending = name + strlen(name);
    char start[NAME_SIZE], next[NAME_SIZE * 2];
    for (u32 number = name_split(name, (u64)(ending - name), start), end = number + 10000; number < end; ++number) {
        snprintf(next, sizeof(next), "%s %u%s", start, number, ending);
        if (!editor_assets_path_join(folder, next, out_path)) return false;
        if (is_free(out_path, taken)) return true;
    }
    return false;
}

typedef struct MISSES {
    char text[512];
    u32 count;
} MISSES;

static void miss_add(const char* model, const char* path, void* user) {
    MISSES* misses = user;
    if (!misses->count++) snprintf(misses->text, sizeof(misses->text), "%.120s doesn't find %.120s from there, which stayed where it was. Copy both together, or put it into textures.", editor_assets_name(model), editor_assets_name(path));
}

// @param folder 0: each beside the first one.
static b8 files_copy(EDITOR* editor, char** files, const char* folder) {
    ASSET_REGISTRY* registry = resource_system_registry();
    const u32 count = files ? (u32)darray_length(files) : 0;
    if (!registry || !count || !editor->assets.can_change || (folder && strncmp(folder, "res://", 6) != 0)) return false;
    editor_edits_finish(editor);
    ASSET_MOVE* copies = darray_create(ASSET_MOVE);
    char** taken = darray_create(char*);
    b8 ok = true;
    for (u32 i = 0; i < count && ok; ++i) {
        char own[VFS_PATH_MAX], to[VFS_PATH_MAX];
        editor_assets_folder_of(files[i], own);
        ok = path_find(files[i], folder ? folder : own, taken, to);
        if (!ok) break;
        char* kept = string_duplicate(to);
        darray_push(taken, kept);
        const ASSET_MOVE copy = {files[i], kept};
        darray_push(copies, copy);
    }
    char reason[ASSET_FILES_REASON_MAX] = "The path would be too long.";
    MISSES misses = {0};
    if (ok) asset_files_copy_breaks(registry, copies, count, miss_add, &misses);
    ok = ok && asset_files_copy(registry, copies, count, reason);
    if (ok) {
        editor_assets_select_clear(editor);
        // Those that another one of them has in it have no copy of their own.
        for (u32 i = 0; i < count; ++i) if (filesystem_exists(taken[i])) editor_assets_select_add(editor, taken[i]);
        panel_asset_browser_seen(editor);
        if (misses.count) ui_toast(UI_TOAST_WARNING, misses.text, 12.0f);
    } else {
        ui_toast(UI_TOAST_ERROR, reason, 10.0f);
    }
    for (u32 i = 0; i < darray_length(taken); ++i) string_free(taken[i]);
    darray_destroy(taken);
    darray_destroy(copies);
    engine_request_redraw();
    return ok;
}
//END Files

//START What the menus and Ctrl+C, X, V and D do
static b8 has_entities(const EDITOR* editor) {
    return editor->scene_tree && editor->scene_undo && editor->selection.count > 0;
}

b8 editor_can_copy(const EDITOR* editor) {
    return editor->assets.is_active ? editor_assets_selected_count(editor) > 0 : has_entities(editor);
}

b8 editor_can_cut(const EDITOR* editor) {
    return !editor->assets.is_active && has_entities(editor) && !editor_selection_contains(editor, editor->scene_root);
}

b8 editor_can_paste(const EDITOR* editor) {
    const EDITOR_CLIPBOARD* clipboard = &editor->clipboard;
    if (clipboard->entities && darray_length(clipboard->entities)) return editor->scene_tree && editor->scene_undo;
    return clipboard->files && darray_length(clipboard->files) && editor->assets.can_change && strncmp(editor->asset_browser.folder, "res://", 6) == 0;
}

b8 editor_can_duplicate(const EDITOR* editor) {
    if (!editor->assets.is_active) return has_entities(editor) && has_more_than_root(editor);
    const u32 count = editor_assets_selected_count(editor);
    b8 ok = count > 0 && editor->assets.can_change;
    for (u32 i = 0; i < count && ok; ++i) ok = strncmp(editor->assets.selected[i], "res://", 6) == 0;
    return ok;
}

b8 editor_copy(EDITOR* editor) {
    if (!editor_can_copy(editor)) return false;
    EDITOR_CLIPBOARD* clipboard = &editor->clipboard;
    if (editor->assets.is_active) {
        clear(clipboard);
        if (!clipboard->files) clipboard->files = darray_create(char*);
        for (u32 i = 0; i < editor_assets_selected_count(editor); ++i) {
            char* path = string_duplicate(editor->assets.selected[i]);
            darray_push(clipboard->files, path);
        }
        return true;
    }
    editor_edits_finish(editor);
    SCENE_COPY** copies = entities_copy(editor, true, 0);
    if (!darray_length(copies)) {
        darray_destroy(copies);
        return false;
    }
    clear(clipboard);
    if (clipboard->entities) darray_destroy(clipboard->entities);
    clipboard->entities = copies;
    return true;
}

b8 editor_cut(EDITOR* editor) {
    if (!editor_can_cut(editor) || !editor_copy(editor)) return false;
    yundo_group_begin(editor->undo_journal, "Cut");
    editor_selection_delete(editor);
    yundo_group_end(editor->undo_journal);
    return true;
}

b8 editor_paste(EDITOR* editor) {
    if (!editor_can_paste(editor)) return false;
    EDITOR_CLIPBOARD* clipboard = &editor->clipboard;
    if (!clipboard->entities || !darray_length(clipboard->entities)) return files_copy(editor, clipboard->files, editor->asset_browser.folder);
    PASTE paste = {.label = "Paste", .parent = editor->scene_root};
    const ENTITY_HANDLE chosen = editor->selection.primary;
    if (yworld_is_alive(editor->scene_tree->world, chosen) && !is_scene_root(editor, chosen)) {
        paste.parent = parent_of(editor->scene_tree, chosen);
        paste.before = next_of(editor->scene_tree, chosen);
    }
    return entities_paste(editor, clipboard->entities, &paste);
}

b8 editor_paste_below(EDITOR* editor, ENTITY_HANDLE parent) {
    SCENE_COPY** entities = editor->clipboard.entities;
    if (!editor_can_paste(editor) || !entities || !darray_length(entities) || !yworld_is_alive(editor->scene_tree->world, parent)) return false;
    return entities_paste(editor, entities, &(PASTE){.label = "Paste", .parent = parent});
}

b8 editor_duplicate(EDITOR* editor) {
    if (!editor_can_duplicate(editor)) return false;
    return editor->assets.is_active ? files_copy(editor, editor->assets.selected, 0) : entities_duplicate(editor);
}
//END What the menus and Ctrl+C, X, V and D do
#endif  // YUI_YWMAA
