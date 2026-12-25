#include "yecs.h"

#include "core/logger.h"

#include <string.h>

#define FIRST_PAGE_CAPACITY 4
#define FIRST_ARCHETYPE_CAPACITY 16
#define FIRST_TABLE_CAPACITY 32  // A power of two, as all later ones.
#define FIRST_CHUNK_LIST_CAPACITY 4
#define MAX_PAGES (1U << (32 - ECS_PAGE_SHIFT))

STATIC_ASSERT(YWORLD_MAX_COMPONENTS + 1 == sizeof(COMPONENT_SET) * 8, "A COMPONENT_SET needs one bit per component");
STATIC_ASSERT(YWORLD_MAX_COMPONENTS <= ECS_NO_COLUMN, "Columns are numbered with a u8");
STATIC_ASSERT(ECS_PAGE_ENTITIES % 64 == 0, "Tags have whole words per page");

// ---- Memory ----

void* ecs_allocate(ECS_MEMORY* memory, u64 size, u64 alignment) {
    void* block = allocator_allocate(&memory->allocator, size, alignment, MEMORY_TAG_ENTITY);
    if (block) ++memory->allocation_count;
    return block;
}

void* ecs_reallocate(ECS_MEMORY* memory, void* block, u64 old_size, u64 new_size, u64 alignment) {
    void* new_block = allocator_reallocate(&memory->allocator, block, old_size, new_size, alignment, MEMORY_TAG_ENTITY);
    if (new_block) ++memory->allocation_count;
    return new_block;
}

void ecs_free(ECS_MEMORY* memory, void* block, u64 size) {
    allocator_free(&memory->allocator, block, size);
}

// ---- Entities and tags ----

static b8 tag_grow(ECS_STORAGE* storage, COMPONENT_ID tag, u32 page_capacity) {
    ECS_TAG* bits = &storage->tags[tag];
    if (bits->page_capacity >= page_capacity) return true;
    const u64 page_size = ECS_PAGE_WORDS * sizeof(u64);
    u64* grown = ecs_reallocate(&storage->memory, bits->bits, bits->page_capacity * page_size, page_capacity * page_size, sizeof(u64));
    if (!grown) return false;
    bits->bits = grown;
    bits->page_capacity = page_capacity;
    return true;
}

b8 ecs_tag_create(ECS_STORAGE* storage, COMPONENT_ID tag) {
    if (!tag_grow(storage, tag, storage->page_capacity ? storage->page_capacity : FIRST_PAGE_CAPACITY)) return false;
    storage->tag_ids[storage->tag_count++] = tag;
    return true;
}

static b8 page_add(ECS_STORAGE* storage) {
    if (storage->page_count == storage->page_capacity) {
        if (storage->page_count >= MAX_PAGES) return false;
        const u32 capacity = storage->page_capacity ? storage->page_capacity * 2 : FIRST_PAGE_CAPACITY;
        // Tags have room for all entities from the start, so setting one never allocates.
        for (u32 i = 0; i < storage->tag_count; ++i) {
            if (!tag_grow(storage, storage->tag_ids[i], capacity)) return false;
        }
        ECS_SLOT** pages = ecs_reallocate(&storage->memory, storage->pages, storage->page_capacity * sizeof(*pages), capacity * sizeof(*pages), _Alignof(ECS_SLOT*));
        if (!pages) return false;
        storage->pages = pages;
        storage->page_capacity = capacity;
    }
    ECS_SLOT* page = ecs_allocate(&storage->memory, ECS_PAGE_ENTITIES * sizeof(ECS_SLOT), _Alignof(ECS_SLOT));
    if (!page) return false;
    storage->pages[storage->page_count++] = page;
    return true;
}

ENTITY_HANDLE ecs_slot_take(ECS_STORAGE* storage, ECS_SLOT_STATE state) {
    u32 index = storage->first_free;
    ECS_SLOT* slot;
    if (index != ECS_NONE) {
        slot = ecs_slot_at(storage, index);
        storage->first_free = slot->row;
    } else {
        index = storage->slot_count;
        if (index >= ECS_PLACEHOLDER_BIT) return ENTITY_HANDLE_INVALID;
        if ((index >> ECS_PAGE_SHIFT) == storage->page_count && !page_add(storage)) return ENTITY_HANDLE_INVALID;
        ++storage->slot_count;
        slot = ecs_slot_at(storage, index);
        slot->generation = 1;
    }
    slot->state = (u16)state;
    slot->archetype = 0;
    slot->row = ECS_NONE;
    return (ENTITY_HANDLE){index, slot->generation};
}

void ecs_slot_free(ECS_STORAGE* storage, u32 index) {
    ECS_SLOT* slot = ecs_slot_at(storage, index);
    for (u32 i = 0; i < storage->tag_count; ++i) ecs_tag_set(storage, storage->tag_ids[i], index, false);
    slot->state = ECS_SLOT_FREE;
    // After 4 billion entities the numbers would start again and old handles could match, so the slot is given up.
    if (++slot->generation == 0) return;
    slot->row = storage->first_free;
    storage->first_free = index;
}

// ---- Archetypes ----

static u32 set_hash(const COMPONENT_SET* set) {
    u64 hash = 0;
    for (u32 i = 0; i < sizeof(set->bits) / sizeof(set->bits[0]); ++i) {
        hash = (hash ^ set->bits[i]) * 0x9E3779B97F4A7C15ULL;
        hash ^= hash >> 32;
    }
    return (u32)hash;
}

// Where the archetype is in the table, or the empty place where it belongs.
static u16* table_find(const ECS_STORAGE* storage, u16* table, u32 capacity, const COMPONENT_SET* components) {
    u32 i = set_hash(components) & (capacity - 1);
    while (table[i] && memcmp(&storage->archetypes[table[i] - 1]->components, components, sizeof(*components)) != 0) i = (i + 1) & (capacity - 1);
    return &table[i];
}

// Where the columns go with this many entities in a chunk. Returns the size of the chunk. Each column starts on a
// cache line, which is enough for every component's alignment.
static u64 columns_place(ECS_ARCHETYPE* archetype, u32 capacity) {
    u64 offset = (u64)capacity * sizeof(ENTITY_HANDLE);
    for (u32 i = 0; i < archetype->column_count; ++i) {
        ECS_COLUMN* column = &archetype->columns[i];
        if (!column->size) {
            column->offset = 0;
            continue;
        }
        offset = get_aligned(offset, ECS_CHUNK_ALIGNMENT);
        column->offset = (u32)offset;
        offset += (u64)capacity * column->size;
    }
    return offset;
}

// The archetype must be without chunks.
static void archetype_layout(ECS_STORAGE* storage, ECS_ARCHETYPE* archetype) {
    u64 row_size = sizeof(ENTITY_HANDLE);
    for (u32 i = 0; i < archetype->column_count; ++i) {
        archetype->columns[i].size = storage->component_sizes[archetype->columns[i].component];
        row_size += archetype->columns[i].size;
    }
    u32 capacity = (u32)(storage->chunk_size / row_size);
    while (capacity > 1 && columns_place(archetype, capacity) > storage->chunk_size) --capacity;
    if (!capacity) capacity = 1;
    const u64 needed = columns_place(archetype, capacity);
    archetype->chunk_capacity = capacity;
    archetype->chunk_size = needed > storage->chunk_size ? (u32)get_aligned(needed, ECS_CHUNK_ALIGNMENT) : storage->chunk_size;
}

static void archetype_free(ECS_STORAGE* storage, ECS_ARCHETYPE* archetype) {
    if (!archetype) return;
    ecs_free(&storage->memory, archetype->columns, archetype->column_count * sizeof(ECS_COLUMN));
    ecs_free(&storage->memory, archetype->chunks, archetype->chunk_list_capacity * sizeof(u8*));
    ecs_free(&storage->memory, archetype, sizeof(*archetype));
}

static b8 archetype_lists_grow(ECS_STORAGE* storage) {
    if (storage->archetype_count == storage->archetype_capacity) {
        const u32 capacity = storage->archetype_capacity ? storage->archetype_capacity * 2 : FIRST_ARCHETYPE_CAPACITY;
        ECS_ARCHETYPE** archetypes = ecs_reallocate(&storage->memory, storage->archetypes, storage->archetype_capacity * sizeof(*archetypes),
                                                    capacity * sizeof(*archetypes), _Alignof(ECS_ARCHETYPE*));
        if (!archetypes) return false;
        storage->archetypes = archetypes;
        storage->archetype_capacity = capacity;
    }
    if ((storage->archetype_count + 1) * 4 > storage->archetype_table_capacity * 3) {
        const u32 capacity = storage->archetype_table_capacity ? storage->archetype_table_capacity * 2 : FIRST_TABLE_CAPACITY;
        u16* table = ecs_allocate(&storage->memory, capacity * sizeof(u16), _Alignof(u16));
        if (!table) return false;
        for (u32 i = 0; i < storage->archetype_count; ++i) *table_find(storage, table, capacity, &storage->archetypes[i]->components) = (u16)(i + 1);
        ecs_free(&storage->memory, storage->archetype_table, storage->archetype_table_capacity * sizeof(u16));
        storage->archetype_table = table;
        storage->archetype_table_capacity = capacity;
    }
    return true;
}

ECS_ARCHETYPE* ecs_archetype_get(ECS_STORAGE* storage, const COMPONENT_SET* components) {
    if (storage->archetype_table) {
        const u16 found = *table_find(storage, storage->archetype_table, storage->archetype_table_capacity, components);
        if (found) return storage->archetypes[found - 1];
    }
    if (storage->archetype_count == ECS_MAX_ARCHETYPES) {
        PRINT_ERROR("The world has %u different combinations of components, there can't be more. Use COMP_FLAG_SPARSE_TAG for tags.", ECS_MAX_ARCHETYPES);
        return 0;
    }
    if (!archetype_lists_grow(storage)) return 0;

    ECS_ARCHETYPE* archetype = ecs_allocate(&storage->memory, sizeof(*archetype), _Alignof(ECS_ARCHETYPE));
    if (!archetype) return 0;
    archetype->components = *components;
    memset(archetype->column_of, ECS_NO_COLUMN, sizeof(archetype->column_of));
    u32 count = 0;
    for (COMPONENT_ID id = 1; id <= YWORLD_MAX_COMPONENTS; ++id) {
        if (component_set_has(components, id)) archetype->column_of[id] = (u8)count++;
    }
    if (count) {
        archetype->columns = ecs_allocate(&storage->memory, count * sizeof(ECS_COLUMN), _Alignof(ECS_COLUMN));
        if (!archetype->columns) {
            archetype_free(storage, archetype);
            return 0;
        }
        archetype->column_count = count;
        for (COMPONENT_ID id = 1; id <= YWORLD_MAX_COMPONENTS; ++id) {
            if (component_set_has(components, id)) archetype->columns[archetype->column_of[id]].component = id;
        }
    }
    archetype_layout(storage, archetype);
    archetype->index = storage->archetype_count;
    storage->archetypes[storage->archetype_count++] = archetype;
    *table_find(storage, storage->archetype_table, storage->archetype_table_capacity, components) = (u16)storage->archetype_count;
    return archetype;
}

ECS_ARCHETYPE* ecs_archetype_toggle(ECS_STORAGE* storage, ECS_ARCHETYPE* archetype, COMPONENT_ID component) {
    if (archetype->edges[component]) return storage->archetypes[archetype->edges[component] - 1];
    COMPONENT_SET components = archetype->components;
    if (component_set_has(&components, component)) {
        component_set_remove(&components, component);
    } else {
        component_set_add(&components, component);
    }
    ECS_ARCHETYPE* target = ecs_archetype_get(storage, &components);
    if (!target) return 0;
    archetype->edges[component] = target->index + 1;
    target->edges[component] = archetype->index + 1;
    return target;
}

// ---- Chunks ----

static ECS_FREE_CHUNK** free_list(ECS_STORAGE* storage, ECS_ARCHETYPE* archetype) {
    return archetype->chunk_size == storage->chunk_size ? &storage->free_chunks : &archetype->free_large_chunks;
}

static void free_list_release(ECS_STORAGE* storage, ECS_FREE_CHUNK** list, u32 chunk_size) {
    while (*list) {
        ECS_FREE_CHUNK* chunk = *list;
        *list = chunk->next;
        ecs_free(&storage->memory, chunk, chunk_size);
    }
}

static b8 chunk_add(ECS_STORAGE* storage, ECS_ARCHETYPE* archetype) {
    if (archetype->chunk_count == archetype->chunk_list_capacity) {
        const u32 capacity = archetype->chunk_list_capacity ? archetype->chunk_list_capacity * 2 : FIRST_CHUNK_LIST_CAPACITY;
        u8** chunks = ecs_reallocate(&storage->memory, archetype->chunks, archetype->chunk_list_capacity * sizeof(*chunks), capacity * sizeof(*chunks), _Alignof(u8*));
        if (!chunks) return false;
        archetype->chunks = chunks;
        archetype->chunk_list_capacity = capacity;
    }
    ECS_FREE_CHUNK** list = free_list(storage, archetype);
    void* chunk = *list;
    if (chunk) {
        *list = (*list)->next;
    } else {
        chunk = ecs_allocate(&storage->memory, archetype->chunk_size, ECS_CHUNK_ALIGNMENT);
        if (!chunk) return false;
        if ((size_t)chunk % ECS_CHUNK_ALIGNMENT) {
            PRINT_ERROR("The world's allocator gave memory that isn't aligned to %u bytes.", ECS_CHUNK_ALIGNMENT);
            ecs_free(&storage->memory, chunk, archetype->chunk_size);
            return false;
        }
    }
    archetype->chunks[archetype->chunk_count++] = chunk;
    return true;
}

static void chunk_remove_last(ECS_STORAGE* storage, ECS_ARCHETYPE* archetype) {
    ECS_FREE_CHUNK** list = free_list(storage, archetype);
    ECS_FREE_CHUNK* chunk = (ECS_FREE_CHUNK*)archetype->chunks[--archetype->chunk_count];
    chunk->next = *list;
    *list = chunk;
}

static ENTITY_HANDLE* entity_at(const ECS_ARCHETYPE* archetype, u32 row) {
    return (ENTITY_HANDLE*)archetype->chunks[row / archetype->chunk_capacity] + row % archetype->chunk_capacity;
}

b8 ecs_component_is_used(const ECS_STORAGE* storage, COMPONENT_ID component) {
    for (u32 i = 0; i < storage->archetype_count; ++i) {
        if (component_set_has(&storage->archetypes[i]->components, component) && storage->archetypes[i]->entity_count) return true;
    }
    return false;
}

// With its chunks, which can be used again.
static void archetype_release(ECS_STORAGE* storage, ECS_ARCHETYPE* archetype) {
    if (!archetype) return;
    while (archetype->chunk_count) chunk_remove_last(storage, archetype);
    free_list_release(storage, &archetype->free_large_chunks, archetype->chunk_size);
    archetype_free(storage, archetype);
}

// The same archetype for the sizes that components have now, with room for its entities.
static ECS_ARCHETYPE* archetype_remake(ECS_STORAGE* storage, const ECS_ARCHETYPE* source) {
    ECS_ARCHETYPE* archetype = ecs_allocate(&storage->memory, sizeof(*archetype), _Alignof(ECS_ARCHETYPE));
    if (!archetype) return 0;
    *archetype = *source;
    archetype->chunks = 0;
    archetype->chunk_count = archetype->chunk_list_capacity = 0;
    archetype->free_large_chunks = 0;
    archetype->columns = ecs_allocate(&storage->memory, source->column_count * sizeof(ECS_COLUMN), _Alignof(ECS_COLUMN));
    if (!archetype->columns) {
        archetype->column_count = 0;
        archetype_free(storage, archetype);
        return 0;
    }
    memcpy(archetype->columns, source->columns, source->column_count * sizeof(ECS_COLUMN));
    archetype_layout(storage, archetype);
    while ((u64)archetype->chunk_count * archetype->chunk_capacity < archetype->entity_count) {
        if (chunk_add(storage, archetype)) continue;
        archetype_release(storage, archetype);
        return 0;
    }
    return archetype;
}

b8 ecs_component_convert(ECS_STORAGE* storage, COMPONENT_ID component, u32 size, PFN_ECS_CONVERT convert, void* context) {
    // First everything that can fail.
    const u32 old_size = storage->component_sizes[component];
    const u32 count = storage->archetype_count;
    ECS_ARCHETYPE** remade = ecs_allocate(&storage->memory, count * sizeof(*remade), _Alignof(ECS_ARCHETYPE*));
    b8 ok = remade != 0;
    storage->component_sizes[component] = size;
    for (u32 i = 0; i < count && ok; ++i) {
        if (!component_set_has(&storage->archetypes[i]->components, component)) continue;
        remade[i] = archetype_remake(storage, storage->archetypes[i]);
        ok = remade[i] != 0;
    }
    if (!ok) {
        storage->component_sizes[component] = old_size;
        for (u32 i = 0; i < count && remade; ++i) archetype_release(storage, remade[i]);
    }
    for (u32 i = 0; i < count && ok; ++i) {
        ECS_ARCHETYPE* target = remade[i];
        if (!target) continue;
        ECS_ARCHETYPE* source = storage->archetypes[i];
        for (u32 row = 0; row < source->entity_count; ++row) {
            *entity_at(target, row) = *entity_at(source, row);
            for (u32 k = 0; k < source->column_count; ++k) {
                const ECS_COLUMN* from = &source->columns[k];
                const ECS_COLUMN* to = &target->columns[k];
                if (from->component == component) {
                    convert(context, ecs_component_at(source, from, row), ecs_component_at(target, to, row));
                } else if (from->size) {
                    memcpy(ecs_component_at(target, to, row), ecs_component_at(source, from, row), from->size);
                }
            }
        }
        storage->archetypes[i] = target;
        archetype_release(storage, source);
    }
    ecs_free(&storage->memory, remade, count * sizeof(*remade));
    return ok;
}

// ---- Rows ----

b8 ecs_row_reserve(ECS_STORAGE* storage, ECS_ARCHETYPE* archetype) {
    if (archetype->entity_count / archetype->chunk_capacity < archetype->chunk_count) return true;
    if (!chunk_add(storage, archetype)) return false;
    chunk_remove_last(storage, archetype);
    return true;
}

b8 ecs_row_add(ECS_STORAGE* storage, ECS_ARCHETYPE* archetype, ENTITY_HANDLE entity) {
    const u32 row = archetype->entity_count;
    if (row / archetype->chunk_capacity == archetype->chunk_count && !chunk_add(storage, archetype)) return false;
    ++archetype->entity_count;
    *entity_at(archetype, row) = entity;
    ECS_SLOT* slot = ecs_slot_at(storage, entity.index);
    if (slot->state != ECS_SLOT_ALIVE) ++storage->alive_count;
    slot->state = ECS_SLOT_ALIVE;
    slot->archetype = (u16)archetype->index;
    slot->row = row;
    return true;
}

// The last entity goes where one is missing, so there are no gaps.
static void row_fill(ECS_STORAGE* storage, ECS_ARCHETYPE* archetype, u32 row) {
    const u32 last = --archetype->entity_count;
    if (row != last) {
        const ENTITY_HANDLE moved = *entity_at(archetype, last);
        *entity_at(archetype, row) = moved;
        for (u32 i = 0; i < archetype->column_count; ++i) {
            const ECS_COLUMN* column = &archetype->columns[i];
            if (column->size) memcpy(ecs_component_at(archetype, column, row), ecs_component_at(archetype, column, last), column->size);
        }
        ecs_slot_at(storage, moved.index)->row = row;
    }
    if (last % archetype->chunk_capacity == 0) chunk_remove_last(storage, archetype);
}

b8 ecs_row_move(ECS_STORAGE* storage, ECS_ARCHETYPE* target, ENTITY_HANDLE entity) {
    const ECS_SLOT old = *ecs_slot_at(storage, entity.index);
    ECS_ARCHETYPE* source = storage->archetypes[old.archetype];
    if (source == target) return true;
    if (!ecs_row_add(storage, target, entity)) return false;
    const u32 row = target->entity_count - 1;
    for (u32 i = 0; i < source->column_count; ++i) {
        const ECS_COLUMN* from = &source->columns[i];
        const ECS_COLUMN* to = ecs_column(target, from->component);
        if (to && from->size) memcpy(ecs_component_at(target, to, row), ecs_component_at(source, from, old.row), from->size);
    }
    row_fill(storage, source, old.row);
    ++storage->archetype_moves;
    return true;
}

void ecs_row_remove(ECS_STORAGE* storage, ENTITY_HANDLE entity) {
    const ECS_SLOT* slot = ecs_slot_at(storage, entity.index);
    row_fill(storage, storage->archetypes[slot->archetype], slot->row);
    --storage->alive_count;
}

// ---- Storage ----

b8 ecs_storage_create(ECS_STORAGE* storage) {
    storage->first_free = ECS_NONE;
    if (ecs_archetype_get(storage, &(COMPONENT_SET){0})) return true;
    ecs_storage_destroy(storage);
    return false;
}

void ecs_storage_trim(ECS_STORAGE* storage) {
    free_list_release(storage, &storage->free_chunks, storage->chunk_size);
    for (u32 i = 0; i < storage->archetype_count; ++i) {
        free_list_release(storage, &storage->archetypes[i]->free_large_chunks, storage->archetypes[i]->chunk_size);
    }
}

void ecs_storage_destroy(ECS_STORAGE* storage) {
    ECS_MEMORY* memory = &storage->memory;
    ecs_storage_trim(storage);
    for (u32 i = 0; i < storage->archetype_count; ++i) {
        ECS_ARCHETYPE* archetype = storage->archetypes[i];
        for (u32 k = 0; k < archetype->chunk_count; ++k) ecs_free(memory, archetype->chunks[k], archetype->chunk_size);
        archetype_free(storage, archetype);
    }
    ecs_free(memory, storage->archetypes, storage->archetype_capacity * sizeof(ECS_ARCHETYPE*));
    ecs_free(memory, storage->archetype_table, storage->archetype_table_capacity * sizeof(u16));
    for (u32 i = 0; i < storage->page_count; ++i) ecs_free(memory, storage->pages[i], ECS_PAGE_ENTITIES * sizeof(ECS_SLOT));
    ecs_free(memory, storage->pages, storage->page_capacity * sizeof(ECS_SLOT*));
    // Also of a tag whose registering failed, which isn't in tag_ids.
    for (u32 i = 0; i <= YWORLD_MAX_COMPONENTS; ++i) ecs_free(memory, storage->tags[i].bits, storage->tags[i].page_capacity * ECS_PAGE_WORDS * sizeof(u64));
}
