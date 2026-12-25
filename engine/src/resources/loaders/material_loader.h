#pragma once

#include "resources/resource_types.h"
#include "systems/resource_system.h"

RESOURCE_LOADER material_resource_loader_create(void);

/**
 * @brief Writes a material as a .y_material file (core/ytext.h), without the values that are the defaults. Textures are
 * written by their names. For what importers make of models: files of an author refer to textures with [ext_resource].
 */
b8 material_config_save(const MATERIAL_CONFIG* config, const char* path);
