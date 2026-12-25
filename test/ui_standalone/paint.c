// The software painter (ui_paint_software.h): part of `zig build test`, as a 64-bit and as a 32-bit program.
// Its pixels are compared with a painter in floats that follows assets/shaders/uibox_shader.wgsl line by line and draws the
// whole picture at once, and every way of painting in parts with a whole picture.
//
//     ui_paint_test <font.ttf>
//     ui_paint_test <font.ttf> --pictures <folder>   writes the painter's pictures, and *_gpu.ppm of the other one
//     ui_paint_test <font.ttf> --time

#include "ui_standalone.h"

#include "core/ymemory.h"
#include "ui/ui_paint.h"
#include "ui/ui_paint_software.h"
#include "ui/ui_text_box.h"
#include "ui/ui_widgets.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define WIDTH 320
#define HEIGHT 240
#define PIXELS (WIDTH * HEIGHT)

static u32 failures;
#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            failures++; \
            if (failures <= 20) printf("[FAILED] paint.c:%d: %s\n", __LINE__, #condition); \
        } \
    } while (0)

static u32 log_count;
static void log_write(E_LOG_LEVEL level, const char* line) {
    if (level > LOG_LEVEL_WARNING) return;
    log_count++;
    if (log_count < 5) printf("  %s\n", line);
}

static void log_nothing(E_LOG_LEVEL level, const char* line) {
    (void)level;
    (void)line;
}

//START Pictures
static const char* folder;

static void ppm_write(const char* name, const char* suffix, const u8* rgba) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s%s.ppm", folder, name, suffix);
    FILE* file = fopen(path, "wb");
    if (!file) {
        printf("Can't write %s\n", path);
        return;
    }
    fprintf(file, "P6\n%d %d\n255\n", WIDTH, HEIGHT);
    for (u32 i = 0; i < PIXELS; ++i) fwrite(&rgba[i * 4], 1, 3, file);
    fclose(file);
}
//END Pictures

//START The GPU's picture, in floats
static const Color background = {{{0.02f, 0.05f, 0.10f, 1.0f}}};
static Vector4 reference[PIXELS];

static f32 clamp01(f32 v) {
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

static f32 rounded_box_distance(f32 x, f32 y, f32 half_w, f32 half_h, f32 radius) {
    const f32 qx = fabsf(x) - half_w + radius, qy = fabsf(y) - half_h + radius;
    return hypotf(fmaxf(qx, 0.0f), fmaxf(qy, 0.0f)) + fminf(fmaxf(qx, qy), 0.0f) - radius;
}

static f32 erf_shader(f32 x) {
    const f32 a = fabsf(x), r = 1.0f + (0.278393f + (0.230389f + 0.078108f * (a * a)) * a) * a, r2 = r * r;
    const f32 sign = x > 0.0f ? 1.0f : (x < 0.0f ? -1.0f : 0.0f);
    return sign - sign / (r2 * r2);
}

static f32 rounded_box_blurred(f32 x, f32 y, f32 half_w, f32 half_h, f32 radius, f32 sigma) {
    const f32 low = fminf(fmaxf(-3.0f * sigma, y - half_h), y + half_h), high = fminf(fmaxf(3.0f * sigma, y - half_h), y + half_h);
    const f32 step_size = (high - low) / 6.0f;
    f32 sum = 0.0f;
    for (u32 i = 0; i < 6; ++i) {
        const f32 at = low + step_size * ((f32)i + 0.5f), into_corner = fminf(half_h - radius - fabsf(y - at), 0.0f);
        const f32 half_width = half_w - radius + sqrtf(fmaxf(radius * radius - into_corner * into_corner, 0.0f));
        const f32 k = 0.70710678f / sigma;
        sum += (erf_shader((x + half_width) * k) - erf_shader((x - half_width) * k)) * 0.5f * expf(-at * at / (2.0f * sigma * sigma));
    }
    return clamp01(sum * step_size * 0.39894228f / sigma);
}

static Vector4 texel_load(const UI_PICTURE* p, i32 x, i32 y) {
    x = x < 0 ? 0 : (x >= (i32)p->width ? (i32)p->width - 1 : x);
    y = y < 0 ? 0 : (y >= (i32)p->height ? (i32)p->height - 1 : y);
    const u8* row = (const u8*)p->pixels + (u32)y * p->row_size;
    if (p->format == UI_PICTURE_RGBA) return (Vector4){{{row[x * 4] / 255.0f, row[x * 4 + 1] / 255.0f, row[x * 4 + 2] / 255.0f, row[x * 4 + 3] / 255.0f}}};
    if (p->format == UI_PICTURE_RGB565) {
        const u16 v = ((const u16*)(const void*)row)[x];
        return (Vector4){{{(f32)(v >> 11) / 31.0f, (f32)(v >> 5 & 63) / 63.0f, (f32)(v & 31) / 31.0f, 1.0f}}};
    }
    const u32 bits = p->bits_per_pixel, most = (1u << bits) - 1, bit = (u32)x * bits;
    return (Vector4){{{1.0f, 1.0f, 1.0f, (f32)(row[bit / 8] >> (8 - bits - bit % 8) & most) / (f32)most}}};
}

static Vector4 texture_sample(const UI_PICTURE* p, f32 u, f32 v) {
    const f32 x = u * (f32)p->width - 0.5f, y = v * (f32)p->height - 0.5f, fx = floorf(x), fy = floorf(y), tx = x - fx, ty = y - fy;
    Vector4 out;
    const Vector4 a = texel_load(p, (i32)fx, (i32)fy), b = texel_load(p, (i32)fx + 1, (i32)fy), c = texel_load(p, (i32)fx, (i32)fy + 1), d = texel_load(p, (i32)fx + 1, (i32)fy + 1);
    for (u32 i = 0; i < 4; ++i) out.elements[i] = (a.elements[i] * (1 - tx) + b.elements[i] * tx) * (1 - ty) + (c.elements[i] * (1 - tx) + d.elements[i] * tx) * ty;
    return out;
}

// fs_main of the shader. Alpha is multiplied into the result.
static Vector4 fragment(const UI_VERTEX* in, const UI_PICTURE* texture, f32 texels_per_pixel) {
    const i32 mode = (i32)(in->params.z + 0.5f);
    Vector4 out = in->color;
    const Vector4 texel = texture ? texture_sample(texture, in->texcoord.x, in->texcoord.y) : (Vector4){{{1.0f, 1.0f, 1.0f, 1.0f}}};
    if (mode == UI_VERTEX_MODE_GLYPH) {
        out.a *= texel.a;
    } else if (mode == UI_VERTEX_MODE_GLYPH_SDF) {
        out.a *= clamp01((texel.a - 0.50196f) * 15.9375f / fmaxf(texels_per_pixel, 0.0001f) + 0.5f);
    } else if (mode == UI_VERTEX_MODE_IMAGE) {
        for (u32 i = 0; i < 4; ++i) out.elements[i] *= texel.elements[i];
    } else if (mode == UI_VERTEX_MODE_SHADOW) {
        const Vector4 b = in->border_color;
        const f32 outside = clamp01(0.5f + rounded_box_distance(in->rect.x + b.x, in->rect.y + b.y, in->rect.z - b.z, in->rect.w - b.z, b.w));
        f32 shadow;
        if (in->params.y < 0.25f) shadow = clamp01(0.5f - rounded_box_distance(in->rect.x, in->rect.y, in->rect.z, in->rect.w, in->params.x));
        else shadow = rounded_box_blurred(in->rect.x, in->rect.y, in->rect.z, in->rect.w, in->params.x, in->params.y);
        out.a *= shadow * outside;
    } else {
        const f32 d = rounded_box_distance(in->rect.x, in->rect.y, in->rect.z, in->rect.w, in->params.x), coverage = clamp01(0.5f - d);
        if (in->params.w < 0.5f) for (u32 i = 0; i < 3; ++i) out.elements[i] *= out.a;
        if (in->params.y > 0.0f) {
            const f32 border_alpha = in->border_color.a * clamp01(0.5f + d + in->params.y);
            for (u32 i = 0; i < 4; ++i) out.elements[i] = (i == 3 ? 1.0f : in->border_color.elements[i]) * border_alpha + out.elements[i] * (1.0f - border_alpha);
        }
        for (u32 i = 0; i < 4; ++i) out.elements[i] *= coverage;
        return out;
    }
    for (u32 i = 0; i < 3; ++i) out.elements[i] *= out.a;
    return out;
}

static f32 edge(Vector2 a, Vector2 b, f32 x, f32 y) {
    return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
}

// A triangle includes the pixels on its top and left edges.
static b8 edge_inside(f32 value, Vector2 a, Vector2 b) {
    return value > 0.0f || (value == 0.0f && ((a.y == b.y && b.x > a.x) || b.y < a.y));
}

static void reference_triangle(const UI_VERTEX* a, const UI_VERTEX* b, const UI_VERTEX* c, const UI_PICTURE* texture, UI_RECT scissor, f32 texels_per_pixel) {
    f32 area = edge(a->position, b->position, c->position.x, c->position.y);
    if (area < 0.0f) {
        const UI_VERTEX* swapped = b;
        b = c;
        c = swapped;
        area = -area;
    }
    if (area == 0.0f) return;
    const i32 x0 = (i32)fmaxf(floorf(fminf(a->position.x, fminf(b->position.x, c->position.x))), scissor.x), x1 = (i32)fminf(ceilf(fmaxf(a->position.x, fmaxf(b->position.x, c->position.x))), scissor.x + scissor.w);
    const i32 y0 = (i32)fmaxf(floorf(fminf(a->position.y, fminf(b->position.y, c->position.y))), scissor.y), y1 = (i32)fminf(ceilf(fmaxf(a->position.y, fmaxf(b->position.y, c->position.y))), scissor.y + scissor.h);
    for (i32 y = y0; y < y1; ++y) {
        for (i32 x = x0; x < x1; ++x) {
            const f32 px = (f32)x + 0.5f, py = (f32)y + 0.5f;
            const f32 wa = edge(b->position, c->position, px, py), wb = edge(c->position, a->position, px, py), wc = edge(a->position, b->position, px, py);
            if (!edge_inside(wa, b->position, c->position) || !edge_inside(wb, c->position, a->position) || !edge_inside(wc, a->position, b->position)) continue;
            UI_VERTEX in;
            for (u32 i = 0; i < sizeof(UI_VERTEX) / sizeof(f32); ++i) ((f32*)&in)[i] = (((const f32*)a)[i] * wa + ((const f32*)b)[i] * wb + ((const f32*)c)[i] * wc) / area;
            const Vector4 color = fragment(&in, texture, texels_per_pixel);
            Vector4* to = &reference[y * WIDTH + x];
            // A picture on a GPU has 8 bits, too.
            for (u32 i = 0; i < 3; ++i) to->elements[i] = floorf(clamp01(to->elements[i] * (1.0f - color.a) + color.elements[i]) * 255.0f + 0.5f) / 255.0f;
        }
    }
}

static void reference_draw(const UI_DRAW_LIST* list, u8* out_rgba) {
    for (u32 i = 0; i < PIXELS; ++i) reference[i] = background;
    for (u32 b = 0; b < list->batch_count; ++b) {
        const UI_DRAW_BATCH* batch = &list->batches[b];
        const UI_PICTURE* texture = (const UI_PICTURE*)(const void*)batch->texture;
        for (u32 q = batch->first_quad; q < batch->first_quad + batch->quad_count; ++q) {
            const UI_VERTEX* v = &list->vertices[q * 4];
            u32 indices[6];
            ui_quad_indices(0, indices);
            f32 texels = 1.0f;
            if (texture) texels = hypotf((v[1].texcoord.x - v[0].texcoord.x) * (f32)texture->width / (v[1].position.x - v[0].position.x), (v[1].texcoord.y - v[0].texcoord.y) * (f32)texture->height / (v[1].position.y - v[0].position.y)) * 0.70710678f;
            for (u32 t = 0; t < 6; t += 3) reference_triangle(&v[indices[t]], &v[indices[t + 1]], &v[indices[t + 2]], texture, batch->scissor, texels);
        }
    }
    for (u32 i = 0; i < PIXELS; ++i) {
        for (u32 k = 0; k < 4; ++k) out_rgba[i * 4 + k] = k == 3 ? 255 : (u8)(reference[i].elements[k] * 255.0f + 0.5f);
    }
}
//END The GPU's picture, in floats

//START The display: what was sent, which arrives only when the painter waits, as with DMA
typedef struct DISPLAY {
    const UI_PIXEL_FORMAT* format;
    _Alignas(8) u8 pixels[PIXELS * 4];
    b8 is_busy, can_wait;
    UI_PIXEL_RECT area;
    const u8* from;
    u32 send_count;
} DISPLAY;

static void display_receive(DISPLAY* d) {
    const u32 size = d->format->size, w = (u32)(d->area.x1 - d->area.x0);
    for (i32 y = d->area.y0; y < d->area.y1; ++y) memcpy(&d->pixels[(u32)(y * WIDTH + d->area.x0) * size], d->from + (u32)(y - d->area.y0) * w * size, w * size);
    d->is_busy = false;
}

static void display_send(void* user_data, UI_PIXEL_RECT area, const void* pixels) {
    DISPLAY* d = user_data;
    CHECK(!d->is_busy);
    CHECK(area.x0 >= 0 && area.y0 >= 0 && area.x1 <= WIDTH && area.y1 <= HEIGHT && area.x0 < area.x1 && area.y0 < area.y1);
    d->area = area;
    d->from = pixels;
    d->is_busy = true;
    d->send_count++;
    if (!d->can_wait) display_receive(d);
}

static void display_wait(void* user_data) {
    DISPLAY* d = user_data;
    CHECK(d->is_busy);
    display_receive(d);
}
//END The display

//START A UI
extern const UI_FONT_DATA test_font;
static u8 font_file[1024 * 1024];
static u64 font_size;

static void* font_file_load(const char* name, u64* out_size) {
    (void)name;
    *out_size = font_size;
    return font_file;
}
static void font_file_free(void* file) {
    (void)file;
}
static const UI_HOST_API host = {.texture_create = ui_software_texture_create, .texture_update = ui_software_texture_update, .texture_destroy = ui_software_texture_destroy,
                                 .font_file_load = font_file_load, .font_file_free = font_file_free};

static UI_CONTEXT context;
static struct UI_FONTS* fonts;
static LINEAR_ALLOCATOR scratch;
static UI_DRAW_LIST list;

static Vector2 measure(void* user_data, const UI_TEXT_DESC* text, f32 max_width) {
    (void)user_data;
    return ui_text_box_measure(fonts, text, 1.0f, max_width, &scratch);
}
static void query(void* user_data, UI_TEXT_QUERY* q) {
    (void)user_data;
    ui_text_box_query(fonts, q, 1.0f, &scratch);
}

static void ui_start(b8 from_file) {
    fonts = ui_fonts_create(&host, &(UI_FONTS_CONFIG){.page_size = 512, .alpha_textures = true, .data_texture_create = ui_software_font_texture_create});
    if (from_file) ui_fonts_family_add(fonts, &(UI_FONT_CONFIG){.name = "font"});
    else ui_fonts_data_family_add(fonts, (const UI_FONT_DATA*[]){&test_font}, 1);
    linear_allocator_create(256 * 1024, 0, &scratch);
    CHECK(ui_context_create(&(UI_CONFIG){.max_boxes = 512, .frame_memory_size = 64 * 1024, .measure_text = measure, .text_query = query}, &context));
    CHECK(ui_draw_list_create(2048, &list));
    ui_context_set_current(&context);
}

static void ui_stop(void) {
    ui_draw_list_destroy(&list);
    ui_context_destroy(&context);
    linear_allocator_destroy(&scratch);
    ui_fonts_destroy(fonts);
}

static UI_DRAW_CONFIG draw_config(void) {
    return (UI_DRAW_CONFIG){.fonts = fonts, .text_arena = &scratch, .viewport_width = WIDTH, .viewport_height = HEIGHT, .scale = 1.0f, .theme = ui_theme_get()};
}

static void frame(void (*build)(void), Vector2 pointer, b8 is_pressed) {
    UI_INPUT input = {.pointer_count = 1, .delta_time = 1.0f / 60.0f};
    input.pointers[0] = (UI_POINTER){.id = 1, .position = pointer, .buttons = is_pressed ? UI_POINTER_BUTTON_LEFT : 0};
    ui_input_set(&input);
    ui_fonts_frame_begin(fonts);
    ui_begin_frame(WIDTH, HEIGHT);
    build();
    ui_toasts_build();
    ui_drag_preview();
    ui_end_frame();
}

static const Vector2 nowhere = {{{-10.0f, -10.0f}}};
//END A UI

//START Scenes
static f32 volume = 0.5f;
static u32 clicks;

static void panel_build(void) {
    UI_BOX* panel = ui_panel_begin("settings", 0);
    panel->size[0] = UI_FIXED(WIDTH);
    ui_label("Settings");
    ui_slider("Volume##volume", &volume, 0.0f, 1.0f);
    if (ui_button("Apply")) clicks++;
    ui_paragraph("This paragraph is long enough that it wraps to several lines on a small display.");
    ui_panel_end();
}

static void arabic_build(void) {
    UI_BOX* panel = ui_panel_begin("settings", 0);
    panel->size[0] = UI_FIXED(WIDTH);
    panel->layout.direction = UI_DIRECTION_RTL;
    ui_label("الإعدادات");
    ui_slider("مستوى الصوت##volume", &volume, 0.0f, 1.0f);
    if (ui_button("تطبيق")) clicks++;
    ui_paragraph("هذه الفقرة طويلة بما يكفي لتمتد على عدة أسطر في شاشة صغيرة، وفيها كلمة English أيضًا.");
    ui_panel_end();
}

static u32 image_rgba[16 * 16];
static u16 image_565[8 * 8];
static UI_PICTURE picture_rgba = {image_rgba, 16, 16, 64, UI_PICTURE_RGBA, 0}, picture_565 = {image_565, 8, 8, 16, UI_PICTURE_RGB565, 0};

static void images_fill(void) {
    for (u32 y = 0; y < 16; ++y) {
        for (u32 x = 0; x < 16; ++x) {
            const u8 rgba[4] = {(u8)(x * 17), (u8)(y * 17), (u8)(x * y), (u8)(x < 4 ? x * 60 : 255)};
            memcpy(&image_rgba[y * 16 + x], rgba, 4);
        }
    }
    for (u32 i = 0; i < 64; ++i) image_565[i] = (u16)((i % 8 * 4) << 11 | (i / 8 * 8) << 5 | (i & 1 ? 31 : 0));
}

static UI_BOX* image(const char* label, const UI_PICTURE* picture, f32 w, f32 h) {
    UI_BOX* box = ui_box_make(label, 0);
    box->role = UI_ROLE_IMAGE;
    box->size[0] = UI_FIXED(w);
    box->size[1] = UI_FIXED(h);
    box->style.texture = ui_picture_texture(picture);
    return box;
}

static UI_BOX* box_at(const char* label, f32 x, f32 y, f32 w, f32 h, Color color, f32 radius) {
    UI_BOX* box = ui_box_make(label, UI_BOX_FLAG_FLOATING);
    box->layout.float_offset = (Vector2){{{x, y}}};
    box->size[0] = UI_FIXED(w);
    box->size[1] = UI_FIXED(h);
    box->style.background = color;
    box->style.corner_radius = radius;
    return box;
}

// Every kind of quad, also at places between pixels.
static f32 shapes_shift;
static void shapes_build(void) {
    const Color red = {{{0.9f, 0.2f, 0.1f, 1.0f}}}, blue = {{{0.1f, 0.3f, 0.9f, 0.6f}}}, white = {{{1.0f, 1.0f, 1.0f, 1.0f}}}, nothing = {{{0.0f, 0.0f, 0.0f, 0.0f}}};
    const f32 s = shapes_shift;
    box_at("light", 0, 120, 320, 120, (Color){{{0.93f, 0.94f, 0.96f, 1.0f}}}, 0);
    box_at("sharp", 5.3f + s, 5.6f, 30.5f, 20.2f, red, 0);
    box_at("round", 45.25f + s, 5.5f, 40.0f, 24.0f, blue, 9.0f);
    box_at("circle", 95.0f + s, 4.0f, 25.0f, 25.0f, white, 50.0f);
    UI_BOX* border = box_at("border", 130.4f + s, 5.3f, 50.0f, 26.0f, blue, 8.0f);
    border->style.border_width = 3.0f;
    border->style.border_color = (Color){{{1.0f, 0.9f, 0.2f, 0.7f}}};
    UI_BOX* ring = box_at("ring", 190.0f + s, 5.0f, 40.0f, 26.0f, nothing, 13.0f);
    ring->style.border_width = 1.0f;
    ring->style.border_color = white;
    ui_box_gradient_set(box_at("down", 240.0f + s, 5.0f, 60.0f, 30.0f, nothing, 10.0f), UI_GRADIENT_DOWN, red, blue);
    UI_BOX* gradient = box_at("right", 5.0f + s, 40.0f, 120.0f, 24.0f, nothing, 6.0f);
    ui_box_gradient_set(gradient, UI_GRADIENT_RIGHT, white, (Color){{{0.0f, 0.0f, 0.0f, 0.0f}}});
    gradient->style.border_width = 2.0f;
    gradient->style.border_color = red;
    ui_box_gradient_set(box_at("across", 135.0f + s, 40.0f, 80.0f, 40.0f, nothing, 0.0f), UI_GRADIENT_DOWN_RIGHT, blue, white);
    // Shadows: usual, sharp, far away, round and blurred less than its corners, and only a glow.
    static const struct {
        f32 x, w, radius, offset_x, offset_y, blur, spread;
    } shadows[] = {{12, 46, 6, 0, 4, 14, 0}, {75, 40, 8, 5, 5, 0, 2}, {130, 30, 4, 34, 6, 8, -3}, {215, 34, 17, 0, 0, 4, 5}, {270, 30, 0, 0, 2, 24, 4}};
    for (u32 i = 0; i < 5; ++i) {
        char label[2] = {(char)('0' + i), 0};
        UI_BOX* box = box_at(label, shadows[i].x + s, 134.0f, shadows[i].w, 34.0f, i == 1 ? blue : white, shadows[i].radius);
        box->style.shadow = (UI_SHADOW){.color = {{{0.0f, 0.0f, 0.1f, 0.6f}}}, .offset = {{{shadows[i].offset_x, shadows[i].offset_y}}}, .blur = shadows[i].blur, .spread = shadows[i].spread};
    }
    UI_BOX* row = ui_row_begin("images");
    row->flags |= UI_BOX_FLAG_FLOATING;
    row->layout.float_offset = (Vector2){{{6.0f + floorf(s), 84.0f}}};
    row->layout.gap = 4.0f;
    image("same", &picture_rgba, 16, 16);
    image("larger", &picture_rgba, 37, 30);
    image("tinted", &picture_565, 24, 24)->style.background = (Color){{{1.0f, 0.5f, 0.8f, 0.7f}}};
    UI_BOX* nine = image("nine", &picture_rgba, 60, 28);
    nine->role = UI_ROLE_NONE;
    nine->style.nine_slice = UI_EDGES_ALL(5);
    nine->style.nine_slice_size = (Vector2){{{16.0f, 16.0f}}};
    ui_row_end();
    UI_PAINT_LIST* paint = ui_paint_list_begin(16);
    ui_paint_line(paint, 2, 3, 80, 31, 2.5f, red);
    ui_paint_line(paint, 2, 20, 90, 20, 3, white);
    ui_paint_line(paint, 40, 2, 40, 38, 2, blue);
    ui_paint_bezier(paint, 2, 30, 40, -20, 60, 60, 98, 6, 2, white);
    ui_paint_circle(paint, 80, 28, 7.5f, red);
    UI_BOX* canvas = ui_custom_canvas("canvas", "Canvas", 100, 40, paint);
    canvas->flags |= UI_BOX_FLAG_FLOATING;
    canvas->layout.float_offset = (Vector2){{{216.0f + s, 76.0f}}};
    UI_BOX* text = ui_label("Large 5%");
    text->flags |= UI_BOX_FLAG_FLOATING;
    text->style.font_size = 54.0f;
    text->style.text_color = (Color){{{0.1f, 0.2f, 0.3f, 1.0f}}};
    text->layout.float_offset = (Vector2){{{10.0f + s, 170.0f}}};
}

static b8 is_on = true;
static i32 chosen;
static char typed[48] = "Text";
static u32 toast_time;

static void widgets_build(void) {
    static const char* const items[] = {"One", "Two", "Three"};
    static Vector2 position = {{{130.0f, 40.0f}}}, size = {{{150.0f, 130.0f}}};
    static b8 is_open = true;
    const UI_THEME light = ui_theme_default_light();
    ui_scroll_begin("all", 0);
    ui_text_input("name", typed, sizeof(typed));
    ui_checkbox("Check", &is_on);
    ui_theme_push(&light);
    ui_switch("Switch", &is_on);
    ui_dropdown("drop", &chosen, items, 3);
    ui_button("Light");
    ui_theme_pop();
    UI_BOX* faded = ui_column_begin("faded");
    ui_box_opacity_set(faded, 0.5f);
    ui_button("Faded");
    ui_progress("progress", 0.4f);
    ui_column_end();
    ui_tabs("tabs", &chosen, items, 3);
    ui_paragraph("Some more text, so that there is something to scroll in this small display.");
    ui_scroll_end();
    if (ui_window_begin("window", &position, &size, &is_open)) {
        ui_label("in it");
        ui_slider("volume", &volume, 0.0f, 1.0f);
        ui_button("Close");
        ui_window_end();
    }
    is_open = true;
    if (toast_time++ == 60) ui_toast(UI_TOAST_INFO, "Saved", 0.3f);
}
//END Scenes

//START Comparing
static u8 rgba[PIXELS * 4], gpu[PIXELS * 4];
static _Alignas(8) u8 buffers[2][PIXELS * 4 + 8];

static UI_SOFTWARE_CONFIG config_of(DISPLAY* display, const UI_PIXEL_FORMAT* format, u32 rows) {
    display->format = format;
    display->can_wait = true;
    return (UI_SOFTWARE_CONFIG){.width = WIDTH, .height = HEIGHT, .format = format, .buffers = {buffers[0], buffers[1]}, .buffer_size = WIDTH * rows * format->size,
                                .send = display_send, .wait = display_wait, .user_data = display, .background = background, .command_memory = 64 * 1024, .parts = 1024};
}

// The current frame as a whole, with a painter of its own.
static void whole_paint(const UI_PIXEL_FORMAT* format, DISPLAY* display) {
    static _Alignas(8) u8 whole[PIXELS * 4];
    UI_SOFTWARE_PAINTER painter;
    memset(display, 0, sizeof(*display));
    UI_SOFTWARE_CONFIG config = config_of(display, format, HEIGHT);
    config.buffers[0] = whole;
    config.buffers[1] = 0;
    display->can_wait = false;
    config.wait = 0;
    CHECK(ui_software_create(&config, &painter));
    const UI_DRAW_CONFIG draw = draw_config();
    ui_software_draw(&painter, &context, &draw);
    CHECK(painter.stats.area_count == 1 && painter.stats.pixel_count == PIXELS && painter.stats.send_count == 1 && painter.stats.build_count == 1);
    ui_software_destroy(&painter);
}

// How far the picture is from the GPU's: the largest difference, and how many pixels differ by more than 2 of 255.
static void compare_gpu(const char* name, u32 most_allowed, u32 most_different) {
    static DISPLAY whole;
    whole_paint(&ui_pixels_rgba, &whole);
    const UI_DRAW_CONFIG draw = draw_config();
    ui_draw_build(&context, &draw, &list);
    ui_fonts_upload(fonts);
    CHECK(!list.overflowed);
    reference_draw(&list, gpu);
    u32 most = 0, different = 0, at = 0;
    for (u32 i = 0; i < PIXELS; ++i) {
        u32 largest = 0;
        for (u32 k = 0; k < 4; ++k) {
            const u32 d = (u32)abs(whole.pixels[i * 4 + k] - gpu[i * 4 + k]);
            largest = d > largest ? d : largest;
        }
        different += largest > 2;
        if (largest > most) {
            most = largest;
            at = i;
        }
    }
    const b8 ok = most <= most_allowed && different <= most_different;
    if (!ok) printf("%s: differs from the GPU's picture by up to %u of 255 (at %u, %u), %u pixels by more than 2\n", name, most, at % WIDTH, at / WIDTH, different);
    CHECK(ok);

    // RGB565: the same, rounded. Several layers and dither can add up to a little more than one step.
    static DISPLAY small;
    whole_paint(&ui_pixels_rgb565, &small);
    const u16* p565 = (const u16*)(const void*)small.pixels;
    u32 most_565 = 0;
    f64 sum[3] = {0};
    for (u32 i = 0; i < PIXELS; ++i) {
        const u32 v = p565[i], c[3] = {(v >> 11) * 255 / 31, (v >> 5 & 63) * 255 / 63, (v & 31) * 255 / 31};
        for (u32 k = 0; k < 3; ++k) {
            const i32 d = (i32)c[k] - whole.pixels[i * 4 + k];
            sum[k] += d;
            if ((u32)abs(d) > most_565) most_565 = (u32)abs(d);
            rgba[i * 4 + k] = (u8)c[k];
        }
    }
    if (most_565 > 20) printf("%s: RGB565 differs by up to %u of 255\n", name, most_565);
    CHECK(most_565 <= 20);
    for (u32 k = 0; k < 3; ++k) CHECK(fabs(sum[k] / PIXELS) < 4.0);  // not brighter or darker as a whole
    if (folder) {
        ppm_write(name, "_gpu", gpu);
        ppm_write(name, "", whole.pixels);
        ppm_write(name, "_rgb565", rgba);
        printf("%s: up to %u of 255 from the GPU's picture, %u pixels by more than 2; RGB565 up to %u from RGBA\n", name, most, different, most_565);
    }

    static DISPLAY swapped, grey;
    whole_paint(&ui_pixels_rgb565_swapped, &swapped);
    whole_paint(&ui_pixels_grey, &grey);
    b8 same = true, is_grey = true;
    for (u32 i = 0; i < PIXELS; ++i) {
        same = same && swapped.pixels[i * 2] == small.pixels[i * 2 + 1] && swapped.pixels[i * 2 + 1] == small.pixels[i * 2];
        const u8* c = &whole.pixels[i * 4];
        is_grey = is_grey && abs((c[0] * 77 + c[1] * 150 + c[2] * 29) / 256 - grey.pixels[i]) <= 3;
    }
    CHECK(same);
    CHECK(is_grey);
}

static void test_gpu(void (*build)(void), const char* name, b8 from_file, Vector2 pointer, u32 most, u32 different) {
    ui_start(from_file);
    for (u32 i = 0; i < 30; ++i) frame(build, pointer, false);
    compare_gpu(name, most, different);
    ui_stop();
}

// Strips of every height, one and two buffers, little memory for commands and parts, and areas on multiples of 8.
static void test_strips(void (*build)(void)) {
    static DISPLAY whole, parts;
    ui_start(true);
    for (u32 i = 0; i < 30; ++i) frame(build, nowhere, false);
    whole_paint(&ui_pixels_rgb565, &whole);
    const UI_DRAW_CONFIG draw = draw_config();
    for (u32 i = 0; i < 40; ++i) {
        memset(&parts, 0xEE, sizeof(parts));
        parts = (DISPLAY){0};
        UI_SOFTWARE_CONFIG config = config_of(&parts, &ui_pixels_rgb565, 1 + i * 5);
        if (i % 2) config.buffers[1] = 0;
        if (i % 5 == 4) {
            config.wait = 0;
            parts.can_wait = false;
        }
        if (i % 3 == 1) config.command_memory = i % 2 ? 1 : 1500;  // the least there is, and a little more
        if (i % 4 == 1) config.parts = 3;
        if (i % 4 == 2 && i > 2) config.area_alignment = 8;
        config.quads = 1 + i;
        UI_SOFTWARE_PAINTER painter;
        CHECK(ui_software_create(&config, &painter));
        log_count = config.parts == 3 ? 100 : 0;  // that one has something to say
        ui_software_draw(&painter, &context, &draw);
        CHECK(log_count == 0 || log_count == 101);
        CHECK(painter.stats.pixel_count == PIXELS);
        CHECK(config.command_memory > 1500 || painter.stats.build_count > 2);
        ui_software_destroy(&painter);
        CHECK(!parts.is_busy);
        CHECK(memcmp(whole.pixels, parts.pixels, PIXELS * 2) == 0);
    }
    log_count = 0;
    // What the plugin gives.
    ui_draw_build(&context, &draw, &list);
    UI_DRAW_COMMAND* commands = calloc(list.batch_count, sizeof(UI_DRAW_COMMAND));
    for (u32 i = 0; i < list.batch_count; ++i) {
        const UI_DRAW_BATCH* b = &list.batches[i];
        commands[i] = (UI_DRAW_COMMAND){.texture = b->texture, .scissor = b->scissor, .vertex_offset = b->first_quad * 4, .index_count = b->quad_count * 6};
    }
    const UI_DRAW_DATA data = {.format = UI_VERTEX_FORMAT_BOX, .vertices = list.vertices, .vertex_count = list.quad_count * 4, .commands = commands, .command_count = list.batch_count};
    parts = (DISPLAY){0};
    UI_SOFTWARE_CONFIG config = config_of(&parts, &ui_pixels_rgb565, 16);
    config.command_memory = 1024;
    UI_SOFTWARE_PAINTER painter;
    CHECK(ui_software_create(&config, &painter));
    ui_software_draw_data(&painter, &data);
    ui_software_draw_data(&painter, &data);
    CHECK(painter.stats.area_count == 0);
    ui_software_destroy(&painter);
    CHECK(memcmp(whole.pixels, parts.pixels, PIXELS * 2) == 0);
    free(commands);
    ui_stop();
}

// Painting only what changed gives the same picture as painting everything, in every frame.
static void test_changes(void (*build)(void), b8 from_file, u32 frames, u32 command_memory) {
    static DISPLAY whole, parts;
    ui_start(from_file);
    parts = (DISPLAY){0};
    UI_SOFTWARE_CONFIG config = config_of(&parts, &ui_pixels_rgb565, 12);
    config.command_memory = command_memory;
    UI_SOFTWARE_PAINTER painter;
    CHECK(ui_software_create(&config, &painter));
    toast_time = 0;
    u64 painted = 0;
    u32 wrong = 0, idle = 0;
    for (u32 i = 0; i < frames; ++i) {
        // Wanders around, rests, presses and drags, and types.
        const u32 step = i / 4 * 4;
        const Vector2 pointer = {{{(f32)(step * 7 % WIDTH), (f32)(step * 5 % HEIGHT)}}};
        if (i % 16 == 8) ui_event_char('a' + i % 26);
        if (i % 50 == 49) ui_event_key(UI_KEY_TAB, 0);
        shapes_shift = (f32)(i / 3 % 7) * 0.4f;
        frame(build, pointer, i % 64 > 40);
        const UI_DRAW_CONFIG draw = draw_config();
        ui_software_draw(&painter, &context, &draw);
        ui_fonts_frame_end(fonts);
        if (parts.is_busy) display_receive(&parts);  // it is done before the next frame, and the painter still waits
        parts.is_busy = painter.is_sending;
        painted += painter.stats.pixel_count;
        idle += painter.stats.area_count == 0;
        whole_paint(&ui_pixels_rgb565, &whole);
        if (memcmp(whole.pixels, parts.pixels, PIXELS * 2) == 0) continue;
        if (!wrong++) printf("Frame %u: painting what changed isn't the same as painting everything.\n", i);
    }
    CHECK(wrong == 0);
    CHECK(painted < (u64)frames * PIXELS / 2);
    if (folder) printf("%u frames: %.1f%% of the pixels painted, nothing at all in %u frames\n", frames, (f64)painted * 100.0 / ((f64)frames * PIXELS), idle);
    ui_software_destroy(&painter);
    ui_stop();
}

static UI_RECT rect_of(E_UI_ROLE role) {
    for (u32 i = 1; i < context.box_capacity; ++i) {
        if (context.boxes[i].id && context.boxes[i].role == role) return context.boxes[i].rect;
    }
    return (UI_RECT){0};
}

// Hovering the button paints the button, and nothing else.
static void test_hover(void (*build)(void)) {
    static DISPLAY display;
    ui_start(false);
    display = (DISPLAY){0};
    const UI_SOFTWARE_CONFIG config = config_of(&display, &ui_pixels_rgb565, 16);
    UI_SOFTWARE_PAINTER painter;
    CHECK(ui_software_create(&config, &painter));
    const UI_DRAW_CONFIG draw = draw_config();
    for (u32 i = 0; i < 3; ++i) {
        frame(build, nowhere, false);
        ui_software_draw(&painter, &context, &draw);
        CHECK(painter.stats.area_count == (i ? 0 : 1));
        CHECK(painter.stats.build_count == 1);
    }
    const UI_RECT button = rect_of(UI_ROLE_BUTTON);
    const Vector2 on_it = {{{button.x + button.w * 0.5f, button.y + button.h * 0.5f}}};
    u32 changed = 0, last = 1;
    for (u32 i = 0; i < 120; ++i) {
        frame(build, i < 60 ? on_it : nowhere, false);
        ui_software_draw(&painter, &context, &draw);
        const UI_SOFTWARE_STATS* stats = &painter.stats;
        last = stats->area_count;
        if (!last) continue;
        changed++;
        const UI_PIXEL_RECT a = stats->areas[0];
        CHECK(stats->area_count == 1 && a.x0 == (i32)(button.x + 0.5f) && a.y0 == (i32)(button.y + 0.5f) && a.x1 == (i32)(button.x + button.w + 0.5f) && a.y1 == (i32)(button.y + button.h + 0.5f));
        CHECK(stats->pixel_count == (u32)((a.x1 - a.x0) * (a.y1 - a.y0)));
    }
    CHECK(changed > 4 && changed < 118 && last == 0);

    // Something the UI can't see.
    ui_software_invalidate(&painter, (UI_PIXEL_RECT){10, 20, 30, 30000});
    ui_software_invalidate(&painter, (UI_PIXEL_RECT){-5, 3, 0, 9});  // beside the display
    ui_software_draw(&painter, &context, &draw);
    CHECK(painter.stats.area_count == 1 && painter.stats.pixel_count == 20 * (HEIGHT - 20));
    ui_software_destroy(&painter);
    ui_stop();
}

// Parts that come, go, move and change places, against the areas they need.
static void quad_at(UI_VERTEX* v, f32 x, f32 y, f32 w, f32 h, Vector4 color) {
    const f32 px[4] = {x, x + w, x, x + w}, py[4] = {y, y + h, y + h, y};
    memset(v, 0, sizeof(UI_VERTEX) * 4);
    for (u32 i = 0; i < 4; ++i) {
        v[i].position = (Vector2){{{px[i], py[i]}}};
        v[i].rect = (Vector4){{{px[i] - x - w * 0.5f, py[i] - y - h * 0.5f, w * 0.5f, h * 0.5f}}};
        v[i].color = color;
    }
}

static u32 random_next(u32* seed) {
    *seed = *seed * 1664525u + 1013904223u;
    return *seed >> 8;
}

static void test_random_parts(void) {
    static DISPLAY whole, parts;
    static UI_VERTEX vertices[4 * 40];
    static struct {
        f32 x, y, w, h;
        Vector4 color;
    } boxes[40];
    u32 count = 0, seed = 12345;
#define RANDOM(n) (random_next(&seed) % (n))
    parts = (DISPLAY){0};
    const UI_SOFTWARE_CONFIG config = config_of(&parts, &ui_pixels_rgba, 7);
    UI_SOFTWARE_PAINTER painter, all;
    CHECK(ui_software_create(&config, &painter));
    whole = (DISPLAY){0};
    UI_SOFTWARE_CONFIG whole_config = config_of(&whole, &ui_pixels_rgba, HEIGHT);
    static _Alignas(8) u8 whole_buffer[PIXELS * 4];
    whole_config.buffers[0] = whole_buffer;
    whole_config.buffers[1] = 0;
    whole_config.wait = 0;
    whole.can_wait = false;
    CHECK(ui_software_create(&whole_config, &all));
    u32 wrong = 0;
    for (u32 i = 0; i < 2000; ++i) {
        for (u32 changes = RANDOM(4); changes; --changes) {
            const u32 at = count ? RANDOM(count) : 0, what = RANDOM(5);
            if (what == 0 && count) {
                memmove(&boxes[at], &boxes[at + 1], sizeof(boxes[0]) * (--count - at));
            } else if (what == 1 && count) {
                boxes[at].x += (f32)(RANDOM(9)) - 4.0f;
            } else if (what == 2 && count) {
                const u32 other = RANDOM(count);
                __typeof__(boxes[0]) box = boxes[at];
                boxes[at] = boxes[other];
                boxes[other] = box;
            } else if (what == 3 && count) {
                boxes[at].color.a = (f32)(RANDOM(5)) * 0.25f;
            } else if (count < 40) {
                memmove(&boxes[at + 1], &boxes[at], sizeof(boxes[0]) * (count - at));
                count++;
                boxes[at].x = (f32)(RANDOM(WIDTH)) - 20.0f;
                boxes[at].y = (f32)(RANDOM(HEIGHT)) - 20.0f;
                boxes[at].w = (f32)(RANDOM(90)) + 0.5f;
                boxes[at].h = (f32)(RANDOM(60)) + 0.5f;
                for (u32 k = 0; k < 4; ++k) boxes[at].color.elements[k] = (f32)(RANDOM(5)) * 0.25f;
            }
        }
        for (u32 b = 0; b < count; ++b) quad_at(&vertices[b * 4], boxes[b].x, boxes[b].y, boxes[b].w, boxes[b].h, boxes[b].color);
        const UI_DRAW_COMMAND command = {.scissor = {0, 0, WIDTH, HEIGHT}, .index_count = count * 6};
        const UI_DRAW_DATA data = {.vertices = vertices, .vertex_count = count * 4, .commands = &command, .command_count = 1};
        ui_software_draw_data(&painter, &data);
        if (parts.is_busy) display_receive(&parts);
        parts.is_busy = painter.is_sending;
        ui_software_invalidate_all(&all);
        ui_software_draw_data(&all, &data);
        wrong += memcmp(whole.pixels, parts.pixels, PIXELS * 4) != 0;
    }
#undef RANDOM
    CHECK(wrong == 0);
    ui_software_destroy(&painter);
    ui_software_destroy(&all);
}

static void test_bits(void) {
    const u8 grey[2][10] = {{0, 255, 127, 128, 0, 0, 0, 200, 255, 0}, {255, 0, 0, 0, 0, 0, 0, 0, 0, 255}};
    u8 bits[4];
    ui_pixels_grey_to_bits(bits, grey[0], 10, 2, 0, 0, false);
    CHECK(bits[0] == 0x51 && bits[1] == 0x80 && bits[2] == 0x80 && bits[3] == 0x40);
    u8 middle[64];
    memset(middle, 128, sizeof(middle));
    ui_pixels_grey_to_bits(middle, middle, 8, 8, 0, 0, true);
    u32 white = 0;
    for (u32 i = 0; i < 64; ++i) white += middle[i / 8] >> (i % 8) & 1;
    CHECK(white == 32);
}

static void test_config(void) {
    static DISPLAY display;
    UI_SOFTWARE_PAINTER painter;
    const UI_SOFTWARE_CONFIG good = config_of(&display, &ui_pixels_rgb565, 1);
    UI_SOFTWARE_CONFIG bad = good;
    ui_standalone_log_set(log_nothing);
    CHECK(!ui_software_create(0, &painter));
    bad.buffer_size -= 2;
    CHECK(!ui_software_create(&bad, &painter));
    bad = good;
    bad.send = 0;
    CHECK(!ui_software_create(&bad, &painter));
    bad = good;
    bad.area_alignment = 7;
    CHECK(!ui_software_create(&bad, &painter));
    ui_software_draw_data(&painter, 0);
    ui_software_destroy(&painter);
    ui_standalone_log_set(log_write);
    CHECK(ui_software_create(&good, &painter));
    ui_software_destroy(&painter);
}
//END Comparing

static f64 now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (f64)t.tv_sec * 1.0e6 + (f64)t.tv_nsec * 1.0e-3;
}

static void time_print(void (*build)(void), const char* name, const UI_PIXEL_FORMAT* format, b8 from_file) {
    static DISPLAY display;
    ui_start(from_file);
    display = (DISPLAY){0};
    UI_SOFTWARE_CONFIG config = config_of(&display, format, 16);
    config.command_memory = 0;
    UI_SOFTWARE_PAINTER painter;
    CHECK(ui_software_create(&config, &painter));
    for (u32 i = 0; i < 60; ++i) frame(build, nowhere, false);
    const UI_DRAW_CONFIG draw = draw_config();
    const UI_RECT button = rect_of(UI_ROLE_BUTTON);
    f64 times[3];
    u32 pixels = 0;
    for (u32 what = 0; what < 3; ++what) {  // everything, the button, nothing
        ui_software_draw(&painter, &context, &draw);
        const f64 start = now();
        const u32 count = 2000;
        for (u32 i = 0; i < count; ++i) {
            if (what == 0) ui_software_invalidate_all(&painter);
            if (what == 1) ui_software_invalidate(&painter, (UI_PIXEL_RECT){(i16)button.x, (i16)button.y, (i16)(button.x + button.w), (i16)(button.y + button.h)});
            ui_software_draw(&painter, &context, &draw);
            if (what == 1) pixels = painter.stats.pixel_count;
        }
        times[what] = (now() - start) / count;
    }
    printf("%s: everything %.0f us, the button (%u pixels) %.0f us, nothing changed %.0f us; %u parts, %u bytes of commands, %u builds\n", name, times[0], pixels, times[1], times[2],
           painter.stats.part_count, painter.stats.command_bytes, painter.stats.build_count);
    ui_software_destroy(&painter);
    ui_stop();
}

int main(int argument_count, char** arguments) {
    ui_standalone_log_set(log_write);
    if (argument_count < 2) return 2;
    FILE* file = fopen(arguments[1], "rb");
    if (!file) return 2;
    font_size = fread(font_file, 1, sizeof(font_file), file);
    fclose(file);
    images_fill();
    if (argument_count > 2 && !strcmp(arguments[2], "--time")) {
        time_print(panel_build, "Settings, RGB565", &ui_pixels_rgb565, false);
        time_print(arabic_build, "Settings in Arabic, RGB565", &ui_pixels_rgb565, false);
        time_print(panel_build, "Settings, RGBA", &ui_pixels_rgba, false);
        time_print(widgets_build, "Widgets with a window, RGB565", &ui_pixels_rgb565, true);
        return 0;
    }
    if (argument_count > 3 && !strcmp(arguments[2], "--pictures")) folder = arguments[3];

    const Vector2 on_button = {{{40.0f, 88.0f}}};
    test_gpu(panel_build, "panel", false, nowhere, 3, 50);
    test_gpu(panel_build, "panel_hover", false, on_button, 3, 50);
    test_gpu(arabic_build, "panel_arabic", false, nowhere, 3, 50);
    test_gpu(panel_build, "panel_truetype", true, nowhere, 3, 50);
    test_gpu(widgets_build, "widgets", true, nowhere, 4, 50);
    test_gpu(shapes_build, "shapes", true, nowhere, 8, 400);
    test_strips(panel_build);
    test_strips(widgets_build);
    test_strips(shapes_build);
    test_changes(panel_build, false, 400, 4096);
    test_changes(arabic_build, false, 200, 4096);
    test_changes(widgets_build, true, 700, 1024);
    test_changes(shapes_build, true, 60, 64 * 1024);
    test_hover(panel_build);
    test_hover(arabic_build);
    test_random_parts();
    test_bits();
    test_config();
    CHECK(log_count == 0);
    if (failures) printf("Software painter, %u-bit: %u checks failed.\n", (u32)sizeof(void*) * 8, failures);
    return failures ? 1 : 0;
}
