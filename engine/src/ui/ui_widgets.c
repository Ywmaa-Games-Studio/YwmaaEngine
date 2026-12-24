#include "ui_widgets.h"
#include "ui_text_edit.h"
#include "core/ystring.h"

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
        if (result & UI_TEXT_INPUT_CHANGED) ui_edit_begin(box->id);
        if ((result & UI_TEXT_INPUT_SUBMITTED) && ui_edit_is_active(box->id)) ui_edit_commit(box->id);
    } else if (ui_edit_is_active(box->id)) {
        ui_edit_commit(box->id);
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
    box->size[UI_AXIS_X] = UI_GROW(1);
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
        if (changed) ui_edit_begin(box->id);
    } else if ((signal.pressed || signal.press_started) && max > min) {
        if (signal.press_started) ui_edit_begin(box->id);
        f32 thumb_r = 8.0f;
        f32 x0 = box->rect.x + box->style.border_width + box->layout.padding.left + thumb_r;
        f32 usable = box->rect.w - box->style.border_width * 2.0f - box->layout.padding.left - box->layout.padding.right - thumb_r * 2.0f;
        if (usable > 0.0f) {
            f32 t = (context->input.pointer.x - x0) / usable;
            t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
            v = min + t * (max - min);
            changed = v != before;
        }
    } else if (ui_edit_is_active(box->id) && !signal.pressed) {
        ui_edit_commit(box->id);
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
    box->layout.padding = (UI_EDGES){4.0f, 4.0f, 14.0f, 4.0f};
    box->size[UI_AXIS_X] = UI_GROW(1);
    box->size[UI_AXIS_Y] = height > 0.0f ? UI_FIXED(height) : UI_GROW(1);

    // Retained scrollbar drag with pointer capture so dragging stays locked even if the cursor
    // drifts horizontally outside the scrollbar strip. Stored per UI_CONTEXT.
    if (context) {
        f32 border = box->style.border_width;
        f32 inner_h = box->rect.h - border * 2.0f - box->layout.padding.top - box->layout.padding.bottom;
        f32 max_scroll = box->content_size[UI_AXIS_Y] > inner_h ? box->content_size[UI_AXIS_Y] - inner_h : 0.0f;
        f32 track_y0 = box->rect.y + border + 2.0f;
        f32 track_y1 = box->rect.y + box->rect.h - border - 2.0f;
        f32 track_h = track_y1 - track_y0;
        if (!context->input.pointer_down) {
            if (context->scrollbar_drag_id == box->id) context->scrollbar_drag_id = UI_ID_NONE;
        } else if (max_scroll > 0.0f && track_h > 0.0f && inner_h > 0.0f) {
            f32 thumb_h = track_h * (inner_h / box->content_size[UI_AXIS_Y]);
            if (thumb_h < 24.0f) thumb_h = 24.0f;
            if (thumb_h > track_h) thumb_h = track_h;
            f32 travel = track_h - thumb_h;

            if (context->scrollbar_drag_id == UI_ID_NONE && context->press_started) {
                f32 bar_left = box->rect.x + box->rect.w - 14.0f;
                if (context->input.pointer.x >= bar_left &&
                    context->input.pointer.x <= box->rect.x + box->rect.w &&
                    context->input.pointer.y >= box->rect.y &&
                    context->input.pointer.y <= box->rect.y + box->rect.h) {
                    f32 cur_t = box->scroll[UI_AXIS_Y] / max_scroll;
                    cur_t = cur_t < 0.0f ? 0.0f : (cur_t > 1.0f ? 1.0f : cur_t);
                    f32 thumb_y0 = track_y0 + travel * cur_t;
                    context->scrollbar_drag_id = box->id;
                    ui_capture_set(box->id);
                    if (context->input.pointer.y >= thumb_y0 && context->input.pointer.y <= thumb_y0 + thumb_h) {
                        context->scrollbar_grab_offset = context->input.pointer.y - thumb_y0;
                    } else {
                        context->scrollbar_grab_offset = thumb_h * 0.5f;
                    }
                }
            }

            if (context->scrollbar_drag_id == box->id) {
                ui_capture_set(box->id);
                f32 t = travel > 0.0f ? (context->input.pointer.y - track_y0 - context->scrollbar_grab_offset) / travel : 0.0f;
                t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
                box->scroll[UI_AXIS_Y] = t * max_scroll;
            }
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

//START Dropdown, tabs, tooltip, virtualised list
b8 ui_dropdown(const char* label, i32* selected, const char* const* items, u32 item_count) {
    theme_ensure();
    UI_CONTEXT* context = ui_context_get_current();
    if (!context || !selected || !items || item_count == 0) return false;
    if (*selected < 0) *selected = 0;
    if ((u32)*selected >= item_count) *selected = (i32)item_count - 1;

    b8 changed = false;
    UI_BOX* container = ui_box_begin(label, 0);
    if (!container) return false;
    container->layout.axis = UI_AXIS_Y;
    container->size[UI_AXIS_X] = UI_GROW(1);

    UI_ID popup_id = container->id;
    b8 is_open = ui_popup_is_open(popup_id);

    char display[256];
    string_format(display, "%s  %s", items[*selected] ? items[*selected] : "", is_open ? "^" : "v");
    UI_BOX* trigger = ui_box_make("##trigger", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    UI_SIGNAL trig_sig = ui_box_signal(trigger);
    trigger->role = UI_ROLE_BUTTON;
    trigger->size[UI_AXIS_X] = UI_GROW(1);
    trigger->layout.padding = (UI_EDGES){g_theme.padding * 0.75f, g_theme.padding * 0.45f, g_theme.padding * 0.75f, g_theme.padding * 0.45f};
    Color bg = color_lerp(g_theme.button, g_theme.button_hot, trigger->hot_t);
    trigger->style.background = color_lerp(bg, g_theme.button_active, trigger->active_t);
    trigger->style.border_color = is_open ? g_theme.accent : g_theme.button_border;
    trigger->style.border_width = g_theme.border_width;
    trigger->style.corner_radius = g_theme.corner_radius;
    trigger->style.text_color = g_theme.button_text;
    trigger->style.font_size = g_theme.font_size;
    ui_box_text_set(trigger, display);

    if (trig_sig.clicked) {
        if (is_open) ui_popup_close();
        else ui_popup_open(popup_id);
        is_open = ui_popup_is_open(popup_id);
    }

    if (is_open) {
        f32 item_h = g_theme.font_size * 1.8f + g_theme.padding * 0.4f;
        f32 est_h = item_h * (f32)item_count + g_theme.padding;
        UI_BOX* root = ui_box_root();
        f32 float_y = trigger->rect.h + 2.0f;
        if (root && trigger->rect.y + float_y + est_h > root->rect.h && trigger->rect.y > est_h) {
            float_y = -est_h - 2.0f;
        }
        UI_BOX* menu = ui_box_begin("##menu", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_CLIP | UI_BOX_FLAG_POPUP);
        menu->layout.axis = UI_AXIS_Y;
        menu->layout.gap = 2.0f;
        menu->layout.padding = UI_EDGES_ALL(4.0f);
        menu->layout.float_offset = (Vector2){{{0.0f, float_y}}};
        menu->size[UI_AXIS_X] = UI_FIXED(trigger->rect.w > 120.0f ? trigger->rect.w : 180.0f);
        menu->style.background = g_theme.tooltip_bg;
        menu->style.border_color = g_theme.panel_border;
        menu->style.border_width = g_theme.border_width;
        menu->style.corner_radius = g_theme.corner_radius;

        b8 any_item_pressed = false;
        for (u32 i = 0; i < item_count; ++i) {
            ui_push_id_u64(i);
            UI_BOX* item = ui_box_make("##opt", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
            UI_SIGNAL isig = ui_box_signal(item);
            if (isig.pressed || isig.press_started) any_item_pressed = true;
            item->role = UI_ROLE_BUTTON;
            item->size[UI_AXIS_X] = UI_GROW(1);
            item->layout.padding = (UI_EDGES){8.0f, 5.0f, 8.0f, 5.0f};
            Color ibg = (i32)i == *selected ? g_theme.accent : color_lerp((Color){{{0, 0, 0, 0}}}, g_theme.button_hot, item->hot_t);
            item->style.background = ibg;
            item->style.corner_radius = g_theme.corner_radius * 0.6f;
            item->style.text_color = g_theme.button_text;
            item->style.font_size = g_theme.font_size;
            ui_box_text_set(item, items[i] ? items[i] : "");
            if (isig.clicked) {
                if (*selected != (i32)i) {
                    *selected = (i32)i;
                    changed = true;
                }
                ui_popup_close();
            }
            ui_pop_id();
        }
        ui_box_end();

        // Dismiss on Escape or outside click.
        u32 key_count = 0;
        const UI_KEY_EVENT* events = ui_key_events_get(&key_count);
        for (u32 k = 0; k < key_count; ++k) {
            if (events[k].type == UI_KEY_EVENT_KEY && events[k].key == UI_KEY_ESCAPE) {
                ui_popup_close();
                break;
            }
        }
        if (context->press_started && !trig_sig.press_started && !any_item_pressed && !changed) {
            // Check whether pointer is inside the menu rect (for clicks on gaps inside menu).
            UI_RECT mr = menu->rect;
            Vector2 p = context->input.pointer;
            if (!(p.x >= mr.x && p.x < mr.x + mr.w && p.y >= mr.y && p.y < mr.y + mr.h)) {
                ui_popup_close();
            }
        }
    }

    ui_box_end();
    context->last_box = (u32)(trigger - context->boxes);  // ui_tooltip goes on the trigger, not a menu item
    return changed;
}

b8 ui_tabs(const char* label, i32* active_tab, const char* const* labels, u32 count) {
    theme_ensure();
    if (!active_tab || !labels || count == 0) return false;
    if (*active_tab < 0) *active_tab = 0;
    if ((u32)*active_tab >= count) *active_tab = (i32)count - 1;

    b8 changed = false;
    UI_BOX* row = ui_box_begin(label, 0);
    if (!row) return false;
    row->layout.axis = UI_AXIS_X;
    row->layout.gap = 4.0f;
    row->size[UI_AXIS_X] = UI_GROW(1);

    for (u32 i = 0; i < count; ++i) {
        ui_push_id_u64(i);
        b8 is_active = (i32)i == *active_tab;
        UI_BOX* tab = ui_box_make(labels[i], UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
        UI_SIGNAL sig = ui_box_signal(tab);
        tab->role = UI_ROLE_BUTTON;
        tab->layout.padding = (UI_EDGES){g_theme.padding, g_theme.padding * 0.45f, g_theme.padding, g_theme.padding * 0.45f};
        Color base = is_active ? g_theme.tab_active : g_theme.button;
        tab->style.background = color_lerp(color_lerp(base, g_theme.button_hot, tab->hot_t), g_theme.button_active, tab->active_t);
        tab->style.border_color = is_active ? g_theme.accent : g_theme.button_border;
        tab->style.border_width = is_active ? 2.0f : g_theme.border_width;
        tab->style.corner_radius = g_theme.corner_radius;
        tab->style.text_color = is_active ? g_theme.button_text : g_theme.text_muted;
        tab->style.font_size = g_theme.font_size;
        ui_box_text_set_n(tab, labels[i], ui_label_display_length(labels[i]));
        if (sig.clicked && !is_active) {
            *active_tab = (i32)i;
            changed = true;
        }
        if (sig.focused) {
            u32 kcount = 0;
            const UI_KEY_EVENT* events = ui_key_events_get(&kcount);
            for (u32 k = 0; k < kcount; ++k) {
                if (events[k].type != UI_KEY_EVENT_KEY) continue;
                if (events[k].key == UI_KEY_RIGHT && i + 1 < count) {
                    *active_tab = (i32)(i + 1);
                    changed = true;
                } else if (events[k].key == UI_KEY_LEFT && i > 0) {
                    *active_tab = (i32)(i - 1);
                    changed = true;
                }
            }
        }
        ui_pop_id();
    }

    ui_box_end();
    return changed;
}

void ui_tooltip(const char* text) {
    theme_ensure();
    UI_CONTEXT* context = ui_context_get_current();
    UI_BOX* target = ui_last_box();
    if (!context || !target || !text || !text[0]) return;
    ui_box_tooltip_set(target, text);
    if (ui_in_html_scope()) return;  // HTML renders native/DOM tooltip via OP_SET_TOOLTIP
    if (!ui_box_signal(target).hovered) return;
    if (ui_popup_is_open(context->boxes[target->parent].id)) return;  // an open dropdown's menu is there

    // Measured now rather than read from last frame, so it is placed right on its first frame.
    const f32 max_width = 320.0f, pad_x = 8.0f, pad_y = 5.0f;
    f32 font_size = g_theme.font_size * 0.88f;
    f32 inset_x = (pad_x + g_theme.border_width) * 2.0f, inset_y = (pad_y + g_theme.border_width) * 2.0f;
    Vector2 pointer = context->input.pointer;
    f32 x = pointer.x + 12.0f, y = pointer.y + 16.0f;
    UI_BOX* root = ui_box_root();
    if (root && context->config.measure_text) {
        void* user_data = context->config.measure_user_data;
        u32 length = (u32)string_length(text);
        f32 w = context->config.measure_text(user_data, text, length, font_size, 0.0f).x + inset_x;
        if (w > max_width) w = max_width;
        f32 h = context->config.measure_text(user_data, text, length, font_size, w - inset_x).y + inset_y;
        if (x + w > root->rect.w) x = root->rect.w - w;
        if (y + h > root->rect.h) y = pointer.y - h - 4.0f;  // no room below: above the pointer
        if (x < 0.0f) x = 0.0f;
        if (y < 0.0f) y = 0.0f;
    }

    u32 last_box = context->last_box;
    UI_BOX* tip = ui_overlay_begin("##tooltip");
    if (!tip) return;
    tip->layout.axis = UI_AXIS_Y;  // a column, so long text wraps at max_width
    tip->layout.float_offset = (Vector2){{{x, y}}};
    tip->layout.padding = (UI_EDGES){pad_x, pad_y, pad_x, pad_y};
    tip->size[UI_AXIS_X].max = max_width;
    tip->style.background = g_theme.tooltip_bg;
    tip->style.border_color = g_theme.panel_border;
    tip->style.border_width = g_theme.border_width;
    tip->style.corner_radius = g_theme.corner_radius * 0.7f;
    UI_BOX* tip_text = ui_box_make(0, 0);
    tip_text->role = UI_ROLE_TEXT;
    tip_text->style.text_color = g_theme.text;
    tip_text->style.font_size = font_size;
    ui_box_text_set(tip_text, text);
    ui_overlay_end();
    context->last_box = last_box;
}

UI_VLIST_RANGE ui_vlist_begin(const char* label, u32 item_count, f32 item_height, f32 viewport_height) {
    UI_VLIST_RANGE range = {0, 0};
    UI_CONTEXT* context = ui_context_get_current();
    if (!context) return range;
    if (item_height <= 0.0f) item_height = 20.0f;
    UI_BOX* box = ui_scroll_begin(label, viewport_height);
    if (!box) return range;
    box->layout.gap = 0.0f;

    f32 scroll_y = box->scroll[UI_AXIS_Y];
    if (scroll_y < 0.0f) scroll_y = 0.0f;
    f32 vis_h = box->rect.h > 0.0f ? box->rect.h : (viewport_height > 0.0f ? viewport_height : 200.0f);
    u32 first = (u32)(scroll_y / item_height);
    first = first > 2 ? first - 2 : 0;
    u32 visible = (u32)(vis_h / item_height) + 1;
    u32 last = first + visible + 4;
    if (first > item_count) first = item_count;
    if (last > item_count) last = item_count;
    if (last < first) last = first;

    if (context->vlist_depth < UI_VLIST_MAX_DEPTH) {
        context->vlist_stack[context->vlist_depth++] = (UI_VLIST_STATE){item_count, last, item_height};
    }

    UI_BOX* top_spacer = ui_box_make("##vlist_top", 0);
    if (top_spacer) {
        top_spacer->size[UI_AXIS_X] = UI_GROW(1);
        top_spacer->size[UI_AXIS_Y] = UI_FIXED((f32)first * item_height);
    }
    range.first = first;
    range.last = last;
    return range;
}

void ui_vlist_end(void) {
    UI_CONTEXT* context = ui_context_get_current();
    if (context && context->vlist_depth > 0) {
        UI_VLIST_STATE s = context->vlist_stack[--context->vlist_depth];
        u32 remaining = s.item_count > s.last ? s.item_count - s.last : 0;
        UI_BOX* bot_spacer = ui_box_make("##vlist_bot", 0);
        if (bot_spacer) {
            bot_spacer->size[UI_AXIS_X] = UI_GROW(1);
            bot_spacer->size[UI_AXIS_Y] = UI_FIXED((f32)remaining * s.item_height);
        }
    }
    ui_scroll_end();
}
//END Dropdown, tabs, tooltip, virtualised list

//START Image, tree item, window
UI_BOX* ui_image(const char* label, void* texture_map, const char* image_source, f32 width, f32 height) {
    theme_ensure();
    UI_BOX* box = ui_box_make(label, 0);
    if (!box) return 0;
    box->role = UI_ROLE_IMAGE;
    box->size[UI_AXIS_X] = UI_FIXED(width);
    box->size[UI_AXIS_Y] = UI_FIXED(height);
    box->style.texture = texture_map;
    box->style.image_source = image_source;
    box->style.image_uv = (UI_RECT){0.0f, 0.0f, 1.0f, 1.0f};
    return box;
}

b8 ui_tree_item_begin(const char* label, b8* expanded, b8 is_leaf) {
    theme_ensure();
    UI_BOX* container = ui_box_begin(label, 0);
    if (!container) return false;
    container->layout.axis = UI_AXIS_Y;
    container->layout.gap = g_theme.gap * 0.25f;
    container->size[UI_AXIS_X] = UI_GROW(1);

    b8 open = !is_leaf && expanded && *expanded;
    u32 display_len = ui_label_display_length(label);
    char row_text[256];
    const char* prefix = is_leaf ? "   " : (open ? "v  " : ">  ");
    u32 plen = 3;
    for (u32 i = 0; i < plen; ++i) row_text[i] = prefix[i];
    u32 copy_len = display_len < sizeof(row_text) - plen - 1 ? display_len : (u32)sizeof(row_text) - plen - 1;
    for (u32 i = 0; i < copy_len; ++i) row_text[plen + i] = label[i];
    row_text[plen + copy_len] = 0;

    UI_BOX* header = ui_box_make("##header", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    UI_SIGNAL sig = ui_box_signal(header);
    header->role = UI_ROLE_BUTTON;
    header->size[UI_AXIS_X] = UI_GROW(1);
    header->layout.padding = (UI_EDGES){6.0f, 3.0f, 6.0f, 3.0f};
    Color hbg = color_lerp((Color){{{0.0f, 0.0f, 0.0f, 0.0f}}}, g_theme.button_hot, header->hot_t);
    header->style.background = color_lerp(hbg, g_theme.button_active, header->active_t);
    header->style.corner_radius = g_theme.corner_radius * 0.5f;
    header->style.text_color = g_theme.text;
    header->style.font_size = g_theme.font_size;
    ui_box_text_set(header, row_text);

    if (!is_leaf && expanded) {
        if (sig.clicked) {
            *expanded = !*expanded;
            open = *expanded;
        }
        if (sig.focused) {
            u32 kcount = 0;
            const UI_KEY_EVENT* events = ui_key_events_get(&kcount);
            for (u32 k = 0; k < kcount; ++k) {
                if (events[k].type != UI_KEY_EVENT_KEY) continue;
                if (events[k].key == UI_KEY_RIGHT) {
                    *expanded = true;
                    open = true;
                } else if (events[k].key == UI_KEY_LEFT) {
                    *expanded = false;
                    open = false;
                }
            }
        }
    }

    if (open) {
        UI_BOX* children = ui_box_begin("##children", 0);
        if (children) {
            children->layout.axis = UI_AXIS_Y;
            children->layout.gap = g_theme.gap * 0.25f;
            children->layout.padding = (UI_EDGES){18.0f, 2.0f, 0.0f, 2.0f};
            children->size[UI_AXIS_X] = UI_GROW(1);
        }
        return true;
    }

    ui_box_end();
    return false;
}

void ui_tree_item_end(void) {
    ui_box_end();  // children
    ui_box_end();  // container
}

b8 ui_window_begin(const char* title, Vector2* position, Vector2* size, b8* open) {
    theme_ensure();
    if (open && !*open) return false;
    if (ui_backend_resolve(UI_BACKEND_AUTO) == UI_BACKEND_HTML) {
        ui_html_scope_begin();
    }
    UI_CONTEXT* context = ui_context_get_current();
    UI_BOX* win = ui_box_begin(title, UI_BOX_FLAG_FLOATING);
    if (!win) {
        ui_html_scope_end();
        return false;
    }
    win->layout.axis = UI_AXIS_Y;
    win->layout.float_offset = position ? *position : (Vector2){{{100.0f, 100.0f}}};
    if (size && size->x > 0.0f) win->size[UI_AXIS_X] = UI_FIXED(size->x);
    if (size && size->y > 0.0f) win->size[UI_AXIS_Y] = UI_FIXED(size->y);
    win->style.background = g_theme.panel_background;
    win->style.border_color = g_theme.panel_border;
    win->style.border_width = g_theme.border_width;
    win->style.corner_radius = g_theme.corner_radius * 1.25f;

    // Title bar (draggable on both RENDERED and HTML).
    UI_BOX* bar = ui_box_begin("##titlebar", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_DRAGGABLE);
    UI_SIGNAL bar_sig = ui_box_signal(bar);
    bar->layout.axis = UI_AXIS_X;
    bar->layout.cross_align = UI_ALIGN_CENTER;
    bar->layout.gap = g_theme.gap;
    bar->layout.padding = (UI_EDGES){g_theme.padding, 6.0f, 6.0f, 6.0f};
    bar->size[UI_AXIS_X] = UI_GROW(1);
    bar->style.background = g_theme.window_title_bg;
    bar->style.corner_radius = g_theme.corner_radius;

    UI_BOX* title_box = ui_box_make(0, 0);
    title_box->role = UI_ROLE_TEXT;
    title_box->size[UI_AXIS_X] = UI_GROW(1);
    title_box->style.text_color = g_theme.text;
    title_box->style.font_size = g_theme.font_size;
    ui_box_text_set_n(title_box, title, ui_label_display_length(title));

    if (open) {
        UI_BOX* close_btn = ui_box_make("##close", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
        UI_SIGNAL csig = ui_box_signal(close_btn);
        close_btn->role = UI_ROLE_BUTTON;
        close_btn->layout.padding = (UI_EDGES){8.0f, 2.0f, 8.0f, 2.0f};
        close_btn->style.background = color_lerp(g_theme.button, g_theme.button_hot, close_btn->hot_t);
        close_btn->style.corner_radius = g_theme.corner_radius * 0.6f;
        close_btn->style.text_color = g_theme.button_text;
        close_btn->style.font_size = g_theme.font_size * 0.9f;
        ui_box_text_set(close_btn, "x");
        if (csig.clicked) {
            *open = false;
        }
    }
    ui_box_end();  // titlebar

    if (position && context) {
        f32 dx = 0.0f, dy = 0.0f;
        if (ui_box_external_drag(bar, &dx, &dy)) {
            position->x += dx;
            position->y += dy;
            win->layout.float_offset = *position;
        } else {
            if (bar_sig.press_started) {
                context->window_drag_id = bar->id;
                context->window_drag_last_pointer = context->input.pointer;
            } else if (bar_sig.pressed && context->window_drag_id == bar->id) {
                position->x += context->input.pointer.x - context->window_drag_last_pointer.x;
                position->y += context->input.pointer.y - context->window_drag_last_pointer.y;
                context->window_drag_last_pointer = context->input.pointer;
                win->layout.float_offset = *position;
            } else if (!bar_sig.pressed && context->window_drag_id == bar->id) {
                context->window_drag_id = UI_ID_NONE;
            }
        }
    }

    UI_BOX* body = ui_box_begin("##body", 0);
    if (body) {
        body->layout.axis = UI_AXIS_Y;
        body->layout.gap = g_theme.gap;
        body->layout.padding = UI_EDGES_ALL(g_theme.padding);
        body->size[UI_AXIS_X] = UI_GROW(1);
        if (size && size->y > 0.0f) body->size[UI_AXIS_Y] = UI_GROW(1);
    }
    return true;
}

void ui_window_end(void) {
    ui_box_end();  // body
    ui_box_end();  // win
    ui_html_scope_end();
}

//START Menus and modals
b8 ui_menu_begin(const char* label, Vector2 anchor) {
    theme_ensure();
    UI_ID id = ui_id_from_label(label);
    if (!ui_popup_is_open(id)) return false;
    UI_BOX* root = ui_box_root();
    f32 x = anchor.x, y = anchor.y;
    if (root) {
        if (x + 180.0f > root->rect.w && root->rect.w > 180.0f) x = root->rect.w - 180.0f;
        if (y + 180.0f > root->rect.h && y > 180.0f) y -= 180.0f;
    }
    UI_BOX* menu = ui_box_begin(label, UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_CLIP | UI_BOX_FLAG_POPUP);
    if (!menu) return false;
    menu->layout.axis = UI_AXIS_Y;
    menu->layout.gap = 2.0f;
    menu->layout.padding = UI_EDGES_ALL(4.0f);
    menu->layout.float_offset = (Vector2){{{x, y}}};
    menu->size[UI_AXIS_X].min = 160.0f;
    menu->style.background = g_theme.tooltip_bg;
    menu->style.border_color = g_theme.panel_border;
    menu->style.border_width = g_theme.border_width;
    menu->style.corner_radius = g_theme.corner_radius;
    return true;
}

b8 ui_menu_item(const char* label) {
    theme_ensure();
    UI_BOX* item = ui_box_make(label, UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    if (!item) return false;
    UI_SIGNAL sig = ui_box_signal(item);
    item->role = UI_ROLE_BUTTON;
    item->size[UI_AXIS_X] = UI_GROW(1);
    item->layout.padding = (UI_EDGES){10.0f, 5.0f, 10.0f, 5.0f};
    item->style.background = color_lerp((Color){{{0, 0, 0, 0}}}, g_theme.button_hot, item->hot_t);
    item->style.corner_radius = g_theme.corner_radius * 0.5f;
    item->style.text_color = g_theme.text;
    item->style.font_size = g_theme.font_size;
    ui_box_text_set_n(item, label, ui_label_display_length(label));
    if (sig.clicked) {
        ui_popup_close();
        return true;
    }
    return false;
}

void ui_menu_end(void) {
    UI_CONTEXT* context = ui_context_get_current();
    if (context) {
        u32 kcount = 0;
        const UI_KEY_EVENT* events = ui_key_events_get(&kcount);
        for (u32 k = 0; k < kcount; ++k) {
            if (events[k].type == UI_KEY_EVENT_KEY && events[k].key == UI_KEY_ESCAPE) {
                ui_popup_close();
                break;
            }
        }
    }
    ui_box_end();
}

b8 ui_modal_begin(const char* title, b8* open) {
    theme_ensure();
    if (!open || !*open) {
        return false;
    }
    UI_ID id = ui_id_from_label(title);
    if (!ui_popup_is_open(id)) ui_popup_open_ex(id, true);
    if (ui_backend_resolve(UI_BACKEND_AUTO) == UI_BACKEND_HTML) {
        ui_html_scope_begin();
    }
    UI_BOX* root = ui_box_root();
    UI_BOX* backdrop = ui_box_begin(title, UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_MODAL | UI_BOX_FLAG_CLICKABLE);
    if (!backdrop) {
        ui_html_scope_end();
        return false;
    }
    backdrop->layout.axis = UI_AXIS_Y;
    backdrop->layout.main_align = UI_ALIGN_CENTER;
    backdrop->layout.cross_align = UI_ALIGN_CENTER;
    backdrop->layout.float_offset = (Vector2){{{0.0f, 0.0f}}};
    backdrop->size[UI_AXIS_X] = root ? UI_FIXED(root->rect.w) : UI_GROW(1);
    backdrop->size[UI_AXIS_Y] = root ? UI_FIXED(root->rect.h) : UI_GROW(1);
    backdrop->style.background = (Color){{{0.0f, 0.0f, 0.0f, 0.55f}}};

    UI_BOX* dialog = ui_box_begin("##dialog", UI_BOX_FLAG_CLICKABLE);
    dialog->layout.axis = UI_AXIS_Y;
    dialog->layout.gap = g_theme.gap;
    dialog->layout.padding = UI_EDGES_ALL(g_theme.padding);
    dialog->size[UI_AXIS_X] = UI_FIXED(380.0f);
    dialog->style.background = g_theme.panel_background;
    dialog->style.border_color = g_theme.panel_border;
    dialog->style.border_width = g_theme.border_width;
    dialog->style.corner_radius = g_theme.corner_radius * 1.5f;

    UI_BOX* header = ui_box_begin("##modal_header", 0);
    header->layout.axis = UI_AXIS_X;
    header->layout.cross_align = UI_ALIGN_CENTER;
    header->size[UI_AXIS_X] = UI_GROW(1);
    UI_BOX* tbox = ui_box_make(0, 0);
    tbox->role = UI_ROLE_TEXT;
    tbox->size[UI_AXIS_X] = UI_GROW(1);
    tbox->style.text_color = g_theme.text;
    tbox->style.font_size = g_theme.font_size * 1.15f;
    ui_box_text_set_n(tbox, title, ui_label_display_length(title));
    UI_BOX* close_btn = ui_box_make("##modal_close", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    UI_SIGNAL csig = ui_box_signal(close_btn);
    close_btn->role = UI_ROLE_BUTTON;
    close_btn->layout.padding = (UI_EDGES){8.0f, 2.0f, 8.0f, 2.0f};
    close_btn->style.background = color_lerp(g_theme.button, g_theme.button_hot, close_btn->hot_t);
    close_btn->style.corner_radius = g_theme.corner_radius * 0.6f;
    close_btn->style.text_color = g_theme.button_text;
    close_btn->style.font_size = g_theme.font_size * 0.9f;
    ui_box_text_set(close_btn, "x");
    ui_box_end();  // header

    if (csig.clicked) {
        *open = false;
        ui_popup_close();
    }
    return true;
}

void ui_modal_end(void) {
    ui_box_end();  // dialog
    ui_box_end();  // backdrop
    ui_html_scope_end();
}
//END Menus and modals

//START Custom canvas
UI_BOX* ui_custom_canvas(const char* label, const char* accessible_label, f32 width, f32 height, const UI_PAINT_LIST* paint) {
    theme_ensure();
    UI_BOX* box = ui_box_make(label, UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE | UI_BOX_FLAG_CLIP);
    if (!box) return 0;
    box->role = UI_ROLE_CUSTOM;
    box->size[UI_AXIS_X] = width > 0.0f ? UI_FIXED(width) : UI_GROW(1);
    box->size[UI_AXIS_Y] = height > 0.0f ? UI_FIXED(height) : UI_FIXED(160.0f);
    box->style.background = g_theme.input;
    box->style.border_color = g_theme.input_border;
    box->style.border_width = g_theme.border_width;
    box->style.corner_radius = g_theme.corner_radius * 0.5f;
    box->paint = paint;
    if (accessible_label) {
        box->aria_label = accessible_label;
        ui_box_tooltip_set(box, accessible_label);
    }
    return box;
}

b8 ui_custom_pointer(const UI_BOX* box, Vector2* out_local_pos, b8* out_down, b8* out_pressed, b8* out_released) {
    UI_CONTEXT* context = ui_context_get_current();
    if (!context || !box) return false;

    UI_EXTERNAL_POINTER ep;
    if (ui_box_external_pointer(box, &ep)) {
        if (out_local_pos) *out_local_pos = (Vector2){{{ep.x, ep.y}}};
        if (out_down) *out_down = (ep.buttons & 1) != 0 || ep.phase == 1;
        if (out_pressed) *out_pressed = ep.phase == 1;
        if (out_released) *out_released = ep.phase == 2;
        return true;
    }

    UI_SIGNAL sig = ui_box_signal(box);
    if (!sig.hovered && !sig.pressed && !sig.press_started && !sig.clicked) return false;
    if (out_local_pos) *out_local_pos = ui_box_local_pointer(box);
    if (out_down) *out_down = sig.pressed || sig.press_started;
    if (out_pressed) *out_pressed = sig.press_started;
    if (out_released) *out_released = !sig.pressed && context->clicked_id == box->id;
    return true;
}
//END Custom canvas

//START Viewport
UI_RECT ui_viewport(const char* label, void* texture_map, f32 width, f32 height) {
    theme_ensure();
    UI_BOX* box = ui_box_make(label, 0);
    if (!box) return (UI_RECT){0};
    box->role = UI_ROLE_VIEWPORT;
    box->size[UI_AXIS_X] = width > 0.0f ? UI_FIXED(width) : UI_GROW(1);
    box->size[UI_AXIS_Y] = height > 0.0f ? UI_FIXED(height) : UI_GROW(1);
    box->style.texture = texture_map;
    box->style.image_uv = (UI_RECT){0.0f, 0.0f, 1.0f, 1.0f};
    box->style.border_width = g_theme.border_width;
    box->style.border_color = g_theme.panel_border;
    return box->rect;
}
//END Viewport
//END Image, tree item, window
//END Controls

//END Content
