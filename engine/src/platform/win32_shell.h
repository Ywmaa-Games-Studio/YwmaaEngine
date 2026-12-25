#pragma once
// Between platform_win32.c, which gets the messages of the program's windows, and win32_shell.c.

/** @brief WM_SETTINGCHANGE: the user changed something for all programs. Only on the main thread, and cheap. */
void win32_shell_setting_changed(void);
