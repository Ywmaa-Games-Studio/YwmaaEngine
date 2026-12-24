#include "ui_font.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "math/ymath.h"

#include <stdlib.h>

// userdata is the UI_MEMORY of the fonts. Without one it is plain malloc, which doesn't clear the memory.
#define STBTT_malloc(size, memory) ((memory) ? ui_memory_allocate(memory, size) : malloc(size))
#define STBTT_free(block, memory) ((memory) ? ui_memory_free(memory, block) : free(block))
#define STBTT_HHEAP_COUNT(size) 64  // edges that cross a row of pixels; it takes more if they aren't enough
#define STBTT_STATIC  // the engine has its own copy, and on web both are in one program
#define STB_TRUETYPE_IMPLEMENTATION
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include "vendor/stb_truetype.h"
#pragma clang diagnostic pop

#define MAX_SOURCES (UI_FONT_MAX_FAMILIES + UI_FONT_MAX_FALLBACKS)
#define GLYPH_GAP 1

// Distance fields: made at this em size, covering this many pixels on both sides of the outline.
#define SDF_EM 64.0f
#define SDF_RANGE 8
#define SDF_EDGE 128
#define SDF_DETAIL 4  // made from a picture this many times bigger

//START Types
typedef struct BITMAP_CHARACTER {
    i32 codepoint;
    u16 x, y, width, height;
    i16 x_offset, y_offset, x_advance;
    u8 page;
} BITMAP_CHARACTER;

typedef struct BITMAP_KERNING {
    i32 first, second;
    i16 amount;
} BITMAP_KERNING;

typedef struct BITMAP_FONT {
    i32 size, line_height, baseline;
    u8* pages[UI_FONT_MAX_BITMAP_PAGES];  // RGBA
    u32 page_width[UI_FONT_MAX_BITMAP_PAGES], page_height[UI_FONT_MAX_BITMAP_PAGES];
    b8 page_opaque[UI_FONT_MAX_BITMAP_PAGES];  // white on black instead of an alpha channel
    BITMAP_CHARACTER* characters;  // by codepoint
    u32 character_count;
    BITMAP_KERNING* kernings;
    u32 kerning_count;
} BITMAP_FONT;

// A font file, loaded when first needed.
typedef struct SOURCE {
    char* name;
    char* web_family;
    E_UI_FONT_KIND kind;
    u32 face_index;
    b8 keeps_colors;
    b8 tried, ok;
    void* file;
    stbtt_fontinfo info;
    BITMAP_FONT bitmap;
} SOURCE;

typedef struct SHELF {
    u16 y, height, x;
} SHELF;

typedef struct ATLAS_PAGE {
    u8* pixels;    // channels per pixel
    u32 channels;  // 1: coverage or distance, sent as white with this alpha; 4: colours
    UI_TEXTURE texture;
    b8 dirty;
    SHELF shelves[UI_FONT_MAX_SHELVES];
    u32 shelf_count;
} ATLAS_PAGE;

// A glyph's picture in the atlas, shared by all fonts that can use it.
typedef struct GLYPH_IMAGE {
    u64 key;  // image_key; 0 is empty
    u8 page;
    u16 x, y, width, height;
    i16 x_offset, y_offset;  // from the pen, in the picture's pixels
} GLYPH_IMAGE;

typedef struct KERNING_ENTRY {
    u64 key;  // 0 is empty
    f32 em_amount;  // in ems, or pixels of a bitmap font
} KERNING_ENTRY;

typedef struct UI_FONTS {
    const UI_HOST_API* host;
    UI_FONTS_CONFIG config;  // with the defaults filled in
    UI_MEMORY* memory;
    SOURCE sources[MAX_SOURCES];
    u32 source_count;
    u16 family_sources[UI_FONT_MAX_FAMILIES];
    u32 family_count;
    u16 fallback_sources[UI_FONT_MAX_FALLBACKS];
    u32 fallback_count;

    UI_FONT* fonts[UI_FONT_MAX_SIZES];
    u32 font_count;

    ATLAS_PAGE* pages[UI_FONT_MAX_PAGES];
    u32 page_count;
    GLYPH_IMAGE* images;  // open addressing
    u32 image_count, image_capacity;
    KERNING_ENTRY* kernings;
    b8 full;          // something had no room: start over next frame
    b8 warned_full;
    b8 warned_locked;
} UI_FONTS;
//END Types

//START Small helpers
static u32 hash_u64(u64 x) {
    x ^= x >> 33;
    x *= 0xFF51AFD7ED558CCDull;
    x ^= x >> 33;
    x *= 0xC4CEB9FE1A85EC53ull;
    return (u32)(x ^ (x >> 33));
}

static u32 power_of_two(u32 at_least) {
    u32 value = 1;
    while (value < at_least && value < 0x80000000u) value <<= 1;
    return value;
}

static char* text_copy(UI_MEMORY* memory, const char* text) {
    if (!text) return 0;
    u64 length = string_length(text);
    char* copy = ui_memory_allocate(memory, length + 1);
    if (!copy) return 0;
    ycopy_memory(copy, text, length);
    copy[length] = 0;
    return copy;
}

static f32 floor_f(f32 v) {
    f32 t = (f32)(i32)v;
    return t > v ? t - 1.0f : t;
}

static f32 round_f(f32 v) { return floor_f(v + 0.5f); }
//END Small helpers

//START Bitmap fonts: the text form of BMFont's .fnt
// The number after " key=" in a line, or fallback.
static i32 line_number(const char* line, const char* end, const char* key, i32 fallback) {
    u32 key_length = (u32)string_length(key);
    for (const char* c = line; c + key_length + 1 < end; ++c) {
        if (c[key_length] != '=' || (c > line && c[-1] != ' ' && c[-1] != '\t')) continue;
        b8 same = true;
        for (u32 i = 0; i < key_length && same; ++i) same = c[i] == key[i];
        if (!same) continue;
        c += key_length + 1;
        b8 negative = c < end && *c == '-';
        if (negative) c++;
        i32 value = 0;
        for (; c < end && *c >= '0' && *c <= '9'; ++c) value = value * 10 + (*c - '0');
        return negative ? -value : value;
    }
    return fallback;
}

static b8 line_starts(const char* line, const char* end, const char* word) {
    u32 length = (u32)string_length(word);
    if ((u64)(end - line) < length) return false;
    for (u32 i = 0; i < length; ++i) {
        if (line[i] != word[i]) return false;
    }
    return line + length == end || line[length] == ' ';
}

static void bitmap_page_load(UI_FONTS* fonts, BITMAP_FONT* bitmap, const char* line, const char* end) {
    i32 id = line_number(line, end, "id", 0);
    const char* name = 0;
    for (const char* c = line; c + 6 < end && !name; ++c) {
        if (c[0] == 'f' && c[1] == 'i' && c[2] == 'l' && c[3] == 'e' && c[4] == '=' && c[5] == '"') name = c + 6;
    }
    if (id < 0 || id >= UI_FONT_MAX_BITMAP_PAGES || !name || !fonts->host->image_load) return;
    char file[256];
    u32 length = 0;
    while (name + length < end && name[length] != '"' && length + 1 < sizeof(file)) {
        file[length] = name[length];
        length++;
    }
    file[length] = 0;
    u32 width = 0, height = 0;
    u8* pixels = fonts->host->image_load(file, &width, &height);
    if (!pixels) return;
    bitmap->pages[id] = pixels;
    bitmap->page_width[id] = width;
    bitmap->page_height[id] = height;
    b8 opaque = true;
    for (u32 i = 0; i < width * height && opaque; ++i) opaque = pixels[i * 4 + 3] == 255;
    bitmap->page_opaque[id] = opaque;
}

static b8 bitmap_parse(UI_FONTS* fonts, SOURCE* source, const char* text, u64 size) {
    BITMAP_FONT* bitmap = &source->bitmap;
    const char* stop = text + size;
    u32 characters = 0, kernings = 0;
    for (u32 pass = 0; pass < 2; ++pass) {
        for (const char* line = text; line < stop;) {
            const char* end = line;
            while (end < stop && *end != '\n' && *end != '\r') end++;
            if (line_starts(line, end, "char")) {
                if (pass == 0) characters++;
                else {
                    BITMAP_CHARACTER c = {
                        .codepoint = line_number(line, end, "id", 0),
                        .x = (u16)line_number(line, end, "x", 0), .y = (u16)line_number(line, end, "y", 0),
                        .width = (u16)line_number(line, end, "width", 0), .height = (u16)line_number(line, end, "height", 0),
                        .x_offset = (i16)line_number(line, end, "xoffset", 0), .y_offset = (i16)line_number(line, end, "yoffset", 0),
                        .x_advance = (i16)line_number(line, end, "xadvance", 0), .page = (u8)line_number(line, end, "page", 0)};
                    u32 p = c.page;
                    // Damaged files must not read outside their images.
                    if (p >= UI_FONT_MAX_BITMAP_PAGES || !bitmap->pages[p] || (u32)c.x + c.width > bitmap->page_width[p] || (u32)c.y + c.height > bitmap->page_height[p]) c.width = c.height = 0;
                    u32 i = bitmap->character_count++;
                    for (; i > 0 && bitmap->characters[i - 1].codepoint > c.codepoint; --i) bitmap->characters[i] = bitmap->characters[i - 1];
                    bitmap->characters[i] = c;
                }
            } else if (line_starts(line, end, "kerning")) {
                if (pass == 0) kernings++;
                else {
                    bitmap->kernings[bitmap->kerning_count++] = (BITMAP_KERNING){
                        line_number(line, end, "first", 0), line_number(line, end, "second", 0), (i16)line_number(line, end, "amount", 0)};
                }
            } else if (pass == 0 && line_starts(line, end, "info")) {
                i32 font_size = line_number(line, end, "size", 0);
                bitmap->size = font_size < 0 ? -font_size : font_size;
            } else if (pass == 0 && line_starts(line, end, "common")) {
                bitmap->line_height = line_number(line, end, "lineHeight", 0);
                bitmap->baseline = line_number(line, end, "base", 0);
            } else if (pass == 0 && line_starts(line, end, "page")) {
                bitmap_page_load(fonts, bitmap, line, end);
            }
            line = end + 1;
        }
        if (pass == 0) {
            if (!characters || !bitmap->pages[0]) return false;
            bitmap->characters = ui_memory_allocate(fonts->memory, sizeof(BITMAP_CHARACTER) * characters);
            if (kernings) bitmap->kernings = ui_memory_allocate(fonts->memory, sizeof(BITMAP_KERNING) * kernings);
            if (!bitmap->characters || (kernings && !bitmap->kernings)) return false;
        }
    }
    if (bitmap->line_height <= 0) bitmap->line_height = bitmap->size;
    if (bitmap->size <= 0) bitmap->size = bitmap->line_height;
    return bitmap->size > 0;
}

// The character's place in the list, or -1.
static i32 bitmap_find(const BITMAP_FONT* bitmap, i32 codepoint) {
    u32 low = 0, high = bitmap->character_count;
    while (low < high) {
        u32 mid = low + (high - low) / 2;
        if (bitmap->characters[mid].codepoint == codepoint) return (i32)mid;
        if (bitmap->characters[mid].codepoint < codepoint) low = mid + 1;
        else high = mid;
    }
    return -1;
}

// Pixel fonts are only scaled in whole steps, so every pixel stays a square.
static i32 bitmap_scale(const BITMAP_FONT* bitmap, f32 em) {
    i32 scale = (i32)(em / (f32)bitmap->size + 0.5f);
    return scale < 1 ? 1 : scale;
}
//END Bitmap fonts

//START Sources
static b8 source_load(UI_FONTS* fonts, SOURCE* source) {
    if (source->tried) return source->ok;
    source->tried = true;
    const UI_HOST_API* host = fonts->host;
    u64 size = 0;
    if (source->kind == UI_FONT_KIND_BITMAP) {
        char* text = host->file_load ? host->file_load(source->name, &size) : 0;
        source->ok = text && bitmap_parse(fonts, source, text, size);
        if (text) host->free(text);
    } else {
        source->file = host->font_file_load ? host->font_file_load(source->name, &size) : 0;
        source->info.userdata = fonts->memory;
        i32 offset = source->file ? stbtt_GetFontOffsetForIndex(source->file, (i32)source->face_index) : -1;
        source->ok = offset >= 0 && stbtt_InitFont(&source->info, source->file, offset);
    }
    if (!source->ok) PRINT_ERROR("ui_font: '%s' could not be loaded, or is not a font this UI can read.", source->name);
    return source->ok;
}

// False if there is no memory for its name.
static b8 source_add(UI_FONTS* fonts, const UI_FONT_CONFIG* config, u16* out_source) {
    if (fonts->source_count == MAX_SOURCES) return false;
    SOURCE* source = &fonts->sources[fonts->source_count];
    source->name = text_copy(fonts->memory, config->name);
    if (!source->name) return false;
    source->web_family = text_copy(fonts->memory, config->web_family);
    source->kind = config->kind;
    source->face_index = config->face_index;
    source->keeps_colors = config->keeps_colors;
    *out_source = (u16)fonts->source_count++;
    return true;
}

static i32 source_glyph_find(UI_FONTS* fonts, u16 index, i32 codepoint) {
    SOURCE* source = &fonts->sources[index];
    if (!source_load(fonts, source)) return -1;
    if (source->kind == UI_FONT_KIND_BITMAP) return bitmap_find(&source->bitmap, codepoint);
    i32 glyph = codepoint < 0 ? 0 : stbtt_FindGlyphIndex(&source->info, codepoint);
    return glyph ? glyph : -1;
}

UI_FONTS* ui_fonts_create(const UI_HOST_API* host, const UI_FONTS_CONFIG* config) {
    if (!host || !host->texture_create) return 0;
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
    fonts->kernings = ui_memory_allocate(memory, sizeof(KERNING_ENTRY) * own->kerning_capacity);
    if (fonts->kernings) return fonts;
    ui_memory_free(memory, fonts);
    return 0;
}

u32 ui_fonts_family_add(UI_FONTS* fonts, const UI_FONT_CONFIG* config) {
    if (!fonts || !config || !config->name || fonts->family_count == UI_FONT_MAX_FAMILIES) return INVALID_ID;
    u16 source;
    if (!source_add(fonts, config, &source) || !source_load(fonts, &fonts->sources[source])) return INVALID_ID;
    fonts->family_sources[fonts->family_count] = source;
    return fonts->family_count++;
}

b8 ui_fonts_fallback_add(UI_FONTS* fonts, const UI_FONT_CONFIG* config) {
    if (!fonts || !config || !config->name || fonts->fallback_count == UI_FONT_MAX_FALLBACKS) return false;
    if (!source_add(fonts, config, &fonts->fallback_sources[fonts->fallback_count])) return false;
    fonts->fallback_count++;
    return true;
}

const char* ui_fonts_web_family(const UI_FONTS* fonts, u32 family) {
    return fonts && family < fonts->family_count ? fonts->sources[fonts->family_sources[family]].web_family : 0;
}
//END Sources

//START Atlas
static ATLAS_PAGE* page_add(UI_FONTS* fonts, u32 channels) {
    if (fonts->page_count == fonts->config.max_pages) return 0;
    ATLAS_PAGE* page = ui_memory_allocate(fonts->memory, sizeof(ATLAS_PAGE));
    if (!page) return 0;
    page->channels = channels;
    page->pixels = ui_memory_allocate(fonts->memory, (u64)fonts->config.page_size * fonts->config.page_size * channels);
    if (!page->pixels) {
        ui_memory_free(fonts->memory, page);
        return 0;
    }
    fonts->pages[fonts->page_count++] = page;
    return page;
}

static b8 shelf_place(ATLAS_PAGE* page, u32 page_size, u32 width, u32 height, u16* out_x, u16* out_y) {
    SHELF* best = 0;
    for (u32 i = 0; i < page->shelf_count; ++i) {
        SHELF* shelf = &page->shelves[i];
        if (shelf->height < height || shelf->x + width > page_size) continue;
        if (!best || shelf->height < best->height) best = shelf;
    }
    // Low glyphs don't waste a high shelf while the page has room for a new one.
    u32 next_y = page->shelf_count ? page->shelves[page->shelf_count - 1].y + page->shelves[page->shelf_count - 1].height : 0;
    b8 can_open = page->shelf_count < UI_FONT_MAX_SHELVES && next_y + height <= page_size;
    if (can_open && (!best || best->height > height + height / 4 + 2)) {
        best = &page->shelves[page->shelf_count++];
        *best = (SHELF){(u16)next_y, (u16)height, 0};
    }
    if (!best) return false;
    *out_x = best->x;
    *out_y = best->y;
    best->x = (u16)(best->x + width);
    return true;
}

// Room for a picture. Returns the page's number, or -1.
static i32 atlas_place(UI_FONTS* fonts, u32 channels, u32 width, u32 height, u16* out_x, u16* out_y) {
    width += GLYPH_GAP;
    height += GLYPH_GAP;
    u32 page_size = fonts->config.page_size;
    if (width > page_size || height > page_size) return -1;
    for (u32 i = 0; i < fonts->page_count; ++i) {
        if (fonts->pages[i]->channels == channels && shelf_place(fonts->pages[i], page_size, width, height, out_x, out_y)) return (i32)i;
    }
    ATLAS_PAGE* page = page_add(fonts, channels);
    if (!page) {
        fonts->full = true;
        return -1;
    }
    return shelf_place(page, page_size, width, height, out_x, out_y) ? (i32)fonts->page_count - 1 : -1;
}

static u64 image_key(u16 source, i32 index, u32 raster) {
    return ((u64)(source + 1) << 48) | ((u64)(raster & 0xFFFF) << 32) | (u32)index;
}

static GLYPH_IMAGE* image_slot(GLYPH_IMAGE* images, u32 capacity, u64 key) {
    u32 slot = hash_u64(key) & (capacity - 1);
    while (images[slot].key && images[slot].key != key) slot = (slot + 1) & (capacity - 1);
    return &images[slot];
}

// 0 when there is no memory for a longer list.
static GLYPH_IMAGE* image_add(UI_FONTS* fonts, const GLYPH_IMAGE* image) {
    if ((fonts->image_count + 1) * 2 > fonts->image_capacity) {
        // Twice as many without a memory of its own: several sizes share it.
        u32 capacity = fonts->image_capacity ? fonts->image_capacity * 2 : power_of_two(fonts->config.glyph_capacity * 2) * (fonts->memory ? 1 : 2);
        GLYPH_IMAGE* images = ui_memory_allocate(fonts->memory, sizeof(GLYPH_IMAGE) * capacity);
        if (!images) return 0;
        for (u32 i = 0; i < fonts->image_capacity; ++i) {
            if (fonts->images[i].key) *image_slot(images, capacity, fonts->images[i].key) = fonts->images[i];
        }
        ui_memory_free(fonts->memory, fonts->images);
        fonts->images = images;
        fonts->image_capacity = capacity;
    }
    GLYPH_IMAGE* slot = image_slot(fonts->images, fonts->image_capacity, image->key);
    *slot = *image;
    fonts->image_count++;
    return slot;
}

static void page_write(ATLAS_PAGE* page, u32 page_size, u32 x, u32 y, u32 width, u32 height, const u8* pixels) {
    for (u32 row = 0; row < height; ++row) {
        ycopy_memory(page->pixels + ((y + row) * page_size + x) * page->channels, pixels + row * width * page->channels, width * page->channels);
    }
    page->dirty = true;
}

static u32 raster_of(const UI_FONT* font, const SOURCE* source) {
    if (source->kind == UI_FONT_KIND_BITMAP) return (u32)bitmap_scale(&source->bitmap, font->em);
    return font->distance_field ? 0 : font->size;
}

//START Distance fields
#define DISTANCE_FAR 1.0e20f

// Squared distances to the nearest cell of a row or column whose value is low (Felzenszwalb, Huttenlocher).
static void distance_transform(f32* values, u32 count, u32 stride, f32* row, f32* bounds, u32* places) {
    for (u32 i = 0; i < count; ++i) row[i] = values[i * stride];
    i32 k = 0;
    places[0] = 0;
    bounds[0] = -DISTANCE_FAR;
    bounds[1] = DISTANCE_FAR;
    for (u32 q = 1; q < count; ++q) {
        f32 s;
        do {
            f32 p = (f32)places[k];
            s = (row[q] - row[places[k]] + (f32)q * q - p * p) / (2.0f * ((f32)q - p));
        } while (s <= bounds[k] && --k >= 0);
        k++;
        places[k] = q;
        bounds[k] = s;
        bounds[k + 1] = DISTANCE_FAR;
    }
    k = 0;
    for (u32 q = 0; q < count; ++q) {
        while (bounds[k + 1] < (f32)q) k++;
        f32 distance = (f32)q - (f32)places[k];
        values[q * stride] = distance * distance + row[places[k]];
    }
}

static i32 floor_div(i32 a, i32 b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

// How far every pixel is from the glyph's outline. Made from a picture and not from the curves: that works
// for every kind of outline, also for those that overlap, which many Arabic letters have.
// 0 without a picture, or without memory.
static u8* distance_field_create(UI_MEMORY* memory, const stbtt_fontinfo* info, i32 index, GLYPH_IMAGE* image) {
    f32 scale = stbtt_ScaleForMappingEmToPixels(info, SDF_EM * SDF_DETAIL);
    i32 x0, y0, x1, y1;
    stbtt_GetGlyphBitmapBox(info, index, scale, scale, &x0, &y0, &x1, &y1);
    if (x1 <= x0 || y1 <= y0) return 0;
    i32 left = floor_div(x0, SDF_DETAIL) - SDF_RANGE, top = floor_div(y0, SDF_DETAIL) - SDF_RANGE;
    i32 right = floor_div(x1, SDF_DETAIL) + 1 + SDF_RANGE, bottom = floor_div(y1, SDF_DETAIL) + 1 + SDF_RANGE;
    u32 width = (u32)(right - left), height = (u32)(bottom - top);
    u32 w = width * SDF_DETAIL, h = height * SDF_DETAIL, longest = w > h ? w : h;
    image->width = (u16)width;
    image->height = (u16)height;
    image->x_offset = (i16)left;
    image->y_offset = (i16)top;

    u8* picture = ui_memory_allocate(memory, (u64)w * h);
    f32* outside = ui_memory_allocate(memory, (u64)sizeof(f32) * w * h);
    f32* inside = ui_memory_allocate(memory, (u64)sizeof(f32) * w * h);
    f32* row = ui_memory_allocate(memory, sizeof(f32) * longest);
    f32* bounds = ui_memory_allocate(memory, sizeof(f32) * (longest + 1));
    u32* places = ui_memory_allocate(memory, sizeof(u32) * longest);
    u8* field = ui_memory_allocate(memory, (u64)width * height);
    if (!picture || !outside || !inside || !row || !bounds || !places || !field) {
        ui_memory_free(memory, field);
        field = 0;
        goto done;
    }
    stbtt_MakeGlyphBitmap(info, picture + (u32)(y0 - top * SDF_DETAIL) * w + (u32)(x0 - left * SDF_DETAIL), x1 - x0, y1 - y0, (i32)w, scale, scale, index);

    // How much of an edge pixel is covered says where in it the outline is.
    for (u32 i = 0; i < w * h; ++i) {
        f32 covered = picture[i] / 255.0f;
        f32 out = 0.5f - covered, in = covered - 0.5f;
        outside[i] = picture[i] == 0 ? DISTANCE_FAR : out > 0.0f ? out * out : 0.0f;
        inside[i] = picture[i] == 255 ? DISTANCE_FAR : in > 0.0f ? in * in : 0.0f;
    }
    for (u32 x = 0; x < w; ++x) {
        distance_transform(outside + x, h, w, row, bounds, places);
        distance_transform(inside + x, h, w, row, bounds, places);
    }
    for (u32 y = 0; y < h; ++y) {
        distance_transform(outside + y * w, w, 1, row, bounds, places);
        distance_transform(inside + y * w, w, 1, row, bounds, places);
    }

    for (u32 y = 0; y < height; ++y) {
        for (u32 x = 0; x < width; ++x) {
            f32 sum = 0.0f;  // the middle of the pixel is between four of the big picture's
            for (u32 corner = 0; corner < 4; ++corner) {
                u32 at = (y * SDF_DETAIL + SDF_DETAIL / 2 - (corner >> 1)) * w + x * SDF_DETAIL + SDF_DETAIL / 2 - (corner & 1);
                sum += ysqrt(inside[at]) - ysqrt(outside[at]);
            }
            f32 value = SDF_EDGE + sum * 0.25f / SDF_DETAIL * ((f32)SDF_EDGE / SDF_RANGE) + 0.5f;
            field[y * width + x] = value <= 0.0f ? 0 : value >= 255.0f ? 255 : (u8)value;
        }
    }
done:
    ui_memory_free(memory, picture);
    ui_memory_free(memory, outside);
    ui_memory_free(memory, inside);
    ui_memory_free(memory, row);
    ui_memory_free(memory, bounds);
    ui_memory_free(memory, places);
    return field;
}
//END Distance fields

// Draws a glyph into the atlas. 0 when it doesn't fit or has no picture.
static GLYPH_IMAGE* image_create(UI_FONTS* fonts, const UI_FONT* font, const UI_GLYPH* glyph, u64 key) {
    SOURCE* source = &fonts->sources[glyph->source];
    GLYPH_IMAGE image = {.key = key};
    u8* pixels = 0;
    u32 channels = 1;
    const u32 refused = fonts->memory ? fonts->memory->refused_count : 0;
    if (source->kind == UI_FONT_KIND_BITMAP) {
        const BITMAP_FONT* bitmap = &source->bitmap;
        const BITMAP_CHARACTER* c = &bitmap->characters[glyph->index];
        u32 scale = raster_of(font, source);
        channels = source->keeps_colors ? 4 : 1;
        image.width = (u16)(c->width * scale);
        image.height = (u16)(c->height * scale);
        image.x_offset = (i16)(c->x_offset * (i32)scale);
        image.y_offset = (i16)((c->y_offset - bitmap->baseline) * (i32)scale);
        if (!image.width || !image.height) return 0;
        pixels = ui_memory_allocate(fonts->memory, (u64)image.width * image.height * channels);
        if (!pixels) return 0;
        for (u32 y = 0; y < image.height; ++y) {
            for (u32 x = 0; x < image.width; ++x) {
                const u8* from = bitmap->pages[c->page] + ((c->y + y / scale) * bitmap->page_width[c->page] + c->x + x / scale) * 4;
                u8* to = pixels + ((u64)y * image.width + x) * channels;
                if (channels == 4) ycopy_memory(to, from, 4);
                else to[0] = bitmap->page_opaque[c->page] ? from[0] : from[3];
            }
        }
    } else if (font->distance_field) {
        pixels = distance_field_create(fonts->memory, &source->info, glyph->index, &image);
        if (!pixels) return 0;
    } else {
        f32 scale = stbtt_ScaleForMappingEmToPixels(&source->info, font->em);
        i32 x0, y0, x1, y1;
        stbtt_GetGlyphBitmapBox(&source->info, glyph->index, scale, scale, &x0, &y0, &x1, &y1);
        if (x1 <= x0 || y1 <= y0) return 0;
        image.width = (u16)(x1 - x0);
        image.height = (u16)(y1 - y0);
        image.x_offset = (i16)x0;
        image.y_offset = (i16)y0;
        pixels = ui_memory_allocate(fonts->memory, (u64)image.width * image.height);
        if (!pixels) return 0;
        stbtt_MakeGlyphBitmap(&source->info, pixels, image.width, image.height, image.width, scale, scale, glyph->index);
    }

    // stb_truetype doesn't say when it had too little memory: the picture is just empty.
    b8 ok = !fonts->memory || fonts->memory->refused_count == refused;
    i32 page = ok && image.width && image.height ? atlas_place(fonts, channels, image.width, image.height, &image.x, &image.y) : -1;
    if (page >= 0) page_write(fonts->pages[page], fonts->config.page_size, image.x, image.y, image.width, image.height, pixels);
    ui_memory_free(fonts->memory, pixels);
    if (page < 0) return 0;
    image.page = (u8)page;
    return image_add(fonts, &image);
}

static b8 page_upload(UI_FONTS* fonts, ATLAS_PAGE* page) {
    const u8* rgba = page->pixels;
    u8* expanded = 0;
    const u32 size = fonts->config.page_size;
    if (page->channels == 1 && !fonts->config.alpha_textures) {
        expanded = ui_memory_allocate(fonts->memory, (u64)size * size * 4);
        if (!expanded) return false;
        for (u32 i = 0; i < size * size; ++i) {
            expanded[i * 4] = expanded[i * 4 + 1] = expanded[i * 4 + 2] = 255;
            expanded[i * 4 + 3] = page->pixels[i];
        }
        rgba = expanded;
    }
    if (page->texture) fonts->host->texture_update(page->texture, rgba);
    else page->texture = fonts->host->texture_create(size, size, rgba);
    ui_memory_free(fonts->memory, expanded);
    page->dirty = page->texture == 0;
    return page->texture != 0;
}

b8 ui_font_glyph_prepare(UI_FONT* font, const UI_GLYPH* found) {
    if (!font || !font->fonts || !found || found->width <= 0.0f) return false;
    if (found->prepared) return found->texture != 0;
    UI_GLYPH* glyph = (UI_GLYPH*)found;  // glyphs belong to their font; callers only read them
    UI_FONTS* fonts = font->fonts;
    const SOURCE* source = &fonts->sources[glyph->source];
    glyph->prepared = true;
    u64 key = image_key(glyph->source, glyph->index, raster_of(font, source));
    GLYPH_IMAGE* image = fonts->image_capacity ? image_slot(fonts->images, fonts->image_capacity, key) : 0;
    if (!image || !image->key) image = image_create(fonts, font, glyph, key);
    if (!image) return false;
    ATLAS_PAGE* page = fonts->pages[image->page];
    if (!page->texture && !page_upload(fonts, page)) return false;

    b8 is_sdf = source->kind == UI_FONT_KIND_OUTLINE && font->distance_field;
    f32 scale = is_sdf ? font->em / SDF_EM : 1.0f, page_size = (f32)fonts->config.page_size;
    glyph->texture = page->texture;
    glyph->mode = is_sdf ? UI_VERTEX_MODE_GLYPH_SDF : page->channels == 4 ? UI_VERTEX_MODE_IMAGE : UI_VERTEX_MODE_GLYPH;
    glyph->quad_x = image->x_offset * scale;
    glyph->quad_y = image->y_offset * scale;
    glyph->quad_w = image->width * scale;
    glyph->quad_h = image->height * scale;
    glyph->u0 = (f32)image->x / page_size;
    glyph->v0 = (f32)image->y / page_size;
    glyph->u1 = (f32)(image->x + image->width) / page_size;
    glyph->v1 = (f32)(image->y + image->height) / page_size;
    return true;
}
//END Atlas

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
static b8 glyph_locate(UI_FONTS* fonts, u32 family, i32 codepoint, u16* out_source, i32* out_index) {
    u16 chain[2 + UI_FONT_MAX_FALLBACKS];
    u32 count = 0;
    chain[count++] = fonts->family_sources[family];
    if (family) chain[count++] = fonts->family_sources[0];
    // The unknown glyph isn't worth loading a fallback for.
    for (u32 i = 0; i < fonts->fallback_count && codepoint >= 0; ++i) chain[count++] = fonts->fallback_sources[i];
    for (u32 i = 0; i < count; ++i) {
        i32 index = source_glyph_find(fonts, chain[i], codepoint);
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
    if (!glyph_locate(fonts, font->family, codepoint, &glyph.source, &glyph.index)) {
        // Shown as the unknown glyph: glyph 0 of an outline font, "?" in a bitmap font without one.
        if (codepoint != UI_FONT_UNKNOWN_CODEPOINT) {
            const UI_GLYPH* unknown = ui_font_glyph_find(font, UI_FONT_UNKNOWN_CODEPOINT);
            if (!unknown) return 0;
            glyph = *unknown;
            glyph.codepoint = codepoint;
            return font_glyph_add(font, &glyph);
        }
        glyph.source = fonts->family_sources[font->family];
        glyph.index = 0;
        if (fonts->sources[glyph.source].kind == UI_FONT_KIND_BITMAP) {
            glyph.index = bitmap_find(&fonts->sources[glyph.source].bitmap, '?');
            if (glyph.index < 0) glyph.index = 0;
        }
    }

    const SOURCE* source = &fonts->sources[glyph.source];
    if (source->kind == UI_FONT_KIND_BITMAP) {
        const BITMAP_CHARACTER* c = &source->bitmap.characters[glyph.index];
        f32 scale = (f32)bitmap_scale(&source->bitmap, font->em);
        glyph.x_advance = c->x_advance * scale;
        glyph.x_offset = c->x_offset * scale;
        glyph.y_offset = (f32)(c->y_offset - source->bitmap.baseline) * scale;
        glyph.width = c->width * scale;
        glyph.height = c->height * scale;
    } else {
        f32 scale = stbtt_ScaleForMappingEmToPixels(&source->info, font->em);
        i32 advance = 0, bearing = 0, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        stbtt_GetGlyphHMetrics(&source->info, glyph.index, &advance, &bearing);
        glyph.x_advance = advance * scale;
        // Whole pixels at the sizes where they show; large text keeps its exact spacing.
        if (!font->distance_field) glyph.x_advance = round_f(glyph.x_advance);
        if (stbtt_GetGlyphBox(&source->info, glyph.index, &x0, &y0, &x1, &y1) && x1 > x0 && y1 > y0) {
            if (font->distance_field) {
                glyph.x_offset = x0 * scale;
                glyph.y_offset = -y1 * scale;
                glyph.width = (x1 - x0) * scale;
                glyph.height = (y1 - y0) * scale;
            } else {
                stbtt_GetGlyphBitmapBox(&source->info, glyph.index, scale, scale, &x0, &y0, &x1, &y1);
                glyph.x_offset = (f32)x0;
                glyph.y_offset = (f32)y0;
                glyph.width = (f32)(x1 - x0);
                glyph.height = (f32)(y1 - y0);
            }
        }
    }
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
    UI_FONTS* fonts = font->fonts;
    u64 key = ((u64)(a->source + 1) << 48) | ((u64)(a->index & 0xFFFFFF) << 24) | (u64)(b->index & 0xFFFFFF);
    KERNING_ENTRY* entry = &fonts->kernings[hash_u64(key) & (fonts->config.kerning_capacity - 1)];
    const SOURCE* source = &fonts->sources[a->source];
    if (entry->key != key) {
        f32 amount = 0.0f;
        if (source->kind == UI_FONT_KIND_BITMAP) {
            const BITMAP_FONT* bitmap = &source->bitmap;
            i32 first = bitmap->characters[a->index].codepoint, second = bitmap->characters[b->index].codepoint;
            for (u32 i = 0; i < bitmap->kerning_count; ++i) {
                if (bitmap->kernings[i].first == first && bitmap->kernings[i].second == second) amount = bitmap->kernings[i].amount;
            }
        } else {
            amount = stbtt_GetGlyphKernAdvance(&source->info, a->index, b->index) * stbtt_ScaleForMappingEmToPixels(&source->info, 1.0f);
        }
        *entry = (KERNING_ENTRY){key, amount};
    }
    if (entry->em_amount == 0.0f) return 0.0f;
    if (source->kind == UI_FONT_KIND_BITMAP) return entry->em_amount * (f32)bitmap_scale(&source->bitmap, font->em);
    f32 pixels = entry->em_amount * font->em;
    return font->distance_field ? pixels : round_f(pixels);
}

// Whole pixels. What the line is higher or lower than the font is half above and half below it, as in CSS.
static void line_height_set(UI_FONT* font, f32 ascent, f32 descent) {
    font->line_height = round_f(font->em * UI_FONT_LINE_HEIGHT);
    font->baseline = round_f((font->line_height - ascent - descent) * 0.5f + ascent);
}

UI_FONT* ui_fonts_get(UI_FONTS* fonts, u32 family, f32 font_size) {
    if (!fonts || !fonts->family_count) return 0;
    if (family >= fonts->family_count) family = 0;
    SOURCE* source = &fonts->sources[fonts->family_sources[family]];
    b8 is_bitmap = source->kind == UI_FONT_KIND_BITMAP;
    f32 em_to_size = is_bitmap ? 1.0f : stbtt_ScaleForMappingEmToPixels(&source->info, 1.0f) / stbtt_ScaleForPixelHeight(&source->info, 1.0f);
    f32 exact = font_size * em_to_size + 0.5f;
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
    if (is_bitmap) {
        f32 scale = (f32)bitmap_scale(&source->bitmap, (f32)size);
        font->em = (f32)size;
        line_height_set(font, source->bitmap.baseline * scale, (source->bitmap.line_height - source->bitmap.baseline) * scale);
    } else {
        font->em = (f32)size / em_to_size;
        font->distance_field = font->em >= UI_FONT_SDF_SIZE;
        f32 scale = stbtt_ScaleForPixelHeight(&source->info, (f32)size);
        i32 ascent, descent, line_gap;
        stbtt_GetFontVMetrics(&source->info, &ascent, &descent, &line_gap);
        line_height_set(font, ascent * scale, -descent * scale);
    }
    const UI_GLYPH* space = ui_font_glyph_find(font, ' ');
    font->tab_x_advance = space ? space->x_advance * 4.0f : font->em;
    fonts->fonts[fonts->font_count++] = font;
    return font;
}
//END Sizes and glyphs

//START Frames
static void atlas_clear(UI_FONTS* fonts) {
    for (u32 i = 0; i < fonts->font_count; ++i) font_destroy(fonts->fonts[i]);
    fonts->font_count = 0;
    if (fonts->images) yzero_memory(fonts->images, sizeof(GLYPH_IMAGE) * fonts->image_capacity);
    fonts->image_count = 0;
    // The pages stay, so their textures can be used again.
    for (u32 i = 0; i < fonts->page_count; ++i) {
        ATLAS_PAGE* page = fonts->pages[i];
        page->shelf_count = 0;
        yzero_memory(page->pixels, (u64)fonts->config.page_size * fonts->config.page_size * page->channels);
    }
    fonts->full = false;
}

void ui_fonts_frame_begin(UI_FONTS* fonts) {
    if (!fonts || !fonts->full) return;
    if (!ui_memory_is_locked(fonts->memory)) {
        atlas_clear(fonts);
        return;
    }
    // Starting over would need memory: what is there stays, and what had no room isn't shown.
    fonts->full = false;
    if (!fonts->warned_locked) PRINT_ERROR("ui_font: the glyph atlas is full and its memory is locked, so some characters aren't shown.");
    fonts->warned_locked = true;
}

void ui_fonts_upload(UI_FONTS* fonts) {
    for (u32 i = 0; fonts && i < fonts->page_count; ++i) {
        if (fonts->pages[i]->dirty) page_upload(fonts, fonts->pages[i]);
    }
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
    for (u32 i = 0; fonts && i < fonts->page_count; ++i) {
        if (fonts->pages[i]->texture) fonts->host->texture_destroy(fonts->pages[i]->texture);
        fonts->pages[i]->texture = 0;
    }
    for (u32 i = 0; fonts && i < fonts->font_count; ++i) {
        for (u32 g = 0; g < fonts->fonts[i]->glyph_count; ++g) {
            UI_GLYPH* glyph = font_glyph_at(fonts->fonts[i], g);
            glyph->prepared = false;
            glyph->texture = 0;
        }
    }
}

b8 ui_fonts_gpu_rebuild(UI_FONTS* fonts) {
    b8 ok = true;
    for (u32 i = 0; fonts && i < fonts->page_count; ++i) {
        if (!fonts->pages[i]->texture) ok &= page_upload(fonts, fonts->pages[i]);
    }
    return ok;
}

void ui_fonts_destroy(UI_FONTS* fonts) {
    if (!fonts) return;
    UI_MEMORY* memory = fonts->memory;
    for (u32 i = 0; i < fonts->font_count; ++i) font_destroy(fonts->fonts[i]);
    for (u32 i = 0; i < fonts->page_count; ++i) {
        if (fonts->pages[i]->texture) fonts->host->texture_destroy(fonts->pages[i]->texture);
        ui_memory_free(memory, fonts->pages[i]->pixels);
        ui_memory_free(memory, fonts->pages[i]);
    }
    for (u32 i = 0; i < fonts->source_count; ++i) {
        SOURCE* source = &fonts->sources[i];
        ui_memory_free(memory, source->name);
        ui_memory_free(memory, source->web_family);
        if (source->file) fonts->host->font_file_free(source->file);
        for (u32 p = 0; p < UI_FONT_MAX_BITMAP_PAGES; ++p) {
            if (source->bitmap.pages[p]) fonts->host->free(source->bitmap.pages[p]);
        }
        ui_memory_free(memory, source->bitmap.characters);
        ui_memory_free(memory, source->bitmap.kernings);
    }
    ui_memory_free(memory, fonts->images);
    ui_memory_free(memory, fonts->kernings);
    ui_memory_free(memory, fonts);
}

UI_FONTS_STATS ui_fonts_stats_get(const UI_FONTS* fonts) {
    UI_FONTS_STATS stats = {0};
    if (!fonts) return stats;
    stats.page_count = fonts->page_count;
    stats.glyph_image_count = fonts->image_count;
    stats.font_count = fonts->font_count;
    for (u32 i = 0; i < fonts->source_count; ++i) stats.loaded_source_count += fonts->sources[i].ok ? 1 : 0;
    return stats;
}
//END Frames
