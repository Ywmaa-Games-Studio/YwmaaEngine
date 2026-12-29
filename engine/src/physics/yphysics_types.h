#pragma once
// Types of 3D physics that the engine and a backend such as physics_jolt share. Plain C: a backend's own
// types, and C++, never get out of its library.

#include "defines.h"
#include "math/math_types.h"

// Changes when YPHYSICS_PLUGIN or a struct it uses does, so that an old library isn't used by mistake.
#define YPHYSICS_PLUGIN_VERSION 5U

// Handles: once the object is gone, its handle stays invalid, also if the index is used again.
// All zero is never valid.
typedef struct YPHYSICS_WORLD {
    u32 index;
    u32 generation;
} YPHYSICS_WORLD;

typedef struct YPHYS_BODY_HANDLE {
    u32 index;
    u32 generation;
} YPHYS_BODY_HANDLE;

typedef struct YPHYS_SHAPE_HANDLE {
    u32 index;
    u32 generation;
} YPHYS_SHAPE_HANDLE;

typedef struct YPHYS_CHARACTER_HANDLE {
    u32 index;
    u32 generation;
} YPHYS_CHARACTER_HANDLE;

typedef enum E_YPHYS_SHAPE_TYPE {
    YPHYS_SHAPE_TYPE_BOX,
    YPHYS_SHAPE_TYPE_SPHERE,
    YPHYS_SHAPE_TYPE_CAPSULE,   // a cylinder along Y with half a sphere on both ends
    YPHYS_SHAPE_TYPE_CYLINDER,  // along Y
    YPHYS_SHAPE_TYPE_HULL,      // the smallest convex shape around points
    YPHYS_SHAPE_TYPE_MESH,      // triangles. Not for dynamic bodies, and meshes don't touch each other
    YPHYS_SHAPE_TYPE_COMPOUND,  // several shapes that move as one
} E_YPHYS_SHAPE_TYPE;

// One shape in a compound. The compound keeps what it needs: the shape may be destroyed after.
typedef struct YPHYS_SHAPE_CHILD {
    YPHYS_SHAPE_HANDLE shape;  // of the same world. Can be a compound, too
    Vector3 position;
    Quaternion rotation;  // all zero means not turned
} YPHYS_SHAPE_CHILD;

// Points, indices and children are copied.
typedef struct YPHYS_SHAPE_DESC {
    E_YPHYS_SHAPE_TYPE type;
    Vector3 half_extents;  // box, in meters
    f32 radius;            // sphere, capsule, cylinder, in meters
    f32 half_height;       // capsule: of the part between the half spheres. Cylinder: of all of it
    f32 density;           // kg/m³, 0 for 1000 (water). A mesh has none, and a compound those of its children

    const Vector3* points;  // hull and mesh
    u32 point_count;        // a hull may keep up to 256 of them
    const u32* indices;     // mesh: three per triangle, counterclockwise seen from the front. Bodies only touch the front
    u32 index_count;

    const YPHYS_SHAPE_CHILD* children;  // compound
    u32 child_count;
} YPHYS_SHAPE_DESC;

typedef enum E_YPHYS_BODY_TYPE {
    YPHYS_BODY_TYPE_STATIC,     // never moves
    YPHYS_BODY_TYPE_KINEMATIC,  // moved by its velocity only, pushes dynamic ones
    YPHYS_BODY_TYPE_DYNAMIC,    // moved by forces
} E_YPHYS_BODY_TYPE;

typedef struct YPHYS_BODY_DESC {
    E_YPHYS_BODY_TYPE type;
    YPHYS_SHAPE_HANDLE shape;
    Vector3 position;
    Quaternion rotation;  // all zero means not turned
    Vector3 linear_velocity;
    Vector3 angular_velocity;  // radians per second
    f32 friction;              // from 0
    f32 restitution;           // 0 doesn't bounce, 1 keeps all its speed
    f32 mass;                  // kg, 0 for what the shape and its density give
    f32 linear_damping;        // part of its speed that it loses per second, 0 for none. 0.05 is a good start
    f32 angular_damping;       // the same for turning
    b8 has_gravity_factor;     // whether gravity_factor is used. Without, it is 1
    f32 gravity_factor;        // times the world's gravity: 0 floats, below 0 rises

    // Two bodies collide if each one's mask has a bit of the other's layer.
    b8 has_layers;  // whether these are used. Without, it is in layer 1 and collides with all
    u32 layer;      // bits
    u32 mask;       // bits

    b8 is_continuous;  // for small fast ones such as bullets, so that they don't pass through thin walls. Costs more
    b8 never_sleeps;
    b8 starts_asleep;  // until something touches it

    // A sensor touches nothing, and tells what is inside it: yphysics_contacts_get. Usually kinematic. It never sleeps, and
    // finds bodies that do, but no other sensors. Of a mesh, only the surface counts.
    b8 is_sensor;
    b8 detects_static;    // sensors: static bodies, too. Costs more
    b8 reports_contacts;  // other bodies: what it touches is in yphysics_contacts_get
    u64 user_data;
} YPHYS_BODY_DESC;

typedef struct YPHYS_BODY_STATE {
    Vector3 position;
    Quaternion rotation;
    Vector3 linear_velocity;
    Vector3 angular_velocity;
    b8 is_awake;
} YPHYS_BODY_STATE;

// What rays, sweeps and overlaps find. All zero finds everything, but only the front of a mesh's triangles.
typedef struct YPHYS_QUERY_FILTER {
    b8 has_mask;  // whether mask is used
    u32 mask;     // only bodies with one of these bits in their layer
    b8 skip_static;
    b8 skip_moving;  // kinematic and dynamic ones
    b8 hits_back_faces;
    b8 hits_sensors;
    const YPHYS_BODY_HANDLE* ignored;  // such as the one that shoots
    u32 ignored_count;
} YPHYS_QUERY_FILTER;

typedef struct YPHYS_HIT {
    YPHYS_BODY_HANDLE body;
    u64 user_data;  // the body's
    Vector3 position;
    Vector3 normal;  // of the body's surface, length 1. Inside of a body, the way out, or for a ray where it came from
    f32 distance;    // from the start, 0 if it started inside
    f32 fraction;    // the same as part of max_distance, 0 to 1
    f32 penetration;  // sweeps and overlaps: how deep the shape is inside, in meters, if distance is 0
    u32 child;        // which one of a compound, otherwise 0
} YPHYS_HIT;

// Two bodies that touched in the last step. a has the lower index.
typedef struct YPHYS_CONTACT {
    YPHYS_BODY_HANDLE a;
    YPHYS_BODY_HANDLE b;
    u64 user_data_a;
    u64 user_data_b;
    Vector3 position;  // where they are the deepest in each other
    Vector3 normal;    // from a to b, length 1
    f32 depth;         // in meters. Below 0: they are about to touch
} YPHYS_CONTACT;

typedef struct YPHYS_AWAKE_BODY {
    YPHYS_BODY_HANDLE body;
    u64 user_data;
    YPHYS_BODY_STATE state;
} YPHYS_AWAKE_BODY;

// A capsule that walks, for people and robots. It isn't pushed around by forces: yphysics_character_move moves it.
typedef struct YPHYS_CHARACTER_DESC {
    Vector3 position;  // of its feet: the lowest point of the capsule
    Vector3 up;        // where its head is, all zero for +Y
    f32 height;        // of all of it, in meters. At least twice the radius
    f32 radius;        // at least 0.05
    f32 slope_limit;   // radians: it can't walk up what is steeper, and slides down
    f32 step_height;   // it walks up and down steps of up to this many meters, 0 for none
    f32 mass;          // kg: how hard it presses on what it stands on
    f32 push_force;    // N: at most this much on dynamic bodies that are in its way. 0: they are like walls
    b8 is_solid;       // bodies, rays and other characters notice it. Without, only sensors do
    b8 has_layers;     // as in YPHYS_BODY_DESC
    u32 layer;
    u32 mask;
    u64 user_data;  // that of its body, too
} YPHYS_CHARACTER_DESC;

typedef struct YPHYS_CHARACTER_MOVE {
    // m/s. On the ground, relative to the ground, and only what is along it: up starts a jump, and down is ignored.
    Vector3 velocity;
    Vector3 gravity;  // m/s², used while it isn't on the ground
    b8 is_floating;   // flying or swimming: no gravity, no ground and no steps
    const YPHYS_BODY_HANDLE* ignored;  // bodies that it goes through, such as what it carries
    u32 ignored_count;
} YPHYS_CHARACTER_MOVE;

// All that a character remembers from one move to the next. With yphysics_character_state_set it goes on from here.
typedef struct YPHYS_CHARACTER_STATE {
    Vector3 position;
    Vector3 velocity;          // what walls and ceilings left of it. Relative to the ground, or to what it jumped from
    Vector3 carried_velocity;  // of the ground it left last, which it keeps in the air
    f32 height;                // now: standing up waits until there is room
    f32 turn;                  // radians that a turning ground turned it around `up` in the last move
    b8 is_floating;
    b8 is_on_ground;
    b8 is_sliding;  // on something too steep to stand on
    // These are of what it stands on or slides down, otherwise all zero.
    YPHYS_BODY_HANDLE ground;
    u64 ground_user_data;
    Vector3 ground_position;
    Vector3 ground_normal;
    Vector3 ground_velocity;
} YPHYS_CHARACTER_STATE;

typedef struct YPHYS_SNAPSHOT_RING {
    u8* data;
    u64* sizes;
    u64* ticks;
    b8* valid;
    u32 slot_count;
    u64 slot_capacity;
} YPHYS_SNAPSHOT_RING;

typedef enum E_YPHYS_LINE_KIND {
    YPHYS_LINE_KIND_STATIC,
    YPHYS_LINE_KIND_KINEMATIC,
    YPHYS_LINE_KIND_AWAKE,
    YPHYS_LINE_KIND_ASLEEP,
    YPHYS_LINE_KIND_SENSOR,
    YPHYS_LINE_KIND_COUNT,
} E_YPHYS_LINE_KIND;

typedef void (*PFN_yphysics_line)(void* context, Vector3 from, Vector3 to, E_YPHYS_LINE_KIND kind);

struct YPHYSICS_PLUGIN;

// All zero gives a world for a small game. Everything is allocated when the world is created.
typedef struct YPHYSICS_WORLD_CONFIG {
    const struct YPHYSICS_PLUGIN* plugin;  // the backend, 0 for the one that was built. It has to outlive the world
    b8 has_gravity;                        // whether gravity below is used. Without, it is 9.81 m/s² down
    Vector3 gravity;
    u32 max_bodies;               // 0 for 1024
    u32 max_shapes;               // 0 for as many as bodies
    u32 max_body_pairs;           // bodies that may be close to each other, 0 for 4 per body
    u32 max_contact_constraints;  // bodies that may touch each other, 0 for 2 per body
    u64 scratch_size;             // for a step's own data, 0 to choose by the numbers above
    // Steps run on the calling thread alone. For many small worlds, of which each is one job.
    b8 single_threaded;
} YPHYSICS_WORLD_CONFIG;

typedef enum E_YPHYSICS_STEP_FLAGS {
    YPHYSICS_STEP_OK = 0,
    YPHYSICS_STEP_FAILED = 1 << 0,         // the world is gone, or dt isn't above 0
    YPHYSICS_STEP_PAIRS_FULL = 1 << 1,     // some contacts were left out: raise max_body_pairs
    YPHYSICS_STEP_CONTACTS_FULL = 1 << 2,  // the same with max_contact_constraints
} E_YPHYSICS_STEP_FLAGS;

typedef struct YPHYSICS_WORLD_STATS {
    u32 body_count;
    u32 awake_body_count;
    u32 shape_count;
    u64 scratch_size;
    u64 scratch_peak;
    u32 scratch_overflow_count;  // how often a step had to allocate, as scratch_size was too small
} YPHYSICS_WORLD_STATS;

// What a backend fills in its <name>_create, see core/plugin_loader.h. `world` is what world_create gave.
// The frontend checks world handles; the backend checks those of bodies and shapes.
typedef struct YPHYSICS_PLUGIN {
    u32 version;  // YPHYSICS_PLUGIN_VERSION
    const char* name;

    // The numbers in the config are filled in already. 0 if it fails.
    void* (*world_create)(const YPHYSICS_WORLD_CONFIG* config);
    void (*world_destroy)(void* world);
    u32 (*world_step)(void* world, f32 dt, u32 collision_steps);
    void (*world_gravity_set)(void* world, Vector3 gravity);
    void (*world_stats)(void* world, YPHYSICS_WORLD_STATS* out_stats);

    b8 (*shape_create)(void* world, const YPHYS_SHAPE_DESC* desc, YPHYS_SHAPE_HANDLE* out_shape);
    b8 (*shape_destroy)(void* world, YPHYS_SHAPE_HANDLE shape);

    b8 (*body_create)(void* world, const YPHYS_BODY_DESC* desc, YPHYS_BODY_HANDLE* out_body);
    b8 (*body_destroy)(void* world, YPHYS_BODY_HANDLE body);
    b8 (*body_is_valid)(void* world, YPHYS_BODY_HANDLE body);
    b8 (*body_state_get)(void* world, YPHYS_BODY_HANDLE body, YPHYS_BODY_STATE* out_state);
    b8 (*body_transform_set)(void* world, YPHYS_BODY_HANDLE body, Vector3 position, Quaternion rotation);
    b8 (*body_velocity_set)(void* world, YPHYS_BODY_HANDLE body, Vector3 linear, Vector3 angular);
    b8 (*body_user_data_get)(void* world, YPHYS_BODY_HANDLE body, u64* out_user_data);
    b8 (*body_move_to)(void* world, YPHYS_BODY_HANDLE body, Vector3 position, Quaternion rotation, f32 dt);
    b8 (*body_force_add)(void* world, YPHYS_BODY_HANDLE body, Vector3 force, Vector3 torque);
    b8 (*body_impulse_add)(void* world, YPHYS_BODY_HANDLE body, Vector3 impulse, Vector3 angular_impulse);
    b8 (*body_impulse_add_at)(void* world, YPHYS_BODY_HANDLE body, Vector3 impulse, Vector3 point);
    b8 (*body_awake_set)(void* world, YPHYS_BODY_HANDLE body, b8 is_awake);
    b8 (*body_layers_set)(void* world, YPHYS_BODY_HANDLE body, u32 layer, u32 mask);
    b8 (*body_material_set)(void* world, YPHYS_BODY_HANDLE body, f32 friction, f32 restitution);
    b8 (*body_damping_set)(void* world, YPHYS_BODY_HANDLE body, f32 linear, f32 angular);
    b8 (*body_gravity_factor_set)(void* world, YPHYS_BODY_HANDLE body, f32 factor);
    b8 (*body_mass_set)(void* world, YPHYS_BODY_HANDLE body, f32 mass);
    b8 (*body_continuous_set)(void* world, YPHYS_BODY_HANDLE body, b8 is_continuous);
    b8 (*body_never_sleeps_set)(void* world, YPHYS_BODY_HANDLE body, b8 never_sleeps);
    b8 (*body_reports_contacts_set)(void* world, YPHYS_BODY_HANDLE body, b8 reports_contacts);

    // Both are for the last step.
    u32 (*contacts_get)(void* world, const YPHYS_CONTACT** out_contacts);
    u32 (*awake_bodies_get)(void* world, u32 first, YPHYS_AWAKE_BODY* out_bodies, u32 max_bodies);

    // The frontend checks the numbers. direction has length 1, filter is never 0, max_hits is at least 1.
    u32 (*ray_cast)(void* world, Vector3 origin, Vector3 direction, f32 max_distance, const YPHYS_QUERY_FILTER* filter, YPHYS_HIT* out_hits, u32 max_hits);
    u32 (*shape_cast)(void* world, YPHYS_SHAPE_HANDLE shape, Vector3 position, Quaternion rotation, Vector3 direction, f32 max_distance, const YPHYS_QUERY_FILTER* filter, YPHYS_HIT* out_hits, u32 max_hits);
    u32 (*overlap)(void* world, YPHYS_SHAPE_HANDLE shape, Vector3 position, Quaternion rotation, const YPHYS_QUERY_FILTER* filter, YPHYS_HIT* out_hits, u32 max_hits);

    b8 (*character_create)(void* world, const YPHYS_CHARACTER_DESC* desc, YPHYS_CHARACTER_HANDLE* out_character);
    b8 (*character_destroy)(void* world, YPHYS_CHARACTER_HANDLE character);
    b8 (*character_is_valid)(void* world, YPHYS_CHARACTER_HANDLE character);
    b8 (*character_settings_set)(void* world, YPHYS_CHARACTER_HANDLE character, const YPHYS_CHARACTER_DESC* desc);
    b8 (*character_position_set)(void* world, YPHYS_CHARACTER_HANDLE character, Vector3 position);
    b8 (*character_move)(void* world, YPHYS_CHARACTER_HANDLE character, const YPHYS_CHARACTER_MOVE* move, f32 dt);
    b8 (*character_state_get)(void* world, YPHYS_CHARACTER_HANDLE character, YPHYS_CHARACTER_STATE* out_state);
    b8 (*character_state_set)(void* world, YPHYS_CHARACTER_HANDLE character, const YPHYS_CHARACTER_STATE* state);
    b8 (*character_body_get)(void* world, YPHYS_CHARACTER_HANDLE character, YPHYS_BODY_HANDLE* out_body);

    // box: only what is near it, 0 for all.
    void (*lines_get)(void* world, const Extents3D* box, PFN_yphysics_line line, void* context);
    void (*shape_lines_get)(void* world, YPHYS_SHAPE_HANDLE shape, Vector3 position, Quaternion rotation, const Extents3D* box, PFN_yphysics_line line, void* context);

    b8 is_deterministic;
    b8 (*world_snapshot_save)(void* world, void* out_buffer, u64 buffer_capacity, u64* out_size);
    b8 (*world_snapshot_restore)(void* world, const void* buffer, u64 size);
    b8 (*world_snapshot_hash)(void* world, u64* out_hash);
} YPHYSICS_PLUGIN;
