// Families, sizes and glyphs, and fonts inside the program. Font files are in ui_font_files.c (ui_font_internal.h).
#include "ui_font_internal.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "math/ymath.h"

#include <stdlib.h>

UI_FONTS* ui_fonts_create(const UI_HOST_API* host, const UI_FONTS_CONFIG* config) {
    if (!host || !host->texture_create) {
        PRINT_ERROR("ui_font: the host needs a texture_create.");
        return 0;
    }
    UI_MEMORY* memory = config ? config->memory : 0;
    UI_FONTS* fonts = ui_memory_allocate(memory, sizeof(UI_FONTS));
    if (!fonts) return 0;
    fonts->host = host;
    fonts->memory = memory;
    if (config) fonts->config = *config;
    UI_FONTS_CONFIG* own = &fonts->config;
    if (!own->page_size) own->page_size = 1024;
    if (own->page_size > 8192) own->page_size = 8192;
    if (!own->max_pages || own->max_pages > UI_FONT_MAX_PAGES) own->max_pages = UI_FONT_MAX_PAGES;
    own->kerning_capacity = power_of_two(own->kerning_capacity ? own->kerning_capacity : 4096);
    if (!own->glyph_capacity) own->glyph_capacity = 128;
    if (own->distance_field_size <= 0.0f) own->distance_field_size = UI_FONT_SDF_SIZE;
    return fonts;
}

const char* ui_fonts_web_family(const UI_FONTS* fonts, u32 family) {
    return fonts && family < fonts->family_count ? fonts->sources[fonts->family_sources[family]].web_family : 0;
}

//START Fonts inside the program
static b8 data_add(UI_FONTS* fonts, const UI_FONT_DATA* const* sizes, u32 size_count, u16* out_source) {
    if (!sizes || !size_count || fonts->source_count == UI_FONT_MAX_SOURCES) return false;
    for (u32 i = 0; i < size_count; ++i) {
        const UI_FONT_DATA* data = sizes[i];
        u32 bits = data ? data->bits_per_pixel : 0;
        if ((bits == 1 || bits == 2 || bits == 4 || bits == 8) && data->glyph_count && data->size >= 1.0f && data->width && data->height) continue;
        PRINT_ERROR("ui_font: this isn't a font from `zig build ui-font`.");
        return false;
    }
    UI_FONT_PICTURE* pictures = ui_memory_allocate(fonts->memory, sizeof(UI_FONT_PICTURE) * size_count);
    if (!pictures) return false;
    for (u32 i = 0; i < size_count; ++i) pictures[i].data = sizes[i];
    fonts->sources[fonts->source_count] = (UI_FONT_SOURCE){.pictures = pictures, .picture_count = size_count, .is_loaded = true};
    *out_source = (u16)fonts->source_count++;
    return true;
}

u32 ui_fonts_data_family_add(UI_FONTS* fonts, const UI_FONT_DATA* const* sizes, u32 size_count) {
    u16 source;
    if (!fonts || fonts->family_count == UI_FONT_MAX_FAMILIES || !data_add(fonts, sizes, size_count, &source)) return INVALID_ID;
    fonts->family_sources[fonts->family_count] = source;
    return fonts->family_count++;
}

b8 ui_fonts_data_fallback_add(UI_FONTS* fonts, const UI_FONT_DATA* const* sizes, u32 size_count) {
    u16 source;
    if (!fonts || fonts->fallback_count == UI_FONT_MAX_FALLBACKS || !data_add(fonts, sizes, size_count, &source)) return false;
    fonts->fallback_sources[fonts->fallback_count++] = source;
    return true;
}

// The picture for a size, and how many times bigger it is drawn: only whole steps, so every pixel stays a square.
static UI_FONT_PICTURE* picture_choose(const UI_FONT_SOURCE* source, f32 em, u32* out_scale) {
    UI_FONT_PICTURE* best = 0;
    f32 best_difference = 0.0f;
    for (u32 i = 0; i < source->picture_count; ++i) {
        UI_FONT_PICTURE* picture = &source->pictures[i];
        f32 size = picture->data->size, times = em / size + 0.5f;
        u32 scale = times < 2.0f ? 1 : times > 64.0f ? 64 : (u32)times;
        f32 difference = yabs(size * (f32)scale - em);
        // As near as another one, but with more pixels of its own: better.
        if (best && (difference > best_difference || (difference == best_difference && scale >= *out_scale))) continue;
        best = picture;
        best_difference = difference;
        *out_scale = scale;
    }
    return best;
}

// Sorted by codepoint. Every character below 1 gives the sign for missing ones.
static i32 data_glyph_find(const UI_FONT_DATA* data, i32 codepoint) {
    if (codepoint <= 0) return 0;
    u32 low = 1, high = data->glyph_count;
    while (low < high) {
        u32 middle = low + (high - low) / 2;
        i32 found = (i32)data->glyphs[middle].codepoint;
        if (found == codepoint) return (i32)middle;
        if (found < codepoint) low = middle + 1;
        else high = middle;
    }
    return -1;
}

static void data_glyph_measure(const UI_FONT* font, UI_GLYPH* glyph) {
    u32 scale;
    const UI_FONT_DATA_GLYPH* g = &picture_choose(&font->fonts->sources[glyph->source], font->em, &scale)->data->glyphs[glyph->index];
    glyph->x_advance = (f32)(g->x_advance * scale);
    glyph->x_offset = (f32)(g->x_offset * (i32)scale);
    glyph->y_offset = (f32)(g->y_offset * (i32)scale);
    glyph->width = (f32)(g->width * scale);
    glyph->height = (f32)(g->height * scale);
}

static b8 picture_texture_create(UI_FONTS* fonts, UI_FONT_PICTURE* picture) {
    if (picture->texture) return true;
    const UI_FONT_DATA* data = picture->data;
    if (fonts->config.data_texture_create) {
        picture->texture = fonts->config.data_texture_create(data);
        return picture->texture != 0;
    }
    const b8 is_alpha = fonts->config.alpha_textures;
    const u8* pixels = picture->pixels;
    u8* unpacked = 0;
    if (is_alpha && data->bits_per_pixel == 8) pixels = data->pixels;
    if (!pixels) {
        const u32 channels = is_alpha ? 1 : 4;
        unpacked = ui_memory_allocate(fonts->memory, (u64)data->width * data->height * channels);
        if (!unpacked) return false;
        for (u32 y = 0; y < data->height; ++y) {
            for (u32 x = 0; x < data->width; ++x) {
                u8* to = unpacked + ((u64)y * data->width + x) * channels;
                if (channels == 4) to[0] = to[1] = to[2] = 255;
                to[channels - 1] = ui_font_data_pixel(data, x, y);
            }
        }
        pixels = unpacked;
    }
    picture->texture = fonts->host->texture_create(data->width, data->height, pixels);
    if (is_alpha && unpacked) picture->pixels = unpacked;  // the program may still read them
    else ui_memory_free(fonts->memory, unpacked);
    return picture->texture != 0;
}

static b8 data_glyph_prepare(UI_FONT* font, UI_GLYPH* glyph) {
    u32 scale;
    UI_FONT_PICTURE* picture = picture_choose(&font->fonts->sources[glyph->source], font->em, &scale);
    if (!picture_texture_create(font->fonts, picture)) return false;
    const UI_FONT_DATA_GLYPH* g = &picture->data->glyphs[glyph->index];
    const f32 width = (f32)picture->data->width, height = (f32)picture->data->height;
    glyph->texture = picture->texture;
    glyph->mode = UI_VERTEX_MODE_GLYPH;
    glyph->quad_x = glyph->x_offset;
    glyph->quad_y = glyph->y_offset;
    glyph->quad_w = glyph->width;
    glyph->quad_h = glyph->height;
    glyph->u0 = (f32)g->x / width;
    glyph->v0 = (f32)g->y / height;
    glyph->u1 = (f32)(g->x + g->width) / width;
    glyph->v1 = (f32)(g->y + g->height) / height;
    return true;
}

static f32 data_kerning(UI_FONT* font, const UI_GLYPH* a, const UI_GLYPH* b) {
    u32 scale;
    const UI_FONT_DATA* data = picture_choose(&font->fonts->sources[a->source], font->em, &scale)->data;
    const u32 wanted = ((u32)a->index << 16) | (u32)b->index;
    u32 low = 0, high = data->kerning_count;
    while (low < high) {
        u32 middle = low + (high - low) / 2;
        const UI_FONT_DATA_KERNING* pair = &data->kernings[middle];
        u32 found = ((u32)pair->first << 16) | pair->second;
        if (found == wanted) return (f32)(pair->amount * (i32)scale);
        if (found < wanted) low = middle + 1;
        else high = middle;
    }
    return 0.0f;
}

// Once per character, and not for more than a few.
static void missing_report(UI_FONTS* fonts, i32 codepoint) {
    const u32 most = sizeof(fonts->missing) / sizeof(fonts->missing[0]);
    if (fonts->missing_count == most) return;
    for (u32 i = 0; i < fonts->missing_count; ++i) {
        if (fonts->missing[i] == codepoint) return;
    }
    fonts->missing[fonts->missing_count++] = codepoint;
    PRINT_WARNING("ui_font: the program's fonts don't have the character U+%04X.%s", (u32)codepoint, fonts->missing_count == most ? " More missing ones aren't reported." : "");
}

static void data_textures_destroy(UI_FONTS* fonts) {
    for (u32 i = 0; i < fonts->source_count; ++i) {
        for (u32 p = 0; p < fonts->sources[i].picture_count; ++p) {
            UI_FONT_PICTURE* picture = &fonts->sources[i].pictures[p];
            if (picture->texture) fonts->host->texture_destroy(picture->texture);
            picture->texture = 0;
        }
    }
}
//END Fonts inside the program

b8 ui_font_glyph_prepare(UI_FONT* font, const UI_GLYPH* found) {
    if (!font || !font->fonts || !found || found->width <= 0.0f) return false;
    if (found->prepared) return found->texture != 0;
    UI_GLYPH* glyph = (UI_GLYPH*)found;  // glyphs belong to their font; callers only read them
    glyph->prepared = true;
    return font->fonts->sources[glyph->source].file ? font->fonts->files->glyph_prepare(font, glyph) : data_glyph_prepare(font, glyph);
}

//START Sizes and glyphs
static UI_GLYPH* font_glyph_at(const UI_FONT* font, u32 number) {
    return &font->chunks[number / UI_FONT_GLYPHS_PER_CHUNK][number % UI_FONT_GLYPHS_PER_CHUNK];
}

static void font_destroy(UI_FONT* font) {
    UI_MEMORY* memory = font->fonts->memory;
    for (u32 i = 0; i < font->chunk_count; ++i) ui_memory_free(memory, font->chunks[i]);
    ui_memory_free(memory, font->chunks);
    ui_memory_free(memory, font->slots);
    ui_memory_free(memory, font);
}

// 0 when there is no memory for more.
static UI_GLYPH* font_glyph_add(UI_FONT* font, const UI_GLYPH* glyph) {
    UI_MEMORY* memory = font->fonts->memory;
    if ((font->glyph_count + 1) * 2 > font->slot_capacity) {
        u32 capacity = font->slot_capacity ? font->slot_capacity * 2 : power_of_two(font->fonts->config.glyph_capacity * 2);
        u32* slots = ui_memory_allocate(memory, sizeof(u32) * capacity);
        if (!slots) return 0;
        for (u32 i = 0; i < font->glyph_count; ++i) {
            u32 slot = hash_u64((u32)font_glyph_at(font, i)->codepoint) & (capacity - 1);
            while (slots[slot]) slot = (slot + 1) & (capacity - 1);
            slots[slot] = i + 1;
        }
        ui_memory_free(memory, font->slots);
        font->slots = slots;
        font->slot_capacity = capacity;
    }
    if (font->glyph_count == font->chunk_count * UI_FONT_GLYPHS_PER_CHUNK) {
        if (font->chunk_count == font->chunk_capacity) {
            u32 capacity = font->chunk_capacity ? font->chunk_capacity * 2 : 8;
            UI_GLYPH** chunks = ui_memory_allocate(memory, sizeof(UI_GLYPH*) * capacity);
            if (!chunks) return 0;
            if (font->chunk_count) ycopy_memory(chunks, font->chunks, sizeof(UI_GLYPH*) * font->chunk_count);
            ui_memory_free(memory, font->chunks);
            font->chunks = chunks;
            font->chunk_capacity = capacity;
        }
        UI_GLYPH* chunk = ui_memory_allocate(memory, sizeof(UI_GLYPH) * UI_FONT_GLYPHS_PER_CHUNK);
        if (!chunk) return 0;
        font->chunks[font->chunk_count++] = chunk;
    }
    u32 slot = hash_u64((u32)glyph->codepoint) & (font->slot_capacity - 1);
    while (font->slots[slot]) slot = (slot + 1) & (font->slot_capacity - 1);
    font->slots[slot] = ++font->glyph_count;
    UI_GLYPH* stored = font_glyph_at(font, font->glyph_count - 1);
    *stored = *glyph;
    return stored;
}

// Which file has a character: the family's own, the default family's, then the fallbacks'.
static i32 source_glyph_find(UI_FONTS* fonts, u16 index, f32 em, i32 codepoint) {
    const UI_FONT_SOURCE* source = &fonts->sources[index];
    if (source->file) return fonts->files->glyph_find(fonts, index, codepoint);
    u32 scale;
    return data_glyph_find(picture_choose(source, em, &scale)->data, codepoint);
}

// Which file has a character: the family's own, the default family's, then the fallbacks'.
static b8 glyph_locate(UI_FONTS* fonts, u32 family, f32 em, i32 codepoint, u16* out_source, i32* out_index) {
    u16 chain[2 + UI_FONT_MAX_FALLBACKS];
    u32 count = 0;
    chain[count++] = fonts->family_sources[family];
    if (family) chain[count++] = fonts->family_sources[0];
    // The unknown glyph isn't worth loading a fallback for.
    for (u32 i = 0; i < fonts->fallback_count && codepoint >= 0; ++i) chain[count++] = fonts->fallback_sources[i];
    for (u32 i = 0; i < count; ++i) {
        i32 index = source_glyph_find(fonts, chain[i], em, codepoint);
        if (index < 0) continue;
        *out_source = chain[i];
        *out_index = index;
        return true;
    }
    return false;
}

static const UI_GLYPH* glyph_create(UI_FONT* font, i32 codepoint) {
    UI_FONTS* fonts = font->fonts;
    UI_GLYPH glyph = {.codepoint = codepoint};
    if (!glyph_locate(fonts, font->family, font->em, codepoint, &glyph.source, &glyph.index)) {
        const u16 own = fonts->family_sources[font->family];
        // Shown as the unknown glyph: glyph 0 of an outline font, "?" in a bitmap font without one.
        if (codepoint != UI_FONT_UNKNOWN_CODEPOINT) {
            const UI_GLYPH* unknown = ui_font_glyph_find(font, UI_FONT_UNKNOWN_CODEPOINT);
            if (!unknown) return 0;
            if (!fonts->sources[own].file) {  // needs no memory, so it is also there when that is locked
                missing_report(fonts, codepoint);
                return unknown;
            }
            glyph = *unknown;
            glyph.codepoint = codepoint;
            return font_glyph_add(font, &glyph);
        }
        glyph.source = own;
        glyph.index = fonts->files->glyph_unknown(fonts, own);  // fonts inside the program always have one
    }
    if (fonts->sources[glyph.source].file) fonts->files->glyph_measure(font, &glyph);
    else data_glyph_measure(font, &glyph);
    return font_glyph_add(font, &glyph);
}

const UI_GLYPH* ui_font_glyph_find(UI_FONT* font, i32 codepoint) {
    if (!font) return 0;
    if (!font->fonts) {  // fixed glyphs: a short list
        const UI_GLYPH* unknown = 0;
        for (u32 i = 0; i < font->glyph_count; ++i) {
            if (font->glyphs[i].codepoint == codepoint) return &font->glyphs[i];
            if (font->glyphs[i].codepoint == UI_FONT_UNKNOWN_CODEPOINT) unknown = &font->glyphs[i];
        }
        return unknown;
    }
    if (codepoint < 0) codepoint = UI_FONT_UNKNOWN_CODEPOINT;
    if (font->slot_capacity) {
        u32 mask = font->slot_capacity - 1;
        for (u32 slot = hash_u64((u32)codepoint) & mask; font->slots[slot]; slot = (slot + 1) & mask) {
            const UI_GLYPH* glyph = font_glyph_at(font, font->slots[slot] - 1);
            if (glyph->codepoint == codepoint) return glyph;
        }
    }
    return glyph_create(font, codepoint);
}

f32 ui_font_kerning(UI_FONT* font, const UI_GLYPH* a, const UI_GLYPH* b) {
    if (!font || !font->fonts || !a || !b || a->source != b->source) return 0.0f;
    return font->fonts->sources[a->source].file ? font->fonts->files->kerning(font, a, b) : data_kerning(font, a, b);
}

UI_FONT* ui_fonts_get(UI_FONTS* fonts, u32 family, f32 font_size) {
    if (!fonts || !fonts->family_count) return 0;
    if (family >= fonts->family_count) family = 0;
    const u16 source_index = fonts->family_sources[family];
    const UI_FONT_SOURCE* source = &fonts->sources[source_index];
    const UI_FONT_DATA* data = 0;
    u32 scale = 1;
    f32 em_to_size = 1.0f, exact;
    if (source->file) {
        em_to_size = fonts->files->em_to_size(fonts, source_index);
        exact = font_size * em_to_size + 0.5f;
    } else {
        // Sizes that show the same picture share a font, and its memory.
        data = picture_choose(source, font_size, &scale)->data;
        exact = data->size * (f32)scale + 0.5f;
    }
    u16 size = exact < 1.0f ? 1 : exact > 2048.0f ? 2048 : (u16)exact;
    UI_FONT* nearest = 0;
    for (u32 i = 0; i < fonts->font_count; ++i) {
        UI_FONT* font = fonts->fonts[i];
        if (font->family != family) continue;
        if (font->size == size) return font;
        if (!nearest || abs((i32)font->size - size) < abs((i32)nearest->size - size)) nearest = font;
    }
    if (fonts->font_count == UI_FONT_MAX_SIZES) {
        fonts->full = true;  // starts over next frame, with only the sizes still in use
        return nearest;
    }

    UI_FONT* font = ui_memory_allocate(fonts->memory, sizeof(UI_FONT));
    if (!font) return nearest;
    font->fonts = fonts;
    font->family = family;
    font->size = size;
    if (data) {
        font->em = data->size * (f32)scale;
        font->line_height = data->line_height * (f32)scale;
        font->baseline = data->baseline * (f32)scale;
    } else {
        fonts->files->size_measure(font, source_index, em_to_size);
    }
    const UI_GLYPH* space = ui_font_glyph_find(font, ' ');
    font->tab_x_advance = space ? space->x_advance * 4.0f : font->em;
    if (data) ui_font_glyph_find(font, UI_FONT_UNKNOWN_CODEPOINT);  // now, so that it is there when the memory is locked
    fonts->fonts[fonts->font_count++] = font;
    return font;
}
//END Sizes and glyphs

//START Frames
void ui_fonts_frame_begin(UI_FONTS* fonts) {
    if (!fonts || !fonts->full) return;
    if (!ui_memory_is_locked(fonts->memory)) {
        for (u32 i = 0; i < fonts->font_count; ++i) font_destroy(fonts->fonts[i]);
        fonts->font_count = 0;
        if (fonts->files) fonts->files->atlas_clear(fonts);
        fonts->atlas_clear_count++;
        fonts->full = false;
        return;
    }
    // Starting over would need memory: what is there stays, and what had no room isn't shown.
    fonts->full = false;
    if (!fonts->warned_locked) PRINT_ERROR("ui_font: the glyph atlas is full and its memory is locked, so some characters aren't shown.");
    fonts->warned_locked = true;
}

void ui_fonts_upload(UI_FONTS* fonts) {
    if (fonts && fonts->files) fonts->files->upload(fonts);
}

b8 ui_fonts_frame_end(UI_FONTS* fonts) {
    if (!fonts) return false;
    ui_fonts_upload(fonts);
    if (fonts->full && ui_memory_is_locked(fonts->memory)) return false;
    if (fonts->full && !fonts->warned_full) {
        fonts->warned_full = true;
        PRINT_INFO("ui_font: the glyph atlas is full; it starts over with the glyphs in use.");
    }
    return fonts->full;
}

void ui_fonts_gpu_release(UI_FONTS* fonts) {
    if (!fonts) return;
    data_textures_destroy(fonts);
    if (fonts->files) fonts->files->gpu_release(fonts);
    for (u32 i = 0; i < fonts->font_count; ++i) {
        for (u32 g = 0; g < fonts->fonts[i]->glyph_count; ++g) {
            UI_GLYPH* glyph = font_glyph_at(fonts->fonts[i], g);
            glyph->prepared = false;
            glyph->texture = 0;
        }
    }
}

const u8* ui_fonts_texture_pixels(const UI_FONTS* fonts, UI_TEXTURE texture, u32* out_size, u32* out_channels) {
    for (u32 i = 0; fonts && texture && i < fonts->page_count; ++i) {
        const UI_FONT_ATLAS_PAGE* page = fonts->pages[i];
        if (page->texture != texture) continue;
        *out_size = fonts->config.page_size;
        *out_channels = page->channels;
        return page->pixels;
    }
    return 0;
}

b8 ui_fonts_gpu_rebuild(UI_FONTS* fonts) {
    return !fonts || !fonts->files || fonts->files->gpu_rebuild(fonts);
}

void ui_fonts_destroy(UI_FONTS* fonts) {
    if (!fonts) return;
    UI_MEMORY* memory = fonts->memory;
    for (u32 i = 0; i < fonts->font_count; ++i) font_destroy(fonts->fonts[i]);
    data_textures_destroy(fonts);
    if (fonts->files) fonts->files->destroy(fonts);
    for (u32 i = 0; i < fonts->source_count; ++i) {
        for (u32 p = 0; p < fonts->sources[i].picture_count; ++p) ui_memory_free(memory, fonts->sources[i].pictures[p].pixels);
        ui_memory_free(memory, fonts->sources[i].pictures);
        ui_memory_free(memory, fonts->sources[i].web_family);
    }
    ui_memory_free(memory, fonts);
}

UI_FONTS_STATS ui_fonts_stats_get(const UI_FONTS* fonts) {
    UI_FONTS_STATS stats = {0};
    if (!fonts) return stats;
    stats.page_count = fonts->page_count;
    stats.glyph_image_count = fonts->image_count;
    stats.atlas_clear_count = fonts->atlas_clear_count;
    stats.font_count = fonts->font_count;
    for (u32 i = 0; i < fonts->source_count; ++i) stats.loaded_source_count += fonts->sources[i].is_loaded ? 1 : 0;
    return stats;
}
//END Frames
