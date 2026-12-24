#pragma once
// Undo and redo for the text field that has keyboard focus. It keeps a copy of the text and finds out
// what a change did by comparing, so it doesn't matter how the text was edited. Typing in a row is
// undone a word at a time.

#include "ui_memory.h"
#include "ui_text_edit.h"

// If nothing else was asked for.
#define UI_TEXT_HISTORY_MAX_CHANGES 256
#define UI_TEXT_HISTORY_MAX_BYTES (128 * 1024)  // of removed and inserted text; the oldest changes go first

typedef struct UI_TEXT_CHANGE {
    u32 offset;
    u32 removed, inserted;  // bytes. In UI_TEXT_HISTORY.data: the removed text, then the inserted text
    u32 data_offset;
    UI_TEXT_EDIT_STATE before, after;
} UI_TEXT_CHANGE;

typedef struct UI_TEXT_HISTORY {
    char* text;  // the text as it was last seen
    u32 length, capacity;
    b8 has_text;
    b8 can_join;  // the next typed character may join the last change
    char* data;
    u32 data_length;
    UI_TEXT_CHANGE* changes;
    u32 count;     // changes kept
    u32 position;  // changes applied: those from here on can be redone
    UI_MEMORY* memory;
    u32 max_bytes, max_changes;  // max_changes 0: no undo
} UI_TEXT_HISTORY;

// With a memory, everything is allocated here, and a text longer than max_bytes has no undo. Without one (0), when it
// is first needed. False if there is no room. max_bytes 0: no undo.
YAPI b8 ui_text_history_create(UI_MEMORY* memory, u32 max_bytes, u32 max_changes, UI_TEXT_HISTORY* out_history);
YAPI void ui_text_history_destroy(UI_TEXT_HISTORY* history);
// Forgets everything, for when another field gets focus.
YAPI void ui_text_history_reset(UI_TEXT_HISTORY* history);
// Call before editing. Forgets everything if the text isn't what it was: something else changed it.
YAPI void ui_text_history_sync(UI_TEXT_HISTORY* history, const UI_TEXT_EDIT_BUFFER* buffer);
// Call after every change. before is the state from before it.
YAPI void ui_text_history_record(UI_TEXT_HISTORY* history, const UI_TEXT_EDIT_BUFFER* buffer, UI_TEXT_EDIT_STATE before, UI_TEXT_EDIT_STATE after);
// The caret was moved: what is typed next is a change of its own.
YAPI void ui_text_history_break(UI_TEXT_HISTORY* history);
// Return true if the text changed.
YAPI b8 ui_text_history_undo(UI_TEXT_HISTORY* history, UI_TEXT_EDIT_BUFFER* buffer, UI_TEXT_EDIT_STATE* state);
YAPI b8 ui_text_history_redo(UI_TEXT_HISTORY* history, UI_TEXT_EDIT_BUFFER* buffer, UI_TEXT_EDIT_STATE* state);
