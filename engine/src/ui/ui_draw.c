#include "ui_draw.h"
#include "ui_paint.h"
#include "ui_text_layout.h"
#include "math/ymath.h"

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

static b8 has_nine_slice(const UI_STYLE* s) {
    return s->texture && s->nine_slice_size.x > 0.0f && s->nine_slice_size.y > 0.0f &&
           (s->nine_slice.left > 0.0f || s->nine_slice.top > 0.0f || s->nine_slice.right > 0.0f || s->nine_slice.bottom > 0.0f);
}

static void draw_nine_slice(UI_DRAW_LIST* list, const UI_BOX* box, f32 scale, UI_RECT scissor) {
    const UI_STYLE* s = &box->style;
    UI_RECT r = rect_scale(box->rect, scale);
    Vector4 tint = s->background.a > 0.0f ? s->background : (Vector4){{{1.0f, 1.0f, 1.0f, 1.0f}}};
    Vector4 params = {{{0.0f, 0.0f, (f32)UI_VERTEX_MODE_IMAGE, 0.0f}}};
    Vector4 none = {{{0.0f, 0.0f, 0.0f, 0.0f}}};

    f32 sl = s->nine_slice.left * scale, sr = s->nine_slice.right * scale;
    f32 st = s->nine_slice.top * scale, sb = s->nine_slice.bottom * scale;
    if (sl + sr > r.w && sl + sr > 0.0f) {
        f32 k = r.w / (sl + sr);
        sl *= k;
        sr *= k;
    }
    if (st + sb > r.h && st + sb > 0.0f) {
        f32 k = r.h / (st + sb);
        st *= k;
        sb *= k;
    }

    UI_RECT uv = s->image_uv;
    if (uv.w <= 0.0f || uv.h <= 0.0f) uv = (UI_RECT){0.0f, 0.0f, 1.0f, 1.0f};
    f32 xs[4] = {r.x, r.x + sl, r.x + r.w - sr, r.x + r.w};
    f32 ys[4] = {r.y, r.y + st, r.y + r.h - sb, r.y + r.h};
    f32 us[4] = {uv.x, uv.x + uv.w * (s->nine_slice.left / s->nine_slice_size.x),
                 uv.x + uv.w * (1.0f - s->nine_slice.right / s->nine_slice_size.x), uv.x + uv.w};
    f32 vs[4] = {uv.y, uv.y + uv.h * (s->nine_slice.top / s->nine_slice_size.y),
                 uv.y + uv.h * (1.0f - s->nine_slice.bottom / s->nine_slice_size.y), uv.y + uv.h};

    for (u32 gy = 0; gy < 3; ++gy) {
        if (ys[gy + 1] <= ys[gy]) continue;
        for (u32 gx = 0; gx < 3; ++gx) {
            if (xs[gx + 1] <= xs[gx]) continue;
            UI_VERTEX* v = quad_push(list, (TEXTURE_MAP*)s->texture, scissor);
            if (!v) return;
            quad_write(v, xs[gx], ys[gy], xs[gx + 1], ys[gy + 1], us[gx], vs[gy], us[gx + 1], vs[gy + 1], tint, params, none);
        }
    }
}

static void draw_box(UI_DRAW_LIST* list, const UI_BOX* box, f32 scale, UI_RECT scissor) {
    if (has_nine_slice(&box->style)) {
        draw_nine_slice(list, box, scale, scissor);
        return;
    }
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

static void draw_image(UI_DRAW_LIST* list, const UI_BOX* box, f32 scale, UI_RECT scissor) {
    const UI_STYLE* s = &box->style;
    if (!s->texture) {
        draw_box(list, box, scale, scissor);
        return;
    }
    UI_VERTEX* v = quad_push(list, (TEXTURE_MAP*)s->texture, scissor);
    if (!v) return;
    UI_RECT r = rect_scale(box->rect, scale);
    UI_RECT uv = s->image_uv;
    if (uv.w <= 0.0f || uv.h <= 0.0f) uv = (UI_RECT){0.0f, 0.0f, 1.0f, 1.0f};
    Vector4 tint = s->background.a > 0.0f ? s->background : (Vector4){{{1.0f, 1.0f, 1.0f, 1.0f}}};
    Vector4 params = {{{0.0f, 0.0f, (f32)UI_VERTEX_MODE_IMAGE, 0.0f}}};
    Vector4 none = {{{0.0f, 0.0f, 0.0f, 0.0f}}};
    quad_write(v, r.x, r.y, r.x + r.w, r.y + r.h, uv.x, uv.y, uv.x + uv.w, uv.y + uv.h, tint, params, none);
}

static Vector4 text_color(const UI_BOX* box) {
    return box->style.text_color.a > 0.0f ? box->style.text_color : (Vector4){{{1.0f, 1.0f, 1.0f, 1.0f}}};
}

// Places a layout's glyphs in a container container_width wide at (origin_x, origin_y), pixels.
static void draw_layout_glyphs(UI_DRAW_LIST* list, LINEAR_ALLOCATOR* arena, const UI_TEXT_LAYOUT* layout, f32 container_width,
                               f32 origin_x, f32 origin_y, Vector4 color, UI_RECT scissor) {
    if (!layout->glyph_count) return;
    FONT_DATA* font = layout->font;
    arena->allocated = (arena->allocated + 7) & ~(u64)7;
    UI_TEXT_PLACED_GLYPH* placed = linear_allocator_allocate(arena, sizeof(UI_TEXT_PLACED_GLYPH) * layout->glyph_count);
    if (!placed) return;
    u32 count = ui_text_layout_place(layout, container_width, placed, layout->glyph_count);
    Vector4 params = {{{0.0f, 0.0f, (f32)UI_VERTEX_MODE_GLYPH, 0.0f}}};
    Vector4 none = {{{0.0f, 0.0f, 0.0f, 0.0f}}};
    f32 inv_w = 1.0f / (f32)font->atlas_size_x, inv_h = 1.0f / (f32)font->atlas_size_y;
    b8 flip_v = font->type == FONT_TYPE_BITMAP;  // bitmap atlases are stored bottom-up
    // Whole-pixel origin keeps glyphs sharp.
    origin_x = floor_f(origin_x + 0.5f);
    origin_y = floor_f(origin_y + 0.5f);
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

// A plain rectangle (selection, caret), pixels.
static void draw_solid(UI_DRAW_LIST* list, f32 x0, f32 y0, f32 x1, f32 y1, Vector4 color, UI_RECT scissor) {
    UI_RECT quad = {x0, y0, x1 - x0, y1 - y0};
    if (quad.w <= 0.0f || quad.h <= 0.0f || !rects_overlap(quad, scissor)) return;
    UI_VERTEX* v = quad_push(list, 0, scissor);
    if (!v) return;
    Vector4 params = {{{0.0f, 0.0f, (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
    Vector4 none = {{{0.0f, 0.0f, 0.0f, 0.0f}}};
    quad_write(v, x0, y0, x1, y1, 0.0f, 0.0f, 0.0f, 0.0f, color, params, none);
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

    // Keep button text inside the button box so narrow buttons never bleed outside.
    UI_RECT clip = scissor;
    if (box->role == UI_ROLE_BUTTON) {
        UI_RECT br = rect_scale(box->rect, scale);
        f32 cx0 = br.x > scissor.x ? br.x : scissor.x, cy0 = br.y > scissor.y ? br.y : scissor.y;
        f32 cx1 = br.x + br.w < scissor.x + scissor.w ? br.x + br.w : scissor.x + scissor.w;
        f32 cy1 = br.y + br.h < scissor.y + scissor.h ? br.y + br.h : scissor.y + scissor.h;
        if (cx1 <= cx0 || cy1 <= cy0) return;
        clip = (UI_RECT){floor_f(cx0), floor_f(cy0), ceil_f(cx1) - floor_f(cx0), ceil_f(cy1) - floor_f(cy0)};
    }

    LINEAR_ALLOCATOR* arena = config->text_arena;
    u64 mark = arena->allocated;
    UI_TEXT_LAYOUT layout;
    if (ui_text_layout_compute(font, box->text, box->text_length, content_w > 0.0f ? content_w : 0.001f, arena, &layout)) {
        draw_layout_glyphs(list, arena, &layout, content_w, content_x, content_y, text_color(box), clip);
    }
    arena->allocated = mark;
}

#define UI_CARET_BLINK_PERIOD 1.0f  // seconds: shown for the first half

// One line, scrolled inside the content box so the caret stays in view. The focused input also
// gets its selection and a blinking caret; its scroll is kept in the context for the next frame.
static void draw_text_input(UI_DRAW_LIST* list, const UI_DRAW_CONFIG* config, UI_CONTEXT* context, const UI_BOX* box, f32 scale, UI_RECT scissor) {
    if (!config->font_for_size || !config->text_arena) return;
    FONT_DATA* font = config->font_for_size(config->font_user_data, box->style.font_size * scale);
    if (!font) return;

    f32 border = box->style.border_width;
    const UI_EDGES* pad = &box->layout.padding;
    f32 content_x = (box->rect.x + border + pad->left) * scale;
    f32 content_y = (box->rect.y + border + pad->top) * scale;
    f32 content_w = (box->rect.w - border * 2.0f - pad->left - pad->right) * scale;
    f32 content_h = (box->rect.h - border * 2.0f - pad->top - pad->bottom) * scale;
    if (content_w <= 0.0f || content_h <= 0.0f) return;
    // Text doesn't spill into the padding: clip to the content box (whole pixels).
    UI_RECT content = {floor_f(content_x), floor_f(content_y), 0.0f, 0.0f};
    content.w = ceil_f(content_x + content_w) - content.x;
    content.h = ceil_f(content_y + content_h) - content.y;
    f32 cx0 = content.x > scissor.x ? content.x : scissor.x, cy0 = content.y > scissor.y ? content.y : scissor.y;
    f32 cx1 = content.x + content.w < scissor.x + scissor.w ? content.x + content.w : scissor.x + scissor.w;
    f32 cy1 = content.y + content.h < scissor.y + scissor.h ? content.y + content.h : scissor.y + scissor.h;
    if (cx1 <= cx0 || cy1 <= cy0) return;
    UI_RECT clip = {cx0, cy0, cx1 - cx0, cy1 - cy0};

    LINEAR_ALLOCATOR* arena = config->text_arena;
    u64 mark = arena->allocated;
    UI_TEXT_LAYOUT layout;
    if (!ui_text_layout_compute(font, box->text ? box->text : "", box->text_length, 0.0f, arena, &layout)) {
        arena->allocated = mark;
        return;
    }

    b8 focused = box->id != UI_ID_NONE && box->id == context->focused_id;
    f32 scroll = focused ? context->focus_scroll * scale : 0.0f;
    f32 left;
    f32 container = ui_text_layout_scroll_window(&layout, content_w, &scroll, &left);
    f32 caret_x = 0.0f;
    if (focused) {
        caret_x = ui_text_layout_caret_x(&layout, container, context->focus_edit.cursor);
        ui_text_layout_scroll_to_caret(&layout, content_w, caret_x, &scroll);
        container = ui_text_layout_scroll_window(&layout, content_w, &scroll, &left);
        context->focus_scroll = scroll / scale;
    }
    f32 origin_x = content_x - left;
    // Centre the line in the content box.
    f32 origin_y = content_y + (content_h - layout.line_height) * 0.5f;
    Vector4 color = text_color(box);

    if (focused) {
        u32 start, end;
        if (ui_text_edit_selection(&context->focus_edit, &start, &end)) {
            f32 spans[16];
            u32 span_count = ui_text_layout_selection_spans(&layout, container, start, end, spans, 8);
            Vector4 selection = {{{color.r, color.g, color.b, color.a * 0.3f}}};
            for (u32 i = 0; i < span_count; ++i) {
                draw_solid(list, floor_f(origin_x + spans[i * 2] + 0.5f), floor_f(origin_y + 0.5f), floor_f(origin_x + spans[i * 2 + 1] + 0.5f),
                           floor_f(origin_y + layout.line_height + 0.5f), selection, clip);
            }
        }
    }

    draw_layout_glyphs(list, arena, &layout, container, origin_x, origin_y, color, clip);

    f32 blink = context->caret_time - (f32)(i32)(context->caret_time / UI_CARET_BLINK_PERIOD) * UI_CARET_BLINK_PERIOD;
    if (focused && blink < UI_CARET_BLINK_PERIOD * 0.5f) {
        f32 width = floor_f(scale + 0.5f);
        width = width < 1.0f ? 1.0f : width;
        f32 x = floor_f(origin_x + caret_x + 0.5f);
        // Keep a caret at the very end inside the box.
        if (x + width > content.x + content.w) x = content.x + content.w - width;
        draw_solid(list, x, floor_f(origin_y + 0.5f), x + width, floor_f(origin_y + layout.line_height + 0.5f), color, clip);
    }
    arena->allocated = mark;
}

static void draw_focus_ring(UI_DRAW_LIST* list, const UI_BOX* box, f32 scale, Color color, UI_RECT scissor) {
    if (box->role == UI_ROLE_TEXT_INPUT || box->focus_t <= 0.01f) return;
    if (!(box->flags & UI_BOX_FLAG_FOCUSABLE)) return;
    if (color.a <= 0.0f) color = (Color){{{0.43f, 0.66f, 1.0f, 1.0f}}};
    color.a *= box->focus_t;
    f32 outset = 2.0f * scale;
    f32 bw = 2.0f * scale;
    UI_RECT r = rect_scale(box->rect, scale);
    r.x -= outset;
    r.y -= outset;
    r.w += outset * 2.0f;
    r.h += outset * 2.0f;
    if (!rects_overlap(r, scissor)) return;
    UI_VERTEX* v = quad_push(list, 0, scissor);
    if (!v) return;
    f32 radius = box->style.corner_radius * scale + outset;
    f32 max_radius = (r.w < r.h ? r.w : r.h) * 0.5f;
    radius = radius > max_radius ? max_radius : (radius < 0.0f ? 0.0f : radius);
    Vector4 fill = {{{0.0f, 0.0f, 0.0f, 0.0f}}};
    Vector4 params = {{{radius, bw, (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
    quad_write(v, r.x, r.y, r.x + r.w, r.y + r.h, 0.0f, 0.0f, 0.0f, 0.0f, fill, params, color);
}

static void draw_checkbox(UI_DRAW_LIST* list, const UI_DRAW_CONFIG* config, const UI_BOX* box, f32 scale, UI_RECT scissor) {
    f32 font_size = box->style.font_size > 0.0f ? box->style.font_size : 16.0f;
    f32 indicator = font_size * 1.05f * scale;
    f32 border = box->style.border_width * scale;
    f32 pad_l = box->layout.padding.left * scale;
    f32 pad_t = box->layout.padding.top * scale;
    f32 pad_b = box->layout.padding.bottom * scale;
    f32 content_h = box->rect.h * scale - border * 2.0f - pad_t - pad_b;
    f32 x0 = box->rect.x * scale + border + pad_l;
    f32 y0 = box->rect.y * scale + border + pad_t + (content_h - indicator) * 0.5f;

    // Outer box
    UI_VERTEX* v = quad_push(list, 0, scissor);
    if (v) {
        f32 radius = 4.0f * scale;
        f32 bw = (box->style.border_width > 0.0f ? box->style.border_width : 1.0f) * scale;
        Vector4 bg = box->style.background.a > 0.0f ? box->style.background : (Color){{{0.07f, 0.08f, 0.10f, 1.0f}}};
        Vector4 bc = box->style.border_color.a > 0.0f ? box->style.border_color : (Color){{{0.36f, 0.62f, 1.0f, 1.0f}}};
        Vector4 params = {{{radius, bw, (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
        quad_write(v, x0, y0, x0 + indicator, y0 + indicator, 0.0f, 0.0f, 0.0f, 0.0f, bg, params, bc);
    }
    // Inner check mark fill
    if (box->value.checked) {
        f32 inset = indicator * 0.22f;
        UI_VERTEX* cv = quad_push(list, 0, scissor);
        if (cv) {
            Vector4 check = box->style.border_color.a > 0.0f ? box->style.border_color : (Color){{{0.36f, 0.62f, 1.0f, 1.0f}}};
            Vector4 none = {{{0.0f, 0.0f, 0.0f, 0.0f}}};
            Vector4 params = {{{2.5f * scale, 0.0f, (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
            quad_write(cv, x0 + inset, y0 + inset, x0 + indicator - inset, y0 + indicator - inset, 0.0f, 0.0f, 0.0f, 0.0f, check, params, none);
        }
    }
    // Label text to the right of indicator
    if (box->text && box->text_length > 0 && config->font_for_size && config->text_arena) {
        FONT_DATA* font = config->font_for_size(config->font_user_data, font_size * scale);
        if (font) {
            f32 gap = 8.0f * scale;
            f32 tx = x0 + indicator + gap;
            f32 tw = (box->rect.x + box->rect.w - box->style.border_width - box->layout.padding.right) * scale - tx;
            if (box->size[UI_AXIS_X].kind == UI_SIZE_FIT) tw += 4.0f * scale;
            UI_RECT br = rect_scale(box->rect, scale);
            f32 cx0 = br.x > scissor.x ? br.x : scissor.x, cy0 = br.y > scissor.y ? br.y : scissor.y;
            f32 cx1 = br.x + br.w < scissor.x + scissor.w ? br.x + br.w : scissor.x + scissor.w;
            f32 cy1 = br.y + br.h < scissor.y + scissor.h ? br.y + br.h : scissor.y + scissor.h;
            UI_RECT clip = {floor_f(cx0), floor_f(cy0), ceil_f(cx1) - floor_f(cx0), ceil_f(cy1) - floor_f(cy0)};
            LINEAR_ALLOCATOR* arena = config->text_arena;
            u64 mark = arena->allocated;
            UI_TEXT_LAYOUT layout;
            if (cx1 > cx0 && cy1 > cy0 && ui_text_layout_compute(font, box->text, box->text_length, tw > 0.0f ? tw : 0.001f, arena, &layout)) {
                f32 ty = box->rect.y * scale + border + pad_t + (content_h - layout.height) * 0.5f;
                draw_layout_glyphs(list, arena, &layout, tw, tx, ty, text_color(box), clip);
            }
            arena->allocated = mark;
        }
    }
}

static void draw_slider(UI_DRAW_LIST* list, const UI_BOX* box, f32 scale, UI_RECT scissor) {
    UI_RECT r = rect_scale(box->rect, scale);
    f32 border = box->style.border_width * scale;
    f32 x0 = r.x + border + box->layout.padding.left * scale;
    f32 x1 = r.x + r.w - border - box->layout.padding.right * scale;
    f32 w = x1 - x0;
    if (w <= 0.0f) return;
    f32 cy = r.y + r.h * 0.5f;
    f32 track_h = 6.0f * scale;
    f32 thumb_r = 8.0f * scale;
    f32 range = box->value.max - box->value.min;
    f32 t = range > 0.0f ? (box->value.value - box->value.min) / range : 0.0f;
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    f32 usable_w = w - thumb_r * 2.0f;
    if (usable_w < 0.0f) usable_w = 0.0f;
    f32 thumb_cx = x0 + thumb_r + usable_w * t;

    Vector4 none = {{{0.0f, 0.0f, 0.0f, 0.0f}}};
    // Track
    UI_VERTEX* tv = quad_push(list, 0, scissor);
    if (tv) {
        Vector4 track_col = box->style.background.a > 0.0f ? box->style.background : (Color){{{0.06f, 0.07f, 0.09f, 1.0f}}};
        Vector4 params = {{{track_h * 0.5f, 0.0f, (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
        quad_write(tv, x0, cy - track_h * 0.5f, x1, cy + track_h * 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, track_col, params, none);
    }
    // Filled track
    if (thumb_cx > x0) {
        UI_VERTEX* fv = quad_push(list, 0, scissor);
        if (fv) {
            Vector4 fill_col = box->style.border_color.a > 0.0f ? box->style.border_color : (Color){{{0.30f, 0.56f, 0.96f, 1.0f}}};
            Vector4 params = {{{track_h * 0.5f, 0.0f, (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
            quad_write(fv, x0, cy - track_h * 0.5f, thumb_cx, cy + track_h * 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, fill_col, params, none);
        }
    }
    // Thumb
    UI_VERTEX* hv = quad_push(list, 0, scissor);
    if (hv) {
        Vector4 thumb_col = box->style.text_color.a > 0.0f ? box->style.text_color : (Color){{{0.94f, 0.96f, 1.0f, 1.0f}}};
        Vector4 params = {{{thumb_r, 0.0f, (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
        quad_write(hv, thumb_cx - thumb_r, cy - thumb_r, thumb_cx + thumb_r, cy + thumb_r, 0.0f, 0.0f, 0.0f, 0.0f, thumb_col, params, none);
    }
}

static void draw_scrollbar(UI_DRAW_LIST* list, const UI_CONTEXT* context, const UI_BOX* box, f32 scale, UI_RECT scissor) {
    if (!(box->flags & UI_BOX_FLAG_SCROLL_Y)) return;
    f32 border = box->style.border_width;
    f32 inner_h = box->rect.h - border * 2.0f - box->layout.padding.top - box->layout.padding.bottom;
    if (inner_h <= 0.0f || box->content_size[UI_AXIS_Y] <= inner_h + 0.5f) return;
    f32 bar_w = 8.0f * scale;
    f32 pad = 2.0f * scale;
    f32 track_x1 = (box->rect.x + box->rect.w - border) * scale - pad;
    f32 track_x0 = track_x1 - bar_w;
    f32 track_y0 = (box->rect.y + border) * scale + pad;
    f32 track_y1 = (box->rect.y + box->rect.h - border) * scale - pad;
    f32 track_h = track_y1 - track_y0;
    if (track_h <= 0.0f) return;

    f32 ratio = inner_h / box->content_size[UI_AXIS_Y];
    f32 thumb_h = track_h * ratio;
    f32 min_thumb = 24.0f * scale;
    if (thumb_h < min_thumb) thumb_h = min_thumb;
    if (thumb_h > track_h) thumb_h = track_h;
    f32 max_scroll = box->content_size[UI_AXIS_Y] - inner_h;
    f32 t = max_scroll > 0.0f ? box->scroll[UI_AXIS_Y] / max_scroll : 0.0f;
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    f32 thumb_y0 = track_y0 + (track_h - thumb_h) * t;

    b8 active = context && context->active_id == box->id;
    Vector2 ptr = context ? (Vector2){{{context->input.pointer.x * scale, context->input.pointer.y * scale}}} : (Vector2){{{0, 0}}};
    b8 hovered = context && context->input.pointer_present && ptr.x >= track_x0 - 4.0f * scale && ptr.x <= track_x1 + pad &&
                 ptr.y >= track_y0 && ptr.y <= track_y1;

    Vector4 none = {{{0.0f, 0.0f, 0.0f, 0.0f}}};
    UI_VERTEX* tr = quad_push(list, 0, scissor);
    if (tr) {
        Vector4 col = {{{1.0f, 1.0f, 1.0f, 0.08f}}};
        Vector4 params = {{{bar_w * 0.5f, 0.0f, (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
        quad_write(tr, track_x0, track_y0, track_x1, track_y1, 0.0f, 0.0f, 0.0f, 0.0f, col, params, none);
    }
    UI_VERTEX* th = quad_push(list, 0, scissor);
    if (th) {
        f32 alpha = active ? 0.65f : (hovered ? 0.48f : 0.32f);
        Vector4 col = {{{1.0f, 1.0f, 1.0f, alpha}}};
        Vector4 params = {{{bar_w * 0.5f, 0.0f, (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
        quad_write(th, track_x0, thumb_y0, track_x1, thumb_y0 + thumb_h, 0.0f, 0.0f, 0.0f, 0.0f, col, params, none);
    }
}

static void draw_line_quad(UI_DRAW_LIST* list, f32 x0, f32 y0, f32 x1, f32 y1, f32 thickness, Vector4 color, UI_RECT scissor) {
    f32 dx = x1 - x0, dy = y1 - y0;
    f32 len = ysqrt(dx * dx + dy * dy);
    if (len < 0.001f || thickness <= 0.0f) return;
    f32 min_x = x0 < x1 ? x0 : x1, max_x = x0 > x1 ? x0 : x1;
    f32 min_y = y0 < y1 ? y0 : y1, max_y = y0 > y1 ? y0 : y1;
    UI_RECT bounds = {min_x - thickness, min_y - thickness, (max_x - min_x) + thickness * 2.0f, (max_y - min_y) + thickness * 2.0f};
    if (!rects_overlap(bounds, scissor)) return;

    f32 nx = (dy / len) * thickness * 0.5f;
    f32 ny = (-dx / len) * thickness * 0.5f;
    UI_VERTEX* v = quad_push(list, 0, scissor);
    if (!v) return;
    Vector4 params = {{{0.0f, 0.0f, (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
    Vector4 none = {{{0.0f, 0.0f, 0.0f, 0.0f}}};
    Vector4 solid_rect = {{{0.0f, 0.0f, 1.0f, 1.0f}}};
    // Order matches ui_draw_quad_indices: TL, BR, BL, TR.
    Vector2 pts[4] = {
        {{{x0 + nx, y0 + ny}}},
        {{{x1 - nx, y1 - ny}}},
        {{{x0 - nx, y0 - ny}}},
        {{{x1 + nx, y1 + ny}}},
    };
    for (u32 i = 0; i < 4; ++i) {
        v[i].position = pts[i];
        v[i].texcoord = (Vector2){{{0.0f, 0.0f}}};
        v[i].color = color;
        v[i].rect = solid_rect;
        v[i].params = params;
        v[i].border_color = none;
    }
}

static void draw_custom(UI_DRAW_LIST* list, const UI_DRAW_CONFIG* config, const UI_BOX* box, f32 scale, UI_RECT scissor) {
    draw_box(list, box, scale, scissor);
    const UI_PAINT_LIST* paint = box->paint;
    if (!paint || !paint->cmds || paint->count == 0) return;

    // Clip custom painting to the box's rectangle.
    UI_RECT br = rect_scale(box->rect, scale);
    f32 cx0 = br.x > scissor.x ? br.x : scissor.x, cy0 = br.y > scissor.y ? br.y : scissor.y;
    f32 cx1 = br.x + br.w < scissor.x + scissor.w ? br.x + br.w : scissor.x + scissor.w;
    f32 cy1 = br.y + br.h < scissor.y + scissor.h ? br.y + br.h : scissor.y + scissor.h;
    if (cx1 <= cx0 || cy1 <= cy0) return;
    UI_RECT clip = {floor_f(cx0), floor_f(cy0), ceil_f(cx1) - floor_f(cx0), ceil_f(cy1) - floor_f(cy0)};

    f32 ox = br.x, oy = br.y;
    Vector4 none = {{{0.0f, 0.0f, 0.0f, 0.0f}}};

    for (u32 i = 0; i < paint->count; ++i) {
        const UI_PAINT_CMD* c = &paint->cmds[i];
        switch ((E_UI_PAINT_OP)c->op) {
            case UI_PAINT_RECT: {
                f32 x0 = ox + c->p[0] * scale, y0 = oy + c->p[1] * scale;
                f32 w = c->p[2] * scale, h = c->p[3] * scale;
                if (w <= 0.0f || h <= 0.0f) break;
                UI_VERTEX* v = quad_push(list, 0, clip);
                if (!v) break;
                f32 rad = c->thickness * scale;
                Vector4 params = {{{rad, 0.0f, (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
                quad_write(v, x0, y0, x0 + w, y0 + h, 0.0f, 0.0f, 0.0f, 0.0f, c->color, params, none);
            } break;
            case UI_PAINT_RECT_OUTLINE: {
                f32 x0 = ox + c->p[0] * scale, y0 = oy + c->p[1] * scale;
                f32 w = c->p[2] * scale, h = c->p[3] * scale;
                if (w <= 0.0f || h <= 0.0f) break;
                UI_VERTEX* v = quad_push(list, 0, clip);
                if (!v) break;
                Vector4 params = {{{c->param * scale, c->thickness * scale, (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
                quad_write(v, x0, y0, x0 + w, y0 + h, 0.0f, 0.0f, 0.0f, 0.0f, none, params, c->color);
            } break;
            case UI_PAINT_CIRCLE: {
                f32 cx = ox + c->p[0] * scale, cy = oy + c->p[1] * scale, r = c->p[2] * scale;
                if (r <= 0.0f) break;
                UI_VERTEX* v = quad_push(list, 0, clip);
                if (!v) break;
                Vector4 params = {{{r, 0.0f, (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
                quad_write(v, cx - r, cy - r, cx + r, cy + r, 0.0f, 0.0f, 0.0f, 0.0f, c->color, params, none);
            } break;
            case UI_PAINT_LINE: {
                draw_line_quad(list, ox + c->p[0] * scale, oy + c->p[1] * scale,
                               ox + c->p[2] * scale, oy + c->p[3] * scale,
                               c->thickness * scale, c->color, clip);
            } break;
            case UI_PAINT_BEZIER: {
                const u32 segs = 20;
                f32 px = ox + c->p[0] * scale, py = oy + c->p[1] * scale;
                for (u32 s = 1; s <= segs; ++s) {
                    f32 t = (f32)s / (f32)segs;
                    f32 it = 1.0f - t;
                    f32 b0 = it * it * it, b1 = 3.0f * it * it * t, b2 = 3.0f * it * t * t, b3 = t * t * t;
                    f32 nx = ox + (b0 * c->p[0] + b1 * c->p[2] + b2 * c->p[4] + b3 * c->p[6]) * scale;
                    f32 ny = oy + (b0 * c->p[1] + b1 * c->p[3] + b2 * c->p[5] + b3 * c->p[7]) * scale;
                    draw_line_quad(list, px, py, nx, ny, c->thickness * scale, c->color, clip);
                    px = nx;
                    py = ny;
                }
            } break;
            case UI_PAINT_GRADIENT_RECT: {
                f32 x0 = ox + c->p[0] * scale, y0 = oy + c->p[1] * scale;
                f32 w = c->p[2] * scale, h = c->p[3] * scale;
                if (w <= 0.0f || h <= 0.0f) break;
                UI_VERTEX* v = quad_push(list, 0, clip);
                if (!v) break;
                Vector4 params = {{{0.0f, 0.0f, (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
                quad_write(v, x0, y0, x0 + w, y0 + h, 0.0f, 0.0f, 0.0f, 0.0f, c->color, params, none);
                // Order: TL, BR, BL, TR
                v[0].color = c->color;
                v[1].color = c->color3;
                v[2].color = c->color4;
                v[3].color = c->color2;
            } break;
            case UI_PAINT_TEXT: {
                if (!paint->text || c->text_length == 0 || !config->font_for_size || !config->text_arena) break;
                FONT_DATA* font = config->font_for_size(config->font_user_data, c->thickness * scale);
                if (!font) break;
                LINEAR_ALLOCATOR* arena = config->text_arena;
                u64 mark = arena->allocated;
                UI_TEXT_LAYOUT layout;
                if (ui_text_layout_compute(font, paint->text + c->text_offset, c->text_length, 0.0f, arena, &layout)) {
                    draw_layout_glyphs(list, arena, &layout, layout.width, ox + c->p[0] * scale, oy + c->p[1] * scale, c->color, clip);
                }
                arena->allocated = mark;
            } break;
            default: break;
        }
    }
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
        if (box->role == UI_ROLE_CHECKBOX) {
            draw_checkbox(list, config, box, scale, scissor);
        } else if (box->role == UI_ROLE_SLIDER) {
            draw_slider(list, box, scale, scissor);
        } else if (box->role == UI_ROLE_IMAGE) {
            draw_image(list, box, scale, scissor);
        } else if (box->role == UI_ROLE_CUSTOM) {
            draw_custom(list, config, box, scale, scissor);
        } else if (box->role == UI_ROLE_VIEWPORT) {
            if (box->style.texture) {
                draw_image(list, box, scale, scissor);
            } else {
                draw_box(list, box, scale, scissor);
            }
        } else {
            draw_box(list, box, scale, scissor);
            if (box->role == UI_ROLE_TEXT_INPUT) {
                draw_text_input(list, config, context, box, scale, scissor);
            } else {
                draw_text(list, config, box, scale, scissor);
            }
        }
        draw_scrollbar(list, context, box, scale, scissor);
        draw_focus_ring(list, box, scale, config->focus_ring_color, scissor);
    }
}
