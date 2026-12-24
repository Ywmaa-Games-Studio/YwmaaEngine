#pragma once
// A font inside the program: one font at one size, with its picture ready to be drawn. For small devices, where such a
// font can stay in flash. Written as a C file by `zig build ui-font` and added with ui_fonts_data_family_add.

#include "defines.h"

typedef struct UI_FONT_DATA_GLYPH {
    u32 codepoint : 21;
    u32 x_advance : 11;
    u16 x, y;                 // in the picture
    u8 width, height;         // 0: nothing to draw
    i8 x_offset, y_offset;    // from the pen on the baseline to its top left corner
} UI_FONT_DATA_GLYPH;

typedef struct UI_FONT_DATA_KERNING {
    u16 first, second;  // numbers in UI_FONT_DATA.glyphs
    i16 amount;
} UI_FONT_DATA_KERNING;

typedef struct UI_FONT_DATA {
    const char* license;  // the copyright and license of the font, for the program to show
    f32 size;             // of the em square, in pixels like everything here
    f32 line_height, baseline;  // the baseline is measured from the line's top
    // By codepoint. The first one has codepoint 0, and is shown for characters that no font has.
    const UI_FONT_DATA_GLYPH* glyphs;
    u32 glyph_count;
    const UI_FONT_DATA_KERNING* kernings;  // by first, then second
    u32 kerning_count;
    // How opaque each pixel is. Every row starts at a new byte, its first pixel in the highest bits.
    u32 width, height;
    u32 bits_per_pixel;  // 1, 2, 4 or 8
    const u8* pixels;
} UI_FONT_DATA;

static inline u32 ui_font_data_row_size(const UI_FONT_DATA* font) {
    return (font->width * font->bits_per_pixel + 7) / 8;
}

// How opaque a pixel of the picture is, 0..255.
static inline u8 ui_font_data_pixel(const UI_FONT_DATA* font, u32 x, u32 y) {
    const u32 bits = font->bits_per_pixel, most = (1u << bits) - 1, bit = x * bits;
    const u8 byte = font->pixels[y * ui_font_data_row_size(font) + bit / 8];
    return (u8)(((byte >> (8 - bits - bit % 8)) & most) * (255 / most));
}
