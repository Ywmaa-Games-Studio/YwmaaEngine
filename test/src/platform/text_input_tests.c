#include "text_input_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <core/event.h>
#include <input/input.h>
#include <input/input_record.h>
#include <platform/platform_text_input.h>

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

void text_input_register_tests(void) {
    test_manager_register_test(test_type, "Text input: typing what an input method accepted");
}
