#include "ui_paint_software.h"

// How bright a color looks (BT.601).
static u32 grey(UI_PIXEL c) {
    return (c.r * 77u + c.g * 150u + c.b * 29u + 128) >> 8;
}

static void fill(void* to, u32 count, UI_PIXEL color) {
    const u32 v = grey(color) + 128, keep = 256u - color.a;
    if (!color.a) return;
    for (u8* p = to; count; --count, ++p) *p = (u8)((*p * keep + v) >> 8);
}

static void cover(void* to, u32 count, UI_PIXEL color, const u8* coverage) {
    const u32 v = grey(color);
    for (u8* p = to; count; --count, ++p) {
        u32 c = *coverage++;
        if (!c) continue;
        c += c >> 7;  // 0..256
        *p = (u8)((*p * (256u - ((color.a * c + 128) >> 8)) + (v * c >> 8) + 128) >> 8);
    }
}

static void mix(void* to, u32 count, const UI_PIXEL* colors, const u8* dither) {
    (void)dither;
    for (u8* p = to; count; --count, ++p, ++colors) *p = (u8)((*p * (256u - colors->a) + grey(*colors) + 128) >> 8);
}

const UI_PIXEL_FORMAT ui_pixels_grey = {.size = 1, .fill = fill, .cover = cover, .mix = mix};

void ui_pixels_grey_to_bits(u8* to, const u8* from, u32 width, u32 height, u32 x, u32 y, b8 dither) {
    static const u8 thresholds[4][4] = {{8, 136, 40, 168}, {200, 72, 232, 104}, {56, 184, 24, 152}, {248, 120, 216, 88}};
    for (u32 row = 0; row < height; ++row) {
        const u8* limits = thresholds[(y + row) & 3];
        for (u32 i = 0; i < width;) {
            u32 bits = 0, start = i;
            for (; i < width && i < start + 8; ++i) bits |= (u32)(*from++ >= (dither ? limits[(x + i) & 3] : 128)) << (7 - (i - start));
            *to++ = (u8)bits;
        }
    }
}
