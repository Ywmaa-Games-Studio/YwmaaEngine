#pragma once
#include "defines.h"
#include "renderer/shader_source.h"
#include "resources/resource_types.h"

// What an author writes for a material: a .y_shader.wgsl file with its values, its textures and a function that says how
// the surface looks. assets/shaders/builtin.y_shader.wgsl is one. The engine puts it into shader.wgsl (and into shadow.wgsl
// for materials with holes) as text, together with what it needs to get at the values and textures in every kind of draw.
//
//     struct material_values {
//         tint: vec4f,      // @color @default(0.1, 0.3, 0.4, 1)
//         wave_speed: f32,  // @range(0, 4) @default(1)
//     };
//     // @texture ripples: normal
//
//     fn fragment(in: surface_input, m: material_values, s: ptr<function, surface>) {
//         (*s).albedo = m.tint.rgb;
//         (*s).normal = normal_from_map(in, sample_ripples(in.uv).rgb);
//     }
//
// surface_input, surface and the functions an author can call are in assets/shaders/material_common.wgsl. A texture is of
// one of these kinds: color, normal, data, metallic_roughness, occlusion or emissive. For each, the engine writes
// - sample_<name>(uv), for outside of branches;
// - sample_<name>_in_branch(uv, uv_dx, uv_dy), for branches that depend only on the material: its values and has_<name>().
//   The other two are branch_dx(uv) and branch_dy(uv) from before the branch, which cost nothing where nobody needs them;
// - sample_<name>_grad(uv, uv_dx, uv_dy) and sample_<name>_level(uv, level), for anywhere;
// - has_<name>(), whether the material names a texture. Without one it is white, or flat for normals.

#define MATERIAL_SHADER_MAX_VALUES 32
/** @brief Of one value: 16 vec4f. */
#define MATERIAL_SHADER_MAX_NUMBERS 64
#define MATERIAL_SHADER_ERROR_MAX 256

/** @brief Bits of material_flags, which follows the author's values. The lowest ones are for has_<name>(). Also in the shaders. */
#define MATERIAL_FLAG_BLEND 0x10000u
/** @brief The built-in material's occlusion is in the texture with metallic and roughness, so it needs no reading of its own. */
#define MATERIAL_FLAG_OCCLUSION_PACKED 0x1000000u

typedef enum E_MATERIAL_NUMBER {
    MATERIAL_NUMBER_F32,
    MATERIAL_NUMBER_I32,
    MATERIAL_NUMBER_U32
} E_MATERIAL_NUMBER;

/** @brief A field of material_values. */
typedef struct MATERIAL_SHADER_VALUE {
    char name[MATERIAL_VALUE_NAME_MAX_LENGTH];
    E_MATERIAL_NUMBER type;
    /** @brief A f32 has one element with one number, a vec3f one with 3, a mat4x4f 4 with 4 each. Elements are 16 bytes apart. */
    u32 numbers_per_element;
    u32 element_count;
    b8 is_matrix;
    b8 is_array;
    /** @brief In bytes. */
    u32 offset;
    /** @brief Of each element. */
    f64 defaults[4];
    // For editors.
    b8 is_color;
    b8 has_range;
    f64 range[2];
} MATERIAL_SHADER_VALUE;

typedef struct MATERIAL_SHADER_TEXTURE {
    char name[MATERIAL_VALUE_NAME_MAX_LENGTH];
    E_TEXTURE_USE use;
} MATERIAL_SHADER_TEXTURE;

/** @brief What is in an author's file. */
typedef struct MATERIAL_SHADER_INFO {
    MATERIAL_SHADER_VALUE values[MATERIAL_SHADER_MAX_VALUES];
    u32 value_count;
    MATERIAL_SHADER_TEXTURE textures[MATERIAL_MAX_TEXTURES];
    u32 texture_count;

    // The engine adds two values of its own to the author's struct.
    u32 alpha_cutoff_offset;
    u32 flags_offset;
    /** @brief Of all values, a multiple of 16. The numbers of the textures follow, for multi-draw. */
    u32 values_size;

    /** @brief The surface can change without anything else changing. */
    b8 uses_time;

    /** @brief Where the engine's values go into the text. INVALID_ID_U64 if there is no struct, then the engine writes one. */
    u64 struct_end;
    b8 struct_needs_comma;
} MATERIAL_SHADER_INFO;

/** @brief Bytes that a material with this shader needs in the material buffer. */
YINLINE u32 material_shader_data_size(const MATERIAL_SHADER_INFO* info) {
    return info->values_size + info->texture_count * (u32)sizeof(u32);
}

/**
 * @brief Reads what an author declares.
 * @param out_error "12: what is wrong", with the line, at most MATERIAL_SHADER_ERROR_MAX bytes. The rest of the WGSL is only
 * checked when it is compiled.
 */
YAPI b8 material_shader_parse(const char* text, MATERIAL_SHADER_INFO* out_info, char* out_error);

YAPI const MATERIAL_SHADER_VALUE* material_shader_value_find(const MATERIAL_SHADER_INFO* info, const char* name);

/** @brief Converts numbers to what the shader reads, into the data of a material. */
YAPI void material_shader_value_write(const MATERIAL_SHADER_VALUE* value, const f64* numbers, void* data);
/** @brief Fills the data of a material with the defaults, and the rest with zeros. */
YAPI void material_shader_defaults_write(const MATERIAL_SHADER_INFO* info, void* data);

/**
 * @brief Puts a shader together. In the engine's text (template), a line with "// @material" is where the rest goes.
 * @param first_binding Of the material's textures in group 2, for draws one by one.
 * @param out_parts Which line is from where: MATERIAL_SHADER_PART_COUNT.
 * @return Text to be freed with yfree(), or 0 if the template has no such line.
 */
#define MATERIAL_SHADER_PART_COUNT 5
YAPI char* material_shader_assemble(
    const MATERIAL_SHADER_INFO* info, const char* template_name, const char* template_text, const char* common_name, const char* common_text,
    const char* author_name, const char* author_text, u32 first_binding, SHADER_SOURCE_PART out_parts[MATERIAL_SHADER_PART_COUNT]);
