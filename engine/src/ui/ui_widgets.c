#include "ui_widgets.h"
#include "ui_text_edit.h"

UI_THEME ui_theme_default_dark(void) {
    return (UI_THEME){
        .panel_background = {{{0.11f, 0.12f, 0.14f, 0.94f}}},
        .panel_border = {{{1.0f, 1.0f, 1.0f, 0.10f}}},
        .text = {{{0.92f, 0.93f, 0.95f, 1.0f}}},
        .text_muted = {{{0.62f, 0.66f, 0.72f, 1.0f}}},
        .accent = {{{0.30f, 0.56f, 0.96f, 1.0f}}},
        .accent_hot = {{{0.40f, 0.64f, 1.0f, 1.0f}}},
        .accent_active = {{{0.22f, 0.45f, 0.84f, 1.0f}}},
        .button = {{{0.22f, 0.25f, 0.31f, 1.0f}}},
        .button_hot = {{{0.29f, 0.34f, 0.44f, 1.0f}}},
        .button_active = {{{0.17f, 0.19f, 0.25f, 1.0f}}},
        .button_text = {{{0.96f, 0.97f, 1.0f, 1.0f}}},
        .button_border = {{{1.0f, 1.0f, 1.0f, 0.14f}}},
        .input = {{{0.06f, 0.07f, 0.08f, 1.0f}}},
        .input_border = {{{1.0f, 1.0f, 1.0f, 0.18f}}},
        .input_border_focus = {{{0.40f, 0.62f, 1.0f, 1.0f}}},
        .checkbox_bg = {{{0.07f, 0.08f, 0.10f, 1.0f}}},
        .checkbox_check = {{{0.36f, 0.62f, 1.0f, 1.0f}}},
        .slider_track = {{{0.06f, 0.07f, 0.09f, 1.0f}}},
        .slider_fill = {{{0.30f, 0.56f, 0.96f, 1.0f}}},
        .slider_thumb = {{{0.94f, 0.96f, 1.0f, 1.0f}}},
        .scrollbar_track = {{{1.0f, 1.0f, 1.0f, 0.05f}}},
        .scrollbar_thumb = {{{1.0f, 1.0f, 1.0f, 0.24f}}},
        .tab_active = {{{0.18f, 0.22f, 0.29f, 1.0f}}},
        .tooltip_bg = {{{0.05f, 0.06f, 0.08f, 0.96f}}},
        .window_title_bg = {{{0.15f, 0.17f, 0.22f, 1.0f}}},
        .focus_ring = {{{0.43f, 0.66f, 1.0f, 1.0f}}},
        .font_size = 18.0f,
        .padding = 12.0f,
        .gap = 8.0f,
        .corner_radius = 6.0f,
        .border_width = 1.0f,
        .transition_rate = 15.0f,
    };
}

UI_THEME ui_theme_default_light(void) {
    return (UI_THEME){
        .panel_background = {{{0.95f, 0.96f, 0.98f, 0.96f}}},
        .panel_border = {{{0.10f, 0.12f, 0.16f, 0.14f}}},
        .text = {{{0.11f, 0.13f, 0.16f, 1.0f}}},
        .text_muted = {{{0.38f, 0.42f, 0.48f, 1.0f}}},
        .accent = {{{0.18f, 0.46f, 0.90f, 1.0f}}},
        .accent_hot = {{{0.24f, 0.53f, 0.96f, 1.0f}}},
        .accent_active = {{{0.13f, 0.36f, 0.76f, 1.0f}}},
        .button = {{{0.87f, 0.89f, 0.93f, 1.0f}}},
        .button_hot = {{{0.81f, 0.84f, 0.90f, 1.0f}}},
        .button_active = {{{0.74f, 0.78f, 0.85f, 1.0f}}},
        .button_text = {{{0.10f, 0.12f, 0.16f, 1.0f}}},
        .button_border = {{{0.10f, 0.12f, 0.16f, 0.18f}}},
        .input = {{{1.0f, 1.0f, 1.0f, 1.0f}}},
        .input_border = {{{0.10f, 0.12f, 0.16f, 0.24f}}},
        .input_border_focus = {{{0.18f, 0.46f, 0.90f, 1.0f}}},
        .checkbox_bg = {{{1.0f, 1.0f, 1.0f, 1.0f}}},
        .checkbox_check = {{{0.18f, 0.46f, 0.90f, 1.0f}}},
        .slider_track = {{{0.82f, 0.85f, 0.89f, 1.0f}}},
        .slider_fill = {{{0.18f, 0.46f, 0.90f, 1.0f}}},
        .slider_thumb = {{{0.18f, 0.46f, 0.90f, 1.0f}}},
        .scrollbar_track = {{{0.0f, 0.0f, 0.0f, 0.05f}}},
        .scrollbar_thumb = {{{0.0f, 0.0f, 0.0f, 0.24f}}},
        .tab_active = {{{0.82f, 0.86f, 0.93f, 1.0f}}},
        .tooltip_bg = {{{0.14f, 0.16f, 0.20f, 0.96f}}},
        .window_title_bg = {{{0.88f, 0.90f, 0.94f, 1.0f}}},
        .focus_ring = {{{0.18f, 0.46f, 0.90f, 1.0f}}},
        .font_size = 18.0f,
        .padding = 12.0f,
        .gap = 8.0f,
        .corner_radius = 6.0f,
        .border_width = 1.0f,
        .transition_rate = 15.0f,
    };
}

static UI_THEME g_theme;
static b8 g_theme_initialized = false;
static u32 g_theme_version = 1;

static void theme_ensure(void) {
    if (!g_theme_initialized) {
        g_theme = ui_theme_default_dark();
        g_theme_initialized = true;
    }
}

const UI_THEME* ui_theme_get(void) {
    theme_ensure();
    return &g_theme;
}

void ui_theme_set(const UI_THEME* theme) {
    if (!theme) return;
    g_theme = *theme;
    g_theme_initialized = true;
    g_theme_version++;
    if (ui_context_get_current()) ui_transition_rate_set(g_theme.transition_rate);
}

u32 ui_theme_version_get(void) {
    return g_theme_version;
}

static Color color_lerp(Color a, Color b, f32 t) {
    return (Color){{{a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t}}};
}

//START Containers
UI_BOX* ui_panel_begin(const char* label, const UI_PANEL_CONFIG* config) {
    theme_ensure();
    if (ui_backend_resolve(config ? config->backend : UI_BACKEND_AUTO) == UI_BACKEND_HTML) {
        ui_html_scope_begin();  // false when nested: the panel stays in its parent's tree
    }
    UI_BOX* box = ui_box_begin(label, 0);
    if (!box) {
        ui_html_scope_end();
        return 0;
    }
    box->layout.axis = UI_AXIS_Y;
    box->layout.gap = g_theme.gap;
    box->layout.padding = UI_EDGES_ALL(g_theme.padding);
    box->style.background = g_theme.panel_background;
    box->style.border_color = g_theme.panel_border;
    box->style.border_width = g_theme.border_width;
    box->style.corner_radius = g_theme.corner_radius * 1.5f;
    return box;
}

void ui_panel_end(void) {
    ui_box_end();
    ui_html_scope_end();  // only pops if this panel opened the HTML scope
}

UI_BOX* ui_column_begin(const char* label) {
    theme_ensure();
    UI_BOX* box = ui_box_begin(label, 0);
    if (!box) return 0;
    box->layout.axis = UI_AXIS_Y;
    box->layout.gap = g_theme.gap;
    return box;
}

void ui_column_end(void) { ui_box_end(); }

UI_BOX* ui_row_begin(const char* label) {
    theme_ensure();
    UI_BOX* box = ui_box_begin(label, 0);
    if (!box) return 0;
    box->layout.axis = UI_AXIS_X;
    box->layout.gap = g_theme.gap;
    return box;
}

void ui_row_end(void) { ui_box_end(); }
//END Containers

//START Content
static UI_BOX* text_box(const char* text) {
    theme_ensure();
    UI_BOX* box = ui_box_make(0, 0);
    if (!box) return 0;
    box->role = UI_ROLE_TEXT;
    box->style.text_color = g_theme.text;
    box->style.font_size = g_theme.font_size;
    ui_box_text_set(box, text);
    return box;
}

UI_BOX* ui_label(const char* text) {
    return text_box(text);
}

UI_BOX* ui_paragraph(const char* text) {
    UI_BOX* box = text_box(text);
    if (!box) return 0;
    // GROW on both axes: in a column it stretches across (and wraps); in a row it shares the width.
    box->size[UI_AXIS_X] = UI_GROW(1);
    return box;
}

b8 ui_button(const char* label) {
    theme_ensure();
    UI_BOX* box = ui_box_make(label, UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    if (!box) return false;
    UI_SIGNAL signal = ui_box_signal(box);
    box->role = UI_ROLE_BUTTON;
    box->layout.padding = (UI_EDGES){g_theme.padding, g_theme.padding * 0.5f, g_theme.padding, g_theme.padding * 0.5f};
    Color background = color_lerp(g_theme.button, g_theme.button_hot, box->hot_t);
    box->style.background = color_lerp(background, g_theme.button_active, box->active_t);
    box->style.border_color = g_theme.button_border;
    box->style.border_width = g_theme.border_width;
    box->style.corner_radius = g_theme.corner_radius;
    box->style.text_color = g_theme.button_text;
    box->style.font_size = g_theme.font_size;
    ui_box_text_set_n(box, label, ui_label_display_length(label));
    return signal.clicked;
}
//START Text input
static u32 buffer_length(const char* buffer, u32 capacity) {
    u32 length = 0;
    while (length + 1 < capacity && buffer[length]) length++;
    return length;
}

// Puts the caret at the pointer.
static u32 text_input_hit(UI_CONTEXT* context, const UI_BOX* box, const UI_TEXT_EDIT_BUFFER* edit, f32 scroll) {
    if (!context->config.text_hit) return edit->length;
    f32 border = box->style.border_width;
    f32 content_left = box->rect.x + border + box->layout.padding.left;
    f32 content_width = box->rect.w - border * 2.0f - box->layout.padding.left - box->layout.padding.right;
    return context->config.text_hit(context->config.platform_user_data, edit->text, edit->length, box->style.font_size,
                                     content_width, scroll, context->input.pointer.x - content_left);
}

static void text_input_copy(UI_CONTEXT* context, const UI_TEXT_EDIT_BUFFER* edit, const UI_TEXT_EDIT_STATE* state) {
    u32 start, end;
    if (!ui_text_edit_selection(state, &start, &end) || !context->config.clipboard_set) return;
    context->config.clipboard_set(context->config.platform_user_data, edit->text + start, end - start);
}

// Applies this frame's keys. Returns E_UI_TEXT_INPUT_RESULT flags.
static u32 text_input_keys(UI_CONTEXT* context, UI_BOX* box, UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state) {
    u32 result = 0;
    u32 count;
    const UI_KEY_EVENT* events = ui_key_events_get(&count);
    for (u32 i = 0; i < count && context->focused_id == box->id; ++i) {
        const UI_KEY_EVENT* event = &events[i];
        UI_TEXT_EDIT_STATE before = *state;
        b8 changed = false;
        if (event->type == UI_KEY_EVENT_CHAR) {
            char bytes[4];
            u32 cp = event->codepoint, n;
            if (cp < 0x80) bytes[0] = (char)cp, n = 1;
            else if (cp < 0x800) bytes[0] = (char)(0xC0 | (cp >> 6)), bytes[1] = (char)(0x80 | (cp & 0x3F)), n = 2;
            else if (cp < 0x10000) bytes[0] = (char)(0xE0 | (cp >> 12)), bytes[1] = (char)(0x80 | ((cp >> 6) & 0x3F)), bytes[2] = (char)(0x80 | (cp & 0x3F)), n = 3;
            else bytes[0] = (char)(0xF0 | (cp >> 18)), bytes[1] = (char)(0x80 | ((cp >> 12) & 0x3F)), bytes[2] = (char)(0x80 | ((cp >> 6) & 0x3F)), bytes[3] = (char)(0x80 | (cp & 0x3F)), n = 4;
            changed = ui_text_edit_insert(edit, state, bytes, n);
        } else if (event->type == UI_KEY_EVENT_PASTE) {
            changed = ui_text_edit_insert(edit, state, ui_key_event_text(event), event->text_length);
        } else if (event->type == UI_KEY_EVENT_REPLACE) {
            const char* text = ui_key_event_text(event);
            b8 same = event->text_length == edit->length;
            for (u32 b = 0; same && b < edit->length; ++b) same = text[b] == edit->text[b];
            if (!same) {
                ui_text_edit_select_all(edit, state);
                ui_text_edit_delete(edit, state, UI_TEXT_MOVE_PREVIOUS);
                ui_text_edit_insert(edit, state, text, event->text_length);
                changed = true;
            }
        } else if (event->type == UI_KEY_EVENT_KEY) {
            b8 shift = (event->modifiers & UI_MODIFIER_SHIFT) != 0;
            b8 word = (event->modifiers & UI_MODIFIER_WORD) != 0;
            b8 shortcut = (event->modifiers & UI_MODIFIER_SHORTCUT) != 0;
            switch (event->key) {
                case UI_KEY_LEFT:
                case UI_KEY_RIGHT: {
                    // Arrows go the way they point: in a right-to-left field, Left moves forward.
                    b8 forward = (event->key == UI_KEY_RIGHT) != ui_text_edit_is_rtl(edit);
                    E_UI_TEXT_MOVE move = forward ? (word ? UI_TEXT_MOVE_WORD_NEXT : UI_TEXT_MOVE_NEXT)
                                                  : (word ? UI_TEXT_MOVE_WORD_PREVIOUS : UI_TEXT_MOVE_PREVIOUS);
                    ui_text_edit_move(edit, state, move, shift);
                } break;
                case UI_KEY_UP:
                case UI_KEY_HOME: ui_text_edit_move(edit, state, UI_TEXT_MOVE_START, shift); break;
                case UI_KEY_DOWN:
                case UI_KEY_END: ui_text_edit_move(edit, state, UI_TEXT_MOVE_END, shift); break;
                case UI_KEY_BACKSPACE: changed = ui_text_edit_delete(edit, state, word ? UI_TEXT_MOVE_WORD_PREVIOUS : UI_TEXT_MOVE_PREVIOUS); break;
                case UI_KEY_DELETE: changed = ui_text_edit_delete(edit, state, word ? UI_TEXT_MOVE_WORD_NEXT : UI_TEXT_MOVE_NEXT); break;
                case UI_KEY_ENTER: result |= UI_TEXT_INPUT_SUBMITTED; break;
                case UI_KEY_ESCAPE: ui_focus_set(UI_ID_NONE); break;
                case UI_KEY_A:
                    if (shortcut) ui_text_edit_select_all(edit, state);
                    break;
                case UI_KEY_C:
                    if (shortcut) text_input_copy(context, edit, state);
                    break;
                case UI_KEY_X:
                    if (shortcut) {
                        text_input_copy(context, edit, state);
                        u32 start, end;
                        if (ui_text_edit_selection(state, &start, &end)) changed = ui_text_edit_delete(edit, state, UI_TEXT_MOVE_PREVIOUS);
                    }
                    break;
                case UI_KEY_V:
                    if (shortcut && context->config.clipboard_request) context->config.clipboard_request(context->config.platform_user_data);
                    break;
                default: break;
            }
        }
        if (changed) result |= UI_TEXT_INPUT_CHANGED;
        if (changed || state->cursor != before.cursor || state->anchor != before.anchor) context->caret_time = 0.0f;
    }
    return result;
}

u32 ui_text_input(const char* label, char* buffer, u32 capacity) {
    theme_ensure();
    UI_CONTEXT* context = ui_context_get_current();
    UI_BOX* box = ui_box_make(label, UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    if (!context || !box || box->id == UI_ID_NONE || !buffer || capacity == 0) return 0;
    UI_SIGNAL signal = ui_box_signal(box);

    box->role = UI_ROLE_TEXT_INPUT;
    box->size[UI_AXIS_X] = UI_GROW(1);
    box->layout.padding = (UI_EDGES){g_theme.padding * 0.75f, g_theme.padding * 0.5f, g_theme.padding * 0.75f, g_theme.padding * 0.5f};
    box->style.background = g_theme.input;
    box->style.border_width = g_theme.border_width;
    box->style.corner_radius = g_theme.corner_radius;
    box->style.text_color = g_theme.text;
    box->style.font_size = g_theme.font_size;

    buffer[capacity - 1] = 0;
    UI_TEXT_EDIT_BUFFER edit = {buffer, buffer_length(buffer, capacity), capacity};
    u32 result = 0;

    // A press focuses the field and puts the caret there; dragging selects.
    if (signal.press_started) {
        b8 was_focused = context->focused_id == box->id;
        u32 offset = text_input_hit(context, box, &edit, was_focused ? context->focus_scroll : 0.0f);
        ui_focus_set(box->id);
        ui_text_edit_set_cursor(&edit, &context->focus_edit, offset, false);
        context->caret_time = 0.0f;
    } else if (signal.pressed && context->focused_id == box->id) {
        u32 offset = text_input_hit(context, box, &edit, context->focus_scroll);
        if (offset != context->focus_edit.cursor) {
            ui_text_edit_set_cursor(&edit, &context->focus_edit, offset, true);
            context->caret_time = 0.0f;
        }
    }

    if (context->focused_id == box->id) {
        ui_text_edit_clamp(&edit, &context->focus_edit);  // the app may have changed the text
        result = text_input_keys(context, box, &edit, &context->focus_edit);
    }
    box->style.border_color = context->focused_id == box->id ? g_theme.input_border_focus : g_theme.input_border;
    ui_box_text_set_n(box, buffer, edit.length);
    return result;
}
//END Text input

//START Controls
b8 ui_checkbox(const char* label, b8* value) {
    theme_ensure();
    UI_BOX* box = ui_box_make(label, UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    if (!box || !value) return false;
    UI_SIGNAL signal = ui_box_signal(box);
    b8 changed = false;
    f32 ext = 0.0f;
    if (ui_box_external_value(box, &ext)) {
        b8 next = ext > 0.5f;
        if (next != *value) {
            *value = next;
            changed = true;
        }
    } else if (signal.clicked) {
        *value = !*value;
        changed = true;
    }

    box->role = UI_ROLE_CHECKBOX;
    box->layout.padding = (UI_EDGES){0.0f, 2.0f, 0.0f, 2.0f};
    box->style.background = g_theme.checkbox_bg;
    box->style.border_color = *value ? g_theme.checkbox_check : g_theme.input_border;
    box->style.border_width = g_theme.border_width;
    box->style.corner_radius = g_theme.corner_radius * 0.5f;
    box->style.text_color = g_theme.text;
    box->style.font_size = g_theme.font_size;
    box->value.kind = UI_VALUE_CHECKED;
    box->value.checked = *value;
    ui_box_text_set_n(box, label, ui_label_display_length(label));
    return changed;
}

b8 ui_slider(const char* label, f32* value, f32 min, f32 max) {
    theme_ensure();
    UI_CONTEXT* context = ui_context_get_current();
    UI_BOX* box = ui_box_make(label, UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    if (!context || !box || !value) return false;
    UI_SIGNAL signal = ui_box_signal(box);

    if (max < min) max = min;
    f32 before = *value;
    f32 v = before < min ? min : (before > max ? max : before);
    b8 changed = false;

    f32 ext = 0.0f;
    if (ui_box_external_value(box, &ext)) {
        v = ext < min ? min : (ext > max ? max : ext);
        changed = v != before;
    } else if ((signal.pressed || signal.press_started) && max > min) {
        f32 thumb_r = 8.0f;
        f32 x0 = box->rect.x + box->style.border_width + box->layout.padding.left + thumb_r;
        f32 usable = box->rect.w - box->style.border_width * 2.0f - box->layout.padding.left - box->layout.padding.right - thumb_r * 2.0f;
        if (usable > 0.0f) {
            f32 t = (context->input.pointer.x - x0) / usable;
            t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
            v = min + t * (max - min);
            changed = v != before;
        }
    }

    if (signal.focused && max > min) {
        u32 count = 0;
        const UI_KEY_EVENT* events = ui_key_events_get(&count);
        for (u32 i = 0; i < count; ++i) {
            if (events[i].type != UI_KEY_EVENT_KEY) continue;
            f32 step = (max - min) * ((events[i].modifiers & UI_MODIFIER_SHIFT) ? 0.01f : 0.05f);
            if (events[i].key == UI_KEY_LEFT) {
                v = v - step < min ? min : v - step;
                changed = v != before;
            } else if (events[i].key == UI_KEY_RIGHT) {
                v = v + step > max ? max : v + step;
                changed = v != before;
            }
        }
    }

    *value = v;
    box->role = UI_ROLE_SLIDER;
    box->size[UI_AXIS_X] = UI_GROW(1);
    box->style.background = g_theme.slider_track;
    box->style.border_color = g_theme.slider_fill;
    box->style.text_color = g_theme.slider_thumb;
    box->value.kind = UI_VALUE_RANGE;
    box->value.value = v;
    box->value.min = min;
    box->value.max = max;
    return changed;
}

UI_BOX* ui_scroll_begin(const char* label, f32 height) {
    theme_ensure();
    UI_CONTEXT* context = ui_context_get_current();
    UI_BOX* box = ui_box_begin(label, UI_BOX_FLAG_SCROLL_Y | UI_BOX_FLAG_CLIP);
    if (!box) return 0;
    box->layout.axis = UI_AXIS_Y;
    box->layout.gap = g_theme.gap * 0.5f;
    box->layout.padding = (UI_EDGES){4.0f, 4.0f, 12.0f, 4.0f};
    box->size[UI_AXIS_X] = UI_GROW(1);
    box->size[UI_AXIS_Y] = height > 0.0f ? UI_FIXED(height) : UI_GROW(1);

    // Dragging the right scrollbar strip scrolls directly on RENDERED.
    if (context && context->input.pointer_present && context->input.pointer_down) {
        f32 inner_h = box->rect.h - box->style.border_width * 2.0f - box->layout.padding.top - box->layout.padding.bottom;
        f32 bar_left = box->rect.x + box->rect.w - 12.0f;
        if (box->content_size[UI_AXIS_Y] > inner_h && context->input.pointer.x >= bar_left &&
            context->input.pointer.x <= box->rect.x + box->rect.w &&
            context->input.pointer.y >= box->rect.y && context->input.pointer.y <= box->rect.y + box->rect.h) {
            f32 t = (context->input.pointer.y - box->rect.y) / (box->rect.h > 0.0f ? box->rect.h : 1.0f);
            t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
            box->scroll[UI_AXIS_Y] = t * (box->content_size[UI_AXIS_Y] - inner_h);
        }
    }
    return box;
}

void ui_scroll_end(void) {
    ui_box_end();
}

void ui_scroll_set(UI_BOX* box, f32 x, f32 y) {
    if (!box) return;
    box->scroll[UI_AXIS_X] = x < 0.0f ? 0.0f : x;
    box->scroll[UI_AXIS_Y] = y < 0.0f ? 0.0f : y;
    box->scroll_set_by_app = true;
}

void ui_scroll_to_bottom(UI_BOX* box) {
    if (!box) return;
    f32 inner_h = box->rect.h - box->style.border_width * 2.0f - box->layout.padding.top - box->layout.padding.bottom;
    f32 max_scroll = box->content_size[UI_AXIS_Y] > inner_h ? box->content_size[UI_AXIS_Y] - inner_h : 0.0f;
    box->scroll[UI_AXIS_Y] = max_scroll;
    box->scroll_set_by_app = true;
}
//END Controls

//END Content
