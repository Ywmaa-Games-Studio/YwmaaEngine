#pragma once

#include "systems/resource_system.h"

RESOURCE_LOADER image_resource_loader_create(void);

/** @brief True if some of an image is see-through. Reads the whole image, unless the app came with a compressed one. */
b8 image_resource_has_transparency(const char* name);
