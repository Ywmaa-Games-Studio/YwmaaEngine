/**
 * @file x11_preedit.h
 * @brief The text being composed on X11, apart from Xlib, so tests can run it. Internal to the platform layer.
 */
#pragma once

#include "defines.h"

#define X11_PREEDIT_MAX 1024

/** @brief What is being composed. An input method sends changes to it, counted in characters. */
typedef struct X11_PREEDIT {
    char text[X11_PREEDIT_MAX + 1];  // UTF-8
    u32 length;
    u32 caret;  // in characters
} X11_PREEDIT;

/** @brief Replaces characters; what doesn't fit is left out. @param text UTF-8, 0 to only delete. */
YAPI void x11_preedit_replace(X11_PREEDIT* preedit, u32 first, u32 count, const char* text);
/** @brief The byte at which a character starts, the length when there are fewer. */
YAPI u32 x11_preedit_offset(const X11_PREEDIT* preedit, u32 character);
