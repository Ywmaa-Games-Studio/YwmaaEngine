#pragma once
// Loads skies: .y_sky files (core/ytext.h), which name the six pictures of a sky. They are seen from inside, and all have
// the same size.
//
//     !version = 1
//     id = "4c6e6d1c-0a5e-4a53-9a7e-0d2f5f1c8a11"
//     back = @ext(1)
//     down = @ext(2)
//     front = @ext(3)
//     left = @ext(4)
//     right = @ext(5)
//     up = @ext(6)
//
//     [ext_resource]
//     1 = { id = "b9b0a0d2-bb52-405f-a310-2247f6783d49", path = "res://textures/clouds_back.jpg" }
//     ...

#include "systems/resource_system.h"

RESOURCE_LOADER sky_resource_loader_create(void);
