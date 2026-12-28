#include "text_model.h"

#include "assets/asset_registry.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "data_structures/darray.h"
#include "io/filesystem.h"
#include "io/vfs.h"
#include "math/ymath.h"
#include "systems/geometry_system.h"
#include "systems/resource_system.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include "vendor/stb_truetype.h"
#pragma clang diagnostic pop

#define MATERIAL_NAME "builtin.text_material:"
#define PICTURE_NAME "builtin.text_picture:"
#define FONT_FILE "fonts/JetBrainsMono-Regular.ttf"
#define SHADER_FILE "shaders/text.y_shader.wgsl"

#define PAGE_SIZE 128  // characters in a picture
#define PAGE_WIDTH 512
#define PAGE_MAX_HEIGHT 2048
// The distance fields: made at this size of the font, and reaching this far around a letter, in pixels.
#define FIELD_EM 48.0f
#define FIELD_PADDING 6
#define FIELD_EDGE 128
#define GAP 1

// The engine's own files are in the project's folder in programs with one folder for both.
static void engine_file_find(const char* file, char out_path[VFS_PATH_MAX]) {
    snprintf(out_path, VFS_PATH_MAX, "engine://%s", file);
    if (!filesystem_exists(out_path)) snprintf(out_path, VFS_PATH_MAX, "res://%s", file);
}

//START Fonts and their pictures
typedef struct FONT {
    u8* bytes;
    stbtt_fontinfo info;
    f32 scale;  // from the font's units to pixels of a picture
} FONT;

// Where a letter is in its picture, and from the pen on the line to its top left corner. Width 0: nothing to see.
typedef struct LETTER {
    i32 glyph;
    i32 x, y, width, height;
    i32 left, top;
} LETTER;

static b8 font_open(const char* id_text, FONT* font, char* out_path) {
    char path[VFS_PATH_MAX];
    ASSET_ID id;
    ASSET_INFO info;
    *font = (FONT){0};
    if (strcmp(id_text, TEXT_MODEL_NO_FONT) != 0) {
        if (!asset_id_from_string(id_text, &id) || !resource_system_registry() || !asset_registry_get(resource_system_registry(), id, &info) || info.type != ASSET_TYPE_FONT) {
            PRINT_ERROR("The font %s of a text isn't there, or isn't a font.", id_text);
            return false;
        }
        snprintf(path, sizeof(path), "%s", info.path);
    } else {
        engine_file_find(FONT_FILE, path);
    }
    if (out_path) snprintf(out_path, VFS_PATH_MAX, "%s", path);
    u64 size = 0;
    font->bytes = (u8*)filesystem_read_file(path, &size);
    const i32 offset = font->bytes && size > 12 ? stbtt_GetFontOffsetForIndex(font->bytes, 0) : -1;
    if (offset < 0 || !stbtt_InitFont(&font->info, font->bytes, offset)) {
        PRINT_ERROR("The font '%s' of a text can't be read.", path);
        if (font->bytes) yfree(font->bytes);
        return false;
    }
    font->scale = stbtt_ScaleForMappingEmToPixels(&font->info, FIELD_EM);
    return true;
}

static void font_close(FONT* font) {
    yfree(font->bytes);
}

// The same each time, so the model and the picture agree without knowing of each other. Returns the picture's height.
static u32 page_arrange(const FONT* font, u32 page, LETTER letters[PAGE_SIZE]) {
    i32 x = 0, y = 0, row_height = 0;
    for (u32 i = 0; i < PAGE_SIZE; ++i) {
        LETTER* letter = &letters[i];
        *letter = (LETTER){.glyph = stbtt_FindGlyphIndex(&font->info, (i32)(page * PAGE_SIZE + i))};
        if (!letter->glyph || stbtt_IsGlyphEmpty(&font->info, letter->glyph)) continue;
        i32 left, top, right, bottom;
        stbtt_GetGlyphBitmapBox(&font->info, letter->glyph, font->scale, font->scale, &left, &top, &right, &bottom);
        const i32 width = right - left + 2 * FIELD_PADDING, height = bottom - top + 2 * FIELD_PADDING;
        if (width + GAP > PAGE_WIDTH) continue;
        if (x + width + GAP > PAGE_WIDTH) {
            x = 0;
            y += row_height;
            row_height = 0;
        }
        if (y + height + GAP > PAGE_MAX_HEIGHT) break;
        letter->x = x;
        letter->y = y;
        letter->width = width;
        letter->height = height;
        letter->left = left - FIELD_PADDING;
        letter->top = top - FIELD_PADDING;
        x += width + GAP;
        row_height = YMAX(row_height, height + GAP);
    }
    u32 result = 64;
    while (result < (u32)(y + row_height)) result *= 2;
    return result;
}

// "<page>:<font>"
static b8 page_name_read(const char* name, u32* out_page, const char** out_font) {
    char* end;
    *out_page = (u32)strtoul(name, &end, 10);
    *out_font = end + 1;
    return *end == ':';
}

b8 text_model_picture_name_is(const char* name) {
    return strncmp(name, PICTURE_NAME, sizeof(PICTURE_NAME) - 1) == 0;
}

u8* text_model_picture_draw(const char* name, u32* out_width, u32* out_height) {
    u32 page;
    const char* font_id;
    FONT font;
    if (!page_name_read(name + sizeof(PICTURE_NAME) - 1, &page, &font_id) || !font_open(font_id, &font, 0)) return 0;
    LETTER letters[PAGE_SIZE];
    *out_width = PAGE_WIDTH;
    *out_height = page_arrange(&font, page, letters);
    const u64 size = (u64)*out_width * *out_height * 4;
    u8* pixels = malloc(size);
    if (pixels) {
        // Only alpha counts. Black tells the shader that this isn't the picture that is shown while this one loads.
        memset(pixels, 0, size);
        for (u32 i = 0; i < PAGE_SIZE; ++i) {
            const LETTER* letter = &letters[i];
            if (!letter->width) continue;
            i32 width, height, left, top;
            u8* field = stbtt_GetGlyphSDF(&font.info, font.scale, letter->glyph, FIELD_PADDING, FIELD_EDGE, (f32)FIELD_EDGE / FIELD_PADDING, &width, &height, &left, &top);
            if (!field) continue;
            // The first row of a picture is its lowest.
            for (i32 y = 0; y < YMIN(height, letter->height); ++y) {
                u8* row = pixels + ((u64)*out_height - 1 - (u64)(letter->y + y)) * *out_width * 4;
                for (i32 x = 0; x < YMIN(width, letter->width); ++x) row[(letter->x + x) * 4 + 3] = field[y * width + x];
            }
            stbtt_FreeSDF(field, 0);
        }
    }
    font_close(&font);
    return pixels;
}
//END Fonts and their pictures

//START Material
b8 text_model_material_name_is(const char* name) {
    return strncmp(name, MATERIAL_NAME, sizeof(MATERIAL_NAME) - 1) == 0;
}

void text_model_material_make(const char* name, MATERIAL_CONFIG* config) {
    config->alpha = MATERIAL_ALPHA_BLEND;
    char shader[VFS_PATH_MAX];
    engine_file_find(SHADER_FILE, shader);
    config->shader_name = string_duplicate(shader);
    config->custom_values = yallocate_aligned(sizeof(MATERIAL_CUSTOM_VALUE), 8, MEMORY_TAG_MATERIAL_INSTANCE);
    config->custom_values[0] = (MATERIAL_CUSTOM_VALUE){.name = "letters"};
    config->custom_value_count = 1;
    snprintf(config->custom_values[0].texture_name, TEXTURE_NAME_MAX_LENGTH, PICTURE_NAME "%s", name + sizeof(MATERIAL_NAME) - 1);
}
//END Material

//START Text
b8 text_model_name_is(const char* name) {
    return strncmp(name, TEXT_MODEL_NAME, sizeof(TEXT_MODEL_NAME) - 1) == 0;
}

// The next character. What isn't UTF-8 becomes a question mark.
static u32 character_read(const char** text) {
    const u8* bytes = (const u8*)*text;
    const u32 length = bytes[0] < 0x80 ? 1 : (bytes[0] & 0xE0) == 0xC0 ? 2 : (bytes[0] & 0xF0) == 0xE0 ? 3 : (bytes[0] & 0xF8) == 0xF0 ? 4 : 0;
    u32 result = length < 2 ? bytes[0] : bytes[0] & (0x7Fu >> length);
    for (u32 i = 1; i < length; ++i) {
        if ((bytes[i] & 0xC0) != 0x80) {
            *text += i;
            return '?';
        }
        result = (result << 6) | (bytes[i] & 0x3Fu);
    }
    *text += YMAX(length, 1);
    return length && result < 0x110000 ? result : '?';
}

typedef struct PLACED {
    u32 character;
    i32 glyph;
    f32 x;  // of the pen, in pixels of the pictures
    u32 line;
} PLACED;

static f32 advance_get(const FONT* font, i32 glyph) {
    i32 advance, bearing;
    stbtt_GetGlyphHMetrics(&font->info, glyph, &advance, &bearing);
    return (f32)advance * font->scale;
}

// Puts the characters into lines. Returns how many there are.
static u32 lines_make(const FONT* font, const char* text, f32 max_width, PLACED placed[TEXT_MODEL_TEXT_MAX], f32 widths[TEXT_MODEL_TEXT_MAX], u32* out_line_count) {
    u32 count = 0, line = 0, word = 0;  // The first letter after the last space of the line.
    b8 has_space = false;
    f32 pen = 0;
    i32 last = 0;
    widths[0] = 0;
    while (*text) {
        const u32 character = character_read(&text);
        if (character == '\r') continue;
        if (character == '\n') {
            widths[++line] = pen = 0;
            has_space = false;
            last = 0;
            word = count;
            continue;
        }
        i32 glyph = stbtt_FindGlyphIndex(&font->info, (i32)character);
        const b8 is_known = glyph != 0;
        if (!is_known) glyph = stbtt_FindGlyphIndex(&font->info, '?');
        if (last) pen += (f32)stbtt_GetGlyphKernAdvance(&font->info, last, glyph) * font->scale;
        const f32 advance = advance_get(font, glyph);
        if (character != ' ' && max_width > 0.0f && pen + advance > max_width && pen > 0.0f) {
            // The word goes to the next line, or what comes now if the word is alone.
            const u32 first = has_space ? word : count;
            const f32 start = first < count ? placed[first].x : pen;
            ++line;
            for (u32 i = first; i < count; ++i) {
                placed[i].x -= start;
                placed[i].line = line;
            }
            pen -= start;
            widths[line] = pen;
            // Without the spaces at its end.
            f32 end = 0;
            for (u32 i = first; i-- > 0 && placed[i].line == line - 1;) {
                if (placed[i].character == ' ') continue;
                end = placed[i].x + advance_get(font, placed[i].glyph);
                break;
            }
            widths[line - 1] = end;
            has_space = false;
            word = first;
        }
        placed[count++] = (PLACED){is_known ? character : '?', glyph, pen, line};
        pen += advance;
        last = glyph;
        if (character == ' ') {
            has_space = true;
            word = count;
        } else {
            widths[line] = pen;
        }
    }
    *out_line_count = line + 1;
    return count;
}

static void page_geometry_make(const FONT* font, const TEXT_MODEL_DESC* desc, const char* font_id, u32 page, const PLACED* placed, u32 count, const f32* widths, u32 line_count, f32 block_width, GEOMETRY_CONFIG** geometries) {
    LETTER letters[PAGE_SIZE];
    const f32 page_height = (f32)page_arrange(font, page, letters);
    u32 letter_count = 0;
    for (u32 i = 0; i < count; ++i) letter_count += placed[i].character / PAGE_SIZE == page && letters[placed[i].character % PAGE_SIZE].width;
    if (!letter_count) return;

    GEOMETRY_CONFIG config = {
        .vertex_size = sizeof(Vertex3D), .vertex_count = letter_count * 4, .index_size = sizeof(u32), .index_count = letter_count * 6,
        .min_extents = {{{Y_INFINITY, Y_INFINITY, 0}}}, .max_extents = {{{-Y_INFINITY, -Y_INFINITY, 0}}}};
    config.vertices = yallocate_aligned(sizeof(Vertex3D) * config.vertex_count, 8, MEMORY_TAG_ARRAY);
    config.indices = yallocate_aligned(sizeof(u32) * config.index_count, 8, MEMORY_TAG_ARRAY);
    snprintf(config.name, sizeof(config.name), "text");
    snprintf(config.material_name, sizeof(config.material_name), MATERIAL_NAME "%u:%s", page, font_id);

    i32 ascent, descent, gap;
    stbtt_GetFontVMetrics(&font->info, &ascent, &descent, &gap);
    const f32 up = (f32)ascent * font->scale, down = (f32)-descent * font->scale;
    const f32 line_step = desc->line_height * FIELD_EM;
    // The middle of the block, from the highest place of the first line to the lowest of the last one.
    const f32 middle = (up + down + line_step * (f32)(line_count - 1)) * 0.5f - up;
    const f32 meters = desc->size / FIELD_EM;
    Vertex3D* vertex = config.vertices;
    u32* index = config.indices;
    for (u32 i = 0, first = 0; i < count; ++i) {
        const LETTER* letter = &letters[placed[i].character % PAGE_SIZE];
        if (placed[i].character / PAGE_SIZE != page || !letter->width) continue;
        const f32 free_width = block_width - widths[placed[i].line];
        const f32 line_left = (desc->alignment == TEXT_ALIGNMENT_LEFT ? 0.0f : desc->alignment == TEXT_ALIGNMENT_CENTER ? free_width * 0.5f : free_width) - block_width * 0.5f;
        const f32 left = (line_left + placed[i].x + (f32)letter->left) * meters, right = left + (f32)letter->width * meters;
        const f32 top = (middle - line_step * (f32)placed[i].line - (f32)letter->top) * meters, bottom = top - (f32)letter->height * meters;
        const f32 u0 = (f32)letter->x / PAGE_WIDTH, u1 = (f32)(letter->x + letter->width) / PAGE_WIDTH;
        const f32 v0 = 1.0f - (f32)letter->y / page_height, v1 = 1.0f - (f32)(letter->y + letter->height) / page_height;
        for (u32 corner = 0; corner < 4; ++corner) {
            const b8 is_right = corner == 1 || corner == 2, is_top = corner >= 2;
            *vertex++ = (Vertex3D){
                .position = {{{is_right ? right : left, is_top ? top : bottom, 0}}}, .normal = {{{0, 0, 1}}}, .tangent = {{{1, 0, 0}}},
                .texcoord = {{{is_right ? u1 : u0, is_top ? v0 : v1}}}, .color = desc->color};
        }
        static const u32 corners[6] = {0, 1, 2, 0, 2, 3};
        for (u32 k = 0; k < 6; ++k) *index++ = first + corners[k];
        first += 4;
        config.min_extents.x = YMIN(config.min_extents.x, left);
        config.min_extents.y = YMIN(config.min_extents.y, bottom);
        config.max_extents.x = YMAX(config.max_extents.x, right);
        config.max_extents.y = YMAX(config.max_extents.y, top);
    }
    config.center = Vector3_multiply_scalar(Vector3_add(config.min_extents, config.max_extents), 0.5f);
    darray_push(*geometries, config);
}

b8 text_model_load(const char* name, GEOMETRY_CONFIG** out_geometries, char* out_font_path) {
    char font_id[UUID_TEXT_SIZE] = {0};
    const char* rest = name + sizeof(TEXT_MODEL_NAME) - 1;
    const char* font_end = strchr(rest, ':');
    if (!font_end || (u64)(font_end - rest) >= sizeof(font_id)) return false;
    memcpy(font_id, rest, (u64)(font_end - rest));
    f32 numbers[8];
    rest = font_end + 1;
    for (u32 i = 0; i < 8; ++i) {
        char* end;
        numbers[i] = strtof(rest, &end);
        if (*end != ':') return false;
        rest = end + 1;
    }
    const TEXT_MODEL_DESC desc = {.text = rest, .size = numbers[0], .width = numbers[1], .line_height = numbers[2], .alignment = (E_TEXT_ALIGNMENT)numbers[3], .color = {{{numbers[4], numbers[5], numbers[6], numbers[7]}}}};
    FONT font;
    if (strlen(rest) >= TEXT_MODEL_TEXT_MAX || desc.size <= 0.0f || !font_open(font_id, &font, out_font_path)) return false;

    PLACED placed[TEXT_MODEL_TEXT_MAX];
    f32 widths[TEXT_MODEL_TEXT_MAX];
    u32 line_count;
    const f32 max_width = desc.width / desc.size * FIELD_EM;
    const u32 count = lines_make(&font, rest, max_width, placed, widths, &line_count);
    f32 block_width = max_width;
    for (u32 i = 0; i < line_count && desc.width <= 0.0f; ++i) block_width = YMAX(block_width, widths[i]);

    *out_geometries = darray_create(GEOMETRY_CONFIG);
    for (u32 i = 0; i < count; ++i) {
        const u32 page = placed[i].character / PAGE_SIZE;
        b8 is_first = true;
        for (u32 k = 0; k < i && is_first; ++k) is_first = placed[k].character / PAGE_SIZE != page;
        if (is_first) page_geometry_make(&font, &desc, font_id, page, placed, count, widths, line_count, block_width, out_geometries);
    }
    font_close(&font);
    return true;
}
//END Text
