#pragma once
// Basic widgets that work with whichever UI plugin runs, or with none (UISystem.md, section 9). For
// settings, debug panels and simple tools that shouldn't depend on one UI. Anything more comes from a
// UI's own functions, which can be called in between:
//
//     if (gui_window_begin("Settings", 0, &settings->open)) {
//         gui_label("Volume");
//         gui_slider("##volume", &settings->volume, 0.0f, 1.0f);
//         if (gui_button("Apply")) settings_apply(settings);
//         if (gui_is("imgui_ui")) igPlotLines_FloatPtr(...);
//     }
//     gui_window_end();
//
// Build it every frame, between the UI host's frame_begin and frame_end: from the game's update or a layer.
// With no plugin every function does nothing and returns false. Labels identify widgets; the part from
// "##" on isn't shown, so use it to tell widgets with the same text apart.
//
// A label whose text changes, such as a translated one, makes another widget each time. The _key functions take a key that
// stays: gui_button_key("apply", text). Without a key (0) they are like the ones without _key.

#include "ui_plugin.h"

//START Which UI
// The plugin with this name builds the next widgets, until the pop. If it doesn't run, or has no common
// widgets, nothing is built. Always pop, also when it returns false.
YAPI b8 gui_target_push(const char* plugin_name);
YAPI void gui_target_pop(void);
// Used when nothing is pushed. 0 or not called: the topmost plugin that has common widgets.
YAPI b8 gui_target_default_set(const char* plugin_name);
// The name of the plugin that builds the next widgets, or 0.
YAPI const char* gui_target_get(void);
YAPI b8 gui_is(const char* plugin_name);
//END Which UI

//START Containers
// Where and how large a window first opens, in UI units. 0: the UI decides.
typedef struct GUI_WINDOW_CONFIG {
    Vector2 position;
    Vector2 size;
} GUI_WINDOW_CONFIG;

// config and open may be 0; with open, the window can be closed, which sets it to false. Build the
// content only if it returns true. Always call gui_window_end.
YAPI b8 gui_window_begin(const char* title, const GUI_WINDOW_CONFIG* config, b8* open);
YAPI b8 gui_window_begin_key(const char* key, const char* title, const GUI_WINDOW_CONFIG* config, b8* open);
YAPI void gui_window_end(void);
// The widgets in between are next to each other.
YAPI void gui_row_begin(void);
YAPI void gui_row_end(void);
YAPI void gui_scroll_begin(const char* label, f32 height);
YAPI void gui_scroll_end(void);
// An item with others inside: build those and call gui_tree_item_end only if it returns true.
YAPI b8 gui_tree_item_begin(const char* label, b8* open);
YAPI b8 gui_tree_item_begin_key(const char* key, const char* label, b8* open);
YAPI void gui_tree_item_end(void);
YAPI void gui_tree_leaf(const char* label);
YAPI void gui_tree_leaf_key(const char* key, const char* label);
// Tells the same widgets in a loop apart.
YAPI void gui_id_push(u64 id);
YAPI void gui_id_pop(void);
//END Containers

//START Widgets
YAPI void gui_label(const char* text);      // one line
YAPI void gui_paragraph(const char* text);  // wraps
YAPI void gui_separator(void);
// A texture of the host or, through ui_texture_from_map, of the engine.
YAPI void gui_image(const char* label, UI_TEXTURE texture, f32 width, f32 height);
// Explains the last widget while the pointer is over it.
YAPI void gui_tooltip(const char* text);
// These return true in the frame they are clicked, or change the value.
YAPI b8 gui_button(const char* label);
YAPI b8 gui_button_key(const char* key, const char* label);
YAPI b8 gui_checkbox(const char* label, b8* value);
YAPI b8 gui_checkbox_key(const char* key, const char* label, b8* value);
YAPI b8 gui_slider(const char* label, f32* value, f32 min, f32 max);
YAPI b8 gui_slider_key(const char* key, const char* label, f32* value, f32 min, f32 max);
YAPI b8 gui_dropdown(const char* label, i32* selected, const char* const* items, u32 item_count);
YAPI b8 gui_dropdown_key(const char* key, const char* label, i32* selected, const char* const* items, u32 item_count);
YAPI b8 gui_tabs(const char* label, i32* active, const char* const* labels, u32 count);
// Edits a zero-terminated UTF-8 string of at most capacity bytes. Returns E_UI_COMMON_TEXT_INPUT flags.
YAPI u32 gui_text_input(const char* label, char* buffer, u32 capacity);
YAPI u32 gui_text_input_key(const char* key, const char* label, char* buffer, u32 capacity);
// Text in a corner that lets the pointer through. Its texts must stay valid until the frame ends.
YAPI void gui_overlay(const UI_COMMON_OVERLAY* overlay);
//END Widgets
