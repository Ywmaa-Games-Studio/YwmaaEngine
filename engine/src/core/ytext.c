#include "ytext.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "io/filesystem.h"
#include "memory/linear_allocator.h"

#include <locale.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARENA_CHUNK_SIZE (4 * 1024)
#define DEPTH_MAX 32
#define NUMBER_TEXT_MAX 40

struct YTEXT {
    LINEAR_ALLOCATOR arena;
    YTEXT_TABLE root;
    YTEXT_SECTION* first_section;
    YTEXT_SECTION* last_section;
    // The rest of the file wasn't read, so it must not be saved.
    b8 is_header_only;
};

static const char* const header_sections[] = {"ext_resource", "sub_resource"};

static b8 is_header_section(const char* name) {
    return strcmp(name, header_sections[0]) == 0 || strcmp(name, header_sections[1]) == 0;
}

static b8 is_digit(char c) {
    return c >= '0' && c <= '9';
}

static b8 is_letter(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static b8 is_key_character(char c) {
    return is_letter(c) || is_digit(c) || c == '-' || c == '.' || c == ':';
}

static b8 is_bare_key(const char* key) {
    if (!key[0]) return false;
    for (const char* c = key; *c; ++c) {
        if (!is_key_character(*c)) return false;
    }
    return true;
}

//START Memory
static void* arena_allocate(YTEXT* text, u64 size) {
    void* block = linear_allocator_allocate_aligned(&text->arena, size ? size : 1, 8);
    yzero_memory(block, size);
    return block;
}

static const char* keep(YTEXT* text, const char* string, u64 length) {
    char* copy = arena_allocate(text, length + 1);
    memcpy(copy, string, length);
    return copy;
}

const char* ytext_keep(YTEXT* text, const char* string) {
    return keep(text, string ? string : "", string ? strlen(string) : 0);
}

YTEXT* ytext_create(void) {
    YTEXT* text = yallocate_aligned(sizeof(YTEXT), 8, MEMORY_TAG_RESOURCE);
    yzero_memory(text, sizeof(YTEXT));
    linear_allocator_create_growable(ARENA_CHUNK_SIZE, ARENA_CHUNK_SIZE, &text->arena);
    return text;
}

void ytext_destroy(YTEXT* text) {
    if (!text) return;
    linear_allocator_destroy(&text->arena);
    yfree(text);
}
//END Memory

//START Tables
// Whether it is a number as ytext_set_asset writes them.
static b8 is_number_key(const char* key) {
    const u64 length = strspn(key, "0123456789");
    return length && !key[length] && (key[0] != '0' || length == 1);
}

// id comes first, then numbers by their size, then the others by their characters.
static i32 key_compare(const char* a, const char* b) {
    if (strcmp(a, b) == 0) return 0;
    if (strcmp(a, "id") == 0) return -1;
    if (strcmp(b, "id") == 0) return 1;
    const b8 is_number_a = is_number_key(a), is_number_b = is_number_key(b);
    if (is_number_a != is_number_b) return is_number_a ? -1 : 1;
    if (is_number_a && strlen(a) != strlen(b)) return strlen(a) < strlen(b) ? -1 : 1;
    return strcmp(a, b);
}

// Where the key is, or where it belongs.
static b8 entry_find(const YTEXT_TABLE* table, const char* key, u32* out_index) {
    // Files are sorted already, so new keys mostly belong at the end.
    if (!table->count || key_compare(table->entries[table->count - 1].key, key) < 0) {
        *out_index = table->count;
        return false;
    }
    u32 low = 0, high = table->count;
    while (low < high) {
        const u32 middle = (low + high) / 2;
        const i32 order = key_compare(table->entries[middle].key, key);
        if (order == 0) {
            *out_index = middle;
            return true;
        }
        if (order < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    *out_index = low;
    return false;
}

static void entry_insert(YTEXT* text, YTEXT_TABLE* table, u32 index, const char* key, YTEXT_VALUE value) {
    if (table->count == table->capacity) {
        const u32 capacity = table->capacity ? table->capacity * 2 : 4;
        YTEXT_ENTRY* entries = arena_allocate(text, sizeof(YTEXT_ENTRY) * capacity);
        if (table->count) memcpy(entries, table->entries, sizeof(YTEXT_ENTRY) * table->count);
        table->entries = entries;
        table->capacity = capacity;
    }
    memmove(&table->entries[index + 1], &table->entries[index], sizeof(YTEXT_ENTRY) * (table->count - index));
    table->entries[index] = (YTEXT_ENTRY){key, value};
    ++table->count;
}

const YTEXT_VALUE* ytext_get(const YTEXT_TABLE* table, const char* key) {
    u32 index;
    return table && entry_find(table, key, &index) ? &table->entries[index].value : 0;
}

void ytext_set(YTEXT* text, YTEXT_TABLE* table, const char* key, YTEXT_VALUE value) {
    u32 index;
    if (entry_find(table, key, &index)) {
        table->entries[index].value = value;
    } else {
        entry_insert(text, table, index, ytext_keep(text, key), value);
    }
}

b8 ytext_remove(YTEXT_TABLE* table, const char* key) {
    u32 index;
    if (!table || !entry_find(table, key, &index)) return false;
    --table->count;
    memmove(&table->entries[index], &table->entries[index + 1], sizeof(YTEXT_ENTRY) * (table->count - index));
    return true;
}
//END Tables

//START Numbers
// The language of the system may want a comma in snprintf and strtod.
static char decimal_point(void) {
    const struct lconv* convention = localeconv();
    return convention && convention->decimal_point && convention->decimal_point[0] ? convention->decimal_point[0] : '.';
}

static f64 number_from_text(const char* digits) {
    char copy[512];
    snprintf(copy, sizeof(copy), "%s", digits);
    char* point = strchr(copy, '.');
    if (point) *point = decimal_point();
    return strtod(copy, 0);
}

// The shortest text that is read as exactly this number. It always shows that it isn't a whole number's type.
static void number_to_text(f64 number, b8 is_f32, char out_text[NUMBER_TEXT_MAX]) {
    if (number == 0.0) number = 0.0;  // Also for -0.0, which would be written as "-0".
    char digits[NUMBER_TEXT_MAX];
    for (i32 precision = is_f32 ? 6 : 15; precision <= (is_f32 ? 9 : 17); ++precision) {
        snprintf(digits, sizeof(digits), "%.*g", precision, number);
        const f64 read = strtod(digits, 0);
        if (is_f32 ? (f32)read == (f32)number : read == number) break;
    }
    char* point = strchr(digits, decimal_point());
    if (point) *point = '.';

    // "1e+05" and "1e-005" differ between systems, so the exponent is written anew.
    char* exponent = strchr(digits, 'e');
    if (exponent) {
        const i32 power = atoi(exponent + 1);
        *exponent = 0;
        snprintf(out_text, NUMBER_TEXT_MAX, "%se%d", digits, power);
    } else {
        snprintf(out_text, NUMBER_TEXT_MAX, "%s%s", digits, point ? "" : ".0");
    }
}

static YTEXT_VALUE real_value(f64 value) {
    if (!isfinite(value)) {
        PRINT_ERROR("ytext: infinity and NaN can't be saved, 0 is used instead.");
        value = 0.0;
    }
    return (YTEXT_VALUE){.type = YTEXT_TYPE_FLOAT, .real = value};
}

static YTEXT_VALUE f32_value(f32 value) {
    if (!isfinite(value)) return real_value(value);
    char digits[NUMBER_TEXT_MAX];
    number_to_text(value, true, digits);
    return real_value(number_from_text(digits));
}
//END Numbers

//START Parser
typedef struct PARSER {
    YTEXT* text;
    const char* c;
    const char* end;
    const char* source_name;
    u32 line;
    u32 depth;
    b8 has_error;
} PARSER;

// Always false. Only the first mistake is told, the others often follow from it.
static b8 parse_error(PARSER* p, const char* message) {
    if (!p->has_error) PRINT_ERROR("%s:%u: %s", p->source_name, p->line, message);
    p->has_error = true;
    return false;
}

static char peek(const PARSER* p) {
    return p->c < p->end ? *p->c : 0;
}

static void skip_spaces(PARSER* p) {
    while (p->c < p->end && (*p->c == ' ' || *p->c == '\t' || *p->c == '\r')) ++p->c;
    if (p->c < p->end && *p->c == '#') {
        while (p->c < p->end && *p->c != '\n') ++p->c;
    }
}

static void skip_lines(PARSER* p) {
    skip_spaces(p);
    while (p->c < p->end && *p->c == '\n') {
        ++p->c;
        ++p->line;
        skip_spaces(p);
    }
}

static b8 take(PARSER* p, char c) {
    if (p->c >= p->end || *p->c != c) return false;
    ++p->c;
    return true;
}

static b8 parse_hex(PARSER* p, u32* out_code) {
    u32 code = 0;
    for (u32 i = 0; i < 4; ++i) {
        const char c = peek(p);
        const i32 digit = is_digit(c) ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (digit < 0) return parse_error(p, "\\u needs four digits.");
        code = code * 16 + (u32)digit;
        ++p->c;
    }
    *out_code = code;
    return true;
}

static const char* parse_string(PARSER* p) {
    ++p->c;
    // A text never gets longer by reading its escapes.
    const char* last = p->c;
    while (last < p->end && *last != '"' && *last != '\n') last += *last == '\\' && last + 1 < p->end ? 2 : 1;
    if (last >= p->end || *last != '"') {
        parse_error(p, "a text has no closing quote.");
        return 0;
    }
    char* out = arena_allocate(p->text, (u64)(last - p->c) + 1);
    u64 length = 0;
    while (p->c < last) {
        const char c = *p->c++;
        if (c == 0) {
            parse_error(p, "a text contains a zero byte.");
            return 0;
        }
        if (c != '\\') {
            out[length++] = c;
            continue;
        }
        const char escape = *p->c++;
        u32 code;
        switch (escape) {
            case 'n': out[length++] = '\n'; break;
            case 't': out[length++] = '\t'; break;
            case 'r': out[length++] = '\r'; break;
            case '"':
            case '\\': out[length++] = escape; break;
            case 'u':
                if (!parse_hex(p, &code)) return 0;
                if (code == 0 || (code >= 0xD800 && code < 0xE000)) {
                    parse_error(p, "\\u isn't a character here. Characters above FFFF are written as they are.");
                    return 0;
                }
                if (code < 0x80) {
                    out[length++] = (char)code;
                } else if (code < 0x800) {
                    out[length++] = (char)(0xC0 | (code >> 6));
                    out[length++] = (char)(0x80 | (code & 63));
                } else {
                    out[length++] = (char)(0xE0 | (code >> 12));
                    out[length++] = (char)(0x80 | ((code >> 6) & 63));
                    out[length++] = (char)(0x80 | (code & 63));
                }
                break;
            default:
                parse_error(p, "a text has an unknown escape. A backslash is written as \\\\.");
                return 0;
        }
    }
    p->c = last + 1;
    return out;
}

static const char* parse_word(PARSER* p) {
    const char* start = p->c;
    while (p->c < p->end && is_key_character(*p->c)) ++p->c;
    return keep(p->text, start, (u64)(p->c - start));
}

static const char* parse_key(PARSER* p) {
    if (peek(p) == '"') return parse_string(p);
    if (!is_key_character(peek(p))) {
        parse_error(p, "a key is expected here.");
        return 0;
    }
    return parse_word(p);
}

static b8 parse_value(PARSER* p, YTEXT_VALUE* out_value);

static b8 parse_entry(PARSER* p, YTEXT_TABLE* table) {
    const char* key = parse_key(p);
    if (!key) return false;
    skip_spaces(p);
    if (!take(p, '=')) return parse_error(p, "'=' is expected after a key.");
    skip_spaces(p);
    YTEXT_VALUE value;
    if (!parse_value(p, &value)) return false;
    u32 index;
    if (entry_find(table, key, &index)) {
        if (!p->has_error) PRINT_ERROR("%s:%u: the key '%s' is there twice.", p->source_name, p->line, key);
        p->has_error = true;
        return false;
    }
    entry_insert(p->text, table, index, key, value);
    return true;
}

static b8 parse_number(PARSER* p, YTEXT_VALUE* out_value) {
    char digits[400];
    u64 length = 0;
    b8 is_real = false;
    while (p->c < p->end && (is_digit(*p->c) || strchr("+-.eE", *p->c)) && *p->c) {
        if (length + 1 >= sizeof(digits)) return parse_error(p, "a number is too long.");
        if (!is_digit(*p->c) && *p->c != '-' && *p->c != '+') is_real = true;
        digits[length++] = *p->c++;
    }
    digits[length] = 0;

    // The parts in their order: -12.5e-3
    const char* c = digits;
    if (*c == '-' || *c == '+') ++c;
    const u64 whole = strspn(c, "0123456789");
    c += whole;
    u64 fraction = 0;
    if (*c == '.') {
        fraction = strspn(++c, "0123456789");
        c += fraction;
    }
    if (whole + fraction && (*c == 'e' || *c == 'E')) {
        ++c;
        if (*c == '-' || *c == '+') ++c;
        const u64 power = strspn(c, "0123456789");
        c += power;
        if (!power) return parse_error(p, "a number is wrong.");
    }
    if (*c || !(whole + fraction)) return parse_error(p, "a number is wrong.");

    if (is_real) {
        const f64 number = number_from_text(digits);
        if (!isfinite(number)) return parse_error(p, "a number is too large.");
        *out_value = (YTEXT_VALUE){.type = YTEXT_TYPE_FLOAT, .real = number};
        return true;
    }
    const b8 is_negative = digits[0] == '-';
    u64 number = 0;
    for (c = digits + (is_negative || digits[0] == '+'); *c; ++c) {
        const u64 digit = (u64)(*c - '0');
        if (number > (UINT64_MAX - digit) / 10) return parse_error(p, "a number is too large.");
        number = number * 10 + digit;
    }
    if (is_negative && number > (1ULL << 63)) return parse_error(p, "a number is too large.");
    *out_value = (YTEXT_VALUE){.type = YTEXT_TYPE_INT, .is_large = !is_negative && number > INT64_MAX, .integer = (i64)(is_negative ? 0 - number : number)};
    return true;
}

static b8 parse_array(PARSER* p, YTEXT_VALUE* out_value) {
    ++p->c;
    YTEXT_VALUE* items = 0;
    u32 count = 0, capacity = 0;
    skip_lines(p);
    while (!take(p, ']')) {
        if (count == capacity) {
            capacity = capacity ? capacity * 2 : 4;
            YTEXT_VALUE* larger = arena_allocate(p->text, sizeof(YTEXT_VALUE) * capacity);
            if (count) memcpy(larger, items, sizeof(YTEXT_VALUE) * count);
            items = larger;
        }
        if (!parse_value(p, &items[count++])) return false;
        skip_lines(p);
        if (take(p, ',')) {
            skip_lines(p);
        } else if (peek(p) != ']') {
            return parse_error(p, "',' or ']' is expected in a list.");
        }
    }
    *out_value = (YTEXT_VALUE){.type = YTEXT_TYPE_ARRAY, .count = count, .items = items};
    return true;
}

static b8 parse_table(PARSER* p, YTEXT_VALUE* out_value) {
    ++p->c;
    YTEXT_TABLE* table = arena_allocate(p->text, sizeof(YTEXT_TABLE));
    skip_lines(p);
    while (!take(p, '}')) {
        if (!parse_entry(p, table)) return false;
        skip_lines(p);
        if (take(p, ',')) {
            skip_lines(p);
        } else if (peek(p) != '}') {
            return parse_error(p, "',' or '}' is expected in a table.");
        }
    }
    *out_value = (YTEXT_VALUE){.type = YTEXT_TYPE_TABLE, .table = table};
    return true;
}

static b8 parse_reference(PARSER* p, YTEXT_VALUE* out_value) {
    ++p->c;
    if (!is_letter(peek(p))) return parse_error(p, "a reference looks like @ext(1).");
    const char* kind = parse_word(p);
    if (!take(p, '(')) return parse_error(p, "a reference looks like @ext(1).");
    if (peek(p) != '"' && !is_key_character(peek(p))) return parse_error(p, "a reference looks like @ext(1).");
    const char* name;
    if (peek(p) == '"') {
        name = parse_string(p);
        if (!name) return false;
    } else {
        const char* start = p->c;
        while (p->c < p->end && (is_key_character(*p->c) || *p->c == '/')) ++p->c;
        name = keep(p->text, start, (u64)(p->c - start));
    }
    if (!take(p, ')')) return parse_error(p, "a reference looks like @ext(1).");
    *out_value = (YTEXT_VALUE){.type = YTEXT_TYPE_REFERENCE, .reference = {kind, name}};
    return true;
}

static b8 parse_value(PARSER* p, YTEXT_VALUE* out_value) {
    const char c = peek(p);
    if (is_digit(c) || c == '-' || c == '+' || c == '.') return parse_number(p, out_value);
    if (c == '@') return parse_reference(p, out_value);
    if (c == '"') {
        const char* string = parse_string(p);
        *out_value = (YTEXT_VALUE){.type = YTEXT_TYPE_STRING, .string = string};
        return string != 0;
    }
    if (c == '[' || c == '{') {
        if (p->depth >= DEPTH_MAX) return parse_error(p, "too many lists and tables in each other.");
        ++p->depth;
        const b8 result = c == '[' ? parse_array(p, out_value) : parse_table(p, out_value);
        --p->depth;
        return result;
    }
    if (is_letter(c)) {
        const char* word = parse_word(p);
        const b8 is_true = strcmp(word, "true") == 0;
        *out_value = (YTEXT_VALUE){.type = YTEXT_TYPE_BOOL, .boolean = is_true};
        return is_true || strcmp(word, "false") == 0 ? true : parse_error(p, "an unknown word. Texts need quotes.");
    }
    return parse_error(p, "a value is expected here.");
}

static YTEXT_SECTION* section_append(YTEXT* text, const char* name) {
    YTEXT_SECTION* section = arena_allocate(text, sizeof(YTEXT_SECTION));
    section->name = name;
    if (text->last_section) {
        text->last_section->next = section;
    } else {
        text->first_section = section;
    }
    text->last_section = section;
    return section;
}

static YTEXT_SECTION* parse_section(PARSER* p) {
    ++p->c;
    skip_spaces(p);
    if (!is_letter(peek(p))) {
        parse_error(p, "a section begins with [name].");
        return 0;
    }
    const char* name = parse_word(p);
    YTEXT_SECTION* same = ytext_section(p->text, name);
    const b8 is_late = is_header_section(name) && p->text->last_section && !is_header_section(p->text->last_section->name);
    YTEXT_SECTION* section = section_append(p->text, name);
    skip_spaces(p);
    while (!take(p, ']')) {
        if (peek(p) == 0 || peek(p) == '\n') {
            parse_error(p, "a section has no closing ']'.");
            return 0;
        }
        if (!parse_entry(p, &section->attributes)) return 0;
        skip_spaces(p);
    }
    // Several [entity id=...] are fine. Two [settings] come from a merge, and one of them would be lost.
    if (same && !section->attributes.count) {
        parse_error(p, "this section is there twice.");
        return 0;
    }
    if (is_late) {
        parse_error(p, "[ext_resource] and [sub_resource] have to come before all other sections.");
        return 0;
    }
    return section;
}

static b8 parse_line_end(PARSER* p) {
    skip_spaces(p);
    if (p->c >= p->end) return true;
    return *p->c == '\n' ? true : parse_error(p, "something unexpected at the end of the line.");
}

static b8 parse_version(PARSER* p) {
    skip_lines(p);
    if (p->end - p->c < 8 || memcmp(p->c, "!version", 8) != 0) return parse_error(p, "the file has to begin with '!version = 1'.");
    p->c += 8;
    skip_spaces(p);
    if (!take(p, '=')) return parse_error(p, "'=' is expected after !version.");
    skip_spaces(p);
    YTEXT_VALUE version;
    if (!parse_number(p, &version) || version.type != YTEXT_TYPE_INT || version.integer < 1) return parse_error(p, "!version has to be a whole number.");
    if (version.is_large || version.integer > YTEXT_VERSION) return parse_error(p, "the file was written by a newer version of the engine.");
    return parse_line_end(p);
}

static b8 utf8_is_valid(const u8* c, const u8* end) {
    while (c < end) {
        const u32 more = *c < 0x80 ? 0 : *c >= 0xC2 && *c < 0xE0 ? 1 : *c >= 0xE0 && *c < 0xF0 ? 2 : *c >= 0xF0 && *c < 0xF5 ? 3 : 4;
        if (more == 4 || (u64)(end - c) <= more) return false;
        for (u32 i = 1; i <= more; ++i) {
            if ((c[i] & 0xC0) != 0x80) return false;
        }
        if ((c[0] == 0xE0 && c[1] < 0xA0) || (c[0] == 0xED && c[1] >= 0xA0) || (c[0] == 0xF0 && c[1] < 0x90) || (c[0] == 0xF4 && c[1] >= 0x90)) return false;
        c += more + 1;
    }
    return true;
}

static void skip_byte_order_mark(PARSER* p) {
    if (p->end - p->c >= 3 && memcmp(p->c, "\xEF\xBB\xBF", 3) == 0) p->c += 3;
}

b8 ytext_is(const char* text, u64 length) {
    PARSER p = {.c = text, .end = text + length};
    skip_byte_order_mark(&p);
    skip_lines(&p);
    return p.end - p.c >= 8 && memcmp(p.c, "!version", 8) == 0;
}

static b8 parse_document(PARSER* p) {
    if (!utf8_is_valid((const u8*)p->c, (const u8*)p->end)) return parse_error(p, "the file isn't UTF-8 text.");
    skip_byte_order_mark(p);
    if (!parse_version(p)) return false;
    YTEXT_TABLE* table = &p->text->root;
    while (true) {
        skip_lines(p);
        if (p->c >= p->end) return true;
        if (*p->c == '[') {
            if (p->text->is_header_only) {
                PARSER ahead = *p;
                ++ahead.c;
                skip_spaces(&ahead);
                if (!is_header_section(parse_word(&ahead))) return true;
            }
            YTEXT_SECTION* section = parse_section(p);
            if (!section) return false;
            table = &section->values;
        } else if (*p->c == '<' || *p->c == '>') {
            return parse_error(p, "Git left a merge conflict here.");
        } else if (!parse_entry(p, table)) {
            return false;
        }
        if (!parse_line_end(p)) return false;
    }
}

YTEXT* ytext_parse(const char* text, u64 length, const char* source_name, b8 header_only) {
    PARSER p = {.text = ytext_create(), .c = text, .end = text + length, .source_name = source_name, .line = 1};
    p.text->is_header_only = header_only;
    if (parse_document(&p)) return p.text;
    ytext_destroy(p.text);
    return 0;
}
//END Parser

//START Files
YTEXT* ytext_load(const char* path, b8 header_only) {
    u64 length = 0;
    char* bytes = filesystem_read_file(path, &length);
    if (!bytes) return 0;
    YTEXT* text = ytext_parse(bytes, length, path, header_only);
    yfree(bytes);
    return text;
}

b8 ytext_save(const YTEXT* text, const char* path, b8* out_changed) {
    if (out_changed) *out_changed = false;
    if (text->is_header_only) {
        PRINT_ERROR("'%s' can't be saved, because only its header was read.", path);
        return false;
    }
    u64 length = 0;
    char* bytes = ytext_write(text, &length);
    if (filesystem_exists(path)) {
        u64 old_length = 0;
        char* old_bytes = filesystem_read_file(path, &old_length);
        const b8 is_same = old_bytes && old_length == length && memcmp(old_bytes, bytes, length) == 0;
        if (old_bytes) yfree(old_bytes);
        if (is_same) {
            yfree(bytes);
            return true;
        }
    }

    const b8 result = filesystem_write_file(path, bytes, length);
    yfree(bytes);
    if (out_changed) *out_changed = result;
    return result;
}
//END Files

//START Writer
typedef struct WRITER {
    char* bytes;
    u64 length;
    u64 capacity;
} WRITER;

static void put_bytes(WRITER* w, const char* bytes, u64 length) {
    if (w->length + length + 1 > w->capacity) {
        u64 capacity = w->capacity ? w->capacity : 1024;
        while (w->length + length + 1 > capacity) capacity *= 2;
        w->bytes = yreallocate(w->bytes, w->capacity, capacity, MEMORY_TAG_RESOURCE);
        w->capacity = capacity;
    }
    memcpy(w->bytes + w->length, bytes, length);
    w->length += length;
    w->bytes[w->length] = 0;
}

static void put(WRITER* w, const char* string) {
    put_bytes(w, string, strlen(string));
}

static void put_string(WRITER* w, const char* string) {
    put(w, "\"");
    for (const char* c = string; *c; ++c) {
        char escape[8];
        switch (*c) {
            case '"': put(w, "\\\""); break;
            case '\\': put(w, "\\\\"); break;
            case '\n': put(w, "\\n"); break;
            case '\t': put(w, "\\t"); break;
            case '\r': put(w, "\\r"); break;
            default:
                if ((u8)*c < 32) {
                    snprintf(escape, sizeof(escape), "\\u%04x", (u8)*c);
                    put(w, escape);
                } else {
                    put_bytes(w, c, 1);
                }
        }
    }
    put(w, "\"");
}

static void put_key(WRITER* w, const char* key) {
    if (is_bare_key(key)) {
        put(w, key);
    } else {
        put_string(w, key);
    }
}

// A key, or several with '/' between them.
static void put_reference_name(WRITER* w, const char* name) {
    b8 is_bare = is_key_character(name[0]);
    for (const char* c = name; *c && is_bare; ++c) is_bare = is_key_character(*c) || *c == '/';
    if (is_bare) {
        put(w, name);
    } else {
        put_string(w, name);
    }
}

static void put_value(WRITER* w, const YTEXT_VALUE* value);

static void put_entry(WRITER* w, const YTEXT_ENTRY* entry, const char* equals) {
    put_key(w, entry->key);
    put(w, equals);
    put_value(w, &entry->value);
}

static void put_value(WRITER* w, const YTEXT_VALUE* value) {
    char number[NUMBER_TEXT_MAX];
    switch (value->type) {
        case YTEXT_TYPE_BOOL: put(w, value->boolean ? "true" : "false"); break;
        case YTEXT_TYPE_INT:
            if (value->is_large) {
                snprintf(number, sizeof(number), "%llu", (unsigned long long)value->integer);
            } else {
                snprintf(number, sizeof(number), "%lld", (long long)value->integer);
            }
            put(w, number);
            break;
        case YTEXT_TYPE_FLOAT:
            number_to_text(value->real, false, number);
            put(w, number);
            break;
        case YTEXT_TYPE_STRING: put_string(w, value->string); break;
        case YTEXT_TYPE_ARRAY:
            put(w, "[");
            for (u32 i = 0; i < value->count; ++i) {
                if (i) put(w, ", ");
                put_value(w, &value->items[i]);
            }
            put(w, "]");
            break;
        case YTEXT_TYPE_TABLE:
            if (!value->table->count) {
                put(w, "{}");
                break;
            }
            put(w, "{ ");
            for (u32 i = 0; i < value->table->count; ++i) {
                if (i) put(w, ", ");
                put_entry(w, &value->table->entries[i], " = ");
            }
            put(w, " }");
            break;
        case YTEXT_TYPE_REFERENCE:
            put(w, "@");
            put(w, value->reference.kind);
            put(w, "(");
            put_reference_name(w, value->reference.name);
            put(w, ")");
            break;
        case YTEXT_TYPE_NONE: put(w, "\"\""); break;  // An item of ytext_set_array that nobody filled in.
    }
}

static void put_table(WRITER* w, const YTEXT_TABLE* table) {
    for (u32 i = 0; i < table->count; ++i) {
        put_entry(w, &table->entries[i], " = ");
        put(w, "\n");
    }
}

static void put_section(WRITER* w, const YTEXT_SECTION* section) {
    // A section without anything says nothing.
    if (!section->attributes.count && !section->values.count) return;
    put(w, "\n[");
    put(w, section->name);
    for (u32 i = 0; i < section->attributes.count; ++i) {
        put(w, " ");
        put_entry(w, &section->attributes.entries[i], "=");
    }
    put(w, "]\n");
    put_table(w, &section->values);
}

char* ytext_write(const YTEXT* text, u64* out_length) {
    WRITER w = {0};
    char version[32];
    snprintf(version, sizeof(version), "!version = %d\n", YTEXT_VERSION);
    put(&w, version);
    put_table(&w, &text->root);
    for (u32 i = 0; i < 2; ++i) {
        for (const YTEXT_SECTION* section = text->first_section; section; section = section->next) {
            if (strcmp(section->name, header_sections[i]) == 0) put_section(&w, section);
        }
    }
    for (const YTEXT_SECTION* section = text->first_section; section; section = section->next) {
        if (!is_header_section(section->name)) put_section(&w, section);
    }
    if (out_length) *out_length = w.length;
    return w.bytes;
}
//END Writer

//START Reading
YTEXT_TABLE* ytext_root(YTEXT* text) {
    return &text->root;
}

YTEXT_SECTION* ytext_sections(YTEXT* text) {
    return text->first_section;
}

YTEXT_SECTION* ytext_section(YTEXT* text, const char* name) {
    for (YTEXT_SECTION* section = text->first_section; section; section = section->next) {
        if (strcmp(section->name, name) == 0) return section;
    }
    return 0;
}

static const YTEXT_VALUE* get_type(const YTEXT_TABLE* table, const char* key, E_YTEXT_TYPE type) {
    const YTEXT_VALUE* value = ytext_get(table, key);
    return value && value->type == type ? value : 0;
}

b8 ytext_get_b8(const YTEXT_TABLE* table, const char* key, b8 default_value) {
    const YTEXT_VALUE* value = get_type(table, key, YTEXT_TYPE_BOOL);
    return value ? value->boolean : default_value;
}

i64 ytext_get_i64(const YTEXT_TABLE* table, const char* key, i64 default_value) {
    const YTEXT_VALUE* value = get_type(table, key, YTEXT_TYPE_INT);
    return value && !value->is_large ? value->integer : default_value;
}

u64 ytext_get_u64(const YTEXT_TABLE* table, const char* key, u64 default_value) {
    const YTEXT_VALUE* value = get_type(table, key, YTEXT_TYPE_INT);
    return value && (value->is_large || value->integer >= 0) ? (u64)value->integer : default_value;
}

static b8 value_number(const YTEXT_VALUE* value, f64* out_number) {
    if (value && value->type == YTEXT_TYPE_FLOAT) {
        *out_number = value->real;
    } else if (value && value->type == YTEXT_TYPE_INT) {
        *out_number = value->is_large ? (f64)(u64)value->integer : (f64)value->integer;
    } else {
        return false;
    }
    return true;
}

f64 ytext_get_f64(const YTEXT_TABLE* table, const char* key, f64 default_value) {
    f64 number;
    return value_number(ytext_get(table, key), &number) ? number : default_value;
}

const char* ytext_get_string(const YTEXT_TABLE* table, const char* key, const char* default_value) {
    const YTEXT_VALUE* value = get_type(table, key, YTEXT_TYPE_STRING);
    return value ? value->string : default_value;
}

const YTEXT_TABLE* ytext_get_table(const YTEXT_TABLE* table, const char* key) {
    const YTEXT_VALUE* value = get_type(table, key, YTEXT_TYPE_TABLE);
    return value ? value->table : 0;
}

b8 ytext_get_f32s(const YTEXT_TABLE* table, const char* key, f32* out_values, u32 count) {
    const YTEXT_VALUE* value = get_type(table, key, YTEXT_TYPE_ARRAY);
    if (!value || value->count != count) return false;
    f64 number;
    for (u32 i = 0; i < count; ++i) {
        if (!value_number(&value->items[i], &number)) return false;
    }
    for (u32 i = 0; i < count; ++i) {
        value_number(&value->items[i], &number);
        out_values[i] = (f32)number;
    }
    return true;
}

ASSET_ID ytext_get_id(const YTEXT_TABLE* table, const char* key) {
    ASSET_ID id;
    asset_id_from_string(ytext_get_string(table, key, 0), &id);
    return id;
}
//END Reading

//START Changing
YTEXT_SECTION* ytext_section_add(YTEXT* text, const char* name) {
    return section_append(text, ytext_keep(text, name));
}

YTEXT_SECTION* ytext_section_ensure(YTEXT* text, const char* name) {
    YTEXT_SECTION* section = ytext_section(text, name);
    return section ? section : ytext_section_add(text, name);
}

void ytext_section_remove(YTEXT* text, YTEXT_SECTION* section) {
    YTEXT_SECTION* previous = 0;
    for (YTEXT_SECTION* s = text->first_section; s; previous = s, s = s->next) {
        if (s != section) continue;
        if (previous) {
            previous->next = s->next;
        } else {
            text->first_section = s->next;
        }
        if (text->last_section == s) text->last_section = previous;
        return;
    }
}

void ytext_set_b8(YTEXT* text, YTEXT_TABLE* table, const char* key, b8 value) {
    ytext_set(text, table, key, (YTEXT_VALUE){.type = YTEXT_TYPE_BOOL, .boolean = value});
}

void ytext_set_i64(YTEXT* text, YTEXT_TABLE* table, const char* key, i64 value) {
    ytext_set(text, table, key, (YTEXT_VALUE){.type = YTEXT_TYPE_INT, .integer = value});
}

void ytext_set_u64(YTEXT* text, YTEXT_TABLE* table, const char* key, u64 value) {
    ytext_set(text, table, key, (YTEXT_VALUE){.type = YTEXT_TYPE_INT, .is_large = value > INT64_MAX, .integer = (i64)value});
}

void ytext_set_f64(YTEXT* text, YTEXT_TABLE* table, const char* key, f64 value) {
    ytext_set(text, table, key, real_value(value));
}

void ytext_set_f32(YTEXT* text, YTEXT_TABLE* table, const char* key, f32 value) {
    ytext_set(text, table, key, f32_value(value));
}

void ytext_set_f32s(YTEXT* text, YTEXT_TABLE* table, const char* key, const f32* values, u32 count) {
    YTEXT_VALUE* items = ytext_set_array(text, table, key, count);
    for (u32 i = 0; i < count; ++i) items[i] = f32_value(values[i]);
}

void ytext_set_string(YTEXT* text, YTEXT_TABLE* table, const char* key, const char* value) {
    ytext_set(text, table, key, (YTEXT_VALUE){.type = YTEXT_TYPE_STRING, .string = ytext_keep(text, value)});
}

void ytext_set_id(YTEXT* text, YTEXT_TABLE* table, const char* key, ASSET_ID id) {
    char id_text[UUID_TEXT_SIZE];
    asset_id_to_string(id, id_text);
    ytext_set_string(text, table, key, id_text);
}

void ytext_set_reference(YTEXT* text, YTEXT_TABLE* table, const char* key, const char* kind, const char* name) {
    ytext_set(text, table, key, (YTEXT_VALUE){.type = YTEXT_TYPE_REFERENCE, .reference = {ytext_keep(text, kind), ytext_keep(text, name)}});
}

YTEXT_TABLE* ytext_set_table(YTEXT* text, YTEXT_TABLE* table, const char* key) {
    YTEXT_TABLE* inner = arena_allocate(text, sizeof(YTEXT_TABLE));
    ytext_set(text, table, key, (YTEXT_VALUE){.type = YTEXT_TYPE_TABLE, .table = inner});
    return inner;
}

YTEXT_VALUE* ytext_set_array(YTEXT* text, YTEXT_TABLE* table, const char* key, u32 count) {
    YTEXT_VALUE* items = arena_allocate(text, sizeof(YTEXT_VALUE) * count);
    ytext_set(text, table, key, (YTEXT_VALUE){.type = YTEXT_TYPE_ARRAY, .count = count, .items = items});
    return items;
}
//END Changing

//START Assets outside the file
void ytext_set_asset(YTEXT* text, YTEXT_TABLE* table, const char* key, ASSET_ID id, const char* path) {
    if (!path) path = "";
    YTEXT_TABLE* assets = &ytext_section_ensure(text, header_sections[0])->values;
    u64 next = 1;
    for (u32 i = 0; i < assets->count; ++i) {
        const YTEXT_ENTRY* entry = &assets->entries[i];
        const YTEXT_TABLE* known = entry->value.type == YTEXT_TYPE_TABLE ? entry->value.table : 0;
        const ASSET_ID known_id = ytext_get_id(known, "id");
        if (known && asset_id_equal(known_id, id) && (asset_id_is_valid(id) || strcmp(ytext_get_string(known, "path", ""), path) == 0)) {
            ytext_set_reference(text, table, key, "ext", entry->key);
            return;
        }
        const u64 number = strtoull(entry->key, 0, 10);
        if (number >= next && number < UINT32_MAX) next = number + 1;
    }
    char name[24];
    snprintf(name, sizeof(name), "%llu", (unsigned long long)next);
    YTEXT_TABLE* asset = ytext_set_table(text, assets, name);
    if (asset_id_is_valid(id)) ytext_set_id(text, asset, "id", id);
    if (path[0]) ytext_set_string(text, asset, "path", path);
    ytext_set_reference(text, table, key, "ext", name);
}

b8 ytext_value_asset(YTEXT* text, const YTEXT_VALUE* value, YTEXT_ASSET* out_asset) {
    *out_asset = (YTEXT_ASSET){ASSET_ID_NONE, ""};
    if (!value || value->type != YTEXT_TYPE_REFERENCE || strcmp(value->reference.kind, "ext") != 0) return false;
    const YTEXT_SECTION* section = ytext_section(text, header_sections[0]);
    const YTEXT_TABLE* asset = section ? ytext_get_table(&section->values, value->reference.name) : 0;
    if (!asset) return false;
    out_asset->id = ytext_get_id(asset, "id");
    out_asset->path = ytext_get_string(asset, "path", "");
    return true;
}
//END Assets outside the file
