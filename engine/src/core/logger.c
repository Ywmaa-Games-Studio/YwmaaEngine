#include "logger.h"
#include "asserts.h"
#include "platform/platform.h"
#include "io/filesystem.h"
#include "io/vfs.h"
#include "core/ystring.h"
#include "core/ymemory.h"
#include "console.h"

// TODO: temporary
#include <stdarg.h>

#if defined(YMEMORY_NO_THREADS) || defined(YPLATFORM_NONE) || (defined(YPLATFORM_WEB) && !defined(YJOB_WEB_THREADS))
static void log_lock(void) {}
static void log_unlock(void) {}
#else
#include <stdatomic.h>
static _Atomic u32 log_spinlock = 0;
static void log_lock(void) {
    while (atomic_exchange_explicit(&log_spinlock, 1u, memory_order_acquire) != 0u) {
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
        __asm__ volatile("pause" ::: "memory");
#elif defined(__aarch64__) || defined(__arm__)
        __asm__ volatile("yield" ::: "memory");
#endif
    }
}
static void log_unlock(void) {
    atomic_store_explicit(&log_spinlock, 0u, memory_order_release);
}
#endif

typedef struct LOGGER_SYSTEM_STATE {
    FILE_HANDLE log_file_handle;
} LOGGER_SYSTEM_STATE;

static LOGGER_SYSTEM_STATE* state_ptr;
static char file_path[VFS_PATH_MAX] = "console.log";

void logging_file_set(const char* path) {
    string_ncopy(file_path, path, sizeof(file_path) - 1);
}

static void append_to_log_file(const char* message) {
    if (state_ptr && state_ptr->log_file_handle.is_valid) {
        // Since the message already contains a '\n', just write the bytes directly.
        u64 length = string_length(message);
        u64 written = 0;
        if (!filesystem_write(&state_ptr->log_file_handle, length, message, &written)) {
            platform_console_write("ERROR writing to console.log.", LOG_LEVEL_ERROR);
        }
    }
}

b8 logging_init(u64* memory_requirement, void* state, void* config) {
    *memory_requirement = sizeof(LOGGER_SYSTEM_STATE);
    if (state == 0) {
        return true;
    }

    state_ptr = state;

    // Create new/wipe existing log file, then open it.
    if (!filesystem_open(file_path, FILE_MODE_WRITE, false, &state_ptr->log_file_handle)) {
        platform_console_write("ERROR: Unable to open the log file for writing.", LOG_LEVEL_ERROR);
        return false;
    }

    return true;
}

void logging_shutdown(void* state) {
    // TODO: cleanup logging/write queued entries.
    state_ptr = 0;
}

void log_output(E_LOG_LEVEL level, const char* message, ...) {
    // TODO: These string operations are all pretty slow. This needs to be
    // moved to another thread eventually, along with the file writes, to
    // avoid slowing things down while the engine is trying to run.
    const char* level_strings[5] = {"[ERROR]: ", "[WARN]:  ", "[INFO]:  ", "[DEBUG]: ", "[TRACE]: "};
    //b8 is_error = level < LOG_LEVEL_WARNING;

    // Statically allocate memory for message instead of dynamically using malloc, for better performance.
    // Technically imposes a 32k character limit on a single log entry, but...
    // DON'T DO THAT!
    char out_message[32000];
    yzero_memory(out_message, sizeof(out_message));

    // Format original message.
    // NOTE: Oddly enough, MS's headers override the GCC/Clang va_list type with a "typedef char* va_list" in some
    // cases, and as a result throws a strange error here. The workaround for now is to just use __builtin_va_list,
    // which is the type GCC/Clang's va_start expects.
    va_list arg_ptr;
    va_start(arg_ptr, message);
    string_format_v(out_message, message, arg_ptr);
    va_end(arg_ptr);

    // Prepend log level to message.
    string_format(out_message, "%s%s\n", level_strings[level], out_message);

    // Pass along to console consumers.
    console_write_line(level, out_message);

    log_lock();
    platform_console_write(out_message, level);

    // Queue a copy to be written to the log file.
    append_to_log_file(out_message);
    log_unlock();
}

void report_assertion_failure(const char* expression, const char* message, const char* file, i32 line) {
    log_output(LOG_LEVEL_ERROR, "Assertion Failure: %s, message: '%s', in file: %s, line: %d\n", expression, message, file, line);
}
