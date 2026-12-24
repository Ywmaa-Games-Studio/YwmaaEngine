/**
 * @file pointer_gestures_protocol.h
 * @brief The part of Wayland's pointer-gestures protocol for touchpad pinches. Written by hand from
 * engine/thirdparty/wayland-protocols/unstable/pointer-gestures. Include after wayland_loader.h, in
 * one file only.
 */
#pragma once

#include "wayland-client.h"

struct zwp_pointer_gestures_v1;
struct zwp_pointer_gesture_pinch_v1;

// Requests and events in the protocol's order: the position is the number sent. Types are needed
// only for objects a request creates; 0 means unchecked.
static const struct wl_interface* pointer_gestures_no_types[6] = {0};

static const struct wl_message zwp_pointer_gesture_pinch_v1_requests[] = {
    {"destroy", "", pointer_gestures_no_types},
};
static const struct wl_message zwp_pointer_gesture_pinch_v1_events[] = {
    {"begin", "uuou", pointer_gestures_no_types},
    {"update", "uffff", pointer_gestures_no_types},
    {"end", "uui", pointer_gestures_no_types},
};
static const struct wl_interface zwp_pointer_gesture_pinch_v1_interface = {
    "zwp_pointer_gesture_pinch_v1", 1, 1, zwp_pointer_gesture_pinch_v1_requests, 3, zwp_pointer_gesture_pinch_v1_events,
};

static const struct wl_interface* zwp_get_pinch_gesture_types[] = {&zwp_pointer_gesture_pinch_v1_interface, 0};
static const struct wl_message zwp_pointer_gestures_v1_requests[] = {
    {"get_swipe_gesture", "no", pointer_gestures_no_types},  // not used
    {"get_pinch_gesture", "no", zwp_get_pinch_gesture_types},
};
// Version 1 can't be released, only forgotten.
static const struct wl_interface zwp_pointer_gestures_v1_interface = {
    "zwp_pointer_gestures_v1", 1, 2, zwp_pointer_gestures_v1_requests, 0, 0,
};

struct zwp_pointer_gesture_pinch_v1_listener {
    void (*begin)(void* data, struct zwp_pointer_gesture_pinch_v1* pinch, uint32_t serial, uint32_t time, struct wl_surface* surface,
                  uint32_t fingers);
    // The movement and the angle (degrees, clockwise) are since the last event, but the scale is since the beginning.
    void (*update)(void* data, struct zwp_pointer_gesture_pinch_v1* pinch, uint32_t time, wl_fixed_t dx, wl_fixed_t dy, wl_fixed_t scale,
                   wl_fixed_t rotation);
    void (*end)(void* data, struct zwp_pointer_gesture_pinch_v1* pinch, uint32_t serial, uint32_t time, int32_t cancelled);
};

static inline struct zwp_pointer_gesture_pinch_v1* zwp_pointer_gestures_v1_get_pinch_gesture(
    struct zwp_pointer_gestures_v1* gestures, struct wl_pointer* pointer) {
    struct wl_proxy* proxy = (struct wl_proxy*)gestures;
    return (struct zwp_pointer_gesture_pinch_v1*)wl_proxy_marshal_flags(
        proxy, 1, &zwp_pointer_gesture_pinch_v1_interface, wl_proxy_get_version(proxy), 0, NULL, pointer);
}

static inline void zwp_pointer_gesture_pinch_v1_add_listener(
    struct zwp_pointer_gesture_pinch_v1* pinch, const struct zwp_pointer_gesture_pinch_v1_listener* listener, void* data) {
    wl_proxy_add_listener((struct wl_proxy*)pinch, (void (**)(void))listener, data);
}

static inline void zwp_pointer_gesture_pinch_v1_destroy(struct zwp_pointer_gesture_pinch_v1* pinch) {
    struct wl_proxy* proxy = (struct wl_proxy*)pinch;
    wl_proxy_marshal_flags(proxy, 0, 0, wl_proxy_get_version(proxy), WL_MARSHAL_FLAG_DESTROY);
}
