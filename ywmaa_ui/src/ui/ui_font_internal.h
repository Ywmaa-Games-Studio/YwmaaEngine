#pragma once
// Shared by ui_font.c and ui_font_files.c only.
//
// ui_font.c has the families, sizes and glyphs, and the fonts inside the program (UI_FONT_DATA). ui_font_files.c has
// everything for font files: the readers, stb_truetype and the atlas. ui_font.c reaches it only through
// UI_FONT_FILE_FUNCTIONS, which ui_fonts_family_add sets, so that the linker leaves the whole file out of programs that
// never add a font file. A direct call would link it into every program, and `zig build test` would fail.

#include "ui_font.h"

#define UI_FONT_MAX_SOURCES (UI_FONT_MAX_FAMILIES + UI_FONT_MAX_FALLBACKS)

//START Types
// One size of a font inside the program.
typedef struct UI_FONT_PICTURE {
    const UI_FONT_DATA* data;
    UI_TEXTURE texture;
    u8* pixels;  // one byte per pixel, if the program doesn't take it as it is
} UI_FONT_PICTURE;

// A font. Either a file, or pictures.
typedef struct UI_FONT_SOURCE {
    struct UI_FONT_FILE* file;
    char* web_family;
    b8 is_loaded;
    UI_FONT_PICTURE* pictures;
    u32 picture_count;
} UI_FONT_SOURCE;

typedef struct UI_FONT_SHELF {
    u16 y, height, x;
} UI_FONT_SHELF;

typedef struct UI_FONT_ATLAS_PAGE {
    u8* pixels;    // channels per pixel
    u32 channels;  // 1: coverage or distance, sent as white with this alpha; 4: colours
    UI_TEXTURE texture;
    b8 dirty;
    UI_FONT_SHELF shelves[UI_FONT_MAX_SHELVES];
    u32 shelf_count;
} UI_FONT_ATLAS_PAGE;

// A glyph's picture in the atlas, shared by all fonts that can use it.
typedef struct UI_FONT_GLYPH_IMAGE {
    u64 key;  // image_key; 0 is empty
    u8 page;
    u16 x, y, width, height;
    i16 x_offset, y_offset;  // from the pen, in the picture's pixels
} UI_FONT_GLYPH_IMAGE;

typedef struct UI_FONT_KERNING_ENTRY {
    u64 key;  // 0 is empty
    f32 em_amount;  // in ems, or pixels of a bitmap font
} UI_FONT_KERNING_ENTRY;

// source and other numbers always are valid, and the source is a file.
typedef struct UI_FONT_FILE_FUNCTIONS {
    // The number of a character's glyph, or -1. Loads the file if it isn't yet.
    i32 (*glyph_find)(struct UI_FONTS* fonts, u16 source, i32 codepoint);
    i32 (*glyph_unknown)(struct UI_FONTS* fonts, u16 source);
    void (*glyph_measure)(const UI_FONT* font, UI_GLYPH* glyph);
    b8 (*glyph_prepare)(UI_FONT* font, UI_GLYPH* glyph);
    f32 (*kerning)(UI_FONT* font, const UI_GLYPH* a, const UI_GLYPH* b);
    f32 (*em_to_size)(struct UI_FONTS* fonts, u16 source);
    // em, distance_field and the line of a font whose size is set.
    void (*size_measure)(UI_FONT* font, u16 source, f32 em_to_size);
    void (*upload)(struct UI_FONTS* fonts);
    void (*atlas_clear)(struct UI_FONTS* fonts);
    void (*gpu_release)(struct UI_FONTS* fonts);
    b8 (*gpu_rebuild)(struct UI_FONTS* fonts);
    void (*destroy)(struct UI_FONTS* fonts);
} UI_FONT_FILE_FUNCTIONS;

typedef struct UI_FONTS {
    const UI_HOST_API* host;
    UI_FONTS_CONFIG config;  // with the defaults filled in
    UI_MEMORY* memory;
    UI_FONT_SOURCE sources[UI_FONT_MAX_SOURCES];
    u32 source_count;
    u16 family_sources[UI_FONT_MAX_FAMILIES];
    u32 family_count;
    u16 fallback_sources[UI_FONT_MAX_FALLBACKS];
    u32 fallback_count;

    UI_FONT* fonts[UI_FONT_MAX_SIZES];
    u32 font_count;
    b8 full;  // something had no room: start over next frame
    b8 warned_full;
    b8 warned_locked;
    i32 missing[8];  // characters that were reported as missing
    u32 missing_count;

    //START Only for files
    const UI_FONT_FILE_FUNCTIONS* files;  // 0 without any
    UI_FONT_ATLAS_PAGE* pages[UI_FONT_MAX_PAGES];
    u32 page_count;
    u32 atlas_clear_count;
    UI_FONT_GLYPH_IMAGE* images;  // open addressing
    u32 image_count, image_capacity;
    UI_FONT_KERNING_ENTRY* kernings;
    //END Only for files
} UI_FONTS;
//END Types

//START Small helpers
static inline u32 hash_u64(u64 x) {
    x ^= x >> 33;
    x *= 0xFF51AFD7ED558CCDull;
    x ^= x >> 33;
    x *= 0xC4CEB9FE1A85EC53ull;
    return (u32)(x ^ (x >> 33));
}

static inline u32 power_of_two(u32 at_least) {
    u32 value = 1;
    while (value < at_least && value < 0x80000000u) value <<= 1;
    return value;
}

static inline f32 floor_f(f32 v) {
    f32 t = (f32)(i32)v;
    return t > v ? t - 1.0f : t;
}

static inline f32 round_f(f32 v) { return floor_f(v + 0.5f); }
//END Small helpers
