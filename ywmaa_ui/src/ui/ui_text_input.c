// Widgets whose text can be edited or selected: text input, text area, number input, selectable and
// rich text. In HTML panels the browser does the editing and sends the whole text.
#include "ui_layout.h"
#include "ui_text_edit.h"
#include "ui_text_history.h"
#include "ui_widgets_internal.h"

#include "core/ymemory.h"
#include "core/ystring.h"

#define NUMBER_DRAG_START 3.0f  // UI units before a press on a number becomes a drag
#define NUMBER_DRAG_UNITS_PER_STEP 4.0f
#define TEXT_AREA_SCROLLBAR_WIDTH 14.0f

//START Text geometry
static u32 buffer_length(const char* buffer, u32 capacity) {
    u32 length = 0;
    while (length + 1 < capacity && buffer[length]) length++;
    return length;
}

static b8 is_multiline(const UI_BOX* box) { return (box->flags & UI_BOX_FLAG_MULTILINE) != 0; }

// The box's content rectangle, as last laid out.
static UI_RECT content_rect(const UI_BOX* box) {
    if (box->prev_text.valid) return box->prev_text.content_rect;
    f32 border = box->style.border_width;
    const UI_EDGES* pad = &box->layout.padding;
    return (UI_RECT){box->rect.x + border + pad->left, box->rect.y + border + pad->top,
                     box->rect.w - border * 2.0f - pad->left - pad->right, box->rect.h - border * 2.0f - pad->top - pad->bottom};
}

static void query_run(UI_CONTEXT* context, const UI_BOX* box, const UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_QUERY* query) {
    if (!context->config.text_query) return;
    b8 is_input = box->role == UI_ROLE_TEXT_INPUT;
    query->text = ui_box_text_desc(box);
    query->text.text = edit->text;
    query->text.length = edit->length;
    query->align = box->style.text_align;
    if (box->prev_text.valid) {
        query->text.font = box->prev_text.font;
        query->text.font_size = box->prev_text.font_size;
        query->text.max_lines = box->prev_text.max_lines;
        query->align = box->prev_text.text_align;
    }
    query->content_width = content_rect(box).w;
    query->is_single_line = is_input && !is_multiline(box);
    query->scroll = context->focused_id == box->id ? context->focus_scroll : 0.0f;
    context->config.text_query(context->config.platform_user_data, query);
}

// The caret position nearest to the pointer.
static u32 hit_offset(UI_CONTEXT* context, const UI_BOX* box, const UI_TEXT_EDIT_BUFFER* edit) {
    UI_RECT content = content_rect(box);
    f32 scroll_y = is_multiline(box) ? box->scroll[UI_AXIS_Y] : 0.0f;
    f32 y = context->pointer.position.y - content.y;
    if (is_multiline(box)) {
        // Dragging past the edge scrolls a line at a time.
        f32 line = box->prev_text.valid && box->prev_text.font_size > 0.0f ? box->prev_text.font_size : box->style.font_size;
        y = y < -line ? -line : (y > content.h + line ? content.h + line : y);
    }
    UI_TEXT_QUERY query = {.kind = UI_TEXT_QUERY_HIT, .x = context->pointer.position.x - content.x, .y = y + scroll_y, .offset = edit->length};
    query_run(context, box, edit, &query);
    return query.offset;
}

// Scrolls a multi-line field so that its caret shows. Layout clamps.
static void caret_reveal(UI_CONTEXT* context, UI_BOX* box, const UI_TEXT_EDIT_BUFFER* edit) {
    UI_TEXT_QUERY query = {.kind = UI_TEXT_QUERY_CARET, .offset = context->focus_edit.cursor};
    query_run(context, box, edit, &query);
    f32 view = content_rect(box).h;
    if (view <= 0.0f) return;
    f32* scroll = &box->scroll[UI_AXIS_Y];
    f32 before = *scroll;
    if (query.y + query.height > *scroll + view) *scroll = query.y + query.height - view;
    if (query.y < *scroll) *scroll = query.y;
    if (*scroll != before) context->animating = true;  // a drag past the edge goes on without the mouse moving
}
//END Text geometry

//START Pointer
static void select_unit_at(const UI_TEXT_EDIT_BUFFER* edit, u32 unit, u32 offset, u32* out_start, u32* out_end) {
    if (unit == 2) ui_text_edit_word_at(edit, offset, out_start, out_end);
    else ui_text_edit_paragraph_at(edit, offset, out_start, out_end);
}

// Begins a selection at offset: a caret, or with a double or triple click its word or paragraph.
static void select_begin(UI_CONTEXT* context, const UI_TEXT_EDIT_BUFFER* edit, u32 offset, u32 unit) {
    UI_TEXT_EDIT_STATE* state = &context->focus_edit;
    context->select_unit = unit;
    if (unit == 1) {
        ui_text_edit_set_cursor(edit, state, offset, false);
        return;
    }
    select_unit_at(edit, unit, offset, &context->select_start, &context->select_end);
    state->anchor = context->select_start;
    state->cursor = context->select_end;
}

static void select_drag(UI_CONTEXT* context, const UI_TEXT_EDIT_BUFFER* edit, u32 offset) {
    UI_TEXT_EDIT_STATE* state = &context->focus_edit;
    if (context->select_unit <= 1) {
        ui_text_edit_set_cursor(edit, state, offset, true);
        return;
    }
    u32 start, end;
    select_unit_at(edit, context->select_unit, offset, &start, &end);
    if (start < context->select_start) {
        state->anchor = context->select_end;
        state->cursor = start;
    } else {
        state->anchor = context->select_start;
        state->cursor = end > context->select_end ? end : context->select_end;
    }
}

// Mouse: a press puts the caret there and dragging selects. A finger, or a hand in XR, scrolls instead, so there a tap puts
// the caret, and a long press selects a word and then selects by dragging.
static void text_pointer_update(UI_CONTEXT* context, UI_BOX* box, const UI_SIGNAL* signal, const UI_TEXT_EDIT_BUFFER* edit) {
    if (context->scrollbar_drag_id == box->id) return;
    if (ui_pointer_drags_content(&context->pointer)) {
        if (signal->long_pressed) {
            ui_focus_set(box->id);
            select_begin(context, edit, hit_offset(context, box, edit), 2);
            if (context->select_start != context->select_end) ui_haptic(UI_HAPTIC_LONG_PRESS);
            context->touch_selecting = true;
            context->touch_scroll_ids[UI_AXIS_X] = context->touch_scroll_ids[UI_AXIS_Y] = UI_ID_NONE;
        } else if (context->focused_id == box->id && context->touch_selecting) {
            if (signal->pressed) select_drag(context, edit, hit_offset(context, box, edit));
            else context->touch_selecting = false;
        } else if (signal->clicked && !signal->activated) {
            u32 offset = hit_offset(context, box, edit);
            ui_focus_set(box->id);
            select_begin(context, edit, offset, 1);
        }
        return;
    }
    if (signal->press_started) {
        u32 offset = hit_offset(context, box, edit);
        ui_focus_set(box->id);
        u32 unit = (context->press_count - 1) % 3 + 1;
        select_begin(context, edit, offset, unit);
        context->caret_time = 0.0f;
    } else if (signal->pressed && context->focused_id == box->id) {
        select_drag(context, edit, hit_offset(context, box, edit));
    }
}
//END Pointer

//START Keys
static void selection_copy(UI_CONTEXT* context, const UI_TEXT_EDIT_BUFFER* edit, const UI_TEXT_EDIT_STATE* state) {
    u32 start, end;
    if (!ui_text_edit_selection(state, &start, &end) || !context->config.clipboard_set) return;
    context->config.clipboard_set(context->config.platform_user_data, edit->text + start, end - start);
}

static u32 utf8_encode(u32 cp, char out[4]) {
    if (cp < 0x80) return out[0] = (char)cp, 1;
    if (cp < 0x800) return out[0] = (char)(0xC0 | (cp >> 6)), out[1] = (char)(0x80 | (cp & 0x3F)), 2;
    if (cp < 0x10000) return out[0] = (char)(0xE0 | (cp >> 12)), out[1] = (char)(0x80 | ((cp >> 6) & 0x3F)), out[2] = (char)(0x80 | (cp & 0x3F)), 3;
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

// Up, Down and the page keys in a multi-line text keep to the x they started from.
static void caret_move_lines(UI_CONTEXT* context, const UI_BOX* box, const UI_TEXT_EDIT_BUFFER* edit, i32 lines, b8 is_page, b8 extend) {
    UI_TEXT_EDIT_STATE* state = &context->focus_edit;
    UI_TEXT_QUERY query = {.kind = UI_TEXT_QUERY_CARET, .offset = state->cursor};
    query_run(context, box, edit, &query);
    if (!context->caret_has_goal_x) context->caret_goal_x = query.x;
    if (is_page && query.height > 0.0f) {
        i32 page = (i32)(content_rect(box).h / query.height) - 1;
        lines *= page > 1 ? page : 1;
    }
    query = (UI_TEXT_QUERY){.kind = UI_TEXT_QUERY_LINE, .offset = state->cursor, .line_delta = lines, .x = context->caret_goal_x};
    query_run(context, box, edit, &query);
    ui_text_edit_set_cursor(edit, state, query.offset, extend);
    context->caret_has_goal_x = true;
}

static void caret_move_line_edge(UI_CONTEXT* context, const UI_BOX* box, const UI_TEXT_EDIT_BUFFER* edit, b8 to_end, b8 extend) {
    UI_TEXT_QUERY query = {.kind = to_end ? UI_TEXT_QUERY_LINE_END : UI_TEXT_QUERY_LINE_START, .offset = context->focus_edit.cursor};
    query_run(context, box, edit, &query);
    ui_text_edit_set_cursor(edit, &context->focus_edit, query.offset, extend);
}

static b8 unindent_current_line(UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state) {
    if (!edit || !edit->text || edit->length == 0) return false;
    u32 line_start = state->cursor <= edit->length ? state->cursor : edit->length;
    while (line_start > 0 && edit->text[line_start - 1] != '\n') --line_start;
    u32 remove = 0;
    if (line_start < edit->length && edit->text[line_start] == '\t') {
        remove = 1;
    } else {
        while (remove < 4 && line_start + remove < edit->length && edit->text[line_start + remove] == ' ') ++remove;
    }
    if (remove == 0) return false;
    for (u32 i = line_start + remove; i <= edit->length; ++i) {
        edit->text[i - remove] = edit->text[i];
    }
    edit->length -= remove;
    if (state->cursor > line_start) {
        state->cursor = state->cursor > line_start + remove ? state->cursor - remove : line_start;
    }
    if (state->anchor > line_start) {
        state->anchor = state->anchor > line_start + remove ? state->anchor - remove : line_start;
    }
    return true;
}

static b8 text_replace_all(UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state, const char* text, u32 length) {
    b8 same = length == edit->length;
    for (u32 b = 0; same && b < length; ++b) same = text[b] == edit->text[b];
    if (same) return false;
    ui_text_edit_select_all(edit, state);
    ui_text_edit_delete(edit, state, UI_TEXT_MOVE_PREVIOUS);
    ui_text_edit_insert(edit, state, text, length);
    return true;
}

// Keeps what is being composed, when something else than typing comes.
static b8 composition_commit(UI_CONTEXT* context, UI_TEXT_EDIT_BUFFER* edit) {
    if (!context->composition_length) return false;
    UI_TEXT_EDIT_STATE before = context->focus_edit;
    b8 changed = ui_text_edit_insert(edit, &context->focus_edit, context->composition, context->composition_length);
    if (changed) ui_text_history_record(&context->history, edit, before, context->focus_edit);
    context->composition_length = 0;
    context->text_input_cancelled = true;
    return changed;
}

// Applies this frame's keys to the focused box. can_edit: otherwise text is only selected and copied.
// Returns E_UI_TEXT_INPUT_RESULT flags.
static u32 text_keys_apply(UI_CONTEXT* context, UI_BOX* box, UI_TEXT_EDIT_BUFFER* edit, b8 can_edit) {
    UI_TEXT_EDIT_STATE* state = &context->focus_edit;
    UI_TEXT_HISTORY* history = can_edit && !ui_in_html_scope() ? &context->history : 0;  // browsers have their own
    b8 multiline = is_multiline(box), is_number = box->value.kind == UI_VALUE_RANGE;
    if (history) ui_text_history_sync(history, edit);
    const PFN_ui_text_key filter = context->text_key_filter;
    void* filter_user = context->text_key_filter_user;
    u32 result = 0, count;
    const UI_KEY_EVENT* events = ui_key_events_get(&count);
    for (u32 i = 0; i < count && context->focused_id == box->id; ++i) {
        const UI_KEY_EVENT* event = &events[i];
        UI_TEXT_EDIT_STATE before = *state;
        b8 changed = false, from_history = false, keeps_goal_x = false;
        if (can_edit && filter && !context->composition_length && filter(filter_user, event, edit, state, &changed)) {
            ui_text_edit_clamp(edit, state);
        } else if (event->type == UI_KEY_EVENT_CHAR) {
            char bytes[4];
            u32 length = utf8_encode(event->codepoint, bytes);
            changed = can_edit && ui_text_edit_insert(edit, state, bytes, length);
        } else if (event->type == UI_KEY_EVENT_PASTE) {
            if (can_edit && composition_commit(context, edit)) result |= UI_TEXT_INPUT_CHANGED;
            before = *state;
            changed = can_edit && ui_text_edit_insert(edit, state, ui_key_event_text(event), event->text_length);
            context->text_input_cancelled = true;
        } else if (event->type == UI_KEY_EVENT_REPLACE) {
            changed = can_edit && text_replace_all(edit, state, ui_key_event_text(event), event->text_length);
        } else if (event->type == UI_KEY_EVENT_KEY) {
            b8 shift = (event->modifiers & UI_MODIFIER_SHIFT) != 0;
            b8 word = (event->modifiers & UI_MODIFIER_WORD) != 0;
            b8 shortcut = (event->modifiers & UI_MODIFIER_SHORTCUT) != 0;
            switch (event->key) {
                case UI_KEY_LEFT:
                case UI_KEY_RIGHT: {
                    // Arrows go the way they point: in a right-to-left paragraph, Left moves forward.
                    u32 start, end;
                    ui_text_edit_paragraph_at(edit, state->cursor, &start, &end);
                    UI_TEXT_EDIT_BUFFER paragraph = {.text = edit->text + start, .length = end - start};
                    b8 forward = (event->key == UI_KEY_RIGHT) != ui_text_edit_is_rtl(&paragraph);
                    E_UI_TEXT_MOVE move = forward ? (word ? UI_TEXT_MOVE_WORD_NEXT : UI_TEXT_MOVE_NEXT)
                                                  : (word ? UI_TEXT_MOVE_WORD_PREVIOUS : UI_TEXT_MOVE_PREVIOUS);
                    ui_text_edit_move(edit, state, move, shift);
                } break;
                case UI_KEY_UP:
                case UI_KEY_DOWN:
                    if (is_number) {
                        context->number_steps += event->key == UI_KEY_UP ? 1 : -1;
                    } else if (multiline) {
                        caret_move_lines(context, box, edit, event->key == UI_KEY_UP ? -1 : 1, false, shift);
                        keeps_goal_x = true;
                    } else {
                        ui_text_edit_move(edit, state, event->key == UI_KEY_UP ? UI_TEXT_MOVE_START : UI_TEXT_MOVE_END, shift);
                    }
                    break;
                case UI_KEY_PAGE_UP:
                case UI_KEY_PAGE_DOWN:
                    if (!multiline) break;
                    caret_move_lines(context, box, edit, event->key == UI_KEY_PAGE_UP ? -1 : 1, true, shift);
                    keeps_goal_x = true;
                    break;
                case UI_KEY_HOME:
                case UI_KEY_END:
                    if (multiline && !shortcut) caret_move_line_edge(context, box, edit, event->key == UI_KEY_END, shift);
                    else ui_text_edit_move(edit, state, event->key == UI_KEY_HOME ? UI_TEXT_MOVE_START : UI_TEXT_MOVE_END, shift);
                    break;
                case UI_KEY_BACKSPACE: changed = can_edit && ui_text_edit_delete(edit, state, word ? UI_TEXT_MOVE_WORD_PREVIOUS : UI_TEXT_MOVE_PREVIOUS); break;
                case UI_KEY_DELETE: changed = can_edit && ui_text_edit_delete(edit, state, word ? UI_TEXT_MOVE_WORD_NEXT : UI_TEXT_MOVE_NEXT); break;
                case UI_KEY_ENTER:
                    if (multiline && !shortcut) changed = can_edit && ui_text_edit_insert(edit, state, "\n", 1);
                    else result |= UI_TEXT_INPUT_SUBMITTED;
                    break;
                case UI_KEY_TAB:
                    if ((box->flags & UI_BOX_FLAG_ACCEPT_TAB) && !shortcut && can_edit) {
                        changed = shift ? unindent_current_line(edit, state) : ui_text_edit_insert(edit, state, "    ", 4);
                    }
                    break;
                case UI_KEY_ESCAPE:
                    context->number_edit.is_cancelled = true;
                    ui_focus_set(UI_ID_NONE);
                    break;
                case UI_KEY_A:
                    if (shortcut) ui_text_edit_select_all(edit, state);
                    break;
                case UI_KEY_C:
                    if (shortcut) selection_copy(context, edit, state);
                    break;
                case UI_KEY_X:
                    if (shortcut) {
                        selection_copy(context, edit, state);
                        changed = can_edit && ui_text_edit_selection(state, 0, 0) && ui_text_edit_delete(edit, state, UI_TEXT_MOVE_PREVIOUS);
                    }
                    break;
                case UI_KEY_V:
                    if (shortcut && can_edit && context->config.clipboard_request) context->config.clipboard_request(context->config.platform_user_data);
                    break;
                case UI_KEY_Z:
                case UI_KEY_Y:
                    if (!shortcut || !history) break;
                    from_history = true;
                    changed = event->key == UI_KEY_Y || shift ? ui_text_history_redo(history, edit, state) : ui_text_history_undo(history, edit, state);
                    break;
                default: break;
            }
        }
        b8 moved = state->cursor != before.cursor || state->anchor != before.anchor;
        if (changed) result |= UI_TEXT_INPUT_CHANGED;
        if (history && !from_history) {
            if (changed) ui_text_history_record(history, edit, before, *state);
            else if (moved) ui_text_history_break(history);
        }
        if (changed || moved) {
            context->caret_time = 0.0f;
            if (!keeps_goal_x) context->caret_has_goal_x = false;
        }
    }
    return result;
}
//END Keys

//START Text input and area
// Shows what an input method is composing at the caret, underlined.
static void composition_show(UI_CONTEXT* context, UI_BOX* box, const UI_TEXT_EDIT_BUFFER* edit) {
    u32 cursor = context->focus_edit.cursor, length = context->composition_length;
    char* text = linear_allocator_allocate(&context->frame_memory, edit->length + length + 1);
    UI_TEXT_RUN* run = ui_frame_allocate(sizeof(UI_TEXT_RUN));
    if (!text || !run) return;
    ycopy_memory(text, edit->text, cursor);
    ycopy_memory(text + cursor, context->composition, length);
    ycopy_memory(text + cursor + length, edit->text + cursor, edit->length - cursor);
    text[edit->length + length] = 0;
    *run = (UI_TEXT_RUN){.start = cursor, .end = cursor + length, .flags = UI_TEXT_RUN_FLAG_UNDERLINE};
    box->text = text;
    box->text_length = edit->length + length;
    box->runs = run;
    box->run_count = 1;
}

static void input_style(UI_BOX* box) {
    const UI_THEME* theme = ui_theme_get();
    box->role = UI_ROLE_TEXT_INPUT;
    ui_control_height_set(box);
    box->size[UI_AXIS_X] = UI_GROW(1);
    box->layout.padding = ui_control_padding(theme, theme->padding * 0.75f, theme->padding * 0.5f);
    box->style.background = theme->input;
    box->style.border_width = theme->border_width;
    box->style.corner_radius = theme->corner_radius;
    box->style.text_color = theme->text;
    box->style.font_size = theme->font_size;
}

// Everything about a styled input box except where the text comes from.
static u32 input_update(UI_CONTEXT* context, UI_BOX* box, UI_TEXT_EDIT_BUFFER* edit, b8 handles_pointer) {
    UI_SIGNAL signal = ui_box_signal(box);
    b8 can_edit = !(box->flags & UI_BOX_FLAG_READ_ONLY);
    b8 was_focused = context->focused_id == box->id;
    UI_TEXT_EDIT_STATE before = context->focus_edit;
    u32 result = 0;
    UI_COMPOSITION_LEFT* left = &context->composition_left;
    if (left->id == box->id) {  // it lost focus while composing
        UI_TEXT_EDIT_STATE at = {left->cursor, left->cursor};
        if (can_edit && ui_text_edit_insert(edit, &at, left->text, left->length)) result |= UI_TEXT_INPUT_CHANGED;
        left->id = UI_ID_NONE;
    }
    if (was_focused) {
        ui_text_edit_clamp(edit, &context->focus_edit);  // the app may have changed the text
        if (can_edit && !ui_in_html_scope()) {
            ui_text_history_sync(&context->history, edit);
            // Tapped again: the caret moves, and a closed keyboard comes back.
            b8 is_tapped = handles_pointer && (ui_pointer_drags_content(&context->pointer) ? signal.clicked || signal.long_pressed : signal.press_started);
            if (is_tapped) {
                if (composition_commit(context, edit)) result |= UI_TEXT_INPUT_CHANGED;
                context->text_input_cancelled = true;
                before = context->focus_edit;
            }
        }
    }
    if (handles_pointer) text_pointer_update(context, box, &signal, edit);
    if (context->focused_id == box->id) {
        if (was_focused && (before.cursor != context->focus_edit.cursor || before.anchor != context->focus_edit.anchor)) {
            context->caret_time = 0.0f;
            context->caret_has_goal_x = false;
            ui_text_history_break(&context->history);
        }
        if (context->composition_length && can_edit && ui_text_edit_selection(&context->focus_edit, 0, 0)) {
            // Composing replaces the selection.
            UI_TEXT_EDIT_STATE selected = context->focus_edit;
            ui_text_history_sync(&context->history, edit);
            if (ui_text_edit_delete(edit, &context->focus_edit, UI_TEXT_MOVE_PREVIOUS)) result |= UI_TEXT_INPUT_CHANGED;
            ui_text_history_record(&context->history, edit, selected, context->focus_edit);
        }
        result |= text_keys_apply(context, box, edit, can_edit);
    }
    b8 is_focused = context->focused_id == box->id;
    if (is_focused) {
        b8 moved = !was_focused || before.cursor != context->focus_edit.cursor;
        if (is_multiline(box) && !ui_in_html_scope() && (moved || (result & UI_TEXT_INPUT_CHANGED))) caret_reveal(context, box, edit);
        if (result & UI_TEXT_INPUT_CHANGED) ui_edit_begin(box->id);
        if ((result & UI_TEXT_INPUT_SUBMITTED) && ui_edit_is_active(box->id)) ui_edit_commit(box->id);
    } else if (ui_edit_is_active(box->id) && !(context->number_dragged && context->number_drag_id == box->id)) {
        ui_edit_commit(box->id);  // a number that is dragged isn't focused: its edit ends when it is let go
    }
    const UI_THEME* theme = ui_theme_get();
    box->style.border_color = is_focused ? theme->input_border_focus : theme->input_border;
    if (is_focused && can_edit && context->composition_length) composition_show(context, box, edit);
    else ui_box_text_set_n(box, edit->text, edit->length);
    return result;
}

void ui_text_keys_filter(PFN_ui_text_key filter, void* user) {
    UI_CONTEXT* context = ui_context_get_current();
    if (!context) return;
    context->text_key_filter = filter;
    context->text_key_filter_user = user;
}

u32 ui_text_input(const char* label, char* buffer, u32 capacity) {
    UI_CONTEXT* context = ui_context_get_current();
    UI_BOX* box = ui_box_make(label, UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    if (!context || !box || box->id == UI_ID_NONE || !buffer || capacity == 0) return 0;
    input_style(box);
    buffer[capacity - 1] = 0;
    UI_TEXT_EDIT_BUFFER edit = {.text = buffer, .length = buffer_length(buffer, capacity), .capacity = capacity};
    return input_update(context, box, &edit, true);
}

void ui_text_focus_all(const UI_BOX* field) {
    UI_CONTEXT* context = ui_context_get_current();
    if (!context || !field || field->id == UI_ID_NONE) return;
    ui_focus_set(field->id);
    context->focus_edit = (UI_TEXT_EDIT_STATE){.cursor = field->text ? string_length(field->text) : 0, .anchor = 0};
}

u32 ui_text_area_styled(const char* label, char* buffer, u32 capacity, f32 height, u32 flags, u32 font) {
    UI_CONTEXT* context = ui_context_get_current();
    UI_BOX* box = ui_box_make(label, UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE | UI_BOX_FLAG_MULTILINE | UI_BOX_FLAG_SCROLL_Y | (flags & (UI_BOX_FLAG_READ_ONLY | UI_BOX_FLAG_ACCEPT_TAB)));
    if (!context || !box || box->id == UI_ID_NONE || !buffer || capacity == 0) return 0;
    input_style(box);
    if (font) box->style.font = font;
    box->size[UI_AXIS_Y] = height > 0.0f ? UI_FIXED(height) : UI_GROW(1);
    ui_scrollbar_padding_set(box, TEXT_AREA_SCROLLBAR_WIDTH);
    buffer[capacity - 1] = 0;
    UI_TEXT_EDIT_BUFFER edit = {.text = buffer, .length = buffer_length(buffer, capacity), .capacity = capacity, .is_multiline = true};
    return input_update(context, box, &edit, true);
}

u32 ui_text_area_ex(const char* label, char* buffer, u32 capacity, f32 height, u32 flags) {
    return ui_text_area_styled(label, buffer, capacity, height, flags, 0);
}

u32 ui_text_area(const char* label, char* buffer, u32 capacity, f32 height) {
    return ui_text_area_ex(label, buffer, capacity, height, 0);
}
//END Text input and area

//START Number input
// Reads a number the way people type it: spaces around it, a comma or a point, Arabic digits.
b8 ui_number_parse(const char* text, f64* out_value) {
    f64 value = 0.0, place = 0.0;
    b8 negative = false, has_digits = false;
    for (const u8* c = (const u8*)text; *c; ++c) {
        i32 digit = -1;
        b8 is_point = *c == '.' || *c == ',';
        if (*c >= '0' && *c <= '9') digit = *c - '0';
        else if (c[0] == 0xD9 && c[1] >= 0xA0 && c[1] <= 0xA9) digit = *++c - 0xA0;  // Arabic-Indic
        else if (c[0] == 0xDB && c[1] >= 0xB0 && c[1] <= 0xB9) digit = *++c - 0xB0;  // Persian
        else if (c[0] == 0xD9 && c[1] == 0xAB) is_point = true, ++c;                 // Arabic decimal separator
        if (digit >= 0) {
            has_digits = true;
            if (place == 0.0) {
                value = value * 10.0 + digit;
            } else {
                value += digit * place;
                place *= 0.1;
            }
        } else if (is_point && place == 0.0) {
            place = 0.1;
        } else if (*c == '-' && !has_digits && place == 0.0 && !negative) {
            negative = true;
        } else if (*c != ' ' && *c != '+') {
            return false;
        }
    }
    if (!has_digits) return false;
    *out_value = negative ? -value : value;
    return true;
}

static f64 round_f64(f64 value) { return value < 0.0 ? -(f64)(i64)(-value + 0.5) : (f64)(i64)(value + 0.5); }

#define NUMBER_DECIMALS_SHOWN 3

static u32 step_decimals(f64 step) {
    u32 decimals = 0;
    for (f64 scaled = step; decimals < 6; ++decimals, scaled *= 10.0) {
        f64 off = scaled - round_f64(scaled);
        if (off < 0.0) off = -off;
        if (off < 1.0e-4 && scaled > 0.5) break;
    }
    return decimals;
}

// With as many decimals as the step has, and up to three if the number needs them: 0.75 isn't 0.8, also with steps of 0.1.
static void number_write(char* out, f64 value, u32 decimals) {
    const u32 most = decimals > NUMBER_DECIMALS_SHOWN ? decimals : NUMBER_DECIMALS_SHOWN;
    string_format(out, "%.*f", (i32)most, value);
    u64 length = string_length(out);
    for (u32 i = most; i > decimals && out[length - 1] == '0'; --i) out[--length] = 0;
    if (length && out[length - 1] == '.') out[--length] = 0;
    if (out[0] == '-' && out[1] == '0' && !out[2]) out[0] = '0', out[1] = 0;
}

static f64 number_clamp(f64 value, f64 min, f64 max) {
    if (max <= min) return value;
    return value < min ? min : (value > max ? max : value);
}

// What was typed, or the number as it was if nothing was: it can have more decimals than are shown.
static f64 number_typed(const char* text, f64 value, u32 decimals, f64 min, f64 max) {
    char shown[UI_NUMBER_TEXT_CAPACITY];
    f64 parsed;
    number_write(shown, value, decimals);
    return !strings_equal(text, shown) && ui_number_parse(text, &parsed) ? number_clamp(parsed, min, max) : value;
}

static void number_edit_begin(UI_CONTEXT* context, UI_ID id, const char* text) {
    // Another field was left for this one, and hasn't been built yet to take its number.
    if (context->number_edit.id != UI_ID_NONE && context->number_edit.id != id) context->number_done = context->number_edit;
    context->number_edit = (UI_NUMBER_EDIT){.id = id};
    string_format(context->number_edit.text, "%s", text);
    context->focus_edit = (UI_TEXT_EDIT_STATE){.cursor = string_length(text), .anchor = 0};
}

static b8 number_input(const char* label, f64* value, f64 min, f64 max, f64 step) {
    UI_CONTEXT* context = ui_context_get_current();
    UI_BOX* box = ui_box_make(label, UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    if (!context || !box || box->id == UI_ID_NONE) return false;
    UI_SIGNAL signal = ui_box_signal(box);
    input_style(box);
    const UI_THEME* theme = ui_theme_get();
    if (theme->number.a > 0.0f && context->focused_id != box->id) {
        box->style.background = ui_color_lerp(theme->number, theme->button_hot, box->hot_t);
        box->style.text_align = UI_TEXT_ALIGN_CENTER;
        box->value.is_filled = min == 0.0 && max == 1.0;
    }
    box->value.kind = UI_VALUE_RANGE;
    if (step <= 0.0) step = 0.01;
    u32 decimals = step_decimals(step);
    // 0.01 as f32 is a little less: 20 steps would be 0.19999999.
    f64 scale = 1.0;
    for (u32 i = 0; i < decimals; ++i) scale *= 10.0;
    if (round_f64(step * scale) > 0.0) step = round_f64(step * scale) / scale;
    f64 v = *value;
    char shown[UI_NUMBER_TEXT_CAPACITY];

    // Entered by moving to another field.
    if (context->number_done.id == box->id) {
        if (!context->number_done.is_cancelled) v = number_typed(context->number_done.text, v, decimals, min, max);
        context->number_done.id = UI_ID_NONE;
    }

    // Dragging sideways changes the number; a click without a drag starts typing.
    if (context->focused_id != box->id) {
        f32 dx = 0.0f;
        if (signal.press_started) {
            context->number_drag_id = box->id;
            context->number_drag_origin = context->pointer.position.x;
            context->number_drag_start = context->drag_step_value = v;
            context->number_dragged = false;
        } else if (signal.pressed && context->number_drag_id == box->id) {
            f32 moved = context->pointer.position.x - context->number_drag_origin;
            if (!context->number_dragged && (moved > NUMBER_DRAG_START || moved < -NUMBER_DRAG_START)) {
                context->number_dragged = true;
                ui_edit_begin(box->id);
            }
            if (context->number_dragged) {
                v = number_clamp(context->number_drag_start + round_f64(moved / NUMBER_DRAG_UNITS_PER_STEP) * step, min, max);
                if (v != context->drag_step_value) ui_haptic(UI_HAPTIC_TICK);
                context->drag_step_value = v;
            }
        } else if (context->number_drag_id == box->id) {
            context->number_drag_id = UI_ID_NONE;
            if (context->number_dragged) ui_edit_commit(box->id);
            else if (signal.clicked) ui_focus_set(box->id);
        }
        if (ui_box_external_drag(box, &dx, 0)) {
            f64 before = v;
            v = number_clamp(v + round_f64(dx) * step, min, max);  // in steps
            if (v != before && ui_box_external_touch(box)) ui_haptic(UI_HAPTIC_TICK);
        }
        box->style.cursor = UI_CURSOR_RESIZE_HORIZONTAL;
    }

    number_write(shown, v, decimals);
    b8 is_focused = context->focused_id == box->id;
    if (is_focused && context->number_edit.id != box->id) number_edit_begin(context, box->id, shown);
    b8 is_editing = context->number_edit.id == box->id;
    char* text = is_editing ? context->number_edit.text : shown;
    UI_TEXT_EDIT_BUFFER edit = {.text = text, .length = buffer_length(text, UI_NUMBER_TEXT_CAPACITY), .capacity = UI_NUMBER_TEXT_CAPACITY};
    context->number_steps = 0;
    u32 result = input_update(context, box, &edit, is_focused);

    if (is_editing) {
        is_focused = context->focused_id == box->id;
        b8 is_entered = (result & UI_TEXT_INPUT_SUBMITTED) || context->number_steps || !is_focused;
        if (is_entered) {
            if (!context->number_edit.is_cancelled) v = number_typed(text, v, decimals, min, max);
            v = number_clamp(v + context->number_steps * step, min, max);
            number_write(shown, v, decimals);
            if (is_focused) number_edit_begin(context, box->id, shown);
            else context->number_edit.id = UI_ID_NONE;
            ui_box_text_set(box, shown);
        }
    }

    b8 changed = v != *value;
    *value = v;
    box->value.value = (f32)v;
    box->value.min = (f32)min;
    box->value.max = (f32)max;
    return changed;
}

b8 ui_number_input(const char* label, f32* value, f32 min, f32 max, f32 step) {
    if (!value) return false;
    f64 v = *value;
    if (!number_input(label, &v, min, max, step)) return false;
    f32 before = *value;
    *value = (f32)v;
    return *value != before;
}

b8 ui_number_input_i32(const char* label, i32* value, i32 min, i32 max) {
    if (!value) return false;
    f64 v = *value;
    b8 has_limits = max > min;
    if (!number_input(label, &v, has_limits ? min : -2147483648.0, has_limits ? max : 2147483647.0, 1.0)) return false;
    i32 before = *value;
    *value = (i32)round_f64(v);
    return *value != before;
}
//END Number input

//START Selectable and rich text
UI_BOX* ui_text_selectable(UI_BOX* box) {
    UI_CONTEXT* context = ui_context_get_current();
    if (!context || !box || box->id == UI_ID_NONE || !box->text) return box;
    box->flags |= UI_BOX_FLAG_SELECTABLE | UI_BOX_FLAG_CLICKABLE;
    if (ui_in_html_scope()) return box;
    // Never written to: only moves and copies.
    UI_TEXT_EDIT_BUFFER text = {.text = (char*)box->text, .length = box->text_length, .capacity = box->text_length + 1};
    UI_SIGNAL signal = ui_box_signal(box);
    if (context->focused_id == box->id) ui_text_edit_clamp(&text, &context->focus_edit);
    text_pointer_update(context, box, &signal, &text);
    if (context->focused_id != box->id) return box;
    text_keys_apply(context, box, &text, false);
    // A click that selects nothing gives the keyboard back.
    if (!signal.pressed && !ui_text_edit_selection(&context->focus_edit, 0, 0) && context->focused_id == box->id) ui_focus_set(UI_ID_NONE);
    return box;
}

u32 ui_rich_text(const char* label, const UI_TEXT_SPAN* spans, u32 span_count) {
    UI_CONTEXT* context = ui_context_get_current();
    UI_BOX* box = ui_box_make(label, 0);
    if (!context || !box || !spans) return 0;
    const UI_THEME* theme = ui_theme_get();
    box->role = UI_ROLE_TEXT;
    box->size[UI_AXIS_X] = UI_GROW(1);
    box->style.text_color = theme->text;
    box->style.font_size = theme->font_size;

    u32 length = 0;
    b8 has_links = false;
    for (u32 i = 0; i < span_count; ++i) length += spans[i].text ? (u32)string_length(spans[i].text) : 0;
    char* text = linear_allocator_allocate(&context->frame_memory, length + 1);
    UI_TEXT_RUN* runs = span_count ? ui_frame_allocate(sizeof(UI_TEXT_RUN) * span_count) : 0;
    if (!text || !runs) return 0;
    u32 at = 0;
    for (u32 i = 0; i < span_count; ++i) {
        const UI_TEXT_SPAN* span = &spans[i];
        u32 span_length = span->text ? (u32)string_length(span->text) : 0;
        if (span_length) ycopy_memory(text + at, span->text, span_length);
        runs[i] = (UI_TEXT_RUN){.start = at, .end = at + span_length, .color = span->color, .font_size = span->font_size, .font = span->font, .flags = span->flags, .link = span->link};
        if (span->link) {
            has_links = true;
            if (span->color.a <= 0.0f) runs[i].color = theme->accent;
            runs[i].flags |= UI_TEXT_RUN_FLAG_UNDERLINE;
        }
        at += span_length;
    }
    text[length] = 0;
    box->text = text;
    box->text_length = length;
    box->runs = runs;
    box->run_count = span_count;
    if (!has_links || box->id == UI_ID_NONE) return 0;

    box->flags |= UI_BOX_FLAG_CLICKABLE;
    f32 external = 0.0f;
    if (ui_box_external_value(box, &external)) return (u32)external;
    UI_SIGNAL signal = ui_box_signal(box);
    if (!signal.hovered && !signal.clicked) return 0;
    UI_RECT content = content_rect(box);
    UI_TEXT_EDIT_BUFFER edit = {.text = text, .length = length, .capacity = length + 1};
    UI_TEXT_QUERY query = {.kind = UI_TEXT_QUERY_RUN, .x = context->pointer.position.x - content.x, .y = context->pointer.position.y - content.y};
    query_run(context, box, &edit, &query);
    u32 link = query.offset && query.offset <= span_count ? runs[query.offset - 1].link : 0;
    if (!link) return 0;
    box->style.cursor = UI_CURSOR_HAND;
    return signal.clicked ? link : 0;
}
//END Selectable and rich text
