#pragma once

#include <defines.h>
#include <platform/platform_shell.h>

struct APPLICATION;
struct TESTBED_GAME_STATE;

#define GAME_SYSTEM_PATHS_SHOWN 4

// What the "System" section of the settings shows: the system's file dialogs, notifications and tray icon.
typedef struct GAME_SYSTEM_STATE {
    u32 dialog;  // 0: none is open
    b8 is_saving;
    b8 for_second_window;
    b8 wants_own;  // the program's own dialog, also where the system has one
    b8 has_answer;
    E_PLATFORM_FILE_DIALOG_RESULT result;
    char paths[GAME_SYSTEM_PATHS_SHOWN][512];
    u32 path_count;
    b8 save_failed;

    u32 notification, notification_count, notification_clicks;
    const char* message;  // the key of a text, 0: none

    b8 has_tray;
    // What the tray shows now.
    b8 tray_is_dark;
    const void* tray_language;
} GAME_SYSTEM_STATE;

void game_system_setup(struct APPLICATION* game_instance);
void game_system_remove(struct APPLICATION* game_instance);
/** @brief Once per frame, also while the section can't be seen. */
void game_system_update(struct TESTBED_GAME_STATE* state);
#ifdef YUI_YWMAA
void game_system_build(struct TESTBED_GAME_STATE* state);
#endif
