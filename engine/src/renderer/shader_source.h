#pragma once
#include "defines.h"

// Shader text for the backends. A shader's name is that of a file, or of text the engine has put together.

/** @brief Lines of a text that come from the same file. */
typedef struct SHADER_SOURCE_PART {
    /** @brief For error messages. */
    char file[256];
    u32 first_line;
    u32 line_count;
    /** @brief first_line is this one in the file. */
    u32 file_line;
} SHADER_SOURCE_PART;

#define SHADER_SOURCE_NAME_MAX 64
#define SHADER_SOURCE_MAX_PARTS 12

/**
 * @brief Keeps a text until shader_source_remove().
 * @param text Allocated with yallocate. Belongs to the source from now on, also if this fails.
 * @param out_name What backends load it by. No two texts ever have the same one.
 */
YAPI b8 shader_source_add(char* text, const SHADER_SOURCE_PART* parts, u32 part_count, char out_name[SHADER_SOURCE_NAME_MAX]);
YAPI void shader_source_remove(const char* name);

/**
 * @brief Loads a shader's text and resolves its #ifdefs.
 * @param defined_names As for shader_preprocess().
 * @return To be freed with yfree(). 0 on failure, which was logged.
 */
YAPI char* shader_source_load(const char* name, const char* defined_names, u64* out_size);

/**
 * @brief Logs a compiler's message about a shader. Lines are those of the file that the author wrote.
 * Understands "wgsl:12:5" and ":12:5 error", and line numbers in front of quoted lines.
 */
YAPI void shader_source_error_print(const char* name, const char* message);

/** @brief The message with the lines changed, without logging it. To be freed with yfree(). */
YAPI char* shader_source_error_translate(const SHADER_SOURCE_PART* parts, u32 part_count, const char* message);
