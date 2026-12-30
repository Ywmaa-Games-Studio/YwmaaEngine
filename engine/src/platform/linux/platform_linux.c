/* PLATFORM LINUX.c
 *   by Youssef Abdelkareem (ywmaa)
 *
 * Created:
 *   2025.04.15 -02:05
 * Last edited:
 *   <l14PMle>
 * Auto updated?
 *   Yes
 *
 * Description:
 *   Linux Platform Layer
**/

#include "../platform.h"
#include "input/input.h"
#include "../platform_window.h"
#include "platform_linux.h"
#include "platform/platform_drag_out.h"
#include "platform/platform_touch.h"
#include "tablet_tool.h"
#include "../platform_clipboard.h"
#include "../platform_file_drop.h"
#include "../platform_text_input.h"
#include "math/ymath.h"
#include "math/ysim_math.h"

// Linux platform layer - coordinator for Wayland/X11 fallback
#if defined(YPLATFORM_LINUX) && !defined(YPLATFORM_ANDROID)

typedef struct LINUX_FILE_WATCH {
    u32 id;
    const char *file_path;
    /** @brief In nanoseconds: a file can be saved twice in a second. */
    i64 last_write_time;
} LINUX_FILE_WATCH;

// darray
static LINUX_FILE_WATCH* file_watches;

static void platform_update_watches(void);

static i64 file_write_time(const struct stat* info) {
    return (i64)info->st_mtim.tv_sec * 1000000000 + info->st_mtim.tv_nsec;
}

// Track which platform backend is active

static E_PLATFORM_BACKEND active_backend = PLATFORM_BACKEND_NONE;

E_PLATFORM_BACKEND platform_get_linux_active_display_protocol(void) {
    return active_backend;
}

// Global state pointer that will be used by both backends
static void* state_ptr = NULL;
// As last asked for in each window, by its index.
static E_PLATFORM_CURSOR cursor_shapes[PLATFORM_WINDOWS_MAX];
static struct {
    b8 is_wanted;  // a text field has the focus there
    PLATFORM_TEXT_INPUT field;
} text_requests[PLATFORM_WINDOWS_MAX];
static u32 text_window = 0;  // the window that the input method works for: the last one with the focus
static f32 display_scale = 1.0f;                                // of the main window

// What windows look like until something is drawn into them.
#define WINDOW_EMPTY_COLOR 0xFF26282Cu

extern const PLATFORM_WINDOW_BACKEND x11_window_backend;
#ifdef WAYLAND_ENABLED
extern const PLATFORM_WINDOW_BACKEND wayland_window_backend;
#endif

// Main implementation that tries Wayland first, then X11
b8 platform_system_startup(u64* memory_requirement, void* state, void* config) {
    PLATFORM_SYSTEM_CONFIG* typed_config = (PLATFORM_SYSTEM_CONFIG*)config;

    // First call - just get memory requirements
    if (state == 0) {
        // Use the larger of the two requirements
        u64 wayland_req = 0;
        u64 x11_req = 0;

        #ifdef WAYLAND_ENABLED
        platform_wayland_system_startup(&wayland_req, 0, 0, 0, 0, 0, 0);
        #endif

        platform_x11_system_startup(&x11_req, 0, 0, 0, 0, 0, 0);

        *memory_requirement = wayland_req > x11_req ? wayland_req : x11_req;
    return true;
}

    // Store the state pointer globally
    state_ptr = state;

    // Actual initialization - try Wayland first if enabled
    #ifdef WAYLAND_ENABLED
    PRINT_INFO("Attempting to start with Wayland...");
    platform_windows_start(&wayland_window_backend);
    if (platform_wayland_system_startup(memory_requirement, state, typed_config->application_name, typed_config->x, typed_config->y, typed_config->width, typed_config->height)) {
        PRINT_INFO("Successfully initialized Wayland platform.");
        active_backend = PLATFORM_BACKEND_WAYLAND;
        return true;
    }
    PRINT_INFO("Wayland initialization failed, falling back to X11...");
    #endif

    // Fall back to X11
    PRINT_INFO("Starting with X11...");
    platform_windows_start(&x11_window_backend);
    if (platform_x11_system_startup(memory_requirement, state, typed_config->application_name, typed_config->x, typed_config->y, typed_config->width, typed_config->height)) {
        PRINT_INFO("Successfully initialized X11 platform.");
        active_backend = PLATFORM_BACKEND_X11;
        return true;
    }

    PRINT_ERROR("Failed to initialize any platform backend!");
    platform_windows_stop();
    return false;
}

static void watches_free(void) {
    if (!file_watches) return;
    const u32 count = darray_length(file_watches);
    for (u32 i = 0; i < count; ++i) {
        if (file_watches[i].file_path) yfree((void*)file_watches[i].file_path);
    }
    darray_destroy(file_watches);
    file_watches = 0;
}

void platform_system_shutdown(void* platform_state) {
    watches_free();
    platform_windows_stop();
    switch (active_backend) {
        case PLATFORM_BACKEND_WAYLAND:
            #ifdef WAYLAND_ENABLED
            platform_wayland_system_shutdown(platform_state);
            #endif
            break;
        case PLATFORM_BACKEND_X11:
            platform_x11_system_shutdown(platform_state);
            break;
        default:
            break;
    }
    active_backend = PLATFORM_BACKEND_NONE;
    state_ptr = NULL;
}

b8 platform_pump_messages(void) {
    // Update watches.
    platform_update_watches();
    switch (active_backend) {
        case PLATFORM_BACKEND_WAYLAND:
            #ifdef WAYLAND_ENABLED
            return platform_wayland_pump_messages();
            #endif
            break;
        case PLATFORM_BACKEND_X11:
            return platform_x11_pump_messages();
            break;
        default:
            break;
    }
    return false;
}

static void x11_window_portal_name_get(u32 index, char* out_name, u32 size);
#ifdef WAYLAND_ENABLED
static b8 wayland_window_portal_name_get(u32 index, char* out_name, u32 size);
#endif

b8 platform_linux_window_portal_name_get(PLATFORM_WINDOW window, char* out_name, u32 size) {
    out_name[0] = 0;
    if (!state_ptr || !platform_window_is_open(window)) return true;
#ifdef WAYLAND_ENABLED
    if (active_backend == PLATFORM_BACKEND_WAYLAND) return wayland_window_portal_name_get(window.index, out_name, size);
#endif
    if (active_backend == PLATFORM_BACKEND_X11) x11_window_portal_name_get(window.index, out_name, size);
    return true;
}

static void window_requests_clear(u32 index) {
    cursor_shapes[index] = PLATFORM_CURSOR_ARROW;
    text_requests[index].is_wanted = false;
}

//START Text input
static const PLATFORM_TEXT_INPUT* text_request_get(u32 index) {
    return text_requests[index].is_wanted ? &text_requests[index].field : 0;
}

void platform_text_input_set(const PLATFORM_TEXT_INPUT* request) {
    const u32 index = platform_window_input_index();
    if (index == INVALID_ID) return;
    text_requests[index].is_wanted = request != 0;
    if (request) text_requests[index].field = *request;
    if (index != text_window) return;  // it counts once that window has the focus
#ifdef WAYLAND_ENABLED
    if (active_backend == PLATFORM_BACKEND_WAYLAND) platform_wayland_text_input_set(request);
#endif
    if (active_backend == PLATFORM_BACKEND_X11) platform_x11_text_input_set(request);
}

void platform_text_input_cancel(void) {
    if (platform_window_input_index() != text_window) return;
#ifdef WAYLAND_ENABLED
    if (active_backend == PLATFORM_BACKEND_WAYLAND) platform_wayland_text_input_cancel();
#endif
    if (active_backend == PLATFORM_BACKEND_X11) platform_x11_text_input_cancel();
}
//END Text input

void platform_clipboard_set_text(const char* text, u32 length) {
    clipboard_own_set(text, length);
    switch (active_backend) {
        case PLATFORM_BACKEND_WAYLAND:
            #ifdef WAYLAND_ENABLED
            platform_wayland_clipboard_set();
            #endif
            break;
        case PLATFORM_BACKEND_X11:
            platform_x11_clipboard_set();
            break;
        default:
            break;
    }
}

void platform_clipboard_request_text(void) {
    switch (active_backend) {
        #ifdef WAYLAND_ENABLED
        case PLATFORM_BACKEND_WAYLAND:
            platform_wayland_clipboard_request();
            return;
        #endif
        case PLATFORM_BACKEND_X11:
            platform_x11_clipboard_request();
            return;
        default:
            clipboard_deliver_own();
            return;
    }
}

void platform_cursor_set(E_PLATFORM_CURSOR cursor) {
    const u32 index = platform_window_input_index();
    if (index == INVALID_ID || (u32)cursor >= PLATFORM_CURSOR_COUNT || cursor == cursor_shapes[index]) return;
    cursor_shapes[index] = cursor;
    switch (active_backend) {
        #ifdef WAYLAND_ENABLED
        case PLATFORM_BACKEND_WAYLAND: platform_wayland_cursor_apply(); break;
        #endif
        case PLATFORM_BACKEND_X11: platform_x11_cursor_apply(index); break;
        default: break;
    }
}

f32 platform_display_scale_get(void) {
    return display_scale;
}

// Desktops keep notches and panels out of windows.
void platform_safe_area_get(f32* out_left, f32* out_top, f32* out_right, f32* out_bottom) {
    *out_left = *out_top = *out_right = *out_bottom = 0.0f;
}

b8 platform_mouse_lock(b8 lock) {
    switch (active_backend) {
        #ifdef WAYLAND_ENABLED
        case PLATFORM_BACKEND_WAYLAND: return platform_wayland_mouse_lock(lock);
        #endif
        case PLATFORM_BACKEND_X11: return platform_x11_mouse_lock(lock);
        default: return false;
    }
}

void* platform_allocate(u64 size, b8 aligned) {
    return malloc(size);
}
void platform_free(void* block, b8 aligned) {
    free(block);
}
void* platform_zero_memory(void* block, u64 size) {
    return memset(block, 0, size);
}
void* platform_copy_memory(void* dest, const void* source, u64 size) {
    return memcpy(dest, source, size);
}
void* platform_set_memory(void* dest, i32 value, u64 size) {
    return memset(dest, value, size);
}

void platform_console_write(const char* message, u8 color) {
    // ERROR,WARN,INFO,DEBUG,TRACE
    const char* color_strings[] = {"1;31", "1;33", "1;32", "1;34", "1;30"};
    printf("\033[%sm%s\033[0m", color_strings[color], message);
}

f64 platform_get_absolute_time(void) {
    ysim_tick_guard_check("platform_get_absolute_time", "the fixed tick index or fixed_dt");
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC_RAW, &now);
    return now.tv_sec + now.tv_nsec * 0.000000001;
}

void platform_sleep(u64 ms) {
#if _POSIX_C_SOURCE >= 199309L
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000 * 1000;
    nanosleep(&ts, 0);
#else
    if (ms >= 1000) {
        sleep(ms / 1000);
    }
    usleep((ms % 1000) * 1000);
#endif
}

i32 platform_get_processor_count(void) {
    // Load processor info.
    i32 processor_count = get_nprocs_conf();
    i32 processors_available = get_nprocs();
    PRINT_INFO("%i processor cores detected, %i cores available.", processor_count, processors_available);
    return processors_available;
}

void platform_get_handle_info(u64 *out_size, void *memory) {
    switch (active_backend) {
        case PLATFORM_BACKEND_WAYLAND:
            #ifdef WAYLAND_ENABLED
            platform_wayland_get_handle_info(out_size, memory);
            #endif
            break;

        case PLATFORM_BACKEND_X11:
        default:
            platform_x11_get_handle_info(out_size, memory);
            break;
    }
}

const char* platform_dynamic_library_extension(void) {
    return ".so";
}

const char *platform_dynamic_library_prefix(void) {
    return "./lib";
}

E_PLATFORM_ERROR_CODE platform_copy_file(const char* source, const char* dest, b8 overwrite_if_exists) {
    E_PLATFORM_ERROR_CODE ret_code = PLATFORM_ERROR_SUCCESS;
    i32 source_fd = -1;
    i32 dest_fd = -1;

    // Obtain a file descriptor for the source file.
    source_fd = open(source, O_RDONLY);
    if (source_fd == -1) {
        if (errno == ENOENT) {
            PRINT_ERROR("Source file does not exist: %s", source);
        }
        return PLATFORM_ERROR_FILE_NOT_FOUND;
    }

    // Stat the file to obtain it's attributes (e.g. size).
    struct stat source_stat;
    i32 result = fstat(source_fd, &source_stat);
    if (result != 0) {
        if (errno == ENOENT) {
            PRINT_ERROR("Source file does not exist: %s", source);
        }
        ret_code = PLATFORM_ERROR_FILE_NOT_FOUND;
        goto close_handles;
    }

    u64 size = (u64)source_stat.st_size;

    // Obtain a file descriptor for the source file.
    // O_CREAT needs a mode: keep the source's permissions. O_TRUNC so a shorter copy leaves no stale bytes.
    dest_fd = open(dest, O_WRONLY | O_CREAT | O_TRUNC, source_stat.st_mode & 0777);
    if (dest_fd == -1) {
        if (errno == ENOENT) {
            PRINT_ERROR("Destination file could not be created: %s", dest);
        }

        ret_code = PLATFORM_ERROR_FILE_LOCKED;
        goto close_handles;
    }

    // Copy the data. Iterate to handle large files, since Linux has a limit
    // on the amount that can be copied at once.
    while (size > 0) {
        ssize_t sent = sendfile(dest_fd, source_fd, NULL, (size >= SSIZE_MAX ? SSIZE_MAX : (size_t)size));
        if (sent < 0) {
            if (errno != EINVAL && errno != ENOSYS) {
                ret_code = PLATFORM_ERROR_UNKNOWN;
                goto close_handles;
            } else {
                break;
            }
        } else {
            YASSERT((size_t)sent <= size);
            size -= (size_t)sent;
        }
    }

    // Copy file times. Stat the source file again to make sure it's up to date.
    result = fstat(source_fd, &source_stat);
    if (result != 0) {
        ret_code = PLATFORM_ERROR_FILE_NOT_FOUND;
        goto close_handles;
    } else {
        struct timespec dest_times[2];

        // Access time
        dest_times[0] = source_stat.st_atim;

        // Modification time
        dest_times[1] = source_stat.st_mtim;

        result = futimens(dest_fd, dest_times);
        // If an error is returned, treat as the destination file being locked.
        if (result != 0) {
            ret_code = PLATFORM_ERROR_FILE_LOCKED;
            goto close_handles;
        }
    }

    // Copy permissions.
    result = fchmod(dest_fd, source_stat.st_mode & (S_IRWXU | S_IRWXG | S_IRWXO));
    // If an error is returned, treat as the destination file being locked.
    if (result != 0) {
        ret_code = PLATFORM_ERROR_FILE_LOCKED;
        goto close_handles;
    }

close_handles:
    if (source_fd != -1) {
        result = close(source_fd);
        if (result != 0) {
            PRINT_ERROR("Error closing source file: %s", source);
        }
    }
    if (dest_fd != -1) {
        result = close(dest_fd);
        if (result != 0) {
            PRINT_ERROR("Error closing destination file: %s", source);
        }
    }

    return ret_code;
}

static b8 register_watch(const char *file_path, u32 *out_watch_id) {
    if (!state_ptr || !file_path || !out_watch_id) {
        if (out_watch_id) {
            *out_watch_id = INVALID_ID;
        }
        return false;
    }
    *out_watch_id = INVALID_ID;

    if (!file_watches) {
        file_watches = darray_create(LINUX_FILE_WATCH);
    }

    struct stat info;
    int result = stat(file_path, &info);
    if(result != 0) {
        if(errno == ENOENT) {
            // File doesn't exist. TODO: report?
        }
        return false;
    }

    u32 count = darray_length(file_watches);
    for (u32 i = 0; i < count; ++i) {
        LINUX_FILE_WATCH *w = &file_watches[i];
        if (w->id == INVALID_ID) {
            // Found a free slot to use.
            w->id = i;
            w->file_path = string_duplicate(file_path);
            w->last_write_time = file_write_time(&info);
            *out_watch_id = i;
            return true;
        }
    }

    // If no empty slot is available, create and push a new entry.
    LINUX_FILE_WATCH w = {0};
    w.id = count;
    w.file_path = string_duplicate(file_path);
    w.last_write_time = file_write_time(&info);
    *out_watch_id = count;
    darray_push(file_watches, w);

    return true;
}

static b8 unregister_watch(u32 watch_id) {
    if (!state_ptr || !file_watches) {
        return false;
    }

    u32 count = darray_length(file_watches);
    if (count == 0 || watch_id > (count - 1)) {
        return false;
    }

    LINUX_FILE_WATCH *w = &file_watches[watch_id];
    w->id = INVALID_ID;
    yfree((void *)w->file_path);
    w->file_path = 0;
    w->last_write_time = 0;

    return true;
}

b8 platform_watch_file(const char *file_path, u32 *out_watch_id) {
    return register_watch(file_path, out_watch_id);
}

b8 platform_unwatch_file(u32 watch_id) {
    return unregister_watch(watch_id);
}

static void platform_update_watches(void) {
    if (!state_ptr || !file_watches) {
        return;
    }

    u32 count = darray_length(file_watches);
    for (u32 i = 0; i < count; ++i) {
        LINUX_FILE_WATCH *f = &file_watches[i];
        if (f->id != INVALID_ID) {

            struct stat info;
            int result = stat(f->file_path, &info);
            if(result != 0) {
                if(errno == ENOENT) {
                    // File doesn't exist. Which means it was deleted. Remove the watch.
                    EVENT_CONTEXT context = {0};
                    context.data.u32[0] = f->id;
                    event_fire(EVENT_CODE_WATCHED_FILE_DELETED, 0, context);
                    PRINT_INFO("File watch id %d has been removed.", f->id);
                    unregister_watch(f->id);
                    continue;
                } else {
                    PRINT_WARNING("Some other error occurred on file watch id %d", f->id);
                }
                // NOTE: some other error has occurred. TODO: Handle?
                continue;
            }

            // Check the file time to see if it has been changed and update/notify if so.
            if (file_write_time(&info) != f->last_write_time) {
                PRINT_TRACE("File update found.");
                f->last_write_time = file_write_time(&info);
                // Notify listeners.
                EVENT_CONTEXT context = {0};
                context.data.u32[0] = f->id;
                event_fire(EVENT_CODE_WATCHED_FILE_WRITTEN, 0, context);
            }
        }
    }
}

// NOTE: Begin threads.

b8 ythread_create(PFN_THREAD_START start_function_ptr, void* params, b8 auto_detach, YTHREAD* out_thread) {
    if (!start_function_ptr) {
        return false;
    }

    // pthread_create uses a function pointer that returns void*, so cold-cast to this type.
    i32 result = pthread_create((pthread_t*)&out_thread->thread_id, 0, (void* (*)(void*))start_function_ptr, params);
    if (result != 0) {
        switch (result) {
            case EAGAIN:
                PRINT_ERROR("Failed to create thread: insufficient resources to create another thread.");
                return false;
            case EINVAL:
                PRINT_ERROR("Failed to create thread: invalid settings were passed in attributes..");
                return false;
            default:
                PRINT_ERROR("Failed to create thread: an unhandled error has occurred. errno=%i", result);
                return false;
        }
    }
    PRINT_DEBUG("Starting process on thread id: %#x", out_thread->thread_id);

    // Only save off the handle if not auto-detaching.
    if (!auto_detach) {
        out_thread->internal_data = platform_allocate(sizeof(u64), false);
        *(u64*)out_thread->internal_data = out_thread->thread_id;
    } else {
        // If immediately detaching, make sure the operation is a success.
        result = pthread_detach(*(pthread_t*)out_thread->internal_data);
        if (result != 0) {
            switch (result) {
                case EINVAL:
                    PRINT_ERROR("Failed to detach newly-created thread: thread is not a joinable thread.");
                    return false;
                case ESRCH:
                    PRINT_ERROR("Failed to detach newly-created thread: no thread with the id %#x could be found.", out_thread->thread_id);
                    return false;
                default:
                    PRINT_ERROR("Failed to detach newly-created thread: an unknown error has occurred. errno=%i", result);
                    return false;
            }
        }
    }

    return true;
}

void ythread_destroy(YTHREAD* thread) {
    ythread_cancel(thread);
}

b8 ythread_join(YTHREAD* thread) {
    if (!thread || !thread->internal_data) {
        return false;
    }
    i32 result = pthread_join(*(pthread_t*)thread->internal_data, 0);
    platform_free(thread->internal_data, false);
    thread->internal_data = 0;
    thread->thread_id = 0;
    if (result != 0) {
        PRINT_ERROR("Failed to join thread. errno=%i", result);
        return false;
    }
    return true;
}

void ythread_detach(YTHREAD* thread) {
    if (thread->internal_data) {
        i32 result = pthread_detach(*(pthread_t*)thread->internal_data);
        if (result != 0) {
            switch (result) {
                case EINVAL:
                    PRINT_ERROR("Failed to detach thread: thread is not a joinable thread.");
                    break;
                case ESRCH:
                    PRINT_ERROR("Failed to detach thread: no thread with the id %#x could be found.", thread->thread_id);
                    break;
                default:
                    PRINT_ERROR("Failed to detach thread: an unknown error has occurred. errno=%i", result);
                    break;
            }
        }
        platform_free(thread->internal_data, false);
        thread->internal_data = 0;
    }
}

void ythread_cancel(YTHREAD* thread) {
    if (thread->internal_data) {
        i32 result = pthread_cancel(*(pthread_t*)thread->internal_data);
        if (result != 0) {
            switch (result) {
                case ESRCH:
                    PRINT_ERROR("Failed to cancel thread: no thread with the id %#x could be found.", thread->thread_id);
                    break;
                default:
                    PRINT_ERROR("Failed to cancel thread: an unknown error has occurred. errno=%i", result);
                    break;
            }
        }
        platform_free(thread->internal_data, false);
        thread->internal_data = 0;
        thread->thread_id = 0;
    }
}

b8 ythread_is_active(YTHREAD* thread) {
    // TODO: Find a better way to verify this.
    return thread->internal_data != 0;
}

void ythread_sleep(YTHREAD* thread, u64 ms) {
    platform_sleep(ms);
}

u64 platform_current_thread_id(void) {
    return (u64)pthread_self();
}
// NOTE: End threads.


// NOTE: Begin mutexes
b8 ymutex_create(YMUTEX* out_mutex) {
    if (!out_mutex) {
        return false;
    }

    // Initialize
    pthread_mutex_t mutex;
    i32 result = pthread_mutex_init(&mutex, 0);
    if (result != 0) {
        PRINT_ERROR("Mutex creation failure!");
        return false;
    }

    // Save off the mutex handle.
    out_mutex->internal_data = platform_allocate(sizeof(pthread_mutex_t), false);
    *(pthread_mutex_t*)out_mutex->internal_data = mutex;

    return true;
}

void ymutex_destroy(YMUTEX* mutex) {
    if (mutex) {
        i32 result = pthread_mutex_destroy((pthread_mutex_t*)mutex->internal_data);
        switch (result) {
            case 0:
                // PRINT_TRACE("Mutex destroyed.");
                break;
            case EBUSY:
                PRINT_ERROR("Unable to destroy mutex: mutex is locked or referenced.");
                break;
            case EINVAL:
                PRINT_ERROR("Unable to destroy mutex: the value specified by mutex is invalid.");
                break;
            default:
                PRINT_ERROR("An handled error has occurred while destroy a mutex: errno=%i", result);
                break;
        }

        platform_free(mutex->internal_data, false);
        mutex->internal_data = 0;
    }
}

b8 ymutex_lock(YMUTEX* mutex) {
    if (!mutex) {
        return false;
    }
    // Lock
    i32 result = pthread_mutex_lock((pthread_mutex_t*)mutex->internal_data);
    switch (result) {
        case 0:
            // Success, everything else is a failure.
            // PRINT_TRACE("Obtained mutex lock.");
            return true;
        case EOWNERDEAD:
            PRINT_ERROR("Owning thread terminated while mutex still active.");
            return false;
        case EAGAIN:
            PRINT_ERROR("Unable to obtain mutex lock: the maximum number of recursive mutex locks has been reached.");
            return false;
        case EBUSY:
            PRINT_ERROR("Unable to obtain mutex lock: a mutex lock already exists.");
            return false;
        case EDEADLK:
            PRINT_ERROR("Unable to obtain mutex lock: a mutex deadlock was detected.");
            return false;
        default:
            PRINT_ERROR("An handled error has occurred while obtaining a mutex lock: errno=%i", result);
            return false;
    }
}

b8 ymutex_unlock(YMUTEX* mutex) {
    if (!mutex) {
        return false;
    }
    if (mutex->internal_data) {
        i32 result = pthread_mutex_unlock((pthread_mutex_t*)mutex->internal_data);
        switch (result) {
            case 0:
                // PRINT_TRACE("Freed mutex lock.");
                return true;
            case EOWNERDEAD:
                PRINT_ERROR("Unable to unlock mutex: owning thread terminated while mutex still active.");
                return false;
            case EPERM:
                PRINT_ERROR("Unable to unlock mutex: mutex not owned by current thread.");
                return false;
            default:
                PRINT_ERROR("An handled error has occurred while unlocking a mutex lock: errno=%i", result);
                return false;
        }
    }

    return false;
}
// NOTE: End mutexes

#endif // defined(YPLATFORM_LINUX) && !defined(YPLATFORM_ANDROID)

// Linux platform layer - X11 implementation
#if defined(YPLATFORM_LINUX) && !defined(YPLATFORM_ANDROID)

// if X11 is loaded dynamically then define this
#define X11_DYNAMIC_LOAD_IMPLEMENTATION
#include "../../../thirdparty/x11_loader/X11_loader.h"
#include "keysym_unicode.h"
#include "x11_input_method.h"
#include "x11_xinput.h"
#include <X11/cursorfont.h>


f64 platform_linux_event_time(u32 milliseconds) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    const u64 now_ms = (u64)now.tv_sec * 1000 + (u64)now.tv_nsec / 1000000;
    f64 age = (f64)(i32)((u32)now_ms - milliseconds) * 0.001 + (f64)(now.tv_nsec % 1000000) * 0.000000001;
    if (age < 0.0 || age > 1.0) age = 0.0;  // the server uses some other clock
    return platform_get_absolute_time() - age;
}

typedef struct X11_HANDLE_INFO {
    xcb_connection_t* connection;
    xcb_window_t window;
} X11_HANDLE_INFO;

// Seconds that another program has to say what it did with what was dropped on it. It can still read it afterwards.
#define DRAG_OUT_TIMEOUT 3.0

// What is dragged out of the program: the other side of the Xdnd protocol. The window below the pointer is told where it is,
// and answers whether it takes it. The next position has to wait for that answer.
typedef struct X11_DRAG_OUT {
    b8 is_active, is_placed;
    b8 has_keyboard;
    xcb_window_t target;    // 0: none that knows the protocol
    xcb_window_t receiver;  // gets the messages: the same, or one that stands in for it
    u32 version;            // of the protocol, that both know
    b8 is_waiting, is_accepted;
    b8 is_let_go, is_dropped;
    f64 let_go_time;
    i32 x, y;               // on the desktop
    i32 sent_x, sent_y;
} X11_DRAG_OUT;

typedef struct PLATFORM_STATE {
    Display* display;
    X11_HANDLE_INFO handle;
    xcb_screen_t* screen;
    xcb_atom_t wm_protocols;
    xcb_atom_t wm_delete_win;

    xcb_window_t windows[PLATFORM_WINDOWS_MAX];  // by index, 0: closed. The first is the one in handle
    i32 window_min[PLATFORM_WINDOWS_MAX][2];     // the least width and height, in pixels
    xcb_atom_t atom_window_name;                 // the title in UTF-8
    xcb_atom_t atom_wm_state;                    // whether the window manager shows it

    // Clipboard (the CLIPBOARD selection)
    xcb_atom_t atom_clipboard;
    xcb_atom_t atom_utf8_string;
    xcb_atom_t atom_targets;
    xcb_atom_t atom_transfer;  // property on our window that pasted text arrives in
    b8 owns_clipboard;

    // Files dragged onto the window (the Xdnd protocol)
    xcb_atom_t atom_drag_enter, atom_drag_position, atom_drag_status, atom_drag_leave, atom_drag_drop, atom_drag_finished;
    xcb_atom_t atom_drag_aware, atom_drag_selection, atom_drag_copy, atom_drag_types, atom_uri_list;
    xcb_atom_t atom_drag_proxy, atom_text_plain, atom_text_utf8;  // for what is dragged out
    xcb_atom_t atom_drop;  // property on our window that the list of files arrives in
    xcb_window_t drag_source;  // the program they come from, 0: none
    b8 drag_has_files;
    f32 drag_x, drag_y;
    Cursor cursors[PLATFORM_CURSOR_COUNT];  // made on first use
    Cursor cursor_hidden;

    // Locking the mouse: the pointer is kept near the window's center, and how far it gets from
    // there is the movement.
    b8 mouse_locked;
    i16 width, height;
    i16 pointer_x, pointer_y;    // from the last motion event
    i16 unlocked_x, unlocked_y;  // where it goes back to
    b8 warp_pending;             // events sent before the last warp still come in
    u32 warp_sequence;
    i16 warp_x, warp_y;

    X11_INPUT_METHOD input_method;
    X11_XINPUT xinput;
    Time key_released[256];  // by key code
    u8 keys_held_before[32];  // when a window got the focus, one bit per key code: their repeats aren't presses there
    u32 drag_window;          // index of the window that files are over

    // Something of the program dragged between its windows
    b8 tab_is_dragged;
    u32 tab_from;             // index of the window it was pressed in
    b8 tab_has_finger;        // it isn't the mouse
    u32 tab_finger;
    Window tab_picture;       // 0: none
    Colormap tab_colors;
    i32 tab_x, tab_y;         // where the picture is from the pointer
    X11_DRAG_OUT out;         // when other programs take it, too
} PLATFORM_STATE;

static u32 x11_window_find(const PLATFORM_STATE* state, Window id);

b8 platform_x11_window_input_use(Window window) {
    return platform_window_input_use(x11_window_find((PLATFORM_STATE*)state_ptr, window));
}

void platform_x11_cursor_apply(u32 index) {
    PLATFORM_STATE* state = (PLATFORM_STATE*)state_ptr;
    if (!state || !state->display || !loader_XCreateFontCursor || !loader_XDefineCursor || !loader_XFlush) return;
    // Xlib uses the desktop's cursor theme for these when it can.
    static const unsigned int glyphs[PLATFORM_CURSOR_COUNT] = {
        XC_left_ptr, XC_xterm, XC_hand2, XC_sb_h_double_arrow, XC_sb_v_double_arrow, XC_fleur, XC_crosshair, XC_X_cursor,
        XC_bottom_right_corner, XC_bottom_left_corner,
    };
    Cursor* cursor = &state->cursors[cursor_shapes[index]];
    if (index == 0 && state->mouse_locked && loader_XCreateBitmapFromData && loader_XCreatePixmapCursor && loader_XFreePixmap) {
        cursor = &state->cursor_hidden;
        if (!*cursor) {
            const char empty[1] = {0};
            XColor color = {0};
            Pixmap pixmap = loader_XCreateBitmapFromData(state->display, state->handle.window, empty, 1, 1);
            *cursor = loader_XCreatePixmapCursor(state->display, pixmap, pixmap, &color, &color, 0, 0);
            loader_XFreePixmap(state->display, pixmap);
        }
    } else if (!*cursor) {
        *cursor = loader_XCreateFontCursor(state->display, glyphs[cursor_shapes[index]]);
    }
    loader_XDefineCursor(state->display, state->windows[index], *cursor);
    loader_XFlush(state->display);
}

//START X11 mouse lock
static void x11_warp(PLATFORM_STATE* state, i16 x, i16 y) {
    state->warp_sequence = loader_xcb_warp_pointer(state->handle.connection, XCB_NONE, state->handle.window, 0, 0, 0, 0, x, y).sequence;
    x11_pointers_warped(&state->xinput.pointers, state->warp_sequence, x, y);
    state->warp_pending = true;
    state->warp_x = x;
    state->warp_y = y;
}

static b8 x11_pointer_grab(PLATFORM_STATE* state) {
    // Otherwise the program's other windows would still get what happens over them.
    b8 has_others = false;
    for (u32 i = 1; i < PLATFORM_WINDOWS_MAX; ++i) has_others |= state->windows[i] != 0;
    if (state->xinput.opcode) return x11_xinput_grab(&state->xinput, !has_others);
    xcb_connection_t* connection = state->handle.connection;
    xcb_grab_pointer_cookie_t cookie = loader_xcb_grab_pointer(
        connection, !has_others, state->handle.window, XCB_EVENT_MASK_BUTTON_PRESS | XCB_EVENT_MASK_BUTTON_RELEASE | XCB_EVENT_MASK_POINTER_MOTION,
        XCB_GRAB_MODE_ASYNC, XCB_GRAB_MODE_ASYNC, state->handle.window, XCB_NONE, XCB_CURRENT_TIME);
    xcb_grab_pointer_reply_t* reply = loader_xcb_grab_pointer_reply(connection, cookie, NULL);
    const b8 grabbed = reply && reply->status == XCB_GRAB_STATUS_SUCCESS;
    free(reply);
    return grabbed;
}

b8 platform_x11_mouse_lock(b8 lock) {
    PLATFORM_STATE* state = (PLATFORM_STATE*)state_ptr;
    if (!state || !loader_xcb_grab_pointer || !loader_xcb_grab_pointer_reply || !loader_xcb_ungrab_pointer || !loader_xcb_warp_pointer) return false;
    if (lock == state->mouse_locked) return lock;
    xcb_connection_t* connection = state->handle.connection;
    if (lock) {
        // Keeps a fast movement from leaving the window. Fails while another program or a window
        // manager's shortcut has the pointer; the next frame tries again.
        if (!x11_pointer_grab(state)) return false;
        state->unlocked_x = state->pointer_x;
        state->unlocked_y = state->pointer_y;
        state->mouse_locked = true;
        x11_warp(state, state->width / 2, state->height / 2);
    } else {
        state->mouse_locked = false;
        if (state->xinput.opcode) x11_xinput_ungrab(&state->xinput);
        else loader_xcb_ungrab_pointer(connection, XCB_CURRENT_TIME);
        x11_warp(state, state->unlocked_x, state->unlocked_y);
    }
    platform_x11_cursor_apply(0);
    loader_xcb_flush(connection);
    return lock;
}

// False for events from before the unlock.
static b8 x11_warp_follow(PLATFORM_STATE* state, u32 sequence) {
    if (!state->warp_pending) return true;
    if ((i32)(sequence - state->warp_sequence) < 0) return state->mouse_locked;
    // The first event since the warp: movement counts from where that put the pointer.
    state->warp_pending = false;
    state->pointer_x = state->warp_x;
    state->pointer_y = state->warp_y;
    return true;
}

static void x11_pointer_moved(PLATFORM_STATE* state, Window window, u32 sequence, i16 x, i16 y) {
    if (!platform_x11_window_input_use(window)) return;
    if (window != state->handle.window) {
        input_process_mouse_move(x, y);
        return;
    }
    if (!x11_warp_follow(state, sequence)) return;
    const i16 moved_x = x - state->pointer_x, moved_y = y - state->pointer_y;
    state->pointer_x = x;
    state->pointer_y = y;
    if (!state->mouse_locked) {
        input_process_mouse_move(x, y);
        return;
    }
    input_process_mouse_motion(moved_x, moved_y);
    // Back soon, for the most room: movement past the window's edge between two frames is lost.
    const i16 center_x = state->width / 2, center_y = state->height / 2;
    if (!state->warp_pending && (abs(x - center_x) > 16 || abs(y - center_y) > 16)) {
        x11_warp(state, center_x, center_y);
        loader_xcb_flush(state->handle.connection);
    }
}

// A pen moved the cursor, which is no movement of the mouse.
static void x11_pointer_placed(PLATFORM_STATE* state, u32 sequence, i16 x, i16 y) {
    if (!x11_warp_follow(state, sequence)) return;
    state->pointer_x = x;
    state->pointer_y = y;
}
//END X11 mouse lock

static void x11_mouse_button(u32 button, b8 pressed) {
    switch (button) {
        case Button1: input_process_button(BUTTON_LEFT, pressed); break;
        case Button2: input_process_button(BUTTON_MIDDLE, pressed); break;
        case Button3: input_process_button(BUTTON_RIGHT, pressed); break;
        // A wheel without fine steps is buttons 4 (up) and 5 (down): a press and a release per step.
        case Button4: if (pressed) input_process_mouse_wheel(0.0f, 1.0f); break;
        case Button5: if (pressed) input_process_mouse_wheel(0.0f, -1.0f); break;
        // Sideways: 6 is left, 7 is right.
        case 6: if (pressed) input_process_mouse_wheel(-1.0f, 0.0f); break;
        case 7: if (pressed) input_process_mouse_wheel(1.0f, 0.0f); break;
    }
}

static xcb_atom_t x11_atom(xcb_connection_t* connection, const char* name) {
    xcb_intern_atom_cookie_t cookie = loader_xcb_intern_atom(connection, 0, (u16)strlen(name), name);
    xcb_intern_atom_reply_t* reply = loader_xcb_intern_atom_reply(connection, cookie, NULL);
    xcb_atom_t atom = reply ? reply->atom : XCB_ATOM_NONE;
    free(reply);
    return atom;
}

// Key translation
static E_KEYS translate_keycode(u32 x_keycode);

// Desktops tell X11 programs the scale as a text setting, "Xft.dpi:\t144": 96 is a scale of 1.
static f32 x11_scale_read(PLATFORM_STATE* state) {
    xcb_get_property_cookie_t cookie = loader_xcb_get_property(state->handle.connection, 0, state->screen->root, XCB_ATOM_RESOURCE_MANAGER,
                                                               XCB_ATOM_STRING, 0, 1 << 16);
    xcb_get_property_reply_t* reply = loader_xcb_get_property_reply(state->handle.connection, cookie, NULL);
    f64 dpi = 0.0;
    i32 length = reply && reply->format == 8 ? loader_xcb_get_property_value_length(reply) : 0;
    if (length > 0) {
        const char* text = loader_xcb_get_property_value(reply);
        const char name[] = "Xft.dpi:";
        const i32 name_length = (i32)sizeof(name) - 1;
        for (i32 i = 0; i + name_length < length; ++i) {
            if ((i > 0 && text[i - 1] != '\n') || memcmp(text + i, name, (size_t)name_length) != 0) continue;
            // The property doesn't end with a 0.
            char number[32] = {0};
            for (i32 k = 0; k < 31 && i + name_length + k < length && text[i + name_length + k] != '\n'; ++k) number[k] = text[i + name_length + k];
            dpi = strtod(number, 0);
            break;
        }
    }
    free(reply);
    return dpi >= 48.0 && dpi <= 960.0 ? (f32)(dpi / 96.0) : 1.0f;
}

//START X11 windows
#define X11_INPUT_EVENTS (XCB_EVENT_MASK_BUTTON_PRESS | XCB_EVENT_MASK_BUTTON_RELEASE | XCB_EVENT_MASK_KEY_PRESS | XCB_EVENT_MASK_KEY_RELEASE | \
                          XCB_EVENT_MASK_POINTER_MOTION | XCB_EVENT_MASK_STRUCTURE_NOTIFY | XCB_EVENT_MASK_FOCUS_CHANGE | XCB_EVENT_MASK_KEYMAP_STATE | \
                          XCB_EVENT_MASK_PROPERTY_CHANGE)

static u32 x11_window_find(const PLATFORM_STATE* state, Window id) {
    for (u32 i = 0; id && i < PLATFORM_WINDOWS_MAX; ++i) {
        if (state->windows[i] == id) return i;
    }
    return INVALID_ID;
}

static void x11_window_title_set(u32 index, const char* title) {
    PLATFORM_STATE* state = (PLATFORM_STATE*)state_ptr;
    const u32 length = (u32)strlen(title);
    loader_xcb_change_property(state->handle.connection, XCB_PROP_MODE_REPLACE, state->windows[index], XCB_ATOM_WM_NAME, XCB_ATOM_STRING, 8, length, title);
    // The one above has only Latin letters.
    loader_xcb_change_property(state->handle.connection, XCB_PROP_MODE_REPLACE, state->windows[index], state->atom_window_name, state->atom_utf8_string, 8,
                               length, title);
    loader_xcb_flush(state->handle.connection);
}

static void x11_window_create(PLATFORM_STATE* state, u32 index, const char* title, i32 x, i32 y, i32 width, i32 height, u32 color, u32 events) {
    xcb_connection_t* connection = state->handle.connection;
    const xcb_window_t window = loader_xcb_generate_id(connection);
    state->windows[index] = window;
    const u32 values[] = {color, events};
    loader_xcb_create_window(connection, XCB_COPY_FROM_PARENT, window, state->screen->root, (i16)x, (i16)y, (u16)width, (u16)height, 0,
                             XCB_WINDOW_CLASS_INPUT_OUTPUT, state->screen->root_visual, XCB_CW_BACK_PIXEL | XCB_CW_EVENT_MASK, values);
    x11_window_title_set(index, title);
    // Tell the server to notify when the window manager attempts to destroy the window.
    loader_xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, state->wm_protocols, XCB_ATOM_ATOM, 32, 1, &state->wm_delete_win);
    // Tells other programs that files can be dropped here.
    const u32 drag_version = 5;
    loader_xcb_change_property(connection, XCB_PROP_MODE_REPLACE, window, state->atom_drag_aware, XCB_ATOM_ATOM, 32, 1, &drag_version);
}

// Window managers choose the place unless the hints say that it was chosen. min_width and min_height are in pixels, 0: any.
static void x11_window_hints_set(PLATFORM_STATE* state, u32 index, i32 min_width, i32 min_height, b8 has_position) {
    enum { US_POSITION = 1, P_POSITION = 4, P_MIN_SIZE = 16, P_WIN_GRAVITY = 512, STATIC_GRAVITY = 10 };
    u32 hints[18] = {0};  // WM_SIZE_HINTS
    hints[0] = P_WIN_GRAVITY | (min_width || min_height ? P_MIN_SIZE : 0) | (has_position ? US_POSITION | P_POSITION : 0);
    hints[5] = (u32)YMAX(min_width, 1);
    hints[6] = (u32)YMAX(min_height, 1);
    hints[17] = STATIC_GRAVITY;  // positions are those of the content, not of the frame
    loader_xcb_change_property(state->handle.connection, XCB_PROP_MODE_REPLACE, state->windows[index], XCB_ATOM_WM_NORMAL_HINTS, XCB_ATOM_WM_SIZE_HINTS, 32, 18, hints);
}

static i32 x11_pixels(i32 units) {
    return YMIN((i32)((f32)units * display_scale + 0.5f), 32767);
}

static b8 x11_window_open(u32 index, const PLATFORM_WINDOW_CONFIG* config) {
    PLATFORM_STATE* state = (PLATFORM_STATE*)state_ptr;
    xcb_connection_t* connection = state->handle.connection;
    if (loader_xcb_connection_has_error(connection)) {
        PRINT_ERROR("X11: no window, the connection to the server is lost.");
        return false;
    }
    x11_window_create(state, index, config->title, config->x, config->y, x11_pixels(config->width), x11_pixels(config->height),
                      WINDOW_EMPTY_COLOR & 0xFFFFFF, X11_INPUT_EVENTS | XCB_EVENT_MASK_EXPOSURE);
    window_requests_clear(index);
    state->window_min[index][0] = x11_pixels(config->min_width);
    state->window_min[index][1] = x11_pixels(config->min_height);
    x11_window_hints_set(state, index, state->window_min[index][0], state->window_min[index][1], config->has_position);
    if (config->owner.generation) loader_xcb_change_property(connection, XCB_PROP_MODE_REPLACE, state->windows[index], XCB_ATOM_WM_TRANSIENT_FOR, XCB_ATOM_WINDOW, 32, 1, &state->windows[config->owner.index]);
    platform_x11_cursor_apply(index);
    x11_xinput_window_add(&state->xinput, state->windows[index]);
    loader_xcb_map_window(connection, state->windows[index]);
    if (loader_XFlush) loader_XFlush(state->display);
    loader_xcb_flush(connection);
    return true;
}

// The window's text field, if it has one, gets the input method.
static void x11_text_window_set(PLATFORM_STATE* state, u32 index) {
    text_window = index;
    x11_input_method_window_set(&state->input_method, state->windows[index]);
    x11_input_method_set(&state->input_method, text_request_get(index));
}

static void x11_drag_out_cancel(PLATFORM_STATE* state);

static void x11_window_close(u32 index) {
    PLATFORM_STATE* state = (PLATFORM_STATE*)state_ptr;
    if (state->out.is_active && state->tab_from == index) x11_drag_out_cancel(state);  // the messages come from this window
    if (text_window == index) x11_text_window_set(state, 0);
    if (state->drag_source && state->drag_window == index) {
        state->drag_source = 0;
        platform_files_drag_ended();
    }
    x11_pointers_window_closed(&state->xinput.pointers, index);
    loader_xcb_destroy_window(state->handle.connection, state->windows[index]);
    loader_xcb_flush(state->handle.connection);
    state->windows[index] = 0;
}

static b8 x11_window_size_set(u32 index, i32 width, i32 height) {
    PLATFORM_STATE* state = (PLATFORM_STATE*)state_ptr;
    if (!loader_xcb_configure_window) return false;
    const u32 size[] = {(u32)x11_pixels(width), (u32)x11_pixels(height)};
    loader_xcb_configure_window(state->handle.connection, state->windows[index], XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, size);
    loader_xcb_flush(state->handle.connection);
    return true;
}

static b8 x11_window_position_set(u32 index, i32 x, i32 y) {
    PLATFORM_STATE* state = (PLATFORM_STATE*)state_ptr;
    if (!loader_xcb_configure_window) return false;
    x11_window_hints_set(state, index, state->window_min[index][0], state->window_min[index][1], true);
    const i32 position[] = {x, y};
    loader_xcb_configure_window(state->handle.connection, state->windows[index], XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y, position);
    loader_xcb_flush(state->handle.connection);
    return true;
}

static b8 x11_window_state_is_iconic(xcb_get_property_reply_t* shown) {
    const u32 iconic_state = 3;
    return shown && shown->format == 32 && loader_xcb_get_property_value_length(shown) >= 4 && *(const u32*)loader_xcb_get_property_value(shown) == iconic_state;
}

// Some window managers unmap a minimized window, others only say so in WM_STATE.
// The desktop's scale was changed: the windows stay as big to the eye. One setting is for all screens.
static void x11_scale_update(PLATFORM_STATE* state) {
    const f32 scale = x11_scale_read(state), change = scale / display_scale;
    if (scale == display_scale) return;
    display_scale = scale;
    for (u32 i = 0; i < PLATFORM_WINDOWS_MAX; ++i) {
        u32 size[2];
        // The window manager may refuse the new size, such as for a maximized one. Then only the content changes.
        if (!state->windows[i] || !platform_window_scale_changed(i, scale, &size[0], &size[1])) continue;
        for (u32 axis = 0; axis < 2; ++axis) state->window_min[i][axis] = (i32)((f32)state->window_min[i][axis] * change + 0.5f);
        if (i > 0) x11_window_hints_set(state, i, state->window_min[i][0], state->window_min[i][1], false);
        if (loader_xcb_configure_window) {
            loader_xcb_configure_window(state->handle.connection, state->windows[i], XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, size);
        }
    }
    loader_xcb_flush(state->handle.connection);
}

static void x11_window_hidden_update(PLATFORM_STATE* state, u32 index) {
    xcb_connection_t* connection = state->handle.connection;
    xcb_get_property_cookie_t cookie = loader_xcb_get_property(connection, 0, state->windows[index], state->atom_wm_state, XCB_GET_PROPERTY_TYPE_ANY, 0, 1);
    xcb_get_property_reply_t* shown = loader_xcb_get_property_reply(connection, cookie, NULL);
    platform_window_hidden_set(index, x11_window_state_is_iconic(shown));
    free(shown);
}

static void x11_window_handle_info_get(u32 index, u64* out_size, void* memory) {
    const PLATFORM_STATE* state = (const PLATFORM_STATE*)state_ptr;
    *out_size = sizeof(X11_HANDLE_INFO);
    if (memory) *(X11_HANDLE_INFO*)memory = (X11_HANDLE_INFO){.connection = state->handle.connection, .window = state->windows[index]};
}

static void x11_window_portal_name_get(u32 index, char* out_name, u32 size) {
    snprintf(out_name, size, "x11:%x", (u32)((const PLATFORM_STATE*)state_ptr)->windows[index]);
}

static void x11_window_info_update(u32 index, PLATFORM_WINDOW_INFO* info) {
    PLATFORM_STATE* state = (PLATFORM_STATE*)state_ptr;
    xcb_connection_t* connection = state->handle.connection;
    const xcb_window_t window = state->windows[index];
    // Both asked before either is answered, to wait only once.
    xcb_translate_coordinates_cookie_t position_cookie = loader_xcb_translate_coordinates(connection, window, state->screen->root, 0, 0);
    xcb_get_property_cookie_t state_cookie = loader_xcb_get_property(connection, 0, window, state->atom_wm_state, XCB_GET_PROPERTY_TYPE_ANY, 0, 1);
    xcb_translate_coordinates_reply_t* position = loader_xcb_translate_coordinates_reply(connection, position_cookie, NULL);
    info->position_known = position != 0;
    if (position) {
        info->x = position->dst_x;
        info->y = position->dst_y;
    }
    free(position);
    xcb_get_property_reply_t* shown = loader_xcb_get_property_reply(connection, state_cookie, NULL);
    info->is_minimized = x11_window_state_is_iconic(shown);
    free(shown);
}

//START X11 drags between the program's windows
// The window it was pressed in keeps getting the pointer's events until it is let go, so nothing else has to be grabbed.
static void x11_tab_drag_end(PLATFORM_STATE* state) {
    if (state->tab_picture) loader_XDestroyWindow(state->display, state->tab_picture);
    if (state->tab_colors) loader_XFreeColormap(state->display, state->tab_colors);
    state->tab_picture = 0;
    state->tab_colors = 0;
    state->tab_is_dragged = false;
    if (state->out.has_keyboard) loader_XUngrabKeyboard(state->display, CurrentTime);
    state->out.is_active = state->out.has_keyboard = false;
}

static void x11_tab_picture_show(PLATFORM_STATE* state, const PLATFORM_DRAG_PICTURE* picture, i32 x, i32 y) {
    if (!picture || !picture->width || !picture->height || picture->width > 1024 || picture->height > 256) return;
    const Window root = state->screen->root;
    XVisualInfo visual;
    // Without a compositing manager, what is see-through is black.
    if (!loader_XMatchVisualInfo(state->display, 0, 32, TrueColor, &visual)) return;
    u32* pixels = malloc((size_t)picture->width * picture->height * sizeof(u32));
    if (!pixels) return;
    for (u32 i = 0; i < picture->width * picture->height; ++i) {
        const u8* from = picture->pixels + (size_t)i * 4;
        pixels[i] = (u32)from[3] << 24 | (u32)from[0] << 16 | (u32)from[1] << 8 | from[2];
    }
    XImage image = {.width = (int)picture->width, .height = (int)picture->height, .format = ZPixmap, .data = (char*)pixels, .byte_order = LSBFirst,
                    .bitmap_unit = 32, .bitmap_bit_order = LSBFirst, .bitmap_pad = 32, .depth = 32, .bytes_per_line = (int)picture->width * 4,
                    .bits_per_pixel = 32, .red_mask = 0xFF0000, .green_mask = 0xFF00, .blue_mask = 0xFF};
    Pixmap pixmap = loader_XInitImage(&image) ? loader_XCreatePixmap(state->display, root, picture->width, picture->height, 32) : 0;
    if (pixmap) {
        GC context = loader_XCreateGC(state->display, pixmap, 0, 0);
        loader_XPutImage(state->display, pixmap, context, &image, 0, 0, 0, 0, picture->width, picture->height);
        loader_XFreeGC(state->display, context);
        state->tab_colors = loader_XCreateColormap(state->display, root, visual.visual, AllocNone);
        XSetWindowAttributes attributes = {.override_redirect = True, .background_pixmap = pixmap, .colormap = state->tab_colors};
        state->tab_picture = loader_XCreateWindow(state->display, root, x + picture->x, y + picture->y, picture->width, picture->height, 0, 32, InputOutput,
                                                  visual.visual, CWOverrideRedirect | CWBackPixmap | CWBorderPixel | CWColormap, &attributes);
        loader_XFreePixmap(state->display, pixmap);  // the window keeps it
        loader_XMapRaised(state->display, state->tab_picture);
        state->tab_x = picture->x;
        state->tab_y = picture->y;
    }
    free(pixels);
}

// The position on the desktop. False: it was let go.
static b8 x11_tab_pointer_get(PLATFORM_STATE* state, int* x, int* y) {
    const Window root = state->screen->root;
    Window unused_root, unused_child;
    int unused_x, unused_y;
    unsigned int buttons = 0;
    if (!state->tab_has_finger) {
        const b8 is_here = loader_XQueryPointer(state->display, root, &unused_root, &unused_child, x, y, &unused_x, &unused_y, &buttons);
        return is_here && (buttons & Button1Mask);
    }
    INPUT_TOUCH touch;
    if (!platform_window_input_use(state->tab_from)) return false;
    for (u32 i = 0; input_get_touch(i, &touch); ++i) {
        if (touch.id != state->tab_finger) continue;
        return loader_XTranslateCoordinates(state->display, state->windows[state->tab_from], root, touch.x, touch.y, x, y, &unused_child);
    }
    return false;
}

//START X11 drags to other programs
// The first number of a window's property, 0 if it has none.
static u32 x11_window_number_get(PLATFORM_STATE* state, xcb_window_t window, xcb_atom_t name, xcb_atom_t type) {
    xcb_get_property_cookie_t cookie = loader_xcb_get_property(state->handle.connection, 0, window, name, type, 0, 1);
    xcb_get_property_reply_t* reply = loader_xcb_get_property_reply(state->handle.connection, cookie, NULL);
    const b8 has_it = reply && reply->format == 32 && loader_xcb_get_property_value_length(reply) >= 4;
    const u32 number = has_it ? *(const u32*)loader_xcb_get_property_value(reply) : 0;
    free(reply);
    return number;
}

// Whether a window takes drags. The desktop's often lets another one answer for it.
static b8 x11_drag_target_get(PLATFORM_STATE* state, xcb_window_t window, X11_DRAG_OUT* out) {
    xcb_window_t receiver = window;
    const xcb_window_t proxy = x11_window_number_get(state, window, state->atom_drag_proxy, XCB_ATOM_WINDOW);
    if (proxy && x11_window_number_get(state, proxy, state->atom_drag_proxy, XCB_ATOM_WINDOW) == proxy) receiver = proxy;
    const u32 version = x11_window_number_get(state, receiver, state->atom_drag_aware, XCB_ATOM_ATOM);
    if (version < 3) return false;
    out->target = window;
    out->receiver = receiver;
    out->version = YMIN(version, 5u);
    return true;
}

static void x11_drag_out_send(PLATFORM_STATE* state, xcb_atom_t type, u32 b, u32 c, u32 d, u32 e) {
    xcb_client_message_event_t message = {.response_type = XCB_CLIENT_MESSAGE, .format = 32, .window = state->out.target, .type = type};
    const u32 data[5] = {state->windows[state->tab_from], b, c, d, e};
    memcpy(message.data.data32, data, sizeof(data));
    loader_xcb_send_event(state->handle.connection, 0, state->out.receiver, XCB_EVENT_MASK_NO_EVENT, (const char*)&message);
    loader_xcb_flush(state->handle.connection);
}

// The kinds that it can be had as, best first. Returns how many.
static u32 x11_drag_out_types(const PLATFORM_STATE* state, xcb_atom_t out_types[5]) {
    u32 count = 0, length;
    if (platform_drag_out_uris(&length)) out_types[count++] = state->atom_uri_list;
    if (platform_drag_out_text(&length)) {
        out_types[count++] = state->atom_text_utf8;
        out_types[count++] = state->atom_utf8_string;
        out_types[count++] = state->atom_text_plain;
        out_types[count++] = XCB_ATOM_STRING;
    }
    return count;
}

static void x11_drag_out_leave(PLATFORM_STATE* state) {
    if (state->out.target) x11_drag_out_send(state, state->atom_drag_leave, 0, 0, 0, 0);
    state->out.target = 0;
    state->out.is_waiting = state->out.is_accepted = false;
}

static void x11_drag_out_position_send(PLATFORM_STATE* state) {
    X11_DRAG_OUT* out = &state->out;
    out->is_waiting = true;
    out->sent_x = out->x;
    out->sent_y = out->y;
    x11_drag_out_send(state, state->atom_drag_position, 0, (u32)out->x << 16 | ((u32)out->y & 0xFFFF), XCB_CURRENT_TIME, state->atom_drag_copy);
}

// found: what is below the pointer now, with target 0 if nothing takes it.
static void x11_drag_out_moved(PLATFORM_STATE* state, const X11_DRAG_OUT* found, i32 x, i32 y) {
    X11_DRAG_OUT* out = &state->out;
    out->x = x;
    out->y = y;
    if (found->target != out->target) {
        x11_drag_out_leave(state);
        if (!found->target) return;
        out->target = found->target;
        out->receiver = found->receiver;
        out->version = found->version;
        xcb_atom_t types[5] = {0};
        const u32 count = x11_drag_out_types(state, types);
        // The message has room for three. All of them are on the window.
        x11_drag_out_send(state, state->atom_drag_enter, out->version << 24 | (count > 3), types[0], types[1], types[2]);
        x11_drag_out_position_send(state);
    } else if (out->target && !out->is_waiting && (x != out->sent_x || y != out->sent_y)) {
        x11_drag_out_position_send(state);
    }
}

// It was let go over another program.
static void x11_drag_out_finish(PLATFORM_STATE* state) {
    X11_DRAG_OUT* out = &state->out;
    const b8 is_late = platform_get_absolute_time() - out->let_go_time > DRAG_OUT_TIMEOUT;
    if (out->is_dropped) {
        if (!is_late) return;  // answered by XdndFinished
        platform_window_drag_ended(true);
        x11_tab_drag_end(state);
        return;
    }
    if (out->target && out->is_waiting && !is_late) return;
    if (out->target && !out->is_waiting && (out->x != out->sent_x || out->y != out->sent_y)) {
        x11_drag_out_position_send(state);
        return;
    }
    if (out->target && !out->is_waiting && out->is_accepted) {
        x11_drag_out_send(state, state->atom_drag_drop, 0, XCB_CURRENT_TIME, 0, 0);
        out->is_dropped = true;
        return;
    }
    x11_drag_out_leave(state);
    platform_window_drag_ended(false);
    x11_tab_drag_end(state);
}

static void x11_drag_out_cancel(PLATFORM_STATE* state) {
    if (!state->out.is_dropped) x11_drag_out_leave(state);
    platform_window_drag_ended(false);
    x11_tab_drag_end(state);
}

// False when it isn't an answer to what is dragged out.
static b8 x11_drag_out_message(PLATFORM_STATE* state, const xcb_client_message_event_t* message) {
    X11_DRAG_OUT* out = &state->out;
    const u32* data = message->data.data32;
    if (message->type != state->atom_drag_status && message->type != state->atom_drag_finished) return false;
    if (!out->is_active || !out->target || data[0] != out->target) return true;  // about an earlier one
    if (message->type == state->atom_drag_status) {
        out->is_waiting = false;
        out->is_accepted = data[1] & 1;
    } else if (out->is_dropped) {
        if (out->version < 5 || (data[1] & 1)) platform_window_drag_copied();
        else platform_window_drag_ended(false);
        x11_tab_drag_end(state);
    }
    return true;
}

// The other program asks for it, or for the kinds there are.
static void x11_drag_out_answer(PLATFORM_STATE* state, const xcb_selection_request_event_t* request) {
    const xcb_atom_t property = request->property ? request->property : request->target;
    xcb_selection_notify_event_t notify = {.response_type = XCB_SELECTION_NOTIFY, .time = request->time, .requestor = request->requestor,
                                           .selection = request->selection, .target = request->target, .property = property};
    xcb_atom_t types[6] = {0};
    const u32 count = x11_drag_out_types(state, types);
    b8 has_it = false;
    for (u32 i = 0; i < count; ++i) has_it |= types[i] == request->target;
    if (request->target == state->atom_targets) {
        types[count] = state->atom_targets;
        loader_xcb_change_property(state->handle.connection, XCB_PROP_MODE_REPLACE, request->requestor, property, XCB_ATOM_ATOM, 32, count + 1, types);
    } else if (has_it) {
        u32 length;
        const char* text = request->target == state->atom_uri_list ? platform_drag_out_uris(&length) : platform_drag_out_text(&length);
        loader_xcb_change_property(state->handle.connection, XCB_PROP_MODE_REPLACE, request->requestor, property, request->target, 8, length, text);
    } else {
        notify.property = XCB_ATOM_NONE;
    }
    loader_xcb_send_event(state->handle.connection, 0, request->requestor, XCB_EVENT_MASK_NO_EVENT, (const char*)&notify);
    loader_xcb_flush(state->handle.connection);
}

static void x11_drag_out_start(PLATFORM_STATE* state) {
    const xcb_window_t window = state->windows[state->tab_from];
    state->out = (X11_DRAG_OUT){.is_active = true};
    xcb_atom_t types[5];
    const u32 count = x11_drag_out_types(state, types);
    loader_xcb_change_property(state->handle.connection, XCB_PROP_MODE_REPLACE, window, state->atom_drag_types, XCB_ATOM_ATOM, 32, count, types);
    loader_xcb_set_selection_owner(state->handle.connection, window, state->atom_drag_selection, XCB_CURRENT_TIME);
    // For Escape, also when the window below the pointer has the focus.
    if (loader_XGrabKeyboard && loader_XUngrabKeyboard) {
        state->out.has_keyboard = loader_XGrabKeyboard(state->display, window, False, GrabModeAsync, GrabModeAsync, CurrentTime) == GrabSuccess;
    }
}
//END X11 drags to other programs

static void x11_tab_drag_update(PLATFORM_STATE* state) {
    if (!state->tab_is_dragged) return;
    if (state->out.is_let_go) {
        x11_drag_out_finish(state);
        return;
    }
    int x = 0, y = 0;
    if (!x11_tab_pointer_get(state, &x, &y)) {
        if (state->out.is_active && platform_window_drag_get().window.generation == 0) {
            state->out.is_let_go = true;
            state->out.let_go_time = platform_get_absolute_time();
            if (state->tab_picture) loader_XDestroyWindow(state->display, state->tab_picture);
            state->tab_picture = 0;
            x11_drag_out_finish(state);
            return;
        }
        platform_window_drag_ended(true);
        x11_tab_drag_end(state);
        return;
    }
    if (state->tab_picture) loader_XMoveWindow(state->display, state->tab_picture, x + state->tab_x, y + state->tab_y);
    // The topmost window there, and what is in it: window managers put the program's windows into their own.
    const Window root = state->screen->root;
    Window inside = root;
    int at_x = x, at_y = y;
    u32 index = INVALID_ID;
    X11_DRAG_OUT found = {0};
    const b8 is_out = state->out.is_active && (x != state->out.x || y != state->out.y || !state->out.is_placed);
    for (u32 depth = 0; depth < 16 && index == INVALID_ID && !found.target; ++depth) {
        Window child = 0;
        if (!loader_XTranslateCoordinates(state->display, root, inside, x, y, &at_x, &at_y, &child)) break;
        index = x11_window_find(state, inside);
        if (is_out && index == INVALID_ID && inside != root) x11_drag_target_get(state, (xcb_window_t)inside, &found);
        if (!child) break;
        if (index == INVALID_ID) inside = child;
    }
    if (is_out) {
        if (index == INVALID_ID && !found.target) x11_drag_target_get(state, (xcb_window_t)root, &found);
        state->out.is_placed = true;
    } else {
        found = state->out;  // the pointer is where it was
    }
    if (state->out.is_active) x11_drag_out_moved(state, &found, x, y);
    platform_window_drag_moved_at(index, (f32)at_x, (f32)at_y, x, y);
}

static b8 x11_drag_begin(const PLATFORM_DRAG_PICTURE* picture, b8 is_out) {
    PLATFORM_STATE* state = (PLATFORM_STATE*)state_ptr;
    if (!loader_XQueryPointer || !loader_XTranslateCoordinates || !loader_XMatchVisualInfo || !loader_XCreateColormap || !loader_XFreeColormap ||
        !loader_XCreateWindow || !loader_XDestroyWindow || !loader_XMapRaised || !loader_XMoveWindow || !loader_XCreatePixmap || !loader_XCreateGC ||
        !loader_XFreeGC || !loader_XPutImage || !loader_XInitImage || !loader_XFreePixmap) return false;
    INPUT_STATE* before = input_state_get_current();
    b8 is_pressed = false;
    for (u32 i = 0; i < PLATFORM_WINDOWS_MAX && !is_pressed; ++i) {
        INPUT_TOUCH touch;
        if (!state->windows[i] || !platform_window_input_use(i)) continue;
        state->tab_has_finger = input_get_touch(0, &touch);
        state->tab_finger = state->tab_has_finger ? touch.id : 0;
        state->tab_from = i;
        is_pressed = state->tab_has_finger || input_is_button_pressed(BUTTON_LEFT);
    }
    int x = 0, y = 0;
    state->tab_is_dragged = is_pressed && x11_tab_pointer_get(state, &x, &y);
    if (state->tab_is_dragged) {
        state->out = (X11_DRAG_OUT){0};
        if (is_out) x11_drag_out_start(state);
        x11_tab_picture_show(state, picture, x, y);
        x11_tab_drag_update(state);
    }
    input_state_set_current(before);
    return state->tab_is_dragged;
}

static b8 x11_window_drag_begin(const PLATFORM_DRAG_PICTURE* picture) {
    return x11_drag_begin(picture, false);
}

static b8 x11_window_drag_out_begin(const PLATFORM_DRAG_PICTURE* picture) {
    return x11_drag_begin(picture, true);
}
//END X11 drags between the program's windows

const PLATFORM_WINDOW_BACKEND x11_window_backend = {
    .open = x11_window_open,
    .close = x11_window_close,
    .title_set = x11_window_title_set,
    .size_set = x11_window_size_set,
    .position_set = x11_window_position_set,
    .info_update = x11_window_info_update,
    .handle_info_get = x11_window_handle_info_get,
    .drag_begin = x11_window_drag_begin,
    .drag_out_begin = x11_window_drag_out_begin,
};
//END X11 windows

static int x11_error(Display* display, XErrorEvent* error) {
    PRINT_WARNING("X11: error %u from request %u.%u.", error->error_code, error->request_code, error->minor_code);
    return 0;
}

b8 platform_x11_system_startup(
    u64* memory_requirement,
    void* state,
    const char* application_name,
    i32 x,
    i32 y,
    i32 width,
    i32 height) {
    *memory_requirement = sizeof(PLATFORM_STATE);
    if (state == 0) {
        return true;
    }

    state_ptr = state;
    // Load X11
    X11_LOADER_RESULT result = x11_initialize();
    if (result == X11_LOADER_LIBX11_ERROR){
        PRINT_ERROR("libX11 not found");
    } else if (result == X11_LOADER_LIBXCB_ERROR)
    {
        PRINT_ERROR("libxcb not found");
    } else if (result == X11_LOADER_LIBX11XCB_ERROR)
    {
        PRINT_ERROR("libX11-xcb not found");
    }
    else {
        PRINT_INFO("Loaded X11");
    }

    if (result != X11_LOADER_SUCCESS) {
        PRINT_ERROR("Failed to load X11");
        return false;
    }

    // Connect to X
    PLATFORM_STATE* platform_state = (PLATFORM_STATE*)state;
    memset(platform_state, 0, sizeof(PLATFORM_STATE));  // Wayland may have tried to start in it
    platform_state->display = loader_XOpenDisplay(NULL);
    if (!platform_state->display) {
        PRINT_ERROR("Failed to connect to X server via XOpenDisplay");
        return false;
    }

    // Xlib ends the program at the first error otherwise, such as an answer to a window that has just closed.
    if (loader_XSetErrorHandler) loader_XSetErrorHandler(x11_error);

    // Retrieve the connection from the display.
    platform_state->handle.connection = loader_XGetXCBConnection(platform_state->display);
    if (!platform_state->handle.connection) {
        PRINT_ERROR("Failed to get XCB connection from display");
        return false;
    }

    // TODO: Fix this check crashes
    if (loader_xcb_connection_has_error(platform_state->handle.connection)) {
        PRINT_ERROR("Failed to connect to X server via XCB.");
        return false;
    }

    // Held keys send repeated presses only, not release/press pairs; the engine drops them
    // and times its own repeats.
    if (loader_XkbSetDetectableAutoRepeat) {
        loader_XkbSetDetectableAutoRepeat(platform_state->display, True, 0);
    }

    // Get data from the X server
    const struct xcb_setup_t* setup = loader_xcb_get_setup(platform_state->handle.connection);

    // Loop through screens using iterator
    xcb_screen_iterator_t it = loader_xcb_setup_roots_iterator(setup);
    int screen_p = 0;
    for (i32 s = screen_p; s > 0; s--) {
        loader_xcb_screen_next(&it);
    }

    // After screens have been looped through, assign it.
    platform_state->screen = it.data;

    // The window is as big to the eye as on an ordinary screen.
    display_scale = x11_scale_read(platform_state);
    if (loader_XSelectInput) loader_XSelectInput(platform_state->display, platform_state->screen->root, PropertyChangeMask);  // it can change
    width = (i32)((f32)width * display_scale + 0.5f);
    height = (i32)((f32)height * display_scale + 0.5f);
    platform_state->width = (i16)width;
    platform_state->height = (i16)height;

    xcb_connection_t* connection = platform_state->handle.connection;
    platform_state->wm_delete_win = x11_atom(connection, "WM_DELETE_WINDOW");
    platform_state->wm_protocols = x11_atom(connection, "WM_PROTOCOLS");
    platform_state->atom_utf8_string = x11_atom(connection, "UTF8_STRING");
    platform_state->atom_window_name = x11_atom(connection, "_NET_WM_NAME");
    platform_state->atom_wm_state = x11_atom(connection, "WM_STATE");
    platform_state->atom_drag_aware = x11_atom(connection, "XdndAware");

    x11_window_create(platform_state, 0, application_name, x, y, width, height, platform_state->screen->black_pixel,
                      X11_INPUT_EVENTS | XCB_EVENT_MASK_EXPOSURE);
    platform_state->handle.window = platform_state->windows[0];

    platform_state->atom_clipboard = x11_atom(platform_state->handle.connection, "CLIPBOARD");
    platform_state->atom_targets = x11_atom(platform_state->handle.connection, "TARGETS");
    platform_state->atom_transfer = x11_atom(platform_state->handle.connection, "YWMAA_CLIPBOARD");

    platform_state->atom_drag_enter = x11_atom(platform_state->handle.connection, "XdndEnter");
    platform_state->atom_drag_position = x11_atom(platform_state->handle.connection, "XdndPosition");
    platform_state->atom_drag_status = x11_atom(platform_state->handle.connection, "XdndStatus");
    platform_state->atom_drag_leave = x11_atom(platform_state->handle.connection, "XdndLeave");
    platform_state->atom_drag_drop = x11_atom(platform_state->handle.connection, "XdndDrop");
    platform_state->atom_drag_finished = x11_atom(platform_state->handle.connection, "XdndFinished");
    platform_state->atom_drag_selection = x11_atom(platform_state->handle.connection, "XdndSelection");
    platform_state->atom_drag_copy = x11_atom(platform_state->handle.connection, "XdndActionCopy");
    platform_state->atom_drag_types = x11_atom(platform_state->handle.connection, "XdndTypeList");
    platform_state->atom_uri_list = x11_atom(platform_state->handle.connection, "text/uri-list");
    platform_state->atom_drag_proxy = x11_atom(platform_state->handle.connection, "XdndProxy");
    platform_state->atom_text_plain = x11_atom(platform_state->handle.connection, "text/plain");
    platform_state->atom_text_utf8 = x11_atom(platform_state->handle.connection, "text/plain;charset=utf-8");
    platform_state->atom_drop = x11_atom(platform_state->handle.connection, "YWMAA_DROP");

    x11_xinput_start(&platform_state->xinput, platform_state->display, platform_state->screen->root, platform_state->handle.window);

    // Map the window to the screen
    loader_xcb_map_window(platform_state->handle.connection, platform_state->handle.window);

    x11_input_method_start(&platform_state->input_method, platform_state->display, platform_state->handle.window);

    // Fire initial resize event
    platform_window_resized(0, (u32)width, (u32)height, display_scale);

    // Flush the stream
    i32 stream_result = loader_xcb_flush(platform_state->handle.connection);
    if (stream_result <= 0) {
        PRINT_ERROR("An error occurred when flusing the stream: %d", stream_result);
        return false;
    }

    return true;
}

void platform_x11_system_shutdown(void* platform_state) {
    if (platform_state) {
        PLATFORM_STATE* state = (PLATFORM_STATE*)platform_state;
        x11_input_method_stop(&state->input_method);
        loader_xcb_destroy_window(state->handle.connection, state->handle.window);
    }
}

//START X11 clipboard
static void x11_clipboard_set(PLATFORM_STATE* state) {
    if (!state->atom_clipboard) return;
    loader_xcb_set_selection_owner(state->handle.connection, state->handle.window, state->atom_clipboard, XCB_CURRENT_TIME);
    loader_xcb_flush(state->handle.connection);
    state->owns_clipboard = true;
}

static void x11_clipboard_request(PLATFORM_STATE* state) {
    if (state->owns_clipboard || !state->atom_clipboard) {
        clipboard_deliver_own();
        return;
    }
    const u32 index = platform_window_input_index();
    if (index == INVALID_ID) return;
    // Answered by a SelectionNotify to this window, handled in x11_clipboard_receive.
    loader_xcb_convert_selection(state->handle.connection, state->windows[index], state->atom_clipboard,
                                 state->atom_utf8_string, state->atom_transfer, XCB_CURRENT_TIME);
    loader_xcb_flush(state->handle.connection);
}

// Another program pastes: hand it our text (or the list of formats we offer).
static void x11_clipboard_answer(PLATFORM_STATE* state, const xcb_selection_request_event_t* request) {
    xcb_selection_notify_event_t notify = {0};
    notify.response_type = XCB_SELECTION_NOTIFY;
    notify.time = request->time;
    notify.requestor = request->requestor;
    notify.selection = request->selection;
    notify.target = request->target;
    notify.property = XCB_ATOM_NONE;  // refused, unless set below
    // Obsolete clients leave the property empty and mean the target.
    xcb_atom_t property = request->property ? request->property : request->target;
    if (request->target == state->atom_targets) {
        xcb_atom_t targets[3] = {state->atom_targets, state->atom_utf8_string, XCB_ATOM_STRING};
        loader_xcb_change_property(state->handle.connection, XCB_PROP_MODE_REPLACE, request->requestor, property, XCB_ATOM_ATOM, 32, 3, targets);
        notify.property = property;
    } else if (request->target == state->atom_utf8_string || request->target == XCB_ATOM_STRING) {
        loader_xcb_change_property(state->handle.connection, XCB_PROP_MODE_REPLACE, request->requestor, property, request->target, 8,
                                   clipboard_own_length, clipboard_own_text ? clipboard_own_text : "");
        notify.property = property;
    }
    loader_xcb_send_event(state->handle.connection, 0, request->requestor, XCB_EVENT_MASK_NO_EVENT, (const char*)&notify);
    loader_xcb_flush(state->handle.connection);
}

static void x11_clipboard_receive(PLATFORM_STATE* state, const xcb_selection_notify_event_t* notify) {
    if (notify->property == XCB_ATOM_NONE) {
        clipboard_deliver("", 0);  // nothing to paste, or not as text
        return;
    }
    // Read and delete the property. (Very large pastes use INCR transfers, which aren't handled.)
    xcb_get_property_cookie_t cookie = loader_xcb_get_property(state->handle.connection, 1, notify->requestor, notify->property,
                                                               XCB_GET_PROPERTY_TYPE_ANY, 0, 0x1FFFFFFF);
    xcb_get_property_reply_t* reply = loader_xcb_get_property_reply(state->handle.connection, cookie, NULL);
    if (!reply) {
        clipboard_deliver("", 0);
        return;
    }
    if (reply->format == 8 && reply->type != XCB_ATOM_NONE) {
        const char* text = loader_xcb_get_property_value(reply);
        clipboard_deliver(text, (u32)loader_xcb_get_property_value_length(reply));
    } else {
        PRINT_WARNING("X11 clipboard: the text came in a form this platform layer doesn't read (INCR?).");
        clipboard_deliver("", 0);
    }
    free(reply);
}
//END X11 clipboard

//START X11 files dragged onto the window
static void x11_drag_answer(PLATFORM_STATE* state, xcb_atom_t type, u32 flags, xcb_atom_t action, b8 is_status) {
    xcb_client_message_event_t message = {0};
    message.response_type = XCB_CLIENT_MESSAGE;
    message.format = 32;
    message.window = state->drag_source;
    message.type = type;
    message.data.data32[0] = state->windows[state->drag_window];
    message.data.data32[1] = flags;
    // A status has a rectangle here in which it needs no more positions; left empty, it gets them all.
    message.data.data32[is_status ? 4 : 2] = action;
    loader_xcb_send_event(state->handle.connection, 0, state->drag_source, XCB_EVENT_MASK_NO_EVENT, (const char*)&message);
    loader_xcb_flush(state->handle.connection);
}

static void x11_drag_entered(PLATFORM_STATE* state, u32 window, const u32* data) {
    state->drag_window = window;
    state->drag_source = data[0];
    state->drag_has_files = false;
    if (!(data[1] & 1)) {
        for (u32 i = 2; i < 5; ++i) state->drag_has_files |= data[i] == state->atom_uri_list;
        return;
    }
    // More than three types: the list is on the other window.
    xcb_get_property_cookie_t cookie = loader_xcb_get_property(state->handle.connection, 0, state->drag_source, state->atom_drag_types, XCB_ATOM_ATOM, 0, 1024);
    xcb_get_property_reply_t* reply = loader_xcb_get_property_reply(state->handle.connection, cookie, NULL);
    if (!reply) return;
    if (reply->format == 32) {
        const xcb_atom_t* types = loader_xcb_get_property_value(reply);
        const u32 count = (u32)loader_xcb_get_property_value_length(reply) / sizeof(xcb_atom_t);
        for (u32 i = 0; i < count; ++i) state->drag_has_files |= types[i] == state->atom_uri_list;
    }
    free(reply);
}

// False when the message isn't about a drag.
static b8 x11_drag_message(PLATFORM_STATE* state, const xcb_client_message_event_t* message) {
    const u32* data = message->data.data32;
    if (message->format != 32 || !message->type) return false;
    if (message->type == state->atom_drag_enter) {
        const u32 window = x11_window_find(state, message->window);
        if (window != INVALID_ID) x11_drag_entered(state, window, data);
        return true;
    }
    if (message->type != state->atom_drag_position && message->type != state->atom_drag_leave && message->type != state->atom_drag_drop) return false;
    if (data[0] != state->drag_source || !state->drag_source || x11_window_find(state, message->window) != state->drag_window) return true;
    platform_window_input_use(state->drag_window);

    if (message->type == state->atom_drag_position) {
        if (state->drag_has_files) {
            // It comes in screen coordinates.
            xcb_translate_coordinates_cookie_t cookie = loader_xcb_translate_coordinates(
                state->handle.connection, state->screen->root, state->windows[state->drag_window], (i16)(data[2] >> 16), (i16)(data[2] & 0xFFFF));
            xcb_translate_coordinates_reply_t* reply = loader_xcb_translate_coordinates_reply(state->handle.connection, cookie, NULL);
            if (reply) {
                state->drag_x = (f32)reply->dst_x;
                state->drag_y = (f32)reply->dst_y;
                free(reply);
            }
            platform_files_dragged(state->drag_x, state->drag_y);
        }
        x11_drag_answer(state, state->atom_drag_status, state->drag_has_files ? 3 : 0, state->drag_has_files ? state->atom_drag_copy : XCB_ATOM_NONE, true);
    } else if (message->type == state->atom_drag_drop && state->drag_has_files) {
        // Answered by a SelectionNotify, handled in x11_drop_receive.
        loader_xcb_convert_selection(state->handle.connection, state->windows[state->drag_window], state->atom_drag_selection,
                                     state->atom_uri_list, state->atom_drop, data[2]);
        loader_xcb_flush(state->handle.connection);
    } else {
        if (message->type == state->atom_drag_drop) x11_drag_answer(state, state->atom_drag_finished, 0, XCB_ATOM_NONE, false);
        platform_files_drag_ended();
        state->drag_source = 0;
    }
    return true;
}

static void x11_drop_receive(PLATFORM_STATE* state, const xcb_selection_notify_event_t* notify) {
    xcb_get_property_reply_t* reply = 0;
    if (notify->property != XCB_ATOM_NONE) {
        xcb_get_property_cookie_t cookie = loader_xcb_get_property(state->handle.connection, 1, notify->requestor, notify->property,
                                                                   XCB_GET_PROPERTY_TYPE_ANY, 0, 0x1FFFFFFF);
        reply = loader_xcb_get_property_reply(state->handle.connection, cookie, NULL);
    }
    const b8 received = reply && reply->format == 8;
    if (state->drag_source) x11_drag_answer(state, state->atom_drag_finished, received ? 1 : 0, received ? state->atom_drag_copy : XCB_ATOM_NONE, false);
    state->drag_source = 0;
    platform_files_drop_begin();
    if (received) platform_files_drop_add_uris(loader_xcb_get_property_value(reply), (u32)loader_xcb_get_property_value_length(reply));
    platform_files_drop_finish(state->drag_x, state->drag_y);
    free(reply);
}
//END X11 files dragged onto the window

void platform_x11_clipboard_set(void) {
    if (state_ptr) x11_clipboard_set((PLATFORM_STATE*)state_ptr);
}

void platform_x11_clipboard_request(void) {
    if (state_ptr) x11_clipboard_request((PLATFORM_STATE*)state_ptr);
    else clipboard_deliver_own();
}

void platform_x11_text_input_set(const PLATFORM_TEXT_INPUT* request) {
    if (state_ptr) x11_input_method_set(&((PLATFORM_STATE*)state_ptr)->input_method, request);
}

void platform_x11_text_input_cancel(void) {
    if (state_ptr) x11_input_method_cancel(&((PLATFORM_STATE*)state_ptr)->input_method);
}

b8 platform_x11_pump_messages(void) {
    if (state_ptr) {
        PLATFORM_STATE* state = (PLATFORM_STATE*)state_ptr;

        b8 quit_flagged = false;

        // Read with Xlib, not xcb: input methods need its queue (x11_input_method.h).
        while (loader_XPending(state->display)) {
            XEvent event;
            // For what the input method calls back about.
            platform_window_input_use(text_window);
            loader_XNextEvent(state->display, &event);
            if (x11_input_method_filter(&state->input_method, &event)) continue;
            // Input events
            switch (event.type) {
                case KeyPress:
                case KeyRelease: {
                    XKeyEvent* kb_event = &event.xkey;
                    if (!platform_x11_window_input_use(kb_event->window)) break;
                    b8 pressed = event.type == KeyPress;
                    const u8 code = (u8)kb_event->keycode;
                    // Not a key, but text from the input method.
                    if (!code) {
                        if (pressed) x11_input_method_type(&state->input_method, kb_event);
                        break;
                    }
                    KeySym key_sym = loader_XkbKeycodeToKeysym(
                        state->display,
                        (KeyCode)code,  //event.xkey.keycode,
                        0,
                        0/* code & ShiftMask ? 1 : 0 */);

                    E_KEYS key = translate_keycode(key_sym);
                    // Already down: an auto-repeat. The engine repeats keys itself.
                    if (pressed && input_is_key_pressed(key)) break;
                    // The same for a key that was pressed in another window, such as the one that closed the window above this.
                    if (pressed && (state->keys_held_before[code / 8] >> (code % 8)) & 1) break;
                    state->keys_held_before[code / 8] &= (u8)~(1u << (code % 8));

                    if (pressed && key == KEY_ESCAPE && state->tab_is_dragged) {
                        if (state->out.is_active) {
                            x11_drag_out_cancel(state);
                        } else {
                            platform_window_drag_ended(false);
                            x11_tab_drag_end(state);
                        }
                        break;  // it does nothing else
                    }

                    // Pass to the input subsystem for processing.
                    input_process_key(key, pressed);

                    // Typed text: the keysym for the layout group, shift level and caps lock
                    // in the event's state. Ctrl shortcuts don't type; AltGr is Mod5, not Ctrl.
                    if (pressed && loader_XkbLookupKeySym && !(kb_event->state & ControlMask)) {
                        unsigned int consumed = 0;
                        KeySym typed = 0;
                        if (loader_XkbLookupKeySym(state->display, (KeyCode)code, kb_event->state, &consumed, &typed)) {
                            u32 codepoint = x11_keysym_to_unicode(typed);
                            if (codepoint) input_process_char(codepoint);
                        }
                    }
                    // A press that the input method gave back can come after its release.
                    if (!pressed) state->key_released[code] = kb_event->time;
                    else if (state->key_released[code] && (i32)((u32)kb_event->time - (u32)state->key_released[code]) < 0) input_process_key(key, false);
                } break;
                case ButtonPress:
                case ButtonRelease: {
                    if (platform_x11_window_input_use(event.xbutton.window)) x11_mouse_button(event.xbutton.button, event.type == ButtonPress);
                } break;
                case MotionNotify: {
                    // Mouse move
                    x11_pointer_moved(state, event.xmotion.window, (u32)event.xmotion.serial, (i16)event.xmotion.x, (i16)event.xmotion.y);
                } break;
                // Instead of the two above, with XInput 2.
                case GenericEvent: {
                    const X11_MOUSE_EVENT mouse = x11_xinput_event(&state->xinput, &event);
                    if (mouse.type == X11_MOUSE_MOVED) x11_pointer_moved(state, mouse.window, mouse.serial, mouse.x, mouse.y);
                    else if (mouse.type == X11_MOUSE_BUTTON) x11_mouse_button(mouse.button, mouse.pressed);
                    else if (mouse.type == X11_MOUSE_PLACED && mouse.window == state->handle.window) x11_pointer_placed(state, mouse.serial, mouse.x, mouse.y);
                } break;
                case FocusIn: {
                    if (event.xfocus.mode == NotifyGrab) break;  // x11_drag_out_start
                    const u32 index = x11_window_find(state, event.xfocus.window);
                    if (index == INVALID_ID) break;
                    platform_window_focus_changed(index, true);
                    platform_window_input_use(index);
                    if (index != text_window) x11_text_window_set(state, index);
                    x11_input_method_window_focus(&state->input_method, true);
                    input_process_focus_gained();
                } break;
                case FocusOut: {
                    // A window manager shortcut grabs the keyboard for a moment without taking the focus.
                    if (event.xfocus.mode == NotifyGrab || event.xfocus.mode == NotifyUngrab) break;
                    const u32 index = x11_window_find(state, event.xfocus.window);
                    if (index == INVALID_ID) break;
                    platform_window_focus_changed(index, false);
                    platform_window_input_use(index);
                    if (index == text_window) x11_input_method_window_focus(&state->input_method, false);
                    input_process_focus_lost();
                } break;
                // Follows a FocusIn: the keys that are down.
                case KeymapNotify: {
                    memcpy(state->keys_held_before, event.xkeymap.key_vector, sizeof(state->keys_held_before));
                } break;
                case ConfigureNotify: {
                    // Resizing - note that this is also triggered by moving the window, but should be
                    // passed anyway since a change in the x/y could mean an upper-left resize.
                    // The application layer can decide what to do with this.
                    const XConfigureEvent* configure_event = &event.xconfigure;
                    const u32 index = x11_window_find(state, configure_event->window);
                    if (index == INVALID_ID) break;  // closed since
                    if (index == 0) {
                        state->width = (i16)configure_event->width;
                        state->height = (i16)configure_event->height;
                    }
                    platform_window_resized(index, (u32)configure_event->width, (u32)configure_event->height, display_scale);
                } break;

                case Expose: {
                    const u32 index = event.xexpose.count == 0 ? x11_window_find(state, event.xexpose.window) : INVALID_ID;
                    if (index != INVALID_ID) platform_window_picture_lost(index);
                } break;
                case MapNotify: {
                    const u32 index = x11_window_find(state, event.xmap.window);
                    if (index != INVALID_ID) platform_window_hidden_set(index, false);
                } break;
                case UnmapNotify: {
                    const u32 index = x11_window_find(state, event.xunmap.window);
                    if (index != INVALID_ID) platform_window_hidden_set(index, true);
                } break;
                case PropertyNotify: {
                    if (event.xproperty.window == state->screen->root) {
                        if (event.xproperty.atom == XCB_ATOM_RESOURCE_MANAGER) x11_scale_update(state);
                        break;
                    }
                    const u32 index = x11_window_find(state, event.xproperty.window);
                    if (index != INVALID_ID && event.xproperty.atom == state->atom_wm_state) x11_window_hidden_update(state, index);
                } break;

                case ClientMessage: {
                    const XClientMessageEvent* message = &event.xclient;
                    xcb_client_message_event_t cm = {.format = (u8)message->format, .window = (u32)message->window, .type = (u32)message->message_type};
                    if (cm.format != 32) break;
                    for (u32 i = 0; i < 5; ++i) cm.data.data32[i] = (u32)message->data.l[i];

                    if (x11_drag_message(state, &cm) || x11_drag_out_message(state, &cm)) break;

                    // Window close
                    if (cm.type == state->wm_protocols && cm.data.data32[0] == state->wm_delete_win) {
                        const u32 index = x11_window_find(state, cm.window);
                        if (index != INVALID_ID && platform_window_close_requested(index)) quit_flagged = true;
                    }
                } break;

                // Clipboard: another program wants our text, or our paste request was answered.
                case SelectionClear: {
                    state->owns_clipboard = false;
                } break;
                case SelectionRequest: {
                    const XSelectionRequestEvent* from = &event.xselectionrequest;
                    const xcb_selection_request_event_t request = {.time = (u32)from->time, .owner = (u32)from->owner, .requestor = (u32)from->requestor,
                                                                   .selection = (u32)from->selection, .target = (u32)from->target, .property = (u32)from->property};
                    if (request.selection == state->atom_drag_selection) x11_drag_out_answer(state, &request);
                    else x11_clipboard_answer(state, &request);
                } break;
                case SelectionNotify: {
                    const XSelectionEvent* from = &event.xselection;
                    const xcb_selection_notify_event_t notify = {.time = (u32)from->time, .requestor = (u32)from->requestor, .selection = (u32)from->selection,
                                                                 .target = (u32)from->target, .property = (u32)from->property};
                    if (!platform_x11_window_input_use(notify.requestor)) break;
                    if (notify.selection == state->atom_drag_selection) x11_drop_receive(state, &notify);
                    else x11_clipboard_receive(state, &notify);
                } break;
                default:
                    // Something else
                    break;
            }
        }
        x11_tab_drag_update(state);
        platform_window_input_use(text_window);
        x11_input_method_update(&state->input_method);
        input_state_set_current(0);

        return !quit_flagged;
    }

    return false;
}

void platform_x11_get_handle_info(u64 *out_size, void *memory) {

    *out_size = sizeof(X11_HANDLE_INFO);

    if (!memory) {
        return;
    }
    PLATFORM_STATE* platform_state = (PLATFORM_STATE*)state_ptr;

    ycopy_memory(memory, &platform_state->handle, *out_size);
}

// Key translation
static E_KEYS translate_keycode(u32 x_keycode) {
    switch (x_keycode) {
        case XK_BackSpace:
            return KEY_BACKSPACE;
        case XK_Return:
        case XK_KP_Enter:
            return KEY_ENTER;
        case XK_Tab:
            return KEY_TAB;
            //case XK_Shift: return KEY_SHIFT;
            //case XK_Control: return KEY_CONTROL;

        case XK_Pause:
            return KEY_PAUSE;
        case XK_Caps_Lock:
            return KEY_CAPITAL;

        case XK_Escape:
            return KEY_ESCAPE;

            // Not supported
            // case : return KEY_CONVERT;
            // case : return KEY_NONCONVERT;
            // case : return KEY_ACCEPT;

        case XK_Mode_switch:
            return KEY_MODECHANGE;

        case XK_space:
            return KEY_SPACE;
        case XK_Prior:
            return KEY_PAGEUP;
        case XK_Next:
            return KEY_PAGEDOWN;
        case XK_End:
            return KEY_END;
        case XK_Home:
            return KEY_HOME;
        case XK_Left:
            return KEY_LEFT;
        case XK_Up:
            return KEY_UP;
        case XK_Right:
            return KEY_RIGHT;
        case XK_Down:
            return KEY_DOWN;
        case XK_Select:
            return KEY_SELECT;
        case XK_Print:
            return KEY_PRINT;
        case XK_Execute:
            return KEY_EXECUTE;
        // case XK_snapshot: return KEY_SNAPSHOT; // not supported
        case XK_Insert:
            return KEY_INSERT;
        case XK_Delete:
            return KEY_DELETE;
        case XK_Help:
            return KEY_HELP;

        case XK_Super_L:
            return KEY_LSUPER;
        case XK_Super_R:
            return KEY_RSUPER;
        case XK_Menu:
            return KEY_APPS;

            // case XK_sleep: return KEY_SLEEP; //not supported

        // What the key means without Num Lock, which is what is asked for here, whether it is on or not.
        case XK_KP_Insert:
        case XK_KP_0:
            return KEY_NUMPAD0;
        case XK_KP_End:
        case XK_KP_1:
            return KEY_NUMPAD1;
        case XK_KP_Down:
        case XK_KP_2:
            return KEY_NUMPAD2;
        case XK_KP_Next:
        case XK_KP_3:
            return KEY_NUMPAD3;
        case XK_KP_Left:
        case XK_KP_4:
            return KEY_NUMPAD4;
        case XK_KP_Begin:
        case XK_KP_5:
            return KEY_NUMPAD5;
        case XK_KP_Right:
        case XK_KP_6:
            return KEY_NUMPAD6;
        case XK_KP_Home:
        case XK_KP_7:
            return KEY_NUMPAD7;
        case XK_KP_Up:
        case XK_KP_8:
            return KEY_NUMPAD8;
        case XK_KP_Prior:
        case XK_KP_9:
            return KEY_NUMPAD9;
        case XK_KP_Multiply:
        case XK_multiply:
            return KEY_MULTIPLY;
        case XK_KP_Add:
            return KEY_ADD;
        case XK_KP_Separator:
            return KEY_SEPARATOR;
        case XK_KP_Subtract:
            return KEY_SUBTRACT;
        case XK_KP_Delete:
        case XK_KP_Decimal:
            return KEY_DECIMAL;
        case XK_KP_Divide:
            return KEY_DIVIDE;
        case XK_F1:
            return KEY_F1;
        case XK_F2:
            return KEY_F2;
        case XK_F3:
            return KEY_F3;
        case XK_F4:
            return KEY_F4;
        case XK_F5:
            return KEY_F5;
        case XK_F6:
            return KEY_F6;
        case XK_F7:
            return KEY_F7;
        case XK_F8:
            return KEY_F8;
        case XK_F9:
            return KEY_F9;
        case XK_F10:
            return KEY_F10;
        case XK_F11:
            return KEY_F11;
        case XK_F12:
            return KEY_F12;
        case XK_F13:
            return KEY_F13;
        case XK_F14:
            return KEY_F14;
        case XK_F15:
            return KEY_F15;
        case XK_F16:
            return KEY_F16;
        case XK_F17:
            return KEY_F17;
        case XK_F18:
            return KEY_F18;
        case XK_F19:
            return KEY_F19;
        case XK_F20:
            return KEY_F20;
        case XK_F21:
            return KEY_F21;
        case XK_F22:
            return KEY_F22;
        case XK_F23:
            return KEY_F23;
        case XK_F24:
            return KEY_F24;

        case XK_Num_Lock:
            return KEY_NUMLOCK;
        case XK_Scroll_Lock:
            return KEY_SCROLL;

        case XK_KP_Equal:
            return KEY_NUMPAD_EQUAL;

        case XK_Shift_L:
            return KEY_LSHIFT;
        case XK_Shift_R:
            return KEY_RSHIFT;
        case XK_Control_L:
            return KEY_LCONTROL;
        case XK_Control_R:
            return KEY_RCONTROL;
        case XK_Alt_L:
            return KEY_LALT;
        case XK_Alt_R:
            return KEY_RALT;

        case XK_semicolon:
            return KEY_SEMICOLON;
        case XK_plus:
            return KEY_EQUAL;
        case XK_comma:
            return KEY_COMMA;
        case XK_minus:
            return KEY_MINUS;
        case XK_period:
            return KEY_PERIOD;
        case XK_slash:
            return KEY_SLASH;
        case XK_grave:
            return KEY_GRAVE;

        case XK_0:
            return KEY_0;
        case XK_1:
            return KEY_1;
        case XK_2:
            return KEY_2;
        case XK_3:
            return KEY_3;
        case XK_4:
            return KEY_4;
        case XK_5:
            return KEY_5;
        case XK_6:
            return KEY_6;
        case XK_7:
            return KEY_7;
        case XK_8:
            return KEY_8;
        case XK_9:
            return KEY_9;

        case XK_a:
        case XK_A:
            return KEY_A;
        case XK_b:
        case XK_B:
            return KEY_B;
        case XK_c:
        case XK_C:
            return KEY_C;
        case XK_d:
        case XK_D:
            return KEY_D;
        case XK_e:
        case XK_E:
            return KEY_E;
        case XK_f:
        case XK_F:
            return KEY_F;
        case XK_g:
        case XK_G:
            return KEY_G;
        case XK_h:
        case XK_H:
            return KEY_H;
        case XK_i:
        case XK_I:
            return KEY_I;
        case XK_j:
        case XK_J:
            return KEY_J;
        case XK_k:
        case XK_K:
            return KEY_K;
        case XK_l:
        case XK_L:
            return KEY_L;
        case XK_m:
        case XK_M:
            return KEY_M;
        case XK_n:
        case XK_N:
            return KEY_N;
        case XK_o:
        case XK_O:
            return KEY_O;
        case XK_p:
        case XK_P:
            return KEY_P;
        case XK_q:
        case XK_Q:
            return KEY_Q;
        case XK_r:
        case XK_R:
            return KEY_R;
        case XK_s:
        case XK_S:
            return KEY_S;
        case XK_t:
        case XK_T:
            return KEY_T;
        case XK_u:
        case XK_U:
            return KEY_U;
        case XK_v:
        case XK_V:
            return KEY_V;
        case XK_w:
        case XK_W:
            return KEY_W;
        case XK_x:
        case XK_X:
            return KEY_X;
        case XK_y:
        case XK_Y:
            return KEY_Y;
        case XK_z:
        case XK_Z:
            return KEY_Z;

        default:
            return 0;
    }
}

#endif // defined(YPLATFORM_LINUX)

// AI helped me creating this wayland backend and I tweaked stuff and removed useless stuff -for now-
// and still I should probably later do some rewriting and reorganizing of this implementation
// Linux platform layer - Wayland implementation
#if defined(YPLATFORM_LINUX) && defined(WAYLAND_ENABLED) && !defined(YPLATFORM_ANDROID)

#define WAYLAND_DYNAMIC_LOAD_IMPLEMENTATION
#include "wayland/wayland_loader/wayland_loader.h"
#include "wayland/xdg-shell.h"
#include "wayland/pointer_lock_protocol.h"
#include "wayland/pointer_gestures_protocol.h"
#include "wayland/text_input_protocol.h"
#include "wayland/tablet_protocol.h"
#include "wayland/fractional_scale_protocol.h"
#include "wayland/decoration_protocol.h"
#include "wayland/foreign_protocol.h"
#include "window_portal_name.h"
#include "wayland/xkb_loader.h"
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <errno.h>

typedef struct WAYLAND_HANDLE_INFO {
    struct wl_display* display;
    struct wl_surface* surface;
} WAYLAND_HANDLE_INFO;
// A pen, or its eraser.
typedef struct WAYLAND_PEN {
    struct WAYLAND_PEN* next;
    struct WAYLAND_PLATFORM_STATE* state;
    struct zwp_tablet_tool_v2* object;
    struct zwp_tablet_v2* tablet;       // the one it is near, only to compare
    struct wl_surface* cursor_surface;  // each needs its own
    u32 window;                         // the one it is over, INVALID_ID: none of the program's
    u32 enter_serial;
    TABLET_TOOL tool;
} WAYLAND_PEN;
typedef struct WAYLAND_WINDOW {
    u32 index;
    struct wl_surface* surface;  // 0: closed
    struct xdg_surface* xdg_surface;
    struct xdg_toplevel* xdg_toplevel;
    // Drawing at the screen's own resolution
    struct wp_viewport* viewport;
    struct wp_fractional_scale_v1* fractional_scale;
    struct zxdg_toplevel_decoration_v1* decoration;  // 0: no title bar was asked for
    struct zxdg_exported_v2* exported;  // since it first had a dialog of the desktop
    char exported_name[128];            // empty: not known yet
    // What is shown while nothing draws into it. Not for the main window.
    struct wl_buffer* empty_picture;
    b8 has_picture;
    b8 is_drawn;  // a renderer has it, and only that may attach pictures from then on
    struct wl_callback* frame_callback;  // 0: nothing is waiting to be shown

    i32 width;  // in Wayland's units, not pixels
    i32 height;
    f32 scale;  // pixels per unit
    b8 configured;  // nothing can be shown before
    b8 resized;
    b8 is_maximized;  // or fullscreen: the compositor decides the size
    b8 needs_title_bar;  // the compositor draws none
    b8 close_requested;
} WAYLAND_WINDOW;
typedef struct WAYLAND_PLATFORM_STATE {
    WAYLAND_HANDLE_INFO handle;  // of the main window, for the renderers
    WAYLAND_WINDOW windows[PLATFORM_WINDOWS_MAX];

    struct wl_registry* registry;
    struct wl_compositor* compositor;

    struct xdg_wm_base* xdg_wm_base;
    struct wl_seat* seat;
    struct wl_pointer* pointer;
    struct wl_keyboard* keyboard;
    struct wl_touch* touch;
    struct wl_shm* shm;
    struct wl_cursor_theme* cursor_theme;
    struct wl_cursor* cursors[PLATFORM_CURSOR_COUNT];  // 0: not in the theme
    u32 pointer_window;   // the one it is over, INVALID_ID: none of the program's. The same for the others below
    u32 pointer_buttons;  // held, one bit per E_BUTTONS
    u32 pointer_enter_serial;  // setting the cursor needs it
    struct wl_surface* cursor_surface;

    // Drawing at the screen's own resolution
    struct wp_viewporter* viewporter;
    struct wp_fractional_scale_manager_v1* fractional_scale_manager;

    struct zxdg_decoration_manager_v1* decoration_manager;
    struct zxdg_exporter_v2* exporter;

    // Locking the mouse
    struct zwp_pointer_constraints_v1* pointer_constraints;
    struct zwp_relative_pointer_manager_v1* relative_pointer_manager;
    struct zwp_locked_pointer_v1* locked_pointer;  // while a lock is asked for
    struct zwp_relative_pointer_v1* relative_pointer;
    b8 mouse_locked;  // the compositor agreed

    // Touchpad pinches
    struct zwp_pointer_gestures_v1* pointer_gestures;
    struct zwp_pointer_gesture_pinch_v1* pinch;
    u32 pinch_window;
    f32 pinch_scale;  // since it began

    // Pens
    struct zwp_tablet_manager_v2* tablet_manager;
    struct zwp_tablet_seat_v2* tablet_seat;
    WAYLAND_PEN* pens;

    // Scrolling since the last pointer frame, by wl_pointer_axis. Down and right are positive.
    f32 scroll_pixels[2];
    i32 scroll_120[2];  // from wheels: 120 is one step

    // Typing through an input method
    struct zwp_text_input_manager_v3* text_input_manager;
    struct zwp_text_input_v3* text_input;
    b8 text_input_entered;       // requests count only while text_window has text focus
    b8 text_input_wanted;        // a text field has focus
    b8 text_input_enabled;       // the compositor was told so
    PLATFORM_TEXT_INPUT text_field;
    i32 text_caret_sent[4];      // in Wayland's units
    u32 text_commits;            // sent so far
    u32 text_reset_commits;      // up to the last start or cancel: what was composed before is dropped
    char* text_committed;        // pending until done, 0: nothing
    char* text_preedit;
    i32 text_preedit_cursor[2];

    u32 keyboard_window;

    // Typed text: the compositor's keymap through xkbcommon (0 when it isn't available).
    XKB_LOADER xkb;
    struct xkb_context* xkb_context;
    struct xkb_keymap* xkb_keymap;
    struct xkb_state* xkb_state;

    // Clipboard
    u32 last_input_serial;  // setting the selection needs the serial of a recent input event
    struct wl_data_device_manager* data_device_manager;
    struct wl_data_device* data_device;
    struct wl_data_offer* new_offer;  // the offer whose MIME types are being announced
    const char* new_offer_mime;
    b8 new_offer_has_files;
    struct wl_data_offer* selection_offer;  // what the clipboard holds now (0: empty)
    const char* selection_mime;
    struct wl_data_source* own_source;      // set while this program owns the clipboard

    // Files dragged onto the window
    struct wl_data_offer* drag_offer;  // what is over the window, 0: nothing, or no files
    u32 drag_action;                   // what the compositor settled on, 0: it can't be dropped
    f32 drag_x, drag_y;
    u32 drag_window;

    // Something of the program dragged between its windows
    u32 press_serial;                 // of the pointer's or finger's last press, and the window it was in
    u32 press_window;
    b8 press_is_touch;
    struct wl_data_source* tab_source;  // 0: no drag
    struct wl_data_offer* tab_offer;    // while it is over one of the windows
    u32 tab_window;
    u32 tab_action;                     // what the compositor settled on, as above
    b8 new_offer_has_tab;
    struct wl_surface* tab_surface;     // the picture at the pointer
    struct wl_buffer* tab_buffer;
    struct wp_viewport* tab_viewport;
    b8 tab_is_out;                      // other programs take it, too
    b8 tab_is_let_go;                   // over another program, which is reading it
    f64 tab_let_go_time;
} WAYLAND_PLATFORM_STATE;

static u32 wayland_window_find(const WAYLAND_PLATFORM_STATE* state, const struct wl_surface* surface) {
    for (u32 i = 0; surface && i < PLATFORM_WINDOWS_MAX; ++i) {
        if (state->windows[i].surface == surface) return i;
    }
    return INVALID_ID;
}

static void empty_picture_handle_release(void* data, struct wl_buffer* buffer) {
    // The compositor has its own copy now.
    ((WAYLAND_WINDOW*)data)->empty_picture = 0;
    wl_buffer_destroy(buffer);
}
static const struct wl_buffer_listener empty_picture_listener = {
    .release = empty_picture_handle_release,
};

static struct wl_buffer* wayland_empty_picture_create(WAYLAND_PLATFORM_STATE* state, i32 width, i32 height) {
    const u64 size = (u64)width * (u64)height * sizeof(u32);
    if (!state->shm || size > INT32_MAX) return 0;
    const int file = (int)syscall(SYS_memfd_create, "ywmaa-window", 1u);  // 1: closed in programs this one starts
    if (file < 0) return 0;
    struct wl_buffer* buffer = 0;
    u32* pixels = ftruncate(file, (off_t)size) == 0 ? mmap(0, size, PROT_READ | PROT_WRITE, MAP_SHARED, file, 0) : MAP_FAILED;
    if (pixels != MAP_FAILED) {
        for (u64 i = 0; i < size / sizeof(u32); ++i) pixels[i] = WINDOW_EMPTY_COLOR;
        munmap(pixels, size);
        struct wl_shm_pool* pool = wl_shm_create_pool(state->shm, file, (int32_t)size);
        buffer = wl_shm_pool_create_buffer(pool, 0, width, height, width * (i32)sizeof(u32), WL_SHM_FORMAT_XRGB8888);
        wl_shm_pool_destroy(pool);
    }
    close(file);
    return buffer;
}

// Wayland shows no window without a picture.
static void wayland_window_empty_show(WAYLAND_PLATFORM_STATE* state, WAYLAND_WINDOW* window) {
    // One pixel, stretched, is enough where that is possible.
    if (!window->has_picture || !window->viewport) {
        struct wl_buffer* buffer = window->viewport ? wayland_empty_picture_create(state, 1, 1) : wayland_empty_picture_create(state, window->width, window->height);
        if (!buffer) {
            PRINT_WARNING("Wayland: no memory for an empty window's picture, so it isn't shown.");
            return;
        }
        wl_surface_attach(window->surface, buffer, 0, 0);
        wl_surface_damage(window->surface, 0, 0, INT32_MAX, INT32_MAX);
        if (window->empty_picture) wl_buffer_destroy(window->empty_picture);
        window->empty_picture = buffer;
        wl_buffer_add_listener(buffer, &empty_picture_listener, window);
        window->has_picture = true;
    }
    wl_surface_commit(window->surface);
}

// Tells the engine the size in pixels, and the compositor how big that is shown.
static void wayland_size_send(WAYLAND_WINDOW* window) {
    window->resized = false;
    if (window->viewport) wp_viewport_set_destination(window->viewport, window->width, window->height);
    if (window->index != 0 && !window->is_drawn) wayland_window_empty_show((WAYLAND_PLATFORM_STATE*)state_ptr, window);
    platform_window_resized(window->index, (u32)((f32)window->width * window->scale + 0.5f), (u32)((f32)window->height * window->scale + 0.5f), window->scale);
}

// The window moved to another screen, or the user changed the setting.
static void fractional_scale_handle_preferred(void* data, struct wp_fractional_scale_v1* fractional_scale, uint32_t scale_120) {
    WAYLAND_WINDOW* window = (WAYLAND_WINDOW*)data;
    f32 scale = (f32)scale_120 / 120.0f;
    if (scale_120 == 0 || scale == window->scale) return;
    window->scale = scale;
    if (window->index == 0) display_scale = scale;
    // Before that, the size is sent with the first configure.
    if (window->configured || window->index == 0) wayland_size_send(window);
    else window->resized = true;
}
static const struct wp_fractional_scale_v1_listener fractional_scale_listener = {
    .preferred_scale = fractional_scale_handle_preferred,
};

// Positions come in Wayland's units.
static f32 wayland_pixels_exact(u32 window, wl_fixed_t value) {
    return (f32)wl_fixed_to_double(value) * ((WAYLAND_PLATFORM_STATE*)state_ptr)->windows[window].scale;
}
static i16 wayland_pixels(u32 window, wl_fixed_t value) {
    return (i16)wayland_pixels_exact(window, value);
}

// Wayland protocol handlers
static void xdg_surface_handle_configure(void* data, struct xdg_surface* xdg_surface, uint32_t serial) {
    WAYLAND_WINDOW* window = (WAYLAND_WINDOW*)data;
    xdg_surface_ack_configure(xdg_surface, serial);
    const b8 is_first = !window->configured;
    window->configured = true;
    if (is_first) platform_window_hidden_set(window->index, false);
    if (window->resized || (is_first && window->index != 0)) wayland_size_send(window);
}

static void xdg_toplevel_handle_configure(void* data, struct xdg_toplevel* toplevel, int32_t width, int32_t height, struct wl_array* states) {
    WAYLAND_WINDOW* window = (WAYLAND_WINDOW*)data;

    if (width > 0 && height > 0) {
        if (window->width != width || window->height != height) {
            window->width = width;
            window->height = height;
            window->resized = true;
        }
    }

    b8 has_focus = false;
    window->is_maximized = false;
    uint32_t* state_value;
    wl_array_for_each(state_value, states) {
        if (*state_value == XDG_TOPLEVEL_STATE_ACTIVATED) has_focus = true;
        if (*state_value == XDG_TOPLEVEL_STATE_MAXIMIZED || *state_value == XDG_TOPLEVEL_STATE_FULLSCREEN) window->is_maximized = true;
    }
    platform_window_focus_changed(window->index, has_focus);
    platform_window_frame_changed(window->index, window->needs_title_bar, window->is_maximized);
}

static void decoration_handle_configure(void* data, struct zxdg_toplevel_decoration_v1* decoration, uint32_t mode) {
    WAYLAND_WINDOW* window = (WAYLAND_WINDOW*)data;
    window->needs_title_bar = mode == 1;
    platform_window_frame_changed(window->index, window->needs_title_bar, window->is_maximized);
}
static const struct zxdg_toplevel_decoration_v1_listener decoration_listener = {
    .configure = decoration_handle_configure,
};

static void xdg_toplevel_handle_close(void* data, struct xdg_toplevel* toplevel) {
    ((WAYLAND_WINDOW*)data)->close_requested = true;  // handled once all events are read
}

static const struct xdg_surface_listener xdg_surface_listener = {
    .configure = xdg_surface_handle_configure,
};

static const struct xdg_toplevel_listener xdg_toplevel_listener = {
    .configure = xdg_toplevel_handle_configure,
    .close = xdg_toplevel_handle_close,
};

//START Wayland windows
static void wayland_window_frame_cancel(u32 index) {
    WAYLAND_WINDOW* window = &((WAYLAND_PLATFORM_STATE*)state_ptr)->windows[index];
    if (window->frame_callback) wl_callback_destroy(window->frame_callback);
    window->frame_callback = 0;
}

static void frame_callback_handle_done(void* data, struct wl_callback* callback, uint32_t time) {
    WAYLAND_WINDOW* window = (WAYLAND_WINDOW*)data;
    wayland_window_frame_cancel(window->index);
    platform_window_frame_shown(window->index);
}
static const struct wl_callback_listener frame_callback_listener = {
    .done = frame_callback_handle_done,
};

// Goes with the renderer's next commit. The compositor answers when it is time for another picture: at the rate of the
// screen the window is on, and not at all while nobody can see it.
static b8 wayland_window_frame_request(u32 index) {
    WAYLAND_WINDOW* window = &((WAYLAND_PLATFORM_STATE*)state_ptr)->windows[index];
    if (window->frame_callback) return true;
    window->frame_callback = wl_surface_frame(window->surface);
    if (!window->frame_callback) return false;
    wl_callback_add_listener(window->frame_callback, &frame_callback_listener, window);
    return true;
}

static void wayland_window_handle_info_get(u32 index, u64* out_size, void* memory) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)state_ptr;
    *out_size = sizeof(WAYLAND_HANDLE_INFO);
    if (!memory) return;
    *(WAYLAND_HANDLE_INFO*)memory = (WAYLAND_HANDLE_INFO){.display = state->handle.display, .surface = state->windows[index].surface};
    state->windows[index].is_drawn = true;
}

static void exported_handle(void* data, struct zxdg_exported_v2* exported, const char* handle) {
    WAYLAND_WINDOW* window = (WAYLAND_WINDOW*)data;
    snprintf(window->exported_name, sizeof(window->exported_name), "wayland:%s", handle);
}
static const struct zxdg_exported_v2_listener exported_listener = {.handle = exported_handle};

static b8 wayland_window_portal_name_get(u32 index, char* out_name, u32 size) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)state_ptr;
    WAYLAND_WINDOW* window = &state->windows[index];
    if (!state->exporter || !window->xdg_toplevel) return true;
    if (!window->exported) window->exported = zxdg_exporter_v2_export(state->exporter, window->surface, &exported_listener, window);
    snprintf(out_name, size, "%s", window->exported_name);
    return window->exported_name[0] || !window->exported;
}

static void wayland_window_destroy(WAYLAND_WINDOW* window) {
    if (window->frame_callback) wl_callback_destroy(window->frame_callback);
    fractional_scale_object_destroy(window->fractional_scale);
    fractional_scale_object_destroy(window->viewport);
    foreign_object_destroy(window->exported);
    decoration_object_destroy(window->decoration);
    if (window->xdg_toplevel) xdg_toplevel_destroy(window->xdg_toplevel);
    if (window->xdg_surface) xdg_surface_destroy(window->xdg_surface);
    if (window->surface) wl_surface_destroy(window->surface);
    if (window->empty_picture) wl_buffer_destroy(window->empty_picture);
    memset(window, 0, sizeof(*window));
}

// It appears with its first picture. min_width and min_height, 0: any.
static b8 wayland_window_create(WAYLAND_PLATFORM_STATE* state, u32 index, const char* title, i32 width, i32 height, i32 min_width, i32 min_height) {
    WAYLAND_WINDOW* window = &state->windows[index];
    memset(window, 0, sizeof(*window));
    window->index = index;
    window->width = width;
    window->height = height;
    window->scale = display_scale;

    window->surface = wl_compositor_create_surface(state->compositor);
    if (!window->surface) {
        PRINT_ERROR("Failed to create Wayland surface");
        return false;
    }

    // Without both, the compositor enlarges the picture on a dense screen.
    if (state->viewporter && state->fractional_scale_manager) {
        window->viewport = wp_viewporter_get_viewport(state->viewporter, window->surface);
        window->fractional_scale = wp_fractional_scale_manager_v1_get_fractional_scale(state->fractional_scale_manager, window->surface);
        wp_fractional_scale_v1_add_listener(window->fractional_scale, &fractional_scale_listener, window);
    }

    window->xdg_surface = xdg_wm_base_get_xdg_surface(state->xdg_wm_base, window->surface);
    if (!window->xdg_surface) {
        PRINT_ERROR("Failed to create XDG surface");
        wayland_window_destroy(window);
        return false;
    }
    xdg_surface_add_listener(window->xdg_surface, &xdg_surface_listener, window);

    window->xdg_toplevel = xdg_surface_get_toplevel(window->xdg_surface);
    if (!window->xdg_toplevel) {
        PRINT_ERROR("Failed to create XDG toplevel");
        wayland_window_destroy(window);
        return false;
    }
    xdg_toplevel_add_listener(window->xdg_toplevel, &xdg_toplevel_listener, window);
    xdg_toplevel_set_title(window->xdg_toplevel, title);
    xdg_toplevel_set_app_id(window->xdg_toplevel, "YwmaaEngine");
    // The main window never had one.
    if (index != 0 && state->decoration_manager) window->decoration = zxdg_decoration_manager_v1_request_title_bar(state->decoration_manager, window->xdg_toplevel);
    if (window->decoration) zxdg_toplevel_decoration_v1_add_listener(window->decoration, &decoration_listener, window);
    window->needs_title_bar = index != 0 && !window->decoration;
    if (min_width > 0 || min_height > 0) xdg_toplevel_set_min_size(window->xdg_toplevel, min_width, min_height);

    // Commit surface to apply changes
    wl_surface_commit(window->surface);
    return true;
}

static b8 wayland_window_open(u32 index, const PLATFORM_WINDOW_CONFIG* config) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)state_ptr;
    window_requests_clear(index);
    if (!wayland_window_create(state, index, config->title, config->width, config->height, config->min_width, config->min_height)) return false;
    if (config->owner.generation) xdg_toplevel_set_parent(state->windows[index].xdg_toplevel, state->windows[config->owner.index].xdg_toplevel);
    platform_window_hidden_set(index, true);  // nothing may be attached before the first configure
    platform_window_frame_changed(index, state->windows[index].needs_title_bar, false);
    WAYLAND_wl_display_flush(state->handle.display);
    return true;
}

// What was going on in a window that closes. The compositor may still say that it ended, but no longer where.
static void wayland_window_forget(WAYLAND_PLATFORM_STATE* state, u32 index);

static void wayland_window_close(u32 index) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)state_ptr;
    wayland_window_forget(state, index);
    wayland_window_destroy(&state->windows[index]);
    WAYLAND_wl_display_flush(state->handle.display);
}

static void wayland_window_title_set(u32 index, const char* title) {
    xdg_toplevel_set_title(((WAYLAND_PLATFORM_STATE*)state_ptr)->windows[index].xdg_toplevel, title);
}

static b8 wayland_window_size_set(u32 index, i32 width, i32 height) {
    WAYLAND_WINDOW* window = &((WAYLAND_PLATFORM_STATE*)state_ptr)->windows[index];
    if (window->is_maximized) return false;
    if (window->width == width && window->height == height) return true;
    window->width = width;
    window->height = height;
    window->resized = true;  // sent by the next platform_pump_messages
    return true;
}

static b8 wayland_window_position_set(u32 index, i32 x, i32 y) {
    return false;
}

// Both take the pointer over, as pointer_handle_leave tells.
static b8 wayland_window_move_begin(u32 index) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)state_ptr;
    if (!state->seat || state->press_window != index) return false;
    xdg_toplevel_move(state->windows[index].xdg_toplevel, state->seat, state->press_serial);
    WAYLAND_wl_display_flush(state->handle.display);
    return true;
}

static b8 wayland_window_resize_begin(u32 index, u32 edges) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)state_ptr;
    if (!state->seat || state->press_window != index) return false;
    u32 edge = XDG_TOPLEVEL_RESIZE_EDGE_NONE;
    if (edges & PLATFORM_WINDOW_EDGE_TOP) edge |= XDG_TOPLEVEL_RESIZE_EDGE_TOP;
    if (edges & PLATFORM_WINDOW_EDGE_BOTTOM) edge |= XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM;
    if (edges & PLATFORM_WINDOW_EDGE_LEFT) edge |= XDG_TOPLEVEL_RESIZE_EDGE_LEFT;
    if (edges & PLATFORM_WINDOW_EDGE_RIGHT) edge |= XDG_TOPLEVEL_RESIZE_EDGE_RIGHT;
    xdg_toplevel_resize(state->windows[index].xdg_toplevel, state->seat, state->press_serial, edge);
    WAYLAND_wl_display_flush(state->handle.display);
    return true;
}

static b8 wayland_window_drag_begin(const PLATFORM_DRAG_PICTURE* picture);
static b8 wayland_window_drag_out_begin(const PLATFORM_DRAG_PICTURE* picture);

const PLATFORM_WINDOW_BACKEND wayland_window_backend = {
    .open = wayland_window_open,
    .close = wayland_window_close,
    .title_set = wayland_window_title_set,
    .size_set = wayland_window_size_set,
    .position_set = wayland_window_position_set,
    .handle_info_get = wayland_window_handle_info_get,
    .frame_request = wayland_window_frame_request,
    .frame_cancel = wayland_window_frame_cancel,
    .move_begin = wayland_window_move_begin,
    .resize_begin = wayland_window_resize_begin,
    .drag_begin = wayland_window_drag_begin,
    .drag_out_begin = wayland_window_drag_out_begin,
};
//END Wayland windows

static void wm_base_ping(void* data, struct xdg_wm_base* wm_base, uint32_t serial) {
    xdg_wm_base_pong(wm_base, serial);
}

static const struct xdg_wm_base_listener wm_base_listener = {
    .ping = wm_base_ping,
};

// Keyboard input translation
// I mapped these myself by printing each key's code, not the best but just to get this up and running quickly.
// Probably needs another method or perhaps just use XKB but I don't want to have such dependecy yet.
E_KEYS translate_keysym(uint32_t key) {
    // Map Linux input keycodes to engine keycodes
    switch (key) {
        case 14: return KEY_BACKSPACE;
        case 28: return KEY_ENTER;
        case 15: return KEY_TAB;
        case 164: return KEY_PAUSE;
        case 58: return KEY_CAPITAL;
        case 1: return KEY_ESCAPE;
        case 57: return KEY_SPACE;
        case 104: return KEY_PAGEUP;
        case 109: return KEY_PAGEDOWN;
        case 107: return KEY_END;
        case 102: return KEY_HOME;
        case 105: return KEY_LEFT;
        case 103: return KEY_UP;
        case 106: return KEY_RIGHT;
        case 108: return KEY_DOWN;
        case 634: return KEY_PRINT;
        case 110: return KEY_INSERT;
        case 111: return KEY_DELETE;

        case 79: return KEY_NUMPAD1;
        case 80: return KEY_NUMPAD2;
        case 81: return KEY_NUMPAD3;
        case 75: return KEY_NUMPAD4;
        case 76: return KEY_NUMPAD5;
        case 77: return KEY_NUMPAD6;
        case 71: return KEY_NUMPAD7;
        case 72: return KEY_NUMPAD8;
        case 73: return KEY_NUMPAD9;
        case 82: return KEY_NUMPAD0;
        case 83: return KEY_DECIMAL;
        case 96: return KEY_ENTER;
        case 55: return KEY_MULTIPLY;
        case 74: return KEY_SUBTRACT;
        case 78: return KEY_ADD;
        case 98: return KEY_DIVIDE;

        case 2: return KEY_1;
        case 3: return KEY_2;
        case 4: return KEY_3;
        case 5: return KEY_4;
        case 6: return KEY_5;
        case 7: return KEY_6;
        case 8: return KEY_7;
        case 9: return KEY_8;
        case 10: return KEY_9;
        case 11: return KEY_0;

        case 30: return KEY_A;
        case 48: return KEY_B;
        case 46: return KEY_C;
        case 32: return KEY_D;
        case 18: return KEY_E;
        case 33: return KEY_F;
        case 34: return KEY_G;
        case 35: return KEY_H;
        case 23: return KEY_I;
        case 36: return KEY_J;
        case 37: return KEY_K;
        case 38: return KEY_L;
        case 50: return KEY_M;
        case 49: return KEY_N;
        case 24: return KEY_O;
        case 25: return KEY_P;
        case 16: return KEY_Q;
        case 19: return KEY_R;
        case 31: return KEY_S;
        case 20: return KEY_T;
        case 22: return KEY_U;
        case 47: return KEY_V;
        case 17: return KEY_W;
        case 45: return KEY_X;
        case 21: return KEY_Y;
        case 44: return KEY_Z;

        case 59: return KEY_F1;
        case 60: return KEY_F2;
        case 61: return KEY_F3;
        case 62: return KEY_F4;
        case 63: return KEY_F5;
        case 64: return KEY_F6;
        case 65: return KEY_F7;
        case 66: return KEY_F8;
        case 67: return KEY_F9;
        case 68: return KEY_F10;
        case 87: return KEY_F11;
        case 88: return KEY_F12;

        case 69: return KEY_NUMLOCK;
        //case KEY_SCROLLLOCK: return KEY_SCROLL;

        case 42: return KEY_LSHIFT;
        case 54: return KEY_RSHIFT;
        case 29: return KEY_LCONTROL;
        case 97: return KEY_RCONTROL;
        case 56: return KEY_LALT;
        case 100: return KEY_RALT;
        case 125: return KEY_LSUPER;
        //case 125: return KEY_RWIN;

        case 39: return KEY_SEMICOLON;
        case 13: return KEY_EQUAL;
        case 51: return KEY_COMMA;
        case 12: return KEY_MINUS;
        case 52: return KEY_PERIOD;
        case 53: return KEY_SLASH;
        case 41: return KEY_GRAVE;

        default: return 0;
    }
}

// Keyboard input handling
static void keyboard_handle_keymap(void* data, struct wl_keyboard* keyboard, uint32_t format, int fd, uint32_t size) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;
    if (format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 || !state->xkb_context) {
        close(fd);
        return;
    }
    char* text = mmap(0, size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (text == MAP_FAILED) {
        PRINT_WARNING("Wayland: couldn't map the keymap; typing is off.");
        return;
    }
    struct xkb_keymap* keymap = state->xkb.keymap_new_from_string(state->xkb_context, text, XKB_KEYMAP_FORMAT_TEXT_V1, 0);
    munmap(text, size);
    if (!keymap) {
        PRINT_WARNING("Wayland: couldn't compile the keymap; typing is off.");
        return;
    }
    struct xkb_state* xkb_state = state->xkb.state_new(keymap);
    if (!xkb_state) {
        state->xkb.keymap_unref(keymap);
        return;
    }
    // A new keymap (layout change) replaces the old one.
    if (state->xkb_state) state->xkb.state_unref(state->xkb_state);
    if (state->xkb_keymap) state->xkb.keymap_unref(state->xkb_keymap);
    state->xkb_keymap = keymap;
    state->xkb_state = xkb_state;
}

static void keyboard_handle_enter(void* data, struct wl_keyboard* keyboard, uint32_t serial, struct wl_surface* surface, struct wl_array* keys) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;
    state->last_input_serial = serial;
    state->keyboard_window = wayland_window_find(state, surface);
    if (platform_window_input_use(state->keyboard_window)) input_process_focus_gained();
}

static void keyboard_handle_leave(void* data, struct wl_keyboard* keyboard, uint32_t serial, struct wl_surface* surface) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;
    if (platform_window_input_use(state->keyboard_window)) input_process_focus_lost();
    state->keyboard_window = INVALID_ID;
}

static void wayland_tab_drag_end(WAYLAND_PLATFORM_STATE* state);

static void keyboard_handle_key(void* data, struct wl_keyboard* keyboard, uint32_t serial, uint32_t time, uint32_t key, uint32_t state) {
    // Convert keycode to our key format and forward to input system
    //PRINT_INFO("%i\n", key);
    WAYLAND_PLATFORM_STATE* platform_state = (WAYLAND_PLATFORM_STATE*)data;
    platform_state->last_input_serial = serial;
    if (!platform_window_input_use(platform_state->keyboard_window)) return;
    E_KEYS translated_key = translate_keysym(key);
    b8 pressed = state == WL_KEYBOARD_KEY_STATE_PRESSED;
    if (pressed && translated_key == KEY_ESCAPE && platform_window_drag_is_active()) {
        platform_window_drag_ended(false);
        wayland_tab_drag_end(platform_state);
        return;  // it does nothing else
    }
    input_process_key(translated_key, pressed);
    // Typed text, with the layout and modifiers (Ctrl+letter gives a control character, which
    // the input system drops). xkb key codes are evdev codes + 8. Wayland sends no repeats.
    if (pressed && platform_state->xkb_state) {
        u32 codepoint = platform_state->xkb.state_key_get_utf32(platform_state->xkb_state, key + 8);
        if (codepoint) input_process_char(codepoint);
    }
}

static void keyboard_handle_modifiers(void* data, struct wl_keyboard* keyboard, uint32_t serial, uint32_t mods_depressed, uint32_t mods_latched, uint32_t mods_locked, uint32_t group) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;
    if (state->xkb_state) {
        state->xkb.state_update_mask(state->xkb_state, mods_depressed, mods_latched, mods_locked, 0, 0, group);
    }
}

// Add this callback function for keyboard repeat info
static void keyboard_handle_repeat_info(void *data, struct wl_keyboard *wl_keyboard,
                                       int32_t rate, int32_t delay) {
    // This event provides information about key repeating:
    // - rate: characters per second, or 0 for no repeat
    // - delay: delay in ms before repeating starts
    PRINT_DEBUG("Keyboard repeat info - rate: %d, delay: %d", rate, delay);
    // The user's setting; Wayland leaves repeating to the client. The engine's own state passes it on to the windows.
    input_state_set_current(0);
    input_key_repeat_set((f32)delay / 1000.0f, (f32)rate);
}

// Update your keyboard_listener structure to include all events
static const struct wl_keyboard_listener keyboard_listener = {
    .keymap = keyboard_handle_keymap,
    .enter = keyboard_handle_enter,
    .leave = keyboard_handle_leave,
    .key = keyboard_handle_key,
    .modifiers = keyboard_handle_modifiers,
    .repeat_info = keyboard_handle_repeat_info,
};

// What the cursor looks like now, 0: hidden.
static struct wl_cursor_image* wayland_cursor_image(WAYLAND_PLATFORM_STATE* state, u32 window) {
    if (window == 0 && state->mouse_locked) return 0;
    const E_PLATFORM_CURSOR shape = cursor_shapes[window];
    struct wl_cursor* cursor = state->cursors[shape] ? state->cursors[shape] : state->cursors[PLATFORM_CURSOR_ARROW];
    return cursor ? cursor->images[0] : 0;
}

static void wayland_cursor_draw(struct wl_surface* surface, struct wl_cursor_image* image) {
    wl_surface_attach(surface, WAYLAND_wl_cursor_image_get_buffer(image), 0, 0);
    wl_surface_damage(surface, 0, 0, image->width, image->height);
    wl_surface_commit(surface);
}

static void wayland_pen_cursor_apply(WAYLAND_PEN* pen) {
    if (!pen->tool.is_near || pen->window == INVALID_ID) return;
    struct wl_cursor_image* image = wayland_cursor_image(pen->state, pen->window);
    if (image && !pen->cursor_surface) pen->cursor_surface = wl_compositor_create_surface(pen->state->compositor);
    if (!image || !pen->cursor_surface) {
        zwp_tablet_tool_v2_set_cursor(pen->object, pen->enter_serial, NULL, 0, 0);
        return;
    }
    zwp_tablet_tool_v2_set_cursor(pen->object, pen->enter_serial, pen->cursor_surface, image->hotspot_x, image->hotspot_y);
    wayland_cursor_draw(pen->cursor_surface, image);
}

static void wayland_pointer_cursor_set(WAYLAND_PLATFORM_STATE* state, struct wl_cursor_image* image) {
    if (!state->cursor_surface || !image) return;
    wl_pointer_set_cursor(state->pointer, state->pointer_enter_serial, state->cursor_surface, image->hotspot_x, image->hotspot_y);
    wayland_cursor_draw(state->cursor_surface, image);
}

void platform_wayland_cursor_apply(void) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)state_ptr;
    if (!state) return;
    for (WAYLAND_PEN* pen = state->pens; pen; pen = pen->next) wayland_pen_cursor_apply(pen);
    if (!state->pointer || state->pointer_window == INVALID_ID) return;
    if (state->pointer_window == 0 && state->mouse_locked) {
        wl_pointer_set_cursor(state->pointer, state->pointer_enter_serial, NULL, 0, 0);
        return;
    }
    wayland_pointer_cursor_set(state, wayland_cursor_image(state, state->pointer_window));
}

//START Wayland mouse lock
static void locked_pointer_handle_locked(void* data, struct zwp_locked_pointer_v1* locked_pointer) {
    ((WAYLAND_PLATFORM_STATE*)data)->mouse_locked = true;
    platform_wayland_cursor_apply();
}
static void locked_pointer_handle_unlocked(void* data, struct zwp_locked_pointer_v1* locked_pointer) {
    ((WAYLAND_PLATFORM_STATE*)data)->mouse_locked = false;
    platform_wayland_cursor_apply();
}
static const struct zwp_locked_pointer_v1_listener locked_pointer_listener = {
    .locked = locked_pointer_handle_locked,
    .unlocked = locked_pointer_handle_unlocked,
};

static void relative_pointer_handle_motion(void* data, struct zwp_relative_pointer_v1* relative_pointer, uint32_t utime_hi, uint32_t utime_lo,
                                           wl_fixed_t dx, wl_fixed_t dy, wl_fixed_t dx_unaccel, wl_fixed_t dy_unaccel) {
    // Unlocked, positions tell the movement.
    if (!((WAYLAND_PLATFORM_STATE*)data)->mouse_locked || !platform_window_input_use(0)) return;
    input_process_mouse_motion(wayland_pixels_exact(0, dx), wayland_pixels_exact(0, dy));
}
static const struct zwp_relative_pointer_v1_listener relative_pointer_listener = {
    .relative_motion = relative_pointer_handle_motion,
};

static void wayland_mouse_unlock(WAYLAND_PLATFORM_STATE* state) {
    pointer_lock_object_destroy(state->locked_pointer);
    pointer_lock_object_destroy(state->relative_pointer);
    state->locked_pointer = 0;
    state->relative_pointer = 0;
    state->mouse_locked = false;
}

b8 platform_wayland_mouse_lock(b8 lock) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)state_ptr;
    if (!state || !state->pointer || !state->pointer_constraints || !state->relative_pointer_manager) return false;
    if (lock && !state->locked_pointer) {
        state->relative_pointer = zwp_relative_pointer_manager_v1_get_relative_pointer(state->relative_pointer_manager, state->pointer);
        zwp_relative_pointer_v1_add_listener(state->relative_pointer, &relative_pointer_listener, state);
        state->locked_pointer = zwp_pointer_constraints_v1_lock_pointer(state->pointer_constraints, state->handle.surface, state->pointer);
        zwp_locked_pointer_v1_add_listener(state->locked_pointer, &locked_pointer_listener, state);
        WAYLAND_wl_display_flush(state->handle.display);
    } else if (!lock && state->locked_pointer) {
        wayland_mouse_unlock(state);
        platform_wayland_cursor_apply();
        WAYLAND_wl_display_flush(state->handle.display);
    }
    return state->mouse_locked;
}
//END Wayland mouse lock

static void wayland_cursors_load(WAYLAND_PLATFORM_STATE* state) {
    // The CSS name, then the older X11 name: themes have one or both.
    static const char* const names[PLATFORM_CURSOR_COUNT][2] = {
        {"default", "left_ptr"}, {"text", "xterm"}, {"pointer", "hand2"}, {"ew-resize", "sb_h_double_arrow"},
        {"ns-resize", "sb_v_double_arrow"}, {"move", "fleur"}, {"crosshair", "cross"}, {"not-allowed", "crossed_circle"},
        {"nwse-resize", "bottom_right_corner"}, {"nesw-resize", "bottom_left_corner"},
    };
    for (u32 i = 0; i < PLATFORM_CURSOR_COUNT; ++i) {
        for (u32 n = 0; n < 2 && !state->cursors[i]; ++n) {
            state->cursors[i] = WAYLAND_wl_cursor_theme_get_cursor(state->cursor_theme, names[i][n]);
        }
    }
}

// Pointer (mouse) input handling
static void pointer_handle_enter(void* data, struct wl_pointer* pointer, uint32_t serial, struct wl_surface* surface, wl_fixed_t sx, wl_fixed_t sy) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;

    // PRINT_DEBUG("Mouse entered");

    // The compositor forgets the cursor when the pointer leaves.
    state->pointer_window = wayland_window_find(state, surface);
    state->pointer_enter_serial = serial;
    state->pointer_buttons = 0;
    if (!platform_window_input_use(state->pointer_window)) return;
    platform_wayland_cursor_apply();

    // Process mouse position
    input_process_mouse_move(wayland_pixels(state->pointer_window, sx), wayland_pixels(state->pointer_window, sy));
}

// The compositor has begun the drag.
static void wayland_tab_drag_confirm(WAYLAND_PLATFORM_STATE* state);

static void pointer_handle_leave(void* data, struct wl_pointer* pointer, uint32_t serial, struct wl_surface* surface) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;
    // While a button is held it leaves only if the compositor takes over, and then the release never comes.
    if (state->pointer_buttons && state->tab_source) wayland_tab_drag_confirm(state);
    if (state->pointer_buttons && platform_window_input_use(state->pointer_window)) {
        input_process_cancelled();
        for (u32 button = 0; button < BUTTON_MAX_BUTTONS; ++button) {
            if (state->pointer_buttons & (1u << button)) input_process_button((E_BUTTONS)button, false);
        }
    }
    state->pointer_buttons = 0;
    state->pointer_window = INVALID_ID;
}

static void pointer_handle_motion(void* data, struct wl_pointer* pointer, uint32_t time, wl_fixed_t sx, wl_fixed_t sy) {
    const u32 window = ((WAYLAND_PLATFORM_STATE*)data)->pointer_window;
    if (!platform_window_input_use(window)) return;
    // Process mouse position
    input_process_mouse_move(wayland_pixels(window, sx), wayland_pixels(window, sy));
}

static void pointer_handle_button(void* data, struct wl_pointer* pointer, uint32_t serial, uint32_t time, uint32_t button, uint32_t state) {
    WAYLAND_PLATFORM_STATE* platform_state = (WAYLAND_PLATFORM_STATE*)data;
    platform_state->last_input_serial = serial;
    if (!platform_window_input_use(platform_state->pointer_window)) return;
    // Map Wayland button codes to our engine codes
    E_BUTTONS mapped_button;
    switch (button) {
        case 0x110:
            mapped_button = BUTTON_LEFT;
            break;
        case 0x111:
            mapped_button = BUTTON_RIGHT;
            break;
        case 0x112:
            mapped_button = BUTTON_MIDDLE;
            break;
        default:
            mapped_button = BUTTON_MAX_BUTTONS;
    }

    if (mapped_button != BUTTON_MAX_BUTTONS) {
        const b8 pressed = state == WL_POINTER_BUTTON_STATE_PRESSED;
        if (pressed) platform_state->pointer_buttons |= 1u << mapped_button;
        if (pressed) {
            platform_state->press_serial = serial;
            platform_state->press_window = platform_state->pointer_window;
            platform_state->press_is_touch = false;
        }
        else platform_state->pointer_buttons &= ~(1u << mapped_button);
        input_process_button(mapped_button, pressed);
    }
}

static void pointer_handle_axis(void* data, struct wl_pointer* wl_pointer,
                          uint32_t time, uint32_t axis, wl_fixed_t value) {
    if (axis < 2) ((WAYLAND_PLATFORM_STATE*)data)->scroll_pixels[axis] += (f32)wl_fixed_to_double(value);
}

// The end of events that belong together.
static void pointer_handle_frame(void* data, struct wl_pointer* pointer) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;
    f32 steps[2];
    for (u32 axis = 0; axis < 2; ++axis) {
        // Wheels send both, but how many pixels a step is depends on the desktop.
        steps[axis] = state->scroll_120[axis] ? (f32)state->scroll_120[axis] / 120.0f : state->scroll_pixels[axis] / INPUT_WHEEL_STEP_PIXELS;
        state->scroll_120[axis] = 0;
        state->scroll_pixels[axis] = 0.0f;
    }
    if (platform_window_input_use(state->pointer_window)) {
        input_process_mouse_wheel(steps[WL_POINTER_AXIS_HORIZONTAL_SCROLL], -steps[WL_POINTER_AXIS_VERTICAL_SCROLL]);
    }
}

// Add these handlers for newer Wayland versions (5+)
static void pointer_handle_axis_source(void* data, struct wl_pointer* pointer, uint32_t axis_source) {
    // Indicates the source of the axis event (wheel, finger, continuous)
}

static void pointer_handle_axis_stop(void* data, struct wl_pointer* pointer, uint32_t time, uint32_t axis) {
    // Indicates that a scroll action has stopped
}

// Wheel steps, before version 8.
static void pointer_handle_axis_discrete(void* data, struct wl_pointer* pointer, uint32_t axis, int32_t discrete) {
    if (axis < 2) ((WAYLAND_PLATFORM_STATE*)data)->scroll_120[axis] += discrete * 120;
}

// Since version 8: also parts of a step, from finer wheels.
static void pointer_handle_axis_value120(void* data, struct wl_pointer* pointer, uint32_t axis, int32_t value120) {
    if (axis < 2) ((WAYLAND_PLATFORM_STATE*)data)->scroll_120[axis] += value120;
}

// Update your pointer listener with ALL required callbacks
static const struct wl_pointer_listener pointer_listener = {
    .enter = pointer_handle_enter,
    .leave = pointer_handle_leave,
    .motion = pointer_handle_motion,
    .button = pointer_handle_button,
    .axis = pointer_handle_axis,
    .frame = pointer_handle_frame,
    .axis_source = pointer_handle_axis_source,
    .axis_stop = pointer_handle_axis_stop,
    .axis_discrete = pointer_handle_axis_discrete,
    .axis_value120 = pointer_handle_axis_value120,
};

//START Wayland input method
static void text_input_commit(WAYLAND_PLATFORM_STATE* state) {
    zwp_text_input_v3_send(state->text_input, ZWP_TEXT_INPUT_V3_COMMIT);
    state->text_commits++;
}

// Where the input method's window belongs. False if it is the same as before.
static b8 text_input_caret_send(WAYLAND_PLATFORM_STATE* state) {
    const PLATFORM_TEXT_INPUT* field = &state->text_field;
    const f32 scale = state->windows[text_window].scale;
    const i32 caret[4] = {(i32)(field->caret_x / scale), (i32)(field->caret_y / scale),
                          (i32)(field->caret_width / scale + 0.999f), (i32)(field->caret_height / scale + 0.999f)};
    if (memcmp(caret, state->text_caret_sent, sizeof(caret)) == 0) return false;
    memcpy(state->text_caret_sent, caret, sizeof(caret));
    zwp_text_input_v3_set_cursor_rectangle(state->text_input, caret[0], caret[1], caret[2], caret[3]);
    return true;
}

static void text_input_stop(WAYLAND_PLATFORM_STATE* state) {
    input_process_composition(0, 0, 0, 0);
    if (!state->text_input_entered || !state->text_input_enabled) return;
    state->text_input_enabled = false;
    zwp_text_input_v3_send(state->text_input, ZWP_TEXT_INPUT_V3_DISABLE);
    text_input_commit(state);
    state->text_reset_commits = state->text_commits;
}

// Starts a text field, or starts it over: that also drops what was being composed.
static void text_input_start(WAYLAND_PLATFORM_STATE* state) {
    // Enabling it again isn't enough: input methods would go on with the old word in the new field.
    text_input_stop(state);
    if (!state->text_input_entered) return;
    state->text_input_enabled = true;
    static const u32 purposes[] = {ZWP_TEXT_INPUT_V3_PURPOSE_NORMAL, ZWP_TEXT_INPUT_V3_PURPOSE_NUMBER, ZWP_TEXT_INPUT_V3_PURPOSE_PASSWORD,
                                   ZWP_TEXT_INPUT_V3_PURPOSE_EMAIL, ZWP_TEXT_INPUT_V3_PURPOSE_URL};
    u32 hints = state->text_field.is_multiline ? ZWP_TEXT_INPUT_V3_HINT_MULTILINE : 0;
    if (state->text_field.type == PLATFORM_TEXT_INPUT_TYPE_PASSWORD) hints |= ZWP_TEXT_INPUT_V3_HINT_HIDDEN_TEXT | ZWP_TEXT_INPUT_V3_HINT_SENSITIVE_DATA;
    zwp_text_input_v3_send(state->text_input, ZWP_TEXT_INPUT_V3_ENABLE);
    zwp_text_input_v3_set_content_type(state->text_input, hints, purposes[state->text_field.type]);
    state->text_caret_sent[3] = -1;
    text_input_caret_send(state);
    text_input_commit(state);
    state->text_reset_commits = state->text_commits;
}

static void text_input_pending_clear(WAYLAND_PLATFORM_STATE* state) {
    free(state->text_committed);
    free(state->text_preedit);
    state->text_committed = state->text_preedit = 0;
}

// Its text field, if it has one, gets the input method.
static void text_input_window_set(WAYLAND_PLATFORM_STATE* state, u32 window) {
    const PLATFORM_TEXT_INPUT* request = text_request_get(window);
    text_window = window;
    state->text_input_wanted = request != 0;
    if (request) state->text_field = *request;
}

static void text_input_handle_enter(void* data, struct zwp_text_input_v3* text_input, struct wl_surface* surface) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;
    const u32 window = wayland_window_find(state, surface);
    if (!platform_window_input_use(window)) return;
    text_input_window_set(state, window);
    state->text_input_entered = true;
    if (state->text_input_wanted) text_input_start(state);
}
static void text_input_handle_leave(void* data, struct zwp_text_input_v3* text_input, struct wl_surface* surface) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;
    platform_window_input_use(text_window);
    // Tidy, though some compositors ignore it after leaving.
    text_input_stop(state);
    state->text_input_entered = false;
    text_input_pending_clear(state);
}
static void text_input_handle_preedit(void* data, struct zwp_text_input_v3* text_input, const char* text, int32_t cursor_begin, int32_t cursor_end) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;
    free(state->text_preedit);
    state->text_preedit = text ? strdup(text) : 0;
    state->text_preedit_cursor[0] = cursor_begin;
    state->text_preedit_cursor[1] = cursor_end;
}
static void text_input_handle_commit(void* data, struct zwp_text_input_v3* text_input, const char* text) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;
    free(state->text_committed);
    state->text_committed = text ? strdup(text) : 0;
}
// Never comes: that needs the text around the caret, which isn't sent.
static void text_input_handle_delete(void* data, struct zwp_text_input_v3* text_input, uint32_t before_length, uint32_t after_length) {}
static void text_input_handle_done(void* data, struct zwp_text_input_v3* text_input, uint32_t serial) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;
    platform_window_input_use(text_window);
    // Accepted text, first without the composition it came from.
    if (state->text_committed) {
        input_process_composition(0, 0, 0, 0);
        platform_text_type(state->text_committed);
    }
    // One from before the text field changed must not appear in the new one.
    const b8 is_current = state->text_input_wanted && (i32)(serial - state->text_reset_commits) >= 0;
    const char* preedit = is_current && state->text_preedit ? state->text_preedit : "";
    const u32 length = (u32)strlen(preedit);
    const i32* cursor = state->text_preedit_cursor;
    input_process_composition(preedit, length, cursor[0] < 0 ? length : (u32)cursor[0], cursor[1] < 0 ? length : (u32)cursor[1]);
    text_input_pending_clear(state);
}
static const struct zwp_text_input_v3_listener text_input_listener = {
    .enter = text_input_handle_enter,
    .leave = text_input_handle_leave,
    .preedit_string = text_input_handle_preedit,
    .commit_string = text_input_handle_commit,
    .delete_surrounding_text = text_input_handle_delete,
    .done = text_input_handle_done,
};

void platform_wayland_text_input_set(const PLATFORM_TEXT_INPUT* request) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)state_ptr;
    if (!state || !state->text_input) return;
    const b8 was_wanted = state->text_input_wanted;
    const PLATFORM_TEXT_INPUT old = state->text_field;
    state->text_input_wanted = request != 0;
    if (request) state->text_field = *request;
    if (!request) {
        if (was_wanted) text_input_stop(state);
    } else if (!was_wanted || old.type != request->type || old.is_multiline != request->is_multiline) {
        text_input_start(state);
    } else if (state->text_input_entered && text_input_caret_send(state)) {
        text_input_commit(state);
    }
}

void platform_wayland_text_input_cancel(void) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)state_ptr;
    if (state && state->text_input && state->text_input_wanted) text_input_start(state);
}

// Needs the seat and the protocol, which can come in any order.
static void wayland_text_input_create(WAYLAND_PLATFORM_STATE* state) {
    if (state->text_input || !state->seat || !state->text_input_manager) return;
    state->text_input = zwp_text_input_manager_v3_get_text_input(state->text_input_manager, state->seat);
    zwp_text_input_v3_add_listener(state->text_input, &text_input_listener, state);
}
//END Wayland input method

//START Wayland touchpad pinch
static void pinch_handle_begin(void* data, struct zwp_pointer_gesture_pinch_v1* pinch, uint32_t serial, uint32_t time, struct wl_surface* surface,
                               uint32_t fingers) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;
    state->pinch_scale = 1.0f;
    state->pinch_window = wayland_window_find(state, surface);
    if (platform_window_input_use(state->pinch_window)) input_process_touchpad_pinch_began();
}
static void pinch_handle_update(void* data, struct zwp_pointer_gesture_pinch_v1* pinch, uint32_t time, wl_fixed_t dx, wl_fixed_t dy, wl_fixed_t scale,
                                wl_fixed_t rotation) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;
    if (!platform_window_input_use(state->pinch_window)) return;
    // Fingers that touch each other can give 0.
    const f32 whole = scale > 0 ? (f32)wl_fixed_to_double(scale) : state->pinch_scale;
    input_process_touchpad_pinch_moved(wayland_pixels_exact(state->pinch_window, dx), wayland_pixels_exact(state->pinch_window, dy),
                                       whole / state->pinch_scale, deg_to_rad((f32)wl_fixed_to_double(rotation)));
    state->pinch_scale = whole;
}
static void pinch_handle_end(void* data, struct zwp_pointer_gesture_pinch_v1* pinch, uint32_t serial, uint32_t time, int32_t cancelled) {
    if (platform_window_input_use(((WAYLAND_PLATFORM_STATE*)data)->pinch_window)) input_process_touchpad_pinch_ended(cancelled != 0);
}
static const struct zwp_pointer_gesture_pinch_v1_listener pinch_listener = {
    .begin = pinch_handle_begin,
    .update = pinch_handle_update,
    .end = pinch_handle_end,
};

// Needs the pointer and the protocol, which can come in any order.
static void wayland_pinch_create(WAYLAND_PLATFORM_STATE* state) {
    if (state->pinch || !state->pointer || !state->pointer_gestures) return;
    state->pinch_scale = 1.0f;
    state->pinch = zwp_pointer_gestures_v1_get_pinch_gesture(state->pointer_gestures, state->pointer);
    zwp_pointer_gesture_pinch_v1_add_listener(state->pinch, &pinch_listener, state);
}
static void wayland_pinch_destroy(WAYLAND_PLATFORM_STATE* state) {
    if (!state->pinch) return;
    zwp_pointer_gesture_pinch_v1_destroy(state->pinch);
    state->pinch = 0;
    if (platform_window_input_use(state->pinch_window)) input_process_touchpad_pinch_ended(true);
}
//END Wayland touchpad pinch

//START Wayland touch
// Only the first event of a finger says where it is. INVALID_ID if it is on none of the windows.
static u32 touch_window_use(u32 id) {
    INPUT_TOUCH touch;
    for (u32 window = 0; window < PLATFORM_WINDOWS_MAX; ++window) {
        if (!platform_window_input_use(window)) continue;
        for (u32 i = 0; input_get_touch(i, &touch); ++i) {
            if (touch.id == id) return window;
        }
    }
    return INVALID_ID;
}
static void touch_handle_down(void* data, struct wl_touch* touch, uint32_t serial, uint32_t time, struct wl_surface* surface, int32_t id, wl_fixed_t x, wl_fixed_t y) {
    ((WAYLAND_PLATFORM_STATE*)data)->last_input_serial = serial;
    const u32 window = wayland_window_find((WAYLAND_PLATFORM_STATE*)data, surface);
    ((WAYLAND_PLATFORM_STATE*)data)->press_serial = serial;
    ((WAYLAND_PLATFORM_STATE*)data)->press_window = window;
    ((WAYLAND_PLATFORM_STATE*)data)->press_is_touch = true;
    if (platform_window_input_use(window)) platform_touch_pressed((u32)id, wayland_pixels(window, x), wayland_pixels(window, y));
}
static void touch_handle_up(void* data, struct wl_touch* touch, uint32_t serial, uint32_t time, int32_t id) {
    ((WAYLAND_PLATFORM_STATE*)data)->last_input_serial = serial;
    if (touch_window_use((u32)id) != INVALID_ID) platform_touch_released((u32)id);
}
static void touch_handle_motion(void* data, struct wl_touch* touch, uint32_t time, int32_t id, wl_fixed_t x, wl_fixed_t y) {
    const u32 window = touch_window_use((u32)id);
    if (window != INVALID_ID) platform_touch_moved((u32)id, wayland_pixels(window, x), wayland_pixels(window, y));
}
static void touch_handle_frame(void* data, struct wl_touch* touch) {}
// For all fingers at once.
static void touch_handle_cancel(void* data, struct wl_touch* wl_touch) {
    INPUT_TOUCH touch;
    // From the last: releasing one moves those after it. During a replay they aren't ours.
    for (u32 window = 0; window < PLATFORM_WINDOWS_MAX; ++window) {
        if (!platform_window_input_use(window)) continue;
        for (u32 i = input_get_touch_count(); i > 0; --i) {
            if (input_get_touch(i - 1, &touch)) platform_touch_cancelled(touch.id);
        }
    }
}
static void touch_handle_shape(void* data, struct wl_touch* touch, int32_t id, wl_fixed_t major, wl_fixed_t minor) {}
static void touch_handle_orientation(void* data, struct wl_touch* touch, int32_t id, wl_fixed_t orientation) {}
static const struct wl_touch_listener touch_listener = {
    .down = touch_handle_down,
    .up = touch_handle_up,
    .motion = touch_handle_motion,
    .frame = touch_handle_frame,
    .cancel = touch_handle_cancel,
    .shape = touch_handle_shape,
    .orientation = touch_handle_orientation,
};
//END Wayland touch

//START Wayland pens
static void pen_handle_type(void* data, struct zwp_tablet_tool_v2* tool, uint32_t type) {
    tablet_tool_type(&((WAYLAND_PEN*)data)->tool, type);
}
static void pen_handle_hardware_serial(void* data, struct zwp_tablet_tool_v2* tool, uint32_t high, uint32_t low) {}
static void pen_handle_hardware_id_wacom(void* data, struct zwp_tablet_tool_v2* tool, uint32_t high, uint32_t low) {}
static void pen_handle_capability(void* data, struct zwp_tablet_tool_v2* tool, uint32_t capability) {
    if (capability == ZWP_TABLET_TOOL_V2_CAPABILITY_PRESSURE) ((WAYLAND_PEN*)data)->tool.has_pressure = true;
}
static void pen_handle_done(void* data, struct zwp_tablet_tool_v2* tool) {}
static void wayland_pen_destroy(WAYLAND_PEN* pen) {
    tablet_tool_lost(&pen->tool);
    WAYLAND_PEN** link = &pen->state->pens;
    while (*link != pen) link = &(*link)->next;
    *link = pen->next;
    zwp_tablet_tool_v2_destroy(pen->object);
    if (pen->cursor_surface) wl_surface_destroy(pen->cursor_surface);
    free(pen);
}
static void pen_handle_removed(void* data, struct zwp_tablet_tool_v2* tool) {
    wayland_pen_destroy((WAYLAND_PEN*)data);
}
static void pen_handle_proximity_in(void* data, struct zwp_tablet_tool_v2* tool, uint32_t serial, struct zwp_tablet_v2* tablet, struct wl_surface* surface) {
    WAYLAND_PEN* pen = (WAYLAND_PEN*)data;
    pen->enter_serial = serial;
    pen->tablet = tablet;
    pen->window = wayland_window_find(pen->state, surface);
    if (pen->window == INVALID_ID) return;
    pen->tool.is_near = true;
    pen->tool.is_leaving = false;
    wayland_pen_cursor_apply(pen);
}
static void pen_handle_proximity_out(void* data, struct zwp_tablet_tool_v2* tool) {
    ((WAYLAND_PEN*)data)->tool.is_leaving = true;
}
static void pen_handle_down(void* data, struct zwp_tablet_tool_v2* tool, uint32_t serial) {
    WAYLAND_PEN* pen = (WAYLAND_PEN*)data;
    pen->state->last_input_serial = serial;
    pen->tool.sample.is_down = true;
    pen->tool.is_changed = true;
}
static void pen_handle_up(void* data, struct zwp_tablet_tool_v2* tool) {
    WAYLAND_PEN* pen = (WAYLAND_PEN*)data;
    pen->tool.sample.is_down = false;
    pen->tool.is_changed = true;
}
static void pen_handle_motion(void* data, struct zwp_tablet_tool_v2* tool, wl_fixed_t x, wl_fixed_t y) {
    WAYLAND_PEN* pen = (WAYLAND_PEN*)data;
    // Not whole pixels: strokes are smoother.
    if (pen->window == INVALID_ID) return;
    pen->tool.sample.position = (Vector2){{{wayland_pixels_exact(pen->window, x), wayland_pixels_exact(pen->window, y)}}};
    pen->tool.has_position = true;
    pen->tool.is_changed = true;
}
static void pen_handle_pressure(void* data, struct zwp_tablet_tool_v2* tool, uint32_t pressure) {
    WAYLAND_PEN* pen = (WAYLAND_PEN*)data;
    pen->tool.sample.pressure = (f32)pressure / 65535.0f;
    pen->tool.is_changed = true;
}
static void pen_handle_distance(void* data, struct zwp_tablet_tool_v2* tool, uint32_t distance) {}
static void pen_handle_tilt(void* data, struct zwp_tablet_tool_v2* tool, wl_fixed_t x, wl_fixed_t y) {
    WAYLAND_PEN* pen = (WAYLAND_PEN*)data;
    pen->tool.sample.tilt = (Vector2){{{(f32)wl_fixed_to_double(x), (f32)wl_fixed_to_double(y)}}};
    pen->tool.is_changed = true;
}
static void pen_handle_rotation(void* data, struct zwp_tablet_tool_v2* tool, wl_fixed_t degrees) {}
static void pen_handle_slider(void* data, struct zwp_tablet_tool_v2* tool, int32_t position) {}
static void pen_handle_wheel(void* data, struct zwp_tablet_tool_v2* tool, wl_fixed_t degrees, int32_t clicks) {}
static void pen_handle_button(void* data, struct zwp_tablet_tool_v2* tool, uint32_t serial, uint32_t button, uint32_t state) {
    WAYLAND_PEN* pen = (WAYLAND_PEN*)data;
    pen->state->last_input_serial = serial;
    tablet_tool_button(&pen->tool, button, state != 0);
}
static void pen_handle_frame(void* data, struct zwp_tablet_tool_v2* tool, uint32_t time) {
    TABLET_TOOL* pen = &((WAYLAND_PEN*)data)->tool;
    if (pen->is_near && platform_window_input_use(((WAYLAND_PEN*)data)->window)) tablet_tool_frame(pen, platform_linux_event_time(time));
    else tablet_tool_lost(pen);  // its window has closed: forget what it did there
}
static const struct zwp_tablet_tool_v2_listener pen_listener = {
    .type = pen_handle_type,
    .hardware_serial = pen_handle_hardware_serial,
    .hardware_id_wacom = pen_handle_hardware_id_wacom,
    .capability = pen_handle_capability,
    .done = pen_handle_done,
    .removed = pen_handle_removed,
    .proximity_in = pen_handle_proximity_in,
    .proximity_out = pen_handle_proximity_out,
    .down = pen_handle_down,
    .up = pen_handle_up,
    .motion = pen_handle_motion,
    .pressure = pen_handle_pressure,
    .distance = pen_handle_distance,
    .tilt = pen_handle_tilt,
    .rotation = pen_handle_rotation,
    .slider = pen_handle_slider,
    .wheel = pen_handle_wheel,
    .button = pen_handle_button,
    .frame = pen_handle_frame,
};

static void tablet_handle_name(void* data, struct zwp_tablet_v2* tablet, const char* name) {}
static void tablet_handle_id(void* data, struct zwp_tablet_v2* tablet, uint32_t vendor, uint32_t product) {}
static void tablet_handle_path(void* data, struct zwp_tablet_v2* tablet, const char* path) {}
static void tablet_handle_done(void* data, struct zwp_tablet_v2* tablet) {}
static void tablet_handle_removed(void* data, struct zwp_tablet_v2* tablet) {
    // Compositors may keep the pens, for when it comes back.
    for (WAYLAND_PEN* pen = ((WAYLAND_PLATFORM_STATE*)data)->pens; pen; pen = pen->next) {
        if (pen->tablet != tablet) continue;
        tablet_tool_lost(&pen->tool);
        pen->tablet = 0;
    }
    zwp_tablet_v2_destroy(tablet);
}
static const struct zwp_tablet_v2_listener tablet_listener = {
    .name = tablet_handle_name,
    .id = tablet_handle_id,
    .path = tablet_handle_path,
    .done = tablet_handle_done,
    .removed = tablet_handle_removed,
};

// The buttons on the tablet itself aren't used. Their groups are only freed at the end, a few bytes each time a tablet
// is unplugged.
static void pad_handle_group(void* data, struct zwp_tablet_pad_v2* pad, void* group) {}
static void pad_handle_path(void* data, struct zwp_tablet_pad_v2* pad, const char* path) {}
static void pad_handle_buttons(void* data, struct zwp_tablet_pad_v2* pad, uint32_t count) {}
static void pad_handle_done(void* data, struct zwp_tablet_pad_v2* pad) {}
static void pad_handle_button(void* data, struct zwp_tablet_pad_v2* pad, uint32_t time, uint32_t button, uint32_t state) {}
static void pad_handle_enter(void* data, struct zwp_tablet_pad_v2* pad, uint32_t serial, struct zwp_tablet_v2* tablet, struct wl_surface* surface) {}
static void pad_handle_leave(void* data, struct zwp_tablet_pad_v2* pad, uint32_t serial, struct wl_surface* surface) {}
static void pad_handle_removed(void* data, struct zwp_tablet_pad_v2* pad) {
    zwp_tablet_pad_v2_destroy(pad);
}
static const struct zwp_tablet_pad_v2_listener pad_listener = {
    .group = pad_handle_group,
    .path = pad_handle_path,
    .buttons = pad_handle_buttons,
    .done = pad_handle_done,
    .button = pad_handle_button,
    .enter = pad_handle_enter,
    .leave = pad_handle_leave,
    .removed = pad_handle_removed,
};

static void tablet_seat_handle_tablet(void* data, struct zwp_tablet_seat_v2* seat, struct zwp_tablet_v2* tablet) {
    tablet_object_add_listener(tablet, &tablet_listener, data);
}
static void tablet_seat_handle_tool(void* data, struct zwp_tablet_seat_v2* seat, struct zwp_tablet_tool_v2* tool) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;
    WAYLAND_PEN* pen = calloc(1, sizeof(WAYLAND_PEN));
    if (!pen) return;  // without a listener its events are dropped
    pen->state = state;
    pen->object = tool;
    pen->window = INVALID_ID;
    pen->next = state->pens;
    state->pens = pen;
    tablet_object_add_listener(tool, &pen_listener, pen);
}
static void tablet_seat_handle_pad(void* data, struct zwp_tablet_seat_v2* seat, struct zwp_tablet_pad_v2* pad) {
    tablet_object_add_listener(pad, &pad_listener, data);
}
static const struct zwp_tablet_seat_v2_listener tablet_seat_listener = {
    .tablet_added = tablet_seat_handle_tablet,
    .tool_added = tablet_seat_handle_tool,
    .pad_added = tablet_seat_handle_pad,
};

// Needs the seat and the protocol, which can come in any order.
static void wayland_pens_create(WAYLAND_PLATFORM_STATE* state) {
    if (state->tablet_seat || !state->seat || !state->tablet_manager) return;
    state->tablet_seat = zwp_tablet_manager_v2_get_tablet_seat(state->tablet_manager, state->seat);
    tablet_object_add_listener(state->tablet_seat, &tablet_seat_listener, state);
}
static void wayland_pens_destroy(WAYLAND_PLATFORM_STATE* state) {
    while (state->pens) wayland_pen_destroy(state->pens);
    zwp_tablet_seat_v2_destroy(state->tablet_seat);
    zwp_tablet_manager_v2_destroy(state->tablet_manager);
    state->tablet_seat = 0;
    state->tablet_manager = 0;
}
//END Wayland pens

// Seat capability handling
static void seat_handle_capabilities(void* data, struct wl_seat* seat, uint32_t capabilities) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;

    // Handle keyboard capability
    if (capabilities & WL_SEAT_CAPABILITY_KEYBOARD) {
        if (!state->keyboard) {
            state->keyboard = wl_seat_get_keyboard(seat);
            wl_keyboard_add_listener(state->keyboard, &keyboard_listener, state);
        }
    } else if (state->keyboard) {
        wl_keyboard_destroy(state->keyboard);
        state->keyboard = NULL;
        // Unplugged: no releases will come.
        platform_window_input_use(platform_window_input_use(state->keyboard_window) ? state->keyboard_window : 0);
        input_process_focus_lost();
        state->keyboard_window = INVALID_ID;
    }

    // Handle pointer capability
    if (capabilities & WL_SEAT_CAPABILITY_POINTER) {
        if (!state->pointer) {
            state->pointer = wl_seat_get_pointer(seat);
            wl_pointer_add_listener(state->pointer, &pointer_listener, state);
            wayland_pinch_create(state);
        }
    } else if (state->pointer) {
        wayland_mouse_unlock(state);
        wayland_pinch_destroy(state);
        wl_pointer_destroy(state->pointer);
        state->pointer = NULL;
    }

    // Handle touch capability
    if (capabilities & WL_SEAT_CAPABILITY_TOUCH) {
        if (!state->touch) {
            state->touch = wl_seat_get_touch(seat);
            wl_touch_add_listener(state->touch, &touch_listener, state);
        }
    } else if (state->touch) {
        touch_handle_cancel(state, state->touch);
        wl_touch_destroy(state->touch);
        state->touch = NULL;
    }
}

// Define a proper seat listener structure with ALL required callbacks
// The seat interface typically has two events: capabilities and name
static void seat_handle_name(void *data, struct wl_seat *wl_seat, const char *name) {
    // This is just informational, you can log it if you want
    PRINT_DEBUG("Wayland seat name: %s", name);
}

static const struct wl_seat_listener seat_listener = {
    .capabilities = seat_handle_capabilities,
    .name = seat_handle_name,
};

// Registry handling
//START Wayland clipboard
// Text MIME types, best first.
static const char* wayland_text_mimes[] = {"text/plain;charset=utf-8", "UTF8_STRING", "text/plain", "TEXT", "STRING"};
#define WAYLAND_TEXT_MIME_COUNT (sizeof(wayland_text_mimes) / sizeof(wayland_text_mimes[0]))

#define WAYLAND_FILES_MIME "text/uri-list"

// Only this program, while it runs, takes what is dragged between its windows.
static const char* wayland_tab_mime(void) {
    static char mime[64];
    if (!mime[0]) snprintf(mime, sizeof(mime), "application/x-ywmaa-tab-%d", (int)getpid());
    return mime;
}

static u32 wayland_mime_rank(const char* mime) {
    for (u32 i = 0; i < WAYLAND_TEXT_MIME_COUNT; ++i) {
        if (strcmp(mime, wayland_text_mimes[i]) == 0) return i;
    }
    return WAYLAND_TEXT_MIME_COUNT;
}

static void data_offer_handle_offer(void* data, struct wl_data_offer* offer, const char* mime) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;
    if (offer != state->new_offer) return;
    if (strcmp(mime, WAYLAND_FILES_MIME) == 0) state->new_offer_has_files = true;
    if (state->tab_source && strcmp(mime, wayland_tab_mime()) == 0) state->new_offer_has_tab = true;
    u32 rank = wayland_mime_rank(mime);
    if (rank < WAYLAND_TEXT_MIME_COUNT && (!state->new_offer_mime || rank < wayland_mime_rank(state->new_offer_mime))) {
        state->new_offer_mime = wayland_text_mimes[rank];
    }
}
static void data_offer_handle_source_actions(void* data, struct wl_data_offer* offer, uint32_t actions) {}
static void data_offer_handle_action(void* data, struct wl_data_offer* offer, uint32_t action) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;
    if (offer == state->drag_offer) state->drag_action = action;
    if (offer == state->tab_offer) state->tab_action = action;
}
static const struct wl_data_offer_listener data_offer_listener = {
    .offer = data_offer_handle_offer,
    .source_actions = data_offer_handle_source_actions,
    .action = data_offer_handle_action,
};

// A new offer: its MIME types follow, then a selection (or drag) event names it.
static void data_device_handle_data_offer(void* data, struct wl_data_device* device, struct wl_data_offer* offer) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;
    state->new_offer = offer;
    state->new_offer_mime = 0;
    state->new_offer_has_files = state->new_offer_has_tab = false;
    wl_data_offer_add_listener(offer, &data_offer_listener, state);
}

// What the other program writes. Free it. 0 when there is nothing.
static char* wayland_offer_read(WAYLAND_PLATFORM_STATE* state, struct wl_data_offer* offer, const char* mime, u32* out_length) {
    *out_length = 0;
    int fds[2];
    if (pipe(fds) != 0) return 0;
    wl_data_offer_receive(offer, mime, fds[1]);
    close(fds[1]);
    WAYLAND_wl_display_flush(state->handle.display);

    // The other program writes straight into the pipe. Wait up to a second at a time for it.
    char* text = 0;
    u32 length = 0, capacity = 0;
    struct pollfd poll_fd = {fds[0], POLLIN, 0};
    while (poll(&poll_fd, 1, 1000) > 0) {
        if (length + 4096 > capacity) {
            u32 grown_capacity = capacity ? capacity * 2 : 8192;
            char* grown = realloc(text, (size_t)grown_capacity + 1);
            if (!grown) break;
            text = grown;
            capacity = grown_capacity;
        }
        ssize_t got = read(fds[0], text + length, capacity - length);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) break;  // done (or failed)
        length += (u32)got;
    }
    close(fds[0]);
    if (text) text[length] = 0;
    *out_length = length;
    return text;
}

typedef struct WAYLAND_WRITE {
    int file;
    u32 length;
    char text[];
} WAYLAND_WRITE;

static void* wayland_write_run(void* data) {
    WAYLAND_WRITE* job = data;
    // The other program may close its end before it has read everything.
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &signals, 0);
    for (u32 done = 0; done < job->length;) {
        const ssize_t written = write(job->file, job->text + done, job->length - done);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) break;
        done += (u32)written;
    }
    close(job->file);
    free(job);
    return 0;
}

// Gives another program what it asked for, and closes the file. On a thread: it may take its time to read.
static void wayland_text_write(int file, const char* text, u32 length) {
    WAYLAND_WRITE* job = text && length ? malloc(sizeof(WAYLAND_WRITE) + length) : 0;
    pthread_t thread;
    if (job) {
        job->file = file;
        job->length = length;
        memcpy(job->text, text, length);
        if (pthread_create(&thread, 0, wayland_write_run, job) == 0) {
            pthread_detach(thread);
            return;
        }
        free(job);
    }
    close(file);
}

static void wayland_drag_end(WAYLAND_PLATFORM_STATE* state) {
    if (state->drag_offer) wl_data_offer_destroy(state->drag_offer);
    state->drag_offer = 0;
    state->drag_action = 0;
}
static void wayland_drag_moved(WAYLAND_PLATFORM_STATE* state, wl_fixed_t x, wl_fixed_t y) {
    if (!state->drag_offer) return;
    if (!platform_window_input_use(state->drag_window)) return;
    state->drag_x = wayland_pixels_exact(state->drag_window, x);
    state->drag_y = wayland_pixels_exact(state->drag_window, y);
    platform_files_dragged(state->drag_x, state->drag_y);
}

//START Wayland drags between the program's windows
static void wayland_tab_offer_drop(WAYLAND_PLATFORM_STATE* state) {
    if (state->tab_offer) wl_data_offer_destroy(state->tab_offer);
    state->tab_offer = 0;
    state->tab_action = 0;
    state->tab_window = INVALID_ID;
}

static void wayland_tab_drag_moved(WAYLAND_PLATFORM_STATE* state, wl_fixed_t x, wl_fixed_t y) {
    if (!state->tab_offer || !platform_window_drag_is_active()) return;
    if (state->tab_window == INVALID_ID) platform_window_drag_moved(INVALID_ID, 0.0f, 0.0f);
    else platform_window_drag_moved(state->tab_window, wayland_pixels_exact(state->tab_window, x), wayland_pixels_exact(state->tab_window, y));
}

static void touch_handle_cancel(void* data, struct wl_touch* wl_touch);

static void wayland_tab_drag_confirm(WAYLAND_PLATFORM_STATE* state) {
    if (platform_window_drag_is_active()) return;
    i32 x = 0, y = 0;
    if (platform_window_input_use(state->press_window)) input_get_mouse_position(&x, &y);
    platform_window_drag_moved(state->press_window, (f32)x, (f32)y);
    // Nothing more comes from the finger.
    if (state->press_is_touch) touch_handle_cancel(state, state->touch);
}

static void wayland_tab_drag_end(WAYLAND_PLATFORM_STATE* state) {
    wayland_tab_offer_drop(state);
    if (state->tab_source) wl_data_source_destroy(state->tab_source);
    fractional_scale_object_destroy(state->tab_viewport);
    if (state->tab_surface) wl_surface_destroy(state->tab_surface);
    if (state->tab_buffer) wl_buffer_destroy(state->tab_buffer);
    state->tab_is_let_go = false;
    state->tab_source = 0;
    state->tab_viewport = 0;
    state->tab_surface = 0;
    state->tab_buffer = 0;
}

static u32 wayland_tab_action(const WAYLAND_PLATFORM_STATE* state) {
    return state->tab_is_out ? WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY : WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE;
}

static void tab_source_handle_target(void* data, struct wl_data_source* source, const char* mime) {}
static void tab_source_handle_send(void* data, struct wl_data_source* source, const char* mime, int32_t fd) {
    const char* text = 0;
    u32 length = 0;
    if (((WAYLAND_PLATFORM_STATE*)data)->tab_is_out) {
        if (strcmp(mime, WAYLAND_FILES_MIME) == 0) text = platform_drag_out_uris(&length);
        else if (wayland_mime_rank(mime) < WAYLAND_TEXT_MIME_COUNT) text = platform_drag_out_text(&length);
    }
    wayland_text_write(fd, text, length);  // otherwise nothing: which tab it is stays in the program
}
// Also when it was let go where nothing takes it.
static void tab_source_handle_cancelled(void* data, struct wl_data_source* source) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;
    if (platform_window_drag_is_active()) platform_window_drag_ended(state->tab_window == INVALID_ID && !state->tab_is_out);
    wayland_tab_drag_end(state);
}
static void tab_source_handle_drop_performed(void* data, struct wl_data_source* source) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;
    if (!state->tab_is_out || !platform_window_drag_is_active()) return;
    state->tab_is_let_go = true;
    state->tab_let_go_time = platform_get_absolute_time();
}
static void tab_source_handle_finished(void* data, struct wl_data_source* source) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;
    // Dropped on one of the program's windows, it has ended before.
    if (state->tab_is_out && platform_window_drag_is_active()) platform_window_drag_copied();
    wayland_tab_drag_end(state);
}
// The other program doesn't answer. The source stays, because it may only be slow.
static void wayland_tab_drag_update(WAYLAND_PLATFORM_STATE* state) {
    if (!state->tab_is_let_go || platform_get_absolute_time() - state->tab_let_go_time < DRAG_OUT_TIMEOUT) return;
    platform_window_drag_ended(true);
    state->tab_is_let_go = false;
}
static void tab_source_handle_action(void* data, struct wl_data_source* source, uint32_t action) {}
static const struct wl_data_source_listener tab_source_listener = {
    .target = tab_source_handle_target,
    .send = tab_source_handle_send,
    .cancelled = tab_source_handle_cancelled,
    .dnd_drop_performed = tab_source_handle_drop_performed,
    .dnd_finished = tab_source_handle_finished,
    .action = tab_source_handle_action,
};

static struct wl_buffer* wayland_picture_create(WAYLAND_PLATFORM_STATE* state, const PLATFORM_DRAG_PICTURE* picture) {
    const u64 size = (u64)picture->width * picture->height * sizeof(u32);
    if (!state->shm || !size || size > INT32_MAX) return 0;
    const int file = (int)syscall(SYS_memfd_create, "ywmaa-drag", 1u);
    if (file < 0) return 0;
    struct wl_buffer* buffer = 0;
    u32* pixels = ftruncate(file, (off_t)size) == 0 ? mmap(0, size, PROT_READ | PROT_WRITE, MAP_SHARED, file, 0) : MAP_FAILED;
    if (pixels != MAP_FAILED) {
        for (u64 i = 0; i < size / sizeof(u32); ++i) {
            const u8* from = picture->pixels + i * 4;
            pixels[i] = (u32)from[3] << 24 | (u32)from[0] << 16 | (u32)from[1] << 8 | from[2];
        }
        munmap(pixels, size);
        struct wl_shm_pool* pool = wl_shm_create_pool(state->shm, file, (int32_t)size);
        buffer = wl_shm_pool_create_buffer(pool, 0, (i32)picture->width, (i32)picture->height, (i32)picture->width * (i32)sizeof(u32), WL_SHM_FORMAT_ARGB8888);
        wl_shm_pool_destroy(pool);
    }
    close(file);
    return buffer;
}

static b8 wayland_drag_begin(const PLATFORM_DRAG_PICTURE* picture, b8 is_out) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)state_ptr;
    // Older compositors never say what became of it.
    if (is_out && state->data_device_manager && wl_proxy_get_version((struct wl_proxy*)state->data_device_manager) < WL_DATA_SOURCE_SET_ACTIONS_SINCE_VERSION) return false;
    if (!state->data_device || state->press_window == INVALID_ID || !state->windows[state->press_window].surface) return false;
    b8 is_pressed = (state->pointer_buttons & (1u << BUTTON_LEFT)) != 0;
    if (state->press_is_touch) {
        INPUT_STATE* before = input_state_get_current();
        is_pressed = platform_window_input_use(state->press_window) && input_get_touch_count() > 0;
        input_state_set_current(before);
    }
    if (!is_pressed) return false;
    wayland_tab_drag_end(state);  // one that the compositor refused without a word
    const WAYLAND_WINDOW* window = &state->windows[state->press_window];
    state->tab_source = wl_data_device_manager_create_data_source(state->data_device_manager);
    wl_data_source_add_listener(state->tab_source, &tab_source_listener, state);
    wl_data_source_offer(state->tab_source, wayland_tab_mime());
    state->tab_is_out = is_out;
    if (is_out) {
        u32 length;
        if (platform_drag_out_uris(&length)) wl_data_source_offer(state->tab_source, WAYLAND_FILES_MIME);
        for (u32 i = 0; platform_drag_out_text(&length) && i < WAYLAND_TEXT_MIME_COUNT; ++i) wl_data_source_offer(state->tab_source, wayland_text_mimes[i]);
    }
    if (wl_proxy_get_version((struct wl_proxy*)state->tab_source) >= WL_DATA_SOURCE_SET_ACTIONS_SINCE_VERSION) {
        wl_data_source_set_actions(state->tab_source, wayland_tab_action(state));
    }
    state->tab_buffer = picture ? wayland_picture_create(state, picture) : 0;
    if (state->tab_buffer) state->tab_surface = wl_compositor_create_surface(state->compositor);
    wl_data_device_start_drag(state->data_device, state->tab_source, window->surface, state->tab_surface, state->press_serial);
    if (state->tab_surface) {
        // Only now it is a drag's picture.
        if (state->viewporter) {
            state->tab_viewport = wp_viewporter_get_viewport(state->viewporter, state->tab_surface);
            wp_viewport_set_destination(state->tab_viewport, YMAX(1, (i32)((f32)picture->width / window->scale + 0.5f)), YMAX(1, (i32)((f32)picture->height / window->scale + 0.5f)));
        }
        wl_surface_attach(state->tab_surface, state->tab_buffer, (i32)((f32)picture->x / window->scale), (i32)((f32)picture->y / window->scale));
        wl_surface_damage(state->tab_surface, 0, 0, INT32_MAX, INT32_MAX);
        wl_surface_commit(state->tab_surface);
    }
    WAYLAND_wl_display_flush(state->handle.display);
    return true;
}

static b8 wayland_window_drag_begin(const PLATFORM_DRAG_PICTURE* picture) {
    return wayland_drag_begin(picture, false);
}

static b8 wayland_window_drag_out_begin(const PLATFORM_DRAG_PICTURE* picture) {
    return wayland_drag_begin(picture, true);
}
//END Wayland drags between the program's windows

static void data_device_handle_enter(void* data, struct wl_data_device* device, uint32_t serial, struct wl_surface* surface,
                                     wl_fixed_t x, wl_fixed_t y, struct wl_data_offer* offer) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;
    wayland_drag_end(state);
    if (!offer) return;
    if (offer == state->new_offer && state->new_offer_has_tab) {
        wayland_tab_offer_drop(state);
        state->tab_offer = offer;
        state->tab_window = wayland_window_find(state, surface);
        wl_data_offer_accept(offer, serial, wayland_tab_mime());
        if (wl_data_offer_get_version(offer) >= WL_DATA_OFFER_SET_ACTIONS_SINCE_VERSION) {
            wl_data_offer_set_actions(offer, wayland_tab_action(state), wayland_tab_action(state));
        }
        wayland_tab_drag_confirm(state);
        wayland_tab_drag_moved(state, x, y);
        return;
    }
    state->drag_window = wayland_window_find(state, surface);
    if (offer != state->new_offer || !state->new_offer_has_files || state->drag_window == INVALID_ID) {
        wl_data_offer_accept(offer, serial, NULL);
        wl_data_offer_destroy(offer);
        return;
    }
    state->drag_offer = offer;
    wl_data_offer_accept(offer, serial, WAYLAND_FILES_MIME);
    if (wl_data_offer_get_version(offer) >= WL_DATA_OFFER_SET_ACTIONS_SINCE_VERSION) {
        wl_data_offer_set_actions(offer, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
    }
    wayland_drag_moved(state, x, y);
}
static void data_device_handle_leave(void* data, struct wl_data_device* device) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;
    if (state->tab_offer) {
        wayland_tab_offer_drop(state);
        if (platform_window_drag_is_active()) platform_window_drag_moved(INVALID_ID, 0.0f, 0.0f);
        return;
    }
    wayland_drag_end(state);
    if (platform_window_input_use(state->drag_window)) platform_files_drag_ended();
    state->drag_window = INVALID_ID;
}
static void data_device_handle_motion(void* data, struct wl_data_device* device, uint32_t time, wl_fixed_t x, wl_fixed_t y) {
    wayland_tab_drag_moved((WAYLAND_PLATFORM_STATE*)data, x, y);
    wayland_drag_moved((WAYLAND_PLATFORM_STATE*)data, x, y);
}
static void data_device_handle_drop(void* data, struct wl_data_device* device) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;
    if (state->tab_offer) {
        platform_window_drag_ended(true);
        if (state->tab_action && wl_data_offer_get_version(state->tab_offer) >= WL_DATA_OFFER_FINISH_SINCE_VERSION) wl_data_offer_finish(state->tab_offer);
        wayland_tab_offer_drop(state);
        return;
    }
    if (!state->drag_offer || !platform_window_input_use(state->drag_window)) return;
    u32 length;
    char* text = wayland_offer_read(state, state->drag_offer, WAYLAND_FILES_MIME, &length);
    // Finishing a drop that wasn't agreed on is a protocol error, which would close the program.
    if (state->drag_action && wl_data_offer_get_version(state->drag_offer) >= WL_DATA_OFFER_FINISH_SINCE_VERSION) {
        wl_data_offer_finish(state->drag_offer);
    }
    wayland_drag_end(state);
    platform_files_drop_begin();
    platform_files_drop_add_uris(text, length);
    platform_files_drop_finish(state->drag_x, state->drag_y);
    free(text);
}
static void data_device_handle_selection(void* data, struct wl_data_device* device, struct wl_data_offer* offer) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;
    if (state->selection_offer && state->selection_offer != offer) wl_data_offer_destroy(state->selection_offer);
    state->selection_offer = offer;
    state->selection_mime = (offer && offer == state->new_offer) ? state->new_offer_mime : 0;
}
static const struct wl_data_device_listener data_device_listener = {
    .data_offer = data_device_handle_data_offer,
    .enter = data_device_handle_enter,
    .leave = data_device_handle_leave,
    .motion = data_device_handle_motion,
    .drop = data_device_handle_drop,
    .selection = data_device_handle_selection,
};

// Another program pastes our text: write it to the pipe it gave us.
static void data_source_handle_send(void* data, struct wl_data_source* source, const char* mime, int32_t fd) {
    wayland_text_write(fd, clipboard_own_text, clipboard_own_length);
}
static void data_source_handle_cancelled(void* data, struct wl_data_source* source) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;
    if (state->own_source == source) state->own_source = 0;
    wl_data_source_destroy(source);
}
static void data_source_handle_target(void* data, struct wl_data_source* source, const char* mime) {}
static void data_source_handle_dnd_drop_performed(void* data, struct wl_data_source* source) {}
static void data_source_handle_dnd_finished(void* data, struct wl_data_source* source) {}
static void data_source_handle_action(void* data, struct wl_data_source* source, uint32_t action) {}
static const struct wl_data_source_listener data_source_listener = {
    .target = data_source_handle_target,
    .send = data_source_handle_send,
    .cancelled = data_source_handle_cancelled,
    .dnd_drop_performed = data_source_handle_dnd_drop_performed,
    .dnd_finished = data_source_handle_dnd_finished,
    .action = data_source_handle_action,
};

void platform_wayland_clipboard_set(void) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)state_ptr;
    if (!state || !state->data_device_manager || !state->data_device) return;
    struct wl_data_source* source = wl_data_device_manager_create_data_source(state->data_device_manager);
    wl_data_source_add_listener(source, &data_source_listener, state);
    for (u32 i = 0; i < WAYLAND_TEXT_MIME_COUNT; ++i) wl_data_source_offer(source, wayland_text_mimes[i]);
    wl_data_device_set_selection(state->data_device, source, state->last_input_serial);
    state->own_source = source;  // a replaced source gets "cancelled" and destroys itself
    WAYLAND_wl_display_flush(state->handle.display);
}

void platform_wayland_clipboard_request(void) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)state_ptr;
    if (!state || state->own_source || !state->selection_offer || !state->selection_mime) {
        clipboard_deliver_own();  // ours, or no system clipboard text
        return;
    }
    u32 length;
    char* text = wayland_offer_read(state, state->selection_offer, state->selection_mime, &length);
    clipboard_deliver(text ? text : "", length);
    free(text);
}
//END Wayland clipboard

static void wayland_window_forget(WAYLAND_PLATFORM_STATE* state, u32 index) {
    if (state->pointer_window == index) state->pointer_window = INVALID_ID;
    if (state->keyboard_window == index) state->keyboard_window = INVALID_ID;
    if (state->pinch_window == index) state->pinch_window = INVALID_ID;
    if (state->press_window == index) state->press_window = INVALID_ID;
    if (state->tab_window == index) {
        wayland_tab_offer_drop(state);
        if (platform_window_drag_is_active()) platform_window_drag_moved(INVALID_ID, 0.0f, 0.0f);
    }
    for (WAYLAND_PEN* pen = state->pens; pen; pen = pen->next) {
        if (pen->window != index) continue;
        tablet_tool_lost(&pen->tool);
        pen->window = INVALID_ID;
    }
    if (state->drag_window == index) {
        wayland_drag_end(state);
        platform_files_drag_ended();
        state->drag_window = INVALID_ID;
    }
    if (text_window == index) {
        if (state->text_input) text_input_stop(state);
        text_input_pending_clear(state);
        state->text_input_entered = false;
        text_input_window_set(state, 0);
    }
}

static void registry_handle_global(void* data, struct wl_registry* registry, uint32_t id, const char* interface, uint32_t version) {
    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)data;

    if (strcmp(interface, wl_compositor_interface.name) == 0) {
        state->compositor = wl_registry_bind(registry, id, &wl_compositor_interface, 4);
    } else if (strcmp(interface, xdg_wm_base_interface.name) == 0) {
        state->xdg_wm_base = wl_registry_bind(registry, id, &xdg_wm_base_interface, 1);
        xdg_wm_base_add_listener(state->xdg_wm_base, &wm_base_listener, NULL);
    } else if (strcmp(interface, wl_seat_interface.name) == 0) {
        // 8 for finer wheels, if the compositor and libwayland both know it.
        u32 seat_version = version < 8 ? version : 8;
        if ((u32)wl_seat_interface.version < seat_version) seat_version = (u32)wl_seat_interface.version;
        state->seat = wl_registry_bind(registry, id, &wl_seat_interface, seat_version);
        wl_seat_add_listener(state->seat, &seat_listener, state);
        wayland_text_input_create(state);
        wayland_pens_create(state);
    } else if (strcmp(interface, zwp_text_input_manager_v3_interface.name) == 0) {
        state->text_input_manager = wl_registry_bind(registry, id, &zwp_text_input_manager_v3_interface, 1);
        wayland_text_input_create(state);
    } else if (strcmp(interface, wl_shm_interface.name) == 0) {
        state->shm = wl_registry_bind(registry, id, &wl_shm_interface, 1);
    } else if (strcmp(interface, zwp_pointer_constraints_v1_interface.name) == 0) {
        state->pointer_constraints = wl_registry_bind(registry, id, &zwp_pointer_constraints_v1_interface, 1);
    } else if (strcmp(interface, zwp_relative_pointer_manager_v1_interface.name) == 0) {
        state->relative_pointer_manager = wl_registry_bind(registry, id, &zwp_relative_pointer_manager_v1_interface, 1);
    } else if (strcmp(interface, zwp_pointer_gestures_v1_interface.name) == 0) {
        state->pointer_gestures = wl_registry_bind(registry, id, &zwp_pointer_gestures_v1_interface, 1);
        wayland_pinch_create(state);
    } else if (strcmp(interface, zwp_tablet_manager_v2_interface.name) == 0) {
        state->tablet_manager = wl_registry_bind(registry, id, &zwp_tablet_manager_v2_interface, 1);
        wayland_pens_create(state);
    } else if (strcmp(interface, wp_viewporter_interface.name) == 0) {
        state->viewporter = wl_registry_bind(registry, id, &wp_viewporter_interface, 1);
    } else if (strcmp(interface, wp_fractional_scale_manager_v1_interface.name) == 0) {
        state->fractional_scale_manager = wl_registry_bind(registry, id, &wp_fractional_scale_manager_v1_interface, 1);
    } else if (strcmp(interface, zxdg_decoration_manager_v1_interface.name) == 0) {
        state->decoration_manager = wl_registry_bind(registry, id, &zxdg_decoration_manager_v1_interface, 1);
    } else if (strcmp(interface, zxdg_exporter_v2_interface.name) == 0) {
        state->exporter = wl_registry_bind(registry, id, &zxdg_exporter_v2_interface, 1);
    } else if (strcmp(interface, wl_data_device_manager_interface.name) == 0) {
        state->data_device_manager = wl_registry_bind(registry, id, &wl_data_device_manager_interface, version < 3 ? version : 3);
    }
}

static void registry_handle_global_remove(void* data, struct wl_registry* registry, uint32_t name) {
    // Handle global object removal if needed
}

static const struct wl_registry_listener registry_listener = {
    .global = registry_handle_global,
    .global_remove = registry_handle_global_remove,
};

b8 platform_wayland_system_startup(
    u64* memory_requirement,
    void* state,
    const char* application_name,
    i32 x, i32 y,
    i32 width, i32 height) {


    *memory_requirement = sizeof(WAYLAND_PLATFORM_STATE);
    if (state == 0) {
        return true;
    }

    if (WAYLAND_LoadSymbols() != 1) {
        PRINT_ERROR("Failed to load Wayland symbols");
        return false;
    }
    state_ptr = state;
    WAYLAND_PLATFORM_STATE* platform_state = (WAYLAND_PLATFORM_STATE*)state;
    memset(platform_state, 0, sizeof(WAYLAND_PLATFORM_STATE));
    platform_state->pointer_window = platform_state->keyboard_window = platform_state->pinch_window = platform_state->drag_window = INVALID_ID;
    platform_state->press_window = platform_state->tab_window = INVALID_ID;

    if (xkb_loader_load(&platform_state->xkb)) {
        platform_state->xkb_context = platform_state->xkb.context_new(0);
    }
    if (!platform_state->xkb_context) {
        PRINT_WARNING("Wayland: libxkbcommon not found; keys work, but typing text doesn't.");
    }

    // Connect to Wayland display
    platform_state->handle.display = WAYLAND_wl_display_connect(NULL);
    if (!platform_state->handle.display) {
        PRINT_INFO("There is no Wayland display.");  // X11 is tried next
        return false;
    }

    // Get Wayland registry
    platform_state->registry = wl_display_get_registry(platform_state->handle.display);
    wl_registry_add_listener(platform_state->registry, &registry_listener, platform_state);

    // First roundtrip to get registry objects
    WAYLAND_wl_display_roundtrip(platform_state->handle.display);

    if (platform_state->data_device_manager && platform_state->seat) {
        platform_state->data_device = wl_data_device_manager_get_data_device(platform_state->data_device_manager, platform_state->seat);
        wl_data_device_add_listener(platform_state->data_device, &data_device_listener, platform_state);
    }

    // Check if we got the required interfaces
    if (!platform_state->compositor) {
        PRINT_ERROR("No Wayland compositor found");
        return false;
    }

    if (!platform_state->xdg_wm_base) {
        PRINT_ERROR("No XDG shell found");
        return false;
    }

    // Create cursor theme if shm is available
    if (platform_state->shm) {
        platform_state->cursor_theme = WAYLAND_wl_cursor_theme_load(NULL, 24, platform_state->shm);
        if (platform_state->cursor_theme) {
            wayland_cursors_load(platform_state);
            if (platform_state->cursors[PLATFORM_CURSOR_ARROW]) {
                platform_state->cursor_surface = wl_compositor_create_surface(platform_state->compositor);
            }
        }
    }

    // Its first size is also the smallest.
    if (!wayland_window_create(platform_state, 0, application_name, width, height, width, height)) return false;
    platform_state->handle.surface = platform_state->windows[0].surface;

    // Second roundtrip to get surface created
    WAYLAND_wl_display_roundtrip(platform_state->handle.display);

    wayland_size_send(&platform_state->windows[0]);

    PRINT_INFO("Wayland platform initialized successfully");
    return true;
}

void platform_wayland_system_shutdown(void* platform_state) {
    if (!platform_state) {
        return;
    }

    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)platform_state;

    // Clean up Wayland resources
    wayland_tab_drag_end(state);
    if (state->keyboard) {
        wl_keyboard_destroy(state->keyboard);
    }
    if (state->own_source) wl_data_source_destroy(state->own_source);
    if (state->selection_offer) wl_data_offer_destroy(state->selection_offer);
    if (state->data_device) wl_data_device_release(state->data_device);
    if (state->data_device_manager) wl_data_device_manager_destroy(state->data_device_manager);
    if (state->xkb_state) state->xkb.state_unref(state->xkb_state);
    if (state->xkb_keymap) state->xkb.keymap_unref(state->xkb_keymap);
    if (state->xkb_context) state->xkb.context_unref(state->xkb_context);
    xkb_loader_unload(&state->xkb);

    wayland_mouse_unlock(state);
    pointer_lock_object_destroy(state->pointer_constraints);
    pointer_lock_object_destroy(state->relative_pointer_manager);
    wayland_pinch_destroy(state);
    wayland_pens_destroy(state);
    text_input_object_destroy(state->text_input);
    text_input_object_destroy(state->text_input_manager);
    text_input_pending_clear(state);
    if (state->pointer_gestures) wl_proxy_destroy((struct wl_proxy*)state->pointer_gestures);

    if (state->pointer) {
        wl_pointer_destroy(state->pointer);
    }

    if (state->touch) {
        wl_touch_destroy(state->touch);
    }

    if (state->seat) {
        wl_seat_release(state->seat);
    }

    if (state->cursor_surface) {
        wl_surface_destroy(state->cursor_surface);
    }

    if (state->cursor_theme) {
        WAYLAND_wl_cursor_theme_destroy(state->cursor_theme);
    }

    wayland_window_destroy(&state->windows[0]);
    fractional_scale_object_destroy(state->fractional_scale_manager);
    decoration_object_destroy(state->decoration_manager);
    foreign_object_destroy(state->exporter);
    fractional_scale_object_destroy(state->viewporter);

    if (state->xdg_wm_base) {
        xdg_wm_base_destroy(state->xdg_wm_base);
    }

    if (state->shm) {
        wl_shm_destroy(state->shm);
    }

    if (state->compositor) {
        wl_compositor_destroy(state->compositor);
    }

    if (state->registry) {
        wl_registry_destroy(state->registry);
    }

    if (state->handle.display) {
        WAYLAND_wl_display_disconnect(state->handle.display);
    }

    PRINT_INFO("Wayland platform shutdown complete");
}

b8 platform_wayland_pump_messages(void) {
    if (!state_ptr) {
        return false;
    }

    WAYLAND_PLATFORM_STATE* state = (WAYLAND_PLATFORM_STATE*)state_ptr;

    if (!state->handle.display) {
        return false;
    }

    // Process all pending Wayland events
    while (WAYLAND_wl_display_prepare_read(state->handle.display) != 0) {
        WAYLAND_wl_display_dispatch_pending(state->handle.display);
    }

    WAYLAND_wl_display_flush(state->handle.display);

    if (WAYLAND_wl_display_read_events(state->handle.display) != 0) {
        PRINT_ERROR("Failed to read Wayland events");
        return false;
    }

    WAYLAND_wl_display_dispatch_pending(state->handle.display);

    b8 quit_flagged = false;
    for (u32 i = 0; i < PLATFORM_WINDOWS_MAX; ++i) {
        // Listeners can close windows, and open others in their place.
        WAYLAND_WINDOW* window = &state->windows[i];
        if (window->surface && window->resized && window->configured) wayland_size_send(window);
        if (!window->surface || !window->close_requested) continue;
        window->close_requested = false;
        if (platform_window_close_requested(i)) quit_flagged = true;
    }
    wayland_tab_drag_update(state);
    input_state_set_current(0);
    return !quit_flagged;
}

void platform_wayland_get_handle_info(u64 *out_size, void *memory) {

    *out_size = sizeof(WAYLAND_HANDLE_INFO);

    if (!memory) {
        return;
    }
    WAYLAND_PLATFORM_STATE* platform_state = (WAYLAND_PLATFORM_STATE*)state_ptr;

    ycopy_memory(memory, &platform_state->handle, *out_size);
}

#endif // defined(YPLATFORM_LINUX) && defined(WAYLAND_ENABLED) && !defined(YPLATFORM_ANDROID)
