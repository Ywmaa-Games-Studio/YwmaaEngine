#pragma once
// Draws the UI without a GPU (UISystem.md, "Without a GPU"): into a small buffer, some rows at a time, and only what
// changed since the last frame. For microcontrollers with a display, and for pictures.
//
//     static u16 strips[2][320 * 16];
//     UI_SOFTWARE_PAINTER painter;
//     ui_software_create(&(UI_SOFTWARE_CONFIG){.width = 320, .height = 240, .format = &ui_pixels_rgb565_swapped,
//         .buffers = {strips[0], strips[1]}, .buffer_size = sizeof(strips[0]), .send = display_send, .wait = display_wait}, &painter);
//     // The fonts' UI_HOST_API gets ui_software_texture_*, and UI_FONTS_CONFIG alpha_textures = true and
//     // data_texture_create = ui_software_font_texture_create.
//     ...
//     ui_end_frame();
//     ui_software_draw(&painter, &context, &(UI_DRAW_CONFIG){.fonts = fonts, .text_arena = &scratch});
//     ui_fonts_frame_end(fonts);
//
// The formulas are those of assets/shaders/uibox_shader.wgsl, with whole numbers for everything that is done per pixel.
// Change both together. The linker leaves this file and unused pixel formats out of programs that don't call them.

#include "ui_draw.h"
#include "ui_font_data.h"

//START Pixel formats
// A color multiplied by its alpha. a: 0..256, the others 0..255 * a.
typedef struct UI_PIXEL {
    u16 r, g, b, a;
} UI_PIXEL;

// How pixels are written. All blend display values, like the GPU's UI and browsers.
typedef struct UI_PIXEL_FORMAT {
    u32 size;  // bytes per pixel. Buffers have to be aligned to it
    void (*fill)(void* to, u32 count, UI_PIXEL color);
    // One color, 0..255 of it for each pixel.
    void (*cover)(void* to, u32 count, UI_PIXEL color, const u8* coverage);
    // With dither, the rounding differs from pixel to pixel: 4 values that repeat, the first one for the first pixel.
    void (*mix)(void* to, u32 count, const UI_PIXEL* colors, const u8* dither);
    void (*finish)(void* pixels, u32 count);  // before they are sent. May be 0
} UI_PIXEL_FORMAT;

extern YAPI const UI_PIXEL_FORMAT ui_pixels_rgb565;          // as the processor stores a u16
extern YAPI const UI_PIXEL_FORMAT ui_pixels_rgb565_swapped;  // the high byte first, as most displays with SPI want it
extern YAPI const UI_PIXEL_FORMAT ui_pixels_rgba;            // 8 bits each, red first. Alpha is always 255
extern YAPI const UI_PIXEL_FORMAT ui_pixels_grey;            // 8 bits

// Grey to black and white, 1 is white: each row starts at a new byte, its first pixel in the highest bit. For
// displays that want whole bytes set UI_SOFTWARE_CONFIG.area_alignment to 8. to may be the same memory. With dither, greys
// become patterns of dots that fit together between areas; x and y are where the pixels are on the display.
YAPI void ui_pixels_grey_to_bits(u8* to, const u8* grey, u32 width, u32 height, u32 x, u32 y, b8 dither);
//END Pixel formats

//START Pictures: what a UI_TEXTURE is here
typedef enum E_UI_PICTURE_FORMAT {
    UI_PICTURE_ALPHA = 0,  // white, 1, 2, 4 or 8 bits per pixel say how opaque it is
    UI_PICTURE_RGBA,       // 8 bits each, alpha not multiplied in
    UI_PICTURE_RGB565      // opaque, as the processor stores a u16
} E_UI_PICTURE_FORMAT;

typedef struct UI_PICTURE {
    const void* pixels;  // may be in flash
    u32 width, height;
    u32 row_size;        // bytes
    E_UI_PICTURE_FORMAT format;
    u32 bits_per_pixel;  // of ALPHA
} UI_PICTURE;

// For the images of a program, which keeps the UI_PICTURE.
static inline UI_TEXTURE ui_picture_texture(const UI_PICTURE* picture) {
    return (UI_TEXTURE)(void*)picture;
}

// For UI_FONTS_CONFIG.data_texture_create, and for UI_HOST_API when alpha_textures is set. The pixels aren't copied.
YAPI UI_TEXTURE ui_software_font_texture_create(const UI_FONT_DATA* font);
YAPI UI_TEXTURE ui_software_texture_create(u32 width, u32 height, const u8* alpha);
YAPI void ui_software_texture_update(UI_TEXTURE texture, const u8* alpha);
YAPI void ui_software_texture_destroy(UI_TEXTURE texture);
//END Pictures: what a UI_TEXTURE is here

//START Painter
#define UI_SOFTWARE_MAX_AREAS 8

// Whole pixels of the display.
typedef struct UI_PIXEL_RECT {
    i16 x0, y0, x1, y1;  // x1 and y1 are the first ones outside
} UI_PIXEL_RECT;

typedef struct UI_SOFTWARE_CONFIG {
    UI_MEMORY* memory;  // 0: the engine's
    u32 width, height;  // of the display, at most 16384
    const UI_PIXEL_FORMAT* format;
    // Pixels are painted here, as many rows at a time as fit, but at least one row of the display. With two buffers, one is
    // painted while the other is being sent.
    void* buffers[2];  // the second may be 0
    u32 buffer_size;   // bytes of each
    // Sends an area to the display, its pixels row by row without gaps. It may return before that is done if there is
    // a wait, which returns when the last one is done. The painter calls wait before it needs the buffer or sends again.
    void (*send)(void* user_data, UI_PIXEL_RECT area, const void* pixels);
    void (*wait)(void* user_data);
    void* user_data;
    Color background;  // where the UI has nothing. Its alpha isn't used
    // Areas start and end at multiples of this, for displays that need it. 0: 1. The display's size must be one too.
    u32 area_alignment;

    //START Sizes
    u32 quads;           // what ui_draw_build draws at a time, about 350 bytes each. 0: 8
    // Bytes for what is drawn: 12 for each glyph, about 50 for a box. If it is too short, the UI is drawn again for
    // smaller areas, which is only slower. 0: 4096, at least 1024
    u32 command_memory;
    // How many boxes and lines of text are compared with the last frame, 24 bytes each. With more, everything is painted
    // every time. 0: 64
    u32 parts;
    //END Sizes
} UI_SOFTWARE_CONFIG;

// Something that was drawn, to see in the next frame whether it is still the same.
typedef struct UI_SOFTWARE_PART {
    u32 hash;
    UI_PIXEL_RECT area;
} UI_SOFTWARE_PART;

// Of the last frame.
typedef struct UI_SOFTWARE_STATS {
    u32 area_count;     // 0: nothing changed, and nothing was sent
    UI_PIXEL_RECT areas[UI_SOFTWARE_MAX_AREAS];
    u32 pixel_count;    // sent
    u32 send_count;
    u32 part_count;     // more than UI_SOFTWARE_CONFIG.parts: too many
    u32 command_bytes;  // the most needed at once so far, but at most what there is
    u32 build_count;    // how often the UI was drawn: more than once if command_memory was too short
} UI_SOFTWARE_STATS;

typedef struct UI_SOFTWARE_PAINTER {
    UI_SOFTWARE_CONFIG config;  // with the defaults filled in
    UI_SOFTWARE_STATS stats;
    UI_DRAW_LIST list;

    //START What is drawn
    u8* commands;
    u32 command_used;
    u32 run;       // where the line of glyphs is that can still grow, + 1. 0: none
    UI_RECT run_scissor;  // of its glyphs
    UI_PIXEL_RECT clip;
    b8 is_comparing;
    b8 is_full;    // commands were lost
    //END What is drawn

    //START What changed
    UI_SOFTWARE_PART* parts[2];
    u32 part_counts[2];  // may be more than there is room for
    u32 parts_now;
    UI_PIXEL_RECT areas[UI_SOFTWARE_MAX_AREAS];
    u32 area_count;
    u32 atlas_clears;
    b8 warned_parts, warned_commands;
    //END What changed

    u32 buffer;      // the one to paint into
    b8 is_sending;
} UI_SOFTWARE_PAINTER;

// False if something in the config is missing, or there is no memory. The first frame paints everything.
YAPI b8 ui_software_create(const UI_SOFTWARE_CONFIG* config, UI_SOFTWARE_PAINTER* out_painter);
YAPI void ui_software_destroy(UI_SOFTWARE_PAINTER* painter);
// Draws a UI after its ui_end_frame, and sends what changed. The viewport is the display.
YAPI void ui_software_draw(UI_SOFTWARE_PAINTER* painter, UI_CONTEXT* context, const UI_DRAW_CONFIG* config);
// The same for what the plugin gives, whose textures have to be UI_PICTUREs. Only UI_VERTEX_FORMAT_BOX without indices.
YAPI void ui_software_draw_data(UI_SOFTWARE_PAINTER* painter, const UI_DRAW_DATA* data);
// The next frame paints this area too. Changes of the UI are found without it. It is for what the UI can't know: other pixels
// in a UI_PICTURE, or a display that was off.
YAPI void ui_software_invalidate(UI_SOFTWARE_PAINTER* painter, UI_PIXEL_RECT area);
YAPI void ui_software_invalidate_all(UI_SOFTWARE_PAINTER* painter);
//END Painter
