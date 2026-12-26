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
 *     alpha = "opaque"                  # opaque, cutout or blend
 *     alpha_cutoff = 0.5
 *     double_sided = false
 *     shader = "shader.builtin.material"
 */

RESOURCE_LOADER material_resource_loader_create(void);

/** @brief What a material without any lines is like. It has no name and no shader. */
YAPI MATERIAL_CONFIG material_config_default(void);

/**
 * @brief Writes a material as a .y_material file, without the values that are the defaults. Textures are written by their
 * names. For what importers make of models: files of an author refer to textures with [ext_resource].
 */
b8 material_config_save(const MATERIAL_CONFIG* config, const char* path);
