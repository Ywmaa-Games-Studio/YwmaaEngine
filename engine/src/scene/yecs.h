#pragma once
// How a YWORLD stores its entities, components and tags. Only for the files in this folder and their tests: programs
// use yworld.h. Nothing here calls init or drop, or knows about queries and waiting changes.

#include "yworld.h"

#define ECS_CHUNK_ALIGNMENT YWORLD_MAX_COMPONENT_ALIGNMENT
#define ECS_NO_COLUMN 0xFF
#define ECS_NONE 0xFFFFFFFFU
#define ECS_MAX_ARCHETYPES 0xFFFFU

#define ECS_PAGE_SHIFT 10
#define ECS_PAGE_ENTITIES (1U << ECS_PAGE_SHIFT)
#define ECS_PAGE_WORDS (ECS_PAGE_ENTITIES / 64)
// High bit reserved for deferred placeholder handles emitted inside parallel queries.
#define ECS_PLACEHOLDER_BIT 0x80000000U

static inline b8 ecs_is_placeholder(ENTITY_HANDLE entity) {
    return entity.generation != 0 && (entity.index & ECS_PLACEHOLDER_BIT) != 0;
}

static inline b8 component_set_has(const COMPONENT_SET* set, COMPONENT_ID component) {
    return (set->bits[component / 64] >> (component % 64)) & 1;
}

static inline void component_set_add(COMPONENT_SET* set, COMPONENT_ID component) {
    set->bits[component / 64] |= 1ULL << (component % 64);
}

static inline void component_set_remove(COMPONENT_SET* set, COMPONENT_ID component) {
    set->bits[component / 64] &= ~(1ULL << (component % 64));
}

// The memory of a world, counted.
typedef struct ECS_MEMORY {
    ALLOCATOR allocator;
    u64 allocation_count;
} ECS_MEMORY;

void* ecs_allocate(ECS_MEMORY* memory, u64 size, u64 alignment);
void* ecs_reallocate(ECS_MEMORY* memory, void* block, u64 old_size, u64 new_size, u64 alignment);
void ecs_free(ECS_MEMORY* memory, void* block, u64 size);

typedef struct ECS_COLUMN {
    COMPONENT_ID component;
    u32 size;    // 0: a tag, which has no array.
    u32 offset;  // From the start of a chunk.
} ECS_COLUMN;

// Header placed immediately before every ECS chunk payload (64-byte aligned so columns stay cache-line aligned).
typedef struct ECS_CHUNK_HEADER {
    _Alignas(ECS_CHUNK_ALIGNMENT)
    u32 refcount;        // 1 = live archetype only; >1 = shared with snapshot(s); 0 = in free list.
    u32 chunk_size;      // Payload bytes (excluding this header).
    u64 version;         // Monotonic write counter.
    u64 debug_hash;      // Debug-only: FNV-1a hash of payload at snapshot capture time.
    u32 dirty_flag;      // Set to 1 on any write.
    u32 _reserved;
    struct ECS_CHUNK_HEADER* next_free;
} ECS_CHUNK_HEADER;

STATIC_ASSERT(sizeof(ECS_CHUNK_HEADER) == ECS_CHUNK_ALIGNMENT, "ECS_CHUNK_HEADER must be 64 bytes");

static inline ECS_CHUNK_HEADER* ecs_chunk_header(u8* chunk_data) {
    return ((ECS_CHUNK_HEADER*)chunk_data) - 1;
}
static inline const ECS_CHUNK_HEADER* ecs_chunk_header_const(const u8* chunk_data) {
    return ((const ECS_CHUNK_HEADER*)chunk_data) - 1;
}

// All entities with the same components. Only the last chunk isn't full. A chunk starts with its ENTITY_HANDLEs.
typedef struct ECS_ARCHETYPE {
    COMPONENT_SET components;
    u32 index;
    u32 entity_count;
    u32 chunk_capacity;  // Entities per chunk.
    u32 chunk_size;      // Bytes. More than the world's if not even one entity fits into that.
    u32 chunk_count;
    u32 chunk_list_capacity;
    u8** chunks;
    ECS_CHUNK_HEADER* free_large_chunks;  // Ones of the world's size are shared by all archetypes.
    u32 column_count;
    ECS_COLUMN* columns;  // Ordered by component.
    u8 column_of[YWORLD_MAX_COMPONENTS + 1];  // By component, ECS_NO_COLUMN without it.
    // The archetype with this component more, or less if this one has it. 0: not looked up yet, else its index + 1.
    u32 edges[YWORLD_MAX_COMPONENTS + 1];
} ECS_ARCHETYPE;

typedef enum ECS_SLOT_STATE {
    ECS_SLOT_FREE,
    ECS_SLOT_ALIVE,
    ECS_SLOT_WAITS_FOR_QUERY,  // Its spawn is in the changes that are applied when the queries end.
    ECS_SLOT_WAITS_FOR_FLUSH,  // Its spawn is in the changes of yworld_cmd_*.
} ECS_SLOT_STATE;

typedef struct ECS_SLOT {
    u32 generation;
    u16 state;
    u16 archetype;
    u32 row;  // Of all in the archetype. In a free slot: the next free one, or ECS_NONE.
} ECS_SLOT;

typedef struct ECS_TAG {
    u64* bits;  // By entity index. 0 for components that aren't sparse tags.
    u32 page_capacity;
} ECS_TAG;

typedef struct ECS_STORAGE {
    ECS_MEMORY memory;
    u32 chunk_size;

    // Pages, so that a new one doesn't copy the others.
    ECS_SLOT** pages;
    u32 page_count;
    u32 page_capacity;
    u32 slot_count;  // Used at least once.
    u32 first_free;
    u32 alive_count;
    ECS_TAG tags[YWORLD_MAX_COMPONENTS + 1];
    COMPONENT_ID tag_ids[YWORLD_MAX_COMPONENTS];
    u32 tag_count;

    // The first one is without components.
    ECS_ARCHETYPE** archetypes;
    u32 archetype_count;
    u32 archetype_capacity;
    u16* archetype_table;  // Hash table of index + 1, 0 is empty. A power of two.
    u32 archetype_table_capacity;
    u32 component_sizes[YWORLD_MAX_COMPONENTS + 1];

    ECS_CHUNK_HEADER* free_chunks;
    u64 archetype_moves;
    u64 slot_version;
    u64 chunk_version_seq;
    u64 tag_versions[YWORLD_MAX_COMPONENTS + 1];
} ECS_STORAGE;

b8 ecs_storage_create(ECS_STORAGE* storage);  // With memory and chunk_size set.
void ecs_storage_destroy(ECS_STORAGE* storage);
void ecs_storage_trim(ECS_STORAGE* storage);
b8 ecs_storage_ensure_pages(ECS_STORAGE* storage, u32 page_count);

// Copy-on-write chunk lifecycle.
u8* ecs_chunk_alloc(ECS_STORAGE* storage, ECS_ARCHETYPE* archetype);
void ecs_chunk_retain(u8* chunk_data);
void ecs_chunk_release(ECS_STORAGE* storage, ECS_ARCHETYPE* archetype, u8* chunk_data);
void ecs_chunk_release_with_allocator(ALLOCATOR* allocator, u8* chunk_data);
b8 ecs_chunk_prepare_write(ECS_STORAGE* storage, ECS_ARCHETYPE* archetype, u32 chunk_index);
b8 ecs_chunk_prewarm(ECS_STORAGE* storage, u32 count);
b8 ecs_storage_detach_shared_chunks(ECS_STORAGE* storage, const COMPONENT_SET* written_components);

// Reserves an entity that has no row yet. ENTITY_HANDLE_INVALID without memory.
ENTITY_HANDLE ecs_slot_take(ECS_STORAGE* storage, ECS_SLOT_STATE state);
// Makes the entity's handle invalid, and clears its tags.
void ecs_slot_free(ECS_STORAGE* storage, u32 index);
// 0 if the handle is of an entity that is gone. Its state can be any but ECS_SLOT_FREE.
static inline ECS_SLOT* ecs_slot(const ECS_STORAGE* storage, ENTITY_HANDLE entity) {
    if (!entity.generation || entity.index >= storage->slot_count) return 0;
    ECS_SLOT* slot = &storage->pages[entity.index >> ECS_PAGE_SHIFT][entity.index & (ECS_PAGE_ENTITIES - 1)];
    return slot->generation == entity.generation && slot->state != ECS_SLOT_FREE ? slot : 0;
}
static inline ECS_SLOT* ecs_slot_at(const ECS_STORAGE* storage, u32 index) {
    return &storage->pages[index >> ECS_PAGE_SHIFT][index & (ECS_PAGE_ENTITIES - 1)];
}

b8 ecs_tag_create(ECS_STORAGE* storage, COMPONENT_ID tag);
static inline b8 ecs_tag_has(const ECS_STORAGE* storage, COMPONENT_ID tag, u32 index) {
    return (storage->tags[tag].bits[index / 64] >> (index % 64)) & 1;
}
static inline void ecs_tag_set(ECS_STORAGE* storage, COMPONENT_ID tag, u32 index, b8 is_set) {
    u64* word = &storage->tags[tag].bits[index / 64];
    const u64 bit = 1ULL << (index % 64);
    const u64 next = is_set ? *word | bit : *word & ~bit;
    if (next != *word) {
        *word = next;
        ++storage->tag_versions[tag];
    }
}

// The archetype with exactly these components, made if it is new. 0 without memory.
ECS_ARCHETYPE* ecs_archetype_get(ECS_STORAGE* storage, const COMPONENT_SET* components);
// The one with this component more, or less if it has it.
ECS_ARCHETYPE* ecs_archetype_toggle(ECS_STORAGE* storage, ECS_ARCHETYPE* archetype, COMPONENT_ID component);
typedef void (*PFN_ECS_CONVERT)(void* context, const void* old_component, void* new_component);
// Gives a component another size, and all entities that have it a new one made from the old. They keep their rows, and
// `convert` can be 0 if there are none. Not while a query runs. False without memory, and nothing has changed.
b8 ecs_component_convert(ECS_STORAGE* storage, COMPONENT_ID component, u32 size, PFN_ECS_CONVERT convert, void* context);
b8 ecs_component_is_used(const ECS_STORAGE* storage, COMPONENT_ID component);

// Gives a new entity its row. What is in the row's components is undefined. False without memory.
b8 ecs_row_add(ECS_STORAGE* storage, ECS_ARCHETYPE* archetype, ENTITY_HANDLE entity);
// Makes sure that the next ecs_row_add or ecs_row_move to this archetype has memory.
b8 ecs_row_reserve(ECS_STORAGE* storage, ECS_ARCHETYPE* archetype);
// Moves an entity with the components both have. New ones are undefined. False without memory, and nothing has changed.
b8 ecs_row_move(ECS_STORAGE* storage, ECS_ARCHETYPE* target, ENTITY_HANDLE entity);
// The entity keeps its slot.
void ecs_row_remove(ECS_STORAGE* storage, ENTITY_HANDLE entity);

static inline void* ecs_component_at(const ECS_ARCHETYPE* archetype, const ECS_COLUMN* column, u32 row) {
    return archetype->chunks[row / archetype->chunk_capacity] + column->offset + (size_t)(row % archetype->chunk_capacity) * column->size;
}
static inline const ECS_COLUMN* ecs_column(const ECS_ARCHETYPE* archetype, COMPONENT_ID component) {
    const u8 column = archetype->column_of[component];
    return column == ECS_NO_COLUMN ? 0 : &archetype->columns[column];
}
