#pragma once

#include "systems/resource_system.h"

/**
 * @brief Creates and returns a mesh resource loader. Loading takes optional MESH_RESOURCE_PARAMS,
 * to get the skeleton of a skinned mesh.
 *
 * @return The newly created resource loader.
 */
YAPI RESOURCE_LOADER mesh_resource_loader_create(void);
