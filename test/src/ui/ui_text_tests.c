#ifdef YUI_YWMAA
// Fonts, the glyph atlas, and the widgets that edit text, with the engine's real fonts and no GPU.
#include "ui_text_tests.h"
#include "../test_manager.h"
#include "../expect.h"
#include "ui_test_pointer.h"

#include <core/ymemory.h>
#include <core/ystring.h>
#include <memory/linear_allocator.h>
#include <ui/ui_core.h>
#include <ui/ui_draw.h>
#include <ui/ui_font.h>
#include <ui/ui_layout.h>
#include <ui/ui_text_box.h>
#include <ui/ui_text_history.h>
#include <ui/ui_widgets.h>

#include <stdio.h>

//START Fake host
#define ATLAS_SIZE 1024
#define MAX_TEXTURES 16

static u8* g_textures[MAX_TEXTURES];  // texture i + 1
static u32 g_texture_count, g_texture_updates;
static u32 g_files_open;

static void* host_allocate(u64 size) {
    void* memory = yallocate_aligned(size, 16, MEMORY_TAG_UI);
    yzero_memory(memory, size);
    return memory;
}

static void host_free(void* memory) { yfree(memory); }

static UI_TEXTURE host_texture_create(u32 width, u32 height, const u8* pixels) {
    if (g_texture_count == MAX_TEXTURES) return 0;
    u8* copy = yallocate(width * height * 4, MEMORY_TAG_UI);
    ycopy_memory(copy, pixels, width * height * 4);
    g_textures[g_texture_count++] = copy;
    return (UI_TEXTURE)(u64)g_texture_count;
}

static void host_texture_update(UI_TEXTURE texture, const u8* pixels) {
    ycopy_memory(g_textures[(u64)texture - 1], pixels, ATLAS_SIZE * ATLAS_SIZE * 4);
    g_texture_updates++;
}

static void host_texture_destroy(UI_TEXTURE texture) {
    yfree(g_textures[(u64)texture - 1]);
    g_textures[(u64)texture - 1] = 0;
}

static void* read_file(const char* path, u64* out_size) {
    FILE* file = fopen(path, "rb");
    if (!file) return 0;
    fseek(file, 0, SEEK_END);
    *out_size = (u64)ftell(file);
    rewind(file);
    void* memory = host_allocate(*out_size + 1);
    if (fread(memory, 1, *out_size, file) != *out_size) *out_size = 0;
    fclose(file);
    return memory;
}

static void* host_font_file_load(const char* name, u64* out_size) {
    char path[256];
    string_format(path, "assets/fonts/%s", name);
    g_files_open++;
    return read_file(path, out_size);
}

static void host_font_file_free(void* file) {
    g_files_open--;
    yfree(file);
}

// Two letters of 2x2 and 2x3 pixels, for a font of size 8.
static const char g_pixel_font[] =
    "info face=\"Pixel\" size=8\n"
    "common lineHeight=10 base=7 scaleW=4 scaleH=4 pages=1\n"
    "page id=0 file=\"pixel_0.png\"\n"
    "chars count=2\n"
    "char id=98 x=2 y=0 width=2 height=3 xoffset=1 yoffset=4 xadvance=5 page=0\n"
    "char id=97 x=0 y=0 width=2 height=2 xoffset=0 yoffset=5 xadvance=4 page=0\n"
    "char id=99 x=3 y=3 width=9 height=9 xoffset=0 yoffset=5 xadvance=4 page=0\n"  // outside the image
    "kernings count=1\n"
    "kerning first=97 second=98 amount=-1\n";

static void* host_file_load(const char* path, u64* out_size) {
    (void)path;
    char* copy = host_allocate(sizeof(g_pixel_font));
    ycopy_memory(copy, g_pixel_font, sizeof(g_pixel_font));
    *out_size = sizeof(g_pixel_font) - 1;
    return copy;
}

static u8* host_image_load(const char* name, u32* out_width, u32* out_height) {
    (void)name;
    u8* pixels = host_allocate(4 * 4 * 4);
    pixels[0 * 4 + 0] = 200;  // the "a" has one red pixel, at its top left
    pixels[0 * 4 + 3] = 255;
    *out_width = *out_height = 4;
    return pixels;
}

static const UI_HOST_API g_host = {
    .allocate = host_allocate, .free = host_free, .texture_create = host_texture_create, .texture_update = host_texture_update,
    .texture_destroy = host_texture_destroy, .font_file_load = host_font_file_load, .font_file_free = host_font_file_free,
    .file_load = host_file_load, .image_load = host_image_load};

static struct UI_FONTS* fonts_make(void) {
    struct UI_FONTS* fonts = ui_fonts_create(&g_host, 0);
    ui_fonts_family_add(fonts, &(UI_FONT_CONFIG){.name = "NotoSansArabic-Regular.ttf"});
    ui_fonts_fallback_add(fonts, &(UI_FONT_CONFIG){.name = "NotoSansCJK-Regular.ttc", .face_index = 2});
    return fonts;
}

static void fonts_done(struct UI_FONTS* fonts) {
    ui_fonts_destroy(fonts);
    for (u32 i = 0; i < g_texture_count; ++i) {
        if (g_textures[i]) yfree(g_textures[i]);
        g_textures[i] = 0;
    }
    g_texture_count = g_texture_updates = 0;
}

// The atlas at a place in a glyph's quad, 0..1 across and down.
static u8 glyph_alpha(const UI_GLYPH* glyph, f32 across, f32 down) {
    u32 x = (u32)((glyph->u0 + (glyph->u1 - glyph->u0) * across) * ATLAS_SIZE);
    u32 y = (u32)((glyph->v0 + (glyph->v1 - glyph->v0) * down) * ATLAS_SIZE);
    return g_textures[(u64)glyph->texture - 1][(y * ATLAS_SIZE + x) * 4 + 3];
}
//END Fake host

//START Fonts
static u8 ui_font_fallback(void) {
    struct UI_FONTS* fonts = fonts_make();
    UI_FONT* font = ui_fonts_get(fonts, 0, 18.0f);
    expect_to_be_true(font != 0);
    const UI_GLYPH* a = ui_font_glyph_find(font, 'A');
    const UI_GLYPH* beh = ui_font_glyph_find(font, 0x0628);
    expect_should_be(1u, ui_fonts_stats_get(fonts).loaded_source_count);  // the big font isn't loaded yet
    const UI_GLYPH* han = ui_font_glyph_find(font, 0x6587);
    expect_should_be(2u, ui_fonts_stats_get(fonts).loaded_source_count);
    expect_to_be_true(a->index > 0 && beh->index > 0 && han->index > 0);
    expect_should_be(a->source, beh->source);
    expect_to_be_true(han->source != a->source);
    expect_to_be_true(han->x_advance >= 17.0f && han->x_advance <= 19.0f);  // as wide as the em
    // No font has it: the unknown glyph.
    const UI_GLYPH* unknown = ui_font_glyph_find(font, 0xE123);
    expect_to_be_true(unknown != 0);
    expect_should_be(0, unknown->index);
    expect_to_be_true(ui_font_glyph_find(font, 'A') == a);  // glyphs stay where they are
    fonts_done(fonts);
    expect_should_be(0u, g_files_open);
    return true;
}

static u8 ui_font_exact_and_distance_field(void) {
    struct UI_FONTS* fonts = fonts_make();
    UI_FONT* small = ui_fonts_get(fonts, 0, 34.0f);
    UI_FONT* big = ui_fonts_get(fonts, 0, 100.0f);
    UI_FONT* bigger = ui_fonts_get(fonts, 0, 200.0f);
    expect_to_be_false(small->distance_field);
    expect_to_be_true(big->distance_field);

    const UI_GLYPH* l = ui_font_glyph_find(small, 'l');
    expect_to_be_true(ui_font_glyph_prepare(small, l));
    expect_float_to_be(l->width, l->quad_w);  // pixel for pixel

    const UI_GLYPH* l_big = ui_font_glyph_find(big, 'l');
    const UI_GLYPH* l_bigger = ui_font_glyph_find(bigger, 'l');
    expect_to_be_true(ui_font_glyph_prepare(big, l_big));
    expect_to_be_true(ui_font_glyph_prepare(bigger, l_bigger));
    expect_float_to_be(l_big->u0, l_bigger->u0);  // one picture for all sizes
    expect_float_to_be(l_big->v1, l_bigger->v1);
    expect_should_be(2u, ui_fonts_stats_get(fonts).glyph_image_count);
    ui_fonts_frame_end(fonts);
    // Inside is above the edge's 128, far outside is 0.
    expect_to_be_true(glyph_alpha(l_big, 0.5f, 0.5f) > 140);
    expect_should_be(0, (i32)glyph_alpha(l_big, 0.01f, 0.01f));

    // The Chinese font has cubic curves: "一" is a bar, so its field is the same from left to right.
    const UI_GLYPH* one = ui_font_glyph_find(big, 0x4E00);
    expect_to_be_true(ui_font_glyph_prepare(big, one));
    ui_fonts_frame_end(fonts);
    expect_to_be_true(glyph_alpha(one, 0.3f, 0.5f) > 135);
    expect_to_be_true(glyph_alpha(one, 0.7f, 0.5f) > 135);
    expect_to_be_true(glyph_alpha(one, 0.5f, 0.05f) < 60);
    fonts_done(fonts);
    return true;
}

static u8 ui_font_atlas_full_and_rebuild(void) {
    struct UI_FONTS* fonts = fonts_make();
    // Every size has its own pictures below 48: more than fits in all the pages.
    b8 was_full = false;
    for (u32 frame = 0; frame < 3; ++frame) {
        ui_fonts_frame_begin(fonts);
        for (u32 size = 20; size < 47 && frame == 0; ++size) {
            UI_FONT* font = ui_fonts_get(fonts, 0, (f32)size);
            for (i32 c = 0x4E00; c < 0x4E00 + 700; ++c) ui_font_glyph_prepare(font, ui_font_glyph_find(font, c));
        }
        UI_FONT* font = ui_fonts_get(fonts, 0, 18.0f);
        b8 has_a = ui_font_glyph_prepare(font, ui_font_glyph_find(font, 'A'));
        b8 again = ui_fonts_frame_end(fonts);
        if (frame == 0) {
            was_full = again;
        } else {
            expect_to_be_true(has_a);  // started over with what is in use
            expect_to_be_false(again);
            expect_should_be(1u, ui_fonts_stats_get(fonts).glyph_image_count);
        }
    }
    expect_to_be_true(was_full);

    // The renderer is rebuilt: the pictures are sent again, not drawn again.
    UI_FONT* font = ui_fonts_get(fonts, 0, 18.0f);
    const UI_GLYPH* a = ui_font_glyph_find(font, 'A');
    ui_fonts_gpu_release(fonts);
    expect_to_be_false(a->prepared);
    g_texture_count = 0;
    expect_to_be_true(ui_fonts_gpu_rebuild(fonts));
    expect_to_be_true(ui_font_glyph_prepare(font, a));
    expect_should_be(1u, ui_fonts_stats_get(fonts).glyph_image_count);
    fonts_done(fonts);
    return true;
}

static u8 ui_font_bitmap(void) {
    struct UI_FONTS* fonts = fonts_make();
    u32 family = ui_fonts_family_add(fonts, &(UI_FONT_CONFIG){.name = "fonts/pixel.fnt", .kind = UI_FONT_KIND_BITMAP, .web_family = "monospace"});
    expect_should_be(1u, family);
    UI_FONT* font = ui_fonts_get(fonts, family, 8.0f);
    expect_float_to_be(12.0f, font->line_height);  // 1.5 times the size, not the 10 of the file
    const UI_GLYPH* a = ui_font_glyph_find(font, 'a');
    const UI_GLYPH* b = ui_font_glyph_find(font, 'b');
    expect_float_to_be(4.0f, a->x_advance);
    expect_float_to_be(-1.0f, ui_font_kerning(font, a, b));
    expect_to_be_true(ui_font_glyph_prepare(font, a));
    ui_fonts_frame_end(fonts);
    expect_should_be(255, (i32)glyph_alpha(a, 0.25f, 0.25f));
    expect_should_be(0, (i32)glyph_alpha(a, 0.75f, 0.25f));
    expect_to_be_false(ui_font_glyph_prepare(font, ui_font_glyph_find(font, 'c')));  // damaged: not drawn
    expect_to_be_true(ui_font_glyph_find(font, 'Z')->source != a->source);  // from the default font

    // Only whole steps: 17 pixels are 2 times 8.
    UI_FONT* twice = ui_fonts_get(fonts, family, 17.0f);
    const UI_GLYPH* a2 = ui_font_glyph_find(twice, 'a');
    expect_float_to_be(26.0f, twice->line_height);
    expect_to_be_true(ui_font_glyph_prepare(twice, a2));
    expect_float_to_be(4.0f, a2->quad_w);
    ui_fonts_frame_end(fonts);
    expect_should_be(255, (i32)glyph_alpha(a2, 0.4f, 0.4f));
    expect_should_be(0, (i32)glyph_alpha(a2, 0.6f, 0.4f));
    fonts_done(fonts);
    return true;
}

extern const UI_FONT_DATA test_font;  // made by `zig build ui-font` from NotoSansArabic-Regular.ttf, 18 pixels

// A font inside the program looks as it does from its file.
static u8 ui_font_in_program(void) {
    struct UI_FONTS* fonts = fonts_make();
    u32 family = ui_fonts_data_family_add(fonts, (const UI_FONT_DATA*[]){&test_font}, 1);
    expect_should_be(1u, family);
    UI_FONT* file = ui_fonts_get(fonts, 0, 18.0f);
    UI_FONT* data = ui_fonts_get(fonts, family, 18.0f);
    expect_float_to_be(file->em, data->em);
    expect_float_to_be(file->line_height, data->line_height);
    expect_float_to_be(file->baseline, data->baseline);
    expect_float_to_be(file->tab_x_advance, data->tab_x_advance);
    u32 most = 0;
    for (u32 i = 0; i < test_font.glyph_count; ++i) {
        const UI_FONT_DATA_GLYPH* g = &test_font.glyphs[i];
        const i32 codepoint = g->codepoint ? (i32)g->codepoint : UI_FONT_UNKNOWN_CODEPOINT;
        const UI_GLYPH* a = ui_font_glyph_find(file, codepoint);
        const UI_GLYPH* b = ui_font_glyph_find(data, codepoint);
        expect_to_be_true(a->source != b->source);
        expect_float_to_be(a->x_advance, b->x_advance);
        expect_float_to_be(a->width, b->width);
        expect_float_to_be(a->height, b->height);
        expect_should_be(ui_font_glyph_prepare(file, a), ui_font_glyph_prepare(data, b));
        if (!b->texture) continue;
        ui_fonts_frame_end(fonts);
        expect_should_be(a->mode, b->mode);
        expect_float_to_be(a->quad_x, b->quad_x);
        expect_float_to_be(a->quad_y, b->quad_y);
        expect_float_to_be((f32)g->x / test_font.width, b->u0);
        const u8* unpacked = g_textures[(u64)b->texture - 1];
        const u32 atlas_x = (u32)(a->u0 * ATLAS_SIZE), atlas_y = (u32)(a->v0 * ATLAS_SIZE);
        for (u32 y = 0; y < g->height; ++y) {
            for (u32 x = 0; x < g->width; ++x) {
                i32 exact = g_textures[(u64)a->texture - 1][((atlas_y + y) * ATLAS_SIZE + atlas_x + x) * 4 + 3];
                i32 packed = ui_font_data_pixel(&test_font, g->x + x, g->y + y);
                u32 difference = (u32)(exact > packed ? exact - packed : packed - exact);
                if (difference > most) most = difference;
                expect_should_be(packed, (i32)unpacked[((g->y + y) * test_font.width + g->x + x) * 4 + 3]);
            }
        }
    }
    expect_to_be_true(most > 0 && most <= 9);  // half a step of 16 levels
    // The same kerning.
    static const char pairs[] = "AVATaToLTyVeP.WAr,";
    f32 kerned = 0.0f;
    for (u32 i = 0; i + 1 < sizeof(pairs) - 1; ++i) {
        f32 amount = ui_font_kerning(data, ui_font_glyph_find(data, pairs[i]), ui_font_glyph_find(data, pairs[i + 1]));
        expect_float_to_be(ui_font_kerning(file, ui_font_glyph_find(file, pairs[i]), ui_font_glyph_find(file, pairs[i + 1])), amount);
        kerned += amount;
    }
    expect_to_be_true(kerned < 0.0f);

    // Near sizes share the font, others are whole steps bigger.
    expect_to_be_true(ui_fonts_get(fonts, family, 15.84f) == data);
    UI_FONT* twice = ui_fonts_get(fonts, family, 34.0f);
    expect_float_to_be(data->line_height * 2.0f, twice->line_height);
    expect_float_to_be(ui_font_glyph_find(data, 'A')->width * 2.0f, ui_font_glyph_find(twice, 'A')->width);
    // What it lacks comes from the other fonts, also from files.
    const UI_GLYPH* han = ui_font_glyph_find(data, 0x6587);
    expect_to_be_true(han->source != ui_font_glyph_find(data, 'A')->source && han->width > 0.0f);
    expect_to_be_true(ui_font_glyph_prepare(data, han));

    // A renderer rebuild.
    const UI_GLYPH* a = ui_font_glyph_find(data, 'A');
    ui_fonts_gpu_release(fonts);
    expect_to_be_true(a->texture == 0);
    expect_to_be_true(ui_fonts_gpu_rebuild(fonts));
    expect_to_be_true(ui_font_glyph_prepare(data, a));
    // Every number of bits: the first pixels of the second row, the first one in the highest bits.
    static const u8 rows[] = {0, 0xB1};
    static const struct {
        u32 bits, width;
        u8 expected[4];
    } packed_rows[] = {{1, 8, {255, 0, 255, 255}}, {2, 4, {170, 255, 0, 85}}, {4, 2, {187, 17}}, {8, 1, {0xB1}}};
    for (u32 i = 0; i < 4; ++i) {
        UI_FONT_DATA small = {.width = packed_rows[i].width, .height = 2, .bits_per_pixel = packed_rows[i].bits, .pixels = rows};
        for (u32 x = 0; x < small.width && x < 4; ++x) expect_should_be(packed_rows[i].expected[x], ui_font_data_pixel(&small, x, 1));
    }
    // Damaged data is refused.
    UI_FONT_DATA damaged = test_font;
    damaged.bits_per_pixel = 3;
    expect_should_be(INVALID_ID, ui_fonts_data_family_add(fonts, (const UI_FONT_DATA*[]){&damaged}, 1));
    fonts_done(fonts);
    return true;
}
//END Fonts

//START Undo
static u8 ui_text_history_changes(void) {
    char memory[64] = "one";
    UI_TEXT_EDIT_BUFFER buffer = {.text = memory, .length = 3, .capacity = sizeof(memory)};
    UI_TEXT_EDIT_STATE state = {3, 3};
    UI_TEXT_HISTORY history;
    ui_text_history_create(0, UI_TEXT_HISTORY_MAX_BYTES, UI_TEXT_HISTORY_MAX_CHANGES, &history);
    ui_text_history_sync(&history, &buffer);
    const char* typed = " two six";
    for (u32 i = 0; typed[i]; ++i) {
        UI_TEXT_EDIT_STATE before = state;
        ui_text_edit_insert(&buffer, &state, &typed[i], 1);
        ui_text_history_record(&history, &buffer, before, state);
    }
    expect_to_be_true(strings_equal(memory, "one two six"));
    // A word at a time.
    expect_to_be_true(ui_text_history_undo(&history, &buffer, &state));
    expect_to_be_true(strings_equal(memory, "one two "));
    expect_should_be(8u, state.cursor);
    expect_to_be_true(ui_text_history_undo(&history, &buffer, &state));
    expect_to_be_true(ui_text_history_undo(&history, &buffer, &state));
    expect_to_be_true(strings_equal(memory, "one"));
    expect_to_be_false(ui_text_history_undo(&history, &buffer, &state));
    expect_to_be_true(ui_text_history_redo(&history, &buffer, &state));
    expect_to_be_true(ui_text_history_redo(&history, &buffer, &state));
    expect_to_be_true(ui_text_history_redo(&history, &buffer, &state));
    expect_to_be_false(ui_text_history_redo(&history, &buffer, &state));
    expect_to_be_true(strings_equal(memory, "one two six"));

    // Backspaces are one step, and replacing a selection is another. A change ends what could be redone.
    for (u32 i = 0; i < 3; ++i) {
        UI_TEXT_EDIT_STATE before = state;
        ui_text_edit_delete(&buffer, &state, UI_TEXT_MOVE_PREVIOUS);
        ui_text_history_record(&history, &buffer, before, state);
    }
    UI_TEXT_EDIT_STATE selected = {0, 3};
    state = selected;
    ui_text_edit_insert(&buffer, &state, "1", 1);
    ui_text_history_record(&history, &buffer, selected, state);
    UI_TEXT_EDIT_STATE typed_over = state;
    ui_text_edit_insert(&buffer, &state, "2", 1);
    ui_text_history_record(&history, &buffer, typed_over, state);
    expect_to_be_true(strings_equal(memory, "12 two "));  // one step, like a word
    ui_text_history_undo(&history, &buffer, &state);
    expect_to_be_true(strings_equal(memory, "one two "));
    expect_should_be(3u, state.anchor);  // selected again
    ui_text_history_undo(&history, &buffer, &state);
    expect_to_be_true(strings_equal(memory, "one two six"));
    ui_text_edit_insert(&buffer, &state, "!", 1);
    ui_text_history_record(&history, &buffer, state, state);
    expect_to_be_false(ui_text_history_redo(&history, &buffer, &state));

    // The app changed the text: there is nothing to go back to.
    string_ncopy(memory, "new", sizeof(memory) - 1);
    buffer.length = 3;
    ui_text_history_sync(&history, &buffer);
    expect_to_be_false(ui_text_history_undo(&history, &buffer, &state));
    ui_text_history_destroy(&history);
    return true;
}

static u8 ui_text_history_random(void) {
    // Any mix of edits comes back exactly, also when the oldest are dropped.
    char memory[200] = "", copies[301][200];
    UI_TEXT_EDIT_BUFFER buffer = {.text = memory, .length = 0, .capacity = sizeof(memory), .is_multiline = true};
    UI_TEXT_EDIT_STATE state = {0};
    UI_TEXT_HISTORY history;
    ui_text_history_create(0, UI_TEXT_HISTORY_MAX_BYTES, UI_TEXT_HISTORY_MAX_CHANGES, &history);
    ui_text_history_sync(&history, &buffer);
    u32 random = 12345;
    string_ncopy(copies[0], memory, 199);
    for (u32 i = 0; i < 300; ++i) {
        random = random * 1103515245u + 12345u;
        u32 r = random >> 8;
        state.cursor = r % (buffer.length + 1);
        state.anchor = (r >> 8) % (buffer.length + 1);
        ui_text_edit_clamp(&buffer, &state);
        ui_text_history_break(&history);
        UI_TEXT_EDIT_STATE before = state;
        static const char* const pieces[4] = {"aa", "ab\n", "\xD8\xB3\xD9\x84", "a"};
        if ((r >> 16) % 3) ui_text_edit_insert(&buffer, &state, pieces[(r >> 4) % 4], (u32)string_length(pieces[(r >> 4) % 4]));
        else ui_text_edit_delete(&buffer, &state, UI_TEXT_MOVE_NEXT);
        ui_text_history_record(&history, &buffer, before, state);
        if (history.count != history.position) return false;
        string_ncopy(copies[i + 1], memory, 199);
    }
    // Every state on the way back is one of the copies, in order.
    i32 at = 300;
    u32 undone = 0;
    while (ui_text_history_undo(&history, &buffer, &state)) {
        undone++;
        while (at >= 0 && !strings_equal(copies[at], memory)) at--;
        expect_to_be_true(at >= 0);
    }
    expect_to_be_true(undone > 200);
    while (ui_text_history_redo(&history, &buffer, &state)) {}
    expect_to_be_true(strings_equal(memory, copies[300]));
    ui_text_history_destroy(&history);
    return true;
}
//END Undo

//START Widgets
static struct UI_FONTS* g_fonts;
static LINEAR_ALLOCATOR g_arena;
static UI_CONTEXT g_context;
static TEST_POINTER g_pointer;
static char g_clipboard[256];

static Vector2 measure(void* user_data, const UI_TEXT_DESC* text, f32 max_width) {
    (void)user_data;
    return ui_text_box_measure(g_fonts, text, 1.0f, max_width, &g_arena);
}

static void query(void* user_data, UI_TEXT_QUERY* q) {
    (void)user_data;
    ui_text_box_query(g_fonts, q, 1.0f, &g_arena);
}

static void clipboard_set(void* user_data, const char* text, u32 length) {
    (void)user_data;
    string_ncopy(g_clipboard, text, length < 255 ? length : 255);
    g_clipboard[length < 255 ? length : 255] = 0;
}

static void widgets_begin(void) {
    g_fonts = fonts_make();
    linear_allocator_create(512 * 1024, 0, &g_arena);
    UI_CONFIG config = {.measure_text = measure, .text_query = query, .clipboard_set = clipboard_set};
    ui_context_create(&config, &g_context);
    ui_context_set_current(&g_context);
    g_pointer = (TEST_POINTER){.pointer_present = true, .delta_time = 1.0f};  // slow frames: no accidental double clicks
}

static void widgets_end(void) {
    ui_context_destroy(&g_context);
    linear_allocator_destroy(&g_arena);
    fonts_done(g_fonts);
}

static void type(const char* text) {
    for (; *text; ++text) ui_event_char((u32)(u8)*text);
}

static char g_text[512];
static u32 g_result;

static UI_BOX* area_frame(void) {
    test_pointer_set(&g_pointer);
    ui_begin_frame(300, 400);
    g_result = ui_text_area("area", g_text, sizeof(g_text), 120.0f);
    UI_BOX* box = ui_last_box();
    ui_end_frame();
    return box;
}

static void press_at(f32 x, f32 y, UI_BOX* (*frame)(void)) {
    g_pointer.pointer = (Vector2){{{x, y}}};
    frame();
    g_pointer.pointer_down = true;
    frame();
    g_pointer.pointer_down = false;
    frame();
}

// As a field for a new name does.
static u8 ui_text_focus_all_replaces(void) {
    widgets_begin();
    string_ncopy(g_text, "Old name", 511);
    UI_BOX* box = area_frame();
    ui_text_focus_all(box);
    expect_should_be(box->id, ui_focus_get());
    expect_should_be(8u, g_context.focus_edit.cursor);
    expect_should_be(0u, g_context.focus_edit.anchor);
    area_frame();
    type("New");
    area_frame();
    expect_to_be_true(strings_equal(g_text, "New"));
    // Without typing, a key such as End keeps it.
    string_ncopy(g_text, "Old name", 511);
    ui_focus_set(UI_ID_NONE);
    ui_text_focus_all(area_frame());
    ui_event_key(UI_KEY_END, 0);
    type("r");
    area_frame();
    expect_to_be_true(strings_equal(g_text, "Old namer"));
    widgets_end();
    return true;
}

static u8 ui_text_area_editing(void) {
    widgets_begin();
    string_ncopy(g_text, "", 511);
    area_frame();
    UI_BOX* box = area_frame();
    press_at(20.0f, 20.0f, area_frame);
    expect_should_be(box->id, ui_focus_get());

    type("first");
    ui_event_key(UI_KEY_ENTER, 0);
    type("second line");
    area_frame();
    expect_to_be_true(strings_equal(g_text, "first\nsecond line"));
    expect_should_be((u32)UI_TEXT_INPUT_CHANGED, g_result);

    // Up from the end of the second line: the end of the shorter one. Down again: back to the same x.
    ui_event_key(UI_KEY_UP, 0);
    area_frame();
    expect_should_be(5u, g_context.focus_edit.cursor);
    ui_event_key(UI_KEY_DOWN, 0);
    area_frame();
    expect_should_be(17u, g_context.focus_edit.cursor);
    ui_event_key(UI_KEY_HOME, 0);
    area_frame();
    expect_should_be(6u, g_context.focus_edit.cursor);
    ui_event_key(UI_KEY_HOME, UI_MODIFIER_SHORTCUT);
    area_frame();
    expect_should_be(0u, g_context.focus_edit.cursor);
    ui_event_key(UI_KEY_END, UI_MODIFIER_SHIFT);
    ui_event_key(UI_KEY_C, UI_MODIFIER_SHORTCUT);
    area_frame();
    expect_to_be_true(strings_equal(g_clipboard, "first"));

    // Ctrl+Enter submits. Undo and redo.
    ui_event_key(UI_KEY_ENTER, UI_MODIFIER_SHORTCUT);
    area_frame();
    expect_should_be((u32)UI_TEXT_INPUT_SUBMITTED, g_result);
    ui_event_key(UI_KEY_Z, UI_MODIFIER_SHORTCUT);
    area_frame();
    expect_to_be_true(strings_equal(g_text, "first\nsecond "));
    ui_event_key(UI_KEY_Y, UI_MODIFIER_SHORTCUT);
    area_frame();
    expect_to_be_true(strings_equal(g_text, "first\nsecond line"));

    // New lines at the end scroll the caret into view, and the start again.
    ui_event_key(UI_KEY_END, UI_MODIFIER_SHORTCUT);
    for (u32 i = 0; i < 10; ++i) ui_event_key(UI_KEY_ENTER, 0);
    area_frame();
    box = area_frame();
    expect_to_be_true(box->content_size[UI_AXIS_Y] > 300.0f);
    f32 view = box->rect.h - box->style.border_width * 2.0f - box->layout.padding.top - box->layout.padding.bottom;
    expect_to_be_true(yabs(box->scroll[UI_AXIS_Y] - (box->content_size[UI_AXIS_Y] - view)) < 1.0f);
    ui_event_key(UI_KEY_HOME, UI_MODIFIER_SHORTCUT);
    area_frame();
    expect_float_to_be(0.0f, area_frame()->scroll[UI_AXIS_Y]);
    // Pages go by what is visible, and stop at the end.
    ui_event_key(UI_KEY_PAGE_DOWN, 0);
    area_frame();
    expect_to_be_true(g_context.focus_edit.cursor > 0u);
    for (u32 i = 0; i < 10; ++i) ui_event_key(UI_KEY_PAGE_DOWN, 0);
    area_frame();
    expect_should_be((u32)string_length(g_text), g_context.focus_edit.cursor);
    widgets_end();
    return true;
}

static u8 ui_text_area_wrapped_lines(void) {
    widgets_begin();
    // Wraps without spaces, also in Chinese. Arrow keys go through what is shown, not the paragraphs.
    string_ncopy(g_text, "一二三四五六七八九十一二三四五六七八九十一二三四五六七八九十", 511);
    area_frame();
    UI_BOX* box = area_frame();
    expect_to_be_true(box->content_size[UI_AXIS_Y] > 50.0f);
    press_at(20.0f, 20.0f, area_frame);
    ui_event_key(UI_KEY_HOME, UI_MODIFIER_SHORTCUT);
    ui_event_key(UI_KEY_DOWN, 0);
    area_frame();
    u32 second = g_context.focus_edit.cursor;
    expect_to_be_true(second > 0 && second % 3 == 0 && second < 90);
    ui_event_key(UI_KEY_UP, 0);
    area_frame();
    expect_should_be(0u, g_context.focus_edit.cursor);
    widgets_end();
    return true;
}

static u8 ui_text_multi_click(void) {
    widgets_begin();
    g_pointer.delta_time = 0.05f;
    string_ncopy(g_text, "alpha beta\nsecond", 511);
    area_frame();
    area_frame();
    for (u32 click = 1; click <= 4; ++click) {
        press_at(16.0f, 20.0f, area_frame);
        u32 start, end;
        b8 selected = ui_text_edit_selection(&g_context.focus_edit, &start, &end);
        // A caret, the word, the paragraph, a caret again.
        if (click == 1 || click == 4) expect_to_be_false(selected);
        if (click == 2) expect_to_be_true(selected && start == 0 && end == 5);
        if (click == 3) expect_to_be_true(selected && start == 0 && end == 10);
    }
    // Wait past double-click window so press_count resets before testing underscored words.
    g_pointer.delta_time = 1.0f;
    area_frame();
    g_pointer.delta_time = 0.05f;
    string_ncopy(g_text, "on_update_tick(dt)", 511);
    area_frame();
    area_frame();
    press_at(16.0f, 20.0f, area_frame);
    press_at(16.0f, 20.0f, area_frame);
    u32 ustart = 0, uend = 0;
    expect_to_be_true(ui_text_edit_selection(&g_context.focus_edit, &ustart, &uend));
    expect_should_be(0u, ustart);
    expect_should_be(14u, uend);
    widgets_end();
    return true;
}

static u8 ui_text_touch(void) {
    widgets_begin();
    g_pointer.pointer_is_touch = true;
    g_pointer.delta_time = 0.05f;
    string_ncopy(g_text, "one two\n2\n3\n4\n5\n6\n7\n8\n9", 511);
    area_frame();
    UI_BOX* box = area_frame();
    // Dragging scrolls, without focus or a click.
    g_pointer.pointer = (Vector2){{{20.0f, 100.0f}}};
    g_pointer.pointer_down = true;
    area_frame();
    for (u32 i = 0; i < 8; ++i) {
        g_pointer.pointer.y -= 8.0f;
        area_frame();
    }
    g_pointer.pointer_down = false;
    for (u32 i = 0; i < 60; ++i) area_frame();  // until it has stopped
    box = area_frame();
    expect_to_be_true(box->scroll[UI_AXIS_Y] > 20.0f);
    expect_should_be(UI_ID_NONE, ui_focus_get());
    // A tap puts the caret there.
    box->scroll[UI_AXIS_Y] = 0.0f;
    g_pointer.pointer_present = false;
    area_frame();
    g_pointer.pointer_present = true;
    press_at(20.0f, 20.0f, area_frame);
    expect_should_be(box->id, ui_focus_get());
    expect_to_be_false(ui_text_edit_selection(&g_context.focus_edit, 0, 0));
    // A long press selects the word.
    g_pointer.pointer_down = true;
    for (u32 i = 0; i < 20; ++i) area_frame();
    u32 start, end;
    expect_to_be_true(ui_text_edit_selection(&g_context.focus_edit, &start, &end));
    expect_to_be_true(start == 0 && end == 3);
    g_pointer.pointer_down = false;
    area_frame();
    expect_to_be_true(ui_text_edit_selection(&g_context.focus_edit, 0, 0));
    widgets_end();
    return true;
}

static u8 ui_text_composition(void) {
    widgets_begin();
    string_ncopy(g_text, "ab", 511);
    area_frame();
    area_frame();
    press_at(280.0f, 20.0f, area_frame);
    ui_event_composition("ni", 2, 2);
    UI_BOX* box = area_frame();
    // Shown, but not in the text.
    expect_to_be_true(strings_equal(g_text, "ab"));
    expect_should_be(4u, box->text_length);
    expect_should_be(1u, box->run_count);
    expect_should_be(2u, box->runs[0].start);
    ui_event_composition(0, 0, 0);
    ui_event_char(0x4F60);
    box = area_frame();
    expect_to_be_true(strings_equal(g_text, "ab\xE4\xBD\xA0"));
    expect_should_be(0u, box->run_count);
    UI_TEXT_INPUT_REQUEST request;
    expect_to_be_true(ui_text_input_request_get(&request));
    expect_to_be_true(request.is_multiline);
    ui_text_input_cancelled();

    // Losing focus or a click keeps what was composed, and tells the input method.
    ui_event_composition("xy", 2, 2);
    area_frame();
    expect_to_be_false(ui_text_input_cancelled());
    ui_focus_set(UI_ID_NONE);
    area_frame();
    expect_to_be_true(strings_equal(g_text, "ab\xE4\xBD\xA0xy"));
    expect_to_be_true(ui_text_input_cancelled());
    press_at(280.0f, 20.0f, area_frame);
    ui_event_composition("z", 1, 1);
    area_frame();
    press_at(12.0f, 20.0f, area_frame);
    expect_to_be_true(strings_equal(g_text, "ab\xE4\xBD\xA0xyz"));
    expect_to_be_true(ui_text_input_cancelled());
    expect_should_be(0u, g_context.focus_edit.cursor);

    // An on-screen keyboard over the caret moves everything up. A notch moves panels in.
    area_frame();
    f32 before = box->rect.y;
    UI_DRAW_LIST list;
    ui_draw_list_create(1024, &list);
    UI_DRAW_CONFIG draw = {.fonts = g_fonts, .text_arena = &g_arena, .viewport_width = 300, .viewport_height = 400, .scale = 1.0f};
    ui_draw_build(&g_context, &draw, &list);
    ui_keyboard_inset_set(390.0f);
    area_frame();
    expect_to_be_true(box->rect.y < before - 10.0f);
    ui_keyboard_inset_set(0.0f);
    ui_safe_area_set((UI_EDGES){30.0f, 20.0f, 0.0f, 0.0f});
    area_frame();
    expect_float_to_be(20.0f, box->rect.y);
    expect_float_to_be(30.0f, box->rect.x);
    ui_draw_list_destroy(&list);
    widgets_end();
    return true;
}

static f32 g_number, g_other_number, g_other_step = 1.0f;
static b8 g_number_changed;
static u32 g_edits_started, g_edits_committed;

static UI_BOX* g_other_box;

static UI_BOX* number_frame(void) {
    test_pointer_set(&g_pointer);
    ui_begin_frame(300, 400);
    ui_number_input("other", &g_other_number, 0.0f, 0.0f, g_other_step);
    g_other_box = ui_last_box();
    g_number_changed = ui_number_input("number", &g_number, 0.0f, 10.0f, 0.25f);
    UI_BOX* box = ui_last_box();
    const UI_SIGNAL signal = ui_box_signal(box);
    g_edits_started += signal.edit_started;
    g_edits_committed += signal.edit_committed;
    ui_end_frame();
    return box;
}

static u8 ui_number_input_test(void) {
    f64 parsed = 0.0;
    expect_to_be_true(ui_number_parse(" -12,5 ", &parsed) && parsed == -12.5);
    expect_to_be_true(ui_number_parse("\xD9\xA1\xD9\xA2\xD9\xAB\xD9\xA5", &parsed) && parsed == 12.5);  // Arabic digits
    expect_to_be_false(ui_number_parse("1x", &parsed));
    expect_to_be_false(ui_number_parse("", &parsed));

    widgets_begin();
    g_number = 2.0f;
    g_other_number = 7.0f;
    g_edits_started = g_edits_committed = 0;
    number_frame();
    UI_BOX* box = number_frame();
    expect_to_be_true(strings_equal(box->text, "2.00"));
    f32 y = box->rect.y + box->rect.h * 0.5f, other_y = box->rect.y - box->rect.h * 0.5f;

    // Dragging 20 units is 5 steps, and doesn't start typing.
    g_pointer.pointer = (Vector2){{{100.0f, y}}};
    number_frame();
    g_pointer.pointer_down = true;
    number_frame();
    g_pointer.pointer.x = 120.0f;
    number_frame();
    expect_to_be_true(g_number_changed);
    expect_float_to_be(3.25f, g_number);
    // The whole drag is one edit: one step to undo.
    g_pointer.pointer.x = 124.0f;
    number_frame();
    g_pointer.pointer.x = 120.0f;
    number_frame();
    expect_should_be(1u, g_edits_started);
    expect_should_be(0u, g_edits_committed);
    g_pointer.pointer_down = false;
    number_frame();
    number_frame();
    expect_should_be(1u, g_edits_started);
    expect_should_be(1u, g_edits_committed);
    expect_should_be(UI_ID_NONE, ui_focus_get());

    // 20 steps of 0.01 are 0.2, not 0.19999999 as with the step's f32.
    g_other_number = 0.0f;
    g_other_step = 0.01f;
    g_pointer.pointer = (Vector2){{{100.0f, other_y}}};
    number_frame();
    g_pointer.pointer_down = true;
    number_frame();
    g_pointer.pointer.x = 180.0f;
    number_frame();
    expect_to_be_true(g_other_number == 0.2f);
    g_pointer.pointer_down = false;
    number_frame();
    number_frame();
    g_other_number = 7.0f;
    g_other_step = 1.0f;

    // A click selects it all; typing counts when it is entered, within the limits.
    press_at(100.0f, y, number_frame);
    type("4,5");
    number_frame();
    expect_float_to_be(3.25f, g_number);
    ui_event_key(UI_KEY_ENTER, 0);
    number_frame();
    expect_float_to_be(4.5f, g_number);
    ui_event_key(UI_KEY_UP, 0);
    number_frame();
    expect_float_to_be(4.75f, g_number);
    type("99");
    ui_event_key(UI_KEY_ENTER, 0);
    number_frame();
    expect_float_to_be(10.0f, g_number);
    type("junk");
    ui_event_key(UI_KEY_ENTER, 0);
    number_frame();
    expect_float_to_be(10.0f, g_number);
    // Escape forgets what was typed.
    type("1");
    ui_event_key(UI_KEY_ESCAPE, 0);
    box = number_frame();
    expect_float_to_be(10.0f, g_number);
    number_frame();
    expect_to_be_true(strings_equal(number_frame()->text, "10.00"));

    // Leaving it for another number input, which is built before it, enters it.
    press_at(100.0f, y, number_frame);
    type("6");
    number_frame();
    press_at(100.0f, other_y, number_frame);
    number_frame();
    expect_float_to_be(6.0f, g_number);
    expect_float_to_be(7.0f, g_other_number);

    ui_focus_set(UI_ID_NONE);
    number_frame();
    // More decimals than the step has are shown, up to three: 0.75 isn't 0.8. What is only looked at stays as it is.
    static const struct { f32 number; const char* text; } shown[] = {{0.75f, "0.75"}, {2.0f, "2"}, {0.125f, "0.125"}, {1.0f / 3.0f, "0.333"}, {44.99999f, "45"}, {-0.00001f, "0"}, {-1.5f, "-1.5"}, {1.0f / 3.0f, "0.333"}};
    for (u32 i = 0; i < sizeof(shown) / sizeof(shown[0]); ++i) {
        g_other_number = shown[i].number;
        number_frame();
        expect_to_be_true(strings_equal(g_other_box->text, shown[i].text));
    }
    press_at(100.0f, other_y, number_frame);
    ui_event_key(UI_KEY_ENTER, 0);
    number_frame();
    press_at(100.0f, y, number_frame);
    number_frame();
    expect_to_be_true(g_other_number == 1.0f / 3.0f);
    widgets_end();
    return true;
}

static u32 g_link;

static UI_BOX* rich_frame(void) {
    test_pointer_set(&g_pointer);
    ui_begin_frame(400, 400);
    const UI_TEXT_SPAN spans[] = {{.text = "plain "}, {.text = "link", .link = 7}, {.text = " big", .font_size = 40.0f}};
    u32 link = ui_rich_text("rich", spans, 3);
    if (link) g_link = link;
    UI_BOX* box = ui_last_box();
    ui_text_selectable(ui_paragraph("select me"));
    ui_end_frame();
    return box;
}

static u8 ui_rich_text_and_selectable(void) {
    widgets_begin();
    g_link = 0;
    rich_frame();
    UI_BOX* box = rich_frame();
    expect_to_be_true(box->rect.h > 50.0f);  // as high as the big part
    UI_TEXT_QUERY caret = {.kind = UI_TEXT_QUERY_CARET, .text = ui_box_text_desc(box), .content_width = box->rect.w, .offset = 8};
    query(0, &caret);
    press_at(10.0f, box->rect.h * 0.6f, rich_frame);
    expect_should_be(0u, g_link);
    press_at(caret.x, box->rect.h * 0.6f, rich_frame);
    expect_should_be(7u, g_link);

    // Selected by dragging, and copied. A click that selects nothing gives the keyboard back.
    f32 y = box->rect.y + box->rect.h + 15.0f;
    g_pointer.pointer = (Vector2){{{0.0f, y}}};
    rich_frame();
    g_pointer.pointer_down = true;
    rich_frame();
    g_pointer.pointer.x = 390.0f;
    rich_frame();
    g_pointer.pointer_down = false;
    rich_frame();
    ui_event_key(UI_KEY_C, UI_MODIFIER_SHORTCUT);
    type("x");
    rich_frame();
    expect_to_be_true(strings_equal(g_clipboard, "select me"));
    press_at(30.0f, y, rich_frame);
    expect_should_be(UI_ID_NONE, ui_focus_get());
    widgets_end();
    return true;
}

static u8 ui_text_layout_lines(void) {
    g_fonts = fonts_make();
    linear_allocator_create(256 * 1024, 0, &g_arena);
    UI_TEXT_DESC text = {.text = "One long line of words that cannot fit", .font_size = 18.0f, .max_lines = 1};
    text.length = (u32)string_length(text.text);
    UI_TEXT_LAYOUT layout;
    expect_to_be_true(ui_text_box_layout(g_fonts, &text, UI_TEXT_ALIGN_START, 1.0f, 120.0f, &g_arena, &layout));
    expect_should_be(1u, layout.line_count);
    expect_to_be_true(layout.is_shortened);
    expect_to_be_true(layout.width <= 120.0f);
    expect_should_be(0x2026, layout.glyphs[layout.glyph_count - 1].codepoint);

    // Alignment moves the line; the caret goes with it.
    text = (UI_TEXT_DESC){.text = "ab", .length = 2, .font_size = 18.0f};
    ui_text_box_layout(g_fonts, &text, UI_TEXT_ALIGN_CENTER, 1.0f, 200.0f, &g_arena, &layout);
    f32 center = ui_text_layout_caret_x(&layout, 200.0f, 0);
    expect_to_be_true(yabs(center - (200.0f - layout.width) * 0.5f) <= 1.0f);
    ui_text_box_layout(g_fonts, &text, UI_TEXT_ALIGN_END, 1.0f, 200.0f, &g_arena, &layout);
    expect_to_be_true(yabs(ui_text_layout_caret_x(&layout, 200.0f, 2) - 200.0f) <= 1.0f);

    // A box as wide as its text holds it on one line at any scale, wherever the box is.
    const char* labels[] = {"English", "العربية", "中文", "Settings and more", "Notes ملاحظات 笔记"};
    for (u32 i = 0; i < 5; ++i) {
        for (f32 scale = 0.9f; scale < 3.1f; scale += 0.05f) {
            text = (UI_TEXT_DESC){.text = labels[i], .length = (u32)string_length(labels[i]), .font_size = 18.0f};
            f32 natural = ui_text_box_measure(g_fonts, &text, scale, 0.0f, &g_arena).x;
            for (f32 left = 0.0f; left < 3000.0f; left += 777.7f) {
                f32 right = left + 12.3f + natural + 12.3f;
                ui_text_box_layout(g_fonts, &text, UI_TEXT_ALIGN_START, scale, (right - left - 24.6f) * scale, &g_arena, &layout);
                expect_should_be(1u, layout.line_count);
            }
            linear_allocator_free_all(&g_arena);
        }
    }

    // Chinese punctuation doesn't start a line.
    text = (UI_TEXT_DESC){.text = "一二三四，五六", .length = 21, .font_size = 20.0f};
    ui_text_box_layout(g_fonts, &text, UI_TEXT_ALIGN_START, 1.0f, 82.0f, &g_arena, &layout);
    expect_should_be(2u, layout.line_count);
    expect_should_be(3u, layout.lines[0].count);

    // An empty text input has a line for the caret, and so does a newline at the end.
    text = (UI_TEXT_DESC){.text = "a\n", .length = 2, .font_size = 18.0f, .is_editable = true};
    ui_text_box_layout(g_fonts, &text, UI_TEXT_ALIGN_START, 1.0f, 200.0f, &g_arena, &layout);
    expect_should_be(2u, layout.line_count);
    expect_should_be(1u, ui_text_layout_line_at(&layout, 2));
    linear_allocator_destroy(&g_arena);
    fonts_done(g_fonts);
    return true;
}
//END Widgets

static u32 g_last_hit_font;
static void query_capture_font(void* user_data, UI_TEXT_QUERY* q) {
    if (q->kind == UI_TEXT_QUERY_HIT) g_last_hit_font = q->text.font;
    query(user_data, q);
}

static u32 g_styled_flags;
static u32 g_styled_font;
static UI_BOX* g_styled_box;
static UI_BOX* g_sibling_btn;
static UI_BOX* styled_area_frame(void) {
    test_pointer_set(&g_pointer);
    ui_begin_frame(300, 400);
    ui_column_begin("col");
    g_result = ui_text_area_styled("code", g_text, sizeof(g_text), 120.0f, g_styled_flags, g_styled_font);
    g_styled_box = ui_last_box();
    (void)ui_button("Next");
    g_sibling_btn = ui_last_box();
    ui_column_end();
    ui_end_frame();
    return g_styled_box;
}

static u8 ui_text_area_tab_and_styled_font(void) {
    g_fonts = fonts_make();
    linear_allocator_create(512 * 1024, 0, &g_arena);
    UI_CONFIG config = {.measure_text = measure, .text_query = query_capture_font, .clipboard_set = clipboard_set};
    ui_context_create(&config, &g_context);
    ui_context_set_current(&g_context);
    g_pointer = (TEST_POINTER){.pointer_present = true, .delta_time = 1.0f};

    // Styled font must be passed into UI_TEXT_QUERY_HIT on click (no font-mismatch mouse offset).
    string_ncopy(g_text, "hello world", 511);
    g_styled_flags = UI_BOX_FLAG_ACCEPT_TAB;
    g_styled_font = 7u;
    g_last_hit_font = 0u;
    styled_area_frame();
    press_at(24.0f, 20.0f, styled_area_frame);
    expect_should_be(7u, g_last_hit_font);
    expect_should_be(g_styled_box->id, ui_focus_get());

    // Tab inserts 4 spaces and keeps focus on the editor instead of moving to "Next".
    g_context.focus_edit = (UI_TEXT_EDIT_STATE){.cursor = 0, .anchor = 0};
    ui_event_key(UI_KEY_TAB, 0);
    styled_area_frame();
    expect_should_be(g_styled_box->id, ui_focus_get());
    expect_to_be_true(strings_equal(g_text, "    hello world"));

    // Shift+Tab unindents up to 4 spaces and keeps focus on the editor.
    ui_event_key(UI_KEY_TAB, UI_MODIFIER_SHIFT);
    styled_area_frame();
    expect_should_be(g_styled_box->id, ui_focus_get());
    expect_to_be_true(strings_equal(g_text, "hello world"));

    // Normal ui_text_area (without UI_BOX_FLAG_ACCEPT_TAB) still moves focus on Tab.
    g_styled_flags = 0u;
    g_styled_font = 0u;
    styled_area_frame();
    ui_focus_set(g_styled_box->id);
    styled_area_frame();
    ui_event_key(UI_KEY_TAB, 0);
    styled_area_frame();
    expect_should_be(g_sibling_btn->id, ui_focus_get());

    widgets_end();
    return true;
}

static u32 g_mono_font;
static UI_BOX* g_post_styled_code;
static UI_BOX* post_styled_code_frame(void) {
    test_pointer_set(&g_pointer);
    ui_begin_frame(420, 240);
    ui_column_begin("doc");
    UI_BOX* text = ui_text_selectable(ui_paragraph("iii_iii on_update_tick(dt)"));
    text->style.font = g_mono_font;
    g_post_styled_code = text;
    ui_column_end();
    ui_end_frame();
    return g_post_styled_code;
}

static char g_search_text[128];
static UI_BOX* g_post_styled_input;
static UI_BOX* post_styled_input_frame(void) {
    test_pointer_set(&g_pointer);
    ui_begin_frame(420, 240);
    ui_row_begin("search_row");
    (void)ui_text_input("search", g_search_text, sizeof(g_search_text));
    UI_BOX* field = ui_last_box();
    field->size[UI_AXIS_X] = UI_FIXED(260.0f);
    field->layout.padding.left = 36.0f;
    g_post_styled_input = field;
    ui_row_end();
    ui_end_frame();
    return g_post_styled_input;
}

static u8 ui_text_post_styled_hit_test(void) {
    g_fonts = fonts_make();
    g_mono_font = ui_fonts_family_add(g_fonts, &(UI_FONT_CONFIG){.name = "JetBrainsMono-Regular.ttf"});
    expect_to_be_true(g_mono_font != INVALID_ID && g_mono_font != 0);
    linear_allocator_create(512 * 1024, 0, &g_arena);
    UI_CONFIG config = {.measure_text = measure, .text_query = query_capture_font, .clipboard_set = clipboard_set};
    ui_context_create(&config, &g_context);
    ui_context_set_current(&g_context);
    g_pointer = (TEST_POINTER){.pointer_present = true, .delta_time = 0.05f};

    // 1. Help snippet pattern: ui_text_selectable(ui_paragraph(code)) followed by text->style.font = mono.
    const char* snippet = "iii_iii on_update_tick(dt)";
    post_styled_code_frame();
    post_styled_code_frame();
    UI_TEXT_QUERY q_caret = {
        .kind = UI_TEXT_QUERY_CARET,
        .text = {.text = snippet, .length = (u32)string_length(snippet), .font_size = g_post_styled_code->prev_text.font_size, .font = g_mono_font},
        .content_width = g_post_styled_code->prev_text.content_rect.w,
        .offset = 10u,
    };
    ui_text_box_query(g_fonts, &q_caret, 1.0f, &g_arena);
    g_last_hit_font = 0u;
    const f32 click_x = g_post_styled_code->prev_text.content_rect.x + q_caret.x;
    const f32 click_y = g_post_styled_code->prev_text.content_rect.y + q_caret.y + q_caret.height * 0.5f;
    press_at(click_x, click_y, post_styled_code_frame);
    expect_should_be(g_mono_font, g_last_hit_font);
    press_at(click_x, click_y, post_styled_code_frame);
    u32 start = 0, end = 0;
    expect_to_be_true(ui_text_edit_selection(&g_context.focus_edit, &start, &end));
    expect_should_be(8u, start);
    expect_should_be(22u, end);

    // 2. Search bar pattern: ui_text_input(...) followed by field->layout.padding.left = 36.0f.
    string_ncopy(g_search_text, "abcdefghij", sizeof(g_search_text) - 1);
    g_pointer.delta_time = 1.0f;
    post_styled_input_frame();
    post_styled_input_frame();
    UI_TEXT_QUERY q_in = {
        .kind = UI_TEXT_QUERY_CARET,
        .text = {.text = g_search_text, .length = (u32)string_length(g_search_text), .font_size = g_post_styled_input->prev_text.font_size, .font = g_post_styled_input->prev_text.font, .is_editable = true},
        .content_width = g_post_styled_input->prev_text.content_rect.w,
        .is_single_line = true,
        .offset = 3u,
    };
    ui_text_box_query(g_fonts, &q_in, 1.0f, &g_arena);
    const f32 in_x = g_post_styled_input->prev_text.content_rect.x + q_in.x;
    const f32 in_y = g_post_styled_input->prev_text.content_rect.y + g_post_styled_input->prev_text.content_rect.h * 0.5f;
    press_at(in_x, in_y, post_styled_input_frame);
    expect_should_be(g_post_styled_input->id, ui_focus_get());
    expect_should_be(3u, g_context.focus_edit.cursor);

    widgets_end();
    return true;
}

void ui_text_register_tests() {
    test_manager_register_test(ui_font_fallback, "UI font: fallback fonts, loaded when needed");
    test_manager_register_test(ui_font_exact_and_distance_field, "UI font: exact pictures and distance fields");
    test_manager_register_test(ui_font_atlas_full_and_rebuild, "UI font: full atlas, renderer rebuild");
    test_manager_register_test(ui_font_bitmap, "UI font: bitmap fonts");
    test_manager_register_test(ui_font_in_program, "UI font: fonts inside the program");
    test_manager_register_test(ui_text_layout_lines, "UI text: ellipsis, alignment, Chinese line breaks");
    test_manager_register_test(ui_text_history_changes, "UI text: undo and redo");
    test_manager_register_test(ui_text_history_random, "UI text: undo of random edits");
    test_manager_register_test(ui_text_area_editing, "UI text area: typing, moving, scrolling, undo");
    test_manager_register_test(ui_text_area_wrapped_lines, "UI text area: wrapped Chinese lines");
    test_manager_register_test(ui_text_area_tab_and_styled_font, "UI text area: ACCEPT_TAB indentation and styled font hit-testing");
    test_manager_register_test(ui_text_post_styled_hit_test, "UI text: post-styled font and padding hit-testing");
    test_manager_register_test(ui_text_multi_click, "UI text area: double and triple click");
    test_manager_register_test(ui_text_focus_all_replaces, "UI text field: focused with everything selected");
    test_manager_register_test(ui_text_touch, "UI text area: touch");
    test_manager_register_test(ui_text_composition, "UI text area: input method composition");
    test_manager_register_test(ui_number_input_test, "UI number input");
    test_manager_register_test(ui_rich_text_and_selectable, "UI rich text links, selectable text");
}
#endif  // YUI_YWMAA
