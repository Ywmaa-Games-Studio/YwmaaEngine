#include "editor_code_keys.h"

#ifdef YUI_YWMAA
#include <string.h>

#define INDENT 4U
#define INDENT_TEXT "    "

//START Text
static b8 is_word_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || (u8)c >= 0x80;
}
static b8 is_blank(char c) { return c == ' ' || c == '\t'; }
static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
static char upper(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 32) : c; }

static void position_move(u32* position, u32 start, u32 end, u32 length) {
    if (*position <= start) return;
    if (*position >= end) *position = *position - (end - start) + length;
    else if (*position > start + length) *position = start + length;
}

// With text 0 only the room is made.
b8 editor_code_replace(UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state, u32 start, u32 end, const char* text, u32 length) {
    if (start > end || end > edit->length || edit->length - (end - start) + length + 1U > edit->capacity) return false;
    memmove(edit->text + start + length, edit->text + end, edit->length - end + 1U);
    if (length && text) memcpy(edit->text + start, text, length);
    edit->length = edit->length - (end - start) + length;
    if (state) {
        position_move(&state->cursor, start, end, length);
        position_move(&state->anchor, start, end, length);
    }
    return true;
}

static u32 line_start(const UI_TEXT_EDIT_BUFFER* edit, u32 offset) {
    while (offset > 0 && edit->text[offset - 1U] != '\n') --offset;
    return offset;
}
static u32 line_end(const UI_TEXT_EDIT_BUFFER* edit, u32 offset) {
    while (offset < edit->length && edit->text[offset] != '\n') ++offset;
    return offset;
}
static u32 blank_end(const UI_TEXT_EDIT_BUFFER* edit, u32 offset) {
    while (offset < edit->length && is_blank(edit->text[offset])) ++offset;
    return offset;
}

void editor_code_line_get(const UI_TEXT_EDIT_BUFFER* edit, u32 offset, u32* out_start, u32* out_end) {
    if (offset > edit->length) offset = edit->length;
    *out_start = line_start(edit, offset);
    *out_end = line_end(edit, offset);
}

b8 editor_code_word_get(const UI_TEXT_EDIT_BUFFER* edit, u32 offset, u32* out_start, u32* out_end) {
    u32 start = offset < edit->length ? offset : edit->length, end = start;
    while (start > 0 && is_word_char(edit->text[start - 1U])) --start;
    while (end < edit->length && is_word_char(edit->text[end])) ++end;
    *out_start = start;
    *out_end = end;
    return end > start;
}

// The lines that are selected, or the caret's. One that is only reached at its start isn't.
static void lines_get(const UI_TEXT_EDIT_BUFFER* edit, const UI_TEXT_EDIT_STATE* state, u32* out_start, u32* out_end) {
    u32 start = state->cursor, end = state->cursor;
    if (ui_text_edit_selection(state, &start, &end) && end > start && edit->text[end - 1U] == '\n') --end;
    *out_start = line_start(edit, start);
    *out_end = line_end(edit, end);
}

typedef struct CODE_PLACE {
    b8 is_string, is_comment;
    i32 depth;  // of brackets, outside of texts and comments
} CODE_PLACE;

static void place_step(CODE_PLACE* place, const char* text, u32* at) {
    const char c = text[*at];
    if (c == '\n') {
        place->is_string = place->is_comment = false;
    } else if (place->is_comment) {
    } else if (place->is_string) {
        if (c == '\\' && text[*at + 1U] && text[*at + 1U] != '\n') ++*at;
        else if (c == '"') place->is_string = false;
    } else if (c == '"') {
        place->is_string = true;
    } else if (c == '#') {
        place->is_comment = true;
    } else if (c == '{' || c == '(' || c == '[') {
        ++place->depth;
    } else if (c == '}' || c == ')' || c == ']') {
        if (place->depth > 0) --place->depth;
    }
    ++*at;
}

static CODE_PLACE place_get(const UI_TEXT_EDIT_BUFFER* edit, u32 from, u32 to) {
    CODE_PLACE place = {0};
    while (from < to) place_step(&place, edit->text, &from);
    return place;
}
void editor_code_place_get(const char* text, u32 offset, b8* out_is_string, b8* out_is_comment) {
    u32 at = offset;
    while (at > 0 && text[at - 1U] != '\n') --at;
    CODE_PLACE place = {0};
    while (at < offset) place_step(&place, text, &at);
    *out_is_string = place.is_string;
    *out_is_comment = place.is_comment;
}
//END Text

//START Lines
static b8 lines_indent(UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state, b8 is_back) {
    u32 start, end;
    lines_get(edit, state, &start, &end);
    b8 changed = false;
    for (u32 at = line_start(edit, end);; at = line_start(edit, at - 1U)) {
        if (is_back) {
            u32 count = edit->text[at] == '\t' ? 1U : 0U;
            while (!count || (count < INDENT && edit->text[at] == ' ')) {
                if (edit->text[at + count] != ' ') break;
                ++count;
            }
            if (count) changed |= editor_code_replace(edit, state, at, at + count, "", 0);
        } else if (line_end(edit, at) > at) {
            changed |= editor_code_replace(edit, state, at, at, INDENT_TEXT, INDENT);
        }
        if (at <= start) break;
    }
    return changed;
}

static b8 comment_toggle(UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state) {
    u32 start, end;
    lines_get(edit, state, &start, &end);
    b8 is_comment = true, has_text = false;
    u32 column = ~0U;
    for (u32 at = start; at <= end; at = line_end(edit, at) + 1U) {
        const u32 text = blank_end(edit, at);
        if (text < line_end(edit, at)) {
            has_text = true;
            is_comment &= edit->text[text] == '#';
            if (text - at < column) column = text - at;
        }
        if (line_end(edit, at) >= edit->length) break;
    }
    if (!has_text) {
        is_comment = false;
        column = 0;
    }
    b8 changed = false;
    for (u32 at = line_start(edit, end);; at = line_start(edit, at - 1U)) {
        const u32 text = blank_end(edit, at);
        if (is_comment && edit->text[text] == '#') changed |= editor_code_replace(edit, state, text, text + (edit->text[text + 1U] == ' ' ? 2U : 1U), "", 0);
        else if (!is_comment && (text < line_end(edit, at) || !has_text)) changed |= editor_code_replace(edit, state, at + column, at + column, "# ", 2);
        if (at <= start) break;
    }
    return changed;
}

static void bytes_reverse(char* text, u32 count) {
    for (u32 i = 0; i < count / 2U; ++i) {
        const char c = text[i];
        text[i] = text[count - 1U - i];
        text[count - 1U - i] = c;
    }
}

static b8 lines_move(UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state, b8 is_up) {
    u32 start, end;
    lines_get(edit, state, &start, &end);
    if (is_up ? start == 0 : end >= edit->length) return false;
    const u32 from = is_up ? line_start(edit, start - 1U) : start, to = is_up ? end : line_end(edit, end + 1U);
    const u32 first = is_up ? start - 1U - from : end - from, second = to - from - first - 1U;
    bytes_reverse(edit->text + from, to - from);
    bytes_reverse(edit->text + from, second);
    bytes_reverse(edit->text + from + second + 1U, first);
    const u32 by = is_up ? first + 1U : second + 1U;
    state->cursor = is_up ? state->cursor - by : state->cursor + by;
    state->anchor = is_up ? state->anchor - by : state->anchor + by;
    ui_text_edit_clamp(edit, state);
    return true;
}

static b8 copy_after(UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state, u32 start, u32 end, b8 is_lines) {
    const u32 length = end - start, by = length + is_lines;
    if (!editor_code_replace(edit, 0, end, end, 0, by)) return false;
    if (is_lines) edit->text[end] = '\n';
    memcpy(edit->text + end + is_lines, edit->text + start, length);
    state->cursor += by;
    state->anchor += by;
    return true;
}

static b8 lines_copy(UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state) {
    u32 start, end;
    lines_get(edit, state, &start, &end);
    return copy_after(edit, state, start, end, true);
}

static b8 lines_delete(UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state) {
    u32 start, end;
    lines_get(edit, state, &start, &end);
    const u32 column = state->cursor - line_start(edit, state->cursor);
    if (end < edit->length) ++end;
    else if (start > 0) --start;
    if (start == end) return false;
    editor_code_replace(edit, 0, start, end, "", 0);
    u32 at = line_start(edit, start < edit->length ? start : edit->length);
    const u32 last = line_end(edit, at);
    at = at + column < last ? at + column : last;
    *state = (UI_TEXT_EDIT_STATE){at, at};
    ui_text_edit_clamp(edit, state);
    return true;
}

static b8 lines_join(UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state) {
    u32 start, end;
    lines_get(edit, state, &start, &end);
    b8 changed = false;
    u32 at = line_end(edit, start);
    const b8 is_one = at == end;
    while (at < edit->length && (is_one ? !changed : at < end)) {
        const u32 next = blank_end(edit, at + 1U), before = edit->length;
        u32 from = at;
        while (from > start && is_blank(edit->text[from - 1U])) --from;
        const b8 has_space = from > start && next < edit->length && edit->text[next] != '\n';
        if (!editor_code_replace(edit, state, from, next, " ", has_space)) break;
        end -= before - edit->length;
        if (is_one) state->cursor = state->anchor = from;
        changed = true;
        at = line_end(edit, from);
    }
    return changed;
}

static b8 blanks_trim(UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state) {
    b8 changed = false;
    for (u32 end = edit->length;;) {
        const u32 start = line_start(edit, end);
        u32 from = end;
        while (from > start && is_blank(edit->text[from - 1U])) --from;
        if (from < end) changed |= editor_code_replace(edit, state, from, end, "", 0);
        if (start == 0) break;
        end = start - 1U;
    }
    return changed;
}

// As deep as the brackets are.
static b8 lines_auto_indent(UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state) {
    u32 start, end;
    lines_get(edit, state, &start, &end);
    b8 changed = false;
    for (u32 at = start; at <= end;) {
        const u32 text = blank_end(edit, at), has = text - at;
        i32 depth = place_get(edit, 0, at).depth;
        const char c = edit->text[text];
        if (depth > 0 && (c == '}' || c == ')' || c == ']')) --depth;
        u32 wanted = text == line_end(edit, at) ? 0 : (u32)depth * INDENT;
        b8 is_same = wanted == has;
        for (u32 i = at; i < text; ++i) is_same &= edit->text[i] == ' ';
        if (!is_same && editor_code_replace(edit, state, at, text, 0, wanted)) {
            memset(edit->text + at, ' ', wanted);
            end = end - has + wanted;
            changed = true;
        }
        at = line_end(edit, at);
        if (at >= edit->length) break;
        ++at;
    }
    return changed;
}
//END Lines

//START Typing
static b8 selection_delete(UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state) {
    return ui_text_edit_selection(state, 0, 0) && ui_text_edit_delete(edit, state, UI_TEXT_MOVE_PREVIOUS);
}

static b8 line_begin(UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state) {
    b8 changed = selection_delete(edit, state);
    const u32 at = state->cursor, start = line_start(edit, at);
    u32 indent = blank_end(edit, start) - start;
    if (indent > at - start) indent = at - start;
    u32 before = at;
    while (before > start && is_blank(edit->text[before - 1U])) --before;
    const char opener = before > start ? edit->text[before - 1U] : 0, next = edit->text[at];
    const b8 is_open = opener == '{' || opener == '(' || opener == '[';
    const b8 is_pair = is_open && (next == '}' || next == ')' || next == ']');
    const u32 added = 1U + indent + (is_open ? INDENT : 0);
    if (!editor_code_replace(edit, 0, at, at, 0, added + (is_pair ? 1U + indent : 0))) return changed;
    edit->text[at] = '\n';
    memcpy(edit->text + at + 1U, edit->text + start, indent);
    if (is_open) memset(edit->text + at + 1U + indent, ' ', INDENT);
    if (is_pair) {
        edit->text[at + added] = '\n';
        memcpy(edit->text + at + added + 1U, edit->text + start, indent);
    }
    state->cursor = state->anchor = at + added;
    return true;
}

static b8 line_above_begin(UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state) {
    const u32 start = line_start(edit, state->cursor), indent = blank_end(edit, start) - start;
    if (!editor_code_replace(edit, 0, start, start, 0, indent + 1U)) return false;
    memcpy(edit->text + start, edit->text + start + indent + 1U, indent);
    edit->text[start + indent] = '\n';
    state->cursor = state->anchor = start + indent;
    return true;
}

static char closer_get(char c) { return c == '(' ? ')' : c == '[' ? ']' : c == '{' ? '}' : c == '"' ? '"' : 0; }

// Brackets and quotes come in pairs.
static E_EDITOR_CODE_KEY char_type(UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state, char c) {
    const char closer = closer_get(c);
    const b8 is_closing = c == ')' || c == ']' || c == '}' || c == '"';
    if (!closer && !is_closing) return EDITOR_CODE_KEY_NONE;
    const char pair[2] = {c, closer};
    u32 start, end;
    if (ui_text_edit_selection(state, &start, &end)) {
        if (!closer) return EDITOR_CODE_KEY_NONE;
        if (edit->length + 3U > edit->capacity) return EDITOR_CODE_KEY_MOVED;
        editor_code_replace(edit, 0, end, end, &pair[1], 1);
        editor_code_replace(edit, 0, start, start, &pair[0], 1);
        ++state->cursor;
        ++state->anchor;
        return EDITOR_CODE_KEY_CHANGED;
    }
    const u32 at = state->cursor, first = line_start(edit, at);
    const char next = edit->text[at], previous = at > first ? edit->text[at - 1U] : 0;
    const CODE_PLACE place = place_get(edit, first, at);
    if (is_closing && next == c && !place.is_comment && (c == '"' ? place.is_string && previous != '\\' : !place.is_string)) {
        state->cursor = state->anchor = at + 1U;
        return EDITOR_CODE_KEY_MOVED;
    }
    if (place.is_comment || place.is_string) return EDITOR_CODE_KEY_NONE;
    if (c == '}' && at > first && blank_end(edit, first) >= at) {
        // The end of a block is as far as its start.
        const u32 removed = at - first < INDENT ? at - first : INDENT;
        editor_code_replace(edit, state, at - removed, at, "}", 1);
        state->cursor = state->anchor = at - removed + 1U;
        return EDITOR_CODE_KEY_CHANGED;
    }
    if (!closer || is_word_char(next) || next == '"' || (c == '"' && is_word_char(previous))) return EDITOR_CODE_KEY_NONE;
    if (!editor_code_replace(edit, 0, at, at, pair, 2)) return EDITOR_CODE_KEY_NONE;
    state->cursor = state->anchor = at + 1U;
    return EDITOR_CODE_KEY_CHANGED;
}

static E_EDITOR_CODE_KEY back_delete(UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state) {
    const u32 at = state->cursor;
    if (ui_text_edit_selection(state, 0, 0) || at == 0) return EDITOR_CODE_KEY_NONE;
    const u32 first = line_start(edit, at);
    const char closer = closer_get(edit->text[at - 1U]);
    if (closer && edit->text[at] == closer) {
        editor_code_replace(edit, state, at - 1U, at + 1U, "", 0);
        state->cursor = state->anchor = at - 1U;
        return EDITOR_CODE_KEY_CHANGED;
    }
    if (at - first < 2U) return EDITOR_CODE_KEY_NONE;
    for (u32 i = first; i < at; ++i) if (edit->text[i] != ' ') return EDITOR_CODE_KEY_NONE;
    const u32 removed = (at - first - 1U) % INDENT + 1U;
    editor_code_replace(edit, state, at - removed, at, "", 0);
    state->cursor = state->anchor = at - removed;
    return EDITOR_CODE_KEY_CHANGED;
}

typedef enum E_CODE_CASE { CODE_CASE_UPPER, CODE_CASE_LOWER, CODE_CASE_CAPITAL } E_CODE_CASE;
static b8 case_change(UI_TEXT_EDIT_BUFFER* edit, const UI_TEXT_EDIT_STATE* state, E_CODE_CASE to) {
    u32 start, end;
    if (!ui_text_edit_selection(state, &start, &end) && !editor_code_word_get(edit, state->cursor, &start, &end)) return false;
    b8 changed = false;
    for (u32 i = start; i < end; ++i) {
        const char c = edit->text[i];
        const b8 is_first = i == start || !is_word_char(edit->text[i - 1U]) || edit->text[i - 1U] == '_';
        edit->text[i] = to == CODE_CASE_UPPER || (to == CODE_CASE_CAPITAL && is_first) ? upper(c) : lower(c);
        changed |= edit->text[i] != c;
    }
    return changed;
}

// The word, and then the next place of what is selected.
static void next_select(const UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state) {
    u32 start, end;
    if (!ui_text_edit_selection(state, &start, &end)) {
        if (editor_code_word_get(edit, state->cursor, &start, &end)) *state = (UI_TEXT_EDIT_STATE){.cursor = end, .anchor = start};
        return;
    }
    const u32 length = end - start;
    for (u32 i = 1; i <= edit->length; ++i) {
        const u32 at = (start + i) % edit->length;
        if (at + length > edit->length || memcmp(edit->text + at, edit->text + start, length) != 0) continue;
        *state = (UI_TEXT_EDIT_STATE){.cursor = at + length, .anchor = at};
        return;
    }
}
//END Typing

E_EDITOR_CODE_KEY editor_code_key_apply(UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state, const UI_KEY_EVENT* event) {
#define CHANGED_IF(what) ((what) ? EDITOR_CODE_KEY_CHANGED : EDITOR_CODE_KEY_MOVED)
    if (event->type == UI_KEY_EVENT_CHAR) return event->codepoint < 0x80 ? char_type(edit, state, (char)event->codepoint) : EDITOR_CODE_KEY_NONE;
    if (event->type != UI_KEY_EVENT_KEY) return EDITOR_CODE_KEY_NONE;
    const b8 shift = (event->modifiers & UI_MODIFIER_SHIFT) != 0, shortcut = (event->modifiers & UI_MODIFIER_SHORTCUT) != 0, alt = (event->modifiers & UI_MODIFIER_ALT) != 0;
    switch (event->key) {
        case UI_KEY_ENTER:
            if (alt) break;
            if (shortcut && shift) return CHANGED_IF(line_above_begin(edit, state));
            if (shortcut) state->cursor = state->anchor = line_end(edit, state->cursor);
            return CHANGED_IF(line_begin(edit, state));
        case UI_KEY_TAB: {
            u32 start, end;
            if (shortcut || alt) break;
            if (shift || (ui_text_edit_selection(state, &start, &end) && memchr(edit->text + start, '\n', end - start))) return CHANGED_IF(lines_indent(edit, state, shift));
        } break;
        case UI_KEY_BACKSPACE:
            if (!shortcut && !alt) return back_delete(edit, state);
            break;
        case UI_KEY_HOME: {
            // To the text of the line first.
            if (shortcut || alt) break;
            const u32 start = line_start(edit, state->cursor), text = blank_end(edit, start);
            ui_text_edit_set_cursor(edit, state, state->cursor == text ? start : text, shift);
            return EDITOR_CODE_KEY_MOVED;
        }
        case UI_KEY_ESCAPE:
            if (!ui_text_edit_selection(state, 0, 0)) break;
            state->anchor = state->cursor;
            return EDITOR_CODE_KEY_MOVED;
        case UI_KEY_UP:
        case UI_KEY_DOWN:
            if (alt && !shortcut && !shift) return CHANGED_IF(lines_move(edit, state, event->key == UI_KEY_UP));
            if (alt && shortcut && !shift && event->key == UI_KEY_DOWN) return CHANGED_IF(lines_copy(edit, state));
            break;
        case UI_KEY_K:
            if (shortcut && !alt) return CHANGED_IF(shift ? lines_delete(edit, state) : comment_toggle(edit, state));
            break;
        case UI_KEY_SLASH:
            if (shortcut && !alt) return CHANGED_IF(comment_toggle(edit, state));
            break;
        case UI_KEY_J:
            if (shortcut && shift && !alt) return CHANGED_IF(lines_join(edit, state));
            break;
        case UI_KEY_D: {
            if (!shortcut || alt) break;
            u32 start, end;
            if (!shift) {
                next_select(edit, state);
                return EDITOR_CODE_KEY_MOVED;
            }
            return CHANGED_IF(ui_text_edit_selection(state, &start, &end) ? copy_after(edit, state, start, end, false) : lines_copy(edit, state));
        }
        case UI_KEY_G: {
            u32 start, end;
            if (!alt || shortcut || shift) break;
            if (editor_code_word_get(edit, state->cursor, &start, &end)) *state = (UI_TEXT_EDIT_STATE){.cursor = end, .anchor = start};
            return EDITOR_CODE_KEY_MOVED;
        }
        case UI_KEY_I:
            if (shortcut && !alt && !shift) return CHANGED_IF(lines_auto_indent(edit, state));
            break;
        case UI_KEY_T:
            if (shortcut && alt && !shift) return CHANGED_IF(blanks_trim(edit, state));
            break;
        case UI_KEY_X: {
            // Without a selection, the whole line. The text area cuts it.
            u32 start, end;
            if (!shortcut || alt || shift || ui_text_edit_selection(state, 0, 0)) break;
            editor_code_line_get(edit, state->cursor, &start, &end);
            *state = (UI_TEXT_EDIT_STATE){.cursor = end < edit->length ? end + 1U : end, .anchor = start};
        } break;
        case UI_KEY_F4:
        case UI_KEY_F5:
        case UI_KEY_F6:
            if (shift && !shortcut && !alt) return CHANGED_IF(case_change(edit, state, event->key == UI_KEY_F4 ? CODE_CASE_UPPER : event->key == UI_KEY_F5 ? CODE_CASE_LOWER : CODE_CASE_CAPITAL));
            break;
        default: break;
    }
    return EDITOR_CODE_KEY_NONE;
#undef CHANGED_IF
}

//START Find
static b8 is_at(const char* text, u32 length, u32 at, const char* needle, u32 needle_length, b8 matches_case) {
    if (at + needle_length > length) return false;
    for (u32 i = 0; i < needle_length; ++i) {
        if (matches_case ? text[at + i] != needle[i] : lower(text[at + i]) != lower(needle[i])) return false;
    }
    return true;
}

b8 editor_code_find(const char* text, u32 length, const char* needle, u32 from, b8 is_backwards, b8 matches_case, u32* out_start) {
    const u32 needle_length = (u32)strlen(needle);
    if (!needle_length || needle_length > length) return false;
    const u32 places = length - needle_length + 1U;
    if (from > places) from = is_backwards ? places : 0;
    for (u32 i = 0; i < places; ++i) {
        const u32 at = is_backwards ? (from + places - 1U - i) % places : (from + i) % places;
        if (!is_at(text, length, at, needle, needle_length, matches_case)) continue;
        *out_start = at;
        return true;
    }
    return false;
}

u32 editor_code_find_count(const char* text, u32 length, const char* needle, b8 matches_case, u32 current, u32* out_index) {
    const u32 needle_length = (u32)strlen(needle);
    u32 count = 0;
    if (out_index) *out_index = 0;
    for (u32 at = 0; needle_length && at + needle_length <= length;) {
        if (!is_at(text, length, at, needle, needle_length, matches_case)) {
            ++at;
            continue;
        }
        ++count;
        if (at == current && out_index) *out_index = count;
        at += needle_length;
    }
    return count;
}

u32 editor_code_replace_all(UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state, const char* needle, const char* with, b8 matches_case) {
    const u32 needle_length = (u32)strlen(needle), length = (u32)strlen(with);
    u32 count = 0;
    for (u32 at = 0; needle_length && at + needle_length <= edit->length;) {
        if (!is_at(edit->text, edit->length, at, needle, needle_length, matches_case)) {
            ++at;
            continue;
        }
        if (!editor_code_replace(edit, state, at, at + needle_length, with, length)) break;
        at += length;
        ++count;
    }
    return count;
}

u32 editor_code_name_replace(UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state, const char* name, const char* to) {
    const u32 name_length = (u32)strlen(name), length = (u32)strlen(to);
    CODE_PLACE place = {0};
    u32 count = 0;
    for (u32 at = 0; name_length && at < edit->length;) {
        if (place.is_string || place.is_comment || !is_word_char(edit->text[at])) {
            place_step(&place, edit->text, &at);
            continue;
        }
        u32 end = at;
        while (end < edit->length && is_word_char(edit->text[end])) ++end;
        if (end - at == name_length && memcmp(edit->text + at, name, name_length) == 0) {
            if (!editor_code_replace(edit, state, at, end, to, length)) break;
            end = at + length;
            ++count;
        }
        at = end;
    }
    return count;
}
//END Find

#endif  // YUI_YWMAA
