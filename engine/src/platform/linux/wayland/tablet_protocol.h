/**
 * @file tablet_protocol.h
 * @brief Wayland's tablet protocol: pens with pressure and tilt. Written by hand from
 * engine/thirdparty/wayland-protocols/unstable/tablet, version 2 of the protocol. Include after
 * wayland_loader.h, in one file only.
 */
#pragma once

#include "wayland-client.h"

struct zwp_tablet_manager_v2;
struct zwp_tablet_seat_v2;
struct zwp_tablet_tool_v2;  // a pen; its eraser is another one
struct zwp_tablet_v2;
struct zwp_tablet_pad_v2;  // the buttons on the tablet itself

// Requests and events in the protocol's order: the position is the number sent. Types are needed
// only for objects a message creates; 0 means unchecked.
static const struct wl_interface* tablet_no_types[3] = {0};

static const struct wl_message zwp_tablet_tool_v2_requests[] = {
    {"set_cursor", "u?oii", (const struct wl_interface*[4]){0}},
    {"destroy", "", tablet_no_types},
};
static const struct wl_message zwp_tablet_tool_v2_events[] = {
    {"type", "u", tablet_no_types},
    {"hardware_serial", "uu", tablet_no_types},
    {"hardware_id_wacom", "uu", tablet_no_types},
    {"capability", "u", tablet_no_types},
    {"done", "", tablet_no_types},
    {"removed", "", tablet_no_types},
    {"proximity_in", "uoo", tablet_no_types},
    {"proximity_out", "", tablet_no_types},
    {"down", "u", tablet_no_types},
    {"up", "", tablet_no_types},
    {"motion", "ff", tablet_no_types},
    {"pressure", "u", tablet_no_types},
    {"distance", "u", tablet_no_types},
    {"tilt", "ff", tablet_no_types},
    {"rotation", "f", tablet_no_types},
    {"slider", "i", tablet_no_types},
    {"wheel", "fi", tablet_no_types},
    {"button", "uuu", tablet_no_types},
    {"frame", "u", tablet_no_types},
};
static const struct wl_interface zwp_tablet_tool_v2_interface = {
    "zwp_tablet_tool_v2", 1, 2, zwp_tablet_tool_v2_requests, 19, zwp_tablet_tool_v2_events,
};

static const struct wl_message zwp_tablet_v2_requests[] = {
    {"destroy", "", tablet_no_types},
};
static const struct wl_message zwp_tablet_v2_events[] = {
    {"name", "s", tablet_no_types},
    {"id", "uu", tablet_no_types},
    {"path", "s", tablet_no_types},
    {"done", "", tablet_no_types},
    {"removed", "", tablet_no_types},
};
static const struct wl_interface zwp_tablet_v2_interface = {
    "zwp_tablet_v2", 1, 1, zwp_tablet_v2_requests, 5, zwp_tablet_v2_events,
};

// Pads aren't used, but the compositor creates them and their parts by itself. libwayland has to know all of these, or
// the numbers of later objects don't fit and it ends the connection.
static const struct wl_message zwp_tablet_pad_ring_v2_requests[] = {
    {"set_feedback", "su", tablet_no_types},
    {"destroy", "", tablet_no_types},
};
static const struct wl_message zwp_tablet_pad_ring_v2_events[] = {
    {"source", "u", tablet_no_types},
    {"angle", "f", tablet_no_types},
    {"stop", "", tablet_no_types},
    {"frame", "u", tablet_no_types},
};
static const struct wl_interface zwp_tablet_pad_ring_v2_interface = {
    "zwp_tablet_pad_ring_v2", 1, 2, zwp_tablet_pad_ring_v2_requests, 4, zwp_tablet_pad_ring_v2_events,
};

static const struct wl_message zwp_tablet_pad_strip_v2_events[] = {
    {"source", "u", tablet_no_types},
    {"position", "u", tablet_no_types},
    {"stop", "", tablet_no_types},
    {"frame", "u", tablet_no_types},
};
static const struct wl_interface zwp_tablet_pad_strip_v2_interface = {
    "zwp_tablet_pad_strip_v2", 1, 2, zwp_tablet_pad_ring_v2_requests /* the same */, 4, zwp_tablet_pad_strip_v2_events,
};

static const struct wl_interface* zwp_tablet_pad_ring_types[] = {&zwp_tablet_pad_ring_v2_interface};
static const struct wl_interface* zwp_tablet_pad_strip_types[] = {&zwp_tablet_pad_strip_v2_interface};
static const struct wl_message zwp_tablet_pad_group_v2_requests[] = {
    {"destroy", "", tablet_no_types},
};
static const struct wl_message zwp_tablet_pad_group_v2_events[] = {
    {"buttons", "a", tablet_no_types},
    {"ring", "n", zwp_tablet_pad_ring_types},
    {"strip", "n", zwp_tablet_pad_strip_types},
    {"modes", "u", tablet_no_types},
    {"done", "", tablet_no_types},
    {"mode_switch", "uuu", tablet_no_types},
};
static const struct wl_interface zwp_tablet_pad_group_v2_interface = {
    "zwp_tablet_pad_group_v2", 1, 1, zwp_tablet_pad_group_v2_requests, 6, zwp_tablet_pad_group_v2_events,
};

static const struct wl_interface* zwp_tablet_pad_group_types[] = {&zwp_tablet_pad_group_v2_interface};
static const struct wl_message zwp_tablet_pad_v2_requests[] = {
    {"set_feedback", "usu", tablet_no_types},
    {"destroy", "", tablet_no_types},
};
static const struct wl_message zwp_tablet_pad_v2_events[] = {
    {"group", "n", zwp_tablet_pad_group_types},
    {"path", "s", tablet_no_types},
    {"buttons", "u", tablet_no_types},
    {"done", "", tablet_no_types},
    {"button", "uuu", tablet_no_types},
    {"enter", "uoo", tablet_no_types},
    {"leave", "uo", tablet_no_types},
    {"removed", "", tablet_no_types},
};
static const struct wl_interface zwp_tablet_pad_v2_interface = {
    "zwp_tablet_pad_v2", 1, 2, zwp_tablet_pad_v2_requests, 8, zwp_tablet_pad_v2_events,
};

static const struct wl_interface* zwp_tablet_added_types[] = {&zwp_tablet_v2_interface};
static const struct wl_interface* zwp_tablet_tool_added_types[] = {&zwp_tablet_tool_v2_interface};
static const struct wl_interface* zwp_tablet_pad_added_types[] = {&zwp_tablet_pad_v2_interface};
static const struct wl_message zwp_tablet_seat_v2_requests[] = {
    {"destroy", "", tablet_no_types},
};
static const struct wl_message zwp_tablet_seat_v2_events[] = {
    {"tablet_added", "n", zwp_tablet_added_types},
    {"tool_added", "n", zwp_tablet_tool_added_types},
    {"pad_added", "n", zwp_tablet_pad_added_types},
};
static const struct wl_interface zwp_tablet_seat_v2_interface = {
    "zwp_tablet_seat_v2", 1, 1, zwp_tablet_seat_v2_requests, 3, zwp_tablet_seat_v2_events,
};

static const struct wl_interface* zwp_get_tablet_seat_types[] = {&zwp_tablet_seat_v2_interface, 0};
static const struct wl_message zwp_tablet_manager_v2_requests[] = {
    {"get_tablet_seat", "no", zwp_get_tablet_seat_types},
    {"destroy", "", tablet_no_types},
};
static const struct wl_interface zwp_tablet_manager_v2_interface = {
    "zwp_tablet_manager_v2", 1, 2, zwp_tablet_manager_v2_requests, 0, 0,
};

struct zwp_tablet_seat_v2_listener {
    void (*tablet_added)(void* data, struct zwp_tablet_seat_v2* seat, struct zwp_tablet_v2* tablet);
    void (*tool_added)(void* data, struct zwp_tablet_seat_v2* seat, struct zwp_tablet_tool_v2* tool);
    void (*pad_added)(void* data, struct zwp_tablet_seat_v2* seat, struct zwp_tablet_pad_v2* pad);
};

struct zwp_tablet_v2_listener {
    void (*name)(void* data, struct zwp_tablet_v2* tablet, const char* name);
    void (*id)(void* data, struct zwp_tablet_v2* tablet, uint32_t vendor, uint32_t product);
    void (*path)(void* data, struct zwp_tablet_v2* tablet, const char* path);
    void (*done)(void* data, struct zwp_tablet_v2* tablet);
    void (*removed)(void* data, struct zwp_tablet_v2* tablet);
};

struct zwp_tablet_pad_v2_listener {
    void (*group)(void* data, struct zwp_tablet_pad_v2* pad, void* group);
    void (*path)(void* data, struct zwp_tablet_pad_v2* pad, const char* path);
    void (*buttons)(void* data, struct zwp_tablet_pad_v2* pad, uint32_t count);
    void (*done)(void* data, struct zwp_tablet_pad_v2* pad);
    void (*button)(void* data, struct zwp_tablet_pad_v2* pad, uint32_t time, uint32_t button, uint32_t state);
    void (*enter)(void* data, struct zwp_tablet_pad_v2* pad, uint32_t serial, struct zwp_tablet_v2* tablet, struct wl_surface* surface);
    void (*leave)(void* data, struct zwp_tablet_pad_v2* pad, uint32_t serial, struct wl_surface* surface);
    void (*removed)(void* data, struct zwp_tablet_pad_v2* pad);
};

#define ZWP_TABLET_TOOL_V2_CAPABILITY_PRESSURE 2

struct zwp_tablet_tool_v2_listener {
    // What kind of pen it is, once after it was added.
    void (*type)(void* data, struct zwp_tablet_tool_v2* tool, uint32_t type);
    void (*hardware_serial)(void* data, struct zwp_tablet_tool_v2* tool, uint32_t high, uint32_t low);
    void (*hardware_id_wacom)(void* data, struct zwp_tablet_tool_v2* tool, uint32_t high, uint32_t low);
    void (*capability)(void* data, struct zwp_tablet_tool_v2* tool, uint32_t capability);
    void (*done)(void* data, struct zwp_tablet_tool_v2* tool);
    void (*removed)(void* data, struct zwp_tablet_tool_v2* tool);
    // All of these belong together until frame comes.
    void (*proximity_in)(void* data, struct zwp_tablet_tool_v2* tool, uint32_t serial, struct zwp_tablet_v2* tablet, struct wl_surface* surface);
    void (*proximity_out)(void* data, struct zwp_tablet_tool_v2* tool);
    void (*down)(void* data, struct zwp_tablet_tool_v2* tool, uint32_t serial);
    void (*up)(void* data, struct zwp_tablet_tool_v2* tool);
    void (*motion)(void* data, struct zwp_tablet_tool_v2* tool, wl_fixed_t x, wl_fixed_t y);
    void (*pressure)(void* data, struct zwp_tablet_tool_v2* tool, uint32_t pressure);  // up to 65535
    void (*distance)(void* data, struct zwp_tablet_tool_v2* tool, uint32_t distance);
    void (*tilt)(void* data, struct zwp_tablet_tool_v2* tool, wl_fixed_t x, wl_fixed_t y);  // degrees
    void (*rotation)(void* data, struct zwp_tablet_tool_v2* tool, wl_fixed_t degrees);
    void (*slider)(void* data, struct zwp_tablet_tool_v2* tool, int32_t position);
    void (*wheel)(void* data, struct zwp_tablet_tool_v2* tool, wl_fixed_t degrees, int32_t clicks);
    void (*button)(void* data, struct zwp_tablet_tool_v2* tool, uint32_t serial, uint32_t button, uint32_t state);
    void (*frame)(void* data, struct zwp_tablet_tool_v2* tool, uint32_t time);
};

static inline void tablet_object_destroy(void* object, uint32_t request) {
    struct wl_proxy* proxy = (struct wl_proxy*)object;
    if (proxy) wl_proxy_marshal_flags(proxy, request, 0, wl_proxy_get_version(proxy), WL_MARSHAL_FLAG_DESTROY);
}
static inline void zwp_tablet_manager_v2_destroy(struct zwp_tablet_manager_v2* manager) { tablet_object_destroy(manager, 1); }
static inline void zwp_tablet_seat_v2_destroy(struct zwp_tablet_seat_v2* seat) { tablet_object_destroy(seat, 0); }
static inline void zwp_tablet_tool_v2_destroy(struct zwp_tablet_tool_v2* tool) { tablet_object_destroy(tool, 1); }
static inline void zwp_tablet_v2_destroy(struct zwp_tablet_v2* tablet) { tablet_object_destroy(tablet, 0); }
static inline void zwp_tablet_pad_v2_destroy(struct zwp_tablet_pad_v2* pad) { tablet_object_destroy(pad, 1); }

static inline struct zwp_tablet_seat_v2* zwp_tablet_manager_v2_get_tablet_seat(struct zwp_tablet_manager_v2* manager, struct wl_seat* seat) {
    struct wl_proxy* proxy = (struct wl_proxy*)manager;
    return (struct zwp_tablet_seat_v2*)wl_proxy_marshal_flags(proxy, 0, &zwp_tablet_seat_v2_interface, wl_proxy_get_version(proxy), 0, NULL, seat);
}

/** @param listener The listener struct of the object's own interface. */
static inline void tablet_object_add_listener(void* object, const void* listener, void* data) {
    wl_proxy_add_listener((struct wl_proxy*)object, (void (**)(void))listener, data);
}

/** @param surface Used for this pen only, as the protocol asks. 0 hides the cursor. */
static inline void zwp_tablet_tool_v2_set_cursor(struct zwp_tablet_tool_v2* tool, uint32_t serial, struct wl_surface* surface, int32_t hotspot_x, int32_t hotspot_y) {
    struct wl_proxy* proxy = (struct wl_proxy*)tool;
    wl_proxy_marshal_flags(proxy, 0, NULL, wl_proxy_get_version(proxy), 0, serial, surface, hotspot_x, hotspot_y);
}
