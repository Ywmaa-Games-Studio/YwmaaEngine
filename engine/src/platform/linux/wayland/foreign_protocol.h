/**
 * @file foreign_protocol.h
 * @brief The part of the Wayland protocol xdg-foreign that gives a window a name, by which another program (the desktop's file
 * dialog) can put its own in front of it. Written by hand from the protocol (unstable v2). Include after wayland_loader.h, in
 * one file only.
 */
#pragma once

#include "wayland-client.h"

struct zxdg_exporter_v2;
struct zxdg_exported_v2;

// Requests and events in the protocol's order: the position is the number sent. 0 means unchecked.
static const struct wl_interface* foreign_no_types[1] = {0};

static const struct wl_message zxdg_exported_v2_requests[] = {{"destroy", "", foreign_no_types}};
static const struct wl_message zxdg_exported_v2_events[] = {{"handle", "s", foreign_no_types}};
static const struct wl_interface zxdg_exported_v2_interface = {
    "zxdg_exported_v2", 1, 1, zxdg_exported_v2_requests, 1, zxdg_exported_v2_events,
};

static const struct wl_interface* zxdg_export_toplevel_types[] = {&zxdg_exported_v2_interface, 0};
static const struct wl_message zxdg_exporter_v2_requests[] = {
    {"destroy", "", foreign_no_types},
    {"export_toplevel", "no", zxdg_export_toplevel_types},
};
static const struct wl_interface zxdg_exporter_v2_interface = {
    "zxdg_exporter_v2", 1, 2, zxdg_exporter_v2_requests, 0, 0,
};

struct zxdg_exported_v2_listener {
    void (*handle)(void* data, struct zxdg_exported_v2* exported, const char* handle);
};

/** @brief For both interfaces. */
static inline void foreign_object_destroy(void* object) {
    struct wl_proxy* proxy = (struct wl_proxy*)object;
    if (proxy) wl_proxy_marshal_flags(proxy, 0, 0, wl_proxy_get_version(proxy), WL_MARSHAL_FLAG_DESTROY);
}

/** @brief The surface has to have an xdg_toplevel. */
static inline struct zxdg_exported_v2* zxdg_exporter_v2_export(struct zxdg_exporter_v2* exporter, struct wl_surface* surface,
                                                               const struct zxdg_exported_v2_listener* listener, void* data) {
    struct wl_proxy* proxy = (struct wl_proxy*)exporter;
    struct wl_proxy* exported = wl_proxy_marshal_flags(proxy, 1, &zxdg_exported_v2_interface, wl_proxy_get_version(proxy), 0, NULL, surface);
    if (exported) wl_proxy_add_listener(exported, (void (**)(void))listener, data);
    return (struct zxdg_exported_v2*)exported;
}
