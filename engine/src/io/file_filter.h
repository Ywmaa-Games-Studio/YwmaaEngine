#pragma once
// Which file names fit patterns such as "*.png;*.jpg". Only * is special; upper and lower case are the same.

#include "defines.h"

static inline char file_filter_lower(char c) {
    return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}

static inline b8 file_filter_pattern_matches(const char* pattern, u32 length, const char* name) {
    u32 at = 0, star = INVALID_ID;
    const char* retry = 0;
    while (*name) {
        if (at < length && pattern[at] == '*') {
            star = at++;
            retry = name;
        } else if (at < length && file_filter_lower(pattern[at]) == file_filter_lower(*name)) {
            at++;
            name++;
        } else if (star != INVALID_ID) {
            at = star + 1;
            name = ++retry;
        } else {
            return false;
        }
    }
    while (at < length && pattern[at] == '*') at++;
    return at == length;
}

/** @brief No patterns: every name fits. */
static inline b8 file_filter_matches(const char* patterns, const char* name) {
    if (!patterns || !*patterns) return true;
    while (*patterns) {
        u32 length = 0;
        while (patterns[length] && patterns[length] != ';') length++;
        if (length && file_filter_pattern_matches(patterns, length, name)) return true;
        patterns += length + (patterns[length] == ';');
    }
    return false;
}
