#include "ui_font.h"

#include "core/logger.h"
#include "core/ymemory.h"

#define STBTT_STATIC  // the engine has its own copy, and on web both are in one program
#define STB_TRUETYPE_IMPLEMENTATION
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include "vendor/stb_truetype.h"
#pragma clang diagnostic pop

#define ATLAS_SIZE 1024
#define FACE_MAX_SIZES 32
#define ASCII_FIRST 32
#define ASCII_COUNT 95

typedef struct UI_FONT_FACE {
    const UI_HOST_API* host;
    void* file;
    stbtt_fontinfo info;
    f32 em_to_size;  // font_size * this is the size from ascent to descent
    UI_FONT* fonts[FACE_MAX_SIZES];
    u32 font_count;
} UI_FONT_FACE;

typedef struct GLYPH_INDEX_CODEPOINT {
    i32 glyph_index;
    i32 codepoint;
} GLYPH_INDEX_CODEPOINT;

//START Atlas
static void codepoint_push(UI_FONT* font, i32 codepoint) {
    if (font->codepoint_count == font->codepoint_capacity) {
        u32 capacity = font->codepoint_capacity ? font->codepoint_capacity * 2 : 128;
        i32* codepoints = yallocate(sizeof(i32) * capacity, MEMORY_TAG_UI);
        if (font->codepoint_count) ycopy_memory(codepoints, font->codepoints, sizeof(i32) * font->codepoint_count);
        if (font->codepoints) yfree(font->codepoints);
        font->codepoints = codepoints;
        font->codepoint_capacity = capacity;
    }
    font->codepoints[font->codepoint_count++] = codepoint;
}

// Binary search in a map sorted by glyph index. -1: not in it.
static i32 codepoint_from_glyph(const GLYPH_INDEX_CODEPOINT* map, u32 count, i32 glyph_index) {
    u32 low = 0, high = count;
    while (low < high) {
        u32 mid = low + (high - low) / 2;
        if (map[mid].glyph_index == glyph_index) return map[mid].codepoint;
        if (map[mid].glyph_index < glyph_index) low = mid + 1;
        else high = mid;
    }
    return -1;
}

// The font's kerning table holds pairs of glyph indices in font units; text looks up codepoints in pixels.
static void kernings_build(UI_FONT* font) {
    if (font->kernings) yfree(font->kernings);
    font->kernings = 0;
    font->kerning_count = 0;
    const stbtt_fontinfo* info = &font->face->info;
    i32 pair_count = stbtt_GetKerningTableLength(info);
    if (pair_count <= 0) return;

    stbtt_kerningentry* pairs = yallocate(sizeof(stbtt_kerningentry) * pair_count, MEMORY_TAG_UI);
    pair_count = stbtt_GetKerningTable(info, pairs, pair_count);
    GLYPH_INDEX_CODEPOINT* map = yallocate(sizeof(GLYPH_INDEX_CODEPOINT) * font->codepoint_count, MEMORY_TAG_UI);
    u32 map_count = 0;
    for (u32 i = 0; i < font->codepoint_count; ++i) {
        i32 glyph_index = font->codepoints[i] < 0 ? 0 : stbtt_FindGlyphIndex(info, font->codepoints[i]);
        if (glyph_index == 0) continue;
        u32 j = map_count++;
        for (; j > 0 && map[j - 1].glyph_index > glyph_index; --j) map[j] = map[j - 1];
        map[j] = (GLYPH_INDEX_CODEPOINT){glyph_index, font->codepoints[i]};
    }

    font->kernings = yallocate(sizeof(UI_KERNING) * (pair_count > 0 ? pair_count : 1), MEMORY_TAG_UI);
    for (i32 i = 0; i < pair_count; ++i) {
        i32 a = codepoint_from_glyph(map, map_count, pairs[i].glyph1);
        i32 b = codepoint_from_glyph(map, map_count, pairs[i].glyph2);
        if (a < 0 || b < 0) continue;
        f32 amount = pairs[i].advance * font->units_scale;
        font->kernings[font->kerning_count++] = (UI_KERNING){a, b, (i16)(amount < 0.0f ? amount - 0.5f : amount + 0.5f)};
    }
    yfree(map);
    yfree(pairs);
}

// Draws every known character into the atlas, and reads the glyphs' places back.
static b8 atlas_build(UI_FONT* font) {
    UI_FONT_FACE* face = font->face;
    u32 pixel_count = (u32)font->atlas_width * (u32)font->atlas_height;
    u8* alpha = yallocate(pixel_count, MEMORY_TAG_UI);
    stbtt_packedchar* packed = yallocate(sizeof(stbtt_packedchar) * font->codepoint_count, MEMORY_TAG_UI);
    yzero_memory(packed, sizeof(stbtt_packedchar) * font->codepoint_count);

    stbtt_pack_context context;
    if (!stbtt_PackBegin(&context, alpha, font->atlas_width, font->atlas_height, 0, 1, 0)) {
        PRINT_ERROR("ui_font: out of memory for a glyph atlas.");
        yfree(alpha);
        yfree(packed);
        return false;
    }
    stbtt_pack_range range = {0};
    range.font_size = font->size;
    range.num_chars = (i32)font->codepoint_count;
    range.chardata_for_range = packed;
    range.array_of_unicode_codepoints = font->codepoints;
    if (!stbtt_PackFontRanges(&context, face->file, 0, &range, 1)) {
        // Those that don't fit are empty; the rest still work.
        PRINT_WARNING("ui_font: the %ux%u glyph atlas for size %u is full; some characters won't show.", font->atlas_width, font->atlas_height, font->size);
    }
    stbtt_PackEnd(&context);

    u8* rgba = yallocate((u64)pixel_count * 4, MEMORY_TAG_UI);
    for (u32 i = 0; i < pixel_count; ++i) rgba[i * 4] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = rgba[i * 4 + 3] = alpha[i];
    if (font->atlas) face->host->texture_update(font->atlas, rgba);
    else font->atlas = face->host->texture_create(font->atlas_width, font->atlas_height, rgba);
    yfree(rgba);
    yfree(alpha);

    if (font->glyphs) yfree(font->glyphs);
    font->glyphs = yallocate(sizeof(UI_GLYPH) * font->codepoint_count, MEMORY_TAG_UI);
    font->glyph_count = font->codepoint_count;
    for (u32 i = 0; i < font->glyph_count; ++i) {
        const stbtt_packedchar* c = &packed[i];
        font->glyphs[i] = (UI_GLYPH){
            .codepoint = font->codepoints[i], .x = c->x0, .y = c->y0, .width = (u16)(c->x1 - c->x0), .height = (u16)(c->y1 - c->y0),
            .x_offset = (i16)c->xoff, .y_offset = (i16)c->yoff, .x_advance = (i16)c->xadvance};
        if (font->codepoints[i] == ' ') font->tab_x_advance = font->glyphs[i].x_advance * 4.0f;
    }
    yfree(packed);
    kernings_build(font);
    font->generation++;
    return font->atlas != 0;
}

b8 ui_font_codepoints_add(UI_FONT* font, const i32* codepoints, u32 count) {
    if (!font || (count && !codepoints)) return false;
    if (!font->face) return true;
    u32 before = font->codepoint_count;
    for (u32 i = 0; i < count; ++i) {
        if (codepoints[i] < ASCII_FIRST + ASCII_COUNT) continue;  // always there, or not a character
        b8 known = false;
        for (u32 j = ASCII_COUNT + 1; j < font->codepoint_count && !known; ++j) known = font->codepoints[j] == codepoints[i];
        if (!known) codepoint_push(font, codepoints[i]);
    }
    return font->codepoint_count == before || atlas_build(font);
}
//END Atlas

//START Faces and sizes
static void font_destroy(UI_FONT* font) {
    if (font->atlas) font->face->host->texture_destroy(font->atlas);
    if (font->glyphs) yfree(font->glyphs);
    if (font->kernings) yfree(font->kernings);
    if (font->codepoints) yfree(font->codepoints);
    yfree(font);
}

UI_FONT_FACE* ui_font_face_create(const UI_HOST_API* host, const char* name) {
    if (!host || !host->font_file_load || !host->texture_create || !name) return 0;
    u64 size = 0;
    void* file = host->font_file_load(name, &size);
    if (!file) return 0;
    UI_FONT_FACE* face = host->allocate(sizeof(UI_FONT_FACE));
    face->host = host;
    face->file = file;
    i32 offset = stbtt_GetFontOffsetForIndex(file, 0);
    if (offset < 0 || !stbtt_InitFont(&face->info, file, offset)) {
        PRINT_ERROR("ui_font: '%s' is not a font this UI can read.", name);
        ui_font_face_destroy(face);
        return 0;
    }
    face->em_to_size = stbtt_ScaleForMappingEmToPixels(&face->info, 1.0f) / stbtt_ScaleForPixelHeight(&face->info, 1.0f);
    return face;
}

void ui_font_face_destroy(UI_FONT_FACE* face) {
    if (!face) return;
    for (u32 i = 0; i < face->font_count; ++i) font_destroy(face->fonts[i]);
    face->host->font_file_free(face->file);
    face->host->free(face);
}

UI_FONT* ui_font_get(UI_FONT_FACE* face, f32 font_size) {
    if (!face) return 0;
    f32 exact = font_size * face->em_to_size + 0.5f;
    u16 size = exact < 1.0f ? 1 : exact > 512.0f ? 512 : (u16)exact;
    UI_FONT* nearest = 0;
    for (u32 i = 0; i < face->font_count; ++i) {
        UI_FONT* font = face->fonts[i];
        if (font->size == size) return font;
        if (!nearest || abs((i32)font->size - size) < abs((i32)nearest->size - size)) nearest = font;
    }
    if (face->font_count == FACE_MAX_SIZES) return nearest;  // each size has a texture of its own

    UI_FONT* font = yallocate_aligned(sizeof(UI_FONT), 8, MEMORY_TAG_UI);
    yzero_memory(font, sizeof(UI_FONT));
    font->face = face;
    font->size = size;
    font->atlas_width = font->atlas_height = ATLAS_SIZE;
    font->units_scale = stbtt_ScaleForPixelHeight(&face->info, (f32)size);
    i32 ascent, descent, line_gap;
    stbtt_GetFontVMetrics(&face->info, &ascent, &descent, &line_gap);
    font->line_height = (i32)((ascent - descent + line_gap) * font->units_scale);
    font->baseline = (i32)(ascent * font->units_scale);
    codepoint_push(font, -1);
    for (i32 i = 0; i < ASCII_COUNT; ++i) codepoint_push(font, ASCII_FIRST + i);
    if (!atlas_build(font)) {
        font_destroy(font);
        return 0;
    }
    face->fonts[face->font_count++] = font;
    return font;
}

void ui_font_face_gpu_release(UI_FONT_FACE* face) {
    for (u32 i = 0; face && i < face->font_count; ++i) {
        if (face->fonts[i]->atlas) face->host->texture_destroy(face->fonts[i]->atlas);
        face->fonts[i]->atlas = 0;
    }
}

b8 ui_font_face_gpu_rebuild(UI_FONT_FACE* face) {
    b8 ok = true;
    for (u32 i = 0; face && i < face->font_count; ++i) ok &= atlas_build(face->fonts[i]);
    return ok;
}
//END Faces and sizes
