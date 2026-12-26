#pragma once
// Runs other programs and reads what they print, such as a compiler. Works while nothing is drawn. Not on the web and Android.
//
//     const char* const arguments[] = {zig_path, "build", 0};
//     u32 process;
//     platform_process_start(&(PLATFORM_PROCESS_CONFIG){.arguments = arguments, .folder = project_folder,
//                                                       .on_line = line, .on_end = end, .user = me}, &process);
//
// Only on the main thread. The functions are called between frames, also on the main thread. Programs that still run when
// this one ends are stopped, with everything they started.

#include "platform.h"

typedef struct PLATFORM_PROCESS_CONFIG {
    /** @brief The program with its full path (platform_process_find), what it gets, and a 0 at the end. No shell is involved. */
    const char* const* arguments;
    /** @brief Where it runs. 0: where this program does. */
    const char* folder;
    /** @brief A line that it printed, also of its errors, without the end of the line. Longer ones come in parts. Can be 0. */
    void (*on_line)(const char* line, void* user);
    /** @brief Once, after the last line. `code` 0 usually means that everything went well. Not after platform_process_stop. Can be 0. */
    void (*on_end)(i32 code, void* user);
    void* user;
} PLATFORM_PROCESS_CONFIG;

/** @param out_process Never 0. @returns PLATFORM_ERROR_UNSUPPORTED on systems without this, PLATFORM_ERROR_LIMIT_REACHED if 8 run. */
YAPI E_PLATFORM_ERROR_CODE platform_process_start(const PLATFORM_PROCESS_CONFIG* config, u32* out_process);
/** @brief Ends it at once, with what it started. Its functions aren't called anymore. */
YAPI void platform_process_stop(u32 process);
/** @brief Finds a program where the system looks for them (PATH), or checks a full path. @param out_path VFS_PATH_MAX bytes. */
YAPI b8 platform_process_find(const char* name, char* out_path);

// For engine.c, on every turn of the main loop.
void platform_process_update(void);
void platform_process_stop_all(void);
