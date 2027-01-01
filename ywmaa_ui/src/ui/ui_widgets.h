#pragma once
// Widgets built from boxes. Each works on both backends (UISystem.md, section 3).
//
//     ui_panel_begin("settings", 0);  // or &(UI_PANEL_CONFIG){.backend = UI_BACKEND_RENDERED}
//         ui_label("Volume");
//         ui_paragraph("A long text that wraps to the panel's width.");
//         if (ui_button("Apply")) {
//             settings_apply();
//         }
//     ui_panel_end();
//
// A top-level panel is shown by the backend its config asks for; AUTO means HTML on web and
// RENDERED elsewhere. Panels inside other panels use their parent's backend.
//
// Labels and paragraphs are anonymous: their ID is their position among their siblings. Buttons
// are keyed by their label; "Delete##row" shows "Delete".
//
// A text that changes, such as a translated one, must not be the ID, or the widget loses its focus and state with it.
// The _key functions take both: ui_button_key("apply", text). A key gives the same ID as a label like it: "apply"
// here is ui_button("apply"). Widgets that never show their label (sliders, text fields, dropdowns, tabs) need no _key.

#include "ui_core.h"
#include "ui_paint.h"

YAPI UI_THEME ui_theme_default_dark(void);
YAPI UI_THEME ui_theme_default_light(void);
// Writes the sizes of a density into a theme, and leaves its look: colors, corners, borders and shadows. Single sizes can
// still be changed afterwards. The UI never does this by itself, also not when a finger touches the screen.
//
//     UI_THEME theme = ui_theme_default_dark();
//     ui_theme_density_set(&theme, UI_DENSITY_TOUCH);
//     ui_theme_set(&theme);  // or ui_theme_push for a part
YAPI void ui_theme_density_set(UI_THEME* theme, E_UI_DENSITY density);
// The background of what is chosen in a list. The theme's text colors can be read on it.
YAPI Color ui_selected_background(void);
// The theme for what is built now: the one pushed last, or the program's. The program's stays where it is, a pushed one
// until the end of the frame, so a pointer to either can be kept while themes are pushed and popped.
YAPI const UI_THEME* ui_theme_get(void);
// The program's theme, for every UI instance. What is built inside a ui_theme_push keeps the pushed one.
YAPI void ui_theme_set(const UI_THEME* theme);
YAPI u32 ui_theme_version_get(void);  // of the program's
// What is built until ui_theme_pop has this theme, also its popups, tooltips, toasts and drag previews. For this UI
// instance and this frame only: push it again every frame. It is copied.
//
//     UI_THEME light = ui_theme_default_light();
//     ui_theme_push(&light);
//         ui_panel_begin("light", 0);
//         ...
//         ui_panel_end();
//     ui_theme_pop();
YAPI void ui_theme_push(const UI_THEME* theme);
YAPI void ui_theme_pop(void);

// The few words that widgets have themselves, such as "Close" for screen readers. get is asked for them each time, and may
// return 0. With languages (core/language.h): ui_words_set(text_get_or). 0: English.
YAPI void ui_words_set(const char* (*get)(const char* key, const char* english));
YAPI const char* ui_word(const char* key, const char* english);

typedef struct UI_PANEL_CONFIG {
    E_UI_BACKEND backend;
} UI_PANEL_CONFIG;

//START Containers
// A column with the panel background, padding and gap. Fits its content unless sized.
// config may be 0 (backend AUTO).
YAPI UI_BOX* ui_panel_begin(const char* label, const UI_PANEL_CONFIG* config);
YAPI void ui_panel_end(void);
// Plain containers with the theme's gap.
YAPI UI_BOX* ui_column_begin(const char* label);
YAPI void ui_column_end(void);
YAPI UI_BOX* ui_row_begin(const char* label);
YAPI void ui_row_end(void);
// Children in rows of these columns, as wide as the parent. A form: columns {UI_FIT(), UI_GROW(1)}, then a label and a
// field per row. A gallery: one GROW column with a min, and layout.columns_repeat = true on the box.
// layout.column_span on a child makes it wider.
YAPI UI_BOX* ui_grid_begin(const char* label, const UI_SIZE* columns, u32 column_count);
YAPI void ui_grid_end(void);
//END Containers

//START Content
// One line of text at its natural width; in a column it wraps if the column is narrower.
YAPI UI_BOX* ui_label(const char* text);
YAPI UI_BOX* ui_heading(const char* text);  // the same in the theme's font_size_heading
// Text that takes the whole width of its parent and wraps.
YAPI UI_BOX* ui_paragraph(const char* text);
// Returns true on the frame it is clicked.
YAPI b8 ui_button(const char* label);
YAPI b8 ui_button_key(const char* key, const char* label);

typedef enum E_UI_TEXT_INPUT_RESULT {
    UI_TEXT_INPUT_CHANGED = 0x01,    // the text in the buffer changed this frame
    UI_TEXT_INPUT_SUBMITTED = 0x02   // Enter was pressed
} E_UI_TEXT_INPUT_RESULT;

// A one-line text field editing buffer (UTF-8, zero-terminated, capacity bytes with the
// terminator). Click it to type; Enter submits, Escape or a click elsewhere leaves it. While it
// has focus, game keybinds don't run (ui_wants_keyboard). Ctrl+A/C/X/V select all, copy, cut
// and paste through the system clipboard. Returns E_UI_TEXT_INPUT_RESULT flags.
YAPI u32 ui_text_input(const char* label, char* buffer, u32 capacity);
// Keys go to this first, for the fields and text areas that are made until it is set to 0 again: for a list of completions, or
// for shortcuts of a code editor. It returns true if the key was for it, and can change the text and the caret, which can
// be undone as what is typed. Not in fields that the browser draws.
YAPI void ui_text_keys_filter(PFN_ui_text_key filter, void* user);
// Gives a text field the keyboard with all of its text selected, so that typing replaces it, such as to rename something.
// Call it once, after the field was built: ui_text_focus_all(ui_last_box()).
YAPI void ui_text_focus_all(const UI_BOX* field);
// The same with several lines: Enter makes a new line and Ctrl+Enter submits. The text wraps, and scrolls
// when it is higher than the field. height > 0 fixes the height; 0 grows to fill the parent.
YAPI u32 ui_text_area(const char* label, char* buffer, u32 capacity, f32 height);
// flags: UI_BOX_FLAG_READ_ONLY, UI_BOX_FLAG_ACCEPT_TAB, or 0.
YAPI u32 ui_text_area_ex(const char* label, char* buffer, u32 capacity, f32 height, u32 flags);
// Like ui_text_area_ex, setting font before pointer/keyboard hit-testing so custom fonts (e.g. monospace) never offset clicks.
YAPI u32 ui_text_area_styled(const char* label, char* buffer, u32 capacity, f32 height, u32 flags, u32 font);

// A number. Drag it sideways to change it by step, or click it and type; Up and Down change it by step
// while typing. Enter or leaving the field takes what was typed, Escape doesn't. No limits if max <= min.
// Returns true on the frame the value changed.
YAPI b8 ui_number_input(const char* label, f32* value, f32 min, f32 max, f32 step);
YAPI b8 ui_number_input_i32(const char* label, i32* value, i32 min, i32 max);
// Reads a number with a point or a comma, in Latin or Arabic digits. False if text isn't one.
YAPI b8 ui_number_parse(const char* text, f64* out_value);

// Lets the text of a label or paragraph be selected with the mouse or a long press, and copied. Returns box.
// Text in HTML panels always can.
YAPI UI_BOX* ui_text_selectable(UI_BOX* box);

// A part of a rich text. What is 0 is like the text around it.
typedef struct UI_TEXT_SPAN {
    const char* text;
    Color color;
    f32 font_size;
    u32 font;   // see ui_system_font_add
    u32 flags;  // E_UI_TEXT_RUN_FLAGS
    u32 link;   // not 0: can be clicked; a number of your choice, below 16 million
} UI_TEXT_SPAN;
// A paragraph with several colours, sizes, fonts or links. Returns the link that was clicked, or 0.
YAPI u32 ui_rich_text(const char* label, const UI_TEXT_SPAN* spans, u32 span_count);

// Checkbox bound to *value. Returns true on the frame the value changed.
YAPI b8 ui_checkbox(const char* label, b8* value);
YAPI b8 ui_checkbox_key(const char* key, const char* label, b8* value);

// One of several options: *value is the number of the chosen one. Returns true on the frame the value changed.
YAPI b8 ui_radio(const char* label, i32* value, i32 option);
YAPI b8 ui_radio_key(const char* key, const char* label, i32* value, i32 option);
// A checkbox that looks like a switch, for settings that work right away.
YAPI b8 ui_switch(const char* label, b8* value);
YAPI b8 ui_switch_key(const char* key, const char* label, b8* value);

// A bar filled up to fraction (0..1). Below 0: something is going on, but not how far it is.
YAPI UI_BOX* ui_progress(const char* label, f32 fraction);
// Something is going on. size 0: a bit higher than a line of text.
YAPI UI_BOX* ui_spinner(const char* label, f32 size);
// A line across a column, with text in front of it unless it is 0, or an upright line in a row.
YAPI void ui_separator(const char* text);
// A section with a header that opens and closes it. If it returns true, build the content and call ui_collapsible_end().
YAPI b8 ui_collapsible_begin(const char* label, b8* open);
YAPI b8 ui_collapsible_begin_key(const char* key, const char* label, b8* open);
YAPI void ui_collapsible_end(void);

// Horizontal slider bound to *value in [min, max]. Returns true on the frame the value changed.
YAPI b8 ui_slider(const char* label, f32* value, f32 min, f32 max);
// The same in steps from min on, such as 0, 5, 10. A finger feels each step. A max between two steps isn't reached.
YAPI b8 ui_slider_steps(const char* label, f32* value, f32 min, f32 max, f32 step);

// Scrollable, clipped vertical container. height > 0 fixes the height; 0 grows to fill parent.
YAPI UI_BOX* ui_scroll_begin(const char* label, f32 height);
// The same, also sideways. Its content keeps its own width. width 0 grows too. End it with ui_scroll_end.
YAPI UI_BOX* ui_scroll_area_begin(const char* label, f32 width, f32 height);
YAPI void ui_scroll_end(void);
// Keeps a floating panel inside the window: it gets no higher than the space below its float_offset, and scrolls
// the rest. Call it after setting float_offset, before adding the content. Windows do this by themselves.
YAPI void ui_scroll_to_fit(UI_BOX* box);
// Programmatically moves a scroll box and notifies the HTML backend on web.
YAPI void ui_scroll_set(UI_BOX* box, f32 x, f32 y);
YAPI void ui_scroll_to_bottom(UI_BOX* box);

// Dropdown selector over items[0..item_count-1]. Returns true when *selected changes.
YAPI b8 ui_dropdown(const char* label, i32* selected, const char* const* items, u32 item_count);

// The same for long lists: typing filters the items, the arrow keys and Enter choose one. *selected may be -1.
YAPI b8 ui_combo(const char* label, i32* selected, const char* const* items, u32 item_count);
// With a smaller text beside each item, such as the folder of a file. The filter looks at both. Each of them can be 0.
YAPI b8 ui_combo_details(const char* label, i32* selected, const char* const* items, const char* const* details, u32 item_count);

// Horizontal tab bar over labels[0..count-1]. Returns true when *active_tab changes.
YAPI b8 ui_tabs(const char* label, i32* active_tab, const char* const* labels, u32 count);

// Attaches a tooltip to the most recently created widget.
YAPI void ui_tooltip(const char* text);
// What a screen reader calls the most recently created widget. Needed where nothing readable is shown: a button with
// only an icon or color (a tooltip does too), a canvas, a progress bar. Widgets that don't show their label themselves,
// such as sliders, text fields and dropdowns, are called like the text right before them, otherwise by their label.
YAPI void ui_accessible_name(const char* name);
// Shows the preview_label of the running ui_drag_source next to the pointer. ui_system calls it at the
// end of each frame; call it before ui_end_frame in a context of your own. RENDERED only.
YAPI void ui_drag_preview(void);

typedef struct UI_VLIST_RANGE {
    u32 first;
    u32 last;  // exclusive
} UI_VLIST_RANGE;

// Virtualised vertical list: creates only the visible rows plus top/bottom spacers.
YAPI UI_VLIST_RANGE ui_vlist_begin(const char* label, u32 item_count, f32 item_height, f32 viewport_height);
YAPI void ui_vlist_end(void);
// The same for rows of different heights. heights[row_count] is yours to keep: 0 is not measured yet, and counts as
// estimate. Set all to 0 when the rows change. Build the rows of the range, each in ui_list_row_begin and
// ui_list_row_end.
YAPI UI_VLIST_RANGE ui_list_begin(const char* label, f32* heights, u32 row_count, f32 estimate, f32 viewport_height);
YAPI UI_BOX* ui_list_row_begin(u32 row);
YAPI void ui_list_row_end(void);
YAPI void ui_list_end(void);

typedef struct UI_TABLE_COLUMN {
    const char* title;
    f32 width;        // at first
    b8 can_sort;      // by a click on its title
    u32 text_align;   // E_UI_TEXT_ALIGN, of its cells
} UI_TABLE_COLUMN;
// Keep it with your data, zeroed at first.
typedef struct UI_TABLE_STATE {
    f32 widths[UI_TABLE_MAX_COLUMNS];
    i32 sort_column;    // -1: none. Sort the rows by it yourself
    b8 is_descending;
    b8 sort_changed;    // this frame
    b8 is_initialized;
} UI_TABLE_STATE;
// A table with a header that stays, columns that can be resized and sorted, and rows that are only built while they
// show. Build the rows of the returned range, then call ui_table_end. height 0 grows to fill the parent.
//
//     UI_VLIST_RANGE rows = ui_table_begin("files", &state->table, columns, 3, file_count, 300.0f);
//     if (state->table.sort_changed) files_sort(state->table.sort_column, state->table.is_descending);
//     for (u32 i = rows.first; i < rows.last; ++i) {
//         if (ui_table_row_begin(i, i == selected).clicked) selected = i;
//         ui_table_cell(files[i].name);
//         ...
//         ui_table_row_end();
//     }
//     ui_table_end();
YAPI UI_VLIST_RANGE ui_table_begin(const char* label, UI_TABLE_STATE* state, const UI_TABLE_COLUMN* columns, u32 column_count, u32 row_count, f32 height);
YAPI void ui_table_end(void);
YAPI UI_SIGNAL ui_table_row_begin(u64 key, b8 is_selected);
YAPI void ui_table_row_end(void);
YAPI void ui_table_cell(const char* text);
// A cell with other widgets: a row. Interactive ones get the click instead of the table's row.
YAPI UI_BOX* ui_table_cell_begin(void);
YAPI void ui_table_cell_end(void);

// Image box: uses texture (from the host or ui_texture_from_map) on RENDERED and image_source URL on HTML.
YAPI UI_BOX* ui_image(const char* label, UI_TEXTURE texture, const char* image_source, f32 width, f32 height);

// Tree node row. If it returns true (not leaf and *expanded is true), build children and call
// ui_tree_item_end(). If it returns false, do not call ui_tree_item_end().
YAPI b8 ui_tree_item_begin(const char* label, b8* expanded, b8 is_leaf);
YAPI b8 ui_tree_item_begin_key(const char* key, const char* label, b8* expanded, b8 is_leaf);
YAPI void ui_tree_item_end(void);

// Floating draggable window with title bar and optional close button. If it returns true,
// build contents and call ui_window_end(). Dragging changes position. New windows are in front, and so is one that
// is pressed.
YAPI b8 ui_window_begin(const char* title, Vector2* position, Vector2* size, b8* open);
typedef struct UI_WINDOW_CONFIG {
    Vector2* position;  // changed by dragging, so keep it. 0: stays where it is. It is shown on the screen, wherever this is
    Vector2* size;      // x or y 0: as big as the content. Never wider than the screen
    b8* open;           // 0: no close button
    b8 is_resizable;    // by its edges and corners. Changes size and position, so keep both
    b8 is_centered;     // without a position: stays in the middle of the screen, and size.x is only its widest
    Vector2 min_size;   // 0: 160 x 80
    const char* key;    // 0: the title. ui_window_raise takes it, too
    // For a developer's tool, one at a time: above everything, usable while a modal is open, and using it closes no popup
    // and takes no focus. Left to right in every language. Build it at the top level, after everything else.
    b8 is_tool;
} UI_WINDOW_CONFIG;
YAPI b8 ui_window_begin_ex(const char* title, const UI_WINDOW_CONFIG* config);
YAPI void ui_window_end(void);
// Brings a window to the front. Call it where the window is built.
YAPI void ui_window_raise(const char* title);

typedef enum E_UI_TOAST {
    UI_TOAST_INFO = 0,
    UI_TOAST_SUCCESS,
    UI_TOAST_WARNING,
    UI_TOAST_ERROR,
    UI_TOAST_COUNT
} E_UI_TOAST;
// Shows a message in the bottom right corner, or left with a right-to-left ui_direction_set, for some seconds (0: 4), or until it is clicked.
YAPI void ui_toast(E_UI_TOAST kind, const char* text, f32 seconds);
// Builds them. ui_system calls it at the end of each frame, like ui_drag_preview.
YAPI void ui_toasts_build(void);

// Popup menu at anchor, in window coordinates (UI units), moved to stay inside the window. Shown while
// ui_popup_open(ui_id_from_label(label)) is in effect, called where ui_menu_begin is.
YAPI b8 ui_menu_begin(const char* label, Vector2 anchor);
// The context menu of target (0: the last box made), opened by a right click, a long press, or the
// Menu key while target or something in it has focus. Build items and call ui_menu_end() if true.
YAPI b8 ui_context_menu_begin(const char* label, UI_BOX* target);
YAPI b8 ui_menu_item(const char* label);
YAPI void ui_menu_end(void);
typedef struct UI_MENU_ITEM_CONFIG {
    const char* icon;      // of ui_icons.h, or 0
    const char* shortcut;  // only shown, like "Ctrl+S": the program handles the key
    b8 is_checked;         // shows a check mark instead of the icon
    b8 is_disabled;
    b8 keeps_open;         // a click doesn't close the menu
} UI_MENU_ITEM_CONFIG;
YAPI b8 ui_menu_item_ex(const char* label, const UI_MENU_ITEM_CONFIG* config);
YAPI b8 ui_menu_item_key(const char* key, const char* label, const UI_MENU_ITEM_CONFIG* config);  // config may be 0
// A row of menus. Each is a ui_submenu_begin in it.
YAPI UI_BOX* ui_menu_bar_begin(const char* label);
YAPI void ui_menu_bar_end(void);
// A menu in a menu bar or in another menu. If it returns true, build its items and call ui_submenu_end().
YAPI b8 ui_submenu_begin(const char* label);
YAPI b8 ui_submenu_begin_key(const char* key, const char* label);
YAPI void ui_submenu_end(void);

// Centered modal dialog with dimmed backdrop, focus trap, and focus restore on close.
YAPI b8 ui_modal_begin(const char* title, b8* open);
YAPI b8 ui_modal_begin_key(const char* key, const char* title, b8* open);
YAPI void ui_modal_end(void);

// Custom-drawn widget backed by a UI_PAINT_LIST (quads on RENDERED, <canvas> on HTML).
YAPI UI_BOX* ui_custom_canvas(const char* label, const char* accessible_label, f32 width, f32 height, const UI_PAINT_LIST* paint);
// Local pointer state for a custom canvas (works on both RENDERED and HTML).
YAPI b8 ui_custom_pointer(const UI_BOX* box, Vector2* out_local_pos, b8* out_down, b8* out_pressed, b8* out_released);

// Reserves a rectangle for engine rendering (texture on RENDERED; transparent hole + ResizeObserver on HTML).
YAPI UI_RECT ui_viewport(const char* label, UI_TEXTURE texture, f32 width, f32 height);
//END Content
