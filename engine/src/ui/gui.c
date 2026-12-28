#include "gui.h"
#include "ui_host.h"
#include "ui_world_panel.h"

#include "core/ystring.h"

//START Which UI
static UI_PLUGIN* target_get(void) {
    UI_HOST* host = ui_host_get_current();
    if (!host || !host->in_frame) return 0;
    if (host->gui_target_depth) return host->gui_target_depth <= UI_HOST_MAX_GUI_DEPTH ? host->gui_targets[host->gui_target_depth - 1] : 0;
    UI_PLUGIN* topmost = 0;
    for (u32 i = 0; i < host->plugin_count; ++i) {
        if (!host->plugins[i]->plugin.common) continue;
        topmost = &host->plugins[i]->plugin;
        if (host->plugins[i]->id == host->gui_default) break;
    }
    return topmost;
}

b8 gui_target_push(const char* plugin_name) {
    UI_HOST* host = ui_host_get_current();
    if (!host || !host->in_frame) return false;
    UI_PLUGIN* plugin = ui_host_plugin_get(plugin_name);
    // Inside a panel its own plugin means the panel.
    UI_PLUGIN* panel = host->building_panel ? &host->building_panel->entry.plugin : 0;
    if (panel && plugin_name && strings_equal(panel->name, plugin_name)) plugin = panel;
    if (plugin && !plugin->common) plugin = 0;
    if (host->gui_target_depth < UI_HOST_MAX_GUI_DEPTH) host->gui_targets[host->gui_target_depth] = plugin;
    else plugin = 0;
    host->gui_target_depth++;
    return plugin != 0;
}

void gui_target_pop(void) {
    UI_HOST* host = ui_host_get_current();
    if (host && host->gui_target_depth) host->gui_target_depth--;
}

b8 gui_target_default_set(const char* plugin_name) {
    UI_HOST* host = ui_host_get_current();
    if (!host) return false;
    host->gui_default = 0;
    for (u32 i = 0; plugin_name && i < host->plugin_count; ++i) {
        const UI_PLUGIN* plugin = &host->plugins[i]->plugin;
        if (plugin->common && strings_equal(plugin->name, plugin_name)) host->gui_default = host->plugins[i]->id;
    }
    return !plugin_name || host->gui_default;
}

const char* gui_target_get(void) {
    UI_PLUGIN* target = target_get();
    return target ? target->name : 0;
}

b8 gui_is(const char* plugin_name) {
    const char* name = gui_target_get();
    return name && plugin_name && strings_equal(name, plugin_name);
}
//END Which UI

// Calls one function of the current target's table, if there is a target.
#define GUI_CALL(function, ...)                                      \
    do {                                                             \
        UI_PLUGIN* target = target_get();                            \
        if (target) target->common->function(target, ##__VA_ARGS__); \
    } while (0)
#define GUI_RETURN(function, ...)                                           \
    do {                                                                    \
        UI_PLUGIN* target = target_get();                                   \
        return target ? target->common->function(target, ##__VA_ARGS__) : 0; \
    } while (0)

//START Containers
b8 gui_window_begin(const char* title, const GUI_WINDOW_CONFIG* config, b8* open) { return gui_window_begin_key(0, title, config, open); }

b8 gui_window_begin_key(const char* key, const char* title, const GUI_WINDOW_CONFIG* config, b8* open) {
    UI_HOST* host = ui_host_get_current();
    if (!host || !host->in_frame) return false;
    UI_PLUGIN* target = target_get();
    GUI_WINDOW_CONFIG none = {0};
    if (!config) config = &none;
    b8 built = target && title && host->gui_window_depth < UI_HOST_MAX_GUI_DEPTH && (!open || *open) &&
               target->common->window_begin(target, key, title, config->position, config->size, open);
    if (host->gui_window_depth < UI_HOST_MAX_GUI_DEPTH) host->gui_windows[host->gui_window_depth] = built ? target : 0;
    host->gui_window_depth++;
    return built;
}

void gui_window_end(void) {
    UI_HOST* host = ui_host_get_current();
    if (!host || !host->gui_window_depth) return;
    host->gui_window_depth--;
    UI_PLUGIN* built = host->gui_window_depth < UI_HOST_MAX_GUI_DEPTH ? host->gui_windows[host->gui_window_depth] : 0;
    if (built) built->common->window_end(built);
}

void gui_row_begin(void) { GUI_CALL(row_begin); }
void gui_row_end(void) { GUI_CALL(row_end); }
void gui_scroll_begin(const char* label, f32 height) { GUI_CALL(scroll_begin, label, height); }
void gui_scroll_end(void) { GUI_CALL(scroll_end); }

b8 gui_tree_item_begin(const char* label, b8* open) { return gui_tree_item_begin_key(0, label, open); }

b8 gui_tree_item_begin_key(const char* key, const char* label, b8* open) {
    if (!open) return false;
    GUI_RETURN(tree_item_begin, key, label, open);
}

void gui_tree_item_end(void) { GUI_CALL(tree_item_end); }
void gui_tree_leaf(const char* label) { gui_tree_leaf_key(0, label); }
void gui_tree_leaf_key(const char* key, const char* label) { GUI_CALL(tree_item_begin, key, label, 0); }
void gui_id_push(u64 id) { GUI_CALL(id_push, id); }
void gui_id_pop(void) { GUI_CALL(id_pop); }
//END Containers

//START Widgets
void gui_label(const char* text) { GUI_CALL(text, text, false); }
void gui_paragraph(const char* text) { GUI_CALL(text, text, true); }
void gui_separator(void) { GUI_CALL(separator); }
void gui_image(const char* label, UI_TEXTURE texture, f32 width, f32 height) { GUI_CALL(image, label, texture, width, height); }
void gui_tooltip(const char* text) { GUI_CALL(tooltip, text); }
b8 gui_button(const char* label) { return gui_button_key(0, label); }
b8 gui_button_key(const char* key, const char* label) { GUI_RETURN(button, key, label); }
b8 gui_checkbox(const char* label, b8* value) { return gui_checkbox_key(0, label, value); }
b8 gui_checkbox_key(const char* key, const char* label, b8* value) { GUI_RETURN(checkbox, key, label, value); }
b8 gui_slider(const char* label, f32* value, f32 min, f32 max) { return gui_slider_key(0, label, value, min, max); }
b8 gui_slider_key(const char* key, const char* label, f32* value, f32 min, f32 max) { GUI_RETURN(slider, key, label, value, min, max); }
b8 gui_dropdown(const char* label, i32* selected, const char* const* items, u32 item_count) { return gui_dropdown_key(0, label, selected, items, item_count); }
b8 gui_dropdown_key(const char* key, const char* label, i32* selected, const char* const* items, u32 item_count) { GUI_RETURN(dropdown, key, label, selected, items, item_count); }
b8 gui_tabs(const char* label, i32* active, const char* const* labels, u32 count) { GUI_RETURN(tabs, label, active, labels, count); }
u32 gui_text_input(const char* label, char* buffer, u32 capacity) { return gui_text_input_key(0, label, buffer, capacity); }
u32 gui_text_input_key(const char* key, const char* label, char* buffer, u32 capacity) { GUI_RETURN(text_input, key, label, buffer, capacity); }
void gui_overlay(const UI_COMMON_OVERLAY* overlay) { GUI_CALL(overlay, overlay); }
//END Widgets
