#pragma once
// 3D physics (docs/roadmap-physics.md). Meters, kilograms, seconds, Y up. A backend does the work, by default
// Jolt in the library physics_jolt, which is loaded when the first world is created.
//
// Worlds are independent of each other: there can be hundreds, and different threads may use different worlds at
// the same time. One world is used by one thread at a time, except for queries (rays, sweeps, overlaps): any number
// of threads can make them at once, while nobody steps or changes the world. While it steps, it spreads its work
// over the job system by itself.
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
// Gives a kinematic body the velocity that brings it there in the next step of dt seconds, so that it pushes others and
// carries what stands on it. Call it before every step: the velocity stays. False for other bodies.
YAPI b8 yphysics_body_move_to(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, Vector3 position, Quaternion rotation, f32 dt);
// These three wake a dynamic body up, and are false for others. Forces (N, Nm) last for the next step only.
YAPI b8 yphysics_body_force_add(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, Vector3 force, Vector3 torque);
// Changes its velocity at once (kg m/s).
YAPI b8 yphysics_body_impulse_add(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, Vector3 impulse, Vector3 angular_impulse);
// At a point in the world, which can also turn it.
YAPI b8 yphysics_body_impulse_add_at(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, Vector3 impulse, Vector3 point);
// False for a static body.
YAPI b8 yphysics_body_awake_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, b8 is_awake);
// See YPHYS_BODY_DESC. Exactly these bits, so with a mask of 0 it collides with nothing.
YAPI b8 yphysics_body_layers_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, u32 layer, u32 mask);
// The rest of YPHYS_BODY_DESC that can change while a body exists. They mean the same as there. All but the first and the last
// are false for a static body, and wake others up if it makes a difference.
YAPI b8 yphysics_body_material_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, f32 friction, f32 restitution);
YAPI b8 yphysics_body_damping_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, f32 linear, f32 angular);
YAPI b8 yphysics_body_gravity_factor_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, f32 factor);
// Only for a dynamic body.
YAPI b8 yphysics_body_mass_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, f32 mass);
YAPI b8 yphysics_body_continuous_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, b8 is_continuous);
YAPI b8 yphysics_body_never_sleeps_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, b8 never_sleeps);
YAPI b8 yphysics_body_reports_contacts_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, b8 reports_contacts);

// What touched in the last step, if one of the two is a sensor or has reports_contacts. One per pair, ordered by a and then b,
// so the same with any number of threads. Valid until the next step. Bodies that both sleep (or are static) aren't in it,
// though they still touch: only sensors never sleep.
YAPI u32 yphysics_contacts_get(YPHYSICS_WORLD world, const YPHYS_CONTACT** out_contacts);
// The bodies that didn't sleep after the last step, without sensors, in no particular order. For many: ask again with another
// `first` until there are less than max_bodies.
YAPI u32 yphysics_awake_bodies_get(YPHYSICS_WORLD world, u32 first, YPHYS_AWAKE_BODY* out_bodies, u32 max_bodies);

// Queries. They write up to max_hits hits, the nearest first and one per body, and return how many. If there are more,
// the farthest are left out, so 1 asks for the first hit, and is the fastest. They allocate nothing.
// filter can be 0. direction can have any length above 0; max_distance is in meters.
YAPI u32 yphysics_ray_cast(YPHYSICS_WORLD world, Vector3 origin, Vector3 direction, f32 max_distance, const YPHYS_QUERY_FILTER* filter, YPHYS_HIT* out_hits, u32 max_hits);
// Moves a shape along a line. Any shape without a mesh in it.
YAPI u32 yphysics_shape_cast(YPHYSICS_WORLD world, YPHYS_SHAPE_HANDLE shape, Vector3 position, Quaternion rotation, Vector3 direction, f32 max_distance, const YPHYS_QUERY_FILTER* filter, YPHYS_HIT* out_hits, u32 max_hits);
// What a shape touches, the deepest first. Any shape without a mesh in it.
YAPI u32 yphysics_overlap(YPHYSICS_WORLD world, YPHYS_SHAPE_HANDLE shape, Vector3 position, Quaternion rotation, const YPHYS_QUERY_FILTER* filter, YPHYS_HIT* out_hits, u32 max_hits);

// Characters. They move between steps, each with its own call, and the order of the calls matters. Call it before
// yphysics_world_step and after yphysics_body_move_to: then what they stand on carries them along exactly. Calling it
// several times for one of them replays its moves, while the rest of the world stands still.
YAPI b8 yphysics_character_create(YPHYSICS_WORLD world, const YPHYS_CHARACTER_DESC* desc, YPHYS_CHARACTER_HANDLE* out_character);
YAPI b8 yphysics_character_destroy(YPHYSICS_WORLD world, YPHYS_CHARACTER_HANDLE character);
YAPI b8 yphysics_character_is_valid(YPHYSICS_WORLD world, YPHYS_CHARACTER_HANDLE character);
// Everything but position and user_data. A larger one waits until there is room: YPHYS_CHARACTER_STATE.height.
YAPI b8 yphysics_character_settings_set(YPHYSICS_WORLD world, YPHYS_CHARACTER_HANDLE character, const YPHYS_CHARACTER_DESC* desc);
// Puts it somewhere else at once. If it is stuck in something there, the next move gets it out.
YAPI b8 yphysics_character_position_set(YPHYSICS_WORLD world, YPHYS_CHARACTER_HANDLE character, Vector3 position);
// Slides along walls, climbs steps, stays on the ground and pushes dynamic bodies. out_state can be 0.
YAPI b8 yphysics_character_move(YPHYSICS_WORLD world, YPHYS_CHARACTER_HANDLE character, const YPHYS_CHARACTER_MOVE* move, f32 dt, YPHYS_CHARACTER_STATE* out_state);
YAPI b8 yphysics_character_state_get(YPHYSICS_WORLD world, YPHYS_CHARACTER_HANDLE character, YPHYS_CHARACTER_STATE* out_state);
// Back to a state from before, such as what a server says. The same moves from there give the same result.
YAPI b8 yphysics_character_state_set(YPHYSICS_WORLD world, YPHYS_CHARACTER_HANDLE character, const YPHYS_CHARACTER_STATE* state);
// The body that sensors, rays and other bodies find. It belongs to the character: it can be ignored by a query, but not moved
// or destroyed.
YAPI b8 yphysics_character_body_get(YPHYSICS_WORLD world, YPHYS_CHARACTER_HANDLE character, YPHYS_BODY_HANDLE* out_body);

// The shapes of all bodies as lines, to see them: yphysics_debug.h draws them. box can be 0 for all of the world,
// otherwise only what is near it.
YAPI void yphysics_world_lines_get(YPHYSICS_WORLD world, const Extents3D* box, PFN_yphysics_line line, void* context);
// The same for a shape that no body needs to have. Its lines are those of a static body.
YAPI void yphysics_shape_lines_get(YPHYSICS_WORLD world, YPHYS_SHAPE_HANDLE shape, Vector3 position, Quaternion rotation, const Extents3D* box, PFN_yphysics_line line, void* context);

// True if the active physics backend was compiled with cross-platform determinism enabled.
YAPI b8 yphysics_is_deterministic(void);

// Binary snapshot of the world's simulation state (bodies, contacts, constraints, gravity, characters, and last-step contacts).
// If out_buffer is 0, queries the exact required byte size into *out_size and returns true.
// If out_buffer is non-zero, always writes exact required byte size into *out_size; returns false without overflowing if buffer_capacity < *out_size.
YAPI b8 yphysics_world_snapshot_save(YPHYSICS_WORLD world, void* out_buffer, u64 buffer_capacity, u64* out_size);
// Restores full world simulation state. Rejects invalid, truncated, or mismatched snapshots cleanly without mutating the world.
YAPI b8 yphysics_world_snapshot_restore(YPHYSICS_WORLD world, const void* buffer, u64 size);
// Computes a deterministic 64-bit FNV-1a hash of the world's snapshot state with zero caller buffer.
YAPI b8 yphysics_world_snapshot_hash(YPHYSICS_WORLD world, u64* out_hash);

// Pre-allocated snapshot ring buffer (zero steady-state allocations during save/restore/find).
YAPI b8 yphysics_snapshot_ring_create(u32 slot_count, u64 slot_capacity, YPHYS_SNAPSHOT_RING* out_ring);
YAPI void yphysics_snapshot_ring_destroy(YPHYS_SNAPSHOT_RING* ring);
YAPI b8 yphysics_snapshot_ring_save(YPHYS_SNAPSHOT_RING* ring, YPHYSICS_WORLD world, u64 tick, u64* out_size);
YAPI b8 yphysics_snapshot_ring_restore(const YPHYS_SNAPSHOT_RING* ring, YPHYSICS_WORLD world, u64 tick);
YAPI b8 yphysics_snapshot_ring_find(const YPHYS_SNAPSHOT_RING* ring, u64 tick, const void** out_data, u64* out_size);
