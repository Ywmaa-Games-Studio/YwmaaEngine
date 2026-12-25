#ifdef YUI_YWMAA
#include "ui_text_layout_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <defines.h>
#include <core/ymemory.h>
#include <memory/linear_allocator.h>
#include <ui/ui_text_layout.h>

//START Fake font
// A bitmap font where every glyph is 10 wide (advance 10, quad 8x10), lines are 20 high.
// It covers ASCII, the Arabic block and Arabic Presentation Forms-B.
static UI_FONT g_font;
static UI_GLYPH g_glyphs[96 + 256 + 144 + 1];
static u8 g_arena_memory[256 * 1024];
static LINEAR_ALLOCATOR g_arena;

static void add_glyph(u32* count, i32 codepoint) {
    UI_GLYPH* g = &g_glyphs[(*count)++];
    yzero_memory(g, sizeof(UI_GLYPH));
    g->codepoint = codepoint;
    g->width = 8;
    g->height = 10;
    g->x_advance = 10;
}

static void fake_font_setup(void) {
    u32 count = 0;
    add_glyph(&count, -1);
    for (i32 c = 32; c < 128; ++c) add_glyph(&count, c);
    for (i32 c = 0x0600; c < 0x0700; ++c) add_glyph(&count, c);
    for (i32 c = 0xFE70; c < 0xFF00; ++c) add_glyph(&count, c);
    yzero_memory(&g_font, sizeof(UI_FONT));
    g_font.line_height = 20;
    g_font.glyphs = g_glyphs;
    g_font.glyph_count = count;
    g_font.tab_x_advance = 40;
    linear_allocator_create(sizeof(g_arena_memory), g_arena_memory, &g_arena);
}

static b8 layout(const char* text, f32 max_width, UI_TEXT_LAYOUT* out) {
    linear_allocator_free_all(&g_arena);
    u32 length = 0;
    while (text[length]) length++;
    return ui_text_layout_compute(&g_font, text, length, max_width, &g_arena, out);
}

// True if line `line`'s visual order matches `expected` (logical glyph indices).
static b8 visual_is(const UI_TEXT_LAYOUT* l, u32 line, const u32* expected, u32 count) {
    if (line >= l->line_count || l->lines[line].count != count) return false;
    for (u32 i = 0; i < count; ++i) {
        if (l->visual_order[l->lines[line].first + i] != expected[i]) return false;
    }
    return true;
}
//END Fake font

u8 ui_text_layout_latin() {
    fake_font_setup();
    UI_TEXT_LAYOUT l;
    expect_to_be_true(layout("abc def", 0, &l));
    expect_to_be_true(l.line_count == 1);
    expect_float_to_be(70.0f, l.width);
    expect_float_to_be(20.0f, l.height);
    u32 order[] = {0, 1, 2, 3, 4, 5, 6};
    expect_to_be_true(visual_is(&l, 0, order, 7));
    expect_to_be_false(l.lines[0].rtl);
    return true;
}

u8 ui_text_layout_wrapping() {
    fake_font_setup();
    UI_TEXT_LAYOUT l;
    // The space hangs at the end of the first line and isn't counted in its width.
    expect_to_be_true(layout("aaa bbb ccc", 70, &l));
    expect_to_be_true(l.line_count == 2);
    expect_to_be_true(l.lines[0].count == 8);
    expect_float_to_be(70.0f, l.lines[0].width);
    expect_float_to_be(30.0f, l.lines[1].width);
    expect_float_to_be(40.0f, l.height);

    // A word wider than the line breaks between glyphs.
    expect_to_be_true(layout("abcdef", 40, &l));
    expect_to_be_true(l.line_count == 2);
    expect_to_be_true(l.lines[0].count == 4);

    // Newlines end paragraphs; a trailing newline adds no line.
    expect_to_be_true(layout("ab\ncd\n", 0, &l));
    expect_to_be_true(l.line_count == 2);
    expect_float_to_be(20.0f, l.lines[1].width);
    return true;
}

u8 ui_text_layout_arabic_shaping() {
    fake_font_setup();
    UI_TEXT_LAYOUT l;
    // alef beh teh: isolated alef (doesn't join forward), initial beh, final teh.
    expect_to_be_true(layout("\xD8\xA7\xD8\xA8\xD8\xAA", 0, &l));
    expect_to_be_true(l.glyph_count == 3);
    expect_to_be_true(l.glyphs[0].codepoint == 0xFE8D);
    expect_to_be_true(l.glyphs[1].codepoint == 0xFE91);
    expect_to_be_true(l.glyphs[2].codepoint == 0xFE96);
    expect_to_be_true(l.lines[0].rtl);
    u32 order[] = {2, 1, 0};
    expect_to_be_true(visual_is(&l, 0, order, 3));

    // lam alef: one ligature glyph.
    expect_to_be_true(layout("\xD9\x84\xD8\xA7", 0, &l));
    expect_to_be_true(l.glyph_count == 1);
    expect_to_be_true(l.glyphs[0].codepoint == 0xFEFB);

    // A mark (fatha) has no advance and sits on its base.
    expect_to_be_true(layout("\xD8\xA8\xD9\x8E", 0, &l));
    expect_to_be_true(l.glyph_count == 2);
    expect_to_be_true(l.glyphs[1].flags & UI_TEXT_GLYPH_FLAG_MARK);
    expect_to_be_true(l.glyphs[1].base == 0);
    expect_float_to_be(10.0f, l.width);
    return true;
}

u8 ui_text_layout_bidi() {
    fake_font_setup();
    UI_TEXT_LAYOUT l;
    // LTR paragraph with an Arabic word: the word is reversed in place.
    expect_to_be_true(layout("abc \xD8\xA7\xD8\xA8\xD8\xAA", 0, &l));
    expect_to_be_false(l.lines[0].rtl);
    u32 mixed[] = {0, 1, 2, 3, 6, 5, 4};
    expect_to_be_true(visual_is(&l, 0, mixed, 7));

    // RTL paragraph with a number: digits keep their order, at the visual left.
    expect_to_be_true(layout("\xD8\xA7\xD8\xA8\xD8\xAA 123", 0, &l));
    expect_to_be_true(l.lines[0].rtl);
    u32 number[] = {4, 5, 6, 3, 2, 1, 0};
    expect_to_be_true(visual_is(&l, 0, number, 7));

    // RTL paragraph with an English word: the word keeps its order.
    expect_to_be_true(layout("\xD8\xA7\xD8\xA8 ok \xD8\xAA", 0, &l));
    u32 word[] = {6, 5, 3, 4, 2, 1, 0};
    expect_to_be_true(visual_is(&l, 0, word, 7));

    // Brackets are mirrored in right-to-left text only, also around a number, but not inside an English part.
    expect_to_be_true(layout("\xD8\xA7 (1) a(b)c", 0, &l));
    expect_to_be_true(l.glyphs[2].glyph->codepoint == ')' && l.glyphs[4].glyph->codepoint == '(');
    expect_to_be_true(l.glyphs[7].glyph->codepoint == '(' && l.glyphs[9].glyph->codepoint == ')');
    expect_to_be_true(layout("(a)", 0, &l));
    expect_to_be_true(l.glyphs[0].glyph->codepoint == '(');

    // A direction mark sets the paragraph's direction. It has no glyph and no width.
    expect_to_be_true(layout("abc", 0, &l));
    const f32 width = l.lines[0].width;
    expect_to_be_true(layout("\xE2\x80\x8F" "abc", 0, &l));
    expect_to_be_true(l.lines[0].rtl);
    expect_float_to_be(width, l.lines[0].width);
    expect_to_be_true(!l.glyphs[0].glyph && l.glyphs[1].glyph);
    expect_to_be_true(layout("\xE2\x80\x8E" "\xD8\xA7\xD8\xA8", 0, &l));
    expect_to_be_false(l.lines[0].rtl);

    // Each paragraph has its own direction.
    expect_to_be_true(layout("abc\n\xD8\xA7\xD8\xA8", 0, &l));
    expect_to_be_true(l.line_count == 2);
    expect_to_be_false(l.lines[0].rtl);
    expect_to_be_true(l.lines[1].rtl);
    return true;
}

u8 ui_text_layout_placement() {
    fake_font_setup();
    UI_TEXT_LAYOUT l;
    UI_TEXT_PLACED_GLYPH placed[16];
    // RTL text starts at the right edge of the box.
    expect_to_be_true(layout("\xD8\xA7\xD8\xA8\xD8\xAA", 0, &l));
    u32 count = ui_text_layout_place(&l, 200, placed, 16);
    expect_to_be_true(count == 3);
    expect_float_to_be(170.0f, placed[0].x);
    expect_float_to_be(190.0f, placed[2].x);
    expect_to_be_true(placed[2].glyph->codepoint == 0xFE8D);  // alef is rightmost

    // A wrapped RTL line with a hanging space still ends at the right edge.
    expect_to_be_true(layout("\xD8\xA7\xD8\xA8 \xD8\xAA\xD8\xAB", 25, &l));
    expect_to_be_true(l.line_count == 2);
    count = ui_text_layout_place(&l, 100, placed, 16);
    expect_to_be_true(count == 4);
    expect_float_to_be(80.0f, placed[0].x);
    expect_float_to_be(90.0f, placed[1].x);
    expect_float_to_be(20.0f, placed[2].y);  // second line
    return true;
}

void ui_text_layout_register_tests() {
    test_manager_register_test(ui_text_layout_latin, "UI text: latin line");
    test_manager_register_test(ui_text_layout_wrapping, "UI text: wrapping");
    test_manager_register_test(ui_text_layout_arabic_shaping, "UI text: Arabic shaping");
    test_manager_register_test(ui_text_layout_bidi, "UI text: bidi order");
    test_manager_register_test(ui_text_layout_placement, "UI text: placement");
}
#endif  // YUI_YWMAA
