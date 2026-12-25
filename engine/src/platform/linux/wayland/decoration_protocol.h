/**
 * @file decoration_protocol.h
 * @brief The part of the Wayland protocol xdg-decoration that asks the compositor to draw a window's title bar. Written by
 * hand from the protocol (unstable v1). Include after wayland_loader.h, in one file only.
 */
#pragma once

#include "wayland-client.h"

struct zxdg_decoration_manager_v1;
struct zxdg_toplevel_decoration_v1;

// Requests and events in the protocol's order: the position is the number sent. 0 means unchecked.
static const struct wl_interface* decoration_no_types[1] = {0};

static const struct wl_message zxdg_toplevel_decoration_v1_requests[] = {
    {"destroy", "", decoration_no_types},
    {"set_mode", "u", decoration_no_types},
    {"unset_mode", "", decoration_no_types},  // not used
};
static const struct wl_message zxdg_toplevel_decoration_v1_events[] = {
    {"configure", "u", decoration_no_types},
};
static const struct wl_interface zxdg_toplevel_decoration_v1_interface = {
    "zxdg_toplevel_decoration_v1", 1, 3, zxdg_toplevel_decoration_v1_requests, 1, zxdg_toplevel_decoration_v1_events,
};

static const struct wl_interface* zxdg_get_toplevel_decoration_types[] = {&zxdg_toplevel_decoration_v1_interface, 0};
static const struct wl_message zxdg_decoration_manager_v1_requests[] = {
    {"destroy", "", decoration_no_types},
    {"get_toplevel_decoration", "no", zxdg_get_toplevel_decoration_types},
};
static const struct wl_interface zxdg_decoration_manager_v1_interface = {
    "zxdg_decoration_manager_v1", 1, 2, zxdg_decoration_manager_v1_requests, 0, 0,
};

struct zxdg_toplevel_decoration_v1_listener {
    /** @brief mode 1: the program draws the title bar, 2: the compositor does. */
    void (*configure)(void* data, struct zxdg_toplevel_decoration_v1* decoration, uint32_t mode);
};
static inline void zxdg_toplevel_decoration_v1_add_listener(struct zxdg_toplevel_decoration_v1* decoration,
                                                            const struct zxdg_toplevel_decoration_v1_listener* listener, void* data) {
    wl_proxy_add_listener((struct wl_proxy*)decoration, (void (**)(void))listener, data);
}

/** @brief For both interfaces. A window's must go before its xdg_toplevel. */
static inline void decoration_object_destroy(void* object) {
    struct wl_proxy* proxy = (struct wl_proxy*)object;
    if (proxy) wl_proxy_marshal_flags(proxy, 0, 0, wl_proxy_get_version(proxy), WL_MARSHAL_FLAG_DESTROY);
}

/** @brief Asks for a title bar drawn by the compositor, which may refuse. Before the window has a picture. */
static inline struct zxdg_toplevel_decoration_v1* zxdg_decoration_manager_v1_request_title_bar(
    struct zxdg_decoration_manager_v1* manager, struct xdg_toplevel* toplevel) {
    struct wl_proxy* proxy = (struct wl_proxy*)manager;
    const uint32_t version = wl_proxy_get_version(proxy);
    struct wl_proxy* decoration = wl_proxy_marshal_flags(proxy, 1, &zxdg_toplevel_decoration_v1_interface, version, 0, NULL, toplevel);
    const uint32_t server_side = 2;
    if (decoration) wl_proxy_marshal_flags(decoration, 1, 0, version, 0, server_side);
    return (struct zxdg_toplevel_decoration_v1*)decoration;
}
