#pragma once
#include "defines.h"
#include "renderer/material_shader.h"
#include "renderer/renderer_types.inl"
#include "renderer/shader_source.h"

// The shaders of materials: each is an author's file (renderer/material_shader.h), compiled into the engine's shaders for
// the world and for shadows with holes. Materials with the same file and look share one. The built-in one with its usual look
// is always there.
//
// A shader that is new or has changed gets a new version, which is only used once all of it works. Until then, and if it
// never does, the version before stays. A shader without any version is one that materials can't be drawn with, so
// material_system_drawn_get() has the default material for them.

#define MATERIAL_SHADERS_MAX 32
#define MATERIAL_SHADER_BUILTIN 0
#define MATERIAL_SHADER_BUILTIN_NAME "shader.builtin.material"
/** @brief For the built-in shader with another look. */
#define MATERIAL_SHADER_BUILTIN_PATH "shaders/builtin.y_shader.wgsl"

/** @brief Where shader.builtin.shadow_cutout has its uniforms. The same for all materials. */
typedef struct MATERIAL_SHADOW_LOCATIONS {
    u16 light_space, view_position, time;
    u16 model, world;
} MATERIAL_SHADOW_LOCATIONS;

typedef struct MATERIAL_SHADER_VERSION {
    MATERIAL_SHADER_INFO info;
    /** @brief The WGSL, for shader_source_load(). The one for shadows is only compiled if a material has holes. */
    char world_source[SHADER_SOURCE_NAME_MAX];
    char shadow_source[SHADER_SOURCE_NAME_MAX];
    /** @brief In the shader system. For draws one by one. */
    u32 world_shader;
    /** @brief The same for shadows with holes. INVALID_ID if none was needed yet. */
    u32 shadow_shader;
    // Of the author's values. The textures follow.
    u16 world_values_location;
    u16 shadow_values_location;
    MATERIAL_SHADOW_LOCATIONS shadow_locations;
} MATERIAL_SHADER_VERSION;

/**
 * @brief Loads the built-in shader. The world's view calls this before there are materials.
 * @param shadow_pass 0 if there are no shadows.
 */
b8 material_shaders_init(RENDERPASS* world_pass, RENDERPASS* shadow_pass);
/** @brief The material system calls this after its materials are gone. */
void material_shaders_shutdown(void);

/**
 * @brief Gets a shader for one more material.
 * @param path Of the author's file, "res://...". If it is missing or wrong, that is logged, and the shader has no version.
 * @param look The material's, which comes before the one that the file says.
 * @param variant E_SHADER_VARIANT bits that the material needs.
 * @return INVALID_ID if there are too many.
 */
u32 material_shader_acquire(const char* path, E_MATERIAL_LOOK look, u32 variant);
void material_shader_release(u32 shader, u32 variant);

/** @brief The version that is in use, or 0. */
const MATERIAL_SHADER_VERSION* material_shader_get(u32 shader);

/** @brief Whether materials with this variant can be drawn. Starts making what is missing. */
E_RHI_SHADER_STATUS material_shader_status_get(u32 shader, u32 variant);

/**
 * @brief Once per frame, outside a renderpass: goes on with new versions.
 * @return Bits of the shaders whose new version can be used. material_shader_swap() has to be called for each.
 */
u32 material_shaders_update(void);
/** @brief Destroys the old version and uses the new one. No material may have anything of the old one anymore. */
void material_shader_swap(u32 shader);

/**
 * @brief Reads a shader's file again. On desktops that also happens by itself when the file changes.
 * @return False if no material uses this file.
 */
YAPI b8 material_shader_reload(const char* path);
