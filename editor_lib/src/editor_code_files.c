#include "editor_code_files.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <core/engine.h>
#include <core/ystring.h>
#include <data_structures/darray.h>
#include <io/filesystem.h>
#include <platform/platform_trash.h>
#include <ui/ui_widgets.h>

#include <stdio.h>
#include <string.h>

b8 editor_code_is_path(const char* path) {
    return strncmp(path, EDITOR_CODE_ROOT, sizeof(EDITOR_CODE_ROOT) - 1) == 0;
}

static b8 has_ending(const char* path, const char* ending) {
    const u64 length = strlen(path), ending_length = strlen(ending);
    return length > ending_length && strcmp(path + length - ending_length, ending) == 0;
}

const char* editor_code_kind(const char* path) {
    if (has_ending(path, ".zig")) return "Zig";
    if (has_ending(path, ".c") || has_ending(path, ".m")) return "C";
    if (has_ending(path, ".cpp") || has_ending(path, ".cc")) return "C++";
    return has_ending(path, ".h") || has_ending(path, ".hpp") ? "header" : "file";
}

//START Lists
static void paths_clear(char** paths) {
    for (u32 i = 0; i < darray_length(paths); ++i) string_free(paths[i]);
    darray_clear(paths);
}

void editor_code_files_open(EDITOR* editor) {
    EDITOR_CODE_FILES* code = &editor->code_files;
    if (!code->folders) *code = (EDITOR_CODE_FILES){.folders = darray_create(char*), .files = darray_create(char*)};
    code->is_mounted = !editor->is_embedded && vfs_mount("code", editor->project.folder, false);
    code->is_old = true;
}

void editor_code_files_destroy(EDITOR* editor) {
    EDITOR_CODE_FILES* code = &editor->code_files;
    if (!code->folders) return;
    paths_clear(code->folders);
    paths_clear(code->files);
    darray_destroy(code->folders);
    darray_destroy(code->files);
    if (code->is_mounted) vfs_unmount("code");
    *code = (EDITOR_CODE_FILES){0};
}

typedef struct FOLDER_READ {
    EDITOR_CODE_FILES* code;
    const char* folder;
} FOLDER_READ;

static void entry_add(const char* name, b8 is_folder, void* user) {
    const FOLDER_READ* read = user;
    char path[VFS_PATH_MAX];
    if (name[0] == '.' || !editor_assets_path_join(read->folder, name, path)) return;
    char* copy = string_duplicate(path);
    if (is_folder) {
        darray_push(read->code->folders, copy);
    } else {
        darray_push(read->code->files, copy);
    }
}

b8 editor_code_files_refresh(EDITOR* editor) {
    EDITOR_CODE_FILES* code = &editor->code_files;
    if (!code->is_mounted || !code->is_old) return false;
    code->is_old = code->is_zig = false;
    paths_clear(code->folders);
    paths_clear(code->files);
    static const char* const at_top[] = {EDITOR_CODE_ROOT "build.zig", EDITOR_CODE_ROOT "build.zig.zon"};
    for (u32 i = 0; i < sizeof(at_top) / sizeof(at_top[0]); ++i) {
        if (!filesystem_exists(at_top[i])) continue;
        char* copy = string_duplicate(at_top[i]);
        darray_push(code->files, copy);
    }
    if (!filesystem_exists(EDITOR_CODE_ROOT "src")) return true;
    char* sources = string_duplicate(EDITOR_CODE_ROOT "src");
    darray_push(code->folders, sources);
    // Those that are found are read later in the same loop.
    for (u32 i = 0; i < darray_length(code->folders); ++i) {
        char folder[VFS_PATH_MAX];
        snprintf(folder, sizeof(folder), "%s", code->folders[i]);
        filesystem_list(folder, entry_add, &(FOLDER_READ){code, folder});
    }
    for (u32 i = 0; i < darray_length(code->files); ++i) code->is_zig |= strncmp(code->files[i], EDITOR_CODE_ROOT "src/", sizeof(EDITOR_CODE_ROOT "src/") - 1) == 0 && has_ending(code->files[i], ".zig");
    return true;
}
//END Lists

//START Changing files
static b8 problem_tell(const char* text) {
    ui_toast(UI_TOAST_ERROR, text, 8.0f);
    return false;
}

b8 editor_code_file_new(EDITOR* editor, const char* folder, E_EDITOR_CODE_FILE kind, char out_path[VFS_PATH_MAX]) {
    static const struct {
        const char* ending;
        const char* text;
    } kinds[] = {
        [EDITOR_CODE_FILE_C] = {".c", "#include \"ywmaa.h\"\n\n"},
        [EDITOR_CODE_FILE_HEADER] = {".h", "#pragma once\n\n#include \"defines.h\"\n\n"},
        [EDITOR_CODE_FILE_ZIG] = {".zig", "const ywmaa = @import(\"ywmaa\");\n\n"},
    };
    for (u32 number = 1; number < 1000; ++number) {
        char name[48];
        if (number == 1) snprintf(name, sizeof(name), "new_file%s", kinds[kind].ending);
        else snprintf(name, sizeof(name), "new_file_%u%s", number, kinds[kind].ending);
        if (!editor_assets_path_join(folder, name, out_path)) return false;
        if (filesystem_exists(out_path)) continue;
        if (!filesystem_write_file(out_path, kinds[kind].text, strlen(kinds[kind].text))) return problem_tell("The file can't be written there.");
        editor->code_files.is_old = true;
        editor_engine_tell(&editor->project, editor->play.program);
        return true;
    }
    return false;
}

b8 editor_code_rename(EDITOR* editor, const char* from, const char* to) {
    char reason[ASSET_FILES_REASON_MAX] = {0};
    if (!asset_files_name_check(editor_assets_name(to), reason)) return problem_tell(reason);
    // Another way to write the same name is only another file on some systems.
    if (filesystem_exists(to) && !strings_equali(from, to)) return problem_tell("There is something with this name already.");
    if (!filesystem_rename(from, to)) return problem_tell("It can't get this name. The console may say why.");
    editor->code_files.is_old = true;
    editor_engine_tell(&editor->project, editor->play.program);
    panel_asset_browser_moved(editor, from, to);
    editor_assets_select(editor, to);
    return true;
}

static b8 folder_remove(const char* folder);

typedef struct FOLDER_REMOVE {
    const char* folder;
    b8 ok;
} FOLDER_REMOVE;

static void entry_remove(const char* name, b8 is_folder, void* user) {
    FOLDER_REMOVE* removed = user;
    char path[VFS_PATH_MAX];
    if (!editor_assets_path_join(removed->folder, name, path)) removed->ok = false;
    else removed->ok &= is_folder ? folder_remove(path) : filesystem_remove(path);
}

static b8 folder_remove(const char* folder) {
    FOLDER_REMOVE removed = {folder, true};
    return filesystem_list(folder, entry_remove, &removed) && removed.ok && filesystem_remove(folder);
}

b8 editor_code_remove(EDITOR* editor, const char* const* paths, u32 count, b8 to_trash) {
    b8 ok = true;
    for (u32 i = 0; i < count; ++i) {
        u64 size;
        i64 modified;
        if (!filesystem_exists(paths[i])) continue;  // it went along with its folder
        if (to_trash) ok &= platform_trash(paths[i]);
        else ok &= filesystem_file_info(paths[i], &size, &modified) ? filesystem_remove(paths[i]) : folder_remove(paths[i]);
    }
    editor->code_files.is_old = true;
    editor_engine_tell(&editor->project, editor->play.program);
    editor_assets_select_clear(editor);
    engine_request_redraw();
    return ok ? true : problem_tell("Not all of it could be deleted. The console may say why.");
}
//END Changing files

//START Opening
b8 editor_text_open(EDITOR* editor, const char* path, u32 line) {
    editor_error_begin(editor);
    if (editor_text_editor_open(&editor->settings.text_editor, editor->project.folder, path, line)) return true;
    char text[VFS_PATH_MAX + 64];
    snprintf(text, sizeof(text), "'%s' can't be opened in a text editor.", editor_assets_name(path));
    return editor_error_end(editor, text);
}

b8 editor_console_place(const EDITOR* editor, const char* text, char out_path[VFS_PATH_MAX], u32* out_line) {
    char path[VFS_PATH_MAX];
    if (!editor->has_project || !editor_text_editor_is_supported() || !editor_text_place_find(text, path, out_line)) return false;
    // The compiler runs in the project's folder.
    const b8 is_full = vfs_path_is(path) || path[0] == '/' || path[0] == '\\' || (path[0] && path[1] == ':');
    const char* inside = strncmp(path, "./", 2) == 0 ? path + 2 : path;
    if (is_full) snprintf(out_path, VFS_PATH_MAX, "%s", path);
    else if (!project_path(&editor->project, inside, out_path)) return false;
    u64 size;
    i64 modified;
    return filesystem_file_info(out_path, &size, &modified);
}
//END Opening
#endif  // YUI_YWMAA
