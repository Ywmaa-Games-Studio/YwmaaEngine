#pragma once

#include "resources/resource_types.h"
#include "systems/resource_system.h"

/**
 * A .y_material file (core/ytext.h). Everything may be left out:
 *
 *     albedo = [1.0, 1.0, 1.0, 1.0]     # as on the screen (sRGB). Values are multiplied with their texture
 *     albedo_map = @ext(1)              # or a text with the name of a texture
 *     metallic = 0.0                    # 1.0 if there is a metallic_roughness_map
 *     roughness = 1.0
 *     metallic_roughness_map = @ext(2)  # as in glTF: roughness in green, metallic in blue
 *     roughness_range = [0.0, 1.0]      # what black and white in it mean. [1.0, 0.25] reads a specular map
 *     normal_map = @ext(3)
 *     normal_scale = 1.0
 *     occlusion_map = @ext(2)           # in red. The same texture as metallic_roughness_map costs nothing more
 *     occlusion = 1.0
 *     emissive = [0.0, 0.0, 0.0]        # white if there is an emissive_map
 *     emissive_map = @ext(4)
 *     emissive_strength = 1.0
 *     light = "pbr"                     # how light falls on it: pbr, toon, blinn_phong or unlit
 *     alpha = "opaque"                  # opaque, cutout or blend
 *     alpha_cutoff = 0.5
 *     double_sided = false
 *     outline = 0.02                    # how wide its outline is, in meters. Without it, what its shader says, or none
 *     outline_color = [0.0, 0.0, 0.0]   # as on the screen. Without it, what its shader says, or black
 *
 * With a shader of its own (renderer/material_shader.h), a material has light, alpha, alpha_cutoff, double_sided and both
 * for the outline as above, and the values and textures that its shader declares. Those it leaves out have the shader's defaults:
 *
 *     shader = "res://shaders/water.y_shader.wgsl"  # or @ext(1)
 *     tint = [0.1, 0.3, 0.4, 1.0]                   # lists for vectors, matrices (by column) and arrays
 *     is_calm = true                                # 1 for a number
 *     ripples = @ext(2)
 */

RESOURCE_LOADER material_resource_loader_create(void);

/**
 * @brief Another text in place of what is in a .y_material file, for an editor that shows changes before they are saved. It counts
 * from the next time that the material is loaded: asset_system_reload(). The file stays as it is.
 * @param path Of the file, "res://materials/bricks.y_material".
 * @param text Copied. 0: the file counts again.
 */
YAPI void material_file_text_set(const char* path, const char* text);

/** @brief What a material without any lines is like. It has no name and no shader. */
YAPI MATERIAL_CONFIG material_config_default(void);

/** @brief Whether it has a shader of its own, not one of the engine's. */
YAPI b8 material_config_is_custom(const MATERIAL_CONFIG* config);
/** @brief Copies also what it points to. Free it with material_config_free() and then yfree(). */
MATERIAL_CONFIG* material_config_copy(const MATERIAL_CONFIG* config);
/** @brief Changes a value for the material's own shader, or adds it. */
void material_config_custom_value_set(MATERIAL_CONFIG* config, const char* name, const f64* numbers, u32 count);
/** @brief Frees what it points to. */
void material_config_free(MATERIAL_CONFIG* config);

/**
 * @brief Writes a material as a .y_material file, without the values that are the defaults. Textures are written by their
 * names. For what importers make of models: files of an author refer to textures with [ext_resource].
 */
b8 material_config_save(const MATERIAL_CONFIG* config, const char* path);
