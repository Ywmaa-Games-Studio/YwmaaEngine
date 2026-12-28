#pragma once
// The window for a new project: its name, where its folder goes, and in which language its code is.

#include <core/project.h>
#include <defines.h>

#include "editor_code.h"

struct EDITOR;

typedef struct EDITOR_NEW_PROJECT {
    b8 is_open;
    char name[PROJECT_NAME_MAX];
    char folder[VFS_PATH_MAX];  // that the project's own folder goes into
    i32 code;                   // E_EDITOR_CODE
    b8 has_zig;                 // on this computer
    b8 builds_first;            // it was just made: a library that isn't there is no surprise
} EDITOR_NEW_PROJECT;

void editor_new_project_open(struct EDITOR* editor);
/** @brief What the dialog for the folder answered. */
void editor_new_project_folder_set(struct EDITOR* editor, const char* folder);
void editor_new_project_build(struct EDITOR* editor);
/** @brief The folder of the project that would be made. */
b8 editor_new_project_path(const EDITOR_NEW_PROJECT* state, char out_path[VFS_PATH_MAX]);
/** @brief Gives an open project its first code, and builds it. */
void editor_code_add(struct EDITOR* editor, E_EDITOR_CODE language);
