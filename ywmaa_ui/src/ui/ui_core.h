#pragma once
// UI core: box pool, IDs, tree building, pruning (UISystem.md, section 3).
// Immediate-style API on top of retained boxes. No renderer, platform or Emscripten includes.
//
//     ui_begin_frame(width, height);
//         UI_BOX* panel = ui_box_begin("settings", 0);
//         panel->layout.axis = UI_AXIS_Y;
//             UI_BOX* label = ui_box_make("volume_label", 0);
//             label->role = UI_ROLE_TEXT;
//             ui_box_text_set(label, "Volume");
//         ui_box_end();
//     ui_end_frame();  // prunes boxes not touched this frame, then lays out
//
// Interaction uses the previous frame's layout: ui_begin_frame hit-tests the boxes as they were
// drawn, and ui_box_signal tells the code building this frame whether a box is hovered, pressed
// or clicked.
//
// IDs: hash of the parent's ID (or the last pushed ID) and the label. "Delete##row" hashes the
// whole string; ui_label_display_length gives the part to show ("Delete"). In loops, push a
// stable item ID with ui_push_id_u64 so state follows the item when rows move.

#include "ui_types.h"
#include "ui_memory.h"
#include "ui_text_edit.h"
#include "ui_text_history.h"
#include "memory/linear_allocator.h"


#define UI_CARET_BLINK_PERIOD 1.0f  // seconds: shown for the first half
#define UI_FRAME_DELAY_NONE 1.0e30f

//START Windows of the system
// More of them than the one the UI is in, each with a context of its own. Known by a key, and open for as long as they are
// built in every frame. As UI_HOST_WINDOWS (ui/ui_plugin.h), whose keys and edges these take, but in UI units.
typedef struct UI_SYSTEM_WINDOW_CONFIG {
    const char* title;
    Vector2 size, min_size;
    b8 has_position;     // only a wish
    Vector2 position;    // the desktop's pixels
    b8 is_placed_again;  // also if it is open already
    u64 owner;           // as in UI_HOST_WINDOW_CONFIG
} UI_SYSTEM_WINDOW_CONFIG;

typedef struct UI_SYSTEM_WINDOW_INFO {
    Vector2 size;
    b8 position_known;
    Vector2 position;    // the desktop's pixels
    b8 needs_title_bar;
    b8 is_maximized;
    b8 close_requested;  // in this frame
} UI_SYSTEM_WINDOW_INFO;

typedef struct UI_WINDOWS {
    // The window's context is the current one from here until end. False: there can't be another one, and end isn't called.
    b8 (*begin)(void* user_data, u64 key, const UI_SYSTEM_WINDOW_CONFIG* config, UI_SYSTEM_WINDOW_INFO* out_info);
    void (*end)(void* user_data);
    void (*move_begin)(void* user_data);
    void (*resize_begin)(void* user_data, u32 edges);  // E_UI_WINDOW_EDGE
    // build makes the box that follows the pointer, in an empty UI.
    // content: other programs take it, too. 0: only this program's windows.
    b8 (*drag_begin)(void* user_data, void (*build)(void* build_data), void* build_data, const UI_HOST_DRAG_CONTENT* content);
    // The position is in UI units of the current context, so ask in the one of the window it is over. 0: nothing is dragged.
    const UI_HOST_DRAG* (*drag_get)(void* user_data);
    void* user_data;
} UI_WINDOWS;
//END Windows of the system

typedef struct UI_CONFIG {
    u32 max_boxes;          // live boxes at once; 0 = 4096
    u64 frame_memory_size;  // per-frame bytes for strings; 0 = 1 MiB
    PFN_ui_measure_text measure_text;
    void* measure_user_data;
    // What UI_BACKEND_AUTO means. AUTO here means RENDERED.
    E_UI_BACKEND default_backend;
    // Text inputs: caret positions, and the clipboard. Any may be 0.
    PFN_ui_text_query text_query;
    PFN_ui_clipboard_set clipboard_set;
    PFN_ui_clipboard_request clipboard_request;
    PFN_ui_haptic haptic;      // see ui_haptic; 0: no vibration
    const UI_WINDOWS* windows;  // for the tabs of a dock; 0: there is only this one
    const UI_WINDOWS* drag_windows;  // for ui_drag_out, which only needs the last two functions; 0: drags stay inside
    void* platform_user_data;  // for text_query, the clipboard and haptic
    u32 paste_capacity;        // bytes of pasted text per frame; 0 = 64 KiB, UI_CAPACITY_NONE = nothing can be pasted
    // Of the text field with focus: bytes of removed and inserted text, and how many changes. The oldest go first.
    u32 undo_capacity;         // 0 = 128 KiB, UI_CAPACITY_NONE = no undo
    u32 undo_changes;          // 0 = 256
    // Where the context's memory comes from; 0: the engine. With one, the memory for undo is taken at the start and not
    // when it is first needed, and a text longer than undo_capacity has no undo.
    UI_MEMORY* memory;
} UI_CONFIG;
#define UI_CAPACITY_NONE 0xFFFFFFFFu


typedef enum E_UI_EXTRA_CLICK {
    UI_EXTRA_CLICK_RIGHT = 0,
    UI_EXTRA_CLICK_MIDDLE,
    UI_EXTRA_CLICK_DOUBLE
} E_UI_EXTRA_CLICK;

typedef struct UI_EXTERNAL_EXTRA_CLICK {
    UI_ID id;
    E_UI_EXTRA_CLICK kind;
} UI_EXTERNAL_EXTRA_CLICK;

typedef struct UI_POPUP_ENTRY {
    UI_ID id;
    UI_ID prev_focus;
    b8 modal;
    u64 opened_frame;
} UI_POPUP_ENTRY;

typedef struct UI_EXTERNAL_VALUE {
    UI_ID id;
    f32 value;
    f32 secondary;
    b8 is_scroll;
    b8 is_touch;  // a finger did it
} UI_EXTERNAL_VALUE;

typedef struct UI_EXTERNAL_POINTER {
    UI_ID id;
    f32 x, y;
    u32 buttons;
    u32 phase;  // 0: move, 1: down, 2: up
} UI_EXTERNAL_POINTER;

// Queued keyboard input: filled between frames, handed to the frame that follows.
typedef struct UI_KEY_QUEUE {
    UI_KEY_EVENT events[UI_MAX_KEY_EVENTS];
    u32 count;
    char* text;  // paste text, [paste_capacity]
    u32 text_length;
} UI_KEY_QUEUE;

// Open addressing UI_ID -> pool index. Key 0 marks an empty slot (UI_ID_NONE is never used).
typedef struct UI_ID_MAP {
    UI_ID* keys;
    u32* values;
    u32 capacity;  // power of two
} UI_ID_MAP;

#define UI_NUMBER_TEXT_CAPACITY 48

// Composed text of a field that lost focus: it is inserted when the field is built.
typedef struct UI_COMPOSITION_LEFT {
    UI_ID id;
    u32 cursor, length;
    char text[UI_MAX_COMPOSITION];
} UI_COMPOSITION_LEFT;

// A menu, or a menu bar, that is being built.
typedef struct UI_MENU_LEVEL {
    UI_ID popup;    // what ui_popup_open got; the box of a menu bar
    UI_ID trigger;  // the item it opens from, or UI_ID_NONE
    b8 is_bar;
} UI_MENU_LEVEL;

// A message that goes away by itself; see ui_toast.
typedef struct UI_TOAST {
    u64 number;
    u32 kind;  // E_UI_TOAST
    f64 start, end;  // UI_CONTEXT.time
    b8 has_theme;    // false: the program's
    UI_THEME theme;
    char text[UI_MAX_TOAST_TEXT];
} UI_TOAST;

// Where a scrollbar is, in UI units.
typedef struct UI_SCROLLBAR {
    UI_RECT track, thumb;
    f32 travel;      // how far the thumb can move
    f32 max_scroll;
    b8 is_reversed;  // sideways in a right-to-left box: scrolling moves the thumb to the left
} UI_SCROLLBAR;

// What is being typed in a number input. It becomes the number once it is entered.
typedef struct UI_NUMBER_EDIT {
    UI_ID id;
    b8 is_cancelled;
    char text[UI_NUMBER_TEXT_CAPACITY];
} UI_NUMBER_EDIT;

// Where a window of gui_window_begin is: ui_window_begin leaves that to its caller.
typedef struct UI_COMMON_WINDOW {
    UI_ID id;
    Vector2 position;
    Vector2 size;
} UI_COMMON_WINDOW;

// What the user zooms and moves in a box this frame. What was at point - pan goes to point.
typedef struct UI_ZOOM {
    f32 factor;     // 2 is twice as large
    Vector2 point;  // the pointer, or the middle between two fingers; from the box's corner
    Vector2 pan;    // how far that middle moved
} UI_ZOOM;

typedef struct UI_CONTEXT {
    UI_CONFIG config;

    UI_BOX* boxes;     // [box_capacity]; index 0 is a scratch box, never live
    u32 box_capacity;  // max_boxes + 1
    u32 free_head;     // free boxes, linked through next_sibling
    u32 live_count;
    UI_ID_MAP map;

    LINEAR_ALLOCATOR frame_memory;
    u64 frame_index;
    b8 in_frame;
    u32 root;
    UI_EDGES safe_area;
    // Parent of the HTML panels. Engine layout, drawing and hit-testing never see this tree;
    // the HTML backend (ui_html.h) mirrors it into the DOM.
    u32 html_root;

    u32 parent_stack[UI_MAX_DEPTH];
    u32 id_depth_at_parent[UI_MAX_DEPTH];
    u32 parent_depth;
    UI_ID id_stack[UI_MAX_ID_STACK];
    u32 id_depth;

    u32 duplicate_id_count;  // this frame

    const UI_THEME* theme_stack[UI_MAX_THEMES];
    u32 theme_depth;  // may be more than UI_MAX_THEMES: those are counted, but not used
    struct UI_THEME_ENTRY* themes;  // all pushed this frame, frame memory

    struct { UI_ID id; f32 scroll[2]; } kept_scrolls[UI_MAX_KEPT_SCROLLS];  // of boxes that are gone
    u32 kept_scroll_next;   // the one that is written next
    u32 keep_scroll_depth;

    //START Interaction, from hit-testing last frame's layout in ui_begin_frame
    UI_INPUT input;
    UI_POINTER pointer;    // the one of input.pointers that works the UI
    b8 pointer_present;    // false: there is no such pointer this frame, and nothing is under it
    b8 pointer_down;       // its left button, or finger
    u32 pointers_held[UI_MAX_POINTERS];  // IDs of the ones with a button down last frame
    u32 pointers_held_count;
    b8 pointer_was_down;
    f64 time;              // seconds of frames so far
    f64 press_time;        // the current press began
    Vector2 press_point;
    b8 press_is_touch;     // the last press was a finger's, here or on the page
    u32 haptic_wanted;     // E_UI_HAPTIC + 1, for ui_end_frame; 0: none
    u32 press_count;       // 2 for the second press of a double click, 3 for a triple click
    UI_ID press_id;        // what it was on
    UI_ID press_menu_id;   // the box whose context menu a long press opens
    b8 long_press_waiting; // a finger is down and may still become a long press
    UI_ID last_click_id;   // for double clicks
    f64 last_click_time;
    Vector2 last_click_point;
    UI_ID double_clicked_id;
    UI_ID long_pressed_id;
    // Right and middle button, indexed by E_UI_EXTRA_CLICK.
    b8 extra_was_down[2];
    UI_ID extra_active_id[2];
    UI_ID extra_clicked_id[2];
    UI_ID right_menu_id;     // the box whose context menu the held right button opens
    UI_ID context_menu_id;   // the box whose context menu was asked for this frame
    Vector2 context_menu_point;  // where the menu opens
    Vector2 context_menu_open_point;  // of the open context menu: there is one at a time
    UI_ID pending_context_menu_id;
    Vector2 pending_context_menu_point;
    E_UI_CURSOR cursor;
    b8 pointer_cancelled;  // by ui_pointer_cancel, until the next ui_begin_frame
    UI_ID hot_id;      // topmost clickable box under the pointer
    UI_ID tip_id;      // topmost box under the pointer that has a tooltip but isn't clickable, such as a label. Goes before the tooltip of hot_id
    UI_ID zoom_id;     // the UI_BOX_FLAG_ZOOM box under the pointer
    UI_ID pending_zoom_id;  // the same for HTML, reported with each zoom
    UI_ID finger_zoom_id;   // the one that two fingers zoom, until one of them lifts
    u32 finger_zoom_pointers[2];
    Vector2 finger_zoom_last[2];
    b8 fingers_ignored;     // a finger of that zoom is still down: it does nothing until all have lifted
    UI_ZOOM zoom;           // of the zoom_id box this frame, the point in window coordinates
    UI_ID tip_pressed_id;  // was pressed: its tooltip comes again when the pointer has been elsewhere
    UI_ID active_id;   // pressed on, until the pointer is released
    UI_ID clicked_id;  // released over the box it was pressed on, this frame
    b8 press_started;  // the pointer went down this frame
    b8 wants_pointer;  // the pointer is over UI, or dragging from it
    b8 animating;      // a hover, press or focus transition is running
    f32 animation_delta; // seconds they go on this frame
    f32 redraw_after;  // seconds; asked for with ui_redraw_after this frame
    b8 has_icons;      // there is a font for ui_icons.h
    b8 external_wants_pointer;  // pointer is over a backend-owned UI surface (e.g., HTML)
    // Clicks reported by a backend that does its own hit-testing (HTML): queued by
    // ui_event_click, seen by ui_box_signal during the next frame.
    UI_ID pending_clicks[UI_MAX_EXTERNAL_CLICKS];
    u32 pending_click_count;
    UI_ID external_clicks[UI_MAX_EXTERNAL_CLICKS];
    u32 external_click_count;
    UI_EXTERNAL_EXTRA_CLICK pending_extra_clicks[UI_MAX_EXTERNAL_CLICKS];
    u32 pending_extra_click_count;
    UI_EXTERNAL_EXTRA_CLICK external_extra_clicks[UI_MAX_EXTERNAL_CLICKS];
    u32 external_extra_click_count;
    UI_EXTERNAL_VALUE pending_values[UI_MAX_EXTERNAL_VALUES];
    u32 pending_value_count;
    UI_EXTERNAL_VALUE external_values[UI_MAX_EXTERNAL_VALUES];
    u32 external_value_count;
    UI_EXTERNAL_VALUE pending_drags[UI_MAX_EXTERNAL_VALUES];
    u32 pending_drag_count;
    UI_ID pending_press_id;
    UI_ID external_press_id;
    Vector2 pending_press_point, external_press_point;
    UI_ID pending_release_id, external_release_id;
    UI_ID external_hover_id;  // the item of a menu that the pointer is on, as the page says
    UI_ID pending_key_id, external_key_id;  // the element with focus, and a key pressed on it
    E_UI_KEY pending_key, external_key;
    UI_ID html_focus_id;      // the element that gets focus after this frame
    UI_EXTERNAL_VALUE external_drags[UI_MAX_EXTERNAL_VALUES];
    u32 external_drag_count;
    UI_EXTERNAL_POINTER pending_pointers[UI_MAX_EXTERNAL_VALUES];
    u32 pending_pointer_count;
    UI_EXTERNAL_POINTER external_pointers[UI_MAX_EXTERNAL_VALUES];
    u32 external_pointer_count;
    f32 pending_wheel;
    // Drag and drop (core-owned, works without HTML5 DnD API)
    b8 dragging;
    UI_ID drag_source_id;
    UI_ID drag_candidate_id;
    UI_DRAG_PAYLOAD drag_payload;
    b8 has_drag_theme;     // the preview looks like the source
    UI_THEME drag_theme;
    Vector2 drag_start_pos;
    b8 drop_occurred;
    b8 drag_is_page;       // its events come from the page: ui_event_source
    Vector2 drag_position;  // then, where it is now
    b8 drag_held;          // then, a finger was held still long enough this frame
    UI_ID pending_source_id;     // pressed since the last frame
    Vector2 pending_source_point, pending_source_position, pending_release_point;
    b8 pending_source_moved, pending_source_held, pending_source_released, pending_source_cancelled;
    UI_ID pending_drop_id;
    b8 drop_is_page;
    UI_ID drop_box_id;     // then, the topmost box it was dropped on
    Vector2 drop_position;
    UI_ID dropped_source_id;
    u32 dropped_type;
    u64 dropped_id;
    // Files from other programs: UI_INPUT.files
    UI_ID files_box_id;    // the innermost UI_BOX_FLAG_FILE_TARGET they are on
    UI_ID files_over_id;   // the same once it was built this frame, until they are dropped: it is highlighted
    b8 files_taken;        // it was built this frame, also when they were dropped
    b8 files_on_page;      // over the page's elements, which only the page can find
    UI_ID files_page_id;   // then, the topmost one
    // Per-context widget state (so multiple contexts / XR panels never collide)
    // Scrolling by dragging with a finger.
    Vector2 touch_origin;   // where the finger landed
    Vector2 touch_last;     // where it was last frame
    UI_ID touch_scroll_ids[2];  // the scroll boxes the finger landed in, for each E_UI_AXIS
    b8 touch_scrolling;     // the finger moved far enough to scroll the one of touch_scroll_axis
    E_UI_AXIS touch_scroll_axis;
    f32 touch_velocity;     // of the finger along that axis, UI units per second
    UI_ID fling_id;         // still scrolls after the finger let go
    E_UI_AXIS fling_axis;
    f32 fling_velocity;
    UI_ID scrollbar_drag_id;
    E_UI_AXIS scrollbar_drag_axis;
    f32 scrollbar_grab_offset;
    UI_ID window_drag_id;
    Vector2 window_drag_last_pointer;
    // See ui_box_drag.
    UI_ID drag_box_id;
    b8 drag_is_external;    // its events come from the page
    Vector2 drag_point;     // where it was pressed
    Vector2 drag_moved;     // since then
    UI_RECT drag_start;     // for the widget: what it was like then
    // The tab of a dock that is being dragged.
    const void* dock_drag;  // UI_DOCK_SPACE, 0: none
    u32 dock_drag_pane;
    Vector2 dock_drag_point;
    b8 dock_drag_over;      // the system took it over, so the rest of the press does nothing
    const void* dock_system_drag;  // UI_DOCK_SPACE whose tab the system drags, in the context the dock is in. 0: none
    u32 dock_system_pane;
    Vector2 dock_system_size;  // of the window it would get
    UI_ID window_order[UI_MAX_WINDOWS];  // from the back to the front
    u32 window_count;
    UI_COMMON_WINDOW common_windows[UI_MAX_COMMON_WINDOWS];
    u32 common_window_count;
    UI_MENU_LEVEL menu_levels[UI_MAX_MENU_LEVELS];
    u32 menu_depth;
    UI_ID menu_hover_id;    // the item the pointer rests on
    f64 menu_hover_start;
    b8 menu_hover_done;     // it did what resting on it does
    UI_ID menu_focus_id;    // the menu whose first item gets focus
    i32 menu_bar_step;      // -1, 1: open the menu before or after the open one
    UI_ID menu_bar_ids[UI_MAX_MENU_BAR];  // of the bar that is being built
    u32 menu_bar_count;
    UI_ID combo_id;         // the open one
    char combo_filter[UI_COMBO_FILTER];
    u32 combo_highlight;    // among the items that match
    UI_TOAST toasts[UI_MAX_TOASTS];  // oldest first
    u32 toast_count;
    u64 toast_number;
    // The table that is being built.
    struct UI_TABLE_STATE* table;
    const struct UI_TABLE_COLUMN* table_columns;
    u32 table_column_count, table_cell, table_row;  // table_row: from 1, the titles
    UI_VLIST_STATE vlist_stack[UI_VLIST_MAX_DEPTH];
    u32 vlist_depth;
    // The window of a tool for developers (UI_WINDOW_CONFIG.is_tool). Using it closes no popup and takes no focus.
    UI_ID tool_id;
    b8 tool_takes_pointer;  // what isn't in it doesn't get the pointer: the tool picks a box
    b8 tool_clicked;        // from the page, with tool_hover_id
    UI_ID tool_hover_id;    // the box under the pointer, as the page says while the inspector is open
    //END Interaction

    //START Keyboard focus
    UI_ID focused_id;      // the box keys go to (a text input or focused widget), or UI_ID_NONE
    UI_ID activated_id;    // focused box activated via Space/Enter/UI_NAV_ACTIVATE this frame
    b8 focus_from_pointer; // focus was given by a press this frame
    b8 focus_is_quiet;     // no ring around it: a list that ui_list_key gave the focus shows its selected row
    b8 pointer_has_moved;  // since the last frame
    UI_ID reveal_id;       // scrolled into view by ui_end_frame
    UI_KEY_QUEUE key_queues[2];  // [pending]: being filled; the other: this frame's
    u32 key_queue_pending;
    E_UI_NAV_ACTION nav_queues[2][UI_MAX_NAV_ACTIONS];
    u32 nav_counts[2];
    u32 nav_queue_pending;
    b8 nav_active;         // a gamepad moves the focus, so something always has it
    b8 nav_ended;          // there was nothing to go back from
    UI_ID nav_last_id;     // what had focus when it was last active
    UI_ID nav_typing_id;   // the text input that was activated: only then does it want an on-screen keyboard
    UI_RECT nav_rect;      // where the focus was last: when the box is gone, the nearest one gets it
    Vector2 nav_scroll;    // the stick, for this frame
    f32 transition_rate;   // hot_t/active_t/focus_t speed per second; 0 = default (15)
    // The focused text input's editing state: only one box has it at a time.
    UI_TEXT_EDIT_STATE focus_edit;
    f32 focus_scroll;      // UI units from the text's start edge; kept by drawing
    UI_RECT caret_rect;    // where the caret was last drawn, UI units
    f32 caret_time;        // seconds since the caret last moved, for blinking
    b8 caret_has_goal_x;   // moving up and down keeps to this x
    f32 caret_goal_x;
    PFN_ui_text_key text_key_filter;  // ui_text_keys_filter
    void* text_key_filter_user;
    UI_TEXT_HISTORY history;
    u32 select_unit;       // dragging selects: 1 characters, 2 words, 3 paragraphs
    u32 select_start, select_end;  // the word or paragraph the selection began with
    b8 touch_selecting;    // a long press selected a word, and the finger is still down
    // What an input method (IME) is still composing: shown at the caret, not in the text yet.
    char composition[UI_MAX_COMPOSITION];
    u32 composition_length;
    u32 composition_cursor;
    UI_COMPOSITION_LEFT composition_left;
    b8 text_input_cancelled;  // what the input method knows is out of date
    f32 keyboard_inset;
    f32 view_shift;        // everything is moved up this far, so that an on-screen keyboard doesn't cover the caret
    UI_NUMBER_EDIT number_edit;
    UI_NUMBER_EDIT number_done;  // the last one, if it lost focus to another number input
    i32 number_steps;            // up and down keys this frame
    UI_ID number_drag_id;
    f32 number_drag_origin;
    f64 number_drag_start;
    b8 number_dragged;
    f64 drag_step_value;         // of the slider or number being dragged, at the last step
    //END Keyboard focus

    u32 last_box;          // most recently touched box (for ui_tooltip)
    UI_ID open_popup_id;   // top of popup stack (kept in sync for convenience), or UI_ID_NONE
    UI_POPUP_ENTRY popup_stack[UI_MAX_POPUPS];
    u32 popup_depth;
    UI_ID editing_id;        // undo edit lifecycle
    UI_ID edit_started_id;
    UI_ID edit_committed_id;
    b8 pending_outside_click;
    b8 pending_popup_cancel;
    b8 outside_click;

    UI_DRAW_ITEM* draw_order;  // [box_capacity], rebuilt by ui_end_frame
    u32 draw_order_count;
} UI_CONTEXT;

//START Context
// The sizes show whether the library was compiled with other capacities or smaller enums than the program. Capacities
// with another name don't even link.
#ifdef UI_CAPACITIES_NAME
#define UI_NAME_JOIN(a, b) a##_##b
#define UI_NAME_WITH(a, b) UI_NAME_JOIN(a, b)
#define ui_context_create_checked UI_NAME_WITH(ui_context_create_checked, UI_CAPACITIES_NAME)
#endif
YAPI b8 ui_context_create_checked(const UI_CONFIG* config, UI_CONTEXT* out_context, u64 context_size, u64 box_size);
// False if there isn't enough memory; what was allocated is freed again.
static inline b8 ui_context_create(const UI_CONFIG* config, UI_CONTEXT* out_context) {
    return ui_context_create_checked(config, out_context, sizeof(UI_CONTEXT), sizeof(UI_BOX));
}
YAPI void ui_context_destroy(UI_CONTEXT* context);
// The context the ui_* building functions work on.
YAPI void ui_context_set_current(UI_CONTEXT* context);
YAPI UI_CONTEXT* ui_context_get_current(void);
//END Context

//START Frame
// Starts building. The root box is a column of the given size.
YAPI void ui_begin_frame(f32 width, f32 height);
// Removes boxes not touched this frame, then runs layout.
YAPI void ui_end_frame(void);
//END Frame

//START Boxes
// Creates or finds a box and makes it the parent of the boxes made until ui_box_end.
// label may be 0 for an anonymous box, keyed by its position among its siblings.
YAPI UI_BOX* ui_box_begin(const char* label, u32 flags);
YAPI void ui_box_end(void);
// Creates or finds a leaf box.
YAPI UI_BOX* ui_box_make(const char* label, u32 flags);
// Copies text into frame memory and sets it on the box.
YAPI void ui_box_text_set(UI_BOX* box, const char* text);
// The same for the first length bytes of text.
YAPI void ui_box_text_set_n(UI_BOX* box, const char* text, u32 length);
// Makes the box a grid with these columns, at most UI_GRID_MAX_COLUMNS. They are copied.
YAPI void ui_box_columns_set(UI_BOX* box, const UI_SIZE* columns, u32 count);
// A background that goes from one color to the other. On a button it replaces the theme's hover and press colors: both
// colors get brighter and darker instead, like browsers do with HTML buttons. Call it after ui_button.
YAPI void ui_box_gradient_set(UI_BOX* box, E_UI_GRADIENT gradient, Color from, Color to);
// Whether the backends draw what the style says. Checkboxes and sliders use their colors for their parts.
YAPI b8 ui_box_has_gradient(const UI_BOX* box);
YAPI b8 ui_box_has_shadow(const UI_BOX* box);
// 0..1: fades a box with everything in it, also the popups opened from it. It still takes space and input. The engine
// fades every color, so where boxes in it overlap, the lower one shows through. Browsers fade the finished picture.
YAPI void ui_box_opacity_set(UI_BOX* box, f32 opacity);
// Zeroed memory for this frame, aligned for any type. 0 if there is no room.
YAPI void* ui_frame_allocate(u64 size);
// Seconds until the UI looks different without any input: 0 while something animates, the time to the
// next caret blink while an engine-drawn text input has focus, otherwise UI_FRAME_DELAY_NONE.
YAPI f32 ui_next_frame_delay(void);
// Asks for another frame this many seconds from now even without input, for something that moves by itself.
YAPI void ui_redraw_after(f32 seconds);
// Where the time is in a repeating period: 0..1.
YAPI f32 ui_time_fraction(f32 period_seconds);
// Less animation, for every UI instance: hovers, switches and the like change at once, messages don't fade, and what shows
// that something goes on doesn't move back and forth. Scrolling with a finger stays as it is. For animations of your own,
// ask ui_motion_is_reduced; ui_box_animate knows it.
YAPI void ui_motion_reduce_set(b8 is_reduced);
YAPI b8 ui_motion_is_reduced(void);
// Moves a value kept with the box towards target, as fast as the hover transitions, and returns it. It starts at target.
YAPI f32 ui_box_animate(UI_BOX* box, f32 target);
// Says that there is a font with the icons of ui_icons.h.
YAPI void ui_icons_enable(b8 enable);
// An icon of ui_icons.h, or letters when there is no icon font.
YAPI const char* ui_icon(const char* icon, const char* letters);
// The live box with this ID, or 0.
YAPI UI_BOX* ui_box_from_id(UI_ID id);
YAPI UI_BOX* ui_box_root(void);
// True for the ancestor itself too.
YAPI b8 ui_box_is_inside(UI_ID id, UI_ID ancestor_id);
// Starts a floating box in window coordinates (float_offset is from the window's top-left corner, or from float_x and float_y),
// whatever box is being built now. It is drawn above everything, no ancestor clips it, and the
// pointer ignores it and its children, so don't put interactive boxes inside. RENDERED only.
YAPI UI_BOX* ui_overlay_begin(const char* label);
// The next boxes are top-level ones, wherever this is called.
YAPI void ui_root_scope_begin(void);
YAPI void ui_root_scope_end(void);
YAPI void ui_overlay_end(void);
//END Boxes

//START Backends
// AUTO becomes the context's default backend.
YAPI E_UI_BACKEND ui_backend_resolve(E_UI_BACKEND backend);
// Makes the HTML root the parent of the next boxes, so a top-level panel made now becomes an
// HTML panel. Only works at the top level (the parent is the root); returns false otherwise,
// and the panel stays in the tree it is in. Boxes inside an HTML panel are HTML too.
YAPI b8 ui_html_scope_begin(void);
// Ends ui_html_scope_begin if the HTML root is the current parent; otherwise does nothing.
YAPI void ui_html_scope_end(void);
//END Backends

//START Interaction
// The pointers for the next ui_begin_frame. Call it once per frame.
YAPI void ui_input_set(const UI_INPUT* input);
// Drops the press or drag in progress at the next ui_begin_frame: its release is then neither a click
// nor a drop. For when the window loses focus.
YAPI void ui_pointer_cancel(void);
// Whether its rows go from right to left, itself or from a parent.
YAPI b8 ui_box_is_rtl(const UI_BOX* box);
// The direction of everything that sets none, also windows, popups and toasts. For every UI instance, from its next
// frame on. INHERIT is LTR, the default.
YAPI void ui_direction_set(E_UI_DIRECTION direction);
YAPI E_UI_DIRECTION ui_direction_get(void);
YAPI UI_SIGNAL ui_box_signal(const UI_BOX* box);
// A click a backend detected itself (a DOM click on an HTML panel). ui_box_signal reports it as
// clicked during the next frame.
YAPI void ui_event_click(UI_ID id);
YAPI void ui_event_extra_click(UI_ID id, E_UI_EXTRA_CLICK kind);
// A backend asks for a box's context menu, at a point in window coordinates.
YAPI void ui_event_context_menu(UI_ID id, Vector2 point);
// True in the frame a box with UI_BOX_FLAG_CONTEXT_MENU, or something in it, was right-clicked,
// long-pressed, or had the Menu key pressed. out_point is where to open the menu. ui_context_menu_begin
// does all this.
YAPI b8 ui_context_menu_requested(const UI_BOX* box, Vector2* out_point);
// The mouse cursor for what is under the pointer. DEFAULT when it isn't over the UI.
YAPI E_UI_CURSOR ui_cursor_get(void);
// A value change reported by a backend (HTML checkbox or range slider).
YAPI void ui_event_value(UI_ID id, f32 value);
// A scroll offset reported by a backend (HTML scroll event).
YAPI void ui_event_scroll(UI_ID id, f32 x, f32 y);
// True if an external value event arrived for box this frame; writes it to out_value.
YAPI b8 ui_box_external_value(const UI_BOX* box, f32* out_value);
// A drag delta reported by a backend (HTML draggable title bar).
YAPI void ui_event_drag(UI_ID id, f32 dx, f32 dy);
YAPI b8 ui_box_external_drag(const UI_BOX* box, f32* out_dx, f32* out_dy);
// After ui_event_value or ui_event_drag: a finger did it.
YAPI void ui_event_touch(UI_ID id);
// True if a finger caused the value or drag event that arrived for box this frame.
YAPI b8 ui_box_external_touch(const UI_BOX* box);
// A press on a box or something in it, reported by a backend. Brings its window to the front.
YAPI void ui_event_press(UI_ID id, Vector2 point, b8 is_touch);
// The pointer let go of a UI_BOX_FLAG_DRAGGABLE box, or the drag was cancelled.
YAPI void ui_event_release(UI_ID id, b8 is_cancelled);
typedef enum E_UI_DRAG {
    UI_DRAG_STARTED = 0x01,  // pressed this frame
    UI_DRAG_HELD = 0x02,
    UI_DRAG_RELEASED = 0x04  // let go this frame
} E_UI_DRAG;
// How a UI_BOX_FLAG_DRAGGABLE box is being dragged: E_UI_DRAG flags, several at once when it was quick, or 0.
// out_point is where the pointer pressed it, in UI units, and out_moved how far it is from there now. Either may be 0.
YAPI u32 ui_box_drag(const UI_BOX* box, Vector2* out_point, Vector2* out_moved);
// The pointer is on this element of a menu, or on none of them (UI_ID_NONE).
YAPI void ui_event_hover(UI_ID id);
// A key pressed while an element that isn't a text input has focus, or for up and down also a text input.
YAPI void ui_event_box_key(UI_ID id, E_UI_KEY key);
// Raw local pointer events reported by a backend (HTML custom <canvas>).
YAPI void ui_event_pointer(UI_ID id, f32 x, f32 y, u32 buttons, u32 phase);
YAPI b8 ui_box_external_pointer(const UI_BOX* box, UI_EXTERNAL_POINTER* out_pointer);
// Viewport/element rectangle reported by a backend (HTML ResizeObserver).
YAPI void ui_event_rect(UI_ID id, UI_RECT rect);
// Mouse wheel delta reported by a backend (HTML wheel over draggable/zoomable widgets).
YAPI void ui_event_wheel(f32 delta);
// The UI_BOX_FLAG_ZOOM box that the next frame's wheel or pinch is over, reported by a backend.
YAPI void ui_event_zoom_over(UI_ID id);
// Whether dragging with it scrolls and holding it still is a long press: fingers, and hands in XR.
static inline b8 ui_pointer_drags_content(const UI_POINTER* pointer) {
    return pointer->type == UI_POINTER_TYPE_TOUCH || pointer->type == UI_POINTER_TYPE_HAND;
}
// Core-owned drag and drop with typed payloads.
// A finger picks it up by moving, or by holding still. Where it would scroll, moving scrolls instead.
YAPI b8 ui_drag_source(UI_BOX* box, u32 payload_type, u64 item_id, const char* preview_label);
YAPI b8 ui_drop_target(const UI_BOX* box, u32 accepted_type, u64* out_dropped_id);
YAPI const UI_DRAG_PAYLOAD* ui_drag_active(void);
// Whether something of this type is over the box now, to show that it would take it.
YAPI b8 ui_drop_target_is_over(const UI_BOX* box, u32 accepted_type);

// What ui_drag_out drags. Only read when it is picked up.
typedef struct UI_DRAG_OUT_CONTENT {
    // For other programs, which choose what they take and get a copy: full paths of files or folders, and text. Either may be 0.
    const char* const* files;
    u32 file_count;
    const char* text;
    // For ui_drop_target in the program's own windows. payload_type 0: none, and then ui_file_target takes the files there,
    // as from another program.
    u32 payload_type;
    u64 item_id;
    const char* label;  // shown beside the pointer; 0: the name of the first file
} UI_DRAG_OUT_CONTENT;
typedef enum E_UI_DRAG_OUT {
    UI_DRAG_OUT_ACTIVE = 0x01,     // being dragged
    // How it ended, told once, in the frame after:
    UI_DRAG_OUT_DROPPED = 0x02,    // on something of this program, or on a program that doesn't say what it did
    UI_DRAG_OUT_COPIED = 0x04,     // another program took a copy
    UI_DRAG_OUT_CANCELLED = 0x08,  // or let go where nothing took it
} E_UI_DRAG_OUT;
// As ui_drag_source, but the box can also be dragged to other programs, and to all windows of this one. Call it every frame.
// Returns E_UI_DRAG_OUT flags. On web, Android and macOS, and on Windows with a finger or pen, it stays inside the window.
YAPI u32 ui_drag_out(UI_BOX* box, const UI_DRAG_OUT_CONTENT* content);
// The page reports what happens to a UI_BOX_FLAG_DRAG_SOURCE box after ui_event_press, in window coordinates.
typedef enum E_UI_SOURCE_EVENT {
    UI_SOURCE_MOVED = 0,
    UI_SOURCE_HELD,      // a finger was held still, so it is picked up
    UI_SOURCE_RELEASED,  // over: the topmost box there, or UI_ID_NONE
    UI_SOURCE_CANCELLED
} E_UI_SOURCE_EVENT;
YAPI void ui_event_source(E_UI_SOURCE_EVENT event, UI_ID over, Vector2 point);

typedef enum E_UI_FILE_TARGET {
    UI_FILES_OVER = 0x01,    // files are being dragged over it
    UI_FILES_DROPPED = 0x02  // they were dropped on it this frame
} E_UI_FILE_TARGET;
// Makes a box take files that are dragged from another program, such as a file manager. Call it every frame, after the
// widget: ui_file_target(ui_last_box(), &files). A box with others in it takes them for all of these; the innermost one
// gets them. While they are over it, it has a border and a tint in the accent color.
// Returns E_UI_FILE_TARGET flags. out_files may be 0; when they were dropped it has their paths, valid until
// ui_end_frame. Nobody knows the names earlier, so check then whether they are of the right kind.
YAPI u32 ui_file_target(UI_BOX* box, UI_FILES* out_files);
// True once a widget took the files of this frame's UI_INPUT, dragged or dropped.
YAPI b8 ui_wants_files(void);
// For a backend that does its own hit-testing: the topmost box under the files that are being dragged, and whether they are
// over its UI at all.
YAPI void ui_event_files(UI_ID over, b8 is_on_ui);
// Answers what the pointer did with a short vibration, if it is a finger. For custom widgets: long presses that open a
// context menu or select a word, ui_drag_source, ui_drop_target, docking tabs, ui_slider_steps and ui_number_input do
// it themselves. At most one per frame, the strongest.
YAPI void ui_haptic(E_UI_HAPTIC haptic);
// True when the pointer is over a UI box (or dragging from one): the game should ignore it.
YAPI b8 ui_wants_pointer(void);
// True if the UI is at this point (UI units), as last drawn. Unlike ui_wants_pointer, this works for a finger that
// just landed.
YAPI b8 ui_contains_point(Vector2 point);
// For the inspector, from a backend that does its own hit-testing: the box under the pointer (UI_ID_NONE: none), and
// whether it was pressed there.
YAPI void ui_event_tool_pointer(UI_ID id, b8 is_clicked);
// Lets a backend that does its own hit-testing (HTML) report whether the pointer is over its UI.
YAPI void ui_pointer_external_set(b8 wants_pointer);
//END Interaction

//START Keyboard
// Keyboard input for the focused box, queued for the next frame. Platform keys are mapped to
// E_UI_KEY by the caller (ui_system); key repeats are sent as more presses.
YAPI void ui_event_key(E_UI_KEY key, u32 modifiers);
YAPI void ui_event_char(u32 codepoint);
YAPI void ui_event_paste(const char* text, u32 length);
// The focused box's whole text, as edited by a backend that edits it itself (an HTML <input>).
YAPI void ui_event_text_replace(const char* text, u32 length);
// What an input method (IME) is composing, for the focused text input: shown underlined at the caret until
// the finished text comes as characters. cursor is in bytes. Empty: nothing.
YAPI void ui_event_composition(const char* text, u32 length, u32 cursor);
// The focused text input, in UI units, for input methods and on-screen keyboards. False if nothing that is
// drawn by the engine takes text.
YAPI b8 ui_text_input_request_get(UI_TEXT_INPUT_REQUEST* out_request);
// True once after what the input method is composing was dropped: it must be told.
YAPI b8 ui_text_input_cancelled(void);
// How much of the bottom an on-screen keyboard covers, in UI units. The UI moves up to keep the caret visible.
YAPI void ui_keyboard_inset_set(f32 inset);
// Parts of the window's edges without widgets, such as a camera notch. Panels and windows start inside; call
// it before ui_begin_frame.
YAPI void ui_safe_area_set(UI_EDGES edges);
// This frame's keyboard events, in the order they happened.
YAPI const UI_KEY_EVENT* ui_key_events_get(u32* out_count);
// The text of a UI_KEY_EVENT_PASTE or UI_KEY_EVENT_REPLACE event.
YAPI const char* ui_key_event_text(const UI_KEY_EVENT* event);
// Gives a box keyboard focus (UI_ID_NONE: none). A press anywhere else takes it away.
YAPI void ui_focus_set(UI_ID id);
// Scrolls the boxes around a box so that it shows, once this frame is laid out. Moving focus with
// the keyboard or a gamepad does this by itself.
YAPI void ui_scroll_into_view(UI_ID id);

// Boxes made between these two are scrolled as before when they come back after not being built for some time, such as
// those of a tab. Not menus. The last UI_MAX_KEPT_SCROLLS that are gone are remembered. Can be nested.
YAPI void ui_scroll_keep_begin(void);
YAPI void ui_scroll_keep_end(void);
YAPI UI_ID ui_focus_get(void);
// Gives a box focus as if the keyboard had moved it there: in HTML panels too, and it is scrolled into view.
YAPI void ui_focus_move(UI_ID id);
// True when this key was pressed while the box has focus.
YAPI b8 ui_box_key_pressed(const UI_BOX* box, E_UI_KEY key);
// For lists and trees: the arrows, Home, End, Page Up, Page Down or Enter that was pressed while the list or a row in it has the
// focus, or UI_KEY_NONE. It keeps the focus then, also when the row isn't there anymore. takes_hover: it also gets the focus when
// the pointer moves over it and nothing is typed, so that nobody has to click first. Call it every frame that the list is built.
// @param out_is_adding Shift is held: the selection grows. May be 0.
YAPI E_UI_KEY ui_list_key(UI_BOX* list, b8 takes_hover, b8* out_is_adding);
// Gives a list the focus without a ring around it, such as after something in it was typed.
YAPI void ui_list_focus_set(UI_ID list_id);
// The arrows are for a list now, not for what else reads them.
YAPI b8 ui_list_is_focused(void);
// The row that a key goes to, for lists with columns (1: rows only). current: count if there is none yet. page: rows that fit.
YAPI u32 ui_list_step(E_UI_KEY key, u32 current, u32 count, u32 columns, u32 page);
// True when a UI box has keyboard focus or a popup is open: typing belongs to it, not to game keybinds.
YAPI b8 ui_wants_keyboard(void);
// Lets go of the keyboard: drops focus and closes popups that aren't modal. For when something outside
// this UI takes it.
YAPI void ui_keyboard_release(void);
// True when there is at least one enabled focusable box in the last frame's draw order.
YAPI b8 ui_has_focusable(void);
// Queues a focus navigation action (gamepad/keyboard) for the next frame.
YAPI void ui_nav_action(E_UI_NAV_ACTION action);
// The stick that scrolls around the focus, for the next ui_begin_frame: -1..1, right and up positive.
YAPI void ui_nav_scroll_set(Vector2 stick);
// True once after UI_NAV_CANCEL found nothing to go back from: the gamepad is the game's again.
YAPI b8 ui_nav_ended(void);
// Changes the tab of the tabs around a box, backwards or forwards. For a backend that moves the focus itself.
YAPI void ui_nav_tab_step(UI_ID id, b8 forward);
// Sets the hover/press/focus animation rate (per second).
YAPI void ui_transition_rate_set(f32 rate);
// Most recently created/touched box in this frame (for attaching tooltips).
YAPI UI_BOX* ui_last_box(void);
// For widgets made of several boxes: the one that a tooltip or a context menu goes on.
YAPI void ui_last_box_set(const UI_BOX* box);
// The box being filled, or 0.
YAPI UI_BOX* ui_box_parent(void);
// True when the current parent is inside the HTML tree (not RENDERED).
YAPI b8 ui_in_html_scope(void);
// Copies tooltip text into frame memory and attaches it to box.
YAPI void ui_box_tooltip_set(UI_BOX* box, const char* text);
// Popup/modal stack state. The ID is that of the popup's box, or of a box that holds both the popup
// and what opens it. Popups that aren't modal close on Escape and on a press outside that box, and
// every popup closes when the box is no longer built.
YAPI void ui_popup_open(UI_ID id);
YAPI void ui_popup_open_ex(UI_ID id, b8 modal);
YAPI void ui_popup_close(void);
YAPI UI_ID ui_popup_top(void);
YAPI b8 ui_popup_is_open(UI_ID id);
YAPI b8 ui_modal_is_active(void);
YAPI void ui_event_outside_click(void);
// Escape, from a backend: closes the top popup only.
YAPI void ui_event_popup_cancel(void);
YAPI b8 ui_outside_clicked(void);
//START Windows
// Makes a floating box a window: new ones are in front of the others, and a press on one brings it there.
YAPI void ui_window_register(UI_BOX* box);
// Brings the window that is this box, or that it is in, to the front.
YAPI void ui_window_raise_id(UI_ID id);
//END Windows
// Where the scrollbar of a scrolling box is. False if there is nothing to scroll.
YAPI b8 ui_scrollbar_get(const UI_BOX* box, E_UI_AXIS axis, UI_SCROLLBAR* out_scrollbar);
// Pointer capture & box-local pointer coordinates.
YAPI UI_ID ui_capture_get(void);
YAPI void ui_capture_set(UI_ID id);
YAPI Vector2 ui_box_local_pointer(const UI_BOX* box);
// Whether the user zooms this UI_BOX_FLAG_ZOOM box this frame, by touchpad pinch, wheel or two fingers.
YAPI b8 ui_box_zoom(const UI_BOX* box, UI_ZOOM* out_zoom);
// Undo edit lifecycle (one slider drag or text edit session = one undo step).
YAPI void ui_edit_begin(UI_ID id);
YAPI void ui_edit_commit(UI_ID id);
YAPI b8 ui_edit_is_active(UI_ID id);
//END Keyboard

//START Drawing order
// Boxes in draw order with their clip rectangles, from the last ui_end_frame.
YAPI const UI_DRAW_ITEM* ui_draw_order_get(u32* out_count);
//END Drawing order

//START IDs
YAPI void ui_push_id_u64(u64 value);
// What follows is keyed under this ID alone, whatever it is nested in, so it stays itself when it moves elsewhere.
YAPI void ui_push_id_absolute(UI_ID id);
YAPI void ui_push_id_str(const char* str);
YAPI void ui_pop_id(void);
// The ID a box with this label would get here and now.
YAPI UI_ID ui_id_from_label(const char* label);
// Bytes of the label to display: everything before "##".
YAPI u32 ui_label_display_length(const char* label);
//END IDs
