#include "physics/yphysics.h"

#ifdef YPHYSICS_NONE

b8 yphysics_is_available(void) { return false; }
b8 yphysics_world_create(const YPHYSICS_WORLD_CONFIG* config, YPHYSICS_WORLD* out_world) {
    (void)config;
    if (out_world) *out_world = (YPHYSICS_WORLD){0};
    return false;
}
void yphysics_world_destroy(YPHYSICS_WORLD world) { (void)world; }
b8 yphysics_world_is_valid(YPHYSICS_WORLD world) { (void)world; return false; }
u32 yphysics_world_step(YPHYSICS_WORLD world, f32 dt, u32 collision_steps) {
    (void)world; (void)dt; (void)collision_steps;
    return YPHYSICS_STEP_FAILED;
}
b8 yphysics_world_gravity_set(YPHYSICS_WORLD world, Vector3 gravity) { (void)world; (void)gravity; return false; }
b8 yphysics_world_stats(YPHYSICS_WORLD world, YPHYSICS_WORLD_STATS* out_stats) {
    (void)world;
    if (out_stats) *out_stats = (YPHYSICS_WORLD_STATS){0};
    return false;
}
b8 yphysics_shape_create(YPHYSICS_WORLD world, const YPHYS_SHAPE_DESC* desc, YPHYS_SHAPE_HANDLE* out_shape) {
    (void)world; (void)desc;
    if (out_shape) *out_shape = (YPHYS_SHAPE_HANDLE){0};
    return false;
}
b8 yphysics_shape_destroy(YPHYSICS_WORLD world, YPHYS_SHAPE_HANDLE shape) { (void)world; (void)shape; return false; }
b8 yphysics_body_create(YPHYSICS_WORLD world, const YPHYS_BODY_DESC* desc, YPHYS_BODY_HANDLE* out_body) {
    (void)world; (void)desc;
    if (out_body) *out_body = (YPHYS_BODY_HANDLE){0};
    return false;
}
b8 yphysics_body_destroy(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body) { (void)world; (void)body; return false; }
b8 yphysics_body_is_valid(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body) { (void)world; (void)body; return false; }
b8 yphysics_body_state_get(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, YPHYS_BODY_STATE* out_state) {
    (void)world; (void)body;
    if (out_state) *out_state = (YPHYS_BODY_STATE){0};
    return false;
}
b8 yphysics_body_transform_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, Vector3 position, Quaternion rotation) {
    (void)world; (void)body; (void)position; (void)rotation;
    return false;
}
b8 yphysics_body_velocity_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, Vector3 linear, Vector3 angular) {
    (void)world; (void)body; (void)linear; (void)angular;
    return false;
}
b8 yphysics_body_user_data_get(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, u64* out_user_data) {
    (void)world; (void)body;
    if (out_user_data) *out_user_data = 0;
    return false;
}
b8 yphysics_body_move_to(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, Vector3 position, Quaternion rotation, f32 dt) {
    (void)world; (void)body; (void)position; (void)rotation; (void)dt;
    return false;
}
b8 yphysics_body_force_add(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, Vector3 force, Vector3 torque) {
    (void)world; (void)body; (void)force; (void)torque;
    return false;
}
b8 yphysics_body_impulse_add(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, Vector3 impulse, Vector3 angular_impulse) {
    (void)world; (void)body; (void)impulse; (void)angular_impulse;
    return false;
}
b8 yphysics_body_impulse_add_at(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, Vector3 impulse, Vector3 point) {
    (void)world; (void)body; (void)impulse; (void)point;
    return false;
}
b8 yphysics_body_awake_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, b8 is_awake) { (void)world; (void)body; (void)is_awake; return false; }
b8 yphysics_body_layers_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, u32 layer, u32 mask) {
    (void)world; (void)body; (void)layer; (void)mask;
    return false;
}
b8 yphysics_body_material_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, f32 friction, f32 restitution) {
    (void)world; (void)body; (void)friction; (void)restitution;
    return false;
}
b8 yphysics_body_damping_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, f32 linear, f32 angular) {
    (void)world; (void)body; (void)linear; (void)angular;
    return false;
}
b8 yphysics_body_gravity_factor_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, f32 factor) {
    (void)world; (void)body; (void)factor;
    return false;
}
b8 yphysics_body_mass_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, f32 mass) {
    (void)world; (void)body; (void)mass;
    return false;
}
b8 yphysics_body_continuous_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, b8 is_continuous) {
    (void)world; (void)body; (void)is_continuous;
    return false;
}
b8 yphysics_body_never_sleeps_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, b8 never_sleeps) {
    (void)world; (void)body; (void)never_sleeps;
    return false;
}
b8 yphysics_body_reports_contacts_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, b8 reports_contacts) {
    (void)world; (void)body; (void)reports_contacts;
    return false;
}
u32 yphysics_contacts_get(YPHYSICS_WORLD world, const YPHYS_CONTACT** out_contacts) {
    (void)world;
    if (out_contacts) *out_contacts = 0;
    return 0;
}
u32 yphysics_awake_bodies_get(YPHYSICS_WORLD world, u32 first, YPHYS_AWAKE_BODY* out_bodies, u32 max_bodies) {
    (void)world; (void)first; (void)out_bodies; (void)max_bodies;
    return 0;
}
u32 yphysics_ray_cast(YPHYSICS_WORLD world, Vector3 origin, Vector3 direction, f32 max_distance, const YPHYS_QUERY_FILTER* filter, YPHYS_HIT* out_hits, u32 max_hits) {
    (void)world; (void)origin; (void)direction; (void)max_distance; (void)filter; (void)out_hits; (void)max_hits;
    return 0;
}
u32 yphysics_shape_cast(YPHYSICS_WORLD world, YPHYS_SHAPE_HANDLE shape, Vector3 position, Quaternion rotation, Vector3 direction, f32 max_distance, const YPHYS_QUERY_FILTER* filter, YPHYS_HIT* out_hits, u32 max_hits) {
    (void)world; (void)shape; (void)position; (void)rotation; (void)direction; (void)max_distance; (void)filter; (void)out_hits; (void)max_hits;
    return 0;
}
u32 yphysics_overlap(YPHYSICS_WORLD world, YPHYS_SHAPE_HANDLE shape, Vector3 position, Quaternion rotation, const YPHYS_QUERY_FILTER* filter, YPHYS_HIT* out_hits, u32 max_hits) {
    (void)world; (void)shape; (void)position; (void)rotation; (void)filter; (void)out_hits; (void)max_hits;
    return 0;
}
b8 yphysics_character_create(YPHYSICS_WORLD world, const YPHYS_CHARACTER_DESC* desc, YPHYS_CHARACTER_HANDLE* out_character) {
    (void)world; (void)desc;
    if (out_character) *out_character = (YPHYS_CHARACTER_HANDLE){0};
    return false;
}
b8 yphysics_character_destroy(YPHYSICS_WORLD world, YPHYS_CHARACTER_HANDLE character) { (void)world; (void)character; return false; }
b8 yphysics_character_is_valid(YPHYSICS_WORLD world, YPHYS_CHARACTER_HANDLE character) { (void)world; (void)character; return false; }
b8 yphysics_character_settings_set(YPHYSICS_WORLD world, YPHYS_CHARACTER_HANDLE character, const YPHYS_CHARACTER_DESC* desc) { (void)world; (void)character; (void)desc; return false; }
b8 yphysics_character_position_set(YPHYSICS_WORLD world, YPHYS_CHARACTER_HANDLE character, Vector3 position) { (void)world; (void)character; (void)position; return false; }
b8 yphysics_character_move(YPHYSICS_WORLD world, YPHYS_CHARACTER_HANDLE character, const YPHYS_CHARACTER_MOVE* move, f32 dt, YPHYS_CHARACTER_STATE* out_state) {
    (void)world; (void)character; (void)move; (void)dt;
    if (out_state) *out_state = (YPHYS_CHARACTER_STATE){0};
    return false;
}
b8 yphysics_character_state_get(YPHYSICS_WORLD world, YPHYS_CHARACTER_HANDLE character, YPHYS_CHARACTER_STATE* out_state) {
    (void)world; (void)character;
    if (out_state) *out_state = (YPHYS_CHARACTER_STATE){0};
    return false;
}
b8 yphysics_character_state_set(YPHYSICS_WORLD world, YPHYS_CHARACTER_HANDLE character, const YPHYS_CHARACTER_STATE* state) { (void)world; (void)character; (void)state; return false; }
b8 yphysics_character_body_get(YPHYSICS_WORLD world, YPHYS_CHARACTER_HANDLE character, YPHYS_BODY_HANDLE* out_body) {
    (void)world; (void)character;
    if (out_body) *out_body = (YPHYS_BODY_HANDLE){0};
    return false;
}
void yphysics_world_lines_get(YPHYSICS_WORLD world, const Extents3D* box, PFN_yphysics_line line, void* context) {
    (void)world; (void)box; (void)line; (void)context;
}
void yphysics_shape_lines_get(YPHYSICS_WORLD world, YPHYS_SHAPE_HANDLE shape, Vector3 position, Quaternion rotation, const Extents3D* box, PFN_yphysics_line line, void* context) {
    (void)world; (void)shape; (void)position; (void)rotation; (void)box; (void)line; (void)context;
}
b8 yphysics_is_deterministic(void) { return false; }
b8 yphysics_world_snapshot_save(YPHYSICS_WORLD world, void* out_buffer, u64 buffer_capacity, u64* out_size) {
    (void)world; (void)out_buffer; (void)buffer_capacity;
    if (out_size) *out_size = 0;
    return false;
}
b8 yphysics_world_snapshot_restore(YPHYSICS_WORLD world, const void* buffer, u64 size) {
    (void)world; (void)buffer; (void)size;
    return false;
}
b8 yphysics_world_snapshot_hash(YPHYSICS_WORLD world, u64* out_hash) {
    (void)world;
    if (out_hash) *out_hash = 0;
    return false;
}
b8 yphysics_snapshot_ring_create(u32 slot_count, u64 slot_capacity, YPHYS_SNAPSHOT_RING* out_ring) {
    (void)slot_count; (void)slot_capacity;
    if (out_ring) *out_ring = (YPHYS_SNAPSHOT_RING){0};
    return false;
}
void yphysics_snapshot_ring_destroy(YPHYS_SNAPSHOT_RING* ring) {
    if (ring) *ring = (YPHYS_SNAPSHOT_RING){0};
}
b8 yphysics_snapshot_ring_save(YPHYS_SNAPSHOT_RING* ring, YPHYSICS_WORLD world, u64 tick, u64* out_size) {
    (void)ring; (void)world; (void)tick;
    if (out_size) *out_size = 0;
    return false;
}
b8 yphysics_snapshot_ring_restore(const YPHYS_SNAPSHOT_RING* ring, YPHYSICS_WORLD world, u64 tick) {
    (void)ring; (void)world; (void)tick;
    return false;
}
b8 yphysics_snapshot_ring_find(const YPHYS_SNAPSHOT_RING* ring, u64 tick, const void** out_data, u64* out_size) {
    (void)ring; (void)tick;
    if (out_data) *out_data = 0;
    if (out_size) *out_size = 0;
    return false;
}

#else

#include "core/logger.h"
#include "core/plugin_loader.h"
#include "core/ymemory.h"
#include "math/ymath.h"

#include <math.h>
#include <stdatomic.h>
#include <stdint.h>

#define DEFAULT_PLUGIN "physics_jolt"

// Only finds worlds by their handles. What a world consists of is its own, so worlds don't share anything here.
typedef struct WORLD_SLOT {
    _Atomic u32 generation;  // odd while the world exists
    _Atomic b8 is_taken;
    void* world;
    const YPHYSICS_PLUGIN* plugin;
} WORLD_SLOT;

static WORLD_SLOT slots[YPHYSICS_MAX_WORLDS];

static YPHYSICS_PLUGIN default_plugin;
static _Atomic b8 default_plugin_is_loaded;
static atomic_flag default_plugin_lock = ATOMIC_FLAG_INIT;

static b8 plugin_check(const YPHYSICS_PLUGIN* plugin) {
    if (plugin->version == YPHYSICS_PLUGIN_VERSION) return true;
    PRINT_ERROR("Physics plugin '%s' has version %u, but %u is needed.", plugin->name ? plugin->name : "?", plugin->version, YPHYSICS_PLUGIN_VERSION);
    return false;
}

static const YPHYSICS_PLUGIN* default_plugin_get(void) {
    if (atomic_load_explicit(&default_plugin_is_loaded, memory_order_acquire)) return &default_plugin;
    // Two threads may create the first world at the same time.
    while (atomic_flag_test_and_set_explicit(&default_plugin_lock, memory_order_acquire)) {
    }
    b8 is_loaded = atomic_load_explicit(&default_plugin_is_loaded, memory_order_relaxed);
    if (!is_loaded) {
        is_loaded = plugin_create_interface(DEFAULT_PLUGIN, &default_plugin, sizeof(YPHYSICS_PLUGIN)) && plugin_check(&default_plugin);
        atomic_store_explicit(&default_plugin_is_loaded, is_loaded, memory_order_release);
    }
    atomic_flag_clear_explicit(&default_plugin_lock, memory_order_release);
    return is_loaded ? &default_plugin : 0;
}

static WORLD_SLOT* slot_find(YPHYSICS_WORLD world) {
    if (world.index >= YPHYSICS_MAX_WORLDS || !(world.generation & 1U)) return 0;
    WORLD_SLOT* slot = &slots[world.index];
    return atomic_load_explicit(&slot->generation, memory_order_acquire) == world.generation ? slot : 0;
}

b8 yphysics_is_available(void) {
    return true;
}

b8 yphysics_world_create(const YPHYSICS_WORLD_CONFIG* config, YPHYSICS_WORLD* out_world) {
    if (!out_world) return false;
    *out_world = (YPHYSICS_WORLD){0};

    YPHYSICS_WORLD_CONFIG filled = config ? *config : (YPHYSICS_WORLD_CONFIG){0};
    if (!filled.plugin) {
        filled.plugin = default_plugin_get();
    } else if (!plugin_check(filled.plugin)) {
        return false;
    }
    if (!filled.plugin) return false;
    if (!filled.has_gravity) filled.gravity = (Vector3){.x = 0.0f, .y = -9.81f, .z = 0.0f};
    if (!filled.max_bodies) filled.max_bodies = 1024;
    if (!filled.max_shapes) filled.max_shapes = filled.max_bodies;
    if (!filled.max_body_pairs) filled.max_body_pairs = filled.max_bodies * 4;
    if (!filled.max_contact_constraints) filled.max_contact_constraints = filled.max_bodies * 2;

    for (u32 i = 0; i < YPHYSICS_MAX_WORLDS; ++i) {
        WORLD_SLOT* slot = &slots[i];
        if (atomic_exchange_explicit(&slot->is_taken, true, memory_order_acquire)) continue;
        slot->world = filled.plugin->world_create(&filled);
        if (!slot->world) {
            atomic_store_explicit(&slot->is_taken, false, memory_order_release);
            return false;
        }
        slot->plugin = filled.plugin;
        out_world->index = i;
        out_world->generation = atomic_fetch_add_explicit(&slot->generation, 1U, memory_order_release) + 1U;
        return true;
    }
    PRINT_ERROR("Can't create a physics world: there are %u already.", YPHYSICS_MAX_WORLDS);
    return false;
}

void yphysics_world_destroy(YPHYSICS_WORLD world) {
    WORLD_SLOT* slot = slot_find(world);
    if (!slot) return;
    atomic_fetch_add_explicit(&slot->generation, 1U, memory_order_acq_rel);
    slot->plugin->world_destroy(slot->world);
    slot->world = 0;
    slot->plugin = 0;
    atomic_store_explicit(&slot->is_taken, false, memory_order_release);
}

b8 yphysics_world_is_valid(YPHYSICS_WORLD world) {
    return slot_find(world) != 0;
}

u32 yphysics_world_step(YPHYSICS_WORLD world, f32 dt, u32 collision_steps) {
    WORLD_SLOT* slot = slot_find(world);
    if (!slot || !(dt > 0.0f)) return YPHYSICS_STEP_FAILED;
    return slot->plugin->world_step(slot->world, dt, collision_steps ? collision_steps : 1U);
}

b8 yphysics_world_gravity_set(YPHYSICS_WORLD world, Vector3 gravity) {
    WORLD_SLOT* slot = slot_find(world);
    if (!slot) return false;
    slot->plugin->world_gravity_set(slot->world, gravity);
    return true;
}

b8 yphysics_world_stats(YPHYSICS_WORLD world, YPHYSICS_WORLD_STATS* out_stats) {
    if (!out_stats) return false;
    *out_stats = (YPHYSICS_WORLD_STATS){0};
    WORLD_SLOT* slot = slot_find(world);
    if (!slot) return false;
    slot->plugin->world_stats(slot->world, out_stats);
    return true;
}

b8 yphysics_shape_create(YPHYSICS_WORLD world, const YPHYS_SHAPE_DESC* desc, YPHYS_SHAPE_HANDLE* out_shape) {
    if (!out_shape) return false;
    *out_shape = (YPHYS_SHAPE_HANDLE){0};
    WORLD_SLOT* slot = slot_find(world);
    return slot && desc && slot->plugin->shape_create(slot->world, desc, out_shape);
}

b8 yphysics_shape_destroy(YPHYSICS_WORLD world, YPHYS_SHAPE_HANDLE shape) {
    WORLD_SLOT* slot = slot_find(world);
    return slot && slot->plugin->shape_destroy(slot->world, shape);
}

b8 yphysics_body_create(YPHYSICS_WORLD world, const YPHYS_BODY_DESC* desc, YPHYS_BODY_HANDLE* out_body) {
    if (!out_body) return false;
    *out_body = (YPHYS_BODY_HANDLE){0};
    WORLD_SLOT* slot = slot_find(world);
    return slot && desc && slot->plugin->body_create(slot->world, desc, out_body);
}

b8 yphysics_body_destroy(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body) {
    WORLD_SLOT* slot = slot_find(world);
    return slot && slot->plugin->body_destroy(slot->world, body);
}

b8 yphysics_body_is_valid(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body) {
    WORLD_SLOT* slot = slot_find(world);
    return slot && slot->plugin->body_is_valid(slot->world, body);
}

b8 yphysics_body_state_get(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, YPHYS_BODY_STATE* out_state) {
    if (!out_state) return false;
    *out_state = (YPHYS_BODY_STATE){0};
    WORLD_SLOT* slot = slot_find(world);
    return slot && slot->plugin->body_state_get(slot->world, body, out_state);
}

b8 yphysics_body_transform_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, Vector3 position, Quaternion rotation) {
    WORLD_SLOT* slot = slot_find(world);
    return slot && slot->plugin->body_transform_set(slot->world, body, position, rotation);
}

b8 yphysics_body_velocity_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, Vector3 linear, Vector3 angular) {
    WORLD_SLOT* slot = slot_find(world);
    return slot && slot->plugin->body_velocity_set(slot->world, body, linear, angular);
}

b8 yphysics_body_user_data_get(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, u64* out_user_data) {
    if (!out_user_data) return false;
    *out_user_data = 0;
    WORLD_SLOT* slot = slot_find(world);
    return slot && slot->plugin->body_user_data_get(slot->world, body, out_user_data);
}

b8 yphysics_body_move_to(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, Vector3 position, Quaternion rotation, f32 dt) {
    WORLD_SLOT* slot = slot_find(world);
    return slot && dt > 0.0f && slot->plugin->body_move_to(slot->world, body, position, rotation, dt);
}

b8 yphysics_body_force_add(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, Vector3 force, Vector3 torque) {
    WORLD_SLOT* slot = slot_find(world);
    return slot && slot->plugin->body_force_add(slot->world, body, force, torque);
}

b8 yphysics_body_impulse_add(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, Vector3 impulse, Vector3 angular_impulse) {
    WORLD_SLOT* slot = slot_find(world);
    return slot && slot->plugin->body_impulse_add(slot->world, body, impulse, angular_impulse);
}

b8 yphysics_body_impulse_add_at(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, Vector3 impulse, Vector3 point) {
    WORLD_SLOT* slot = slot_find(world);
    return slot && slot->plugin->body_impulse_add_at(slot->world, body, impulse, point);
}

b8 yphysics_body_awake_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, b8 is_awake) {
    WORLD_SLOT* slot = slot_find(world);
    return slot && slot->plugin->body_awake_set(slot->world, body, is_awake);
}

b8 yphysics_body_layers_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, u32 layer, u32 mask) {
    WORLD_SLOT* slot = slot_find(world);
    return slot && slot->plugin->body_layers_set(slot->world, body, layer, mask);
}

b8 yphysics_body_material_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, f32 friction, f32 restitution) {
    WORLD_SLOT* slot = slot_find(world);
    return slot && isfinite(friction) && isfinite(restitution) && slot->plugin->body_material_set(slot->world, body, friction, restitution);
}

b8 yphysics_body_damping_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, f32 linear, f32 angular) {
    WORLD_SLOT* slot = slot_find(world);
    return slot && isfinite(linear) && isfinite(angular) && slot->plugin->body_damping_set(slot->world, body, linear, angular);
}

b8 yphysics_body_gravity_factor_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, f32 factor) {
    WORLD_SLOT* slot = slot_find(world);
    return slot && isfinite(factor) && slot->plugin->body_gravity_factor_set(slot->world, body, factor);
}

b8 yphysics_body_mass_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, f32 mass) {
    WORLD_SLOT* slot = slot_find(world);
    return slot && isfinite(mass) && slot->plugin->body_mass_set(slot->world, body, mass);
}

b8 yphysics_body_continuous_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, b8 is_continuous) {
    WORLD_SLOT* slot = slot_find(world);
    return slot && slot->plugin->body_continuous_set(slot->world, body, is_continuous);
}

b8 yphysics_body_never_sleeps_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, b8 never_sleeps) {
    WORLD_SLOT* slot = slot_find(world);
    return slot && slot->plugin->body_never_sleeps_set(slot->world, body, never_sleeps);
}

b8 yphysics_body_reports_contacts_set(YPHYSICS_WORLD world, YPHYS_BODY_HANDLE body, b8 reports_contacts) {
    WORLD_SLOT* slot = slot_find(world);
    return slot && slot->plugin->body_reports_contacts_set(slot->world, body, reports_contacts);
}

u32 yphysics_contacts_get(YPHYSICS_WORLD world, const YPHYS_CONTACT** out_contacts) {
    if (!out_contacts) return 0;
    *out_contacts = 0;
    WORLD_SLOT* slot = slot_find(world);
    return slot ? slot->plugin->contacts_get(slot->world, out_contacts) : 0;
}

u32 yphysics_awake_bodies_get(YPHYSICS_WORLD world, u32 first, YPHYS_AWAKE_BODY* out_bodies, u32 max_bodies) {
    WORLD_SLOT* slot = slot_find(world);
    return slot && out_bodies ? slot->plugin->awake_bodies_get(slot->world, first, out_bodies, max_bodies) : 0;
}

static const YPHYS_QUERY_FILTER filter_all;

// Also false for what isn't a number, or endless.
static b8 vector_is_usable(Vector3 v) {
    const f32 limit = 1.0e15f;
    return yabs(v.x) < limit && yabs(v.y) < limit && yabs(v.z) < limit;
}

static b8 cast_check(Vector3 start, Vector3* direction, f32 max_distance) {
    if (!vector_is_usable(start) || !vector_is_usable(*direction) || !(max_distance > 0.0f) || !(max_distance < 1.0e15f)) return false;
    const f32 length = Vector3_length(*direction);
    if (!(length > 0.0f)) return false;
    *direction = Vector3_multiply_scalar(*direction, 1.0f / length);
    return true;
}

u32 yphysics_ray_cast(YPHYSICS_WORLD world, Vector3 origin, Vector3 direction, f32 max_distance, const YPHYS_QUERY_FILTER* filter, YPHYS_HIT* out_hits, u32 max_hits) {
    WORLD_SLOT* slot = slot_find(world);
    if (!slot || !out_hits || !max_hits || !cast_check(origin, &direction, max_distance)) return 0;
    return slot->plugin->ray_cast(slot->world, origin, direction, max_distance, filter ? filter : &filter_all, out_hits, max_hits);
}

u32 yphysics_shape_cast(YPHYSICS_WORLD world, YPHYS_SHAPE_HANDLE shape, Vector3 position, Quaternion rotation, Vector3 direction, f32 max_distance, const YPHYS_QUERY_FILTER* filter, YPHYS_HIT* out_hits, u32 max_hits) {
    WORLD_SLOT* slot = slot_find(world);
    if (!slot || !out_hits || !max_hits || !cast_check(position, &direction, max_distance)) return 0;
    return slot->plugin->shape_cast(slot->world, shape, position, rotation, direction, max_distance, filter ? filter : &filter_all, out_hits, max_hits);
}

u32 yphysics_overlap(YPHYSICS_WORLD world, YPHYS_SHAPE_HANDLE shape, Vector3 position, Quaternion rotation, const YPHYS_QUERY_FILTER* filter, YPHYS_HIT* out_hits, u32 max_hits) {
    WORLD_SLOT* slot = slot_find(world);
    if (!slot || !out_hits || !max_hits || !vector_is_usable(position)) return 0;
    return slot->plugin->overlap(slot->world, shape, position, rotation, filter ? filter : &filter_all, out_hits, max_hits);
}

static b8 character_check(const YPHYS_CHARACTER_DESC* desc) {
    const f32 numbers[] = {desc->height, desc->radius, desc->slope_limit, desc->step_height, desc->mass, desc->push_force};
    for (u32 i = 0; i < sizeof(numbers) / sizeof(numbers[0]); ++i) if (!(numbers[i] >= 0.0f && numbers[i] < 1.0e15f)) return false;
    return vector_is_usable(desc->up);
}

b8 yphysics_character_create(YPHYSICS_WORLD world, const YPHYS_CHARACTER_DESC* desc, YPHYS_CHARACTER_HANDLE* out_character) {
    if (!out_character) return false;
    *out_character = (YPHYS_CHARACTER_HANDLE){0};
    WORLD_SLOT* slot = slot_find(world);
    return slot && desc && character_check(desc) && vector_is_usable(desc->position) && slot->plugin->character_create(slot->world, desc, out_character);
}

b8 yphysics_character_destroy(YPHYSICS_WORLD world, YPHYS_CHARACTER_HANDLE character) {
    WORLD_SLOT* slot = slot_find(world);
    return slot && slot->plugin->character_destroy(slot->world, character);
}

b8 yphysics_character_is_valid(YPHYSICS_WORLD world, YPHYS_CHARACTER_HANDLE character) {
    WORLD_SLOT* slot = slot_find(world);
    return slot && slot->plugin->character_is_valid(slot->world, character);
}

b8 yphysics_character_settings_set(YPHYSICS_WORLD world, YPHYS_CHARACTER_HANDLE character, const YPHYS_CHARACTER_DESC* desc) {
    WORLD_SLOT* slot = slot_find(world);
    return slot && desc && character_check(desc) && slot->plugin->character_settings_set(slot->world, character, desc);
}

b8 yphysics_character_position_set(YPHYSICS_WORLD world, YPHYS_CHARACTER_HANDLE character, Vector3 position) {
    WORLD_SLOT* slot = slot_find(world);
    return slot && vector_is_usable(position) && slot->plugin->character_position_set(slot->world, character, position);
}

b8 yphysics_character_move(YPHYSICS_WORLD world, YPHYS_CHARACTER_HANDLE character, const YPHYS_CHARACTER_MOVE* move, f32 dt, YPHYS_CHARACTER_STATE* out_state) {
    if (out_state) *out_state = (YPHYS_CHARACTER_STATE){0};
    WORLD_SLOT* slot = slot_find(world);
    if (!slot || !move || !(dt > 0.0f) || !vector_is_usable(move->velocity) || !vector_is_usable(move->gravity)) return false;
    return slot->plugin->character_move(slot->world, character, move, dt) && (!out_state || slot->plugin->character_state_get(slot->world, character, out_state));
}

b8 yphysics_character_state_get(YPHYSICS_WORLD world, YPHYS_CHARACTER_HANDLE character, YPHYS_CHARACTER_STATE* out_state) {
    if (!out_state) return false;
    *out_state = (YPHYS_CHARACTER_STATE){0};
    WORLD_SLOT* slot = slot_find(world);
    return slot && slot->plugin->character_state_get(slot->world, character, out_state);
}

b8 yphysics_character_state_set(YPHYSICS_WORLD world, YPHYS_CHARACTER_HANDLE character, const YPHYS_CHARACTER_STATE* state) {
    WORLD_SLOT* slot = slot_find(world);
    if (!slot || !state || !vector_is_usable(state->position) || !vector_is_usable(state->velocity) || !vector_is_usable(state->carried_velocity)) return false;
    return vector_is_usable(state->ground_normal) && state->height >= 0.0f && isfinite(state->height) && slot->plugin->character_state_set(slot->world, character, state);
}

b8 yphysics_character_body_get(YPHYSICS_WORLD world, YPHYS_CHARACTER_HANDLE character, YPHYS_BODY_HANDLE* out_body) {
    if (!out_body) return false;
    *out_body = (YPHYS_BODY_HANDLE){0};
    WORLD_SLOT* slot = slot_find(world);
    return slot && slot->plugin->character_body_get(slot->world, character, out_body);
}

void yphysics_world_lines_get(YPHYSICS_WORLD world, const Extents3D* box, PFN_yphysics_line line, void* context) {
    WORLD_SLOT* slot = slot_find(world);
    if (slot && line) slot->plugin->lines_get(slot->world, box, line, context);
}

void yphysics_shape_lines_get(YPHYSICS_WORLD world, YPHYS_SHAPE_HANDLE shape, Vector3 position, Quaternion rotation, const Extents3D* box, PFN_yphysics_line line, void* context) {
    WORLD_SLOT* slot = slot_find(world);
    if (slot && line) slot->plugin->shape_lines_get(slot->world, shape, position, rotation, box, line, context);
}

b8 yphysics_is_deterministic(void) {
    const YPHYSICS_PLUGIN* plugin = default_plugin_get();
    return plugin && plugin->is_deterministic;
}

b8 yphysics_world_snapshot_save(YPHYSICS_WORLD world, void* out_buffer, u64 buffer_capacity, u64* out_size) {
    if (!out_size) return false;
    *out_size = 0;
    WORLD_SLOT* slot = slot_find(world);
    if (!slot || !slot->plugin->world_snapshot_save) return false;
    return slot->plugin->world_snapshot_save(slot->world, out_buffer, buffer_capacity, out_size);
}

b8 yphysics_world_snapshot_restore(YPHYSICS_WORLD world, const void* buffer, u64 size) {
    WORLD_SLOT* slot = slot_find(world);
    if (!slot || !buffer || size == 0 || !slot->plugin->world_snapshot_restore) return false;
    return slot->plugin->world_snapshot_restore(slot->world, buffer, size);
}

b8 yphysics_world_snapshot_hash(YPHYSICS_WORLD world, u64* out_hash) {
    if (!out_hash) return false;
    *out_hash = 0;
    WORLD_SLOT* slot = slot_find(world);
    if (!slot || !slot->plugin->world_snapshot_hash) return false;
    return slot->plugin->world_snapshot_hash(slot->world, out_hash);
}

b8 yphysics_snapshot_ring_create(u32 slot_count, u64 slot_capacity, YPHYS_SNAPSHOT_RING* out_ring) {
    if (!out_ring) return false;
    *out_ring = (YPHYS_SNAPSHOT_RING){0};
    if (slot_count == 0 || slot_capacity == 0 || slot_capacity > UINT64_MAX / (u64)slot_count) return false;
    const u64 data_bytes = (u64)slot_count * slot_capacity;
    const u64 sizes_bytes = (u64)slot_count * sizeof(u64);
    const u64 ticks_bytes = (u64)slot_count * sizeof(u64);
    const u64 valid_bytes = (u64)slot_count * sizeof(b8);

    u8* data = yallocate_aligned(data_bytes, 16, MEMORY_TAG_PHYSICS);
    u64* sizes = data ? yallocate(sizes_bytes, MEMORY_TAG_PHYSICS) : 0;
    u64* ticks = sizes ? yallocate(ticks_bytes, MEMORY_TAG_PHYSICS) : 0;
    b8* valid = ticks ? yallocate(valid_bytes, MEMORY_TAG_PHYSICS) : 0;
    if (!valid) {
        if (ticks) yfree(ticks);
        if (sizes) yfree(sizes);
        if (data) yfree(data);
        return false;
    }
    yzero_memory(sizes, sizes_bytes);
    yzero_memory(ticks, ticks_bytes);
    yzero_memory(valid, valid_bytes);

    out_ring->data = data;
    out_ring->sizes = sizes;
    out_ring->ticks = ticks;
    out_ring->valid = valid;
    out_ring->slot_count = slot_count;
    out_ring->slot_capacity = slot_capacity;
    return true;
}

void yphysics_snapshot_ring_destroy(YPHYS_SNAPSHOT_RING* ring) {
    if (!ring) return;
    if (ring->data) yfree(ring->data);
    if (ring->sizes) yfree(ring->sizes);
    if (ring->ticks) yfree(ring->ticks);
    if (ring->valid) yfree(ring->valid);
    *ring = (YPHYS_SNAPSHOT_RING){0};
}

b8 yphysics_snapshot_ring_save(YPHYS_SNAPSHOT_RING* ring, YPHYSICS_WORLD world, u64 tick, u64* out_size) {
    if (out_size) *out_size = 0;
    if (!ring || !ring->data || !ring->sizes || !ring->ticks || !ring->valid || ring->slot_count == 0 || ring->slot_capacity == 0) return false;
    const u32 idx = (u32)(tick % ring->slot_count);
    u8* slot_ptr = ring->data + (u64)idx * ring->slot_capacity;
    u64 written = 0;
    const b8 ok = yphysics_world_snapshot_save(world, slot_ptr, ring->slot_capacity, &written);
    if (out_size) *out_size = written;
    if (!ok) {
        ring->valid[idx] = false;
        ring->sizes[idx] = 0;
        return false;
    }
    ring->sizes[idx] = written;
    ring->ticks[idx] = tick;
    ring->valid[idx] = true;
    return true;
}

b8 yphysics_snapshot_ring_find(const YPHYS_SNAPSHOT_RING* ring, u64 tick, const void** out_data, u64* out_size) {
    if (out_data) *out_data = 0;
    if (out_size) *out_size = 0;
    if (!ring || !ring->data || !ring->sizes || !ring->ticks || !ring->valid || ring->slot_count == 0) return false;
    const u32 idx = (u32)(tick % ring->slot_count);
    if (!ring->valid[idx] || ring->ticks[idx] != tick) return false;
    if (out_data) *out_data = ring->data + (u64)idx * ring->slot_capacity;
    if (out_size) *out_size = ring->sizes[idx];
    return true;
}

b8 yphysics_snapshot_ring_restore(const YPHYS_SNAPSHOT_RING* ring, YPHYSICS_WORLD world, u64 tick) {
    const void* data = 0;
    u64 size = 0;
    if (!yphysics_snapshot_ring_find(ring, tick, &data, &size)) return false;
    return yphysics_world_snapshot_restore(world, data, size);
}

#endif
