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

/**
 * @brief The calling thread's JNIEnv*, or 0.
 * @param out_attached Whether the thread had to be attached: pass it to platform_android_env_done.
 */
void* platform_android_env_get(b8* out_attached);
/** @brief Also drops a Java exception, if there is one. */
void platform_android_env_done(void* jni_env, b8 attached);
/**
 * @brief Loads one of the app's own classes: FindClass on the engine's threads sees only Android's.
 * @param name With dots, such as com.ywmaa.ywmaaengine.TextInput.
 * @return A local reference to the jclass, or 0. Then there can be a Java exception.
 */
void* platform_android_class_load(void* jni_env, const char* name);

/** @brief The engine's key for an AKEYCODE, KEYS_MAX_KEYS if it has none. */
E_KEYS platform_android_translate_keycode(i32 key_code);

/** @brief Hands what was typed on the on-screen keyboard to the input system. Every frame. */
void platform_android_text_update(void);
/** @brief A key of a real keyboard went down: types its character, if it has one. */
void platform_android_text_key(i32 device, i32 key_code, i32 meta_state);

/**
 * @brief Whether a key belongs to a gamepad, from a device that is one or that only gamepads have.
 * Callable on the input thread. The rest below only on the engine's.
 */
b8 platform_android_gamepad_takes_key(i32 device, i32 key_code);
void platform_android_gamepad_key(i32 device, i32 key_code, b8 pressed);
/** @param values One for each AMOTION_EVENT_AXIS_* below ANDROID_GAMEPAD_AXIS_COUNT. */
void platform_android_gamepad_motion(i32 device, const f32* values);
/** @brief Forgets what is held, when the window loses focus. */
void platform_android_gamepads_release(void);

/** @brief If the app was stopped while a file dialog was open, its answer will come. Does nothing otherwise. */
void platform_android_dialogs_resume(void);

/** @brief Reads the screen's scale and safe area again. When the window changed. */
void platform_android_display_update(void);

/**
 * @brief Extracts `assets/game.ypak` from the APK into internal storage (`game.ypak`) if present.
 *        Returns false if `assets/game.ypak` does not exist or could not be extracted.
 */
YAPI b8 platform_android_extract_game_pak(void);

#endif // defined(YPLATFORM_ANDROID)
