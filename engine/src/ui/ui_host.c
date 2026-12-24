#include "ui_host.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "input/input.h"  // KEY_TAB

static UI_HOST* g_host = 0;

//START Services shared by the plugins
// Plugins end their frames from top to bottom, so the first to ask is the topmost.
static void cursor_request(E_UI_CURSOR cursor) {
    if (g_host && g_host->cursor == UI_CURSOR_DEFAULT) g_host->cursor = cursor;
}

static void redraw_request(f32 delay) {
    if (g_host && delay < g_host->redraw_delay) g_host->redraw_delay = delay > 0.0f ? delay : 0.0f;
}
//END Services shared by the plugins

//START Host and plugins
// For hosts without text input services, such as tests.
static void text_input_set_nothing(const UI_TEXT_INPUT_REQUEST* request) { (void)request; }
static void text_input_cancel_nothing(void) {}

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
    if (!api->text_input_set) out_host->api.text_input_set = text_input_set_nothing;
    if (!api->text_input_cancel) out_host->api.text_input_cancel = text_input_cancel_nothing;
    out_host->redraw_delay = UI_HOST_DELAY_NONE;
    out_host->next_id = 1;
    return true;
}

static void plugin_shutdown(UI_HOST* host, u32 index) {
    UI_HOST_PLUGIN* entry = host->plugins[index];
    entry->plugin.shutdown(&entry->plugin);
    for (u32 i = index + 1; i < host->plugin_count; ++i) host->plugins[i - 1] = host->plugins[i];
    host->plugin_count--;
    host->draw.count = 0;  // may point into the plugin
    if (host->keyboard_owner == entry->id) host->keyboard_owner = 0;
    if (host->gui_default == entry->id) host->gui_default = 0;
    // A press it had stays with it: owner IDs aren't reused, so nobody gets the rest of the press.
    host->api.free(entry);
}

void ui_host_destroy(UI_HOST* host) {
    if (!host) return;
    UI_HOST* previous = g_host;
    g_host = host;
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

b8 ui_host_plugin_add(const UI_PLUGIN* plugin, i32 layer, const void* config) {
    UI_HOST* host = g_host;
    if (!host || !plugin || !plugin->name) return false;
    if (plugin->api_version != UI_PLUGIN_API_VERSION) {
        PRINT_ERROR("UI plugin '%s' was built for version %u of the plugin API; this is version %u.", plugin->name, plugin->api_version, UI_PLUGIN_API_VERSION);
        return false;
    }
    if (!plugin->init || !plugin->shutdown || !plugin->frame_begin || !plugin->frame_end || !plugin->wants || !plugin->contains_point) {
        PRINT_ERROR("UI plugin '%s' lacks a function that isn't optional.", plugin->name);
        return false;
    }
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

// Gives the keyboard to the plugin that started wanting it since the last call, the topmost if several
// did, and has the others let go.
static void keyboard_update(UI_HOST* host) {
    u32 owner = 0, taker = 0;
    for (u32 i = host->plugin_count; i > 0; --i) {
        UI_HOST_PLUGIN* entry = host->plugins[i - 1];
        b8 wants = (plugin_wants(entry) & UI_WANT_KEYBOARD) != 0;
        if (wants && !entry->wanted_keyboard && !taker) taker = entry->id;
        if (wants && (!owner || entry->id == host->keyboard_owner)) owner = entry->id;
        entry->wanted_keyboard = wants;
    }
    host->keyboard_owner = taker ? taker : owner;
    for (u32 i = 0; i < host->plugin_count; ++i) {
        UI_HOST_PLUGIN* entry = host->plugins[i];
        if (entry->wanted_keyboard && entry->id != host->keyboard_owner) keyboard_release(entry);
    }
}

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
    for (u32 i = 0; i < host->plugin_count; ++i) {
        UI_HOST_PLUGIN* entry = host->plugins[i];
        if (entry->id == host->keyboard_owner && entry->id != press_owner) keyboard_release(entry);
    }
}

// Which plugins get this pointer, as a bit per index. Starts and ends presses.
static u32 pointer_route(UI_HOST* host, const UI_POINTER* pointer, b8 cancelled) {
    UI_HOST_PRESS* press = press_find(host, pointer->id);
    i32 hit = press ? -1 : plugin_at(host, pointer->position);
    if (!press && pointer->buttons && host->press_count < UI_MAX_POINTERS) {
        press = &host->presses[host->press_count++];
        // After a cancel, the button is still held from a press that is over: it belongs to nobody.
        *press = (UI_HOST_PRESS){.pointer_id = pointer->id, .owner = hit >= 0 && !cancelled ? host->plugins[hit]->id : 0};
        if (!cancelled) press_takes_keyboard(host, press->owner);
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

void ui_host_frame_begin(const UI_FRAME_INPUT* input) {
    UI_HOST* host = g_host;
    if (!host || !input || !host->plugin_count) return;
    if (host->in_frame) {
        PRINT_ERROR("ui_host_frame_begin called twice without ui_host_frame_end.");
        return;
    }
    host->in_frame = true;
    host->redraw_delay = UI_HOST_DELAY_NONE;
    host->cursor = UI_CURSOR_DEFAULT;

    u32 pointer_count = input->pointer_count < UI_MAX_POINTERS ? input->pointer_count : UI_MAX_POINTERS;
    u32 targets[UI_MAX_POINTERS];
    if (input->pointers_cancelled) host->press_count = 0;
    for (u32 i = 0; i < host->press_count; ++i) host->presses[i].seen = false;
    for (u32 p = 0; p < pointer_count; ++p) targets[p] = pointer_route(host, &input->pointers[p], input->pointers_cancelled);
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

    for (u32 i = 0; i < host->plugin_count; ++i) {
        UI_HOST_PLUGIN* entry = host->plugins[i];
        UI_FRAME_INPUT own = *input;
        own.pointers = host->pointers;
        own.pointer_count = 0;
        for (u32 p = 0; p < pointer_count; ++p) {
            if (targets[p] & (1u << i)) host->pointers[own.pointer_count++] = input->pointers[p];
        }
        own.events = host->events;
        own.event_count = 0;
        if (entry->id != host->keyboard_owner) own.composition_length = own.composition_cursor = 0;
        for (u32 e = 0; e < input->event_count && own.event_count < UI_HOST_MAX_EVENTS; ++e) {
            const UI_FRAME_EVENT* event = &input->events[e];
            b8 gets_it = entry->id == host->keyboard_owner ||
                         event->type == UI_FRAME_EVENT_KEY_UP ||  // it may have seen the press before losing the keyboard
                         (entry->id == tab_target && event->type == UI_FRAME_EVENT_KEY_DOWN && event->key == KEY_TAB);
            if (gets_it) host->events[own.event_count++] = *event;
        }
        entry->plugin.frame_begin(&entry->plugin, &own);
    }
    keyboard_update(host);
}
//END Routing

void ui_host_frame_end(f64 time) {
    UI_HOST* host = g_host;
    if (!host || !host->in_frame) return;
    host->draw.count = 0;
    if (host->gui_target_depth || host->gui_window_depth) {
        PRINT_ERROR("UI: %u gui_target_push without a pop and %u gui_window_begin without an end this frame.", host->gui_target_depth, host->gui_window_depth);
        host->gui_target_depth = host->gui_window_depth = 0;
    }
    for (u32 i = host->plugin_count; i > 0; --i) {
        UI_PLUGIN* plugin = &host->plugins[i - 1]->plugin;
        plugin->frame_end(plugin);
    }
    for (u32 i = 0; i < host->plugin_count; ++i) {
        UI_PLUGIN* plugin = &host->plugins[i]->plugin;
        const UI_DRAW_DATA* data = plugin->draw_data_get ? plugin->draw_data_get(plugin) : 0;
        if (data && data->command_count) host->draw.layers[host->draw.count++] = data;
    }
    keyboard_update(host);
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
    return any_wants(UI_WANT_POINTER);
}

b8 ui_host_wants_keyboard(void) {
    return any_wants(UI_WANT_KEYBOARD);
}

b8 ui_host_contains_point(f32 x, f32 y) {
    return g_host && plugin_at(g_host, (Vector2){{{x, y}}}) >= 0;
}

b8 ui_host_needs_frame(f64 time) {
    UI_HOST* host = g_host;
    if (!host || !host->plugin_count) return false;
    return host->redraw_delay < UI_HOST_DELAY_NONE && time - host->last_frame_time >= host->redraw_delay;
}
//END Queries

void ui_host_gpu_release(void) {
    for (u32 i = 0; g_host && i < g_host->plugin_count; ++i) {
        UI_PLUGIN* plugin = &g_host->plugins[i]->plugin;
        if (plugin->gpu_release) plugin->gpu_release(plugin);
    }
    // The draw data may still name textures that are gone.
    if (g_host) g_host->draw.count = 0;
}

b8 ui_host_gpu_rebuild(void) {
    b8 ok = true;
    for (u32 i = 0; g_host && i < g_host->plugin_count; ++i) {
        UI_PLUGIN* plugin = &g_host->plugins[i]->plugin;
        if (plugin->gpu_rebuild && !plugin->gpu_rebuild(plugin)) {
            PRINT_ERROR("UI plugin '%s' failed to rebuild its GPU resources.", plugin->name);
            ok = false;
        }
    }
    return ok;
}
