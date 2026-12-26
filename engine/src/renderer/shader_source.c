#include "shader_source.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "renderer/shader_preprocessor.h"
#include "systems/resource_system.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#define SHADER_SOURCE_MAX_COUNT 128

typedef struct SHADER_SOURCE {
    char name[SHADER_SOURCE_NAME_MAX];
    char* text;
    SHADER_SOURCE_PART parts[SHADER_SOURCE_MAX_PARTS];
    u32 part_count;
} SHADER_SOURCE;

static SHADER_SOURCE* sources[SHADER_SOURCE_MAX_COUNT];

static SHADER_SOURCE** source_find(const char* name) {
    for (u32 i = 0; i < SHADER_SOURCE_MAX_COUNT; ++i) {
        if (sources[i] && strcmp(sources[i]->name, name) == 0) return &sources[i];
    }
    return 0;
}

b8 shader_source_add(char* text, const SHADER_SOURCE_PART* parts, u32 part_count, char out_name[SHADER_SOURCE_NAME_MAX]) {
    static u32 last_number = 0;
    out_name[0] = 0;
    for (u32 i = 0; i < SHADER_SOURCE_MAX_COUNT && part_count <= SHADER_SOURCE_MAX_PARTS; ++i) {
        if (sources[i]) continue;
        SHADER_SOURCE* source = yallocate_aligned(sizeof(SHADER_SOURCE), 8, MEMORY_TAG_RENDERER);
        snprintf(source->name, sizeof(source->name), "generated_%u.wgsl", ++last_number);
        source->text = text;
        source->part_count = part_count;
        ycopy_memory(source->parts, parts, part_count * sizeof(parts[0]));
        sources[i] = source;
        memcpy(out_name, source->name, SHADER_SOURCE_NAME_MAX);
        return true;
    }
    PRINT_ERROR("There are too many shaders.");
    yfree(text);
    return false;
}

void shader_source_remove(const char* name) {
    SHADER_SOURCE** source = name[0] ? source_find(name) : 0;
    if (!source) return;
    yfree((*source)->text);
    yfree(*source);
    *source = 0;
}

char* shader_source_load(const char* name, const char* defined_names, u64* out_size) {
    char* text = 0;
    u64 size = 0;
    SHADER_SOURCE** source = source_find(name);
    if (source) {
        size = strlen((*source)->text);
        text = yallocate(size + 1, MEMORY_TAG_RENDERER);
        ycopy_memory(text, (*source)->text, size);
    } else {
        RESOURCE resource;
        if (!resource_system_load(name, RESOURCE_TYPE_TEXT, 0, &resource)) {
            PRINT_ERROR("Unable to read shader: %s.", name);
            return 0;
        }
        size = resource.data_size;
        text = yallocate(size + 1, MEMORY_TAG_RENDERER);
        ycopy_memory(text, resource.data, size);
        resource_system_unload(&resource);
        // The size of a text resource may count its end.
        size = strlen(text);
    }
    if (!shader_preprocess(text, size, defined_names)) {
        PRINT_ERROR("The #ifdefs of shader '%s' are wrong.", name);
        yfree(text);
        return 0;
    }
    if (out_size) *out_size = size;
    return text;
}

//START Error messages
static const SHADER_SOURCE_PART* part_find(const SHADER_SOURCE_PART* parts, u32 part_count, u32 line) {
    for (u32 i = 0; i < part_count; ++i) {
        if (line >= parts[i].first_line && line < parts[i].first_line + parts[i].line_count) return &parts[i];
    }
    return 0;
}

static u32 number_read(const char* text, u32* out_digits) {
    u32 number = 0;
    *out_digits = 0;
    while (*out_digits < 9 && isdigit((unsigned char)text[*out_digits])) number = number * 10 + (u32)(text[(*out_digits)++] - '0');
    return number;
}

char* shader_source_error_translate(const SHADER_SOURCE_PART* parts, u32 part_count, const char* message) {
    // A place in a message becomes longer by the name of a file at most.
    u64 places = 1;
    for (const char* c = message; *c; ++c) places += *c == ':';
    const u64 capacity = strlen(message) + places * (sizeof(parts->file) + 16);
    char* result = yallocate(capacity, MEMORY_TAG_STRING);
    u64 at = 0;
    b8 is_line_start = true;
    for (const char* c = message; *c;) {
        u32 line_digits = 0, column_digits = 0;
        // "12 | quoted text", also with a longer dash.
        if (is_line_start) {
            const char* number = c;
            while (*number == ' ') ++number;
            const u32 line = number_read(number, &line_digits);
            const char* after = number + line_digits;
            while (line_digits && *after == ' ') ++after;
            const SHADER_SOURCE_PART* part = line_digits && (*after == '|' || strncmp(after, "\xE2\x94\x82", 3) == 0) ? part_find(parts, part_count, line) : 0;
            is_line_start = false;
            if (part) {
                // As wide as before, so that what is marked below stays below.
                at += (u64)snprintf(result + at, capacity - at, "%*u", (i32)(number - c) + (i32)line_digits, line - part->first_line + part->file_line);
                c = number + line_digits;
                continue;
            }
        }
        // "wgsl:12:5", or ":12:5" after a space.
        const b8 is_named = strncmp(c, "wgsl:", 5) == 0;
        if (is_named || (*c == ':' && (c == message || isspace((unsigned char)c[-1])))) {
            const char* number = c + (is_named ? 5 : 1);
            const u32 line = number_read(number, &line_digits);
            if (line_digits && number[line_digits] == ':') number_read(number + line_digits + 1, &column_digits);
            const SHADER_SOURCE_PART* part = column_digits ? part_find(parts, part_count, line) : 0;
            if (part) {
                at += (u64)snprintf(result + at, capacity - at, "%s:%u", part->file, line - part->first_line + part->file_line);
                c = number + line_digits;
                continue;
            }
        }
        is_line_start = *c == '\n';
        result[at++] = *c++;
    }
    result[at] = 0;
    return result;
}

void shader_source_error_print(const char* name, const char* message) {
    SHADER_SOURCE** source = source_find(name);
    if (!source) {
        PRINT_ERROR("Shader '%s' is wrong:", name);
        PRINT_ERROR("%s", message);
        return;
    }
    const SHADER_SOURCE_PART* parts = (*source)->parts;
    char* translated = shader_source_error_translate(parts, (*source)->part_count, message);
    PRINT_ERROR("A material's shader is wrong:");
    PRINT_ERROR("%s", translated);
    yfree(translated);
}
//END Error messages
