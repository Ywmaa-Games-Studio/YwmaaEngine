#include "ui_paint_software.h"

#include "core/logger.h"
#include "core/ymemory.h"

// Lengths and positions here are in 1/256 pixels ("fixed") unless they say pixels. The middle of pixel x is x * 256 + 128.
// How much of a pixel something covers is 0..256.

//START Small math
static i32 min_i(i32 a, i32 b) {
    return a < b ? a : b;
}
static i32 max_i(i32 a, i32 b) {
    return a > b ? a : b;
}
static i32 clamp_i(i32 v, i32 low, i32 high) {
    return v < low ? low : (v > high ? high : v);
}

// Called in many places, once per quad: smaller as a function of its own.
__attribute__((noinline)) static i32 fixed_from(f32 v) {
    v = v < -4.0e6f ? -4.0e6f : (v > 4.0e6f ? 4.0e6f : v);
    v *= 256.0f;
    return (i32)(v < 0.0f ? v - 0.5f : v + 0.5f);
}

// The first pixel whose middle is at or after v: what a GPU draws between two edges.
static i32 first_pixel(i32 v) {
    return (v + 127) >> 8;
}

static u32 square_root(u32 v) {
    u32 root = 0;
    for (u32 bit = 1u << 30; bit; bit >>= 2) {
        if (v >= root + bit) {
            v -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
    }
    return root;
}

static i32 hypotenuse(i32 x, i32 y) {
    // Large ones a little less exactly, so that 32 bits are enough.
    if ((x | y) >= 1 << 15) return (i32)square_root((u32)(x >> 4) * (u32)(x >> 4) + (u32)(y >> 4) * (u32)(y >> 4)) << 4;
    return (i32)square_root((u32)x * (u32)x + (u32)y * (u32)y);
}

// The other side of a triangle: how wide a circle is at this height.
static i32 circle_width(i32 radius, i32 height) {
    if (height >= radius) return 0;
    if (radius >= 1 << 15) return (i32)square_root((u32)(radius >> 4) * (u32)(radius >> 4) - (u32)(height >> 4) * (u32)(height >> 4)) << 4;
    return (i32)square_root((u32)radius * (u32)radius - (u32)height * (u32)height);
}

static b8 is_empty(UI_PIXEL_RECT r) {
    return r.x0 >= r.x1 || r.y0 >= r.y1;
}
__attribute__((noinline)) static UI_PIXEL_RECT intersect(UI_PIXEL_RECT a, UI_PIXEL_RECT b) {
    return (UI_PIXEL_RECT){(i16)max_i(a.x0, b.x0), (i16)max_i(a.y0, b.y0), (i16)min_i(a.x1, b.x1), (i16)min_i(a.y1, b.y1)};
}
static UI_PIXEL_RECT join(UI_PIXEL_RECT a, UI_PIXEL_RECT b) {
    return (UI_PIXEL_RECT){(i16)min_i(a.x0, b.x0), (i16)min_i(a.y0, b.y0), (i16)max_i(a.x1, b.x1), (i16)max_i(a.y1, b.y1)};
}
static i32 pixels_in(UI_PIXEL_RECT r) {
    return (r.x1 - r.x0) * (r.y1 - r.y0);
}
static b8 pixel_rects_equal(UI_PIXEL_RECT a, UI_PIXEL_RECT b) {
    return a.x0 == b.x0 && a.y0 == b.y0 && a.x1 == b.x1 && a.y1 == b.y1;
}

static i16 pixel_limit(i32 v) {
    return (i16)clamp_i(v, -32768, 32767);
}
// The pixels a GPU would draw between these edges.
static UI_PIXEL_RECT pixels_between(i32 x0, i32 y0, i32 x1, i32 y1) {
    return (UI_PIXEL_RECT){pixel_limit(first_pixel(x0)), pixel_limit(first_pixel(y0)), pixel_limit(first_pixel(x1)), pixel_limit(first_pixel(y1))};
}
//END Small math

//START Colors
// 8 bits each: red lowest, alpha highest.
static u32 color_pack(Vector4 c) {
    const f32 v[4] = {c.r, c.g, c.b, c.a};
    u32 packed = 0;
    for (u32 i = 0; i < 4; ++i) packed |= (u32)(v[i] <= 0.0f ? 0.0f : (v[i] >= 1.0f ? 255.0f : v[i] * 255.0f + 0.5f)) << (i * 8);
    return packed;
}

static UI_PIXEL color_at(u32 packed, u32 coverage) {
    u32 a = packed >> 24;
    a = ((a + (a >> 7)) * coverage + 128) >> 8;
    return (UI_PIXEL){(u16)((packed & 255) * a), (u16)((packed >> 8 & 255) * a), (u16)((packed >> 16 & 255) * a), (u16)a};
}

static UI_PIXEL pixel_faded(UI_PIXEL p, u32 coverage) {
    if (coverage >= 256) return p;
    return (UI_PIXEL){(u16)(p.r * coverage >> 8), (u16)(p.g * coverage >> 8), (u16)(p.b * coverage >> 8), (u16)((p.a * coverage + 255) >> 8)};
}

static UI_PIXEL pixel_over(UI_PIXEL top, UI_PIXEL under) {
    const u32 keep = 256u - top.a;
    if (!keep) return top;
    return (UI_PIXEL){(u16)(top.r + (under.r * keep >> 8)), (u16)(top.g + (under.g * keep >> 8)), (u16)(top.b + (under.b * keep >> 8)), (u16)(top.a + ((under.a * keep + 255) >> 8))};
}
//END Colors

//START Commands: what one frame draws, small enough to keep
typedef enum E_COMMAND {
    COMMAND_BOX,
    COMMAND_GRADIENT,
    COMMAND_SHADOW,
    COMMAND_GLYPHS,
    COMMAND_IMAGE,
    COMMAND_DISTANCE_FIELD,
    COMMAND_LINE
} E_COMMAND;

typedef struct COMMAND {
    u16 type, size;  // bytes with the padding after it
    UI_PIXEL_RECT area;  // nothing is painted outside
} COMMAND;

typedef struct BOX_COMMAND {
    COMMAND command;
    i32 x0, y0, x1, y1, radius, border;
    u32 color, border_color;
} BOX_COMMAND;

typedef struct GRADIENT_COMMAND {
    BOX_COMMAND box;
    u32 colors[4];  // top-left, bottom-right, bottom-left, top-right
    u32 is_premultiplied;
} GRADIENT_COMMAND;

typedef struct SHADOW_COMMAND {
    COMMAND command;
    i32 x0, y0, x1, y1, radius, sigma;
    i32 box_x0, box_y0, box_x1, box_y1, box_radius;  // nothing is painted in here
    u32 color;
} SHADOW_COMMAND;

typedef struct GLYPH {
    i16 x, y;  // may be outside of the area
    u16 u, v;  // in the picture
    u8 width, height, scale, unused;
} GLYPH;

#define MAX_RUN 32  // glyphs. A longer line is several parts
typedef struct GLYPHS_COMMAND {
    COMMAND command;
    const UI_PICTURE* picture;
    u32 color;
    u32 count;
    GLYPH glyphs[];
} GLYPHS_COMMAND;

typedef struct IMAGE_COMMAND {
    COMMAND command;
    const UI_PICTURE* picture;
    u32 color;
    // 1/65536 pixels of the picture: what is at the middle of the area's first pixel, and how far the next one is.
    i32 u, v, step_u, step_v;
    i32 sharpness;  // of a distance field, 1/65536
} IMAGE_COMMAND;

typedef struct LINE_COMMAND {
    COMMAND command;
    f32 x[4], y[4];  // the corners, in the order of the outline
    u32 color;
    b8 is_smooth;    // soft edges, from how far a pixel is from the line:
    f32 middle_x, middle_y, along_x, along_y, half_length, half_width, radius;
} LINE_COMMAND;

#define COMMAND_MAX_SIZE (sizeof(GLYPHS_COMMAND) + sizeof(GLYPH) * MAX_RUN)

static u32 command_size(u32 size) {
    const u32 alignment = sizeof(void*);
    return (size + alignment - 1) & ~(alignment - 1);
}

static void part_add(UI_SOFTWARE_PAINTER* painter, const COMMAND* command) {
    if (!painter->is_comparing) return;
    const u32 i = painter->part_counts[painter->parts_now]++;
    if (i >= painter->config.parts) return;
    const u8* bytes = (const u8*)command;
    u32 hash = 2166136261u;
    for (u32 b = 0; b < command->size; b += 4) {
        u32 word;
        ycopy_memory(&word, bytes + b, 4);
        hash = (hash ^ word) * 16777619u;
        hash ^= hash >> 15;
    }
    painter->parts[painter->parts_now][i] = (UI_SOFTWARE_PART){hash, command->area};
}

// The line of glyphs is complete.
static void run_end(UI_SOFTWARE_PAINTER* painter) {
    if (!painter->run) return;
    COMMAND* command = (COMMAND*)(void*)(painter->commands + painter->run - 1);
    painter->run = 0;
    command->size = (u16)command_size(command->size);
    painter->command_used += command->size;
    part_add(painter, command);
}

// Zeroed memory for a command. If there is no room, the ones so far are overwritten: then only the parts are of use.
static void* command_reserve(UI_SOFTWARE_PAINTER* painter, u32 size) {
    run_end(painter);
    if (painter->command_used + size > painter->config.command_memory) {
        painter->is_full = true;
        painter->command_used = 0;
    }
    return yzero_memory(painter->commands + painter->command_used, size);
}

static void command_add(UI_SOFTWARE_PAINTER* painter, COMMAND* command, E_COMMAND type, u32 size, UI_PIXEL_RECT area) {
    if (is_empty(area)) return;
    command->type = (u16)type;
    command->size = (u16)command_size(size);
    command->area = area;
    painter->command_used += command->size;
    part_add(painter, command);
}
//END Commands: what one frame draws, small enough to keep

//START Quads to commands
static void box_add(UI_SOFTWARE_PAINTER* painter, const UI_VERTEX* v, UI_PIXEL_RECT clip) {
    GRADIENT_COMMAND* c = command_reserve(painter, command_size(sizeof(GRADIENT_COMMAND)));
    BOX_COMMAND* box = &c->box;
    box->x0 = fixed_from(v[0].position.x);
    box->y0 = fixed_from(v[0].position.y);
    box->x1 = fixed_from(v[1].position.x);
    box->y1 = fixed_from(v[1].position.y);
    box->radius = max_i(fixed_from(v->params.x), 0);
    box->border = max_i(fixed_from(v->params.y), 0);
    box->color = color_pack(v->color);
    if (box->border) box->border_color = color_pack(v->border_color);
    for (u32 i = 0; i < 4; ++i) c->colors[i] = color_pack(v[i].color);
    c->is_premultiplied = v->params.w > 0.5f;
    b8 has_gradient = c->is_premultiplied;
    for (u32 i = 1; i < 4; ++i) has_gradient = has_gradient || c->colors[i] != c->colors[0];
    const UI_PIXEL_RECT area = intersect(pixels_between(box->x0, box->y0, box->x1, box->y1), clip);
    if (has_gradient) {
        command_add(painter, &box->command, COMMAND_GRADIENT, sizeof(GRADIENT_COMMAND), area);
    } else if ((box->color | box->border_color) >> 24) {
        command_add(painter, &box->command, COMMAND_BOX, sizeof(BOX_COMMAND), area);
    }
}

static void line_add(UI_SOFTWARE_PAINTER* painter, const UI_VERTEX* v, UI_PIXEL_RECT clip) {
    static const u8 order[4] = {0, 3, 1, 2};
    LINE_COMMAND* c = command_reserve(painter, command_size(sizeof(LINE_COMMAND)));
    f32 x0 = v->position.x, y0 = v->position.y, x1 = x0, y1 = y0;
    for (u32 i = 0; i < 4; ++i) {
        const f32 x = c->x[i] = v[order[i]].position.x, y = c->y[i] = v[order[i]].position.y;
        x0 = x < x0 ? x : x0;
        y0 = y < y0 ? y : y0;
        x1 = x > x1 ? x : x1;
        y1 = y > y1 ? y : y1;
    }
    c->is_smooth = v->texcoord.x < 0.0f;
    if (c->is_smooth) {
        const f32 width = v[3].rect.x - v[0].rect.x;
        c->middle_x = (v[0].position.x + v[1].position.x) * 0.5f;
        c->middle_y = (v[0].position.y + v[1].position.y) * 0.5f;
        c->along_x = (v[3].position.x - v[0].position.x) / width;
        c->along_y = (v[3].position.y - v[0].position.y) / width;
        c->half_length = v->rect.z;
        c->half_width = v->rect.w;
        c->radius = v->params.x;
    }
    c->color = color_pack(v->color);
    if (c->color >> 24) command_add(painter, &c->command, COMMAND_LINE, sizeof(LINE_COMMAND), intersect(pixels_between(fixed_from(x0), fixed_from(y0), fixed_from(x1), fixed_from(y1)), clip));
}

static void shadow_add(UI_SOFTWARE_PAINTER* painter, const UI_VERTEX* v, UI_PIXEL_RECT clip) {
    SHADOW_COMMAND* c = command_reserve(painter, command_size(sizeof(SHADOW_COMMAND)));
    const f32 x = v->position.x - v->rect.x, y = v->position.y - v->rect.y, half_w = v->rect.z, half_h = v->rect.w;
    c->x0 = fixed_from(x - half_w);
    c->y0 = fixed_from(y - half_h);
    c->x1 = fixed_from(x + half_w);
    c->y1 = fixed_from(y + half_h);
    c->radius = max_i(fixed_from(v->params.x), 0);
    c->sigma = fixed_from(v->params.y);
    const f32 box_x = x - v->border_color.x, box_y = y - v->border_color.y, spread = v->border_color.z;
    c->box_x0 = fixed_from(box_x - half_w + spread);
    c->box_y0 = fixed_from(box_y - half_h + spread);
    c->box_x1 = fixed_from(box_x + half_w - spread);
    c->box_y1 = fixed_from(box_y + half_h - spread);
    c->box_radius = max_i(fixed_from(v->border_color.w), 0);
    c->color = color_pack(v->color);
    const UI_PIXEL_RECT quad = pixels_between(fixed_from(v[0].position.x), fixed_from(v[0].position.y), fixed_from(v[1].position.x), fixed_from(v[1].position.y));
    if (c->color >> 24) command_add(painter, &c->command, COMMAND_SHADOW, sizeof(SHADOW_COMMAND), intersect(quad, clip));
}

static void image_add(UI_SOFTWARE_PAINTER* painter, const UI_VERTEX* v, const UI_PICTURE* picture, UI_PIXEL_RECT clip, E_COMMAND type) {
    IMAGE_COMMAND* c = command_reserve(painter, command_size(sizeof(IMAGE_COMMAND)));
    const f32 w = v[1].position.x - v[0].position.x, h = v[1].position.y - v[0].position.y;
    if (w <= 0.0f || h <= 0.0f) return;
    const UI_PIXEL_RECT area = intersect(pixels_between(fixed_from(v[0].position.x), fixed_from(v[0].position.y), fixed_from(v[1].position.x), fixed_from(v[1].position.y)), clip);
    const f32 step_u = (v[1].texcoord.x - v[0].texcoord.x) * (f32)picture->width / w, step_v = (v[1].texcoord.y - v[0].texcoord.y) * (f32)picture->height / h;
    c->picture = picture;
    c->color = color_pack(v->color);
    c->step_u = (i32)(step_u * 65536.0f + (step_u < 0.0f ? -0.5f : 0.5f));
    c->step_v = (i32)(step_v * 65536.0f + (step_v < 0.0f ? -0.5f : 0.5f));
    // Half a pixel less: a GPU's pixels have their color in the middle.
    const f32 u = v[0].texcoord.x * (f32)picture->width + ((f32)area.x0 + 0.5f - v[0].position.x) * step_u - 0.5f;
    const f32 t = v[0].texcoord.y * (f32)picture->height + ((f32)area.y0 + 0.5f - v[0].position.y) * step_v - 0.5f;
    c->u = (i32)(u * 65536.0f + (u < 0.0f ? -0.5f : 0.5f));
    c->v = (i32)(t * 65536.0f + (t < 0.0f ? -0.5f : 0.5f));
    if (type == COMMAND_DISTANCE_FIELD) {
        // sdf_range of the shader, 255 / 16, and what 1/65536 of alpha is.
        f32 texels = (step_u < 0.0f ? -step_u : step_u) * 0.5f + (step_v < 0.0f ? -step_v : step_v) * 0.5f;
        texels = texels < 0.0625f ? 0.0625f : texels;
        c->sharpness = (i32)(4096.0f / texels);
    }
    if (c->color >> 24) command_add(painter, &c->command, type, sizeof(IMAGE_COMMAND), area);
}

static i32 round_to_i(f32 v) {
    return (i32)(v < 0.0f ? v - 0.5f : v + 0.5f);
}
static b8 is_near(f32 v, i32 whole) {
    return v - (f32)whole < 0.02f && v - (f32)whole > -0.02f;
}

// A glyph joins the line before it if it can: that is smaller, and a line is what changes together.
static void glyph_add(UI_SOFTWARE_PAINTER* painter, const UI_VERTEX* v, const UI_PICTURE* picture, UI_PIXEL_RECT clip) {
    const f32 u0 = v[0].texcoord.x * (f32)picture->width, v0 = v[0].texcoord.y * (f32)picture->height;
    const f32 u1 = v[1].texcoord.x * (f32)picture->width, v1 = v[1].texcoord.y * (f32)picture->height;
    const i32 x = round_to_i(v[0].position.x), y = round_to_i(v[0].position.y), w = round_to_i(u1 - u0), h = round_to_i(v1 - v0);
    const i32 shown_w = round_to_i(v[1].position.x - v[0].position.x), shown_h = round_to_i(v[1].position.y - v[0].position.y);
    const i32 scale = w > 0 ? shown_w / w : 0;
    if (w <= 0 || h <= 0 || w > 255 || h > 255 || scale <= 0 || scale > 255 || scale * w != shown_w || scale * h != shown_h || x < -16384 || x > 16384 || y < -16384 || y > 16384 ||
        !is_near(v[0].position.x, x) || !is_near(v[0].position.y, y) || !is_near(u0, round_to_i(u0)) || !is_near(v0, round_to_i(v0))) {
        image_add(painter, v, picture, clip, COMMAND_IMAGE);
        return;
    }
    const UI_PIXEL_RECT area = intersect((UI_PIXEL_RECT){(i16)x, (i16)y, pixel_limit(x + shown_w), pixel_limit(y + shown_h)}, clip);
    const u32 color = color_pack(v->color);
    if (is_empty(area) || !(color >> 24)) return;

    GLYPHS_COMMAND* run = painter->run ? (GLYPHS_COMMAND*)(void*)(painter->commands + painter->run - 1) : 0;
    if (run) {
        const UI_PIXEL_RECT* r = &run->command.area;
        const i32 gap = (r->y1 - r->y0) * 2 + 8;
        if (run->picture != picture || run->color != color || run->count == MAX_RUN || area.y0 >= r->y1 || area.y1 <= r->y0 || area.x0 > r->x1 + gap || area.x1 < r->x0 - gap) {
            run_end(painter);
            run = 0;
        }
    }
    if (!run) {
        run = command_reserve(painter, COMMAND_MAX_SIZE);
        painter->run = painter->command_used + 1;
        run->command = (COMMAND){COMMAND_GLYPHS, sizeof(GLYPHS_COMMAND), area};
        run->picture = picture;
        run->color = color;
    }
    run->command.area = join(run->command.area, area);
    run->command.size = (u16)(run->command.size + sizeof(GLYPH));
    run->glyphs[run->count++] = (GLYPH){(i16)x, (i16)y, (u16)round_to_i(u0), (u16)round_to_i(v0), (u8)w, (u8)h, (u8)scale, 0};
}

static void quads_add(UI_SOFTWARE_PAINTER* painter, const UI_VERTEX* v, u32 count, UI_TEXTURE texture, UI_RECT scissor) {
    const UI_PICTURE* picture = (const UI_PICTURE*)(const void*)texture;
    const UI_PIXEL_RECT clip = intersect(painter->clip, pixels_between(fixed_from(scissor.x), fixed_from(scissor.y), fixed_from(scissor.x + scissor.w), fixed_from(scissor.y + scissor.h)));
    if (is_empty(clip)) return;
    if (scissor.x != painter->run_scissor.x || scissor.y != painter->run_scissor.y || scissor.w != painter->run_scissor.w || scissor.h != painter->run_scissor.h) run_end(painter);
    painter->run_scissor = scissor;
    for (; count; --count, v += 4) {
        const E_UI_VERTEX_MODE mode = (E_UI_VERTEX_MODE)(i32)(v->params.z + 0.5f);
        if (mode == UI_VERTEX_MODE_BOX) {
            // The corners of a slanted line all have the same place in a box.
            if (v->texcoord.x < 0.0f || (v[0].rect.x == v[1].rect.x && v[0].rect.y == v[1].rect.y)) line_add(painter, v, clip);
            else box_add(painter, v, clip);
        } else if (mode == UI_VERTEX_MODE_SHADOW) {
            shadow_add(painter, v, clip);
        } else if (picture && picture->pixels) {
            if (mode == UI_VERTEX_MODE_GLYPH) glyph_add(painter, v, picture, clip);
            else image_add(painter, v, picture, clip, mode == UI_VERTEX_MODE_IMAGE ? COMMAND_IMAGE : COMMAND_DISTANCE_FIELD);
        }
    }
}

static void list_flushed(void* user_data, const UI_DRAW_LIST* list) {
    for (u32 b = 0; b < list->batch_count; ++b) {
        const UI_DRAW_BATCH* batch = &list->batches[b];
        quads_add(user_data, &list->vertices[(u64)batch->first_quad * 4], batch->quad_count, batch->texture, batch->scissor);
    }
}
//END Quads to commands

//START Painting
// The part of the display that is in the buffer.
typedef struct STRIP {
    const UI_PIXEL_FORMAT* format;
    u8* pixels;
    UI_PIXEL_RECT area;
} STRIP;

static void* strip_at(const STRIP* strip, i32 x, i32 y) {
    return strip->pixels + (u32)((y - strip->area.y0) * (strip->area.x1 - strip->area.x0) + (x - strip->area.x0)) * strip->format->size;
}

// Shadows and gradients have fewer steps in RGB565 than they need, so their rounding differs from pixel to pixel.
static const u8 dither_rows[4][7] = {{8, 136, 40, 168, 8, 136, 40}, {200, 72, 232, 104, 200, 72, 232}, {56, 184, 24, 152, 56, 184, 24}, {248, 120, 216, 88, 248, 120, 216}};
static const u8* dither_at(i32 x, i32 y) {
    return &dither_rows[y & 3][x & 3];
}

#define CHUNK 16  // pixels that are prepared at a time. A multiple of 4 for dither

typedef struct SPAN {
    const STRIP* strip;
    i32 x, y;      // the next pixel
    u32 count;     // of colors
    b8 dither;
    UI_PIXEL colors[CHUNK];
} SPAN;

static void span_flush(SPAN* span) {
    if (span->count) span->strip->format->mix(strip_at(span->strip, span->x, span->y), span->count, span->colors, span->dither ? dither_at(span->x, span->y) : 0);
    span->x += (i32)span->count;
    span->count = 0;
}
static void span_add(SPAN* span, UI_PIXEL color) {
    span->colors[span->count++] = color;
    if (span->count == CHUNK) span_flush(span);
}

// rounded_box_distance of the shader. x and y: how far outside of the box's edges, negative inside.
static i32 rounded_distance(i32 x, i32 y, i32 radius) {
    if (x + radius <= 0 || y + radius <= 0) return max_i(x, y);
    return hypotenuse(x + radius, y + radius) - radius;
}

static UI_PIXEL box_pixel(UI_PIXEL color, u32 border_color, i32 border, i32 distance) {
    const i32 coverage = clamp_i(128 - distance, 0, 256);
    if (!coverage) return (UI_PIXEL){0};
    if (border) {
        const i32 border_coverage = clamp_i(128 + distance + border, 0, 256);
        if (border_coverage) color = pixel_over(color_at(border_color, (u32)border_coverage), color);
    }
    return pixel_faded(color, (u32)coverage);
}

// One row of a gradient. The corners' colors are mixed in two triangles, as on the GPU.
typedef struct GRADIENT_ROW {
    i32 start[2][4], step[2][4];  // 0..255, 1/65536. [0]: below the diagonal from the top left
    i32 x, middle;                // from this pixel on, the other triangle
    b8 is_premultiplied;
} GRADIENT_ROW;

static void gradient_row_begin(const GRADIENT_COMMAND* c, i32 y, GRADIENT_ROW* row) {
    const f32 w = (f32)(c->box.x1 - c->box.x0) / 256.0f, h = (f32)(c->box.y1 - c->box.y0) / 256.0f;
    const f32 left = (f32)c->box.x0 / 256.0f, down = ((f32)y + 0.5f - (f32)c->box.y0 / 256.0f) / h;
    row->x = c->box.command.area.x0;
    row->is_premultiplied = c->is_premultiplied != 0;
    row->middle = first_pixel(fixed_from(left + w * down));
    const f32 along = ((f32)row->x + 0.5f - left) / w;
    for (u32 i = 0; i < 4; ++i) {
        f32 corner[4];
        for (u32 k = 0; k < 4; ++k) corner[k] = (f32)(c->colors[k] >> (i * 8) & 255) * 65536.0f;
        const f32 across[2] = {corner[1] - corner[2], corner[3] - corner[0]};
        const f32 downward[2] = {corner[2] - corner[0], corner[1] - corner[3]};
        for (u32 t = 0; t < 2; ++t) {
            row->start[t][i] = (i32)(corner[0] + downward[t] * down + across[t] * along + 32768.0f);
            row->step[t][i] = (i32)(across[t] / w);
        }
    }
}

static UI_PIXEL gradient_pixel(const GRADIENT_ROW* row, i32 x) {
    const u32 t = x >= row->middle;
    u32 v[4];
    for (u32 i = 0; i < 4; ++i) v[i] = (u32)clamp_i((row->start[t][i] + row->step[t][i] * (x - row->x)) >> 16, 0, 255);
    const u32 a = v[3] + (v[3] >> 7);
    if (!row->is_premultiplied) return (UI_PIXEL){(u16)(v[0] * a), (u16)(v[1] * a), (u16)(v[2] * a), (u16)a};
    const u32 most = 255 * a;
    for (u32 i = 0; i < 3; ++i) v[i] = v[i] * 256 > most ? most : v[i] * 256;
    return (UI_PIXEL){(u16)v[0], (u16)v[1], (u16)v[2], (u16)a};
}

// The pixels of a row that are at least this far inside of both edges.
static void inside_get(i32 x0, i32 x1, i32 margin, const UI_PIXEL_RECT* area, i32* out_first, i32* out_end) {
    *out_first = clamp_i(first_pixel(x0 + margin), area->x0, area->x1);
    *out_end = clamp_i(((x1 - margin - 128) >> 8) + 1, area->x0, area->x1);
    if (*out_end < *out_first) *out_end = *out_first;
}

static void box_paint(const STRIP* strip, const BOX_COMMAND* c, UI_PIXEL_RECT area) {
    const b8 has_gradient = c->command.type == COMMAND_GRADIENT;
    const UI_PIXEL color = color_at(c->color, 256);
    GRADIENT_ROW gradient;
    for (i32 y = area.y0; y < area.y1; ++y) {
        const i32 middle_y = y * 256 + 128, dy = max_i(c->y0 - middle_y, middle_y - c->y1);
        // Away from the left and right edge, all pixels of a row are as far outside.
        i32 first, end, margin = c->border + 128;
        if (dy > -c->radius) margin = max_i(margin, c->radius);
        inside_get(c->x0, c->x1, margin, &area, &first, &end);
        if (has_gradient) gradient_row_begin((const GRADIENT_COMMAND*)(const void*)c, y, &gradient);
        SPAN span = {.strip = strip, .x = area.x0, .y = y, .dither = has_gradient};
        for (i32 x = area.x0; x < area.x1; ++x) {
            if (x == first && first < end) {
                span_flush(&span);
                const i32 distance = max_i(dy, -margin);
                if (has_gradient) {
                    for (; x < end; ++x) span_add(&span, box_pixel(gradient_pixel(&gradient, x), c->border_color, c->border, distance));
                } else {
                    const UI_PIXEL pixel = box_pixel(color, c->border_color, c->border, distance);
                    if (pixel.a) strip->format->fill(strip_at(strip, first, y), (u32)(end - first), pixel);
                    span.x = x = end;
                }
                if (x == area.x1) break;
            }
            const i32 middle_x = x * 256 + 128, dx = max_i(c->x0 - middle_x, middle_x - c->x1);
            span_add(&span, box_pixel(has_gradient ? gradient_pixel(&gradient, x) : color, c->border_color, c->border, rounded_distance(dx, dy, c->radius)));
        }
        span_flush(&span);
    }
}

//START Shadows
// How much of a Gaussian lies between its middle and i / 16 standard deviations, 0..32768.
static const u16 gaussian[65] = {
    0, 817, 1630, 2437, 3234, 4020, 4790, 5542, 6274, 6983, 7668, 8327, 8958,
    9560, 10132, 10674, 11185, 11665, 12115, 12533, 12922, 13282, 13613, 13917, 14195, 14448,
    14677, 14885, 15071, 15239, 15388, 15521, 15639, 15742, 15834, 15914, 15983, 16044, 16096,
    16142, 16181, 16214, 16242, 16266, 16286, 16303, 16318, 16330, 16340, 16348, 16355, 16360,
    16365, 16369, 16372, 16374, 16376, 16378, 16379, 16380, 16381, 16382, 16382, 16383, 16383
};

typedef struct BLUR {
    i32 end;    // 4 standard deviations: everything is within
    u32 scale;  // fixed to 1/256 of a step in the table, with 10 more bits
} BLUR;

static i32 gaussian_up_to(const BLUR* blur, i32 distance) {
    const i32 length = distance < 0 ? -distance : distance;
    i32 v = 32768 / 2;
    if (length < blur->end) {
        const u32 at = (u32)length * blur->scale >> 10, i = at >> 8;
        v = i < 64 ? gaussian[i] + (((gaussian[i + 1] - gaussian[i]) * (i32)(at & 255) + 128) >> 8) : v;
    }
    return distance < 0 ? -v : v;
}

// rounded_box_blurred of the shader: one row is made of up to 6 bars, each as wide as the box is at its height.
typedef struct SHADOW_ROW {
    u32 count;
    i32 half_width[6], weight[6];  // weight: of all together at most 32768
} SHADOW_ROW;

static void shadow_row_begin(const SHADOW_COMMAND* c, const BLUR* blur, i32 y, SHADOW_ROW* row) {
    const i32 half_h = (c->y1 - c->y0) / 2, half_w = (c->x1 - c->x0) / 2, middle = c->y0 + half_h;
    const i32 low = clamp_i(-3 * c->sigma, y - middle - half_h, y - middle + half_h), high = clamp_i(3 * c->sigma, y - middle - half_h, y - middle + half_h);
    i32 from = low, below = gaussian_up_to(blur, low);
    row->count = 0;
    for (i32 i = 0; i < 6; ++i) {
        const i32 to = low + (high - low) * (i + 1) / 6, up_to = gaussian_up_to(blur, to);
        const i32 height = y - middle - (from + to) / 2, into_corner = (height < 0 ? -height : height) - (half_h - c->radius);
        const i32 half_width = into_corner > 0 ? half_w - c->radius + circle_width(c->radius, into_corner) : half_w;
        if (row->count && row->half_width[row->count - 1] == half_width) {
            row->weight[row->count - 1] += up_to - below;
        } else {
            row->half_width[row->count] = half_width;
            row->weight[row->count++] = up_to - below;
        }
        from = to;
        below = up_to;
    }
}

static i32 shadow_coverage(const SHADOW_ROW* row, const BLUR* blur, i32 x) {
    i32 sum = 0;
    for (u32 i = 0; i < row->count; ++i) {
        sum += ((gaussian_up_to(blur, x + row->half_width[i]) - gaussian_up_to(blur, x - row->half_width[i])) * row->weight[i]) >> 15;
    }
    return clamp_i((sum + 64) >> 7, 0, 256);
}

static void shadow_paint(const STRIP* strip, const SHADOW_COMMAND* c, UI_PIXEL_RECT area) {
    const b8 is_sharp = c->sigma < 64;
    const BLUR blur = {c->sigma * 4, is_sharp ? 0 : (u32)(16 * 256 * 1024 / c->sigma)};
    const i32 middle_x = c->x0 + (c->x1 - c->x0) / 2;
    for (i32 y = area.y0; y < area.y1; ++y) {
        const i32 at_y = y * 256 + 128;
        const i32 dy = max_i(c->y0 - at_y, at_y - c->y1), box_dy = max_i(c->box_y0 - at_y, at_y - c->box_y1);
        // Nothing under the box.
        i32 skip = area.x0, skip_end = area.x0;
        if (box_dy <= -128) inside_get(c->box_x0, c->box_x1, box_dy > -c->box_radius ? max_i(c->box_radius, 128) : 128, &area, &skip, &skip_end);
        SHADOW_ROW row = {0};
        i32 same = area.x0, same_end = area.x0;  // where the row has one color
        if (!is_sharp) {
            shadow_row_begin(c, &blur, at_y, &row);
            i32 narrowest = row.half_width[0];
            for (u32 i = 1; i < row.count; ++i) narrowest = min_i(narrowest, row.half_width[i]);
            inside_get(middle_x - narrowest, middle_x + narrowest, blur.end, &area, &same, &same_end);
        }
        i32 same_coverage = -1;
        SPAN span = {.strip = strip, .x = area.x0, .y = y, .dither = true};
        for (i32 x = area.x0; x < area.x1; ++x) {
            if (x == skip && skip < skip_end) {
                span_flush(&span);
                span.x = x = skip_end;
                if (x >= area.x1) break;
            }
            const i32 at_x = x * 256 + 128;
            i32 coverage;
            if (is_sharp) {
                coverage = clamp_i(128 - rounded_distance(max_i(c->x0 - at_x, at_x - c->x1), dy, c->radius), 0, 256);
            } else if (x >= same && x < same_end) {
                if (same_coverage < 0) same_coverage = shadow_coverage(&row, &blur, at_x - middle_x);
                coverage = same_coverage;
            } else {
                coverage = shadow_coverage(&row, &blur, at_x - middle_x);
            }
            if (box_dy < 128) coverage = (coverage * clamp_i(128 + rounded_distance(max_i(c->box_x0 - at_x, at_x - c->box_x1), box_dy, c->box_radius), 0, 256)) >> 8;
            span_add(&span, color_at(c->color, (u32)coverage));
        }
        span_flush(&span);
    }
}
//END Shadows

//START Glyphs and images
static void glyphs_paint(const STRIP* strip, const GLYPHS_COMMAND* c, UI_PIXEL_RECT area) {
    const UI_PICTURE* picture = c->picture;
    const u32 bits = picture->bits_per_pixel, most = (1u << bits) - 1, to_255 = 255 / most;
    const UI_PIXEL color = color_at(c->color, 256);
    if (picture->format != UI_PICTURE_ALPHA) return;
    for (u32 i = 0; i < c->count; ++i) {
        const GLYPH* g = &c->glyphs[i];
        const i32 scale = g->scale;
        const UI_PIXEL_RECT shown = intersect((UI_PIXEL_RECT){g->x, g->y, pixel_limit(g->x + g->width * scale), pixel_limit(g->y + g->height * scale)}, area);
        if (is_empty(shown)) continue;
        for (i32 y = shown.y0; y < shown.y1; ++y) {
            const u32 row = g->v + (u32)(scale == 1 ? y - g->y : (y - g->y) / scale);
            const u8* pixels = (const u8*)picture->pixels + row * picture->row_size;
            u32 column = g->u + (u32)((shown.x0 - g->x) / scale);
            i32 repeat = scale - (shown.x0 - g->x) % scale;
            for (i32 x = shown.x0; x < shown.x1;) {
                u8 coverage[CHUNK];
                const i32 count = min_i(CHUNK, shown.x1 - x);
                for (i32 k = 0; k < count; ++k) {
                    const u32 bit = column * bits;
                    coverage[k] = (u8)((pixels[bit >> 3] >> (8 - bits - (bit & 7)) & most) * to_255);
                    if (--repeat == 0) {
                        column++;
                        repeat = scale;
                    }
                }
                strip->format->cover(strip_at(strip, x, y), (u32)count, color, coverage);
                x += count;
            }
        }
    }
}

static u32 picture_pixel(const UI_PICTURE* picture, i32 x, i32 y) {
    x = clamp_i(x, 0, (i32)picture->width - 1);
    y = clamp_i(y, 0, (i32)picture->height - 1);
    const u8* row = (const u8*)picture->pixels + (u32)y * picture->row_size;
    if (picture->format == UI_PICTURE_RGBA) return row[x * 4] | (u32)row[x * 4 + 1] << 8 | (u32)row[x * 4 + 2] << 16 | (u32)row[x * 4 + 3] << 24;
    if (picture->format == UI_PICTURE_RGB565) {
        const u32 v = ((const u16*)(const void*)row)[x], r = v >> 11, g = v >> 5 & 63, b = v & 31;
        return (r << 3 | r >> 2) | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2) << 16 | 0xFF000000u;
    }
    const u32 bits = picture->bits_per_pixel, bit = (u32)x * bits, most = (1u << bits) - 1;
    return 0x00FFFFFFu | (row[bit >> 3] >> (8 - bits - (bit & 7)) & most) * (255 / most) << 24;
}

// Between four pixels, as a GPU does. Each of the four channels 0..65280.
static void picture_sample(const UI_PICTURE* picture, i32 u, i32 v, u32 first_channel, u32* out) {
    const i32 x = u >> 16, y = v >> 16;
    const u32 right = (u32)u >> 8 & 255, down = (u32)v >> 8 & 255;
    const u32 a = picture_pixel(picture, x, y);
    if (!right && !down) {
        for (u32 i = first_channel; i < 4; ++i) out[i] = (a >> (i * 8) & 255) << 8;
        return;
    }
    const u32 b = picture_pixel(picture, x + 1, y), c = picture_pixel(picture, x, y + 1), d = picture_pixel(picture, x + 1, y + 1);
    for (u32 i = first_channel; i < 4; ++i) {
        const u32 s = i * 8, top = (a >> s & 255) * (256 - right) + (b >> s & 255) * right, bottom = (c >> s & 255) * (256 - right) + (d >> s & 255) * right;
        out[i] = (top * (256 - down) + bottom * down) >> 8;
    }
}

static void image_paint(const STRIP* strip, const IMAGE_COMMAND* c, UI_PIXEL_RECT area) {
    const b8 is_field = c->command.type == COMMAND_DISTANCE_FIELD;
    const u32 tint_a = (c->color >> 24) + (c->color >> 31);
    for (i32 y = area.y0; y < area.y1; ++y) {
        const i32 v = c->v + c->step_v * (y - c->command.area.y0);
        SPAN span = {.strip = strip, .x = area.x0, .y = y, .dither = c->picture->format == UI_PICTURE_RGBA && !is_field};
        for (i32 x = area.x0; x < area.x1; ++x) {
            const i32 u = c->u + c->step_u * (x - c->command.area.x0);
            u32 s[4];
            picture_sample(c->picture, u, v, is_field ? 3 : 0, s);
            if (is_field) {
                // The outline is where alpha is 128.
                const i32 from_outline = clamp_i((i32)s[3] - 32768, -32000, 32000);
                span_add(&span, color_at(c->color, (u32)clamp_i(((from_outline * (c->sharpness >> 4)) >> 12) + 128, 0, 256)));
                continue;
            }
            const u32 alpha = ((s[3] + (s[3] >> 8)) * tint_a) >> 16;  // 0..256
            UI_PIXEL p = {.a = (u16)alpha};
            p.r = (u16)((s[0] * (c->color & 255) / 255 * alpha) >> 8);
            p.g = (u16)((s[1] * (c->color >> 8 & 255) / 255 * alpha) >> 8);
            p.b = (u16)((s[2] * (c->color >> 16 & 255) / 255 * alpha) >> 8);
            span_add(&span, p);
        }
        span_flush(&span);
    }
}
//END Glyphs and images

// Pixels whose middle is inside, without soft edges, as on the GPU.
static void line_paint(const STRIP* strip, const LINE_COMMAND* c, UI_PIXEL_RECT area) {
    const UI_PIXEL color = color_at(c->color, 256);
    for (i32 y = area.y0; y < area.y1; ++y) {
        const f32 at = (f32)y + 0.5f;
        f32 left = 1.0e6f, right = -1.0e6f;
        for (u32 i = 0; i < 4; ++i) {
            const f32 x0 = c->x[i], y0 = c->y[i], x1 = c->x[(i + 1) & 3], y1 = c->y[(i + 1) & 3];
            if ((y0 > at) == (y1 > at)) continue;
            const f32 x = x0 + (x1 - x0) * (at - y0) / (y1 - y0);
            left = x < left ? x : left;
            right = x > right ? x : right;
        }
        if (left > right) continue;
        if (c->is_smooth) {
            const i32 from = clamp_i(first_pixel(fixed_from(left)), area.x0, area.x1), to = clamp_i(first_pixel(fixed_from(right)), area.x0, area.x1);
            SPAN span = {.strip = strip, .x = from, .y = y};
            for (i32 x = from; x < to; ++x) {
                const f32 dx = (f32)x + 0.5f - c->middle_x, dy = at - c->middle_y;
                const f32 along = dx * c->along_x + dy * c->along_y, across = dy * c->along_x - dx * c->along_y;
                const i32 distance = rounded_distance(fixed_from((along < 0.0f ? -along : along) - c->half_length), fixed_from((across < 0.0f ? -across : across) - c->half_width), fixed_from(c->radius));
                span_add(&span, color_at(c->color, (u32)clamp_i(128 - distance, 0, 256)));
            }
            span_flush(&span);
            continue;
        }
        const i32 first = clamp_i(first_pixel(fixed_from(left)), area.x0, area.x1), end = clamp_i(first_pixel(fixed_from(right)), area.x0, area.x1);
        if (first < end) strip->format->fill(strip_at(strip, first, y), (u32)(end - first), color);
    }
}

// Whether nothing under this box can be seen in an area.
static b8 is_hiding(const COMMAND* command, UI_PIXEL_RECT area) {
    if (command->type != COMMAND_BOX) return false;
    const BOX_COMMAND* c = (const BOX_COMMAND*)(const void*)command;
    if (c->color >> 24 != 255 || !pixel_rects_equal(intersect(command->area, area), area)) return false;
    // A corner's arc is 0.3 radii away from the corner.
    const i32 inset = c->radius * 5 / 16 + (c->radius ? 256 : 0) + 128;
    return c->x0 + inset <= area.x0 * 256 + 128 && c->y0 + inset <= area.y0 * 256 + 128 && c->x1 - inset >= area.x1 * 256 - 128 && c->y1 - inset >= area.y1 * 256 - 128;
}

static void strip_paint(const UI_SOFTWARE_PAINTER* painter, const STRIP* strip) {
    u32 start = 0;
    b8 is_hidden = false;
    for (u32 at = 0; at < painter->command_used;) {
        const COMMAND* command = (const COMMAND*)(const void*)(painter->commands + at);
        if (is_hiding(command, strip->area)) {
            start = at;
            is_hidden = true;
        }
        at += command->size;
    }
    if (!is_hidden) {
        const UI_PIXEL background = color_at(color_pack(painter->config.background) | 0xFF000000u, 256);
        strip->format->fill(strip->pixels, (u32)pixels_in(strip->area), background);
    }
    for (u32 at = start; at < painter->command_used;) {
        const COMMAND* command = (const COMMAND*)(const void*)(painter->commands + at);
        at += command->size;
        const UI_PIXEL_RECT area = intersect(command->area, strip->area);
        if (is_empty(area)) continue;
        switch ((E_COMMAND)command->type) {
            case COMMAND_BOX:
            case COMMAND_GRADIENT: box_paint(strip, (const BOX_COMMAND*)(const void*)command, area); break;
            case COMMAND_SHADOW: shadow_paint(strip, (const SHADOW_COMMAND*)(const void*)command, area); break;
            case COMMAND_GLYPHS: glyphs_paint(strip, (const GLYPHS_COMMAND*)(const void*)command, area); break;
            case COMMAND_IMAGE:
            case COMMAND_DISTANCE_FIELD: image_paint(strip, (const IMAGE_COMMAND*)(const void*)command, area); break;
            case COMMAND_LINE: line_paint(strip, (const LINE_COMMAND*)(const void*)command, area); break;
        }
    }
}
//END Painting

//START What changed
static UI_PIXEL_RECT display_area(const UI_SOFTWARE_PAINTER* painter) {
    return (UI_PIXEL_RECT){0, 0, (i16)painter->config.width, (i16)painter->config.height};
}

// Sending an area costs a little by itself, so near ones become one.
#define JOIN_PIXELS 256

static void area_add(UI_SOFTWARE_PAINTER* painter, UI_PIXEL_RECT area) {
    const i32 alignment = (i32)painter->config.area_alignment;
    area = intersect(area, display_area(painter));
    if (is_empty(area)) return;
    area = (UI_PIXEL_RECT){(i16)(area.x0 / alignment * alignment), (i16)(area.y0 / alignment * alignment), (i16)((area.x1 + alignment - 1) / alignment * alignment), (i16)((area.y1 + alignment - 1) / alignment * alignment)};
    for (;;) {
        // The one it fits best with: how many pixels more that is.
        i32 best = -1, least = JOIN_PIXELS;
        if (painter->area_count == UI_SOFTWARE_MAX_AREAS) least = 0x7FFFFFFF;
        for (u32 i = 0; i < painter->area_count; ++i) {
            const i32 more = pixels_in(join(area, painter->areas[i])) - pixels_in(area) - pixels_in(painter->areas[i]);
            if (more < least) {
                least = more;
                best = (i32)i;
            }
        }
        if (best < 0) break;
        area = join(area, painter->areas[best]);
        painter->areas[best] = painter->areas[--painter->area_count];
    }
    painter->areas[painter->area_count++] = area;
}

static b8 parts_equal(const UI_SOFTWARE_PART* a, const UI_SOFTWARE_PART* b) {
    return a->hash == b->hash && pixel_rects_equal(a->area, b->area);
}

// What both frames have in the same order looks the same. The places of everything else, old and new, are painted.
static void parts_compare(UI_SOFTWARE_PAINTER* painter) {
    const UI_SOFTWARE_PART* now = painter->parts[painter->parts_now];
    const UI_SOFTWARE_PART* old = painter->parts[painter->parts_now ^ 1];
    const u32 now_count = painter->part_counts[painter->parts_now], old_count = painter->part_counts[painter->parts_now ^ 1];
    u32 n = 0, o = 0;
    while (n < now_count && o < old_count) {
        if (parts_equal(&now[n], &old[o])) {
            n++;
            o++;
            continue;
        }
        // The nearest pair that is the same, a few steps away in both together.
        u32 skip_now = 1, skip_old = 1;
        b8 found = false;
        for (u32 steps = 1; steps < 64 && !found; ++steps) {
            for (u32 s = 0; s <= steps && !found; ++s) {
                if (n + s >= now_count || o + steps - s >= old_count || !parts_equal(&now[n + s], &old[o + steps - s])) continue;
                skip_now = s;
                skip_old = steps - s;
                found = true;
            }
        }
        for (; skip_now; --skip_now) area_add(painter, now[n++].area);
        for (; skip_old; --skip_old) area_add(painter, old[o++].area);
    }
    for (; n < now_count; ++n) area_add(painter, now[n].area);
    for (; o < old_count; ++o) area_add(painter, old[o].area);
}
//END What changed

//START Drawing a frame
// Gives everything that is in painter->clip to quads_add.
typedef struct SOURCE {
    UI_CONTEXT* context;
    UI_DRAW_CONFIG config;
    const UI_DRAW_DATA* data;  // instead of the context
} SOURCE;

static void commands_build(UI_SOFTWARE_PAINTER* painter, SOURCE* source, UI_PIXEL_RECT clip) {
    painter->clip = clip;
    painter->command_used = 0;
    painter->is_full = false;
    painter->run = 0;
    if (source->data) {
        const UI_DRAW_DATA* data = source->data;
        for (u32 i = 0; i < data->command_count; ++i) {
            const UI_DRAW_COMMAND* c = &data->commands[i];
            quads_add(painter, (const UI_VERTEX*)data->vertices + c->vertex_offset, c->index_count / 6, c->texture, c->scissor);
        }
    } else {
        source->config.clip = (UI_RECT){clip.x0, clip.y0, (f32)(clip.x1 - clip.x0), (f32)(clip.y1 - clip.y0)};
        ui_draw_build(source->context, &source->config, &painter->list);
    }
    run_end(painter);
    painter->stats.build_count++;
    const u32 used = painter->is_full ? painter->config.command_memory : painter->command_used;
    if (used > painter->stats.command_bytes) painter->stats.command_bytes = used;
}

static void wait_until_sent(UI_SOFTWARE_PAINTER* painter) {
    if (painter->is_sending) painter->config.wait(painter->config.user_data);
    painter->is_sending = false;
}

// Paints and sends an area whose commands are there.
static void area_paint(UI_SOFTWARE_PAINTER* painter, UI_PIXEL_RECT area) {
    const UI_SOFTWARE_CONFIG* config = &painter->config;
    const i32 alignment = (i32)config->area_alignment;
    i32 rows = (i32)(config->buffer_size / config->format->size) / (area.x1 - area.x0);
    rows = rows / alignment * alignment;
    for (i32 y = area.y0; y < area.y1; y += rows) {
        STRIP strip = {.format = config->format, .pixels = config->buffers[painter->buffer], .area = area};
        strip.area.y0 = (i16)y;
        strip.area.y1 = (i16)min_i(y + rows, area.y1);
        if (!config->buffers[1]) wait_until_sent(painter);
        strip_paint(painter, &strip);
        const u32 pixel_count = (u32)pixels_in(strip.area);
        if (config->format->finish) config->format->finish(strip.pixels, pixel_count);
        wait_until_sent(painter);
        config->send(config->user_data, strip.area, strip.pixels);
        painter->is_sending = config->wait != 0;
        if (config->buffers[1]) painter->buffer ^= 1;
        painter->stats.send_count++;
        painter->stats.pixel_count += pixel_count;
    }
}

// For when not everything fits into the memory for commands: in halves, until each does.
static void area_build_and_paint(UI_SOFTWARE_PAINTER* painter, SOURCE* source, UI_PIXEL_RECT area) {
    commands_build(painter, source, area);
    if (painter->is_full) {
        const i32 alignment = (i32)painter->config.area_alignment, w = area.x1 - area.x0, h = area.y1 - area.y0;
        UI_PIXEL_RECT first = area, second = area;
        if (h > alignment) first.y1 = second.y0 = (i16)(area.y0 + (h / 2 + alignment - 1) / alignment * alignment);
        else if (w > alignment) first.x1 = second.x0 = (i16)(area.x0 + (w / 2 + alignment - 1) / alignment * alignment);
        if (h > alignment || w > alignment) {
            area_build_and_paint(painter, source, first);
            area_build_and_paint(painter, source, second);
            return;
        }
        if (!painter->warned_commands) PRINT_WARNING("UI: %u bytes are too few for all that is drawn over each other in one place, so some is missing. Raise UI_SOFTWARE_CONFIG.command_memory.", painter->config.command_memory);
        painter->warned_commands = true;
    }
    area_paint(painter, area);
}

static void frame_draw(UI_SOFTWARE_PAINTER* painter, SOURCE* source) {
    const u32 command_bytes = painter->stats.command_bytes;
    painter->stats = (UI_SOFTWARE_STATS){.command_bytes = command_bytes};
    painter->parts_now ^= 1;
    painter->part_counts[painter->parts_now] = 0;
    painter->is_comparing = true;
    commands_build(painter, source, display_area(painter));
    painter->is_comparing = false;

    const u32 count = painter->part_counts[painter->parts_now];
    if (count > painter->config.parts && !painter->warned_parts) {
        PRINT_WARNING("UI: this frame has %u parts and the painter compares %u, so everything is painted. Raise UI_SOFTWARE_CONFIG.parts.", count, painter->config.parts);
        painter->warned_parts = true;
    }
    if (count > painter->config.parts || painter->part_counts[painter->parts_now ^ 1] > painter->config.parts) ui_software_invalidate_all(painter);
    else parts_compare(painter);

    painter->stats.part_count = count;
    painter->stats.area_count = painter->area_count;
    ycopy_memory(painter->stats.areas, painter->areas, sizeof(painter->areas));
    const b8 is_complete = !painter->is_full;
    for (u32 i = 0; i < painter->area_count; ++i) {
        if (is_complete) area_paint(painter, painter->areas[i]);
        else area_build_and_paint(painter, source, painter->areas[i]);
    }
    painter->area_count = 0;
}

void ui_software_draw(UI_SOFTWARE_PAINTER* painter, UI_CONTEXT* context, const UI_DRAW_CONFIG* config) {
    if (!painter || !painter->commands || !context || !config) return;
    // An emptied atlas has other glyphs in the same places.
    const u32 clears = ui_fonts_stats_get(config->fonts).atlas_clear_count;
    if (clears != painter->atlas_clears) ui_software_invalidate_all(painter);
    painter->atlas_clears = clears;
    SOURCE source = {.context = context, .config = *config};
    source.config.viewport_width = (f32)painter->config.width;
    source.config.viewport_height = (f32)painter->config.height;
    painter->list.flush = list_flushed;
    painter->list.flush_user_data = painter;
    frame_draw(painter, &source);
}

void ui_software_draw_data(UI_SOFTWARE_PAINTER* painter, const UI_DRAW_DATA* data) {
    if (!painter || !painter->commands || !data || data->format != UI_VERTEX_FORMAT_BOX || data->indices) return;
    SOURCE source = {.data = data};
    frame_draw(painter, &source);
}

void ui_software_invalidate(UI_SOFTWARE_PAINTER* painter, UI_PIXEL_RECT area) {
    if (painter && painter->commands) area_add(painter, area);
}

void ui_software_invalidate_all(UI_SOFTWARE_PAINTER* painter) {
    if (!painter || !painter->commands) return;
    painter->area_count = 0;
    area_add(painter, display_area(painter));
}
//END Drawing a frame

b8 ui_software_create(const UI_SOFTWARE_CONFIG* config, UI_SOFTWARE_PAINTER* out_painter) {
    if (!out_painter) return false;
    yzero_memory(out_painter, sizeof(UI_SOFTWARE_PAINTER));
    if (!config) return false;
    UI_SOFTWARE_CONFIG c = *config;
    if (!c.quads) c.quads = 8;
    if (!c.command_memory) c.command_memory = 4096;
    if (!c.parts) c.parts = 64;
    if (!c.area_alignment) c.area_alignment = 1;
    c.command_memory = c.command_memory < 1024 ? 1024 : command_size(c.command_memory);
    if (!c.format || !c.buffers[0] || !c.send || !c.width || !c.height || c.width > 16384 || c.height > 16384 || c.width % c.area_alignment || c.height % c.area_alignment ||
        c.buffer_size / c.format->size / c.area_alignment < c.width) {
        PRINT_ERROR("UI: the software painter needs a format, a send function, and a buffer for at least one row of the display.");
        return false;
    }
    out_painter->config = c;
    b8 ok = ui_draw_list_create_in(c.memory, c.quads, &out_painter->list);
    out_painter->commands = ui_memory_allocate(c.memory, c.command_memory);
    for (u32 i = 0; i < 2; ++i) {
        out_painter->parts[i] = ui_memory_allocate(c.memory, (u64)c.parts * sizeof(UI_SOFTWARE_PART));
        ok = ok && out_painter->parts[i];
    }
    if (!ok || !out_painter->commands) {
        PRINT_ERROR("UI: not enough memory for the software painter.");
        ui_software_destroy(out_painter);
        return false;
    }
    ui_software_invalidate_all(out_painter);
    return true;
}

void ui_software_destroy(UI_SOFTWARE_PAINTER* painter) {
    if (!painter) return;
    wait_until_sent(painter);
    UI_MEMORY* memory = painter->config.memory;
    ui_draw_list_destroy(&painter->list);
    ui_memory_free(memory, painter->commands);
    for (u32 i = 0; i < 2; ++i) ui_memory_free(memory, painter->parts[i]);
    yzero_memory(painter, sizeof(UI_SOFTWARE_PAINTER));
}

//START Pictures
// Of the fonts: the pages of the atlas, or the fonts inside the program.
static UI_PICTURE font_pictures[UI_FONT_MAX_PAGES + UI_FONT_MAX_FAMILIES * 4];

static UI_TEXTURE font_picture_add(UI_PICTURE picture) {
    for (u32 i = 0; i < sizeof(font_pictures) / sizeof(font_pictures[0]); ++i) {
        if (font_pictures[i].pixels) continue;
        font_pictures[i] = picture;
        return ui_picture_texture(&font_pictures[i]);
    }
    PRINT_ERROR("UI: too many fonts for the software painter.");
    return 0;
}

UI_TEXTURE ui_software_font_texture_create(const UI_FONT_DATA* font) {
    return font_picture_add((UI_PICTURE){font->pixels, font->width, font->height, ui_font_data_row_size(font), UI_PICTURE_ALPHA, font->bits_per_pixel});
}

UI_TEXTURE ui_software_texture_create(u32 width, u32 height, const u8* alpha) {
    return font_picture_add((UI_PICTURE){alpha, width, height, width, UI_PICTURE_ALPHA, 8});
}

void ui_software_texture_update(UI_TEXTURE texture, const u8* alpha) {
    if (texture) ((UI_PICTURE*)(void*)texture)->pixels = alpha;
}

void ui_software_texture_destroy(UI_TEXTURE texture) {
    if (texture) ((UI_PICTURE*)(void*)texture)->pixels = 0;
}
//END Pictures
