#pragma once
// A second window of the system with a few boxes that react to the mouse: N, or the console's window_open and window_close.

struct APPLICATION;
struct RENDER_PACKET;

void game_windows_toggle(struct APPLICATION* game_instance);
void game_windows_setup(struct APPLICATION* game_instance);
void game_windows_remove(struct APPLICATION* game_instance);
// In the application's render, after the packet was made for the main window.
void game_windows_draw(struct APPLICATION* game_instance, struct RENDER_PACKET* packet);
