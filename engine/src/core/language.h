#pragma once
// Texts in several languages, changed while running (UISystem.md, section 13). No memory of its own, no files, and
// nothing else of the engine but the log, so it is in the UI's library for small devices too.
//
//     language_file_load("en");  // assets/languages/en.lang. The first one is used where another lacks a text
//     language_file_load("ar");
//     language_set("ar");
//     ui_direction_set(language_current()->is_rtl ? UI_DIRECTION_RTL : UI_DIRECTION_LTR);
//
//     ui_label(text_get("settings.volume"));
//     if (ui_button_key(TEXT_KEY("settings.apply"))) ...  // the key is the button's ID, so it stays the same one
//
//     char text[128];
//     ui_label(TEXT_FORMAT(text, "settings.applied", TEXT_COUNT("count", count)));
//
// Everything here is for the main thread. `zig build language` checks the files and writes them as C files.

#include "defines.h"

//START Languages
typedef struct TEXT_ENTRY {
    const char* key;   // a plural's forms are keys of their own: "settings.applied.few"
    const char* text;  // UTF-8
} TEXT_ENTRY;

typedef enum E_DIGITS {
    DIGITS_LATIN = 0,  // 0123
    DIGITS_ARABIC,     // ٠١٢٣
    DIGITS_PERSIAN     // ۰۱۲۳
} E_DIGITS;

typedef struct LANGUAGE {
    const char* code;  // "ar", or with a region: "pt-BR"
    const char* name;  // in the language itself
    const char* decimal_sign;  // 0: "." or, with other digits, "٫"
    b8 is_rtl;
    E_DIGITS digits;  // of filled in numbers
    u32 entry_count;
    const TEXT_ENTRY* entries;  // sorted by key
} LANGUAGE;

#define LANGUAGE_MAX_COUNT 32
#define LANGUAGE_MAX_PUSHED 8

// Keeps the pointer: language, its entries and texts have to stay until language_remove_all. One with the same code
// is replaced. The first one added is used where the current one lacks a text. False if there are too many.
YAPI b8 language_add(const LANGUAGE* language);
YAPI void language_remove_all(void);
YAPI u32 language_count(void);
YAPI const LANGUAGE* language_get(u32 index);  // in the order they were added, or 0
// 0 or a code that wasn't added: false, and nothing changes.
YAPI b8 language_set(const char* code);
// The pushed one, or the one set last, or the first. Never 0: without languages it is an empty one.
YAPI const LANGUAGE* language_current(void);
// A part of the screen in another language, until the pop. Always pop, also when it returns false.
YAPI b8 language_push(const char* code);
YAPI void language_pop(void);
//END Languages

//START Texts
// The text in the current language, or in the first one, or the key itself. What is missing is logged once.
// It stays valid until the language is removed.
YAPI const char* text_get(const char* key);
// The same with a text of your own for when no language has it, which isn't logged.
YAPI const char* text_get_or(const char* key, const char* fallback);
// For functions that take a key and a text, such as ui_button_key.
#define TEXT_KEY(key) (key), text_get(key)
// Marks a key in a list, so that `zig build language` finds it.
#define TEXT_ID(key) key

typedef enum E_TEXT_VALUE {
    TEXT_VALUE_COUNT = 0,  // a number that chooses the plural form
    TEXT_VALUE_NUMBER,
    TEXT_VALUE_STRING
} E_TEXT_VALUE;
typedef struct TEXT_VALUE {
    const char* name;  // of its placeholder, without the braces
    E_TEXT_VALUE kind;
    i64 count;
    f64 number;
    const char* string;
} TEXT_VALUE;
#define TEXT_COUNT(name_, value_) {.name = (name_), .kind = TEXT_VALUE_COUNT, .count = (i64)(value_)}
#define TEXT_NUMBER(name_, value_) {.name = (name_), .kind = TEXT_VALUE_NUMBER, .number = (f64)(value_)}
#define TEXT_STRING(name_, value_) {.name = (name_), .kind = TEXT_VALUE_STRING, .string = (value_)}

// Writes the text with its placeholders filled in, at most capacity bytes with the zero, cut between two characters.
// "{name}" is a value of that name, "{volume:.2}" a number with two decimals, "{{" a brace. A number without decimals
// given has up to 3. With a TEXT_COUNT (the first one, if there are several) the form is chosen: "<key>.few", or
// "<key>.other" without it, or the key itself. A placeholder without a value stays as it is, and is logged once.
// Returns buffer.
YAPI const char* text_format(char* buffer, u32 capacity, const char* key, const TEXT_VALUE* values, u32 value_count);
// The same for an array: TEXT_FORMAT(text, "general.hello", TEXT_STRING("name", name), TEXT_COUNT("count", count))
#define TEXT_FORMAT(array, key, ...) \
    text_format((array), sizeof(array), (key), (const TEXT_VALUE[]){__VA_ARGS__}, sizeof((const TEXT_VALUE[]){__VA_ARGS__}) / sizeof(TEXT_VALUE))
//END Texts

//START Plurals
typedef enum E_PLURAL { PLURAL_ZERO = 0, PLURAL_ONE, PLURAL_TWO, PLURAL_FEW, PLURAL_MANY, PLURAL_OTHER, PLURAL_FORM_COUNT } E_PLURAL;
// "zero", "one", "two", "few", "many", "other"
YAPI const char* plural_form_name(E_PLURAL form);
// The form for a number shown with this many decimals (at most 6), by CLDR's rules: "1" and "1.0" can differ. A
// language without rules here always has PLURAL_OTHER. out_known may be 0.
YAPI E_PLURAL plural_form(const char* language_code, f64 number, u32 decimals, b8* out_known);
//END Plurals

//START Language files
// Reads the text of a language file into memory, which has to have language_parse_size bytes, be aligned to 8 and stay
// as long as the language. False, with the line in the log, if something in it is wrong.
//
//     # A comment
//     language = ar
//     name = العربية
//     direction = rtl    (or ltr, the default)
//     digits = latin     (the default, or arabic, or persian)
//     decimal = ,        (only if it isn't the usual one of the digits)
//
//     settings.hello = مرحبًا يا {name}!
//     settings.applied.one = ...
//
// Spaces around keys and texts don't count. "\n" is a new line, "\\" a backslash, "\s" a space at an end.
YAPI u64 language_parse_size(const char* text, u64 length);
YAPI b8 language_parse(const char* text, u64 length, void* memory, LANGUAGE* out_language);
// Loads and adds assets/languages/<code>.lang. Loading it again reads the file again. Not in the UI's library.
YAPI b8 language_file_load(const char* code);
YAPI void language_files_unload(void);  // removes all languages

// Compares a language with the first one: missing and unknown keys, missing and unknown placeholders, and plurals
// without a form that whole numbers need. Each problem goes to report. Returns how many there are.
YAPI u32 language_check(const LANGUAGE* language, const LANGUAGE* first, void (*report)(void* user, const char* problem), void* user);
//END Language files
