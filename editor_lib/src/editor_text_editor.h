#pragma once
// Opens code and other text files in the text editor that somebody likes to use, at a line. The ones that are known are looked for
// on this computer. Without any, the system opens the file with its own program for it.

#include <defines.h>
#include <io/vfs.h>

#define EDITOR_TEXT_EDITOR_COMMAND_MAX 512

/** @brief Part of EDITOR_SETTINGS. */
typedef struct EDITOR_TEXT_EDITOR {
    char id[32];  // "": the first one that is there. "system", "own" (the command), or the id of a known one
    /** @brief The program with its path if it isn't in PATH, and what it gets, such as `my_editor "{file}" --line {line}`. {project} is the project's folder. */
    char command[EDITOR_TEXT_EDITOR_COMMAND_MAX];
} EDITOR_TEXT_EDITOR;

/** @brief The window for a command of one's own. */
typedef struct EDITOR_TEXT_EDITOR_MENU {
    b8 is_open;
    char command[EDITOR_TEXT_EDITOR_COMMAND_MAX];
    u32 looked;  // bits: the known ones that were there when the menu was opened
    b8 was_built;
} EDITOR_TEXT_EDITOR_MENU;

typedef struct EDITOR_TEXT_EDITOR_INFO {
    const char* id;
    const char* name;
    b8 is_there;
} EDITOR_TEXT_EDITOR_INFO;

/** @brief False on systems where no other program can be started. */
b8 editor_text_editor_is_supported(void);
/** @brief The known ones. False past the last. Looks at the disk, so not in every frame. */
b8 editor_text_editor_get(u32 index, EDITOR_TEXT_EDITOR_INFO* out_info);
/** @brief The same without looking. 0 past the last. */
const char* editor_text_editor_name(u32 index);
const char* editor_text_editor_id(u32 index);
/**
 * @param path A path of the system, or one with a mount such as res://.
 * @param line From 1. 0: none.
 * @returns False if nothing could be started. Whether the other program shows the file, nobody tells.
 */
b8 editor_text_editor_open(const EDITOR_TEXT_EDITOR* settings, const char* project_folder, const char* path, u32 line);

#define EDITOR_COMMAND_PARTS_MAX 16
/**
 * @brief A command in its parts, with the placeholders filled in. Quotes keep spaces together.
 * @param buffer Where the parts are.
 * @param out_parts The last one is 0.
 */
b8 editor_command_split(const char* command, const char* project_folder, const char* file, u32 line, char* buffer, u64 size, const char* out_parts[EDITOR_COMMAND_PARTS_MAX]);

/** @brief Finds the place in a line that a compiler wrote, such as "src/a.c:12:5: error: ...". The file doesn't have to be there. */
b8 editor_text_place_find(const char* text, char out_path[VFS_PATH_MAX], u32* out_line);

struct EDITOR;
/** @brief The choice as a menu inside another one. */
void editor_text_editor_menu_build(struct EDITOR* editor);
/** @brief The window for a command of one's own, if it is open. */
void editor_text_editor_question_build(struct EDITOR* editor);
