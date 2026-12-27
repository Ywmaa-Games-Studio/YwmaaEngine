#pragma once

#include "defines.h"

/**
 * @brief Resolves #ifdef NAME / #else / #endif in a shader shared by several renderers or pipelines. The shader can define
 * more names itself with #define NAME, for the lines below it.
 * Works in place: directives and inactive lines become spaces, so line numbers in compiler errors stay right.
 *
 * @param source The shader text, modified.
 * @param size Length of the text, without the null terminator.
 * @param defined_names Defined names separated by spaces, e.g. "WEBGPU" or "VULKAN MDI".
 * @return False if #else/#endif don't match an #ifdef, an #ifdef isn't closed, or there are too many names.
 */
YAPI b8 shader_preprocess(char* source, u64 size, const char* defined_names);

/** @brief The names that E_SHADER_VARIANT bits define, each with a space before it. */
YAPI const char* shader_variant_names(u32 variant);
