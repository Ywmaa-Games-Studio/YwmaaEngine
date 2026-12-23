#include "shader_preprocessor.h"

#include "core/logger.h"
#include "core/ystring.h"

#define SHADER_PREPROCESSOR_MAX_DEPTH 16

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

b8 shader_preprocess(char* source, u64 size, const char* defined_names) {
    b8 active[SHADER_PREPROCESSOR_MAX_DEPTH + 1] = {true};
    b8 has_else[SHADER_PREPROCESSOR_MAX_DEPTH + 1] = {false};
    u32 depth = 0;
    u32 line_number = 1;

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
                b8 defined = is_defined(rest, end, defined_names);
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
            } else {
                PRINT_ERROR("Shader line %u: only #ifdef, #else and #endif are supported.", line_number);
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
