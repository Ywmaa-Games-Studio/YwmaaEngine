#pragma once
// UTF-8 text editing: caret, selection, insert and delete (UISystem.md, section 3).
// Pure functions over a caller-owned buffer, used by the RENDERED text input. Positions are byte
// offsets, always on a codepoint boundary. Moving the caret steps over combining marks, so it
// never stops between a letter and its accent (or an Arabic letter and its harakat);
// Backspace still removes one codepoint at a time, like browsers do.

#include "defines.h"

typedef struct UI_TEXT_EDIT_BUFFER {
    char* text;    // zero-terminated
    u32 length;    // bytes, without the terminator
    u32 capacity;  // bytes, terminator included
    b8 is_multiline;  // newlines and tabs can be inserted
} UI_TEXT_EDIT_BUFFER;

typedef struct UI_TEXT_EDIT_STATE {
    u32 cursor;  // where the caret is
    u32 anchor;  // the other end of the selection; == cursor when nothing is selected
} UI_TEXT_EDIT_STATE;

typedef enum E_UI_TEXT_MOVE {
    UI_TEXT_MOVE_PREVIOUS,       // one character back (logical order)
    UI_TEXT_MOVE_NEXT,           // one character forward
    UI_TEXT_MOVE_WORD_PREVIOUS,  // to the start of this or the previous word
    UI_TEXT_MOVE_WORD_NEXT,      // to the end of this or the next word
    UI_TEXT_MOVE_START,
    UI_TEXT_MOVE_END
} E_UI_TEXT_MOVE;

// Moves the caret. extend keeps the anchor (Shift); otherwise a selection collapses: to its start
// or end for PREVIOUS/NEXT, like text fields do.
YAPI void ui_text_edit_move(const UI_TEXT_EDIT_BUFFER* buffer, UI_TEXT_EDIT_STATE* state, E_UI_TEXT_MOVE move, b8 extend);
// Puts the caret at offset (moved back to a codepoint boundary). extend keeps the anchor.
YAPI void ui_text_edit_set_cursor(const UI_TEXT_EDIT_BUFFER* buffer, UI_TEXT_EDIT_STATE* state, u32 offset, b8 extend);
// The word at offset (or right before it), or else what is between two words.
YAPI void ui_text_edit_word_at(const UI_TEXT_EDIT_BUFFER* buffer, u32 offset, u32* out_start, u32* out_end);
// The text between the newlines around offset.
YAPI void ui_text_edit_paragraph_at(const UI_TEXT_EDIT_BUFFER* buffer, u32 offset, u32* out_start, u32* out_end);
YAPI void ui_text_edit_select_all(const UI_TEXT_EDIT_BUFFER* buffer, UI_TEXT_EDIT_STATE* state);
// The selected byte range. Returns false when nothing is selected.
YAPI b8 ui_text_edit_selection(const UI_TEXT_EDIT_STATE* state, u32* out_start, u32* out_end);

// Replaces the selection with text. Control characters become spaces (in a multi-line text, newlines and
// tabs stay), invalid
// UTF-8 is skipped, and only whole codepoints that fit are inserted. Returns true if the buffer
// changed.
YAPI b8 ui_text_edit_insert(UI_TEXT_EDIT_BUFFER* buffer, UI_TEXT_EDIT_STATE* state, const char* text, u32 length);
// Deletes the selection, or else from the caret to where move would take it (Backspace is
// PREVIOUS, Delete is NEXT, with Ctrl the WORD_ variants). Returns true if the buffer changed.
YAPI b8 ui_text_edit_delete(UI_TEXT_EDIT_BUFFER* buffer, UI_TEXT_EDIT_STATE* state, E_UI_TEXT_MOVE move);

// True when the text's first strong character is right-to-left (Arabic, Hebrew...): the
// paragraph runs right to left, so the Left arrow key moves forward.
YAPI b8 ui_text_edit_is_rtl(const UI_TEXT_EDIT_BUFFER* buffer);

// Keeps the state inside the buffer (after the app changed the text itself).
YAPI void ui_text_edit_clamp(const UI_TEXT_EDIT_BUFFER* buffer, UI_TEXT_EDIT_STATE* state);
