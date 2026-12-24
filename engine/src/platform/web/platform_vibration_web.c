#include "platform/platform_vibration.h"

#if defined(YPLATFORM_WEB)

#include <emscripten.h>

// The Vibration API: Android's browsers except Firefox. It takes only lengths, no strength.
// Browsers on computers have it too, and say yes though nothing vibrates.
EM_JS(int, web_vibrate, (f64 milliseconds), {
    if (!navigator.vibrate || !navigator.maxTouchPoints) return 0;
    // Refused with a warning until the user touched the page.
    if (navigator.userActivation && !navigator.userActivation.hasBeenActive) return 0;
    return navigator.vibrate(milliseconds) ? 1 : 0;
})

b8 platform_haptic(E_INPUT_HAPTIC haptic) {
    static const f64 milliseconds[INPUT_HAPTIC_COUNT] = {8.0, 16.0, 35.0};
    return web_vibrate(milliseconds[haptic]) != 0;
}

b8 platform_vibrate(f32 strength, f32 seconds) {
    return web_vibrate(strength > 0.0f ? (f64)seconds * 1000.0 : 0.0) != 0;
}

#endif
