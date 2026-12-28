#include "editor_text_editor.h"

#include <core/logger.h>
#include <core/ystring.h>
#include <io/filesystem.h>
#include <platform/platform_process.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct KNOWN {
    const char* id;
    const char* name;
    const char* arguments;
    const char* programs[5];  // in PATH, or full paths, where %NAME% is a variable of Windows
} KNOWN;

// The first one that is there is used, so those for code come before those for any text. Only programs with a window: there may be
// no terminal.
static const KNOWN known[] = {
#if defined(_WIN32)
    {"vscode", "Visual Studio Code", "\"{project}\" --goto \"{file}:{line}\"", {"%LOCALAPPDATA%/Programs/Microsoft VS Code/Code.exe", "%ProgramFiles%/Microsoft VS Code/Code.exe"}},
    {"vscodium", "VSCodium", "\"{project}\" --goto \"{file}:{line}\"", {"%LOCALAPPDATA%/Programs/VSCodium/VSCodium.exe", "%ProgramFiles%/VSCodium/VSCodium.exe"}},
    {"cursor", "Cursor", "\"{project}\" --goto \"{file}:{line}\"", {"%LOCALAPPDATA%/Programs/cursor/Cursor.exe"}},
    {"zed", "Zed", "\"{project}\" \"{file}:{line}\"", {"%LOCALAPPDATA%/Programs/Zed/Zed.exe", "zed"}},
    {"sublime", "Sublime Text", "\"{file}:{line}\"", {"%ProgramFiles%/Sublime Text/subl.exe", "subl"}},
    {"notepad++", "Notepad++", "-n{line} \"{file}\"", {"%ProgramFiles%/Notepad++/notepad++.exe", "%ProgramFiles(x86)%/Notepad++/notepad++.exe"}},
    {"kate", "Kate", "--line {line} \"{file}\"", {"kate", "%ProgramFiles%/Kate/bin/kate.exe"}},
#else
    {"vscode", "Visual Studio Code", "\"{project}\" --goto \"{file}:{line}\"", {"code", "com.visualstudio.code", "/Applications/Visual Studio Code.app/Contents/Resources/app/bin/code"}},
    {"vscodium", "VSCodium", "\"{project}\" --goto \"{file}:{line}\"", {"codium", "vscodium", "com.vscodium.codium", "/Applications/VSCodium.app/Contents/Resources/app/bin/codium"}},
    {"cursor", "Cursor", "\"{project}\" --goto \"{file}:{line}\"", {"cursor", "/Applications/Cursor.app/Contents/Resources/app/bin/cursor"}},
    // "zed" can also be the program of a file system, which wouldn't open a window.
    {"zed", "Zed", "\"{project}\" \"{file}:{line}\"", {"zeditor", "zedit", "dev.zed.Zed", "zed", "/Applications/Zed.app/Contents/MacOS/cli"}},
    {"sublime", "Sublime Text", "\"{file}:{line}\"", {"subl", "sublime_text", "com.sublimetext.three", "/Applications/Sublime Text.app/Contents/SharedSupport/bin/subl"}},
    {"kate", "Kate", "--line {line} \"{file}\"", {"kate", "org.kde.kate"}},
    {"kwrite", "KWrite", "--line {line} \"{file}\"", {"kwrite", "org.kde.kwrite"}},
    {"geany", "Geany", "--line {line} \"{file}\"", {"geany", "org.geany.Geany"}},
    {"gnome-builder", "GNOME Builder", "\"{file}\"", {"gnome-builder", "org.gnome.Builder"}},
    {"gedit", "gedit", "+{line} \"{file}\"", {"gedit", "org.gnome.gedit"}},
    {"gnome-text-editor", "GNOME Text Editor", "\"{file}\"", {"gnome-text-editor", "org.gnome.TextEditor"}},
#endif
};

//START Commands
// A name in %...% at the start is a variable. False if it isn't set.
static b8 program_find(const char* program, char out_path[VFS_PATH_MAX]) {
    char path[VFS_PATH_MAX];
    const char* end = program[0] == '%' ? strchr(program + 1, '%') : 0;
    if (!end) return platform_process_find(program, out_path);
    char name[64];
    snprintf(name, sizeof(name), "%.*s", (int)(end - program - 1), program + 1);
    const char* value = getenv(name);
    return value && value[0] && snprintf(path, sizeof(path), "%s%s", value, end + 1) < (int)sizeof(path) && platform_process_find(path, out_path);
}

static b8 known_find(const KNOWN* editor, char out_path[VFS_PATH_MAX]) {
    for (u32 i = 0; i < sizeof(editor->programs) / sizeof(editor->programs[0]) && editor->programs[i]; ++i) if (program_find(editor->programs[i], out_path)) return true;
    return false;
}

b8 editor_command_split(const char* command, const char* project_folder, const char* file, u32 line, char* buffer, u64 size, const char* out_parts[EDITOR_COMMAND_PARTS_MAX]) {
    char number[16];
    snprintf(number, sizeof(number), "%u", line ? line : 1u);
    const struct {
        const char* name;
        const char* value;
    } places[] = {{"{file}", file}, {"{line}", number}, {"{project}", project_folder}};
    u32 count = 0;
    u64 length = 0;
    char quote = 0;
    b8 is_part = false;
    for (const char* c = command;; ++c) {
        if (!quote && (!*c || *c == ' ' || *c == '\t')) {
            if (is_part) {
                if (length + 1 > size) return false;
                buffer[length++] = 0;
            }
            is_part = false;
            if (!*c) break;
            continue;
        }
        if (!*c) return false;  // a quote without an end
        if (!is_part) {
            if (count + 1 >= EDITOR_COMMAND_PARTS_MAX) return false;
            out_parts[count++] = buffer + length;
            is_part = true;
        }
        if (quote ? *c == quote : (*c == '"' || *c == '\'')) {
            quote = quote ? 0 : *c;
            continue;
        }
        const char* added = c;
        u64 added_length = 1;
        for (u32 i = 0; i < sizeof(places) / sizeof(places[0]); ++i) {
            if (strncmp(c, places[i].name, strlen(places[i].name)) != 0) continue;
            added = places[i].value;
            added_length = strlen(added);
            c += strlen(places[i].name) - 1;
            break;
        }
        if (length + added_length + 1 > size) return false;
        memcpy(buffer + length, added, added_length);
        length += added_length;
    }
    out_parts[count] = 0;
    return count > 0;
}
//END Commands

b8 editor_text_editor_is_supported(void) {
#if defined(__EMSCRIPTEN__) || defined(__ANDROID__)
    return false;
#else
    return true;
#endif
}

b8 editor_text_editor_get(u32 index, EDITOR_TEXT_EDITOR_INFO* out_info) {
    if (index >= sizeof(known) / sizeof(known[0])) return false;
    char path[VFS_PATH_MAX];
    *out_info = (EDITOR_TEXT_EDITOR_INFO){.id = known[index].id, .name = known[index].name, .is_there = known_find(&known[index], path)};
    return true;
}

const char* editor_text_editor_name(u32 index) {
    return index < sizeof(known) / sizeof(known[0]) ? known[index].name : 0;
}

const char* editor_text_editor_id(u32 index) {
    return index < sizeof(known) / sizeof(known[0]) ? known[index].id : 0;
}

// A full path, as the other program may run somewhere else.
static b8 full_path_get(const char* path, char out_path[VFS_PATH_MAX]) {
    char resolved[VFS_PATH_MAX];
    if (!vfs_path_is(path)) snprintf(resolved, sizeof(resolved), "%s", path);
    else if (!vfs_resolve(path, false, resolved, sizeof(resolved))) return false;
#ifdef _WIN32
    char* full = _fullpath(0, resolved, 0);
#else
    char* full = realpath(resolved, 0);
#endif
    const b8 result = full && strlen(full) < VFS_PATH_MAX;
    if (result) snprintf(out_path, VFS_PATH_MAX, "%s", full);
    free(full);
    return result;
}

b8 editor_text_editor_open(const EDITOR_TEXT_EDITOR* settings, const char* project_folder, const char* path, u32 line) {
    char file[VFS_PATH_MAX], project[VFS_PATH_MAX];
    if (!full_path_get(path, file)) {
        PRINT_ERROR("There is no file '%s'.", path);
        return false;
    }
    if (!full_path_get(project_folder, project)) snprintf(project, sizeof(project), "%s", project_folder);
    char program[VFS_PATH_MAX], buffer[VFS_PATH_MAX * 4];
    const char* parts[EDITOR_COMMAND_PARTS_MAX + 1];
    if (strings_equal(settings->id, "own")) {
        if (!editor_command_split(settings->command, project, file, line, buffer, sizeof(buffer), parts)) {
            PRINT_ERROR("The command for the text editor can't be used: %s", settings->command[0] ? settings->command : "there is none.");
            return false;
        }
        if (!platform_process_find(parts[0], program)) {
            PRINT_ERROR("There is no program '%s'.", parts[0]);
            return false;
        }
        parts[0] = program;
        return platform_process_leave(parts, project) == PLATFORM_ERROR_SUCCESS;
    }
    for (u32 i = 0; i < sizeof(known) / sizeof(known[0]) && !strings_equal(settings->id, "system"); ++i) {
        if ((settings->id[0] && !strings_equal(settings->id, known[i].id)) || !known_find(&known[i], program)) continue;
        parts[0] = program;
        return editor_command_split(known[i].arguments, project, file, line, buffer, sizeof(buffer), parts + 1) && platform_process_leave(parts, project) == PLATFORM_ERROR_SUCCESS;
    }
    if (settings->id[0] && !strings_equal(settings->id, "system")) PRINT_WARNING("The text editor '%s' isn't on this computer anymore, so the system chooses one.", settings->id);
    return platform_file_show(file) == PLATFORM_ERROR_SUCCESS;
}

b8 editor_text_place_find(const char* text, char out_path[VFS_PATH_MAX], u32* out_line) {
    // The first ":<number>:" with a file's name before it, which has an ending. "C:/" is a drive.
    for (const char* colon = strchr(text, ':'); colon; colon = strchr(colon + 1, ':')) {
        const char* c = colon + 1;
        u32 line = 0;
        while (isdigit((u8)*c) && line < 100000000u) line = line * 10u + (u32)(*c++ - '0');
        if (c == colon + 1 || !line || (*c != ':' && *c != ' ' && *c != ')' && *c != ',' && *c)) continue;
        const char* start = colon;
        // Paths with spaces are only known from the start of the line, after "[build] ".
        while (start > text && !strchr("\"'(<>|\t", start[-1])) --start;
        while (*start == ' ' || *start == '[' || (*start == ':' && start > text && start[-1] == ']')) {
            const char* end = *start == '[' ? strchr(start, ']') : start;
            if (!end || end >= colon) break;
            start = end + 1;
        }
        // "In file included from src/a.h:3:"
        const char* dot = 0;
        for (const char* p = start; p < colon; ++p) if (*p == '.' && p + 1 < colon && isalpha((u8)p[1])) dot = p;
        if (!dot) continue;
        const char* from = 0;
        for (const char* p = start; p + 6 < colon; ++p) if (strncmp(p, " from ", 6) == 0) from = p + 6;
        if (from) start = from;
        const u64 length = (u64)(colon - start);
        const char* space = strchr(dot, ' ');
        if (length >= VFS_PATH_MAX || (space && space < colon)) continue;
        memcpy(out_path, start, length);
        out_path[length] = 0;
        *out_line = line;
        return true;
    }
    return false;
}
