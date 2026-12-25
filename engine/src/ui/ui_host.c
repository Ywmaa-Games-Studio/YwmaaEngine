#include "ui_host.h"
#include "ui_host_window.h"
#include "ui_world_panel.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "input/input.h"  // KEY_TAB

static UI_HOST* g_host = 0;

//START Services shared by the plugins
// Plugins end their frames from top to bottom, so the first to ask is the topmost.
static void cursor_request(E_UI_CURSOR cursor) {
    if (!g_host) return;
    E_UI_CURSOR* wanted = g_host->building_window ? &g_host->building_window->cursor : &g_host->cursor;
    if (*wanted == UI_CURSOR_DEFAULT) *wanted = cursor;
}

static void redraw_request(f32 delay) {
    if (!g_host) return;
    f32* wanted = g_host->building_window ? &g_host->windows_redraw_delay : &g_host->redraw_delay;
    if (delay < *wanted) *wanted = delay > 0.0f ? delay : 0.0f;
}

static void nav_end_request(void) {
    ui_host_nav_end();
}

static u64 access_salt_get(const UI_HOST_PLUGIN* entry) {
    return entry->id * 0x9E3779B97F4A7C15ull;
}
//END Services shared by the plugins

//START Host and plugins
// For hosts without text input services, such as tests.
static void text_input_set_nothing(const UI_TEXT_INPUT_REQUEST* request) { (void)request; }
static void text_input_cancel_nothing(void) {}
static b8 accessibility_never(void) { return false; }
static void accessibility_set_nothing(const UI_ACCESS_NODE* nodes, u32 count) { (void)nodes; (void)count; }

b8 ui_host_create(const UI_HOST_API* api, UI_HOST* out_host) {
    if (!api || !out_host || !api->allocate || !api->free) {
        PRINT_ERROR("ui_host_create needs an API with allocate and free, and a host to fill.");
        return false;
    }
    yzero_memory(out_host, sizeof(UI_HOST));
    out_host->api = *api;
    out_host->cursor_apply = api->cursor_set;
    out_host->api.cursor_set = cursor_request;
    out_host->api.redraw_request = redraw_request;
    out_host->api.nav_end = nav_end_request;
    if (!api->text_input_set) out_host->api.text_input_set = text_input_set_nothing;
    if (!api->text_input_cancel) out_host->api.text_input_cancel = text_input_cancel_nothing;
    if (!api->accessibility_wanted || !api->accessibility_set) {
        out_host->api.accessibility_wanted = accessibility_never;
        out_host->api.accessibility_set = accessibility_set_nothing;
    }
    out_host->redraw_delay = out_host->windows_redraw_delay = UI_HOST_DELAY_NONE;
    out_host->api.windows = 0;  // ui_host_windows_enable
    out_host->next_id = 1;
    return true;
}

static void plugin_shutdown(UI_HOST* host, u32 index) {
    UI_HOST_PLUGIN* entry = host->plugins[index];
    ui_host_windows_close(host, entry->plugin.name);
    entry->plugin.shutdown(&entry->plugin);
    for (u32 i = index + 1; i < host->plugin_count; ++i) host->plugins[i - 1] = host->plugins[i];
    host->plugin_count--;
    host->draw.count = 0;  // may point into the plugin
    if (host->keyboard_owner == entry->id) host->keyboard_owner = 0;
    if (host->nav_owner == entry->id) host->nav_owner = 0;
    if (host->gui_default == entry->id) host->gui_default = 0;
    // A press it had stays with it: owner IDs aren't reused, so nobody gets the rest of the press.
    host->api.free(entry);
}

void ui_host_destroy(UI_HOST* host) {
    if (!host) return;
    UI_HOST* previous = g_host;
    g_host = host;
    if (host->building_panel) ui_world_panel_end(host->building_panel);
    ui_host_windows_close(host, 0);
    while (host->panel_count) ui_world_panel_destroy(host->panels[host->panel_count - 1]);
    while (host->plugin_count) {
        u32 last = 0;
        for (u32 i = 1; i < host->plugin_count; ++i) {
            if (host->plugins[i]->id > host->plugins[last]->id) last = i;
        }
        plugin_shutdown(host, last);
    }
    g_host = previous == host ? 0 : previous;
    yzero_memory(host, sizeof(UI_HOST));
}

void ui_host_set_current(UI_HOST* host) {
    g_host = host;
}

UI_HOST* ui_host_get_current(void) {
    return g_host;
}

b8 ui_host_plugin_check(const UI_PLUGIN* plugin) {
    if (!plugin || !plugin->name) return false;
    if (plugin->api_version != UI_PLUGIN_API_VERSION) {
        PRINT_ERROR("UI plugin '%s' was built for version %u of the plugin API; this is version %u.", plugin->name, plugin->api_version, UI_PLUGIN_API_VERSION);
        return false;
    }
    if (!plugin->init || !plugin->shutdown || !plugin->frame_begin || !plugin->frame_end || !plugin->wants || !plugin->contains_point) {
        PRINT_ERROR("UI plugin '%s' lacks a function that isn't optional.", plugin->name);
        return false;
    }
    return true;
}

b8 ui_host_plugin_add(const UI_PLUGIN* plugin, i32 layer, const void* config) {
    UI_HOST* host = g_host;
    if (!host || !ui_host_plugin_check(plugin)) return false;
    if (host->in_frame || host->plugin_count >= UI_HOST_MAX_PLUGINS || ui_host_plugin_get(plugin->name)) {
        PRINT_ERROR("UI plugin '%s' can't be added: %s.", plugin->name,
                    host->in_frame ? "a UI frame is being built" : host->plugin_count >= UI_HOST_MAX_PLUGINS ? "there are too many" : "it already runs");
        return false;
    }
    UI_HOST_PLUGIN* entry = host->api.allocate(sizeof(UI_HOST_PLUGIN));
    if (!entry) return false;
    entry->plugin = *plugin;
    entry->layer = layer;
    if (!entry->plugin.init(&entry->plugin, &host->api, config)) {
        PRINT_ERROR("UI plugin '%s' failed to start.", plugin->name);
        host->api.free(entry);
        return false;
    }
    entry->id = host->next_id++;
    u32 index = host->plugin_count++;
    for (; index > 0 && host->plugins[index - 1]->layer > layer; --index) host->plugins[index] = host->plugins[index - 1];
    host->plugins[index] = entry;
    return true;
}

b8 ui_host_plugin_remove(const char* name) {
    UI_HOST* host = g_host;
    if (!host || !name) return false;
    if (host->in_frame) {
        PRINT_ERROR("UI plugin '%s' can't be removed while a UI frame is being built.", name);
        return false;
    }
    for (u32 i = 0; i < host->plugin_count; ++i) {
        if (!strings_equal(host->plugins[i]->plugin.name, name)) continue;
        plugin_shutdown(host, i);
        return true;
    }
    return false;
}

UI_PLUGIN* ui_host_plugin_get(const char* name) {
    for (u32 i = 0; g_host && name && i < g_host->plugin_count; ++i) {
        if (strings_equal(g_host->plugins[i]->plugin.name, name)) return &g_host->plugins[i]->plugin;
    }
    return 0;
}

u32 ui_host_plugin_count(void) {
    return g_host ? g_host->plugin_count : 0;
}
//END Host and plugins

//START Routing
static u32 plugin_wants(UI_HOST_PLUGIN* entry) {
    return entry->plugin.wants(&entry->plugin);
}

static void keyboard_release(UI_HOST_PLUGIN* entry) {
    if (entry->plugin.keyboard_release) entry->plugin.keyboard_release(&entry->plugin);
    entry->wanted_keyboard = (plugin_wants(entry) & UI_WANT_KEYBOARD) != 0;
}

// All UIs from the bottom up: the panels, then the plugins on the screen.
static u32 entry_count(const UI_HOST* host) {
    return host->panel_count + host->plugin_count;
}

static UI_HOST_PLUGIN* entry_get(UI_HOST* host, u32 index) {
    return index < host->panel_count ? &host->panels[index]->entry : host->plugins[index - host->panel_count];
}

// Gives the keyboard to the plugin that started wanting it since the last call, the topmost if several
// did, and has the others let go.
static void keyboard_update(UI_HOST* host) {
    u32 owner = 0, taker = 0;
    for (u32 i = entry_count(host); i > 0; --i) {
        UI_HOST_PLUGIN* entry = entry_get(host, i - 1);
        b8 wants = (plugin_wants(entry) & UI_WANT_KEYBOARD) != 0;
        if (wants && !entry->wanted_keyboard && !taker) taker = entry->id;
        if (wants && (!owner || entry->id == host->keyboard_owner)) owner = entry->id;
        entry->wanted_keyboard = wants;
    }
    host->keyboard_owner = taker ? taker : owner;
    for (u32 i = 0; i < entry_count(host); ++i) {
        UI_HOST_PLUGIN* entry = entry_get(host, i);
        if (entry->wanted_keyboard && entry->id != host->keyboard_owner) keyboard_release(entry);
    }
}

//START Gamepads
static UI_HOST_PLUGIN* plugin_from_id(UI_HOST* host, u32 id) {
    for (u32 i = 0; i < host->plugin_count; ++i) {
        if (host->plugins[i]->id == id) return host->plugins[i];
    }
    return 0;
}

// entry 0: the game. The UIs hear of it at the start of their next frame.
static void nav_owner_set(UI_HOST* host, UI_HOST_PLUGIN* entry) {
    UI_HOST_PLUGIN* before = plugin_from_id(host, host->nav_owner);
    if (before == entry) return;
    if (before) before->nav_change = UI_NAV_END;
    if (entry) entry->nav_change = UI_NAV_BEGIN;
    host->nav_owner = entry ? entry->id : 0;
    redraw_request(0.0f);
}

// The topmost below this index that has something to focus.
static UI_HOST_PLUGIN* nav_plugin_below(UI_HOST* host, u32 index) {
    for (u32 i = index; i > 0; --i) {
        if (plugin_wants(host->plugins[i - 1]) & UI_WANT_NAV) return host->plugins[i - 1];
    }
    return 0;
}

b8 ui_host_nav_begin(const char* name) {
    UI_HOST* host = g_host;
    if (!host) return false;
    UI_HOST_PLUGIN* entry = 0;
    for (u32 i = 0; i < host->plugin_count; ++i) {
        UI_HOST_PLUGIN* plugin = host->plugins[i];
        if (name ? strings_equal(plugin->plugin.name, name) : plugin->id == host->keyboard_owner) entry = plugin;
    }
    if (entry && !(plugin_wants(entry) & UI_WANT_NAV)) entry = 0;
    if (!entry && !name) entry = nav_plugin_below(host, host->plugin_count);
    if (!entry) return false;
    nav_owner_set(host, entry);
    return true;
}

void ui_host_nav_next(void) {
    UI_HOST* host = g_host;
    if (!host) return;
    u32 index = host->plugin_count;
    for (u32 i = 0; i < host->plugin_count; ++i) {
        if (host->plugins[i]->id == host->nav_owner) index = i;
    }
    nav_owner_set(host, nav_plugin_below(host, index));
}

void ui_host_nav_end(void) {
    if (g_host) nav_owner_set(g_host, 0);
}

b8 ui_host_wants_gamepad(void) {
    return g_host && g_host->nav_owner;
}
//END Gamepads

// The index of the topmost plugin at a point, or -1.
static i32 plugin_at(UI_HOST* host, Vector2 point) {
    for (i32 i = (i32)host->plugin_count - 1; i >= 0; --i) {
        if (host->plugins[i]->plugin.contains_point(&host->plugins[i]->plugin, point)) return i;
    }
    return -1;
}

static UI_HOST_PRESS* press_find(UI_HOST* host, u32 pointer_id) {
    for (u32 i = 0; i < host->press_count; ++i) {
        if (host->presses[i].pointer_id == pointer_id) return &host->presses[i];
    }
    return 0;
}

// The plugin with the keyboard doesn't see presses elsewhere, so it is told here.
static void press_takes_keyboard(UI_HOST* host, u32 press_owner) {
    for (u32 i = 0; i < entry_count(host); ++i) {
        UI_HOST_PLUGIN* entry = entry_get(host, i);
        if (entry->id == host->keyboard_owner && entry->id != press_owner) keyboard_release(entry);
    }
    if (host->nav_owner != press_owner) nav_owner_set(host, 0);
}

void ui_host_keyboard_release_all(UI_HOST* host, const UI_HOST_WINDOW* except) {
    press_takes_keyboard(host, 0);
    host->keyboard_owner = 0;
    ui_host_windows_keyboard_release(host, except);
}

// The nearest panel a ray hits, and where.
static UI_WORLD_PANEL* panel_at(UI_HOST* host, const UI_RAY* ray, Vector2* out_point, f32* out_distance) {
    UI_WORLD_PANEL* nearest = 0;
    for (u32 i = 0; i < host->panel_count; ++i) {
        UI_WORLD_PANEL* panel = host->panels[i];
        Vector2 point;
        f32 distance;
        if (panel->hidden || !panel->shown || !ui_world_panel_ray_point(panel, ray, &point, &distance) || (nearest && distance >= *out_distance)) continue;
        if (point.x < 0.0f || point.y < 0.0f || point.x >= (f32)panel->config.width || point.y >= (f32)panel->config.height) continue;
        // Rays go through where the panel is empty.
        if (!panel->entry.plugin.contains_point(&panel->entry.plugin, point)) continue;
        nearest = panel;
        *out_point = point;
        *out_distance = distance;
    }
    return nearest;
}

// Which panel a pointer's ray is for: the one it was pressed on, or the one it is on. out_distance: 0 if the ray left
// the plane of the panel it was pressed on, and then out_point is outside.
static UI_WORLD_PANEL* panel_route(UI_HOST* host, const UI_HOST_PRESS* press, const UI_RAY* ray, Vector2* out_point, f32* out_distance) {
    if (!press) return ray ? panel_at(host, ray, out_point, out_distance) : 0;
    for (u32 i = 0; press->owner && i < host->panel_count; ++i) {
        UI_WORLD_PANEL* panel = host->panels[i];
        if (panel->entry.id != press->owner) continue;
        if (!ray || !ui_world_panel_ray_point(panel, ray, out_point, out_distance)) {
            *out_point = (Vector2){{{-1.0f, -1.0f}}};
            *out_distance = 0.0f;
        }
        return panel;
    }
    return 0;
}

static void panel_pointer_add(UI_WORLD_PANEL* panel, const UI_POINTER* pointer, Vector2 point) {
    if (panel->pointer_count >= UI_MAX_POINTERS) return;
    UI_POINTER* own = &panel->pointers[panel->pointer_count++];
    *own = *pointer;
    own->position = point;
}

static void press_begin(UI_HOST* host, const UI_POINTER* pointer, u32 owner, b8 cancelled) {
    if (host->press_count >= UI_MAX_POINTERS) return;
    // After a cancel, the button is still held from a press that is over: it belongs to nobody.
    if (cancelled) owner = 0;
    host->presses[host->press_count++] = (UI_HOST_PRESS){.pointer_id = pointer->id, .owner = owner, .seen = true};
    if (cancelled) return;
    press_takes_keyboard(host, owner);
    ui_host_windows_keyboard_release(host, 0);
}

// A ray of a controller: only panels get it.
static void ray_route(UI_HOST* host, UI_HOST_RAY* ray, b8 cancelled) {
    UI_HOST_PRESS* press = press_find(host, ray->pointer.id);
    ray->panel = panel_route(host, press, &ray->ray, &ray->point, &ray->distance);
    if (press) press->seen = ray->pointer.buttons != 0;
    else if (ray->pointer.buttons) press_begin(host, &ray->pointer, ray->panel ? ray->panel->entry.id : 0, cancelled);
    if (ray->panel) panel_pointer_add(ray->panel, &ray->pointer, ray->point);
}

// Which plugins on the screen get this pointer, as a bit per index. Starts and ends presses.
static u32 pointer_route(UI_HOST* host, const UI_POINTER* pointer, b8 cancelled) {
    UI_HOST_PRESS* press = press_find(host, pointer->id);
    i32 hit = press ? -1 : plugin_at(host, pointer->position);
    UI_WORLD_PANEL* panel = 0;
    if (host->panel_count && hit < 0) {
        UI_RAY ray;
        Vector2 point;
        f32 distance;
        b8 has_ray = host->ray_from_point && host->ray_from_point(pointer->position, &ray);
        panel = panel_route(host, press, has_ray ? &ray : 0, &point, &distance);
        if (panel) {
            panel_pointer_add(panel, pointer, point);
            host->pointer_on_panel = true;
        }
    }
    if (!press && pointer->buttons) {
        press_begin(host, pointer, hit >= 0 ? host->plugins[hit]->id : panel ? panel->entry.id : 0, cancelled);
        press = press_find(host, pointer->id);
    }
    if (press) {
        press->seen = pointer->buttons != 0;  // released: it ends after this frame
        for (u32 i = 0; i < host->plugin_count; ++i) {
            if (host->plugins[i]->id == press->owner) return 1u << i;
        }
        return 0;
    }
    // Hovering: the ones above the hit see that the pointer isn't on them; the ones below don't see it.
    const u32 all = (1u << host->plugin_count) - 1;
    return hit < 0 ? all : all & ~((1u << hit) - 1);
}

u32 ui_host_events_for(UI_HOST* host, UI_HOST_PLUGIN* entry, u32 tab_target) {
    u32 count = 0;
    if (entry->nav_change != UI_NAV_NONE) {
        host->events[count++] = (UI_FRAME_EVENT){.type = UI_FRAME_EVENT_NAV, .nav = entry->nav_change};
        entry->nav_change = UI_NAV_NONE;
    }
    for (u32 e = 0; e < host->frame.event_count && count < UI_HOST_MAX_EVENTS; ++e) {
        const UI_FRAME_EVENT* event = &host->frame.events[e];
        b8 gets_it = entry->id == host->keyboard_owner ||
                     event->type == UI_FRAME_EVENT_KEY_UP ||  // it may have seen the press before losing the keyboard
                     (entry->id == tab_target && event->type == UI_FRAME_EVENT_KEY_DOWN && event->key == KEY_TAB);
        if (event->type == UI_FRAME_EVENT_NAV) gets_it = entry->id == host->nav_owner;
        if (event->type == UI_FRAME_EVENT_ACCESS) gets_it = entry->plugin.is_panel == false;
        if (!gets_it) continue;
        host->events[count] = *event;
        host->events[count++].access_id ^= access_salt_get(entry);
    }
    return count;
}

void ui_host_rays_set(const UI_HOST_RAY* rays, u32 count) {
    if (!g_host) return;
    g_host->ray_count = count < UI_MAX_POINTERS ? count : UI_MAX_POINTERS;
    for (u32 i = 0; i < g_host->ray_count; ++i) g_host->rays[i] = rays[i];
}

const UI_HOST_RAY* ui_host_ray_get(u32 pointer_id) {
    for (u32 i = 0; g_host && i < g_host->ray_count; ++i) {
        if (g_host->rays[i].pointer.id == pointer_id) return &g_host->rays[i];
    }
    return 0;
}

// The index of the plugin that the files are for, or -1.
static i32 files_route(UI_HOST* host, const UI_FILES* files) {
    if (!files->is_over && !files->is_dropped) return -1;
    // Reading them can take a while on web, and the pointer moves on. So they are for the one that they were over.
    const b8 is_known = files->is_dropped && host->files_owner && files->position.x == host->files_position.x && files->position.y == host->files_position.y;
    i32 index = -1;
    for (u32 i = 0; i < host->plugin_count && is_known; ++i) {
        if (host->plugins[i]->id == host->files_owner) index = (i32)i;
    }
    // A UI above it doesn't know that HTML covers it.
    for (u32 i = 0; i < host->plugin_count && index < 0; ++i) {
        if (plugin_wants(host->plugins[i]) & UI_WANT_PAGE) index = (i32)i;
    }
    if (index < 0) index = plugin_at(host, files->position);
    host->files_owner = files->is_over && index >= 0 ? host->plugins[index]->id : 0;
    host->files_position = files->position;
    return index;
}

void ui_host_frame_begin(const UI_FRAME_INPUT* input) {
    UI_HOST* host = g_host;
    if (!host || !input || !entry_count(host)) return;
    if (host->in_frame) {
        PRINT_ERROR("ui_host_frame_begin called twice without ui_host_frame_end.");
        return;
    }
    host->in_frame = true;
    host->redraw_delay = UI_HOST_DELAY_NONE;
    host->cursor = UI_CURSOR_DEFAULT;
    host->frame = *input;
    host->frame.frame_index = ++host->frame_count;
    host->frame.nav_scroll = (Vector2){0};  // panels don't get it
    const Vector2 nav_scroll = input->nav_scroll;
    input = &host->frame;
    host->pointer_on_panel = false;
    for (u32 i = 0; i < host->panel_count; ++i) {
        host->panels[i]->pointer_count = 0;
        host->panels[i]->built = false;
    }
    ui_host_windows_frame_begin(host);

    u32 pointer_count = input->pointer_count < UI_MAX_POINTERS ? input->pointer_count : UI_MAX_POINTERS;
    u32 targets[UI_MAX_POINTERS];
    if (input->pointers_cancelled) host->press_count = 0;
    for (u32 i = 0; i < host->press_count; ++i) host->presses[i].seen = false;
    for (u32 p = 0; p < pointer_count; ++p) targets[p] = pointer_route(host, &input->pointers[p], input->pointers_cancelled);
    for (u32 r = 0; r < host->ray_count; ++r) ray_route(host, &host->rays[r], input->pointers_cancelled);
    u32 held = 0;
    for (u32 i = 0; i < host->press_count; ++i) {
        if (host->presses[i].seen) host->presses[held++] = host->presses[i];
    }
    host->press_count = held;

    // Tab with no focus anywhere goes to the topmost UI that can use it.
    u32 tab_target = 0;
    for (u32 i = host->plugin_count; i > 0 && !host->keyboard_owner && !tab_target; --i) {
        if (plugin_wants(host->plugins[i - 1]) & UI_WANT_TAB) tab_target = host->plugins[i - 1]->id;
    }

    const i32 files_target = files_route(host, &input->files);

    for (u32 i = 0; i < host->plugin_count; ++i) {
        UI_HOST_PLUGIN* entry = host->plugins[i];
        UI_FRAME_INPUT own = *input;
        if ((i32)i != files_target) own.files = (UI_FILES){0};
        own.pointers = host->pointers;
        own.pointer_count = 0;
        for (u32 p = 0; p < pointer_count; ++p) {
            if (targets[p] & (1u << i)) host->pointers[own.pointer_count++] = input->pointers[p];
        }
        own.events = host->events;
        own.event_count = ui_host_events_for(host, entry, tab_target);
        if (entry->id != host->keyboard_owner) own.composition_length = own.composition_cursor = 0;
        if (entry->id == host->nav_owner) own.nav_scroll = nav_scroll;
        entry->plugin.frame_begin(&entry->plugin, &own);
    }
    keyboard_update(host);
}
//END Routing

void ui_host_frame_end(f64 time) {
    UI_HOST* host = g_host;
    if (!host || !host->in_frame) return;
    host->draw.count = 0;
    if (host->building_panel) {
        PRINT_ERROR("UI: a ui_world_panel_begin without ui_world_panel_end.");
        ui_world_panel_end(host->building_panel);
    }
    ui_host_windows_frame_end(host);
    for (u32 i = 0; i < host->panel_count; ++i) {
        UI_WORLD_PANEL* panel = host->panels[i];
        if (panel->built) continue;
        panel->waiting_time += host->frame.delta_time;
        if (panel->entry.wanted_keyboard) keyboard_release(&panel->entry);  // nothing it is typed into is there
    }
    if (host->gui_target_depth || host->gui_window_depth) {
        PRINT_ERROR("UI: %u gui_target_push without a pop and %u gui_window_begin without an end this frame.", host->gui_target_depth, host->gui_window_depth);
        host->gui_target_depth = host->gui_window_depth = 0;
    }
    for (u32 i = host->plugin_count; i > 0; --i) {
        UI_PLUGIN* plugin = &host->plugins[i - 1]->plugin;
        host->access_salt = access_salt_get(host->plugins[i - 1]);
        plugin->frame_end(plugin);
    }
    for (u32 i = 0; i < host->plugin_count; ++i) {
        UI_PLUGIN* plugin = &host->plugins[i]->plugin;
        const UI_DRAW_DATA* data = plugin->draw_data_get ? plugin->draw_data_get(plugin) : 0;
        if (data && data->command_count) host->draw.layers[host->draw.count++] = data;
    }
    keyboard_update(host);
    UI_HOST_PLUGIN* nav_owner = plugin_from_id(host, host->nav_owner);
    if (nav_owner && !(plugin_wants(nav_owner) & UI_WANT_NAV)) nav_owner_set(host, 0);  // it closed everything
    // Off the UI the shape is set back once, then left to the game.
    if (host->cursor != UI_CURSOR_DEFAULT || host->cursor_applied) {
        if (host->cursor_apply) host->cursor_apply(host->cursor);
        host->cursor_applied = host->cursor != UI_CURSOR_DEFAULT;
    }
    host->last_frame_time = time;
    host->in_frame = false;
}

const UI_DRAW_LAYERS* ui_host_draw_layers_get(void) {
    return g_host && g_host->draw.count ? &g_host->draw : 0;
}

//START Queries
static b8 any_wants(u32 want) {
    for (u32 i = 0; g_host && i < g_host->plugin_count; ++i) {
        if (plugin_wants(g_host->plugins[i]) & want) return true;
    }
    return false;
}

b8 ui_host_wants_pointer(void) {
    return any_wants(UI_WANT_POINTER) || (g_host && g_host->pointer_on_panel);
}

b8 ui_host_wants_keyboard(void) {
    if (any_wants(UI_WANT_KEYBOARD)) return true;
    for (u32 i = 0; g_host && i < g_host->panel_count; ++i) {
        if (plugin_wants(&g_host->panels[i]->entry) & UI_WANT_KEYBOARD) return true;
    }
    return false;
}

b8 ui_host_wants_files(void) {
    return any_wants(UI_WANT_FILES);
}

b8 ui_host_contains_point(f32 x, f32 y) {
    if (!g_host) return false;
    Vector2 point = {{{x, y}}};
    if (plugin_at(g_host, point) >= 0) return true;
    UI_RAY ray;
    f32 distance;
    return g_host->panel_count && g_host->ray_from_point && g_host->ray_from_point(point, &ray) && panel_at(g_host, &ray, &point, &distance);
}

b8 ui_host_needs_frame(f64 time) {
    UI_HOST* host = g_host;
    if (!host || !entry_count(host)) return false;
    return host->redraw_delay < UI_HOST_DELAY_NONE && time - host->last_frame_time >= host->redraw_delay;
}
//END Queries

void ui_host_gpu_release(void) {
    for (u32 i = 0; g_host && i < entry_count(g_host); ++i) {
        UI_PLUGIN* plugin = &entry_get(g_host, i)->plugin;
        if (plugin->gpu_release) plugin->gpu_release(plugin);
    }
    for (u32 i = 0; g_host && i < g_host->panel_count; ++i) {
        UI_WORLD_PANEL* panel = g_host->panels[i];
        if (g_host->panel_picture_destroy) g_host->panel_picture_destroy(panel);
        ui_world_panel_drawn(panel);  // it names textures that are gone, too
        panel->shown = false;
    }
    for (u32 i = 0; g_host && i < g_host->window_count; ++i) {
        UI_PLUGIN* plugin = &g_host->windows[i]->entry.plugin;
        if (plugin->gpu_release) plugin->gpu_release(plugin);
    }
    if (g_host) ui_host_windows_drawings_drop(g_host);
    // The draw data may still name textures that are gone.
    if (g_host) g_host->draw.count = 0;
}

b8 ui_host_gpu_rebuild(void) {
    b8 ok = true;
    for (u32 i = 0; g_host && i < entry_count(g_host); ++i) {
        UI_PLUGIN* plugin = &entry_get(g_host, i)->plugin;
        if (plugin->gpu_rebuild && !plugin->gpu_rebuild(plugin)) {
            PRINT_ERROR("UI plugin '%s' failed to rebuild its GPU resources.", plugin->name);
            ok = false;
        }
    }
    for (u32 i = 0; g_host && i < g_host->window_count; ++i) {
        UI_PLUGIN* plugin = &g_host->windows[i]->entry.plugin;
        if (plugin->gpu_rebuild && !plugin->gpu_rebuild(plugin)) ok = false;
    }
    return ok;
}
