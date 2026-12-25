#include "language.h"

#include "logger.h"

static u32 length_of(const char* s) {
    u32 length = 0;
    while (s[length]) length++;
    return length;
}

static i32 compare(const char* a, const char* b) {
    while (*a && *a == *b) a++, b++;
    return (i32)(u8)*a - (i32)(u8)*b;
}

//START Reading
static u32 lines_count(const char* text, u64 length) {
    u32 count = 1;
    for (u64 i = 0; i < length; ++i) count += text[i] == '\n';
    return count;
}

u64 language_parse_size(const char* text, u64 length) {
    if (!text) return 0;
    return lines_count(text, length) * sizeof(TEXT_ENTRY) + length + 1;
}

static b8 is_space(char c) { return c == ' ' || c == '\t' || c == '\r'; }

static b8 is_key(const char* key) {
    if (!key[0]) return false;
    for (; *key; ++key) {
        if (!((*key >= 'a' && *key <= 'z') || (*key >= 'A' && *key <= 'Z') || (*key >= '0' && *key <= '9') || *key == '_' || *key == '-' || *key == '.')) return false;
    }
    return true;
}

// In place: the result is never longer.
static b8 unescape(char* text) {
    char* to = text;
    for (; *text; ++text) {
        if (*text != '\\') {
            *to++ = *text;
            continue;
        }
        text++;
        if (*text == 'n') *to++ = '\n';
        else if (*text == 's') *to++ = ' ';
        else if (*text == '\\') *to++ = '\\';
        else return false;
    }
    *to = 0;
    return true;
}

static b8 has_dot(const char* key) {
    while (*key && *key != '.') key++;
    return *key == '.';
}

// A line about the language itself. Returns what is wrong, or 0.
static const char* header_set(LANGUAGE* language, const char* key, const char* value) {
    if (!compare(key, "language")) language->code = value;
    else if (!compare(key, "name")) language->name = value;
    else if (!compare(key, "decimal")) language->decimal_sign = value;
    else if (!compare(key, "direction")) {
        language->is_rtl = !compare(value, "rtl");
        if (!language->is_rtl && compare(value, "ltr")) return "the direction is ltr or rtl";
    } else if (!compare(key, "digits")) {
        if (!compare(value, "arabic")) language->digits = DIGITS_ARABIC;
        else if (!compare(value, "persian")) language->digits = DIGITS_PERSIAN;
        else if (compare(value, "latin")) return "digits are latin, arabic or persian";
    } else {
        return "this isn't about the language, and the key of a text needs a dot in it";
    }
    return 0;
}

static void entries_sort(TEXT_ENTRY* entries, u32 count) {  // shell sort
    u32 gap = 1;
    while (gap < count / 3) gap = gap * 3 + 1;
    for (; gap; gap /= 3) {
        for (u32 i = gap; i < count; ++i) {
            const TEXT_ENTRY entry = entries[i];
            u32 at = i;
            for (; at >= gap && compare(entries[at - gap].key, entry.key) > 0; at -= gap) entries[at] = entries[at - gap];
            entries[at] = entry;
        }
    }
}

b8 language_parse(const char* text, u64 length, void* memory, LANGUAGE* out_language) {
    if (!text || !memory || !out_language) return false;
    TEXT_ENTRY* entries = memory;
    char* copy = (char*)(entries + lines_count(text, length));
    for (u64 i = 0; i < length; ++i) copy[i] = text[i];
    copy[length] = 0;
    LANGUAGE language = {.entries = entries};
    char* at = copy;
    if (length >= 3 && (u8)at[0] == 0xEF && (u8)at[1] == 0xBB && (u8)at[2] == 0xBF) at += 3;  // written by some editors
    char* const end = copy + length;
    for (u32 line = 1; at < end; ++line) {
        char* next = at;
        while (next < end && *next != '\n') next++;
        char* last = next;
        while (last > at && is_space(last[-1])) last--;
        while (at < last && is_space(*at)) at++;
        *last = 0;
        const char* problem = 0;
        if (at < last && *at != '#') {
            char* sign = at;
            while (*sign && *sign != '=') sign++;
            char* value = sign + 1;
            char* key_end = sign;
            while (key_end > at && is_space(key_end[-1])) key_end--;
            if (!*sign) {
                problem = "there is no '='";
            } else {
                *key_end = 0;
                while (is_space(*value)) value++;
                if (!is_key(at)) problem = "a key has only letters, digits, '_', '-' and '.'";
                else if (!*value) problem = "there is no text after the '='";
                else if (!unescape(value)) problem = "only \\n, \\s and \\\\ can follow a backslash";
                else if (!has_dot(at)) problem = header_set(&language, at, value);
                else entries[language.entry_count++] = (TEXT_ENTRY){at, value};
            }
        }
        if (problem) {
            PRINT_ERROR("Language '%s', line %u: %s.", language.code ? language.code : "", line, problem);
            return false;
        }
        at = next + 1;
    }
    if (!language.code) {
        PRINT_ERROR("Language: the file has no line like \"language = en\".");
        return false;
    }
    if (!language.name) language.name = language.code;
    entries_sort(entries, language.entry_count);
    for (u32 i = 1; i < language.entry_count; ++i) {
        if (compare(entries[i - 1].key, entries[i].key)) continue;
        PRINT_ERROR("Language '%s': '%s' is there twice.", language.code, entries[i].key);
        return false;
    }
    *out_language = language;
    return true;
}
//END Reading

//START Checking
typedef struct CHECK {
    const LANGUAGE* language;
    void (*report)(void* user, const char* problem);
    void* user;
    u32 count;
} CHECK;

typedef struct NAME {
    const char* text;
    u32 length;
} NAME;

static void append(char* to, u32 capacity, const char* text, u32 length) {
    u32 at = length_of(to);
    for (u32 i = 0; i < length && at + 1 < capacity; ++i) to[at++] = text[i];
    to[at] = 0;
}

// "ar: 'settings.hello' <what> <name>"
static void problem(CHECK* check, const char* key, const char* what, NAME name) {
    char line[256] = {0};
    append(line, sizeof(line), check->language->code, length_of(check->language->code));
    append(line, sizeof(line), ": '", 3);
    append(line, sizeof(line), key, length_of(key));
    append(line, sizeof(line), "' ", 2);
    append(line, sizeof(line), what, length_of(what));
    append(line, sizeof(line), name.text ? name.text : "", name.length);
    check->count++;
    if (check->report) check->report(check->user, line);
}

static const char* find(const LANGUAGE* language, const char* key, u32 length, const char* form) {
    for (u32 i = 0; i < language->entry_count; ++i) {
        const char* other = language->entries[i].key;
        u32 same = 0;
        while (same < length && other[same] == key[same]) same++;
        if (same < length) continue;
        if (form ? other[same] == '.' && !compare(other + same + 1, form) : !other[same]) return language->entries[i].text;
    }
    return 0;
}

// If it is a form of a plural: the length of the key without it. A key is a plural if it has the form "other".
static b8 is_plural(const LANGUAGE* language, const char* key, u32* out_length, E_PLURAL* out_form) {
    u32 dot = length_of(key);
    while (dot && key[dot] != '.') dot--;
    for (u32 form = 0; form < PLURAL_FORM_COUNT; ++form) {
        if (compare(key + dot + 1, plural_form_name((E_PLURAL)form))) continue;
        *out_length = dot;
        *out_form = (E_PLURAL)form;
        return find(language, key, dot, "other") != 0;
    }
    return false;
}

// The next placeholder from *at on. False at the end. A broken one has no name.
static b8 placeholder_next(const char** at, NAME* out_name) {
    const char* c = *at;
    for (; *c; ++c) {
        if ((c[0] == '{' && c[1] == '{') || (c[0] == '}' && c[1] == '}')) {
            c++;
            continue;
        }
        if (*c == '{' || *c == '}') break;
    }
    if (!*c) return false;
    *out_name = (NAME){0};
    *at = c + 1;
    if (*c == '}') return true;
    u32 length = 0;
    while (c[1 + length] && c[1 + length] != '}' && c[1 + length] != ':' && c[1 + length] != '{') length++;
    const char* rest = c + 1 + length;
    if (rest[0] == ':' && rest[1] == '.' && rest[2] >= '0' && rest[2] <= '6') rest += 3;
    if (!length || *rest != '}') {
        while (*rest && *rest != '{' && *rest != '}') rest++;
        *at = *rest == '}' ? rest + 1 : rest;  // reported once, not again for its end
        return true;
    }
    *out_name = (NAME){c + 1, length};
    *at = rest + 1;
    return true;
}

static b8 has_placeholder(const char* text, NAME name) {
    NAME other;
    while (placeholder_next(&text, &other)) {
        u32 same = 0;
        while (same < name.length && same < other.length && name.text[same] == other.text[same]) same++;
        if (same == name.length && same == other.length) return true;
    }
    return false;
}

// A form of a plural may leave one out: "one time" instead of "1 time".
static void placeholders_check(CHECK* check, const char* key, const char* text, const char* first, u32 may_miss) {
    NAME name;
    for (const char* at = text; placeholder_next(&at, &name);) {
        if (!name.length) problem(check, key, "has a brace that is no placeholder. Write {{ or }} to show one", (NAME){0});
        else if (!has_placeholder(first, name)) problem(check, key, "has an unknown placeholder: ", name);
    }
    for (const char* at = first; placeholder_next(&at, &name);) {
        if (!name.length || has_placeholder(text, name)) continue;
        if (may_miss) may_miss--;
        else problem(check, key, "lacks the placeholder ", name);
    }
}

u32 language_check(const LANGUAGE* language, const LANGUAGE* first, void (*report)(void* user, const char* problem), void* user) {
    if (!language || !first) return 0;
    CHECK check = {language, report, user, 0};
    // The forms the language has, and those that whole numbers up to 200 need. "many" in Spanish is only for millions.
    b8 exists[PLURAL_FORM_COUNT] = {0}, needed[PLURAL_FORM_COUNT] = {0};
    for (u32 n = 0; n <= 200; ++n) {
        exists[plural_form(language->code, (f64)n, 0, 0)] = needed[plural_form(language->code, (f64)n, 0, 0)] = true;
        exists[plural_form(language->code, (f64)n * 0.1, 1, 0)] = true;
    }
    exists[plural_form(language->code, 1000000.0, 0, 0)] = exists[PLURAL_OTHER] = needed[PLURAL_OTHER] = true;

    for (u32 i = 0; i < first->entry_count; ++i) {
        const TEXT_ENTRY* entry = &first->entries[i];
        u32 length;
        E_PLURAL form;
        if (!is_plural(first, entry->key, &length, &form)) {
            if (!find(language, entry->key, length_of(entry->key), 0)) problem(&check, entry->key, "is missing", (NAME){0});
            continue;
        }
        if (form != PLURAL_OTHER) continue;  // once per plural
        for (u32 f = 0; f < PLURAL_FORM_COUNT; ++f) {
            const char* name = plural_form_name((E_PLURAL)f);
            if (needed[f] && !find(language, entry->key, length, name)) problem(&check, entry->key, "is a plural and lacks the form ", (NAME){name, length_of(name)});
        }
    }
    for (u32 i = 0; i < language->entry_count; ++i) {
        const TEXT_ENTRY* entry = &language->entries[i];
        u32 length;
        E_PLURAL form;
        const b8 plural = is_plural(language, entry->key, &length, &form);
        const char* original = plural ? find(first, entry->key, length, "other") : find(first, entry->key, length_of(entry->key), 0);
        if (!original) {
            problem(&check, entry->key, "isn't in the first language", (NAME){0});
            continue;
        }
        if (plural && !exists[form]) problem(&check, entry->key, "is never used, this language doesn't have that form", (NAME){0});
        placeholders_check(&check, entry->key, entry->text, original, plural && form != PLURAL_OTHER);
    }
    return check.count;
}
//END Checking
