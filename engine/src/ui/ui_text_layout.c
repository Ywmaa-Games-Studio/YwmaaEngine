#include "ui_text_layout.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "memory/linear_allocator.h"
#include "resources/arabic_utils.h"
#include "systems/font_system.h"

// linear_allocator_allocate doesn't align; every array here needs 8 bytes at most.
static void* arena_allocate(LINEAR_ALLOCATOR* arena, u64 size) {
    arena->allocated = (arena->allocated + 7) & ~(u64)7;
    return linear_allocator_allocate(arena, size);
}

//START Glyph tables
// Per font: codepoint -> glyph index and (codepoint, codepoint) -> kerning, open addressing.
// Rebuilt when the font's glyphs change (FONT_DATA.generation, or a new glyph array).
#define UI_FONT_TABLE_MAX 16

typedef struct UI_FONT_TABLE {
    const FONT_DATA* font;
    u32 generation;
    const FONT_GLYPH* glyphs;
    u32 glyph_count;
    u32 glyph_capacity;
    u32* glyph_slots;  // glyph index + 1; 0 is empty
    u32 kerning_capacity;
    u32* kerning_slots;  // kerning index + 1; 0 is empty
    const FONT_GLYPH* unknown;
} UI_FONT_TABLE;

static UI_FONT_TABLE g_font_tables[UI_FONT_TABLE_MAX];
static u32 g_font_table_next_evict = 0;

static u32 hash_u32(u32 x) {
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    return x ^ (x >> 16);
}

static u32 kerning_hash(i32 a, i32 b) {
    return hash_u32((u32)a * 0x9E3779B1u ^ hash_u32((u32)b));
}

static u32 capacity_for(u32 count) {
    u32 capacity = 16;
    while (capacity < count * 2) capacity <<= 1;
    return capacity;
}

static void font_table_free(UI_FONT_TABLE* table) {
    if (table->glyph_slots) yfree(table->glyph_slots);
    if (table->kerning_slots) yfree(table->kerning_slots);
    yzero_memory(table, sizeof(UI_FONT_TABLE));
}

static void font_table_build(UI_FONT_TABLE* table, const FONT_DATA* font) {
    font_table_free(table);
    table->font = font;
    table->generation = font->generation;
    table->glyphs = font->glyphs;
    table->glyph_count = font->glyph_count;

    table->glyph_capacity = capacity_for(font->glyph_count);
    table->glyph_slots = yallocate_aligned(sizeof(u32) * table->glyph_capacity, 4, MEMORY_TAG_UI);
    yzero_memory(table->glyph_slots, sizeof(u32) * table->glyph_capacity);
    u32 mask = table->glyph_capacity - 1;
    for (u32 i = 0; i < font->glyph_count; ++i) {
        i32 codepoint = font->glyphs[i].codepoint;
        if (codepoint == -1) table->unknown = &font->glyphs[i];
        u32 slot = hash_u32((u32)codepoint) & mask;
        while (table->glyph_slots[slot] && font->glyphs[table->glyph_slots[slot] - 1].codepoint != codepoint) {
            slot = (slot + 1) & mask;
        }
        if (!table->glyph_slots[slot]) table->glyph_slots[slot] = i + 1;  // first one wins
    }

    if (font->kerning_count) {
        table->kerning_capacity = capacity_for(font->kerning_count);
        table->kerning_slots = yallocate_aligned(sizeof(u32) * table->kerning_capacity, 4, MEMORY_TAG_UI);
        yzero_memory(table->kerning_slots, sizeof(u32) * table->kerning_capacity);
        mask = table->kerning_capacity - 1;
        for (u32 i = 0; i < font->kerning_count; ++i) {
            const FONT_KERNING* k = &font->kernings[i];
            u32 slot = kerning_hash(k->codepoint_0, k->codepoint_1) & mask;
            while (table->kerning_slots[slot]) {
                const FONT_KERNING* other = &font->kernings[table->kerning_slots[slot] - 1];
                if (other->codepoint_0 == k->codepoint_0 && other->codepoint_1 == k->codepoint_1) break;
                slot = (slot + 1) & mask;
            }
            if (!table->kerning_slots[slot]) table->kerning_slots[slot] = i + 1;
        }
    }
}

static UI_FONT_TABLE* font_table_get(const FONT_DATA* font) {
    UI_FONT_TABLE* table = 0;
    for (u32 i = 0; i < UI_FONT_TABLE_MAX; ++i) {
        if (g_font_tables[i].font == font) {
            table = &g_font_tables[i];
            break;
        }
    }
    if (!table) {
        for (u32 i = 0; i < UI_FONT_TABLE_MAX && !table; ++i) {
            if (!g_font_tables[i].font) table = &g_font_tables[i];
        }
        if (!table) {
            table = &g_font_tables[g_font_table_next_evict];
            g_font_table_next_evict = (g_font_table_next_evict + 1) % UI_FONT_TABLE_MAX;
        }
        table->font = 0;
    }
    if (table->font != font || table->generation != font->generation || table->glyphs != font->glyphs || table->glyph_count != font->glyph_count) {
        font_table_build(table, font);
    }
    return table;
}

const FONT_GLYPH* ui_font_glyph_find(FONT_DATA* font, i32 codepoint) {
    if (!font || !font->glyph_count) return 0;
    UI_FONT_TABLE* table = font_table_get(font);
    u32 mask = table->glyph_capacity - 1;
    for (u32 slot = hash_u32((u32)codepoint) & mask; table->glyph_slots[slot]; slot = (slot + 1) & mask) {
        const FONT_GLYPH* glyph = &font->glyphs[table->glyph_slots[slot] - 1];
        if (glyph->codepoint == codepoint) return glyph;
    }
    return table->unknown;
}

static i32 kerning_find(FONT_DATA* font, i32 a, i32 b) {
    if (!font->kerning_count) return 0;
    UI_FONT_TABLE* table = font_table_get(font);
    if (!table->kerning_slots) return 0;
    u32 mask = table->kerning_capacity - 1;
    for (u32 slot = kerning_hash(a, b) & mask; table->kerning_slots[slot]; slot = (slot + 1) & mask) {
        const FONT_KERNING* k = &font->kernings[table->kerning_slots[slot] - 1];
        if (k->codepoint_0 == a && k->codepoint_1 == b) return k->amount;
    }
    return 0;
}

void ui_text_layout_shutdown(void) {
    for (u32 i = 0; i < UI_FONT_TABLE_MAX; ++i) {
        font_table_free(&g_font_tables[i]);
    }
}
//END Glyph tables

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
    if (cp >= 0x2010 && cp <= 0x2027) return BIDI_ON;
    if (cp >= 0x2030 && cp <= 0x2034) return BIDI_ET;
    if (cp >= 0x2035 && cp <= 0x205E) return BIDI_ON;
    if (cp >= 0x20A0 && cp <= 0x20CF) return BIDI_ET;
    if (cp >= 0xFB1D && cp <= 0xFB4F) return BIDI_R;
    if (cp >= 0xFB50 && cp <= 0xFDFF) return BIDI_AL;
    if (cp >= 0xFE70 && cp <= 0xFEFF) return BIDI_AL;
    return BIDI_L;
}

static b8 is_strong_r(u8 t) { return t == BIDI_R || t == BIDI_AL; }
//END Bidi classes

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
static u32 shape(FONT_DATA* font, const char* text, u32 length, UI_TEXT_GLYPH* glyphs, i32* source) {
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
        } else {
            if (bidi == BIDI_WS) g->flags = UI_TEXT_GLYPH_FLAG_SPACE;
            const FONT_GLYPH* fg = ui_font_glyph_find(font, shaped);
            g->advance = fg ? (f32)fg->x_advance : 0.0f;
        }
        if (bidi != BIDI_NSM) prev_base = cp;
        out++;
    }

    // Kerning between logical neighbours of a left-to-right pair (shaped Arabic isn't kerned).
    for (u32 i = 0; i + 1 < out; ++i) {
        UI_TEXT_GLYPH* a = &glyphs[i];
        UI_TEXT_GLYPH* b = &glyphs[i + 1];
        if (a->flags || b->flags || is_strong_r(a->bidi_class) || is_strong_r(b->bidi_class)) continue;
        a->advance += (f32)kerning_find(font, a->codepoint, b->codepoint);
    }
    return out;
}
//END Shaping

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
#define UI_TEXT_NO_SPACE 0xFFFFFFFFu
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

b8 ui_text_layout_compute(FONT_DATA* font, const char* text, u32 length, f32 max_width, LINEAR_ALLOCATOR* arena, UI_TEXT_LAYOUT* out_layout) {
    if (!out_layout) return false;
    yzero_memory(out_layout, sizeof(UI_TEXT_LAYOUT));
    if (!font || !text || !arena) return false;
    out_layout->font = font;
    out_layout->line_height = (f32)font->line_height;
    out_layout->text_length = length;
    if (length == 0) return true;

    UI_TEXT_GLYPH* glyphs = arena_allocate(arena, sizeof(UI_TEXT_GLYPH) * length);
    i32* source = arena_allocate(arena, sizeof(i32) * length);
    if (!glyphs || !source) return false;

    // Make sure a system font's atlas has every glyph first: a rebuild replaces font->glyphs.
    if (font->type == FONT_TYPE_SYSTEM) {
        u32 count = shape(font, text, length, glyphs, source);
        i32* codepoints = source;  // reuse: shape() is done with it
        for (u32 i = 0; i < count; ++i) codepoints[i] = glyphs[i].codepoint;
        font_system_verify_codepoints(font, codepoints, count);
    }
    u32 count = shape(font, text, length, glyphs, source);
    out_layout->glyphs = glyphs;
    out_layout->glyph_count = count;

    // Paragraphs: direction from the first strong character, then bidi resolution.
    u8* para_levels = arena_allocate(arena, count ? count : 1);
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
        for (u32 i = start; i < end; ++i) para_levels[i] = level;
        start = end;
    }

    // Greedy line breaking at spaces; a word wider than the line breaks between glyphs.
    UI_TEXT_LINE* lines = arena_allocate(arena, sizeof(UI_TEXT_LINE) * (count + 1));
    if (!lines) return false;
    u32 line_count = 0;
    u32 line_start = 0;
    u32 last_space = UI_TEXT_NO_SPACE;
    f32 width = 0.0f;
    for (u32 i = 0; i <= count; ++i) {
        b8 at_end = i == count;
        if (!at_end && (glyphs[i].flags & UI_TEXT_GLYPH_FLAG_NEWLINE)) {
            lines[line_count++] = (UI_TEXT_LINE){line_start, i + 1 - line_start, 0.0f, para_levels[i] & 1};
            line_start = i + 1;
            last_space = UI_TEXT_NO_SPACE;
            width = 0.0f;
            continue;
        }
        if (at_end) {
            if (i > line_start) lines[line_count++] = (UI_TEXT_LINE){line_start, i - line_start, 0.0f, para_levels[i - 1] & 1};
            break;
        }
        const UI_TEXT_GLYPH* g = &glyphs[i];
        if (g->flags & UI_TEXT_GLYPH_FLAG_SPACE) {
            last_space = i;
        } else if (max_width > 0.0f && i > line_start && width + g->advance > max_width && !(g->flags & UI_TEXT_GLYPH_FLAG_MARK)) {
            u32 break_at = (last_space != UI_TEXT_NO_SPACE && last_space >= line_start) ? last_space + 1 : i;
            lines[line_count++] = (UI_TEXT_LINE){line_start, break_at - line_start, 0.0f, para_levels[line_start] & 1};
            line_start = break_at;
            last_space = UI_TEXT_NO_SPACE;
            width = 0.0f;
            for (u32 k = line_start; k < i; ++k) width += glyphs[k].advance;
        }
        width += g->advance;
    }

    u32* visual = arena_allocate(arena, sizeof(u32) * (count ? count : 1));
    u8* levels = arena_allocate(arena, count ? count : 1);
    if (!visual || !levels) return false;
    for (u32 l = 0; l < line_count; ++l) {
        UI_TEXT_LINE* line = &lines[l];
        line->width = range_width(glyphs, line->first, line->first + line->count);
        if (line->width > out_layout->width) out_layout->width = line->width;
        reorder_line(glyphs, line, line->rtl ? 1 : 0, visual + line->first, levels);
    }
    out_layout->lines = lines;
    out_layout->line_count = line_count;
    out_layout->visual_order = visual;
    out_layout->height = (f32)line_count * out_layout->line_height;
    return true;
}

u32 ui_text_layout_place(const UI_TEXT_LAYOUT* layout, f32 box_width, UI_TEXT_PLACED_GLYPH* out_glyphs, u32 max_count) {
    if (!layout || !layout->font || !out_glyphs) return 0;
    FONT_DATA* font = layout->font;
    // Bitmap font offsets are from the line top; system font offsets are from the baseline.
    f32 baseline = font->type == FONT_TYPE_SYSTEM ? (f32)font->baseline : 0.0f;
    f32 container = box_width > 0.0f ? box_width : layout->width;
    u32 written = 0;

    for (u32 l = 0; l < layout->line_count; ++l) {
        const UI_TEXT_LINE* line = &layout->lines[l];
        // Hanging spaces aren't in line->width. In a right-to-left line they are reordered to the
        // left end, so start that far further left to keep the visible glyphs at the right edge.
        f32 total = 0.0f;
        for (u32 i = line->first; i < line->first + line->count; ++i) total += layout->glyphs[i].advance;
        f32 pen = line->rtl ? container - total : 0.0f;
        f32 top = (f32)l * layout->line_height + baseline;
        for (u32 v = 0; v < line->count && written < max_count; ++v) {
            u32 index = layout->visual_order[line->first + v];
            const UI_TEXT_GLYPH* g = &layout->glyphs[index];
            if (g->flags & (UI_TEXT_GLYPH_FLAG_MARK | UI_TEXT_GLYPH_FLAG_NEWLINE)) continue;
            const FONT_GLYPH* fg = ui_font_glyph_find(font, g->codepoint);
            if (fg && fg->width > 0 && fg->height > 0 && !(g->flags & UI_TEXT_GLYPH_FLAG_SPACE)) {
                f32 left = pen + fg->x_offset;
                out_glyphs[written++] = (UI_TEXT_PLACED_GLYPH){fg, left, top + fg->y_offset};
                // Marks follow their base in logical order; centre them over the base's quad.
                for (u32 m = index + 1; m < layout->glyph_count && written < max_count; ++m) {
                    const UI_TEXT_GLYPH* mark = &layout->glyphs[m];
                    if (!(mark->flags & UI_TEXT_GLYPH_FLAG_MARK) || mark->base != index) break;
                    const FONT_GLYPH* mg = ui_font_glyph_find(font, mark->codepoint);
                    if (!mg || !mg->width || !mg->height) continue;
                    f32 center = left + (f32)fg->width * 0.5f;
                    out_glyphs[written++] = (UI_TEXT_PLACED_GLYPH){mg, center - (f32)mg->width * 0.5f, top + mg->y_offset};
                }
            }
            pen += g->advance;
        }
    }
    return written;
}

//START Carets
#define UI_TEXT_NO_GLYPH 0xFFFFFFFFu

static f32 line_total(const UI_TEXT_LAYOUT* layout, const UI_TEXT_LINE* line) {
    f32 total = 0.0f;
    for (u32 i = line->first; i < line->first + line->count; ++i) total += layout->glyphs[i].advance;
    return total;
}

// Where a line's first visual glyph starts, as in ui_text_layout_place.
static f32 line_origin(const UI_TEXT_LAYOUT* layout, const UI_TEXT_LINE* line, f32 container_width) {
    f32 container = container_width > 0.0f ? container_width : layout->width;
    return line->rtl ? container - line_total(layout, line) : 0.0f;
}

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

static u32 line_of_glyph(const UI_TEXT_LAYOUT* layout, u32 index) {
    for (u32 l = 0; l < layout->line_count; ++l) {
        if (index < layout->lines[l].first + layout->lines[l].count) return l;
    }
    return layout->line_count ? layout->line_count - 1 : 0;
}

// The pen position (left edge) of glyph index on its line.
static f32 glyph_left(const UI_TEXT_LAYOUT* layout, f32 container_width, u32 index) {
    const UI_TEXT_LINE* line = &layout->lines[line_of_glyph(layout, index)];
    f32 pen = line_origin(layout, line, container_width);
    for (u32 v = 0; v < line->count; ++v) {
        u32 i = layout->visual_order[line->first + v];
        if (i == index) break;
        pen += layout->glyphs[i].advance;
    }
    return pen;
}

f32 ui_text_layout_caret_x(const UI_TEXT_LAYOUT* layout, f32 container_width, u32 offset) {
    if (!layout || layout->line_count == 0 || layout->glyph_count == 0) {
        return 0.0f;
    }
    // The last stop starting at or before offset (glyphs are in logical order).
    u32 at = UI_TEXT_NO_GLYPH;
    for (u32 i = 0; i < layout->glyph_count; ++i) {
        const UI_TEXT_GLYPH* g = &layout->glyphs[i];
        if (g->byte_offset > offset) break;
        if (glyph_is_caret_stop(g)) at = i;
    }
    b8 leading = true, middle = false;
    if (at == UI_TEXT_NO_GLYPH) {
        for (at = 0; at < layout->glyph_count && !glyph_is_caret_stop(&layout->glyphs[at]); ++at) {}
        if (at == layout->glyph_count) return 0.0f;
    } else if (layout->glyphs[at].byte_offset != offset) {
        // Past the glyph's own bytes: after it. Inside them (a lam-alef ligature): its middle.
        if (offset >= glyph_end_offset(layout, at)) leading = false;
        else middle = true;
    }
    const UI_TEXT_GLYPH* g = &layout->glyphs[at];
    f32 left = glyph_left(layout, container_width, at);
    if (middle) return left + g->advance * 0.5f;
    b8 rtl = g->level & 1;
    return (leading != rtl) ? left : left + g->advance;
}

u32 ui_text_layout_hit(const UI_TEXT_LAYOUT* layout, f32 container_width, f32 x, f32 y) {
    if (!layout || layout->line_count == 0) return 0;
    i32 l = layout->line_height > 0.0f ? (i32)(y / layout->line_height) : 0;
    if (l < 0) l = 0;
    if (l >= (i32)layout->line_count) l = (i32)layout->line_count - 1;
    const UI_TEXT_LINE* line = &layout->lines[l];

    u32 best = line->count ? layout->glyphs[line->first].byte_offset : 0;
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
    return best;
}

u32 ui_text_layout_selection_spans(const UI_TEXT_LAYOUT* layout, f32 container_width, u32 start, u32 end, f32* out_spans, u32 max_spans) {
    if (!layout || layout->line_count == 0 || !out_spans || max_spans == 0 || start >= end) return 0;
    const UI_TEXT_LINE* line = &layout->lines[0];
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
