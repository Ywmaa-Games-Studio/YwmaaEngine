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

//START Clipboard
static void files_clear(EDITOR* editor) {
    for (u32 i = 0; editor->copied_files && i < darray_length(editor->copied_files); ++i) string_free(editor->copied_files[i]);
    if (editor->copied_files) darray_clear(editor->copied_files);
}

void editor_clipboard_destroy(EDITOR* editor) {
    files_clear(editor);
    if (editor->copied_files) darray_destroy(editor->copied_files);
    editor->copied_files = 0;
}

void editor_clipboard_moved(EDITOR* editor, const char* from, const char* to) {
    char** files = editor->copied_files;
    for (u32 i = 0; files && i < darray_length(files); ++i) {
        char path[VFS_PATH_MAX];
        if (!editor_assets_is_inside(files[i], from) || snprintf(path, sizeof(path), "%s%s", to, files[i] + strlen(from)) >= (int)sizeof(path)) continue;
        string_free(files[i]);
        files[i] = string_duplicate(path);
    }
}
//END Clipboard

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
    char start[EDIT_NAME_SIZE], next[EDIT_NAME_SIZE * 2];
    for (u32 number = edit_name_split(name, (u64)(ending - name), start), end = number + 10000; number < end; ++number) {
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
b8 editor_can_copy(const EDITOR* editor) {
    return editor->assets.is_active ? editor_assets_selected_count(editor) > 0 : edit_can_copy(&editor->edit);
}

b8 editor_can_cut(const EDITOR* editor) {
    return !editor->assets.is_active && edit_can_cut(&editor->edit);
}

// What was copied last counts: copying files forgets the entities.
static b8 has_entities(const EDITOR* editor) {
    return editor->edit.copied && darray_length(editor->edit.copied);
}

b8 editor_can_paste_files(const EDITOR* editor) {
    return !has_entities(editor) && editor->copied_files && darray_length(editor->copied_files) && editor->assets.can_change && strncmp(editor->asset_browser.folder, "res://", 6) == 0;
}

b8 editor_can_paste(const EDITOR* editor) {
    return edit_can_paste(&editor->edit) || editor_can_paste_files(editor);
}

b8 editor_can_duplicate(const EDITOR* editor) {
    if (!editor->assets.is_active) return edit_can_duplicate(&editor->edit);
    const u32 count = editor_assets_selected_count(editor);
    b8 ok = count > 0 && editor->assets.can_change;
    for (u32 i = 0; i < count && ok; ++i) ok = strncmp(editor->assets.selected[i], "res://", 6) == 0;
    return ok;
}

b8 editor_copy(EDITOR* editor) {
    if (!editor->assets.is_active) return edit_copy(&editor->edit);
    if (!editor_can_copy(editor)) return false;
    files_clear(editor);
    edit_copied_clear(&editor->edit);
    if (!editor->copied_files) editor->copied_files = darray_create(char*);
    for (u32 i = 0; i < editor_assets_selected_count(editor); ++i) {
        char* path = string_duplicate(editor->assets.selected[i]);
        darray_push(editor->copied_files, path);
    }
    return true;
}

b8 editor_cut(EDITOR* editor) {
    return editor_can_cut(editor) && edit_cut(&editor->edit);
}

b8 editor_paste(EDITOR* editor) {
    if (!editor_can_paste(editor)) return false;
    return has_entities(editor) ? edit_paste(&editor->edit) : files_copy(editor, editor->copied_files, editor->asset_browser.folder);
}

b8 editor_duplicate(EDITOR* editor) {
    if (!editor_can_duplicate(editor)) return false;
    return editor->assets.is_active ? files_copy(editor, editor->assets.selected, 0) : edit_duplicate(&editor->edit);
}
//END What the menus and Ctrl+C, X, V and D do
#endif  // YUI_YWMAA
