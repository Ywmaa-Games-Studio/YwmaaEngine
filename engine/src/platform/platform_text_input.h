/**
 * @file platform_text_input.h
 * @brief For input methods on desktops. Internal to the platform layer.
 */
#pragma once

#include "defines.h"

/** @brief Types text that an input method accepted. @param text UTF-8. */
YAPI void platform_text_type(const char* text);
