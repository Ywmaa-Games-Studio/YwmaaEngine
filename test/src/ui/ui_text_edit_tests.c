#ifdef YUI_YWMAA
#include "ui_text_edit_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <defines.h>
#include <string.h>
#include <ui/ui_text_edit.h>

//START Helpers
typedef struct EDIT {
    char storage[64];
    UI_TEXT_EDIT_BUFFER buffer;
    UI_TEXT_EDIT_STATE state;
} EDIT;

// A buffer holding text, the caret at its end. capacity 0 means the whole storage.
static void edit_init(EDIT* edit, const char* text, u32 capacity) {
    memset(edit, 0, sizeof(EDIT));
    u32 length = (u32)strlen(text);
    memcpy(edit->storage, text, length + 1);
    edit->buffer = (UI_TEXT_EDIT_BUFFER){edit->storage, length, capacity ? capacity : sizeof(edit->storage)};
    edit->state.cursor = edit->state.anchor = length;
}

static b8 text_is(const EDIT* edit, const char* expected) {
    return edit->buffer.length == strlen(expected) && strcmp(edit->buffer.text, expected) == 0;
}
//END Helpers

u8 ui_text_edit_insert_and_backspace() {
    EDIT e;
    edit_init(&e, "", 0);
    expect_to_be_true(ui_text_edit_insert(&e.buffer, &e.state, "ab", 2));
    ui_text_edit_move(&e.buffer, &e.state, UI_TEXT_MOVE_PREVIOUS, false);
    expect_to_be_true(ui_text_edit_insert(&e.buffer, &e.state, "X", 1));
    expect_to_be_true(text_is(&e, "aXb"));
    expect_should_be(2, e.state.cursor);
    expect_to_be_true(ui_text_edit_delete(&e.buffer, &e.state, UI_TEXT_MOVE_PREVIOUS));
    expect_to_be_true(text_is(&e, "ab"));
    expect_to_be_true(ui_text_edit_delete(&e.buffer, &e.state, UI_TEXT_MOVE_NEXT));
    expect_to_be_true(text_is(&e, "a"));
    // Nothing after the caret.
    expect_to_be_false(ui_text_edit_delete(&e.buffer, &e.state, UI_TEXT_MOVE_NEXT));
    return true;
}

u8 ui_text_edit_multibyte() {
    // "سلام" is 4 two-byte letters; "é" as e + U+0301; an emoji of 4 bytes.
    EDIT e;
    edit_init(&e, "\xD8\xB3\xD9\x84\xD8\xA7\xD9\x85", 0);
    ui_text_edit_move(&e.buffer, &e.state, UI_TEXT_MOVE_PREVIOUS, false);
    expect_should_be(6, e.state.cursor);
    expect_to_be_true(ui_text_edit_delete(&e.buffer, &e.state, UI_TEXT_MOVE_PREVIOUS));
    expect_to_be_true(text_is(&e, "\xD8\xB3\xD9\x84\xD9\x85"));  // "سلم"

    edit_init(&e, "e\xCC\x81x", 0);  // e, combining acute, x
    ui_text_edit_set_cursor(&e.buffer, &e.state, 0, false);
    ui_text_edit_move(&e.buffer, &e.state, UI_TEXT_MOVE_NEXT, false);
    expect_should_be(3, e.state.cursor);  // over the e and its accent together
    ui_text_edit_move(&e.buffer, &e.state, UI_TEXT_MOVE_PREVIOUS, false);
    expect_should_be(0, e.state.cursor);
    // Backspace after the accent takes just the accent.
    ui_text_edit_set_cursor(&e.buffer, &e.state, 3, false);
    expect_to_be_true(ui_text_edit_delete(&e.buffer, &e.state, UI_TEXT_MOVE_PREVIOUS));
    expect_to_be_true(text_is(&e, "ex"));

    edit_init(&e, "a\xF0\x9F\x98\x80", 0);  // a, U+1F600
    expect_to_be_true(ui_text_edit_delete(&e.buffer, &e.state, UI_TEXT_MOVE_PREVIOUS));
    expect_to_be_true(text_is(&e, "a"));

    // A cursor set inside a codepoint goes back to its start.
    edit_init(&e, "\xD8\xB3x", 0);
    ui_text_edit_set_cursor(&e.buffer, &e.state, 1, false);
    expect_should_be(0, e.state.cursor);
    return true;
}

u8 ui_text_edit_words() {
    EDIT e;
    edit_init(&e, "hello, big world", 0);
    ui_text_edit_move(&e.buffer, &e.state, UI_TEXT_MOVE_WORD_PREVIOUS, false);
    expect_should_be(11, e.state.cursor);
    ui_text_edit_move(&e.buffer, &e.state, UI_TEXT_MOVE_WORD_PREVIOUS, false);
    expect_should_be(7, e.state.cursor);
    ui_text_edit_move(&e.buffer, &e.state, UI_TEXT_MOVE_WORD_PREVIOUS, false);
    expect_should_be(0, e.state.cursor);
    ui_text_edit_move(&e.buffer, &e.state, UI_TEXT_MOVE_WORD_NEXT, false);
    expect_should_be(5, e.state.cursor);
    ui_text_edit_move(&e.buffer, &e.state, UI_TEXT_MOVE_WORD_NEXT, false);
    expect_should_be(10, e.state.cursor);
    // Ctrl+Backspace at the end removes the last word.
    ui_text_edit_move(&e.buffer, &e.state, UI_TEXT_MOVE_END, false);
    expect_to_be_true(ui_text_edit_delete(&e.buffer, &e.state, UI_TEXT_MOVE_WORD_PREVIOUS));
    expect_to_be_true(text_is(&e, "hello, big "));
    // Arabic words split at spaces too.
    edit_init(&e, "\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7 \xD8\xA8\xD9\x83", 0);  // "مرحبا بك"
    ui_text_edit_move(&e.buffer, &e.state, UI_TEXT_MOVE_WORD_PREVIOUS, false);
    expect_should_be(11, e.state.cursor);
    return true;
}

u8 ui_text_edit_word_connectors() {
    EDIT e;
    u32 start = 0, end = 0;
    // Underscores, leading underscores, and '$' stay part of the selected word;
    // punctuation and whitespace form distinct runs.
    edit_init(&e, "func on_update_1(_arg_a, $foo_bar) == 0", 0);
    ui_text_edit_word_at(&e.buffer, 8, &start, &end);  // inside on_update_1
    expect_should_be(5, start);
    expect_should_be(16, end);
    ui_text_edit_word_at(&e.buffer, 18, &start, &end);  // inside _arg_a
    expect_should_be(17, start);
    expect_should_be(23, end);
    ui_text_edit_word_at(&e.buffer, 27, &start, &end);  // inside $foo_bar
    expect_should_be(25, start);
    expect_should_be(33, end);
    ui_text_edit_word_at(&e.buffer, 35, &start, &end);  // on '=' of "=="
    expect_should_be(35, start);
    expect_should_be(37, end);
    ui_text_edit_word_at(&e.buffer, 34, &start, &end);  // on ' ' before "=="
    expect_should_be(34, start);
    expect_should_be(35, end);

    // Ctrl+arrow and Ctrl+Backspace treat underscored identifiers as one word.
    ui_text_edit_set_cursor(&e.buffer, &e.state, 16, false);
    ui_text_edit_move(&e.buffer, &e.state, UI_TEXT_MOVE_WORD_PREVIOUS, false);
    expect_should_be(5, e.state.cursor);
    ui_text_edit_move(&e.buffer, &e.state, UI_TEXT_MOVE_WORD_NEXT, false);
    expect_should_be(16, e.state.cursor);
    expect_to_be_true(ui_text_edit_delete(&e.buffer, &e.state, UI_TEXT_MOVE_WORD_PREVIOUS));
    expect_to_be_true(text_is(&e, "func (_arg_a, $foo_bar) == 0"));

    // Unicode connector punctuation (U+203F undertie ‿) keeps the word joined.
    edit_init(&e, "a\xE2\x80\xBF" "b", 0);
    ui_text_edit_word_at(&e.buffer, 1, &start, &end);
    expect_should_be(0, start);
    expect_should_be(5, end);

    // Leading underscore stays neutral for RTL detection.
    edit_init(&e, "_\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7", 0);  // "_مرحبا"
    expect_to_be_true(ui_text_edit_is_rtl(&e.buffer));
    return true;
}

u8 ui_text_edit_selection_replace() {
    EDIT e;
    edit_init(&e, "one two", 0);
    ui_text_edit_move(&e.buffer, &e.state, UI_TEXT_MOVE_WORD_PREVIOUS, true);  // select "two"
    u32 start, end;
    expect_to_be_true(ui_text_edit_selection(&e.state, &start, &end));
    expect_should_be(4, start);
    expect_should_be(7, end);
    expect_to_be_true(ui_text_edit_insert(&e.buffer, &e.state, "2", 1));
    expect_to_be_true(text_is(&e, "one 2"));
    expect_to_be_false(ui_text_edit_selection(&e.state, 0, 0));

    // Left with a selection collapses to its start; Right to its end.
    ui_text_edit_select_all(&e.buffer, &e.state);
    ui_text_edit_move(&e.buffer, &e.state, UI_TEXT_MOVE_PREVIOUS, false);
    expect_should_be(0, e.state.cursor);
    ui_text_edit_select_all(&e.buffer, &e.state);
    ui_text_edit_move(&e.buffer, &e.state, UI_TEXT_MOVE_NEXT, false);
    expect_should_be(5, e.state.cursor);

    // Delete with a selection removes just the selection.
    ui_text_edit_select_all(&e.buffer, &e.state);
    expect_to_be_true(ui_text_edit_delete(&e.buffer, &e.state, UI_TEXT_MOVE_PREVIOUS));
    expect_to_be_true(text_is(&e, ""));
    return true;
}

u8 ui_text_edit_capacity_and_filtering() {
    EDIT e;
    edit_init(&e, "", 6);  // 5 bytes and the terminator
    // Newlines become spaces, CRLF one space, invalid bytes are dropped.
    expect_to_be_true(ui_text_edit_insert(&e.buffer, &e.state, "a\r\nb\xFF", 5));
    expect_to_be_true(text_is(&e, "a b"));
    // Only whole codepoints that fit: one two-byte letter fits, the second doesn't.
    expect_to_be_true(ui_text_edit_insert(&e.buffer, &e.state, "\xD8\xB3\xD9\x84", 4));
    expect_to_be_true(text_is(&e, "a b\xD8\xB3"));
    expect_to_be_false(ui_text_edit_insert(&e.buffer, &e.state, "c", 1));
    expect_should_be(5, e.buffer.length);
    return true;
}

void ui_text_edit_register_tests() {
    test_manager_register_test(ui_text_edit_insert_and_backspace, "UI text edit: insert, Backspace and Delete");
    test_manager_register_test(ui_text_edit_multibyte, "UI text edit: multibyte UTF-8, combining marks, emoji");
    test_manager_register_test(ui_text_edit_words, "UI text edit: word moves and Ctrl+Backspace");
    test_manager_register_test(ui_text_edit_word_connectors, "UI text edit: underscores and connectors in words");
    test_manager_register_test(ui_text_edit_selection_replace, "UI text edit: selections");
    test_manager_register_test(ui_text_edit_capacity_and_filtering, "UI text edit: capacity and control characters");
}
#endif  // YUI_YWMAA
