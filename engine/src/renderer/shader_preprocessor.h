#pragma once

#include "defines.h"

/**
 * @brief Resolves #ifdef NAME / #else / #endif in a shader shared by several renderers.
 * Works in place: directives and inactive lines become spaces, so line numbers in compiler errors stay right.
 *
 * @param source The shader text, modified.
 * @param size Length of the text, without the null terminator.
 * @param defined_name The only defined name, e.g. "VULKAN" or "WEBGPU".
 * @return False if #else/#endif don't match an #ifdef, or an #ifdef isn't closed.
 */
YAPI b8 shader_preprocess(char* source, u64 size, const char* defined_name);
