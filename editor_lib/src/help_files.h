#pragma once
// The files of docs/scripting/, which build.zig puts into the program (addHelpFiles).

#include <defines.h>

typedef struct HELP_FILE {
    const char* page;  // its path in docs/scripting without the ending, such as "reference/world"
    const char* text;
    u32 length;
} HELP_FILE;

extern const HELP_FILE help_files[];  // sorted by page
extern const u32 help_file_count;
