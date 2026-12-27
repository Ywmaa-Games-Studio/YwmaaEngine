#include "ui_widgets_internal.h"
#include "core/ystring.h"

//START Staying on the screen
// The screen without the safe area, which is where positions of windows start.
static Vector2 window_room(void) {
    const UI_BOX* root = ui_box_root();
    if (!root) return (Vector2){0};
    const UI_EDGES* safe = &root->layout.padding;
    return (Vector2){{{root->size[UI_AXIS_X].value - safe->left - safe->right, root->size[UI_AXIS_Y].value - safe->top - safe->bottom}}};
}

// 0: as wide as the content.
static f32 window_width_shown(const UI_WINDOW_CONFIG* config) {
    const f32 width = config->size ? config->size->x : 0.0f, room = window_room().x;
    return width > room && room > 0.0f ? room : width;
}

// All of its width is on the screen, and below its top there is room for UI_FIT_MIN_HEIGHT. The program's position
// stays as it is until the window is dragged, so it goes back there when the screen gets bigger again.
static Vector2 window_position_shown(const UI_WINDOW_CONFIG* config) {
    const Vector2 room = window_room();
    const f32 most_x = room.x - window_width_shown(config), most_y = room.y - UI_FIT_MIN_HEIGHT - ui_theme_get()->gap;
    return (Vector2){{{ui_clamp(config->position->x, 0.0f, most_x > 0.0f ? most_x : 0.0f), ui_clamp(config->position->y, 0.0f, most_y > 0.0f ? most_y : 0.0f)}}};
}
//END Staying on the screen

//START Resizing
#define RESIZE_CORNER 12.0f       // how much of an edge belongs to its corner
#define RESIZE_INSIDE 3.0f        // how far the edges that can be dragged reach into the window
#define RESIZE_OUTSIDE 5.0f       // and out of it
#define RESIZE_OUTSIDE_TOUCH 14.0f

// x, y: the edges it moves. -1: left or top, 1: right or bottom.
static void resize_handle_update(UI_CONTEXT* context, const UI_WINDOW_CONFIG* config, const UI_BOX* window, const UI_BOX* handle, i32 x, i32 y) {
    Vector2 moved;
    u32 drag = ui_box_drag(handle, 0, &moved);
    if (!drag) return;
    if (drag & UI_DRAG_STARTED) {
        *config->position = window_position_shown(config);
        context->drag_start = (UI_RECT){config->position->x, config->position->y, window->rect.w, window->rect.h};
    }
    const UI_RECT start = context->drag_start;
    f32 min_x = config->min_size.x > 0.0f ? config->min_size.x : 160.0f, min_y = config->min_size.y > 0.0f ? config->min_size.y : 80.0f;
    if (x) {
        f32 max = x < 0 ? start.x + start.w : window_room().x - start.x;
        config->size->x = ui_clamp(start.w + moved.x * (f32)x, min_x, max > min_x ? max : min_x);
        if (x < 0) config->position->x = start.x + start.w - config->size->x;
    }
    if (y) {
        // The title bar can't leave the screen, and neither can the lower edge.
        f32 max = y < 0 ? start.y + start.h : ui_height_below(start.y);
        config->size->y = ui_clamp(start.h + moved.y * (f32)y, min_y, max > min_y ? max : min_y);
        if (y < 0) config->position->y = start.y + start.h - config->size->y;
    }
}

// Three rows of three cells over the window. The outer cells hold a box that can be dragged and reaches a bit
// out of the window. Built like this, neither the engine's layout nor the browser needs to know the window's size.
static void resize_handles_build(UI_CONTEXT* context, const UI_WINDOW_CONFIG* config, const UI_BOX* window) {
    const f32 least = context->pointer.type == UI_POINTER_TYPE_TOUCH ? RESIZE_OUTSIDE_TOUCH : RESIZE_OUTSIDE;
    const f32 out = ui_handle_size(ui_theme_get(), RESIZE_INSIDE + least) - RESIZE_INSIDE;
    UI_BOX* cells = ui_box_begin("##resize", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_PASS_THROUGH);
    if (!cells) return;
    cells->layout.axis = UI_AXIS_Y;
    cells->layout.direction = UI_DIRECTION_LTR;  // x is left and right, also in an Arabic window
    cells->size[UI_AXIS_X] = cells->size[UI_AXIS_Y] = UI_GROW(1);
    for (i32 y = -1; y <= 1; ++y) {
        UI_BOX* row = ui_box_begin(0, UI_BOX_FLAG_PASS_THROUGH);
        row->layout.axis = UI_AXIS_X;
        row->size[UI_AXIS_X] = UI_GROW(1);
        row->size[UI_AXIS_Y] = y ? UI_FIXED(RESIZE_CORNER) : UI_GROW(1);
        for (i32 x = -1; x <= 1; ++x) {
            UI_BOX* cell = ui_box_begin(0, UI_BOX_FLAG_PASS_THROUGH);
            cell->size[UI_AXIS_X] = x ? UI_FIXED(RESIZE_CORNER) : UI_GROW(1);
            cell->size[UI_AXIS_Y] = UI_GROW(1);
            if (x || y) {
                UI_BOX* handle = ui_box_make("##handle", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_DRAGGABLE);
                const f32 inside = x && y ? RESIZE_CORNER * 0.75f : RESIZE_INSIDE;
                const i32 sides[2] = {x, y};
                f32 offsets[2] = {0.0f, 0.0f};
                for (u32 axis = 0; axis < 2; ++axis) {
                    handle->size[axis] = sides[axis] ? UI_FIXED(inside + out) : UI_GROW(1);
                    if (sides[axis]) offsets[axis] = sides[axis] < 0 ? -out : RESIZE_CORNER - inside;
                }
                handle->layout.float_offset = (Vector2){{{offsets[0], offsets[1]}}};
                handle->style.cursor = !y ? UI_CURSOR_RESIZE_HORIZONTAL : !x ? UI_CURSOR_RESIZE_VERTICAL : x == y ? UI_CURSOR_RESIZE_NWSE : UI_CURSOR_RESIZE_NESW;
                resize_handle_update(context, config, window, handle, x, y);
            }
            ui_box_end();
        }
        ui_box_end();
    }
    ui_box_end();
}
//END Resizing

//START Windows
static void title_bar_build(UI_CONTEXT* context, UI_BOX* window, const char* title, const UI_WINDOW_CONFIG* config) {
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* bar = ui_box_begin("##titlebar", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_DRAGGABLE);
    UI_SIGNAL signal = ui_box_signal(bar);
    bar->layout.axis = UI_AXIS_X;
    bar->layout.cross_align = UI_ALIGN_CENTER;
    bar->layout.gap = theme->gap;
    const f32 edge = ui_size_or(theme->gap_small * 0.5f, 6.0f);
    bar->layout.padding = ui_box_is_rtl(bar) ? (UI_EDGES){edge, edge, theme->padding, edge} : (UI_EDGES){theme->padding, edge, edge, edge};
    bar->size[UI_AXIS_Y].min = theme->icon_button_size;  // it is dragged
    bar->size[UI_AXIS_X] = UI_GROW(1);
    bar->style.background = theme->window_title_bg;
    bar->style.corner_radius = theme->corner_radius;

    UI_BOX* title_box = ui_box_make(0, 0);
    title_box->role = UI_ROLE_TEXT;
    title_box->size[UI_AXIS_X] = UI_GROW(1);
    title_box->style.text_color = theme->text;
    title_box->style.font_size = theme->font_size;
    title_box->style.text_max_lines = 1;
    ui_box_text_set_n(title_box, title, ui_label_display_length(title));
    window->aria_label = title_box->text_length ? title_box->text : 0;

    if (config->open) {
        UI_BOX* close = ui_box_make("##close", UI_BOX_FLAG_CLICKABLE | (config->is_tool ? 0 : UI_BOX_FLAG_FOCUSABLE));
        close->role = UI_ROLE_BUTTON;
        ui_close_button_style(close);
        if (ui_box_signal(close).clicked) *config->open = false;
    }
    ui_box_end();

    Vector2* position = config->position;
    if (!position) return;
    f32 dx = 0.0f, dy = 0.0f;
    if (ui_box_external_drag(bar, &dx, &dy)) {
        if (context->window_drag_id != bar->id) *position = window_position_shown(config);
        context->window_drag_id = bar->id;
        position->x += dx;
        position->y += dy;
    } else if (signal.press_started) {
        *position = window_position_shown(config);
        context->window_drag_id = bar->id;
        context->window_drag_last_pointer = context->pointer.position;
    } else if (context->window_drag_id == bar->id) {
        if (signal.pressed) {
            position->x += context->pointer.position.x - context->window_drag_last_pointer.x;
            position->y += context->pointer.position.y - context->window_drag_last_pointer.y;
            context->window_drag_last_pointer = context->pointer.position;
        } else {
            *position = window_position_shown(config);  // it may have been dragged further than it can go
            context->window_drag_id = UI_ID_NONE;
        }
    }
}

b8 ui_window_begin_ex(const char* title, const UI_WINDOW_CONFIG* config) {
    const UI_THEME* theme = ui_theme_get();
    UI_CONTEXT* context = ui_context_get_current();
    if (!context || !config || (config->open && !*config->open)) return false;
    if (ui_backend_resolve(UI_BACKEND_AUTO) == UI_BACKEND_HTML) ui_html_scope_begin();
    UI_BOX* window = ui_box_begin(config->key ? config->key : title, UI_BOX_FLAG_FLOATING);
    if (!window) {
        ui_html_scope_end();
        return false;
    }
    if (config->is_tool) {
        window->flags |= UI_BOX_FLAG_TOPMOST;
        window->layout.direction = UI_DIRECTION_LTR;
        if (ui_in_html_scope()) window->layout.float_anchor = UI_FLOAT_WINDOW;  // the browser's top layer, where popups are
        context->tool_id = window->id;
    } else {
        ui_window_register(window);
    }
    window->aria = UI_ARIA_DIALOG;
    window->layout.axis = UI_AXIS_Y;
    window->style.background = theme->panel_background;
    window->style.border_color = theme->panel_border;
    window->style.border_width = theme->border_width;
    window->style.corner_radius = theme->corner_radius * 1.25f;
    window->style.shadow = theme->window_shadow;

    title_bar_build(context, window, title, config);
    if (config->is_resizable && config->size && config->position) resize_handles_build(context, config, window);

    b8 is_centered = config->is_centered && !config->position;
    window->layout.float_offset = config->position ? window_position_shown(config) : (is_centered ? (Vector2){{{0.0f, 0.0f}}} : (Vector2){{{100.0f, 100.0f}}});
    if (is_centered) window->layout.float_x = window->layout.float_y = UI_FLOAT_CENTER;
    b8 has_height = config->size && config->size->y > 0.0f;
    if (config->size && config->size->x > 0.0f) window->size[UI_AXIS_X] = UI_FIXED(window_width_shown(config));
    if (is_centered && config->size && config->size->x > 0.0f) {  // not wider than the screen
        window->size[UI_AXIS_X] = UI_GROW(1);
        window->size[UI_AXIS_X].max = config->size->x;
    }
    if (has_height) window->size[UI_AXIS_Y] = UI_FIXED(config->size->y);
    window->size[UI_AXIS_Y].max = ui_height_below(window->layout.float_offset.y);

    // Scrolls when the window has no room for it.
    UI_BOX* body = ui_box_begin("##body", UI_BOX_FLAG_SCROLL_Y | UI_BOX_FLAG_CLIP);
    if (body) {
        body->layout.axis = UI_AXIS_Y;
        body->layout.gap = theme->gap;
        body->layout.padding = UI_EDGES_ALL(theme->padding);
        ui_scrollbar_padding_set(body, UI_SCROLLBAR_PADDING);
        body->size[UI_AXIS_X] = UI_GROW(1);
        if (has_height) body->size[UI_AXIS_Y] = UI_GROW(1);
    }
    return true;
}

b8 ui_window_begin(const char* title, Vector2* position, Vector2* size, b8* open) {
    return ui_window_begin_ex(title, &(UI_WINDOW_CONFIG){.position = position, .size = size, .open = open});
}

void ui_window_end(void) {
    ui_box_end();  // body
    ui_box_end();  // window
    ui_html_scope_end();
}

void ui_window_raise(const char* title) {
    b8 is_html = ui_backend_resolve(UI_BACKEND_AUTO) == UI_BACKEND_HTML && ui_html_scope_begin();
    ui_window_raise_id(ui_id_from_label(title));
    if (is_html) ui_html_scope_end();
}
//END Windows

//START Toasts
#define TOAST_FADE 0.2f  // seconds

static b8 is_same_text(const char* a, const char* b) {
    while (*a && *a == *b) a++, b++;
    return *a == *b;
}

// Toasts are built at the end of the frame, and look like the place that asked for them.
static void toast_theme_set(const UI_CONTEXT* context, UI_TOAST* toast) {
    toast->has_theme = context->theme_depth > 0;
    if (toast->has_theme) toast->theme = *ui_theme_get();
}

void ui_toast(E_UI_TOAST kind, const char* text, f32 seconds) {
    UI_CONTEXT* context = ui_context_get_current();
    if (!context || !text) return;
    if (seconds <= 0.0f) seconds = 4.0f;
    char cut[UI_MAX_TOAST_TEXT];
    u32 length = 0;
    for (; text[length] && length + 1 < sizeof(cut); ++length) cut[length] = text[length];
    if (text[length]) {
        while (length > 0 && ((u8)text[length] & 0xC0) == 0x80) length--;  // whole characters only
    }
    cut[length] = 0;

    // The same again: it stays longer.
    UI_TOAST* last = context->toast_count ? &context->toasts[context->toast_count - 1] : 0;
    if (last && last->kind == (u32)kind && is_same_text(last->text, cut)) {
        last->end = context->time + seconds;
        toast_theme_set(context, last);
        return;
    }
    if (context->toast_count == UI_MAX_TOASTS) {
        for (u32 i = 1; i < UI_MAX_TOASTS; ++i) context->toasts[i - 1] = context->toasts[i];
        context->toast_count--;
    }
    UI_TOAST* toast = &context->toasts[context->toast_count++];
    *toast = (UI_TOAST){.number = ++context->toast_number, .kind = (u32)kind, .start = context->time, .end = context->time + seconds};
    toast_theme_set(context, toast);
    for (u32 i = 0; i <= length; ++i) toast->text[i] = cut[i];
}

// True when it was clicked.
static b8 toast_build(const UI_TOAST* toast, f32 alpha, f32 width) {
    const UI_THEME* theme = ui_theme_get();
    static const char* const icons[] = {UI_ICON_INFO, UI_ICON_CIRCLE_CHECK, UI_ICON_TRIANGLE_ALERT, UI_ICON_CIRCLE_X};
    static const char* const letters[] = {"i", "+", "!", "x"};
    const Color colors[] = {theme->accent, {{{0.25f, 0.70f, 0.40f, 1.0f}}}, {{{0.93f, 0.66f, 0.20f, 1.0f}}}, {{{0.90f, 0.33f, 0.33f, 1.0f}}}};
    const u32 kind = toast->kind < UI_TOAST_COUNT ? toast->kind : UI_TOAST_INFO;
    UI_BOX* box = ui_box_begin("##toast", UI_BOX_FLAG_CLICKABLE);
    if (!box) return false;
    box->role = UI_ROLE_BUTTON;
    box->aria = kind == UI_TOAST_ERROR ? UI_ARIA_ALERT : UI_ARIA_STATUS;
    box->aria_label = toast->text;
    box->layout.axis = UI_AXIS_X;
    box->layout.gap = theme->gap;
    box->layout.cross_align = UI_ALIGN_CENTER;
    box->layout.padding = UI_EDGES_ALL(theme->padding);
    box->size[UI_AXIS_X] = UI_FIXED(width);
    ui_box_opacity_set(box, alpha);
    box->style.background = ui_color_lerp(theme->tooltip_bg, theme->button_hot, box->hot_t * 0.5f);
    box->style.border_color = colors[kind];
    box->style.border_width = theme->border_width;
    box->style.corner_radius = theme->corner_radius;
    box->style.shadow = theme->popup_shadow;
    ui_part_icon(icons[kind], letters[kind], colors[kind], ui_size_or(theme->icon_size, theme->font_size * 1.1f));
    UI_BOX* text = ui_part_text(toast->text, (u32)string_length(toast->text), theme->button_text, ui_text_normal(theme, 0.95f));
    if (text) text->size[UI_AXIS_X] = UI_GROW(1);
    ui_part_icon(UI_ICON_X, "x", theme->text_muted, ui_size_or(theme->icon_size, theme->font_size * 0.9f));
    ui_box_end();
    return ui_box_signal(box).clicked;
}

void ui_toasts_build(void) {
    UI_CONTEXT* context = ui_context_get_current();
    if (!context || !context->toast_count) return;
    u32 count = 0;
    for (u32 i = 0; i < context->toast_count; ++i) {
        if (context->toasts[i].end > context->time) context->toasts[count++] = context->toasts[i];
    }
    context->toast_count = count;
    if (!count) return;

    if (ui_backend_resolve(UI_BACKEND_AUTO) == UI_BACKEND_HTML) ui_html_scope_begin();
    const UI_BOX* root = ui_box_root();
    f32 room = root ? root->size[UI_AXIS_X].value - root->layout.padding.left - root->layout.padding.right - 32.0f : 320.0f;
    UI_BOX* column = ui_box_begin("##toasts", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_TOPMOST | UI_BOX_FLAG_PASS_THROUGH);
    if (column) {
        column->layout.axis = UI_AXIS_Y;
        column->layout.gap = ui_theme_get()->gap;
        column->layout.padding = UI_EDGES_ALL(16.0f);
        column->layout.float_anchor = UI_FLOAT_WINDOW;
        column->layout.float_x = UI_FLOAT_END;
        column->layout.float_y = UI_FLOAT_BOTTOM;
        for (u32 i = 0; i < count; ++i) {
            UI_TOAST* toast = &context->toasts[i];
            f32 age = (f32)(context->time - toast->start), left = (f32)(toast->end - context->time);
            const f32 fade = ui_motion_is_reduced() ? 0.0f : TOAST_FADE;
            f32 alpha = fade > 0.0f ? ui_clamp((age < left ? age : left) / fade, 0.0f, 1.0f) : 1.0f;
            ui_redraw_after(age < fade || left < fade ? 0.0f : left - fade);
            ui_push_id_u64(toast->number);
            if (toast->has_theme) ui_theme_push(&toast->theme);
            if (toast_build(toast, alpha, room < 340.0f ? room : 340.0f)) toast->end = context->time;
            if (toast->has_theme) ui_theme_pop();
            ui_pop_id();
        }
        ui_box_end();
    }
    ui_html_scope_end();
}
//END Toasts

//START Windows of the system
#define SYSTEM_EDGE 6.0f  // how thick the edges are that resize a window

b8 ui_system_title_bar(const UI_WINDOWS* windows, const char* title, b8 is_rtl) {
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* bar = ui_box_begin("##title_bar", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_DRAGGABLE);
    bar->layout.axis = UI_AXIS_X;
    bar->layout.cross_align = UI_ALIGN_CENTER;
    bar->layout.gap = ui_size_or(theme->gap_small, 6.0f);
    bar->layout.padding = (UI_EDGES){14.0f, 4.0f, 14.0f, 4.0f};
    bar->layout.direction = is_rtl ? UI_DIRECTION_RTL : UI_DIRECTION_LTR;
    bar->size[UI_AXIS_X] = UI_GROW(1);
    bar->style.background = theme->window_title_bg;
    Vector2 point, moved;
    const u32 drag = ui_box_drag(bar, &point, &moved);
    if ((drag & UI_DRAG_HELD) && moved.x * moved.x + moved.y * moved.y > 4.0f) windows->move_begin(windows->user_data);
    ui_part_text(title, (u32)string_length(title), theme->text, ui_text_normal(theme, 0.9f));
    UI_BOX* space = ui_box_make("##space", UI_BOX_FLAG_PASS_THROUGH);
    space->size[UI_AXIS_X] = UI_GROW(1);
    const b8 is_closed = ui_icon_button("##close", UI_ICON_X, "x");
    ui_box_end();
    return is_closed;
}

void ui_system_edges(const UI_WINDOWS* windows, Vector2 size) {
    static const struct { const char* label; u32 edges; E_UI_CURSOR cursor; } places[8] = {
        {"##edge_left", UI_WINDOW_EDGE_LEFT, UI_CURSOR_RESIZE_HORIZONTAL}, {"##edge_right", UI_WINDOW_EDGE_RIGHT, UI_CURSOR_RESIZE_HORIZONTAL},
        {"##edge_top", UI_WINDOW_EDGE_TOP, UI_CURSOR_RESIZE_VERTICAL}, {"##edge_bottom", UI_WINDOW_EDGE_BOTTOM, UI_CURSOR_RESIZE_VERTICAL},
        // The corners are on top.
        {"##edge_top_left", UI_WINDOW_EDGE_TOP | UI_WINDOW_EDGE_LEFT, UI_CURSOR_RESIZE_NWSE},
        {"##edge_bottom_right", UI_WINDOW_EDGE_BOTTOM | UI_WINDOW_EDGE_RIGHT, UI_CURSOR_RESIZE_NWSE},
        {"##edge_top_right", UI_WINDOW_EDGE_TOP | UI_WINDOW_EDGE_RIGHT, UI_CURSOR_RESIZE_NESW},
        {"##edge_bottom_left", UI_WINDOW_EDGE_BOTTOM | UI_WINDOW_EDGE_LEFT, UI_CURSOR_RESIZE_NESW},
    };
    const f32 edge_size = ui_handle_size(ui_theme_get(), SYSTEM_EDGE * 2.0f) * 0.5f;  // all of it is inside the window
    ui_root_scope_begin();
    for (u32 i = 0; i < 8; ++i) {
        const u32 edges = places[i].edges;
        const f32 thick = i < 4 ? edge_size : edge_size * 2.0f;
        const b8 has_x = (edges & (UI_WINDOW_EDGE_LEFT | UI_WINDOW_EDGE_RIGHT)) != 0, has_y = (edges & (UI_WINDOW_EDGE_TOP | UI_WINDOW_EDGE_BOTTOM)) != 0;
        UI_BOX* edge = ui_box_make(places[i].label, UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_DRAGGABLE | UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_TOPMOST);
        edge->layout.float_anchor = UI_FLOAT_WINDOW;
        edge->layout.float_offset = (Vector2){{{edges & UI_WINDOW_EDGE_RIGHT ? size.x - thick : 0.0f, edges & UI_WINDOW_EDGE_BOTTOM ? size.y - thick : 0.0f}}};
        edge->size[UI_AXIS_X] = UI_FIXED(has_x ? thick : size.x);
        edge->size[UI_AXIS_Y] = UI_FIXED(has_y ? thick : size.y);
        edge->style.cursor = places[i].cursor;
        if (ui_box_signal(edge).press_started) windows->resize_begin(windows->user_data, edges);
    }
    ui_root_scope_end();
}
//END Windows of the system
