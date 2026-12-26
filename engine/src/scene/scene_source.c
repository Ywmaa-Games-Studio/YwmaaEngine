#include "scene_source.h"

#include "assets/asset_registry.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "io/filesystem.h"
#include "systems/resource_system.h"

#include <stdio.h>
#include <string.h>

static ECS_MEMORY* memory_of(const SCENE_TREE* tree) {
    return &yworld_storage(tree->world)->memory;
}

// ---- Memory that is given back at once ----

#define BLOCK_SIZE_MIN KIBIBYTES(1)
#define BLOCK_SIZE_MAX KIBIBYTES(256)
#define BLOCK_HEAD ((sizeof(SCENE_BLOCK) + 15) & ~15ULL)

void* scene_memory_get(SCENE_MEMORY* memory, u64 size, u64 alignment) {
    if (!alignment) alignment = 1;
    u64 gap = (0 - (u64)memory->next) & (alignment - 1);
    if (!memory->next || gap + size > memory->left) {
        memory->block_size = memory->block_size ? memory->block_size * 2 : BLOCK_SIZE_MIN;
        if (memory->block_size > BLOCK_SIZE_MAX) memory->block_size = BLOCK_SIZE_MAX;
        u64 block_size = BLOCK_HEAD + size + alignment;
        if (block_size < memory->block_size) block_size = memory->block_size;
        SCENE_BLOCK* block = memory->world ? ecs_allocate(memory->world, block_size, 16) : 0;
        const b8 is_engine = !block;
        if (is_engine) {
            memory->is_out |= memory->world != 0;
            block = yallocate_aligned(block_size, 16, MEMORY_TAG_SCENE);
        }
        *block = (SCENE_BLOCK){.next = memory->blocks, .size = block_size, .is_engine = is_engine};
        memory->blocks = block;
        memory->next = (u8*)block + BLOCK_HEAD;
        memory->left = block_size - BLOCK_HEAD;
        gap = (0 - (u64)memory->next) & (alignment - 1);
    }
    void* found = memory->next + gap;
    memory->next += gap + size;
    memory->left -= gap + size;
    memset(found, 0, size);
    return found;
}

void scene_memory_free(SCENE_MEMORY* memory) {
    for (SCENE_BLOCK* block = memory->blocks; block;) {
        SCENE_BLOCK* next = block->next;
        if (block->is_engine) {
            yfree(block);
        } else {
            ecs_free(memory->world, block, block->size);
        }
        block = next;
    }
    *memory = (SCENE_MEMORY){.world = memory->world};
}

// ---- Files ----

ASSET_ID scene_path_id(const char* path) {
    ASSET_INFO info;
    return resource_system_registry() && asset_registry_find(resource_system_registry(), path, "", &info) ? info.id : ASSET_ID_NONE;
}

SCENE_SOURCE* scene_source_get(SCENE_TREE* tree, const char* path, ASSET_ID id) {
    SCENE_SOURCES* sources = tree->scene_sources;
    for (SCENE_SOURCE* source = sources->first; source; source = source->next) {
        if (strcmp(source->path, path) != 0) continue;
        if (source->incomplete_in && source->incomplete_in != sources->load && !source->is_loading) {
            scene_source_forget(tree, path);
            break;
        }
        ++source->refs;
        return source;
    }
    const u32 path_size = (u32)strlen(path) + 1;
    SCENE_SOURCE* source = ecs_allocate(memory_of(tree), sizeof(SCENE_SOURCE), _Alignof(SCENE_SOURCE));
    char* own_path = source ? ecs_allocate(memory_of(tree), path_size, 1) : 0;
    if (!own_path) {
        ecs_free(memory_of(tree), source, sizeof(SCENE_SOURCE));
        return 0;
    }
    memcpy(own_path, path, path_size);
    const ASSET_FILE_TYPE* type = asset_file_type(path);
    *source = (SCENE_SOURCE){.next = sources->first, .refs = 2, .path = own_path, .path_size = path_size, .id = id, .is_kept = true,
        .is_model = type && type->type == ASSET_TYPE_MODEL, .memory = {.world = memory_of(tree)}};
    sources->first = source;
    return source;
}

static void used_release(SCENE_TREE* tree, SCENE_SOURCE** used, u32 count, u32 capacity) {
    for (u32 i = 0; i < count; ++i) scene_source_release(tree, used[i]);
    ecs_free(memory_of(tree), used, sizeof(SCENE_SOURCE*) * capacity);
}

void scene_source_release(SCENE_TREE* tree, SCENE_SOURCE* source) {
    if (!source || --source->refs) return;
    scene_memory_free(&source->memory);
    used_release(tree, source->used, source->used_count, source->used_capacity);
    ecs_free(memory_of(tree), source->bytes, source->bytes_size);
    ecs_free(memory_of(tree), (void*)source->path, source->path_size);
    ecs_free(memory_of(tree), source, sizeof(SCENE_SOURCE));
}

void scene_file_moved(SCENE_TREE* tree, const char* from, const char* to) {
    const u64 from_length = strlen(from), to_length = strlen(to);
    for (SCENE_SOURCE* source = tree->scene_sources->first; source; source = source->next) {
        if (strncmp(source->path, from, from_length) != 0 || (source->path[from_length] && source->path[from_length] != '/')) continue;
        const u64 rest = strlen(source->path + from_length) + 1;
        char* path = ecs_allocate(memory_of(tree), to_length + rest, 1);
        if (!path) return;  // the old one is only a worse name
        memcpy(path, to, to_length);
        memcpy(path + to_length, source->path + from_length, rest);
        ecs_free(memory_of(tree), (void*)source->path, source->path_size);
        source->path = path;
        source->path_size = (u32)(to_length + rest);
    }
}

b8 scene_source_uses(const SCENE_SOURCE* source, const char* path, ASSET_ID id) {
    if ((path && strcmp(source->path, path) == 0) || (asset_id_is_valid(id) && asset_id_equal(source->id, id))) return true;
    for (u32 i = 0; i < source->used_count; ++i) {
        if (scene_source_uses(source->used[i], path, id)) return true;
    }
    return false;
}

void scene_source_forget(SCENE_TREE* tree, const char* path) {
    SCENE_SOURCES* sources = tree->scene_sources;
    SCENE_SOURCE* gone = 0;
    for (SCENE_SOURCE** at = &sources->first; *at;) {
        SCENE_SOURCE* source = *at;
        if (source->is_loading || !scene_source_uses(source, path, ASSET_ID_NONE)) {
            at = &source->next;
            continue;
        }
        *at = source->next;
        source->next = gone;
        source->is_kept = false;
        gone = source;
    }
    while (gone) {
        SCENE_SOURCE* next = gone->next;
        gone->next = 0;
        scene_source_release(tree, gone);
        gone = next;
    }
}

// What a model looks like as a scene.
static YTEXT* model_document(const SCENE_SOURCE* source) {
    const char* name = source->path;
    for (const char* c = name; *c; ++c) {
        if (*c == '/' || *c == '\\' || *c == ':') name = c + 1;
    }
    char stem[128];
    snprintf(stem, sizeof(stem), "%s", name);
    char* dot = strrchr(stem, '.');
    if (dot) *dot = 0;
    YTEXT* text = ytext_create();
    ytext_set_id(text, ytext_root(text), "id", source->id);
    YTEXT_SECTION* section = ytext_section_add(text, "entity");
    ytext_set_string(text, &section->attributes, "id", "1");
    ytext_set_string(text, &section->attributes, "name", stem);
    ytext_set_table(text, &section->values, "Transform");
    ytext_set_asset(text, ytext_set_table(text, &section->values, "MeshInstance"), "mesh", source->id, source->path);
    return text;
}

static YTEXT* source_document(SCENE_TREE* tree, SCENE_SOURCE* source) {
    if (source->is_model) return asset_id_is_valid(source->id) ? model_document(source) : 0;
    if (source->bytes) return ytext_parse(source->bytes, source->bytes_size, source->path, false);
    u64 size = 0;
    char* bytes = filesystem_read_file(source->path, &size);
    if (!bytes) return 0;
    YTEXT* text = ytext_parse(bytes, size, source->path, false);
    if (text && size) {
        source->bytes = ecs_allocate(memory_of(tree), size, 1);
        source->bytes_size = size;
        if (source->bytes) {
            memcpy(source->bytes, bytes, size);
        } else {
            ytext_destroy(text);
            text = 0;
        }
    }
    yfree(bytes);
    return text;
}

b8 scene_source_ready(SCENE_TREE* tree, SCENE_SOURCE* source) {
    const u32 registrations = yworld_registration_count(tree->world);
    if (source->is_ready && source->registrations == registrations) return true;
    if (source->is_loading || source->failed_in == tree->scene_sources->load) return false;
    source->is_loading = true;
    source->is_ready = false;
    const b8 is_too_deep = tree->scene_sources->loading_count++ >= SCENE_MAX_DEPTH;
    scene_memory_free(&source->memory);
    source->proto = (PROTO){0};
    source->text = 0;
    // The files that it had, so that it stays the same scene. They are found there.
    SCENE_SOURCE** used = source->used;
    const u32 used_count = source->used_count, used_capacity = source->used_capacity;
    YTEXT* text = is_too_deep ? 0 : source_document(tree, source);
    source->is_ready = text && scene_source_make(tree, source, text, source->path);
    if (source->used != used) used_release(tree, used, used_count, used_capacity);
    if (text) ytext_destroy(text);
    source->registrations = registrations;
    source->is_loading = false;
    --tree->scene_sources->loading_count;
    if (!source->is_ready) {
        source->failed_in = tree->scene_sources->load;
        scene_memory_free(&source->memory);
        PRINT_ERROR("The scene '%s' can't be read.", source->path);
    }
    return source->is_ready;
}

// ---- Spawned scenes ----

SCENE_SCOPE* scene_scope_create(SCENE_TREE* tree, SCENE_SCOPE* parent, SCENE_SOURCE* source, ENTITY_HANDLE root) {
    SCENE_SCOPE* scope = ecs_allocate(memory_of(tree), sizeof(SCENE_SCOPE), _Alignof(SCENE_SCOPE));
    if (!scope) return 0;
    *scope = (SCENE_SCOPE){.parent = parent, .source = source, .root = root, .refs = 1, .serial = ++tree->scene_sources->serial,
        .type_count = yworld_component_count(tree->world), .id = source ? source->id : ASSET_ID_NONE};
    if (parent) ++parent->refs;
    if (source) ++source->refs;
    return scope;
}

void scene_scope_release(SCENE_TREE* tree, SCENE_SCOPE* scope) {
    while (scope && !--scope->refs) {
        SCENE_SCOPE* parent = scope->parent;
        scene_source_release(tree, scope->source);
        ecs_free(memory_of(tree), scope->text, scope->text_size);
        ecs_free(memory_of(tree), scope, sizeof(SCENE_SCOPE));
        scope = parent;
    }
}

void scene_scope_parent_set(SCENE_TREE* tree, SCENE_SCOPE* scope, SCENE_SCOPE* parent) {
    SCENE_SCOPE* old = scope->parent;
    if (parent) ++parent->refs;
    scope->parent = parent;
    scene_scope_release(tree, old);
}

void scene_scope_source_set(SCENE_TREE* tree, SCENE_SCOPE* scope, SCENE_SOURCE* source) {
    SCENE_SOURCE* old = scope->source;
    if (source) ++source->refs;
    scope->source = source;
    scene_source_release(tree, old);
}

static b8 is_model(const SCENE_SCOPE* scope) {
    return scope->source && scope->source->is_model;
}

SCENE_SCOPE* scene_scope_of_root(const SCENE_TREE* tree, ENTITY_HANDLE root) {
    const SCENE_ENTITY_COMP* entity = yworld_get(tree->world, root, tree->scene_entity);
    SCENE_SCOPE* found = 0;
    for (SCENE_SCOPE* scope = entity ? entity->scope : 0; scope; scope = scope->parent) {
        if (entity_handle_equals(scope->root, root) && !is_model(scope)) found = scope;
    }
    return found;
}

SCENE_ENTITY_COMP* scene_entity_ensure(SCENE_TREE* tree, ENTITY_HANDLE entity) {
    SCENE_ENTITY_COMP* found = yworld_get(tree->world, entity, tree->scene_entity);
    if (found) return found;
    if (!yworld_add(tree->world, entity, tree->scene_entity, &(SCENE_ENTITY_COMP){0})) return 0;
    return yworld_get(tree->world, entity, tree->scene_entity);
}

SCENE_SCOPE* scene_scope_of_root_ensure(SCENE_TREE* tree, ENTITY_HANDLE root) {
    SCENE_SCOPE* scope = scene_scope_of_root(tree, root);
    if (scope) return scope;
    SCENE_ENTITY_COMP* entity = scene_entity_ensure(tree, root);
    if (!entity) return 0;
    SCENE_SCOPE* model = entity->scope && is_model(entity->scope) && entity_handle_equals(entity->scope->root, root) ? entity->scope : 0;
    scope = scene_scope_create(tree, model ? model->parent : entity->scope, 0, root);
    if (!scope) return 0;
    // It has the same ID in both.
    scope->id_in_parent = model ? model->id_in_parent : entity->id;
    if (model) {
        scene_scope_parent_set(tree, model, scope);
    } else {
        scene_entity_scope_set(tree, entity, scope, entity->id);
    }
    scene_scope_release(tree, scope);
    return scope;
}

void scene_entity_scope_set(SCENE_TREE* tree, SCENE_ENTITY_COMP* entity, SCENE_SCOPE* scope, u32 id) {
    SCENE_SCOPE* old = entity->scope;
    if (scope) ++scope->refs;
    if (old && scope && entity->kept_serial == old->serial) entity->kept_serial = scope->serial;
    entity->scope = scope;
    entity->id = id;
    scene_scope_release(tree, old);
}

// ---- Which entity is which ----

static u64 key_start(u32 id) {
    return id ? mix(id) : 0;
}

static u64 key_up(u64 key, u32 id_in_parent) {
    if (!key || !id_in_parent) return 0;
    const u64 above = mix(key ^ (id_in_parent * 0x9E3779B97F4A7C15ULL));
    return above ? above : 1;
}

u64 scene_key_of_proto(const PROTO* proto, u32 place) {
    const PROTO_ENTITY* entity = &proto->entities[place];
    u64 key = key_start(entity->id);
    for (u32 i = entity->scope; i; i = proto->scopes[i].parent) {
        const PROTO_SCOPE* scope = &proto->scopes[i];
        key = scope->root == place ? key_start(scope->id_in_parent) : key_up(key, scope->id_in_parent);
    }
    return key;
}

u64 scene_key_of_entity(const SCENE_ENTITY_COMP* scene_entity, ENTITY_HANDLE entity, const SCENE_SCOPE* scope) {
    u64 key = key_start(scene_entity->id);
    for (const SCENE_SCOPE* at = scene_entity->scope; at != scope; at = at->parent) {
        if (!at) return 0;
        key = entity_handle_equals(at->root, entity) ? key_start(at->id_in_parent) : key_up(key, at->id_in_parent);
    }
    return key;
}

u64 scene_key_of_path(const char* path) {
    u32 ids[SCENE_MAX_DEPTH + 1];
    u32 count = 0;
    while (true) {
        const u64 length = strcspn(path, "/");
        char part[128];
        if (count > SCENE_MAX_DEPTH || length >= sizeof(part)) return 0;
        memcpy(part, path, length);
        part[length] = 0;
        ids[count++] = id_from_text(part);
        if (!path[length]) break;
        path += length + 1;
    }
    u64 key = key_start(ids[--count]);
    while (count) key = key_up(key, ids[--count]);
    return key;
}

u32 scene_proto_find(SCENE_SOURCE* source, u64 key) {
    PROTO* proto = &source->proto;
    if (!proto->places.capacity) {
        u32 capacity = 16;
        while (capacity < (proto->entity_count + 1) * 2) capacity *= 2;
        // It never has to grow.
        proto->places = (MAP){.pairs = scene_memory_get(&source->memory, sizeof(u64) * 2 * capacity, 8), .capacity = capacity};
        for (u32 i = 0; i < proto->entity_count; ++i) {
            const u64 own = scene_key_of_proto(proto, i);
            if (own && !map_get(&proto->places, own)) map_put(&proto->places, own, (u64)i + 1);
        }
    }
    return (u32)map_get(&proto->places, key) - 1;
}

void scene_path_of_proto(const PROTO* proto, u32 place, char out_path[SCENE_PATH_SIZE]) {
    u32 ids[SCENE_MAX_DEPTH + 1];
    u32 count = 0;
    ids[count++] = proto->entities[place].id;
    for (u32 i = proto->entities[place].scope; i; i = proto->scopes[i].parent) {
        if (proto->scopes[i].root == place) count = 0;
        if (count <= SCENE_MAX_DEPTH) ids[count++] = proto->scopes[i].id_in_parent;
    }
    u32 length = 0;
    while (count) length += (u32)snprintf(out_path + length, SCENE_PATH_SIZE - length, "%s%x", length ? "/" : "", ids[--count]);
}

const PROTO_COMPONENT* scene_proto_component(const PROTO_ENTITY* entity, COMPONENT_ID component) {
    for (u32 i = 0; i < entity->component_count; ++i) {
        if (entity->components[i].component == component) return &entity->components[i];
    }
    return 0;
}

// ---- An entity and everything below it, as one file ----

SCENE_DOCUMENT scene_document_begin(SCENE_TREE* tree, ENTITY_HANDLE root, SCENE_SCOPE* scope) {
    SCENE_DOCUMENT document = {.tree = tree, .root = root, .scope = scope, .stamp = ++tree->scene_sources->stamp};
    if (scope) {
        scope->stamp = document.stamp;
        scope->index = 0;
        scope->is_inside = true;
        scope->is_instance = false;
    }
    return document;
}

void scene_scope_look(SCENE_DOCUMENT* document, SCENE_SCOPE* scope) {
    if (scope->stamp == document->stamp) return;
    SCENE_TREE* tree = document->tree;
    scope->stamp = document->stamp;
    scope->index = ++document->scope_count;
    scope->instance = 0;
    // Not one that the document is in, even if its first entity has come here.
    b8 is_above = false;
    for (const SCENE_SCOPE* above = document->scope; above && !is_above; above = above->parent) is_above = above == scope;
    ENTITY_HANDLE at = !is_above && yworld_is_alive(tree->world, scope->root) ? scope->root : ENTITY_HANDLE_INVALID;
    while (entity_handle_is_valid(at) && !entity_handle_equals(at, document->root)) {
        const HIERARCHY_COMP* links = yworld_get(tree->world, at, tree->hierarchy);
        at = links ? links->parent : ENTITY_HANDLE_INVALID;
    }
    scope->is_inside = entity_handle_is_valid(at);
    SCENE_SOURCE* source = scope->is_inside ? scope->source : 0;
    scope->is_instance = source && (source->is_model || asset_id_equal(source->id, scope->id)) && scene_source_ready(tree, source);
    if (source && !source->is_ready) {
        PRINT_WARNING("The scene '%s' can't be referred to, because it can't be read. All of it is saved in the scene that it is in.", source->path);
    }
}

SCENE_PLACE scene_place_find(SCENE_DOCUMENT* document, const SCENE_ENTITY_COMP* scene_entity) {
    SCENE_PLACE place = {0};
    SCENE_SCOPE* scope = scene_entity ? scene_entity->scope : 0;
    for (; scope && scope != document->scope; scope = scope->parent) {
        scene_scope_look(document, scope);
        if (!scope->is_inside) continue;
        place.top = scope;
        if (scope->is_instance) place.instance = scope;
    }
    // Something above that isn't in the document has no part in it.
    if (scene_entity && scene_entity->scope == document->scope) {
        place.is_in_file = document->scope != 0;
    } else {
        place.is_in_file = document->scope && place.top && place.top->parent == document->scope;
    }
    return place;
}

// ---- Spawning ----

void scene_handles_visit_value(const YPROPERTY_DESC* property, void* value, void (*function)(ENTITY_HANDLE* handle, void* context), void* context) {
    if (property->type == YPROPERTY_TYPE_ENTITY_HANDLE) {
        function(value, context);
    } else if (property->type == YPROPERTY_TYPE_STRUCT) {
        scene_handles_visit(property->structure, value, function, context);
    } else if (property->type == YPROPERTY_TYPE_ARRAY || property->type == YPROPERTY_TYPE_LIST) {
        const E_YPROPERTY_TYPE type = property->element->type;
        if (type != YPROPERTY_TYPE_ENTITY_HANDLE && type != YPROPERTY_TYPE_STRUCT && type != YPROPERTY_TYPE_ARRAY && type != YPROPERTY_TYPE_LIST) return;
        const u32 count = yproperty_item_count(property, value);
        for (u32 i = 0; i < count; ++i) scene_handles_visit_value(property->element, (void*)yproperty_item(property, value, i), function, context);
    }
}

void scene_handles_visit(const YSTRUCT_DESC* desc, void* structure, void (*function)(ENTITY_HANDLE* handle, void* context), void* context) {
    for (u32 i = 0; i < desc->property_count; ++i) scene_handles_visit_value(&desc->properties[i], (u8*)structure + desc->properties[i].offset, function, context);
}

static b8 property_has_handles(const YPROPERTY_DESC* property) {
    switch (property->type) {
        case YPROPERTY_TYPE_ENTITY_HANDLE: return true;
        case YPROPERTY_TYPE_STRUCT: return scene_has_handles(property->structure);
        case YPROPERTY_TYPE_ARRAY:
        case YPROPERTY_TYPE_LIST: return property_has_handles(property->element);
        default: return false;
    }
}

b8 scene_has_handles(const YSTRUCT_DESC* desc) {
    for (u32 i = 0; i < desc->property_count; ++i) {
        if (property_has_handles(&desc->properties[i])) return true;
    }
    return false;
}

static void handle_resolve(ENTITY_HANDLE* handle, void* context) {
    if (entity_handle_is_valid(*handle)) *handle = ((const ENTITY_HANDLE*)context)[handle->index];
}

void scene_handles_resolve(const YSTRUCT_DESC* desc, void* structure, const ENTITY_HANDLE* entities) {
    scene_handles_visit(desc, structure, handle_resolve, (void*)entities);
}

static ENTITY_HANDLE proto_entity_spawn(SCENE_TREE* tree, const PROTO_ENTITY* entity, SCENE_SCOPE* scope, SCENE_SCOPE* file, b8 is_in_tree) {
    COMPONENT_VALUE values[YWORLD_MAX_COMPONENTS + 1];
    u32 count = 0;
    b8 has_transform = false;
    for (u32 i = 0; i < entity->component_count; ++i) {
        values[count++] = (COMPONENT_VALUE){entity->components[i].component, entity->components[i].value};
        has_transform |= entity->components[i].component == tree->transform;
    }
    // With these from the start, the entity doesn't have to move when they are needed.
    if (has_transform) values[count++] = (COMPONENT_VALUE){tree->world_transform, 0};
    if (is_in_tree) values[count++] = (COMPONENT_VALUE){tree->hierarchy, 0};
    SCENE_ENTITY_COMP scene_entity = {.id = entity->id, .scope = scope, .kept_serial = file->serial};
    if (entity->kept) {
        scene_entity.kept = ecs_allocate(memory_of(tree), entity->kept_size, 1);
        if (!scene_entity.kept) return ENTITY_HANDLE_INVALID;
        memcpy(scene_entity.kept, entity->kept, entity->kept_size);
        scene_entity.kept_size = entity->kept_size;
    }
    values[count++] = (COMPONENT_VALUE){tree->scene_entity, &scene_entity};
    const ENTITY_HANDLE spawned = yworld_spawn(tree->world, values, count);
    if (entity_handle_is_valid(spawned)) {
        ++scope->refs;
    } else {
        scene_kept_free(tree, &scene_entity);
    }
    return spawned;
}

b8 scene_proto_spawn(SCENE_TREE* tree, const PROTO* proto, ENTITY_HANDLE parent, ENTITY_HANDLE* entities, SCENE_SCOPE** scopes) {
    // What was there before.
    u8 few[256];
    const u32 count = proto->entity_count + proto->scope_count;
    u8* was_there = count <= sizeof(few) ? few : yallocate_aligned(count, 1, MEMORY_TAG_SCENE);
    u8* scope_was_there = was_there + proto->entity_count;
    for (u32 i = 0; i < proto->entity_count; ++i) was_there[i] = entity_handle_is_valid(entities[i]);
    for (u32 i = 0; i < proto->scope_count; ++i) scope_was_there[i] = scopes[i] != 0;

    b8 ok = true;
    for (u32 i = 0; i < proto->scope_count && ok; ++i) {
        if (scope_was_there[i]) continue;
        const PROTO_SCOPE* scope = &proto->scopes[i];
        scopes[i] = scene_scope_create(tree, i ? scopes[scope->parent] : 0, scope->source, ENTITY_HANDLE_INVALID);
        ok = scopes[i] != 0;
        if (!ok) break;
        scopes[i]->id = scope->asset;
        scopes[i]->id_in_parent = scope->id_in_parent;
    }
    const b8 is_in_tree = proto->entity_count > 1 || entity_handle_is_valid(parent);
    for (u32 i = 0; i < proto->entity_count && ok; ++i) {
        if (was_there[i]) continue;
        const PROTO_ENTITY* entity = &proto->entities[i];
        entities[i] = proto_entity_spawn(tree, entity, scopes[entity->scope], scopes[0], is_in_tree);
        const ENTITY_HANDLE above = i ? entities[entity->parent] : parent;
        ok = entity_handle_is_valid(entities[i]) && (!entity_handle_is_valid(above) || scene_tree_parent_set(tree, entities[i], above));
    }
    if (ok) {
        for (u32 i = 0; i < proto->scope_count; ++i) {
            if (!scope_was_there[i] && proto->scopes[i].root != NO_PLACE) scopes[i]->root = entities[proto->scopes[i].root];
        }
        for (u32 i = 0; i < proto->entity_count; ++i) {
            const PROTO_ENTITY* entity = &proto->entities[i];
            for (u32 k = 0; k < entity->component_count && !was_there[i]; ++k) {
                const PROTO_COMPONENT* component = &entity->components[k];
                if (!component->has_handles) continue;
                scene_handles_resolve(yworld_component_desc(tree->world, component->component)->properties, yworld_get(tree->world, entities[i], component->component), entities);
            }
        }
    } else {
        for (u32 i = proto->entity_count; i--;) {
            if (was_there[i]) continue;
            if (entity_handle_is_valid(entities[i])) yworld_despawn(tree->world, entities[i]);
            entities[i] = ENTITY_HANDLE_INVALID;
        }
        for (u32 i = 0; i < proto->scope_count; ++i) {
            if (scope_was_there[i]) continue;
            scene_scope_release(tree, scopes[i]);
            scopes[i] = 0;
        }
    }
    if (was_there != few) yfree(was_there);
    return ok;
}

static b8 can_spawn(const SCENE_TREE* tree, const char* source_name, ENTITY_HANDLE parent) {
    if (yworld_is_busy(tree->world)) {
        PRINT_ERROR("%s: a scene can't be loaded while a query runs, or in a component's init or drop.", source_name);
        return false;
    }
    if (entity_handle_is_valid(parent) && !yworld_is_alive(tree->world, parent)) {
        PRINT_ERROR("%s: the entity to put the scene below is gone.", source_name);
        return false;
    }
    return true;
}

static ENTITY_HANDLE copy_spawn(SCENE_TREE* tree, const SCENE_SOURCE* source, const char* source_name, ENTITY_HANDLE parent) {
    const PROTO* proto = &source->proto;
    ENTITY_HANDLE few_entities[64];
    SCENE_SCOPE* few_scopes[16];
    ENTITY_HANDLE* entities = proto->entity_count <= 64 ? few_entities : yallocate_aligned(sizeof(ENTITY_HANDLE) * proto->entity_count, 8, MEMORY_TAG_SCENE);
    SCENE_SCOPE** scopes = proto->scope_count <= 16 ? few_scopes : yallocate_aligned(sizeof(SCENE_SCOPE*) * proto->scope_count, 8, MEMORY_TAG_SCENE);
    memset(entities, 0, sizeof(ENTITY_HANDLE) * proto->entity_count);
    memset(scopes, 0, sizeof(SCENE_SCOPE*) * proto->scope_count);
    ENTITY_HANDLE root = ENTITY_HANDLE_INVALID;
    if (scene_proto_spawn(tree, proto, parent, entities, scopes)) {
        root = entities[0];
        if (!proto->scopes[0].source) {
            // Nobody else has the document.
            scopes[0]->text = ecs_allocate(memory_of(tree), source->text_size, 1);
            if (scopes[0]->text) {
                scopes[0]->text_size = source->text_size;
                memcpy(scopes[0]->text, source->text, source->text_size);
            } else {
                // One by one: removing children with their parent can need memory.
                for (u32 i = proto->entity_count; i--;) yworld_despawn(tree->world, entities[i]);
                root = ENTITY_HANDLE_INVALID;
            }
        }
        for (u32 i = 0; i < proto->scope_count; ++i) scene_scope_release(tree, scopes[i]);
    }
    if (!entity_handle_is_valid(root)) PRINT_ERROR("%s: there is no memory for this scene.", source_name);
    if (entities != few_entities) yfree(entities);
    if (scopes != few_scopes) yfree(scopes);
    return root;
}

ENTITY_HANDLE scene_source_spawn(SCENE_TREE* tree, SCENE_SOURCE* source, ENTITY_HANDLE parent) {
    if (!can_spawn(tree, source->path, parent) || !scene_source_ready(tree, source)) return ENTITY_HANDLE_INVALID;
    return copy_spawn(tree, source, source->path, parent);
}

ENTITY_HANDLE scene_text_spawn(SCENE_TREE* tree, YTEXT* text, const char* source_name, ENTITY_HANDLE parent) {
    if (!text) return ENTITY_HANDLE_INVALID;
    ENTITY_HANDLE root = ENTITY_HANDLE_INVALID;
    if (can_spawn(tree, source_name, parent)) {
        ++tree->scene_sources->load;
        SCENE_SOURCE source = {.path = 0};
        if (scene_source_make(tree, &source, text, source_name)) root = copy_spawn(tree, &source, source_name, parent);
        scene_memory_free(&source.memory);
        used_release(tree, source.used, source.used_count, source.used_capacity);
    }
    ytext_destroy(text);
    return root;
}

// ---- Kept texts ----

b8 scene_text_keep(SCENE_TREE* tree, const YTEXT* text, char** out_text, u32* out_size) {
    u64 length = 0;
    char* written = ytext_write(text, &length);
    *out_text = length < NO_PLACE ? ecs_allocate(memory_of(tree), length, 1) : 0;
    *out_size = (u32)length;
    if (*out_text) memcpy(*out_text, written, length);
    yfree(written);
    return *out_text != 0;
}

void scene_kept_free(SCENE_TREE* tree, SCENE_ENTITY_COMP* entity) {
    ecs_free(memory_of(tree), entity->kept, entity->kept_size);
    entity->kept = 0;
    entity->kept_size = 0;
}

// Everything of the engine that has no properties is made while the program runs.
b8 scene_component_is_in_files(const SCENE_TREE* tree, COMPONENT_ID component, const COMPONENT_DESC* desc) {
    if (!desc || desc->flags & COMP_FLAG_SPARSE_TAG) return false;
    return desc->properties || (desc->size == 0 && component > tree->engine_component_count);
}

// ---- For scene_tree.c ----

static void scene_entity_drop(void* components, u32 count, void* user_data) {
    SCENE_ENTITY_COMP* entities = components;
    for (u32 i = 0; i < count; ++i) {
        scene_kept_free(user_data, &entities[i]);
        scene_scope_release(user_data, entities[i].scope);
        entities[i].scope = 0;
    }
}

b8 scene_sources_create(SCENE_TREE* tree) {
    tree->scene_entity = yworld_component_register(tree->world, &(COMPONENT_DESC){.name = "SceneEntity", .size = sizeof(SCENE_ENTITY_COMP),
        .alignment = _Alignof(SCENE_ENTITY_COMP), .drop = scene_entity_drop, .user_data = tree});
    tree->scene_sources = ecs_allocate(memory_of(tree), sizeof(SCENE_SOURCES), _Alignof(SCENE_SOURCES));
    if (tree->scene_sources) *tree->scene_sources = (SCENE_SOURCES){.load = 1};
    return tree->scene_entity && tree->scene_sources;
}

void scene_sources_destroy(SCENE_TREE* tree) {
    if (!tree->scene_sources) return;
    while (tree->scene_sources->first) {
        SCENE_SOURCE* source = tree->scene_sources->first;
        tree->scene_sources->first = source->next;
        scene_source_release(tree, source);
    }
    ecs_free(memory_of(tree), tree->scene_sources, sizeof(SCENE_SOURCES));
    tree->scene_sources = 0;
}
