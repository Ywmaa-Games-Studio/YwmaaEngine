#pragma once
// A world: entities, and the components they consist of. Everything is in the YWORLD, so there can be many at once,
// each with its own memory, and yworld_destroy leaves nothing behind. A world belongs to one thread at a time.
//
//     YWORLD* world = yworld_create(&(YWORLD_CONFIG){.allocator = allocator_yheap(&heap, 0)});
//     COMPONENT_ID position = yworld_component_register(world, &COMPONENT_DESC_OF(POSITION));
//     COMPONENT_ID velocity = yworld_component_register(world, &COMPONENT_DESC_OF(VELOCITY));
//     ENTITY_HANDLE entity = yworld_spawn(world, (COMPONENT_VALUE[]){{position, &p}, {velocity, 0}}, 2);
//
//     YQUERY query = yquery_begin(world, &(YQUERY_DESC){.with = {position, velocity}});
//     while (yquery_next(&query)) {
//         POSITION* positions = yquery_column(&query, position);
//         const VELOCITY* velocities = yquery_column(&query, velocity);
//         for (u32 i = 0; i < query.count; ++i) positions[i].x += velocities[i].x * delta_time;
//     }
//
// Entities with the same components are together in chunks, with one packed array per component. Adding or removing a
// component moves the entity to other chunks. Tags with COMP_FLAG_SPARSE_TAG are bits beside them, and move nothing.
//
// Changing which entities and components there are has three forms:
// - yworld_spawn, `_add`, `_remove`, `_despawn`: the usual ones. At once; while a query runs, when the outermost one ends.
// - yworld_spawn_now and the like: at once. While a query runs they log an error and change nothing.
// - yworld_cmd_spawn and the like: always wait for yworld_flush.
//
// What waits is applied in the order of the calls. Changing the values of components is allowed at any time.
//
// yworld_query_parallel (scene/yworld_jobs.h) shares a query between several cores. In it, tags with COMP_FLAG_SPARSE_TAG
// and changes to which entities there are wait until all of it is done, and are then applied in the same order every time.
// An entity that yworld_spawn returns there can be given to other functions in the same callback, but not kept for later.

#include "core/yname.h"
#include "core/yreflect.h"
#include "defines.h"
#include "math/ysim_math.h"
#include "memory/allocator.h"

typedef struct YWORLD YWORLD;

/** @brief Refers to an entity of one world. Once the entity is gone it never refers to another one, and functions given it do nothing. */
typedef struct ENTITY_HANDLE {
    u32 index;
    u32 generation;  // 0: no entity
} ENTITY_HANDLE;

#define ENTITY_HANDLE_INVALID ((ENTITY_HANDLE){0, 0})

static inline b8 entity_handle_is_valid(ENTITY_HANDLE handle) {
    return handle.generation != 0;
}

static inline b8 entity_handle_equals(ENTITY_HANDLE a, ENTITY_HANDLE b) {
    return a.index == b.index && a.generation == b.generation;
}

// ---- Component types ----

/**
 * @brief A component type in one world. It depends on the order of registering, so it must not be saved or used in
 * another world: that is what the type's name is for.
 */
typedef u32 COMPONENT_ID;

#define COMPONENT_ID_INVALID 0
#define YWORLD_MAX_COMPONENTS 255               // Types per world, tags included.
#define YWORLD_MAX_COMPONENT_ALIGNMENT 64       // A cache line, and the widest SIMD type.
#define YWORLD_MAX_COMPONENT_SIZE MEBIBYTES(1)  // Keep larger things elsewhere, and a pointer or handle in the component.

typedef enum COMPONENT_FLAGS {
    /** @brief A tag that changes often: one bit per entity, no data. Setting it moves nothing and never allocates. */
    COMP_FLAG_SPARSE_TAG = 0x1,
} COMPONENT_FLAGS;

/**
 * @brief Called for `count` components in a row. In it, components can be read and written; other changes to the world
 * have to be the usual forms or yworld_cmd_*, and happen afterwards.
 */
typedef void (*PFN_COMPONENT_CALLBACK)(void* components, u32 count, void* user_data);

/** @brief Describes a component type. Components are moved with memcpy, so they can't contain pointers into themselves. */
typedef struct COMPONENT_DESC {
    /** @brief The type's identity in files, in other worlds and after reloading a library: the same name is the same type. It is copied. */
    const char* name;
    /** @brief Optional: what the type was called before. Files and a world that still have the old name then find it. Copied too. */
    const char* old_name;
    /** @brief Optional: what it is for, one or a few sentences. The editor shows it in the Inspector and the Help pane. Copied too. See YHELP (core/yreflect.h). */
    const char* description;
    /** @brief 0 for a tag. */
    u32 size;
    /** @brief A power of two. Can be 0 for a tag. */
    u32 alignment;
    /** @brief COMPONENT_FLAGS. */
    u32 flags;
    /**
     * @brief Optional: the type's properties (core/yreflect.h), for files, the Inspector and undo, with the default that
     * components have if they are added without a value. The world keeps a copy. Leave it out for what is made while the
     * program runs.
     */
    const YSTRUCT_DESC* properties;
    /** @brief Optional: sets up components that are added without a value. Before, they are the default of `properties`, or all zeros. */
    PFN_COMPONENT_CALLBACK init;
    /** @brief Optional: frees what components own, before they are removed or replaced. */
    PFN_COMPONENT_CALLBACK drop;
    /** @brief Optional: called after yworld_property_set or yworld_property_reset changed a component, such as to mark it for later. */
    PFN_COMPONENT_CALLBACK changed;
    /** @brief Given to init, drop and changed. */
    void* user_data;
} COMPONENT_DESC;

/** @brief For a C type, named like it. Other fields can follow: COMPONENT_DESC_OF(MESH, .drop = mesh_drop) */
#define COMPONENT_DESC_OF(...) COMPONENT_DESC_OF_TYPE(__VA_ARGS__, )
#define COMPONENT_DESC_OF_TYPE(type, ...) ((COMPONENT_DESC){.name = #type, .size = sizeof(type), .alignment = _Alignof(type), __VA_ARGS__})
/** @brief For a tag that rarely changes. Entities with it have their own chunks, so queries for it are as fast as they can be. */
#define COMPONENT_DESC_TAG(tag) ((COMPONENT_DESC){.name = #tag})
/** @brief For a tag that often changes. */
#define COMPONENT_DESC_SPARSE_TAG(tag) ((COMPONENT_DESC){.name = #tag, .flags = COMP_FLAG_SPARSE_TAG})

// ---- The world ----

typedef struct YWORLD_CONFIG {
    /** @brief Where all of the world's memory comes from. Zero: the engine's heap. It has to outlive the world. */
    ALLOCATOR allocator;
    /** @brief Bytes per chunk, a multiple of 64 and at most 256 KiB. 0: 16 KiB. */
    u32 chunk_size;
    /** @brief Initial seed for the world's deterministic PCG32 PRNG. 0: fixed default seed. */
    u64 rng_seed;
} YWORLD_CONFIG;

typedef struct YWORLD_STATS {
    u32 entity_count;
    u32 archetype_count;      // Combinations of components there have been.
    u32 chunk_count;          // In use.
    u32 free_chunk_count;     // Kept for later, see yworld_trim.
    u64 archetype_moves;      // How often an entity went to other chunks because its components changed, so far.
    u64 allocation_count;     // Blocks taken from the allocator so far. Stays the same once a world runs steadily.
    u64 skipped_command_count;  // Waiting changes that came too late, because the entity was gone, so far.
} YWORLD_STATS;

/** @brief 0 if there is no memory, or the configuration is wrong. */
YAPI YWORLD* yworld_create(const YWORLD_CONFIG* config);
/**
 * @brief Drops all components and gives all memory back. Changes that still wait don't happen. If no component type has
 * a drop function, destroying the world's heap or arena instead is enough.
 */
YAPI void yworld_destroy(YWORLD* world);

/** @brief Applies the changes of yworld_cmd_*, in order. False with an error in the log while a query runs. */
YAPI b8 yworld_flush(YWORLD* world);
/** @brief Gives unused chunks back to the allocator, such as after a level's largest battle. Otherwise they are kept. */
YAPI void yworld_trim(YWORLD* world);
YAPI void yworld_stats(const YWORLD* world, YWORLD_STATS* out_stats);

/**
 * @brief Adds a component type to the world. With a name that it already has, this replaces the functions and properties
 * and returns the same ID: do that in every world after reloading the library they are in, before using the world.
 *
 * If the struct is another one now, the components of all entities are converted with the old and the new `properties`,
 * see ystruct_convert. What isn't in them starts with its default. That needs both tables, no `drop`, because what a
 * component owns can't be converted, and no running query. Otherwise a new size is only accepted while nothing has the
 * component.
 * @returns COMPONENT_ID_INVALID with an error in the log if that isn't possible. The world then stays as it is.
 */
YAPI COMPONENT_ID yworld_component_register(YWORLD* world, const COMPONENT_DESC* desc);
/**
 * @brief Makes a type independent of the library that it came from, before that is unloaded for good or for a while. Entities
 * keep their components, with the values of `properties`; what else a `drop` has to free is dropped now and starts with its
 * default. Components without `properties` are removed, because nobody can say what is in them. Files, undo and the Inspector
 * go on working. Registering the type again gives it its functions back.
 * @returns False with an error in the log while a query runs, and nothing has changed.
 */
YAPI b8 yworld_component_detach(YWORLD* world, COMPONENT_ID component);
/** @brief Whether the type was detached and not registered since. */
YAPI b8 yworld_component_is_detached(const YWORLD* world, COMPONENT_ID component);
/** @brief The type with this name, or else the one that had it before: yname_hash("POSITION"). COMPONENT_ID_INVALID if there is none. */
YAPI COMPONENT_ID yworld_component_find(const YWORLD* world, yname name);
/** @brief What the type was registered with, 0 if there is none. IDs go from 1 to yworld_component_count. Its names and properties are the world's own, until the type is registered again. */
YAPI const COMPONENT_DESC* yworld_component_desc(const YWORLD* world, COMPONENT_ID component);
YAPI u32 yworld_component_count(const YWORLD* world);

// ---- Entities ----

/** @brief A component with its first value. */
typedef struct COMPONENT_VALUE {
    COMPONENT_ID component;
    /** @brief Copied, and what it owns belongs to the world if the call succeeds. It can be a component in the world. 0: zeros, then the type's init. */
    const void* value;
} COMPONENT_VALUE;

/**
 * @brief Makes an entity with these components. More than one at once is faster than adding them later.
 * If it has to wait, the handle can already be stored and given to the functions here, but the entity isn't alive yet.
 * @returns ENTITY_HANDLE_INVALID if there is no memory, or a component is wrong.
 */
YAPI ENTITY_HANDLE yworld_spawn(YWORLD* world, const COMPONENT_VALUE* values, u32 value_count);
YAPI ENTITY_HANDLE yworld_spawn_now(YWORLD* world, const COMPONENT_VALUE* values, u32 value_count);
YAPI ENTITY_HANDLE yworld_cmd_spawn(YWORLD* world, const COMPONENT_VALUE* values, u32 value_count);

/** @brief Removes the entity with all its components. False if it was already gone. */
YAPI b8 yworld_despawn(YWORLD* world, ENTITY_HANDLE entity);
YAPI b8 yworld_despawn_now(YWORLD* world, ENTITY_HANDLE entity);
YAPI b8 yworld_cmd_despawn(YWORLD* world, ENTITY_HANDLE entity);

/**
 * @brief Adds a component, or a tag. If the entity has it, a value replaces the old one, and without a value nothing
 * changes. Pointers to components of this or other entities may not be valid afterwards.
 * Sparse tags never have to wait, except for an entity that isn't alive yet, or with yworld_cmd_add.
 * @returns False if the entity is gone, the component is wrong or there is no memory. The value then isn't taken.
 */
YAPI b8 yworld_add(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component, const void* value);
YAPI b8 yworld_add_now(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component, const void* value);
YAPI b8 yworld_cmd_add(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component, const void* value);

/** @brief Removes a component, or a tag. True if the entity doesn't have it afterwards, false if the entity is gone. */
YAPI b8 yworld_remove(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component);
YAPI b8 yworld_remove_now(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component);
YAPI b8 yworld_cmd_remove(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component);

/** @brief Removes a sparse tag from all entities, at once. */
YAPI void yworld_tag_clear(YWORLD* world, COMPONENT_ID tag);

YAPI b8 yworld_is_alive(const YWORLD* world, ENTITY_HANDLE entity);
YAPI b8 yworld_has(const YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component);
/**
 * @brief The entity's component, to read and write. 0 if it doesn't have it, and for tags.
 * Triggers copy-on-write if the chunk is shared with a snapshot.
 * Valid until entities or components are added or removed anywhere in the world.
 */
YAPI void* yworld_get(const YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component);
/**
 * @brief Read-only access to the entity's component. Never triggers copy-on-write or marks chunks dirty.
 */
YAPI const void* yworld_get_const(const YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component);

// ---- Per-world deterministic PRNG (snapshotted with the world) ----

YAPI void yworld_rng_seed(YWORLD* world, u64 seed);
YAPI YSIM_RNG yworld_rng_state(const YWORLD* world);
YAPI void yworld_rng_state_set(YWORLD* world, YSIM_RNG state);
YAPI u32 yworld_rand_u32(YWORLD* world);
YAPI i32 yworld_rand_range_i32(YWORLD* world, i32 min, i32 max);
YAPI f32 yworld_rand_f32(YWORLD* world);
YAPI f32 yworld_rand_range_f32(YWORLD* world, f32 min, f32 max);

/**
 * @brief Writes one property of an entity's component, at once, and calls the type's `changed`. This is how the editor
 * and undo change components: nobody else has to be told. An equal value changes nothing.
 * @param property The name from the type's `properties`: yname_hash("position").
 * @param value As it is in the component, such as a Vector3. For a part of a struct or list, copy the whole, and change that.
 * @returns False if the entity doesn't have the component, or the component no such property.
 */
YAPI b8 yworld_property_set(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component, yname property, const void* value);
/** @brief The same with the property's default. */
YAPI b8 yworld_property_reset(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component, yname property);

// ---- Queries ----

#define YQUERY_MAX_TERMS 16

/** @brief Which entities a query finds. Unused places are 0. */
typedef struct YQUERY_DESC {
    COMPONENT_ID with[YQUERY_MAX_TERMS];     // Entities must have all of these, tags or components.
    COMPONENT_ID without[YQUERY_MAX_TERMS];  // And none of these.
} YQUERY_DESC;

typedef struct COMPONENT_SET {
    u64 bits[(YWORLD_MAX_COMPONENTS + 1) / 64];
} COMPONENT_SET;

/**
 * @brief A running query. Each yquery_next gives a group of entities whose components are next to each other.
 * The order is the same whenever the same things happened to the world before. It is by chunks, or by the handles' index
 * if sparse tags are in `with`: then only entities with the tag cost time, however many others there are.
 * Sparse tags can change during the query, which counts for entities that come later.
 */
typedef struct YQUERY {
    u32 count;
    const ENTITY_HANDLE* entities;

    // The rest is for the functions below.
    YWORLD* world;
    COMPONENT_SET with;
    COMPONENT_SET without;
    COMPONENT_ID tags_with[YQUERY_MAX_TERMS];
    COMPONENT_ID tags_without[YQUERY_MAX_TERMS];
    u32 tags_with_count;
    u32 tags_without_count;
    u32 archetype;  // The current one.
    u32 chunk;
    u32 row;         // The first of the group.
    u32 next_index;  // With tags_with: where to go on in the entities, otherwise in the chunk.
    b8 is_running;
} YQUERY;

/** @brief Starts a query. Several can run at once, also inside each other. */
YAPI YQUERY yquery_begin(YWORLD* world, const YQUERY_DESC* desc);
/** @brief The next group. False at the end, which also ends the query. */
YAPI b8 yquery_next(YQUERY* query);
/** @brief Only needed when leaving the loop before yquery_next returned false. Can be called twice. */
YAPI void yquery_end(YQUERY* query);
/** @brief `count` components, for the entities of the group. 0 if these entities don't have it, and for tags. Triggers copy-on-write if shared with a snapshot. */
YAPI void* yquery_column(const YQUERY* query, COMPONENT_ID component);
/** @brief Read-only `count` components, for the entities of the group. Never triggers copy-on-write or marks chunks dirty. */
YAPI const void* yquery_column_const(const YQUERY* query, COMPONENT_ID component);
/** @brief Sets a sparse tag for all entities of the group, much faster than one by one. */
YAPI void yquery_tag_add(YQUERY* query, COMPONENT_ID tag);
