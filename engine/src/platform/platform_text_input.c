#include "platform/platform_text_input.h"

#include "core/ystring.h"
#include "input/input.h"
#include "platform/platform.h"

void platform_text_type(const char* text) {
    const u32 length = (u32)string_length(text);
    for (u32 i = 0; i < length;) {
        i32 codepoint;
        u8 advance;
        // Cut off in the middle of a character.
        const u8 first = (u8)text[i];
        if (i + (first >= 0xF8 ? 1 : first >= 0xF0 ? 4 : first >= 0xE0 ? 3 : first >= 0xC0 ? 2 : 1) > length) return;
        if (!bytes_to_codepoint(text, i, &codepoint, &advance) || !advance) {
            ++i;
            continue;
        }
        i += advance;
        // Enter and Tab are keys here; a text field takes them as such.
        if (codepoint == '\n' || codepoint == '\t') {
            const E_KEYS key = codepoint == '\n' ? KEY_ENTER : KEY_TAB;
            input_process_key(key, true);
            input_process_key(key, false);
        } else {
            input_process_char((u32)codepoint);
        }
    }
}

#if !defined(YPLATFORM_ANDROID)
u32 platform_keyboard_inset_get(void) {
    return 0;
}
#endif

// Platforms without an input method of their own yet: their typed characters come with the keys.
#if !defined(YPLATFORM_ANDROID) && !defined(YPLATFORM_LINUX) && !YPLATFORM_WINDOWS
void platform_text_input_set(const PLATFORM_TEXT_INPUT* request) {
    (void)request;
}

void platform_text_input_cancel(void) {
}
#endif
