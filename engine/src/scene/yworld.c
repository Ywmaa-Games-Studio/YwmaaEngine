#include "yworld.h"
#include "yecs.h"
#include "yworld_internal.h"

#include "core/logger.h"

#include <string.h>

#define DEFAULT_CHUNK_SIZE KIBIBYTES(16)
#define MAX_CHUNK_SIZE KIBIBYTES(256)
#define COMMAND_BLOCK_SIZE KIBIBYTES(16)
#define COMMAND_ALIGNMENT 8
#define MAX_BATCH 32  // Waiting components of one entity that are added at once.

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
} COMPONENT_TYPE;

struct YWORLD {
    ECS_STORAGE storage;
    COMPONENT_TYPE types[YWORLD_MAX_COMPONENTS + 1];
    u32 type_count;
    COMPONENT_SET sparse_tags;
    u32 query_depth;     // Running queries.
    u32 callback_depth;  // In init or drop.
    ENTITY_HANDLE callback_entity;  // See yworld_callback_entity.
    b8 is_despawning;
    b8 is_applying;
    b8 is_closing;
    COMMAND_BUFFER after_query;
    COMMAND_BUFFER after_flush;
    u64 skipped_command_count;
};

static b8 is_busy(const YWORLD* world) {
    return world->query_depth || world->callback_depth;
}

static b8 component_check(const YWORLD* world, COMPONENT_ID component) {
    if (component != COMPONENT_ID_INVALID && component <= world->type_count) return true;
    PRINT_ERROR("The world has no component type with the ID %u.", component);
    return false;
}

static b8 is_sparse(const YWORLD* world, COMPONENT_ID component) {
    return component_set_has(&world->sparse_tags, component);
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
static COMMAND* command_add(YWORLD* world, COMMAND_BUFFER* buffer, COMMAND_TYPE type, ENTITY_HANDLE entity, COMPONENT_ID component, u32 value_size, u32 value_alignment) {
    // Blocks and the longest alignment are the same, so offsets are as aligned as addresses.
    const u64 needed = sizeof(COMMAND) + (value_size ? value_size + (u64)value_alignment + COMMAND_ALIGNMENT : 0);

    COMMAND_BLOCK* block = buffer->current;
    while (block && block->size - block->used < needed && block->next) block = block->next;
    if (!block || block->size - block->used < needed) {
        const u64 size = get_aligned(needed > COMMAND_BLOCK_SIZE ? needed : COMMAND_BLOCK_SIZE, YWORLD_MAX_COMPONENT_ALIGNMENT);
        COMMAND_BLOCK* added = ecs_allocate(&world->storage.memory, sizeof(COMMAND_BLOCK) + size, _Alignof(COMMAND_BLOCK));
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

static COMMAND* command_push(YWORLD* world, COMMAND_BUFFER* buffer, COMMAND_TYPE type, ENTITY_HANDLE entity, COMPONENT_ID component, const void* value) {
    if (world->is_closing) return 0;
    const COMPONENT_DESC* desc = &world->types[component].desc;
    const u32 size = !value ? 0 : (type == COMMAND_CALL ? sizeof(YWORLD_CALL) : desc->size);
    COMMAND* command = command_add(world, buffer, type, entity, component, size, type == COMMAND_CALL ? _Alignof(YWORLD_CALL) : desc->alignment);
    if (command && size) memcpy(command_value(command), value, size);
    return command;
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
        COMMAND* converted = command_add(world, out, command->type, command->entity, component, conversion->new_properties->size, conversion->new_properties->alignment);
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
        PRINT_ERROR("yworld_flush was called %s.", world->query_depth ? "while a query runs. Is a yquery_end missing after a break?" : "in a component's init or drop");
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
                world->query_depth ? "while a query runs" : "in a component's init or drop");
    return ROUTE_NONE;
}

// ROUTE_NONE if the entity is gone. A change to one that isn't alive yet goes to where its spawn is, so it comes after it.
static CHANGE_ROUTE entity_route(const YWORLD* world, ENTITY_HANDLE entity, CHANGE_FORM form, b8 never_waits) {
    const ECS_SLOT* slot = ecs_slot(&world->storage, entity);
    if (!slot) return ROUTE_NONE;
    if (slot->state != ECS_SLOT_ALIVE) {
        if (form == CHANGE_NOW) return ROUTE_NONE;
        return slot->state == ECS_SLOT_WAITS_FOR_QUERY ? ROUTE_AFTER_QUERY : ROUTE_AFTER_FLUSH;
    }
    return never_waits && form != CHANGE_WAITS ? ROUTE_NOW : change_route(world, form);
}

static COMMAND_BUFFER* route_buffer(YWORLD* world, CHANGE_ROUTE route) {
    return route == ROUTE_AFTER_QUERY ? &world->after_query : &world->after_flush;
}

static ENTITY_HANDLE spawn(YWORLD* world, const COMPONENT_VALUE* values, u32 value_count, CHANGE_FORM form) {
    for (u32 i = 0; i < value_count; ++i) {
        if (!component_check(world, values[i].component)) return ENTITY_HANDLE_INVALID;
    }
    const CHANGE_ROUTE route = change_route(world, form);
    if (route == ROUTE_NONE || world->is_closing) return ENTITY_HANDLE_INVALID;
    const ENTITY_HANDLE entity = ecs_slot_take(&world->storage, route == ROUTE_AFTER_FLUSH ? ECS_SLOT_WAITS_FOR_FLUSH : ECS_SLOT_WAITS_FOR_QUERY);
    if (!entity.generation) return entity;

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
    b8 is_pushed = command_push(world, buffer, COMMAND_SPAWN, entity, COMPONENT_ID_INVALID, 0) != 0;
    for (u32 i = 0; i < value_count && is_pushed; ++i) {
        is_pushed = command_push(world, buffer, COMMAND_ADD, entity, values[i].component, values[i].value) != 0;
    }
    if (is_pushed) return entity;
    // All or nothing.
    for (COMMAND_BLOCK* block = old_block ? old_block->next : buffer->first; block; block = block->next) block->used = 0;
    if (old_block) old_block->used = old_used;
    buffer->current = old_block ? old_block : buffer->first;
    buffer->count = old_count;
    ecs_slot_free(&world->storage, entity.index);
    return ENTITY_HANDLE_INVALID;
}

static b8 despawn(YWORLD* world, ENTITY_HANDLE entity, CHANGE_FORM form) {
    const CHANGE_ROUTE route = entity_route(world, entity, form, false);
    if (route == ROUTE_NONE) return false;
    if (route != ROUTE_NOW) return command_push(world, route_buffer(world, route), COMMAND_DESPAWN, entity, COMPONENT_ID_INVALID, 0) != 0;
    entity_remove(world, entity);
    settle(world);
    return true;
}

static b8 add(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component, const void* value, CHANGE_FORM form) {
    if (!component_check(world, component)) return false;
    const CHANGE_ROUTE route = entity_route(world, entity, form, is_sparse(world, component));
    if (route == ROUTE_NONE) return false;
    if (route != ROUTE_NOW) return command_push(world, route_buffer(world, route), COMMAND_ADD, entity, component, value) != 0;
    if (!values_add(world, entity, &(COMPONENT_VALUE){component, value}, 1)) return false;
    settle(world);
    return true;
}

static b8 remove_component(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component, CHANGE_FORM form) {
    if (!component_check(world, component)) return false;
    const CHANGE_ROUTE route = entity_route(world, entity, form, is_sparse(world, component));
    if (route == ROUTE_NONE) return false;
    if (route != ROUTE_NOW) return command_push(world, route_buffer(world, route), COMMAND_REMOVE, entity, component, 0) != 0;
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
    b8 waits = is_busy(world);
    for (u32 i = 0; i < YWORLD_CALL_ENTITIES; ++i) {
        if (!entity_handle_is_valid(call->entities[i])) continue;
        const ECS_SLOT* slot = ecs_slot(&world->storage, call->entities[i]);
        if (!slot) return false;
        // After all of them are alive.
        if (slot->state == ECS_SLOT_WAITS_FOR_FLUSH) waits_for_flush = true;
        if (slot->state == ECS_SLOT_WAITS_FOR_QUERY) waits = true;
    }
    if (waits || waits_for_flush) {
        COMMAND_BUFFER* buffer = waits_for_flush ? &world->after_flush : &world->after_query;
        return command_push(world, buffer, COMMAND_CALL, call->entities[0], COMPONENT_ID_INVALID, call) != 0;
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

void yworld_tag_clear(YWORLD* world, COMPONENT_ID tag) {
    if (!component_check(world, tag)) return;
    if (!is_sparse(world, tag)) {
        PRINT_ERROR("yworld_tag_clear: '%s' isn't a sparse tag.", world->types[tag].desc.name);
        return;
    }
    memset(world->storage.tags[tag].bits, 0, (size_t)world->storage.page_count * ECS_PAGE_WORDS * sizeof(u64));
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
    if (!component_check(world, component) || !slot) return false;
    if (is_sparse(world, component)) return ecs_tag_has(&world->storage, component, entity.index);
    return ecs_column(world->storage.archetypes[slot->archetype], component) != 0;
}

void* yworld_get(const YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component) {
    const ECS_SLOT* slot = alive_slot(world, entity);
    if (!component_check(world, component) || !slot) return 0;
    const ECS_ARCHETYPE* archetype = world->storage.archetypes[slot->archetype];
    const ECS_COLUMN* column = ecs_column(archetype, component);
    return column && column->size ? ecs_component_at(archetype, column, slot->row) : 0;
}

// The default without a value.
static b8 property_write(YWORLD* world, ENTITY_HANDLE entity, COMPONENT_ID component, yname name, const void* value) {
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
    ++world->query_depth;
    return query;
}

void yquery_end(YQUERY* query) {
    query->count = 0;
    query->entities = 0;
    if (!query->is_running) return;
    query->is_running = false;
    --query->world->query_depth;
    settle(query->world);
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

void* yquery_column(const YQUERY* query, COMPONENT_ID component) {
    if (!query->count || !component_check(query->world, component)) return 0;
    const ECS_ARCHETYPE* archetype = query->world->storage.archetypes[query->archetype];
    const ECS_COLUMN* column = ecs_column(archetype, component);
    if (!column || !column->size) return 0;
    return archetype->chunks[query->chunk] + column->offset + (size_t)query->row * column->size;
}

void yquery_tag_add(YQUERY* query, COMPONENT_ID tag) {
    if (!component_check(query->world, tag)) return;
    if (!is_sparse(query->world, tag)) {
        PRINT_ERROR("yquery_tag_add: '%s' isn't a sparse tag.", query->world->types[tag].desc.name);
        return;
    }
    u64* bits = query->world->storage.tags[tag].bits;
    for (u32 i = 0; i < query->count; ++i) bits[query->entities[i].index / 64] |= 1ULL << (query->entities[i].index % 64);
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
    ystruct_free((YSTRUCT_DESC*)type->desc.properties, &world->storage.memory.allocator, type->properties_size);
}

// Nothing in it points to what the desc points to, except the functions and user_data. False without memory.
static b8 type_make(YWORLD* world, const COMPONENT_DESC* desc, COMPONENT_TYPE* out_type) {
    *out_type = (COMPONENT_TYPE){.desc = *desc, .name = yname_hash(desc->name), .old_name = yname_hash(desc->old_name)};
    out_type->desc.name = text_keep(world, desc->name);
    out_type->desc.old_name = desc->old_name ? text_keep(world, desc->old_name) : 0;
    out_type->desc.properties = desc->properties ? ystruct_copy(desc->properties, &world->storage.memory.allocator, MEMORY_TAG_ENTITY, &out_type->properties_size) : 0;
    if (out_type->desc.properties) ++world->storage.memory.allocation_count;
    if (out_type->desc.name && !out_type->desc.old_name == !desc->old_name && !out_type->desc.properties == !desc->properties) return true;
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
    return id;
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
    return world;
}

void yworld_destroy(YWORLD* world) {
    if (!world) return;
    if (world->callback_depth || world->is_applying) {
        PRINT_ERROR("yworld_destroy was called in a component's init or drop. The world stays.");
        return;
    }
    if (world->query_depth) PRINT_ERROR("yworld_destroy: a query of the world wasn't ended.");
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
    if (world->callback_depth) return;  // The change that is going on may need a chunk.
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
    for (const ECS_FREE_CHUNK* chunk = storage->free_chunks; chunk; chunk = chunk->next) ++out_stats->free_chunk_count;
    for (u32 i = 0; i < storage->archetype_count; ++i) {
        out_stats->chunk_count += storage->archetypes[i]->chunk_count;
        for (const ECS_FREE_CHUNK* chunk = storage->archetypes[i]->free_large_chunks; chunk; chunk = chunk->next) ++out_stats->free_chunk_count;
    }
}
