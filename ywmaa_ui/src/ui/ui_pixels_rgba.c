#include "ui_paint_software.h"

static void blend(u8* p, u32 r, u32 g, u32 b, u32 keep) {
    p[0] = (u8)((p[0] * keep + r + 128) >> 8);
    p[1] = (u8)((p[1] * keep + g + 128) >> 8);
    p[2] = (u8)((p[2] * keep + b + 128) >> 8);
    p[3] = 255;
}

static void fill(void* to, u32 count, UI_PIXEL color) {
    if (!color.a) return;
    for (u8* p = to; count; --count, p += 4) blend(p, color.r, color.g, color.b, 256u - color.a);
}

static void cover(void* to, u32 count, UI_PIXEL color, const u8* coverage) {
    for (u8* p = to; count; --count, p += 4) {
        u32 c = *coverage++;
        if (!c) continue;
        c += c >> 7;  // 0..256
        blend(p, color.r * c >> 8, color.g * c >> 8, color.b * c >> 8, 256u - ((color.a * c + 128) >> 8));
    }
}

static void mix(void* to, u32 count, const UI_PIXEL* colors, const u8* dither) {
    (void)dither;  // 8 bits don't need it
    for (u8* p = to; count; --count, p += 4, ++colors) {
        if (colors->a) blend(p, colors->r, colors->g, colors->b, 256u - colors->a);
    }
}

const UI_PIXEL_FORMAT ui_pixels_rgba = {.size = 4, .fill = fill, .cover = cover, .mix = mix};
