#include "ui_draw.h"
#include "ui_icons.h"
#include "ui_layout.h"
#include "ui_paint.h"
#include "ui_text_box.h"
#include "ui_widgets_internal.h"
#include "math/ymath.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "memory/linear_allocator.h"

b8 ui_draw_list_create(u32 max_quads, UI_DRAW_LIST* out_list) {
    return ui_draw_list_create_in(0, max_quads, out_list);
}

b8 ui_draw_list_create_in(UI_MEMORY* memory, u32 max_quads, UI_DRAW_LIST* out_list) {
    if (!out_list || max_quads == 0) return false;
    yzero_memory(out_list, sizeof(UI_DRAW_LIST));
    out_list->memory = memory;
    out_list->quad_capacity = max_quads;
    out_list->vertices = ui_memory_allocate(memory, (u64)sizeof(UI_VERTEX) * 4 * max_quads);
    // Worst case every quad starts a batch.
    out_list->batch_capacity = max_quads;
    out_list->batches = ui_memory_allocate(memory, (u64)sizeof(UI_DRAW_BATCH) * max_quads);
    if (out_list->vertices && out_list->batches) return true;
    PRINT_ERROR("UI: not enough memory for a draw list of %u quads.", max_quads);
    ui_draw_list_destroy(out_list);
    return false;
}

void ui_draw_list_destroy(UI_DRAW_LIST* list) {
    if (!list) return;
    ui_memory_free(list->memory, list->vertices);
    ui_memory_free(list->memory, list->batches);
    yzero_memory(list, sizeof(UI_DRAW_LIST));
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

static b8 is_within(const UI_CONTEXT* context, u32 index, u32 ancestor) {
    for (; index != UI_INDEX_NONE; index = context->boxes[index].parent) {
        if (index == ancestor) return true;
    }
    return false;
}

// Everything the current box has drawn so far.
static void box_fade(UI_DRAW_LIST* list) {
    f32 opacity = list->box_opacity;
    if (opacity >= 1.0f) return;
    for (u32 i = list->box_first_quad * 4; i < list->quad_count * 4; ++i) {
        UI_VERTEX* v = &list->vertices[i];
        if (v->params.w > 0.5f) {  // alpha is multiplied in
            v->color.r *= opacity;
            v->color.g *= opacity;
            v->color.b *= opacity;
        }
        v->color.a *= opacity;
        if (v->params.z != (f32)UI_VERTEX_MODE_SHADOW) v->border_color.a *= opacity;  // a shadow keeps its box there
    }
}

// Gives the program what the list holds, and empties it.
static void list_flush(UI_DRAW_LIST* list) {
    box_fade(list);
    ui_fonts_upload(list->fonts);
    if (list->batch_count) list->flush(list->flush_user_data, list);
    list->quad_count = 0;
    list->batch_count = 0;
    list->box_first_quad = 0;
}

// Starts a new batch if the scissor changes or the texture conflicts. Returns the quad's vertices.
static UI_VERTEX* quad_push(UI_DRAW_LIST* list, UI_TEXTURE texture, UI_RECT scissor) {
    if (list->quad_count >= list->quad_capacity && list->flush && list->quad_count) list_flush(list);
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

//START Whole pixels
// Most edges fall between two pixels and would be blurred: at 125% and 150%, and at 100% below a text, whose height isn't
// a whole number. As in browsers, every edge goes to the nearest pixel, so boxes that touch still do, and borders get
// thinner, but never thinner than a pixel.
static f32 edge_pixels(f32 v) {
    return floor_f(v + 0.5f);
}

static UI_RECT rect_pixels(UI_RECT r, f32 scale) {
    const f32 x0 = edge_pixels(r.x * scale), y0 = edge_pixels(r.y * scale);
    const f32 w = edge_pixels((r.x + r.w) * scale) - x0, h = edge_pixels((r.y + r.h) * scale) - y0;
    return (UI_RECT){x0, y0, w < 1.0f && r.w > 0.0f ? 1.0f : w, h < 1.0f && r.h > 0.0f ? 1.0f : h};
}

static UI_RECT box_pixels(const UI_BOX* box, f32 scale) {
    UI_RECT r = rect_pixels(box->rect, scale);
    // Circles stay round.
    if (box->rect.w == box->rect.h && box->style.corner_radius > 0.0f) r.w = r.h = r.w < r.h ? r.w : r.h;
    return r;
}

static f32 border_pixels(f32 width, f32 scale) {
    if (width <= 0.0f) return 0.0f;
    const f32 pixels = floor_f(width * scale + 0.001f);
    return pixels < 1.0f ? 1.0f : pixels;
}
//END Whole pixels

static b8 has_nine_slice(const UI_STYLE* s) {
    return s->texture && s->nine_slice_size.x > 0.0f && s->nine_slice_size.y > 0.0f &&
           (s->nine_slice.left > 0.0f || s->nine_slice.top > 0.0f || s->nine_slice.right > 0.0f || s->nine_slice.bottom > 0.0f);
}

static void draw_nine_slice(UI_DRAW_LIST* list, const UI_BOX* box, f32 scale, UI_RECT scissor) {
    const UI_STYLE* s = &box->style;
    UI_RECT r = box_pixels(box, scale);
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
    if (uv.w == 0.0f || uv.h == 0.0f) uv = (UI_RECT){0.0f, 0.0f, 1.0f, 1.0f};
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
            UI_VERTEX* v = quad_push(list, s->texture, scissor);
            if (!v) return;
            quad_write(v, xs[gx], ys[gy], xs[gx + 1], ys[gy + 1], us[gx], vs[gy], us[gx + 1], vs[gy + 1], tint, params, none);
        }
    }
}

// The box's corner radius in pixels. It can't exceed half the shorter side.
static f32 corner_radius_get(const UI_BOX* box, UI_RECT rect, f32 scale) {
    f32 radius = box->style.corner_radius * scale;
    f32 max_radius = (rect.w < rect.h ? rect.w : rect.h) * 0.5f;
    return radius > max_radius ? max_radius : (radius < 0.0f ? 0.0f : radius);
}

// A hole this big saves more than its three extra quads cost, in pixels.
#define SHADOW_HOLE_MIN_AREA (128.0f * 128.0f)

// Without a texture, so it doesn't end a batch. Nothing shows under the box itself, so a large box gets four quads
// around that part: on a phone, each layer over most of the screen takes time.
static void draw_shadow(UI_DRAW_LIST* list, const UI_BOX* box, f32 scale, UI_RECT scissor) {
    if (!ui_box_has_shadow(box)) return;
    const UI_SHADOW* shadow = &box->style.shadow;
    UI_RECT rect = box_pixels(box, scale);
    f32 spread = shadow->spread * scale;
    f32 half_w = rect.w * 0.5f + spread, half_h = rect.h * 0.5f + spread;
    if (half_w <= 0.0f || half_h <= 0.0f) return;
    f32 sigma = shadow->blur > 0.0f ? shadow->blur * 0.5f * scale : 0.0f;  // what CSS says
    f32 margin = sigma * 3.0f + 1.0f;
    f32 center_x = rect.x + rect.w * 0.5f + shadow->offset.x * scale, center_y = rect.y + rect.h * 0.5f + shadow->offset.y * scale;
    UI_RECT quad = {center_x - half_w - margin, center_y - half_h - margin, (half_w + margin) * 2.0f, (half_h + margin) * 2.0f};
    if (!rects_overlap(quad, scissor)) return;

    // The corners grow with the shadow, but sharp ones stay sharp. CSS's rule for small radii is in between.
    f32 box_radius = corner_radius_get(box, rect, scale), radius = box_radius + spread;
    if (spread > 0.0f && box_radius < spread) {
        f32 k = box_radius / spread - 1.0f;
        radius = box_radius + spread * (1.0f + k * k * k);
    }
    f32 max_radius = half_w < half_h ? half_w : half_h;
    radius = radius > max_radius ? max_radius : (radius < 0.0f ? 0.0f : radius);

    // What is inside the box also with its round corners: a corner's arc is 0.3 radii away from the corner.
    f32 inset = box_radius * 0.3f + 2.0f;
    f32 x[4] = {quad.x, rect.x + inset, rect.x + rect.w - inset, quad.x + quad.w};
    f32 y[4] = {quad.y, rect.y + inset, rect.y + rect.h - inset, quad.y + quad.h};
    UI_RECT parts[4] = {quad};
    u32 part_count = 1;
    // A shadow that is moved far away doesn't surround its box.
    if (x[0] <= x[1] && x[1] < x[2] && x[2] <= x[3] && y[0] <= y[1] && y[1] < y[2] && y[2] <= y[3] && (x[2] - x[1]) * (y[2] - y[1]) >= SHADOW_HOLE_MIN_AREA) {
        parts[0] = (UI_RECT){x[0], y[0], x[3] - x[0], y[1] - y[0]};
        parts[1] = (UI_RECT){x[0], y[1], x[1] - x[0], y[2] - y[1]};
        parts[2] = (UI_RECT){x[2], y[1], x[3] - x[2], y[2] - y[1]};
        parts[3] = (UI_RECT){x[0], y[2], x[3] - x[0], y[3] - y[2]};
        part_count = 4;
    }

    Vector4 params = {{{radius, sigma, (f32)UI_VERTEX_MODE_SHADOW, 0.0f}}};
    Vector4 from_box = {{{shadow->offset.x * scale, shadow->offset.y * scale, spread, box_radius}}};
    for (u32 p = 0; p < part_count; ++p) {
        if (!rects_overlap(parts[p], scissor)) continue;
        UI_VERTEX* v = quad_push(list, 0, scissor);
        if (!v) return;
        quad_write(v, parts[p].x, parts[p].y, parts[p].x + parts[p].w, parts[p].y + parts[p].h, 0.0f, 0.0f, 0.0f, 0.0f, shadow->color, params, from_box);
        for (u32 i = 0; i < 4; ++i) {
            v[i].rect = (Vector4){{{v[i].position.x - center_x, v[i].position.y - center_y, half_w, half_h}}};
        }
    }
}

// A gradient is linear, so the corners' colors are enough. Browsers mix colors with their alpha multiplied in.
static void gradient_write(UI_VERTEX* v, const UI_STYLE* style) {
    static const f32 amounts[][4] = {  // top-left, bottom-right, bottom-left, top-right
        [UI_GRADIENT_DOWN] = {0.0f, 1.0f, 1.0f, 0.0f},
        [UI_GRADIENT_RIGHT] = {0.0f, 1.0f, 0.0f, 1.0f},
        [UI_GRADIENT_DOWN_RIGHT] = {0.0f, 1.0f, 0.5f, 0.5f},
    };
    const Color a = style->background, b = style->background_end;
    for (u32 i = 0; i < 4; ++i) {
        f32 t = amounts[style->gradient][i], wa = a.a * (1.0f - t), wb = b.a * t;
        v[i].color = (Vector4){{{a.r * wa + b.r * wb, a.g * wa + b.g * wb, a.b * wa + b.b * wb, wa + wb}}};
        v[i].params.w = 1.0f;
    }
}

static void draw_box(UI_DRAW_LIST* list, const UI_BOX* box, f32 scale, UI_RECT scissor) {
    if (has_nine_slice(&box->style)) {
        draw_nine_slice(list, box, scale, scissor);
        return;
    }
    b8 has_border = box->style.border_width > 0.0f && box->style.border_color.a > 0.0f;
    b8 has_gradient = ui_box_has_gradient(box);
    if (box->style.background.a <= 0.0f && !has_border && !has_gradient) return;
    UI_VERTEX* v = quad_push(list, 0, scissor);
    if (!v) return;
    UI_RECT rect = box_pixels(box, scale);
    f32 radius = corner_radius_get(box, rect, scale);
    Vector4 params = {{{radius, has_border ? border_pixels(box->style.border_width, scale) : 0.0f, (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
    quad_write(v, rect.x, rect.y, rect.x + rect.w, rect.y + rect.h, 0.0f, 0.0f, 0.0f, 0.0f, box->style.background, params, box->style.border_color);
    if (has_gradient) gradient_write(v, &box->style);
}

static void draw_image(UI_DRAW_LIST* list, const UI_BOX* box, f32 scale, UI_RECT scissor) {
    const UI_STYLE* s = &box->style;
    if (!s->texture) {
        draw_box(list, box, scale, scissor);
        return;
    }
    UI_VERTEX* v = quad_push(list, s->texture, scissor);
    if (!v) return;
    UI_RECT r = box_pixels(box, scale);
    UI_RECT uv = s->image_uv;
    if (uv.w == 0.0f || uv.h == 0.0f) uv = (UI_RECT){0.0f, 0.0f, 1.0f, 1.0f};
    Vector4 tint = s->background.a > 0.0f ? s->background : (Vector4){{{1.0f, 1.0f, 1.0f, 1.0f}}};
    Vector4 params = {{{0.0f, 0.0f, (f32)UI_VERTEX_MODE_IMAGE, 0.0f}}};
    Vector4 none = {{{0.0f, 0.0f, 0.0f, 0.0f}}};
    quad_write(v, r.x, r.y, r.x + r.w, r.y + r.h, uv.x, uv.y, uv.x + uv.w, uv.y + uv.h, tint, params, none);
}

static Vector4 text_color(const UI_BOX* box) {
    if (box->style.text_color.a > 0.0f) return box->style.text_color;
    return box->theme ? box->theme->text : (Vector4){{{1.0f, 1.0f, 1.0f, 1.0f}}};
}

static UI_RECT rect_intersect(UI_RECT a, UI_RECT b) {
    f32 x0 = a.x > b.x ? a.x : b.x, y0 = a.y > b.y ? a.y : b.y;
    f32 x1 = a.x + a.w < b.x + b.w ? a.x + a.w : b.x + b.w;
    f32 y1 = a.y + a.h < b.y + b.h ? a.y + a.h : b.y + b.h;
    return (UI_RECT){x0, y0, x1 > x0 ? x1 - x0 : 0.0f, y1 > y0 ? y1 - y0 : 0.0f};
}

// Grown to whole pixels.
static UI_RECT rect_round_out(UI_RECT r) {
    f32 x = floor_f(r.x), y = floor_f(r.y);
    return (UI_RECT){x, y, ceil_f(r.x + r.w) - x, ceil_f(r.y + r.h) - y};
}

// A plain rectangle (selection, caret, underline), pixels.
static void draw_solid(UI_DRAW_LIST* list, f32 x0, f32 y0, f32 x1, f32 y1, Vector4 color, UI_RECT scissor) {
    UI_RECT quad = {x0, y0, x1 - x0, y1 - y0};
    if (quad.w <= 0.0f || quad.h <= 0.0f || !rects_overlap(quad, scissor)) return;
    UI_VERTEX* v = quad_push(list, 0, scissor);
    if (!v) return;
    Vector4 params = {{{0.0f, 0.0f, (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
    Vector4 none = {{{0.0f, 0.0f, 0.0f, 0.0f}}};
    quad_write(v, x0, y0, x1, y1, 0.0f, 0.0f, 0.0f, 0.0f, color, params, none);
}

// The lines of a layout that show in clip, for a text whose top is at origin_y.
static void visible_lines(const UI_TEXT_LAYOUT* layout, f32 origin_y, UI_RECT clip, u32* out_first, u32* out_count) {
    u32 first = 0, end = layout->line_count;
    while (first < end && origin_y + layout->lines[first].y + layout->lines[first].height < clip.y) first++;
    while (end > first && origin_y + layout->lines[end - 1].y > clip.y + clip.h) end--;
    *out_first = first;
    *out_count = end - first;
}

// Draws a layout in a container container_width wide at (origin_x, origin_y), pixels. runs are the
// box's, for their colours; 0 when the text has none.
static void draw_layout_glyphs(UI_DRAW_LIST* list, LINEAR_ALLOCATOR* arena, const UI_TEXT_LAYOUT* layout, const UI_TEXT_RUN* runs,
                               f32 container_width, f32 origin_x, f32 origin_y, Vector4 color, UI_RECT scissor) {
    u32 first_line, line_count, capacity = 0;
    visible_lines(layout, origin_y, scissor, &first_line, &line_count);
    for (u32 l = first_line; l < first_line + line_count; ++l) capacity += layout->lines[l].count;
    if (!capacity) return;
    u64 mark = arena->allocated;
    arena->allocated = (arena->allocated + 7) & ~(u64)7;
    UI_TEXT_PLACED_GLYPH* placed = linear_allocator_allocate(arena, sizeof(UI_TEXT_PLACED_GLYPH) * capacity);
    if (!placed) {
        arena->allocated = mark;
        return;
    }
    u32 count = ui_text_layout_place_lines(layout, container_width, first_line, line_count, placed, capacity);
    Vector4 none = {{{0.0f, 0.0f, 0.0f, 0.0f}}};
    // Whole-pixel origin keeps glyphs sharp.
    origin_x = floor_f(origin_x + 0.5f);
    origin_y = floor_f(origin_y + 0.5f);
    for (u32 i = 0; i < count; ++i) {
        const UI_GLYPH* g = placed[i].glyph;
        UI_RECT visible = {origin_x + placed[i].x + g->x_offset - 1.0f, origin_y + placed[i].y + g->y_offset - 1.0f, g->width + 2.0f, g->height + 2.0f};
        if (!rects_overlap(visible, scissor)) continue;
        if (!ui_font_glyph_prepare(placed[i].font, g)) continue;
        f32 pen_x = origin_x + placed[i].x, pen_y = origin_y + placed[i].y;
        if (g->mode != UI_VERTEX_MODE_GLYPH_SDF) {  // pixels on pixels
            pen_x = floor_f(pen_x + 0.5f);
            pen_y = floor_f(pen_y + 0.5f);
        }
        f32 x0 = pen_x + g->quad_x, y0 = pen_y + g->quad_y;
        Vector4 glyph_color = color;
        if (runs && placed[i].run && runs[placed[i].run - 1].color.a > 0.0f) glyph_color = runs[placed[i].run - 1].color;
        if (g->mode == UI_VERTEX_MODE_IMAGE) glyph_color = (Vector4){{{1.0f, 1.0f, 1.0f, glyph_color.a}}};
        UI_VERTEX* v = quad_push(list, g->texture, scissor);
        if (!v) break;
        Vector4 params = {{{0.0f, 0.0f, (f32)g->mode, 0.0f}}};
        quad_write(v, x0, y0, x0 + g->quad_w, y0 + g->quad_h, g->u0, g->v0, g->u1, g->v1, glyph_color, params, none);
    }
    arena->allocated = mark;

    // Underlines and strikethroughs.
    for (u32 l = first_line; runs && l < first_line + line_count; ++l) {
        const UI_TEXT_LINE* line = &layout->lines[l];
        for (u32 i = line->first; i < line->first + line->count;) {
            u32 run = layout->glyphs[i].run, end = i;
            while (end < line->first + line->count && layout->glyphs[end].run == run) end++;
            if (run && runs[run - 1].flags) {
                u32 from = layout->glyphs[i].byte_offset, to = end < layout->glyph_count ? layout->glyphs[end].byte_offset : layout->text_length;
                f32 spans[16];
                u32 span_count = ui_text_layout_line_spans(layout, container_width, l, from, to, spans, 8);
                const UI_FONT* font = layout->glyphs[i].font;
                f32 thickness = floor_f(font->em / 14.0f + 0.5f);
                if (thickness < 1.0f) thickness = 1.0f;
                Vector4 run_color = runs[run - 1].color.a > 0.0f ? runs[run - 1].color : color;
                f32 base = origin_y + floor_f(line->y + line->baseline + 0.5f);
                for (u32 s = 0; s < span_count; ++s) {
                    f32 x0 = origin_x + floor_f(spans[s * 2] + 0.5f), x1 = origin_x + floor_f(spans[s * 2 + 1] + 0.5f);
                    f32 under = base + thickness, through = floor_f(base - font->em * 0.28f);
                    if (runs[run - 1].flags & UI_TEXT_RUN_FLAG_UNDERLINE) draw_solid(list, x0, under, x1, under + thickness, run_color, scissor);
                    if (runs[run - 1].flags & UI_TEXT_RUN_FLAG_STRIKETHROUGH) draw_solid(list, x0, through, x1, through + thickness, run_color, scissor);
                }
            }
            i = end;
        }
    }
}

static void draw_selection(UI_DRAW_LIST* list, const UI_TEXT_LAYOUT* layout, const UI_TEXT_EDIT_STATE* edit, f32 container, f32 origin_x, f32 origin_y,
                           Vector4 color, UI_RECT clip) {
    u32 start, end, first_line, line_count;
    if (!ui_text_edit_selection(edit, &start, &end)) return;
    color.a *= 0.3f;
    visible_lines(layout, origin_y, clip, &first_line, &line_count);
    for (u32 l = first_line; l < first_line + line_count; ++l) {
        const UI_TEXT_LINE* line = &layout->lines[l];
        f32 spans[16];
        u32 span_count = ui_text_layout_line_spans(layout, container, l, start, end, spans, 8);
        f32 y0 = floor_f(origin_y + line->y + 0.5f), y1 = floor_f(origin_y + line->y + line->height + 0.5f);
        for (u32 i = 0; i < span_count; ++i) {
            draw_solid(list, floor_f(origin_x + spans[i * 2] + 0.5f), y0, floor_f(origin_x + spans[i * 2 + 1] + 0.5f), y1, color, clip);
        }
        // A selected empty line, or line end, shows as a small piece.
        u32 line_start, line_end;
        ui_text_layout_line_range(layout, l, &line_start, &line_end);
        if (!line->is_wrapped && line_end >= start && line_end < end) {
            f32 x = floor_f(origin_x + ui_text_layout_caret_x(layout, container, line_end) + 0.5f);
            f32 w = floor_f(layout->font->em * 0.3f);
            draw_solid(list, line->rtl ? x - w : x, y0, line->rtl ? x : x + w, y1, color, clip);
        }
    }
}

static void draw_text(UI_DRAW_LIST* list, const UI_DRAW_CONFIG* config, const UI_CONTEXT* context, const UI_BOX* box, f32 scale, UI_RECT scissor) {
    if (!box->text || box->text_length == 0 || !config->fonts || !config->text_arena) return;
    f32 border = box->style.border_width;
    const UI_EDGES* pad = &box->layout.padding;
    const UI_RECT drawn = box_pixels(box, scale);
    f32 content_x = drawn.x + (border + pad->left) * scale;
    f32 content_y = drawn.y + (border + pad->top) * scale;
    f32 content_w = (box->rect.w - border * 2.0f - pad->left - pad->right) * scale;

    // Keep button text inside the button box so narrow buttons never bleed outside.
    UI_RECT clip = scissor;
    if (box->role == UI_ROLE_BUTTON) {
        clip = rect_round_out(rect_intersect(rect_scale(box->rect, scale), scissor));
        if (clip.w <= 0.0f || clip.h <= 0.0f) return;
    }

    LINEAR_ALLOCATOR* arena = config->text_arena;
    u64 mark = arena->allocated;
    UI_TEXT_LAYOUT layout;
    UI_TEXT_DESC desc = ui_box_text_desc(box);
    if (ui_text_box_layout(config->fonts, &desc, box->style.text_align, scale, content_w > 0.0f ? content_w : 0.001f, arena, &layout)) {
        if ((box->flags & UI_BOX_FLAG_SELECTABLE) && box->id != UI_ID_NONE && context->focused_id == box->id) {
            draw_selection(list, &layout, &context->focus_edit, content_w, content_x, content_y, text_color(box), clip);
        }
        if (box->role == UI_ROLE_BUTTON) {
            // Browsers put it in the middle of a button that is higher than its text.
            f32 spare = (box->rect.h - border * 2.0f - pad->top - pad->bottom) * scale - layout.height;
            if (spare > 0.0f) content_y += floor_f(spare * 0.5f);
        }
        draw_layout_glyphs(list, arena, &layout, box->runs, content_w, content_x, content_y, text_color(box), clip);
    }
    arena->allocated = mark;
}

// One line scrolled sideways, or several scrolled up and down, so that the caret stays in view. The
// focused input also gets its selection and a blinking caret.
// How far a number is between its ends, behind it.
static void draw_number_fill(UI_DRAW_LIST* list, const UI_BOX* box, const UI_THEME* theme, f32 scale, UI_RECT scissor) {
    const UI_VALUE* value = &box->value;
    if (!value->is_filled || value->max <= value->min) return;
    const UI_RECT rect = box_pixels(box, scale);
    const f32 border = border_pixels(box->style.border_width, scale);
    f32 part = (value->value - value->min) / (value->max - value->min);
    part = part > 1.0f ? 1.0f : part;
    if (part <= 0.0f) return;
    const f32 x0 = rect.x + border, x1 = floor_f(x0 + (rect.w - border * 2.0f) * part + 0.5f);
    // All of it is drawn, and cut off where it ends: so its corners fit the field's.
    const UI_RECT shown = rect_intersect((UI_RECT){x0, rect.y, x1 - x0, rect.h}, scissor);
    if (shown.w <= 0.0f || shown.h <= 0.0f) return;
    UI_VERTEX* v = quad_push(list, 0, shown);
    if (!v) return;
    const Vector4 none = {{{0.0f, 0.0f, 0.0f, 0.0f}}}, params = {{{corner_radius_get(box, rect, scale) * 0.75f, 0.0f, (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
    quad_write(v, x0, rect.y + border, rect.x + rect.w - border, rect.y + rect.h - border, 0.0f, 0.0f, 0.0f, 0.0f, theme->slider_fill, params, none);
}

static void draw_text_input(UI_DRAW_LIST* list, const UI_DRAW_CONFIG* config, UI_CONTEXT* context, const UI_BOX* box, f32 scale, UI_RECT scissor) {
    if (!config->fonts || !config->text_arena) return;
    f32 border = box->style.border_width;
    const UI_EDGES* pad = &box->layout.padding;
    const UI_RECT drawn = box_pixels(box, scale);
    f32 content_x = drawn.x + (border + pad->left) * scale;
    f32 content_y = drawn.y + (border + pad->top) * scale;
    f32 content_w = (box->rect.w - border * 2.0f - pad->left - pad->right) * scale;
    f32 content_h = (box->rect.h - border * 2.0f - pad->top - pad->bottom) * scale;
    if (content_w <= 0.0f || content_h <= 0.0f) return;
    // Text doesn't spill into the padding: clip to the content box (whole pixels).
    UI_RECT content = rect_round_out((UI_RECT){content_x, content_y, content_w, content_h});
    b8 multiline = (box->flags & UI_BOX_FLAG_MULTILINE) != 0;
    UI_RECT clip = content;
    if (!multiline) clip = rect_round_out((UI_RECT){content_x, content_y - pad->top * scale, content_w, content_h + (pad->top + pad->bottom) * scale});  // tall marks
    clip = rect_intersect(clip, scissor);
    if (clip.w <= 0.0f || clip.h <= 0.0f) return;

    b8 focused = box->id != UI_ID_NONE && box->id == context->focused_id;
    LINEAR_ALLOCATOR* arena = config->text_arena;
    u64 mark = arena->allocated;
    UI_TEXT_LAYOUT layout;
    UI_TEXT_DESC desc = ui_box_text_desc(box);
    if (!ui_text_box_layout(config->fonts, &desc, multiline ? box->style.text_align : UI_TEXT_ALIGN_START, scale, multiline ? content_w : 0.0f, arena, &layout)) {
        arena->allocated = mark;
        return;
    }

    f32 left = 0.0f, container = content_w, caret_x = 0.0f;
    u32 caret_line = 0;
    // What an input method is composing is in the text here, after the caret.
    u32 cursor = context->focus_edit.cursor;
    b8 composing = focused && context->composition_length && box->run_count;
    if (composing) cursor += context->composition_cursor;
    if (focused) caret_line = ui_text_layout_line_at(&layout, cursor);
    if (!multiline) {
        f32 scroll = focused ? context->focus_scroll * scale : 0.0f;
        container = ui_text_layout_scroll_window(&layout, content_w, &scroll, &left);
        if (focused) {
            caret_x = ui_text_layout_caret_x(&layout, container, cursor);
            ui_text_layout_scroll_to_caret(&layout, content_w, caret_x, &scroll);
            container = ui_text_layout_scroll_window(&layout, content_w, &scroll, &left);
            context->focus_scroll = scroll / scale;
        }
    } else if (focused) {
        caret_x = ui_text_layout_caret_x(&layout, container, cursor);
    }
    if (!multiline && !focused && box->style.text_align == UI_TEXT_ALIGN_CENTER && layout.width < content_w) left = -floor_f((content_w - layout.width) * 0.5f);
    f32 origin_x = content_x - left;
    f32 origin_y = multiline ? content_y - box->scroll[UI_AXIS_Y] * scale : content_y + (content_h - layout.height) * 0.5f;  // one line is centred
    Vector4 color = text_color(box);

    if (focused && !composing) draw_selection(list, &layout, &context->focus_edit, container, origin_x, origin_y, color, clip);
    draw_layout_glyphs(list, arena, &layout, box->runs, container, origin_x, origin_y, color, clip);

    if (focused && layout.line_count) {
        const UI_TEXT_LINE* line = &layout.lines[caret_line];
        f32 width = floor_f(scale + 0.5f);
        width = width < 1.0f ? 1.0f : width;
        f32 x = floor_f(origin_x + caret_x + 0.5f);
        // Keep a caret at the very end inside the box.
        if (x + width > content.x + content.w) x = content.x + content.w - width;
        f32 y0 = floor_f(origin_y + line->y + 0.5f), y1 = floor_f(origin_y + line->y + line->height + 0.5f);
        context->caret_rect = (UI_RECT){x / scale, y0 / scale, width / scale, (y1 - y0) / scale};
        f32 blink = context->caret_time - (f32)(i32)(context->caret_time / UI_CARET_BLINK_PERIOD) * UI_CARET_BLINK_PERIOD;
        if (!(box->flags & UI_BOX_FLAG_READ_ONLY) && blink < UI_CARET_BLINK_PERIOD * 0.5f) draw_solid(list, x, y0, x + width, y1, color, clip);
    }
    arena->allocated = mark;
}

static void draw_focus_ring(UI_DRAW_LIST* list, const UI_BOX* box, f32 scale, Color color, UI_RECT scissor) {
    if (box->role == UI_ROLE_TEXT_INPUT || box->focus_t <= 0.01f) return;
    if (!(box->flags & (UI_BOX_FLAG_FOCUSABLE | UI_BOX_FLAG_SCROLL_X | UI_BOX_FLAG_SCROLL_Y))) return;
    color.a *= box->focus_t;
    f32 outset = border_pixels(2.0f, scale);
    f32 bw = outset;
    UI_RECT r = box_pixels(box, scale);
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

// Over a box that would take the files that are dragged over it, and over what is in it. web/ui_dom.js has the same.
static void draw_files_over(UI_DRAW_LIST* list, const UI_DRAW_CONFIG* config, const UI_CONTEXT* context, const UI_DRAW_ITEM* item, f32 scale, const UI_THEME* default_theme) {
    const UI_BOX* box = &context->boxes[item->box];
    const Color color = box->theme ? box->theme->accent : default_theme->accent;
    UI_RECT scissor = scissor_from_clip(rect_scale(item->clip, scale), config->viewport_width, config->viewport_height);
    if (config->clip.w > 0.0f && config->clip.h > 0.0f) scissor = rect_intersect(scissor, config->clip);
    if (scissor.w <= 0.0f || scissor.h <= 0.0f) return;
    list->box_first_quad = list->quad_count;
    list->box_opacity = box->opacity;
    const UI_RECT r = box_pixels(box, scale);
    if (!rects_overlap(r, scissor)) return;
    UI_VERTEX* v = quad_push(list, 0, scissor);
    if (!v) return;
    const f32 max_radius = (r.w < r.h ? r.w : r.h) * 0.5f, radius = box->style.corner_radius * scale;
    const Color fill = ui_color_fade(color, 0.16f);
    const Vector4 params = {{{ui_clamp(radius, 0.0f, max_radius), border_pixels(2.0f, scale), (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
    quad_write(v, r.x, r.y, r.x + r.w, r.y + r.h, 0.0f, 0.0f, 0.0f, 0.0f, fill, params, color);
    box_fade(list);
}

static void draw_checkbox(UI_DRAW_LIST* list, const UI_DRAW_CONFIG* config, const UI_CONTEXT* context, const UI_BOX* box, const UI_THEME* theme, f32 scale, UI_RECT scissor) {
    f32 indicator = edge_pixels(ui_checkbox_mark_size(box) * scale);
    f32 border = box->style.border_width * scale;
    f32 pad_t = box->layout.padding.top * scale;
    f32 pad_b = box->layout.padding.bottom * scale;
    f32 content_h = box->rect.h * scale - border * 2.0f - pad_t - pad_b;
    const b8 is_rtl = ui_box_is_rtl(box);
    const f32 content_left = box->rect.x * scale + border + box->layout.padding.left * scale;
    const f32 content_right = (box->rect.x + box->rect.w - box->layout.padding.right) * scale - border;
    f32 x0 = edge_pixels(is_rtl ? content_right - indicator : content_left);
    f32 y0 = edge_pixels(box->rect.y * scale + border + pad_t + (content_h - indicator) * 0.5f);

    // Filled, with a check mark in it, if the theme has a color for that.
    const b8 has_mark = box->value.checked && theme->checkbox_on.a > 0.0f && context->has_icons && config->fonts && config->text_arena;

    // Outer box
    UI_VERTEX* v = quad_push(list, 0, scissor);
    if (v) {
        f32 radius = 4.0f * scale;
        f32 bw = border_pixels(box->style.border_width > 0.0f ? box->style.border_width : 1.0f, scale);
        Vector4 bg = box->style.background.a > 0.0f ? box->style.background : (Color){{{0.07f, 0.08f, 0.10f, 1.0f}}};
        Vector4 bc = box->style.border_color.a > 0.0f ? box->style.border_color : (Color){{{0.36f, 0.62f, 1.0f, 1.0f}}};
        Vector4 params = {{{radius, has_mark ? 0.0f : bw, (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
        quad_write(v, x0, y0, x0 + indicator, y0 + indicator, 0.0f, 0.0f, 0.0f, 0.0f, bg, params, bc);
    }
    if (has_mark) {
        const UI_TEXT_DESC desc = {.text = UI_ICON_CHECK, .length = sizeof(UI_ICON_CHECK) - 1u, .font_size = indicator / scale * 0.9f, .max_lines = 1};
        const u64 mark = config->text_arena->allocated;
        UI_TEXT_LAYOUT layout;
        if (ui_text_box_layout(config->fonts, &desc, UI_TEXT_ALIGN_START, scale, 0.0f, config->text_arena, &layout)) {
            draw_layout_glyphs(list, config->text_arena, &layout, 0, layout.width, floor_f(x0 + (indicator - layout.width) * 0.5f + 0.5f), floor_f(y0 + (indicator - layout.height) * 0.5f + 0.5f),
                               box->style.border_color, scissor);
        }
        config->text_arena->allocated = mark;
    }
    // Inner check mark fill
    if (box->value.checked && !has_mark) {
        f32 inset = edge_pixels(indicator * 0.22f);
        UI_VERTEX* cv = quad_push(list, 0, scissor);
        if (cv) {
            Vector4 check = box->style.border_color.a > 0.0f ? box->style.border_color : (Color){{{0.36f, 0.62f, 1.0f, 1.0f}}};
            Vector4 none = {{{0.0f, 0.0f, 0.0f, 0.0f}}};
            Vector4 params = {{{2.5f * scale, 0.0f, (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
            quad_write(cv, x0 + inset, y0 + inset, x0 + indicator - inset, y0 + indicator - inset, 0.0f, 0.0f, 0.0f, 0.0f, check, params, none);
        }
    }
    // The label is next to the indicator whatever its language, as in a browser.
    if (box->text && box->text_length > 0 && config->fonts && config->text_arena) {
        {
            f32 gap = ui_checkbox_gap(box) * scale;
            f32 tw = content_right - content_left - ui_checkbox_mark_size(box) * scale - gap;  // as the layout measured it
            if (box->size[UI_AXIS_X].kind == UI_SIZE_FIT) tw += 4.0f * scale;
            UI_RECT clip = rect_round_out(rect_intersect(rect_scale(box->rect, scale), scissor));
            UI_TEXT_DESC desc = ui_box_text_desc(box);
            LINEAR_ALLOCATOR* arena = config->text_arena;
            u64 mark = arena->allocated;
            UI_TEXT_LAYOUT layout;
            if (clip.w > 0.0f && clip.h > 0.0f && ui_text_box_layout(config->fonts, &desc, UI_TEXT_ALIGN_START, scale, tw > 0.0f ? tw : 0.001f, arena, &layout)) {
                f32 ty = box->rect.y * scale + border + pad_t + (content_h - layout.height) * 0.5f;
                f32 tx = is_rtl ? x0 - gap - layout.width : x0 + indicator + gap;
                draw_layout_glyphs(list, arena, &layout, 0, layout.width, tx, ty, text_color(box), clip);
            }
            arena->allocated = mark;
        }
    }
}

static void draw_slider(UI_DRAW_LIST* list, const UI_BOX* box, f32 scale, UI_RECT scissor) {
    UI_RECT r = box_pixels(box, scale);
    f32 border = box->style.border_width * scale;
    f32 x0 = edge_pixels(r.x + border + box->layout.padding.left * scale);
    f32 x1 = edge_pixels(r.x + r.w - border - box->layout.padding.right * scale);
    f32 w = x1 - x0;
    if (w <= 0.0f) return;
    f32 track_h = edge_pixels(6.0f * scale);
    f32 cy = edge_pixels(r.y + (r.h - track_h) * 0.5f) + track_h * 0.5f;
    f32 thumb_r = (box->value.mark_size ? (f32)box->value.mark_size * 0.5f : 8.0f) * scale;
    f32 range = box->value.max - box->value.min;
    f32 t = range > 0.0f ? (box->value.value - box->value.min) / range : 0.0f;
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    f32 usable_w = w - thumb_r * 2.0f;
    if (usable_w < 0.0f) usable_w = 0.0f;
    const b8 is_rtl = ui_box_is_rtl(box);  // then it grows from the right
    f32 thumb_cx = is_rtl ? x1 - thumb_r - usable_w * t : x0 + thumb_r + usable_w * t;

    Vector4 none = {{{0.0f, 0.0f, 0.0f, 0.0f}}};
    // Track
    UI_VERTEX* tv = quad_push(list, 0, scissor);
    if (tv) {
        Vector4 track_col = box->style.background.a > 0.0f ? box->style.background : (Color){{{0.06f, 0.07f, 0.09f, 1.0f}}};
        Vector4 params = {{{track_h * 0.5f, 0.0f, (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
        quad_write(tv, x0, cy - track_h * 0.5f, x1, cy + track_h * 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, track_col, params, none);
    }
    // Filled track
    if (thumb_cx > x0 && thumb_cx < x1) {
        UI_VERTEX* fv = quad_push(list, 0, scissor);
        if (fv) {
            Vector4 fill_col = box->style.border_color.a > 0.0f ? box->style.border_color : (Color){{{0.30f, 0.56f, 0.96f, 1.0f}}};
            Vector4 params = {{{track_h * 0.5f, 0.0f, (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
            quad_write(fv, is_rtl ? thumb_cx : x0, cy - track_h * 0.5f, is_rtl ? x1 : thumb_cx, cy + track_h * 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, fill_col, params, none);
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

static void draw_scrollbar(UI_DRAW_LIST* list, const UI_CONTEXT* context, const UI_BOX* box, const UI_THEME* theme, E_UI_AXIS axis, f32 scale, UI_RECT scissor) {
    UI_SCROLLBAR bar;
    if (!ui_scrollbar_get(box, axis, &bar)) return;
    const UI_RECT* track = &bar.track;
    Vector2 pointer = context->pointer.position;
    b8 hovered = context->pointer_present && pointer.x >= track->x - 4.0f && pointer.x <= track->x + track->w + 2.0f &&
                 pointer.y >= track->y - 4.0f && pointer.y <= track->y + track->h + 2.0f;
    b8 dragged = context->scrollbar_drag_id == box->id && context->scrollbar_drag_axis == axis;
    // Stronger than the theme says: browsers draw them wider.
    Color colors[2] = {theme->scrollbar_track, theme->scrollbar_thumb};
    colors[0].a *= 1.6f;
    colors[1].a = ui_clamp(colors[1].a * (dragged ? 2.7f : hovered ? 2.0f : 1.33f), 0.0f, 1.0f);
    const UI_RECT rects[2] = {rect_pixels(bar.track, scale), rect_pixels(bar.thumb, scale)};
    for (u32 i = 0; i < 2; ++i) {
        UI_VERTEX* v = quad_push(list, 0, scissor);
        if (!v) return;
        const UI_RECT* r = &rects[i];
        Vector4 none = {{{0.0f, 0.0f, 0.0f, 0.0f}}};
        Vector4 params = {{{(axis == UI_AXIS_X ? r->h : r->w) * 0.5f, 0.0f, (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
        quad_write(v, r->x, r->y, r->x + r->w, r->y + r->h, 0.0f, 0.0f, 0.0f, 0.0f, colors[i], params, none);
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
    // Order matches ui_quad_indices: TL, BR, BL, TR.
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

// With soft edges, unlike draw_line_quad: a turned box. is_round: its ends are half circles, so that the parts of a curve join.
static void draw_line_smooth(UI_DRAW_LIST* list, f32 x0, f32 y0, f32 x1, f32 y1, f32 thickness, b8 is_round, Vector4 color, UI_RECT scissor) {
    const f32 dx = x1 - x0, dy = y1 - y0, len = ysqrt(dx * dx + dy * dy);
    if (len < 0.001f || thickness <= 0.0f) return;
    const f32 hh = thickness * 0.5f, hw = len * 0.5f + (is_round ? hh : 0.0f), cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
    // One pixel more on each side, where the edges fade out.
    const f32 ux = dx / len, uy = dy / len, w = hw + 1.0f, h = hh + 1.0f;
    const UI_RECT bounds = {(x0 < x1 ? x0 : x1) - h, (y0 < y1 ? y0 : y1) - h, (dx < 0.0f ? -dx : dx) + h * 2.0f, (dy < 0.0f ? -dy : dy) + h * 2.0f};
    if (!rects_overlap(bounds, scissor)) return;
    UI_VERTEX* v = quad_push(list, 0, scissor);
    if (!v) return;
    const f32 lx[4] = {-w, w, -w, w}, ly[4] = {-h, h, h, -h};
    for (u32 i = 0; i < 4; ++i) {
        v[i].position = (Vector2){{{cx + lx[i] * ux - ly[i] * uy, cy + lx[i] * uy + ly[i] * ux}}};
        v[i].texcoord = (Vector2){{{UI_LINE_TEXCOORD, UI_LINE_TEXCOORD}}};
        v[i].color = color;
        v[i].rect = (Vector4){{{lx[i], ly[i], hw, hh}}};
        v[i].params = (Vector4){{{is_round ? hh : 0.0f, 0.0f, (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
        v[i].border_color = (Vector4){0};
    }
}

static void draw_custom(UI_DRAW_LIST* list, const UI_DRAW_CONFIG* config, const UI_BOX* box, f32 scale, UI_RECT scissor) {
    draw_box(list, box, scale, scissor);
    const UI_PAINT_LIST* paint = box->paint;
    if (!paint || !paint->cmds || paint->count == 0) return;

    // Clip custom painting to the box's rectangle.
    UI_RECT br = box_pixels(box, scale);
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
                const f32 x0 = ox + c->p[0] * scale, y0 = oy + c->p[1] * scale, x1 = ox + c->p[2] * scale, y1 = oy + c->p[3] * scale;
                // Those along the pixels stay sharp, like the lines of a grid.
                if (x0 == x1 || y0 == y1) draw_line_quad(list, x0, y0, x1, y1, c->thickness * scale, c->color, clip);
                else draw_line_smooth(list, x0, y0, x1, y1, c->thickness * scale, false, c->color, clip);
            } break;
            case UI_PAINT_BEZIER: {
                // Its handles are as long as it at most, so this is near its length.
                const f32 reach = ((c->p[6] > c->p[0] ? c->p[6] - c->p[0] : c->p[0] - c->p[6]) + (c->p[7] > c->p[1] ? c->p[7] - c->p[1] : c->p[1] - c->p[7])) * scale;
                const u32 segs = reach < 160.0f ? 16 : reach > 640.0f ? 64 : (u32)(reach * 0.1f);
                // Round ends would be seen twice where a color lets something through.
                const b8 is_round = c->color.a >= 1.0f;
                f32 px = ox + c->p[0] * scale, py = oy + c->p[1] * scale;
                for (u32 s = 1; s <= segs; ++s) {
                    f32 t = (f32)s / (f32)segs;
                    f32 it = 1.0f - t;
                    f32 b0 = it * it * it, b1 = 3.0f * it * it * t, b2 = 3.0f * it * t * t, b3 = t * t * t;
                    f32 nx = ox + (b0 * c->p[0] + b1 * c->p[2] + b2 * c->p[4] + b3 * c->p[6]) * scale;
                    f32 ny = oy + (b0 * c->p[1] + b1 * c->p[3] + b2 * c->p[5] + b3 * c->p[7]) * scale;
                    draw_line_smooth(list, px, py, nx, ny, c->thickness * scale, is_round, c->color, clip);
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
            case UI_PAINT_DOTS: {
                const f32 step = c->p[2] * scale, size = c->p[3] * scale;
                if (step < 2.0f || size <= 0.0f) break;
                const f32 whole = size < 1.0f ? 1.0f : floor_f(size + 0.5f);
                const f32 right = clip.x + clip.w, bottom = clip.y + clip.h;
                const Vector4 params = {{{0.0f, 0.0f, (f32)UI_VERTEX_MODE_BOX, 0.0f}}};
                for (f32 y = oy + c->p[1] * scale; y - size < bottom && y < oy + c->p[5] * scale; y += step) {
                    if (y + size < clip.y) continue;
                    for (f32 x = ox + c->p[0] * scale; x - size < right && x < ox + c->p[4] * scale; x += step) {
                        if (x + size < clip.x) continue;
                        UI_VERTEX* v = quad_push(list, 0, clip);
                        if (!v) break;
                        const f32 x0 = floor_f(x - whole * 0.5f + 0.5f), y0 = floor_f(y - whole * 0.5f + 0.5f);
                        quad_write(v, x0, y0, x0 + whole, y0 + whole, 0.0f, 0.0f, 0.0f, 0.0f, c->color, params, none);
                    }
                }
            } break;
            case UI_PAINT_TEXT: {
                if (!paint->text || c->text_length == 0 || !config->fonts || !config->text_arena) break;
                LINEAR_ALLOCATOR* arena = config->text_arena;
                u64 mark = arena->allocated;
                UI_TEXT_LAYOUT layout;
                UI_TEXT_DESC desc = {.text = paint->text + c->text_offset, .length = c->text_length, .font_size = c->thickness};
                if (ui_text_box_layout(config->fonts, &desc, UI_TEXT_ALIGN_START, scale, 0.0f, arena, &layout)) {
                    draw_layout_glyphs(list, arena, &layout, 0, layout.width, ox + c->p[0] * scale, oy + c->p[1] * scale, c->color, clip);
                }
                arena->allocated = mark;
            } break;
            default: break;
        }
    }
}

// Where a box can draw something, UI units: its focus ring, a slider's thumb and a text that is too large go outside of it.
static UI_RECT box_reach(const UI_BOX* box) {
    const f32 more_w = box->natural[0] - box->rect.w, more_h = box->text_height + box->layout.padding.top + box->layout.padding.bottom - box->rect.h;
    const f32 x = 16.0f + box->style.font_size + (more_w > 0.0f ? more_w : 0.0f), y = 16.0f + box->style.font_size + (more_h > 0.0f ? more_h : 0.0f);
    return (UI_RECT){box->rect.x - x, box->rect.y - y, box->rect.w + x * 2.0f, box->rect.h + y * 2.0f};
}

void ui_draw_build(UI_CONTEXT* context, const UI_DRAW_CONFIG* config, UI_DRAW_LIST* list) {
    if (!list) return;
    list->quad_count = 0;
    list->batch_count = 0;
    list->overflowed = false;
    if (!context || !config) return;
    list->fonts = config->fonts;
    f32 scale = config->scale > 0.0f ? config->scale : 1.0f;
    const UI_THEME default_theme = config->theme ? *config->theme : ui_theme_default_dark();

    const UI_DRAW_ITEM* files_item = 0;  // files are over it: its highlight comes after everything in it
    for (u32 i = 0; i < context->draw_order_count; ++i) {
        const UI_DRAW_ITEM* item = &context->draw_order[i];
        const UI_BOX* box = &context->boxes[item->box];
        if (files_item && ((box->flags & (UI_BOX_FLAG_POPUP | UI_BOX_FLAG_OVERLAY)) || !is_within(context, item->box, files_item->box))) {
            draw_files_over(list, config, context, files_item, scale, &default_theme);
            files_item = 0;
        }
        if (context->files_over_id != UI_ID_NONE && box->id == context->files_over_id) files_item = item;
        UI_RECT scissor = scissor_from_clip(rect_scale(item->clip, scale), config->viewport_width, config->viewport_height);
        if (scissor.w <= 0.0f || scissor.h <= 0.0f) continue;
        const b8 is_in_view = rects_overlap(rect_scale(box->rect, scale), scissor);
        b8 is_in_clip = true;
        if (config->clip.w > 0.0f && config->clip.h > 0.0f) {
            scissor = rect_intersect(scissor, config->clip);
            if (scissor.w <= 0.0f || scissor.h <= 0.0f) continue;
            is_in_clip = rects_overlap(rect_scale(box_reach(box), scale), scissor);
        }
        const UI_THEME* theme = box->theme ? box->theme : &default_theme;
        list->box_first_quad = list->quad_count;
        list->box_opacity = box->opacity;
        draw_shadow(list, box, scale, scissor);  // also of a box that is itself out of view
        if (!is_in_view || !is_in_clip) {
            box_fade(list);
            continue;
        }
        if (box->role == UI_ROLE_CHECKBOX) {
            draw_checkbox(list, config, context, box, theme, scale, scissor);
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
                draw_number_fill(list, box, theme, scale, scissor);
                draw_text_input(list, config, context, box, scale, scissor);
            } else {
                draw_text(list, config, context, box, scale, scissor);
            }
        }
        draw_scrollbar(list, context, box, theme, UI_AXIS_Y, scale, scissor);
        draw_scrollbar(list, context, box, theme, UI_AXIS_X, scale, scissor);
        draw_focus_ring(list, box, scale, theme->focus_ring, scissor);
        box_fade(list);
    }
    if (files_item) draw_files_over(list, config, context, files_item, scale, &default_theme);
    list->box_opacity = 1.0f;
    if (list->flush) list_flush(list);
}
