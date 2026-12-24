#include "ui_text_box.h"

#include "memory/linear_allocator.h"

#define UI_TEXT_DEFAULT_SIZE 16.0f

static f32 size_or(f32 size, f32 fallback) { return size > 0.0f ? size : fallback; }

static void arena_reserve(LINEAR_ALLOCATOR* arena, u64 bytes) {
    if (arena->allocated || bytes <= arena->total_size || !arena->owns_memory) return;
    linear_allocator_destroy(arena);
    linear_allocator_create(bytes + bytes / 2, 0, arena);
}

b8 ui_text_box_layout(struct UI_FONTS* fonts, const UI_TEXT_DESC* text, u32 align, f32 scale, f32 max_width, LINEAR_ALLOCATOR* arena, UI_TEXT_LAYOUT* out_layout) {
    f32 font_size = size_or(text->font_size, UI_TEXT_DEFAULT_SIZE);
    UI_TEXT_PARAMS params = {
        .font = ui_fonts_get(fonts, text->font, font_size * scale), .max_width = max_width, .max_lines = text->max_lines,
        .align = (E_UI_TEXT_ALIGN)align, .is_editable = text->is_editable};
    if (!params.font) return false;
    arena_reserve(arena, ui_text_layout_scratch_size(text->length) + sizeof(UI_TEXT_FONT_RUN) * text->run_count + 16);
    if (text->run_count) {
        UI_TEXT_FONT_RUN* runs = linear_allocator_allocate(arena, sizeof(UI_TEXT_FONT_RUN) * text->run_count);
        if (!runs) return false;
        for (u32 i = 0; i < text->run_count; ++i) {
            const UI_TEXT_RUN* run = &text->runs[i];
            b8 own_font = run->font || run->font_size > 0.0f;
            runs[i] = (UI_TEXT_FONT_RUN){run->start, run->end, own_font ? ui_fonts_get(fonts, run->font ? run->font : text->font, size_or(run->font_size, font_size) * scale) : 0};
        }
        params.runs = runs;
        params.run_count = text->run_count;
    }
    return ui_text_layout_compute_params(&params, text->text ? text->text : "", text->text ? text->length : 0, arena, out_layout);
}

Vector2 ui_text_box_measure(struct UI_FONTS* fonts, const UI_TEXT_DESC* text, f32 scale, f32 max_width, LINEAR_ALLOCATOR* arena) {
    Vector2 size = {{{0.0f, 0.0f}}};
    u64 mark = arena->allocated;
    UI_TEXT_LAYOUT layout;
    if (ui_text_box_layout(fonts, text, UI_TEXT_ALIGN_START, scale, max_width * scale, arena, &layout)) {
        size = (Vector2){{{layout.width / scale, layout.height / scale}}};
    }
    arena->allocated = mark;
    return size;
}

b8 ui_text_box_prepare(struct UI_FONTS* fonts, const UI_TEXT_DESC* text, f32 scale, LINEAR_ALLOCATOR* arena) {
    u64 mark = arena->allocated;
    UI_TEXT_LAYOUT layout;
    b8 ok = ui_text_box_layout(fonts, text, UI_TEXT_ALIGN_START, scale, 0.0f, arena, &layout);
    for (u32 i = 0; ok && i < layout.glyph_count; ++i) {
        const UI_GLYPH* glyph = layout.glyphs[i].glyph;
        if (glyph && glyph->width > 0.0f) ok = ui_font_glyph_prepare(layout.glyphs[i].font, glyph);
    }
    arena->allocated = mark;
    return ok;
}

static f32 query_caret_x(const UI_TEXT_LAYOUT* layout, f32 container, u32 offset) {
    return ui_text_layout_caret_x(layout, container, offset);
}

void ui_text_box_query(struct UI_FONTS* fonts, UI_TEXT_QUERY* q, f32 scale, LINEAR_ALLOCATOR* arena) {
    u64 mark = arena->allocated;
    UI_TEXT_LAYOUT layout;
    f32 width = q->content_width * scale;
    if (!ui_text_box_layout(fonts, &q->text, q->align, scale, q->is_single_line ? 0.0f : (width > 0.0f ? width : 0.001f), arena, &layout)) {
        if (q->kind == UI_TEXT_QUERY_RUN) q->offset = 0;
        arena->allocated = mark;
        return;
    }
    f32 left = 0.0f, scroll = q->scroll * scale;
    f32 container = q->is_single_line ? ui_text_layout_scroll_window(&layout, width, &scroll, &left) : width;
    f32 x = left + q->x * scale, y = q->y * scale;
    u32 line = ui_text_layout_line_at(&layout, q->offset);
    switch (q->kind) {
        case UI_TEXT_QUERY_HIT:
            q->offset = ui_text_layout_hit(&layout, container, x, q->is_single_line ? 0.0f : y);
            break;
        case UI_TEXT_QUERY_CARET:
            q->x = (query_caret_x(&layout, container, q->offset) - left) / scale;
            q->y = layout.line_count ? layout.lines[line].y / scale : 0.0f;
            q->height = (layout.line_count ? layout.lines[line].height : layout.line_height) / scale;
            break;
        case UI_TEXT_QUERY_LINE: {
            i32 target = (i32)line + q->line_delta;
            if (target < 0) q->offset = 0;
            else if (target >= (i32)layout.line_count) q->offset = layout.text_length;
            else q->offset = ui_text_layout_hit_line(&layout, container, (u32)target, x);
        } break;
        case UI_TEXT_QUERY_LINE_START:
            ui_text_layout_line_range(&layout, line, &q->offset, 0);
            break;
        case UI_TEXT_QUERY_LINE_END:
            ui_text_layout_line_range(&layout, line, 0, &q->offset);
            break;
        case UI_TEXT_QUERY_RUN: {
            u32 glyph = ui_text_layout_glyph_at(&layout, container, x, y);
            q->offset = glyph == INVALID_ID ? 0 : layout.glyphs[glyph].run;
        } break;
    }
    arena->allocated = mark;
}
