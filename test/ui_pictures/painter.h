#pragma once
// Paints a UI into a picture without a GPU, for the picture tests of the UI (screens.c) and of the editor
// (test/editor_pictures/screens.c).

#include "ui/ui_core.h"

typedef struct PAINTER_SCREEN {
    u32 width, height;  // UI units
    f32 scale;          // pixels per unit; 0: 1
    void (*build)(void);
    void (*use)(u32 now, UI_INPUT* input);  // before each frame, from the second on. Can be 0
    u32 max_boxes;
    b8 is_touch;  // everything pressed has to be large enough for a finger
} PAINTER_SCREEN;

extern UI_CONTEXT painter_context;
extern u32 painter_problems;  // of the current screen

void painter_start(const u8* text_font, u64 text_font_size, const u8* icon_font, u64 icon_font_size);
void painter_size(const PAINTER_SCREEN* screen, u32* out_width, u32* out_height);
/** @brief rgba has room for the picture, aligned to 8 bytes. Set painter_problems to 0 before: it is false if there were some. */
b8 painter_draw(const PAINTER_SCREEN* screen, u8* rgba);

//START Using a screen
/** @brief The first box with this label or text in the last frame. Not finding it fails the test. */
const UI_BOX* painter_box_find(const char* name);
void painter_point_at(UI_INPUT* input, const char* name, u32 buttons);
/** @brief Points at it from `frame` on, and clicks. */
void painter_click(UI_INPUT* input, u32 now, u32 frame, const char* name);
//END Using a screen
