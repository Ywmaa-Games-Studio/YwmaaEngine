#include "text_input_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <core/event.h>
#include <input/input.h>
#include <input/input_record.h>
#include <platform/ime_composition.h>
#include <platform/linux/x11_preedit.h>
#include <platform/platform_text_input.h>

#include <string.h>

// What was typed is read from a recording: other input states send no events.
static u8 test_type(void) {
    INPUT_STATE* state = input_state_create();
    input_state_set_current(state);
    expect_to_be_true(input_record_start());
    input_update(0);
    platform_text_type("");
    platform_text_type("a\xC3\xA9\xE4\xBD\xA0\xF0\x9F\x91\x8B");  // one to four bytes
    platform_text_type("\n");
    expect_to_be_true(input_is_key_just_pressed(KEY_ENTER));
    expect_to_be_false(input_is_key_pressed(KEY_ENTER));
    // Cut off, or broken: nothing past the end is read.
    platform_text_type("b\xE4\xBD");
    platform_text_type("\xF0\x9F");
    platform_text_type("\xFF" "c");
    input_update(0);
    INPUT_RECORDING recording;
    expect_to_be_true(input_record_stop(&recording));

    const u32 expected[] = {'a', 0xE9, 0x4F60, 0x1F44B, 'b', 'c'};
    u32 found = 0;
    for (u64 i = 0; i + 5 <= recording.size && found < 6; ++i) {
        const u8* bytes = (const u8*)recording.data + i;
        const u32 codepoint = bytes[1] | (u32)bytes[2] << 8 | (u32)bytes[3] << 16 | (u32)bytes[4] << 24;
        if (bytes[0] == 3 && codepoint == expected[found]) ++found;  // INPUT_RECORD_CHAR
    }
    expect_should_be(6, found);
    input_recording_destroy(&recording);
    input_state_destroy(state);
    return true;
}

static u8 test_preedit(void) {
    X11_PREEDIT preedit = {0};
    x11_preedit_replace(&preedit, 0, 0, "nih");
    x11_preedit_replace(&preedit, 3, 0, "ao");
    expect_to_be_true(strcmp(preedit.text, "nihao") == 0);
    // Counted in characters, not bytes.
    x11_preedit_replace(&preedit, 0, 2, "\xE4\xBD\xA0");
    expect_to_be_true(strcmp(preedit.text, "\xE4\xBD\xA0hao") == 0);
    expect_should_be(3, x11_preedit_offset(&preedit, 1));
    x11_preedit_replace(&preedit, 1, 3, "\xE5\xA5\xBD");
    expect_to_be_true(strcmp(preedit.text, "\xE4\xBD\xA0\xE5\xA5\xBD") == 0);
    expect_should_be(6, x11_preedit_offset(&preedit, 100));
    // Past the end: added there. Deleting everything.
    x11_preedit_replace(&preedit, 50, 50, "!");
    expect_should_be(7, preedit.length);
    x11_preedit_replace(&preedit, 0, 50, 0);
    expect_should_be(0, preedit.length);
    expect_should_be(0, preedit.text[0]);

    // Too long: cut between characters, what was there stays.
    x11_preedit_replace(&preedit, 0, 0, "ab");
    char big[2000];
    for (u32 i = 0; i + 3 < sizeof(big); i += 3) memcpy(big + i, "\xE4\xBD\xA0", 4);
    x11_preedit_replace(&preedit, 1, 0, big);
    expect_should_be(2 + (X11_PREEDIT_MAX - 2) / 3 * 3, preedit.length);
    expect_should_be('b', preedit.text[preedit.length - 1]);
    return true;
}

static u8 test_ime_composition(void) {
    char text[64];
    u32 start, end;
    // One to four bytes; the last character is two units. The caret is behind the third character.
    const u16 all[] = {'a', 0xE9, 0x4F60, 0xD83D, 0xDC4B};
    expect_should_be(10, ime_composition_convert(all, 5, 0, 0, 3, text, sizeof(text), &start, &end));
    expect_to_be_true(strcmp(text, "a\xC3\xA9\xE4\xBD\xA0\xF0\x9F\x91\x8B") == 0);
    expect_should_be(6, start);
    expect_should_be(6, end);
    ime_composition_convert(all, 5, 0, 0, 100, text, sizeof(text), &start, &end);
    expect_should_be(10, start);
    expect_should_be(10, end);
    ime_composition_convert(all, 5, 0, 0, 4, text, sizeof(text), &start, &end);  // inside a pair
    expect_should_be(6, start);

    // Japanese: the part being converted is selected.
    const u16 three[] = {0x3042, 0x3044, 0x3046};
    const u8 middle[] = {2, 1, 0};
    ime_composition_convert(three, 3, middle, 3, 0, text, sizeof(text), &start, &end);
    expect_should_be(3, start);
    expect_should_be(6, end);
    // All of it, or none: only the caret.
    const u8 whole[] = {1, 1, 1}, none[] = {0, 0, 0};
    ime_composition_convert(three, 3, whole, 3, 3, text, sizeof(text), &start, &end);
    expect_should_be(9, start);
    expect_should_be(9, end);
    ime_composition_convert(three, 3, none, 3, 1, text, sizeof(text), &start, &end);
    expect_should_be(3, start);
    expect_should_be(3, end);

    // Half a pair is replaced, and what doesn't fit is left out as whole characters.
    const u16 broken[] = {0xD83D, 'b', 0xDC4B};
    expect_should_be(7, ime_composition_convert(broken, 3, 0, 0, 0, text, sizeof(text), &start, &end));
    expect_to_be_true(strcmp(text, "\xEF\xBF\xBD" "b\xEF\xBF\xBD") == 0);
    expect_should_be(6, ime_composition_convert(three, 3, 0, 0, 3, text, 9, &start, &end));
    expect_should_be(6, end);
    expect_should_be(0, text[6]);
    expect_should_be(0, ime_composition_convert(0, 0, 0, 0, 0, text, sizeof(text), &start, &end));
    expect_should_be(0, text[0]);
    expect_should_be(0, end);
    return true;
}

void text_input_register_tests(void) {
    test_manager_register_test(test_preedit, "Text input: changes to what is being composed on X11");
    test_manager_register_test(test_ime_composition, "Text input: what is being composed on Windows");
    test_manager_register_test(test_type, "Text input: typing what an input method accepted");
}
