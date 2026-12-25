#pragma once
// Fonts of this UI, through the services of UI_HOST_API only (UISystem.md, sections 5 and 9).
//
// A family is a font file, a bitmap font, or a font inside the program (ui_font_data.h). A character it
// lacks comes from the default family, then from the fallback fonts, which are loaded only when a text
// first needs them. All font files and sizes share a set of atlas pages, which grows. Normal sizes are
// drawn from the glyph's pixels at exactly that size, the sharpest there is; large ones (UI_FONT_SDF_SIZE
// and up) from one distance field per glyph, which stays sharp at any size.

#include "defines.h"
#include "ui/ui_plugin.h"
#include "ui_capacities.h"
#include "ui_font_data.h"
#include "ui_memory.h"

// Sizes from here on are drawn from distance fields.
#define UI_FONT_SDF_SIZE 48
#define UI_FONT_UNKNOWN_CODEPOINT (-1)
// Times the em, like line-height in web/ui_dom.js. Not the font file's own height: that is 2.1 for one with Arabic, and
// lines would be higher than in HTML.
#define UI_FONT_LINE_HEIGHT 1.5f

typedef enum E_UI_FONT_KIND {
    UI_FONT_KIND_OUTLINE = 0,  // TTF, OTF or a collection of them; name is a font resource of the program
    UI_FONT_KIND_BITMAP        // name is a BMFont text file ("fonts/pixel.fnt"), next to which it names its images
} E_UI_FONT_KIND;

typedef struct UI_FONT_CONFIG {
    const char* name;
    E_UI_FONT_KIND kind;
    u32 face_index;     // which font of a collection (.ttc)
    // Bitmap fonts: draw the image's own colours. Otherwise its alpha is filled with the text colour.
    b8 keeps_colors;
    const char* web_family;  // CSS font-family for HTML panels; 0: the page's font
} UI_FONT_CONFIG;

// What is 0 has the value for a desktop.
typedef struct UI_FONTS_CONFIG {
    UI_MEMORY* memory;     // 0: the engine's
    u32 page_size;         // pixels along each side of an atlas page. 0: 1024
    u32 max_pages;         // 0: UI_FONT_MAX_PAGES, which is also the most
    u32 kerning_capacity;  // pairs that are remembered, 16 bytes each. 0: 4096
    u32 glyph_capacity;    // glyphs per size there is room for at once; the lists grow when there are more. 0: 128
    // Font sizes in pixels per em from here on are drawn from distance fields. 0: UI_FONT_SDF_SIZE
    f32 distance_field_size;
    // texture_create and texture_update get one byte per pixel, how opaque it is, instead of RGBA; only fonts with
    // keeps_colors still give RGBA. The pixels stay where they are and up to date until ui_fonts_destroy, so a program
    // that draws by itself doesn't need a copy.
    b8 alpha_textures;
    // For fonts inside the program: takes the picture as it is, such as from flash, and returns something that isn't 0 to
    // find it by. It is given back to texture_destroy. 0: texture_create gets the picture, and 8 bits per pixel with
    // alpha_textures are the only way without a copy in memory.
    UI_TEXTURE (*data_texture_create)(const UI_FONT_DATA* font);
} UI_FONTS_CONFIG;

// A character at one size. Positions are pixels, relative to the pen on the baseline.
typedef struct UI_GLYPH {
    i32 codepoint;  // UI_FONT_UNKNOWN_CODEPOINT: shown for characters no font has
    i32 index;      // the glyph's number in its font file or UI_FONT_DATA
    u16 source;     // which font: internal to ui_font.c
    f32 x_advance;
    f32 x_offset, y_offset, width, height;  // its visible part. width 0: nothing to draw
    //START Set by ui_font_glyph_prepare
    b8 prepared;
    u8 mode;                                  // E_UI_VERTEX_MODE
    UI_TEXTURE texture;                       // 0: no room for it this frame
    f32 quad_x, quad_y, quad_w, quad_h;       // the quad to draw; a distance field reaches outside the visible part
    f32 u0, v0, u1, v1;
    //END Set by ui_font_glyph_prepare
} UI_GLYPH;

struct UI_FONTS;

// A family at one size.
typedef struct UI_FONT {
    f32 line_height;
    f32 baseline;  // from the line's top
    f32 tab_x_advance;
    u16 size;      // pixels from ascent to descent; 0: the size below is not from a file
    u32 family;
    b8 distance_field;

    struct UI_FONTS* fonts;  // 0: the fixed glyphs below are all there is (tests)
    UI_GLYPH* glyphs;
    u32 glyph_count;

    f32 em;        // pixels per em
    UI_GLYPH** chunks;  // glyphs stay where they are when more are added
    u32 chunk_count, chunk_capacity;
    u32* slots;    // codepoint -> glyph number + 1, open addressing; 0 is empty
    u32 slot_capacity;
} UI_FONT;

// config may be 0. 0 if there is no memory.
YAPI struct UI_FONTS* ui_fonts_create(const UI_HOST_API* host, const UI_FONTS_CONFIG* config);
YAPI void ui_fonts_destroy(struct UI_FONTS* fonts);
// The first family is the default one, number 0. Returns the family's number, or INVALID_ID.
YAPI u32 ui_fonts_family_add(struct UI_FONTS* fonts, const UI_FONT_CONFIG* config);
YAPI b8 ui_fonts_fallback_add(struct UI_FONTS* fonts, const UI_FONT_CONFIG* config);
// The same for fonts inside the program, written by `zig build ui-font`: the font in one or more sizes. A text gets the
// nearest one, or two, three... times a smaller one. The data has to stay. Programs that only use these two don't
// contain the readers for font files, nor the glyph atlas.
YAPI u32 ui_fonts_data_family_add(struct UI_FONTS* fonts, const UI_FONT_DATA* const* sizes, u32 size_count);
YAPI b8 ui_fonts_data_fallback_add(struct UI_FONTS* fonts, const UI_FONT_DATA* const* sizes, u32 size_count);
// CSS font-family of a family, or 0.
YAPI const char* ui_fonts_web_family(const struct UI_FONTS* fonts, u32 family);

// A family at a CSS-like font size (the em square) in pixels. 0 if it has no font. Unknown families
// give the default one. Valid until the next ui_fonts_frame_begin.
YAPI UI_FONT* ui_fonts_get(struct UI_FONTS* fonts, u32 family, f32 font_size);
// The glyph of a character, or the unknown glyph, or 0. Doesn't touch the atlas.
YAPI const UI_GLYPH* ui_font_glyph_find(UI_FONT* font, i32 codepoint);
// Pixels to add between two neighbouring glyphs.
YAPI f32 ui_font_kerning(UI_FONT* font, const UI_GLYPH* a, const UI_GLYPH* b);
// Makes sure the glyph is in the atlas, and says where. False when there is nothing to draw.
YAPI b8 ui_font_glyph_prepare(UI_FONT* font, const UI_GLYPH* glyph);

// Before a frame's first text. Empties the atlas if the last frame ran out of room.
YAPI void ui_fonts_frame_begin(struct UI_FONTS* fonts);
// After a frame's last text: sends new glyphs to the GPU. Returns true if glyphs are missing from
// this frame, so another one should follow.
YAPI b8 ui_fonts_frame_end(struct UI_FONTS* fonts);
// Sends new glyphs already now, for drawing before the frame is complete. ui_fonts_frame_end does it too.
YAPI void ui_fonts_upload(struct UI_FONTS* fonts);

// Around a renderer rebuild: the textures are lost, everything else stays.
YAPI void ui_fonts_gpu_release(struct UI_FONTS* fonts);
YAPI b8 ui_fonts_gpu_rebuild(struct UI_FONTS* fonts);
// The pixels behind a texture of these fonts, to draw with them without the GPU. Square, and out_channels bytes each: 1 is how
// opaque, 4 are colours. 0 if it isn't one of theirs.
YAPI const u8* ui_fonts_texture_pixels(const struct UI_FONTS* fonts, UI_TEXTURE texture, u32* out_size, u32* out_channels);

typedef struct UI_FONTS_STATS {
    u32 page_count, glyph_image_count, font_count, loaded_source_count;
    u32 atlas_clear_count;  // how often it was emptied, so that other glyphs came to the same places
} UI_FONTS_STATS;
YAPI UI_FONTS_STATS ui_fonts_stats_get(const struct UI_FONTS* fonts);
