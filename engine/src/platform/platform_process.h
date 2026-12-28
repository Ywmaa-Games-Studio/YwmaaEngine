#pragma once
// Runs other programs and reads what they print, such as a compiler. Works while nothing is drawn. Not on the web and Android.
//
//     const char* const arguments[] = {zig_path, "build", 0};
//     u32 process;
//     platform_process_start(&(PLATFORM_PROCESS_CONFIG){.arguments = arguments, .folder = project_folder,
//                                                       .on_line = line, .on_end = end, .user = me}, &process);
//
// Only on the main thread. The functions are called between frames, also on the main thread. Programs that still run when
// this one ends are stopped, with everything they started (not those of platform_process_leave). If it crashes, they are asked to end (not on macOS).

#include "platform.h"

typedef struct PLATFORM_PROCESS_CONFIG {
    /** @brief The program with its full path (platform_process_find), what it gets, and a 0 at the end. No shell is involved. */
    const char* const* arguments;
    /** @brief Where it runs. 0: where this program does. */
    const char* folder;
    /** @brief A line that it printed, also of its errors, without the end of the line. Longer ones come in parts. Can be 0. */
    void (*on_line)(const char* line, void* user);
    /**
     * @brief Once, after the last line. `code` 0 usually means that everything went well, and below 0 that it crashed or was
     * killed: platform_process_end_text says how. Not after platform_process_stop. Can be 0.
     */
    void (*on_end)(i32 code, void* user);
    void* user;
} PLATFORM_PROCESS_CONFIG;

/** @param out_process Never 0. @returns PLATFORM_ERROR_UNSUPPORTED on systems without this, PLATFORM_ERROR_LIMIT_REACHED if 8 run. */
YAPI E_PLATFORM_ERROR_CODE platform_process_start(const PLATFORM_PROCESS_CONFIG* config, u32* out_process);
/** @brief Ends it at once, with what it started. Its functions aren't called anymore. */
YAPI void platform_process_stop(u32 process);
/** @brief Asks it to end by itself, as if its window was closed. `on_end` tells when it did, which can be never. */
YAPI void platform_process_quit_ask(u32 process);
/** @brief How a program ended, for people: "It crashed: ... (SIGSEGV).", or "It ended with code 3." */
YAPI void platform_process_end_text(i32 code, char* out_text, u64 size);
/**
 * @brief Starts a program that isn't this one's: it goes on when this one ends, and nobody hears from it. Such as a text editor.
 * @param arguments As in PLATFORM_PROCESS_CONFIG. @param folder Where it runs. 0: where this program does.
 */
YAPI E_PLATFORM_ERROR_CODE platform_process_leave(const char* const* arguments, const char* folder);
/** @brief Opens a file or a folder with the program that the user chose for it in the system. @param path A full path of the system. */
YAPI E_PLATFORM_ERROR_CODE platform_file_show(const char* path);
/** @brief Finds a program where the system looks for them (PATH), or checks a full path. @param out_path VFS_PATH_MAX bytes. */
YAPI b8 platform_process_find(const char* name, char* out_path);

/** @brief For a program that others start: it ends like after a click on the close button when they ask it to (platform_process_quit_ask). */
YAPI void platform_process_quit_listen(void);

// For engine.c, on every turn of the main loop.
void platform_process_update(void);
void platform_process_stop_all(void);
/** @brief Whether somebody asked this program to end. Only once. */
b8 platform_process_quit_was_asked(void);
