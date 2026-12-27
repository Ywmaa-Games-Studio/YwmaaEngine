#pragma once
#include "defines.h"
#include "renderer/material_shader.h"
#include "renderer/renderer_types.inl"
#include "renderer/shader_source.h"

// The shaders of materials: each is an author's file (renderer/material_shader.h), compiled into the engine's shaders for
// the world, for shadows that need it (material_has_own_shadow()), and for picking if it has a vertex(). One with a picture()
// is compiled into a pass over the whole picture instead (renderer/picture_effects.h). Materials with the same file and look
// share one. The built-in one with its usual look is always there.
//
// A shader that is new or has changed gets a new version, which is only used once all of it works. Until then, and if it
// never does, the version before stays. A shader without any version is one that materials can't be drawn with, so
// material_system_drawn_get() has the default material for them.

#define MATERIAL_SHADERS_MAX 32
#define MATERIAL_SHADER_BUILTIN 0
#define MATERIAL_SHADER_BUILTIN_NAME "shader.builtin.material"
/** @brief For the built-in shader with another look. */
#define MATERIAL_SHADER_BUILTIN_PATH "shaders/builtin.y_shader.wgsl"

/** @brief Draws the shadows of a shader's materials one by one: shader.builtin.shadow_cutout or shadow_moved. */
typedef struct MATERIAL_SHADOW_SHADER {
    /** @brief In the shader system. INVALID_ID if none was needed yet. */
    u32 id;
    u16 light_space, view_position, time;
    u16 model, world;
    /** @brief Of the author's values. The textures follow. */
    u16 values;
} MATERIAL_SHADOW_SHADER;

/** @brief Draws objects with a vertex() for picking: shader.builtin.worldpick_moved. */
typedef struct MATERIAL_PICK_SHADER {
    /** @brief In the shader system. INVALID_ID if there is none. */
    u32 id;
    u16 projection, view, time;
    u16 model, id_color;
    u16 values;
} MATERIAL_PICK_SHADER;

/** @brief Draws an author's picture(): shader.builtin.picture, or shader.builtin.tonemap_picture. */
typedef struct MATERIAL_PICTURE_SHADER {
    /** @brief In the shader system. INVALID_ID if there is none. */
    u32 id;
    /** @brief Of the author's values. The textures follow. */
    u16 values;
    /** @brief INVALID_ID if there is none, as without PICTURE_DEPTH. */
    u16 depth;
    /** @brief One for each place in the order, because the picture that it reads is another one. Made when they are needed. */
    u32 instances[PICTURE_EFFECTS_MAX];
} MATERIAL_PICTURE_SHADER;

typedef struct MATERIAL_SHADER_VERSION {
    MATERIAL_SHADER_INFO info;
    /** @brief The WGSL, for shader_source_load(). The one for shadows is only compiled if a material needs it. */
    char world_source[SHADER_SOURCE_NAME_MAX];
    char shadow_source[SHADER_SOURCE_NAME_MAX];
    /** @brief Empty without a vertex(). */
    char pick_source[SHADER_SOURCE_NAME_MAX];
    /** @brief In the shader system. For draws one by one. */
    u32 world_shader;
    /** @brief Of the author's values. The textures follow. */
    u16 world_values_location;
    /** @brief [1] is for materials with holes, [0] for those that only have a vertex(). */
    MATERIAL_SHADOW_SHADER shadows[2];
    MATERIAL_PICK_SHADER pick;
    /** @brief Only with a picture(), which has none of the above. */
    char picture_source[SHADER_SOURCE_NAME_MAX];
    char tonemap_source[SHADER_SOURCE_NAME_MAX];
    /** @brief In a pass of its own. */
    MATERIAL_PICTURE_SHADER picture;
    /** @brief In the same one as tonemapping. Only for material_shader_is_fusable(). */
    MATERIAL_PICTURE_SHADER tonemap;
} MATERIAL_SHADER_VERSION;

/** @brief What a material's own shadow is drawn with. */
YINLINE const MATERIAL_SHADOW_SHADER* material_shadow_shader_get(const MATERIAL_SHADER_VERSION* version, u32 variant) {
    return &version->shadows[(variant & SHADER_VARIANT_CUTOUT) ? 1 : 0];
}

/**
 * @brief Loads the built-in shader. The world's view calls this before there are materials.
 * @param shadow_pass 0 if there are no shadows.
 */
b8 material_shaders_init(RENDERPASS* world_pass, RENDERPASS* shadow_pass);
/** @brief The view that finds out what is under the pointer says where it draws, or 0 when it is gone. */
void material_shaders_pick_pass_set(RENDERPASS* pick_pass);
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
/** @brief For another variant of a shader that the material has already. It is released in the same way. */
void material_shader_variant_acquire(u32 shader, u32 variant);
void material_shader_release(u32 shader, u32 variant);

/** @brief The version that is in use, or 0. */
const MATERIAL_SHADER_VERSION* material_shader_get(u32 shader);

/** @brief How a picture() is drawn: in a pass of its own, or together with tonemapping. 0 if it isn't made for that. */
MATERIAL_PICTURE_SHADER* material_picture_shader_get(u32 shader, b8 with_tonemapping);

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
