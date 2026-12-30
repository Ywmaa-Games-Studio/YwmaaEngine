#include "yworld.h"
#include "yecs.h"
#include "yworld_internal.h"

#include "core/logger.h"

#include <string.h>

#if defined(YMEMORY_NO_THREADS) || defined(YPLATFORM_NONE)
#define YWORLD_ATOMIC_U32 u32
#define YWORLD_TLS static
#define yworld_atomic_init(p, v) (*(p) = (v))
#define yworld_atomic_load(p) (*(p))
#define yworld_atomic_store(p, v) (*(p) = (v))
#define yworld_atomic_fetch_add(p, v) ((*(p) += (v)) - (v))
#define yworld_atomic_fetch_sub(p, v) ((*(p) -= (v)) + (v))
#define yworld_atomic_exchange(p, v) (yworld_st_exchange_u32((p), (v)))
static inline u32 yworld_st_exchange_u32(u32* p, u32 v) {
    const u32 old = *p;
    *p = v;
    return old;
}
static inline void yworld_spin_lock(YWORLD_ATOMIC_U32* lock) { (void)lock; }
static inline void yworld_spin_unlock(YWORLD_ATOMIC_U32* lock) { (void)lock; }
#else
#include <stdatomic.h>
#define YWORLD_ATOMIC_U32 _Atomic u32
#define YWORLD_TLS static _Thread_local
#define yworld_atomic_init(p, v) atomic_init((p), (v))
#define yworld_atomic_load(p) atomic_load_explicit((p), memory_order_acquire)
#define yworld_atomic_store(p, v) atomic_store_explicit((p), (v), memory_order_release)
#define yworld_atomic_fetch_add(p, v) atomic_fetch_add_explicit((p), (v), memory_order_acq_rel)
#define yworld_atomic_fetch_sub(p, v) atomic_fetch_sub_explicit((p), (v), memory_order_acq_rel)
#define yworld_atomic_exchange(p, v) atomic_exchange_explicit((p), (v), memory_order_acq_rel)
static inline void yworld_spin_lock(YWORLD_ATOMIC_U32* lock) {
    while (atomic_exchange_explicit(lock, 1U, memory_order_acquire) != 0U) {
#if defined(__x86_64__) || defined(__i386__)
        __asm__ volatile("pause" ::: "memory");
#elif defined(__aarch64__) || defined(__arm__)
        __asm__ volatile("yield" ::: "memory");
#endif
    }
}
static inline void yworld_spin_unlock(YWORLD_ATOMIC_U32* lock) {
    atomic_store_explicit(lock, 0U, memory_order_release);
}
#endif

#define DEFAULT_CHUNK_SIZE KIBIBYTES(16)
#define MAX_CHUNK_SIZE KIBIBYTES(256)
#define COMMAND_BLOCK_SIZE KIBIBYTES(16)
#define COMMAND_ALIGNMENT 8
#define MAX_BATCH 32  // Waiting components of one entity that are added at once.
#define YWORLD_FRAME_WORKER_SLOTS 16U
#define YWORLD_AUX_SLOT_START (1U + YWORLD_FRAME_WORKER_SLOTS)
#define YWORLD_PLACEHOLDER_SEQ_MASK 0x7FFFFFFFU
#define YWORLD_FIRST_TAG_OP_CAPACITY 256U
#define YWORLD_FIRST_SPAWN_MAP_CAPACITY 64U

STATIC_ASSERT(MAX_CHUNK_SIZE / sizeof(ENTITY_HANDLE) <= 0xFFFFU, "Chunk row/count must fit in 16 bits.");

typedef enum COMMAND_TYPE {
    COMMAND_SPAWN,
    COMMAND_DESPAWN,
    COMMAND_ADD,
    COMMAND_REMOVE,
    COMMAND_CALL,  // Its value is a YWORLD_CALL.
} COMMAND_TYPE;

// A change that waits. Its value follows, aligned as its type needs it.
typedef struct COMMAND {
    u32 size;          // To the next one.
    u32 value_offset;  // From here, 0 without a value.
    ENTITY_HANDLE entity;
    COMPONENT_ID component;
    COMMAND_TYPE type;
} COMMAND;

STATIC_ASSERT(sizeof(COMMAND) % COMMAND_ALIGNMENT == 0, "Commands follow each other");

typedef struct COMMAND_BLOCK {
    _Alignas(YWORLD_MAX_COMPONENT_ALIGNMENT) struct COMMAND_BLOCK* next;
    u32 size;  // Of the data, which follows.
    u32 used;
} COMMAND_BLOCK;

// Blocks are kept for the next time.
typedef struct COMMAND_BUFFER {
    COMMAND_BLOCK* first;
    COMMAND_BLOCK* current;  // The ones after it are empty.
    u32 count;
} COMMAND_BUFFER;

typedef struct COMMAND_CURSOR {
    COMMAND_BLOCK* block;
    u32 offset;
} COMMAND_CURSOR;

typedef struct COMPONENT_TYPE {
    COMPONENT_DESC desc;  // With names and properties of our own.
    yname name;
    yname old_name;
    u64 properties_size;
    b8 is_detached;
} COMPONENT_TYPE;

typedef struct WORKER_TAG_OP {
    u32 a;  // is_range == 0: entity_index; is_range == 1: archetype_index
    u32 b;  // is_range == 1: chunk_in_archetype
    u32 c;  // is_range == 1: (row_offset << 16) | count
    u16 tag;
    u8 is_set;
    u8 is_range;
} WORKER_TAG_OP;

typedef struct PARALLEL_SLICE {
    COMMAND_BLOCK* start_block;
    u32 start_offset;
    u32 count;
} PARALLEL_SLICE;

typedef struct PARALLEL_TAG_SLICE {
    u32 start;
    u32 count;
} PARALLEL_TAG_SLICE;

typedef struct PARALLEL_CHUNK_RECORD {
    _Alignas(64) u32 worker_slot;
    PARALLEL_SLICE after_query;
    PARALLEL_SLICE after_flush;
    PARALLEL_TAG_SLICE tag_ops;
} PARALLEL_CHUNK_RECORD;

typedef struct YPARALLEL_TLS {
    YWORLD* world;
    void* dispatch_token;
    u32 worker_slot;
    u32 chunk_index;
    b8 active;
    b8 is_schedule;
} YPARALLEL_TLS;

typedef struct WORKER_BUFFER {
    _Alignas(64) COMMAND_BUFFER after_query;
    COMMAND_BUFFER after_flush;
    WORKER_TAG_OP* tag_ops;
    u32 tag_ops_count;
    u32 tag_ops_capacity;
    ENTITY_HANDLE* spawn_map;
    u32 spawn_map_capacity;
    u32 spawn_seq;
    YWORLD_ATOMIC_U32 in_use;
    b8 touched;
    YPARALLEL_TLS saved_tls;
} WORKER_BUFFER;

typedef struct YWORLD_DISPATCH_TOKEN {
    void* prev_launcher_token;
    u32 chunk_count;
} YWORLD_DISPATCH_TOKEN;

typedef struct YWORLD_PARALLEL_STATE {
    YWORLD_ATOMIC_U32 alloc_lock;  // Cold-path guard for worker block/array growth only.
    YWORLD_WORK_ITEM* items;
    u32 items_capacity;
    PARALLEL_CHUNK_RECORD* chunk_records;
    u32 chunk_record_capacity;
    YWORLD_DISPATCH_TOKEN active_token;
    WORKER_BUFFER workers[YWORLD_MAX_WORKERS];
} YWORLD_PARALLEL_STATE;

typedef struct YWORLD_SCHEDULE_STATE {
    YWORLD_ATOMIC_U32 alloc_lock;  // Cold-path guard for per-system slot block/array growth only.
    WORKER_BUFFER* slots;
    u32 slot_capacity;
} YWORLD_SCHEDULE_STATE;

struct YWORLD {
    ECS_STORAGE storage;
    COMPONENT_TYPE types[YWORLD_MAX_COMPONENTS + 1];
    u32 type_count;
    u32 registration_count;
    COMPONENT_SET sparse_tags;
    YWORLD_ATOMIC_U32 query_depth;     // Running queries (sequential + parallel + schedule).
    YWORLD_ATOMIC_U32 parallel_depth;  // Running parallel queries.
    YWORLD_ATOMIC_U32 schedule_depth;  // Running parallel schedule stages.
    u32 callback_depth;                // In init or drop.
    ENTITY_HANDLE callback_entity;     // See yworld_callback_entity.
    b8 is_despawning;
    b8 is_applying;
    b8 is_closing;
    COMMAND_BUFFER after_query;
    COMMAND_BUFFER after_flush;
    u64 skipped_command_count;
    YSIM_RNG rng;
    YWORLD_PARALLEL_STATE* parallel;   // Allocated lazily on first parallel query.
    YWORLD_SCHEDULE_STATE* schedule;   // Allocated lazily on first parallel schedule stage.
};

YWORLD_TLS YPARALLEL_TLS tls_parallel = {0};
YWORLD_TLS void* tls_launcher_token = 0;

#if defined(_DEBUG) || YMEMORY_DEBUG
typedef struct YACCESS_GUARD_TLS {
    const YWORLD* world;
    YWORLD_ACCESS_GUARD guard;
    b8 active;
} YACCESS_GUARD_TLS;
YWORLD_TLS YACCESS_GUARD_TLS tls_access_guard = {0};
#endif

static b8 is_parallel_active_on_this_thread(const YWORLD* world) {
    return tls_parallel.active && tls_parallel.world == world;
}

static WORKER_BUFFER* active_worker_buffer(const YWORLD* world) {
    if (tls_parallel.is_schedule) return &world->schedule->slots[tls_parallel.worker_slot];
    return &world->parallel->workers[tls_parallel.worker_slot];
}

static YWORLD_ATOMIC_U32* active_alloc_lock(YWORLD* world) {
    if (tls_parallel.is_schedule) return &world->schedule->alloc_lock;
    return &world->parallel->alloc_lock;
}

static b8 is_busy(const YWORLD* world) {
    return yworld_atomic_load(&world->query_depth) != 0U || world->callback_depth != 0U;
}

static b8 component_check(const YWORLD* world, COMPONENT_ID component) {
    if (component != COMPONENT_ID_INVALID && component <= world->type_count) return true;
    PRINT_ERROR("The world has no component type with the ID %u.", component);
    return false;
}

static b8 is_sparse(const YWORLD* world, COMPONENT_ID component) {
    return component_set_has(&world->sparse_tags, component);
}

static ENTITY_HANDLE placeholder_make(u32 worker_slot, u32 spawn_id, b8 waits_for_flush) {
    return (ENTITY_HANDLE){
        .index = ECS_PLACEHOLDER_BIT | (spawn_id & YWORLD_PLACEHOLDER_SEQ_MASK),
        .generation = ((worker_slot + 1U) << 1) | (waits_for_flush ? 1U : 0U),
    };
}

static u32 placeholder_slot(ENTITY_HANDLE entity) {
    return (entity.generation >> 1) - 1U;
}

static u32 placeholder_seq(ENTITY_HANDLE entity) {
    return entity.index & YWORLD_PLACEHOLDER_SEQ_MASK;
}

static b8 placeholder_waits_for_flush(ENTITY_HANDLE entity) {
    return (entity.generation & 1U) != 0U;
}

// With the entity whose component it is, or ENTITY_HANDLE_INVALID.
static void callback_run(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component, PFN_COMPONENT_CALLBACK callback, void* components, u32 count) {
    if (!callback) return;
    const ENTITY_HANDLE outer = world->callback_entity;  // Writing a property in a callback calls another one.
    ++world->callback_depth;
    world->callback_entity = entity;
    callback(components, count, world->types[component].desc.user_data);
    world->callback_entity = outer;
    --world->callback_depth;
}

static void component_drop(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component, void* components, u32 count) {
    callback_run(world, entity, component, world->types[component].desc.drop, components, count);
}

// For a component without a value, which is all zeros. Not inline, so that adding values stays small.
static YNOINLINE void component_init(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component, void* place, u32 size) {
    const COMPONENT_DESC* desc = &world->types[component].desc;
    if (desc->properties) memcpy(place, desc->properties->default_value, size);
    callback_run(world, entity, component, desc->init, place, 1);
}

// ---- Waiting changes ----

static u8* block_data(COMMAND_BLOCK* block) {
    return (u8*)(block + 1);
}

// With room for a value, unless its size is 0.
static COMMAND* command_add(YWORLD* world, COMMAND_BUFFER* buffer, COMMAND_TYPE type, ENTITY_HANDLE entity, COMPONENT_ID component, u32 value_size, u32 value_alignment, b8 locked_alloc) {
    // Blocks and the longest alignment are the same, so offsets are as aligned as addresses.
    const u64 needed = sizeof(COMMAND) + (value_size ? value_size + (u64)value_alignment + COMMAND_ALIGNMENT : 0);

    COMMAND_BLOCK* block = buffer->current;
    while (block && block->size - block->used < needed && block->next) block = block->next;
    if (!block || block->size - block->used < needed) {
        const u64 size = get_aligned(needed > COMMAND_BLOCK_SIZE ? needed : COMMAND_BLOCK_SIZE, YWORLD_MAX_COMPONENT_ALIGNMENT);
        if (locked_alloc) yworld_spin_lock(active_alloc_lock(world));
        COMMAND_BLOCK* added = ecs_allocate(&world->storage.memory, sizeof(COMMAND_BLOCK) + size, _Alignof(COMMAND_BLOCK));
        if (locked_alloc) yworld_spin_unlock(active_alloc_lock(world));
        if (!added) {
            PRINT_ERROR("No memory for a change that has to wait.");
            return 0;
        }
        added->next = 0;
        added->size = (u32)size;
        added->used = 0;
        if (block) {
            block->next = added;
        } else {
            buffer->first = added;
        }
        block = added;
    }
    buffer->current = block;

    const u32 start = block->used;
    COMMAND* command = (COMMAND*)(block_data(block) + start);
    u32 end = start + sizeof(COMMAND);
    u32 value_offset = 0;
    if (value_size) {
        const u32 value_start = (u32)get_aligned(end, value_alignment);
        value_offset = value_start - start;
        end = (u32)get_aligned(value_start + value_size, COMMAND_ALIGNMENT);
    }
    *command = (COMMAND){.size = end - start, .value_offset = value_offset, .entity = entity, .component = component, .type = type};
    block->used = end;
    ++buffer->count;
    return command;
}

static void* command_value(COMMAND* command) {
    return command->value_offset ? (u8*)command + command->value_offset : 0;
}

static COMMAND* command_push_ex(YWORLD* world, COMMAND_BUFFER* buffer, COMMAND_TYPE type, ENTITY_HANDLE entity, COMPONENT_ID component, const void* value, b8 locked_alloc) {
    if (world->is_closing) return 0;
    const COMPONENT_DESC* desc = &world->types[component].desc;
    const u32 size = !value ? 0 : (type == COMMAND_CALL ? sizeof(YWORLD_CALL) : desc->size);
    COMMAND* command = command_add(world, buffer, type, entity, component, size, type == COMMAND_CALL ? _Alignof(YWORLD_CALL) : desc->alignment, locked_alloc);
    if (command && size) memcpy(command_value(command), value, size);
    return command;
}

static COMMAND* command_push(YWORLD* world, COMMAND_BUFFER* buffer, COMMAND_TYPE type, ENTITY_HANDLE entity, COMPONENT_ID component, const void* value) {
    return command_push_ex(world, buffer, type, entity, component, value, false);
}

// Where the cursor is, also if commands were added since. 0 at the end.
static COMMAND* command_peek(const COMMAND_BUFFER* buffer, COMMAND_CURSOR* cursor) {
    if (!cursor->block) cursor->block = buffer->first;
    if (!cursor->block) return 0;
    while (cursor->offset == cursor->block->used) {
        if (cursor->block == buffer->current) return 0;
        cursor->block = cursor->block->next;
        cursor->offset = 0;
    }
    return (COMMAND*)(block_data(cursor->block) + cursor->offset);
}

static void commands_reset(COMMAND_BUFFER* buffer) {
    for (COMMAND_BLOCK* block = buffer->first; block; block = block->next) block->used = 0;
    buffer->current = buffer->first;
    buffer->count = 0;
}

static void command_blocks_free(YWORLD* world, COMMAND_BUFFER* buffer) {
    for (COMMAND_BLOCK* block = buffer->first; block;) {
        COMMAND_BLOCK* next = block->next;
        ecs_free(&world->storage.memory, block, sizeof(COMMAND_BLOCK) + block->size);
        block = next;
    }
    *buffer = (COMMAND_BUFFER){0};
}

static void commands_free(YWORLD* world, COMMAND_BUFFER* buffer) {
    COMMAND_CURSOR cursor = {0};
    for (COMMAND* command; (command = command_peek(buffer, &cursor)); cursor.offset += command->size) {
        if (command->value_offset) component_drop(world, ENTITY_HANDLE_INVALID, command->component, command_value(command), 1);
    }
    command_blocks_free(world, buffer);
}

static b8 commands_have(const COMMAND_BUFFER* buffer, COMPONENT_ID component) {
    COMMAND_CURSOR cursor = {0};
    for (COMMAND* command; (command = command_peek(buffer, &cursor)); cursor.offset += command->size) {
        if (command->type == COMMAND_ADD && command->component == component) return true;
    }
    return false;
}

// A component type before and after its library was reloaded.
typedef struct CONVERSION {
    const YSTRUCT_DESC* old_properties;
    const YSTRUCT_DESC* new_properties;
} CONVERSION;

static void component_convert(void* context, const void* old_component, void* new_component) {
    const CONVERSION* conversion = context;
    ystruct_convert(conversion->old_properties, old_component, conversion->new_properties, new_component);
}

// Copies what waits, with converted values for one component. False without memory.
static b8 commands_convert(YWORLD* world, const COMMAND_BUFFER* buffer, COMPONENT_ID component, CONVERSION* conversion, COMMAND_BUFFER* out) {
    COMMAND_CURSOR cursor = {0};
    for (COMMAND* command; (command = command_peek(buffer, &cursor)); cursor.offset += command->size) {
        if (command->type != COMMAND_ADD || command->component != component || !command->value_offset) {
            if (!command_push(world, out, command->type, command->entity, command->component, command_value(command))) return false;
            continue;
        }
        COMMAND* converted = command_add(world, out, command->type, command->entity, component, conversion->new_properties->size, conversion->new_properties->alignment, false);
        if (!converted) return false;
        component_convert(conversion, command_value(command), command_value(converted));
    }
    return true;
}

// ---- Changes at once, without checks ----

// Adds to an entity that is alive, or makes one alive that has only a slot. False without memory, and nothing has changed.
static b8 values_add(YWORLD* world, ENTITY_HANDLE entity, const COMPONENT_VALUE* values, u32 value_count) {
    ECS_STORAGE* storage = &world->storage;
    const ECS_SLOT* slot = ecs_slot_at(storage, entity.index);
    const b8 is_new = slot->state != ECS_SLOT_ALIVE;
    ECS_ARCHETYPE* source = storage->archetypes[is_new ? 0 : slot->archetype];

    COMPONENT_SET has = source->components;
    COMPONENT_SET wanted = has;
    COMPONENT_ID added = COMPONENT_ID_INVALID;
    u32 added_count = 0;
    for (u32 i = 0; i < value_count; ++i) {
        const COMPONENT_ID component = values[i].component;
        if (is_sparse(world, component) || component_set_has(&wanted, component)) continue;
        component_set_add(&wanted, component);
        added = component;
        ++added_count;
    }

    ECS_ARCHETYPE* target = source;
    if (added_count) target = added_count == 1 ? ecs_archetype_toggle(storage, source, added) : ecs_archetype_get(storage, &wanted);
    if (!target) return false;
    if (is_new ? !ecs_row_add(storage, target, entity) : !ecs_row_move(storage, target, entity)) return false;
    if (!is_new && !added_count && !ecs_chunk_prepare_write(storage, target, slot->row / target->chunk_capacity)) return false;

    // First all zeros: init and drop can look at the entity's other components.
    if (added_count) {
        for (u32 i = 0; i < target->column_count; ++i) {
            const ECS_COLUMN* column = &target->columns[i];
            if (column->size && !component_set_has(&has, column->component)) memset(ecs_component_at(target, column, slot->row), 0, column->size);
        }
    }
    for (u32 i = 0; i < value_count; ++i) {
        const COMPONENT_ID component = values[i].component;
        if (is_sparse(world, component)) {
            ecs_tag_set(storage, component, entity.index, true);
            continue;
        }
        const ECS_COLUMN* column = ecs_column(target, component);
        const b8 is_there = component_set_has(&has, component);
        component_set_add(&has, component);
        if (!column->size) continue;
        void* place = ecs_component_at(target, column, slot->row);
        if (values[i].value == place) continue;  // Its own value.
        if (values[i].value) {
            // It may point to a component of another entity: moving an entity leaves the old bytes as they were.
            if (is_there) component_drop(world, entity, component, place, 1);
            memcpy(place, values[i].value, column->size);
        } else if (!is_there) {
            component_init(world, entity, component, place, column->size);
        }
    }
    return true;
}

static b8 component_remove(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component) {
    ECS_STORAGE* storage = &world->storage;
    if (is_sparse(world, component)) {
        ecs_tag_set(storage, component, entity.index, false);
        return true;
    }
    const ECS_SLOT* slot = ecs_slot_at(storage, entity.index);
    ECS_ARCHETYPE* source = storage->archetypes[slot->archetype];
    const ECS_COLUMN* column = ecs_column(source, component);
    if (!column) return true;
    // What can fail comes before the drop.
    ECS_ARCHETYPE* target = ecs_archetype_toggle(storage, source, component);
    if (!target || !ecs_row_reserve(storage, target)) return false;
    if (column->size) component_drop(world, entity, component, ecs_component_at(source, column, slot->row), 1);
    return ecs_row_move(storage, target, entity);
}

static void entity_remove(YWORLD* world, ENTITY_HANDLE entity) {
    ECS_STORAGE* storage = &world->storage;
    const ECS_SLOT* slot = ecs_slot_at(storage, entity.index);
    const ECS_ARCHETYPE* archetype = storage->archetypes[slot->archetype];
    world->is_despawning = true;
    for (u32 i = 0; i < archetype->column_count; ++i) {
        const ECS_COLUMN* column = &archetype->columns[i];
        if (column->size) component_drop(world, entity, column->component, ecs_component_at(archetype, column, slot->row), 1);
    }
    world->is_despawning = false;
    ecs_row_remove(storage, entity);
    ecs_slot_free(storage, entity.index);
}

// ---- Applying what waited ----

// A spawn or an added component, together with the components that come right after it for the same entity.
static void add_apply(YWORLD* world, const COMMAND_BUFFER* buffer, COMMAND_CURSOR* cursor, COMMAND* command) {
    const ENTITY_HANDLE entity = command->entity;
    COMPONENT_VALUE values[MAX_BATCH];
    u32 value_count = 0, command_count = 0;
    do {
        if (command->type == COMMAND_ADD) values[value_count++] = (COMPONENT_VALUE){command->component, command_value(command)};
        ++command_count;
        cursor->offset += command->size;
        command = command_peek(buffer, cursor);
    } while (command && command->type == COMMAND_ADD && entity_handle_equals(command->entity, entity) && value_count < MAX_BATCH);

    const ECS_SLOT* slot = ecs_slot(&world->storage, entity);
    if (slot) {
        if (values_add(world, entity, values, value_count)) return;
        PRINT_ERROR("No memory for %s, which had to wait.", slot->state == ECS_SLOT_ALIVE ? "a component" : "an entity");
        if (slot->state != ECS_SLOT_ALIVE) ecs_slot_free(&world->storage, entity.index);
    } else {
        world->skipped_command_count += command_count;
    }
    for (u32 i = 0; i < value_count; ++i) {
        if (values[i].value) component_drop(world, ENTITY_HANDLE_INVALID, values[i].component, (void*)values[i].value, 1);
    }
}

static void commands_apply(YWORLD* world, COMMAND_BUFFER* buffer) {
    if (!buffer->count) return;
    world->is_applying = true;
    COMMAND_CURSOR cursor = {0};
    // Callbacks can add more on the way. They are applied too.
    for (COMMAND* command; (command = command_peek(buffer, &cursor));) {
        if (command->type == COMMAND_SPAWN || command->type == COMMAND_ADD) {
            add_apply(world, buffer, &cursor, command);
            continue;
        }
        cursor.offset += command->size;
        if (!ecs_slot(&world->storage, command->entity)) {
            ++world->skipped_command_count;
        } else if (command->type == COMMAND_DESPAWN) {
            entity_remove(world, command->entity);
        } else if (command->type == COMMAND_CALL) {
            const YWORLD_CALL* call = command_value(command);
            if (!call->run(call)) ++world->skipped_command_count;
        } else if (!component_remove(world, command->entity, command->component)) {
            PRINT_ERROR("No memory to remove a component, which had to wait.");
        }
    }
    commands_reset(buffer);
    world->is_applying = false;
}

// After everything that can end what the usual functions wait for.
static void settle(YWORLD* world) {
    if (!is_busy(world) && !world->is_applying) commands_apply(world, &world->after_query);
}

b8 yworld_flush(YWORLD* world) {
    if (is_busy(world) || world->is_applying) {
        PRINT_ERROR("yworld_flush was called %s.", yworld_atomic_load(&world->query_depth) ? "while a query runs. Is a yquery_end missing after a break?" : "in a component's init or drop");
        return false;
    }
    commands_apply(world, &world->after_flush);
    settle(world);
    return true;
}

// ---- The three forms of changes ----

typedef enum CHANGE_FORM {
    CHANGE_USUAL,
    CHANGE_NOW,
    CHANGE_WAITS,
} CHANGE_FORM;

typedef enum CHANGE_ROUTE {
    ROUTE_NONE,
    ROUTE_NOW,
    ROUTE_AFTER_QUERY,
    ROUTE_AFTER_FLUSH,
} CHANGE_ROUTE;

static CHANGE_ROUTE change_route(const YWORLD* world, CHANGE_FORM form) {
    if (form == CHANGE_WAITS) return ROUTE_AFTER_FLUSH;
    if (!is_busy(world)) return ROUTE_NOW;
    if (form == CHANGE_USUAL) return ROUTE_AFTER_QUERY;
    PRINT_ERROR("Entities and components can't change at once %s. Use the function without _now.",
                yworld_atomic_load(&world->query_depth) ? "while a query runs" : "in a component's init or drop");
    return ROUTE_NONE;
}

// ROUTE_NONE if the entity is gone. A change to one that isn't alive yet goes to where its spawn is, so it comes after it.
static CHANGE_ROUTE entity_route(const YWORLD* world, ENTITY_HANDLE entity, CHANGE_FORM form, b8 never_waits) {
    if (ecs_is_placeholder(entity)) {
        if (!is_parallel_active_on_this_thread(world)) return ROUTE_NONE;
        if (placeholder_slot(entity) != tls_parallel.worker_slot) return ROUTE_NONE;
        if (placeholder_seq(entity) >= active_worker_buffer(world)->spawn_seq) return ROUTE_NONE;
        if (form == CHANGE_NOW) return ROUTE_NONE;
        return placeholder_waits_for_flush(entity) ? ROUTE_AFTER_FLUSH : ROUTE_AFTER_QUERY;
    }
    const ECS_SLOT* slot = ecs_slot(&world->storage, entity);
    if (!slot) return ROUTE_NONE;
    if (slot->state != ECS_SLOT_ALIVE) {
        if (form == CHANGE_NOW) return ROUTE_NONE;
        return slot->state == ECS_SLOT_WAITS_FOR_QUERY ? ROUTE_AFTER_QUERY : ROUTE_AFTER_FLUSH;
    }
    if (is_parallel_active_on_this_thread(world)) {
        if (form == CHANGE_WAITS) return ROUTE_AFTER_FLUSH;
        if (form == CHANGE_NOW) {
            PRINT_ERROR("Entities and components can't change at once while a parallel query runs. Use the function without _now.");
            return ROUTE_NONE;
        }
        return ROUTE_AFTER_QUERY;
    }
    return never_waits && form != CHANGE_WAITS ? ROUTE_NOW : change_route(world, form);
}

static COMMAND_BUFFER* route_buffer(YWORLD* world, CHANGE_ROUTE route) {
    if (is_parallel_active_on_this_thread(world)) {
        WORKER_BUFFER* worker = active_worker_buffer(world);
        return route == ROUTE_AFTER_QUERY ? &worker->after_query : &worker->after_flush;
    }
    return route == ROUTE_AFTER_QUERY ? &world->after_query : &world->after_flush;
}

static ENTITY_HANDLE spawn(YWORLD* world, const COMPONENT_VALUE* values, u32 value_count, CHANGE_FORM form) {
    for (u32 i = 0; i < value_count; ++i) {
        if (!component_check(world, values[i].component)) return ENTITY_HANDLE_INVALID;
    }
    const CHANGE_ROUTE route = change_route(world, form);
    if (route == ROUTE_NONE || world->is_closing) return ENTITY_HANDLE_INVALID;

    const b8 parallel = is_parallel_active_on_this_thread(world);
    ENTITY_HANDLE entity;
    WORKER_BUFFER* worker = 0;
    if (parallel) {
        worker = active_worker_buffer(world);
        if (worker->spawn_seq > YWORLD_PLACEHOLDER_SEQ_MASK) {
            PRINT_ERROR("Too many spawns in one parallel query for a single worker.");
            return ENTITY_HANDLE_INVALID;
        }
        entity = placeholder_make(tls_parallel.worker_slot, worker->spawn_seq++, route == ROUTE_AFTER_FLUSH);
    } else {
        entity = ecs_slot_take(&world->storage, route == ROUTE_AFTER_FLUSH ? ECS_SLOT_WAITS_FOR_FLUSH : ECS_SLOT_WAITS_FOR_QUERY);
        if (!entity.generation) return entity;
    }

    if (route == ROUTE_NOW) {
        if (!values_add(world, entity, values, value_count)) {
            ecs_slot_free(&world->storage, entity.index);
            return ENTITY_HANDLE_INVALID;
        }
        settle(world);
        return entity;
    }

    COMMAND_BUFFER* buffer = route_buffer(world, route);
    COMMAND_BLOCK* old_block = buffer->current;
    const u32 old_used = old_block ? old_block->used : 0;
    const u32 old_count = buffer->count;
    b8 is_pushed = command_push_ex(world, buffer, COMMAND_SPAWN, entity, COMPONENT_ID_INVALID, 0, parallel) != 0;
    for (u32 i = 0; i < value_count && is_pushed; ++i) {
        is_pushed = command_push_ex(world, buffer, COMMAND_ADD, entity, values[i].component, values[i].value, parallel) != 0;
    }
    if (is_pushed) return entity;
    // All or nothing.
    for (COMMAND_BLOCK* block = old_block ? old_block->next : buffer->first; block; block = block->next) block->used = 0;
    if (old_block) old_block->used = old_used;
    buffer->current = old_block ? old_block : buffer->first;
    buffer->count = old_count;
    if (parallel) {
        --worker->spawn_seq;
    } else {
        ecs_slot_free(&world->storage, entity.index);
    }
    return ENTITY_HANDLE_INVALID;
}

static b8 despawn(YWORLD* world, ENTITY_HANDLE entity, CHANGE_FORM form) {
    const CHANGE_ROUTE route = entity_route(world, entity, form, false);
    if (route == ROUTE_NONE) return false;
    const b8 parallel = is_parallel_active_on_this_thread(world);
    if (route != ROUTE_NOW) return command_push_ex(world, route_buffer(world, route), COMMAND_DESPAWN, entity, COMPONENT_ID_INVALID, 0, parallel) != 0;
    entity_remove(world, entity);
    settle(world);
    return true;
}

static b8 add(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component, const void* value, CHANGE_FORM form) {
    if (!component_check(world, component)) return false;
    const b8 sparse = is_sparse(world, component);
    const b8 parallel = is_parallel_active_on_this_thread(world);
    if (parallel && sparse && form == CHANGE_USUAL && !ecs_is_placeholder(entity)) {
        const ECS_SLOT* slot = ecs_slot(&world->storage, entity);
        if (!slot || slot->state != ECS_SLOT_ALIVE) {
            if (!slot) return false;
            COMMAND_BUFFER* buffer = route_buffer(world, slot->state == ECS_SLOT_WAITS_FOR_QUERY ? ROUTE_AFTER_QUERY : ROUTE_AFTER_FLUSH);
            return command_push_ex(world, buffer, COMMAND_ADD, entity, component, value, true) != 0;
        }
        yworld_parallel_tag_stage_entity(world, tls_parallel.worker_slot, entity.index, component, true);
        return true;
    }
    const CHANGE_ROUTE route = entity_route(world, entity, form, sparse);
    if (route == ROUTE_NONE) return false;
    if (route != ROUTE_NOW) return command_push_ex(world, route_buffer(world, route), COMMAND_ADD, entity, component, value, parallel) != 0;
    if (!values_add(world, entity, &(COMPONENT_VALUE){component, value}, 1)) return false;
    settle(world);
    return true;
}

static b8 remove_component(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component, CHANGE_FORM form) {
    if (!component_check(world, component)) return false;
    const b8 sparse = is_sparse(world, component);
    const b8 parallel = is_parallel_active_on_this_thread(world);
    if (parallel && sparse && form == CHANGE_USUAL && !ecs_is_placeholder(entity)) {
        const ECS_SLOT* slot = ecs_slot(&world->storage, entity);
        if (!slot || slot->state != ECS_SLOT_ALIVE) {
            if (!slot) return false;
            COMMAND_BUFFER* buffer = route_buffer(world, slot->state == ECS_SLOT_WAITS_FOR_QUERY ? ROUTE_AFTER_QUERY : ROUTE_AFTER_FLUSH);
            return command_push_ex(world, buffer, COMMAND_REMOVE, entity, component, 0, true) != 0;
        }
        yworld_parallel_tag_stage_entity(world, tls_parallel.worker_slot, entity.index, component, false);
        return true;
    }
    const CHANGE_ROUTE route = entity_route(world, entity, form, sparse);
    if (route == ROUTE_NONE) return false;
    if (route != ROUTE_NOW) return command_push_ex(world, route_buffer(world, route), COMMAND_REMOVE, entity, component, 0, parallel) != 0;
    if (!component_remove(world, entity, component)) return false;
    settle(world);
    return true;
}

ENTITY_HANDLE yworld_spawn(YWORLD* world, const COMPONENT_VALUE* values, u32 value_count) {
    return spawn(world, values, value_count, CHANGE_USUAL);
}
ENTITY_HANDLE yworld_spawn_now(YWORLD* world, const COMPONENT_VALUE* values, u32 value_count) {
    return spawn(world, values, value_count, CHANGE_NOW);
}
ENTITY_HANDLE yworld_cmd_spawn(YWORLD* world, const COMPONENT_VALUE* values, u32 value_count) {
    return spawn(world, values, value_count, CHANGE_WAITS);
}
b8 yworld_despawn(YWORLD* world, ENTITY_HANDLE entity) {
    return despawn(world, entity, CHANGE_USUAL);
}
b8 yworld_despawn_now(YWORLD* world, ENTITY_HANDLE entity) {
    return despawn(world, entity, CHANGE_NOW);
}
b8 yworld_cmd_despawn(YWORLD* world, ENTITY_HANDLE entity) {
    return despawn(world, entity, CHANGE_WAITS);
}
b8 yworld_add(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component, const void* value) {
    return add(world, entity, component, value, CHANGE_USUAL);
}
b8 yworld_add_now(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component, const void* value) {
    return add(world, entity, component, value, CHANGE_NOW);
}
b8 yworld_cmd_add(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component, const void* value) {
    return add(world, entity, component, value, CHANGE_WAITS);
}
b8 yworld_remove(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component) {
    return remove_component(world, entity, component, CHANGE_USUAL);
}
b8 yworld_remove_now(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component) {
    return remove_component(world, entity, component, CHANGE_NOW);
}
b8 yworld_cmd_remove(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component) {
    return remove_component(world, entity, component, CHANGE_WAITS);
}

b8 yworld_call(YWORLD* world, const YWORLD_CALL* call, b8 waits_for_flush) {
    const b8 parallel = is_parallel_active_on_this_thread(world);
    b8 waits = is_busy(world);
    for (u32 i = 0; i < YWORLD_CALL_ENTITIES; ++i) {
        const ENTITY_HANDLE entity = call->entities[i];
        if (!entity_handle_is_valid(entity)) continue;
        if (ecs_is_placeholder(entity)) {
            if (!parallel || placeholder_slot(entity) != tls_parallel.worker_slot ||
                placeholder_seq(entity) >= active_worker_buffer(world)->spawn_seq) {
                return false;
            }
            if (placeholder_waits_for_flush(entity)) waits_for_flush = true;
            waits = true;
            continue;
        }
        const ECS_SLOT* slot = ecs_slot(&world->storage, entity);
        if (!slot) return false;
        // After all of them are alive.
        if (slot->state == ECS_SLOT_WAITS_FOR_FLUSH) waits_for_flush = true;
        if (slot->state == ECS_SLOT_WAITS_FOR_QUERY) waits = true;
    }
    if (waits || waits_for_flush) {
        COMMAND_BUFFER* buffer = route_buffer(world, waits_for_flush ? ROUTE_AFTER_FLUSH : ROUTE_AFTER_QUERY);
        return command_push_ex(world, buffer, COMMAND_CALL, call->entities[0], COMPONENT_ID_INVALID, call, parallel) != 0;
    }
    if (!call->run(call)) return false;
    settle(world);
    return true;
}

b8 yworld_is_busy(const YWORLD* world) {
    return is_busy(world) || world->is_applying;
}

ENTITY_HANDLE yworld_callback_entity(const YWORLD* world, b8* out_is_despawning) {
    *out_is_despawning = world->is_despawning;
    return world->callback_entity;
}

ECS_STORAGE* yworld_storage(YWORLD* world) {
    return &world->storage;
}

const ECS_STORAGE* yworld_storage_const(const YWORLD* world) {
    return &world->storage;
}

void yworld_tag_clear(YWORLD* world, COMPONENT_ID tag) {
    if (yworld_atomic_load(&world->parallel_depth) != 0U || yworld_atomic_load(&world->schedule_depth) != 0U) {
        PRINT_ERROR("yworld_tag_clear can't be called while a parallel query or schedule stage runs.");
        return;
    }
    if (!component_check(world, tag)) return;
    if (!is_sparse(world, tag)) {
        PRINT_ERROR("yworld_tag_clear: '%s' isn't a sparse tag.", world->types[tag].desc.name);
        return;
    }
    memset(world->storage.tags[tag].bits, 0, (size_t)world->storage.page_count * ECS_PAGE_WORDS * sizeof(u64));
    ++world->storage.tag_versions[tag];
}

// ---- Looking at entities ----

static const ECS_SLOT* alive_slot(const YWORLD* world, ENTITY_HANDLE entity) {
    const ECS_SLOT* slot = ecs_slot(&world->storage, entity);
    return slot && slot->state == ECS_SLOT_ALIVE ? slot : 0;
}

b8 yworld_is_alive(const YWORLD* world, ENTITY_HANDLE entity) {
    return alive_slot(world, entity) != 0;
}

b8 yworld_has(const YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component) {
    const ECS_SLOT* slot = alive_slot(world, entity);
    if (!component_check(world, component)) return false;
    yworld_debug_check_component_access(world, component, false);
    if (!slot) return false;
    if (is_sparse(world, component)) return ecs_tag_has(&world->storage, component, entity.index);
    return ecs_column(world->storage.archetypes[slot->archetype], component) != 0;
}

const void* yworld_get_const(const YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component) {
    const ECS_SLOT* slot = alive_slot(world, entity);
    if (!component_check(world, component)) return 0;
    yworld_debug_check_component_access(world, component, false);
    if (!slot) return 0;
    const ECS_ARCHETYPE* archetype = world->storage.archetypes[slot->archetype];
    const ECS_COLUMN* column = ecs_column(archetype, component);
    return column && column->size ? ecs_component_at(archetype, column, slot->row) : 0;
}

void* yworld_get(const YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component) {
    const ECS_SLOT* slot = alive_slot(world, entity);
    if (!component_check(world, component)) return 0;
    yworld_debug_check_component_access(world, component, false);
    if (!slot) return 0;
    ECS_ARCHETYPE* archetype = world->storage.archetypes[slot->archetype];
    const ECS_COLUMN* column = ecs_column(archetype, component);
    if (!column || !column->size) return 0;
    if (yworld_atomic_load(&world->parallel_depth) == 0U && yworld_atomic_load(&world->schedule_depth) == 0U) {
        if (!ecs_chunk_prepare_write(&((YWORLD*)world)->storage, archetype, slot->row / archetype->chunk_capacity)) {
            PRINT_ERROR("yworld_get: no memory to detach shared snapshot chunk.");
            return 0;
        }
    }
    return ecs_component_at(archetype, column, slot->row);
}

// ---- Per-world deterministic PRNG ----

#define YWORLD_DEFAULT_RNG_SEED 0x59574D4141ULL

void yworld_rng_seed(YWORLD* world, u64 seed) {
    if (!world) return;
    if (yworld_atomic_load(&world->parallel_depth) != 0U || yworld_atomic_load(&world->schedule_depth) != 0U) {
        PRINT_ERROR("yworld_rng_seed can't be called while a parallel query or schedule stage runs.");
        return;
    }
    ysim_rng_seed(&world->rng, seed ? seed : YWORLD_DEFAULT_RNG_SEED, 1ULL);
}

YSIM_RNG yworld_rng_state(const YWORLD* world) {
    return world ? world->rng : (YSIM_RNG){0};
}

void yworld_rng_state_set(YWORLD* world, YSIM_RNG state) {
    if (!world) return;
    if (yworld_atomic_load(&world->parallel_depth) != 0U || yworld_atomic_load(&world->schedule_depth) != 0U) {
        PRINT_ERROR("yworld_rng_state_set can't be called while a parallel query or schedule stage runs.");
        return;
    }
    world->rng = state;
}

static b8 world_rng_check(const YWORLD* world, const char* fn_name) {
    if (!world) return false;
    if (yworld_atomic_load(&world->parallel_depth) != 0U || yworld_atomic_load(&world->schedule_depth) != 0U) {
        PRINT_ERROR("%s can't be called while a parallel query or schedule stage runs.", fn_name);
        return false;
    }
    return true;
}

u32 yworld_rand_u32(YWORLD* world) {
    return world_rng_check(world, "yworld_rand_u32") ? ysim_rng_u32(&world->rng) : 0U;
}

i32 yworld_rand_range_i32(YWORLD* world, i32 min, i32 max) {
    return world_rng_check(world, "yworld_rand_range_i32") ? ysim_rng_range_i32(&world->rng, min, max) : min;
}

f32 yworld_rand_f32(YWORLD* world) {
    return world_rng_check(world, "yworld_rand_f32") ? ysim_rng_f32(&world->rng) : 0.0f;
}

f32 yworld_rand_range_f32(YWORLD* world, f32 min, f32 max) {
    return world_rng_check(world, "yworld_rand_range_f32") ? ysim_rng_range_f32(&world->rng, min, max) : min;
}

// The default without a value.
static b8 property_write(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component, yname name, const void* value) {
    if (yworld_atomic_load(&world->parallel_depth) != 0U || yworld_atomic_load(&world->schedule_depth) != 0U) {
        PRINT_ERROR("yworld_property_set/reset can't be called while a parallel query or schedule stage runs.");
        return false;
    }
    void* place = yworld_get(world, entity, component);
    if (!place) return false;
    const COMPONENT_DESC* desc = &world->types[component].desc;
    const YPROPERTY_DESC* property = desc->properties ? ystruct_property_find(desc->properties, name) : 0;
    if (!property) {
        PRINT_ERROR("The component type '%s' has no property '%s'.", desc->name, yname_string(name));
        return false;
    }
    if (!value) value = yproperty_default(property, desc->properties);
    if (yproperty_equals(property, yproperty_get(property, place), value)) return true;
    yproperty_set(property, place, value);
    // Also in the drop of another entity, which this one has nothing to do with.
    const b8 is_despawning = world->is_despawning;
    world->is_despawning = false;
    callback_run(world, entity, component, desc->changed, place, 1);
    world->is_despawning = is_despawning;
    return true;
}

b8 yworld_property_set(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component, yname property, const void* value) {
    return value && property_write(world, entity, component, property, value);
}

b8 yworld_property_reset(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component, yname property) {
    return property_write(world, entity, component, property, 0);
}

// ---- Queries ----

static b8 query_terms(const YWORLD* world, const COMPONENT_ID* terms, COMPONENT_SET* set, COMPONENT_ID* tags, u32* tag_count) {
    for (u32 i = 0; i < YQUERY_MAX_TERMS; ++i) {
        if (terms[i] == COMPONENT_ID_INVALID) continue;
        if (!component_check(world, terms[i])) return false;
        if (is_sparse(world, terms[i])) {
            tags[(*tag_count)++] = terms[i];
        } else {
            component_set_add(set, terms[i]);
        }
    }
    return true;
}

YQUERY yquery_begin(YWORLD* world, const YQUERY_DESC* desc) {
    YQUERY query = {.world = world};
    if (!query_terms(world, desc->with, &query.with, query.tags_with, &query.tags_with_count) ||
        !query_terms(world, desc->without, &query.without, query.tags_without, &query.tags_without_count)) {
        return query;  // It finds nothing.
    }
    query.is_running = true;
    yworld_atomic_fetch_add(&world->query_depth, 1U);
    return query;
}

void yquery_end(YQUERY* query) {
    query->count = 0;
    query->entities = 0;
    if (!query->is_running) return;
    query->is_running = false;
    if (yworld_atomic_fetch_sub(&query->world->query_depth, 1U) == 1U) settle(query->world);
}

static b8 query_matches(const YQUERY* query, const ECS_ARCHETYPE* archetype) {
    u64 wrong = 0;
    for (u32 i = 0; i < sizeof(query->with.bits) / sizeof(query->with.bits[0]); ++i) {
        const u64 has = archetype->components.bits[i];
        wrong |= (query->with.bits[i] & ~has) | (query->without.bits[i] & has);
    }
    return !wrong;
}

static void query_group(YQUERY* query, const ECS_ARCHETYPE* archetype, u32 chunk, u32 row, u32 count) {
    query->archetype = archetype->index;
    query->chunk = chunk;
    query->row = row;
    query->count = count;
    query->entities = (const ENTITY_HANDLE*)archetype->chunks[chunk] + row;
}

static b8 has_unwanted_tag(const YQUERY* query, u32 index) {
    for (u32 i = 0; i < query->tags_without_count; ++i) {
        if (ecs_tag_has(&query->world->storage, query->tags_without[i], index)) return true;
    }
    return false;
}

// Goes through the chunks.
static b8 query_next_chunk(YQUERY* query) {
    const ECS_STORAGE* storage = &query->world->storage;
    while (query->archetype < storage->archetype_count) {
        const ECS_ARCHETYPE* archetype = storage->archetypes[query->archetype];
        const b8 is_first = query->chunk == 0 && query->next_index == 0;
        if (query->chunk >= archetype->chunk_count || (is_first && !query_matches(query, archetype))) {
            ++query->archetype;
            query->chunk = query->next_index = 0;
            continue;
        }
        const u32 before = query->chunk * archetype->chunk_capacity;
        const u32 count = YMIN(archetype->chunk_capacity, (archetype->entity_count - before));
        u32 first = query->next_index, end = count;
        if (query->tags_without_count) {
            const ENTITY_HANDLE* entities = (const ENTITY_HANDLE*)archetype->chunks[query->chunk];
            while (first < count && has_unwanted_tag(query, entities[first].index)) ++first;
            end = first;
            while (end < count && !has_unwanted_tag(query, entities[end].index)) ++end;
        }
        if (first >= count) {
            ++query->chunk;
            query->next_index = 0;
            continue;
        }
        query->next_index = end;
        query_group(query, archetype, query->chunk, first, end - first);
        return true;
    }
    return false;
}

// 64 entities: which of them have the right tags.
static u64 query_tag_word(const YQUERY* query, u32 word) {
    const ECS_STORAGE* storage = &query->world->storage;
    u64 bits = ~0ULL;
    for (u32 i = 0; i < query->tags_with_count; ++i) bits &= storage->tags[query->tags_with[i]].bits[word];
    for (u32 i = 0; i < query->tags_without_count; ++i) bits &= ~storage->tags[query->tags_without[i]].bits[word];
    return bits;
}

// Goes through the bits of the tags. Only entities that are alive have any.
static b8 query_next_tagged(YQUERY* query) {
    const ECS_STORAGE* storage = &query->world->storage;
    u64 index = query->next_index;
    while (index < storage->slot_count) {
        const u64 bits = query_tag_word(query, (u32)(index / 64)) & (~0ULL << (index % 64));
        if (!bits) {
            index = (index / 64 + 1) * 64;
            continue;
        }
        index = index / 64 * 64 + (u32)__builtin_ctzll(bits);
        const ECS_SLOT* slot = ecs_slot_at(storage, (u32)index);
        const ECS_ARCHETYPE* archetype = storage->archetypes[slot->archetype];
        ++index;
        if (!query_matches(query, archetype)) continue;

        // Entities that were made one after the other are usually next to each other too.
        const u32 row = slot->row % archetype->chunk_capacity;
        u32 count = 1;
        u64 word = bits;
        for (; row + count < archetype->chunk_capacity && index < storage->slot_count; ++count, ++index) {
            if (index % 64 == 0) word = query_tag_word(query, (u32)(index / 64));
            if (!((word >> (index % 64)) & 1)) break;
            const ECS_SLOT* next = ecs_slot_at(storage, (u32)index);
            if (next->archetype != slot->archetype || next->row != slot->row + count) break;
        }
        query->next_index = (u32)index;
        query_group(query, archetype, slot->row / archetype->chunk_capacity, row, count);
        return true;
    }
    return false;
}

b8 yquery_next(YQUERY* query) {
    if (query->is_running && (query->tags_with_count ? query_next_tagged(query) : query_next_chunk(query))) return true;
    yquery_end(query);
    return false;
}

const void* yquery_column_const(const YQUERY* query, COMPONENT_ID component) {
    if (!query->count || !component_check(query->world, component)) return 0;
    yworld_debug_check_component_access(query->world, component, false);
    const ECS_ARCHETYPE* archetype = query->world->storage.archetypes[query->archetype];
    const ECS_COLUMN* column = ecs_column(archetype, component);
    if (!column || !column->size) return 0;
    return archetype->chunks[query->chunk] + column->offset + (size_t)query->row * column->size;
}

void* yquery_column(const YQUERY* query, COMPONENT_ID component) {
    if (!query->count || !component_check(query->world, component)) return 0;
    yworld_debug_check_component_access(query->world, component, false);
    ECS_ARCHETYPE* archetype = query->world->storage.archetypes[query->archetype];
    const ECS_COLUMN* column = ecs_column(archetype, component);
    if (!column || !column->size) return 0;
    if (yworld_atomic_load(&query->world->parallel_depth) == 0U && yworld_atomic_load(&query->world->schedule_depth) == 0U) {
        if (!ecs_chunk_prepare_write(&query->world->storage, archetype, query->chunk)) {
            PRINT_ERROR("yquery_column: no memory to detach shared snapshot chunk.");
            return 0;
        }
    }
    return archetype->chunks[query->chunk] + column->offset + (size_t)query->row * column->size;
}

void yquery_tag_add(YQUERY* query, COMPONENT_ID tag) {
    if (!component_check(query->world, tag)) return;
    yworld_debug_check_component_access(query->world, tag, true);
    if (!is_sparse(query->world, tag)) {
        PRINT_ERROR("yquery_tag_add: '%s' isn't a sparse tag.", query->world->types[tag].desc.name);
        return;
    }
    if (is_parallel_active_on_this_thread(query->world)) {
        yworld_parallel_tag_stage_range(query->world, tls_parallel.worker_slot, query->archetype, query->chunk, query->row, query->count, tag, true);
        return;
    }
    u64* bits = query->world->storage.tags[tag].bits;
    b8 changed = false;
    for (u32 i = 0; i < query->count; ++i) {
        u64* w = &bits[query->entities[i].index / 64];
        const u64 b = 1ULL << (query->entities[i].index % 64);
        if (!(*w & b)) {
            *w |= b;
            changed = true;
        }
    }
    if (changed) ++query->world->storage.tag_versions[tag];
}

// ---- Component types ----

static b8 desc_check(const COMPONENT_DESC* desc) {
    if (!desc->name || !desc->name[0]) {
        PRINT_ERROR("A component type needs a name.");
        return false;
    }
    const char* problem = 0;
    if (desc->flags & ~(u32)COMP_FLAG_SPARSE_TAG) {
        problem = "it has unknown flags";
    } else if (!desc->size) {
        if (desc->init || desc->drop || desc->changed || desc->properties) problem = "tags have no data, so they can't have functions or properties";
    } else if (desc->flags & COMP_FLAG_SPARSE_TAG) {
        problem = "a sparse tag can't have data";
    } else if (desc->size > YWORLD_MAX_COMPONENT_SIZE) {
        problem = "it is larger than 1 MiB";
    } else if (!desc->alignment || (desc->alignment & (desc->alignment - 1)) || desc->alignment > YWORLD_MAX_COMPONENT_ALIGNMENT) {
        problem = "its alignment must be a power of two up to 64";
    } else if (desc->size % desc->alignment) {
        problem = "its size must be a multiple of its alignment";
    } else if (desc->properties && (desc->properties->size != desc->size || desc->properties->alignment != desc->alignment)) {
        problem = "its properties are those of another struct";
    }
    if (problem) PRINT_ERROR("Can't register the component type '%s': %s.", desc->name, problem);
    return !problem && (!desc->properties || ystruct_check(desc->properties));
}

static COMPONENT_ID type_find(const YWORLD* world, yname name) {
    for (COMPONENT_ID id = 1; id <= world->type_count && name != YNAME_NONE; ++id) {
        if (world->types[id].name == name) return id;
    }
    return COMPONENT_ID_INVALID;
}

static const char* text_keep(YWORLD* world, const char* text) {
    const u64 size = strlen(text) + 1;
    char* kept = ecs_allocate(&world->storage.memory, size, 1);
    if (kept) memcpy(kept, text, size);
    return kept;
}

static void text_free(YWORLD* world, const char* text) {
    if (text) ecs_free(&world->storage.memory, (void*)text, strlen(text) + 1);
}

static void type_free(YWORLD* world, COMPONENT_TYPE* type) {
    text_free(world, type->desc.name);
    text_free(world, type->desc.old_name);
    text_free(world, type->desc.description);
    ystruct_free((YSTRUCT_DESC*)type->desc.properties, &world->storage.memory.allocator, type->properties_size);
}

// Nothing in it points to what the desc points to, except the functions and user_data. False without memory.
static b8 type_make(YWORLD* world, const COMPONENT_DESC* desc, COMPONENT_TYPE* out_type) {
    *out_type = (COMPONENT_TYPE){.desc = *desc, .name = yname_hash(desc->name), .old_name = yname_hash(desc->old_name)};
    out_type->desc.name = text_keep(world, desc->name);
    out_type->desc.old_name = desc->old_name ? text_keep(world, desc->old_name) : 0;
    out_type->desc.description = desc->description ? text_keep(world, desc->description) : 0;
    out_type->desc.properties = desc->properties ? ystruct_copy(desc->properties, &world->storage.memory.allocator, MEMORY_TAG_ENTITY, &out_type->properties_size) : 0;
    if (out_type->desc.properties) ++world->storage.memory.allocation_count;
    if (out_type->desc.name && !out_type->desc.old_name == !desc->old_name && !out_type->desc.description == !desc->description && !out_type->desc.properties == !desc->properties) return true;
    type_free(world, out_type);
    return false;
}

// Makes everything in the world that has the component fit the new type. False with an error in the log, and nothing has changed.
static b8 type_change(YWORLD* world, COMPONENT_ID id, const COMPONENT_DESC* desc) {
    const COMPONENT_DESC* old = &world->types[id].desc;
    CONVERSION conversion = {old->properties, desc->properties};
    const b8 has_tables = old->properties && desc->properties;
    if (has_tables ? ystruct_is_same(old->properties, desc->properties) : old->size == desc->size && old->alignment == desc->alignment) return true;

    const b8 is_waiting = commands_have(&world->after_query, id) || commands_have(&world->after_flush, id);
    if (is_waiting || ecs_component_is_used(&world->storage, id)) {
        const char* problem = 0;
        if (!has_tables) {
            problem = "converting them needs the properties of both";
        } else if (old->drop || desc->drop) {
            problem = "it has a drop function, and what it owns can't be converted";
        } else if (is_busy(world) || world->is_applying) {
            problem = "converting them has to wait until no query runs";
        }
        if (problem) {
            PRINT_ERROR("The component type '%s' has another struct now, but entities still have the old one: %s.", desc->name, problem);
            return false;
        }
        ystruct_convert_log(old->properties, desc->properties, desc->name);
    } else if (is_busy(world) && old->size != desc->size) {
        PRINT_ERROR("The component type '%s' can't change its size while a query runs.", desc->name);
        return false;
    }

    COMMAND_BUFFER after_query = {0}, after_flush = {0};
    const b8 ok = (!is_waiting || (commands_convert(world, &world->after_query, id, &conversion, &after_query) &&
                                   commands_convert(world, &world->after_flush, id, &conversion, &after_flush))) &&
                  ecs_component_convert(&world->storage, id, desc->size, component_convert, &conversion);
    if (!ok) {
        PRINT_ERROR("No memory to convert the component type '%s'.", desc->name);
        command_blocks_free(world, &after_query);
        command_blocks_free(world, &after_flush);
        return false;
    }
    if (is_waiting) {
        command_blocks_free(world, &world->after_query);
        command_blocks_free(world, &world->after_flush);
        world->after_query = after_query;
        world->after_flush = after_flush;
    }
    return true;
}

COMPONENT_ID yworld_component_register(YWORLD* world, const COMPONENT_DESC* desc) {
    if (yworld_atomic_load(&world->parallel_depth) != 0U || yworld_atomic_load(&world->schedule_depth) != 0U) {
        PRINT_ERROR("yworld_component_register can't be called while a parallel query or schedule stage runs.");
        return COMPONENT_ID_INVALID;
    }
    if (!desc_check(desc)) return COMPONENT_ID_INVALID;
    COMPONENT_ID id = type_find(world, yname_hash(desc->name));
    if (id != COMPONENT_ID_INVALID && strcmp(world->types[id].desc.name, desc->name) != 0) {
        PRINT_ERROR("The component types '%s' and '%s' have the same number. One of them has to change its name.", world->types[id].desc.name, desc->name);
        return COMPONENT_ID_INVALID;
    }
    if (id == COMPONENT_ID_INVALID) id = type_find(world, yname_hash(desc->old_name));  // It was renamed.
    const b8 is_new = id == COMPONENT_ID_INVALID;
    if (!is_new && world->types[id].desc.flags != desc->flags) {
        PRINT_ERROR("The component type '%s' can't change its flags.", desc->name);
        return COMPONENT_ID_INVALID;
    }
    if (is_new && world->type_count == YWORLD_MAX_COMPONENTS) {
        PRINT_ERROR("Can't register the component type '%s': the world has %u already.", desc->name, YWORLD_MAX_COMPONENTS);
        return COMPONENT_ID_INVALID;
    }

    COMPONENT_TYPE type;
    if (!type_make(world, desc, &type)) return COMPONENT_ID_INVALID;
    if (is_new) {
        id = world->type_count + 1;
        if ((desc->flags & COMP_FLAG_SPARSE_TAG) && !ecs_tag_create(&world->storage, id)) {
            type_free(world, &type);
            return COMPONENT_ID_INVALID;
        }
        if (desc->flags & COMP_FLAG_SPARSE_TAG) component_set_add(&world->sparse_tags, id);
        world->storage.component_sizes[id] = desc->size;
        world->type_count = id;
    } else {
        if (!type_change(world, id, &type.desc)) {
            type_free(world, &type);
            return COMPONENT_ID_INVALID;
        }
        type_free(world, &world->types[id]);
    }
    world->types[id] = type;
    ++world->registration_count;
    return id;
}

static ENTITY_HANDLE* entity_at(const ECS_ARCHETYPE* archetype, u32 row) {
    return (ENTITY_HANDLE*)archetype->chunks[row / archetype->chunk_capacity] + row % archetype->chunk_capacity;
}

// Frees what the components own, and keeps what their properties say.
static b8 components_cut(YWORLD* world, COMPONENT_ID id) {
    const COMPONENT_DESC* desc = &world->types[id].desc;
    void* kept = yallocate_aligned(desc->size, YWORLD_MAX_COMPONENT_ALIGNMENT, MEMORY_TAG_ENTITY);
    if (!kept) return false;
    // A drop can't change the world before this is done.
    ++world->callback_depth;
    ECS_STORAGE* storage = &world->storage;
    for (u32 i = 0; i < storage->archetype_count; ++i) {
        ECS_ARCHETYPE* archetype = storage->archetypes[i];
        const ECS_COLUMN* column = ecs_column(archetype, id);
        for (u32 row = 0; column && row < archetype->entity_count; ++row) {
            if (!ecs_chunk_prepare_write(storage, archetype, row / archetype->chunk_capacity)) {
                --world->callback_depth;
                yfree(kept);
                return false;
            }
            void* place = ecs_component_at(archetype, column, row);
            ystruct_convert(desc->properties, place, desc->properties, kept);
            component_drop(world, *entity_at(archetype, row), id, place, 1);
            memcpy(place, kept, desc->size);
        }
    }
    --world->callback_depth;
    yfree(kept);
    return true;
}

b8 yworld_component_detach(YWORLD* world, COMPONENT_ID id) {
    if (!component_check(world, id)) return false;
    COMPONENT_DESC* desc = &world->types[id].desc;
    const b8 is_waiting = commands_have(&world->after_query, id) || commands_have(&world->after_flush, id);
    if (is_busy(world) || world->is_applying || is_waiting) {
        PRINT_ERROR("The component type '%s' can't be detached while a query runs, or while changes with it wait.", desc->name);
        return false;
    }
    if (desc->size && !desc->properties) {
        for (u32 i = 0; i < world->storage.archetype_count; ++i) {
            ECS_ARCHETYPE* archetype = world->storage.archetypes[i];
            if (!ecs_column(archetype, id)) continue;
            while (archetype->entity_count) {
                if (component_remove(world, *entity_at(archetype, archetype->entity_count - 1), id)) continue;
                PRINT_ERROR("No memory to detach the component type '%s'.", desc->name);
                return false;
            }
        }
    } else if (desc->drop && !components_cut(world, id)) {
        return false;
    }
    desc->init = desc->drop = desc->changed = 0;
    desc->user_data = 0;
    world->types[id].is_detached = true;
    settle(world);
    return true;
}

b8 yworld_component_is_detached(const YWORLD* world, COMPONENT_ID component) {
    return component != COMPONENT_ID_INVALID && component <= world->type_count && world->types[component].is_detached;
}

COMPONENT_ID yworld_component_find(const YWORLD* world, yname name) {
    const COMPONENT_ID found = type_find(world, name);
    if (found != COMPONENT_ID_INVALID) return found;
    for (COMPONENT_ID id = 1; id <= world->type_count && name != YNAME_NONE; ++id) {
        if (world->types[id].old_name == name) return id;
    }
    return COMPONENT_ID_INVALID;
}

const COMPONENT_DESC* yworld_component_desc(const YWORLD* world, COMPONENT_ID component) {
    return component != COMPONENT_ID_INVALID && component <= world->type_count ? &world->types[component].desc : 0;
}

u32 yworld_component_count(const YWORLD* world) {
    return world->type_count;
}

u32 yworld_registration_count(const YWORLD* world) {
    return world->registration_count;
}

// ---- Parallel state, staging & canonical merge ----

u32 yworld_parallel_depth(const YWORLD* world) {
    return world ? yworld_atomic_load(&world->parallel_depth) : 0U;
}

u32 yworld_schedule_depth(const YWORLD* world) {
    return world ? yworld_atomic_load(&world->schedule_depth) : 0U;
}

u32 yworld_current_parallel_slot(const YWORLD* world) {
    return is_parallel_active_on_this_thread(world) ? tls_parallel.worker_slot : 0U;
}

void yworld_debug_check_component_access(const YWORLD* world, COMPONENT_ID component, b8 is_write) {
#if defined(_DEBUG) || YMEMORY_DEBUG
    if (!tls_access_guard.active || tls_access_guard.world != world) return;
    if (component == COMPONENT_ID_INVALID || component > YWORLD_MAX_COMPONENTS) return;
    const YWORLD_ACCESS_GUARD* g = &tls_access_guard.guard;
    const b8 ok = is_write
        ? (g->writes && component_set_has(g->writes, component))
        : ((g->reads && component_set_has(g->reads, component)) || (g->writes && component_set_has(g->writes, component)));
    if (!ok && g->on_violation) {
        g->on_violation(world, component, is_write, g->violation_user_data);
    }
#else
    (void)world;
    (void)component;
    (void)is_write;
#endif
}

b8 yworld_component_is_valid(const YWORLD* world, COMPONENT_ID component) {
    return component_check(world, component);
}

b8 yworld_component_is_sparse(const YWORLD* world, COMPONENT_ID component) {
    return is_sparse(world, component);
}

b8 yworld_query_terms_parse(const YWORLD* world, const YQUERY_DESC* desc, COMPONENT_SET* out_with, COMPONENT_SET* out_without,
                            COMPONENT_ID* out_tags_with, u32* out_tags_with_count, COMPONENT_ID* out_tags_without, u32* out_tags_without_count) {
    *out_with = (COMPONENT_SET){0};
    *out_without = (COMPONENT_SET){0};
    *out_tags_with_count = 0;
    *out_tags_without_count = 0;
    if (!desc) return true;
    return query_terms(world, desc->with, out_with, out_tags_with, out_tags_with_count) &&
           query_terms(world, desc->without, out_without, out_tags_without, out_tags_without_count);
}

static b8 parallel_state_ensure(YWORLD* world) {
    if (world->parallel) return true;
    YWORLD_PARALLEL_STATE* state = ecs_allocate(&world->storage.memory, sizeof(*state), _Alignof(YWORLD_PARALLEL_STATE));
    if (!state) {
        PRINT_ERROR("No memory for YWORLD parallel state.");
        return false;
    }
    memset(state, 0, sizeof(*state));
    yworld_atomic_init(&state->alloc_lock, 0U);
    for (u32 i = 0; i < YWORLD_MAX_WORKERS; ++i) {
        yworld_atomic_init(&state->workers[i].in_use, 0U);
    }
    world->parallel = state;
    return true;
}

static void parallel_state_destroy(YWORLD* world) {
    YWORLD_PARALLEL_STATE* state = world->parallel;
    if (!state) return;
    for (u32 i = 0; i < YWORLD_MAX_WORKERS; ++i) {
        WORKER_BUFFER* worker = &state->workers[i];
        commands_free(world, &worker->after_query);
        commands_free(world, &worker->after_flush);
        ecs_free(&world->storage.memory, worker->tag_ops, (u64)worker->tag_ops_capacity * sizeof(WORKER_TAG_OP));
        ecs_free(&world->storage.memory, worker->spawn_map, (u64)worker->spawn_map_capacity * sizeof(ENTITY_HANDLE));
    }
    ecs_free(&world->storage.memory, state->chunk_records, (u64)state->chunk_record_capacity * sizeof(PARALLEL_CHUNK_RECORD));
    ecs_free(&world->storage.memory, state->items, (u64)state->items_capacity * sizeof(YWORLD_WORK_ITEM));
    ecs_free(&world->storage.memory, state, sizeof(*state));
    world->parallel = 0;
}

YWORLD_WORK_ITEM* yworld_parallel_items_reserve(YWORLD* world, u32 count) {
    if (!parallel_state_ensure(world)) return 0;
    YWORLD_PARALLEL_STATE* state = world->parallel;
    if (count > state->items_capacity) {
        u32 capacity = state->items_capacity ? state->items_capacity : 64U;
        while (capacity < count) capacity *= 2U;
        YWORLD_WORK_ITEM* grown = ecs_reallocate(&world->storage.memory, state->items,
                                                 (u64)state->items_capacity * sizeof(YWORLD_WORK_ITEM),
                                                 (u64)capacity * sizeof(YWORLD_WORK_ITEM), _Alignof(YWORLD_WORK_ITEM));
        if (!grown) {
            PRINT_ERROR("No memory for YWORLD parallel work items.");
            return 0;
        }
        state->items = grown;
        state->items_capacity = capacity;
    }
    return state->items;
}

b8 yworld_parallel_begin(YWORLD* world, u32 chunk_count, void** out_dispatch_token) {
    if (world->is_closing || world->is_applying || world->callback_depth || yworld_atomic_load(&world->schedule_depth)) {
        PRINT_ERROR("yworld_query_parallel was called in a component's init or drop, while flushing, or during a schedule stage.");
        return false;
    }
    if (!parallel_state_ensure(world)) return false;
    YWORLD_PARALLEL_STATE* state = world->parallel;
    if (chunk_count > state->chunk_record_capacity) {
        u32 capacity = state->chunk_record_capacity ? state->chunk_record_capacity : 64U;
        while (capacity < chunk_count) capacity *= 2U;
        PARALLEL_CHUNK_RECORD* grown = ecs_reallocate(&world->storage.memory, state->chunk_records,
                                                      (u64)state->chunk_record_capacity * sizeof(PARALLEL_CHUNK_RECORD),
                                                      (u64)capacity * sizeof(PARALLEL_CHUNK_RECORD), _Alignof(PARALLEL_CHUNK_RECORD));
        if (!grown) {
            PRINT_ERROR("No memory for YWORLD parallel chunk records.");
            return false;
        }
        state->chunk_records = grown;
        state->chunk_record_capacity = capacity;
    }
    if (chunk_count) memset(state->chunk_records, 0, (u64)chunk_count * sizeof(PARALLEL_CHUNK_RECORD));

    state->active_token.prev_launcher_token = tls_launcher_token;
    state->active_token.chunk_count = chunk_count;
    tls_launcher_token = &state->active_token;
    *out_dispatch_token = &state->active_token;

    yworld_atomic_fetch_add(&world->query_depth, 1U);
    yworld_atomic_fetch_add(&world->parallel_depth, 1U);
    return true;
}

void yworld_parallel_worker_enter(YWORLD* world, void* dispatch_token, u32 job_worker_index, u32* out_slot) {
    YWORLD_PARALLEL_STATE* state = world->parallel;
    u32 slot;
    if (job_worker_index > 0U && job_worker_index <= YWORLD_FRAME_WORKER_SLOTS) {
        slot = job_worker_index;
    } else if (dispatch_token == tls_launcher_token) {
        slot = 0U;
    } else {
        // Stealing external thread: atomically claim an auxiliary slot in [17, YWORLD_MAX_WORKERS).
        slot = YWORLD_AUX_SLOT_START;
        for (;;) {
            if (yworld_atomic_exchange(&state->workers[slot].in_use, 1U) == 0U) break;
            ++slot;
            if (slot >= YWORLD_MAX_WORKERS) {
                slot = YWORLD_AUX_SLOT_START;
#if !defined(YMEMORY_NO_THREADS) && !defined(YPLATFORM_NONE)
#if defined(__x86_64__) || defined(__i386__)
                __asm__ volatile("pause" ::: "memory");
#elif defined(__aarch64__) || defined(__arm__)
                __asm__ volatile("yield" ::: "memory");
#endif
#endif
            }
        }
    }
    WORKER_BUFFER* worker = &state->workers[slot];
    worker->touched = true;
    worker->saved_tls = tls_parallel;
    tls_parallel = (YPARALLEL_TLS){.world = world, .dispatch_token = dispatch_token, .worker_slot = slot, .chunk_index = 0U, .active = true, .is_schedule = false};
    *out_slot = slot;
}

void yworld_parallel_worker_leave(YWORLD* world, void* dispatch_token, u32 slot) {
    (void)dispatch_token;
    WORKER_BUFFER* worker = &world->parallel->workers[slot];
    tls_parallel = worker->saved_tls;
    worker->saved_tls = (YPARALLEL_TLS){0};
    if (slot >= YWORLD_AUX_SLOT_START) {
        yworld_atomic_store(&worker->in_use, 0U);
    }
}

void yworld_parallel_chunk_begin(YWORLD* world, u32 worker_slot, u32 chunk_index) {
    WORKER_BUFFER* worker = &world->parallel->workers[worker_slot];
    PARALLEL_CHUNK_RECORD* record = &world->parallel->chunk_records[chunk_index];
    record->worker_slot = worker_slot;
    record->after_query.start_block = worker->after_query.current;
    record->after_query.start_offset = worker->after_query.current ? worker->after_query.current->used : 0U;
    record->after_query.count = worker->after_query.count;
    record->after_flush.start_block = worker->after_flush.current;
    record->after_flush.start_offset = worker->after_flush.current ? worker->after_flush.current->used : 0U;
    record->after_flush.count = worker->after_flush.count;
    record->tag_ops.start = worker->tag_ops_count;
    record->tag_ops.count = 0U;
    tls_parallel.chunk_index = chunk_index;
}

static void slice_finalize(const COMMAND_BUFFER* buffer, PARALLEL_SLICE* slice) {
    const u32 added = buffer->count - slice->count;
    slice->count = added;
    if (!added) {
        slice->start_block = 0;
        slice->start_offset = 0;
        return;
    }
    if (!slice->start_block) {
        slice->start_block = buffer->first;
        slice->start_offset = 0U;
    }
}

void yworld_parallel_chunk_end(YWORLD* world, u32 worker_slot, u32 chunk_index) {
    WORKER_BUFFER* worker = &world->parallel->workers[worker_slot];
    PARALLEL_CHUNK_RECORD* record = &world->parallel->chunk_records[chunk_index];
    slice_finalize(&worker->after_query, &record->after_query);
    slice_finalize(&worker->after_flush, &record->after_flush);
    record->tag_ops.count = worker->tag_ops_count - record->tag_ops.start;
}

static b8 worker_tag_op_push(YWORLD* world, u32 worker_slot, WORKER_TAG_OP op) {
    const b8 is_sched = tls_parallel.active && tls_parallel.world == world && tls_parallel.is_schedule;
    WORKER_BUFFER* worker = is_sched ? &world->schedule->slots[worker_slot] : &world->parallel->workers[worker_slot];
    YWORLD_ATOMIC_U32* lock = is_sched ? &world->schedule->alloc_lock : &world->parallel->alloc_lock;
    if (worker->tag_ops_count == worker->tag_ops_capacity) {
        const u32 new_cap = worker->tag_ops_capacity ? worker->tag_ops_capacity * 2U : YWORLD_FIRST_TAG_OP_CAPACITY;
        yworld_spin_lock(lock);
        WORKER_TAG_OP* grown = ecs_reallocate(&world->storage.memory, worker->tag_ops,
                                              (u64)worker->tag_ops_capacity * sizeof(WORKER_TAG_OP),
                                              (u64)new_cap * sizeof(WORKER_TAG_OP), _Alignof(WORKER_TAG_OP));
        yworld_spin_unlock(lock);
        if (!grown) {
            PRINT_ERROR("No memory to stage a sparse tag change during a parallel query.");
            return false;
        }
        worker->tag_ops = grown;
        worker->tag_ops_capacity = new_cap;
    }
    worker->tag_ops[worker->tag_ops_count++] = op;
    return true;
}

void yworld_parallel_tag_stage_entity(YWORLD* world, u32 worker_slot, u32 entity_index, COMPONENT_ID tag, b8 is_set) {
    worker_tag_op_push(world, worker_slot, (WORKER_TAG_OP){.a = entity_index, .tag = (u16)tag, .is_set = (u8)(is_set != 0), .is_range = 0U});
}

void yworld_parallel_tag_stage_range(YWORLD* world, u32 worker_slot, u32 archetype_index, u32 chunk_in_archetype, u32 row_offset, u32 count, COMPONENT_ID tag, b8 is_set) {
    if (!count) return;
    worker_tag_op_push(world, worker_slot, (WORKER_TAG_OP){
        .a = archetype_index,
        .b = chunk_in_archetype,
        .c = (row_offset << 16) | (count & 0xFFFFU),
        .tag = (u16)tag,
        .is_set = (u8)(is_set != 0),
        .is_range = 1U,
    });
}

static COMMAND* slice_peek(COMMAND_CURSOR* cursor) {
    if (!cursor->block) return 0;
    while (cursor->offset == cursor->block->used) {
        cursor->block = cursor->block->next;
        cursor->offset = 0;
        if (!cursor->block) return 0;
    }
    return (COMMAND*)(block_data(cursor->block) + cursor->offset);
}

static ENTITY_HANDLE placeholder_resolve_in(const WORKER_BUFFER* slots, u32 slot_count, ENTITY_HANDLE entity) {
    if (!ecs_is_placeholder(entity)) return entity;
    const u32 slot = placeholder_slot(entity);
    if (slot >= slot_count) return ENTITY_HANDLE_INVALID;
    const u32 seq = placeholder_seq(entity);
    const WORKER_BUFFER* worker = &slots[slot];
    return seq < worker->spawn_seq ? worker->spawn_map[seq] : ENTITY_HANDLE_INVALID;
}

static b8 merge_command_slice(YWORLD* world, WORKER_BUFFER* slots, u32 slot_count, WORKER_BUFFER* worker,
                              COMMAND_BLOCK* start_block, u32 start_offset, u32 count, b8 is_flush) {
    COMMAND_BUFFER* dest = is_flush ? &world->after_flush : &world->after_query;
    const ECS_SLOT_STATE slot_state = is_flush ? ECS_SLOT_WAITS_FOR_FLUSH : ECS_SLOT_WAITS_FOR_QUERY;
    COMMAND_CURSOR cursor = {.block = start_block, .offset = start_offset};
    b8 ok = true;

    for (u32 k = 0; k < count; ++k) {
        COMMAND* cmd = slice_peek(&cursor);
        if (!cmd) break;
        cursor.offset += cmd->size;

        ENTITY_HANDLE entity = cmd->entity;
        if (cmd->type == COMMAND_SPAWN) {
            const u32 seq = placeholder_seq(entity);
            ENTITY_HANDLE real = ecs_slot_take(&world->storage, slot_state);
            if (seq < worker->spawn_map_capacity) worker->spawn_map[seq] = real;
            if (!entity_handle_is_valid(real)) {
                ok = false;
                continue;
            }
            entity = real;
        } else if (cmd->type != COMMAND_CALL) {
            entity = placeholder_resolve_in(slots, slot_count, entity);
            if (!entity_handle_is_valid(entity)) {
                if (cmd->value_offset) component_drop(world, ENTITY_HANDLE_INVALID, cmd->component, command_value(cmd), 1);
                ++world->skipped_command_count;
                continue;
            }
        }

        if (cmd->type == COMMAND_CALL) {
            YWORLD_CALL resolved = *(const YWORLD_CALL*)command_value(cmd);
            for (u32 i = 0; i < YWORLD_CALL_ENTITIES; ++i) {
                if (ecs_is_placeholder(resolved.entities[i])) {
                    resolved.entities[i] = placeholder_resolve_in(slots, slot_count, resolved.entities[i]);
                }
            }
            if (!command_push_ex(world, dest, COMMAND_CALL, resolved.entities[0], COMPONENT_ID_INVALID, &resolved, false)) {
                ok = false;
            }
        } else {
            void* val = command_value(cmd);
            if (!command_push_ex(world, dest, cmd->type, entity, cmd->component, val, false)) {
                if (val) component_drop(world, ENTITY_HANDLE_INVALID, cmd->component, val, 1);
                if (cmd->type == COMMAND_SPAWN) {
                    const u32 seq = placeholder_seq(cmd->entity);
                    if (seq < worker->spawn_map_capacity) worker->spawn_map[seq] = ENTITY_HANDLE_INVALID;
                    ecs_slot_free(&world->storage, entity.index);
                }
                ok = false;
            }
        }
    }
    return ok;
}

static b8 parallel_merge_buffer(YWORLD* world, u32 chunk_count, b8 is_flush) {
    YWORLD_PARALLEL_STATE* state = world->parallel;
    b8 ok = true;
    for (u32 c = 0; c < chunk_count; ++c) {
        const PARALLEL_CHUNK_RECORD* record = &state->chunk_records[c];
        const PARALLEL_SLICE* slice = is_flush ? &record->after_flush : &record->after_query;
        if (!slice->count) continue;
        WORKER_BUFFER* worker = &state->workers[record->worker_slot];
        if (!merge_command_slice(world, state->workers, YWORLD_MAX_WORKERS, worker,
                                 slice->start_block, slice->start_offset, slice->count, is_flush)) {
            ok = false;
        }
    }
    return ok;
}

static void apply_tag_op(YWORLD* world, const WORKER_TAG_OP* op) {
    if (!op->is_range) {
        ecs_tag_set(&world->storage, op->tag, op->a, op->is_set);
        return;
    }
    const ECS_ARCHETYPE* archetype = world->storage.archetypes[op->a];
    const ENTITY_HANDLE* entities = (const ENTITY_HANDLE*)archetype->chunks[op->b] + (op->c >> 16);
    const u32 count = op->c & 0xFFFFU;
    u64* bits = world->storage.tags[op->tag].bits;
    b8 changed = false;
    if (op->is_set) {
        for (u32 i = 0; i < count; ++i) {
            u64* w = &bits[entities[i].index / 64];
            const u64 b = 1ULL << (entities[i].index % 64);
            if (!(*w & b)) { *w |= b; changed = true; }
        }
    } else {
        for (u32 i = 0; i < count; ++i) {
            u64* w = &bits[entities[i].index / 64];
            const u64 b = 1ULL << (entities[i].index % 64);
            if (*w & b) { *w &= ~b; changed = true; }
        }
    }
    if (changed) ++world->storage.tag_versions[op->tag];
}

static b8 ensure_spawn_maps(YWORLD* world, WORKER_BUFFER* slots, u32 slot_count) {
    b8 ok = true;
    for (u32 w = 0; w < slot_count; ++w) {
        WORKER_BUFFER* worker = &slots[w];
        if (!worker->touched || !worker->spawn_seq) continue;
        if (worker->spawn_seq > worker->spawn_map_capacity) {
            u32 cap = worker->spawn_map_capacity ? worker->spawn_map_capacity : YWORLD_FIRST_SPAWN_MAP_CAPACITY;
            while (cap < worker->spawn_seq) cap *= 2U;
            ENTITY_HANDLE* grown = ecs_reallocate(&world->storage.memory, worker->spawn_map,
                                                  (u64)worker->spawn_map_capacity * sizeof(ENTITY_HANDLE),
                                                  (u64)cap * sizeof(ENTITY_HANDLE), _Alignof(ENTITY_HANDLE));
            if (!grown) {
                PRINT_ERROR("No memory for YWORLD parallel placeholder spawn map.");
                ok = false;
                continue;
            }
            worker->spawn_map = grown;
            worker->spawn_map_capacity = cap;
        }
        memset(worker->spawn_map, 0, (u64)worker->spawn_seq * sizeof(ENTITY_HANDLE));
    }
    return ok;
}

static void reset_touched_slots(YWORLD* world, WORKER_BUFFER* slots, u32 slot_count) {
    (void)world;
    for (u32 w = 0; w < slot_count; ++w) {
        WORKER_BUFFER* worker = &slots[w];
        if (!worker->touched) continue;
        commands_reset(&worker->after_query);
        commands_reset(&worker->after_flush);
        worker->tag_ops_count = 0U;
        worker->spawn_seq = 0U;
        worker->touched = false;
    }
}

b8 yworld_parallel_end(YWORLD* world, void* dispatch_token, u32 chunk_count) {
    YWORLD_PARALLEL_STATE* state = world->parallel;
    YWORLD_DISPATCH_TOKEN* token = dispatch_token;
    tls_launcher_token = token->prev_launcher_token;
    b8 ok = true;

    // Pass 1: apply staged sparse-tag ops in canonical chunk order.
    for (u32 c = 0; c < chunk_count; ++c) {
        const PARALLEL_CHUNK_RECORD* record = &state->chunk_records[c];
        if (!record->tag_ops.count) continue;
        const WORKER_BUFFER* worker = &state->workers[record->worker_slot];
        for (u32 k = 0; k < record->tag_ops.count; ++k) {
            apply_tag_op(world, &worker->tag_ops[record->tag_ops.start + k]);
        }
    }

    // Ensure spawn_map capacity for every touched worker before resolving placeholders.
    if (!ensure_spawn_maps(world, state->workers, YWORLD_MAX_WORKERS)) ok = false;

    // Pass 2 & Pass 3: merge after_query then after_flush in canonical chunk order.
    if (!parallel_merge_buffer(world, chunk_count, false)) ok = false;
    if (!parallel_merge_buffer(world, chunk_count, true)) ok = false;

    // Reset worker buffers while retaining allocated blocks for zero steady-state allocations.
    reset_touched_slots(world, state->workers, YWORLD_MAX_WORKERS);

    yworld_atomic_fetch_sub(&world->parallel_depth, 1U);
    if (yworld_atomic_fetch_sub(&world->query_depth, 1U) == 1U) settle(world);
    return ok;
}

// ---- Schedule stage state, staging & canonical merge ----

static void schedule_state_destroy(YWORLD* world) {
    YWORLD_SCHEDULE_STATE* state = world->schedule;
    if (!state) return;
    for (u32 i = 0; i < state->slot_capacity; ++i) {
        WORKER_BUFFER* slot = &state->slots[i];
        commands_free(world, &slot->after_query);
        commands_free(world, &slot->after_flush);
        ecs_free(&world->storage.memory, slot->tag_ops, (u64)slot->tag_ops_capacity * sizeof(WORKER_TAG_OP));
        ecs_free(&world->storage.memory, slot->spawn_map, (u64)slot->spawn_map_capacity * sizeof(ENTITY_HANDLE));
    }
    ecs_free(&world->storage.memory, state->slots, (u64)state->slot_capacity * sizeof(WORKER_BUFFER));
    ecs_free(&world->storage.memory, state, sizeof(*state));
    world->schedule = 0;
}

b8 yworld_schedule_begin(YWORLD* world, u32 system_count) {
    return yworld_schedule_begin_writes(world, system_count, 0);
}

b8 yworld_schedule_begin_writes(YWORLD* world, u32 system_count, const COMPONENT_SET* stage_writes) {
    if (!world) return false;
    if (world->is_closing || world->is_applying || world->callback_depth ||
        yworld_atomic_load(&world->parallel_depth) != 0U ||
        yworld_atomic_load(&world->schedule_depth) != 0U) {
        PRINT_ERROR("yworld_schedule_begin: world is busy or closing.");
        return false;
    }
    // Pre-detach shared snapshot chunks and mark dirty on the launcher thread before dispatching workers (TSan-clean).
    if (!ecs_storage_detach_shared_chunks(&world->storage, stage_writes)) {
        PRINT_ERROR("yworld_schedule_begin: no memory to detach shared snapshot chunks.");
        return false;
    }
    if (!world->schedule) {
        YWORLD_SCHEDULE_STATE* state = ecs_allocate(&world->storage.memory, sizeof(*state), _Alignof(YWORLD_SCHEDULE_STATE));
        if (!state) {
            PRINT_ERROR("No memory for YWORLD schedule state.");
            return false;
        }
        memset(state, 0, sizeof(*state));
        yworld_atomic_init(&state->alloc_lock, 0U);
        world->schedule = state;
    }
    YWORLD_SCHEDULE_STATE* state = world->schedule;
    if (system_count > state->slot_capacity) {
        u32 cap = state->slot_capacity ? state->slot_capacity : 16U;
        while (cap < system_count) cap *= 2U;
        WORKER_BUFFER* grown = ecs_reallocate(&world->storage.memory, state->slots,
                                              (u64)state->slot_capacity * sizeof(WORKER_BUFFER),
                                              (u64)cap * sizeof(WORKER_BUFFER), _Alignof(WORKER_BUFFER));
        if (!grown) {
            PRINT_ERROR("No memory for YWORLD schedule system slots.");
            return false;
        }
        memset(grown + state->slot_capacity, 0, (u64)(cap - state->slot_capacity) * sizeof(WORKER_BUFFER));
        for (u32 i = state->slot_capacity; i < cap; ++i) {
            yworld_atomic_init(&grown[i].in_use, 0U);
        }
        state->slots = grown;
        state->slot_capacity = cap;
    }
    yworld_atomic_fetch_add(&world->query_depth, 1U);
    yworld_atomic_fetch_add(&world->schedule_depth, 1U);
    return true;
}

void yworld_schedule_system_enter(YWORLD* world, u32 system_slot, b8 staging_active, const YWORLD_ACCESS_GUARD* debug_guard, YWORLD_SCHEDULE_SYSTEM_TOKEN* out_token) {
    out_token->prev_tls_world = tls_parallel.world;
    out_token->prev_tls_dispatch_token = tls_parallel.dispatch_token;
    out_token->prev_tls_slot = tls_parallel.worker_slot;
    out_token->prev_tls_chunk_index = tls_parallel.chunk_index;
    out_token->prev_tls_active = tls_parallel.active;
    out_token->prev_tls_is_schedule = tls_parallel.is_schedule;

    if (staging_active && world && world->schedule && system_slot < world->schedule->slot_capacity) {
        world->schedule->slots[system_slot].touched = true;
        tls_parallel = (YPARALLEL_TLS){
            .world = world,
            .dispatch_token = 0,
            .worker_slot = system_slot,
            .chunk_index = system_slot,
            .active = true,
            .is_schedule = true,
        };
    } else {
        tls_parallel = (YPARALLEL_TLS){0};
    }

#if defined(_DEBUG) || YMEMORY_DEBUG
    out_token->prev_guard = tls_access_guard.guard;
    out_token->prev_guard_world = tls_access_guard.world;
    out_token->prev_guard_active = tls_access_guard.active;
    if (debug_guard && world) {
        tls_access_guard.world = world;
        tls_access_guard.guard = *debug_guard;
        tls_access_guard.active = true;
    } else {
        tls_access_guard.world = 0;
        tls_access_guard.guard = (YWORLD_ACCESS_GUARD){0};
        tls_access_guard.active = false;
    }
#else
    (void)debug_guard;
    out_token->prev_guard = (YWORLD_ACCESS_GUARD){0};
    out_token->prev_guard_world = 0;
    out_token->prev_guard_active = false;
#endif
}

void yworld_schedule_system_leave(YWORLD* world, const YWORLD_SCHEDULE_SYSTEM_TOKEN* token) {
    (void)world;
    tls_parallel = (YPARALLEL_TLS){
        .world = token->prev_tls_world,
        .dispatch_token = token->prev_tls_dispatch_token,
        .worker_slot = token->prev_tls_slot,
        .chunk_index = token->prev_tls_chunk_index,
        .active = token->prev_tls_active,
        .is_schedule = token->prev_tls_is_schedule,
    };
#if defined(_DEBUG) || YMEMORY_DEBUG
    tls_access_guard.world = token->prev_guard_world;
    tls_access_guard.guard = token->prev_guard;
    tls_access_guard.active = token->prev_guard_active;
#endif
}

b8 yworld_schedule_end(YWORLD* world, u32 system_count) {
    if (!world || !world->schedule) return false;
    YWORLD_SCHEDULE_STATE* state = world->schedule;
    const u32 count = YMIN(system_count, state->slot_capacity);
    b8 ok = true;

    // Pass 1: apply staged sparse-tag ops in canonical topo_rank order.
    for (u32 s = 0; s < count; ++s) {
        const WORKER_BUFFER* slot = &state->slots[s];
        if (!slot->touched || !slot->tag_ops_count) continue;
        for (u32 k = 0; k < slot->tag_ops_count; ++k) {
            apply_tag_op(world, &slot->tag_ops[k]);
        }
    }

    // Ensure spawn_map capacity for every touched system slot before resolving placeholders.
    if (!ensure_spawn_maps(world, state->slots, count)) ok = false;

    // Pass 2: merge after_query in canonical topo_rank order.
    for (u32 s = 0; s < count; ++s) {
        WORKER_BUFFER* slot = &state->slots[s];
        if (!slot->touched || !slot->after_query.count) continue;
        if (!merge_command_slice(world, state->slots, count, slot,
                                 slot->after_query.first, 0U, slot->after_query.count, false)) {
            ok = false;
        }
    }

    // Pass 3: merge after_flush in canonical topo_rank order.
    for (u32 s = 0; s < count; ++s) {
        WORKER_BUFFER* slot = &state->slots[s];
        if (!slot->touched || !slot->after_flush.count) continue;
        if (!merge_command_slice(world, state->slots, count, slot,
                                 slot->after_flush.first, 0U, slot->after_flush.count, true)) {
            ok = false;
        }
    }

    // Reset touched slots while retaining allocated blocks for zero steady-state allocations.
    reset_touched_slots(world, state->slots, count);

    yworld_atomic_fetch_sub(&world->schedule_depth, 1U);
    if (yworld_atomic_fetch_sub(&world->query_depth, 1U) == 1U) settle(world);
    return ok;
}

// ---- The world ----

YWORLD* yworld_create(const YWORLD_CONFIG* config) {
    const u32 chunk_size = config && config->chunk_size ? config->chunk_size : (u32)DEFAULT_CHUNK_SIZE;
    if (chunk_size % ECS_CHUNK_ALIGNMENT || chunk_size > MAX_CHUNK_SIZE) {
        PRINT_ERROR("yworld_create: chunk_size is %u, but has to be a multiple of %u and at most 256 KiB.", chunk_size, ECS_CHUNK_ALIGNMENT);
        return 0;
    }
    ECS_MEMORY memory = {.allocator = config ? config->allocator : (ALLOCATOR){0}};
    YWORLD* world = ecs_allocate(&memory, sizeof(*world), _Alignof(YWORLD));
    if (!world) return 0;
    world->storage.memory = memory;
    world->storage.chunk_size = chunk_size;
    if (!ecs_storage_create(&world->storage)) {
        ecs_free(&memory, world, sizeof(*world));
        return 0;
    }
    yworld_atomic_init(&world->query_depth, 0U);
    yworld_atomic_init(&world->parallel_depth, 0U);
    yworld_atomic_init(&world->schedule_depth, 0U);
    ysim_rng_seed(&world->rng, (config && config->rng_seed) ? config->rng_seed : YWORLD_DEFAULT_RNG_SEED, 1ULL);
    return world;
}

void yworld_destroy(YWORLD* world) {
    if (!world) return;
    if (world->callback_depth || world->is_applying || yworld_atomic_load(&world->parallel_depth) || yworld_atomic_load(&world->schedule_depth)) {
        PRINT_ERROR("yworld_destroy was called in a component's init or drop, or while a parallel query or schedule stage runs. The world stays.");
        return;
    }
    if (yworld_atomic_load(&world->query_depth)) PRINT_ERROR("yworld_destroy: a query of the world wasn't ended.");
    world->is_closing = true;
    // A drop can still look at the world, but not change it.
    ++world->callback_depth;
    ECS_STORAGE* storage = &world->storage;
    for (u32 i = 0; i < storage->archetype_count; ++i) {
        const ECS_ARCHETYPE* archetype = storage->archetypes[i];
        for (u32 k = 0; k < archetype->column_count; ++k) {
            const ECS_COLUMN* column = &archetype->columns[k];
            if (!column->size || !world->types[column->component].desc.drop) continue;
            for (u32 row = 0; row < archetype->entity_count; row += archetype->chunk_capacity) {
                const u32 count = YMIN(archetype->chunk_capacity, (archetype->entity_count - row));
                component_drop(world, ENTITY_HANDLE_INVALID, column->component, ecs_component_at(archetype, column, row), count);
            }
        }
    }
    parallel_state_destroy(world);
    schedule_state_destroy(world);
    commands_free(world, &world->after_query);
    commands_free(world, &world->after_flush);
    for (COMPONENT_ID id = 1; id <= world->type_count; ++id) {
        type_free(world, &world->types[id]);
    }
    ecs_storage_destroy(storage);
    ECS_MEMORY memory = storage->memory;
    ecs_free(&memory, world, sizeof(*world));
}

void yworld_trim(YWORLD* world) {
    if (world->callback_depth || yworld_atomic_load(&world->parallel_depth) || yworld_atomic_load(&world->schedule_depth)) return;  // The change that is going on may need a chunk.
    ecs_storage_trim(&world->storage);
}

void yworld_stats(const YWORLD* world, YWORLD_STATS* out_stats) {
    const ECS_STORAGE* storage = &world->storage;
    *out_stats = (YWORLD_STATS){
        .entity_count = storage->alive_count,
        .archetype_count = storage->archetype_count,
        .archetype_moves = storage->archetype_moves,
        .allocation_count = storage->memory.allocation_count,
        .skipped_command_count = world->skipped_command_count,
    };
    for (const ECS_CHUNK_HEADER* chunk = storage->free_chunks; chunk; chunk = chunk->next_free) ++out_stats->free_chunk_count;
    for (u32 i = 0; i < storage->archetype_count; ++i) {
        out_stats->chunk_count += storage->archetypes[i]->chunk_count;
        for (const ECS_CHUNK_HEADER* chunk = storage->archetypes[i]->free_large_chunks; chunk; chunk = chunk->next_free) ++out_stats->free_chunk_count;
    }
}
