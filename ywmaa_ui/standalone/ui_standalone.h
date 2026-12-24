#pragma once
// For programs that use the UI without the engine (UISystem.md, section 3).

#include "core/logger.h"

// Where the UI's messages go, one line at a time without a newline, such as a serial port. 0: stderr.
// A line is cut to 255 bytes.
YAPI void ui_standalone_log_set(void (*write)(E_LOG_LEVEL level, const char* line));
