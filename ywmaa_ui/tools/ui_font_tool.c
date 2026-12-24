// Writes a font at one size as a C file, for programs without files (docs/UISystem.md, "Fonts inside the program"):
//
//     zig build ui-font -- assets/fonts/NotoSansArabic-Regular.ttf --size 18 --characters latin,arabic --name my_font -o my_font.c
//
// The UI itself draws and measures every character, and shapes the texts, so the font looks as it does from the file.

#include "ui_standalone.h"

#include "memory/linear_allocator.h"
#include "ui/ui_arabic.h"
#include "ui/ui_font.h"
#include "ui/ui_text_layout.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_ONLY_TGA
#define STBI_ONLY_BMP
#include "vendor/stb_image.h"
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "vendor/stb_truetype.h"
#pragma clang diagnostic pop

#define MAX_FONTS UI_FONT_MAX_FALLBACKS
#define MAX_CODEPOINT 0x110000
#define ATLAS_SIZE 1024
#define MAX_LICENSE 4096
#define ELLIPSIS 0x2026

static const char usage[] =
    "Writes a font at one size as a C file.\n\n"
    "  zig build ui-font -- <font.ttf|.otf|.ttc|.fnt> [more fonts] --size <pixels> --name <name> -o <file.c> ...\n\n"
    "  More fonts give the characters that the ones before them lack.\n"
    "  --size <pixels>       of the em square, like font_size in the UI. A .fnt has its own size.\n"
    "  --characters <list>   sets, characters and ranges, such as latin,arabic,U+20AC,U+30-39.\n"
    "                        Arabic letters come with all their joined forms. Sets:\n"
    "                          latin    U+20-7E\n"
    "                          latin1   latin and U+A0-FF, for Western Europe\n"
    "                          arabic   letters, vowel signs, digits and punctuation\n"
    "  --text <file>         the characters of this UTF-8 text, only in the forms it needs. Can be repeated.\n"
    "  --bits <1|2|4|8>      per pixel. Default: 4\n"
    "  --name <name>         of the UI_FONT_DATA in the C file\n"
    "  --license <text>      for fonts that don't name one, such as .fnt\n"
    "  --face <number>       which font of a .ttc. Default: 0\n";

static void fail(const char* message, const char* what) {
    fprintf(stderr, "ui-font: %s%s%s\n", message, what ? ": " : "", what ? what : "");
    exit(1);
}

static void* need(void* memory) {
    if (!memory) fail("out of memory", 0);
    return memory;
}

//START Services for the UI
static void* file_read(const char* path, u64* out_size) {
    FILE* file = fopen(path, "rb");
    if (!file) return 0;
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    rewind(file);
    char* data = size >= 0 ? need(calloc(1, (size_t)size + 1)) : 0;
    b8 ok = data && fread(data, 1, (size_t)size, file) == (size_t)size;
    fclose(file);
    if (!ok) {
        free(data);
        return 0;
    }
    *out_size = (u64)size;
    return data;
}

static const char* fnt_path;  // images are next to it

static u8* image_read(const char* name, u32* out_width, u32* out_height) {
    char path[1024];
    const char* slash = fnt_path ? strrchr(fnt_path, '/') : 0;
    snprintf(path, sizeof(path), "%.*s%s", slash ? (int)(slash - fnt_path + 1) : 0, slash ? fnt_path : "", name);
    int width = 0, height = 0, channels = 0;
    u8* pixels = stbi_load(path, &width, &height, &channels, 4);
    if (!pixels) fail("can't read the image of the font", path);
    *out_width = (u32)width;
    *out_height = (u32)height;
    return pixels;
}

static void* fnt_read(const char* path, u64* out_size) {
    fnt_path = path;
    return file_read(path, out_size);
}

// One byte per pixel, which stay where they are: UI_FONTS_CONFIG.alpha_textures.
static UI_TEXTURE texture_create(u32 width, u32 height, const u8* pixels) {
    (void)width;
    (void)height;
    return (UI_TEXTURE)(uintptr_t)pixels;
}
static void texture_update(UI_TEXTURE texture, const u8* pixels) {
    (void)texture;
    (void)pixels;
}
static void texture_destroy(UI_TEXTURE texture) { (void)texture; }

static const UI_HOST_API host = {
    .free = free, .texture_create = texture_create, .texture_update = texture_update, .texture_destroy = texture_destroy,
    .font_file_load = file_read, .font_file_free = free, .file_load = fnt_read, .image_load = image_read};
//END Services for the UI

//START Characters
#define WANTED 1       // it is no surprise when the font lacks it, such as one of a set
#define WANTED_FIRMLY 2  // named by itself, or in a text
static u8* wanted;     // per codepoint

static void want(i32 codepoint, u8 how) {
    if (codepoint > 0 && codepoint < MAX_CODEPOINT && wanted[codepoint] < how) wanted[codepoint] = how;
}

// The UI never asks for most Arabic letters themselves, only for their forms.
static void want_letter(i32 codepoint, u8 how) {
    b8 has_form = false;
    if (is_character_in_arabic_codepoint_range((u32)codepoint)) {
        const all_forms* forms = &G_ARABIC_PRESENTATION_FORMS[codepoint - ARABIC_RANGE_START];
        for (u32 i = 0; i < 4; ++i) {
            if ((*forms)[0][i] <= 0) continue;
            want((*forms)[0][i], how);
            has_form = true;
        }
    }
    if (!has_form) want(codepoint, how);
}

static void want_range(i32 first, i32 last, u8 how) {
    for (i32 c = first; c <= last; ++c) want_letter(c, how);
}

static i32 codepoint_parse(const char** text) {
    const char* c = *text;
    if ((c[0] == 'U' || c[0] == 'u') && c[1] == '+') c += 2;
    char* end = 0;
    long value = isxdigit((unsigned char)*c) ? strtol(c, &end, 16) : 0;
    if (value <= 0 || value >= MAX_CODEPOINT) fail("not a character, a range or a set (latin, latin1, arabic)", *text);
    *text = end;
    return (i32)value;
}

static void characters_parse(const char* list) {
    static const struct {
        const char* name;
        i32 ranges[8][2];
    } sets[] = {
        {"latin", {{0x20, 0x7E}}},
        {"latin1", {{0x20, 0x7E}, {0xA0, 0xFF}}},
        // Letters; comma, semicolon, question mark; vowel signs; digits; percent, decimal and thousands separators; superscript alef
        {"arabic", {{0x621, 0x64A}, {0x60C, 0x60C}, {0x61B, 0x61B}, {0x61F, 0x61F}, {0x64B, 0x652}, {0x660, 0x669}, {0x66A, 0x66C}, {0x670, 0x670}}}};
    for (const char* c = list; *c;) {
        size_t length = strcspn(c, ",");
        b8 is_set = false;
        for (u32 s = 0; s < sizeof(sets) / sizeof(sets[0]); ++s) {
            if (strlen(sets[s].name) != length || strncmp(sets[s].name, c, length)) continue;
            for (u32 r = 0; r < 8 && sets[s].ranges[r][0]; ++r) want_range(sets[s].ranges[r][0], sets[s].ranges[r][1], WANTED);
            is_set = true;
        }
        if (is_set) c += length;
        else {
            i32 first = codepoint_parse(&c), last = first;
            if (*c == '-') {
                c++;
                last = codepoint_parse(&c);
            }
            if (last < first || (*c && *c != ',')) fail("can't read this in --characters", c);
            want_range(first, last, first == last ? WANTED_FIRMLY : WANTED);
        }
        if (*c == ',') c++;
    }
}

// Lam and alef are drawn as one character, if both can come.
static void ligatures_want(void) {
    static const i32 alefs[] = {0x622, 0x623, 0x625, 0x627};
    if (!wanted[0xFEDF]) return;  // lam at the start of a word: only there if the letter was asked for, or already joined
    for (u32 i = 0; i < 4; ++i) {
        const all_forms* forms = &G_ARABIC_PRESENTATION_FORMS[alefs[i] - ARABIC_RANGE_START];
        if (!wanted[(*forms)[0][ARABIC_UNICODE_LETTER_FORM_ISOLATED]] || !wanted[(*forms)[0][ARABIC_UNICODE_LETTER_FORM_END]]) continue;
        want((*forms)[1][2], WANTED);
        want((*forms)[1][3], WANTED);
    }
}

static void text_want(UI_FONT* font, const char* path) {
    u64 size = 0;
    char* text = file_read(path, &size);
    if (!text) fail("can't read the text", path);
    LINEAR_ALLOCATOR arena;
    linear_allocator_create(ui_text_layout_scratch_size((u32)size) + 1024, 0, &arena);
    UI_TEXT_LAYOUT layout;
    const u32 start = size >= 3 && !memcmp(text, "\xEF\xBB\xBF", 3) ? 3 : 0;  // a byte order mark isn't text
    if (!ui_text_layout_compute(font, text + start, (u32)size - start, 0.0f, &arena, &layout)) fail("can't lay out the text", path);
    for (u32 i = 0; i < layout.glyph_count; ++i) {
        i32 c = layout.glyphs[i].codepoint;
        if (c < 0) fail("this text isn't UTF-8", path);
        if (c >= ' ') want(c, WANTED_FIRMLY);
    }
    linear_allocator_destroy(&arena);
    free(text);
}
//END Characters

//START License
static char license[MAX_LICENSE];

static void license_add(const char* text, u32 length) {
    size_t used = strlen(license);
    if (used + length + 2 > sizeof(license)) fail("the license is too long; name it in short with --license", 0);
    if (used) license[used++] = '\n';
    memcpy(license + used, text, length);
    license[used + length] = 0;
}

// Copyright and license from the font's names. False if it has none.
static b8 license_from_file(const char* path, u32 face) {
    static const int names[] = {0, 13, 14};  // copyright, license, its address
    u64 size = 0;
    u8* file = file_read(path, &size);
    stbtt_fontinfo info;
    if (!file || !stbtt_InitFont(&info, file, stbtt_GetFontOffsetForIndex(file, (int)face))) fail("can't read the font", path);
    b8 has_license = false;
    for (u32 i = 0; i < 3; ++i) {
        int length = 0;
        const char* name = stbtt_GetFontNameString(&info, &length, STBTT_PLATFORM_ID_MICROSOFT, STBTT_MS_EID_UNICODE_BMP, STBTT_MS_LANG_ENGLISH, names[i]);
        char text[MAX_LICENSE];
        u32 count = 0;
        for (int c = 0; name && c + 1 < length && count + 4 < sizeof(text); c += 2) {
            u32 unit = ((u32)(u8)name[c] << 8) | (u8)name[c + 1];
            if (unit < 0x80) text[count++] = (char)unit;
            else if (unit < 0x800) {
                text[count++] = (char)(0xC0 | unit >> 6);
                text[count++] = (char)(0x80 | (unit & 0x3F));
            } else {
                text[count++] = (char)(0xE0 | unit >> 12);
                text[count++] = (char)(0x80 | (unit >> 6 & 0x3F));
                text[count++] = (char)(0x80 | (unit & 0x3F));
            }
        }
        text[count] = 0;
        if (!count || strstr(license, text)) continue;  // often the license's address is in it already
        license_add(text, count);
        has_license = true;
    }
    // What the maker of the font allows, in OS/2.fsType.
    u32 os2 = stbtt__find_table(file, (stbtt_uint32)info.fontstart, "OS/2");
    if (os2 && (ttUSHORT(file + os2 + 8) & 0xF) == 2) fprintf(stderr, "ui-font: warning: %s says that it must not be built into programs without a permission.\n", path);
    free(file);
    return has_license;
}
//END License

//START Picture
typedef struct ITEM {
    i32 codepoint;  // 0: the sign for missing characters
    const UI_GLYPH* glyph;
    u32 x, y;
} ITEM;

static int by_height(const void* a, const void* b) {
    const UI_GLYPH *left = (*(ITEM* const*)a)->glyph, *right = (*(ITEM* const*)b)->glyph;
    if (left->height != right->height) return left->height < right->height ? 1 : -1;
    if (left->width != right->width) return left->width < right->width ? 1 : -1;
    return (*(ITEM* const*)a)->codepoint - (*(ITEM* const*)b)->codepoint;
}

// In rows, the highest first. Returns the picture's height.
static u32 items_place(ITEM** sorted, u32 count, u32 width) {
    u32 x = 0, y = 0, row = 0;
    for (u32 i = 0; i < count; ++i) {
        const u32 w = (u32)sorted[i]->glyph->width, h = (u32)sorted[i]->glyph->height;
        if (!w) continue;
        if (x + w > width) {
            y += row;
            x = row = 0;
        }
        if (!row) row = h;
        sorted[i]->x = x;
        sorted[i]->y = y;
        x += w;
    }
    return y + row;
}

static void text_write(FILE* out, const char* text) {
    fputc('"', out);
    for (const char* c = text; *c; ++c) {
        if (*c == '\n') fputs("\\n\"\n    \"", out);
        else if (*c == '"' || *c == '\\') fprintf(out, "\\%c", *c);
        else if (*c == '?') fputs("\\?", out);  // no trigraphs
        else if ((u8)*c >= ' ' && (u8)*c < 0x7F) fputc(*c, out);
        else fprintf(out, "\\%03o", (u8)*c);
    }
    fputc('"', out);
}
//END Picture

int main(int argument_count, char** arguments) {
    const char *paths[MAX_FONTS], *texts[64], *name = 0, *output = 0;
    u32 path_count = 0, text_count = 0, bits = 4, face = 0;
    f32 size = 0.0f;
    wanted = need(calloc(MAX_CODEPOINT, 1));
    want(' ', WANTED);
    want(ELLIPSIS, WANTED);
    b8 has_characters = false, has_license = false;
    for (int i = 1; i < argument_count; ++i) {
        const char* a = arguments[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) {
            fputs(usage, stdout);
            return 0;
        }
        if (a[0] != '-') {
            if (path_count == MAX_FONTS) fail("too many fonts", a);
            paths[path_count++] = a;
            continue;
        }
        const char* value = ++i < argument_count ? arguments[i] : 0;
        if (!value) fail("a value is missing after", a);
        if (!strcmp(a, "--size")) size = (f32)atof(value);
        else if (!strcmp(a, "--bits")) bits = (u32)atoi(value);
        else if (!strcmp(a, "--face")) face = (u32)atoi(value);
        else if (!strcmp(a, "--name")) name = value;
        else if (!strcmp(a, "-o")) output = value;
        else if (!strcmp(a, "--characters")) {
            characters_parse(value);
            has_characters = true;
        } else if (!strcmp(a, "--license")) {
            license_add(value, (u32)strlen(value));
            has_license = true;
        } else if (!strcmp(a, "--text")) {
            if (text_count == 64) fail("too many texts", 0);
            texts[text_count++] = value;
        } else fail("unknown option", a);
    }
    if (!path_count || !name || !output || (!has_characters && !text_count)) {
        fputs(usage, stderr);
        fail("a font, --name, -o, and --characters or --text are needed", 0);
    }
    for (const char* c = name; *c; ++c) {
        if (!(isalpha((unsigned char)*c) || *c == '_' || (c > name && isdigit((unsigned char)*c)))) fail("--name has to be a name in C", name);
    }
    if (bits != 1 && bits != 2 && bits != 4 && bits != 8) fail("--bits has to be 1, 2, 4 or 8", 0);
    ligatures_want();

    // Large sizes too are drawn exactly, and not from distance fields.
    struct UI_FONTS* fonts = need(ui_fonts_create(&host, &(UI_FONTS_CONFIG){.page_size = ATLAS_SIZE, .alpha_textures = true, .distance_field_size = 4096.0f}));
    for (u32 i = 0; i < path_count; ++i) {
        const char* dot = strrchr(paths[i], '.');
        b8 is_fnt = dot && !strcmp(dot, ".fnt");
        UI_FONT_CONFIG config = {.name = paths[i], .kind = is_fnt ? UI_FONT_KIND_BITMAP : UI_FONT_KIND_OUTLINE, .face_index = i ? 0 : face};
        if (i ? !ui_fonts_fallback_add(fonts, &config) : ui_fonts_family_add(fonts, &config) == INVALID_ID) fail("can't read the font", paths[i]);
        if (is_fnt && !i && size <= 0.0f) {
            u64 length = 0;
            char* text = file_read(paths[i], &length);
            const char* field = text ? strstr(text, " size=") : 0;
            size = field ? (f32)abs(atoi(field + 6)) : 0.0f;
            free(text);
        }
        if (!has_license && (is_fnt || !license_from_file(paths[i], i ? 0 : face))) {
            fprintf(stderr, "ui-font: warning: %s doesn't say what its license is. Find out if it may be built into a program, and name it with --license.\n", paths[i]);
        }
    }
    if (size < 1.0f || size > 200.0f) fail("--size has to be from 1 to 200 pixels", 0);
    UI_FONT* font = ui_fonts_get(fonts, 0, size);
    if (!font) fail("can't read the font", paths[0]);
    for (u32 i = 0; i < text_count; ++i) text_want(font, texts[i]);

    //START Glyphs
    u32 count = 1, lacking = 0;
    for (i32 c = 1; c < MAX_CODEPOINT; ++c) count += wanted[c] != 0;
    ITEM* items = need(calloc(count, sizeof(ITEM)));
    const UI_GLYPH* unknown = ui_font_glyph_find(font, UI_FONT_UNKNOWN_CODEPOINT);
    if (!unknown) fail("can't read the font", paths[0]);
    items[0].glyph = unknown;
    count = 1;
    for (i32 c = 1; c < MAX_CODEPOINT; ++c) {
        if (!wanted[c]) continue;
        const UI_GLYPH* glyph = need((void*)ui_font_glyph_find(font, c));
        if (c != '?' && glyph->source == unknown->source && glyph->index == unknown->index) {
            lacking++;
            if (wanted[c] == WANTED_FIRMLY) fprintf(stderr, "ui-font: warning: the font doesn't have U+%04X.\n", (u32)c);
            continue;
        }
        items[count++] = (ITEM){.codepoint = c, .glyph = glyph};
    }
    // A sign that can be seen, also when the font has an empty one: a box.
    static UI_GLYPH box;
    static u8 box_pixels[200 * 200];
    if (unknown->width <= 0.0f) {
        const u32 w = (u32)(size * 0.4f) + 2, h = (u32)(size * 0.7f) + 2;
        for (u32 i = 0; i < w * h; ++i) box_pixels[i] = i / w == 0 || i / w == h - 1 || i % w == 0 || i % w == w - 1 ? 255 : 0;
        box = (UI_GLYPH){.width = (f32)w, .height = (f32)h, .x_offset = 1.0f, .y_offset = -(f32)h, .x_advance = (f32)(w + 2)};
        items[0].glyph = &box;
    }
    if (count > 0xFFFF) fail("too many characters", 0);
    ITEM** sorted = need(malloc(sizeof(ITEM*) * count));
    u32 widest = 1;
    for (u32 i = 0; i < count; ++i) {
        const UI_GLYPH* g = items[i].glyph;
        sorted[i] = &items[i];
        if (g != &box && g->width > 0.0f && !ui_font_glyph_prepare(font, g)) fail("the characters don't fit in the atlas: fewer of them, or a smaller size", 0);
        if (g->width > 255.0f || g->height > 255.0f || g->x_offset < -128.0f || g->x_offset > 127.0f || g->y_offset < -128.0f || g->y_offset > 127.0f || g->x_advance > 2047.0f)
            fail("the size is too large for the format", 0);
        if ((u32)g->width > widest) widest = (u32)g->width;
    }
    qsort(sorted, count, sizeof(ITEM*), by_height);
    // The width that wastes the least, in whole bytes.
    u32 best_width = 0, best_height = 0, step = 8 / bits;
    for (u32 width = (widest + step - 1) / step * step; width <= 2048; width += step) {
        u32 height = items_place(sorted, count, width);
        if (height > 0xFFFF || (best_width && width * height >= best_width * best_height)) continue;
        best_width = width;
        best_height = height;
    }
    if (!best_height) {  // only a space: nothing to draw, but a picture has to be there
        best_height = 1;
    }
    items_place(sorted, count, best_width);
    //END Glyphs

    const u32 row_size = best_width * bits / 8, byte_count = row_size * best_height, most = (1u << bits) - 1;
    u8* pixels = need(calloc(byte_count, 1));
    for (u32 i = 0; i < count; ++i) {
        const UI_GLYPH* g = items[i].glyph;
        const u32 w = (u32)g->width, h = (u32)g->height;
        if (!w) continue;
        const u8* from = g == &box ? box_pixels : (const u8*)(uintptr_t)g->texture + (u32)(g->v0 * ATLAS_SIZE + 0.5f) * ATLAS_SIZE + (u32)(g->u0 * ATLAS_SIZE + 0.5f);
        const u32 from_row = g == &box ? w : ATLAS_SIZE;
        for (u32 y = 0; y < h; ++y) {
            for (u32 x = 0; x < w; ++x) {
                u32 value = (from[y * from_row + x] * most + 127) / 255, bit = (items[i].x + x) * bits;
                pixels[(items[i].y + y) * row_size + bit / 8] |= (u8)(value << (8 - bits - bit % 8));
            }
        }
    }

    //START The C file
    FILE* out = fopen(output, "wb");
    if (!out) fail("can't write", output);
    fprintf(out, "// Written by `zig build ui-font`: %u characters at %g pixels, %u bits per pixel.\n", count - 1, (double)font->em, bits);
    fputs("// The font keeps its license: ship what that asks for together with the program.\n", out);
    fputs("#include \"ui/ui_font_data.h\"\n\n", out);
    fprintf(out, "static const u8 pixels[%u] = {", byte_count);
    for (u32 i = 0; i < byte_count; ++i) fprintf(out, "%s%u,", i % 32 ? "" : "\n    ", pixels[i]);
    fprintf(out, "\n};\n\n// codepoint, x_advance, x, y, width, height, x_offset, y_offset\nstatic const UI_FONT_DATA_GLYPH glyphs[%u] = {\n", count);
    for (u32 i = 0; i < count; ++i) {
        const UI_GLYPH* g = items[i].glyph;
        fprintf(out, "    {0x%X, %d, %u, %u, %u, %u, %d, %d},\n", (u32)items[i].codepoint, g->x_advance > 0.0f ? (i32)(g->x_advance + 0.5f) : 0, items[i].x, items[i].y,
                (u32)g->width, (u32)g->height, g->width > 0.0f ? (i32)g->x_offset : 0, g->width > 0.0f ? (i32)g->y_offset : 0);
    }
    fputs("};\n\n", out);
    u32 kerning_count = 0;
    for (u32 a = 1; a < count; ++a) {
        for (u32 b = 1; b < count; ++b) {
            // The UI doesn't kern Arabic.
            if ((items[a].codepoint >= 0x590 && items[a].codepoint < 0x900) || items[a].codepoint >= 0xFB1D) continue;
            i32 amount = (i32)ui_font_kerning(font, items[a].glyph, items[b].glyph);
            if (!amount) continue;
            if (!kerning_count++) fputs("static const UI_FONT_DATA_KERNING kernings[] = {\n", out);
            fprintf(out, "    {%u, %u, %d},\n", a, b, amount);
        }
    }
    if (kerning_count) fputs("};\n\n", out);
    fprintf(out, "extern const UI_FONT_DATA %s;\nconst UI_FONT_DATA %s = {\n    .license =\n    ", name, name);
    text_write(out, license);
    fprintf(out, ",\n    .size = %.6ff, .line_height = %ff, .baseline = %ff,\n    .glyphs = glyphs, .glyph_count = %u,\n", (double)font->em, (double)font->line_height,
            (double)font->baseline, count);
    if (kerning_count) fprintf(out, "    .kernings = kernings, .kerning_count = %u,\n", kerning_count);
    fprintf(out, "    .width = %u, .height = %u, .bits_per_pixel = %u, .pixels = pixels};\n", best_width, best_height, bits);
    if (fclose(out)) fail("can't write", output);
    //END The C file

    const u32 flash = byte_count + count * (u32)sizeof(UI_FONT_DATA_GLYPH) + kerning_count * (u32)sizeof(UI_FONT_DATA_KERNING) + (u32)strlen(license);
    printf("%s: %u characters, picture %ux%u with %u bits per pixel, %u kerning pairs, %u bytes.", output, count - 1, best_width, best_height, bits, kerning_count, flash);
    if (lacking) printf(" The font lacks %u of the characters asked for.", lacking);
    printf("\n");
    ui_fonts_destroy(fonts);
    return 0;
}
