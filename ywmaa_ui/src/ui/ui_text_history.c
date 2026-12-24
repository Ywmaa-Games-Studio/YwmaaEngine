#include "ui_text_history.h"

#include "core/ymemory.h"

static void move_bytes(char* to, const char* from, u32 size) {
    if (to < from) {
        for (u32 i = 0; i < size; ++i) to[i] = from[i];
    } else {
        for (u32 i = size; i > 0; --i) to[i - 1] = from[i - 1];
    }
}

b8 ui_text_history_create(UI_MEMORY* memory, u32 max_bytes, u32 max_changes, UI_TEXT_HISTORY* h) {
    *h = (UI_TEXT_HISTORY){.memory = memory, .max_bytes = max_bytes, .max_changes = max_bytes ? max_changes : 0};
    if (!memory || !h->max_changes) return true;
    h->text = ui_memory_allocate(memory, max_bytes);
    h->data = ui_memory_allocate(memory, max_bytes);
    h->changes = ui_memory_allocate(memory, sizeof(UI_TEXT_CHANGE) * max_changes);
    h->capacity = h->text ? max_bytes : 0;
    return h->text && h->data && h->changes;
}

// Without room for the text, it has no undo.
static b8 text_store(UI_TEXT_HISTORY* h, const UI_TEXT_EDIT_BUFFER* buffer) {
    if (h->capacity < buffer->length) {
        u32 capacity = buffer->capacity > buffer->length ? buffer->capacity : buffer->length;
        char* text = h->memory ? 0 : ui_memory_allocate(0, capacity);
        if (!text) {
            ui_text_history_reset(h);
            return false;
        }
        ui_memory_free(h->memory, h->text);
        h->text = text;
        h->capacity = capacity;
    }
    if (buffer->length) ycopy_memory(h->text, buffer->text, buffer->length);
    h->length = buffer->length;
    h->has_text = true;
    return true;
}

void ui_text_history_destroy(UI_TEXT_HISTORY* h) {
    if (!h) return;
    ui_memory_free(h->memory, h->text);
    ui_memory_free(h->memory, h->data);
    ui_memory_free(h->memory, h->changes);
    yzero_memory(h, sizeof(UI_TEXT_HISTORY));
}

void ui_text_history_reset(UI_TEXT_HISTORY* h) {
    h->count = h->position = h->data_length = h->length = 0;
    h->has_text = false;
    h->can_join = false;
}

void ui_text_history_break(UI_TEXT_HISTORY* h) {
    h->can_join = false;
}

void ui_text_history_sync(UI_TEXT_HISTORY* h, const UI_TEXT_EDIT_BUFFER* buffer) {
    if (!h->max_changes) return;
    b8 same = h->has_text && h->length == buffer->length;
    for (u32 i = 0; same && i < h->length; ++i) same = h->text[i] == buffer->text[i];
    if (same) return;
    ui_text_history_reset(h);
    text_store(h, buffer);
}

static void drop_oldest(UI_TEXT_HISTORY* h) {
    u32 bytes = h->changes[0].removed + h->changes[0].inserted;
    move_bytes(h->data, h->data + bytes, h->data_length - bytes);
    h->data_length -= bytes;
    h->count--;
    h->position--;
    for (u32 i = 0; i < h->count; ++i) {
        h->changes[i] = h->changes[i + 1];
        h->changes[i].data_offset -= bytes;
    }
}

static b8 is_blank(char c) { return c == ' ' || c == '\n' || c == '\t'; }

// Continues the last change if this one goes on typing the same word, or deleting in the same direction.
static b8 change_join(UI_TEXT_HISTORY* h, u32 offset, const char* removed, u32 removed_length, const char* inserted, u32 inserted_length, UI_TEXT_EDIT_STATE after) {
    if (!h->can_join || h->position == 0) return false;
    UI_TEXT_CHANGE* last = &h->changes[h->position - 1];
    char* data = h->data + last->data_offset;  // the last change: its bytes are the last ones
    if (h->data_length + removed_length + inserted_length > h->max_bytes) return false;
    if (!removed_length && last->inserted && offset == last->offset + last->inserted) {
        if (is_blank(data[last->removed + last->inserted - 1]) && !is_blank(inserted[0])) return false;  // a new word
        ycopy_memory(h->data + h->data_length, inserted, inserted_length);
        last->inserted += inserted_length;
    } else if (!inserted_length && !last->inserted && offset + removed_length == last->offset) {  // Backspace
        move_bytes(data + removed_length, data, last->removed);
        ycopy_memory(data, removed, removed_length);
        last->offset = offset;
        last->removed += removed_length;
    } else if (!inserted_length && !last->inserted && offset == last->offset) {  // Delete
        ycopy_memory(h->data + h->data_length, removed, removed_length);
        last->removed += removed_length;
    } else {
        return false;
    }
    h->data_length += removed_length + inserted_length;
    last->after = after;
    return true;
}

void ui_text_history_record(UI_TEXT_HISTORY* h, const UI_TEXT_EDIT_BUFFER* buffer, UI_TEXT_EDIT_STATE before, UI_TEXT_EDIT_STATE after) {
    if (!h->has_text) return;
    if (!h->changes) h->changes = ui_memory_allocate(h->memory, sizeof(UI_TEXT_CHANGE) * h->max_changes);
    if (!h->data) h->data = ui_memory_allocate(h->memory, h->max_bytes);
    if (!h->changes || !h->data) return;

    // What differs. In a row of equal characters the caret says which one it was.
    u32 shorter = h->length < buffer->length ? h->length : buffer->length;
    u32 limit = shorter;
    if (before.cursor < limit) limit = before.cursor;
    if (before.anchor < limit) limit = before.anchor;
    if (after.cursor < limit) limit = after.cursor;
    u32 start = 0, tail = 0;
    while (start < limit && h->text[start] == buffer->text[start]) start++;
    while (tail < shorter - start && h->text[h->length - 1 - tail] == buffer->text[buffer->length - 1 - tail]) tail++;
    u32 removed = h->length - start - tail, inserted = buffer->length - start - tail;
    if (!removed && !inserted) return;

    // What was undone can't be redone after a new change.
    if (h->position < h->count) {
        h->data_length = h->changes[h->position].data_offset;
        h->count = h->position;
        h->can_join = false;
    }
    if (removed + inserted > h->max_bytes) {
        ui_text_history_reset(h);
    } else if (!change_join(h, start, h->text + start, removed, buffer->text + start, inserted, after)) {
        while (h->count && (h->count == h->max_changes || h->data_length + removed + inserted > h->max_bytes)) drop_oldest(h);
        UI_TEXT_CHANGE* change = &h->changes[h->count++];
        *change = (UI_TEXT_CHANGE){.offset = start, .removed = removed, .inserted = inserted, .data_offset = h->data_length, .before = before, .after = after};
        if (removed) ycopy_memory(h->data + h->data_length, h->text + start, removed);
        if (inserted) ycopy_memory(h->data + h->data_length + removed, buffer->text + start, inserted);
        h->data_length += removed + inserted;
        h->position = h->count;
    }
    // Only single characters join: a paste is undone alone. One typed over a selection is the start of a word.
    h->can_join = (inserted ? inserted : removed) <= 4;
    text_store(h, buffer);
}

static b8 replace(UI_TEXT_HISTORY* h, UI_TEXT_EDIT_BUFFER* buffer, u32 offset, u32 removed, const char* text, u32 length) {
    if (offset + removed > buffer->length || buffer->length - removed + length + 1 > buffer->capacity) return false;
    move_bytes(buffer->text + offset + length, buffer->text + offset + removed, buffer->length - offset - removed);
    if (length) ycopy_memory(buffer->text + offset, text, length);
    buffer->length = buffer->length - removed + length;
    buffer->text[buffer->length] = 0;
    h->can_join = false;
    return text_store(h, buffer);
}

b8 ui_text_history_undo(UI_TEXT_HISTORY* h, UI_TEXT_EDIT_BUFFER* buffer, UI_TEXT_EDIT_STATE* state) {
    if (h->position == 0) return false;
    const UI_TEXT_CHANGE* change = &h->changes[h->position - 1];
    if (!replace(h, buffer, change->offset, change->inserted, h->data + change->data_offset, change->removed)) return false;
    h->position--;
    *state = change->before;
    ui_text_edit_clamp(buffer, state);
    return true;
}

b8 ui_text_history_redo(UI_TEXT_HISTORY* h, UI_TEXT_EDIT_BUFFER* buffer, UI_TEXT_EDIT_STATE* state) {
    if (h->position == h->count) return false;
    const UI_TEXT_CHANGE* change = &h->changes[h->position];
    if (!replace(h, buffer, change->offset, change->removed, h->data + change->data_offset + change->removed, change->inserted)) return false;
    h->position++;
    *state = change->after;
    ui_text_edit_clamp(buffer, state);
    return true;
}
