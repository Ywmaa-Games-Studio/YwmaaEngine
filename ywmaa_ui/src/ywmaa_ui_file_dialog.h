#pragma once
// The file dialog that the program draws itself (platform_shell.h), for systems without one. Each is a window of its own,
// or inside the main one where there can't be more windows. For ywmaa_ui_plugin_main.c.

#include "ui/ui_core.h"

// Not on the web and on phones: programs there don't see the user's files as folders.
#if defined(YPLATFORM_WEB) || defined(YPLATFORM_ANDROID)
#define UI_SYSTEM_HAS_FILE_DIALOG 0
#else
#define UI_SYSTEM_HAS_FILE_DIALOG 1
#endif

void ui_file_dialogs_start(void);
void ui_file_dialogs_stop(void);
// In the frame of the instance on the screen: at its start, those with a window of their own. windows may be 0.
void ui_file_dialogs_windows_build(const UI_WINDOWS* windows);
// At its end, those inside it.
void ui_file_dialogs_inside_build(void);
