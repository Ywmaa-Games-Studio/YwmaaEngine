#include "ui_text_edit.h"

//START UTF-8
// Decodes the codepoint at offset. Returns its byte length; invalid bytes decode as one byte
// with *out_codepoint = 0xFFFFFFFF.
static u32 utf8_decode(const char* text, u32 length, u32 offset, u32* out_codepoint) {
    const u8* b = (const u8*)text + offset;
    u32 left = length - offset;
    u32 cp, n;
    if (b[0] < 0x80) {
        *out_codepoint = b[0];
        return 1;
    } else if ((b[0] & 0xE0) == 0xC0) {
        cp = b[0] & 0x1F, n = 2;
    } else if ((b[0] & 0xF0) == 0xE0) {
        cp = b[0] & 0x0F, n = 3;
    } else if ((b[0] & 0xF8) == 0xF0) {
        cp = b[0] & 0x07, n = 4;
    } else {
        *out_codepoint = 0xFFFFFFFF;
        return 1;
    }
    if (n > left) {
        *out_codepoint = 0xFFFFFFFF;
        return 1;
    }
    for (u32 i = 1; i < n; ++i) {
        if ((b[i] & 0xC0) != 0x80) {
            *out_codepoint = 0xFFFFFFFF;
            return 1;
        }
        cp = (cp << 6) | (b[i] & 0x3F);
    }
    static const u32 min_for_length[5] = {0, 0, 0x80, 0x800, 0x10000};
    if (cp < min_for_length[n] || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
        *out_codepoint = 0xFFFFFFFF;
        return 1;
    }
    *out_codepoint = cp;
    return n;
}

static u32 utf8_encode(u32 cp, char* out) {
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    } else if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    } else if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

// Back to the start of the codepoint that contains offset (or ends right before it, if offset
// is a boundary already: then offset itself).
static u32 utf8_boundary_at_or_before(const char* text, u32 offset) {
    while (offset > 0 && (((const u8*)text)[offset] & 0xC0) == 0x80) offset--;
    return offset;
}

static u32 utf8_previous(const char* text, u32 offset) {
    if (offset == 0) return 0;
    return utf8_boundary_at_or_before(text, offset - 1);
}
//END UTF-8

//START Character classes
// Combining marks, joiners and variation selectors: they belong to the character before them.
static b8 is_mark(u32 cp) {
    return (cp >= 0x0300 && cp <= 0x036F) || (cp >= 0x0483 && cp <= 0x0489) || (cp >= 0x0591 && cp <= 0x05BD) ||
           cp == 0x05BF || cp == 0x05C1 || cp == 0x05C2 || cp == 0x05C4 || cp == 0x05C5 || cp == 0x05C7 ||
           (cp >= 0x0610 && cp <= 0x061A) || (cp >= 0x064B && cp <= 0x065F) || cp == 0x0670 ||
           (cp >= 0x06D6 && cp <= 0x06DC) || (cp >= 0x06DF && cp <= 0x06E4) || cp == 0x06E7 || cp == 0x06E8 ||
           (cp >= 0x06EA && cp <= 0x06ED) || (cp >= 0x1AB0 && cp <= 0x1AFF) || (cp >= 0x1DC0 && cp <= 0x1DFF) ||
           cp == 0x200C || cp == 0x200D || (cp >= 0x20D0 && cp <= 0x20FF) || (cp >= 0xFE00 && cp <= 0xFE0F) ||
           (cp >= 0xFE20 && cp <= 0xFE2F) || (cp >= 0xE0100 && cp <= 0xE01EF);
}

static b8 is_space(u32 cp) {
    return cp <= 0x20 || cp == 0xA0 || cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200B) || cp == 0x2028 ||
           cp == 0x2029 || cp == 0x202F || cp == 0x205F || cp == 0x3000;
}

static b8 is_punctuation(u32 cp) {
    if (cp < 0x80) {
        return (cp >= 0x21 && cp <= 0x2F) || (cp >= 0x3A && cp <= 0x40) || (cp >= 0x5B && cp <= 0x60) || (cp >= 0x7B && cp <= 0x7E);
    }
    return (cp >= 0xA1 && cp <= 0xBF && cp != 0xAA && cp != 0xB5 && cp != 0xBA) || cp == 0xD7 || cp == 0xF7 ||
           cp == 0x060C || cp == 0x061B || cp == 0x061F || cp == 0x066A || cp == 0x066B || cp == 0x066C || cp == 0x06D4 ||
           (cp >= 0x2010 && cp <= 0x2027) || (cp >= 0x2030 && cp <= 0x205E) || (cp >= 0x3001 && cp <= 0x3003);
}

// Identifier/connector characters that count as part of a word even though is_punctuation()
// keeps them neutral for RTL detection.
static b8 is_word_connector(u32 cp) {
    return cp == '_' || cp == '$' || cp == 0x203F || cp == 0x2040 || cp == 0x2054 ||
           cp == 0xFE33 || cp == 0xFE34 || (cp >= 0xFE4D && cp <= 0xFE4F) || cp == 0xFF3F;
}

// Part of a word for Ctrl+arrow moves and double-click selection: letters, digits, marks,
// and identifier connectors such as '_'.
static b8 is_word(u32 cp) {
    return cp != 0xFFFFFFFF && (is_word_connector(cp) || (!is_space(cp) && !is_punctuation(cp)));
}

static u8 word_class(u32 cp) {
    if (is_word(cp)) return 2;
    if (is_space(cp)) return 1;
    return 0;
}
//END Character classes

//START Moves
static u32 codepoint_at(const UI_TEXT_EDIT_BUFFER* buffer, u32 offset) {
    u32 cp;
    utf8_decode(buffer->text, buffer->length, offset, &cp);
    return cp;
}

// After the character at offset, with the marks that follow it.
static u32 next_character(const UI_TEXT_EDIT_BUFFER* buffer, u32 offset) {
    if (offset >= buffer->length) return buffer->length;
    u32 cp;
    offset += utf8_decode(buffer->text, buffer->length, offset, &cp);
    while (offset < buffer->length) {
        u32 n = utf8_decode(buffer->text, buffer->length, offset, &cp);
        if (!is_mark(cp)) break;
        offset += n;
    }
    return offset;
}

// Before the character that ends at offset, marks included.
static u32 previous_character(const UI_TEXT_EDIT_BUFFER* buffer, u32 offset) {
    while (offset > 0) {
        offset = utf8_previous(buffer->text, offset);
        if (!is_mark(codepoint_at(buffer, offset))) break;
    }
    return offset;
}

static u32 word_previous(const UI_TEXT_EDIT_BUFFER* buffer, u32 offset) {
    // Skip what isn't a word, then the word.
    while (offset > 0 && !is_word(codepoint_at(buffer, utf8_previous(buffer->text, offset)))) {
        offset = utf8_previous(buffer->text, offset);
    }
    while (offset > 0 && is_word(codepoint_at(buffer, utf8_previous(buffer->text, offset)))) {
        offset = utf8_previous(buffer->text, offset);
    }
    return offset;
}

static u32 word_next(const UI_TEXT_EDIT_BUFFER* buffer, u32 offset) {
    u32 cp;
    while (offset < buffer->length) {
        u32 n = utf8_decode(buffer->text, buffer->length, offset, &cp);
        if (is_word(cp)) break;
        offset += n;
    }
    while (offset < buffer->length) {
        u32 n = utf8_decode(buffer->text, buffer->length, offset, &cp);
        if (!is_word(cp)) break;
        offset += n;
    }
    return offset;
}

static u32 move_target(const UI_TEXT_EDIT_BUFFER* buffer, u32 offset, E_UI_TEXT_MOVE move) {
    switch (move) {
        case UI_TEXT_MOVE_PREVIOUS: return previous_character(buffer, offset);
        case UI_TEXT_MOVE_NEXT: return next_character(buffer, offset);
        case UI_TEXT_MOVE_WORD_PREVIOUS: return word_previous(buffer, offset);
        case UI_TEXT_MOVE_WORD_NEXT: return word_next(buffer, offset);
        case UI_TEXT_MOVE_START: return 0;
        case UI_TEXT_MOVE_END: return buffer->length;
    }
    return offset;
}

void ui_text_edit_clamp(const UI_TEXT_EDIT_BUFFER* buffer, UI_TEXT_EDIT_STATE* state) {
    if (!buffer || !state) return;
    if (state->cursor > buffer->length) state->cursor = buffer->length;
    if (state->anchor > buffer->length) state->anchor = buffer->length;
    state->cursor = utf8_boundary_at_or_before(buffer->text, state->cursor);
    state->anchor = utf8_boundary_at_or_before(buffer->text, state->anchor);
}

b8 ui_text_edit_selection(const UI_TEXT_EDIT_STATE* state, u32* out_start, u32* out_end) {
    u32 start = state->cursor < state->anchor ? state->cursor : state->anchor;
    u32 end = state->cursor < state->anchor ? state->anchor : state->cursor;
    if (out_start) *out_start = start;
    if (out_end) *out_end = end;
    return start != end;
}

void ui_text_edit_move(const UI_TEXT_EDIT_BUFFER* buffer, UI_TEXT_EDIT_STATE* state, E_UI_TEXT_MOVE move, b8 extend) {
    if (!buffer || !state) return;
    ui_text_edit_clamp(buffer, state);
    u32 start, end;
    if (!extend && ui_text_edit_selection(state, &start, &end) && (move == UI_TEXT_MOVE_PREVIOUS || move == UI_TEXT_MOVE_NEXT)) {
        state->cursor = state->anchor = move == UI_TEXT_MOVE_PREVIOUS ? start : end;
        return;
    }
    state->cursor = move_target(buffer, state->cursor, move);
    if (!extend) state->anchor = state->cursor;
}

void ui_text_edit_set_cursor(const UI_TEXT_EDIT_BUFFER* buffer, UI_TEXT_EDIT_STATE* state, u32 offset, b8 extend) {
    if (!buffer || !state) return;
    if (offset > buffer->length) offset = buffer->length;
    state->cursor = utf8_boundary_at_or_before(buffer->text, offset);
    if (!extend) state->anchor = state->cursor;
    ui_text_edit_clamp(buffer, state);
}

void ui_text_edit_word_at(const UI_TEXT_EDIT_BUFFER* buffer, u32 offset, u32* out_start, u32* out_end) {
    if (offset > buffer->length) offset = buffer->length;
    offset = utf8_boundary_at_or_before(buffer->text, offset);
    u8 cls = 1;
    if (offset < buffer->length) {
        u32 cp = codepoint_at(buffer, offset);
        cls = cp == '\n' ? 1 : word_class(cp);
    }
    if (cls != 2 && offset > 0) {
        u32 prev_cp = codepoint_at(buffer, utf8_previous(buffer->text, offset));
        if (prev_cp != '\n' && is_word(prev_cp)) cls = 2;
        else if (offset == buffer->length && prev_cp != '\n') cls = word_class(prev_cp);
    }
    u32 start = offset, end = offset;
    while (start > 0) {
        u32 previous = utf8_previous(buffer->text, start), cp = codepoint_at(buffer, previous);
        if (word_class(cp) != cls || cp == '\n') break;
        start = previous;
    }
    while (end < buffer->length) {
        u32 cp, n = utf8_decode(buffer->text, buffer->length, end, &cp);
        if (word_class(cp) != cls || cp == '\n') break;
        end += n;
    }
    *out_start = start;
    *out_end = end;
}

void ui_text_edit_paragraph_at(const UI_TEXT_EDIT_BUFFER* buffer, u32 offset, u32* out_start, u32* out_end) {
    u32 start = offset < buffer->length ? offset : buffer->length, end = start;
    while (start > 0 && buffer->text[start - 1] != '\n') start--;
    while (end < buffer->length && buffer->text[end] != '\n') end++;
    *out_start = start;
    *out_end = end;
}

void ui_text_edit_select_all(const UI_TEXT_EDIT_BUFFER* buffer, UI_TEXT_EDIT_STATE* state) {
    if (!buffer || !state) return;
    state->anchor = 0;
    state->cursor = buffer->length;
}
//END Moves

//START Changes
static void remove_range(UI_TEXT_EDIT_BUFFER* buffer, u32 start, u32 end) {
    u32 tail = buffer->length - end;
    for (u32 i = 0; i < tail; ++i) buffer->text[start + i] = buffer->text[end + i];
    buffer->length -= end - start;
    buffer->text[buffer->length] = 0;
}

static b8 delete_selection(UI_TEXT_EDIT_BUFFER* buffer, UI_TEXT_EDIT_STATE* state) {
    u32 start, end;
    if (!ui_text_edit_selection(state, &start, &end)) return false;
    remove_range(buffer, start, end);
    state->cursor = state->anchor = start;
    return true;
}

b8 ui_text_edit_insert(UI_TEXT_EDIT_BUFFER* buffer, UI_TEXT_EDIT_STATE* state, const char* text, u32 length) {
    if (!buffer || !state || !buffer->text || buffer->capacity == 0) return false;
    ui_text_edit_clamp(buffer, state);
    b8 changed = delete_selection(buffer, state);
    if (!text) return changed;

    u32 offset = 0;
    while (offset < length) {
        u32 cp;
        u32 n = utf8_decode(text, length, offset, &cp);
        offset += n;
        if (cp == 0xFFFFFFFF) continue;
        if (cp == '\r' && offset < length && text[offset] == '\n') continue;  // CRLF: one newline
        if (cp == '\r') cp = '\n';
        if (!(buffer->is_multiline && (cp == '\n' || cp == '\t')) && (cp < 0x20 || cp == 0x7F)) cp = ' ';
        char bytes[4];
        u32 size = utf8_encode(cp, bytes);
        if (buffer->length + size + 1 > buffer->capacity) break;  // doesn't fit: stop here
        for (u32 i = buffer->length; i > state->cursor; --i) buffer->text[i - 1 + size] = buffer->text[i - 1];
        for (u32 i = 0; i < size; ++i) buffer->text[state->cursor + i] = bytes[i];
        buffer->length += size;
        buffer->text[buffer->length] = 0;
        state->cursor += size;
        changed = true;
    }
    state->anchor = state->cursor;
    return changed;
}

b8 ui_text_edit_delete(UI_TEXT_EDIT_BUFFER* buffer, UI_TEXT_EDIT_STATE* state, E_UI_TEXT_MOVE move) {
    if (!buffer || !state || !buffer->text) return false;
    ui_text_edit_clamp(buffer, state);
    if (delete_selection(buffer, state)) return true;
    u32 target;
    if (move == UI_TEXT_MOVE_PREVIOUS) {
        // One codepoint, so a mark can be taken off its letter.
        target = utf8_previous(buffer->text, state->cursor);
    } else {
        target = move_target(buffer, state->cursor, move);
    }
    u32 start = target < state->cursor ? target : state->cursor;
    u32 end = target < state->cursor ? state->cursor : target;
    if (start == end) return false;
    remove_range(buffer, start, end);
    state->cursor = state->anchor = start;
    return true;
}
//END Changes

b8 ui_text_edit_is_rtl(const UI_TEXT_EDIT_BUFFER* buffer) {
    if (!buffer || !buffer->text) return false;
    u32 offset = 0;
    while (offset < buffer->length) {
        u32 cp;
        offset += utf8_decode(buffer->text, buffer->length, offset, &cp);
        if ((cp >= 0x0590 && cp <= 0x08FF) || (cp >= 0xFB1D && cp <= 0xFDFF) || (cp >= 0xFE70 && cp <= 0xFEFF) ||
            (cp >= 0x10800 && cp <= 0x10FFF) || (cp >= 0x1E800 && cp <= 0x1EFFF)) {
            // Arabic-Indic digits and Arabic punctuation are weak or neutral, not strong.
            if ((cp >= 0x0660 && cp <= 0x0669) || (cp >= 0x06F0 && cp <= 0x06F9) || is_punctuation(cp) || is_mark(cp)) continue;
            return true;
        }
        if ((cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z') || (cp >= 0xC0 && cp != 0xD7 && cp != 0xF7 && !is_space(cp) &&
                                                                     !is_punctuation(cp) && !is_mark(cp))) {
            return false;
        }
    }
    return false;
}
