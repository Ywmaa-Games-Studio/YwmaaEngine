#pragma once
// X11 keysym -> Unicode codepoint, for typed text on X11 (Wayland uses xkbcommon instead).
// Covers Latin-1, keysyms that encode Unicode directly (0x01000000 + codepoint, used by most
// current layouts), the keypad, and the legacy Arabic, Hebrew and Cyrillic ranges. Other legacy
// ranges return 0, so nothing is typed for them.

#include "defines.h"

// KOI8 order: keysyms 0x6c0..0x6df are the lowercase letters, 0x6e0..0x6ff the same uppercase.
static const u16 x11_cyrillic_koi8[32] = {
    0x044E, 0x0430, 0x0431, 0x0446, 0x0434, 0x0435, 0x0444, 0x0433, 0x0445, 0x0438, 0x0439, 0x043A, 0x043B, 0x043C, 0x043D, 0x043E,
    0x043F, 0x044F, 0x0440, 0x0441, 0x0442, 0x0443, 0x0436, 0x0432, 0x044C, 0x044B, 0x0437, 0x0448, 0x044D, 0x0449, 0x0447, 0x044A,
};
// Keysyms 0x6a1..0x6bf: Serbian, Macedonian, Ukrainian and Belarusian letters, and the numero sign.
static const u16 x11_cyrillic_extra[31] = {
    0x0452, 0x0453, 0x0451, 0x0454, 0x0455, 0x0456, 0x0457, 0x0458, 0x0459, 0x045A, 0x045B, 0x045C, 0x0491, 0x045E, 0x045F, 0x2116,
    0x0402, 0x0403, 0x0401, 0x0404, 0x0405, 0x0406, 0x0407, 0x0408, 0x0409, 0x040A, 0x040B, 0x040C, 0x0490, 0x040E, 0x040F,
};

static inline u32 x11_keysym_to_unicode(u64 keysym) {
    if ((keysym >= 0x20 && keysym <= 0x7E) || (keysym >= 0xA0 && keysym <= 0xFF)) return (u32)keysym;
    if (keysym >= 0x01000100 && keysym <= 0x0110FFFF) return (u32)(keysym - 0x01000000);

    // Keypad
    if (keysym >= 0xFFB0 && keysym <= 0xFFB9) return (u32)('0' + (keysym - 0xFFB0));
    switch (keysym) {
        case 0xFF80: return ' ';  // KP_Space
        case 0xFFAA: return '*';
        case 0xFFAB: return '+';
        case 0xFFAC: return ',';  // KP_Separator
        case 0xFFAD: return '-';
        case 0xFFAE: return '.';  // KP_Decimal
        case 0xFFAF: return '/';
        case 0xFFBD: return '=';
        default: break;
    }

    // Arabic
    if (keysym == 0x05AC) return 0x060C;  // comma
    if (keysym == 0x05BB) return 0x061B;  // semicolon
    if (keysym == 0x05BF) return 0x061F;  // question mark
    if (keysym >= 0x05C1 && keysym <= 0x05DA) return (u32)(0x0621 + (keysym - 0x05C1));  // hamza .. ghain
    if (keysym >= 0x05E0 && keysym <= 0x05F2) return (u32)(0x0640 + (keysym - 0x05E0));  // tatweel .. sukun

    // Hebrew letters
    if (keysym >= 0x0CE0 && keysym <= 0x0CFA) return (u32)(0x05D0 + (keysym - 0x0CE0));

    // Cyrillic
    if (keysym >= 0x06A1 && keysym <= 0x06BF) return x11_cyrillic_extra[keysym - 0x06A1];
    if (keysym >= 0x06C0 && keysym <= 0x06DF) return x11_cyrillic_koi8[keysym - 0x06C0];
    if (keysym >= 0x06E0 && keysym <= 0x06FF) return (u32)(x11_cyrillic_koi8[keysym - 0x06E0] - 0x20);

    return 0;
}
