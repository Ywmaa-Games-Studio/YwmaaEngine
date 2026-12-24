/**
 * @file win32_gamepad_raw.h
 * @brief Gamepads on Windows that XInput doesn't have, such as PlayStation ones, through raw input.
 * Internal to platform_gamepad_win32.c.
 */
#pragma once

#include "defines.h"

#if YPLATFORM_WINDOWS

// Which of the engine's gamepads one is, shared with XInput. In platform_gamepad_win32.c.
/** @brief The first free one, preferred if that is free. INPUT_MAX_GAMEPADS if none is. */
u32 win32_gamepad_slot_take(u32 preferred);
void win32_gamepad_slot_free(u32 slot);

/** @brief Does nothing without hid.dll. */
void win32_gamepad_raw_start(void);
void win32_gamepad_raw_stop(void);
/** @brief Once per frame. The reports arrive on their own, with the window messages. */
void win32_gamepad_raw_update(f64 now);
/** @brief False if none of its gamepads has the slot, or it can't rumble. */
b8 win32_gamepad_raw_rumble(u32 slot, f32 low, f32 high, f32 seconds);

#endif
