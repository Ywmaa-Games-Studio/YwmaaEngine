#include "scene_tree.h"

#include "builtin_properties.h"
#include "core/logger.h"
#include "math/ymath.h"
#include "scene_bodies.h"
#include "scene_source.h"
#include "scene_sync.h"
#include "scene_undo.h"
#include "scripting/script_components.h"
#include "systems/job_system.h"
#include "yworld_internal.h"
#include "yworld_jobs.h"

#include <math.h>
#include <string.h>

typedef struct SCENE_TREE_STATE {
    ALLOCATOR allocator;
    SCENE_SYNC sync;
    COMPONENT_ID doomed;  // Sparse tag: a parent is gone, and the despawn waits.

    // Entities to move, as indices. `changed` has those that were dirty from the start, ordered by depth, and `below` the
    // ones that move because of a parent, parents before their children. Both have room for all entities.
    u32* changed;
    u32* below;
    u32 entity_capacity;
    u32* level_ends;  // Per depth, the end in `changed`.
    u32 level_capacity;
} SCENE_TREE_STATE;

typedef struct TREE_BLOCK {
    SCENE_TREE tree;
    SCENE_TREE_STATE state;
} TREE_BLOCK;

static HIERARCHY_COMP* hierarchy_get(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    return entity_handle_is_valid(entity) ? yworld_get(tree->world, entity, tree->hierarchy) : 0;
}

static void mark_dirty(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    ecs_tag_set(yworld_storage(tree->world), tree->dirty, entity.index, true);
}

// ---- Component types ----

// A component was replaced or removed, or one of its properties was written.
static void component_changed(void* components, u32 count, void* user_data) {
    (void)components, (void)count;
    const SCENE_TREE* tree = user_data;
    b8 is_despawning;
    const ENTITY_HANDLE entity = yworld_callback_entity(tree->world, &is_despawning);
    if (entity_handle_is_valid(entity) && !is_despawning) mark_dirty(tree, entity);
}

static void world_transform_init(void* components, u32 count, void* user_data) {
    for (u32 i = 0; i < count; ++i) {
        Matrice4* matrix = &((WORLD_TRANSFORM_COMP*)components)[i].matrix;
        for (u32 k = 0; k < 4; ++k) matrix->data[k * 5] = 1.0f;
    }
    component_changed(components, count, user_data);
}

// ---- The tree ----

// Takes an entity from its parent and siblings.
static void unlink_entity(const SCENE_TREE* tree, HIERARCHY_COMP* links) {
    HIERARCHY_COMP* parent = hierarchy_get(tree, links->parent);
    HIERARCHY_COMP* prev = hierarchy_get(tree, links->prev_sibling);
    HIERARCHY_COMP* next = hierarchy_get(tree, links->next_sibling);
    if (prev) {
        prev->next_sibling = links->next_sibling;
    } else if (parent) {
        parent->first_child = links->next_sibling;
    }
    if (next) {
        next->prev_sibling = links->prev_sibling;
    } else if (parent) {
        parent->last_child = links->prev_sibling;
    }
    links->parent = links->next_sibling = links->prev_sibling = ENTITY_HANDLE_INVALID;
}

static void depths_update(const SCENE_TREE* tree, ENTITY_HANDLE root) {
    for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity); entity = scene_tree_next(tree, root, entity)) {
        HIERARCHY_COMP* links = hierarchy_get(tree, entity);
        const HIERARCHY_COMP* parent = hierarchy_get(tree, links->parent);
        links->depth = parent ? parent->depth + 1 : 0;
    }
}

static void hierarchy_drop(void* components, u32 count, void* user_data) {
    (void)count;
    const SCENE_TREE* tree = user_data;
    b8 is_despawning;
    const ENTITY_HANDLE entity = yworld_callback_entity(tree->world, &is_despawning);
    if (!entity_handle_is_valid(entity)) return;

    HIERARCHY_COMP* links = components;
    unlink_entity(tree, links);
    if (!is_despawning) mark_dirty(tree, entity);
    // Despawning a child waits until this one is gone, and then does the same for its children. So there is no recursion.
    for (ENTITY_HANDLE child = links->first_child; entity_handle_is_valid(child);) {
        HIERARCHY_COMP* child_links = hierarchy_get(tree, child);
        const ENTITY_HANDLE next = child_links->next_sibling;
        child_links->parent = child_links->next_sibling = child_links->prev_sibling = ENTITY_HANDLE_INVALID;
        if (is_despawning && yworld_despawn(tree->world, child)) {
            ecs_tag_set(yworld_storage(tree->world), tree->state->doomed, child.index, true);
        } else {
            depths_update(tree, child);
            mark_dirty(tree, child);
        }
        child = next;
    }
    links->first_child = links->last_child = ENTITY_HANDLE_INVALID;
}

static b8 parent_change(const YWORLD_CALL* call) {
    SCENE_TREE* tree = call->context;
    const ENTITY_HANDLE entity = call->entities[0], parent = call->entities[1], sibling = call->entities[2];
    YWORLD* world = tree->world;
    if (!yworld_is_alive(world, entity)) return false;
    if (entity_handle_is_valid(parent) && !yworld_is_alive(world, parent)) return false;
    if (entity_handle_is_valid(sibling)) {
        const HIERARCHY_COMP* links = hierarchy_get(tree, sibling);
        if (!links || !entity_handle_is_valid(parent) || !entity_handle_equals(links->parent, parent)) {
            PRINT_ERROR("An entity can't be put before one that isn't a child of its new parent.");
            return false;
        }
        if (entity_handle_equals(sibling, entity)) return true;
    }
    for (u32 i = 0; i < 2; ++i) {
        ENTITY_HANDLE above = call->entities[i];
        while (entity_handle_is_valid(above)) {
            if (i == 1 && entity_handle_equals(above, entity)) {
                PRINT_ERROR("An entity can't be below itself.");
                return false;
            }
            if (yworld_has(world, above, tree->state->doomed)) return false;  // It is about to go.
            const HIERARCHY_COMP* links = hierarchy_get(tree, above);
            above = links ? links->parent : ENTITY_HANDLE_INVALID;
        }
    }
    if (!entity_handle_is_valid(parent) && !yworld_has(world, entity, tree->hierarchy)) return true;
    if (!yworld_add(world, entity, tree->hierarchy, 0)) return false;
    if (entity_handle_is_valid(parent) && !yworld_add(world, parent, tree->hierarchy, 0)) return false;

    HIERARCHY_COMP* links = hierarchy_get(tree, entity);
    unlink_entity(tree, links);
    HIERARCHY_COMP* parent_links = hierarchy_get(tree, parent);
    if (parent_links) {
        links->parent = parent;
        links->next_sibling = sibling;
        HIERARCHY_COMP* next = hierarchy_get(tree, sibling);
        links->prev_sibling = next ? next->prev_sibling : parent_links->last_child;
        if (next) {
            next->prev_sibling = entity;
        } else {
            parent_links->last_child = entity;
        }
        HIERARCHY_COMP* prev = hierarchy_get(tree, links->prev_sibling);
        if (prev) {
            prev->next_sibling = entity;
        } else {
            parent_links->first_child = entity;
        }
    }
    if (links->depth != (parent_links ? parent_links->depth + 1 : 0)) depths_update(tree, entity);
    mark_dirty(tree, entity);
    return true;
}

static b8 parent_set(SCENE_TREE* tree, ENTITY_HANDLE entity, ENTITY_HANDLE parent, ENTITY_HANDLE sibling, b8 waits_for_flush) {
    if (!entity_handle_is_valid(entity)) return false;
    const YWORLD_CALL call = {.run = parent_change, .context = tree, .entities = {entity, parent, sibling}};
    return yworld_call(tree->world, &call, waits_for_flush);
}

b8 scene_tree_parent_set(SCENE_TREE* tree, ENTITY_HANDLE entity, ENTITY_HANDLE parent) {
    return parent_set(tree, entity, parent, ENTITY_HANDLE_INVALID, false);
}

b8 scene_tree_parent_set_before(SCENE_TREE* tree, ENTITY_HANDLE entity, ENTITY_HANDLE parent, ENTITY_HANDLE sibling) {
    return parent_set(tree, entity, parent, sibling, false);
}

b8 scene_tree_cmd_parent_set(SCENE_TREE* tree, ENTITY_HANDLE entity, ENTITY_HANDLE parent) {
    return parent_set(tree, entity, parent, ENTITY_HANDLE_INVALID, true);
}

ENTITY_HANDLE scene_tree_next(const SCENE_TREE* tree, ENTITY_HANDLE root, ENTITY_HANDLE entity) {
    const HIERARCHY_COMP* links = hierarchy_get(tree, entity);
    if (links && entity_handle_is_valid(links->first_child)) return links->first_child;
    while (links && !entity_handle_equals(entity, root)) {
        if (entity_handle_is_valid(links->next_sibling)) return links->next_sibling;
        entity = links->parent;
        links = hierarchy_get(tree, entity);
    }
    return ENTITY_HANDLE_INVALID;
}

// ---- Moving entities ----

// Scale, then rotation, then position, as transform_local_get does.
static inline void local_matrix(const TRANSFORM_COMP* transform, Matrice4* restrict out) {
    const Quaternion q = transform->rotation;
    const f32 length = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    const f32 x = q.x / length, y = q.y / length, z = q.z / length, w = q.w / length;
    const Vector3 s = transform->scale;
    f32* m = out->data;
    m[0] = s.x * (1.0f - 2.0f * y * y - 2.0f * z * z);
    m[1] = s.x * (2.0f * x * y + 2.0f * z * w);
    m[2] = s.x * (2.0f * x * z - 2.0f * y * w);
    m[3] = 0.0f;
    m[4] = s.y * (2.0f * x * y - 2.0f * z * w);
    m[5] = s.y * (1.0f - 2.0f * x * x - 2.0f * z * z);
    m[6] = s.y * (2.0f * y * z + 2.0f * x * w);
    m[7] = 0.0f;
    m[8] = s.z * (2.0f * x * z + 2.0f * y * w);
    m[9] = s.z * (2.0f * y * z - 2.0f * x * w);
    m[10] = s.z * (1.0f - 2.0f * x * x - 2.0f * y * y);
    m[11] = 0.0f;
    m[12] = transform->position.x;
    m[13] = transform->position.y;
    m[14] = transform->position.z;
    m[15] = 1.0f;
}

// Without the last column, which is always 0 0 0 1.
static inline void matrix_multiply(const Matrice4* restrict local, const Matrice4* restrict parent, Matrice4* restrict out) {
    const f32* p = parent->data;
    for (u32 row = 0; row < 4; ++row) {
        const f32* l = &local->data[row * 4];
        f32* o = &out->data[row * 4];
        for (u32 i = 0; i < 4; ++i) o[i] = l[0] * p[i] + l[1] * p[4 + i] + l[2] * p[8 + i] + l[3] * p[12 + i];
    }
}

// The arrays of the archetype that was used last: neighbours usually have the same one.
typedef struct COLUMNS {
    const ECS_ARCHETYPE* archetype;
    const ECS_COLUMN* transform;
    const ECS_COLUMN* world_transform;
    const ECS_COLUMN* hierarchy;
} COLUMNS;

static inline const ECS_SLOT* columns_find(const SCENE_TREE* tree, const ECS_STORAGE* storage, u32 index, COLUMNS* columns) {
    const ECS_SLOT* slot = ecs_slot_at(storage, index);
    const ECS_ARCHETYPE* archetype = storage->archetypes[slot->archetype];
    if (archetype != columns->archetype) {
        const ECS_COLUMN* drawn = ecs_column(archetype, tree->drawn_transform);
        *columns = (COLUMNS){
            .archetype = archetype,
            .transform = drawn ? drawn : ecs_column(archetype, tree->transform),
            .world_transform = ecs_column(archetype, tree->world_transform),
            .hierarchy = ecs_column(archetype, tree->hierarchy),
        };
    }
    return slot;
}

// The matrix of the nearest entity above that has one.
static const Matrice4* parent_matrix(const SCENE_TREE* tree, const ECS_STORAGE* storage, ENTITY_HANDLE parent, COLUMNS* columns) {
    while (entity_handle_is_valid(parent)) {
        const ECS_SLOT* slot = columns_find(tree, storage, parent.index, columns);
        if (columns->world_transform) return &((WORLD_TRANSFORM_COMP*)ecs_component_at(columns->archetype, columns->world_transform, slot->row))->matrix;
        parent = ((HIERARCHY_COMP*)ecs_component_at(columns->archetype, columns->hierarchy, slot->row))->parent;
    }
    return 0;
}

static b8 list_grow(ECS_STORAGE* storage, u32** list, u32 capacity, u32 new_capacity) {
    u32* grown = ecs_reallocate(&storage->memory, *list, capacity * sizeof(u32), new_capacity * sizeof(u32), sizeof(u32));
    if (!grown) {
        PRINT_ERROR("No memory for moving the entities of a scene tree. They move later.");
        return false;
    }
    *list = grown;
    return true;
}

static b8 levels_reserve(SCENE_TREE_STATE* state, ECS_STORAGE* storage, u32 count) {
    if (count <= state->level_capacity) return true;
    u32 capacity = state->level_capacity ? state->level_capacity : 32;
    while (capacity < count) capacity *= 2;
    if (!list_grow(storage, &state->level_ends, state->level_capacity, capacity)) return false;
    state->level_capacity = capacity;
    return true;
}

static b8 entities_reserve(SCENE_TREE_STATE* state, ECS_STORAGE* storage) {
    const u32 capacity = storage->page_capacity * ECS_PAGE_ENTITIES;
    if (capacity <= state->entity_capacity) return true;
    if (!list_grow(storage, &state->changed, state->entity_capacity, capacity)) return false;
    if (!list_grow(storage, &state->below, state->entity_capacity, capacity)) {
        // Both have to stay the same size.
        ecs_free(&storage->memory, state->changed, capacity * sizeof(u32));
        ecs_free(&storage->memory, state->below, state->entity_capacity * sizeof(u32));
        state->changed = state->below = 0;
        state->entity_capacity = 0;
        return false;
    }
    state->entity_capacity = capacity;
    return true;
}

// Adds and removes WorldTransform where Transform was. Both also set the dirty tag.
static void world_transforms_match(SCENE_TREE* tree) {
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->transform}, .without = {tree->world_transform}});
    while (yquery_next(&query)) {
        for (u32 i = 0; i < query.count; ++i) yworld_add(tree->world, query.entities[i], tree->world_transform, 0);
    }
    query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->world_transform}, .without = {tree->transform}});
    while (yquery_next(&query)) {
        for (u32 i = 0; i < query.count; ++i) yworld_remove(tree->world, query.entities[i], tree->world_transform);
    }
}

// Sorts the dirty entities of the tree into state->changed. Returns how many levels there are, 0 also without memory.
static u32 changed_collect(SCENE_TREE* tree, b8* out_ok) {
    SCENE_TREE_STATE* state = tree->state;
    ECS_STORAGE* storage = yworld_storage(tree->world);
    const YQUERY_DESC desc = {.with = {tree->dirty, tree->hierarchy}};
    u32 level_count = 0;
    *out_ok = true;
    YQUERY query = yquery_begin(tree->world, &desc);
    while (yquery_next(&query)) {
        const HIERARCHY_COMP* links = yquery_column(&query, tree->hierarchy);
        for (u32 i = 0; i < query.count; ++i) {
            if (links[i].depth >= level_count) {
                if (!levels_reserve(state, storage, links[i].depth + 1)) {
                    yquery_end(&query);
                    *out_ok = false;
                    return 0;
                }
                memset(state->level_ends + level_count, 0, (links[i].depth + 1 - level_count) * sizeof(u32));
                level_count = links[i].depth + 1;
            }
            ++state->level_ends[links[i].depth];
        }
    }
    if (!level_count) return 0;
    *out_ok = entities_reserve(state, storage);
    if (!*out_ok) return 0;

    // First where each level starts. Filling them moves that to the end.
    for (u32 i = 0, start = 0; i < level_count; ++i) {
        const u32 count = state->level_ends[i];
        state->level_ends[i] = start;
        start += count;
    }
    query = yquery_begin(tree->world, &desc);
    while (yquery_next(&query)) {
        const HIERARCHY_COMP* links = yquery_column(&query, tree->hierarchy);
        for (u32 i = 0; i < query.count; ++i) state->changed[state->level_ends[links[i].depth]++] = query.entities[i].index;
    }
    return level_count;
}

typedef struct MOVING {
    const SCENE_TREE* tree;
    ECS_STORAGE* storage;
    u64* dirty;
    u32* below;
    u32 below_count;
    COLUMNS columns;
    COLUMNS parent_columns;
    ENTITY_HANDLE parent;  // Whose matrix this is: siblings are often next to each other.
    const Matrice4* parent_matrix;
} MOVING;

static void entity_move(MOVING* moving, u32 index) {
    const ECS_SLOT* slot = columns_find(moving->tree, moving->storage, index, &moving->columns);
    const COLUMNS* columns = &moving->columns;
    const HIERARCHY_COMP* links = ecs_component_at(columns->archetype, columns->hierarchy, slot->row);
    if (columns->world_transform) {
        const TRANSFORM_COMP* transform = ecs_component_at(columns->archetype, columns->transform, slot->row);
        Matrice4* matrix = &((WORLD_TRANSFORM_COMP*)ecs_component_at(columns->archetype, columns->world_transform, slot->row))->matrix;
        if (!entity_handle_equals(links->parent, moving->parent)) {
            moving->parent = links->parent;
            moving->parent_matrix = parent_matrix(moving->tree, moving->storage, links->parent, &moving->parent_columns);
        }
        if (moving->parent_matrix) {
            Matrice4 local;
            local_matrix(transform, &local);
            matrix_multiply(&local, moving->parent_matrix, matrix);
        } else {
            local_matrix(transform, matrix);
        }
    }
    // Everything below moves too, but only once.
    for (ENTITY_HANDLE child = links->first_child; entity_handle_is_valid(child);) {
        u64* word = &moving->dirty[child.index / 64];
        const u64 bit = 1ULL << (child.index % 64);
        if (!(*word & bit)) {
            *word |= bit;
            moving->below[moving->below_count++] = child.index;
        }
        COLUMNS* child_columns = &moving->parent_columns;
        const ECS_SLOT* child_slot = columns_find(moving->tree, moving->storage, child.index, child_columns);
        child = ((const HIERARCHY_COMP*)ecs_component_at(child_columns->archetype, child_columns->hierarchy, child_slot->row))->next_sibling;
    }
}

typedef struct PARALLEL_TREE_CTX {
    SCENE_TREE* tree;
    ECS_STORAGE* storage;
    b8 mark_descendants;
} PARALLEL_TREE_CTX;

static void flat_transforms_chunk(YQUERY_CHUNK* chunk, void* user_data) {
    const SCENE_TREE* tree = user_data;
    const TRANSFORM_COMP* transforms = yquery_chunk_column_read(chunk, tree->drawn_transform);
    if (!transforms) transforms = yquery_chunk_column_read(chunk, tree->transform);
    WORLD_TRANSFORM_COMP* matrices = yquery_chunk_column_write(chunk, tree->world_transform);
    for (u32 i = 0; i < chunk->count; ++i) local_matrix(&transforms[i], &matrices[i].matrix);
}

static b8 is_minimal_dirty_root(const SCENE_TREE* tree, const ECS_STORAGE* storage, ENTITY_HANDLE parent) {
    COLUMNS columns = {0};
    while (entity_handle_is_valid(parent)) {
        if (ecs_tag_has(storage, tree->dirty, parent.index)) return false;
        const ECS_SLOT* slot = columns_find(tree, storage, parent.index, &columns);
        parent = ((const HIERARCHY_COMP*)ecs_component_at(columns.archetype, columns.hierarchy, slot->row))->parent;
    }
    return true;
}

static void subtree_transforms_chunk(YQUERY_CHUNK* chunk, void* user_data) {
    const PARALLEL_TREE_CTX* ctx = user_data;
    const SCENE_TREE* tree = ctx->tree;
    const ECS_STORAGE* storage = ctx->storage;
    const HIERARCHY_COMP* root_links_col = yquery_chunk_column_read(chunk, tree->hierarchy);
    COLUMNS columns = {0};
    COLUMNS parent_columns = {0};
    ENTITY_HANDLE cached_parent = ENTITY_HANDLE_INVALID;
    const Matrice4* cached_parent_matrix = 0;

    for (u32 i = 0; i < chunk->count; ++i) {
        if (!is_minimal_dirty_root(tree, storage, root_links_col[i].parent)) continue;
        const ENTITY_HANDLE root = chunk->entities[i];
        ENTITY_HANDLE cur = root;
        for (;;) {
            const ECS_SLOT* slot = columns_find(tree, storage, cur.index, &columns);
            const HIERARCHY_COMP* links = ecs_component_at(columns.archetype, columns.hierarchy, slot->row);
            if (cur.index != root.index && ctx->mark_descendants && !ecs_tag_has(storage, tree->dirty, cur.index)) {
                yworld_add(tree->world, cur, tree->dirty, 0);
            }
            if (columns.world_transform) {
                const TRANSFORM_COMP* transform = ecs_component_at(columns.archetype, columns.transform, slot->row);
                Matrice4* matrix = &((WORLD_TRANSFORM_COMP*)ecs_component_at(columns.archetype, columns.world_transform, slot->row))->matrix;
                if (!entity_handle_equals(links->parent, cached_parent)) {
                    cached_parent = links->parent;
                    cached_parent_matrix = parent_matrix(tree, storage, links->parent, &parent_columns);
                }
                if (cached_parent_matrix) {
                    Matrice4 local;
                    local_matrix(transform, &local);
                    matrix_multiply(&local, cached_parent_matrix, matrix);
                } else {
                    local_matrix(transform, matrix);
                }
            }
            if (entity_handle_is_valid(links->first_child)) {
                cur = links->first_child;
                continue;
            }
            while (!entity_handle_equals(cur, root)) {
                if (entity_handle_is_valid(links->next_sibling)) {
                    cur = links->next_sibling;
                    break;
                }
                cur = links->parent;
                slot = columns_find(tree, storage, cur.index, &columns);
                links = ecs_component_at(columns.archetype, columns.hierarchy, slot->row);
            }
            if (entity_handle_equals(cur, root)) break;
        }
    }
}

Matrice4 transform_comp_matrix(const TRANSFORM_COMP* transform) {
    Matrice4 matrix;
    local_matrix(transform, &matrix);
    return matrix;
}

b8 scene_tree_matrix_get(const SCENE_TREE* tree, ENTITY_HANDLE entity, b8 is_drawn, Matrice4* out_matrix) {
    if (!yworld_is_alive(tree->world, entity)) return false;
    b8 has_any = false;
    while (entity_handle_is_valid(entity)) {
        const TRANSFORM_COMP* transform = is_drawn ? yworld_get(tree->world, entity, tree->drawn_transform) : 0;
        if (!transform) transform = yworld_get(tree->world, entity, tree->transform);
        if (transform) {
            Matrice4 local, below = *out_matrix;
            local_matrix(transform, has_any ? &local : out_matrix);
            if (has_any) matrix_multiply(&below, &local, out_matrix);
            has_any = true;
        }
        const HIERARCHY_COMP* links = hierarchy_get(tree, entity);
        entity = links ? links->parent : ENTITY_HANDLE_INVALID;
    }
    if (!has_any) *out_matrix = Matrice4_identity();
    return true;
}

b8 scene_tree_world_matrix_get(const SCENE_TREE* tree, ENTITY_HANDLE entity, Matrice4* out_matrix) {
    return scene_tree_matrix_get(tree, entity, false, out_matrix);
}

void scene_tree_entity_world_override(SCENE_TREE* tree, ENTITY_HANDLE entity, const Matrice4* world_matrix) {
    if (!tree || !world_matrix || !yworld_is_alive(tree->world, entity)) return;
    WORLD_TRANSFORM_COMP* wt = yworld_get(tree->world, entity, tree->world_transform);
    if (wt) wt->matrix = *world_matrix;
    scene_sync_entity_matrix_set(&tree->state->sync, tree, entity, world_matrix);

    // Propagate down descendants using their local Transforms and parent WorldTransform.
    for (ENTITY_HANDLE cur = scene_tree_next(tree, entity, entity); entity_handle_is_valid(cur); cur = scene_tree_next(tree, entity, cur)) {
        const HIERARCHY_COMP* links = yworld_get(tree->world, cur, tree->hierarchy);
        const TRANSFORM_COMP* tr = yworld_get(tree->world, cur, tree->transform);
        WORLD_TRANSFORM_COMP* cwt = yworld_get(tree->world, cur, tree->world_transform);
        if (!links || !tr || !cwt) continue;
        const WORLD_TRANSFORM_COMP* pwt = yworld_get(tree->world, links->parent, tree->world_transform);
        Matrice4 local;
        local_matrix(tr, &local);
        if (pwt) matrix_multiply(&local, &pwt->matrix, &cwt->matrix);
        else cwt->matrix = local;
        scene_sync_entity_matrix_set(&tree->state->sync, tree, cur, &cwt->matrix);
    }
}

// The physics look at what others changed, and only at that. What they changed themselves is only for drawing.
static void physics_marks_take(const SCENE_TREE* tree) {
    ECS_STORAGE* storage = yworld_storage(tree->world);
    u64* dirty = storage->tags[tree->dirty].bits;
    u64* unseen = storage->tags[tree->unseen].bits;
    u64* moved = storage->tags[tree->moved].bits;
    for (u32 i = 0; i < storage->page_count * ECS_PAGE_WORDS; ++i) {
        unseen[i] |= dirty[i];
        dirty[i] |= moved[i];
        moved[i] = 0;
    }
}

static b8 transforms_update(SCENE_TREE* tree) {
    world_transforms_match(tree);
    if (tree->physics) physics_marks_take(tree);

    if (!job_system_is_single_threaded() && job_system_worker_count() > 0U) {
        b8 ok = yworld_query_parallel(tree->world, &(YQUERY_PARALLEL_DESC){
            .query = {.with = {tree->dirty, tree->transform, tree->world_transform}, .without = {tree->hierarchy}},
            .reads = {tree->transform, tree->drawn_transform},
            .writes = {tree->world_transform},
        }, flat_transforms_chunk, tree);

        if (ok) {
            PARALLEL_TREE_CTX ctx = {
                .tree = tree,
                .storage = yworld_storage(tree->world),
                .mark_descendants = tree->state->sync.render_scene != 0 || tree->state->sync.camera != 0,
            };
            ok = yworld_query_parallel(tree->world, &(YQUERY_PARALLEL_DESC){
                .query = {.with = {tree->dirty, tree->hierarchy}},
                .reads = {tree->transform, tree->drawn_transform, tree->hierarchy},
                .writes = {tree->world_transform},
            }, subtree_transforms_chunk, &ctx);
        }
        return ok;
    }

    // Entities outside the tree.
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->dirty, tree->transform, tree->world_transform}, .without = {tree->hierarchy}});
    while (yquery_next(&query)) {
        const TRANSFORM_COMP* transforms = yquery_column(&query, tree->drawn_transform);
        if (!transforms) transforms = yquery_column(&query, tree->transform);
        WORLD_TRANSFORM_COMP* matrices = yquery_column(&query, tree->world_transform);
        for (u32 i = 0; i < query.count; ++i) local_matrix(&transforms[i], &matrices[i].matrix);
    }

    b8 ok;
    const u32 level_count = changed_collect(tree, &ok);
    SCENE_TREE_STATE* state = tree->state;
    ECS_STORAGE* storage = yworld_storage(tree->world);
    MOVING moving = {.tree = tree, .storage = storage, .dirty = storage->tags[tree->dirty].bits, .below = state->below};
    u32 changed = 0, below = 0;
    for (u32 level = 0; level < level_count; ++level) {
        while (changed < state->level_ends[level]) entity_move(&moving, state->changed[changed++]);
        // All of them, so that whatever is above the next level's is in place.
        while (below < moving.below_count) entity_move(&moving, state->below[below++]);
    }
    return ok;
}

void scene_tree_update(SCENE_TREE* tree) {
    if (yworld_is_busy(tree->world)) {
        PRINT_ERROR("scene_tree_update was called while a query runs, or in a component's init or drop.");
        return;
    }
    if (!transforms_update(tree)) return;
    scene_sync_update(&tree->state->sync, tree);
    yworld_tag_clear(tree->world, tree->dirty);
}

void scene_tree_off_set(SCENE_TREE* tree, ENTITY_HANDLE entity, b8 is_off) {
    YWORLD* world = tree->world;
    if (!yworld_is_alive(world, entity) || yworld_has(world, entity, tree->off) == is_off) return;
    if (is_off) yworld_add(world, entity, tree->off, 0);
    else yworld_remove(world, entity, tree->off);
    // So that all of it is looked at again.
    for (ENTITY_HANDLE below = entity; entity_handle_is_valid(below); below = scene_tree_next(tree, entity, below)) yworld_add(world, below, tree->dirty, 0);
}

b8 scene_tree_is_off(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    while (entity_handle_is_valid(entity)) {
        if (yworld_has(tree->world, entity, tree->off)) return true;
        const HIERARCHY_COMP* links = yworld_get(tree->world, entity, tree->hierarchy);
        entity = links ? links->parent : ENTITY_HANDLE_INVALID;
    }
    return false;
}

RENDER_INSTANCE_HANDLE scene_tree_render_instance_get(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    return scene_sync_instance_get(&tree->state->sync, tree, entity);
}

void scene_tree_material_preview(SCENE_TREE* tree, ENTITY_HANDLE entity, yname slot, ASSET_ID material) {
    scene_sync_material_preview(&tree->state->sync, tree, entity, slot, material);
}

ENTITY_HANDLE scene_tree_entity_from_instance(const SCENE_TREE* tree, RENDER_INSTANCE_HANDLE instance) {
    return scene_sync_entity_from_instance(&tree->state->sync, tree, instance);
}

// ---- Creating and destroying ----

static b8 components_register(SCENE_TREE* tree) {
    YWORLD* world = tree->world;
    // These two first: the others' functions use them. Types without properties are made while the program runs.
    tree->dirty = yworld_component_register(world, &COMPONENT_DESC_SPARSE_TAG(Dirty));
    tree->state->doomed = yworld_component_register(world, &COMPONENT_DESC_SPARSE_TAG(Doomed));
    if (!tree->dirty || !tree->state->doomed) return false;
#define REGISTER(field, component_name, type, ...)                                                                         \
    tree->field = yworld_component_register(world, &(COMPONENT_DESC){.name = component_name, .size = sizeof(type), .alignment = _Alignof(type), \
                                                                     .user_data = tree, __VA_ARGS__});                      \
    if (!tree->field) return false
    REGISTER(transform, "Transform", TRANSFORM_COMP, .description = YHELP("Where an entity is, how it is turned and how large it is, relative to its parent. Without one, an entity isn't drawn."), .properties = builtin_properties.transform, .drop = component_changed, .changed = component_changed);
    REGISTER(world_transform, "WorldTransform", WORLD_TRANSFORM_COMP, .init = world_transform_init);
    REGISTER(hierarchy, "Hierarchy", HIERARCHY_COMP, .drop = hierarchy_drop);
    REGISTER(name, "Name", NAME_COMP, .description = YHELP("What people call the entity. Several entities can have the same name."), .properties = builtin_properties.name);
    REGISTER(mesh_instance, "MeshInstance", MESH_INSTANCE_COMP, .description = YHELP("Shows a model where the entity is. It needs a Transform."), .properties = builtin_properties.mesh_instance, .drop = component_changed, .changed = component_changed);
    REGISTER(directional_light, "DirectionalLight", DIRECTIONAL_LIGHT_COMP, .description = YHELP("The sun: light from one direction, the same everywhere. It shines along the entity's -Z axis, so turn the entity to turn the light. If there are several, only one is used."), .properties = builtin_properties.directional_light, .drop = component_changed, .changed = component_changed);
    REGISTER(point_light, "PointLight", POINT_LIGHT_COMP, .description = YHELP("Shines in all directions from where the entity is, like a lamp."), .properties = builtin_properties.point_light, .drop = component_changed, .changed = component_changed);
    REGISTER(camera, "Camera", CAMERA_COMP, .description = YHELP("What the player sees. It looks along the entity's -Z axis. If several are active, only one is used."), .properties = builtin_properties.camera, .drop = component_changed, .changed = component_changed);
    REGISTER(sky, "Sky", SKY_COMP, .description = YHELP("What is behind everything, and the light that comes from it. It needs no Transform. If there are several, only one is used."), .properties = builtin_properties.sky);
    REGISTER(surroundings, "Surroundings", SURROUNDINGS_COMP, .description = YHELP("The light and the sky around this scene when it is opened by itself, in the editor or to play it. Only on a scene's first entity. When the scene is put into another one, it does nothing."), .properties = builtin_properties.surroundings);
    REGISTER(picture_effect, "PictureEffect", PICTURE_EFFECT_COMP, .description = YHELP("Changes the whole picture, such as fog or everything in gray, with a material whose shader has a picture(). The UI stays as it is. It needs no Transform."), .properties = builtin_properties.picture_effect);
    REGISTER(mesh_materials, "MeshMaterials", MESH_MATERIALS_COMP, .description = YHELP("Other materials for single parts of the entity's MeshInstance. The editor adds it when a material is dropped on a part of a model."), .properties = builtin_properties.mesh_materials, .drop = component_changed, .changed = component_changed);
    REGISTER(rigid_body, "RigidBody", RIGID_BODY_COMP, .description = YHELP("Makes the entity fall, push and be pushed while the game runs. It needs a Transform and a Collider, on the entity or below it."), .properties = builtin_properties.rigid_body, .drop = component_changed, .changed = component_changed);
    REGISTER(collider, "Collider", COLLIDER_COMP, .description = YHELP("The shape that others bump into. It belongs to the nearest RigidBody or TriggerArea on the entity or above it. Without one, it stands still, such as a floor or a wall."), .properties = builtin_properties.collider, .drop = component_changed, .changed = component_changed);
    REGISTER(trigger_area, "TriggerArea", TRIGGER_AREA_COMP, .description = YHELP("Tells the game's code which bodies come in and go out, such as at a door or in water. It needs a Collider for its shape, but nothing bumps into it."), .properties = builtin_properties.trigger_area, .drop = component_changed, .changed = component_changed);
    REGISTER(character_controller, "CharacterController", CHARACTER_CONTROLLER_COMP, .description = YHELP("Somebody who walks, such as a player or an enemy: up stairs and slopes, along walls and on moving platforms. The game's code says how fast. It needs a Transform, and no RigidBody or Collider: its shape is a capsule."), .properties = builtin_properties.character_controller, .drop = component_changed, .changed = component_changed);
    REGISTER(audio_source, "AudioSource", AUDIO_SOURCE_COMP, .description = YHELP("A sound that comes from where the entity is, or music that is the same everywhere. It plays at the start, or when the game's code says so. The camera hears it, or an AudioListener."), .properties = builtin_properties.audio_source);
    REGISTER(audio_listener, "AudioListener", AUDIO_LISTENER_COMP, .description = YHELP("Hears in place of the camera, such as a character that the camera looks at from far away. A scene without one is fine: then the camera hears."), .properties = builtin_properties.audio_listener);
    REGISTER(animator, "Animator", ANIMATOR_COMP, .description = YHELP("Plays the animations of the entity's MeshInstance, such as those of a character from a glTF file: one at the start, and others when the game's code says so."), .properties = builtin_properties.animator);
    REGISTER(joint_attachment, "JointAttachment", JOINT_ATTACHMENT_COMP, .description = YHELP("Rigidly attaches this entity (and its subtree) to a socket or joint of a target entity's skeleton."), .properties = builtin_properties.joint_attachment);
    REGISTER(timeline_player, "TimelinePlayer", TIMELINE_PLAYER_COMP, .description = YHELP("Plays a .y_anim timeline clip driving reflected component properties and events on this entity or its subtree."), .properties = builtin_properties.timeline_player);
    REGISTER(text, "Text", TEXT_COMP, .description = YHELP("Letters in the world, such as on a sign. They look along the entity's +Z axis. It needs a Transform."), .properties = builtin_properties.text, .drop = component_changed, .changed = component_changed);
    REGISTER(area_switch, "AreaSwitch", AREA_SWITCH_COMP, .description = YHELP("Switches entities on or off when a character comes near, such as the light in a room. It needs a TriggerArea and a Collider on the same entity. What is off isn't drawn, gives no light, changes no picture and plays no animation. In a scene without a CharacterController everything is on. In the editor too, but an effect over the whole picture only while its camera is in the area."), .properties = builtin_properties.area_switch);
    REGISTER(drawn_transform, "DrawnTransform", TRANSFORM_COMP, .drop = component_changed);
    REGISTER(physics_body, "PhysicsBody", PHYSICS_LINK_COMP);
    REGISTER(physics_collider, "PhysicsCollider", PHYSICS_LINK_COMP);
#undef REGISTER
    tree->script = script_components_register(world);
    if (tree->script == COMPONENT_ID_INVALID) return false;
    tree->unseen = yworld_component_register(world, &COMPONENT_DESC_SPARSE_TAG(Unseen));
    tree->moved = yworld_component_register(world, &COMPONENT_DESC_SPARSE_TAG(Moved));
    tree->audio_seen = yworld_component_register(world, &COMPONENT_DESC_SPARSE_TAG(AudioSeen));
    tree->off = yworld_component_register(world, &COMPONENT_DESC_SPARSE_TAG(Off));
    tree->switched_off = yworld_component_register(world, &COMPONENT_DESC_SPARSE_TAG(SwitchedOff));
    if (!tree->unseen || !tree->moved || !tree->audio_seen || !tree->off || !tree->switched_off) return false;
    return true;
}

SCENE_TREE* scene_tree_create(const SCENE_TREE_CONFIG* config) {
    ALLOCATOR allocator = config ? config->allocator : (ALLOCATOR){0};
    TREE_BLOCK* block = allocator_allocate(&allocator, sizeof(TREE_BLOCK), _Alignof(TREE_BLOCK), MEMORY_TAG_SCENE);
    if (!block) return 0;
    *block = (TREE_BLOCK){.tree = {.state = &block->state}, .state = {.allocator = allocator}};
    SCENE_TREE* tree = &block->tree;
    if (config) {
        tree->state->sync.render_scene = render_scene_has_gpu(config->render_scene) ? config->render_scene : 0;
        tree->state->sync.camera = config->camera;
    }
    tree->world = yworld_create(&(YWORLD_CONFIG){.allocator = allocator});
    if (tree->world && components_register(tree) && scene_sync_create(&tree->state->sync, tree) && scene_sources_create(tree)) {
        tree->engine_component_count = yworld_component_count(tree->world);
        return tree;
    }
    scene_tree_destroy(tree);
    return 0;
}

void scene_tree_destroy(SCENE_TREE* tree) {
    if (!tree) return;
    if (tree->physics) {
        PRINT_ERROR("scene_tree_destroy was called before scene_physics_destroy. The tree stays.");
        return;
    }
    if (tree->animation) {
        PRINT_ERROR("scene_tree_destroy was called before scene_animation_destroy. The tree stays.");
        return;
    }
    SCENE_TREE_STATE* state = tree->state;
    if (tree->undo && !yworld_is_busy(tree->world)) scene_undo_destroy(tree->undo);
    if (tree->world) {
        if (yworld_is_busy(tree->world)) {
            PRINT_ERROR("scene_tree_destroy was called while a query runs, or in a component's init or drop. The tree stays.");
            return;
        }
        ECS_MEMORY* memory = &yworld_storage(tree->world)->memory;
        ecs_free(memory, state->changed, state->entity_capacity * sizeof(u32));
        ecs_free(memory, state->below, state->entity_capacity * sizeof(u32));
        ecs_free(memory, state->level_ends, state->level_capacity * sizeof(u32));
        scene_sources_destroy(tree);
        yworld_destroy(tree->world);
    }
    scene_sync_destroy(&state->sync);
    ALLOCATOR allocator = state->allocator;
    allocator_free(&allocator, tree, sizeof(TREE_BLOCK));
}
