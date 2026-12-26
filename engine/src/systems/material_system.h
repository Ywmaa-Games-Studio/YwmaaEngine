#pragma once

#include "defines.h"

#include "resources/resource_types.h"

#define DEFAULT_MATERIAL_NAME "default"

typedef struct MATERIAL_SYSTEM_CONFIG {
    u32 max_material_count;
} MATERIAL_SYSTEM_CONFIG;

b8 material_system_init(u64* memory_requirement, void* state, void* config);
void material_system_shutdown(void* state);

/**
 * @brief Takes part in a material (systems/asset_system.h).
 * @param name "bricks" for res://materials/bricks.y_material, a path, or "asset://<ID>". For DEFAULT_MATERIAL_NAME the handle is unset.
 */
YAPI MATERIAL_HANDLE material_acquire(const char* name);
YAPI void material_release(MATERIAL_HANDLE handle);
/**
 * @brief The material, or 0 as long as it isn't loaded. Ask again each time: it is another one after its file changed.
 * material_system_drawn_get() has one to draw with, also for 0.
 */
YAPI MATERIAL* material_get(MATERIAL_HANDLE handle);

/** @brief As material_acquire(), but waits until it is loaded. 0 if that fails. For code that has only the name. */
YAPI MATERIAL* material_system_acquire(const char* name);
YAPI void material_system_release(const char* name);

YAPI MATERIAL* material_system_get_default(void);
/** @brief What the boxes have that stand where models are still loading. */
YAPI MATERIAL* material_system_get_placeholder(void);

/**
 * @brief Changes one of a material's values, such as "albedo" or "roughness": all numbers of a .y_material file, also those
 * of the material's own shader. Everything drawn with the material shows it from the next frame on.
 *
 * @param count How many numbers the value has.
 * @return False if the material has no such value.
 */
YAPI b8 material_system_value_set(MATERIAL* m, const char* name, const f32* numbers, u32 count);

/**
 * @brief Once per frame on the main thread, before what the Render Thread needs is copied: goes on with shaders that are new
 * or have changed, and sets their time.
 */
void material_system_update(void);

/** @brief What to draw with: the material, or the default one as long as the material's shader isn't there or is wrong. */
YAPI MATERIAL* material_system_drawn_get(MATERIAL* m);

/** @brief What shaders of materials get as the time, in seconds. It starts again every hour. */
f32 material_system_time_get(void);

/** @brief Changes when material_system_drawn_get() does, or where the values of a material are. */
YAPI u64 material_system_revision_get(void);

/**
 * @brief Uploads the values that changed, for multi-draw. Call it once per frame outside a renderpass, before the world is
 * drawn. Draws one by one get them with material_system_apply_instance() instead.
 */
YAPI b8 material_system_upload(void);

struct RENDER_EXTRACT_MATERIAL_SNAPSHOT;
/**
 * @brief Looks up the numbers of the textures again if they may have changed, and copies what is new in the values into dst.
 */
YAPI void material_system_extract_snapshot(struct RENDER_EXTRACT_MATERIAL_SNAPSHOT* dst);

struct RENDER_EYES;

/**
 * @brief Applies global-level data for the material shader id.
 * 
 * @param shader_id The identifier of the shader to apply globals for.
 * @param renderer_frame_number The renderer's current frame number.
 * @param eyes What the picture is seen from.
 * @param render_mode The render mode.
 * @return True on success; otherwise false.
 */
YAPI b8 material_system_apply_global(u32 shader_id, u64 renderer_frame_number, const struct RENDER_EYES* eyes, const Vector4* ambient_color, u32 render_mode);

/**
 * @brief Updates the active directional cascaded shadow map state used by material_system_apply_global().
 */
YAPI void material_system_shadow_state_set(const Matrice4* light_spaces, const Vector4* shadow_windows, const Vector4* cascade_splits, TEXTURE_MAP* shadow_map);

/**
 * @brief Updates the active skybox IBL cubemaps used in material_system_apply_global().
 */
YAPI void material_system_ibl_maps_set(TEXTURE_MAP* env_cubemap, TEXTURE_MAP* irradiance_map, TEXTURE_MAP* prefilter_map);

/**
 * @brief Applies instance-level material data for the given material.
 *
 * @param m A pointer to the material to be applied.
 * @param needs_update Indicates if material internals require updating, or if they should just be bound.
 * @return True on success; otherwise false.
 */
YAPI b8 material_system_apply_instance(MATERIAL* m, b8 needs_update);

/**
 * @brief Changes when something does that the holes in shadows depend on: a value, a shader, or the time if a shader uses it.
 * Then all shadows have to be drawn again.
 */
YAPI u64 material_system_shadow_revision_get(void);

/**
 * @brief Applies what all materials with a shader have in common in shadows with holes. Its shadow shader has to be in use
 * (systems/material_shader_system.h), here and below.
 */
b8 material_system_apply_shadow_global(u32 material_shader, const Matrice4* light_space, Vector3 view_position);

/**
 * @brief Applies a cutout material for drawing the shadow of an object.
 * @param to_light From the object to the light, for light_space.
 * @param model From the object to the world.
 * @return False if that failed, and the caster can't be drawn.
 */
b8 material_system_apply_shadow(MATERIAL* m, u64 renderer_frame_number, const Matrice4* to_light, const Matrice4* model);

/**
 * @brief Applies local-level material data (typically just model matrix).
 *
 * @param m A pointer to the material to be applied.
 * @param model A constant pointer to the model matrix to be applied.
 * @return True on success; otherwise false.
 */
YAPI b8 material_system_apply_local(MATERIAL* m, const Matrice4* model);

struct RHI_MDI_WORLD_GLOBALS;

/**
 * @brief Populates per-frame global lighting, shadow, and IBL state for bindless Multi-Draw Indirect.
 */
YAPI void material_system_world_globals_get(
    const struct RENDER_EYES* eyes,
    const Vector4* ambient_color,
    u32 render_mode,
    struct RHI_MDI_WORLD_GLOBALS* out_globals);
