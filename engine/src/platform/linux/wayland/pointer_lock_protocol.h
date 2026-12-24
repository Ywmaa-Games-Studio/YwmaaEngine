/**
 * @file pointer_lock_protocol.h
 * @brief The parts of two Wayland protocols that locking the mouse needs: pointer-constraints
 * (keeps the pointer in place) and relative-pointer (its movement meanwhile). Written by hand from
 * engine/thirdparty/wayland-protocols/unstable. Include after wayland_loader.h, in one file only.
 */
#pragma once

#include "wayland-client.h"

struct zwp_pointer_constraints_v1;
struct zwp_locked_pointer_v1;
struct zwp_relative_pointer_manager_v1;
struct zwp_relative_pointer_v1;

// Requests and events in the protocol's order: the position is the number sent. Types are needed
// only for objects a request creates; 0 means unchecked.
static const struct wl_interface* pointer_lock_no_types[6] = {0};

static const struct wl_message zwp_locked_pointer_v1_requests[] = {
    {"destroy", "", pointer_lock_no_types},
    {"set_cursor_position_hint", "ff", pointer_lock_no_types},
    {"set_region", "?o", pointer_lock_no_types},
};
static const struct wl_message zwp_locked_pointer_v1_events[] = {
    {"locked", "", pointer_lock_no_types},
    {"unlocked", "", pointer_lock_no_types},
};
static const struct wl_interface zwp_locked_pointer_v1_interface = {
    "zwp_locked_pointer_v1", 1, 3, zwp_locked_pointer_v1_requests, 2, zwp_locked_pointer_v1_events,
};

static const struct wl_interface* zwp_lock_pointer_types[] = {&zwp_locked_pointer_v1_interface, 0, 0, 0, 0};
static const struct wl_message zwp_pointer_constraints_v1_requests[] = {
    {"destroy", "", pointer_lock_no_types},
    {"lock_pointer", "noo?ou", zwp_lock_pointer_types},
    {"confine_pointer", "noo?ou", pointer_lock_no_types},  // not used
};
static const struct wl_interface zwp_pointer_constraints_v1_interface = {
    "zwp_pointer_constraints_v1", 1, 3, zwp_pointer_constraints_v1_requests, 0, 0,
};

static const struct wl_message zwp_relative_pointer_v1_requests[] = {
    {"destroy", "", pointer_lock_no_types},
};
static const struct wl_message zwp_relative_pointer_v1_events[] = {
    {"relative_motion", "uuffff", pointer_lock_no_types},
};
static const struct wl_interface zwp_relative_pointer_v1_interface = {
    "zwp_relative_pointer_v1", 1, 1, zwp_relative_pointer_v1_requests, 1, zwp_relative_pointer_v1_events,
};

static const struct wl_interface* zwp_get_relative_pointer_types[] = {&zwp_relative_pointer_v1_interface, 0};
static const struct wl_message zwp_relative_pointer_manager_v1_requests[] = {
    {"destroy", "", pointer_lock_no_types},
    {"get_relative_pointer", "no", zwp_get_relative_pointer_types},
};
static const struct wl_interface zwp_relative_pointer_manager_v1_interface = {
    "zwp_relative_pointer_manager_v1", 1, 2, zwp_relative_pointer_manager_v1_requests, 0, 0,
};

struct zwp_locked_pointer_v1_listener {
    void (*locked)(void* data, struct zwp_locked_pointer_v1* locked_pointer);
    void (*unlocked)(void* data, struct zwp_locked_pointer_v1* locked_pointer);
};
struct zwp_relative_pointer_v1_listener {
    // dx and dy have the system's pointer acceleration.
    void (*relative_motion)(void* data, struct zwp_relative_pointer_v1* relative_pointer, uint32_t utime_hi, uint32_t utime_lo,
                            wl_fixed_t dx, wl_fixed_t dy, wl_fixed_t dx_unaccel, wl_fixed_t dy_unaccel);
};

#define ZWP_POINTER_CONSTRAINTS_V1_LIFETIME_PERSISTENT 2

/** @brief Every interface here has "destroy" as its first request. */
static inline void pointer_lock_object_destroy(void* object) {
    struct wl_proxy* proxy = (struct wl_proxy*)object;
    if (proxy) wl_proxy_marshal_flags(proxy, 0, 0, wl_proxy_get_version(proxy), WL_MARSHAL_FLAG_DESTROY);
}

static inline struct zwp_locked_pointer_v1* zwp_pointer_constraints_v1_lock_pointer(
    struct zwp_pointer_constraints_v1* constraints, struct wl_surface* surface, struct wl_pointer* pointer) {
    struct wl_proxy* proxy = (struct wl_proxy*)constraints;
    // In order: the new object, the surface, the pointer, the region (all of the surface), the lifetime.
    return (struct zwp_locked_pointer_v1*)wl_proxy_marshal_flags(
        proxy, 1, &zwp_locked_pointer_v1_interface, wl_proxy_get_version(proxy), 0,
        NULL, surface, pointer, NULL, (uint32_t)ZWP_POINTER_CONSTRAINTS_V1_LIFETIME_PERSISTENT);
}

static inline struct zwp_relative_pointer_v1* zwp_relative_pointer_manager_v1_get_relative_pointer(
    struct zwp_relative_pointer_manager_v1* manager, struct wl_pointer* pointer) {
    struct wl_proxy* proxy = (struct wl_proxy*)manager;
    return (struct zwp_relative_pointer_v1*)wl_proxy_marshal_flags(
        proxy, 1, &zwp_relative_pointer_v1_interface, wl_proxy_get_version(proxy), 0, NULL, pointer);
}

static inline void zwp_locked_pointer_v1_add_listener(
    struct zwp_locked_pointer_v1* locked_pointer, const struct zwp_locked_pointer_v1_listener* listener, void* data) {
    wl_proxy_add_listener((struct wl_proxy*)locked_pointer, (void (**)(void))listener, data);
}

static inline void zwp_relative_pointer_v1_add_listener(
    struct zwp_relative_pointer_v1* relative_pointer, const struct zwp_relative_pointer_v1_listener* listener, void* data) {
    wl_proxy_add_listener((struct wl_proxy*)relative_pointer, (void (**)(void))listener, data);
}
