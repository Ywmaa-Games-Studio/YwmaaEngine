#pragma once
// The project's code in the Asset Browser: build.zig and what is in src/, below code://. These files aren't assets: nothing refers
// to them by an ID, so they are listed from the disk, and only when something may have changed.

#include <defines.h>
#include <io/vfs.h>

struct EDITOR;

#define EDITOR_CODE_ROOT "code://"

typedef enum E_EDITOR_CODE_FILE {
    EDITOR_CODE_FILE_C,
    EDITOR_CODE_FILE_HEADER,
    EDITOR_CODE_FILE_ZIG,
} E_EDITOR_CODE_FILE;

typedef struct EDITOR_CODE_FILES {
    b8 is_mounted;  // code:// is the project's folder. Not inside a game
    b8 is_old;
    b8 is_zig;      // the game's own files are in Zig
    char** folders;  // darrays of paths, "code://src/enemies"
    char** files;
} EDITOR_CODE_FILES;

b8 editor_code_is_path(const char* path);
/** @brief For the project that was opened. */
void editor_code_files_open(struct EDITOR* editor);
void editor_code_files_destroy(struct EDITOR* editor);
/** @brief Reads the folders if they are old. @returns Whether that happened. */
b8 editor_code_files_refresh(struct EDITOR* editor);
/** @brief "C", "header", "Zig", or "file". */
const char* editor_code_kind(const char* path);

/** @brief Makes a file with its first lines in a folder. */
b8 editor_code_file_new(struct EDITOR* editor, const char* folder, E_EDITOR_CODE_FILE kind, char out_path[VFS_PATH_MAX]);
/** @brief Another name for a file or folder. Says it in a toast if that isn't possible. */
b8 editor_code_rename(struct EDITOR* editor, const char* from, const char* to);
b8 editor_code_remove(struct EDITOR* editor, const char* const* paths, u32 count, b8 to_trash);

/** @brief Opens a file in the user's text editor. @param line From 1. 0: none. Says it in a toast if that isn't possible. */
b8 editor_text_open(struct EDITOR* editor, const char* path, u32 line);
/** @brief The file and line that a line of the console tells. @param out_path As it is found from here. False if there is none, or not on this computer. */
b8 editor_console_place(const struct EDITOR* editor, const char* text, char out_path[VFS_PATH_MAX], u32* out_line);
