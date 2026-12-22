#pragma once
// libxkbcommon, loaded at runtime (like libwayland-client), for typed text on Wayland: the
// compositor sends its keymap, and xkbcommon turns key codes plus modifiers into characters
// with the user's layout. Only the handful of functions the platform layer needs, declared by
// hand so no xkbcommon headers are needed to build. If the library is missing, keys still work
// but nothing types.

#include <dlfcn.h>

#include "defines.h"

struct xkb_context;
struct xkb_keymap;
struct xkb_state;

#define XKB_KEYMAP_FORMAT_TEXT_V1 1

typedef struct XKB_LOADER {
    void* library;
    struct xkb_context* (*context_new)(int flags);
    void (*context_unref)(struct xkb_context* context);
    struct xkb_keymap* (*keymap_new_from_string)(struct xkb_context* context, const char* string, int format, int flags);
    void (*keymap_unref)(struct xkb_keymap* keymap);
    struct xkb_state* (*state_new)(struct xkb_keymap* keymap);
    void (*state_unref)(struct xkb_state* state);
    int (*state_update_mask)(struct xkb_state* state, u32 depressed_mods, u32 latched_mods, u32 locked_mods,
                             u32 depressed_layout, u32 latched_layout, u32 locked_layout);
    u32 (*state_key_get_utf32)(struct xkb_state* state, u32 key);
} XKB_LOADER;

// Returns false (and leaves the loader empty) if the library or a function is missing.
static inline b8 xkb_loader_load(XKB_LOADER* xkb) {
    xkb->library = dlopen("libxkbcommon.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!xkb->library) xkb->library = dlopen("libxkbcommon.so", RTLD_NOW | RTLD_LOCAL);
    if (!xkb->library) return false;
    *(void**)&xkb->context_new = dlsym(xkb->library, "xkb_context_new");
    *(void**)&xkb->context_unref = dlsym(xkb->library, "xkb_context_unref");
    *(void**)&xkb->keymap_new_from_string = dlsym(xkb->library, "xkb_keymap_new_from_string");
    *(void**)&xkb->keymap_unref = dlsym(xkb->library, "xkb_keymap_unref");
    *(void**)&xkb->state_new = dlsym(xkb->library, "xkb_state_new");
    *(void**)&xkb->state_unref = dlsym(xkb->library, "xkb_state_unref");
    *(void**)&xkb->state_update_mask = dlsym(xkb->library, "xkb_state_update_mask");
    *(void**)&xkb->state_key_get_utf32 = dlsym(xkb->library, "xkb_state_key_get_utf32");
    if (!xkb->context_new || !xkb->context_unref || !xkb->keymap_new_from_string || !xkb->keymap_unref ||
        !xkb->state_new || !xkb->state_unref || !xkb->state_update_mask || !xkb->state_key_get_utf32) {
        dlclose(xkb->library);
        *xkb = (XKB_LOADER){0};
        return false;
    }
    return true;
}

static inline void xkb_loader_unload(XKB_LOADER* xkb) {
    if (xkb->library) dlclose(xkb->library);
    *xkb = (XKB_LOADER){0};
}
