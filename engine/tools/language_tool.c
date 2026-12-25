// Checks language files, and writes one as a C file for programs without files (docs/UISystem.md, section 13):
//
//     zig build language
//     zig build language -- assets/languages/ar.lang --name language_ar -o language_ar.c
//     zig build language -- --check en.lang ar.lang --code my_ui.c
//
// The program then has `extern const LANGUAGE language_ar;` and gives it to language_add.

#include "core/language.h"
#include "core/logger.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void log_output(E_LOG_LEVEL level, const char* message, ...) {
    (void)level;
    va_list arguments;
    va_start(arguments, message);
    vfprintf(stderr, message, arguments);
    va_end(arguments);
    fputc('\n', stderr);
}

static char* file_read(const char* path, u64* out_length) {
    FILE* file = fopen(path, "rb");
    if (!file) {
        fprintf(stderr, "%s can't be opened.\n", path);
        return 0;
    }
    fseek(file, 0, SEEK_END);
    const long size = ftell(file);
    rewind(file);
    char* text = malloc((size_t)size + 1);
    *out_length = fread(text, 1, (size_t)size, file);
    text[*out_length] = 0;
    fclose(file);
    return text;
}

static b8 language_read(const char* path, LANGUAGE* out_language) {
    u64 length = 0;
    char* text = file_read(path, &length);
    if (!text) return false;
    b8 is_good = language_parse(text, length, malloc(language_parse_size(text, length)), out_language);
    if (!is_good) fprintf(stderr, "in %s\n", path);
    free(text);
    return is_good;
}

//START Writing a C file
static void string_write(FILE* file, const char* text) {
    fputc('"', file);
    for (; *text; ++text) {
        if (*text == '\n') fputs("\\n", file);
        else if (*text == '"' || *text == '\\') fprintf(file, "\\%c", *text);
        else fputc(*text, file);
    }
    fputc('"', file);
}

static int language_write(const LANGUAGE* language, const char* name, const char* path) {
    FILE* file = fopen(path, "wb");
    if (!file) {
        fprintf(stderr, "%s can't be written.\n", path);
        return 1;
    }
    fprintf(file, "// Written by `zig build language`. Change the language file instead.\n#include \"core/language.h\"\n\n");
    if (language->entry_count) {
        fprintf(file, "static const TEXT_ENTRY entries[] = {\n");
        for (u32 i = 0; i < language->entry_count; ++i) {
            fputs("    {", file);
            string_write(file, language->entries[i].key);
            fputs(", ", file);
            string_write(file, language->entries[i].text);
            fputs("},\n", file);
        }
        fputs("};\n\n", file);
    }
    fprintf(file, "extern const LANGUAGE %s;\nconst LANGUAGE %s = {\n    .code = ", name, name);
    string_write(file, language->code);
    fputs(",\n    .name = ", file);
    string_write(file, language->name);
    if (language->decimal_sign) {
        fputs(",\n    .decimal_sign = ", file);
        string_write(file, language->decimal_sign);
    }
    fprintf(file, ",\n    .is_rtl = %s,\n    .digits = %s", language->is_rtl ? "true" : "false",
            language->digits == DIGITS_ARABIC ? "DIGITS_ARABIC" : language->digits == DIGITS_PERSIAN ? "DIGITS_PERSIAN" : "DIGITS_LATIN");
    if (language->entry_count) fprintf(file, ",\n    .entry_count = %u,\n    .entries = entries", language->entry_count);
    fputs("};\n", file);
    return fclose(file) ? 1 : 0;
}
//END Writing a C file

//START Checking
static void problem_print(void* user, const char* problem) {
    (void)user;
    fprintf(stderr, "%s\n", problem);
}

static b8 is_name(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }

// Which keys of the first language the code uses.
static b8* used;

static u32 key_use(const LANGUAGE* first, const char* path, u32 line, const char* key, u32 length) {
    b8 is_there = false;
    for (u32 i = 0; i < first->entry_count; ++i) {
        const char* other = first->entries[i].key;
        if (strncmp(other, key, length)) continue;
        b8 is_same = !other[length];
        for (u32 form = 0; form < PLURAL_FORM_COUNT && other[length] == '.'; ++form) is_same |= !strcmp(other + length + 1, plural_form_name((E_PLURAL)form));
        if (is_same) is_there = used[i] = true;
    }
    if (is_there) return 0;
    fprintf(stderr, "%s:%u: '%.*s' isn't in the first language.\n", path, line, (int)length, key);
    return 1;
}

// Finds the first text between quotes in each call of these.
static u32 code_check(const LANGUAGE* first, const char* path) {
    static const char* const calls[] = {"text_get", "text_get_or", "text_format", "TEXT_FORMAT", "TEXT_KEY", "TEXT_ID", "ui_word"};
    u64 size = 0;
    char* code = file_read(path, &size);
    if (!code) return 1;
    u32 count = 0, line = 1;
    for (const char* c = code; *c; ++c) {
        if (*c == '\n') line++;
        if (c != code && is_name(c[-1])) continue;
        for (u32 i = 0; i < sizeof(calls) / sizeof(calls[0]); ++i) {
            const size_t length = strlen(calls[i]);
            if (strncmp(c, calls[i], length) || c[length] != '(') continue;
            const char* key = c + length + 1;
            u32 depth = 1;
            while (*key && *key != '"' && depth) depth += (*key == '(') - (*key == ')'), key++;
            const char* end = *key == '"' && depth ? strchr(++key, '"') : 0;
            if (end) count += key_use(first, path, line, key, (u32)(end - key));
        }
    }
    free(code);
    return count;
}

static int check(int count, char** arguments) {
    LANGUAGE languages[LANGUAGE_MAX_COUNT];
    u32 language_total = 0, problems = 0;
    int at = 0;
    for (; at < count && strcmp(arguments[at], "--code") && language_total < LANGUAGE_MAX_COUNT; ++at) {
        if (language_read(arguments[at], &languages[language_total])) language_total++;
        else problems++;
    }
    if (!language_total) return 1;
    for (u32 i = 0; i < language_total; ++i) problems += language_check(&languages[i], &languages[0], problem_print, 0);
    if (at < count) {
        used = calloc(languages[0].entry_count + 1, sizeof(b8));
        for (++at; at < count; ++at) problems += code_check(&languages[0], arguments[at]);
        for (u32 i = 0; i < languages[0].entry_count; ++i) {
            if (used[i]) continue;
            fprintf(stderr, "'%s' isn't used. If the code makes its key from parts, or has it in a list, write it there as TEXT_ID(\"...\").\n", languages[0].entries[i].key);
            problems++;
        }
    }
    if (problems) fprintf(stderr, "%u problems in the language files.\n", problems);
    return problems ? 1 : 0;
}
//END Checking

int main(int count, char** arguments) {
    if (count < 2) return 0;  // the build always runs it, also without arguments
    if (count > 2 && !strcmp(arguments[1], "--check")) return check(count - 2, arguments + 2);
    const char *input = 0, *name = 0, *output = 0;
    b8 is_wrong = false;
    for (int i = 1; i < count; ++i) {
        if (!strcmp(arguments[i], "--name") && i + 1 < count) name = arguments[++i];
        else if (!strcmp(arguments[i], "-o") && i + 1 < count) output = arguments[++i];
        else if (arguments[i][0] != '-' && !input) input = arguments[i];
        else is_wrong = true;
    }
    LANGUAGE language;
    if (is_wrong || !input || !name || !output) {
        fprintf(stderr, "language_tool <file.lang> --name <name> -o <file.c>\nlanguage_tool --check <first.lang> [<other.lang>...] [--code <file.c>...]\n");
        return 1;
    }
    return language_read(input, &language) ? language_write(&language, name, output) : 1;
}
