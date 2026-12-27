// Reads the document of a scene, and puts it together with the scenes that it refers to (scene_source.h).

#include "assets/asset_registry.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "scene_source.h"
#include "systems/resource_system.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define ENTITY_COUNT_MAX (1U << 24)

// What the file has for an entity that isn't there.
typedef struct LOST {
    const YTEXT_SECTION* section;
    struct LOST* next;
} LOST;

typedef struct KEPT {
    YTEXT_TABLE attributes;
    YTEXT_TABLE components;  // Whole ones.
    YTEXT_TABLE fields;      // Of components that are there: { Transform = { new_field = 1 } }
    YTEXT_TABLE overrides;   // The same with true for each field that was read. For components that were removed: false.
    YTEXT_TABLE override_attributes;
    LOST* lost;
    LOST* last_lost;
} KEPT;

typedef enum LIFE { LIFE_UNKNOWN, LIFE_ALIVE, LIFE_GONE } LIFE;

// An entity while the scene is put together, in the order of the file. The ones of an instance follow its first one, in
// their order. ENTITY_HANDLEs have places in this list.
typedef struct NODE {
    PROTO_COMPONENT* components;
    u32 component_count;
    u32 scope;
    u32 id;
    u32 first;               // Of the instance that it came with. Handles in values that aren't its own count from there.
    SCENE_SOURCE* instance;  // It is the first entity of this one.
    KEPT* kept;
    const YTEXT_SECTION* section;  // Of an entity of this file.
    u32 parent;
    u32 old_parent;  // Of an entity that this file puts elsewhere.
    u32 before;
    u32 first_child, last_child, next, prev;
    b8 has_own_list;     // Of components.
    b8 is_from_instance;  // And below the same parent there.
    b8 is_removed;
    b8 is_in_list;
    u8 visit;
    u8 life;
} NODE;

typedef struct READER {
    SCENE_TREE* tree;
    SCENE_SOURCE* source;
    YTEXT* text;
    const char* source_name;
    SCENE_MEMORY temporary;
    SCENE_SOURCE** hints;  // Files that were used before.
    u32 hint_count;
    MAP ids;  // From the file's own IDs to nodes + 1.
    NODE* nodes;
    u32 node_count;
    u32 node_capacity;
    PROTO_SCOPE* scopes;
    u32 scope_count;
    u32 scope_capacity;
    u32 root;
    const char* component;  // For messages.
    const char* entity;
    WARNINGS warnings;
    u8 has_handles[YWORLD_MAX_COMPONENTS + 1];  // 0: not looked at yet. 1: no. 2: yes.
} READER;

static void read_problem(READER* r, const char* field, const char* problem) {
    if (!is_first_time(&r->warnings, r->component, field, problem)) return;
    PRINT_WARNING("%s: %s%s%s of the entity '%s' %s", r->source_name, r->component, field[0] ? "." : "", field, r->entity, problem);
}

#define PROBLEM_KEPT "isn't understood. It stays in the file."
#define PROBLEM_LOST "isn't understood, and will be gone when the scene is saved."

// The first part of a path: "e5" of "e5/7/3".
static u32 node_find_first(const READER* r, const char* path) {
    char first[128];
    const u64 length = strcspn(path, "/");
    if (length >= sizeof(first)) return NO_PLACE;
    memcpy(first, path, length);
    first[length] = 0;
    return (u32)map_get(&r->ids, id_from_text(first)) - 1;
}

static u32 node_find(const READER* r, const char* path) {
    const u32 first = node_find_first(r, path);
    const char* rest = strchr(path, '/');
    if (first == NO_PLACE || !rest) return first;
    if (!r->nodes[first].instance) return NO_PLACE;
    const u32 place = scene_proto_find(r->nodes[first].instance, scene_key_of_path(rest + 1));
    return place == NO_PLACE || !place ? NO_PLACE : first + place;
}

// ---- Values ----

static b8 number_read(const YTEXT_VALUE* value, f64* out_number) {
    if (value->type == YTEXT_TYPE_FLOAT) {
        *out_number = value->real;
    } else if (value->type == YTEXT_TYPE_INT) {
        *out_number = value->is_large ? (f64)(u64)value->integer : (f64)value->integer;
    } else {
        return false;
    }
    return true;
}

static b8 floats_read(const YTEXT_VALUE* values, u32 count, f32* out_values) {
    f32 numbers[4];
    for (u32 i = 0; i < count; ++i) {
        f64 number;
        if (!number_read(&values[i], &number)) return false;
        numbers[i] = (f32)number;
        if (!isfinite(numbers[i])) return false;
    }
    memcpy(out_values, numbers, sizeof(f32) * count);
    return true;
}

static b8 integer_read(const YTEXT_VALUE* value, i64 min, i64 max, i64* out_number) {
    if (value->type != YTEXT_TYPE_INT || value->is_large || value->integer < min || value->integer > max) return false;
    *out_number = value->integer;
    return true;
}

// A name, or the number of a value that had no name when it was written.
static b8 enum_read(const YPROPERTY_DESC* property, const YTEXT_VALUE* value, i64* out_number) {
    if (value->type == YTEXT_TYPE_STRING) {
        const YENUM_VALUE* known = yproperty_value_find(property, yname_hash(value->string));
        if (known) *out_number = known->value;
        return known != 0;
    }
    if (value->type != YTEXT_TYPE_INT) return false;
    *out_number = value->integer;
    return true;
}

static b8 is_empty_text(const YTEXT_VALUE* value) {
    return value->type == YTEXT_TYPE_STRING && !value->string[0];
}

static void struct_read(READER* r, const YSTRUCT_DESC* desc, const YTEXT_TABLE* table, void* out_struct, YTEXT_TABLE* kept, YTEXT_TABLE* known);

static b8 items_read(READER* r, const YPROPERTY_DESC* property, const YTEXT_VALUE* value, void* out_value);

// Whether a list has an entity of another scene that isn't there. Then the file keeps all of it.
static b8 has_lost_entity(const READER* r, const YTEXT_VALUE* value) {
    if (value->type == YTEXT_TYPE_REFERENCE) return strcmp(value->reference.kind, "entity") == 0 && strchr(value->reference.name, '/') && node_find(r, value->reference.name) == NO_PLACE;
    if (value->type == YTEXT_TYPE_ARRAY) {
        for (u32 i = 0; i < value->count; ++i) {
            if (has_lost_entity(r, &value->items[i])) return true;
        }
    } else if (value->type == YTEXT_TYPE_TABLE) {
        for (u32 i = 0; i < value->table->count; ++i) {
            if (has_lost_entity(r, &value->table->entries[i].value)) return true;
        }
    }
    return false;
}

// False, and nothing written, if the value isn't understood. What isn't understood inside of it goes to `kept`, or is lost
// without one. `known` can be 0, and gets the fields of a struct that were.
static b8 value_read(READER* r, const YPROPERTY_DESC* property, const YTEXT_VALUE* value, void* out_value, YTEXT_TABLE* kept, YTEXT_TABLE* known) {
    void* structure = (u8*)out_value - property->offset;
    i64 integer;
    switch (property->type) {
        case YPROPERTY_TYPE_BOOL:
            if (value->type != YTEXT_TYPE_BOOL) return false;
            *(b8*)out_value = value->boolean;
            return true;
        case YPROPERTY_TYPE_I32:
            if (!integer_read(value, INT32_MIN, INT32_MAX, &integer)) return false;
            *(i32*)out_value = (i32)integer;
            return true;
        case YPROPERTY_TYPE_U32:
            if (!integer_read(value, 0, UINT32_MAX, &integer)) return false;
            *(u32*)out_value = (u32)integer;
            return true;
        case YPROPERTY_TYPE_I64: return integer_read(value, INT64_MIN, INT64_MAX, out_value);
        case YPROPERTY_TYPE_U64:
            if (value->type != YTEXT_TYPE_INT || (!value->is_large && value->integer < 0)) return false;
            *(u64*)out_value = (u64)value->integer;
            return true;
        case YPROPERTY_TYPE_F32: return floats_read(value, 1, out_value);
        case YPROPERTY_TYPE_F64: return number_read(value, out_value);
        case YPROPERTY_TYPE_VEC2:
        case YPROPERTY_TYPE_VEC3:
        case YPROPERTY_TYPE_VEC4:
        case YPROPERTY_TYPE_QUAT:
        case YPROPERTY_TYPE_COLOR:
            return value->type == YTEXT_TYPE_ARRAY && value->count == property->size / sizeof(f32) && floats_read(value->items, value->count, out_value);
        case YPROPERTY_TYPE_STRING:
            if (value->type != YTEXT_TYPE_STRING) return false;
            if (!yproperty_string_set(property, structure, value->string)) read_problem(r, property->name, "is too long. The rest is cut off.");
            return true;
        case YPROPERTY_TYPE_YNAME:
            if (value->type != YTEXT_TYPE_STRING) return false;
            *(yname*)out_value = yname_create(value->string);
            return true;
        case YPROPERTY_TYPE_ASSET_ID: {
            YTEXT_ASSET asset = {0};
            if (!is_empty_text(value)) {
                if (!ytext_value_asset(r->text, value, &asset)) return false;
                ASSET_INFO info;
                // Somebody wrote only the path.
                if (!asset_id_is_valid(asset.id)) {
                    if (!resource_system_registry() || !asset_registry_find(resource_system_registry(), asset.path, "", &info)) return false;
                    asset.id = info.id;
                }
            }
            *(ASSET_ID*)out_value = asset.id;
            return true;
        }
        case YPROPERTY_TYPE_ENTITY_HANDLE: {
            ENTITY_HANDLE entity = ENTITY_HANDLE_INVALID;
            if (!is_empty_text(value)) {
                if (value->type != YTEXT_TYPE_REFERENCE || strcmp(value->reference.kind, "entity") != 0) return false;
                const u32 node = node_find(r, value->reference.name);
                if (node != NO_PLACE) {
                    entity = (ENTITY_HANDLE){node, 1};
                } else if (strchr(value->reference.name, '/')) {
                    return false;  // In a scene that can't be read, or that has changed.
                } else {
                    read_problem(r, property->name, "refers to an entity that isn't in the file.");
                }
            }
            *(ENTITY_HANDLE*)out_value = entity;
            return true;
        }
        case YPROPERTY_TYPE_ENUM:
            if (!enum_read(property, value, &integer)) return false;
            yproperty_number_set(property, structure, integer);
            return true;
        case YPROPERTY_TYPE_FLAGS: {
            if (value->type != YTEXT_TYPE_ARRAY) return false;
            i64 bits = 0;
            for (u32 i = 0; i < value->count; ++i) {
                if (!enum_read(property, &value->items[i], &integer)) return false;
                bits |= integer;
            }
            yproperty_number_set(property, structure, bits);
            return true;
        }
        case YPROPERTY_TYPE_STRUCT:
            if (value->type != YTEXT_TYPE_TABLE) return false;
            struct_read(r, property->structure, value->table, out_value, kept, known);
            return true;
        case YPROPERTY_TYPE_ARRAY:
        case YPROPERTY_TYPE_LIST: return value->type == YTEXT_TYPE_ARRAY && !has_lost_entity(r, value) && items_read(r, property, value, out_value);
        case YPROPERTY_TYPE_NONE:
        case YPROPERTY_TYPE_COUNT: break;
    }
    return false;
}

static b8 items_read(READER* r, const YPROPERTY_DESC* property, const YTEXT_VALUE* value, void* out_value) {
    const YPROPERTY_DESC* element = property->element;
    const u32 capacity = yproperty_item_capacity(property);
    if (value->count > capacity) read_problem(r, property->name, "has too many items. The last ones are left out.");
    const u32 count = value->count < capacity ? value->count : capacity;
    if (property->type == YPROPERTY_TYPE_LIST) {
        memset((void*)yproperty_item(property, out_value, 0), 0, (size_t)capacity * element->size);
        *(u32*)((u8*)out_value + property->count_offset) = count;
    }
    for (u32 i = 0; i < count; ++i) {
        void* item = (void*)yproperty_item(property, out_value, i);
        if (element->type == YPROPERTY_TYPE_STRUCT) memcpy(item, element->structure->default_value, element->structure->size);
        if (!value_read(r, element, &value->items[i], item, 0, 0)) read_problem(r, property->name, "has an item that " PROBLEM_LOST);
    }
    return true;
}

// The struct has its defaults, or the values of the scene that it comes from, already.
static void struct_read(READER* r, const YSTRUCT_DESC* desc, const YTEXT_TABLE* table, void* out_struct, YTEXT_TABLE* kept, YTEXT_TABLE* known) {
    for (u32 i = 0; i < table->count; ++i) {
        const YTEXT_ENTRY* entry = &table->entries[i];
        const YPROPERTY_DESC* property = ystruct_property_find(desc, yname_hash(entry->key));
        if (property && property->flags & YPROP_SERIALIZE) {
            // With the old and the new name in a file, the new one counts.
            if (strcmp(entry->key, property->name) != 0 && ytext_get(table, property->name)) continue;
            YTEXT_TABLE inner = {0}, inner_known = {0};
            if (value_read(r, property, &entry->value, (u8*)out_struct + property->offset, kept ? &inner : 0, known ? &inner_known : 0)) {
                if (inner.count) *ytext_set_table(r->text, kept, property->name) = inner;
                if (known && property->type == YPROPERTY_TYPE_STRUCT) {
                    *ytext_set_table(r->text, known, property->name) = inner_known;
                } else if (known) {
                    ytext_set_b8(r->text, known, property->name, true);
                }
                continue;
            }
        }
        read_problem(r, entry->key, kept ? PROBLEM_KEPT : PROBLEM_LOST);
        if (kept) ytext_set(r->text, kept, entry->key, entry->value);
    }
}

// ---- Lists ----

static NODE* node_add(READER* r) {
    if (r->node_count == r->node_capacity) {
        const u32 capacity = r->node_capacity ? r->node_capacity * 2 : 64;
        NODE* larger = yallocate_aligned(sizeof(NODE) * capacity, 8, MEMORY_TAG_SCENE);
        if (r->nodes) {
            memcpy(larger, r->nodes, sizeof(NODE) * r->node_count);
            yfree(r->nodes);
        }
        r->nodes = larger;
        r->node_capacity = capacity;
    }
    NODE* node = &r->nodes[r->node_count];
    *node = (NODE){.first = r->node_count++, .parent = NO_PLACE, .old_parent = NO_PLACE, .before = NO_PLACE, .first_child = NO_PLACE, .last_child = NO_PLACE, .next = NO_PLACE, .prev = NO_PLACE};
    return node;
}

static PROTO_SCOPE* scope_add(READER* r) {
    if (r->scope_count == r->scope_capacity) {
        const u32 capacity = r->scope_capacity ? r->scope_capacity * 2 : 16;
        PROTO_SCOPE* larger = yallocate_aligned(sizeof(PROTO_SCOPE) * capacity, 8, MEMORY_TAG_SCENE);
        if (r->scopes) {
            memcpy(larger, r->scopes, sizeof(PROTO_SCOPE) * r->scope_count);
            yfree(r->scopes);
        }
        r->scopes = larger;
        r->scope_capacity = capacity;
    }
    r->scopes[r->scope_count] = (PROTO_SCOPE){0};
    return &r->scopes[r->scope_count++];
}

static KEPT* kept_of(READER* r, NODE* node) {
    if (!node->kept) node->kept = scene_memory_get(&r->temporary, sizeof(KEPT), 8);
    return node->kept;
}

static b8 type_has_handles(READER* r, COMPONENT_ID component) {
    u8* known = &r->has_handles[component];
    if (!*known) {
        const COMPONENT_DESC* desc = yworld_component_desc(r->tree->world, component);
        *known = desc->properties && scene_has_handles(desc->properties) ? 2 : 1;
    }
    return *known == 2;
}

// ---- Scenes in this one ----

// Takes the reference.
static b8 used_add(READER* r, SCENE_SOURCE* used) {
    SCENE_SOURCE* source = r->source;
    for (u32 i = 0; i < source->used_count; ++i) {
        if (source->used[i] != used) continue;
        scene_source_release(r->tree, used);
        return true;
    }
    if (source->used_count == source->used_capacity) {
        ECS_MEMORY* memory = &yworld_storage(r->tree->world)->memory;
        const u32 capacity = source->used_capacity ? source->used_capacity * 2 : 4;
        SCENE_SOURCE** larger = ecs_allocate(memory, sizeof(SCENE_SOURCE*) * capacity, _Alignof(SCENE_SOURCE*));
        if (!larger) {
            scene_source_release(r->tree, used);
            return false;
        }
        if (source->used_count) memcpy(larger, source->used, sizeof(SCENE_SOURCE*) * source->used_count);
        ecs_free(memory, source->used, sizeof(SCENE_SOURCE*) * source->used_capacity);
        source->used = larger;
        source->used_capacity = capacity;
    }
    source->used[source->used_count++] = used;
    return true;
}

// What an [entity instance=...] refers to. 0 if it can't be used, with a warning.
static SCENE_SOURCE* instance_find(READER* r, const YTEXT_VALUE* value, ASSET_ID* out_asset) {
    YTEXT_ASSET asset;
    ASSET_INFO info;
    ASSET_ID file = ASSET_ID_NONE;
    if (!ytext_value_asset(r->text, value, &asset)) {
        PRINT_WARNING("%s: the entity '%s' is an instance of something that isn't in [ext_resource]. " PROBLEM_KEPT, r->source_name, r->entity);
        return 0;
    }
    ASSET_REGISTRY* registry = resource_system_registry();
    if (registry && asset_id_is_valid(asset.id) && asset_registry_get(registry, asset.id, &info)) {
        asset.path = info.path;
        file = asset_id_is_valid(info.file_id) ? info.file_id : info.id;  // only parts of a file have the first one
    } else if (registry && asset.path[0] && asset_registry_find(registry, asset.path, "", &info)) {
        // Somebody wrote only the path, or the file has another ID now.
        file = asset.id = info.id;
    } else {
        file = asset.id;
    }
    SCENE_SOURCE* source = 0;
    for (u32 i = 0; i < r->hint_count && !source; ++i) {
        if (strcmp(r->hints[i]->path, asset.path) != 0) continue;
        source = r->hints[i];
        ++source->refs;
    }
    if (!source && asset.path[0]) {
        source = scene_source_get(r->tree, asset.path, file);
        if (!source) {
            r->source->memory.is_out = true;
            return 0;
        }
    }
    const char* problem = 0;
    if (!source) {
        problem = "nobody knows where it is";
    } else if (source->is_loading) {
        problem = "it would be in itself";
    } else if (!scene_source_ready(r->tree, source)) {
        problem = "it can't be read";
    } else if (source->depth >= SCENE_MAX_DEPTH) {
        problem = "there are too many scenes in each other";
    } else if (source->proto.entity_count > ENTITY_COUNT_MAX - r->node_count) {
        problem = "there would be too many entities";
    }
    if (problem) {
        PRINT_WARNING("%s: the entity '%s' can't be an instance of '%s', because %s. It stays in the file.", r->source_name, r->entity, asset.path, problem);
        r->source->incomplete_in = r->tree->scene_sources->load;
        scene_source_release(r->tree, source);
        return 0;
    }
    if (source->incomplete_in) r->source->incomplete_in = r->tree->scene_sources->load;
    if (source->depth + 1 > r->source->depth) r->source->depth = source->depth + 1;
    if (!used_add(r, source)) {
        r->source->memory.is_out = true;
        return 0;
    }
    *out_asset = source->is_model ? asset.id : source->id;
    return source;
}

// Adds what is in it behind the entity, which becomes the first one.
static void instance_add(READER* r, u32 place, SCENE_SOURCE* source, ASSET_ID asset) {
    const PROTO* proto = &source->proto;
    const u32 first_scope = r->scope_count;
    for (u32 i = 0; i < proto->scope_count; ++i) {
        PROTO_SCOPE* scope = scope_add(r);
        *scope = proto->scopes[i];
        scope->parent += first_scope;
        if (scope->root != NO_PLACE) scope->root += place;
        if (i) continue;
        *scope = (PROTO_SCOPE){.source = source, .asset = asset, .id_in_parent = r->nodes[place].id, .root = place};
    }
    for (u32 i = 0; i < proto->entity_count; ++i) {
        const PROTO_ENTITY* entity = &proto->entities[i];
        NODE* node = i ? node_add(r) : &r->nodes[place];
        node->first = place;
        node->scope = first_scope + entity->scope;
        node->id = entity->id;
        node->components = (PROTO_COMPONENT*)entity->components;
        node->component_count = entity->component_count;
        if (!i) continue;
        node->parent = place + entity->parent;
        node->is_from_instance = true;
    }
    r->nodes[place].instance = source;
}

// ---- Entities ----

typedef struct OFFSET {
    u32 first;
} OFFSET;

static void handle_offset(ENTITY_HANDLE* handle, void* context) {
    if (entity_handle_is_valid(*handle)) handle->index += ((const OFFSET*)context)->first;
}

static PROTO_COMPONENT* node_component(NODE* node, COMPONENT_ID component) {
    for (u32 i = 0; i < node->component_count; ++i) {
        if (node->components[i].component == component) return &node->components[i];
    }
    return 0;
}

// A component's value to write to. New ones have their default.
static void* node_component_own(READER* r, NODE* node, COMPONENT_ID component) {
    const COMPONENT_DESC* desc = yworld_component_desc(r->tree->world, component);
    PROTO_COMPONENT* there = node_component(node, component);
    if (!there) {
        there = &node->components[node->component_count++];
        *there = (PROTO_COMPONENT){.component = component};
    } else if (there->is_own) {
        return (void*)there->value;
    }
    there->is_own = true;
    if (!desc->size) return 0;
    void* value = scene_memory_get(&r->source->memory, desc->size, desc->alignment);
    memcpy(value, there->value ? there->value : desc->properties->default_value, desc->size);
    if (there->has_handles) scene_handles_visit(desc->properties, value, handle_offset, &(OFFSET){node->first});
    there->has_handles = type_has_handles(r, component);
    there->value = value;
    return value;
}

static void node_component_remove(NODE* node, COMPONENT_ID component) {
    PROTO_COMPONENT* there = node_component(node, component);
    if (there) *there = node->components[--node->component_count];
}

// Reads what a section says about an entity. `is_override`: on top of what a scene in this one says.
static void node_read(READER* r, u32 place, const YTEXT_SECTION* section, b8 is_override) {
    SCENE_TREE* tree = r->tree;
    NODE* node = &r->nodes[place];
    KEPT found = {0};
    COMPONENT_SET has = {0};
    r->entity = ytext_get_string(&section->attributes, "name", ytext_get_string(&section->attributes, "id", ""));

    PROTO_COMPONENT* components = scene_memory_get(&r->source->memory, sizeof(PROTO_COMPONENT) * (node->component_count + section->values.count + 1), _Alignof(PROTO_COMPONENT));
    if (node->component_count) memcpy(components, node->components, sizeof(PROTO_COMPONENT) * node->component_count);
    if (!node->has_own_list) {
        for (u32 i = 0; i < node->component_count; ++i) components[i].is_own = false;
    }
    node->components = components;
    node->has_own_list = true;

    for (u32 i = 0; i < section->attributes.count; ++i) {
        const YTEXT_ENTRY* entry = &section->attributes.entries[i];
        const b8 is_name = strcmp(entry->key, "name") == 0;
        // These are read elsewhere.
        if (strcmp(entry->key, "id") == 0 || strcmp(entry->key, "parent") == 0 || strcmp(entry->key, "before") == 0) continue;
        if (strcmp(entry->key, "instance") == 0 && node->instance) continue;
        if (is_name && entry->value.type == YTEXT_TYPE_STRING) {
            ((NAME_COMP*)node_component_own(r, node, tree->name))->name = yname_create(entry->value.string);
            component_set_add(&has, tree->name);
            if (is_override) ytext_set_b8(r->text, &found.overrides, "Name", true);
        } else if (is_name && is_override && entry->value.type == YTEXT_TYPE_BOOL && !entry->value.boolean) {
            node_component_remove(node, tree->name);
            component_set_add(&has, tree->name);
            ytext_set_b8(r->text, &found.overrides, "Name", false);
        } else {
            ytext_set(r->text, &found.attributes, entry->key, entry->value);
        }
    }

    for (u32 i = 0; i < section->values.count; ++i) {
        const YTEXT_ENTRY* entry = &section->values.entries[i];
        const COMPONENT_ID component = yworld_component_find(tree->world, yname_hash(entry->key));
        const COMPONENT_DESC* desc = yworld_component_desc(tree->world, component);
        r->component = entry->key;
        if (desc && strcmp(entry->key, desc->name) != 0 && ytext_get(&section->values, desc->name)) continue;  // Also there with its new name.
        const b8 is_tag = desc && desc->size == 0;
        const b8 is_known = scene_component_is_in_files(tree, component, desc);
        const b8 is_bool = entry->value.type == YTEXT_TYPE_BOOL;
        if (is_known && is_override && is_bool && !entry->value.boolean) {
            if (component_set_has(&has, component)) continue;
            component_set_add(&has, component);
            node_component_remove(node, component);
            ytext_set_b8(r->text, &found.overrides, desc->name, false);
            continue;
        }
        if (!is_known || (is_tag ? !is_bool || !entry->value.boolean : entry->value.type != YTEXT_TYPE_TABLE)) {
            read_problem(r, "", PROBLEM_KEPT);
            ytext_set(r->text, &found.components, entry->key, entry->value);
            continue;
        }
        if (component_set_has(&has, component)) continue;
        component_set_add(&has, component);
        void* value = node_component_own(r, node, component);
        if (is_tag) {
            if (is_override) ytext_set_b8(r->text, &found.overrides, desc->name, true);
            continue;
        }
        YTEXT_TABLE fields = {0}, known = {0};
        struct_read(r, desc->properties, entry->value.table, value, &fields, is_override ? &known : 0);
        if (fields.count) *ytext_set_table(r->text, &found.fields, desc->name) = fields;
        if (is_override) *ytext_set_table(r->text, &found.overrides, desc->name) = known;
    }

    if (!found.attributes.count && !found.components.count && !found.fields.count && !found.overrides.count) return;
    KEPT* kept = kept_of(r, node);
    const YTEXT_TABLE* from[] = {&found.attributes, &found.components, &found.fields, &found.overrides};
    YTEXT_TABLE* to[] = {&kept->attributes, &kept->components, &kept->fields, &kept->overrides};
    for (u32 i = 0; i < 4; ++i) {
        for (u32 k = 0; k < from[i]->count; ++k) ytext_set(r->text, to[i], from[i]->entries[k].key, from[i]->entries[k].value);
    }
}

// ---- The tree ----

static const char* section_label(const YTEXT_SECTION* section) {
    return ytext_get_string(&section->attributes, "name", ytext_get_string(&section->attributes, "id", ""));
}

static b8 is_path(const YTEXT_SECTION* section) {
    return strchr(ytext_get_string(&section->attributes, "id", ""), '/') != 0;
}

static b8 node_parent_set(READER* r, u32 place, u32 parent) {
    if (parent == NO_PLACE || place == r->root) return false;
    for (u32 above = parent; above != NO_PLACE; above = r->nodes[above].parent) {
        if (above == place) return false;
    }
    r->nodes[place].parent = parent;
    return true;
}

// Puts an entity under another one. Whatever is wrong with that, it stays in the scene.
static void parent_read(READER* r, u32 place, const YTEXT_SECTION* section, b8 is_override) {
    if (place == r->root) return;
    const YTEXT_VALUE* value = ytext_get(&section->attributes, "parent");
    const char* path = ytext_get_string(&section->attributes, "parent", "");
    if (is_override && !value) return;
    const u32 parent = node_find(r, path);
    if (node_parent_set(r, place, parent)) {
        if (is_override) {
            r->nodes[place].is_from_instance = false;
            ytext_set_b8(r->text, &kept_of(r, &r->nodes[place])->override_attributes, "parent", true);
        }
        return;
    }
    if (parent == NO_PLACE && strchr(path, '/')) {
        // In a scene that can't be read, or that has changed. It can come back.
        ytext_set(r->text, &kept_of(r, &r->nodes[place])->attributes, "parent", *value);
        const u32 first = node_find_first(r, path);
        if (!is_override && node_parent_set(r, place, first)) {
            PRINT_WARNING("%s: the entity '%s' was below '%s', which isn't there. It is put below the scene that had it.", r->source_name, section_label(section), path);
            return;
        }
    }
    if (is_override) {
        // Its own place can be below it by now.
        NODE* node = &r->nodes[place];
        if (node->old_parent != NO_PLACE && !node_parent_set(r, place, node->old_parent)) {
            node->is_from_instance = false;
            if (!node_parent_set(r, place, node->first)) node->parent = r->root;
        }
        PRINT_WARNING("%s: the entity '%s' has no parent that it can be below. It stays where it is in its own scene.", r->source_name, section_label(section));
        return;
    }
    PRINT_WARNING("%s: the entity '%s' has no parent that it can be below. It is put below the scene's first one.", r->source_name, section_label(section));
    r->nodes[place].parent = r->root;
}

static b8 is_alive(READER* r, u32 place) {
    u32 at = place;
    while (!r->nodes[at].life && !r->nodes[at].is_removed && r->nodes[at].is_from_instance) at = r->nodes[at].parent;
    const u8 life = r->nodes[at].life ? r->nodes[at].life : r->nodes[at].is_removed ? LIFE_GONE : LIFE_ALIVE;
    for (u32 i = place; !r->nodes[i].life; i = r->nodes[i].parent) {
        r->nodes[i].life = life;
        if (i == at) break;
    }
    return life == LIFE_ALIVE;
}

static void list_insert(READER* r, u32 place, u32 before) {
    NODE* node = &r->nodes[place];
    NODE* parent = &r->nodes[node->parent];
    node->next = before;
    node->prev = before == NO_PLACE ? parent->last_child : r->nodes[before].prev;
    if (node->prev == NO_PLACE) {
        parent->first_child = place;
    } else {
        r->nodes[node->prev].next = place;
    }
    if (before == NO_PLACE) {
        parent->last_child = place;
    } else {
        r->nodes[before].prev = place;
    }
    node->is_in_list = true;
}

static b8 has_sibling(const READER* r, const NODE* node) {
    return node->before != NO_PLACE && r->nodes[node->before].parent == node->parent && r->nodes[node->before].life == LIFE_ALIVE;
}

// Children are in the order of their own scene, then come those of this file, in its order. `before` puts one directly
// before another one, which has to have its place first.
static void children_order(READER* r, const u32* moved, u32 moved_count) {
    for (u32 i = 0; i < r->node_count; ++i) {
        const NODE* node = &r->nodes[i];
        if (node->is_from_instance && node->life == LIFE_ALIVE && !has_sibling(r, node)) list_insert(r, i, NO_PLACE);
    }
    for (u32 i = 0; i < moved_count; ++i) {
        const NODE* node = &r->nodes[moved[i]];
        if (node->is_from_instance || node->life != LIFE_ALIVE || node->is_in_list || moved[i] == r->root || has_sibling(r, node)) continue;
        list_insert(r, moved[i], NO_PLACE);
    }
    u32* waiting = 0;
    for (u32 i = 0; i < moved_count; ++i) {
        u32 at = moved[i], count = 0;
        if (r->nodes[at].is_in_list || r->nodes[at].life != LIFE_ALIVE || at == r->root) continue;
        if (!waiting) waiting = scene_memory_get(&r->temporary, sizeof(u32) * (moved_count + 1), 4);
        // Up to one that has its place, or that is there already: a circle.
        while (!r->nodes[at].is_in_list && !r->nodes[at].visit) {
            r->nodes[at].visit = 1;
            waiting[count++] = at;
            if (!has_sibling(r, &r->nodes[at])) break;
            at = r->nodes[at].before;
        }
        while (count) {
            const NODE* node = &r->nodes[waiting[--count]];
            list_insert(r, waiting[count], has_sibling(r, node) && r->nodes[node->before].is_in_list ? node->before : NO_PLACE);
        }
    }
}

// ---- The result ----

// What the entity has to remember, as a text.
static void kept_write(READER* r, const KEPT* kept, PROTO_ENTITY* out_entity) {
    if (!kept) return;
    if (!kept->attributes.count && !kept->components.count && !kept->fields.count && !kept->overrides.count && !kept->override_attributes.count && !kept->lost) return;
    YTEXT* text = ytext_create();
    ASSETS* assets = assets_create(text);
    YTEXT_SECTION* section = ytext_section_add(text, "entity");
    table_copy(text, r->text, assets, &kept->attributes, &section->attributes);
    table_copy(text, r->text, assets, &kept->components, &section->values);
    if (kept->fields.count) table_copy(text, r->text, assets, &kept->fields, &ytext_section_add(text, "fields")->values);
    if (kept->overrides.count || kept->override_attributes.count) {
        section = ytext_section_add(text, "overrides");
        table_copy(text, r->text, assets, &kept->override_attributes, &section->attributes);
        table_copy(text, r->text, assets, &kept->overrides, &section->values);
    }
    for (const LOST* lost = kept->lost; lost; lost = lost->next) {
        section = ytext_section_add(text, "lost");
        table_copy(text, r->text, assets, &lost->section->attributes, &section->attributes);
        table_copy(text, r->text, assets, &lost->section->values, &section->values);
    }
    assets_destroy(assets, false);
    u64 length = 0;
    char* written = ytext_write(text, &length);
    char* copy = scene_memory_get(&r->source->memory, length, 1);
    memcpy(copy, written, length);
    out_entity->kept = copy;
    out_entity->kept_size = (u32)length;
    yfree(written);
    ytext_destroy(text);
}

typedef struct PLACING {
    const u32* places;
    u32 first;
    b8 has_any;
} PLACING;

static void handle_place(ENTITY_HANDLE* handle, void* context) {
    PLACING* placing = context;
    if (!entity_handle_is_valid(*handle)) return;
    const u32 place = placing->places[placing->first + handle->index];
    *handle = place ? (ENTITY_HANDLE){place - 1, 1} : ENTITY_HANDLE_INVALID;
    placing->has_any |= place != 0;
}

static void proto_make(READER* r) {
    SCENE_MEMORY* memory = &r->source->memory;
    u32* places = scene_memory_get(&r->temporary, sizeof(u32) * r->node_count, 4);  // + 1
    u32* order = scene_memory_get(&r->temporary, sizeof(u32) * r->node_count, 4);
    u32 count = 0;
    for (u32 at = r->root; at != NO_PLACE;) {
        order[count] = at;
        places[at] = ++count;
        if (r->nodes[at].first_child != NO_PLACE) {
            at = r->nodes[at].first_child;
            continue;
        }
        while (at != r->root && r->nodes[at].next == NO_PLACE) at = r->nodes[at].parent;
        at = at == r->root ? NO_PLACE : r->nodes[at].next;
    }

    PROTO* proto = &r->source->proto;
    *proto = (PROTO){.entity_count = count, .scope_count = r->scope_count};
    proto->entities = scene_memory_get(memory, sizeof(PROTO_ENTITY) * count, _Alignof(PROTO_ENTITY));
    proto->scopes = scene_memory_get(memory, sizeof(PROTO_SCOPE) * r->scope_count, _Alignof(PROTO_SCOPE));
    memcpy(proto->scopes, r->scopes, sizeof(PROTO_SCOPE) * r->scope_count);
    for (u32 i = 0; i < r->scope_count; ++i) {
        u32* root = &proto->scopes[i].root;
        if (*root != NO_PLACE) *root = places[*root] - 1;  // NO_PLACE if it was removed.
    }
    for (u32 i = 0; i < count; ++i) {
        NODE* node = &r->nodes[order[i]];
        PROTO_ENTITY* entity = &proto->entities[i];
        *entity = (PROTO_ENTITY){.scope = node->scope, .id = node->id, .parent = i ? places[node->parent] - 1 : NO_PLACE, .component_count = node->component_count};
        b8 has_handles = false;
        for (u32 k = 0; k < node->component_count; ++k) has_handles |= node->components[k].has_handles;
        if (has_handles && !node->has_own_list) {
            PROTO_COMPONENT* components = scene_memory_get(memory, sizeof(PROTO_COMPONENT) * node->component_count, _Alignof(PROTO_COMPONENT));
            memcpy(components, node->components, sizeof(PROTO_COMPONENT) * node->component_count);
            for (u32 k = 0; k < node->component_count; ++k) components[k].is_own = false;
            node->components = components;
        }
        for (u32 k = 0; k < node->component_count && has_handles; ++k) {
            PROTO_COMPONENT* component = &node->components[k];
            if (!component->has_handles) continue;
            const COMPONENT_DESC* desc = yworld_component_desc(r->tree->world, component->component);
            void* value = (void*)component->value;
            if (!component->is_own) {
                value = scene_memory_get(memory, desc->size, desc->alignment);
                memcpy(value, component->value, desc->size);
                component->value = value;
            }
            PLACING placing = {.places = places, .first = component->is_own ? 0 : node->first};
            scene_handles_visit(desc->properties, value, handle_place, &placing);
            component->has_handles = placing.has_any;
        }
        entity->components = node->components;
        kept_write(r, node->kept, entity);
    }
}

static b8 document_read(READER* r) {
    // All entities first, so that others can refer to them wherever they are.
    PROTO_SCOPE* file = scope_add(r);
    *file = (PROTO_SCOPE){.source = r->source->path ? r->source : 0, .asset = ytext_get_id(ytext_root(r->text), "id")};
    u32 section_count = 0;
    r->root = NO_PLACE;
    u32 first = NO_PLACE;
    for (YTEXT_SECTION* section = ytext_sections(r->text); section; section = section->next) {
        if (strcmp(section->name, "entity") != 0) continue;
        ++section_count;
        if (is_path(section)) continue;
        const u32 place = r->node_count;
        NODE* node = node_add(r);
        node->section = section;
        r->entity = section_label(section);
        node->id = id_from_text(ytext_get_string(&section->attributes, "id", ""));
        if (!node->id || map_get(&r->ids, node->id)) {
            PRINT_WARNING("%s: the entity '%s' has %s. It gets a new one when the scene is saved.", r->source_name, r->entity, node->id ? "the ID of another one" : "no ID");
            node->id = 0;
        } else {
            map_put(&r->ids, node->id, (u64)place + 1);
        }
        if (first == NO_PLACE) first = place;
        if (r->root == NO_PLACE && !ytext_get(&section->attributes, "parent")) r->root = place;
        const YTEXT_VALUE* instance = ytext_get(&section->attributes, "instance");
        ASSET_ID asset = ASSET_ID_NONE;
        SCENE_SOURCE* source = instance ? instance_find(r, instance, &asset) : 0;
        if (source) instance_add(r, place, source, asset);
        if (r->node_count > ENTITY_COUNT_MAX) return false;
    }
    if (first == NO_PLACE) {
        PRINT_ERROR("%s: there is no [entity] in this scene.", r->source_name);
        return false;
    }
    if (r->root == NO_PLACE) r->root = first;
    r->scopes[0].root = r->root;

    // Then what is said about them.
    u32* moved = scene_memory_get(&r->temporary, sizeof(u32) * section_count, 4);
    u32 moved_count = 0, next = 0;
    for (YTEXT_SECTION* section = ytext_sections(r->text); section; section = section->next) {
        if (strcmp(section->name, "entity") != 0) continue;
        const b8 is_override = is_path(section);
        u32 place;
        if (is_override) {
            const char* path = ytext_get_string(&section->attributes, "id", "");
            place = node_find(r, path);
            if (place == NO_PLACE) {
                const u32 owner = node_find_first(r, path);
                KEPT* kept = kept_of(r, &r->nodes[owner == NO_PLACE ? r->root : owner]);
                LOST* lost = scene_memory_get(&r->temporary, sizeof(LOST), 8);
                lost->section = section;
                if (kept->last_lost) {
                    kept->last_lost->next = lost;
                } else {
                    kept->lost = lost;
                }
                kept->last_lost = lost;
                if (is_first_time(&r->warnings, "lost", "", "")) {
                    PRINT_WARNING("%s: the entity '%s' isn't in the scene that it was in. What this file has for it, and for others like it, stays.", r->source_name, path);
                }
                continue;
            }
            const YTEXT_VALUE* removed = ytext_get(&section->attributes, "removed");
            if (removed && removed->type == YTEXT_TYPE_BOOL && removed->boolean) {
                r->nodes[place].is_removed = true;
                continue;
            }
        } else {
            while (r->nodes[next].section != section) ++next;
            place = next;
        }
        node_read(r, place, section, is_override || ytext_get(&section->attributes, "instance") != 0);
        moved[moved_count++] = place;
        const YTEXT_VALUE* before = ytext_get(&section->attributes, "before");
        if (!before) continue;
        r->nodes[place].before = node_find(r, ytext_get_string(&section->attributes, "before", ""));
        if (r->nodes[place].before == NO_PLACE) ytext_set(r->text, &kept_of(r, &r->nodes[place])->attributes, "before", *before);
    }

    // Two of them can have changed places, so all have to leave theirs first.
    for (YTEXT_SECTION* section = ytext_sections(r->text); section; section = section->next) {
        if (strcmp(section->name, "entity") != 0 || !is_path(section)) continue;
        const u32 place = node_find(r, ytext_get_string(&section->attributes, "id", ""));
        const char* parent = ytext_get_string(&section->attributes, "parent", "");
        if (place == NO_PLACE || r->nodes[place].parent == NO_PLACE || !parent[0] || node_find(r, parent) == NO_PLACE) continue;
        r->nodes[place].old_parent = r->nodes[place].parent;
        r->nodes[place].parent = NO_PLACE;
    }
    next = 0;
    for (YTEXT_SECTION* section = ytext_sections(r->text); section; section = section->next) {
        if (strcmp(section->name, "entity") != 0) continue;
        if (is_path(section)) {
            const u32 place = node_find(r, ytext_get_string(&section->attributes, "id", ""));
            if (place != NO_PLACE) parent_read(r, place, section, true);
        } else {
            while (r->nodes[next].section != section) ++next;
            parent_read(r, next, section, false);
        }
    }
    for (u32 i = 0; i < r->node_count; ++i) is_alive(r, i);
    for (u32 i = 0; i < moved_count; ++i) {
        NODE* node = &r->nodes[moved[i]];
        if (node->is_from_instance || moved[i] == r->root || is_alive(r, node->parent)) continue;
        PRINT_WARNING("%s: the entity '%s' is below one that was removed. It is put below the next one that is there.", r->source_name, node->section ? section_label(node->section) : "");
        while (!is_alive(r, node->parent)) node->parent = r->nodes[node->parent].parent;
    }
    children_order(r, moved, moved_count);
    proto_make(r);
    return true;
}

// The file's own part: its ID, its assets, and sections that only others know.
static void header_make(READER* r) {
    YTEXT* text = ytext_create();
    // The values stay in the other document, which is written before that goes.
    *ytext_root(text) = *ytext_root(r->text);
    for (const YTEXT_SECTION* section = ytext_sections(r->text); section; section = section->next) {
        if (strcmp(section->name, "entity") == 0) continue;
        YTEXT_SECTION* copy = ytext_section_add(text, section->name);
        copy->attributes = section->attributes;
        copy->values = section->values;
    }
    u64 length = 0;
    char* written = ytext_write(text, &length);
    char* copy = scene_memory_get(&r->source->memory, length, 1);
    memcpy(copy, written, length);
    r->source->text = copy;
    r->source->text_size = (u32)length;
    yfree(written);
    ytext_destroy(text);
}

b8 scene_source_make(SCENE_TREE* tree, SCENE_SOURCE* source, YTEXT* text, const char* source_name) {
    READER r = {.tree = tree, .source = source, .text = text, .source_name = source_name, .hints = source->used, .hint_count = source->used_count};
    source->used = 0;
    source->used_count = source->used_capacity = 0;
    source->depth = 1;
    source->incomplete_in = 0;
    source->id = ytext_get_id(ytext_root(text), "id");
    b8 ok = document_read(&r);
    if (ok) header_make(&r);
    if (source->memory.is_out) {
        PRINT_ERROR("%s: there is no memory for this scene.", source_name);
        ok = false;
    }
    scene_memory_free(&r.temporary);
    map_destroy(&r.ids);
    if (r.nodes) yfree(r.nodes);
    if (r.scopes) yfree(r.scopes);
    return ok;
}
