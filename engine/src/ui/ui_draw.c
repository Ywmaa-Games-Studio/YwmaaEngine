#include "ui_draw.h"
#include "ui_text_layout.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "memory/linear_allocator.h"

b8 ui_draw_list_create(u32 max_quads, UI_DRAW_LIST* out_list) {
    if (!out_list || max_quads == 0) return false;
    yzero_memory(out_list, sizeof(UI_DRAW_LIST));
    out_list->quad_capacity = max_quads;
    out_list->vertices = yallocate_aligned(sizeof(UI_VERTEX) * 4 * max_quads, 16, MEMORY_TAG_UI);
    // Worst case every quad starts a batch.
    out_list->batch_capacity = max_quads;
    out_list->batches = yallocate_aligned(sizeof(UI_DRAW_BATCH) * max_quads, 16, MEMORY_TAG_UI);
    return true;
}

void ui_draw_list_destroy(UI_DRAW_LIST* list) {
    if (!list) return;
    if (list->vertices) yfree(list->vertices);
    if (list->batches) yfree(list->batches);
    yzero_memory(list, sizeof(UI_DRAW_LIST));
}

void ui_draw_quad_indices(u32 quad, u32* out_indices) {
    // Vertices are top-left, bottom-right, bottom-left, top-right; same winding as UI text.
    u32 base = quad * 4;
    out_indices[0] = base + 2;
    out_indices[1] = base + 1;
    out_indices[2] = base + 0;
    out_indices[3] = base + 3;
    out_indices[4] = base + 0;
    out_indices[5] = base + 1;
}

//START Quads
static f32 floor_f(f32 v) {
    f32 t = (f32)(i32)v;
    return t > v ? t - 1.0f : t;
}

static f32 ceil_f(f32 v) {
    f32 t = (f32)(i32)v;
    return t < v ? t + 1.0f : t;
}

static b8 rects_equal(UI_RECT a, UI_RECT b) {
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

// The clip rectangle in whole pixels, inside the viewport. Empty means nothing is visible.
static UI_RECT scissor_from_clip(UI_RECT clip, f32 viewport_w, f32 viewport_h) {
    f32 x0 = floor_f(clip.x), y0 = floor_f(clip.y);
    f32 x1 = ceil_f(clip.x + clip.w), y1 = ceil_f(clip.y + clip.h);
    if (x0 < 0.0f) x0 = 0.0f;
    if (y0 < 0.0f) y0 = 0.0f;
    if (x1 > viewport_w) x1 = viewport_w;
    if (y1 > viewport_h) y1 = viewport_h;
    return (UI_RECT){x0, y0, x1 > x0 ? x1 - x0 : 0.0f, y1 > y0 ? y1 - y0 : 0.0f};
}

// Starts a new batch if the scissor changes or the texture conflicts. Returns the quad's vertices.
static UI_VERTEX* quad_push(UI_DRAW_LIST* list, TEXTURE_MAP* texture, UI_RECT scissor) {
    if (list->quad_count >= list->quad_capacity) {
        if (!list->overflowed) {
            PRINT_WARNING("UI: more than %u quads this frame; the rest are not drawn.", list->quad_capacity);
        }
        list->overflowed = true;
        return 0;
    }
    UI_DRAW_BATCH* batch = list->batch_count ? &list->batches[list->batch_count - 1] : 0;
    if (!batch || !rects_equal(batch->scissor, scissor) || (texture && batch->texture && batch->texture != texture)) {
        batch = &list->batches[list->batch_count++];
        batch->first_quad = list->quad_count;
        batch->quad_count = 0;
        batch->texture = texture;
        batch->scissor = scissor;
    } else if (texture && !batch->texture) {
        batch->texture = texture;
    }
    batch->quad_count++;
    return &list->vertices[(list->quad_count++) * 4];
}

static void quad_write(UI_VERTEX* v, f32 x0, f32 y0, f32 x1, f32 y1, f32 u0, f32 v0, f32 u1, f32 v1, Vector4 color, Vector4 params, Vector4 border_color) {
    f32 hw = (x1 - x0) * 0.5f, hh = (y1 - y0) * 0.5f;
    // top-left, bottom-right, bottom-left, top-right
    const f32 px[4] = {x0, x1, x0, x1}, py[4] = {y0, y1, y1, y0};
    const f32 tu[4] = {u0, u1, u0, u1}, tv[4] = {v0, v1, v1, v0};
    const f32 lx[4] = {-hw, hw, -hw, hw}, ly[4] = {-hh, hh, hh, -hh};
    for (u32 i = 0; i < 4; ++i) {
        v[i].position = (Vector2){{{px[i], py[i]}}};
        v[i].texcoord = (Vector2){{{tu[i], tv[i]}}};
        v[i].color = color;
        v[i].rect = (Vector4){{{lx[i], ly[i], hw, hh}}};
        v[i].params = params;
        v[i].border_color = border_color;
    }
}

static b8 rects_overlap(UI_RECT a, UI_RECT b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}
//END Quads

static UI_RECT rect_scale(UI_RECT r, f32 scale) {
    return (UI_RECT){r.x * scale, r.y * scale, r.w * scale, r.h * scale};
}

static void draw_box(UI_DRAW_LIST* list, const UI_BOX* box, f32 scale, UI_RECT scissor) {
    b8 has_border = box->style.border_width > 0.0f && box->style.border_color.a > 0.0f;
    if (box->style.background.a <= 0.0f && !has_border) return;
    UI_VERTEX* v = quad_push(list, 0, scissor);
    if (!v) return;
    UI_RECT rect = rect_scale(box->rect, scale);
    // A corner radius can't exceed half the shorter side.
    f32 radius = box->style.corner_radius * scale;
    f32 max_radius = (rect.w < rect.h ? rect.w : rect.h) * 0.5f;
    radius = radius > max_radius ? max_radius : (radius < 0.0f ? 0.0f : radius);
    Vector4 params = {{{radius, has_border ? box->style.border_width * scale : 0.0f, (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
    quad_write(v, rect.x, rect.y, rect.x + rect.w, rect.y + rect.h, 0.0f, 0.0f, 0.0f, 0.0f, box->style.background, params, box->style.border_color);
}

static void draw_text(UI_DRAW_LIST* list, const UI_DRAW_CONFIG* config, const UI_BOX* box, f32 scale, UI_RECT scissor) {
    if (!box->text || box->text_length == 0 || !config->font_for_size || !config->text_arena) return;
    // The font at its size in pixels; the layout below is in pixels too.
    FONT_DATA* font = config->font_for_size(config->font_user_data, box->style.font_size * scale);
    if (!font) return;

    f32 border = box->style.border_width;
    const UI_EDGES* pad = &box->layout.padding;
    f32 content_x = (box->rect.x + border + pad->left) * scale;
    f32 content_y = (box->rect.y + border + pad->top) * scale;
    f32 content_w = (box->rect.w - border * 2.0f - pad->left - pad->right) * scale;

    LINEAR_ALLOCATOR* arena = config->text_arena;
    u64 mark = arena->allocated;
    UI_TEXT_LAYOUT layout;
    if (ui_text_layout_compute(font, box->text, box->text_length, content_w > 0.0f ? content_w : 0.001f, arena, &layout) && layout.glyph_count) {
        arena->allocated = (arena->allocated + 7) & ~(u64)7;
        UI_TEXT_PLACED_GLYPH* placed = linear_allocator_allocate(arena, sizeof(UI_TEXT_PLACED_GLYPH) * layout.glyph_count);
        if (placed) {
            u32 count = ui_text_layout_place(&layout, content_w, placed, layout.glyph_count);
            Vector4 color = box->style.text_color.a > 0.0f ? box->style.text_color : (Vector4){{{1.0f, 1.0f, 1.0f, 1.0f}}};
            Vector4 params = {{{0.0f, 0.0f, (f32)UI_VERTEX_MODE_GLYPH, 0.0f}}};
            Vector4 none = {{{0.0f, 0.0f, 0.0f, 0.0f}}};
            f32 inv_w = 1.0f / (f32)font->atlas_size_x, inv_h = 1.0f / (f32)font->atlas_size_y;
            b8 flip_v = font->type == FONT_TYPE_BITMAP;  // bitmap atlases are stored bottom-up
            // Whole-pixel origin keeps glyphs sharp.
            f32 origin_x = floor_f(content_x + 0.5f), origin_y = floor_f(content_y + 0.5f);
            for (u32 i = 0; i < count; ++i) {
                const FONT_GLYPH* g = placed[i].glyph;
                f32 x0 = origin_x + floor_f(placed[i].x + 0.5f), y0 = origin_y + floor_f(placed[i].y + 0.5f);
                f32 x1 = x0 + g->width, y1 = y0 + g->height;
                UI_RECT quad = {x0, y0, x1 - x0, y1 - y0};
                if (!rects_overlap(quad, scissor)) continue;
                f32 u0 = g->x * inv_w, u1 = (g->x + g->width) * inv_w;
                f32 v0 = g->y * inv_h, v1 = (g->y + g->height) * inv_h;
                if (flip_v) {
                    v0 = 1.0f - v0;
                    v1 = 1.0f - v1;
                }
                UI_VERTEX* v = quad_push(list, &font->atlas, scissor);
                if (!v) break;
                quad_write(v, x0, y0, x1, y1, u0, v0, u1, v1, color, params, none);
            }
        }
    }
    arena->allocated = mark;
}

void ui_draw_build(UI_CONTEXT* context, const UI_DRAW_CONFIG* config, UI_DRAW_LIST* list) {
    if (!list) return;
    list->quad_count = 0;
    list->batch_count = 0;
    list->overflowed = false;
    if (!context || !config) return;
    f32 scale = config->scale > 0.0f ? config->scale : 1.0f;

    for (u32 i = 0; i < context->draw_order_count; ++i) {
        const UI_DRAW_ITEM* item = &context->draw_order[i];
        const UI_BOX* box = &context->boxes[item->box];
        UI_RECT scissor = scissor_from_clip(rect_scale(item->clip, scale), config->viewport_width, config->viewport_height);
        if (scissor.w <= 0.0f || scissor.h <= 0.0f || !rects_overlap(rect_scale(box->rect, scale), scissor)) continue;
        draw_box(list, box, scale, scissor);
        draw_text(list, config, box, scale, scissor);
    }
}
