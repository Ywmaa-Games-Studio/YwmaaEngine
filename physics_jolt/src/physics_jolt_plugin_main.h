#pragma once
// Jolt Physics as the plugin "physics_jolt" (physics/yphysics.h). The library's only entry point.

#include "defines.h"

#ifdef __cplusplus
extern "C" {
#endif

// Fills a YPHYSICS_PLUGIN.
YAPI b8 physics_jolt_create(void* out_interface);

#ifdef __cplusplus
}
#endif
