/**
 * @file platform_pinch.h
 * @brief Touchpad pinches where the system sends only zoom steps, and never says that the fingers
 * lifted: browsers and Windows send them as a wheel with Ctrl held. Internal to the platform layer.
 */
#pragma once

#include "defines.h"

/** @brief Without a step for this long, the pinch has ended. */
#define PLATFORM_PINCH_END_SECONDS 0.25

/** @brief The user zooms by touchpad; begins a pinch if there is none. @param scale Since the last step, 1 for none. */
YAPI void platform_pinch_zoomed(f32 scale);
/** @brief Ends the pinch once no more steps come. Call every frame. */
YAPI void platform_pinch_update(void);
/** @brief Whether a wheel with Ctrl is a pinch: then the key itself isn't down. */
YAPI b8 platform_pinch_is_wheel(b8 control);
