#pragma once
// A second window of the system, empty until the renderers can draw into it: N, or the console's window_open and window_close.

struct APPLICATION;

void game_windows_toggle(struct APPLICATION* game_instance);
void game_windows_setup(struct APPLICATION* game_instance);
void game_windows_remove(struct APPLICATION* game_instance);
