#pragma once
// Tells when files change, such as a scene that a text editor or git wrote, or a library that was built again. Also files that
// don't exist yet, or are gone for a while. Works while nothing is drawn, and costs nothing without files to watch.
//
//     u32 watch = file_watch_add("res://scenes/main.y_scene");
//     ...
//     // EVENT_CODE_FILE_CHANGED, with the watch in data.u32[0]: read the file again.
//     ...
//     file_write(...);
//     file_watch_accept(watch);  // that was me
//
// A file is looked at four times a second, and only counts as changed when it stayed the same for one more look: a compiler
// that is still writing isn't finished. Only on the main thread. On the web and on Android nothing changes files from outside.

#include "defines.h"

/** @brief How a file looks from outside. The same file with the same look wasn't written in the meantime. */
typedef struct FILE_LOOK {
    b8 exists;
    u64 size;
    /** @brief When it was written, in the system's finest unit. Only for comparing. */
    u64 modified;
} FILE_LOOK;

/** @brief Takes paths with a mount too. */
YAPI FILE_LOOK file_look_get(const char* path);
YAPI b8 file_look_is_same(FILE_LOOK a, FILE_LOOK b);

/** @returns A number that is never 0. */
YAPI u32 file_watch_add(const char* path);
/** @brief 0 and numbers that are gone do nothing. */
YAPI void file_watch_remove(u32 watch);
/** @brief The file is known as it is now: no event for that. */
YAPI void file_watch_accept(u32 watch);

// For engine.c, on every turn of the main loop.
void file_watch_update(void);
void file_watch_stop(void);
