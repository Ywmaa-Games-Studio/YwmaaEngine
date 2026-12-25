#pragma once
// UI text: shaping, bidi and line breaking behind one entry point (UISystem.md, section 5, Text).
// Measuring and drawing use the same UI_TEXT_LAYOUT, so they always agree.
//
// Shaping: Arabic presentation forms and lam-alef from ui_arabic.h, marks attached to their base.
// Bidi: a subset of the Unicode bidi algorithm (UAX #9) with no explicit embeddings: weak types
// W1-W7, neutrals N1-N2, levels I1-I2, trailing whitespace L1, reordering L2 and mirrored
// brackets L4. Each paragraph
// ('\n'-separated) takes its direction from its first strong character, like dir="auto" with
// unicode-bidi: plaintext in CSS. Wrapping is greedy at spaces (white-space: pre-wrap) and between
// Chinese and Japanese characters.

#include "defines.h"
#include "ui_font.h"
#include "ui_types.h"

struct LINEAR_ALLOCATOR;

typedef enum E_UI_TEXT_GLYPH_FLAGS {
    UI_TEXT_GLYPH_FLAG_SPACE = 0x01,    // break opportunity after it; hangs at line ends
    UI_TEXT_GLYPH_FLAG_NEWLINE = 0x02,  // ends a paragraph; no quad
    UI_TEXT_GLYPH_FLAG_MARK = 0x04      // combining mark; drawn over glyphs[base]
} E_UI_TEXT_GLYPH_FLAGS;

// One shaped glyph, in logical order.
typedef struct UI_TEXT_GLYPH {
    i32 codepoint;     // shaped codepoint
    const UI_GLYPH* glyph;  // in font; 0 for newlines and tabs
    UI_FONT* font;
    u32 run;           // number of its UI_TEXT_PARAMS.runs entry + 1, or 0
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
    b8 is_wrapped;  // ends because the text was too wide, not at a newline
    f32 y, height;  // from the text's top
    f32 baseline;   // from the line's top
} UI_TEXT_LINE;

typedef struct UI_TEXT_LAYOUT {
    UI_FONT* font;
    UI_TEXT_GLYPH* glyphs;
    u32 glyph_count;
    UI_TEXT_LINE* lines;
    u32 line_count;
    // Per line, the glyph indices left to right: line i is visual_order[first .. first + count).
    u32* visual_order;
    f32 width;   // widest line
    f32 height;
    f32 line_height;  // of the base font
    u8 align;         // E_UI_TEXT_ALIGN
    b8 is_shortened;  // ends with an ellipsis
    u32 text_length;  // bytes of source text
} UI_TEXT_LAYOUT;

// Part of the text with its own font. Sorted by start, not overlapping.
typedef struct UI_TEXT_FONT_RUN {
    u32 start, end;  // bytes
    UI_FONT* font;   // 0: the base font
} UI_TEXT_FONT_RUN;

typedef struct UI_TEXT_PARAMS {
    UI_FONT* font;
    f32 max_width;    // <= 0: no wrapping
    u32 max_lines;    // 0: all. The last allowed line ends with an ellipsis if the text goes on
    E_UI_TEXT_ALIGN align;
    b8 is_editable;   // has a line for the caret even when empty, and after a newline at the end
    const UI_TEXT_FONT_RUN* runs;
    u32 run_count;
} UI_TEXT_PARAMS;

// A glyph to draw: its pen position on the baseline, relative to the text's top-left corner.
typedef struct UI_TEXT_PLACED_GLYPH {
    const UI_GLYPH* glyph;
    UI_FONT* font;
    u32 run;
    f32 x, y;
} UI_TEXT_PLACED_GLYPH;

// Shapes and lays out UTF-8 text. max_width <= 0 means no wrapping. Arrays come from arena.
YAPI b8 ui_text_layout_compute(UI_FONT* font, const char* text, u32 length, f32 max_width, struct LINEAR_ALLOCATOR* arena, UI_TEXT_LAYOUT* out_layout);
YAPI b8 ui_text_layout_compute_params(const UI_TEXT_PARAMS* params, const char* text, u32 length, struct LINEAR_ALLOCATOR* arena, UI_TEXT_LAYOUT* out_layout);
// Bytes an arena needs to lay out and place a text of this many bytes.
YAPI u64 ui_text_layout_scratch_size(u32 length);

// Positions the glyphs of a layout inside a box of the given width; each line starts at the
// edge of its paragraph's direction. Returns the number of glyphs written (at most max_count).
YAPI u32 ui_text_layout_place(const UI_TEXT_LAYOUT* layout, f32 box_width, UI_TEXT_PLACED_GLYPH* out_glyphs, u32 max_count);
YAPI u32 ui_text_layout_place_lines(const UI_TEXT_LAYOUT* layout, f32 box_width, u32 first_line, u32 line_count, UI_TEXT_PLACED_GLYPH* out_glyphs, u32 max_count);

//START Carets
// Caret positions use the same placement as ui_text_layout_place, in a container of the given
// width. A caret sits at the leading edge of the glyph that starts at the byte offset: its left
// side in left-to-right runs, its right side in right-to-left runs. At the end of the text it is
// at the trailing edge of the last glyph.

// The caret's x for a byte offset (on a codepoint boundary).
YAPI f32 ui_text_layout_caret_x(const UI_TEXT_LAYOUT* layout, f32 container_width, u32 offset);
// The byte offset of the caret position nearest to (x, y).
YAPI u32 ui_text_layout_hit(const UI_TEXT_LAYOUT* layout, f32 container_width, f32 x, f32 y);
YAPI u32 ui_text_layout_hit_line(const UI_TEXT_LAYOUT* layout, f32 container_width, u32 line, f32 x);
// The glyph that is at (x, y), or INVALID_ID when nothing is there.
YAPI u32 ui_text_layout_glyph_at(const UI_TEXT_LAYOUT* layout, f32 container_width, f32 x, f32 y);
// The line a caret at this byte offset is on, and the first and last caret positions on a line.
YAPI u32 ui_text_layout_line_at(const UI_TEXT_LAYOUT* layout, u32 offset);
YAPI void ui_text_layout_line_range(const UI_TEXT_LAYOUT* layout, u32 line, u32* out_start, u32* out_end);
// The x spans (left, right pairs in out_spans) on line 0 covered by the bytes [start, end). In
// mixed-direction text one selection can be several spans. Returns the number of spans.
YAPI u32 ui_text_layout_selection_spans(const UI_TEXT_LAYOUT* layout, f32 container_width, u32 start, u32 end, f32* out_spans, u32 max_spans);
YAPI u32 ui_text_layout_line_spans(const UI_TEXT_LAYOUT* layout, f32 container_width, u32 line, u32 start, u32 end, f32* out_spans, u32 max_spans);
// Sum of the advances on line 0, trailing spaces included (a text input's scrollable width).
YAPI f32 ui_text_layout_line_extent(const UI_TEXT_LAYOUT* layout);

// One line in a box content_width wide (a text input), scrolled by *scroll from its start edge:
// the left edge in LTR text, the right edge in RTL text. Clamps *scroll. Returns the container
// width to place and hit-test the line in; *out_left is the container x shown at the box's left.
YAPI f32 ui_text_layout_scroll_window(const UI_TEXT_LAYOUT* layout, f32 content_width, f32* scroll, f32* out_left);
// Changes *scroll as little as possible so the caret at container x caret_x is in view.
YAPI void ui_text_layout_scroll_to_caret(const UI_TEXT_LAYOUT* layout, f32 content_width, f32 caret_x, f32* scroll);
//END Carets
