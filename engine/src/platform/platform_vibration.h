/**
 * @file platform_vibration.h
 * @brief The device's own vibration, not a gamepad's. Internal: use input_haptic and input_vibrate.
 *
 * Implemented for Android (platform_android_vibration.c) and web (platform_vibration_web.c).
 */
#pragma once

#include "defines.h"
#include "input/input.h"

/** @brief See input_haptic. */
b8 platform_haptic(E_INPUT_HAPTIC haptic);
/** @brief See input_vibrate. The values are in range. */
b8 platform_vibrate(f32 strength, f32 seconds);
