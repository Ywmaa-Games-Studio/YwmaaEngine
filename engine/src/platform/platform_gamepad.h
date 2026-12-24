/**
 * @file platform_gamepad.h
 * @brief Finds gamepads and feeds them to the input system. Read them with input.h.
 *
 * Implemented for Linux (platform_gamepad_linux.c), Windows (platform_gamepad_win32.c and
 * win32_gamepad_raw.c), Android
 * (platform_gamepad_android.c) and web (platform_gamepad_web.c). It needs no window, so on Linux it also works for a headless program that calls platform_gamepads_update itself.
 */
#pragma once

#include "defines.h"

/** @brief Call once per frame, before input is read. The engine does. The first call looks for devices. */
YAPI void platform_gamepads_update(void);
YAPI void platform_gamepads_shutdown(void);
/** @brief See input_gamepad_rumble. */
b8 platform_gamepad_rumble(u32 index, f32 low, f32 high, f32 seconds);
#if YPLATFORM_WINDOWS
/** @brief Some device came or went (WM_DEVICECHANGE), so look for new gamepads soon. */
void platform_gamepads_devices_changed(void);
#endif
