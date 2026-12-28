#include "panel_asset_browser.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <assets/asset_files.h>
#include <assets/asset_registry.h>
#include <core/engine.h>
#include <core/ystring.h>
#include <data_structures/darray.h>
#include <io/filesystem.h>
#include <platform/platform.h>
#include <platform/platform_trash.h>
#include <systems/asset_system.h>
#include <systems/resource_system.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ROOT "res://"
#define LISTED_MAX 12  // in questions
// Times the font size:
#define TREE_WIDTH 15.0f
#define TREE_FROM_WIDTH 35.0f  // of the pane. Without a tree, there is still the path above
#define PATH_WIDTH 15.0f  // what the path has at least beside the tools
#define SEARCH_WIDTH 13.0f
#define FILTER_WIDTH 9.5f
#define CELL_WIDTH 7.4f  // of the grid

static const struct {
    const char* name;
    E_ASSET_TYPE type;
} filters[] = {{"All Kinds", ASSET_TYPE_NONE}, {"Scenes", ASSET_TYPE_SCENE}, {"Models", ASSET_TYPE_MODEL}, {"Materials", ASSET_TYPE_MATERIAL}, {"Textures", ASSET_TYPE_TEXTURE},
               {"Skies", ASSET_TYPE_SKY}, {"Sounds", ASSET_TYPE_AUDIO}, {"Fonts", ASSET_TYPE_FONT}, {"Shaders", ASSET_TYPE_SHADER}, {"Prefabs", ASSET_TYPE_PREFAB}, {"Code", ASSET_TYPE_NONE}};
#define FILTER_COUNT (sizeof(filters) / sizeof(filters[0]))
#define FILTER_CODE (FILTER_COUNT - 1)  // files that aren't assets

//START Lists of paths
static void paths_clear(char** paths) {
    for (u32 i = 0; i < darray_length(paths); ++i) string_free(paths[i]);
    darray_clear(paths);
}

static void paths_destroy(char** paths) {
    if (!paths) return;
    paths_clear(paths);
    darray_destroy(paths);
}

static char** paths_add(char** paths, const char* path) {
    char* copy = string_duplicate(path);
    darray_push(paths, copy);
    return paths;
}

static i32 paths_find(char** paths, const char* path) {
    for (u32 i = 0; i < darray_length(paths); ++i) if (strcmp(paths[i], path) == 0) return (i32)i;
    return -1;
}

static void paths_remove(char** paths, i32 index) {
    char* path = 0;
    darray_pop_at(paths, (u64)index, &path);
    string_free(path);
}
//END Lists of paths

//START State
static void twins_clear(PANEL_ASSET_BROWSER_STATE* state) {
    for (u32 i = 0; i < darray_length(state->twins); ++i) for (u32 side = 0; side < 2; ++side) string_free(state->twins[i].paths[side]);
    darray_clear(state->twins);
}

void panel_asset_browser_init(PANEL_ASSET_BROWSER_STATE* state) {
    *state = (PANEL_ASSET_BROWSER_STATE){
        .folder = ROOT, .is_old = true, .expanded = darray_create(char*), .texts = darray_create(char), .rows = darray_create(ASSET_ROW), .folders = darray_create(ASSET_FOLDER_ROW),
        .move_from = darray_create(char*), .move_to = darray_create(char*), .move_breaks = darray_create(char*), .delete_paths = darray_create(char*), .delete_users = darray_create(char*),
        .twins = darray_create(ASSET_TWINS)};
    state->expanded = paths_add(state->expanded, ROOT);
}

void panel_asset_browser_reset(PANEL_ASSET_BROWSER_STATE* state) {
    snprintf(state->folder, sizeof(state->folder), ROOT);
    paths_clear(state->expanded);
    state->expanded = paths_add(state->expanded, ROOT);
    state->search[0] = state->rename_path[0] = state->scroll_to[0] = 0;
    state->filter = 0;
    state->is_asking_move = state->is_asking_delete = state->is_asking_twins = false;
    state->is_old = true;
}

void panel_asset_browser_destroy(PANEL_ASSET_BROWSER_STATE* state) {
    if (!state->texts) return;
    char*** lists[] = {&state->expanded, &state->move_from, &state->move_to, &state->move_breaks, &state->delete_paths, &state->delete_users};
    for (u32 i = 0; i < sizeof(lists) / sizeof(lists[0]); ++i) paths_destroy(*lists[i]);
    twins_clear(state);
    darray_destroy(state->twins);
    darray_destroy(state->texts);
    darray_destroy(state->rows);
    darray_destroy(state->folders);
    *state = (PANEL_ASSET_BROWSER_STATE){0};
}

b8 panel_asset_browser_is_asking(const PANEL_ASSET_BROWSER_STATE* state) {
    return state->is_asking_move || state->is_asking_delete || state->is_asking_twins;
}

// Whether files in this folder may be changed. What belongs to the engine may not.
static b8 can_change(const EDITOR* editor, const char* path) {
    if (editor_code_is_path(path)) return editor->code_files.is_mounted;
    return editor->assets.can_change && strncmp(path, ROOT, sizeof(ROOT) - 1) == 0;
}

static void expand_to(PANEL_ASSET_BROWSER_STATE* state, const char* folder) {
    char path[VFS_PATH_MAX];
    snprintf(path, sizeof(path), "%s", folder);
    for (;;) {
        if (paths_find(state->expanded, path) < 0) state->expanded = paths_add(state->expanded, path);
        char above[VFS_PATH_MAX];
        editor_assets_folder_of(path, above);
        if (strcmp(above, path) == 0) break;
        memcpy(path, above, sizeof(path));
    }
    state->is_old = true;
}

void panel_asset_browser_folder_open(EDITOR* editor, const char* folder) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    char path[VFS_PATH_MAX];
    snprintf(path, sizeof(path), "%s", folder);  // it can be one of the texts that are made again
    memcpy(state->folder, path, sizeof(path));
    state->search[0] = 0;
    state->filter = 0;
    editor_assets_folder_of(path, path);
    expand_to(state, path);
}

void panel_asset_browser_show(EDITOR* editor, const char* path) {
    char own[VFS_PATH_MAX], folder[VFS_PATH_MAX];
    snprintf(own, sizeof(own), "%s", path);
    editor_assets_folder_of(own, folder);
    panel_asset_browser_folder_open(editor, folder);
    expand_to(&editor->asset_browser, folder);
    editor_assets_select(editor, own);
    memcpy(editor->asset_browser.scroll_to, own, sizeof(own));
    ui_dock_show(&editor->dock, EDITOR_PANE_ASSETS);
    engine_request_redraw();
}

void panel_asset_browser_seen(EDITOR* editor) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    const u32 count = editor_assets_selected_count(editor);
    if (!count) return;
    const char* path = editor->assets.selected[count - 1];
    char folder[VFS_PATH_MAX];
    editor_assets_folder_of(path, folder);
    if (!state->search[0] && !state->filter && strcmp(folder, state->folder) != 0) panel_asset_browser_folder_open(editor, folder);
    snprintf(state->scroll_to, sizeof(state->scroll_to), "%s", path);
    state->is_old = true;
}

void panel_asset_browser_moved(EDITOR* editor, const char* from, const char* to) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    const u64 length = strlen(from);
    char path[VFS_PATH_MAX];
    if (editor_assets_is_inside(state->folder, from) && snprintf(path, sizeof(path), "%s%s", to, state->folder + length) < (int)sizeof(path)) memcpy(state->folder, path, sizeof(path));
    for (u32 i = 0; i < darray_length(state->expanded); ++i) {
        if (!editor_assets_is_inside(state->expanded[i], from) || snprintf(path, sizeof(path), "%s%s", to, state->expanded[i] + length) >= (int)sizeof(path)) continue;
        string_free(state->expanded[i]);
        state->expanded[i] = string_duplicate(path);
    }
    state->is_old = true;
}
//END State

//START Lists
static char lower(char c) {
    return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}

// What is in a folder comes right behind it, before a folder whose name only begins like it.
static i32 paths_compare(const char* a, const char* b) {
    for (;; ++a, ++b) {
        const i32 x = *a == '/' ? 1 : (u8)lower(*a), y = *b == '/' ? 1 : (u8)lower(*b);
        if (x != y) return x < y ? -1 : 1;
        if (!x) return 0;
    }
}

// The project's own come before the engine's.
static i32 root_order(const char* path) {
    return strncmp(path, ROOT, sizeof(ROOT) - 1) == 0 ? 0 : editor_code_is_path(path) ? 1 : 2;
}

static i32 folders_compare(const void* a, const void* b) {
    const char *x = *(const char* const*)a, *y = *(const char* const*)b;
    if (root_order(x) != root_order(y)) return root_order(x) < root_order(y) ? -1 : 1;
    const i32 order = paths_compare(x, y);
    return order ? order : strcmp(x, y);
}

static const char* compared_texts;

static i32 rows_compare(const void* a, const void* b) {
    const ASSET_ROW *x = a, *y = b;
    if (x->is_folder != y->is_folder) return x->is_folder ? -1 : 1;
    const char *path_x = compared_texts + x->path, *path_y = compared_texts + y->path;
    const i32 order = paths_compare(editor_assets_name(path_x), editor_assets_name(path_y));
    return order ? order : strcmp(path_x, path_y);
}

static b8 contains(const char* text, const char* part) {
    for (; *text; ++text) {
        u32 i = 0;
        while (part[i] && lower(text[i]) == lower(part[i])) ++i;
        if (!part[i]) return true;
    }
    return !*part;
}

static u32 text_add(PANEL_ASSET_BROWSER_STATE* state, const char* text) {
    const u32 place = (u32)darray_length(state->texts);
    for (const char* c = text;; ++c) {
        const char byte = *c;
        darray_push(state->texts, byte);
        if (!byte) return place;
    }
}

static b8 is_in(const char* path, const char* folder) {
    char own[VFS_PATH_MAX];
    editor_assets_folder_of(path, own);
    return strcmp(own, folder) == 0 && strcmp(path, folder) != 0;
}

static void row_add(PANEL_ASSET_BROWSER_STATE* state, const char* path, b8 is_copy) {
    const E_ASSET_TYPE type = editor_assets_type(path);
    const b8 is_searching = state->search[0] || state->filter;
    if (is_searching) {
        if (state->filter && (state->filter == FILTER_CODE ? !editor_code_is_path(path) : filters[state->filter].type != type)) return;
        if (state->search[0] && !contains(editor_assets_name(path), state->search)) return;
    } else if (!is_in(path, state->folder)) {
        return;
    }
    ASSET_ROW row = {.path = text_add(state, path), .type = type, .is_copy = is_copy};
    darray_push(state->rows, row);
}

static void folders_read(PANEL_ASSET_BROWSER_STATE* state, ASSET_REGISTRY* registry, const EDITOR_CODE_FILES* code) {
    const u32 count = asset_registry_folder_count(registry), code_count = code->folders ? (u32)darray_length(code->folders) : 0;
    const char** paths = darray_reserve(const char*, count + code_count + 2);
    for (u32 i = 0; i < count; ++i) {
        const char* path = asset_registry_folder_at(registry, i);
        if (path) darray_push(paths, path);
    }
    if (code_count || (code->files && darray_length(code->files))) {
        const char* root = EDITOR_CODE_ROOT;
        darray_push(paths, root);
    }
    for (u32 i = 0; i < code_count; ++i) {
        const char* path = code->folders[i];
        darray_push(paths, path);
    }
    const u32 found = (u32)darray_length(paths);
    if (found) qsort(paths, found, sizeof(const char*), folders_compare);
    // Another program can have removed the one that is shown.
    for (;;) {
        b8 is_there = strcmp(state->folder, ROOT) == 0;
        for (u32 i = 0; i < found && !is_there; ++i) is_there = strcmp(paths[i], state->folder) == 0;
        if (is_there) break;
        char above[VFS_PATH_MAX];
        editor_assets_folder_of(state->folder, above);
        if (strcmp(above, state->folder) == 0) snprintf(above, sizeof(above), ROOT);
        memcpy(state->folder, above, sizeof(above));
    }
    const char* closed = 0;
    for (u32 i = 0; i < found; ++i) {
        if (!state->search[0] && !state->filter && is_in(paths[i], state->folder)) {
            ASSET_ROW row = {.path = text_add(state, paths[i]), .is_folder = true};
            darray_push(state->rows, row);
        } else if (state->search[0] && !state->filter && paths[i][strlen(paths[i]) - 1] != '/' && contains(editor_assets_name(paths[i]), state->search)) {
            ASSET_ROW row = {.path = text_add(state, paths[i]), .is_folder = true};
            darray_push(state->rows, row);
        }
        if (closed && editor_assets_is_inside(paths[i], closed)) continue;
        closed = 0;
        ASSET_FOLDER_ROW folder = {.has_children = i + 1 < found && editor_assets_is_inside(paths[i + 1], paths[i]), .is_expanded = paths_find(state->expanded, paths[i]) >= 0};
        const char* rest = strstr(paths[i], "://");
        rest = rest ? rest + 3 : paths[i];
        if (*rest) folder.depth = 1;
        for (; *rest; ++rest) folder.depth += *rest == '/';
        folder.path = text_add(state, paths[i]);
        darray_push(state->folders, folder);
        if (!folder.is_expanded) closed = paths[i];
    }
    darray_destroy(paths);
}

void panel_asset_browser_refresh(EDITOR* editor) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    ASSET_REGISTRY* registry = resource_system_registry();
    if (!registry) return;
    const u64 revision = asset_registry_revision_get(registry);
    if (editor_code_files_refresh(editor)) state->is_old = true;
    if (!state->is_old && state->revision == revision && state->filter == state->filter_seen && strcmp(state->search, state->search_seen) == 0) return;
    state->is_old = false;
    state->revision = revision;
    state->filter_seen = state->filter;
    memcpy(state->search_seen, state->search, sizeof(state->search));
    darray_clear(state->texts);
    darray_clear(state->rows);
    darray_clear(state->folders);
    const EDITOR_CODE_FILES* code = &editor->code_files;
    folders_read(state, registry, code);
    const u32 count = asset_registry_count(registry);
    state->file_count = 0;
    for (u32 i = 0; code->files && i < darray_length(code->files); ++i) row_add(state, code->files[i], false);
    for (u32 i = 0; i < count; ++i) {
        ASSET_INFO info;
        if (!asset_registry_at(registry, i, &info) || info.key[0]) continue;
        ++state->file_count;
        row_add(state, info.path, false);
    }
    state->conflict_count = asset_registry_conflict_count(registry);
    for (u32 i = 0; i < state->conflict_count; ++i) {
        // The registry left the file out, but it is there.
        ASSET_CONFLICT conflict;
        if (asset_registry_conflict_at(registry, i, &conflict) && !conflict.key[0]) row_add(state, conflict.path, true);
    }
    compared_texts = state->texts;
    const u32 row_count = (u32)darray_length(state->rows);
    if (row_count) qsort(state->rows, row_count, sizeof(ASSET_ROW), rows_compare);
}

static const char* row_path(const PANEL_ASSET_BROWSER_STATE* state, u32 row) {
    return state->texts + state->rows[row].path;
}
//END Lists

//START Changing files
static void break_add(const char* user_path, const char* path, void* user) {
    PANEL_ASSET_BROWSER_STATE* state = user;
    char text[VFS_PATH_MAX * 2 + 16];
    snprintf(text, sizeof(text), "%s needs %s", editor_assets_name(user_path), editor_assets_name(path));
    state->move_breaks = paths_add(state->move_breaks, text);
}

static void move_do(EDITOR* editor) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    state->is_asking_move = false;
    const u32 count = (u32)darray_length(state->move_from);
    if (count && editor_code_is_path(state->move_from[0])) {
        for (u32 i = 0; i < count; ++i) if (!editor_code_rename(editor, state->move_from[i], state->move_to[i])) break;
        return;
    }
    ASSET_MOVE* moves = darray_reserve(ASSET_MOVE, count + 1);
    for (u32 i = 0; i < count; ++i) {
        ASSET_MOVE move = {.from = state->move_from[i], .to = state->move_to[i]};
        darray_push(moves, move);
    }
    editor_assets_move(editor, moves, count);
    darray_destroy(moves);
}

static void move_ask(EDITOR* editor) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    const u32 count = (u32)darray_length(state->move_from);
    if (!count) return;
    if (editor_code_is_path(state->move_from[0])) {
        move_do(editor);  // nothing refers to them
        return;
    }
    ASSET_MOVE* moves = darray_reserve(ASSET_MOVE, count + 1);
    for (u32 i = 0; i < count; ++i) {
        ASSET_MOVE move = {.from = state->move_from[i], .to = state->move_to[i]};
        darray_push(moves, move);
    }
    paths_clear(state->move_breaks);
    char reason[ASSET_FILES_REASON_MAX] = {0};
    if (!asset_files_move_check(moves, count, reason)) {
        ui_toast(UI_TOAST_WARNING, reason, 8.0f);
    } else {
        state->is_asking_move = asset_files_move_breaks(resource_system_registry(), moves, count, break_add, state) > 0;
        if (!state->is_asking_move) move_do(editor);
    }
    darray_destroy(moves);
}

static void moves_clear(PANEL_ASSET_BROWSER_STATE* state) {
    paths_clear(state->move_from);
    paths_clear(state->move_to);
}

void panel_asset_browser_move_dragged(EDITOR* editor, const char* folder) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    if (!can_change(editor, folder)) {
        ui_toast(UI_TOAST_INFO, "Nothing can be moved there.", 0.0f);
        return;
    }
    moves_clear(state);
    char** dragged = editor->assets.dragged;
    for (u32 i = 0; i < darray_length(dragged); ++i) {
        char to[VFS_PATH_MAX];
        if (editor_code_is_path(dragged[i]) != editor_code_is_path(folder)) {
            ui_toast(UI_TOAST_INFO, "Code and assets stay in their own folders.", 0.0f);
            continue;
        }
        if (!can_change(editor, dragged[i]) || is_in(dragged[i], folder) || strcmp(dragged[i], folder) == 0 || !editor_assets_path_join(folder, editor_assets_name(dragged[i]), to)) continue;
        // It goes along with a folder that is dragged too.
        b8 goes_along = false;
        for (u32 other = 0; other < darray_length(dragged); ++other) goes_along |= other != i && editor_assets_is_inside(dragged[i], dragged[other]);
        if (goes_along) continue;
        state->move_from = paths_add(state->move_from, dragged[i]);
        state->move_to = paths_add(state->move_to, to);
    }
    move_ask(editor);
}

static const char* ending_of(const char* path) {
    const char* name = editor_assets_name(path);
    const char* dot = asset_file_type(path) ? strrchr(name, '.') : 0;
    return dot ? dot : "";
}

void panel_asset_browser_rename_begin(EDITOR* editor) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    const u32 count = editor_assets_selected_count(editor);
    if (count != 1) return;
    const char* path = editor->assets.selected[0];
    if (!can_change(editor, path) || strcmp(path, ROOT) == 0 || strcmp(path, EDITOR_CODE_ROOT) == 0) return;
    snprintf(state->rename_path, sizeof(state->rename_path), "%s", path);
    const char* name = editor_assets_name(path);
    snprintf(state->rename_text, sizeof(state->rename_text), "%.*s", (int)(strlen(name) - strlen(ending_of(path))), name);
    state->rename_needs_focus = true;
    memcpy(state->scroll_to, state->rename_path, sizeof(state->scroll_to));
    ui_dock_show(&editor->dock, EDITOR_PANE_ASSETS);
    engine_request_redraw();
}

void panel_asset_browser_rename_commit(EDITOR* editor, const char* name) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    char from[VFS_PATH_MAX], folder[VFS_PATH_MAX], file_name[300], to[VFS_PATH_MAX];
    memcpy(from, state->rename_path, sizeof(from));
    state->rename_path[0] = 0;
    if (!from[0] || !name[0]) return;
    // The ending isn't part of what is typed, but many type it all the same.
    const char* ending = ending_of(from);
    const u64 name_length = strlen(name), ending_length = strlen(ending);
    const b8 has_ending = ending_length && name_length > ending_length && strcmp(name + name_length - ending_length, ending) == 0;
    snprintf(file_name, sizeof(file_name), "%s%s", name, has_ending ? "" : ending);
    if (strcmp(file_name, editor_assets_name(from)) == 0) return;
    char reason[ASSET_FILES_REASON_MAX] = {0};
    editor_assets_folder_of(from, folder);
    // First, so that a '/' in it isn't taken for a folder.
    if (!asset_files_name_check(file_name, reason)) {
        ui_toast(UI_TOAST_WARNING, reason, 8.0f);
        return;
    }
    if (!editor_assets_path_join(folder, file_name, to)) return;
    moves_clear(state);
    state->move_from = paths_add(state->move_from, from);
    state->move_to = paths_add(state->move_to, to);
    move_ask(editor);
}

// Shows what was just made, and asks for its name.
static void new_begin(EDITOR* editor, const char* path) {
    char folder[VFS_PATH_MAX];
    editor_assets_folder_of(path, folder);
    panel_asset_browser_folder_open(editor, folder);
    expand_to(&editor->asset_browser, folder);
    editor_assets_select(editor, path);
    panel_asset_browser_rename_begin(editor);
}

b8 panel_asset_browser_folder_new(EDITOR* editor) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    if (!can_change(editor, state->folder)) return false;
    char path[VFS_PATH_MAX], reason[ASSET_FILES_REASON_MAX] = {0};
    for (u32 number = 1; number < 1000; ++number) {
        char name[32];
        snprintf(name, sizeof(name), number == 1 ? "New Folder" : "New Folder %u", number);
        if (!editor_assets_path_join(state->folder, name, path)) return false;
        if (!filesystem_exists(path)) break;
    }
    if (editor_code_is_path(path)) {
        editor->code_files.is_old = true;
        if (!filesystem_folder_create(path)) snprintf(reason, sizeof(reason), "The folder can't be made there.");
    } else if (!asset_files_folder_create(resource_system_registry(), path, reason) && !reason[0]) {
        snprintf(reason, sizeof(reason), "The folder can't be made there.");
    }
    if (reason[0]) {
        ui_toast(UI_TOAST_ERROR, reason, 8.0f);
        return false;
    }
    new_begin(editor, path);
    return true;
}

b8 panel_asset_browser_code_new(EDITOR* editor, E_EDITOR_CODE_FILE kind) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    // Only src/ is compiled.
    const b8 is_top = strcmp(state->folder, EDITOR_CODE_ROOT) == 0;
    char path[VFS_PATH_MAX];
    if (!editor_code_is_path(state->folder) || !editor_code_file_new(editor, is_top ? EDITOR_CODE_ROOT "src" : state->folder, kind, path)) return false;
    new_begin(editor, path);
    return true;
}

b8 panel_asset_browser_material_new(EDITOR* editor) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    char path[VFS_PATH_MAX];
    if (!can_change(editor, state->folder) || editor_code_is_path(state->folder) || !editor_material_file_new(editor, state->folder, path)) return false;
    new_begin(editor, path);
    return true;
}

void panel_asset_browser_code_changed(EDITOR* editor) {
    editor->code_files.is_old = true;
    if (paths_find(editor->asset_browser.expanded, EDITOR_CODE_ROOT) < 0) editor->asset_browser.expanded = paths_add(editor->asset_browser.expanded, EDITOR_CODE_ROOT);
    engine_request_redraw();
}

static void delete_user_add(const char* user_path, const char* path, void* user) {
    PANEL_ASSET_BROWSER_STATE* state = user;
    char text[VFS_PATH_MAX * 2 + 16];
    const char* own = strncmp(user_path, ROOT, 6) == 0 ? user_path + 6 : user_path;
    snprintf(text, sizeof(text), "%s uses %s", own, editor_assets_name(path));
    if (paths_find(state->delete_users, text) < 0) state->delete_users = paths_add(state->delete_users, text);
}

void panel_asset_browser_delete_ask(EDITOR* editor) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    paths_clear(state->delete_paths);
    paths_clear(state->delete_users);
    char** selected = editor->assets.selected;
    for (u32 i = 0; i < darray_length(selected); ++i) if (can_change(editor, selected[i]) && strcmp(selected[i], ROOT) != 0 && strcmp(selected[i], EDITOR_CODE_ROOT) != 0) state->delete_paths = paths_add(state->delete_paths, selected[i]);
    const u32 count = (u32)darray_length(state->delete_paths);
    if (!count) return;
    asset_files_users(resource_system_registry(), (const char* const*)state->delete_paths, count, delete_user_add, state);
    state->is_asking_delete = true;
    engine_request_redraw();
}

void panel_asset_browser_twins_ask(EDITOR* editor) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    ASSET_REGISTRY* registry = resource_system_registry();
    twins_clear(state);
    const u32 count = registry ? asset_registry_conflict_count(registry) : 0;
    for (u32 i = 0; i < count; ++i) {
        ASSET_CONFLICT conflict;
        if (!asset_registry_conflict_at(registry, i, &conflict)) continue;
        // The parts of a model come with it.
        b8 is_known = false;
        for (u32 t = 0; t < darray_length(state->twins) && !is_known; ++t) is_known = strcmp(state->twins[t].paths[0], conflict.path) == 0 && strcmp(state->twins[t].paths[1], conflict.other_path) == 0;
        if (is_known) continue;
        // The newer one is the copy, most likely. Copying can keep the time of a file, but makes its name longer.
        u64 size;
        i64 times[2] = {0};
        filesystem_file_info(conflict.path, &size, &times[0]);
        filesystem_file_info(conflict.other_path, &size, &times[1]);
        ASSET_TWINS twins = {.paths = {string_duplicate(conflict.path), string_duplicate(conflict.other_path)}};
        if (times[0] != times[1]) twins.renewed = times[0] < times[1];
        else twins.renewed = strlen(conflict.path) < strlen(conflict.other_path);
        darray_push(state->twins, twins);
    }
    state->is_asking_twins = darray_length(state->twins) > 0;
    engine_request_redraw();
}

void panel_asset_browser_twins_fix(EDITOR* editor) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    state->is_asking_twins = false;
    char** paths = darray_create(char*);
    for (u32 i = 0; i < darray_length(state->twins); ++i) {
        const char* path = state->twins[i].paths[state->twins[i].renewed];
        if (paths_find(paths, path) < 0) paths = paths_add(paths, path);
    }
    const u32 count = (u32)darray_length(paths);
    if (editor_assets_ids_renew(editor, (const char* const*)paths, count)) {
        char text[64];
        snprintf(text, sizeof(text), count == 1 ? "The file has its own ID now." : "%u files have their own IDs now.", count);
        ui_toast(UI_TOAST_SUCCESS, text, 0.0f);
    }
    paths_destroy(paths);
}
//END Changing files

//START Questions
static void lines_build(char** lines) {
    const u32 count = (u32)darray_length(lines);
    for (u32 i = 0; i < count && i < LISTED_MAX; ++i) {
        ui_push_id_u64(i);
        editor_muted(ui_paragraph(lines[i]));
        ui_pop_id();
    }
    if (count <= LISTED_MAX) return;
    char text[48];
    snprintf(text, sizeof(text), "and %u more", count - LISTED_MAX);
    editor_muted(ui_label(text));
}

static void move_question_build(EDITOR* editor) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    b8 is_open = true;
    if (!ui_modal_begin_key("##asset_move", "Some files wouldn't be found", &is_open)) return;
    ui_paragraph("These models look for their pictures at a place, not by an ID. They wouldn't find them after this. Move both together, or export the model again afterwards.");
    lines_build(state->move_breaks);
    editor_choices_begin();
    const b8 cancels = ui_button("Cancel"), moves = ui_button("Move Anyway");
    ui_row_end();
    if ((cancels || moves) && is_open) ui_popup_close();
    ui_modal_end();
    if (moves) move_do(editor);
    else if (cancels || !is_open) state->is_asking_move = false;
}

static b8 is_deleted(const PANEL_ASSET_BROWSER_STATE* state, const char* path) {
    for (u32 i = 0; path[0] && i < darray_length(state->delete_paths); ++i) if (editor_assets_is_inside(path, state->delete_paths[i])) return true;
    return false;
}

// Code and assets can be selected together.
static void paths_remove_all(EDITOR* editor, b8 to_trash) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    const u32 count = (u32)darray_length(state->delete_paths);
    const char** paths = darray_reserve(const char*, count + 1);
    for (u32 is_code = 0; is_code < 2; ++is_code) {
        darray_clear(paths);
        for (u32 i = 0; i < count; ++i) {
            const char* path = state->delete_paths[i];
            if (editor_code_is_path(path) == (b8)is_code) darray_push(paths, path);
        }
        const u32 found = (u32)darray_length(paths);
        if (!found) continue;
        if (is_code) editor_code_remove(editor, paths, found, to_trash);
        else editor_assets_remove(editor, paths, found, to_trash);
    }
    darray_destroy(paths);
}

static void delete_question_build(EDITOR* editor) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    const u32 count = (u32)darray_length(state->delete_paths), user_count = (u32)darray_length(state->delete_users);
    const b8 has_trash = platform_trash_is_supported();
    b8 is_open = true;
    char text[VFS_PATH_MAX + 64];
    if (count == 1) snprintf(text, sizeof(text), "Delete '%s'?", editor_assets_name(state->delete_paths[0]));
    else snprintf(text, sizeof(text), "Delete %u files and folders?", count);
    if (!ui_modal_begin_key("##asset_delete", text, &is_open)) return;
    b8 has_folder = false;
    for (u32 i = 0; i < count; ++i) has_folder |= !asset_file_type(state->delete_paths[i]);
    if (has_folder) ui_paragraph("Folders are deleted with everything that is in them.");
    if (user_count) {
        UI_BOX* warning = ui_paragraph(UI_ICON_ALERT_TRIANGLE " It is still in use, and will be missing there:");
        warning->style.text_color = ui_theme_get()->accent;
        lines_build(state->delete_users);
    } else if (editor_code_is_path(state->delete_paths[0])) {
        ui_paragraph("Code that includes or calls what is in it doesn't build anymore then.");
    } else {
        ui_paragraph("No other asset uses it. Code that loads it by its name isn't known here.");
    }
    if (is_deleted(state, editor->scene_io.path)) ui_paragraph("The scene that is open is among them.");
    if (is_deleted(state, editor->project.entry_scene_path)) ui_paragraph("The game starts with a scene that is among them.");
    if (!has_trash) ui_paragraph("There is no trash here: it can't be brought back.");
    editor_choices_begin();
    const b8 cancels = ui_button("Cancel"), deletes = ui_button_key("delete", has_trash ? UI_ICON_TRASH_2 " Move to Trash" : UI_ICON_TRASH_2 " Delete for Good");
    ui_row_end();
    if ((cancels || deletes) && is_open) ui_popup_close();
    ui_modal_end();
    if (deletes || cancels || !is_open) state->is_asking_delete = false;
    if (deletes) paths_remove_all(editor, has_trash);
}

static void twins_question_build(EDITOR* editor) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    b8 is_open = true;
    if (!ui_modal_begin_key("##asset_twins", "Files with the same ID", &is_open)) return;
    ui_paragraph("One is usually a copy of the other that was made outside of the editor. Choose the one that gets a new ID. Everything that refers to the ID means the other one then.");
    const u32 count = (u32)darray_length(state->twins);
    for (u32 i = 0; i < count && i < LISTED_MAX; ++i) {
        ui_push_id_u64(i);
        ui_separator(0);
        for (i32 side = 0; side < 2; ++side) {
            ui_push_id_u64((u64)side);
            const char* path = state->twins[i].paths[side];
            ui_radio_key("##twin", path + (strncmp(path, "res://", 6) == 0 ? 6 : 0), &state->twins[i].renewed, side);
            ui_pop_id();
        }
        ui_pop_id();
    }
    if (count > LISTED_MAX) {
        char text[96];
        snprintf(text, sizeof(text), "and %u more, where the newer file gets the new ID", count - LISTED_MAX);
        ui_paragraph(text);
    }
    editor_choices_begin();
    const b8 cancels = ui_button("Cancel"), fixes = ui_button("Give New IDs");
    ui_row_end();
    if ((cancels || fixes) && is_open) ui_popup_close();
    ui_modal_end();
    if (fixes) panel_asset_browser_twins_fix(editor);
    else if (cancels || !is_open) state->is_asking_twins = false;
}

void panel_asset_browser_dialogs_build(EDITOR* editor) {
    const PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    if (state->is_asking_move) move_question_build(editor);
    else if (state->is_asking_delete) delete_question_build(editor);
    else if (state->is_asking_twins) twins_question_build(editor);
}
//END Questions

//START Building

// Assets can be dropped on everything that stands for a folder. True when that happened.
static b8 folder_target(EDITOR* editor, UI_BOX* box, const char* folder) {
    if (!box || !can_change(editor, folder)) return false;
    if (ui_drop_target_is_over(box, EDITOR_DRAG_ASSET)) {
        box->style.border_color = ui_theme_get()->accent;
        box->style.border_width = 1.5f;
    }
    u64 dropped;
    return ui_drop_target(box, EDITOR_DRAG_ASSET, &dropped);
}

typedef struct ACTIONS {
    char open_folder[VFS_PATH_MAX];
    char drop_folder[VFS_PATH_MAX];
    char add[VFS_PATH_MAX];  // to the scene
    char edit[VFS_PATH_MAX];  // in the text editor
    b8 copies, pastes, duplicates, renames, deletes, makes_folder, makes_code, makes_material, asks_twins;
    E_EDITOR_CODE_FILE code;
} ACTIONS;

static void path_build(EDITOR* editor, ACTIONS* actions) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    if (state->search[0] || state->filter) {
        char text[64];
        const u32 count = (u32)darray_length(state->rows);
        snprintf(text, sizeof(text), "%u found in the project", count);
        editor_muted(ui_label(text));
        return;
    }
    char part[VFS_PATH_MAX];
    const char* rest = strstr(state->folder, "://");
    rest = rest ? rest + 3 : state->folder;
    u32 depth = 0;
    for (;;) {
        // "res://", then one name more each time.
        snprintf(part, sizeof(part), "%.*s", (int)(rest - state->folder), state->folder);
        const u64 length = strlen(part);
        if (depth && length && part[length - 1] == '/') part[length - 1] = 0;
        ui_push_id_u64(depth);
        if (depth) editor_row_icon(UI_ICON_CHEVRON_RIGHT, ui_theme_get()->text_muted);
        if (ui_button_key("##part", editor_assets_name(part))) memcpy(actions->open_folder, part, sizeof(part));
        UI_BOX* box = ui_last_box();
        editor_quiet_style(box);
        box->layout.padding.left = box->layout.padding.right = editor_sizes()->gap_small;
        if (folder_target(editor, box, part)) memcpy(actions->drop_folder, part, sizeof(part));
        ui_pop_id();
        if (!*rest) break;
        const char* slash = strchr(rest, '/');
        rest = slash ? slash + 1 : rest + strlen(rest);
        ++depth;
    }
}

static b8 icon_button(const char* key, const char* icon, const char* tip, b8 is_disabled) {
    const b8 is_clicked = editor_icon_button(key, icon, tip);
    if (is_disabled) ui_last_box()->flags |= UI_BOX_FLAG_DISABLED;
    return is_clicked && !is_disabled;
}

static void toolbar_build(EDITOR* editor, ACTIONS* actions) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    UI_BOX* bar = ui_row_begin("asset_bar");
    // On a narrow pane, as in a game, the path has a row of its own.
    const UI_THEME* sizes = editor_sizes();
    const f32 buttons = (sizes->icon_button_size + sizes->gap_small) * 4.0f + FILTER_WIDTH * sizes->font_size;  // with the one that clears the search
    const b8 is_narrow = bar->rect.w > 0.0f && bar->rect.w < (PATH_WIDTH + SEARCH_WIDTH) * sizes->font_size + buttons;
    const b8 is_very_narrow = is_narrow && bar->rect.w < SEARCH_WIDTH * sizes->font_size + buttons;  // the search too
    if (is_narrow) bar->layout.axis = UI_AXIS_Y;
    bar->size[UI_AXIS_X] = UI_GROW(1);
    bar->layout.cross_align = is_narrow ? UI_ALIGN_START : UI_ALIGN_CENTER;
    bar->layout.gap = sizes->gap_small;
    UI_BOX* path = ui_row_begin("asset_path");
    path->layout.gap = 0.0f;
    path->layout.cross_align = UI_ALIGN_CENTER;
    path_build(editor, actions);
    ui_row_end();
    UI_BOX* tools = ui_row_begin("asset_tools");
    tools->size[UI_AXIS_X] = UI_GROW(1);
    tools->layout.cross_align = UI_ALIGN_CENTER;
    tools->layout.gap = sizes->gap_small;
    UI_BOX* space = is_narrow ? 0 : ui_box_make("##space", 0);
    if (space) space->size[UI_AXIS_X] = UI_GROW(1);
    editor_row_icon(UI_ICON_SEARCH, ui_theme_get()->text_muted);
    ui_text_input("##asset_search", state->search, sizeof(state->search));
    if (ui_last_box()) ui_last_box()->size[UI_AXIS_X] = is_narrow ? UI_GROW(1) : UI_FIXED(SEARCH_WIDTH * sizes->font_size);
    ui_accessible_name("Search assets");
    if (state->search[0] && icon_button("asset_search_clear", UI_ICON_X, "Clear the search", false)) state->search[0] = 0;
    if (is_very_narrow) {
        ui_row_end();
        tools = ui_row_begin("asset_tools_more");
        tools->size[UI_AXIS_X] = UI_GROW(1);
        tools->layout.cross_align = UI_ALIGN_CENTER;
        tools->layout.gap = sizes->gap_small;
    }
    const char* names[FILTER_COUNT];
    for (u32 i = 0; i < FILTER_COUNT; ++i) names[i] = filters[i].name;
    ui_dropdown("##asset_filter", &state->filter, names, FILTER_COUNT);
    if (ui_last_box()) ui_last_box()->size[UI_AXIS_X] = is_very_narrow ? UI_GROW(1) : UI_FIXED(FILTER_WIDTH * sizes->font_size);
    ui_accessible_name("Kind of assets");
    if (icon_button("asset_view", state->is_grid ? UI_ICON_LIST : UI_ICON_LAYOUT_GRID, state->is_grid ? "Show a list" : "Show a grid", false)) state->is_grid = !state->is_grid;
    if (icon_button("asset_folder_new", UI_ICON_FOLDER_PLUS, "New folder", !can_change(editor, state->folder))) actions->makes_folder = true;
    if (icon_button("asset_refresh", UI_ICON_REFRESH_CW, "Look for new and changed files. This also happens when the window gets the focus", !asset_system_is_watching())) {
        asset_system_look(editor->assets.can_change);
        editor->code_files.is_old = true;
    }
    ui_row_end();
    ui_row_end();
}

static void notes_build(EDITOR* editor, ACTIONS* actions) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    if (state->conflict_count) {
        UI_BOX* bar = ui_row_begin("asset_twins");
        bar->size[UI_AXIS_X] = UI_GROW(1);
        bar->layout.cross_align = UI_ALIGN_CENTER;
        const f32 gap = editor_sizes()->gap_small;
        bar->layout.padding = (UI_EDGES){gap * 2.0f, gap, gap, gap};
        bar->style.border_color = ui_theme_get()->accent;
        bar->style.border_width = 1.0f;
        bar->style.corner_radius = ui_theme_get()->corner_radius;
        UI_BOX* text = ui_label(UI_ICON_ALERT_TRIANGLE " Some files have the same ID, so only one of them can be used.");
        text->size[UI_AXIS_X] = UI_GROW(1);
        if (editor->assets.can_change && ui_button("Fix...")) actions->asks_twins = true;
        ui_row_end();
    }
    if (!editor->assets.can_change && !editor_code_is_path(state->folder)) {
        editor_muted(ui_paragraph(asset_system_is_watching() ? "Read only: this program runs from a copy of the project's assets." : "Read only: this program can't import assets. They can be looked at and dragged."));
    }
}

static void tree_build(EDITOR* editor, ACTIONS* actions) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    const UI_THEME* theme = ui_theme_get();
    const UI_THEME* sizes = editor_sizes();
    UI_BOX* column = ui_column_begin("asset_tree");
    column->size[UI_AXIS_X] = UI_FIXED(TREE_WIDTH * sizes->font_size);
    column->size[UI_AXIS_Y] = UI_GROW(1);
    const UI_VLIST_RANGE range = ui_vlist_begin("asset_folders", (u32)darray_length(state->folders), sizes->control_height, 0.0f);
    const char* toggled = 0;
    for (u32 i = range.first; i < range.last; ++i) {
        const ASSET_FOLDER_ROW folder = state->folders[i];
        const char* path = state->texts + folder.path;
        const b8 is_shown = strcmp(path, state->folder) == 0 && !state->search[0] && !state->filter;
        ui_push_id_str(path);
        UI_BOX* row = ui_box_begin("##folder", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
        if (row) {
            const UI_SIGNAL signal = ui_box_signal(row);
            row->aria = UI_ARIA_TREE_ITEM;
            row->aria_index = folder.depth + 1;
            row->aria_state = UI_ARIA_CAN_SELECT | (is_shown ? UI_ARIA_SELECTED : 0) | (folder.has_children ? UI_ARIA_CAN_EXPAND | (folder.is_expanded ? UI_ARIA_EXPANDED : 0) : 0);
            row->aria_label = editor_assets_name(path);
            row->layout.axis = UI_AXIS_X;
            row->layout.cross_align = UI_ALIGN_CENTER;
            row->layout.gap = sizes->gap_small;
            row->layout.padding = (UI_EDGES){(f32)folder.depth * sizes->indent, 0, sizes->gap_small, 0};
            row->size[UI_AXIS_X] = UI_GROW(1);
            row->size[UI_AXIS_Y] = UI_FIXED(sizes->control_height);
            row->style.background = is_shown ? ui_selected_background() : signal.hovered ? theme->button_hot : (Color){{{0, 0, 0, 0}}};
            row->style.corner_radius = theme->corner_radius;
            const Color color = is_shown ? theme->button_text : theme->text;
            b8 is_toggled = signal.double_clicked && folder.has_children;
            is_toggled |= editor_row_button(folder.has_children ? "##arrow" : 0, folder.is_expanded ? UI_ICON_CHEVRON_DOWN : UI_ICON_CHEVRON_RIGHT, color);
            if (folder.has_children) ui_accessible_name(folder.is_expanded ? "Close" : "Open");
            editor_row_icon(is_shown ? UI_ICON_FOLDER_OPEN : UI_ICON_FOLDER, color);
            editor_row_name(editor_assets_name(path), color);
            if (is_toggled) toggled = path;
            else if (signal.clicked) snprintf(actions->open_folder, sizeof(actions->open_folder), "%s", path);
            if (folder.depth) editor_assets_drag_source(editor, row, path);
            if (folder_target(editor, row, path)) snprintf(actions->drop_folder, sizeof(actions->drop_folder), "%s", path);
        }
        ui_box_end();
        ui_pop_id();
    }
    ui_vlist_end();
    ui_column_end();
    if (!toggled) return;
    const i32 index = paths_find(state->expanded, toggled);
    if (index >= 0) paths_remove(state->expanded, index);
    else state->expanded = paths_add(state->expanded, toggled);
    state->is_old = true;
    engine_request_redraw();
}

static void range_select(EDITOR* editor, u32 clicked) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    const u32 count = editor_assets_selected_count(editor), row_count = (u32)darray_length(state->rows);
    u32 start = clicked;
    for (u32 i = 0; count && i < row_count; ++i) if (strcmp(row_path(state, i), editor->assets.selected[count - 1]) == 0) start = i;
    editor_assets_select_clear(editor);
    // The clicked one comes last, and is the one that is shown.
    const i32 step = start < clicked ? 1 : -1;
    for (i32 i = (i32)start;; i += step) {
        editor_assets_select_add(editor, row_path(state, (u32)i));
        if (i == (i32)clicked) break;
    }
}

static void rename_build(EDITOR* editor) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    const u32 result = ui_text_input("##asset_rename", state->rename_text, sizeof(state->rename_text));
    UI_BOX* input = ui_last_box();
    if (!input) return;
    ui_accessible_name("New name");
    input->size[UI_AXIS_X] = UI_GROW(1);
    input->size[UI_AXIS_Y] = UI_FIXED(editor_sizes()->control_height);
    if (state->rename_needs_focus) {
        ui_text_focus_all(input);
        state->rename_needs_focus = false;
        return;
    }
    u32 count = 0;
    const UI_KEY_EVENT* keys = ui_key_events_get(&count);
    for (u32 i = 0; i < count; ++i) {
        if (keys[i].type != UI_KEY_EVENT_KEY || keys[i].key != UI_KEY_ESCAPE) continue;
        state->rename_path[0] = 0;
        return;
    }
    if (!(result & UI_TEXT_INPUT_SUBMITTED) && ui_focus_get() == input->id) return;
    char name[sizeof(state->rename_text)];
    memcpy(name, state->rename_text, sizeof(name));
    panel_asset_browser_rename_commit(editor, name);
}

static b8 is_text(const ASSET_ROW* row, const char* path) {
    return !row->is_folder && editor_text_editor_is_supported() && (row->type == ASSET_TYPE_SHADER || editor_code_is_path(path));
}

static void code_menu_build(EDITOR* editor, ACTIONS* actions) {
    if (!editor_code_is_path(editor->asset_browser.folder)) return;
    static const struct {
        const char* name;
        E_EDITOR_CODE_FILE kind;
        b8 is_zig;
    } kinds[] = {{"New C File", EDITOR_CODE_FILE_C, false}, {"New C Header", EDITOR_CODE_FILE_HEADER, false}, {"New Zig File", EDITOR_CODE_FILE_ZIG, true}};
    for (u32 i = 0; i < sizeof(kinds) / sizeof(kinds[0]); ++i) {
        if (kinds[i].is_zig != editor->code_files.is_zig || !ui_menu_item_ex(kinds[i].name, &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_FILE_PLUS})) continue;
        actions->makes_code = true;
        actions->code = kinds[i].kind;
    }
}

static void new_menu_build(EDITOR* editor, ACTIONS* actions) {
    code_menu_build(editor, actions);
    const b8 is_changeable = can_change(editor, editor->asset_browser.folder);
    if (!editor_code_is_path(editor->asset_browser.folder) && ui_menu_item_ex("New Material", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_PALETTE, .is_disabled = !is_changeable})) actions->makes_material = true;
    if (ui_menu_item_ex("New Folder", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_FOLDER_PLUS, .is_disabled = !is_changeable})) actions->makes_folder = true;
}

static void row_menu_build(EDITOR* editor, UI_BOX* box, const char* path, const ASSET_ROW* row, ACTIONS* actions) {
    if (!ui_context_menu_begin("##asset_menu", box)) return;
    const u32 count = editor_assets_selected_count(editor);
    const b8 is_one = count == 1, is_changeable = can_change(editor, path);
    if (row->is_folder) {
        if (ui_menu_item_ex("Open", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_FOLDER_OPEN})) snprintf(actions->open_folder, sizeof(actions->open_folder), "%s", path);
    } else if (row->type == ASSET_TYPE_SCENE && !editor->is_embedded) {
        if (ui_menu_item_ex("Open Scene", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_FOLDER_OPEN})) editor_request(editor, EDITOR_REQUEST_SCENE_OPEN, path);
        if (ui_menu_item_ex("New Inherited Scene", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_FILE_PLUS})) editor_request(editor, EDITOR_REQUEST_SCENE_INHERIT, path);
    }
    if (row->type == ASSET_TYPE_SCENE || row->type == ASSET_TYPE_MODEL || row->type == ASSET_TYPE_PREFAB) {
        if (ui_menu_item_ex("Add to the Scene", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_PLUS, .is_disabled = !editor->edit.tree || row->is_copy})) snprintf(actions->add, sizeof(actions->add), "%s", path);
    }
    if (is_text(row, path) && ui_menu_item_ex("Open in Text Editor", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_EXTERNAL_LINK})) snprintf(actions->edit, sizeof(actions->edit), "%s", path);
    if (ui_menu_item_ex("Copy Path", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_COPY})) platform_clipboard_set_text(path, (u32)strlen(path));
    ui_separator(0);
    if (ui_menu_item_ex("Copy", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_FILES, .shortcut = "Ctrl+C", .is_disabled = !editor_can_copy(editor)})) actions->copies = true;
    if (ui_menu_item_ex("Paste", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_CLIPBOARD_PASTE, .shortcut = "Ctrl+V", .is_disabled = !editor_can_paste_files(editor)})) actions->pastes = true;
    if (ui_menu_item_ex("Duplicate", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_COPY_PLUS, .shortcut = "Ctrl+D", .is_disabled = !editor_can_duplicate(editor)})) actions->duplicates = true;
    if (ui_menu_item_ex("Rename", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_PENCIL, .shortcut = "F2", .is_disabled = !is_one || !is_changeable})) actions->renames = true;
    if (ui_menu_item_ex("Delete...", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_TRASH_2, .shortcut = "Del", .is_disabled = !is_changeable})) actions->deletes = true;
    ui_separator(0);
    new_menu_build(editor, actions);
    ui_menu_end();
}

// Of the grid: an icon twice as large as in rows, and two lines of text below it.
static Vector2 cell_size(void) {
    const UI_THEME* sizes = editor_sizes();
    return (Vector2){{{ceilf(sizes->font_size * CELL_WIDTH), ceilf(sizes->icon_size * 2.7f + sizes->font_size_small * 2.8f + sizes->gap_small * 2.5f)}}};
}

static void row_build(EDITOR* editor, u32 index, ACTIONS* actions) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    const UI_THEME* theme = ui_theme_get();
    const UI_THEME* sizes = editor_sizes();
    const ASSET_ROW row = state->rows[index];
    const char* path = row_path(state, index);
    const b8 is_selected = editor_assets_is_selected(editor, path), is_grid = state->is_grid;
    const b8 is_renaming = strcmp(path, state->rename_path) == 0;
    ui_push_id_str(path);
    UI_BOX* box = ui_box_begin("##asset", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    if (box) {
        const UI_SIGNAL signal = ui_box_signal(box);
        box->aria = UI_ARIA_OPTION;
        box->aria_state = UI_ARIA_CAN_SELECT | (is_selected ? UI_ARIA_SELECTED : 0);
        box->aria_label = editor_assets_name(path);
        box->layout.axis = is_grid ? UI_AXIS_Y : UI_AXIS_X;
        box->layout.cross_align = UI_ALIGN_CENTER;
        const f32 gap = sizes->gap_small;
        box->layout.gap = is_grid ? gap * 0.5f : gap;
        box->layout.padding = is_grid ? UI_EDGES_ALL(gap) : (UI_EDGES){gap, 0, gap, 0};
        box->size[UI_AXIS_X] = is_grid ? UI_FIXED(cell_size().x) : UI_GROW(1);
        box->size[UI_AXIS_Y] = UI_FIXED(is_grid ? cell_size().y : sizes->control_height);
        // Dimmed while an entity is what the Inspector shows.
        Color background = is_selected ? ui_selected_background() : signal.hovered ? theme->button_hot : (Color){{{0, 0, 0, 0}}};
        if (is_selected && !editor->assets.is_active) background.a *= 0.45f;
        box->style.background = background;
        box->style.corner_radius = theme->corner_radius;
        const Color color = is_selected ? theme->button_text : theme->text;
        UI_BOX* icon = ui_label(row.is_copy ? UI_ICON_ALERT_TRIANGLE : row.is_folder ? UI_ICON_FOLDER : editor_code_is_path(path) ? UI_ICON_FILE_CODE : editor_assets_icon(row.type));
        icon->style.font_size = is_grid ? sizes->icon_size * 2.0f : sizes->icon_size;
        icon->style.text_color = row.is_folder || row.is_copy ? (is_selected ? color : theme->accent) : is_selected ? color : theme->text_muted;
        if (row.is_copy) ui_tooltip("Another file has the same ID");
        if (is_renaming) {
            rename_build(editor);
        } else {
            UI_BOX* name = editor_row_name(editor_assets_name(path), color);
            if (is_grid) {
                name->style.font_size = sizes->font_size_small;
                name->style.text_max_lines = 2;
                name->style.text_align = UI_TEXT_ALIGN_CENTER;
            }
            if (!is_grid && (state->search[0] || state->filter)) {
                char folder[VFS_PATH_MAX];
                editor_assets_folder_of(path, folder);
                UI_BOX* where = ui_label(strncmp(folder, ROOT, 6) == 0 ? folder + 6 : folder);
                where->size[UI_AXIS_X] = UI_GROW(1);
                where->style.text_max_lines = 1;
                editor_muted(where);
                if (is_selected) where->style.text_color = color;
            } else if (!is_grid && !row.is_folder) {
                UI_BOX* kind = ui_label(editor_code_is_path(path) ? editor_code_kind(path) : asset_type_name(row.type));
                kind->size[UI_AXIS_X] = UI_FIXED(sizes->font_size * 5.5f);
                editor_muted(kind);
                if (is_selected) kind->style.text_color = color;
            }
        }
        if (is_grid && !is_renaming) {
            ui_last_box_set(box);
            ui_tooltip(path);
        }
        if (!is_renaming) {
            const b8 control = input_is_key_pressed(KEY_LCONTROL) || input_is_key_pressed(KEY_RCONTROL), shift = input_is_key_pressed(KEY_LSHIFT) || input_is_key_pressed(KEY_RSHIFT);
            if (signal.double_clicked && row.is_folder) snprintf(actions->open_folder, sizeof(actions->open_folder), "%s", path);
            else if (signal.double_clicked && row.type == ASSET_TYPE_SCENE && editor->is_embedded) ui_toast(UI_TOAST_INFO, "The game opens its scenes itself. Drag this one into the Scene Tree to add it to the scene.", 6.0f);
            else if (signal.double_clicked && row.type == ASSET_TYPE_SCENE) editor_request(editor, EDITOR_REQUEST_SCENE_OPEN, path);
            else if (signal.double_clicked && is_text(&row, path)) snprintf(actions->edit, sizeof(actions->edit), "%s", path);
            else if (signal.clicked && shift) range_select(editor, index);
            else if (signal.clicked && control) editor_assets_select_toggle(editor, path);
            else if (signal.clicked || (signal.right_clicked && !is_selected)) editor_assets_select(editor, path);
            else if (signal.right_clicked) editor->assets.is_active = true;
            editor_assets_drag_source(editor, box, path);
            if (row.is_folder && folder_target(editor, box, path)) snprintf(actions->drop_folder, sizeof(actions->drop_folder), "%s", path);
            row_menu_build(editor, box, path, &row, actions);
        }
    }
    ui_box_end();
    ui_pop_id();
}

static void rows_build(EDITOR* editor, ACTIONS* actions) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    UI_BOX* column = ui_column_begin("asset_rows");
    column->size[UI_AXIS_X] = column->size[UI_AXIS_Y] = UI_GROW(1);
    column->flags |= UI_BOX_FLAG_CLICKABLE;
    const u32 count = (u32)darray_length(state->rows);
    if (!count) {
        UI_BOX* note = ui_paragraph(state->search[0] || state->filter ? "Nothing found." : "This folder is empty.");
        editor_muted(note);
    }
    const f32 gap = editor_sizes()->gap_small;
    const f32 width = column->rect.w > 0.0f ? column->rect.w - 14.0f : 400.0f;
    const u32 columns = state->is_grid ? YMAX((u32)(width / (cell_size().x + gap)), 1u) : 1u;
    const f32 height = state->is_grid ? cell_size().y + gap : editor_sizes()->control_height;
    const u32 lines = (count + columns - 1) / columns;
    const char* key = state->is_grid ? "asset_grid" : "asset_list";
    const UI_ID id = ui_id_from_label(key);
    const UI_VLIST_RANGE range = ui_vlist_begin(key, lines, height, 0.0f);
    for (u32 line = range.first; line < range.last; ++line) {
        if (state->is_grid) {
            ui_push_id_u64(line);
            UI_BOX* cells = ui_row_begin("##cells");
            cells->layout.gap = gap;
            cells->size[UI_AXIS_Y] = UI_FIXED(height);
        }
        for (u32 cell = 0; cell < columns && line * columns + cell < count; ++cell) row_build(editor, line * columns + cell, actions);
        if (state->is_grid) {
            ui_row_end();
            ui_pop_id();
        }
    }
    ui_vlist_end();
    if (state->scroll_to[0]) {
        UI_BOX* list = ui_box_from_id(id);
        for (u32 i = 0; list && i < count; ++i) {
            if (strcmp(row_path(state, i), state->scroll_to) != 0) continue;
            const f32 top = (f32)(i / columns) * height;
            if (top < list->scroll[1] || top + height > list->scroll[1] + list->rect.h) ui_scroll_set(list, 0.0f, YMAX(top - list->rect.h * 0.4f, 0.0f));
        }
        // Its size is known after the first frame.
        if (list && list->rect.h > 0.0f) state->scroll_to[0] = 0;
        engine_request_redraw();
    }
    ui_column_end();
    // Between and below the rows.
    const UI_SIGNAL signal = ui_box_signal(column);
    if (signal.clicked) editor_assets_select_clear(editor);
    if (!state->search[0] && !state->filter && folder_target(editor, column, state->folder)) memcpy(actions->drop_folder, state->folder, sizeof(state->folder));
    if (ui_context_menu_begin("##assets_menu", column)) {
        new_menu_build(editor, actions);
        if (ui_menu_item_ex("Paste", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_CLIPBOARD_PASTE, .shortcut = "Ctrl+V", .is_disabled = !editor_can_paste_files(editor)})) actions->pastes = true;
        ui_menu_end();
    }
}

void panel_asset_browser_build(EDITOR* editor) {
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    if (!resource_system_registry()) {
        ui_label("There are no assets.");
        return;
    }
    panel_asset_browser_refresh(editor);
    ACTIONS actions = {0};
    UI_BOX* root = ui_column_begin("asset_browser");
    root->size[UI_AXIS_X] = root->size[UI_AXIS_Y] = UI_GROW(1);
    root->layout.gap = editor_sizes()->gap_small;
    toolbar_build(editor, &actions);
    notes_build(editor, &actions);
    UI_BOX* body = ui_row_begin("asset_body");
    body->size[UI_AXIS_X] = body->size[UI_AXIS_Y] = UI_GROW(1);
    if (root->rect.w >= TREE_FROM_WIDTH * editor_sizes()->font_size) tree_build(editor, &actions);
    rows_build(editor, &actions);
    ui_row_end();
    ui_column_end();

    // Now that nothing reads the lists anymore.
    if (actions.open_folder[0]) panel_asset_browser_folder_open(editor, actions.open_folder);
    if (actions.drop_folder[0]) panel_asset_browser_move_dragged(editor, actions.drop_folder);
    if (actions.add[0]) editor_scene_add(editor, actions.add, editor->edit.root);
    if (actions.edit[0]) editor_text_open(editor, actions.edit, 0);
    if (actions.makes_code) panel_asset_browser_code_new(editor, actions.code);
    if (actions.makes_material) panel_asset_browser_material_new(editor);
    if (actions.makes_folder) panel_asset_browser_folder_new(editor);
    if (actions.copies) editor_copy(editor);
    if (actions.pastes) editor_paste(editor);
    if (actions.duplicates) editor_duplicate(editor);
    if (actions.renames) panel_asset_browser_rename_begin(editor);
    if (actions.deletes) panel_asset_browser_delete_ask(editor);
    if (actions.asks_twins) panel_asset_browser_twins_ask(editor);
    if (state->is_old) engine_request_redraw();
}
//END Building
#endif  // YUI_YWMAA
