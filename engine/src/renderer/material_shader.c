#include "material_shader.h"

#include "core/ymemory.h"
#include "math/ymath.h"
#include "renderer/shader_source.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

STATIC_ASSERT(6 + MATERIAL_LOOK_COUNT - 1 <= SHADER_SOURCE_MAX_PARTS, "A material's shader has more parts than a source can.");

static const char* const look_names[MATERIAL_LOOK_COUNT] = {"", "pbr", "toon", "blinn_phong", "unlit"};

const char* material_look_name(E_MATERIAL_LOOK look) {
    return look < MATERIAL_LOOK_COUNT ? look_names[look] : "";
}

E_MATERIAL_LOOK material_look_find(const char* name) {
    for (u32 i = 1; i < MATERIAL_LOOK_COUNT; ++i) {
        if (strcmp(look_names[i], name) == 0) return (E_MATERIAL_LOOK)i;
    }
    return MATERIAL_LOOK_OF_SHADER;
}

typedef struct PARSER {
    const char* text;
    /** @brief The text without comments: they are spaces in it. */
    char* code;
    char* error;
} PARSER;

static b8 fail(PARSER* parser, u64 at, const char* format, ...) {
    u32 line = 1;
    for (u64 i = 0; i < at && parser->text[i]; ++i) line += parser->text[i] == '\n';
    const i32 length = snprintf(parser->error, MATERIAL_SHADER_ERROR_MAX, "%u: ", line);
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(parser->error + length, MATERIAL_SHADER_ERROR_MAX - (u32)length, format, arguments);
    va_end(arguments);
    return false;
}

static b8 is_name_char(char c) {
    return isalnum((unsigned char)c) || c == '_';
}

static u64 spaces_skip(const char* text, u64 at) {
    while (isspace((unsigned char)text[at])) ++at;
    return at;
}

static u64 blanks_skip(const char* text, u64 at) {
    while (text[at] == ' ' || text[at] == '\t') ++at;
    return at;
}

// The length of the name at a place, 0 if there is none.
static u64 name_length(const char* text) {
    u64 length = 0;
    if (isdigit((unsigned char)text[0])) return 0;
    while (is_name_char(text[length])) ++length;
    return length;
}

static b8 word_is(const char* text, u64 at, const char* word) {
    const u64 length = strlen(word);
    return strncmp(text + at, word, length) == 0 && !is_name_char(text[at + length]) && (at == 0 || !is_name_char(text[at - 1]));
}

// "fn fragment" with any space between. Returns where the second word ends, or INVALID_ID_U64.
static u64 words_find(const char* text, const char* first, const char* second) {
    for (u64 i = 0; text[i]; ++i) {
        if (!word_is(text, i, first)) continue;
        const u64 next = spaces_skip(text, i + strlen(first));
        if (word_is(text, next, second)) return next + strlen(second);
    }
    return INVALID_ID_U64;
}

static void comments_blank(char* text) {
    u32 depth = 0;
    for (u64 i = 0; text[i]; ++i) {
        const b8 is_open = text[i] == '/' && text[i + 1] == '*', is_close = text[i] == '*' && text[i + 1] == '/';
        if (depth == 0 && text[i] == '/' && text[i + 1] == '/') {
            while (text[i] && text[i] != '\n') text[i++] = ' ';
            if (!text[i]) return;
        } else if (is_open || (is_close && depth > 0)) {
            depth += is_open ? 1 : (u32)-1;
            text[i++] = ' ';
            text[i] = ' ';
        } else if (depth > 0 && text[i] != '\n') {
            text[i] = ' ';
        }
    }
}

// To be freed with yfree().
static char* code_copy(const char* text) {
    const u64 size = strlen(text) + 1;
    char* code = yallocate(size, MEMORY_TAG_STRING);
    ycopy_memory(code, text, size);
    comments_blank(code);
    return code;
}

//START Values
// "vec3f", "array<vec4<f32>,8>". Without spaces.
static b8 type_read(const char* type, MATERIAL_SHADER_VALUE* value) {
    static const char* const names[] = {"f32", "i32", "u32"};
    value->element_count = 1;
    for (u32 i = 0; i < 3; ++i) {
        value->type = (E_MATERIAL_NUMBER)i;
        value->numbers_per_element = 1;
        if (strcmp(type, names[i]) == 0) return true;
        for (u32 count = 2; count <= 4; ++count) {
            char vector[2][16];
            snprintf(vector[0], sizeof(vector[0]), "vec%u%c", count, names[i][0]);
            snprintf(vector[1], sizeof(vector[1]), "vec%u<%s>", count, names[i]);
            value->numbers_per_element = count;
            if (strcmp(type, vector[0]) == 0 || strcmp(type, vector[1]) == 0) return true;
        }
    }
    if (strcmp(type, "mat4x4f") == 0 || strcmp(type, "mat4x4<f32>") == 0) {
        value->type = MATERIAL_NUMBER_F32;
        value->numbers_per_element = 4;
        value->element_count = 4;
        value->is_matrix = true;
        return true;
    }
    // Uniform buffers have 16 bytes per element, so only what fills them can be in an array.
    const char* comma = strrchr(type, ',');
    char element[64];
    if (strncmp(type, "array<", 6) != 0 || !comma || (u64)(comma - type) - 6 >= sizeof(element)) return false;
    snprintf(element, sizeof(element), "%.*s", (i32)(comma - type) - 6, type + 6);
    char* end = 0;
    const unsigned long count = strtoul(comma + 1, &end, 10);
    if (end == comma + 1 || (strcmp(end, ">") != 0 && strcmp(end, "u>") != 0 && strcmp(end, "i>") != 0)) return false;
    if (strncmp(element, "vec4", 4) != 0 || !type_read(element, value) || count == 0 || count * 4 > MATERIAL_SHADER_MAX_NUMBERS) return false;
    value->element_count = (u32)count;
    value->is_array = true;
    return true;
}

// "(1, 2.5)". Returns how many there are, or 0 if something is wrong.
static u32 numbers_read(const char* text, u64* at, f64* numbers, u32 max_count) {
    u32 count = 0;
    u64 i = blanks_skip(text, *at);
    if (text[i++] != '(') return 0;
    while (true) {
        char* end = 0;
        const f64 number = strtod(text + i, &end);
        if (end == text + i || count == max_count) return 0;
        numbers[count++] = number;
        i = blanks_skip(text, (u64)(end - text));
        if (text[i] == ')') break;
        if (text[i++] != ',') return 0;
    }
    *at = i + 1;
    return count;
}

// The @ words in the comment behind a value.
static b8 hints_read(PARSER* parser, u64 start, u64 end, MATERIAL_SHADER_VALUE* value) {
    const char* text = parser->text;
    b8 has_default = false;
    for (u64 i = start; i < end;) {
        // Not an attribute of the code.
        if (text[i] != '@' || parser->code[i] == '@') {
            ++i;
            continue;
        }
        const u64 hint = i;
        const u64 length = name_length(text + ++i);
        i += length;
        if (word_is(text, hint + 1, "color")) {
            if (value->type != MATERIAL_NUMBER_F32 || value->numbers_per_element < 3 || value->is_matrix) return fail(parser, hint, "'%s' can't be a color, only vec3f and vec4f can", value->name);
            value->is_color = true;
        } else if (word_is(text, hint + 1, "range")) {
            if (numbers_read(text, &i, value->range, 2) != 2) return fail(parser, hint, "@range needs two numbers, as in @range(0, 1)");
            value->has_range = true;
        } else if (word_is(text, hint + 1, "default")) {
            const u32 count = numbers_read(text, &i, value->defaults, 4);
            if (count != 1 && count != value->numbers_per_element) return fail(parser, hint, "@default of '%s' needs one number or %u", value->name, value->numbers_per_element);
            for (u32 n = 1; n < 4 && count == 1; ++n) value->defaults[n] = value->defaults[0];
            has_default = true;
        } else {
            return fail(parser, hint, "'@%.*s' is unknown. There are @color, @range and @default", (i32)length, text + hint + 1);
        }
    }
    for (u32 n = 0; n < 4 && value->is_color && !has_default; ++n) value->defaults[n] = 1.0;
    return true;
}

static b8 name_check(PARSER* parser, u64 at, u64 length, const MATERIAL_SHADER_INFO* info, char out_name[MATERIAL_VALUE_NAME_MAX_LENGTH]) {
    if (length >= MATERIAL_VALUE_NAME_MAX_LENGTH) return fail(parser, at, "this name is too long");
    snprintf(out_name, MATERIAL_VALUE_NAME_MAX_LENGTH, "%.*s", (i32)length, parser->text + at);
    // The keys that every .y_material file has.
    static const char* const reserved[] = {"id", "shader", "light", "alpha", "alpha_cutoff", "double_sided", "outline", "outline_color"};
    b8 is_reserved = strncmp(out_name, "material_", 9) == 0;
    for (u32 i = 0; i < sizeof(reserved) / sizeof(reserved[0]); ++i) is_reserved = is_reserved || strcmp(out_name, reserved[i]) == 0;
    if (is_reserved) return fail(parser, at, "'%s' is a name of the engine", out_name);
    for (u32 i = 0; i < info->texture_count; ++i) {
        if (strcmp(info->textures[i].name, out_name) == 0) return fail(parser, at, "there are two of '%s'", out_name);
    }
    return !material_shader_value_find(info, out_name) || fail(parser, at, "there are two of '%s'", out_name);
}

static b8 values_read(PARSER* parser, MATERIAL_SHADER_INFO* info) {
    const char* code = parser->code;
    u64 at = words_find(code, "struct", "material_values");
    u32 size = 0;
    info->struct_end = INVALID_ID_U64;
    if (at != INVALID_ID_U64) {
        at = spaces_skip(code, at);
        if (code[at] != '{') return fail(parser, at, "material_values has no {");
        at = spaces_skip(code, at + 1);
        info->struct_needs_comma = false;
        while (code[at] != '}') {
            if (info->struct_needs_comma) return fail(parser, at, "a comma is missing in material_values");
            const u64 name_at = at;
            const u64 length = name_length(code + at);
            if (code[at] == '@') return fail(parser, at, "values can't have attributes, the engine places them");
            if (length == 0) return fail(parser, at, "material_values needs 'name: type,' here");
            if (info->value_count == MATERIAL_SHADER_MAX_VALUES) return fail(parser, at, "there can be at most %u values", MATERIAL_SHADER_MAX_VALUES);
            MATERIAL_SHADER_VALUE value = {0};
            if (!name_check(parser, at, length, info, value.name)) return false;
            at = spaces_skip(code, at + length);
            if (code[at] != ':') return fail(parser, at, "'%s' has no type", value.name);

            char type[64];
            u32 type_length = 0, depth = 0;
            for (++at; code[at] && code[at] != '}' && (code[at] != ',' || depth > 0); ++at) {
                if (code[at] == '<') ++depth;
                if (code[at] == '>' && depth > 0) --depth;
                if (!isspace((unsigned char)code[at]) && type_length + 1 < sizeof(type)) type[type_length++] = code[at];
            }
            type[type_length] = 0;
            if (!type_read(type, &value)) {
                return fail(parser, name_at, "'%s' can't be a '%s'. Values can be f32, i32, u32, vectors of them, mat4x4f, and arrays of up to %u vec4f, vec4i or vec4u",
                            value.name, type, MATERIAL_SHADER_MAX_NUMBERS / 4);
            }
            // As WGSL lays out uniform buffers.
            const b8 is_large = value.is_array || value.is_matrix;
            const u32 alignment = is_large || value.numbers_per_element > 2 ? 16 : value.numbers_per_element * 4;
            value.offset = (u32)get_aligned(size, alignment);
            size = value.offset + (is_large ? value.element_count * 16 : value.numbers_per_element * 4);

            info->struct_needs_comma = code[at] != ',';
            u64 line_end = at;
            while (parser->text[line_end] && parser->text[line_end] != '\n') ++line_end;
            // Values can share a line, but not a comment.
            u64 next = code[at] == ',' ? spaces_skip(code, at + 1) : at;
            const u64 hints_end = next < line_end ? next : line_end;
            if (!hints_read(parser, name_at, code[next] == '}' ? line_end : hints_end, &value)) return false;
            info->values[info->value_count++] = value;
            at = next;
            if (!code[at]) return fail(parser, name_at, "material_values has no }");
        }
        info->struct_end = at;
    }
    info->alpha_cutoff_offset = size;
    info->flags_offset = size + 4;
    info->outline_offset = (u32)get_aligned(size + 8, 16);
    info->values_size = info->outline_offset + 16;
    return true;
}
//END Values

// "toon" of a "// @light toon" line.
static b8 look_read(PARSER* parser, u64 at, MATERIAL_SHADER_INFO* info) {
    char name[32];
    const u64 length = name_length(parser->text + at);
    snprintf(name, sizeof(name), "%.*s", (i32)YMIN(length, sizeof(name) - 1), parser->text + at);
    if (info->look != MATERIAL_LOOK_OF_SHADER) return fail(parser, at, "there are two @light lines");
    info->look = material_look_find(name);
    return info->look != MATERIAL_LOOK_OF_SHADER || fail(parser, at, "there is no light '%s'. There are pbr, toon, blinn_phong and unlit", name);
}

// "ptr<function,surface>", without spaces. Returns where it ends.
static u64 type_text_read(const char* code, u64 at, const char* ends, char out_type[64]) {
    u32 length = 0, depth = 0;
    for (; code[at] && (depth > 0 || !strchr(ends, code[at])); ++at) {
        if (code[at] == '<') ++depth;
        if (code[at] == '>' && depth > 0) --depth;
        if (!isspace((unsigned char)code[at]) && length < 63) out_type[length++] = code[at];
    }
    out_type[length] = 0;
    return at;
}

// Checks what a function takes, starting behind its name. Returns how many parameters it has, or 0 if they are others or it
// gives something else back.
static u32 function_check(const char* code, u64 at, const char* const* types, u32 type_count, const char* const results[2]) {
    u32 count = 0;
    char type[64];
    at = spaces_skip(code, at);
    if (code[at++] != '(') return 0;
    while (code[at = spaces_skip(code, at)] != ')') {
        at = spaces_skip(code, at + name_length(code + at));
        if (code[at] != ':' || count == type_count) return 0;
        at = type_text_read(code, at + 1, ",)", type);
        if (!code[at] || strcmp(type, types[count++]) != 0) return 0;
        if (code[at] == ',') ++at;
    }
    const u64 end = type_text_read(code, spaces_skip(code, at + 1), "{", type);
    return code[end] && (strcmp(type, results[0]) == 0 || strcmp(type, results[1]) == 0) ? count : 0;
}

//START Distances
// A line that says how far or how wide: "// @move_max strength * 2".
typedef struct DISTANCE_LINE {
    /** @brief With the @. */
    const char* name;
    /** @brief What it says, for messages. */
    const char* meaning;
    /** @brief A number that makes sense. */
    const char* number;
    const char* example;
} DISTANCE_LINE;

static const DISTANCE_LINE move_max_line = {"@move_max", "how far vertex() moves things at most", "0.5", "strength * 2"};
static const DISTANCE_LINE outline_line = {"@outline", "how wide the outline is", "0.02", "thickness * 0.5"};

// "strength", "0.5" or "strength * 2".
static b8 distance_read(PARSER* parser, u64 at, const MATERIAL_SHADER_INFO* info, const DISTANCE_LINE* line, u32* out_value, f32* out_factor) {
    const char* text = parser->text;
    if (*out_factor != 0.0f) return fail(parser, at, "there are two %s lines", line->name);
    const u64 start = at;
    b8 has_number = false;
    f64 factor = 1.0;
    for (u32 i = 0; i < 2; ++i) {
        const u64 length = name_length(text + at);
        if (length > 0) {
            char name[MATERIAL_VALUE_NAME_MAX_LENGTH];
            snprintf(name, sizeof(name), "%.*s", (i32)YMIN(length, sizeof(name) - 1), text + at);
            const MATERIAL_SHADER_VALUE* value = material_shader_value_find(info, name);
            if (!value) return fail(parser, at, "%s: there is no value '%s' in material_values", line->name, name);
            if (value->type != MATERIAL_NUMBER_F32 || value->numbers_per_element != 1) return fail(parser, at, "%s: '%s' has to be a f32", line->name, name);
            if (*out_value != INVALID_ID) return fail(parser, at, "%s can have one value and one number, as in '// %s %s'", line->name, line->name, line->example);
            *out_value = (u32)(value - info->values);
            at += length;
        } else {
            char* end = 0;
            factor = strtod(text + at, &end);
            if (end == text + at || has_number) {
                return fail(parser, start, "%s says %s, in meters: '// %s %s', or with one of the values '// %s %s'",
                            line->name, line->meaning, line->name, line->number, line->name, line->example);
            }
            if (!(factor > 0.0 && factor < 1e6)) return fail(parser, at, "%s needs a number above 0", line->name);
            has_number = true;
            at = (u64)(end - text);
        }
        at = blanks_skip(text, at);
        if (text[at] != '*' || i == 1) break;
        at = blanks_skip(text, at + 1);
    }
    if (text[at] && text[at] != '\n' && text[at] != '\r') return fail(parser, at, "%s can have one value and one number, as in '// %s %s'", line->name, line->name, line->example);
    *out_factor = (f32)factor;
    return true;
}

static f32 distance_of(const MATERIAL_SHADER_INFO* info, u32 value_index, f32 factor, const void* data) {
    if (value_index == INVALID_ID) return factor;
    f32 value;
    ycopy_memory(&value, (const u8*)data + info->values[value_index].offset, sizeof(value));
    return yabs(value) * factor;
}
//END Distances

//START Movement
// Neighboring places decide the level of a texture that sample_<name>() reads, and a vertex has none.
static b8 vertex_textures_check(PARSER* parser, u64 at, const MATERIAL_SHADER_INFO* info) {
    const char* code = parser->code;
    while (code[at] && code[at] != '{') ++at;
    u32 depth = 0;
    for (; code[at]; ++at) {
        if (code[at] == '{') ++depth;
        if (code[at] == '}' && --depth == 0) break;
        for (u32 i = 0; i < info->texture_count && code[at] == 's'; ++i) {
            char names[2][MATERIAL_VALUE_NAME_MAX_LENGTH + 32];
            snprintf(names[0], sizeof(names[0]), "sample_%s", info->textures[i].name);
            snprintf(names[1], sizeof(names[1]), "sample_%s_in_branch", info->textures[i].name);
            if (word_is(code, at, names[0]) || word_is(code, at, names[1])) {
                return fail(parser, at, "vertex() can't find out how much detail it needs, so it has to say it: sample_%s_level(uv, 0.0)", info->textures[i].name);
            }
        }
    }
    return true;
}

static b8 vertex_read(PARSER* parser, MATERIAL_SHADER_INFO* info) {
    const u64 start = words_find(parser->code, "fn", "vertex");
    if (start == INVALID_ID_U64) {
        // Its line was read already, so the mistake is there.
        const char* line = info->move_factor != 0.0f ? strstr(parser->text, "@move_max") : 0;
        return !line || fail(parser, (u64)(line - parser->text), "@move_max is for vertex(), which isn't there");
    }
    info->has_vertex = true;
    const char* const types[] = {"vertex_input", "material_values", "ptr<function,vertex_result>"};
    if (function_check(parser->code, start, types, 3, (const char* const[]){"", ""}) != 3) {
        return fail(parser, start, "it has to be 'fn vertex(in: vertex_input, m: material_values, v: ptr<function, vertex_result>)'");
    }
    if (info->move_factor == 0.0f) {
        return fail(parser, start, "vertex() needs a line that says how far it moves things at most, in meters: '// @move_max 0.5', or with one of the values '// @move_max strength * 2'");
    }
    return vertex_textures_check(parser, start, info);
}

f32 material_shader_move_max(const MATERIAL_SHADER_INFO* info, const void* data) {
    return info->has_vertex ? distance_of(info, info->move_value, info->move_factor, data) : 0.0f;
}
//END Movement

static b8 outline_read(PARSER* parser, MATERIAL_SHADER_INFO* info) {
    const u64 start = words_find(parser->code, "fn", "outline");
    if (start == INVALID_ID_U64) return true;
    info->has_outline_color = true;
    return function_check(parser->code, start, (const char* const[]){"surface_input", "material_values"}, 2, (const char* const[]){"->vec3f", "->vec3<f32>"}) == 2 ||
           fail(parser, start, "it has to be 'fn outline(in: surface_input, m: material_values) -> vec3f'");
}

f32 material_shader_outline_width(const MATERIAL_SHADER_INFO* info, const void* data) {
    return distance_of(info, info->outline_value, info->outline_factor, data);
}

static b8 stage_read(PARSER* parser, u64 at, MATERIAL_SHADER_INFO* info) {
    if (!info->is_picture) return fail(parser, at, "@stage is for picture(), which isn't there");
    if (info->has_stage) return fail(parser, at, "there are two @stage lines");
    info->has_stage = true;
    info->is_light_stage = word_is(parser->text, at, "light");
    return info->is_light_stage || word_is(parser->text, at, "display") ||
           fail(parser, at, "there is no stage '%.*s'. There are light (before bloom and tonemapping) and display (after them)", (i32)name_length(parser->text + at), parser->text + at);
}

// Lines of their own: "// @texture name: kind", "// @light look", "// @move_max distance", "// @outline width" and "// @stage stage".
static b8 lines_read(PARSER* parser, MATERIAL_SHADER_INFO* info) {
    static const struct {
        const char* name;
        E_TEXTURE_USE use;
    } kinds[] = {{"color", TEXTURE_USE_MAP_DIFFUSE}, {"normal", TEXTURE_USE_MAP_NORMAL}, {"data", TEXTURE_USE_MAP_METALLIC_ROUGHNESS},
                 {"metallic_roughness", TEXTURE_USE_MAP_METALLIC_ROUGHNESS}, {"occlusion", TEXTURE_USE_MAP_OCCLUSION}, {"emissive", TEXTURE_USE_MAP_EMISSIVE}};
    const char* text = parser->text;
    for (u64 line = 0; text[line];) {
        u64 at = blanks_skip(text, line);
        const char* end = strchr(text + line, '\n');
        const u64 next = end ? (u64)(end - text) + 1 : line + strlen(text + line);
        line = next;
        if (parser->code[at] == '#') return fail(parser, at, "a material's shader has no #ifdef, the engine writes what differs");
        if (strncmp(text + at, "//", 2) != 0) continue;
        at = blanks_skip(text, at + 2);
        if (text[at] != '@') continue;
        const u64 word = at + 1;
        const u64 word_length = name_length(text + word);
        if (word_is(text, word, "color") || word_is(text, word, "range") || word_is(text, word, "default")) {
            return fail(parser, at, "'@%.*s' has to be on the same line as its value, behind it", (i32)word_length, text + word);
        }
        if (word_is(text, word, "stage")) {
            if (!stage_read(parser, blanks_skip(text, word + word_length), info)) return false;
            continue;
        }
        if (info->is_picture && (word_is(text, word, "light") || word_is(text, word, "move_max") || word_is(text, word, "outline"))) {
            return fail(parser, at, "'@%.*s' is for surfaces, and this shader has a picture()", (i32)word_length, text + word);
        }
        if (word_is(text, word, "light")) {
            if (!look_read(parser, blanks_skip(text, word + word_length), info)) return false;
            continue;
        }
        if (word_is(text, word, "move_max")) {
            if (!distance_read(parser, blanks_skip(text, word + word_length), info, &move_max_line, &info->move_value, &info->move_factor)) return false;
            continue;
        }
        if (word_is(text, word, "outline")) {
            if (!distance_read(parser, blanks_skip(text, word + word_length), info, &outline_line, &info->outline_value, &info->outline_factor)) return false;
            continue;
        }
        if (!word_is(text, word, "texture")) return fail(parser, at, "'@%.*s' is unknown", (i32)word_length, text + word);

        at = blanks_skip(text, word + word_length);
        const u64 length = name_length(text + at);
        if (length == 0) return fail(parser, at, "a texture is declared as in '// @texture bark: color'");
        if (info->texture_count == MATERIAL_MAX_TEXTURES) return fail(parser, at, "there can be at most %u textures", MATERIAL_MAX_TEXTURES);
        MATERIAL_SHADER_TEXTURE texture = {0};
        if (!name_check(parser, at, length, info, texture.name)) return false;
        at = blanks_skip(text, at + length);
        if (text[at] != ':') return fail(parser, at, "'%s' needs a kind, as in '// @texture %s: color'", texture.name, texture.name);
        at = blanks_skip(text, at + 1);
        for (u32 i = 0; i < sizeof(kinds) / sizeof(kinds[0]); ++i) {
            if (word_is(text, at, kinds[i].name)) texture.use = kinds[i].use;
        }
        if (texture.use == TEXTURE_USE_UNKNOWN) {
            return fail(parser, at, "'%.*s' is no kind of texture. There are color, normal, data, metallic_roughness, occlusion and emissive", (i32)name_length(text + at), text + at);
        }
        info->textures[info->texture_count++] = texture;
    }
    return true;
}

//START Light
// Checked here, because the engine's lines call these functions, and a compiler would name those.
static b8 light_function_read(PARSER* parser, const char* name, const char* input_type, b8* out_exists, b8* out_takes_values) {
    const u64 start = words_find(parser->code, "fn", name);
    if (start == INVALID_ID_U64) return true;
    *out_exists = true;
    const u32 count = function_check(parser->code, start, (const char* const[]){input_type, "surface", "material_values"}, 3, (const char* const[]){"->vec3f", "->vec3<f32>"});
    *out_takes_values = count == 3;
    return count >= 2 || fail(parser, start, "it has to be 'fn %s(%c: %s, s: surface) -> vec3f', also with 'm: material_values' as the third", name, name[0], input_type);
}

static b8 light_read(PARSER* parser, MATERIAL_SHADER_INFO* info) {
    if (info->look == MATERIAL_LOOK_OF_SHADER) info->look = MATERIAL_LOOK_PBR;
    for (u32 look = 1; look < MATERIAL_LOOK_COUNT; ++look) {
        char names[2][32];
        snprintf(names[0], sizeof(names[0]), "light_%s", look_names[look]);
        snprintf(names[1], sizeof(names[1]), "ambient_%s", look_names[look]);
        for (u64 i = 0; parser->code[i]; ++i) {
            if (word_is(parser->code, i, names[0]) || word_is(parser->code, i, names[1])) info->called_looks |= 1u << look;
        }
    }
    return light_function_read(parser, "light", "light_input", &info->has_light, &info->light_takes_values) &&
           light_function_read(parser, "ambient", "ambient_input", &info->has_ambient, &info->ambient_takes_values);
}

static E_MATERIAL_LOOK look_used(const MATERIAL_SHADER_INFO* info, E_MATERIAL_LOOK look) {
    return look != MATERIAL_LOOK_OF_SHADER ? look : info->look;
}

u32 material_shader_looks_needed(const MATERIAL_SHADER_INFO* info, E_MATERIAL_LOOK look, b8 is_lit) {
    const b8 is_look_used = is_lit && !(info->has_light && info->has_ambient);
    return info->called_looks | (is_look_used ? 1u << look_used(info, look) : 0);
}
//END Light

//START Pictures
static b8 picture_read(PARSER* parser, MATERIAL_SHADER_INFO* info) {
    static const char* const others[] = {"fragment", "vertex", "outline", "light", "ambient"};
    for (u32 i = 0; i < sizeof(others) / sizeof(others[0]); ++i) {
        const u64 at = words_find(parser->code, "fn", others[i]);
        if (at != INVALID_ID_U64) return fail(parser, at, "%s() is for surfaces, and this shader has a picture()", others[i]);
    }
    for (u64 i = 0; parser->code[i]; ++i) {
        info->reads_picture |= word_is(parser->code, i, "picture_at");
        info->reads_depth |= word_is(parser->code, i, "picture_depth");
    }
    const u64 start = words_find(parser->code, "fn", "picture");
    return function_check(parser->code, start, (const char* const[]){"picture_input", "material_values"}, 2, (const char* const[]){"->vec3f", "->vec3<f32>"}) == 2 ||
           fail(parser, start, "it has to be 'fn picture(in: picture_input, m: material_values) -> vec3f'");
}
//END Pictures

b8 material_shader_parse(const char* text, MATERIAL_SHADER_INFO* out_info, char* out_error) {
    *out_info = (MATERIAL_SHADER_INFO){.move_value = INVALID_ID, .outline_value = INVALID_ID};
    out_error[0] = 0;
    PARSER parser = {.text = text, .code = code_copy(text), .error = out_error};

    out_info->is_picture = words_find(parser.code, "fn", "picture") != INVALID_ID_U64;
    b8 result = values_read(&parser, out_info) && lines_read(&parser, out_info);
    if (out_info->is_picture) {
        result = result && picture_read(&parser, out_info);
    } else {
        result = result && vertex_read(&parser, out_info) && outline_read(&parser, out_info) && light_read(&parser, out_info);
    }
    static const char* const forbidden[] = {"@group", "@binding", "@vertex", "@fragment", "@compute"};
    for (u64 i = 0; result && parser.code[i]; ++i) {
        for (u32 f = 0; f < sizeof(forbidden) / sizeof(forbidden[0]) && parser.code[i] == '@'; ++f) {
            if (word_is(parser.code, i, forbidden[f])) result = fail(&parser, i, "%s is for the engine. A material's shader only has functions", forbidden[f]);
        }
        if (parser.code[i] == '.' && word_is(parser.code, i + 1, "time")) out_info->uses_time = true;
    }
    if (result && !out_info->is_picture && words_find(parser.code, "fn", "fragment") == INVALID_ID_U64) {
        result = fail(&parser, 0, "there is no 'fn fragment(in: surface_input, m: material_values, s: ptr<function, surface>)'");
    }
    yfree(parser.code);
    return result;
}

const MATERIAL_SHADER_VALUE* material_shader_value_find(const MATERIAL_SHADER_INFO* info, const char* name) {
    for (u32 i = 0; i < info->value_count; ++i) {
        if (strcmp(info->values[i].name, name) == 0) return &info->values[i];
    }
    return 0;
}

static void element_write(const MATERIAL_SHADER_VALUE* value, u32 element, const f64* numbers, u8* data) {
    u8* to = data + value->offset + element * 16;
    for (u32 n = 0; n < value->numbers_per_element; ++n) {
        const f32 as_f32 = (f32)numbers[n];
        const i32 as_i32 = (i32)YCLAMP(numbers[n], -2147483648.0, 2147483647.0);
        const u32 as_u32 = (u32)YCLAMP(numbers[n], 0.0, 4294967295.0);
        const void* from = value->type == MATERIAL_NUMBER_F32 ? (const void*)&as_f32 : (value->type == MATERIAL_NUMBER_I32 ? (const void*)&as_i32 : (const void*)&as_u32);
        ycopy_memory(to + n * 4, from, 4);
    }
}

void material_shader_value_write(const MATERIAL_SHADER_VALUE* value, const f64* numbers, void* data) {
    for (u32 e = 0; e < value->element_count; ++e) element_write(value, e, numbers + e * value->numbers_per_element, data);
}

void material_shader_defaults_write(const MATERIAL_SHADER_INFO* info, void* data) {
    yzero_memory(data, material_shader_data_size(info));
    for (u32 i = 0; i < info->value_count; ++i) {
        for (u32 e = 0; e < info->values[i].element_count; ++e) element_write(&info->values[i], e, info->values[i].defaults, data);
    }
}

//START Putting it together
typedef struct WRITER {
    char* text;
    u64 length, capacity;
} WRITER;

static void write_bytes(WRITER* writer, const char* bytes, u64 size) {
    if (writer->length + size + 1 > writer->capacity) {
        writer->capacity = (writer->length + size + 1) * 2;
        char* larger = yallocate(writer->capacity, MEMORY_TAG_STRING);
        if (writer->text) {
            ycopy_memory(larger, writer->text, writer->length);
            yfree(writer->text);
        }
        writer->text = larger;
    }
    ycopy_memory(writer->text + writer->length, bytes, size);
    writer->length += size;
    writer->text[writer->length] = 0;
}

static void write_format(WRITER* writer, const char* format, ...) {
    char line[1024];
    va_list arguments;
    va_start(arguments, format);
    const i32 length = vsnprintf(line, sizeof(line), format, arguments);
    va_end(arguments);
    write_bytes(writer, line, (u64)YMIN(length, (i32)sizeof(line) - 1));
}

static u32 lines_count(const char* text, u64 size) {
    u32 count = 0;
    for (u64 i = 0; i < size; ++i) count += text[i] == '\n';
    return count;
}

// Everything written since the end of the part before.
static void part_end(const WRITER* writer, SHADER_SOURCE_PART* parts, u32 index, const char* file, u32 file_line) {
    const u32 lines = lines_count(writer->text, writer->length);
    SHADER_SOURCE_PART* part = &parts[index];
    *part = (SHADER_SOURCE_PART){.first_line = index ? parts[index - 1].first_line + parts[index - 1].line_count : 1, .file_line = file_line};
    part->line_count = lines + 1 - part->first_line;
    snprintf(part->file, sizeof(part->file), "%s", file);
}

static const char* const number_types[] = {"f32", "i32", "u32"};

// One element of a value from the units (vec4u) that the engine keeps values in.
static void element_read_write(WRITER* writer, const MATERIAL_SHADER_VALUE* value, u32 element) {
    static const char* const parts[4][5] = {{0, "x", "xy", "xyz", "xyzw"}, {0, "y", "yz", "yzw", 0}, {0, "z", "zw", 0, 0}, {0, "w", 0, 0, 0}};
    const u32 at = value->offset + element * 16;
    const char* number = number_types[value->type];
    if (value->numbers_per_element == 1) {
        write_format(writer, "bitcast<%s>(unit_%u.%s)", number, at / 16, parts[at % 16 / 4][1]);
    } else {
        write_format(writer, "bitcast<vec%u<%s>>(unit_%u.%s)", value->numbers_per_element, number, at / 16, parts[at % 16 / 4][value->numbers_per_element]);
    }
}

static void values_reader_write(WRITER* writer, const MATERIAL_SHADER_INFO* info) {
    // The last one is only for the outline.
    const u32 unit_count = info->outline_offset / 16;
    write_format(writer, "#ifdef MDI\nvar<private> material_set_flags: u32;\nvar<private> material_place: u32;\nvar<private> material_textures: vec4u;\n");
    write_format(writer, "fn material_load(place: u32) -> material_values {\n    material_place = place;\n");
    if (info->texture_count > 0) write_format(writer, "    material_textures = material_buffer[place + %uu];\n", info->values_size / 16);
    for (u32 i = 0; i < unit_count; ++i) write_format(writer, "    let unit_%u = material_buffer[place + %uu];\n", i, i);
    // Also units, and not the author's struct: naga gives an array in it the layout of buffers everywhere, also in local
    // variables, where SPIR-V doesn't allow one.
    write_format(writer, "#else\nstruct material_unit {\n    numbers: vec4u,\n};\nstruct material_data {\n    units: array<material_unit, %u>,\n};\n", info->values_size / 16);
    write_format(writer, "fn material_load() -> material_values {\n");
    for (u32 i = 0; i < unit_count; ++i) write_format(writer, "    let unit_%u = object_ubo.material.units[%u].numbers;\n", i, i);
    write_format(writer, "#endif\n");
    static const char* const components = "xyzw";
    const u32 flags_unit = info->flags_offset / 16;
    const char flags_component = components[info->flags_offset % 16 / 4];
    write_format(writer, "#ifdef MDI\n    material_set_flags = unit_%u.%c;\n#endif\n    return material_values(", flags_unit, flags_component);
    for (u32 i = 0; i < info->value_count; ++i) {
        const MATERIAL_SHADER_VALUE* value = &info->values[i];
        if (value->is_matrix) write_format(writer, "mat4x4<f32>(");
        if (value->is_array) write_format(writer, "array<vec4<%s>, %u>(", number_types[value->type], value->element_count);
        for (u32 e = 0; e < value->element_count; ++e) {
            if (e > 0) write_format(writer, ", ");
            element_read_write(writer, value, e);
        }
        write_format(writer, value->is_matrix || value->is_array ? "), " : ", ");
    }
    write_format(writer, "bitcast<f32>(unit_%u.%c), unit_%u.%c);\n}\n", info->alpha_cutoff_offset / 16, components[info->alpha_cutoff_offset % 16 / 4], flags_unit, flags_component);
}

static void textures_reader_write(WRITER* writer, const MATERIAL_SHADER_INFO* info, u32 first_binding) {
    write_format(writer, "#ifdef MDI\n#else\n");
    for (u32 i = 0; i < info->texture_count; ++i) {
        write_format(writer, "@group(2) @binding(%u) var material_sampler_%u: sampler;\n@group(2) @binding(%u) var material_texture_%u: texture_2d<f32>;\n",
                     first_binding + i * 2, i, first_binding + i * 2 + 1, i);
    }
    write_format(writer, "#endif\n");

    // Only multi-draw picks the level of a texture itself, see below.
    write_format(writer, "#ifdef MDI\nfn branch_dx(uv: vec2f) -> vec2f {\n    return dpdx(uv);\n}\nfn branch_dy(uv: vec2f) -> vec2f {\n    return dpdy(uv);\n}\n#else\n");
    write_format(writer, "fn branch_dx(uv: vec2f) -> vec2f {\n    return vec2f(0.0);\n}\nfn branch_dy(uv: vec2f) -> vec2f {\n    return vec2f(0.0);\n}\n#endif\n");
    // {name, arguments, function for multi-draw, function for draws one by one, what both get}. With multi-draw, neighbors can
    // have another material, so they may not all be in the same branch, even if it only depends on the material.
    static const char* const ways[4][5] = {
        {"", "", "textureSample", "textureSample", ""},
        {"_in_branch", ", uv_dx: vec2f, uv_dy: vec2f", "textureSampleGrad", "textureSample", ", uv_dx, uv_dy"},
        {"_grad", ", uv_dx: vec2f, uv_dy: vec2f", "textureSampleGrad", "textureSampleGrad", ", uv_dx, uv_dy"},
        {"_level", ", level: f32", "textureSampleLevel", "textureSampleLevel", ", level"}};
    for (u32 i = 0; i < info->texture_count; ++i) {
        const char* name = info->textures[i].name;
        char number[64];
        if (i < 4) {
            snprintf(number, sizeof(number), "material_textures.%c", "xyzw"[i]);
        } else {
            snprintf(number, sizeof(number), "material_buffer[material_place + %uu].%c", info->values_size / 16 + i / 4, "xyzw"[i % 4]);
        }
        for (u32 w = 0; w < 4; ++w) {
            write_format(writer, "fn sample_%s%s(uv: vec2f%s) -> vec4f {\n#ifdef MDI\n    let number = %s;\n", name, ways[w][0], ways[w][1], number);
            write_format(writer, "    return %s(bindless_textures[number], bindless_samplers[number], uv%s);\n#else\n", ways[w][2], ways[w][4]);
            write_format(writer, "    return %s(material_texture_%u, material_sampler_%u, uv%s);\n#endif\n}\n", ways[w][3], i, i, w == 1 ? "" : ways[w][4]);
        }
        write_format(writer, "fn has_%s() -> bool {\n#ifdef MDI\n    return (material_set_flags & %uu) != 0u;\n#else\n    return (object_ubo.material.units[%u].numbers.%c & %uu) != 0u;\n#endif\n}\n",
                     name, 1u << i, info->flags_offset / 16, "xyzw"[info->flags_offset % 16 / 4], 1u << i);
    }
}

// What shader.wgsl calls: the author's functions, or those of the look.
static void light_calls_write(WRITER* writer, const MATERIAL_SHADER_INFO* info, const char* look, b8 has_look_light, b8 has_look_ambient) {
    const struct {
        const char* name;
        const char* input;
        b8 is_own, takes_values, has_look;
    } functions[] = {{"light", "l: light_input", info->has_light, info->light_takes_values, has_look_light},
                     {"ambient", "a: ambient_input", info->has_ambient, info->ambient_takes_values, has_look_ambient}};
    write_format(writer, "const MATERIAL_HAS_LIGHT = %s;\n", info->has_light || has_look_light ? "true" : "false");
    for (u32 i = 0; i < 2; ++i) {
        write_format(writer, "fn material_%s(%s, s: surface, m: material_values) -> vec3f {\n", functions[i].name, functions[i].input);
        if (functions[i].is_own) {
            write_format(writer, "    return %s(%c, s%s);\n}\n", functions[i].name, functions[i].input[0], functions[i].takes_values ? ", m" : "");
        } else if (functions[i].has_look) {
            write_format(writer, "    return %s_%s(%c, s);\n}\n", functions[i].name, look, functions[i].input[0]);
        } else {
            write_format(writer, "    return vec3f(0.0);\n}\n");
        }
    }
}

// What the engine's shaders call to place a vertex, see "@move_max" in material_shader.h.
static void move_write(WRITER* writer, const MATERIAL_SHADER_INFO* info) {
    write_format(writer, "fn material_move(in: VertexInput, model: mat4x4<f32>, m: material_values, time: f32) -> vertex_result {\n"
                         "    let turned = mat3x3<f32>(model[0].xyz, model[1].xyz, model[2].xyz);\n"
                         "    let position = (model * vec4f(in.position, 1.0)).xyz;\n"
                         "    let normal = normal_or_up(turned * in.normal);\n"
                         "    let tangent = normal_or(turned * in.tangent, vec3f(1.0, 0.0, 0.0));\n"
                         "    var result = vertex_result(position, normal, tangent, in.texcoord, in.color);\n"
                         "    vertex(vertex_input(position, in.position, model[3].xyz, normal, tangent, in.texcoord, in.color, time), m, &result);\n");
    if (info->move_value == INVALID_ID) {
        write_format(writer, "    let most = f32(%.9g);\n", info->move_factor);
    } else {
        write_format(writer, "    let most = abs(m.%s) * f32(%.9g);\n", info->values[info->move_value].name, info->move_factor);
    }
    write_format(writer, "    let way = result.position - position;\n"
                         "    let distance = length(way);\n"
                         "    if (distance > most) {\n"
                         "        result.position = position + way * (most / distance);\n"
                         "    }\n"
                         "    return result;\n}\n");
}

// Its color and how wide it is, only for the variant that draws outlines. After material_load().
static void outline_write(WRITER* writer, const MATERIAL_SHADER_INFO* info) {
    const u32 unit = info->outline_offset / 16;
    write_format(writer, "#ifdef OUTLINE\nfn material_outline() -> vec4f {\n#ifdef MDI\n    return bitcast<vec4f>(material_buffer[material_place + %uu]);\n"
                         "#else\n    return bitcast<vec4f>(object_ubo.material.units[%u].numbers);\n#endif\n}\n", unit, unit);
    write_format(writer, "fn material_outline_color(in: surface_input, m: material_values) -> vec3f {\n");
    if (info->has_outline_color) write_format(writer, "    if ((m.material_flags & %uu) == 0u) {\n        return outline(in, m);\n    }\n", MATERIAL_FLAG_OUTLINE_COLOR);
    write_format(writer, "    return material_outline().rgb;\n}\n#endif\n");
}

static b8 has_function(const char* text, const char* name) {
    char* code = code_copy(text);
    const b8 result = words_find(code, "fn", name) != INVALID_ID_U64;
    yfree(code);
    return result;
}

// Its light() becomes light_toon(), so that it can stand beside an author's.
static void look_write(WRITER* writer, const char* text, const char* look) {
    char* code = code_copy(text);
    u64 ends[2] = {words_find(code, "fn", "light"), words_find(code, "fn", "ambient")};
    yfree(code);
    if (ends[1] < ends[0]) {
        const u64 first = ends[1];
        ends[1] = ends[0];
        ends[0] = first;
    }
    u64 at = 0;
    for (u32 i = 0; i < 2 && ends[i] != INVALID_ID_U64; ++i) {
        write_bytes(writer, text + at, ends[i] - at);
        write_format(writer, "_%s", look);
        at = ends[i];
    }
    write_bytes(writer, text + at, strlen(text + at));
    write_format(writer, "\n");
}

char* material_shader_assemble(const MATERIAL_SHADER_INFO* info, const MATERIAL_SHADER_FILES* files, u32 first_binding,
                               SHADER_SOURCE_PART out_parts[SHADER_SOURCE_MAX_PARTS], u32* out_part_count) {
    static const char* const marker = "\n// @material";
    const char* template_text = files->engine.text;
    const char* place = strstr(template_text, marker);
    const char* after = place ? strchr(place + 1, '\n') : 0;
    *out_part_count = 0;
    if (!after) return 0;
    ++after;
    WRITER writer = {0};
    u32 part = 0;
    if (info->has_vertex || info->is_picture) {
        if (info->has_vertex) write_format(&writer, "#define MOVES\n");
        if (info->is_picture) write_format(&writer, "#define PICTURE\n");
        if (info->is_light_stage) write_format(&writer, "#define PICTURE_LIGHT\n");
        if (info->reads_depth) write_format(&writer, "#define PICTURE_DEPTH\n");
        part_end(&writer, out_parts, part++, "what the engine wrote for the material", 1);
    }
    const u64 before = (u64)(place - template_text) + 1;
    write_bytes(&writer, template_text, before);
    part_end(&writer, out_parts, part++, files->engine.name, 1);

    write_bytes(&writer, files->common.text, strlen(files->common.text));
    write_format(&writer, "\n");
    part_end(&writer, out_parts, part++, files->common.name, 1);

    if (info->struct_end == INVALID_ID_U64) write_format(&writer, "struct material_values {\n    material_alpha_cutoff: f32,\n    material_flags: u32,\n};\n");
    values_reader_write(&writer, info);
    textures_reader_write(&writer, info, first_binding);
    if (info->has_vertex) move_write(&writer, info);
    const u32 looks = material_shader_looks_needed(info, files->look, files->is_lit);
    if (files->is_lit) {
        const E_MATERIAL_LOOK look = look_used(info, files->look);
        const char* look_text = looks & (1u << look) ? files->looks[look].text : 0;
        outline_write(&writer, info);
        light_calls_write(&writer, info, look_names[look], look_text && has_function(look_text, "light"), look_text && has_function(look_text, "ambient"));
    }
    part_end(&writer, out_parts, part++, "what the engine wrote for the material", 1);

    // The engine's values go in without a new line, so lines stay the same.
    const char* author_text = files->author.text;
    const u64 author_size = strlen(author_text);
    const u64 split = info->struct_end == INVALID_ID_U64 ? 0 : info->struct_end;
    write_bytes(&writer, author_text, split);
    if (split > 0) write_format(&writer, "%s material_alpha_cutoff: f32, material_flags: u32 ", info->struct_needs_comma ? "," : "");
    write_bytes(&writer, author_text + split, author_size - split);
    write_format(&writer, "\n");
    part_end(&writer, out_parts, part++, files->author.name, 1);

    for (u32 look = 1; look < MATERIAL_LOOK_COUNT; ++look) {
        if (!(looks & (1u << look)) || !files->looks[look].text) continue;
        look_write(&writer, files->looks[look].text, look_names[look]);
        part_end(&writer, out_parts, part++, files->looks[look].name, 1);
    }

    write_bytes(&writer, after, strlen(after));
    write_format(&writer, "\n");
    part_end(&writer, out_parts, part++, files->engine.name, lines_count(template_text, (u64)(after - template_text)) + 1);
    *out_part_count = part;
    return writer.text;
}
//END Putting it together
