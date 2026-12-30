#pragma once
// What the scene tree needs from a world besides yworld.h. Only for the files in this folder and their tests.

#include "yecs.h"

#define YWORLD_CALL_ENTITIES 3

/** @brief A change that is more than adding or removing a component, such as another parent. */
typedef struct YWORLD_CALL {
    /** @brief False if it couldn't be done. Entities can be gone by now, except the first one. In it, changes happen at once. */
    b8 (*run)(const struct YWORLD_CALL* call);
    void* context;
    ENTITY_HANDLE entities[YWORLD_CALL_ENTITIES];  // Unused ones are ENTITY_HANDLE_INVALID.
} YWORLD_CALL;

/**
 * @brief Runs it at once, or in order with the other changes when they are applied: after the queries, or in yworld_flush
 * if waits_for_flush or an entity is only alive after that.
 * @returns False if an entity is gone, there is no memory or it couldn't be done. If it waits, that is only known later.
 */
b8 yworld_call(YWORLD* world, const YWORLD_CALL* call, b8 waits_for_flush);

/** @brief Whether a query, a callback or waiting changes are going on. */
b8 yworld_is_busy(const YWORLD* world);

/**
 * @brief In init and drop: whose component it is. ENTITY_HANDLE_INVALID for a value that was never added, and while the
 * world is destroyed.
 */
ENTITY_HANDLE yworld_callback_entity(const YWORLD* world, b8* out_is_despawning);

ECS_STORAGE* yworld_storage(YWORLD* world);
const ECS_STORAGE* yworld_storage_const(const YWORLD* world);

// Another number after each yworld_component_register, which can replace property tables.
u32 yworld_registration_count(const YWORLD* world);

// ---- Parallel chunk iteration hooks (used by yworld_jobs.c and scene_tree.c) ----

// Slot 0 = launcher thread, 1..16 = Frame-Compute workers, 17..31 = stealing external threads.
#define YWORLD_MAX_WORKERS 32U

typedef struct YWORLD_WORK_ITEM {
    u32 archetype;
    u32 chunk;
    u32 row;
    u32 count;
} YWORLD_WORK_ITEM;

u32 yworld_parallel_depth(const YWORLD* world);
b8 yworld_component_is_valid(const YWORLD* world, COMPONENT_ID component);
b8 yworld_component_is_sparse(const YWORLD* world, COMPONENT_ID component);
b8 yworld_query_terms_parse(const YWORLD* world, const YQUERY_DESC* desc, COMPONENT_SET* out_with, COMPONENT_SET* out_without,
                            COMPONENT_ID* out_tags_with, u32* out_tags_with_count, COMPONENT_ID* out_tags_without, u32* out_tags_without_count);

YWORLD_WORK_ITEM* yworld_parallel_items_reserve(YWORLD* world, u32 count);
b8 yworld_parallel_begin(YWORLD* world, u32 chunk_count, void** out_dispatch_token);
void yworld_parallel_worker_enter(YWORLD* world, void* dispatch_token, u32 job_worker_index, u32* out_slot);
void yworld_parallel_worker_leave(YWORLD* world, void* dispatch_token, u32 slot);
void yworld_parallel_chunk_begin(YWORLD* world, u32 worker_slot, u32 chunk_index);
void yworld_parallel_chunk_end(YWORLD* world, u32 worker_slot, u32 chunk_index);
void yworld_parallel_tag_stage_entity(YWORLD* world, u32 worker_slot, u32 entity_index, COMPONENT_ID tag, b8 is_set);
void yworld_parallel_tag_stage_range(YWORLD* world, u32 worker_slot, u32 archetype_index, u32 chunk_in_archetype, u32 row_offset, u32 count, COMPONENT_ID tag, b8 is_set);
b8 yworld_parallel_end(YWORLD* world, void* dispatch_token, u32 chunk_count);

// ---- Parallel schedule staging & Debug access-check hooks (used by core/plugin_schedule.c) ----

typedef void (*PFN_YWORLD_ACCESS_VIOLATION)(const YWORLD* world, COMPONENT_ID component, b8 is_write, void* user_data);

typedef struct YWORLD_ACCESS_GUARD {
    const COMPONENT_SET* reads;
    const COMPONENT_SET* writes;
    PFN_YWORLD_ACCESS_VIOLATION on_violation;
    void* violation_user_data;
} YWORLD_ACCESS_GUARD;

typedef struct YWORLD_SCHEDULE_SYSTEM_TOKEN {
    void* prev_tls_world;
    void* prev_tls_dispatch_token;
    u32 prev_tls_slot;
    u32 prev_tls_chunk_index;
    b8 prev_tls_active;
    b8 prev_tls_is_schedule;
    YWORLD_ACCESS_GUARD prev_guard;
    const YWORLD* prev_guard_world;
    b8 prev_guard_active;
} YWORLD_SCHEDULE_SYSTEM_TOKEN;

u32 yworld_schedule_depth(const YWORLD* world);
u32 yworld_current_parallel_slot(const YWORLD* world);
b8 yworld_schedule_begin(YWORLD* world, u32 system_count);
b8 yworld_schedule_begin_writes(YWORLD* world, u32 system_count, const COMPONENT_SET* stage_writes);
void yworld_schedule_system_enter(YWORLD* world, u32 system_slot, b8 staging_active, const YWORLD_ACCESS_GUARD* debug_guard, YWORLD_SCHEDULE_SYSTEM_TOKEN* out_token);
void yworld_schedule_system_leave(YWORLD* world, const YWORLD_SCHEDULE_SYSTEM_TOKEN* token);
b8 yworld_schedule_end(YWORLD* world, u32 system_count);
void yworld_debug_check_component_access(const YWORLD* world, COMPONENT_ID component, b8 is_write);
