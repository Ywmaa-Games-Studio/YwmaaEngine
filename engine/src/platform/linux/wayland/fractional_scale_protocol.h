/**
 * @file fractional_scale_protocol.h
 * @brief The parts of two Wayland protocols that drawing at the screen's own resolution needs:
 * fractional-scale (tells the scale) and viewporter (says how big the surface is, whatever the size
 * of its images). Written by hand from engine/thirdparty/wayland-protocols. Include after
 * wayland_loader.h, in one file only.
 */
#pragma once

#include "wayland-client.h"

struct wp_viewporter;
struct wp_viewport;
struct wp_fractional_scale_manager_v1;
struct wp_fractional_scale_v1;

// Requests and events in the protocol's order: the position is the number sent. Types are needed
// only for objects a request creates; 0 means unchecked.
static const struct wl_interface* fractional_scale_no_types[4] = {0};

static const struct wl_message wp_viewport_requests[] = {
    {"destroy", "", fractional_scale_no_types},
    {"set_source", "ffff", fractional_scale_no_types},  // not used
    {"set_destination", "ii", fractional_scale_no_types},
};
static const struct wl_interface wp_viewport_interface = {
    "wp_viewport", 1, 3, wp_viewport_requests, 0, 0,
};

static const struct wl_interface* wp_get_viewport_types[] = {&wp_viewport_interface, 0};
static const struct wl_message wp_viewporter_requests[] = {
    {"destroy", "", fractional_scale_no_types},
    {"get_viewport", "no", wp_get_viewport_types},
};
static const struct wl_interface wp_viewporter_interface = {
    "wp_viewporter", 1, 2, wp_viewporter_requests, 0, 0,
};

static const struct wl_message wp_fractional_scale_v1_requests[] = {
    {"destroy", "", fractional_scale_no_types},
};
static const struct wl_message wp_fractional_scale_v1_events[] = {
    {"preferred_scale", "u", fractional_scale_no_types},
};
static const struct wl_interface wp_fractional_scale_v1_interface = {
    "wp_fractional_scale_v1", 1, 1, wp_fractional_scale_v1_requests, 1, wp_fractional_scale_v1_events,
};

static const struct wl_interface* wp_get_fractional_scale_types[] = {&wp_fractional_scale_v1_interface, 0};
static const struct wl_message wp_fractional_scale_manager_v1_requests[] = {
    {"destroy", "", fractional_scale_no_types},
    {"get_fractional_scale", "no", wp_get_fractional_scale_types},
};
static const struct wl_interface wp_fractional_scale_manager_v1_interface = {
    "wp_fractional_scale_manager_v1", 1, 2, wp_fractional_scale_manager_v1_requests, 0, 0,
};

struct wp_fractional_scale_v1_listener {
    // In 120ths: 180 is 1.5.
    void (*preferred_scale)(void* data, struct wp_fractional_scale_v1* fractional_scale, uint32_t scale);
};

/** @brief Every interface here has "destroy" as its first request. */
static inline void fractional_scale_object_destroy(void* object) {
    struct wl_proxy* proxy = (struct wl_proxy*)object;
    if (proxy) wl_proxy_marshal_flags(proxy, 0, 0, wl_proxy_get_version(proxy), WL_MARSHAL_FLAG_DESTROY);
}

static inline struct wp_viewport* wp_viewporter_get_viewport(struct wp_viewporter* viewporter, struct wl_surface* surface) {
    struct wl_proxy* proxy = (struct wl_proxy*)viewporter;
    return (struct wp_viewport*)wl_proxy_marshal_flags(proxy, 1, &wp_viewport_interface, wl_proxy_get_version(proxy), 0, NULL, surface);
}

/** @brief The surface's size, from its next commit on. */
static inline void wp_viewport_set_destination(struct wp_viewport* viewport, int32_t width, int32_t height) {
    struct wl_proxy* proxy = (struct wl_proxy*)viewport;
    wl_proxy_marshal_flags(proxy, 2, 0, wl_proxy_get_version(proxy), 0, width, height);
}

static inline struct wp_fractional_scale_v1* wp_fractional_scale_manager_v1_get_fractional_scale(
    struct wp_fractional_scale_manager_v1* manager, struct wl_surface* surface) {
    struct wl_proxy* proxy = (struct wl_proxy*)manager;
    return (struct wp_fractional_scale_v1*)wl_proxy_marshal_flags(
        proxy, 1, &wp_fractional_scale_v1_interface, wl_proxy_get_version(proxy), 0, NULL, surface);
}

static inline void wp_fractional_scale_v1_add_listener(
    struct wp_fractional_scale_v1* fractional_scale, const struct wp_fractional_scale_v1_listener* listener, void* data) {
    wl_proxy_add_listener((struct wl_proxy*)fractional_scale, (void (**)(void))listener, data);
}
