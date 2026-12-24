#pragma once
// Fonts of this UI: a font file rasterized into one glyph atlas per size, through the services of
// UI_HOST_API only (UISystem.md, section 9).

#include "defines.h"
#include "ui/ui_plugin.h"

typedef struct UI_GLYPH {
    i32 codepoint;  // -1: shown for characters the font doesn't have
    u16 x, y;       // in the atlas
    u16 width, height;
    i16 x_offset, y_offset;  // from the pen position on the baseline
    i16 x_advance;
} UI_GLYPH;

typedef struct UI_KERNING {
    i32 codepoint_0;
    i32 codepoint_1;
    i16 amount;
} UI_KERNING;

struct UI_FONT_FACE;

// One size of a face, in pixels. Characters are added to the atlas when text first needs them.
typedef struct UI_FONT {
    i32 line_height;
    i32 baseline;  // from the line's top
    i32 atlas_width, atlas_height;
    UI_TEXTURE atlas;
    u32 glyph_count;
    UI_GLYPH* glyphs;
    u32 kerning_count;
    UI_KERNING* kernings;
    f32 tab_x_advance;
    u32 generation;  // raised when the glyphs change, so that caches know to refresh

    struct UI_FONT_FACE* face;  // 0: a fixed set of glyphs (tests)
    u16 size;       // ascent to descent
    f32 units_scale;
    i32* codepoints;  // in the atlas, or to be added
    u32 codepoint_count, codepoint_capacity;
} UI_FONT;

// name: a font resource of the program (UI_HOST_API.font_file_load). 0 if it can't be loaded.
YAPI struct UI_FONT_FACE* ui_font_face_create(const UI_HOST_API* host, const char* name);
YAPI void ui_font_face_destroy(struct UI_FONT_FACE* face);
// The face at a CSS-like font size (the em square) in pixels; made when first asked for. 0 on failure.
YAPI UI_FONT* ui_font_get(struct UI_FONT_FACE* face, f32 font_size);
// Makes sure the atlas has these characters. May replace font->glyphs.
YAPI b8 ui_font_codepoints_add(UI_FONT* font, const i32* codepoints, u32 count);

// Around a renderer rebuild: the atlases are lost, everything else stays.
YAPI void ui_font_face_gpu_release(struct UI_FONT_FACE* face);
YAPI b8 ui_font_face_gpu_rebuild(struct UI_FONT_FACE* face);
