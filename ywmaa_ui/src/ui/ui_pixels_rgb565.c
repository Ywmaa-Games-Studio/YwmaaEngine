#include "ui_paint_software.h"

// 0..255 * 256 to 0..31 * 256 and 0..63 * 256.
#define TO_5(v) (((v) * 7967u + 32768u) >> 16)
#define TO_6(v) (((v) * 16191u + 32768u) >> 16)

static u16 blend(u32 under, u32 r, u32 g, u32 b, u32 keep, u32 rounding) {
    r = ((under >> 11) * keep + r + rounding) >> 8;
    g = ((under >> 5 & 63) * keep + g + rounding) >> 8;
    b = ((under & 31) * keep + b + rounding) >> 8;
    return (u16)(r << 11 | g << 5 | b);
}

static void fill(void* to, u32 count, UI_PIXEL color) {
    u16* p = to;
    const u32 r = TO_5(color.r), g = TO_6(color.g), b = TO_5(color.b), keep = 256u - color.a;
    if (!color.a) return;
    // Most of what is under a box has one color.
    u32 last = *p;
    u16 blended = blend(last, r, g, b, keep, 128);
    if (!keep) {
        for (; count; --count) *p++ = blended;
        return;
    }
    for (; count; --count, ++p) {
        if (*p != last) {
            last = *p;
            blended = blend(last, r, g, b, keep, 128);
        }
        *p = blended;
    }
}

static void cover(void* to, u32 count, UI_PIXEL color, const u8* coverage) {
    u16* p = to;
    const u32 r = TO_5(color.r), g = TO_6(color.g), b = TO_5(color.b);
    for (; count; --count, ++p) {
        u32 c = *coverage++;
        if (!c) continue;
        c += c >> 7;  // 0..256
        *p = blend(*p, r * c >> 8, g * c >> 8, b * c >> 8, 256u - ((color.a * c + 128) >> 8), 128);
    }
}

static void mix(void* to, u32 count, const UI_PIXEL* colors, const u8* dither) {
    u16* p = to;
    for (u32 i = 0; i < count; ++i) {
        const UI_PIXEL c = colors[i];
        if (c.a) p[i] = blend(p[i], TO_5(c.r), TO_6(c.g), TO_5(c.b), 256u - c.a, dither ? dither[i & 3] : 128);
    }
}

static void swap(void* pixels, u32 count) {
    u16* p = pixels;
    for (; count; --count, ++p) *p = (u16)(*p << 8 | *p >> 8);
}

const UI_PIXEL_FORMAT ui_pixels_rgb565 = {.size = 2, .fill = fill, .cover = cover, .mix = mix};
const UI_PIXEL_FORMAT ui_pixels_rgb565_swapped = {.size = 2, .fill = fill, .cover = cover, .mix = mix, .finish = swap};
