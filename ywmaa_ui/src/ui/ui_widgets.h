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

#include "ui_core.h"
#include "ui_paint.h"

typedef struct UI_THEME {
    Color panel_background;
    Color panel_border;
    Color text;
    Color text_muted;
    Color accent;
    Color accent_hot;
    Color accent_active;
    Color button;
    Color button_hot;
    Color button_active;
    Color button_text;
    Color button_border;
    Color input;               // text input background
    Color input_border;
    Color input_border_focus;  // while it has keyboard focus
    Color checkbox_bg;
    Color checkbox_check;
    Color slider_track;
    Color slider_fill;
    Color slider_thumb;
    Color scrollbar_track;
    Color scrollbar_thumb;
    Color tab_active;
    Color tooltip_bg;
    Color window_title_bg;
    Color focus_ring;
    f32 font_size;
    f32 padding;
    f32 gap;
    f32 corner_radius;
    f32 border_width;
    f32 transition_rate;       // hover/press/focus animation speed per second
} UI_THEME;

YAPI UI_THEME ui_theme_default_dark(void);
YAPI UI_THEME ui_theme_default_light(void);
YAPI const UI_THEME* ui_theme_get(void);
YAPI void ui_theme_set(const UI_THEME* theme);
YAPI u32 ui_theme_version_get(void);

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
//END Containers

//START Content
// One line of text at its natural width; in a column it wraps if the column is narrower.
YAPI UI_BOX* ui_label(const char* text);
// Text that takes the whole width of its parent and wraps.
YAPI UI_BOX* ui_paragraph(const char* text);
// Returns true on the frame it is clicked.
YAPI b8 ui_button(const char* label);

typedef enum E_UI_TEXT_INPUT_RESULT {
    UI_TEXT_INPUT_CHANGED = 0x01,    // the text in the buffer changed this frame
    UI_TEXT_INPUT_SUBMITTED = 0x02   // Enter was pressed
} E_UI_TEXT_INPUT_RESULT;

// A one-line text field editing buffer (UTF-8, zero-terminated, capacity bytes with the
// terminator). Click it to type; Enter submits, Escape or a click elsewhere leaves it. While it
// has focus, game keybinds don't run (ui_wants_keyboard). Ctrl+A/C/X/V select all, copy, cut
// and paste through the system clipboard. Returns E_UI_TEXT_INPUT_RESULT flags.
YAPI u32 ui_text_input(const char* label, char* buffer, u32 capacity);
// The same with several lines: Enter makes a new line and Ctrl+Enter submits. The text wraps, and scrolls
// when it is higher than the field. height > 0 fixes the height; 0 grows to fill the parent.
YAPI u32 ui_text_area(const char* label, char* buffer, u32 capacity, f32 height);
// flags: UI_BOX_FLAG_READ_ONLY, or 0.
YAPI u32 ui_text_area_ex(const char* label, char* buffer, u32 capacity, f32 height, u32 flags);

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

// Horizontal slider bound to *value in [min, max]. Returns true on the frame the value changed.
YAPI b8 ui_slider(const char* label, f32* value, f32 min, f32 max);

// Scrollable, clipped vertical container. height > 0 fixes the height; 0 grows to fill parent.
YAPI UI_BOX* ui_scroll_begin(const char* label, f32 height);
YAPI void ui_scroll_end(void);
// For widgets that scroll by themselves: lets the pointer drag the scrollbar of a UI_BOX_FLAG_SCROLL_Y box.
YAPI void ui_scrollbar_update(UI_BOX* box);
// Keeps a floating panel inside the window: it gets no higher than the space below its float_offset, and scrolls
// the rest. Call it after setting float_offset, before adding the content. Windows do this by themselves.
YAPI void ui_scroll_to_fit(UI_BOX* box);
// Programmatically moves a scroll box and notifies the HTML backend on web.
YAPI void ui_scroll_set(UI_BOX* box, f32 x, f32 y);
YAPI void ui_scroll_to_bottom(UI_BOX* box);

// Dropdown selector over items[0..item_count-1]. Returns true when *selected changes.
YAPI b8 ui_dropdown(const char* label, i32* selected, const char* const* items, u32 item_count);

// Horizontal tab bar over labels[0..count-1]. Returns true when *active_tab changes.
YAPI b8 ui_tabs(const char* label, i32* active_tab, const char* const* labels, u32 count);

// Attaches a tooltip to the most recently created widget.
YAPI void ui_tooltip(const char* text);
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

// Image box: uses texture (from the host or ui_texture_from_map) on RENDERED and image_source URL on HTML.
YAPI UI_BOX* ui_image(const char* label, UI_TEXTURE texture, const char* image_source, f32 width, f32 height);

// Tree node row. If it returns true (not leaf and *expanded is true), build children and call
// ui_tree_item_end(). If it returns false, do not call ui_tree_item_end().
YAPI b8 ui_tree_item_begin(const char* label, b8* expanded, b8 is_leaf);
YAPI void ui_tree_item_end(void);

// Floating draggable window with title bar and optional close button. If it returns true,
// build contents and call ui_window_end(). position and size may be modified by dragging.
YAPI b8 ui_window_begin(const char* title, Vector2* position, Vector2* size, b8* open);
YAPI void ui_window_end(void);

// Popup menu at anchor, in window coordinates (UI units), moved to stay inside the window. Shown while
// ui_popup_open(ui_id_from_label(label)) is in effect, called where ui_menu_begin is.
YAPI b8 ui_menu_begin(const char* label, Vector2 anchor);
// The context menu of target (0: the last box made), opened by a right click, a long press, or the
// Menu key while target or something in it has focus. Build items and call ui_menu_end() if true.
YAPI b8 ui_context_menu_begin(const char* label, UI_BOX* target);
YAPI b8 ui_menu_item(const char* label);
YAPI void ui_menu_end(void);

// Centered modal dialog with dimmed backdrop, focus trap, and focus restore on close.
YAPI b8 ui_modal_begin(const char* title, b8* open);
YAPI void ui_modal_end(void);

// Custom-drawn widget backed by a UI_PAINT_LIST (quads on RENDERED, <canvas> on HTML).
YAPI UI_BOX* ui_custom_canvas(const char* label, const char* accessible_label, f32 width, f32 height, const UI_PAINT_LIST* paint);
// Local pointer state for a custom canvas (works on both RENDERED and HTML).
YAPI b8 ui_custom_pointer(const UI_BOX* box, Vector2* out_local_pos, b8* out_down, b8* out_pressed, b8* out_released);

// Reserves a rectangle for engine rendering (texture on RENDERED; transparent hole + ResizeObserver on HTML).
YAPI UI_RECT ui_viewport(const char* label, UI_TEXTURE texture, f32 width, f32 height);
//END Content
