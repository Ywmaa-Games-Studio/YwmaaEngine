#pragma once
// Shared by the platform layers' clipboard code. Included by one platform file per build, so
// the statics below exist once.

#include "core/event.h"
#include "defines.h"
#include "platform/platform_window.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// The text this program last copied. Pasting with no system clipboard (or while this program
// owns it) hands this back.
static char* clipboard_own_text = 0;
static u32 clipboard_own_length = 0;

static inline void clipboard_own_set(const char* text, u32 length) {
    free(clipboard_own_text);
    clipboard_own_text = malloc((size_t)length + 1);
    clipboard_own_length = clipboard_own_text ? length : 0;
    if (clipboard_own_text) {
        if (length) memcpy(clipboard_own_text, text, length);
        clipboard_own_text[length] = 0;
    }
}

// EVENT_CODE_CLIPBOARD_TEXT, to the window whose input state is current; text must stay valid until this returns.
static inline void clipboard_deliver(const char* text, u32 length) {
    EVENT_CONTEXT context = {0};
    context.data.u64[0] = (u64)(uintptr_t)text;
    context.data.u32[2] = length;
    platform_window_input_event(EVENT_CODE_CLIPBOARD_TEXT, context);
}

static inline void clipboard_deliver_own(void) {
    clipboard_deliver(clipboard_own_text ? clipboard_own_text : "", clipboard_own_length);
}
