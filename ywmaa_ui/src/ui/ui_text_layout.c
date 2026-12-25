#include "ui_text_layout.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "memory/linear_allocator.h"
#include "ui_arabic.h"

// linear_allocator_allocate doesn't align; every array here needs 8 bytes at most.
static void* arena_allocate(LINEAR_ALLOCATOR* arena, u64 size) {
    arena->allocated = (arena->allocated + 7) & ~(u64)7;
    return linear_allocator_allocate(arena, size);
}

//START Bidi classes
typedef enum E_BIDI {
    BIDI_L,    // left-to-right letter
    BIDI_R,    // right-to-left letter (Hebrew)
    BIDI_AL,   // Arabic letter
    BIDI_EN,   // European number
    BIDI_AN,   // Arabic number
    BIDI_ES,   // number separator: + -
    BIDI_ET,   // number terminator: # $ %
    BIDI_CS,   // common separator: , . : /
    BIDI_NSM,  // combining mark
    BIDI_WS,   // whitespace
    BIDI_B,    // paragraph separator
    BIDI_ON    // other neutral
} E_BIDI;

static u8 bidi_class_of(i32 cp) {
    if (cp == '\n') return BIDI_B;
    if (cp == ' ' || cp == '\t') return BIDI_WS;
    if (cp >= '0' && cp <= '9') return BIDI_EN;
    if (cp == '+' || cp == '-') return BIDI_ES;
    if (cp == '#' || cp == '$' || cp == '%') return BIDI_ET;
    if (cp == ',' || cp == '.' || cp == ':' || cp == '/') return BIDI_CS;
    if (cp < 0x80) {
        b8 letter = (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z');
        return letter ? BIDI_L : BIDI_ON;
    }
    if (cp == 0xA0 || cp == 0x060C) return BIDI_CS;
    if ((cp >= 0xA2 && cp <= 0xA5) || cp == 0xB0 || cp == 0xB1 || cp == 0x066A) return BIDI_ET;
    if (cp >= 0xA1 && cp <= 0xBF) return cp == 0xAA || cp == 0xB5 || cp == 0xBA ? BIDI_L : BIDI_ON;
    if (cp == 0xD7 || cp == 0xF7) return BIDI_ON;
    if (cp >= 0x0591 && cp <= 0x05C7) return BIDI_NSM;
    if (cp >= 0x0590 && cp <= 0x05FF) return BIDI_R;
    if ((cp >= 0x0660 && cp <= 0x0669) || cp == 0x066B || cp == 0x066C) return BIDI_AN;
    if (cp >= 0x06F0 && cp <= 0x06F9) return BIDI_EN;
    if (is_diacritics_or_sign((u32)cp) || cp == 0x0670) return BIDI_NSM;
    if (cp >= 0x0600 && cp <= 0x08FF) return BIDI_AL;
    if (cp >= 0x2000 && cp <= 0x200A) return BIDI_WS;
    if (cp == 0x200F) return BIDI_R;
    if (cp >= 0x2010 && cp <= 0x2027) return BIDI_ON;
    if (cp >= 0x2030 && cp <= 0x2034) return BIDI_ET;
    if (cp >= 0x2035 && cp <= 0x205E) return BIDI_ON;
    if (cp >= 0x20A0 && cp <= 0x20CF) return BIDI_ET;
    if (cp >= 0xFB1D && cp <= 0xFB4F) return BIDI_R;
    if (cp >= 0xFB50 && cp <= 0xFDFF) return BIDI_AL;
    if (cp >= 0xFE70 && cp <= 0xFEFF) return BIDI_AL;
    return BIDI_L;
}

// Invisible letters that only have a direction: U+200E, U+200F and U+061C.
static b8 is_direction_mark(i32 cp) { return cp == 0x200E || cp == 0x200F || cp == 0x061C; }
static b8 is_strong_r(u8 t) { return t == BIDI_R || t == BIDI_AL; }
//END Bidi classes

//START Line breaking without spaces
// Chinese and Japanese: a line may break next to these, but not before closing punctuation or after
// opening punctuation (the core of UAX #14 and kinsoku rules). Korean breaks at its spaces.
static b8 is_ideographic(i32 cp) {
    return (cp >= 0x2E80 && cp <= 0x30FF) || (cp >= 0x31F0 && cp <= 0x31FF) || (cp >= 0x3400 && cp <= 0x4DBF) ||
           (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0xFF01 && cp <= 0xFF60) ||
           (cp >= 0x20000 && cp <= 0x3FFFF);
}

static b8 is_opening(i32 cp) {
    switch (cp) {
        case '(': case '[': case '{': case 0x201C: case 0x2018: case 0x3008: case 0x300A: case 0x300C: case 0x300E:
        case 0x3010: case 0x3014: case 0x3016: case 0xFF08: case 0xFF3B: case 0xFF5B: return true;
        default: return false;
    }
}

static b8 is_closing(i32 cp) {
    switch (cp) {
        case ')': case ']': case '}': case ',': case '.': case '!': case '?': case ':': case ';': case 0x201D: case 0x2019: case 0x2026:
        case 0x3001: case 0x3002: case 0x3005: case 0x3009: case 0x300B: case 0x300D: case 0x300F: case 0x3011: case 0x3015: case 0x3017:
        case 0x30FB: case 0x30FC: case 0xFF01: case 0xFF09: case 0xFF0C: case 0xFF0E: case 0xFF1A: case 0xFF1B: case 0xFF1F: case 0xFF3D: case 0xFF5D:
            return true;
        default: return false;
    }
}

static b8 can_break_between(i32 before, i32 after) {
    return (is_ideographic(before) || is_ideographic(after)) && !is_opening(before) && !is_closing(after);
}
//END Line breaking without spaces

//START Shaping
static u32 utf8_decode(const char* text, u32 length, u32 offset, i32* out_codepoint) {
    const u8* s = (const u8*)text + offset;
    u32 left = length - offset;
    u8 c = s[0];
    u32 count = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
    if (count == 0 || count > left) {
        *out_codepoint = -1;  // invalid: shown as the unknown glyph, one byte skipped
        return 1;
    }
    i32 cp = count == 1 ? c : count == 2 ? (c & 0x1F) : count == 3 ? (c & 0x0F) : (c & 0x07);
    for (u32 i = 1; i < count; ++i) {
        if ((s[i] & 0xC0) != 0x80) {
            *out_codepoint = -1;
            return 1;
        }
        cp = (cp << 6) | (s[i] & 0x3F);
    }
    *out_codepoint = cp;
    return count;
}

// Decodes, picks Arabic presentation forms and attaches marks. Returns the glyph count.
static u32 shape(const UI_TEXT_PARAMS* params, const char* text, u32 length, UI_TEXT_GLYPH* glyphs, i32* source) {
    UI_FONT* font = params->font;
    u32 run = 0;
    // Decode first: joining looks at the neighbours.
    u32 count = 0;
    for (u32 offset = 0; offset < length;) {
        i32 cp;
        u32 advance = utf8_decode(text, length, offset, &cp);
        glyphs[count].byte_offset = offset;
        source[count] = cp;
        count++;
        offset += advance;
    }

    u32 out = 0;
    i32 prev_base = 0;  // previous non-mark codepoint, for joining
    for (u32 i = 0; i < count; ++i) {
        i32 cp = source[i];
        u8 bidi = bidi_class_of(cp);
        i32 shaped = cp;
        if (is_character_in_arabic_codepoint_range((u32)cp)) {
            i32 next = 0;
            for (u32 j = i + 1; j < count; ++j) {
                if (!is_diacritics_or_sign((u32)source[j])) {
                    next = source[j];
                    break;
                }
            }
            shaped = (i32)get_presentation_form_for_char((u32)prev_base, (u32)next, (u32)cp);
            if (shaped == -1) {
                prev_base = cp;
                continue;  // the alef of a lam-alef ligature: drawn by the lam
            }
            if (shaped == 0) shaped = cp;
        }

        UI_TEXT_GLYPH* g = &glyphs[out];
        g->byte_offset = glyphs[i].byte_offset;
        while (run < params->run_count && g->byte_offset >= params->runs[run].end) run++;
        b8 in_run = run < params->run_count && g->byte_offset >= params->runs[run].start;
        g->run = in_run ? run + 1 : 0;
        font = in_run && params->runs[run].font ? params->runs[run].font : params->font;
        g->font = font;
        g->glyph = 0;
        g->codepoint = shaped;
        g->bidi_class = bidi;
        g->level = 0;
        g->flags = 0;
        g->base = out;
        g->advance = 0.0f;
        if (cp == '\n') {
            g->flags = UI_TEXT_GLYPH_FLAG_NEWLINE;
        } else if (cp == '\t') {
            g->flags = UI_TEXT_GLYPH_FLAG_SPACE;
            g->advance = font->tab_x_advance;
        } else if (bidi == BIDI_NSM && out > 0) {
            g->flags = UI_TEXT_GLYPH_FLAG_MARK;
            g->base = glyphs[out - 1].base;
            g->glyph = ui_font_glyph_find(font, shaped);
        } else if (!is_direction_mark(cp)) {
            if (bidi == BIDI_WS) g->flags = UI_TEXT_GLYPH_FLAG_SPACE;
            g->glyph = ui_font_glyph_find(font, shaped);
            g->advance = g->glyph ? g->glyph->x_advance : 0.0f;
        }
        if (bidi != BIDI_NSM) prev_base = cp;
        out++;
    }

    // Kerning between logical neighbours of a left-to-right pair (shaped Arabic isn't kerned).
    for (u32 i = 0; i + 1 < out; ++i) {
        UI_TEXT_GLYPH* a = &glyphs[i];
        UI_TEXT_GLYPH* b = &glyphs[i + 1];
        if (a->flags || b->flags || is_strong_r(a->bidi_class) || is_strong_r(b->bidi_class)) continue;
        if (a->font == b->font && a->glyph && b->glyph) a->advance += ui_font_kerning(a->font, a->glyph, b->glyph);
    }
    return out;
}
//END Shaping

// L4: in right-to-left text "(" looks like ")".
static i32 mirrored(i32 cp) {
    static const u16 pairs[][2] = {{'(', ')'}, {'<', '>'}, {'[', ']'}, {'{', '}'}, {0xAB, 0xBB}, {0x2039, 0x203A}, {0x2264, 0x2265}};
    for (u32 i = 0; i < sizeof(pairs) / sizeof(pairs[0]); ++i) {
        if (cp == pairs[i][0]) return pairs[i][1];
        if (cp == pairs[i][1]) return pairs[i][0];
    }
    return cp;
}

//START Bidi resolution, one paragraph [start, end)
static void resolve_paragraph(UI_TEXT_GLYPH* g, u32 start, u32 end, u8 para_level) {
    u8 sor = para_level & 1 ? BIDI_R : BIDI_L;

    // W1: marks take the type of what they attach to.
    u8 prev = sor;
    for (u32 i = start; i < end; ++i) {
        if (g[i].bidi_class == BIDI_NSM) g[i].bidi_class = prev;
        else prev = g[i].bidi_class;
    }
    // W2: European numbers after an Arabic letter are Arabic numbers. W3: AL -> R.
    u8 last_strong = sor;
    for (u32 i = start; i < end; ++i) {
        u8 t = g[i].bidi_class;
        if (t == BIDI_L || t == BIDI_R || t == BIDI_AL) last_strong = t;
        else if (t == BIDI_EN && last_strong == BIDI_AL) g[i].bidi_class = BIDI_AN;
    }
    for (u32 i = start; i < end; ++i) {
        if (g[i].bidi_class == BIDI_AL) g[i].bidi_class = BIDI_R;
    }
    // W4: a single separator between two numbers of the same kind joins them.
    for (u32 i = start + 1; i + 1 < end; ++i) {
        u8 t = g[i].bidi_class, a = g[i - 1].bidi_class, b = g[i + 1].bidi_class;
        if (t == BIDI_ES && a == BIDI_EN && b == BIDI_EN) g[i].bidi_class = BIDI_EN;
        else if (t == BIDI_CS && a == b && (a == BIDI_EN || a == BIDI_AN)) g[i].bidi_class = a;
    }
    // W5: terminators next to European numbers become numbers.
    for (u32 i = start; i < end; ++i) {
        if (g[i].bidi_class != BIDI_ET) continue;
        u32 j = i;
        while (j < end && g[j].bidi_class == BIDI_ET) j++;
        b8 touches_en = (i > start && g[i - 1].bidi_class == BIDI_EN) || (j < end && g[j].bidi_class == BIDI_EN);
        for (u32 k = i; k < j; ++k) g[k].bidi_class = touches_en ? BIDI_EN : BIDI_ON;  // W6 for the rest
        i = j - 1;
    }
    // W6: remaining separators are neutral.
    for (u32 i = start; i < end; ++i) {
        u8 t = g[i].bidi_class;
        if (t == BIDI_ES || t == BIDI_CS) g[i].bidi_class = BIDI_ON;
    }
    // W7: European numbers in a left-to-right context are L.
    last_strong = sor;
    for (u32 i = start; i < end; ++i) {
        u8 t = g[i].bidi_class;
        if (t == BIDI_L || t == BIDI_R) last_strong = t;
        else if (t == BIDI_EN && last_strong == BIDI_L) g[i].bidi_class = BIDI_L;
    }
    // N1/N2: neutrals between two strong types of the same direction take it (numbers count
    // as R); otherwise they take the paragraph direction.
    for (u32 i = start; i < end; ++i) {
        u8 t = g[i].bidi_class;
        if (t != BIDI_WS && t != BIDI_ON && t != BIDI_B) continue;
        u32 j = i;
        while (j < end && (g[j].bidi_class == BIDI_WS || g[j].bidi_class == BIDI_ON || g[j].bidi_class == BIDI_B)) j++;
        u8 before = i > start ? g[i - 1].bidi_class : sor;
        u8 after = j < end ? g[j].bidi_class : sor;
        before = before == BIDI_L ? BIDI_L : BIDI_R;  // EN/AN/R all count as R here
        after = after == BIDI_L ? BIDI_L : BIDI_R;
        u8 resolved = before == after ? before : sor;
        for (u32 k = i; k < j; ++k) g[k].bidi_class = resolved;
        i = j - 1;
    }
    // I1/I2: levels.
    for (u32 i = start; i < end; ++i) {
        u8 t = g[i].bidi_class;
        if (para_level & 1) {
            g[i].level = t == BIDI_R ? para_level : para_level + 1;
        } else {
            g[i].level = t == BIDI_L ? para_level : (t == BIDI_R ? para_level + 1 : para_level + 2);
        }
    }
}
//END Bidi resolution

//START Lines
#define UI_TEXT_NO_BREAK 0xFFFFFFFFu
#define UI_TEXT_FIT_SLACK 0.05f  // pixels

static f32 floor_text(f32 v) {
    f32 t = (f32)(i32)v;
    return t > v ? t - 1.0f : t;
}

static f32 range_width(const UI_TEXT_GLYPH* g, u32 first, u32 end) {
    while (end > first && (g[end - 1].flags & (UI_TEXT_GLYPH_FLAG_SPACE | UI_TEXT_GLYPH_FLAG_NEWLINE))) end--;  // hanging spaces
    f32 width = 0.0f;
    for (u32 i = first; i < end; ++i) width += g[i].advance;
    return width;
}

// L1 and L2 for one line: trailing whitespace goes to the paragraph level, then runs are reversed
// from the highest level down to the lowest odd level.
static void reorder_line(const UI_TEXT_GLYPH* g, UI_TEXT_LINE* line, u8 para_level, u32* visual, u8* levels) {
    u32 n = line->count;
    if (n == 0) return;
    u8 max_level = 0, min_odd = 255;
    for (u32 i = 0; i < n; ++i) {
        visual[i] = line->first + i;
        levels[i] = g[line->first + i].level;
    }
    for (u32 i = n; i > 0 && (g[line->first + i - 1].flags & (UI_TEXT_GLYPH_FLAG_SPACE | UI_TEXT_GLYPH_FLAG_NEWLINE)); --i) {
        levels[i - 1] = para_level;
    }
    for (u32 i = 0; i < n; ++i) {
        if (levels[i] > max_level) max_level = levels[i];
        if ((levels[i] & 1) && levels[i] < min_odd) min_odd = levels[i];
    }
    if (min_odd == 255) return;
    for (u8 level = max_level; level >= min_odd; --level) {
        for (u32 i = 0; i < n;) {
            if (levels[i] < level) {
                i++;
                continue;
            }
            u32 j = i;
            while (j < n && levels[j] >= level) j++;
            for (u32 a = i, b = j - 1; a < b; ++a, --b) {
                u32 tv = visual[a];
                visual[a] = visual[b];
                visual[b] = tv;
                u8 tl = levels[a];
                levels[a] = levels[b];
                levels[b] = tl;
            }
            i = j;
        }
        if (level == 0) break;
    }
}
//END Lines

// Shortens the last line to fit max_width, and ends it with "...". The glyph array has room for one more.
static void line_ellipsize(const UI_TEXT_PARAMS* params, UI_TEXT_LAYOUT* layout, UI_TEXT_LINE* line, u8 para_level) {
    const UI_GLYPH* dots = ui_font_glyph_find(params->font, 0x2026);
    f32 dots_width = dots ? dots->x_advance : 0.0f;
    u32 end = line->first + line->count;
    f32 width = 0.0f;
    u32 keep = line->first;
    for (u32 i = line->first; i < end; ++i) {
        if (layout->glyphs[i].flags & UI_TEXT_GLYPH_FLAG_NEWLINE) break;
        width += layout->glyphs[i].advance;
        if (params->max_width > 0.0f && width + dots_width > params->max_width) break;
        keep = i + 1;
    }
    // Not between a letter and its marks, and with no space before the dots.
    while (keep > line->first && keep < end && (layout->glyphs[keep].flags & UI_TEXT_GLYPH_FLAG_MARK)) keep--;
    while (keep > line->first && (layout->glyphs[keep - 1].flags & UI_TEXT_GLYPH_FLAG_SPACE)) keep--;
    u32 offset = keep < layout->glyph_count ? layout->glyphs[keep].byte_offset : layout->text_length;
    layout->glyphs[keep] = (UI_TEXT_GLYPH){
        .codepoint = 0x2026, .advance = dots_width, .byte_offset = offset, .base = keep, .level = para_level,
        .font = params->font, .glyph = dots, .run = keep > line->first ? layout->glyphs[keep - 1].run : 0};
    line->count = keep + 1 - line->first;
    layout->glyph_count = keep + 1;
    layout->is_shortened = true;
}

u64 ui_text_layout_scratch_size(u32 length) {
    // Everything ui_text_layout_compute_params and the drawing of the result take from the arena.
    u64 count = (u64)length + 2;
    return count * (sizeof(UI_TEXT_GLYPH) + sizeof(i32) + 2 + sizeof(UI_TEXT_LINE) + sizeof(u32) + sizeof(UI_TEXT_PLACED_GLYPH)) + 128;
}

b8 ui_text_layout_compute(UI_FONT* font, const char* text, u32 length, f32 max_width, LINEAR_ALLOCATOR* arena, UI_TEXT_LAYOUT* out_layout) {
    return ui_text_layout_compute_params(&(UI_TEXT_PARAMS){.font = font, .max_width = max_width}, text, length, arena, out_layout);
}

b8 ui_text_layout_compute_params(const UI_TEXT_PARAMS* params, const char* text, u32 length, LINEAR_ALLOCATOR* arena, UI_TEXT_LAYOUT* out_layout) {
    if (!out_layout) return false;
    yzero_memory(out_layout, sizeof(UI_TEXT_LAYOUT));
    if (!params || !params->font || !text || !arena) return false;
    // A box made as wide as its text must hold it, though the width went through sums and scales in between.
    UI_TEXT_PARAMS fitting = *params;
    if (fitting.max_width > 0.0f) fitting.max_width += UI_TEXT_FIT_SLACK;
    params = &fitting;
    UI_FONT* font = params->font;
    out_layout->font = font;
    out_layout->line_height = font->line_height;
    out_layout->text_length = length;
    out_layout->align = params->align;
    if (length == 0 && !params->is_editable) return true;

    UI_TEXT_GLYPH* glyphs = arena_allocate(arena, sizeof(UI_TEXT_GLYPH) * (length + 1));
    i32* source = arena_allocate(arena, sizeof(i32) * (length + 1));
    u8* para_levels = arena_allocate(arena, length + 1);
    UI_TEXT_LINE* lines = arena_allocate(arena, sizeof(UI_TEXT_LINE) * (length + 2));
    if (!glyphs || !source || !para_levels || !lines) return false;

    u32 count = length ? shape(params, text, length, glyphs, source) : 0;
    out_layout->glyphs = glyphs;
    out_layout->glyph_count = count;

    // Paragraphs: direction from the first strong character, then bidi resolution.
    for (u32 start = 0; start < count;) {
        u32 end = start;
        while (end < count && !(glyphs[end].flags & UI_TEXT_GLYPH_FLAG_NEWLINE)) end++;
        if (end < count) end++;  // the newline belongs to its paragraph
        u8 level = 0;
        for (u32 i = start; i < end; ++i) {
            u8 t = glyphs[i].bidi_class;
            if (t == BIDI_L) break;
            if (is_strong_r(t)) {
                level = 1;
                break;
            }
        }
        resolve_paragraph(glyphs, start, end, level);
        for (u32 i = start; i < end; ++i) {
            para_levels[i] = level;
            UI_TEXT_GLYPH* g = &glyphs[i];
            const i32 other = g->level & 1 ? mirrored(g->codepoint) : g->codepoint;
            if (other == g->codepoint) continue;
            g->codepoint = other;
            g->glyph = ui_font_glyph_find(g->font, other);
            g->advance = g->glyph ? g->glyph->x_advance : 0.0f;
        }
        start = end;
    }

    // Greedy line breaking at spaces and around ideographs; a word wider than the line breaks between glyphs.
    u32 line_count = 0;
    u32 line_start = 0;
    u32 last_break = UI_TEXT_NO_BREAK;  // the glyph a new line could start with
    f32 width = 0.0f;
    b8 ends_early = false;
    for (u32 i = 0; i <= count; ++i) {
        if (i == count) {
            if (i > line_start) lines[line_count++] = (UI_TEXT_LINE){.first = line_start, .count = i - line_start, .rtl = para_levels[i - 1] & 1};
            break;
        }
        const UI_TEXT_GLYPH* g = &glyphs[i];
        b8 is_last_line = params->max_lines && line_count + 1 == params->max_lines;
        if (g->flags & UI_TEXT_GLYPH_FLAG_NEWLINE) {
            lines[line_count++] = (UI_TEXT_LINE){.first = line_start, .count = i + 1 - line_start, .rtl = para_levels[i] & 1};
            line_start = i + 1;
            last_break = UI_TEXT_NO_BREAK;
            width = 0.0f;
            if (is_last_line) {
                ends_early = i + 1 < count;
                break;
            }
            continue;
        }
        b8 is_mark = (g->flags & UI_TEXT_GLYPH_FLAG_MARK) != 0;
        if (i > line_start && !is_mark && !(g->flags & UI_TEXT_GLYPH_FLAG_SPACE)) {
            u32 before = glyphs[i - 1].base;
            if ((glyphs[i - 1].flags & UI_TEXT_GLYPH_FLAG_SPACE) || can_break_between(glyphs[before].codepoint, g->codepoint)) last_break = i;
            // The last allowed line isn't broken, it is shortened.
            if (params->max_width > 0.0f && !is_last_line && width + g->advance > params->max_width) {
                u32 break_at = last_break != UI_TEXT_NO_BREAK && last_break > line_start ? last_break : i;
                lines[line_count++] = (UI_TEXT_LINE){.first = line_start, .count = break_at - line_start, .rtl = para_levels[line_start] & 1, .is_wrapped = true};
                line_start = break_at;
                last_break = UI_TEXT_NO_BREAK;
                width = 0.0f;
                for (u32 k = line_start; k < i; ++k) width += glyphs[k].advance;
            }
        }
        width += g->advance;
    }
    if (params->is_editable && (count == 0 || (glyphs[count - 1].flags & UI_TEXT_GLYPH_FLAG_NEWLINE))) {
        // The caret needs a line after the last newline.
        lines[line_count++] = (UI_TEXT_LINE){.first = count, .rtl = count ? para_levels[count - 1] & 1 : false};
    }

    if (params->max_lines && line_count) {
        UI_TEXT_LINE* last = &lines[line_count - 1];
        b8 too_wide = params->max_width > 0.0f && range_width(glyphs, last->first, last->first + last->count) > params->max_width;
        if (line_count == params->max_lines && (ends_early || too_wide)) line_ellipsize(params, out_layout, last, last->rtl ? 1 : 0);
        else if (ends_early) out_layout->glyph_count = last->first + last->count;
    }

    u32* visual = arena_allocate(arena, sizeof(u32) * (length + 1));
    u8* levels = arena_allocate(arena, length + 1);
    if (!visual || !levels) return false;
    f32 y = 0.0f;
    for (u32 l = 0; l < line_count; ++l) {
        UI_TEXT_LINE* line = &lines[l];
        line->width = range_width(glyphs, line->first, line->first + line->count);
        if (line->width > out_layout->width) out_layout->width = line->width;
        reorder_line(glyphs, line, line->rtl ? 1 : 0, visual + line->first, levels);
        // As high as its largest font, with all baselines on one level.
        f32 above = font->baseline, below = font->line_height - font->baseline;
        for (u32 i = line->first; i < line->first + line->count && params->run_count; ++i) {
            const UI_FONT* f = glyphs[i].font;
            if (f->baseline > above) above = f->baseline;
            if (f->line_height - f->baseline > below) below = f->line_height - f->baseline;
        }
        line->y = y;
        line->baseline = above;
        line->height = above + below;
        y += line->height;
    }
    out_layout->lines = lines;
    out_layout->line_count = line_count;
    out_layout->visual_order = visual;
    out_layout->height = y;
    return true;
}

static f32 line_total(const UI_TEXT_LAYOUT* layout, const UI_TEXT_LINE* line) {
    f32 total = 0.0f;
    for (u32 i = line->first; i < line->first + line->count; ++i) total += layout->glyphs[i].advance;
    return total;
}

// Where a line's first visual glyph starts.
static f32 line_origin(const UI_TEXT_LAYOUT* layout, const UI_TEXT_LINE* line, f32 container_width) {
    f32 container = container_width > 0.0f ? container_width : layout->width;
    f32 left = line->rtl ? container - line->width : 0.0f;
    if (layout->align == UI_TEXT_ALIGN_CENTER) left = floor_text((container - line->width) * 0.5f);
    if (layout->align == UI_TEXT_ALIGN_END) left = line->rtl ? 0.0f : container - line->width;
    // Hanging spaces aren't in line->width. In a right-to-left line they are reordered to the left end,
    // so start that far further left to keep the visible glyphs in place.
    return line->rtl ? left - (line_total(layout, line) - line->width) : left;
}

u32 ui_text_layout_place(const UI_TEXT_LAYOUT* layout, f32 box_width, UI_TEXT_PLACED_GLYPH* out_glyphs, u32 max_count) {
    return ui_text_layout_place_lines(layout, box_width, 0, 0xFFFFFFFFu, out_glyphs, max_count);
}

u32 ui_text_layout_place_lines(const UI_TEXT_LAYOUT* layout, f32 box_width, u32 first_line, u32 line_count, UI_TEXT_PLACED_GLYPH* out_glyphs, u32 max_count) {
    if (!layout || !layout->font || !out_glyphs) return 0;
    u32 written = 0;
    for (u32 l = first_line; l < layout->line_count && l - first_line < line_count; ++l) {
        const UI_TEXT_LINE* line = &layout->lines[l];
        f32 pen = line_origin(layout, line, box_width);
        f32 baseline = line->y + line->baseline;
        for (u32 v = 0; v < line->count && written < max_count; ++v) {
            u32 index = layout->visual_order[line->first + v];
            const UI_TEXT_GLYPH* g = &layout->glyphs[index];
            if (g->flags & (UI_TEXT_GLYPH_FLAG_MARK | UI_TEXT_GLYPH_FLAG_NEWLINE)) continue;
            const UI_GLYPH* fg = g->glyph;
            if (fg && fg->width > 0.0f && !(g->flags & UI_TEXT_GLYPH_FLAG_SPACE)) {
                out_glyphs[written++] = (UI_TEXT_PLACED_GLYPH){fg, g->font, g->run, pen, baseline};
                // Marks follow their base in logical order; centre them over the base.
                for (u32 m = index + 1; m < layout->glyph_count && written < max_count; ++m) {
                    const UI_TEXT_GLYPH* mark = &layout->glyphs[m];
                    if (!(mark->flags & UI_TEXT_GLYPH_FLAG_MARK) || mark->base != index) break;
                    const UI_GLYPH* mg = mark->glyph;
                    if (!mg || mg->width <= 0.0f) continue;
                    f32 center = pen + fg->x_offset + fg->width * 0.5f;
                    out_glyphs[written++] = (UI_TEXT_PLACED_GLYPH){mg, mark->font, mark->run, center - mg->width * 0.5f - mg->x_offset, baseline};
                }
            }
            pen += g->advance;
        }
    }
    return written;
}

//START Carets
#define UI_TEXT_NO_GLYPH 0xFFFFFFFFu

static b8 glyph_is_caret_stop(const UI_TEXT_GLYPH* g) {
    return !(g->flags & (UI_TEXT_GLYPH_FLAG_MARK | UI_TEXT_GLYPH_FLAG_NEWLINE));
}

// The byte offset after glyph i and its marks: the next stop's start, or the end of the text.
static u32 glyph_end_offset(const UI_TEXT_LAYOUT* layout, u32 i) {
    for (u32 n = i + 1; n < layout->glyph_count; ++n) {
        if (!(layout->glyphs[n].flags & UI_TEXT_GLYPH_FLAG_MARK)) return layout->glyphs[n].byte_offset;
    }
    return layout->text_length;
}

static u32 line_start_offset(const UI_TEXT_LAYOUT* layout, u32 l) {
    u32 first = layout->lines[l].first;
    return first < layout->glyph_count ? layout->glyphs[first].byte_offset : layout->text_length;
}

// The last caret position on a line. The end of a wrapped line is the start of the next one, so the
// caret stops before the space it was wrapped at.
static u32 line_end_offset(const UI_TEXT_LAYOUT* layout, u32 l) {
    const UI_TEXT_LINE* line = &layout->lines[l];
    if (l + 1 >= layout->line_count && !(line->count && (layout->glyphs[line->first + line->count - 1].flags & UI_TEXT_GLYPH_FLAG_NEWLINE))) return layout->text_length;
    if (!line->count) return line_start_offset(layout, l);
    u32 last = line->first + line->count - 1;
    return layout->glyphs[layout->glyphs[last].base].byte_offset;
}

u32 ui_text_layout_line_at(const UI_TEXT_LAYOUT* layout, u32 offset) {
    u32 found = 0;
    for (u32 l = 1; layout && l < layout->line_count && line_start_offset(layout, l) <= offset; ++l) found = l;
    return found;
}

void ui_text_layout_line_range(const UI_TEXT_LAYOUT* layout, u32 line, u32* out_start, u32* out_end) {
    b8 valid = layout && line < layout->line_count;
    if (out_start) *out_start = valid ? line_start_offset(layout, line) : 0;
    if (out_end) *out_end = valid ? line_end_offset(layout, line) : 0;
}

f32 ui_text_layout_caret_x(const UI_TEXT_LAYOUT* layout, f32 container_width, u32 offset) {
    if (!layout || layout->line_count == 0) return 0.0f;
    const UI_TEXT_LINE* line = &layout->lines[ui_text_layout_line_at(layout, offset)];
    // The last stop on the line starting at or before offset (glyphs are in logical order).
    u32 at = UI_TEXT_NO_GLYPH, first = UI_TEXT_NO_GLYPH;
    for (u32 i = line->first; i < line->first + line->count; ++i) {
        const UI_TEXT_GLYPH* g = &layout->glyphs[i];
        if (!glyph_is_caret_stop(g)) continue;
        if (first == UI_TEXT_NO_GLYPH) first = i;
        if (g->byte_offset > offset) break;
        at = i;
    }
    f32 origin = line_origin(layout, line, container_width);
    b8 leading = true, middle = false;
    if (at == UI_TEXT_NO_GLYPH) {
        if (first == UI_TEXT_NO_GLYPH) return origin;  // an empty line
        at = first;
    } else if (layout->glyphs[at].byte_offset != offset) {
        // Past the glyph's own bytes: after it. Inside them (a lam-alef ligature): its middle.
        if (offset >= glyph_end_offset(layout, at)) leading = false;
        else middle = true;
    }
    f32 left = origin;
    for (u32 v = 0; v < line->count; ++v) {
        u32 i = layout->visual_order[line->first + v];
        if (i == at) break;
        left += layout->glyphs[i].advance;
    }
    const UI_TEXT_GLYPH* g = &layout->glyphs[at];
    if (middle) return left + g->advance * 0.5f;
    b8 rtl = g->level & 1;
    return (leading != rtl) ? left : left + g->advance;
}

u32 ui_text_layout_hit(const UI_TEXT_LAYOUT* layout, f32 container_width, f32 x, f32 y) {
    if (!layout || layout->line_count == 0) return 0;
    u32 l = 0;
    while (l + 1 < layout->line_count && y >= layout->lines[l].y + layout->lines[l].height) l++;
    return ui_text_layout_hit_line(layout, container_width, l, x);
}

u32 ui_text_layout_hit_line(const UI_TEXT_LAYOUT* layout, f32 container_width, u32 l, f32 x) {
    if (!layout || layout->line_count == 0) return 0;
    if (l >= layout->line_count) l = layout->line_count - 1;
    const UI_TEXT_LINE* line = &layout->lines[l];
    u32 best = line_start_offset(layout, l);
    f32 best_distance = 3.402823e+38f;
    f32 pen = line_origin(layout, line, container_width);
    for (u32 v = 0; v < line->count; ++v) {
        u32 i = layout->visual_order[line->first + v];
        const UI_TEXT_GLYPH* g = &layout->glyphs[i];
        if (glyph_is_caret_stop(g)) {
            b8 rtl = g->level & 1;
            f32 lead_x = rtl ? pen + g->advance : pen;
            f32 trail_x = rtl ? pen : pen + g->advance;
            f32 lead_d = x > lead_x ? x - lead_x : lead_x - x;
            f32 trail_d = x > trail_x ? x - trail_x : trail_x - x;
            if (lead_d < best_distance) {
                best_distance = lead_d;
                best = g->byte_offset;
            }
            if (trail_d < best_distance) {
                best_distance = trail_d;
                best = glyph_end_offset(layout, i);
            }
        }
        pen += g->advance;
    }
    u32 end = line->is_wrapped ? line_end_offset(layout, l) : layout->text_length;
    return best > end ? end : best;
}

u32 ui_text_layout_glyph_at(const UI_TEXT_LAYOUT* layout, f32 container_width, f32 x, f32 y) {
    if (!layout || y < 0.0f) return INVALID_ID;
    for (u32 l = 0; l < layout->line_count; ++l) {
        const UI_TEXT_LINE* line = &layout->lines[l];
        if (y >= line->y + line->height) continue;
        f32 pen = line_origin(layout, line, container_width);
        for (u32 v = 0; v < line->count; ++v) {
            u32 i = layout->visual_order[line->first + v];
            if (x >= pen && x < pen + layout->glyphs[i].advance) return i;
            pen += layout->glyphs[i].advance;
        }
        break;
    }
    return INVALID_ID;
}

u32 ui_text_layout_selection_spans(const UI_TEXT_LAYOUT* layout, f32 container_width, u32 start, u32 end, f32* out_spans, u32 max_spans) {
    return ui_text_layout_line_spans(layout, container_width, 0, start, end, out_spans, max_spans);
}

u32 ui_text_layout_line_spans(const UI_TEXT_LAYOUT* layout, f32 container_width, u32 l, u32 start, u32 end, f32* out_spans, u32 max_spans) {
    if (!layout || l >= layout->line_count || !out_spans || max_spans == 0 || start >= end) return 0;
    const UI_TEXT_LINE* line = &layout->lines[l];
    u32 count = 0;
    b8 open = false;
    f32 pen = line_origin(layout, line, container_width);
    for (u32 v = 0; v < line->count; ++v) {
        u32 i = layout->visual_order[line->first + v];
        const UI_TEXT_GLYPH* g = &layout->glyphs[i];
        // A mark is selected with its base.
        u32 offset = (g->flags & UI_TEXT_GLYPH_FLAG_MARK) ? layout->glyphs[g->base].byte_offset : g->byte_offset;
        b8 selected = offset >= start && offset < end;
        if (selected && g->advance > 0.0f) {
            if (open) {
                out_spans[count * 2 - 1] = pen + g->advance;
            } else if (count < max_spans) {
                out_spans[count * 2] = pen;
                out_spans[count * 2 + 1] = pen + g->advance;
                count++;
                open = true;
            }
        } else if (!selected) {
            open = false;
        }
        pen += g->advance;
    }
    return count;
}

f32 ui_text_layout_line_extent(const UI_TEXT_LAYOUT* layout) {
    if (!layout || layout->line_count == 0) return 0.0f;
    return line_total(layout, &layout->lines[0]);
}

f32 ui_text_layout_scroll_window(const UI_TEXT_LAYOUT* layout, f32 content_width, f32* scroll, f32* out_left) {
    f32 extent = ui_text_layout_line_extent(layout);
    f32 container = extent > content_width ? extent : content_width;
    f32 max_scroll = container - content_width;
    f32 s = scroll ? *scroll : 0.0f;
    s = s < 0.0f ? 0.0f : (s > max_scroll ? max_scroll : s);
    if (scroll) *scroll = s;
    b8 rtl = layout && layout->line_count && layout->lines[0].rtl;
    if (out_left) *out_left = rtl ? container - content_width - s : s;
    return container;
}

void ui_text_layout_scroll_to_caret(const UI_TEXT_LAYOUT* layout, f32 content_width, f32 caret_x, f32* scroll) {
    if (!scroll) return;
    f32 left;
    f32 container = ui_text_layout_scroll_window(layout, content_width, scroll, &left);
    if (caret_x < left) left = caret_x;
    else if (caret_x > left + content_width - 1.0f) left = caret_x - content_width + 1.0f;
    b8 rtl = layout && layout->line_count && layout->lines[0].rtl;
    *scroll = rtl ? container - content_width - left : left;
    ui_text_layout_scroll_window(layout, content_width, scroll, 0);  // clamp
}
//END Carets
