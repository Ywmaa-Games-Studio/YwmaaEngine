#pragma once

#include "defines.h"

#if defined(YPLATFORM_LINUX) && !defined(YPLATFORM_ANDROID)

#include "core/logger.h"
#include "core/event.h"
#include "input/input.h"
#include "platform/platform.h"
#include "core/ythread.h"
#include "core/ymutex.h"
#include "data_structures/darray.h"
#include "core/ymemory.h"
#include "core/asserts.h"
#include "core/ystring.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include <pthread.h>
#include <signal.h>
#include <errno.h>        // For error reporting
#include <sys/sysinfo.h>  // Processor info
#include <sys/stat.h>
#include <sys/sendfile.h>

#include <fcntl.h>
#include <limits.h>
#include <unistd.h>

// X11-specific platform functions
b8 platform_x11_system_startup(
    u64* memory_requirement,
    void* state,
    const char* application_name,
    i32 x, i32 y,
    i32 width, i32 height);

void platform_x11_system_shutdown(void* platform_state);

b8 platform_x11_pump_messages(void);
void platform_x11_clipboard_set(void);
void platform_x11_clipboard_request(void);
void platform_x11_cursor_apply(u32 index);
b8 platform_x11_mouse_lock(b8 lock);
void platform_x11_text_input_set(const PLATFORM_TEXT_INPUT* request);
void platform_x11_text_input_cancel(void);

void platform_x11_get_handle_info(u64 *out_size, void *memory);

// X11-specific WebGPU surface creation
b8 platform_x11_create_webgpu_surface(void* context_ptr, void* state_ptr);

// Key translation
static E_KEYS translate_keycode(u32 x_keycode);

// Wayland-specific platform functions
b8 platform_wayland_system_startup(
    u64* memory_requirement,
    void* state,
    const char* application_name,
    i32 x, i32 y,
    i32 width, i32 height);

void platform_wayland_system_shutdown(void* platform_state);

b8 platform_wayland_pump_messages(void);
void platform_wayland_clipboard_set(void);
void platform_wayland_clipboard_request(void);
void platform_wayland_cursor_apply(void);
b8 platform_wayland_mouse_lock(b8 lock);
void platform_wayland_text_input_set(const PLATFORM_TEXT_INPUT* request);
void platform_wayland_text_input_cancel(void);


void platform_wayland_get_handle_info(u64 *out_size, void *memory);

// Key translation
E_KEYS translate_keysym(u32 key);

#endif // defined(YPLATFORM_LINUX) && !defined(YPLATFORM_ANDROID)
