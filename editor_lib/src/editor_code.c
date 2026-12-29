#include "editor_code.h"

#include <core/logger.h>
#include <core/ymemory.h>
#include <core/ystring.h>
#include <data_structures/darray.h>
#include <io/filesystem.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NAME_IN_TEMPLATES "my_game"
#define ENGINE_FILE ".ywmaa/engine.txt"
#define COMPILE_FLAGS_FILE ".ywmaa/compile_flags.txt"
#define COMPILE_COMMANDS_FILE ".ywmaa/compile_commands.json"
#define ENGINE_HEADER "engine/src/core/game_lib.h"

typedef struct TEMPLATE {
    E_EDITOR_CODE language;
    const char* path;  // with NAME_IN_TEMPLATES, as in the text
    const char* text;
} TEMPLATE;

//START The files
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
static const char c_build[] = {
#embed "../templates/c/build.zig"
    , 0};
static const char c_game[] = {
#embed "../templates/c/src/my_game.c"
    , 0};
static const char c_clangd[] = {
#embed "../templates/c/.clangd"
    , 0};
static const char c_vscode[] = {
#embed "../templates/c/.vscode/c_cpp_properties.json"
    , 0};
static const char zig_build[] = {
#embed "../templates/zig/build.zig"
    , 0};
static const char zig_game[] = {
#embed "../templates/zig/src/my_game.zig"
    , 0};
#pragma clang diagnostic pop

static const TEMPLATE templates[] = {
    {EDITOR_CODE_C, "build.zig", c_build},
    {EDITOR_CODE_C, ".clangd", c_clangd},
    {EDITOR_CODE_C, ".vscode/c_cpp_properties.json", c_vscode},
    {EDITOR_CODE_C, "src/my_game.c", c_game},
    {EDITOR_CODE_ZIG, "build.zig", zig_build},
    {EDITOR_CODE_ZIG, "src/my_game.zig", zig_game},
};
//END The files

void editor_code_name(const char* name, char out_name[EDITOR_CODE_NAME_MAX]) {
    u32 length = 0;
    // A function can't begin with a digit.
    for (const char* c = name; *c && length + 1 < EDITOR_CODE_NAME_MAX; ++c) {
        const b8 is_letter = (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z'), is_digit = *c >= '0' && *c <= '9';
        if (is_letter || (is_digit && length)) out_name[length++] = (char)tolower(*c);
        else if (!is_digit && length && out_name[length - 1] != '_') out_name[length++] = '_';
    }
    while (length && out_name[length - 1] == '_') --length;
    out_name[length] = 0;
    if (!length) snprintf(out_name, EDITOR_CODE_NAME_MAX, NAME_IN_TEMPLATES);
}

// With the game's name in place of that in the templates.
static u64 name_put(const char* text, const char* name, char* out, u64 capacity) {
    u64 length = 0;
    const u64 name_length = strlen(name), old_length = sizeof(NAME_IN_TEMPLATES) - 1;
    while (*text) {
        const b8 is_name = strncmp(text, NAME_IN_TEMPLATES, old_length) == 0;
        const u64 added = is_name ? name_length : 1;
        if (length + added + 1 > capacity) return 0;
        memcpy(out + length, is_name ? name : text, added);
        length += added;
        text += is_name ? old_length : 1;
    }
    out[length] = 0;
    return length;
}

b8 editor_code_exists(const PROJECT* project) {
    char path[VFS_PATH_MAX];
    return project_path(project, "build.zig", path) && filesystem_exists(path);
}

b8 editor_code_create(PROJECT* project, E_EDITOR_CODE language) {
    if (language == EDITOR_CODE_NONE) return true;
    if (editor_code_exists(project)) {
        PRINT_ERROR("The project '%s' has a build.zig already.", project->name);
        return false;
    }
    char name[EDITOR_CODE_NAME_MAX];
    editor_code_name(project->name, name);
    // Last to first: with a build.zig, everything that it needs is there.
    for (u32 i = sizeof(templates) / sizeof(templates[0]); i-- > 0;) {
        const TEMPLATE* file = &templates[i];
        if (file->language != language) continue;
        char inside[VFS_PATH_MAX], path[VFS_PATH_MAX], text[8192];
        const u64 length = name_put(file->text, name, text, sizeof(text));
        if (!length || !name_put(file->path, name, inside, sizeof(inside)) || !project_path(project, inside, path) || !filesystem_create_parent_folders(path) ||
            (!filesystem_exists(path) && !filesystem_write_file(path, text, length))) {
            PRINT_ERROR("'%s' can't be written.", file->path);
            return false;
        }
    }
    PROJECT changed = *project;
    snprintf(changed.game_lib, sizeof(changed.game_lib), "%s", name);
    if (!project_save(&changed)) return false;
    *project = changed;
    return true;
}

//START Where the engine is
static b8 engine_above(const char* path, char out_folder[VFS_PATH_MAX]) {
    if (snprintf(out_folder, VFS_PATH_MAX, "%s", path) >= VFS_PATH_MAX) return false;
    for (char* c = out_folder; *c; ++c) if (*c == '\\') *c = '/';
    while (out_folder[0]) {
        char header[VFS_PATH_MAX];
        if (snprintf(header, sizeof(header), "%s/" ENGINE_HEADER, out_folder) < (int)sizeof(header) && filesystem_exists(header)) return true;
        char* slash = strrchr(out_folder, '/');
        if (!slash) break;
        *slash = 0;
    }
    out_folder[0] = 0;
    return false;
}

b8 editor_engine_find(const char* program, char out_folder[VFS_PATH_MAX]) {
    out_folder[0] = 0;
    return program && program[0] && engine_above(program, out_folder);
}

static b8 write_if_changed(const char* path, const char* bytes, u64 length) {
    if (filesystem_exists(path)) {
        // Zig builds everything again (and clangd re-indexes) when it changes.
        u64 size = 0;
        char* text = filesystem_read_file(path, &size);
        const b8 is_same = text && size == length && memcmp(text, bytes, size) == 0;
        if (text) yfree(text);
        if (is_same) return true;
    }
    return filesystem_create_parent_folders(path) && filesystem_write_file(path, bytes, length);
}

static void path_normalize_slashes(char* path) {
    for (char* c = path; *c; ++c) if (*c == '\\') *c = '/';
}

static void full_path_resolve(const char* path, char out[VFS_PATH_MAX]) {
#ifdef _WIN32
    char* full = _fullpath(0, path, 0);
#else
    char* full = realpath(path, 0);
#endif
    if (full && strlen(full) < VFS_PATH_MAX) snprintf(out, VFS_PATH_MAX, "%s", full);
    else snprintf(out, VFS_PATH_MAX, "%s", path);
    free(full);
    path_normalize_slashes(out);
    u64 len = strlen(out);
    while (len > 1 && out[len - 1] == '/') out[--len] = 0;
}

static b8 engine_file_read(const char* path, char out_engine[VFS_PATH_MAX]) {
    out_engine[0] = 0;
    if (!filesystem_exists(path)) return false;
    u64 size = 0;
    char* text = filesystem_read_file(path, &size);
    if (!text) return false;
    u64 start = 0;
    while (start < size && (text[start] == ' ' || text[start] == '\t' || text[start] == '\r' || text[start] == '\n')) ++start;
    u64 end = size;
    while (end > start && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\r' || text[end - 1] == '\n')) --end;
    const u64 len = end - start;
    const b8 ok = len > 0 && len < VFS_PATH_MAX;
    if (ok) {
        memcpy(out_engine, text + start, len);
        out_engine[len] = 0;
    }
    yfree(text);
    return ok;
}

typedef struct C_SCAN {
    char** folders;
    char** files;
    const char* current_rel;
} C_SCAN;

static b8 has_c_suffix(const char* name) {
    const u64 len = strlen(name);
    return len > 2 && strcmp(name + len - 2, ".c") == 0;
}

static void c_scan_entry(const char* name, b8 is_folder, void* user) {
    C_SCAN* scan = user;
    if (name[0] == '.') return;
    char rel[VFS_PATH_MAX];
    if (snprintf(rel, sizeof(rel), "%s/%s", scan->current_rel, name) >= (int)sizeof(rel)) return;
    if (is_folder) {
        char* copy = string_duplicate(rel);
        darray_push(scan->folders, copy);
    } else if (has_c_suffix(name)) {
        char* copy = string_duplicate(rel);
        darray_push(scan->files, copy);
    }
}

static int c_path_compare(const void* a, const void* b) {
    return strcmp(*(const char* const*)a, *(const char* const*)b);
}

static void buf_append_bytes(char** buf, const char* data, u64 len) {
    for (u64 i = 0; i < len; ++i) darray_push(*buf, data[i]);
}

static void buf_append_str(char** buf, const char* text) {
    buf_append_bytes(buf, text, strlen(text));
}

static void buf_append_json_str(char** buf, const char* text) {
    darray_push(*buf, '"');
    for (const unsigned char* c = (const unsigned char*)text; *c; ++c) {
        if (*c == '\\') buf_append_bytes(buf, "\\\\", 2);
        else if (*c == '"') buf_append_bytes(buf, "\\\"", 2);
        else if (*c < 0x20) {
            char esc[8];
            const i32 n = snprintf(esc, sizeof(esc), "\\u%04x", *c);
            if (n > 0) buf_append_bytes(buf, esc, (u64)n);
        } else {
            darray_push(*buf, (char)*c);
        }
    }
    darray_push(*buf, '"');
}

static void lsp_files_write(const PROJECT* project, const char* engine) {
    char engine_full[VFS_PATH_MAX], project_full[VFS_PATH_MAX];
    char flags_path[VFS_PATH_MAX], cmds_path[VFS_PATH_MAX];
    if (!project_path(project, COMPILE_FLAGS_FILE, flags_path) || !project_path(project, COMPILE_COMMANDS_FILE, cmds_path)) return;
    full_path_resolve(engine, engine_full);
    full_path_resolve(project->folder, project_full);

    char inc_engine[VFS_PATH_MAX + 32], inc_ui[VFS_PATH_MAX + 32], inc_src[VFS_PATH_MAX + 16];
    snprintf(inc_engine, sizeof(inc_engine), "-I%s/engine/src", engine_full);
    snprintf(inc_ui, sizeof(inc_ui), "-I%s/ywmaa_ui/src", engine_full);
    snprintf(inc_src, sizeof(inc_src), "-I%s/src", project_full);

    char* flags = darray_create(char);
    buf_append_str(&flags, inc_engine);
    buf_append_str(&flags, "\n");
    buf_append_str(&flags, inc_ui);
    buf_append_str(&flags, "\n");
    buf_append_str(&flags, inc_src);
    buf_append_str(&flags, "\n-DYIMPORT\n");
    if (!write_if_changed(flags_path, flags, darray_length(flags))) PRINT_WARNING("'%s' can't be written, so C language servers may not find engine headers.", flags_path);
    darray_destroy(flags);

    C_SCAN scan = {.folders = darray_create(char*), .files = darray_create(char*)};
    char src_path[VFS_PATH_MAX];
    if (project_path(project, "src", src_path) && filesystem_exists(src_path)) {
        char* root_rel = string_duplicate("src");
        darray_push(scan.folders, root_rel);
        for (u32 i = 0; i < darray_length(scan.folders); ++i) {
            char abs_folder[VFS_PATH_MAX], rel_copy[VFS_PATH_MAX];
            snprintf(rel_copy, sizeof(rel_copy), "%s", scan.folders[i]);
            if (!project_path(project, rel_copy, abs_folder)) continue;
            scan.current_rel = rel_copy;
            filesystem_list(abs_folder, c_scan_entry, &scan);
        }
    }

    const u32 file_count = darray_length(scan.files);
    if (file_count > 0) {
        qsort(scan.files, file_count, sizeof(char*), c_path_compare);
        char* json = darray_create(char);
        buf_append_str(&json, "[\n");
        for (u32 i = 0; i < file_count; ++i) {
            char abs_file[VFS_PATH_MAX];
            snprintf(abs_file, sizeof(abs_file), "%s/%s", project_full, scan.files[i]);
            buf_append_str(&json, "  {\n    \"directory\": ");
            buf_append_json_str(&json, project_full);
            buf_append_str(&json, ",\n    \"file\": ");
            buf_append_json_str(&json, abs_file);
            buf_append_str(&json, ",\n    \"arguments\": [\n      \"clang\",\n      ");
            buf_append_json_str(&json, inc_engine);
            buf_append_str(&json, ",\n      ");
            buf_append_json_str(&json, inc_ui);
            buf_append_str(&json, ",\n      ");
            buf_append_json_str(&json, inc_src);
            buf_append_str(&json, ",\n      \"-DYIMPORT\",\n      \"-c\",\n      ");
            buf_append_json_str(&json, scan.files[i]);
            buf_append_str(&json, "\n    ]\n  }");
            buf_append_str(&json, i + 1 < file_count ? ",\n" : "\n");
        }
        buf_append_str(&json, "]\n");
        if (!write_if_changed(cmds_path, json, darray_length(json))) PRINT_WARNING("'%s' can't be written, so C language servers may not find project files.", cmds_path);
        darray_destroy(json);

        char root_clangd[VFS_PATH_MAX], root_flags[VFS_PATH_MAX], root_cmds[VFS_PATH_MAX];
        if (project_path(project, ".clangd", root_clangd) && project_path(project, "compile_flags.txt", root_flags) && project_path(project, "compile_commands.json", root_cmds) &&
            !filesystem_exists(root_clangd) && !filesystem_exists(root_flags) && !filesystem_exists(root_cmds)) {
            if (!filesystem_write_file(root_clangd, c_clangd, strlen(c_clangd))) PRINT_WARNING("'%s' can't be written.", root_clangd);
        }
    } else if (filesystem_exists(cmds_path)) {
        filesystem_remove(cmds_path);
    }

    for (u32 i = 0; i < darray_length(scan.folders); ++i) string_free(scan.folders[i]);
    for (u32 i = 0; i < file_count; ++i) string_free(scan.files[i]);
    darray_destroy(scan.folders);
    darray_destroy(scan.files);
}

void editor_engine_tell(const PROJECT* project, const char* program) {
    char engine[VFS_PATH_MAX], path[VFS_PATH_MAX], line[VFS_PATH_MAX + 1];
    if (!editor_code_exists(project) || !project_path(project, ENGINE_FILE, path)) return;
    if (editor_engine_find(program, engine)) {
        const u64 length = (u64)snprintf(line, sizeof(line), "%s\n", engine);
        if (!write_if_changed(path, line, length)) PRINT_WARNING("'%s' can't be written, so the project's code may not find the engine.", path);
    } else if (!engine_file_read(path, engine)) {
        PRINT_WARNING("This editor isn't in the engine's folder, so the project's code can't find the engine. Write the folder of YwmaaEngine into '%s'.", path);
        return;
    }
    if (engine[0]) lsp_files_write(project, engine);
}
//END Where the engine is
