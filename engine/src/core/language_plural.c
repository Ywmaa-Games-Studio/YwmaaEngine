// Plural rules by hand from CLDR 49's plurals.xml, for whole numbers and decimals.
// https://www.unicode.org/cldr/charts/latest/supplemental/language_plural_rules.html
#include "language.h"

typedef enum E_RULE {
    RULE_NONE,        // no plurals
    RULE_ONE,         // n = 1
    RULE_ONE_WHOLE,   // "1", but not "1.0"
    RULE_BELOW_ONE,   // i = 0 or n = 1
    RULE_BELOW_TWO,   // i = 0, 1
    RULE_ZERO_ONE,    // n = 0, 1
    RULE_DANISH,
    RULE_ICELANDIC,
    RULE_MACEDONIAN,
    RULE_FILIPINO,
    RULE_FRENCH,
    RULE_ITALIAN,
    RULE_SPANISH,
    RULE_HEBREW,
    RULE_ARABIC,
    RULE_ROMANIAN,
    RULE_SERBIAN,
    RULE_RUSSIAN,
    RULE_BELARUSIAN,
    RULE_POLISH,
    RULE_CZECH,
    RULE_SLOVENIAN,
    RULE_LITHUANIAN,
    RULE_LATVIAN,
    RULE_IRISH,
    RULE_WELSH
} E_RULE;

typedef struct RULE_LANGUAGES {
    E_RULE rule;
    const char* codes;  // each with a space after it
} RULE_LANGUAGES;

static const RULE_LANGUAGES rule_languages[] = {
    {RULE_NONE, "id ja ko lo ms my th yue zh "},
    {RULE_ONE, "af az bg el eo eu hu ka kk ku ky ml mn mr nb ne nn no ps sq ta te tr ug uz "},
    {RULE_ONE_WHOLE, "de en et fi nl sv sw ur "},
    {RULE_BELOW_ONE, "am bn fa gu hi kn vi zu "},
    {RULE_BELOW_TWO, "hy "},
    {RULE_ZERO_ONE, "pa "},
    {RULE_DANISH, "da "},
    {RULE_ICELANDIC, "is "},
    {RULE_MACEDONIAN, "mk "},
    {RULE_FILIPINO, "fil tl "},
    {RULE_FRENCH, "fr pt "},
    {RULE_ITALIAN, "ca gl it pt-PT "},
    {RULE_SPANISH, "es "},
    {RULE_HEBREW, "he "},
    {RULE_ARABIC, "ar "},
    {RULE_ROMANIAN, "ro "},
    {RULE_SERBIAN, "bs hr sr "},
    {RULE_RUSSIAN, "ru uk "},
    {RULE_BELARUSIAN, "be "},
    {RULE_POLISH, "pl "},
    {RULE_CZECH, "cs sk "},
    {RULE_SLOVENIAN, "sl "},
    {RULE_LITHUANIAN, "lt "},
    {RULE_LATVIAN, "lv "},
    {RULE_IRISH, "ga "},
    {RULE_WELSH, "cy "},
};

static b8 rule_find(const char* code, u32 length, E_RULE* out_rule) {
    for (u32 i = 0; i < sizeof(rule_languages) / sizeof(rule_languages[0]); ++i) {
        for (const char* c = rule_languages[i].codes; *c;) {
            u32 same = 0;
            while (same < length && c[same] == code[same]) same++;
            if (same == length && c[same] == ' ') {
                *out_rule = rule_languages[i].rule;
                return true;
            }
            while (*c != ' ') c++;
            c++;
        }
    }
    return false;
}

static b8 in(u64 value, u64 first, u64 last) { return value >= first && value <= last; }

// The Slavic groups, for the last digits of a whole number or of the decimals.
static b8 ends_like_1(u64 x) { return x % 10 == 1 && x % 100 != 11; }
static b8 ends_like_2(u64 x) { return in(x % 10, 2, 4) && !in(x % 100, 12, 14); }

const char* plural_form_name(E_PLURAL form) {
    static const char* const names[PLURAL_FORM_COUNT] = {"zero", "one", "two", "few", "many", "other"};
    return (u32)form < PLURAL_FORM_COUNT ? names[form] : names[PLURAL_OTHER];
}

E_PLURAL plural_form(const char* language_code, f64 number, u32 decimals, b8* out_known) {
    E_RULE rule = RULE_NONE;
    b8 known = false;
    if (language_code) {
        u32 length = 0, language = 0;
        while (language_code[length]) length++;
        while (language_code[language] && language_code[language] != '-' && language_code[language] != '_') language++;
        known = length && (rule_find(language_code, length, &rule) || rule_find(language_code, language, &rule));
    }
    if (out_known) *out_known = known;

    // CLDR's names: i is the whole part, f the decimals as a number, v how many there are, n the number itself.
    if (number < 0.0) number = -number;
    if (!(number < 1.0e12)) return PLURAL_OTHER;
    u64 power = 1;
    const u32 v = decimals < 6 ? decimals : 6;
    for (u32 d = 0; d < v; ++d) power *= 10;
    const u64 shown = (u64)(number * (f64)power + 0.5);
    const u64 i = shown / power, f = shown % power;
    const b8 whole = v == 0;    // shown without decimals
    const b8 n_whole = f == 0;  // also "3.0"
#define N_IS(value) (n_whole && i == (value))
#define N_IN(first, last) (n_whole && in(i, first, last))

    switch (rule) {
        case RULE_NONE: break;
        case RULE_ONE: return N_IS(1) ? PLURAL_ONE : PLURAL_OTHER;
        case RULE_ONE_WHOLE: return whole && i == 1 ? PLURAL_ONE : PLURAL_OTHER;
        case RULE_BELOW_ONE: return i == 0 || N_IS(1) ? PLURAL_ONE : PLURAL_OTHER;
        case RULE_BELOW_TWO: return i < 2 ? PLURAL_ONE : PLURAL_OTHER;
        case RULE_ZERO_ONE: return N_IN(0, 1) ? PLURAL_ONE : PLURAL_OTHER;
        case RULE_DANISH: return N_IS(1) || (f && i < 2) ? PLURAL_ONE : PLURAL_OTHER;
        case RULE_ICELANDIC: {
            u64 t = f;  // without zeros at the end
            while (t && t % 10 == 0) t /= 10;
            return (!t && ends_like_1(i)) || ends_like_1(t) ? PLURAL_ONE : PLURAL_OTHER;
        }
        case RULE_MACEDONIAN: return (whole && ends_like_1(i)) || ends_like_1(f) ? PLURAL_ONE : PLURAL_OTHER;
        case RULE_FILIPINO: {
            const u64 last = (whole ? i : f) % 10;
            return last != 4 && last != 6 && last != 9 ? PLURAL_ONE : PLURAL_OTHER;
        }
        case RULE_FRENCH:
        case RULE_ITALIAN:
        case RULE_SPANISH:
            if (rule == RULE_FRENCH ? i < 2 : rule == RULE_ITALIAN ? whole && i == 1 : N_IS(1)) return PLURAL_ONE;
            return whole && i && i % 1000000 == 0 ? PLURAL_MANY : PLURAL_OTHER;
        case RULE_HEBREW:
            if ((whole && i == 1) || (!whole && i == 0)) return PLURAL_ONE;
            return whole && i == 2 ? PLURAL_TWO : PLURAL_OTHER;
        case RULE_ARABIC:
            if (N_IS(0)) return PLURAL_ZERO;
            if (N_IS(1)) return PLURAL_ONE;
            if (N_IS(2)) return PLURAL_TWO;
            if (n_whole && in(i % 100, 3, 10)) return PLURAL_FEW;
            return n_whole && in(i % 100, 11, 99) ? PLURAL_MANY : PLURAL_OTHER;
        case RULE_ROMANIAN:
            if (whole && i == 1) return PLURAL_ONE;
            return !whole || i == 0 || in(i % 100, 1, 19) ? PLURAL_FEW : PLURAL_OTHER;
        case RULE_SERBIAN:
            if ((whole && ends_like_1(i)) || ends_like_1(f)) return PLURAL_ONE;
            return (whole && ends_like_2(i)) || ends_like_2(f) ? PLURAL_FEW : PLURAL_OTHER;
        case RULE_RUSSIAN:
        case RULE_BELARUSIAN:
            if (!(rule == RULE_RUSSIAN ? whole : n_whole)) return PLURAL_OTHER;
            return ends_like_1(i) ? PLURAL_ONE : ends_like_2(i) ? PLURAL_FEW : PLURAL_MANY;
        case RULE_POLISH:
            if (!whole) return PLURAL_OTHER;
            return i == 1 ? PLURAL_ONE : ends_like_2(i) ? PLURAL_FEW : PLURAL_MANY;
        case RULE_CZECH:
            if (!whole) return PLURAL_MANY;
            return i == 1 ? PLURAL_ONE : in(i, 2, 4) ? PLURAL_FEW : PLURAL_OTHER;
        case RULE_SLOVENIAN:
            if (!whole || in(i % 100, 3, 4)) return PLURAL_FEW;
            return i % 100 == 1 ? PLURAL_ONE : i % 100 == 2 ? PLURAL_TWO : PLURAL_OTHER;
        case RULE_LITHUANIAN:
            if (!n_whole) return PLURAL_MANY;
            if (i % 10 == 0 || in(i % 100, 11, 19)) return PLURAL_OTHER;
            return i % 10 == 1 ? PLURAL_ONE : PLURAL_FEW;
        case RULE_LATVIAN:
            if ((n_whole && (i % 10 == 0 || in(i % 100, 11, 19))) || (v == 2 && in(f % 100, 11, 19))) return PLURAL_ZERO;
            return (n_whole && ends_like_1(i)) || (v == 2 ? ends_like_1(f) : f % 10 == 1) ? PLURAL_ONE : PLURAL_OTHER;
        case RULE_IRISH:
            if (N_IS(1)) return PLURAL_ONE;
            if (N_IS(2)) return PLURAL_TWO;
            return N_IN(3, 6) ? PLURAL_FEW : N_IN(7, 10) ? PLURAL_MANY : PLURAL_OTHER;
        case RULE_WELSH:
            if (N_IS(0)) return PLURAL_ZERO;
            if (N_IS(1)) return PLURAL_ONE;
            if (N_IS(2)) return PLURAL_TWO;
            return N_IS(3) ? PLURAL_FEW : N_IS(6) ? PLURAL_MANY : PLURAL_OTHER;
    }
#undef N_IS
#undef N_IN
    return PLURAL_OTHER;
}
