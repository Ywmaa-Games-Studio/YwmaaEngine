#include "platform/platform_gamepad.h"

// TODO: gamepads on Android, Windows and macOS.
#if !defined(YPLATFORM_WEB) && (!defined(YPLATFORM_LINUX) || defined(YPLATFORM_ANDROID))

void platform_gamepads_update(void) {}
void platform_gamepads_shutdown(void) {}
b8 platform_gamepad_rumble(u32 index, f32 low, f32 high, f32 seconds) {
    (void)index; (void)low; (void)high; (void)seconds;
    return false;
}

#endif
