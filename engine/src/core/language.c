#include "language.h"

#include "logger.h"

#define MAX_REPORTED 64
#define MAX_KEY 128  // with the plural form

static struct {
    const LANGUAGE* languages[LANGUAGE_MAX_COUNT];
    u32 count;
    u32 current;
    const LANGUAGE* pushed[LANGUAGE_MAX_PUSHED];
    u32 depth;
    u32 reported[MAX_REPORTED];  // hashes of what was logged
    u32 reported_count;
} state;

static i32 compare(const char* a, const char* b) {
    while (*a && *a == *b) a++, b++;
    return (i32)(u8)*a - (i32)(u8)*b;
}

// True once for each problem, so that a text that is built every frame doesn't fill the log.
static b8 is_new_problem(const char* key, const char* detail) {
    u32 hash = 2166136261u;
    for (const char* c = key; *c; ++c) hash = (hash ^ (u8)*c) * 16777619u;
    hash = (hash ^ 0xFF) * 16777619u;
    for (const char* c = detail; *c; ++c) hash = (hash ^ (u8)*c) * 16777619u;
    for (u32 i = 0; i < state.reported_count; ++i) {
        if (state.reported[i] == hash) return false;
    }
    if (state.reported_count == MAX_REPORTED) return false;
    state.reported[state.reported_count++] = hash;
    if (state.reported_count == MAX_REPORTED) PRINT_WARNING("Language: more problems with texts aren't logged.");
    return true;
}

//START Languages
static u32 language_index(const char* code) {
    u32 i = 0;
    while (i < state.count && (!code || compare(state.languages[i]->code, code))) i++;
    return i;
}

b8 language_add(const LANGUAGE* language) {
    if (!language || !language->code || !language->code[0]) return false;
    const u32 index = language_index(language->code);
    if (index == LANGUAGE_MAX_COUNT) {
        PRINT_ERROR("Language: no room for '%s', there are %u.", language->code, LANGUAGE_MAX_COUNT);
        return false;
    }
    for (u32 i = 0; i < state.depth && i < LANGUAGE_MAX_PUSHED; ++i) {
        if (index < state.count && state.pushed[i] == state.languages[index]) state.pushed[i] = language;
    }
    state.languages[index] = language;
    if (index == state.count) state.count++;
    state.reported_count = 0;
    b8 known;
    plural_form(language->code, 1.0, 0, &known);
    if (!known) PRINT_WARNING("Language: no plural rules for '%s', it only has the form \"other\". Add them in language_plural.c.", language->code);
    return true;
}

void language_remove_all(void) {
    state.count = state.current = state.depth = state.reported_count = 0;
}

u32 language_count(void) { return state.count; }

const LANGUAGE* language_get(u32 index) { return index < state.count ? state.languages[index] : 0; }

b8 language_set(const char* code) {
    const u32 index = language_index(code);
    if (index == state.count) {
        PRINT_WARNING("Language: there is no '%s'.", code ? code : "");
        return false;
    }
    state.current = index;
    return true;
}

const LANGUAGE* language_current(void) {
    static const LANGUAGE none = {.code = "", .name = ""};
    if (state.depth) return state.pushed[(state.depth < LANGUAGE_MAX_PUSHED ? state.depth : LANGUAGE_MAX_PUSHED) - 1];
    return state.count ? state.languages[state.current] : &none;
}

b8 language_push(const char* code) {
    const u32 index = language_index(code);
    const LANGUAGE* language = index < state.count ? state.languages[index] : language_current();
    if (state.depth < LANGUAGE_MAX_PUSHED) state.pushed[state.depth] = language;
    else PRINT_ERROR("Language: more than %u pushed inside each other.", LANGUAGE_MAX_PUSHED);
    state.depth++;
    return index < state.count;
}

void language_pop(void) {
    if (state.depth) state.depth--;
    else PRINT_ERROR("Language: language_pop without a matching language_push.");
}
//END Languages

//START Texts
static const char* entry_find(const LANGUAGE* language, const char* key) {
    u32 first = 0, end = language->entry_count;
    while (first < end) {
        const u32 middle = (first + end) / 2;
        const i32 order = compare(language->entries[middle].key, key);
        if (!order) return language->entries[middle].text;
        if (order < 0) first = middle + 1;
        else end = middle;
    }
    return 0;
}

const char* text_get_or(const char* key, const char* fallback) {
    if (!key) return fallback;
    const LANGUAGE* language = language_current();
    const char* text = entry_find(language, key);
    if (text) return text;
    if (state.count && language != state.languages[0]) text = entry_find(state.languages[0], key);
    if (text && is_new_problem(key, language->code)) PRINT_WARNING("Language: '%s' has no text for '%s'.", language->code, key);
    return text ? text : fallback;
}

const char* text_get(const char* key) {
    if (!key) return "";
    const char* text = text_get_or(key, 0);
    if (text) return text;
    if (is_new_problem(key, "")) PRINT_WARNING("Language: no text for '%s'.", key);
    return key;
}

typedef struct TEXT_WRITER {
    char* buffer;
    u32 capacity;
    u32 length;
    b8 is_full;
} TEXT_WRITER;

// A whole character or nothing, so that a text that is cut stays valid UTF-8.
static void write_character(TEXT_WRITER* w, const char* bytes, u32 count) {
    if (w->is_full || w->length + count >= w->capacity) {
        w->is_full = true;
        return;
    }
    for (u32 i = 0; i < count; ++i) w->buffer[w->length++] = bytes[i];
}

static u32 character_length(const char* c) {
    u32 count = 1;
    while (((u8)c[count] & 0xC0) == 0x80) count++;
    return count;
}

static void write_string(TEXT_WRITER* w, const char* string) {
    while (*string) {
        const u32 count = character_length(string);
        write_character(w, string, count);
        string += count;
    }
}

static void write_digit(TEXT_WRITER* w, const LANGUAGE* language, u32 digit) {
    if (language->digits == DIGITS_ARABIC) write_character(w, (const char[]){(char)0xD9, (char)(0xA0 + digit)}, 2);
    else if (language->digits == DIGITS_PERSIAN) write_character(w, (const char[]){(char)0xDB, (char)(0xB0 + digit)}, 2);
    else write_character(w, (const char[]){(char)('0' + digit)}, 1);
}

static void write_whole(TEXT_WRITER* w, const LANGUAGE* language, u64 value) {
    u8 digits[20];
    u32 count = 0;
    do digits[count++] = (u8)(value % 10);
    while (value /= 10);
    while (count) write_digit(w, language, digits[--count]);
}

// Rounds at the last decimal, like printf but for halves, which go up.
static void write_number(TEXT_WRITER* w, const LANGUAGE* language, f64 value, u32 decimals, b8 trims_zeros) {
    if (value != value || value > 1.0e12 || value < -1.0e12) {
        write_string(w, value != value ? "?" : value > 0.0 ? "∞" : "-∞");
        return;
    }
    u64 power = 1;
    for (u32 d = 0; d < decimals; ++d) power *= 10;
    const b8 is_negative = value < 0.0;
    const u64 shown = (u64)((is_negative ? -value : value) * (f64)power + 0.5);
    u64 rest = shown % power;
    while (trims_zeros && decimals && rest % 10 == 0) rest /= 10, decimals--;
    if (is_negative && shown) write_string(w, "-");
    write_whole(w, language, shown / power);
    if (!decimals) return;
    write_string(w, language->decimal_sign ? language->decimal_sign : language->digits ? "٫" : ".");
    u64 place = 1;
    for (u32 d = 1; d < decimals; ++d) place *= 10;
    for (; place; place /= 10) write_digit(w, language, (u32)(rest / place % 10));
}

// The text of "<key>.<form>", then of "<key>.other".
static const char* plural_find(const LANGUAGE* language, const char* key, f64 count) {
    char name[MAX_KEY];
    u32 length = 0;
    while (key[length] && length < MAX_KEY - 8) name[length] = key[length], length++;
    if (key[length]) return 0;
    name[length++] = '.';
    E_PLURAL form = plural_form(language->code, count, 0, 0);
    while (true) {
        const char* form_name = plural_form_name(form);
        u32 i = 0;
        do name[length + i] = form_name[i];
        while (form_name[i++]);
        const char* text = entry_find(language, name);
        if (text || form == PLURAL_OTHER) return text;
        form = PLURAL_OTHER;
    }
}

const char* text_format(char* buffer, u32 capacity, const char* key, const TEXT_VALUE* values, u32 value_count) {
    if (!buffer || !capacity) return "";
    buffer[0] = 0;
    if (!key) return buffer;
    // Numbers and forms are those of the language the text is in.
    const LANGUAGE* language = language_current();
    const char* text = 0;
    const TEXT_VALUE* count = values;
    while (count && count < values + value_count && count->kind != TEXT_VALUE_COUNT) count++;
    if (count && count < values + value_count) {
        text = plural_find(language, key, (f64)count->count);
        if (!text && !entry_find(language, key) && state.count && language != state.languages[0]) {
            text = plural_find(state.languages[0], key, (f64)count->count);
            if (text && is_new_problem(key, language->code)) PRINT_WARNING("Language: '%s' has no text for '%s'.", language->code, key);
            if (text) language = state.languages[0];
        }
    }
    if (!text) {
        text = text_get(key);
        if (state.count && !entry_find(language, key)) language = state.languages[0];
    }

    TEXT_WRITER w = {buffer, capacity, 0, false};
    while (*text) {
        if ((text[0] == '{' && text[1] == '{') || (text[0] == '}' && text[1] == '}')) {
            write_character(&w, text, 1);
            text += 2;
            continue;
        }
        u32 end = 1;
        while (text[0] == '{' && text[end] && text[end] != '}') end++;
        if (text[0] != '{' || !text[end]) {
            const u32 length = character_length(text);
            write_character(&w, text, length);
            text += length;
            continue;
        }
        u32 name_length = 0;
        while (text[1 + name_length] != '}' && text[1 + name_length] != ':') name_length++;
        const char* options = text + 1 + name_length;
        const b8 has_decimals = options[0] == ':' && options[1] == '.' && options[2] >= '0' && options[2] <= '6' && options[3] == '}';
        const TEXT_VALUE* value = 0;
        for (u32 i = 0; i < value_count && !value; ++i) {
            u32 same = 0;
            while (same < name_length && values[i].name[same] == text[1 + same]) same++;
            if (same == name_length && !values[i].name[same]) value = &values[i];
        }
        if (!value) {
            if (is_new_problem(key, "{")) PRINT_WARNING("Language: '%s' in '%s' has a placeholder without a value: %s", key, language->code, text);
            for (u32 i = 0; i <= end;) {
                const u32 length = character_length(text + i);
                write_character(&w, text + i, length);
                i += length;
            }
        } else if (value->kind == TEXT_VALUE_STRING) {
            write_string(&w, value->string ? value->string : "");
        } else if (value->kind == TEXT_VALUE_COUNT && !has_decimals) {
            if (value->count < 0) write_string(&w, "-");
            write_whole(&w, language, value->count < 0 ? 0 - (u64)value->count : (u64)value->count);
        } else {
            const f64 number = value->kind == TEXT_VALUE_COUNT ? (f64)value->count : value->number;
            write_number(&w, language, number, has_decimals ? (u32)(options[2] - '0') : 3, !has_decimals);
        }
        text += end + 1;
    }
    buffer[w.length] = 0;
    return buffer;
}
//END Texts
