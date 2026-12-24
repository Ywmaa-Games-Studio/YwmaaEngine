#pragma once
// The text of a box, laid out in pixels with this UI's fonts. Measuring, drawing and finding the
// character under the pointer all come here, so they agree.

#include "ui_font.h"
#include "ui_text_layout.h"
#include "ui_types.h"

struct LINEAR_ALLOCATOR;

/**
 * @brief Lays out a box's text.
 *
 * @param scale Framebuffer pixels per UI unit.
 * @param max_width In pixels; <= 0 means no wrapping.
 * @param arena Holds the result. Grows if the text needs more, but only when nothing is in it and the memory is its own.
 */
YAPI b8 ui_text_box_layout(struct UI_FONTS* fonts, const UI_TEXT_DESC* text, u32 align, f32 scale, f32 max_width, struct LINEAR_ALLOCATOR* arena, UI_TEXT_LAYOUT* out_layout);
// In UI units.
YAPI Vector2 ui_text_box_measure(struct UI_FONTS* fonts, const UI_TEXT_DESC* text, f32 scale, f32 max_width, struct LINEAR_ALLOCATOR* arena);
// Loads the glyphs of a text at this size into the atlas, so that drawing them later needs no memory. False if some are
// missing. font_size, font and runs of the text count; Arabic gets the forms it has in this text.
YAPI b8 ui_text_box_prepare(struct UI_FONTS* fonts, const UI_TEXT_DESC* text, f32 scale, struct LINEAR_ALLOCATOR* arena);
YAPI void ui_text_box_query(struct UI_FONTS* fonts, UI_TEXT_QUERY* query, f32 scale, struct LINEAR_ALLOCATOR* arena);
