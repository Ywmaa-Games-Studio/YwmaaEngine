#pragma once
// The log in a pane, and a line for commands (core/console.h).

#include <defines.h>
#include <core/logger.h>

#define EDITOR_CONSOLE_LINES 4096  // older ones go
#define EDITOR_CONSOLE_COMMANDS 32

typedef struct EDITOR_CONSOLE_LINE {
    char* text;
    E_LOG_LEVEL level;
} EDITOR_CONSOLE_LINE;

typedef struct EDITOR_CONSOLE {
    u8 consumer;
    EDITOR_CONSOLE_LINE lines[EDITOR_CONSOLE_LINES];  // a ring
    u32 first, count;
    //START What is shown of them
    i32 level;  // 0: all, 1: warnings and errors, 2: errors
    char search[64];
    u32 shown[EDITOR_CONSOLE_LINES];  // counted from first
    u32 shown_count;
    b8 is_changed;
    //END What is shown of them
    b8 follows;  // shows the newest line when one comes
    b8 is_new;   // the pane was just opened
    char input[512];
    char commands[EDITOR_CONSOLE_COMMANDS][512];  // the last ones, a ring
    u32 command_count;  // ever
    u32 command_back;   // how many of them the arrow keys went back
    char first_error[512];  // since somebody emptied it, for messages that say why something failed
} EDITOR_CONSOLE;

void editor_console_create(EDITOR_CONSOLE* console);
void editor_console_destroy(EDITOR_CONSOLE* console);
void editor_console_code_unload(EDITOR_CONSOLE* console);
void editor_console_code_load(EDITOR_CONSOLE* console);
/** @brief A line that isn't from this program's log, such as of the game that is played. */
void editor_console_line_add(EDITOR_CONSOLE* console, E_LOG_LEVEL level, const char* text);
void editor_console_build(EDITOR_CONSOLE* console);
/** @brief Whether `part` is in the text. Upper and lower case are the same, for ASCII. For the search fields of all panes. */
b8 editor_text_has(const char* text, const char* part);
