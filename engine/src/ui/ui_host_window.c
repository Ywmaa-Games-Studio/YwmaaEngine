#include "ui_host_window.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"

UI_HOST_WINDOW* ui_host_window_find(u64 key) {
    UI_HOST* host = ui_host_get_current();
    for (u32 i = 0; host && i < host->window_count; ++i) {
        if (host->windows[i]->key == key) return host->windows[i];
    }
    return 0;
}

static u32 wants(const UI_HOST_WINDOW* window) {
    // The plugins' functions take their UI_PLUGIN without const.
    UI_PLUGIN* plugin = (UI_PLUGIN*)&window->entry.plugin;
    return plugin->wants(plugin);
}

b8 ui_host_window_wants_keyboard(const UI_HOST_WINDOW* window) {
    return window && (wants(window) & UI_WANT_KEYBOARD) != 0;
}

void ui_host_windows_keyboard_release(UI_HOST* host, const UI_HOST_WINDOW* except) {
    for (u32 i = 0; i < host->window_count; ++i) {
        UI_PLUGIN* plugin = &host->windows[i]->entry.plugin;
        if (host->windows[i] != except && ui_host_window_wants_keyboard(host->windows[i]) && plugin->keyboard_release) plugin->keyboard_release(plugin);
    }
}

//START Opening and closing
static UI_HOST_WINDOW* window_open(UI_HOST* host, const UI_PLUGIN* self, u64 key, const UI_HOST_WINDOW_CONFIG* config) {
    if (host->window_count >= UI_HOST_MAX_WINDOWS) return 0;
    UI_HOST_WINDOW* window = host->api.allocate(sizeof(UI_HOST_WINDOW));
    if (!window) return 0;
    window->key = key;
    window->entry.plugin = *self;
    window->entry.plugin.state = 0;
    window->entry.plugin.is_panel = window->entry.plugin.is_window = true;
    if (!host->window_backend->open(window, config)) {
        host->api.free(window);
        return 0;
    }
    if (!window->entry.plugin.init(&window->entry.plugin, &host->api, config->plugin_config)) {
        PRINT_ERROR("UI plugin '%s' failed to start in a window.", self->name);
        host->window_backend->close(window);
        host->api.free(window);
        return 0;
    }
    window->entry.id = host->next_id++;
    window->is_changed = true;
    host->windows[host->window_count++] = window;
    return window;
}

static void window_close(UI_HOST* host, u32 index) {
    UI_HOST_WINDOW* window = host->windows[index];
    for (u32 i = index + 1; i < host->window_count; ++i) host->windows[i - 1] = host->windows[i];
    host->window_count--;
    window->entry.plugin.shutdown(&window->entry.plugin);
    host->window_backend->close(window);
    ui_drawing_free(&host->api, &window->drawing);
    host->api.free(window);
}

void ui_host_windows_close(UI_HOST* host, const char* plugin_name) {
    for (u32 i = host->window_count; i > 0; --i) {
        if (!plugin_name || strings_equal(host->windows[i - 1]->entry.plugin.name, plugin_name)) window_close(host, i - 1);
    }
}
//END Opening and closing

//START Frame
void ui_host_windows_frame_begin(UI_HOST* host) {
    host->windows_redraw_delay = UI_HOST_DELAY_NONE;
    for (u32 i = 0; i < host->window_count; ++i) host->windows[i]->built = false;
}

static void windows_end(void);

void ui_host_windows_frame_end(UI_HOST* host) {
    if (host->building_window) {
        PRINT_ERROR("UI: a window's begin without its end.");
        windows_end();
    }
    for (u32 i = host->window_count; i > 0; --i) {
        if (!host->windows[i - 1]->built) window_close(host, i - 1);
    }
}

static b8 windows_begin(const UI_PLUGIN* self, u64 key, const UI_HOST_WINDOW_CONFIG* config, UI_HOST_WINDOW_INFO* out_info) {
    UI_HOST* host = ui_host_get_current();
    *out_info = (UI_HOST_WINDOW_INFO){0};
    if (!host || !host->in_frame || !host->window_backend || !self || !config || key == UI_HOST_WINDOW_MAIN || key == UI_HOST_WINDOW_OUTSIDE) return false;
    UI_HOST_WINDOW* window = ui_host_window_find(key);
    if (host->building_window || host->building_panel || (window && window->built)) {
        PRINT_ERROR("UI: a window can't be built %s.", window && window->built ? "twice in a frame" : "inside another one or a panel");
        return false;
    }
    if (!window) window = window_open(host, self, key, config);
    if (!window) return false;

    UI_FRAME_INPUT input = host->frame;
    input.pointers = 0;
    input.events = 0;
    input.pointer_count = input.event_count = input.composition_length = input.composition_cursor = 0;
    input.pointers_cancelled = false;
    input.nav_scroll = (Vector2){0};
    input.files = (UI_FILES){0};
    input.safe_left = input.safe_top = input.safe_right = input.safe_bottom = input.keyboard_inset = 0.0f;
    window->built = window->building = true;
    window->cursor = UI_CURSOR_DEFAULT;
    host->building_window = window;
    host->window_backend->begin(window, config, &input, out_info);

    u32 pressed_count = 0;
    for (u32 i = 0; i < input.pointer_count; ++i) pressed_count += input.pointers[i].buttons != 0;
    if (pressed_count > window->pressed_count && !input.pointers_cancelled) ui_host_keyboard_release_all(host, window);
    window->pressed_count = pressed_count;

    window->outer_gui_target_depth = host->gui_target_depth;
    window->outer_gui_window_depth = host->gui_window_depth;
    if (host->gui_target_depth < UI_HOST_MAX_GUI_DEPTH) host->gui_targets[host->gui_target_depth] = &window->entry.plugin;
    host->gui_target_depth++;
    window->entry.plugin.frame_begin(&window->entry.plugin, &input);
    return true;
}

static void windows_end(void) {
    UI_HOST* host = ui_host_get_current();
    UI_HOST_WINDOW* window = host ? host->building_window : 0;
    if (!window) return;
    if (host->gui_target_depth != window->outer_gui_target_depth + 1 || host->gui_window_depth != window->outer_gui_window_depth) {
        PRINT_ERROR("UI: a gui_target_push without a pop, or a gui_window_begin without an end, in a window.");
    }
    host->gui_target_depth = window->outer_gui_target_depth;
    host->gui_window_depth = window->outer_gui_window_depth;
    UI_PLUGIN* plugin = &window->entry.plugin;
    plugin->frame_end(plugin);
    if (window->cursor != UI_CURSOR_DEFAULT || window->cursor_applied) {
        host->window_backend->cursor_apply(window->cursor);
        window->cursor_applied = window->cursor != UI_CURSOR_DEFAULT;
    }
    host->window_backend->end(window);
    window->building = false;
    host->building_window = 0;

    // Always complete, as the window can also be drawn again for other reasons than a change.
    const UI_DRAW_DATA* data = plugin->draw_data_get ? plugin->draw_data_get(plugin) : 0;
    const u64 hash = ui_drawing_hash(data);
    if (hash == window->content_hash && window->drawing.memory) return;
    if (!ui_drawing_copy(&host->api, &window->drawing, data)) return;
    window->content_hash = hash;
    window->is_changed = true;
}

void ui_host_window_drawn(UI_HOST_WINDOW* window) {
    window->is_changed = false;
}

void ui_host_windows_drawings_drop(UI_HOST* host) {
    for (u32 i = 0; i < host->window_count; ++i) {
        ui_drawing_free(&host->api, &host->windows[i]->drawing);
        host->windows[i]->is_changed = true;
    }
}

b8 ui_host_windows_need_frame(f64 time) {
    const UI_HOST* host = ui_host_get_current();
    return host && host->window_count && host->windows_redraw_delay < UI_HOST_DELAY_NONE && time - host->last_frame_time >= host->windows_redraw_delay;
}
//END Frame

//START For the plugins
static void windows_move_begin(void) {
    UI_HOST* host = ui_host_get_current();
    if (host && host->building_window) host->window_backend->move_begin(host->building_window);
}

static void windows_resize_begin(u32 edges) {
    UI_HOST* host = ui_host_get_current();
    if (host && host->building_window) host->window_backend->resize_begin(host->building_window, edges);
}

static b8 windows_drag_begin(const UI_HOST_DRAG_PICTURE* picture, const UI_HOST_DRAG_CONTENT* content) {
    UI_HOST* host = ui_host_get_current();
    return host && host->window_backend && picture && host->window_backend->drag_begin(picture, content);
}

static const UI_HOST_DRAG* windows_drag_get(void) {
    UI_HOST* host = ui_host_get_current();
    const UI_HOST_DRAG* from = host && host->window_backend ? host->window_backend->drag_get() : 0;
    if (!from) return 0;
    static UI_HOST_DRAG drag;
    drag = *from;
    drag.is_here = !host->building_panel && drag.window == (host->building_window ? host->building_window->key : UI_HOST_WINDOW_MAIN);
    return &drag;
}

void ui_host_windows_enable(UI_HOST* host, const UI_HOST_WINDOW_BACKEND* backend) {
    static const UI_HOST_WINDOWS functions = {windows_begin, windows_end, windows_move_begin, windows_resize_begin, windows_drag_begin, windows_drag_get};
    host->window_backend = backend;
    host->api.windows = &functions;
}
//END For the plugins
