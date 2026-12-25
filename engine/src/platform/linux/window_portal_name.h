#pragma once
#include "platform/platform_window.h"

/**
 * @brief What the desktop's portal calls a window, to put a dialog in front of it. Empty if it has no name.
 * @return False: the compositor is being asked, try again in the next frame.
 */
b8 platform_linux_window_portal_name_get(PLATFORM_WINDOW window, char* out_name, u32 size);
