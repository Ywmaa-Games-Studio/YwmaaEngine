#pragma once
// Plays the project in a program of its own (`ywmaa --run`), so that a crash of the game can't take the editor along. What the
// game prints is in the console, and so is how it ended. Before it starts, the open scene is saved (editor_request with
// EDITOR_REQUEST_PLAY). Inside a game there is none of this: that one runs already.

#include <defines.h>
#include <core/logger.h>
#include <core/uuid.h>
#include <io/vfs.h>

struct EDITOR;

typedef enum E_EDITOR_PLAY {
    EDITOR_PLAY_NONE = 0,
    EDITOR_PLAY_WAITS,    // for the game's library, which is being built
    EDITOR_PLAY_RUNS,
    EDITOR_PLAY_STOPS,    // it was asked to end
} E_EDITOR_PLAY;

typedef struct EDITOR_PLAY {
    char program[VFS_PATH_MAX];  // "": there is no Play
    E_EDITOR_PLAY state;
    u32 process;
    f64 stop_time;  // when it was asked to end
    b8 starts_again;  // once it has ended

    // What is played, or comes next.
    ASSET_ID scene;  // ASSET_ID_NONE: the entry scene
    char view[256];  // the editor's camera, for a scene without one. "": it shows another scene

    E_LOG_LEVEL level;      // of the last line: those after it can belong to it
    char first_error[256];  // of the game
    char crash[256];        // what it printed when it crashed: the system only knows that it ended itself then
    b8 failed;              // the last one didn't end by itself or by Stop
} EDITOR_PLAY;

/** @brief Whether the open project can be played from here. */
b8 editor_play_is_there(const struct EDITOR* editor);
b8 editor_play_is_running(const struct EDITOR* editor);
/** @brief At once, with what is in the files. A game that runs is stopped first. @param is_open_scene Not the entry scene, but the open one. */
void editor_play_start(struct EDITOR* editor, b8 is_open_scene);
/** @brief Asks the game to end, so that it can save. If it doesn't, it is ended after 3 seconds, or by the second call. */
void editor_play_stop(struct EDITOR* editor);
/** @brief Ends it without waiting, for another project and at the end. */
void editor_play_close(struct EDITOR* editor);
/** @brief Every frame. */
void editor_play_update(struct EDITOR* editor);
/** @brief The buttons, in the row of the menus. */
void editor_play_tools_build(struct EDITOR* editor);
