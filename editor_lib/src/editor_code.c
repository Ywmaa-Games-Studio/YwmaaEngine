#include "editor_code.h"

#include <core/logger.h>
#include <core/ymemory.h>
#include <io/filesystem.h>

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#define NAME_IN_TEMPLATES "my_game"
#define ENGINE_FILE ".ywmaa/engine.txt"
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
static const char zig_build[] = {
#embed "../templates/zig/build.zig"
    , 0};
static const char zig_engine[] = {
#embed "../templates/zig/src/engine.h"
    , 0};
static const char zig_game[] = {
#embed "../templates/zig/src/my_game.zig"
    , 0};
#pragma clang diagnostic pop

static const TEMPLATE templates[] = {
    {EDITOR_CODE_C, "build.zig", c_build},
    {EDITOR_CODE_C, "src/my_game.c", c_game},
    {EDITOR_CODE_ZIG, "build.zig", zig_build},
    {EDITOR_CODE_ZIG, "src/engine.h", zig_engine},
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

void editor_engine_tell(const PROJECT* project, const char* program) {
    char engine[VFS_PATH_MAX], path[VFS_PATH_MAX], line[VFS_PATH_MAX + 1];
    if (!editor_code_exists(project) || !project_path(project, ENGINE_FILE, path)) return;
    if (!editor_engine_find(program, engine)) {
        if (!filesystem_exists(path)) PRINT_WARNING("This editor isn't in the engine's folder, so the project's code can't find the engine. Write the folder of YwmaaEngine into '%s'.", path);
        return;
    }
    const u64 length = (u64)snprintf(line, sizeof(line), "%s\n", engine);
    if (filesystem_exists(path)) {
        // Zig builds everything again when it changes.
        u64 size = 0;
        char* text = filesystem_read_file(path, &size);
        const b8 is_same = text && size == length && memcmp(text, line, size) == 0;
        if (text) yfree(text);
        if (is_same) return;
    }
    if (!filesystem_create_parent_folders(path) || !filesystem_write_file(path, line, length)) PRINT_WARNING("'%s' can't be written, so the project's code may not find the engine.", path);
}
//END Where the engine is
