// Texts in several languages: plural rules, placeholders, missing texts and language files. Also run without the engine.
#include "language_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <core/language.h>
#include <stdlib.h>
#include <string.h>

//START Plurals
typedef struct PLURAL_SAMPLES {
    const char* languages;
    E_PLURAL form;
    const char* numbers;  // "3~5" is 3, 4 and 5; "0.1~0.3" is 0.1, 0.2 and 0.3
} PLURAL_SAMPLES;

// CLDR 49's own samples (plurals.xml, Copyright © 1991-2025 Unicode, Inc., Unicode License v3), without its short forms like "1c6".
static const PLURAL_SAMPLES samples[] = {
    {"id ja ko lo ms my th yue zh", PLURAL_OTHER, "0~15 100 1000 10000 100000 1000000 0.0~1.5 10.0 100.0 1000.0 10000.0 100000.0 1000000.0"},
    {"am bn fa gu hi kn vi zu", PLURAL_ONE, "0 1 0.0~1.0 0.00~0.04"},
    {"am bn fa gu hi kn vi zu", PLURAL_OTHER, "2~17 100 1000 10000 100000 1000000 1.1~2.6 10.0 100.0 1000.0 10000.0 100000.0 1000000.0"},
    {"hy", PLURAL_ONE, "0 1 0.0~1.5"},
    {"hy", PLURAL_OTHER, "2~17 100 1000 10000 100000 1000000 2.0~3.5 10.0 100.0 1000.0 10000.0 100000.0 1000000.0"},
    {"de en et fi nl sv sw ur", PLURAL_ONE, "1"},
    {"de en et fi nl sv sw ur", PLURAL_OTHER, "0 2~16 100 1000 10000 100000 1000000 0.0~1.5 10.0 100.0 1000.0 10000.0 100000.0 1000000.0"},
    {"pa", PLURAL_ONE, "0 1 0.0 1.0 0.00 1.00 0.000 1.000 0.0000 1.0000"},
    {"pa", PLURAL_OTHER, "2~17 100 1000 10000 100000 1000000 0.1~0.9 1.1~1.7 10.0 100.0 1000.0 10000.0 100000.0 1000000.0"},
    {"af az bg el eo eu hu ka kk ku ky ml mn mr nb ne nn no ps sq ta te tr ug uz", PLURAL_ONE, "1 1.0 1.00 1.000 1.0000"},
    {"af az bg el eo eu hu ka kk ku ky ml mn mr nb ne nn no ps sq ta te tr ug uz", PLURAL_OTHER, "0 2~16 100 1000 10000 100000 1000000 0.0~0.9 1.1~1.6 10.0 100.0 1000.0 10000.0 100000.0 1000000.0"},
    {"da", PLURAL_ONE, "1 0.1~1.6"},
    {"da", PLURAL_OTHER, "0 2~16 100 1000 10000 100000 1000000 0.0 2.0~3.4 10.0 100.0 1000.0 10000.0 100000.0 1000000.0"},
    {"is", PLURAL_ONE, "1 21 31 41 51 61 71 81 101 1001 0.1 1.0 1.1 2.1 3.1 4.1 5.1 6.1 7.1 10.1 100.1 1000.1"},
    {"is", PLURAL_OTHER, "0 2~16 100 1000 10000 100000 1000000 0.0 0.2~0.9 1.2~1.8 10.0 100.0 1000.0 10000.0 100000.0 1000000.0"},
    {"mk", PLURAL_ONE, "1 21 31 41 51 61 71 81 101 1001 0.1 1.1 2.1 3.1 4.1 5.1 6.1 7.1 10.1 100.1 1000.1"},
    {"mk", PLURAL_OTHER, "0 2~16 100 1000 10000 100000 1000000 0.0 0.2~1.0 1.2~1.7 10.0 100.0 1000.0 10000.0 100000.0 1000000.0"},
    {"fil tl", PLURAL_ONE, "0~3 5 7 8 10~13 15 17 18 20 21 100 1000 10000 100000 1000000 0.0~0.3 0.5 0.7 0.8 1.0~1.3 1.5 1.7 1.8 2.0 2.1 10.0 100.0 1000.0 10000.0 100000.0 1000000.0"},
    {"fil tl", PLURAL_OTHER, "4 6 9 14 16 19 24 26 104 1004 0.4 0.6 0.9 1.4 1.6 1.9 2.4 2.6 10.4 100.4 1000.4"},
    {"lv", PLURAL_ZERO, "0 10~20 30 40 50 60 100 1000 10000 100000 1000000 0.0 10.0 11.0 12.0 13.0 14.0 15.0 16.0 100.0 1000.0 10000.0 100000.0 1000000.0"},
    {"lv", PLURAL_ONE, "1 21 31 41 51 61 71 81 101 1001 0.1 1.0 1.1 2.1 3.1 4.1 5.1 6.1 7.1 10.1 100.1 1000.1"},
    {"lv", PLURAL_OTHER, "2~9 22~29 102 1002 0.2~0.9 1.2~1.9 10.2 100.2 1000.2"},
    {"he", PLURAL_ONE, "1 0.0~0.9 0.00~0.05"},
    {"he", PLURAL_TWO, "2"},
    {"he", PLURAL_OTHER, "0 3~17 100 1000 10000 100000 1000000 1.0~2.5 10.0 100.0 1000.0 10000.0 100000.0 1000000.0"},
    {"ro", PLURAL_ONE, "1"},
    {"ro", PLURAL_FEW, "0 2~16 101 1001 0.0~1.5 10.0 100.0 1000.0 10000.0 100000.0 1000000.0"},
    {"ro", PLURAL_OTHER, "20~35 100 1000 10000 100000 1000000"},
    {"bs hr sr", PLURAL_ONE, "1 21 31 41 51 61 71 81 101 1001 0.1 1.1 2.1 3.1 4.1 5.1 6.1 7.1 10.1 100.1 1000.1"},
    {"bs hr sr", PLURAL_FEW, "2~4 22~24 32~34 42~44 52~54 62 102 1002 0.2~0.4 1.2~1.4 2.2~2.4 3.2~3.4 4.2~4.4 5.2 10.2 100.2 1000.2"},
    {"bs hr sr", PLURAL_OTHER, "0 5~19 100 1000 10000 100000 1000000 0.0 0.5~1.0 1.5~2.0 2.5~2.7 10.0 100.0 1000.0 10000.0 100000.0 1000000.0"},
    {"fr pt", PLURAL_ONE, "0 1 0.0~1.5"},
    {"fr pt", PLURAL_MANY, "1000000"},
    {"fr pt", PLURAL_OTHER, "2~17 100 1000 10000 100000 2.0~3.5 10.0 100.0 1000.0 10000.0 100000.0 1000000.0"},
    {"ca gl it pt-PT", PLURAL_ONE, "1"},
    {"ca gl it pt-PT", PLURAL_MANY, "1000000"},
    {"ca gl it pt-PT", PLURAL_OTHER, "0 2~16 100 1000 10000 100000 0.0~1.5 10.0 100.0 1000.0 10000.0 100000.0 1000000.0"},
    {"es", PLURAL_ONE, "1 1.0 1.00 1.000 1.0000"},
    {"es", PLURAL_MANY, "1000000"},
    {"es", PLURAL_OTHER, "0 2~16 100 1000 10000 100000 0.0~0.9 1.1~1.6 10.0 100.0 1000.0 10000.0 100000.0 1000000.0"},
    {"sl", PLURAL_ONE, "1 101 201 301 401 501 601 701 1001"},
    {"sl", PLURAL_TWO, "2 102 202 302 402 502 602 702 1002"},
    {"sl", PLURAL_FEW, "3 4 103 104 203 204 303 304 403 404 503 504 603 604 703 704 1003 0.0~1.5 10.0 100.0 1000.0 10000.0 100000.0 1000000.0"},
    {"sl", PLURAL_OTHER, "0 5~19 100 1000 10000 100000 1000000"},
    {"cs sk", PLURAL_ONE, "1"},
    {"cs sk", PLURAL_FEW, "2~4"},
    {"cs sk", PLURAL_MANY, "0.0~1.5 10.0 100.0 1000.0 10000.0 100000.0 1000000.0"},
    {"cs sk", PLURAL_OTHER, "0 5~19 100 1000 10000 100000 1000000"},
    {"pl", PLURAL_ONE, "1"},
    {"pl", PLURAL_FEW, "2~4 22~24 32~34 42~44 52~54 62 102 1002"},
    {"pl", PLURAL_MANY, "0 5~19 100 1000 10000 100000 1000000"},
    {"pl", PLURAL_OTHER, "0.0~1.5 10.0 100.0 1000.0 10000.0 100000.0 1000000.0"},
    {"be", PLURAL_ONE, "1 21 31 41 51 61 71 81 101 1001 1.0 21.0 31.0 41.0 51.0 61.0 71.0 81.0 101.0 1001.0"},
    {"be", PLURAL_FEW, "2~4 22~24 32~34 42~44 52~54 62 102 1002 2.0 3.0 4.0 22.0 23.0 24.0 32.0 33.0 102.0 1002.0"},
    {"be", PLURAL_MANY, "0 5~19 100 1000 10000 100000 1000000 0.0 5.0 6.0 7.0 8.0 9.0 10.0 11.0 100.0 1000.0 10000.0 100000.0 1000000.0"},
    {"be", PLURAL_OTHER, "0.1~0.9 1.1~1.7 10.1 100.1 1000.1"},
    {"lt", PLURAL_ONE, "1 21 31 41 51 61 71 81 101 1001 1.0 21.0 31.0 41.0 51.0 61.0 71.0 81.0 101.0 1001.0"},
    {"lt", PLURAL_FEW, "2~9 22~29 102 1002 2.0 3.0 4.0 5.0 6.0 7.0 8.0 9.0 22.0 102.0 1002.0"},
    {"lt", PLURAL_MANY, "0.1~0.9 1.1~1.7 10.1 100.1 1000.1"},
    {"lt", PLURAL_OTHER, "0 10~20 30 40 50 60 100 1000 10000 100000 1000000 0.0 10.0 11.0 12.0 13.0 14.0 15.0 16.0 100.0 1000.0 10000.0 100000.0 1000000.0"},
    {"ru uk", PLURAL_ONE, "1 21 31 41 51 61 71 81 101 1001"},
    {"ru uk", PLURAL_FEW, "2~4 22~24 32~34 42~44 52~54 62 102 1002"},
    {"ru uk", PLURAL_MANY, "0 5~19 100 1000 10000 100000 1000000"},
    {"ru uk", PLURAL_OTHER, "0.0~1.5 10.0 100.0 1000.0 10000.0 100000.0 1000000.0"},
    {"ga", PLURAL_ONE, "1 1.0 1.00 1.000 1.0000"},
    {"ga", PLURAL_TWO, "2 2.0 2.00 2.000 2.0000"},
    {"ga", PLURAL_FEW, "3~6 3.0 4.0 5.0 6.0 3.00 4.00 5.00 6.00 3.000 4.000 5.000 6.000 3.0000 4.0000 5.0000 6.0000"},
    {"ga", PLURAL_MANY, "7~10 7.0 8.0 9.0 10.0 7.00 8.00 9.00 10.00 7.000 8.000 9.000 10.000 7.0000 8.0000 9.0000 10.0000"},
    {"ga", PLURAL_OTHER, "0 11~25 100 1000 10000 100000 1000000 0.0~0.9 1.1~1.6 10.1 100.0 1000.0 10000.0 100000.0 1000000.0"},
    {"ar", PLURAL_ZERO, "0 0.0 0.00 0.000 0.0000"},
    {"ar", PLURAL_ONE, "1 1.0 1.00 1.000 1.0000"},
    {"ar", PLURAL_TWO, "2 2.0 2.00 2.000 2.0000"},
    {"ar", PLURAL_FEW, "3~10 103~110 1003 3.0 4.0 5.0 6.0 7.0 8.0 9.0 10.0 103.0 1003.0"},
    {"ar", PLURAL_MANY, "11~26 111 1011 11.0 12.0 13.0 14.0 15.0 16.0 17.0 18.0 111.0 1011.0"},
    {"ar", PLURAL_OTHER, "100~102 200~202 300~302 400~402 500~502 600 1000 10000 100000 1000000 0.1~0.9 1.1~1.7 10.1 100.0 1000.0 10000.0 100000.0 1000000.0"},
    {"cy", PLURAL_ZERO, "0 0.0 0.00 0.000 0.0000"},
    {"cy", PLURAL_ONE, "1 1.0 1.00 1.000 1.0000"},
    {"cy", PLURAL_TWO, "2 2.0 2.00 2.000 2.0000"},
    {"cy", PLURAL_FEW, "3 3.0 3.00 3.000 3.0000"},
    {"cy", PLURAL_MANY, "6 6.0 6.00 6.000 6.0000"},
    {"cy", PLURAL_OTHER, "4 5 7~20 100 1000 10000 100000 1000000 0.1~0.9 1.1~1.7 10.0 100.0 1000.0 10000.0 100000.0 1000000.0"},
};

static b8 samples_check(const char* language, E_PLURAL form, const char* numbers) {
    for (const char* at = numbers; *at;) {
        char* end;
        f64 number = strtod(at, &end), last;
        u32 decimals = 0;
        const char* dot = memchr(at, '.', (size_t)(end - at));
        if (dot) decimals = (u32)(end - dot - 1);
        last = *end == '~' ? strtod(end + 1, &end) : number;
        f64 step = 1.0;
        for (u32 i = 0; i < decimals; ++i) step *= 0.1;
        for (; number < last + step * 0.5; number += step) {
            const E_PLURAL got = plural_form(language, number, decimals, 0);
            if (got == form) continue;
            PRINT_ERROR("%s: %.*f is \"%s\" instead of \"%s\".", language, decimals, number, plural_form_name(got), plural_form_name(form));
            return false;
        }
        at = end;
        while (*at == ' ') at++;
    }
    return true;
}

static u8 language_plurals_cldr(void) {
    u32 language_total = 0;
    for (u32 i = 0; i < sizeof(samples) / sizeof(samples[0]); ++i) {
        for (const char* c = samples[i].languages; *c;) {
            char language[16] = {0};
            for (u32 n = 0; *c && *c != ' '; ++c) language[n++] = *c;
            while (*c == ' ') c++;
            b8 known;
            plural_form(language, 1.0, 0, &known);
            expect_to_be_true(known);
            expect_to_be_true(samples_check(language, samples[i].form, samples[i].numbers));
            language_total += samples[i].form == PLURAL_OTHER;
        }
    }
    expect_to_be_true(language_total == 81);
    return true;
}

static u8 language_plurals_arabic(void) {
    const E_PLURAL up_to_12[] = {PLURAL_ZERO, PLURAL_ONE, PLURAL_TWO, PLURAL_FEW, PLURAL_FEW, PLURAL_FEW, PLURAL_FEW, PLURAL_FEW, PLURAL_FEW, PLURAL_FEW, PLURAL_FEW, PLURAL_MANY, PLURAL_MANY};
    for (u32 i = 0; i < 13; ++i) expect_to_be_true(plural_form("ar", i, 0, 0) == up_to_12[i]);
    expect_to_be_true(plural_form("ar-EG", 99, 0, 0) == PLURAL_MANY);  // with a region
    expect_to_be_true(plural_form("ar", 100, 0, 0) == PLURAL_OTHER && plural_form("ar", 102, 0, 0) == PLURAL_OTHER);
    expect_to_be_true(plural_form("ar", 103, 0, 0) == PLURAL_FEW && plural_form("ar", -5, 0, 0) == PLURAL_FEW);
    expect_to_be_true(plural_form("ar", 1.5, 1, 0) == PLURAL_OTHER);
    // A region with rules of its own, and languages that aren't there.
    expect_to_be_true(plural_form("pt", 0, 0, 0) == PLURAL_ONE && plural_form("pt-PT", 0, 0, 0) == PLURAL_OTHER);
    b8 known = true;
    expect_to_be_true(plural_form("a", 1, 0, &known) == PLURAL_OTHER && !known);
    expect_to_be_true(plural_form("", 1, 0, &known) == PLURAL_OTHER && !known);
    expect_to_be_true(plural_form(0, 1, 0, &known) == PLURAL_OTHER && !known);
    return true;
}
//END Plurals

//START Texts
static const char english_file[] =
    "\xEF\xBB\xBF# A comment\r\nlanguage = en\r\nname = English\r\n\r\n"
    "a.plain = Plain\n  a.spaces   =   some text \t\n"
    "a.only = Only in English {x}\n"
    "a.hello = {name} pressed {count} times\n"
    "a.files.one = {count} file\na.files.other = {count} files\n"
    "a.escape = one\\ntwo \\\\ {{x}} = \\s\n"
    "a.number = {x} {x:.2} {x:.0}";
static const char arabic_file[] =
    "language = ar\nname = العربية\ndirection = rtl\ndigits = arabic\n"
    "a.plain = بسيط\na.hello = {count} يا {name}\n"
    "a.files.zero = لا ملفات\na.files.one = ملف\na.files.two = ملفان\na.files.few = {count} ملفات\na.files.many = {count} ملفًا\na.files.other = {count} ملف\n"
    "a.number = {x} {x:.2} {x:.0}\n";

static u64 english_memory[256], arabic_memory[256];
static LANGUAGE english, arabic;

static b8 languages_begin(void) {
    language_remove_all();
    return language_parse_size(english_file, sizeof(english_file) - 1) <= sizeof(english_memory) &&
           language_parse_size(arabic_file, sizeof(arabic_file) - 1) <= sizeof(arabic_memory) &&
           language_parse(english_file, sizeof(english_file) - 1, english_memory, &english) &&
           language_parse(arabic_file, sizeof(arabic_file) - 1, arabic_memory, &arabic) && language_add(&english) && language_add(&arabic);
}

static b8 is(const char* text, const char* expected) {
    if (!strcmp(text, expected)) return true;
    PRINT_ERROR("Got '%s' instead of '%s'.", text, expected);
    return false;
}

static u8 language_texts(void) {
    expect_to_be_true(languages_begin());
    expect_to_be_true(language_count() == 2 && language_get(1) == &arabic && !language_get(2));
    expect_to_be_true(!strcmp(english.code, "en") && !english.is_rtl && arabic.is_rtl && arabic.digits == DIGITS_ARABIC);
    expect_to_be_true(is(arabic.name, "العربية"));
    expect_to_be_true(language_current() == &english);
    expect_to_be_true(is(text_get("a.plain"), "Plain") && is(text_get("a.spaces"), "some text"));
    expect_to_be_true(is(text_get("a.escape"), "one\ntwo \\ {{x}} =  "));
    expect_to_be_true(language_set("ar") && language_current() == &arabic);
    expect_to_be_true(is(text_get("a.plain"), "بسيط"));
    expect_to_be_false(language_set("xx"));
    expect_to_be_false(language_set(0));
    expect_to_be_true(language_current() == &arabic);

    // A part in another language.
    expect_to_be_true(language_push("en") && is(text_get("a.plain"), "Plain"));
    expect_to_be_false(language_push("xx"));  // stays as it is
    expect_to_be_true(is(text_get("a.plain"), "Plain"));
    language_pop();
    language_pop();
    expect_to_be_true(is(text_get("a.plain"), "بسيط"));

    // The same language again replaces it.
    LANGUAGE other = {.code = "ar", .name = "other", .entries = (const TEXT_ENTRY[]){{"a.plain", "new"}}, .entry_count = 1};
    expect_to_be_true(language_add(&other) && language_count() == 2 && is(text_get("a.plain"), "new"));
    language_remove_all();
    expect_to_be_true(is(text_get("a.plain"), "a.plain") && !language_current()->entry_count);
    return true;
}

static u8 language_missing(void) {
    expect_to_be_true(languages_begin() && language_set("ar"));
    char text[64];
    for (u32 i = 0; i < 3; ++i) {  // logged only once
        expect_to_be_true(is(text_get("a.only"), "Only in English {x}"));
        expect_to_be_true(is(text_get("a.nowhere"), "a.nowhere"));
        // An English text has English digits.
        expect_to_be_true(is(TEXT_FORMAT(text, "a.only", TEXT_NUMBER("x", 5)), "Only in English 5"));
        expect_to_be_true(is(TEXT_FORMAT(text, "a.nowhere", TEXT_COUNT("x", 5)), "a.nowhere"));
        expect_to_be_true(is(TEXT_FORMAT(text, "a.plain", TEXT_COUNT("x", 5)), "بسيط"));  // no forms
    }
    expect_to_be_true(is(text_get_or("a.nowhere", "mine"), "mine") && is(text_get_or("a.plain", "mine"), "بسيط"));
    expect_to_be_true(is(text_get(0), ""));

    // A form that is missing: "other". A plural that is missing: the English forms, for the English rules.
    LANGUAGE some = {.code = "ar", .entries = (const TEXT_ENTRY[]){{"b.x.other", "other {n}"}}, .entry_count = 1};
    expect_to_be_true(language_add(&some));
    expect_to_be_true(is(TEXT_FORMAT(text, "b.x", TEXT_COUNT("n", 2)), "other 2"));
    expect_to_be_true(is(TEXT_FORMAT(text, "a.files", TEXT_COUNT("count", 1)), "1 file") && is(TEXT_FORMAT(text, "a.files", TEXT_COUNT("count", 2)), "2 files"));
    language_remove_all();
    return true;
}

static u8 language_placeholders(void) {
    expect_to_be_true(languages_begin());
    char text[64];
    expect_to_be_true(is(TEXT_FORMAT(text, "a.hello", TEXT_STRING("name", "Omar"), TEXT_COUNT("count", 3)), "Omar pressed 3 times"));
    expect_to_be_true(is(TEXT_FORMAT(text, "a.hello", TEXT_COUNT("count", -12), TEXT_STRING("name", "{count}")), "{count} pressed -12 times"));  // not filled in twice
    expect_to_be_true(is(TEXT_FORMAT(text, "a.hello", TEXT_COUNT("count", 3)), "{name} pressed 3 times"));
    expect_to_be_true(is(TEXT_FORMAT(text, "a.escape", TEXT_NUMBER("x", 3)), "one\ntwo \\ {x} =  "));
    expect_to_be_true(is(TEXT_FORMAT(text, "a.number", TEXT_NUMBER("x", 0.75)), "0.75 0.75 1"));
    expect_to_be_true(is(TEXT_FORMAT(text, "a.number", TEXT_NUMBER("x", -1234.5)), "-1234.5 -1234.50 -1235"));
    expect_to_be_true(is(TEXT_FORMAT(text, "a.number", TEXT_NUMBER("x", -0.001)), "-0.001 0.00 0"));
    expect_to_be_true(is(TEXT_FORMAT(text, "a.number", TEXT_NUMBER("x", 1.0e300)), "∞ ∞ ∞"));
    expect_to_be_true(is(TEXT_FORMAT(text, "a.files", TEXT_COUNT("count", 1)), "1 file") && is(TEXT_FORMAT(text, "a.files", TEXT_COUNT("count", 0)), "0 files"));

    // Another order, digits, decimal sign and all forms.
    expect_to_be_true(language_set("ar"));
    expect_to_be_true(is(TEXT_FORMAT(text, "a.hello", TEXT_STRING("name", "Omar"), TEXT_COUNT("count", 120)), "١٢٠ يا Omar"));
    expect_to_be_true(is(TEXT_FORMAT(text, "a.number", TEXT_NUMBER("x", 0.75)), "٠٫٧٥ ٠٫٧٥ ١"));
    const struct { i64 count; const char* text; } forms[] = {{0, "لا ملفات"}, {1, "ملف"}, {2, "ملفان"}, {3, "٣ ملفات"}, {11, "١١ ملفًا"}, {100, "١٠٠ ملف"}, {103, "١٠٣ ملفات"}};
    for (u32 i = 0; i < sizeof(forms) / sizeof(forms[0]); ++i) expect_to_be_true(is(TEXT_FORMAT(text, "a.files", TEXT_COUNT("count", forms[i].count)), forms[i].text));

    // Cut between two characters, at every length.
    char all[64];
    TEXT_FORMAT(all, "a.hello", TEXT_STRING("name", "عمر"), TEXT_COUNT("count", 12));
    for (u32 capacity = 1; capacity <= sizeof(text); ++capacity) {
        memset(text, 'x', sizeof(text));
        text_format(text, capacity, "a.hello", (TEXT_VALUE[]){TEXT_STRING("name", "عمر"), TEXT_COUNT("count", 12)}, 2);
        const size_t length = strlen(text);
        expect_to_be_true(length < capacity && !memcmp(text, all, length) && ((u8)all[length] & 0xC0) != 0x80);
        expect_to_be_true(length + 2 >= capacity || length == strlen(all));
        for (u32 i = capacity; i < sizeof(text); ++i) expect_to_be_true(text[i] == 'x');
    }
    language_remove_all();
    return true;
}
//END Texts

//START Files
static u32 problem_count;
static char last_problem[256];
static void problem_note(void* user, const char* problem) {
    (void)user;
    problem_count++;
    strncpy(last_problem, problem, sizeof(last_problem) - 1);
}

static b8 parses(const char* text) {
    static u64 memory[256];
    LANGUAGE language;
    return language_parse_size(text, strlen(text)) <= sizeof(memory) && language_parse(text, strlen(text), memory, &language);
}

static u8 language_files_wrong(void) {
    expect_to_be_true(parses("language = en\na.b = c"));
    const char* const wrong[] = {"", "a.b = c", "language = en\na.b", "language = en\na.b =", "language = en\na b.c = d", "language = en\nab = c", "language = en\na.b = \\x",
                                 "language = en\na.b = \\", "language = en\ndirection = up", "language = en\ndigits = roman", "language = en\na.b = c\na.c = d\na.b = e", "language = en\n= x"};
    for (u32 i = 0; i < sizeof(wrong) / sizeof(wrong[0]); ++i) expect_to_be_false(parses(wrong[i]));
    return true;
}

// Whether checking a German file with this line against the English one finds this problem, and only this one.
static b8 finds(const char* code, const char* lines, const char* expected) {
    static u64 first_memory[256], memory[256];
    static const char first_file[] = "language = en\na.b = {x} and {y}\na.n.one = {count} of {y}\na.n.other = {count} of {y}\n";
    char file[512] = "language = ";
    strcat(strcat(strcat(file, code), "\n"), lines);
    LANGUAGE first, language;
    if (!language_parse(first_file, strlen(first_file), first_memory, &first) || !language_parse(file, strlen(file), memory, &language)) return false;
    problem_count = 0;
    last_problem[0] = 0;
    const u32 count = language_check(&language, &first, problem_note, 0);
    if (count == problem_count && (expected ? count == 1 && strstr(last_problem, expected) : !count)) return true;
    PRINT_ERROR("%u problems, the last: %s", count, last_problem);
    return false;
}

static u8 language_files_checked(void) {
#define GOOD_PLURAL "a.n.one = one of {y}\na.n.other = {count} of {y}\n"
    expect_to_be_true(finds("de", "a.b = {y}, {x}\n" GOOD_PLURAL, 0));
    expect_to_be_true(finds("de", GOOD_PLURAL, "'a.b' is missing"));
    expect_to_be_true(finds("de", "a.b = {y}\n" GOOD_PLURAL, "lacks the placeholder x"));
    expect_to_be_true(finds("de", "a.b = {y} {x} {z}\n" GOOD_PLURAL, "unknown placeholder: z"));
    expect_to_be_true(finds("de", "a.b = {y} {x} {\n" GOOD_PLURAL, "brace"));
    expect_to_be_true(finds("de", "a.b = {y} {x} {x:3}\n" GOOD_PLURAL, "brace"));
    expect_to_be_true(finds("de", "a.b = {y} {x:.1} {{z}}\n" GOOD_PLURAL, 0));
    expect_to_be_true(finds("de", "a.b = {y} {x}\na.c = d\n" GOOD_PLURAL, "isn't in the first"));
    expect_to_be_true(finds("de", "a.b = {y} {x}\na.n.few = {y}\n" GOOD_PLURAL, "doesn't have that form"));
    expect_to_be_true(finds("de", "a.b = {y} {x}\na.n.one = one\na.n.other = {count} of {y}\n", "lacks the placeholder"));
    expect_to_be_true(finds("de", "a.b = {y} {x}\na.n.other = {count} of {y}\n", "lacks the form one"));
    expect_to_be_true(finds("ja", "a.b = {y} {x}\na.n.other = {count} of {y}\n", 0));
    expect_to_be_true(finds("es", "a.b = {y} {x}\n" GOOD_PLURAL, 0));  // "many" is only for millions
    expect_to_be_true(finds("ar", "a.b = {y} {x}\na.n.zero = {y}\na.n.two = {y}\na.n.few = {count} {y}\n" GOOD_PLURAL, "lacks the form many"));
#undef GOOD_PLURAL
    return true;
}
//END Files

void language_register_tests(void) {
    test_manager_register_test(language_plurals_cldr, "Plural forms are those of CLDR's samples in 81 languages.");
    test_manager_register_test(language_plurals_arabic, "Arabic has six plural forms, regions and unknown languages work.");
    test_manager_register_test(language_texts, "Texts change with the language, also for a part.");
    test_manager_register_test(language_missing, "A missing text is English, then its key.");
    test_manager_register_test(language_placeholders, "Placeholders are filled in by name, with plurals and digits.");
    test_manager_register_test(language_files_wrong, "Mistakes in a language file are found.");
    test_manager_register_test(language_files_checked, "A language is compared with the first one.");
}
