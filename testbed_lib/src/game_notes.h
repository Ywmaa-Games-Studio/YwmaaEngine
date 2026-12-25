#pragma once
// A notes window: text areas in several scripts, and the other things the UI can do with text.
#include <defines.h>

#ifdef YUI_YWMAA
#include <math/math_types.h>

#define GAME_NOTES_COUNT 3
#define GAME_NOTES_CAPACITY 8192

typedef struct GAME_NOTES_STATE {
    b8 open;
    b8 initialized;
    Vector2 position, size;  // as high as its content until it is resized
    i32 tab;
    char notes[GAME_NOTES_COUNT][GAME_NOTES_CAPACITY];
    i32 title_size;
    f32 opacity;
    u32 pixel_font;  // INVALID_ID if it couldn't be loaded
    u32 link_clicks;
} GAME_NOTES_STATE;

void game_notes_build(GAME_NOTES_STATE* state);

#endif  // YUI_YWMAA
