#include "platform/platform_vibration.h"

// Computers have no vibration of their own.
#if !defined(YPLATFORM_WEB) && !defined(YPLATFORM_ANDROID)

b8 platform_haptic(E_INPUT_HAPTIC haptic) {
    (void)haptic;
    return false;
}

b8 platform_vibrate(f32 strength, f32 seconds) {
    (void)strength; (void)seconds;
    return false;
}

#endif
