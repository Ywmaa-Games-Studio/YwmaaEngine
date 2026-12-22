#pragma once

#include "defines.h"
#include <core/logger.h>

typedef struct COMMAND_HISTORY_ENTRY {
    const char* command;
} COMMAND_HISTORY_ENTRY;

typedef struct DEBUG_CONSOLE_LINE {
    char* text;
    E_LOG_LEVEL level;
} DEBUG_CONSOLE_LINE;

typedef struct DEBUG_CONSOLE_STATE {
    u8 console_consumer_id;
    // darray of DEBUG_CONSOLE_LINE
    DEBUG_CONSOLE_LINE* lines;
    // darray of COMMAND_HISTORY_ENTRY
    COMMAND_HISTORY_ENTRY* history;
    i32 history_offset;

    char input_buffer[512];
    i32 filter_level;  // 0: All, 1: Warn+, 2: Error+
    b8 dirty;
    b8 visible;
    b8 scroll_to_bottom;
    b8 request_focus;
} DEBUG_CONSOLE_STATE;

void debug_console_create(DEBUG_CONSOLE_STATE* out_console_state);

b8 debug_console_load(DEBUG_CONSOLE_STATE* state);
void debug_console_unload(DEBUG_CONSOLE_STATE* state);
void debug_console_update(DEBUG_CONSOLE_STATE* state);
void debug_console_build_ui(DEBUG_CONSOLE_STATE* state);

void debug_console_on_lib_load(DEBUG_CONSOLE_STATE* state, b8 update_consumer);
void debug_console_on_lib_unload(DEBUG_CONSOLE_STATE* state);

b8 debug_console_visible(DEBUG_CONSOLE_STATE* state);
void debug_console_visible_set(DEBUG_CONSOLE_STATE* state, b8 visible);

void debug_console_move_up(DEBUG_CONSOLE_STATE* state);
void debug_console_move_down(DEBUG_CONSOLE_STATE* state);
void debug_console_move_to_top(DEBUG_CONSOLE_STATE* state);
void debug_console_move_to_bottom(DEBUG_CONSOLE_STATE* state);

void debug_console_history_back(DEBUG_CONSOLE_STATE* state);
void debug_console_history_forward(DEBUG_CONSOLE_STATE* state);
