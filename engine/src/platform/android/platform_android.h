#pragma once

#include "defines.h"
#include "input/input.h"

#if defined(YPLATFORM_ANDROID)

/**
 * @brief Obtains the JNI handles of the running activity, for platform layers that need
 * them (e.g. the OpenXR loader).
 *
 * @param out_vm A pointer to hold the JavaVM*.
 * @param out_activity A pointer to hold the activity's jobject.
 */
void platform_android_jni_get(void** out_vm, void** out_activity);

/** @brief The engine's key for an AKEYCODE, KEYS_MAX_KEYS if it has none. */
E_KEYS platform_android_translate_keycode(i32 key_code);

/** @brief Hands what was typed on the on-screen keyboard to the input system. Every frame. */
void platform_android_text_update(void);
/** @brief A key of a real keyboard went down: types its character, if it has one. */
void platform_android_text_key(i32 device, i32 key_code, i32 meta_state);

/** @brief Reads the screen's scale and safe area again. When the window changed. */
void platform_android_display_update(void);

#endif // defined(YPLATFORM_ANDROID)
