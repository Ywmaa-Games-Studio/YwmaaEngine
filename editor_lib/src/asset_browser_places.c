#include "asset_browser_places.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <assets/asset_registry.h>
#include <core/ystring.h>
#include <data_structures/darray.h>
#include <input/input.h>
#include <io/filesystem.h>
#include <platform/platform_process.h>
#include <systems/resource_system.h>
#include <ui/ui_core.h>
#include <ui/ui_widgets.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VISITED_MAX 64
#define FAVORITES_MAX 64
#define FAVORITES_TEXT_MAX (FAVORITES_MAX * 128)
#define TREE_WIDTH 15.0f

//START State
static void list_clear(char** list) {
    for (u32 i = 0; i < darray_length(list); ++i) string_free(list[i]);
    darray_clear(list);
}

static void defaults_set(ASSET_BROWSER_PLACES* places) {
    places->at = 0;
    places->sort = ASSET_SORT_NAME;
    places->cell_scale = 1.0f;
    places->tree_width = TREE_WIDTH;
    places->hides_tree = places->is_loaded = false;
    places->saved[0] = 0;
}

void asset_browser_places_init(ASSET_BROWSER_PLACES* places) {
    *places = (ASSET_BROWSER_PLACES){.visited = darray_create(char*), .favorites = darray_create(char*)};
    defaults_set(places);
}

void asset_browser_places_destroy(ASSET_BROWSER_PLACES* places) {
    if (!places->visited) return;
    list_clear(places->visited);
    list_clear(places->favorites);
    darray_destroy(places->visited);
    darray_destroy(places->favorites);
    *places = (ASSET_BROWSER_PLACES){0};
}

void asset_browser_places_reset(ASSET_BROWSER_PLACES* places) {
    list_clear(places->visited);
    list_clear(places->favorites);
    defaults_set(places);
}
//END State

//START Visited
void asset_browser_visited_add(ASSET_BROWSER_PLACES* places, const char* folder) {
    const u32 count = (u32)darray_length(places->visited);
    if (count && strcmp(places->visited[places->at], folder) == 0) return;
    // Another way from here on.
    char* gone = 0;
    while (darray_length(places->visited) > places->at + 1) {
        darray_pop(places->visited, &gone);
        string_free(gone);
    }
    if (darray_length(places->visited) >= VISITED_MAX) {
        darray_pop_at(places->visited, 0, &gone);
        string_free(gone);
    }
    char* copy = string_duplicate(folder);
    darray_push(places->visited, copy);
    places->at = (u32)darray_length(places->visited) - 1;
}

b8 asset_browser_visited_can(const ASSET_BROWSER_PLACES* places, i32 step) {
    return step < 0 ? places->at > 0 : places->at + 1 < darray_length(places->visited);
}

const char* asset_browser_visited_step(ASSET_BROWSER_PLACES* places, i32 step) {
    if (!asset_browser_visited_can(places, step)) return 0;
    places->at = step < 0 ? places->at - 1 : places->at + 1;
    return places->visited[places->at];
}
//END Visited

static void places_load(EDITOR* editor);

//START Favorites
b8 asset_browser_favorite_is(const ASSET_BROWSER_PLACES* places, const char* path) {
    for (u32 i = 0; i < darray_length(places->favorites); ++i) if (strcmp(places->favorites[i], path) == 0) return true;
    return false;
}

static void favorites_save(EDITOR* editor) {
    static char text[FAVORITES_TEXT_MAX];
    char** favorites = editor->asset_browser.places.favorites;
    u64 length = 0;
    text[0] = 0;
    // A '|' can't be in a name on Windows, and isn't used elsewhere.
    for (u32 i = 0; i < darray_length(favorites); ++i) {
        const u64 size = strlen(favorites[i]);
        if (length + size + 2 > sizeof(text)) break;
        length += (u64)snprintf(text + length, sizeof(text) - length, "%s%s", length ? "|" : "", favorites[i]);
    }
    editor_local_save(&editor->project, "asset_favorites", text);
}

void asset_browser_favorite_toggle(EDITOR* editor, const char* path) {
    ASSET_BROWSER_PLACES* places = &editor->asset_browser.places;
    places_load(editor);
    for (u32 i = 0; i < darray_length(places->favorites); ++i) {
        if (strcmp(places->favorites[i], path) != 0) continue;
        char* gone = 0;
        darray_pop_at(places->favorites, i, &gone);
        string_free(gone);
        favorites_save(editor);
        return;
    }
    if (darray_length(places->favorites) >= FAVORITES_MAX) {
        ui_toast(UI_TOAST_INFO, "There are too many favorites. Remove one first.", 0.0f);
        return;
    }
    char* copy = string_duplicate(path);
    darray_push(places->favorites, copy);
    favorites_save(editor);
}

static b8 list_moved(char** list, const char* from, const char* to) {
    const u64 length = strlen(from);
    b8 has_any = false;
    for (u32 i = 0; i < darray_length(list); ++i) {
        char path[VFS_PATH_MAX];
        if (!editor_assets_is_inside(list[i], from) || snprintf(path, sizeof(path), "%s%s", to, list[i] + length) >= (int)sizeof(path)) continue;
        string_free(list[i]);
        list[i] = string_duplicate(path);
        has_any = true;
    }
    return has_any;
}

void asset_browser_places_moved(EDITOR* editor, const char* from, const char* to) {
    ASSET_BROWSER_PLACES* places = &editor->asset_browser.places;
    if (!places->visited) return;
    places_load(editor);
    list_moved(places->visited, from, to);
    if (list_moved(places->favorites, from, to)) favorites_save(editor);
}
//END Favorites

//START Saving
static void look_text(const EDITOR* editor, char* out_text, u64 size) {
    const ASSET_BROWSER_PLACES* places = &editor->asset_browser.places;
    snprintf(out_text, size, "sort %u grid %u cells %.2f tree %u %.1f", (u32)places->sort, editor->asset_browser.is_grid ? 1u : 0u, (f64)places->cell_scale, places->hides_tree ? 0u : 1u, (f64)places->tree_width);
}

static void places_load(EDITOR* editor) {
    ASSET_BROWSER_PLACES* places = &editor->asset_browser.places;
    if (places->is_loaded || !places->favorites) return;
    places->is_loaded = true;
    char text[256];
    u32 sort, is_grid, has_tree;
    f32 cells, width;
    if (editor_local_load(&editor->project, "asset_browser", text, sizeof(text)) && sscanf(text, "sort %u grid %u cells %f tree %u %f", &sort, &is_grid, &cells, &has_tree, &width) == 5) {
        places->sort = sort < ASSET_SORT_COUNT ? (E_ASSET_SORT)sort : ASSET_SORT_NAME;
        editor->asset_browser.is_grid = is_grid != 0;
        if (cells >= ASSET_CELL_SCALE_MIN && cells <= ASSET_CELL_SCALE_MAX) places->cell_scale = cells;
        places->hides_tree = !has_tree;
        if (width >= 6.0f && width <= 100.0f) places->tree_width = width;
    }
    static char favorites[FAVORITES_TEXT_MAX];
    if (editor_local_load(&editor->project, "asset_favorites", favorites, sizeof(favorites))) {
        for (char* part = favorites; part && *part && darray_length(places->favorites) < FAVORITES_MAX;) {
            char* end = strchr(part, '|');
            if (end) *end = 0;
            if (*part && !asset_browser_favorite_is(places, part)) {
                char* copy = string_duplicate(part);
                darray_push(places->favorites, copy);
            }
            part = end ? end + 1 : 0;
        }
    }
    editor->asset_browser.is_old = true;
    look_text(editor, places->saved, sizeof(places->saved));
}

void asset_browser_places_update(EDITOR* editor) {
    ASSET_BROWSER_PLACES* places = &editor->asset_browser.places;
    places_load(editor);
    char text[256];
    look_text(editor, text, sizeof(text));
    if (strcmp(text, places->saved) == 0 || ui_capture_get() != UI_ID_NONE || input_is_button_pressed(BUTTON_LEFT)) return;
    memcpy(places->saved, text, sizeof(text));
    editor_local_save(&editor->project, "asset_browser", text);
}
//END Saving

//START Typed paths
static b8 folder_is_there(const EDITOR* editor, const char* path) {
    if (strcmp(path, "res://") == 0) return true;
    if (editor_code_is_path(path)) {
        if (strcmp(path, EDITOR_CODE_ROOT) == 0) return editor->code_files.is_mounted;
        char** folders = editor->code_files.folders;
        for (u32 i = 0; folders && i < darray_length(folders); ++i) if (strcmp(folders[i], path) == 0) return true;
        return false;
    }
    ASSET_REGISTRY* registry = resource_system_registry();
    const u32 count = registry ? asset_registry_folder_count(registry) : 0;
    for (u32 i = 0; i < count; ++i) {
        const char* folder = asset_registry_folder_at(registry, i);
        if (folder && strcmp(folder, path) == 0) return true;
    }
    return false;
}

static b8 file_is_there(const EDITOR* editor, const char* path) {
    char** files = editor->code_files.files;
    if (editor_code_is_path(path)) {
        for (u32 i = 0; files && i < darray_length(files); ++i) if (strcmp(files[i], path) == 0) return true;
        return false;
    }
    ASSET_INFO info;
    ASSET_REGISTRY* registry = resource_system_registry();
    return registry && asset_registry_find(registry, path, "", &info);
}

b8 asset_browser_path_read(const EDITOR* editor, const char* text, char out_path[VFS_PATH_MAX], b8* out_is_folder) {
    char typed[VFS_PATH_MAX], path[VFS_PATH_MAX];
    while (*text == ' ' || *text == '"' || *text == '\'') ++text;
    if (snprintf(typed, sizeof(typed), "%s", text) >= (int)sizeof(typed)) return false;
    u64 length = strlen(typed);
    while (length && (typed[length - 1] == ' ' || typed[length - 1] == '"' || typed[length - 1] == '\'')) typed[--length] = 0;
    for (char* c = typed; *c; ++c) if (*c == '\\') *c = '/';
    if (!vfs_path_is(typed)) {
        // The full path of the system, or one that begins in the first folder.
        static const char* const roots[] = {"res://", EDITOR_CODE_ROOT};
        b8 is_found = false;
        for (u32 i = 0; i < 2 && !is_found; ++i) {
            char folder[VFS_PATH_MAX];
            if (roots[i][0] == 'c' && !editor->code_files.is_mounted) continue;
            if (!vfs_resolve(roots[i], false, folder, sizeof(folder))) continue;
            u64 size = strlen(folder);
            while (size && folder[size - 1] == '/') folder[--size] = 0;
            if (!size || strncmp(typed, folder, size) != 0 || (typed[size] && typed[size] != '/')) continue;
            is_found = snprintf(path, sizeof(path), "%s%s", roots[i], typed[size] ? typed + size + 1 : "") < (int)sizeof(path);
        }
        if (!is_found && snprintf(path, sizeof(path), "res://%s", typed[0] == '/' ? typed + 1 : typed) >= (int)sizeof(path)) return false;
        memcpy(typed, path, sizeof(typed));
    }
    if (!vfs_path_normalize(typed, path, sizeof(path))) return false;
    length = strlen(path);
    if (length > 1 && path[length - 1] == '/' && path[length - 2] != '/') path[length - 1] = 0;
    *out_is_folder = folder_is_there(editor, path);
    if (!*out_is_folder && !file_is_there(editor, path)) return false;
    memcpy(out_path, path, sizeof(path));
    return true;
}
//END Typed paths

//START Other programs
b8 asset_browser_system_is_supported(void) { return editor_text_editor_is_supported(); }

void asset_browser_file_manager_open(const char* path, b8 is_folder) {
    char folder[VFS_PATH_MAX], real[VFS_PATH_MAX];
    if (is_folder) snprintf(folder, sizeof(folder), "%s", path);
    else editor_assets_folder_of(path, folder);
    if (!vfs_resolve(folder, false, real, sizeof(real)) || platform_file_show(real) != PLATFORM_ERROR_SUCCESS) ui_toast(UI_TOAST_WARNING, "No file manager could be opened.", 0.0f);
}

void asset_browser_terminal_open(const char* folder) {
    char real[VFS_PATH_MAX], program[VFS_PATH_MAX];
    b8 is_open = false;
    if (vfs_resolve(folder, false, real, sizeof(real))) {
#if defined(_WIN32)
        static const char* const names[] = {"wt.exe", "powershell.exe", "cmd.exe"};
#elif defined(__APPLE__)
        const char* const open[] = {"/usr/bin/open", "-a", "Terminal", real, 0};
        is_open = platform_process_leave(open, 0) == PLATFORM_ERROR_SUCCESS;
        static const char* const names[] = {"xterm"};
#else
        static const char* const names[] = {"x-terminal-emulator", "xdg-terminal-exec", "konsole", "gnome-terminal", "ptyxis", "kgx", "xfce4-terminal", "ghostty", "kitty", "alacritty", "wezterm", "foot", "xterm"};
        const char* chosen = getenv("TERMINAL");
        if (chosen && chosen[0] && platform_process_find(chosen, program)) {
            const char* const arguments[] = {program, 0};
            is_open = platform_process_leave(arguments, real) == PLATFORM_ERROR_SUCCESS;
        }
#endif
        for (u32 i = 0; i < sizeof(names) / sizeof(names[0]) && !is_open; ++i) {
            if (!platform_process_find(names[i], program)) continue;
            const char* const arguments[] = {program, 0};
            is_open = platform_process_leave(arguments, real) == PLATFORM_ERROR_SUCCESS;
        }
    }
    if (!is_open) ui_toast(UI_TOAST_WARNING, "No terminal was found on this computer.", 0.0f);
}
//END Other programs
#endif  // YUI_YWMAA
