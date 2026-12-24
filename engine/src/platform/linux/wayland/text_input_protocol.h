/**
 * @file text_input_protocol.h
 * @brief Wayland's text-input protocol: typing through an input method, for Chinese, Japanese and
 * others. Written by hand from engine/thirdparty/wayland-protocols/unstable/text-input. Include
 * after wayland_loader.h, in one file only.
 */
#pragma once

#include "wayland-client.h"

struct zwp_text_input_manager_v3;
struct zwp_text_input_v3;

// Requests and events in the protocol's order: the position is the number sent. Types are needed
// only for objects a request creates; 0 means unchecked.
static const struct wl_interface* text_input_no_types[4] = {0};

typedef enum ZWP_TEXT_INPUT_V3_REQUEST {
    ZWP_TEXT_INPUT_V3_DESTROY,
    ZWP_TEXT_INPUT_V3_ENABLE,
    ZWP_TEXT_INPUT_V3_DISABLE,
    ZWP_TEXT_INPUT_V3_SET_SURROUNDING_TEXT,  // not used
    ZWP_TEXT_INPUT_V3_SET_TEXT_CHANGE_CAUSE,  // not used
    ZWP_TEXT_INPUT_V3_SET_CONTENT_TYPE,
    ZWP_TEXT_INPUT_V3_SET_CURSOR_RECTANGLE,
    ZWP_TEXT_INPUT_V3_COMMIT,
    ZWP_TEXT_INPUT_V3_REQUEST_COUNT
} ZWP_TEXT_INPUT_V3_REQUEST;

static const struct wl_message zwp_text_input_v3_requests[ZWP_TEXT_INPUT_V3_REQUEST_COUNT] = {
    {"destroy", "", text_input_no_types},
    {"enable", "", text_input_no_types},
    {"disable", "", text_input_no_types},
    {"set_surrounding_text", "sii", text_input_no_types},
    {"set_text_change_cause", "u", text_input_no_types},
    {"set_content_type", "uu", text_input_no_types},
    {"set_cursor_rectangle", "iiii", text_input_no_types},
    {"commit", "", text_input_no_types},
};
static const struct wl_message zwp_text_input_v3_events[] = {
    {"enter", "o", text_input_no_types},
    {"leave", "o", text_input_no_types},
    {"preedit_string", "?sii", text_input_no_types},
    {"commit_string", "?s", text_input_no_types},
    {"delete_surrounding_text", "uu", text_input_no_types},
    {"done", "u", text_input_no_types},
};
static const struct wl_interface zwp_text_input_v3_interface = {
    "zwp_text_input_v3", 1, ZWP_TEXT_INPUT_V3_REQUEST_COUNT, zwp_text_input_v3_requests, 6, zwp_text_input_v3_events,
};

static const struct wl_interface* zwp_get_text_input_types[] = {&zwp_text_input_v3_interface, 0};
static const struct wl_message zwp_text_input_manager_v3_requests[] = {
    {"destroy", "", text_input_no_types},
    {"get_text_input", "no", zwp_get_text_input_types},
};
static const struct wl_interface zwp_text_input_manager_v3_interface = {
    "zwp_text_input_manager_v3", 1, 2, zwp_text_input_manager_v3_requests, 0, 0,
};

struct zwp_text_input_v3_listener {
    void (*enter)(void* data, struct zwp_text_input_v3* text_input, struct wl_surface* surface);
    void (*leave)(void* data, struct zwp_text_input_v3* text_input, struct wl_surface* surface);
    // These three only count once done comes. Positions are in bytes, -1 for both hides the cursor.
    void (*preedit_string)(void* data, struct zwp_text_input_v3* text_input, const char* text, int32_t cursor_begin, int32_t cursor_end);
    void (*commit_string)(void* data, struct zwp_text_input_v3* text_input, const char* text);
    void (*delete_surrounding_text)(void* data, struct zwp_text_input_v3* text_input, uint32_t before_length, uint32_t after_length);
    // The serial is how many commit requests the compositor had seen.
    void (*done)(void* data, struct zwp_text_input_v3* text_input, uint32_t serial);
};

#define ZWP_TEXT_INPUT_V3_HINT_HIDDEN_TEXT 0x40
#define ZWP_TEXT_INPUT_V3_HINT_SENSITIVE_DATA 0x80
#define ZWP_TEXT_INPUT_V3_HINT_MULTILINE 0x200
#define ZWP_TEXT_INPUT_V3_PURPOSE_NORMAL 0
#define ZWP_TEXT_INPUT_V3_PURPOSE_NUMBER 3
#define ZWP_TEXT_INPUT_V3_PURPOSE_URL 5
#define ZWP_TEXT_INPUT_V3_PURPOSE_EMAIL 6
#define ZWP_TEXT_INPUT_V3_PURPOSE_PASSWORD 8

/** @brief Both interfaces here have "destroy" as their first request. */
static inline void text_input_object_destroy(void* object) {
    struct wl_proxy* proxy = (struct wl_proxy*)object;
    if (proxy) wl_proxy_marshal_flags(proxy, 0, 0, wl_proxy_get_version(proxy), WL_MARSHAL_FLAG_DESTROY);
}

static inline struct zwp_text_input_v3* zwp_text_input_manager_v3_get_text_input(struct zwp_text_input_manager_v3* manager, struct wl_seat* seat) {
    struct wl_proxy* proxy = (struct wl_proxy*)manager;
    return (struct zwp_text_input_v3*)wl_proxy_marshal_flags(proxy, 1, &zwp_text_input_v3_interface, wl_proxy_get_version(proxy), 0, NULL, seat);
}

static inline void zwp_text_input_v3_add_listener(struct zwp_text_input_v3* text_input, const struct zwp_text_input_v3_listener* listener, void* data) {
    wl_proxy_add_listener((struct wl_proxy*)text_input, (void (**)(void))listener, data);
}

/** @brief Enable, disable or commit: the requests without arguments. */
static inline void zwp_text_input_v3_send(struct zwp_text_input_v3* text_input, ZWP_TEXT_INPUT_V3_REQUEST request) {
    struct wl_proxy* proxy = (struct wl_proxy*)text_input;
    wl_proxy_marshal_flags(proxy, request, NULL, wl_proxy_get_version(proxy), 0);
}

static inline void zwp_text_input_v3_set_content_type(struct zwp_text_input_v3* text_input, uint32_t hint, uint32_t purpose) {
    struct wl_proxy* proxy = (struct wl_proxy*)text_input;
    wl_proxy_marshal_flags(proxy, ZWP_TEXT_INPUT_V3_SET_CONTENT_TYPE, NULL, wl_proxy_get_version(proxy), 0, hint, purpose);
}

static inline void zwp_text_input_v3_set_cursor_rectangle(struct zwp_text_input_v3* text_input, int32_t x, int32_t y, int32_t width, int32_t height) {
    struct wl_proxy* proxy = (struct wl_proxy*)text_input;
    wl_proxy_marshal_flags(proxy, ZWP_TEXT_INPUT_V3_SET_CURSOR_RECTANGLE, NULL, wl_proxy_get_version(proxy), 0, x, y, width, height);
}
