#include "painter.h"

#include "core/ymemory.h"
#include "ui/ui_paint_software.h"
#include "ui/ui_text_box.h"
#include "ui/ui_widgets.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

UI_CONTEXT painter_context;
u32 painter_problems;

//START Using a screen
const UI_BOX* painter_box_find(const char* name) {
    for (u32 i = 1; i < painter_context.box_capacity; ++i) {
        const UI_BOX* box = &painter_context.boxes[i];
        if (!box->id || box->last_frame_touched != painter_context.frame_index) continue;
        if ((box->label && !strcmp(box->label, name)) || (box->text && box->text_length == strlen(name) && !memcmp(box->text, name, box->text_length))) return box;
    }
    printf("  There is no box \"%s\".\n", name);
    painter_problems++;
    return 0;
}

void painter_point_at(UI_INPUT* input, const char* name, u32 buttons) {
    const UI_BOX* box = painter_box_find(name);
    if (!box) return;
    input->pointers[0].position = (Vector2){{{floorf(box->rect.x + box->rect.w * 0.5f), floorf(box->rect.y + box->rect.h * 0.5f)}}};
    input->pointers[0].buttons = buttons;
}

void painter_click(UI_INPUT* input, u32 now, u32 frame, const char* name) {
    if (now >= frame && now < frame + 4) painter_point_at(input, name, now == frame + 1 || now == frame + 2 ? UI_POINTER_BUTTON_LEFT : 0);
}
//END Using a screen

//START Large enough for fingers
// Everything that is pressed is at least 44 units high in Touch, except edges that are dragged and links in a text.
static void touch_sizes_check(void) {
    static const char* const edges[] = {"##handle", "##splitter", "##resize"};
    for (u32 i = 1; i < painter_context.box_capacity; ++i) {
        const UI_BOX* box = &painter_context.boxes[i];
        if (!box->id || box->last_frame_touched != painter_context.frame_index || !(box->flags & UI_BOX_FLAG_CLICKABLE) || box->role == UI_ROLE_TEXT) continue;
        b8 is_edge = false;
        for (u32 k = 0; k < sizeof(edges) / sizeof(edges[0]); ++k) is_edge |= box->label && !strcmp(box->label, edges[k]);
        const f32 least = is_edge ? 0.0f : 44.0f;
        if (box->rect.h > least - 0.01f) continue;
        printf("  \"%s\" is only %.1f units high.\n", box->label ? box->label : "?", (double)box->rect.h);
        painter_problems++;
    }
}
//END Large enough for fingers

//START Painting
#define FRAMES 60  // a second: long enough that nothing moves any more, and the caret shows

static const u8* font_files[2];
static u64 font_sizes[2];

static void* font_file_load(const char* name, u64* out_size) {
    const u32 i = !strcmp(name, "icons");
    *out_size = font_sizes[i];
    return (void*)font_files[i];
}
static void font_file_free(void* file) {
    (void)file;
}
static const UI_HOST_API host = {.texture_create = ui_software_texture_create, .texture_update = ui_software_texture_update, .texture_destroy = ui_software_texture_destroy,
                                 .font_file_load = font_file_load, .font_file_free = font_file_free};

static struct UI_FONTS* fonts;
static LINEAR_ALLOCATOR scratch;
static f32 scale;

static Vector2 measure(void* user_data, const UI_TEXT_DESC* text, f32 max_width) {
    (void)user_data;
    return ui_text_box_measure(fonts, text, scale, max_width, &scratch);
}
static void query(void* user_data, UI_TEXT_QUERY* q) {
    (void)user_data;
    ui_text_box_query(fonts, q, scale, &scratch);
}

static void send(void* user_data, UI_PIXEL_RECT area, const void* pixels) {
    // The whole picture at once: there is only one area, and the buffer has room for all rows.
    (void)user_data;
    (void)area;
    (void)pixels;
}

void painter_start(const u8* text_font, u64 text_font_size, const u8* icon_font, u64 icon_font_size) {
    font_files[0] = text_font;
    font_sizes[0] = text_font_size;
    font_files[1] = icon_font;
    font_sizes[1] = icon_font_size;
}

static f32 scale_get(const PAINTER_SCREEN* screen) { return screen->scale > 0.0f ? screen->scale : 1.0f; }

void painter_size(const PAINTER_SCREEN* screen, u32* out_width, u32* out_height) {
    *out_width = (u32)((f32)screen->width * scale_get(screen));
    *out_height = (u32)((f32)screen->height * scale_get(screen));
}

b8 painter_draw(const PAINTER_SCREEN* screen, u8* rgba) {
    u32 width, height;
    painter_size(screen, &width, &height);
    scale = scale_get(screen);
    fonts = ui_fonts_create(&host, &(UI_FONTS_CONFIG){.alpha_textures = true});
    ui_fonts_family_add(fonts, &(UI_FONT_CONFIG){.name = "text"});
    ui_fonts_fallback_add(fonts, &(UI_FONT_CONFIG){.name = "icons"});
    const u32 parts = screen->max_boxes * 2;
    linear_allocator_create((u64)screen->max_boxes * 256, 0, &scratch);
    UI_SOFTWARE_PAINTER painter;
    const UI_SOFTWARE_CONFIG config = {.width = width, .height = height, .format = &ui_pixels_rgba, .buffers = {rgba}, .buffer_size = width * height * 4, .send = send,
                                       .background = {{{0.02f, 0.05f, 0.10f, 1.0f}}}, .command_memory = screen->max_boxes * 256, .parts = parts};
    if (!ui_context_create(&(UI_CONFIG){.max_boxes = screen->max_boxes, .measure_text = measure, .text_query = query}, &painter_context) || !ui_software_create(&config, &painter)) {
        printf("  There is no memory.\n");
        return false;
    }
    ui_context_set_current(&painter_context);
    ui_icons_enable(true);
    for (u32 i = 0; i < FRAMES; ++i) {
        UI_INPUT input = {.pointer_count = 1, .delta_time = 1.0f / 60.0f};
        input.pointers[0] = (UI_POINTER){.id = 1, .position = {{{-10.0f, -10.0f}}}};
        if (i && screen->use) screen->use(i, &input);
        ui_input_set(&input);
        ui_fonts_frame_begin(fonts);
        ui_begin_frame((f32)screen->width, (f32)screen->height);
        screen->build();
        ui_toasts_build();
        ui_drag_preview();
        ui_end_frame();
        ui_fonts_frame_end(fonts);
    }
    if (screen->is_touch) touch_sizes_check();
    const UI_DRAW_CONFIG draw = {.fonts = fonts, .text_arena = &scratch, .viewport_width = (f32)width, .viewport_height = (f32)height, .scale = scale, .theme = ui_theme_get()};
    ui_software_draw(&painter, &painter_context, &draw);
    if (painter.stats.send_count != 1 || painter.stats.pixel_count != width * height) {
        printf("  The picture wasn't painted at once.\n");
        painter_problems++;
    }
    ui_software_destroy(&painter);
    ui_context_destroy(&painter_context);
    linear_allocator_destroy(&scratch);
    ui_fonts_destroy(fonts);
    return painter_problems == 0;
}
//END Painting
