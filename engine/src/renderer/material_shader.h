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
//
// Light: without more, a surface gets realistic light (PBR). For another ready-made look, the file has a line such as
// "// @light toon", or the material a key (light = "toon"), which comes first. There are pbr, toon, blinn_phong and unlit, each a
// file in assets/shaders (light_*.wgsl) and written like an author's own:
//
//     // For each light that reaches the place. The results are added up.
//     fn light(l: light_input, s: surface) -> vec3f {
//         let bands = floor(max(dot(s.normal, l.direction), 0.0) * l.shadow * 3.0) / 3.0;
//         return s.albedo * l.color * bands * l.fade;
//     }
//     // Once, for the light from all around.
//     fn ambient(a: ambient_input, s: surface) -> vec3f {
//         return s.albedo * a.color;
//     }
//
// Colors are linear in both, also s.albedo. Both can have a third parameter, m: material_values. If a shader has only one of
// them, the other is that of the look. They can call light_<look>() and ambient_<look>() of every ready-made one, to add
// something to it. unlit has no light(), so it has no light_unlit().
//
// Movement: vertex() moves what is drawn, its shadow and where it can be picked, for wind or waves. It works in the world, and
// a line says how far it moves things at most, in meters: a number, one of the values, or both multiplied. The engine never
// lets it move them further, because what is drawn, and which shadows are drawn again, is decided with that distance. A
// material with a time in it draws its shadows again in every frame.
//
//     // @move_max strength * 2
//     fn vertex(in: vertex_input, m: material_values, v: ptr<function, vertex_result>) {
//         (*v).position.y += sin(in.position.x + in.time) * m.strength;
//     }
//
// Of the textures, only sample_<name>_level() and _grad() can be used there.
//
// Outlines: a line says how wide an outline is, in meters, in the same way: a number, one of the values, or both multiplied.
// The material's own "outline" key comes first, and without either there is none. It is black, has the material's
// outline_color, or outline() says for each place what color it has, as on the screen:
//
//     // @outline thickness * 0.5
//     fn outline(in: surface_input, m: material_values) -> vec3f {
//         return m.tint.rgb * 0.2;
//     }
//
// It follows vertex() and the holes of a cutout material. See-through materials (blend) have none.
//
// Pictures: a .y_picture.wgsl file has picture() instead of fragment(), and changes the whole picture instead of a surface. It
// has values and textures in the same way, and materials with it are for the PictureEffect component. A line says when it is
// drawn: "// @stage light" before bloom and tonemapping, with linear light that can be brighter than 1, or "// @stage display"
// afterwards, with colors as on the screen. Without one it is display. The UI is never changed.
//
//     // @stage display
//     fn picture(in: picture_input, m: material_values) -> vec3f {
//         let gray = dot(in.color, vec3f(0.3, 0.6, 0.1));
//         return mix(in.color, vec3f(gray), m.amount);
//     }
//
// picture_input is in assets/shaders/picture_common.wgsl. There are two more functions, for anywhere, also in branches:
// - picture_at(uv), the picture at another place;
// - picture_depth(uv), how far away what is seen there is, in meters.
// A shader for display that uses neither is put into tonemapping, and so costs no pass of its own if it is the first one.

#define MATERIAL_SHADER_MAX_VALUES 32
/** @brief Of one value: 16 vec4f. */
#define MATERIAL_SHADER_MAX_NUMBERS 64
#define MATERIAL_SHADER_ERROR_MAX 256

/** @brief Bits of material_flags, which follows the author's values. The lowest ones are for has_<name>(). Also in the shaders. */
#define MATERIAL_FLAG_BLEND 0x10000u
/** @brief The color of the outline is the material's own, and not what outline() says. */
#define MATERIAL_FLAG_OUTLINE_COLOR 0x20000u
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
    /** @brief Behind the struct: the color of the outline and how wide it is, as a vec4f. */
    u32 outline_offset;
    /** @brief Of all values, a multiple of 16. The numbers of the textures follow, for multi-draw. */
    u32 values_size;

    /** @brief The surface can change without anything else changing. */
    b8 uses_time;

    /** @brief It has a vertex(). */
    b8 has_vertex;
    /** @brief Of "@move_max": the index of the value in it, or INVALID_ID, and the number. */
    u32 move_value;
    f32 move_factor;

    /** @brief Of "@outline", in the same way. The number is 0 without such a line. */
    u32 outline_value;
    f32 outline_factor;
    /** @brief It has an outline(). */
    b8 has_outline_color;

    /** @brief Its "@light" line, MATERIAL_LOOK_PBR without one. */
    E_MATERIAL_LOOK look;
    // Functions of its own, and whether they want the material's values.
    b8 has_light, has_ambient;
    b8 light_takes_values, ambient_takes_values;
    /** @brief The looks it calls functions of, by bit. */
    u32 called_looks;

    /** @brief It has a picture(), and nothing of what surfaces have. */
    b8 is_picture;
    /** @brief Its "@stage" line: before bloom and tonemapping, not after. */
    b8 is_light_stage;
    b8 has_stage;
    /** @brief It calls picture_at() or picture_depth(). */
    b8 reads_picture, reads_depth;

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

/** @brief How far a material's vertex() can move things, in meters. 0 without one. */
YAPI f32 material_shader_move_max(const MATERIAL_SHADER_INFO* info, const void* data);

/** @brief How wide the outline is that the shader itself wants, in meters. 0 without one. */
YAPI f32 material_shader_outline_width(const MATERIAL_SHADER_INFO* info, const void* data);

/** @brief Whether it can be a part of tonemapping, because it only needs the color of the same place. */
YINLINE b8 material_shader_is_fusable(const MATERIAL_SHADER_INFO* info) {
    return info->is_picture && !info->is_light_stage && !info->reads_picture && !info->reads_depth;
}

/** @brief "toon", as in files. */
YAPI const char* material_look_name(E_MATERIAL_LOOK look);
/** @brief MATERIAL_LOOK_OF_SHADER if there is no such look. */
YAPI E_MATERIAL_LOOK material_look_find(const char* name);

typedef struct MATERIAL_SHADER_FILE {
    /** @brief For error messages. */
    const char* name;
    const char* text;
} MATERIAL_SHADER_FILE;

/** @brief What a shader is put together from. */
typedef struct MATERIAL_SHADER_FILES {
    /** @brief The engine's shader. A line with "// @material" is where the rest goes. */
    MATERIAL_SHADER_FILE engine;
    MATERIAL_SHADER_FILE common;
    MATERIAL_SHADER_FILE author;
    /** @brief Those that material_shader_looks_needed() says. */
    MATERIAL_SHADER_FILE looks[MATERIAL_LOOK_COUNT];
    /** @brief The material's, which comes before the one of its shader. */
    E_MATERIAL_LOOK look;
    /** @brief The engine's shader works out light. The one for shadows doesn't. */
    b8 is_lit;
} MATERIAL_SHADER_FILES;

/** @brief Bits of the looks whose files a shader needs. */
YAPI u32 material_shader_looks_needed(const MATERIAL_SHADER_INFO* info, E_MATERIAL_LOOK look, b8 is_lit);

/**
 * @brief Puts a shader together.
 * @param first_binding Of the material's textures in group 2, for draws one by one.
 * @param out_parts Which line is from where: up to SHADER_SOURCE_MAX_PARTS.
 * @return Text to be freed with yfree(), or 0 if the engine's shader has no place for it.
 */
YAPI char* material_shader_assemble(const MATERIAL_SHADER_INFO* info, const MATERIAL_SHADER_FILES* files, u32 first_binding,
                                    SHADER_SOURCE_PART out_parts[SHADER_SOURCE_MAX_PARTS], u32* out_part_count);
