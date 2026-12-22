#pragma once
// UI text: shaping, bidi and line breaking behind one entry point (UISystem.md, section 5, Text).
// Measuring and drawing use the same UI_TEXT_LAYOUT, so they always agree.
//
// Shaping: Arabic presentation forms and lam-alef from arabic_utils.h, marks attached to their base.
// Bidi: a subset of the Unicode bidi algorithm (UAX #9) with no explicit embeddings: weak types
// W1-W7, neutrals N1-N2, levels I1-I2, trailing whitespace L1 and reordering L2. Each paragraph
// ('\n'-separated) takes its direction from its first strong character, like dir="auto" with
// unicode-bidi: plaintext in CSS. Wrapping is greedy at spaces (white-space: pre-wrap).

#include "defines.h"
#include "resources/resource_types.h"

struct LINEAR_ALLOCATOR;

typedef enum E_UI_TEXT_GLYPH_FLAGS {
    UI_TEXT_GLYPH_FLAG_SPACE = 0x01,    // break opportunity after it; hangs at line ends
    UI_TEXT_GLYPH_FLAG_NEWLINE = 0x02,  // ends a paragraph; no quad
    UI_TEXT_GLYPH_FLAG_MARK = 0x04      // combining mark; drawn over glyphs[base]
} E_UI_TEXT_GLYPH_FLAGS;

// One shaped glyph, in logical order.
typedef struct UI_TEXT_GLYPH {
    i32 codepoint;     // shaped codepoint to look up in the font
    f32 advance;       // kerning with the next glyph included; 0 for marks
    u32 byte_offset;   // first byte in the source text
    u32 base;          // marks: index of the glyph they sit on; otherwise its own index
    u8 bidi_class;     // resolved bidi type (internal)
    u8 level;          // resolved embedding level: odd is right-to-left
    u8 flags;          // E_UI_TEXT_GLYPH_FLAGS
} UI_TEXT_GLYPH;

typedef struct UI_TEXT_LINE {
    u32 first;   // into UI_TEXT_LAYOUT.glyphs and .visual_order
    u32 count;
    f32 width;   // trailing spaces not included
    b8 rtl;      // paragraph direction: where the line starts
} UI_TEXT_LINE;

typedef struct UI_TEXT_LAYOUT {
    FONT_DATA* font;
    UI_TEXT_GLYPH* glyphs;
    u32 glyph_count;
    UI_TEXT_LINE* lines;
    u32 line_count;
    // Per line, the glyph indices left to right: line i is visual_order[first .. first + count).
    u32* visual_order;
    f32 width;   // widest line
    f32 height;  // line_count * line_height
    f32 line_height;
} UI_TEXT_LAYOUT;

// A glyph quad ready to draw, relative to the text's top-left corner.
typedef struct UI_TEXT_PLACED_GLYPH {
    const FONT_GLYPH* glyph;
    f32 x, y;
} UI_TEXT_PLACED_GLYPH;

// Shapes and lays out UTF-8 text. max_width <= 0 means no wrapping. Arrays come from arena.
// Missing glyphs of system fonts are added to the font's atlas first.
YAPI b8 ui_text_layout_compute(FONT_DATA* font, const char* text, u32 length, f32 max_width, struct LINEAR_ALLOCATOR* arena, UI_TEXT_LAYOUT* out_layout);

// Positions the glyphs of a layout inside a box of the given width; each line starts at the
// edge of its paragraph's direction. Returns the number of glyphs written (at most max_count).
YAPI u32 ui_text_layout_place(const UI_TEXT_LAYOUT* layout, f32 box_width, UI_TEXT_PLACED_GLYPH* out_glyphs, u32 max_count);

// The glyph for a codepoint, or the font's unknown glyph (-1), or 0. Hashed, not a linear search.
YAPI const FONT_GLYPH* ui_font_glyph_find(FONT_DATA* font, i32 codepoint);

// Frees the glyph lookup tables. Call when fonts are unloaded.
YAPI void ui_text_layout_shutdown(void);
