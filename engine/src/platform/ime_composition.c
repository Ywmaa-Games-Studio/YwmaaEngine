#include "platform/ime_composition.h"

// ATTR_TARGET_CONVERTED and ATTR_TARGET_NOTCONVERTED in imm.h.
static b8 is_marked(u8 attribute) {
    return attribute == 1 || attribute == 3;
}

static u32 utf8_write(u32 codepoint, char* out) {
    if (codepoint < 0x80) {
        out[0] = (char)codepoint;
        return 1;
    }
    const u32 size = codepoint < 0x800 ? 2 : codepoint < 0x10000 ? 3 : 4;
    for (u32 i = size - 1; i > 0; --i) {
        out[i] = (char)(0x80 | (codepoint & 0x3F));
        codepoint >>= 6;
    }
    out[0] = (char)((0xF00u >> size) | codepoint);
    return size;
}

u32 ime_composition_convert(const u16* units, u32 unit_count, const u8* attributes, u32 attribute_count, u32 caret,
                            char* out_text, u32 capacity, u32* out_cursor_start, u32* out_cursor_end) {
    u32 start = caret, end = caret;  // in units
    if (attributes) {
        if (attribute_count > unit_count) attribute_count = unit_count;
        u32 first = 0;
        while (first < attribute_count && !is_marked(attributes[first])) ++first;
        u32 last = first;
        while (last < attribute_count && is_marked(attributes[last])) ++last;
        // Everything marked says nothing.
        if (last > first && last - first < unit_count) {
            start = first;
            end = last;
        }
    }

    u32 length = 0;
    *out_cursor_start = *out_cursor_end = 0;
    for (u32 i = 0; i < unit_count;) {
        u32 codepoint = units[i];
        u32 used = 1;
        if (codepoint >= 0xD800 && codepoint <= 0xDFFF) {
            const b8 is_pair = codepoint <= 0xDBFF && i + 1 < unit_count && units[i + 1] >= 0xDC00 && units[i + 1] <= 0xDFFF;
            if (is_pair) {
                codepoint = 0x10000 + ((codepoint - 0xD800) << 10) + (units[i + 1] - 0xDC00u);
                used = 2;
            } else {
                codepoint = 0xFFFD;
            }
        }
        char bytes[4];
        const u32 size = utf8_write(codepoint, bytes);
        if (length + size >= capacity) break;
        for (u32 b = 0; b < size; ++b) out_text[length + b] = bytes[b];
        length += size;
        i += used;
        if (i <= start) *out_cursor_start = length;
        if (i <= end) *out_cursor_end = length;
    }
    if (capacity) out_text[length] = 0;
    return length;
}
