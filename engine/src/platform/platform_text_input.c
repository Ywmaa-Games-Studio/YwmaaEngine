#include "platform/platform.h"

// Platforms without an on-screen keyboard or an input method of their own yet: their typed characters
// come with the keys.
#if !defined(YPLATFORM_ANDROID)
void platform_text_input_set(const PLATFORM_TEXT_INPUT* request) {
    (void)request;
}

void platform_text_input_cancel(void) {
}

u32 platform_keyboard_inset_get(void) {
    return 0;
}
#endif
