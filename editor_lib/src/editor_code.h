#pragma once
// The game's own code in a project: the first files of it, and where the engine is that it is built with. The files are those in
// editor_lib/templates, which the guide explains (docs/scripting/first-steps.md).

#include <core/project.h>
#include <defines.h>

typedef enum E_EDITOR_CODE {
    EDITOR_CODE_NONE = 0,
    EDITOR_CODE_C,
    EDITOR_CODE_ZIG,
    EDITOR_CODE_COUNT
} E_EDITOR_CODE;

#define EDITOR_CODE_NAME_MAX 48

/** @brief A name for a folder, a library and a function: "My Game!" is my_game. "my_game" if nothing of it can be used. */
void editor_code_name(const char* name, char out_name[EDITOR_CODE_NAME_MAX]);
/**
 * @brief Writes build.zig and src/ for a project that has no build.zig, and enters the library into it. Files that are there stay.
 * @returns False, with an error in the log, if something can't be written. The project isn't changed then.
 */
b8 editor_code_create(PROJECT* project, E_EDITOR_CODE language);
b8 editor_code_exists(const PROJECT* project);

/** @brief The engine's folder with its headers, which the program is somewhere in, such as in zig-out/bin. */
b8 editor_engine_find(const char* program, char out_folder[VFS_PATH_MAX]);
/** @brief Tells the project's build.zig and C language servers where the engine is (.ywmaa/engine.txt, .ywmaa/compile_flags.txt, .ywmaa/compile_commands.json). An engine that isn't found keeps what is there. */
void editor_engine_tell(const PROJECT* project, const char* program);
