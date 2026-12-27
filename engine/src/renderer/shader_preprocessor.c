#include "shader_preprocessor.h"

#include "core/logger.h"
#include "core/ystring.h"
#include "resources/resource_types.h"

#define SHADER_PREPROCESSOR_MAX_DEPTH 16
#define SHADER_PREPROCESSOR_NAMES_MAX 256

static b8 is_space(char c) {
    return c == ' ' || c == '\t' || c == '\r';
}

// Returns the text after `word` if [text, end) starts with it as a whole word, otherwise 0.
static const char* match_word(const char* text, const char* end, const char* word) {
    u64 length = string_length(word);
    if ((u64)(end - text) < length || !strings_nequal(text, word, length)) {
        return 0;
    }
    text += length;
    return (text == end || is_space(*text) || *text == '/') ? text : 0;
}

// True if the name at [name, end) is one of the space separated `defined_names`.
static b8 is_defined(const char* name, const char* end, const char* defined_names) {
    u64 length = 0;
    while (name + length < end && !is_space(name[length]) && name[length] != '/') {
        ++length;
    }
    const char* defined = defined_names;
    while (length > 0 && *defined) {
        u64 defined_length = 0;
        while (defined[defined_length] && defined[defined_length] != ' ') {
            ++defined_length;
        }
        if (defined_length == length && strings_nequal(name, defined, length)) {
            return true;
        }
        defined += defined_length;
        while (*defined == ' ') {
            ++defined;
        }
    }
    return false;
}

// Adds the name at [name, end) to `names`. False if there is none or no room for it.
static b8 name_add(const char* name, const char* end, char names[SHADER_PREPROCESSOR_NAMES_MAX]) {
    u64 length = 0, used = string_length(names);
    while (name + length < end && !is_space(name[length]) && name[length] != '/') {
        ++length;
    }
    const char* rest = name + length;
    while (rest < end && is_space(*rest)) {
        ++rest;
    }
    if (length == 0 || used + length + 2 > SHADER_PREPROCESSOR_NAMES_MAX || (rest < end && *rest != '/')) {
        return false;
    }
    names[used++] = ' ';
    for (u64 i = 0; i < length; ++i) {
        names[used + i] = name[i];
    }
    names[used + length] = 0;
    return true;
}

b8 shader_preprocess(char* source, u64 size, const char* defined_names) {
    b8 active[SHADER_PREPROCESSOR_MAX_DEPTH + 1] = {true};
    b8 has_else[SHADER_PREPROCESSOR_MAX_DEPTH + 1] = {false};
    u32 depth = 0;
    u32 line_number = 1;
    char names[SHADER_PREPROCESSOR_NAMES_MAX] = {0};
    if (string_length(defined_names) >= sizeof(names)) {
        PRINT_ERROR("A shader has too many defined names: '%s'.", defined_names);
        return false;
    }
    string_ncopy(names, defined_names, sizeof(names) - 1);

    char* source_end = source + size;
    for (char* line = source; line < source_end; ++line_number) {
        char* end = line;
        while (end < source_end && *end != '\n') {
            ++end;
        }

        const char* text = line;
        while (text < end && is_space(*text)) {
            ++text;
        }

        b8 keep = active[depth];
        const char* rest = 0;
        if (text < end && *text == '#') {
            keep = false;
            if ((rest = match_word(text, end, "#ifdef"))) {
                while (rest < end && is_space(*rest)) {
                    ++rest;
                }
                if (depth == SHADER_PREPROCESSOR_MAX_DEPTH) {
                    PRINT_ERROR("Shader line %u: #ifdef nested too deep.", line_number);
                    return false;
                }
                b8 defined = is_defined(rest, end, names);
                ++depth;
                active[depth] = active[depth - 1] && defined;
                has_else[depth] = false;
            } else if (match_word(text, end, "#else")) {
                if (depth == 0 || has_else[depth]) {
                    PRINT_ERROR("Shader line %u: #else without #ifdef.", line_number);
                    return false;
                }
                active[depth] = active[depth - 1] && !active[depth];
                has_else[depth] = true;
            } else if (match_word(text, end, "#endif")) {
                if (depth == 0) {
                    PRINT_ERROR("Shader line %u: #endif without #ifdef.", line_number);
                    return false;
                }
                --depth;
            } else if ((rest = match_word(text, end, "#define"))) {
                while (rest < end && is_space(*rest)) {
                    ++rest;
                }
                if (active[depth] && !name_add(rest, end, names)) {
                    PRINT_ERROR("Shader line %u: #define needs one name without a value, and there can't be many.", line_number);
                    return false;
                }
            } else {
                PRINT_ERROR("Shader line %u: only #ifdef, #else, #endif and #define are supported.", line_number);
                return false;
            }
        }

        if (!keep) {
            for (char* c = line; c < end; ++c) {
                *c = ' ';
            }
        }
        line = end + 1;
    }

    if (depth != 0) {
        PRINT_ERROR("Shader ends with %u unclosed #ifdef.", depth);
        return false;
    }
    return true;
}

const char* shader_variant_names(u32 variant) {
    static const char* const names[SHADER_VARIANT_COUNT] = {"", " CUTOUT", " DOUBLE_SIDED", " CUTOUT DOUBLE_SIDED",
                                                            " OUTLINE", " CUTOUT OUTLINE", " DOUBLE_SIDED OUTLINE", " CUTOUT DOUBLE_SIDED OUTLINE"};
    return variant < SHADER_VARIANT_COUNT ? names[variant] : "";
}
