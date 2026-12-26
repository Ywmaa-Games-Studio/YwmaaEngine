#pragma once
// 3D physics (docs/roadmap-physics.md). Meters, kilograms, seconds, Y up. A backend does the work, by default
// Jolt in the library physics_jolt, which is loaded when the first world is created.
//
// Worlds are independent of each other: there can be hundreds, and different threads may use different worlds at
// the same time. One world is used by one thread at a time. While it steps, it spreads its work over the job
// system by itself.
//
// Built with -Dphysics=none, these functions exist but do nothing: no world can be created.

#include "physics/yphysics_types.h"

#ifdef YPLATFORM_NONE
#define YPHYSICS_NONE 1
#endif

#define YPHYSICS_MAX_WORLDS 1024U

// Whether a backend was built. Doesn't load it.
YAPI b8 yphysics_is_available(void);

// False if there is no backend, or no memory or room for another world.
YAPI b8 yphysics_world_create(const YPHYSICS_WORLD_CONFIG* config, YPHYSICS_WORLD* out_world);
// Its bodies and shapes go with it.
YAPI void yphysics_world_destroy(YPHYSICS_WORLD world);
YAPI b8 yphysics_world_is_valid(YPHYSICS_WORLD world);

// Moves the world on by dt seconds: always the same number, such as 1/60. collision_steps splits it for more
// accuracy, usually 1. Returns E_YPHYSICS_STEP_FLAGS.
YAPI u32 yphysics_world_step(YPHYSICS_WORLD world, f32 dt, u32 collision_steps);
YAPI b8 yphysics_world_gravity_set(YPHYSICS_WORLD world, Vector3 gravity);
YAPI b8 yphysics_world_stats(YPHYSICS_WORLD world, YPHYSICS_WORLD_STATS* out_stats);

// One shape can be used by many bodies.
YAPI b8 yphysics_shape_create(YPHYSICS_WORLD world, const YPHYS_SHAPE_DESC* desc, YPHYS_SHAPE_HANDLE* out_shape);
// Bodies that have the shape keep it.
YAPI b8 yphysics_shape_destroy(YPHYSICS_WORLD world, YPHYS_SHAPE_HANDLE shape);

YAPI b8 yphysics_body_create(YPHYSICS_WORLD world, const YPHYS_BODY_DESC* desc, YPHYS_BODY_HANDLE* out_body);
YAPI b8 yphysics_body_destroy(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body);
YAPI b8 yphysics_body_is_valid(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body);
YAPI b8 yphysics_body_state_get(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, YPHYS_BODY_STATE* out_state);
// Puts it somewhere else at once, and wakes it up.
YAPI b8 yphysics_body_transform_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, Vector3 position, Quaternion rotation);
// False for a static body.
YAPI b8 yphysics_body_velocity_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, Vector3 linear, Vector3 angular);
YAPI b8 yphysics_body_user_data_get(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, u64* out_user_data);
