#pragma once
// What keys do in the Script Code pane besides typing: the shortcuts of Godot's script editor that change or select text.
// Pure functions over a text and its caret. Those that need the pane, such as Find, are in panel_script_code.c.

#ifdef YUI_YWMAA
#include <ui/ui_text_edit.h>
#include <ui/ui_types.h>

typedef enum E_EDITOR_CODE_KEY {
    EDITOR_CODE_KEY_NONE = 0,  // not one of these: the text area does what it always does
    EDITOR_CODE_KEY_MOVED,     // only the caret or the selection, or there was nothing to change
    EDITOR_CODE_KEY_CHANGED
} E_EDITOR_CODE_KEY;

E_EDITOR_CODE_KEY editor_code_key_apply(UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state, const UI_KEY_EVENT* event);

/** @brief Replaces bytes. Positions of state after them move along. Returns false if it doesn't fit. */
b8 editor_code_replace(UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state, u32 start, u32 end, const char* text, u32 length);
/** @brief The line at offset, without its newline. */
void editor_code_line_get(const UI_TEXT_EDIT_BUFFER* edit, u32 offset, u32* out_start, u32* out_end);
/** @brief The name at offset or right before it. Returns false if there is none. */
b8 editor_code_word_get(const UI_TEXT_EDIT_BUFFER* edit, u32 offset, u32* out_start, u32* out_end);
/** @brief Whether offset is in a text or in a comment. */
void editor_code_place_get(const char* text, u32 offset, b8* out_is_string, b8* out_is_comment);
/**
 * @brief The next place of needle that starts at from or later, or the last one that starts before it. Goes on at the other end.
 * @return false if it is nowhere.
 */
b8 editor_code_find(const char* text, u32 length, const char* needle, u32 from, b8 is_backwards, b8 matches_case, u32* out_start);
/** @brief How many there are, without overlaps, and which one of them starts at current (from 1, or 0). */
u32 editor_code_find_count(const char* text, u32 length, const char* needle, b8 matches_case, u32 current, u32* out_index);
/** @brief Returns how many were replaced. */
u32 editor_code_replace_all(UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state, const char* needle, const char* with, b8 matches_case);
/** @brief Gives a name another one everywhere but in texts and comments. Returns how often it was there. */
u32 editor_code_name_replace(UI_TEXT_EDIT_BUFFER* edit, UI_TEXT_EDIT_STATE* state, const char* name, const char* to);

#endif
