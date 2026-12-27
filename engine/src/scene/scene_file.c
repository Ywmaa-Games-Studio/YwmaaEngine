#include "scene_file.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "io/filesystem.h"
#include "scene_inherit.h"
#include "scene_source.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

// ---- Loading ----

ENTITY_HANDLE scene_file_load(SCENE_TREE* tree, const char* path, ENTITY_HANDLE parent) {
    ++tree->scene_sources->load;
    SCENE_SOURCE* source = scene_source_get(tree, path, scene_path_id(path));
    if (!source) {
        PRINT_ERROR("%s: there is no memory for this scene.", path);
        return ENTITY_HANDLE_INVALID;
    }
    const ENTITY_HANDLE root = scene_source_spawn(tree, source, parent);
    scene_source_release(tree, source);
    return root;
}

ENTITY_HANDLE scene_file_load_once(SCENE_TREE* tree, const char* path, ENTITY_HANDLE parent) {
    return scene_text_spawn(tree, ytext_load(path, false), path, parent);
}

ENTITY_HANDLE scene_file_read(SCENE_TREE* tree, const char* text, u64 length, const char* source_name, ENTITY_HANDLE parent) {
    return scene_text_spawn(tree, ytext_parse(text, length, source_name, false), source_name, parent);
}

void scene_file_forget(SCENE_TREE* tree, const char* path) {
    if (path) {
        scene_source_forget(tree, path);
        return;
    }
    while (tree->scene_sources->first) scene_source_forget(tree, tree->scene_sources->first->path);
}

// ---- Writing ----

typedef enum KIND {
    KIND_OWN,       // With all its values.
    KIND_INSTANCE,  // The first entity of a scene that the file refers to.
    KIND_INNER,     // Below that one in the other scene. Only what is different is written.
} KIND;

typedef struct PLACE {
    ENTITY_HANDLE entity;
    KIND kind;
    u32 id;        // As it is written. Not for KIND_INNER.
    u32 instance;  // Index of an INSTANCE.
    u32 proto;     // The place there.
    u32 parent;
    u32 before;    // The place of the child that it has to be written before, or NO_PLACE.
    u64 rank;      // Where it is among its parent's children when it is read, without `before`.
    b8 is_moved;   // It isn't below its parent of the other scene.
} PLACE;

typedef struct INSTANCE {
    SCENE_SCOPE* scope;
    u32 root;
    u32* places;  // + 1, for each entity of the PROTO. 0: it isn't there.
} INSTANCE;

typedef struct WRITER {
    SCENE_TREE* tree;
    YTEXT* text;
    ASSETS* assets;
    SCENE_SCOPE* scope;  // The file.
    u32 above;           // For several entities that are copied: the ID of an empty one above them. 0: no copy.
    b8 is_text;          // Nothing is saved, so the scene that this one is in keeps what is its own.
    SCENE_DOCUMENT document;
    PLACE* places_list;
    u32 count;
    MAP places;   // From an entity's index + 1 to its place + 1.
    MAP own_ids;  // From a scope's index and an ID there to the one that is written.
    INSTANCE* instances;
    u32 instance_count;
    u32 instance_capacity;
    YTEXT_TABLE scratch;  // For the functions that only write into tables.
    u8* values;           // Room for one component of any type.
    const char* component;
    const char* entity;
    WARNINGS warnings;
    b8 is_out;  // There was no memory for undo.
} WRITER;

static SCENE_ENTITY_COMP* scene_entity_of(const WRITER* w, u32 place) {
    return yworld_get(w->tree->world, w->places_list[place].entity, w->tree->scene_entity);
}

static const PROTO* proto_of(const WRITER* w, u32 place) {
    return &w->instances[w->places_list[place].instance].scope->source->proto;
}

// What the entity has in the scene that the file refers to. 0: it isn't of one.
static const PROTO_ENTITY* base_of(const WRITER* w, u32 place) {
    return w->places_list[place].kind == KIND_OWN ? 0 : &proto_of(w, place)->entities[w->places_list[place].proto];
}

// "e5/7/3"
static void path_of_proto(const WRITER* w, u32 instance, u32 proto, char out_path[SCENE_PATH_SIZE + 16]) {
    char inner[SCENE_PATH_SIZE];
    scene_path_of_proto(&w->instances[instance].scope->source->proto, proto, inner);
    snprintf(out_path, SCENE_PATH_SIZE + 16, "%x/%s", w->places_list[w->instances[instance].root].id, inner);
}

static void path_of(const WRITER* w, u32 place, char out_path[SCENE_PATH_SIZE + 16]) {
    const PLACE* at = &w->places_list[place];
    if (at->kind == KIND_INNER) {
        path_of_proto(w, at->instance, at->proto, out_path);
    } else {
        id_to_text(at->id, out_path);
    }
}

static b8 is_empty_text(const YTEXT_VALUE* value) {
    return value->type == YTEXT_TYPE_STRING && !value->string[0];
}

static void write_problem(WRITER* w, const char* field, const char* problem) {
    if (!is_first_time(&w->warnings, w->component, field, problem)) return;
    PRINT_WARNING("Saving a scene: %s%s%s of the entity '%s' %s", w->component, field[0] ? "." : "", field, w->entity, problem);
}

static YTEXT_VALUE text_value(WRITER* w, const char* string) {
    return (YTEXT_VALUE){.type = YTEXT_TYPE_STRING, .string = ytext_keep(w->text, string)};
}

static YTEXT_VALUE integer_value(i64 number) {
    return (YTEXT_VALUE){.type = YTEXT_TYPE_INT, .integer = number};
}

static YTEXT_VALUE floats_value(WRITER* w, const f32* values, u32 count) {
    ytext_set_f32s(w->text, &w->scratch, "v", values, count);
    return *ytext_get(&w->scratch, "v");
}

static YTEXT_VALUE flags_value(WRITER* w, const YPROPERTY_DESC* property, const void* value) {
    u64 left = (u64)yproperty_number_get(property, value);
    // Some values can have several bits.
    YTEXT_VALUE items[65];
    u32 count = 0;
    for (u32 i = 0; i < property->value_count && left; ++i) {
        const u64 bits = (u64)property->values[i].value;
        if (!bits || (left & bits) != bits) continue;
        items[count++] = text_value(w, property->values[i].name);
        left &= ~bits;
    }
    if (left) items[count++] = integer_value((i64)left);
    YTEXT_VALUE* out_items = ytext_set_array(w->text, &w->scratch, "v", count);
    memcpy(out_items, items, sizeof(YTEXT_VALUE) * count);
    return *ytext_get(&w->scratch, "v");
}

static void struct_write(WRITER* w, const YSTRUCT_DESC* desc, const void* structure, const void* defaults, YTEXT_TABLE* table);

// `defaults`: what a struct in it leaves out.
static YTEXT_VALUE value_write(WRITER* w, const YPROPERTY_DESC* property, const void* value, const void* defaults) {
    switch (property->type) {
        case YPROPERTY_TYPE_BOOL: return (YTEXT_VALUE){.type = YTEXT_TYPE_BOOL, .boolean = *(const b8*)value != 0};
        case YPROPERTY_TYPE_I32: return integer_value(*(const i32*)value);
        case YPROPERTY_TYPE_U32: return integer_value(*(const u32*)value);
        case YPROPERTY_TYPE_I64: return integer_value(*(const i64*)value);
        case YPROPERTY_TYPE_U64: return (YTEXT_VALUE){.type = YTEXT_TYPE_INT, .is_large = *(const u64*)value > INT64_MAX, .integer = *(const i64*)value};
        case YPROPERTY_TYPE_F32: ytext_set_f32(w->text, &w->scratch, "v", *(const f32*)value); return *ytext_get(&w->scratch, "v");
        case YPROPERTY_TYPE_F64: ytext_set_f64(w->text, &w->scratch, "v", *(const f64*)value); return *ytext_get(&w->scratch, "v");
        case YPROPERTY_TYPE_VEC2:
        case YPROPERTY_TYPE_VEC3:
        case YPROPERTY_TYPE_VEC4:
        case YPROPERTY_TYPE_QUAT:
        case YPROPERTY_TYPE_COLOR: return floats_value(w, value, property->size / sizeof(f32));
        case YPROPERTY_TYPE_STRING: return text_value(w, value);
        case YPROPERTY_TYPE_YNAME: {
            const yname name = *(const yname*)value;
            if (name != YNAME_NONE && !yname_string(name)[0]) write_problem(w, property->name, "is a name without a known text (see yname_create). It is left empty.");
            return text_value(w, yname_string(name));
        }
        case YPROPERTY_TYPE_ASSET_ID: {
            const ASSET_ID id = *(const ASSET_ID*)value;
            if (!asset_id_is_valid(id)) return text_value(w, "");
            return (YTEXT_VALUE){.type = YTEXT_TYPE_REFERENCE, .reference = {"ext", asset_number(w->assets, id, "")}};
        }
        case YPROPERTY_TYPE_ENTITY_HANDLE: {
            const ENTITY_HANDLE entity = *(const ENTITY_HANDLE*)value;
            const u64 place = entity_handle_is_valid(entity) ? map_get(&w->places, (u64)entity.index + 1) : 0;
            if (place && entity_handle_equals(w->places_list[place - 1].entity, entity)) {
                char path[SCENE_PATH_SIZE + 16];
                path_of(w, (u32)place - 1, path);
                return (YTEXT_VALUE){.type = YTEXT_TYPE_REFERENCE, .reference = {"entity", ytext_keep(w->text, path)}};
            }
            if (!w->above && yworld_is_alive(w->tree->world, entity)) write_problem(w, property->name, "refers to an entity outside of the scene, which can't be saved.");
            return text_value(w, "");
        }
        case YPROPERTY_TYPE_ENUM: {
            const i64 number = yproperty_number_get(property, value);
            const YENUM_VALUE* known = yproperty_value_of(property, number);
            return known ? text_value(w, known->name) : integer_value(number);
        }
        case YPROPERTY_TYPE_FLAGS: return flags_value(w, property, value);
        case YPROPERTY_TYPE_STRUCT: {
            YTEXT_TABLE owner = {0};
            YTEXT_TABLE* table = ytext_set_table(w->text, &owner, "table");
            struct_write(w, property->structure, value, defaults, table);
            return (YTEXT_VALUE){.type = YTEXT_TYPE_TABLE, .table = table};
        }
        case YPROPERTY_TYPE_ARRAY:
        case YPROPERTY_TYPE_LIST: {
            const YPROPERTY_DESC* element = property->element;
            const u32 count = yproperty_item_count(property, value);
            YTEXT_TABLE owner = {0};
            YTEXT_VALUE* items = ytext_set_array(w->text, &owner, "items", count);
            for (u32 i = 0; i < count; ++i) {
                items[i] = value_write(w, element, yproperty_item(property, value, i), element->type == YPROPERTY_TYPE_STRUCT ? element->structure->default_value : 0);
            }
            return (YTEXT_VALUE){.type = YTEXT_TYPE_ARRAY, .count = count, .items = items};
        }
        case YPROPERTY_TYPE_NONE:
        case YPROPERTY_TYPE_COUNT: break;
    }
    return text_value(w, "");
}

static void struct_write(WRITER* w, const YSTRUCT_DESC* desc, const void* structure, const void* defaults, YTEXT_TABLE* table) {
    for (u32 i = 0; i < desc->property_count; ++i) {
        const YPROPERTY_DESC* property = &desc->properties[i];
        const void* value = yproperty_get(property, structure);
        const void* default_value = yproperty_get(property, defaults);
        if (!(property->flags & YPROP_SERIALIZE) || yproperty_equals(property, value, default_value)) continue;
        const YTEXT_VALUE written = value_write(w, property, value, default_value);
        // An entity that is gone is the same as none.
        if (property->type == YPROPERTY_TYPE_ENTITY_HANDLE && is_empty_text(&written) && !entity_handle_is_valid(*(const ENTITY_HANDLE*)default_value)) continue;
        // Only something in it that isn't saved is different.
        if (property->type == YPROPERTY_TYPE_STRUCT && !written.table->count) continue;
        ytext_set(w->text, table, property->name, written);
    }
}

// Adds what isn't there. Tables in both are gone through.
static void fields_add(WRITER* w, YTEXT* from, const YTEXT_TABLE* fields, YTEXT_TABLE* table, b8 only_tables) {
    for (u32 i = 0; i < fields->count; ++i) {
        const YTEXT_ENTRY* entry = &fields->entries[i];
        const YTEXT_VALUE* there = ytext_get(table, entry->key);
        if (there && there->type == YTEXT_TYPE_TABLE && entry->value.type == YTEXT_TYPE_TABLE) {
            fields_add(w, from, entry->value.table, there->table, false);
        } else if (!there && !only_tables) {
            YTEXT_VALUE value;
            value_copy(w->text, from, w->assets, &entry->value, &value);
            ytext_set(w->text, table, entry->key, value);
        }
    }
}


// The fields that a file has on purpose, although they are as in the scene that it refers to.
static void overrides_add(WRITER* w, const YSTRUCT_DESC* desc, const void* structure, const void* defaults, const YTEXT_TABLE* overrides, YTEXT_TABLE* table) {
    for (u32 i = 0; i < overrides->count; ++i) {
        const YTEXT_ENTRY* entry = &overrides->entries[i];
        const YPROPERTY_DESC* property = ystruct_property_find(desc, yname_hash(entry->key));
        if (!property || !(property->flags & YPROP_SERIALIZE)) continue;
        const YTEXT_VALUE* there = ytext_get(table, property->name);
        const void* value = yproperty_get(property, structure);
        const void* default_value = yproperty_get(property, defaults);
        if (property->type == YPROPERTY_TYPE_STRUCT && entry->value.type == YTEXT_TYPE_TABLE) {
            YTEXT_TABLE* inner = there ? there->table : ytext_set_table(w->text, table, property->name);
            overrides_add(w, property->structure, value, default_value, entry->value.table, inner);
        } else if (!there) {
            const YTEXT_VALUE written = value_write(w, property, value, default_value);
            ytext_set(w->text, table, property->name, written);
        }
    }
}

static YTEXT* kept_parse(const char* kept, u32 size) {
    return ytext_parse(kept, size, "what an entity keeps", false);
}

// What the file knows of the entity besides its values. The caller destroys it. 0: nothing.
static YTEXT* kept_find(WRITER* w, u32 place) {
    SCENE_ENTITY_COMP* scene_entity = scene_entity_of(w, place);
    w->assets->own_ids = &w->own_ids;
    w->assets->level = 0;
    const u32 serial = scene_entity->kept_serial;
    if (!serial) return 0;
    for (SCENE_SCOPE* scope = scene_entity->scope; scope; scope = scope->parent) {
        if (scope->serial == serial) {
            scene_scope_look(&w->document, scope);
            w->assets->level = scope->index;
            // A file that is referred to keeps this itself.
            const b8 is_here = scope == w->scope || w->places_list[place].kind == KIND_OWN;
            return is_here && scene_entity->kept ? kept_parse(scene_entity->kept, scene_entity->kept_size) : 0;
        }
        if (scope == w->scope) break;
    }
    for (const SCENE_SCOPE* scope = w->scope->parent; scope; scope = scope->parent) {
        if (scope->serial != serial) continue;
        // It came with a larger scene, and the entity keeps what that one's file has. This file is in the tree's list.
        SCENE_SOURCE* source = w->scope->source;
        if (!source || !scene_source_ready(w->tree, source)) return 0;
        const u32 proto = scene_proto_find(source, scene_key_of_entity(scene_entity, w->places_list[place].entity, w->scope));
        if (proto == NO_PLACE || !source->proto.entities[proto].kept) return 0;
        return kept_parse(source->proto.entities[proto].kept, source->proto.entities[proto].kept_size);
    }
    // The scene that it came with isn't above it anymore.
    if (scene_entity->kept && !scene_undo_note_entity(w->tree, w->places_list[place].entity)) w->is_out = true;
    scene_entity->kept_serial = w->scope->serial;
    return scene_entity->kept ? kept_parse(scene_entity->kept, scene_entity->kept_size) : 0;
}

// What wasn't understood when the entity was read.
static void kept_write(WRITER* w, YTEXT* kept, YTEXT_SECTION* section) {
    const YTEXT_SECTION* whole = ytext_section(kept, "entity");
    // Not the fields of components that the entity doesn't have anymore.
    const YTEXT_SECTION* fields = ytext_section(kept, "fields");
    if (fields) fields_add(w, kept, &fields->values, &section->values, true);
    for (u32 i = 0; whole && i < whole->attributes.count; ++i) {
        const YTEXT_ENTRY* entry = &whole->attributes.entries[i];
        const b8 is_place = strcmp(entry->key, "parent") == 0 || strcmp(entry->key, "before") == 0;
        if (is_place || ytext_get(&section->attributes, entry->key)) continue;
        YTEXT_VALUE value;
        value_copy(w->text, kept, w->assets, &entry->value, &value);
        ytext_set(w->text, &section->attributes, entry->key, value);
    }
    for (u32 i = 0; whole && i < whole->values.count; ++i) {
        const YTEXT_ENTRY* entry = &whole->values.entries[i];
        if (ytext_get(&section->values, entry->key)) continue;  // Its type is known by now, and the entity got one.
        YTEXT_VALUE value;
        value_copy(w->text, kept, w->assets, &entry->value, &value);
        ytext_set(w->text, &section->values, entry->key, value);
    }
}

// Entities that aren't there because the scene that they are in can't be read, or has changed.
// Their paths begin with the ID that `place` had when they were read. In another file, or as a copy, it has another one.
static void lost_write(WRITER* w, u32 place, YTEXT* kept) {
    char id[SCENE_PATH_SIZE + 16];
    id_to_text(w->places_list[place].id, id);
    const b8 is_first = entity_handle_equals(w->places_list[place].entity, w->scope->root);  // Has also those that belong to nobody.
    for (const YTEXT_SECTION* lost = ytext_sections(kept); lost; lost = lost->next) {
        if (strcmp(lost->name, "lost") != 0) continue;
        YTEXT_SECTION* section = ytext_section_add(w->text, "entity");
        table_copy(w->text, kept, w->assets, &lost->attributes, &section->attributes);
        table_copy(w->text, kept, w->assets, &lost->values, &section->values);
        const char* const paths[] = {"id", "parent", "before"};
        const char* old = ytext_get_string(&lost->attributes, "id", "");
        const u64 old_length = strcspn(old, "/");
        for (u32 i = 0; i < 3; ++i) {
            const char* path = ytext_get_string(&section->attributes, paths[i], 0);
            char now[SCENE_PATH_SIZE + 16];
            if (path && !is_first && strncmp(path, old, old_length) == 0 && (path[old_length] == '/' || !path[old_length])) {
                snprintf(now, sizeof(now), "%s%s", id, path + old_length);
                path = now;
            }
            if (path) ytext_set_string(w->text, &section->attributes, paths[i], assets_path(w->assets, w->text, path));
        }
    }
}

static void handle_live(ENTITY_HANDLE* handle, void* context) {
    if (!entity_handle_is_valid(*handle)) return;
    const WRITER* w = ((void**)context)[0];
    const INSTANCE* instance = ((void**)context)[1];
    const u32 place = instance->places[handle->index];
    *handle = place ? w->places_list[place - 1].entity : ENTITY_HANDLE_INVALID;
}

// A component's value in the other scene, with the entities of this one. Valid until the next call.
static const void* base_value(WRITER* w, u32 place, const PROTO_COMPONENT* component, const COMPONENT_DESC* desc) {
    if (!component->has_handles) return component->value;
    memcpy(w->values, component->value, desc->size);
    scene_handles_visit(desc->properties, w->values, handle_live, (void*[]){w, &w->instances[w->places_list[place].instance]});
    return w->values;
}

static void components_write(WRITER* w, u32 place, const YTEXT_TABLE* overrides, YTEXT_TABLE* values) {
    SCENE_TREE* tree = w->tree;
    YWORLD* world = tree->world;
    const ENTITY_HANDLE entity = w->places_list[place].entity;
    const PROTO_ENTITY* base = base_of(w, place);
    for (COMPONENT_ID component = 1; component <= yworld_component_count(world); ++component) {
        if (component == tree->name) continue;
        const b8 is_there = yworld_has(world, entity, component);
        const PROTO_COMPONENT* was = base ? scene_proto_component(base, component) : 0;
        if (!is_there && !was && !overrides) continue;
        const COMPONENT_DESC* desc = yworld_component_desc(world, component);
        w->component = desc->name;
        if (!scene_component_is_in_files(tree, component, desc)) {
            // Often on purpose, but it can also have been forgotten.
            if (is_there && component > tree->engine_component_count && desc->size) write_problem(w, "", "isn't saved, because its type has no properties.");
            continue;
        }
        const YTEXT_VALUE* override = ytext_get(overrides, desc->name);
        if (!is_there) {
            // Not if the type wasn't known when the entity was spawned.
            const b8 is_removed = was && component <= w->instances[w->places_list[place].instance].scope->type_count;
            if (is_removed || (override && override->type == YTEXT_TYPE_BOOL && !override->boolean)) ytext_set_b8(w->text, values, desc->name, false);
        } else if (desc->size == 0) {
            if (!was || (override && override->type == YTEXT_TYPE_BOOL && override->boolean)) ytext_set_b8(w->text, values, desc->name, true);
        } else {
            const void* value = yworld_get(world, entity, component);
            const void* defaults = was ? base_value(w, place, was, desc) : desc->properties->default_value;
            YTEXT_TABLE table = {0};
            struct_write(w, desc->properties, value, defaults, &table);
            const b8 is_override = override && override->type == YTEXT_TYPE_TABLE;
            if (is_override) overrides_add(w, desc->properties, value, defaults, override->table, &table);
            if (!was || is_override || table.count) *ytext_set_table(w->text, values, desc->name) = table;
        }
    }
}

// Whether the entity is where it had to be put, because the one that the file names isn't there.
static b8 is_at_lost_parent(const WRITER* w, u32 place, const char* path) {
    char first[SCENE_PATH_SIZE + 16];
    snprintf(first, sizeof(first), "%.*s", (int)strcspn(path, "/"), path);
    for (u32 i = 0; i < w->count; ++i) {
        if (w->places_list[i].kind != KIND_INNER && w->places_list[i].id == id_from_text(first)) return w->places_list[place].parent == i;
    }
    return w->places_list[place].parent == 0;
}

static void entity_write(WRITER* w, u32 place) {
    SCENE_TREE* tree = w->tree;
    const PLACE* at = &w->places_list[place];
    const PROTO_ENTITY* base = base_of(w, place);
    YTEXT* kept = kept_find(w, place);
    const YTEXT_SECTION* unknown = kept ? ytext_section(kept, "entity") : 0;
    const YTEXT_SECTION* override_section = kept ? ytext_section(kept, "overrides") : 0;
    // With all its values written, nothing is an override. But it can be an instance of something that can't be read.
    if (!base && !(unknown && ytext_get(&unknown->attributes, "instance"))) override_section = 0;
    const YTEXT_TABLE* overrides = override_section ? &override_section->values : 0;
    YTEXT_SECTION section = {0};
    char path[SCENE_PATH_SIZE + 16];
    path_of(w, place, path);

    const NAME_COMP* name = yworld_get(tree->world, at->entity, tree->name);
    const PROTO_COMPONENT* base_name = base ? scene_proto_component(base, tree->name) : 0;
    w->entity = name ? yname_string(name->name) : path;
    const b8 is_same_name = name ? base_name && ((const NAME_COMP*)base_name->value)->name == name->name : !base_name;
    if (!is_same_name || ytext_get(overrides, "Name")) {
        if (name) {
            ytext_set_string(w->text, &section.attributes, "name", w->entity);
        } else {
            ytext_set_b8(w->text, &section.attributes, "name", false);
        }
    }
    const char* lost_parent = unknown ? ytext_get_string(&unknown->attributes, "parent", 0) : 0;
    if (at->kind == KIND_INNER && !at->is_moved) {
        if (lost_parent) ytext_set_string(w->text, &section.attributes, "parent", assets_path(w->assets, w->text, lost_parent));
    } else if (at->parent == NO_PLACE && w->above) {
        char parent[SCENE_PATH_SIZE + 16];
        id_to_text(w->above, parent);
        ytext_set_string(w->text, &section.attributes, "parent", parent);
    } else if (place) {
        char parent[SCENE_PATH_SIZE + 16];
        path_of(w, at->parent, parent);
        if (lost_parent) lost_parent = assets_path(w->assets, w->text, lost_parent);
        ytext_set_string(w->text, &section.attributes, "parent", lost_parent && is_at_lost_parent(w, place, lost_parent) ? lost_parent : parent);
    }
    if (at->before != NO_PLACE) {
        char before[SCENE_PATH_SIZE + 16];
        path_of(w, at->before, before);
        ytext_set_string(w->text, &section.attributes, "before", before);
    } else if (unknown) {
        const char* before = ytext_get_string(&unknown->attributes, "before", 0);
        if (before) ytext_set_string(w->text, &section.attributes, "before", assets_path(w->assets, w->text, before));
    }
    if (at->kind == KIND_INSTANCE) {
        const SCENE_SCOPE* scope = w->instances[at->instance].scope;
        ytext_set_reference(w->text, &section.attributes, "instance", "ext", asset_file_number(w->assets, scope->id, scope->source->path));
    }
    components_write(w, place, overrides, &section.values);
    if (kept) kept_write(w, kept, &section);
    if (at->kind != KIND_INNER || section.attributes.count || section.values.count) {
        ytext_set_string(w->text, &section.attributes, "id", path);
        YTEXT_SECTION* added = ytext_section_add(w->text, "entity");
        added->attributes = section.attributes;
        added->values = section.values;
    }
    if (kept) {
        lost_write(w, place, kept);
        ytext_destroy(kept);
    }
}

// What is different from the scene that the entity is the first one of.
static void instance_write(WRITER* w, u32 instance) {
    const PROTO* proto = &w->instances[instance].scope->source->proto;
    const u32* places = w->instances[instance].places;
    for (u32 i = 1; i < proto->entity_count; ++i) {
        if (places[i]) {
            entity_write(w, places[i] - 1);
        } else if (places[proto->entities[i].parent]) {
            char path[SCENE_PATH_SIZE + 16];
            path_of_proto(w, instance, i, path);
            YTEXT_SECTION* section = ytext_section_add(w->text, "entity");
            ytext_set_string(w->text, &section->attributes, "id", path);
            ytext_set_b8(w->text, &section->attributes, "removed", true);
        }
    }
}

// ---- Which entity is which ----

#define ID_STEP 0x9E3779B97F4A7C15ULL

static u32 id_make(u64* state, const MAP* used) {
    u32 id;
    do {
        id = (u32)mix(*state += ID_STEP) | 0x10000000U;  // Always 8 digits.
    } while (map_get(used, id));
    return id;
}

static u32 id_claim(u32 id, u64* state, MAP* used) {
    if (!id || map_get(used, id)) id = id_make(state, used);
    map_put(used, id, 1);
    return id;
}

static b8 is_above(const SCENE_SCOPE* above, const SCENE_SCOPE* scope) {
    while (scope && scope != above) scope = scope->parent;
    return scope && above;
}

// Makes everything a part of this file, with an ID that nothing else in it has.
static b8 ids_claim(WRITER* w, MAP* used, u64* state) {
    YWORLD* world = w->tree->world;
    u8* is_done = yallocate_aligned(w->count, 1, MEMORY_TAG_SCENE);
    yzero_memory(is_done, w->count);
    // Who has one keeps it.
    for (u32 i = 0; i < w->count; ++i) {
        const ENTITY_HANDLE entity = w->places_list[i].entity;
        SCENE_ENTITY_COMP* scene_entity = yworld_get(world, entity, w->tree->scene_entity);
        const SCENE_PLACE place = scene_place_find(&w->document, scene_entity);
        if (!place.is_in_file) continue;
        const b8 is_root = place.top && entity_handle_equals(place.top->root, entity);
        const u32 id = !place.top ? scene_entity->id : is_root ? place.top->id_in_parent : 0;
        if (place.top && !is_root) {
            is_done[i] = true;
        } else if (id && !map_get(used, id)) {
            map_put(used, id, 1);
            is_done[i] = true;
        }
    }
    b8 ok = true;
    for (u32 i = 0; i < w->count && ok; ++i) {
        if (is_done[i]) continue;
        const ENTITY_HANDLE entity = w->places_list[i].entity;
        SCENE_ENTITY_COMP* scene_entity = scene_entity_ensure(w->tree, entity);
        ok = scene_entity != 0;
        if (!ok) break;
        const SCENE_PLACE place = scene_place_find(&w->document, scene_entity);
        if (w->is_text && !place.is_in_file && is_above(place.top ? place.top->parent : scene_entity->scope, w->scope)) {
            if (!place.top || entity_handle_equals(place.top->root, entity)) w->places_list[i].id = id_claim(place.top ? place.top->id_in_parent : scene_entity->id, state, used);
            continue;
        }
        if (!place.top) {
            const u32 id = id_claim(scene_entity->id, state, used);
            // What becomes a file of its own stays one, whatever is undone.
            const b8 is_moved = scene_entity->id && (scene_entity->id != id || scene_entity->scope != w->scope) && !is_above(scene_entity->scope, w->scope->parent);
            ok = !is_moved || scene_undo_note_entity(w->tree, entity);
            if (!ok) break;
            if (scene_entity->scope != w->scope) scene_entity_scope_set(w->tree, scene_entity, w->scope, id);
            scene_entity->id = id;
        } else if (!place.is_in_file || entity_handle_equals(place.top->root, entity)) {
            // Another entity of this scene can have come here before.
            const u32 id = id_claim(place.top->id_in_parent, state, used);
            const b8 is_moved = place.top->id_in_parent && (place.top->id_in_parent != id || (place.top->parent && place.top->parent != w->scope)) && !is_above(place.top->parent, w->scope->parent);
            ok = !is_moved || scene_undo_note_scope(w->tree, place.top);
            if (!ok) break;
            place.top->id_in_parent = id;
            if (place.top->parent != w->scope) scene_scope_parent_set(w->tree, place.top, w->scope);
        }
    }
    yfree(is_done);
    return ok;
}

static u32 instance_of(WRITER* w, SCENE_SCOPE* scope) {
    if (scope->instance) return scope->instance - 1;
    if (w->instance_count == w->instance_capacity) {
        const u32 capacity = w->instance_capacity ? w->instance_capacity * 2 : 16;
        INSTANCE* larger = yallocate_aligned(sizeof(INSTANCE) * capacity, 8, MEMORY_TAG_SCENE);
        if (w->instances) {
            memcpy(larger, w->instances, sizeof(INSTANCE) * w->instance_count);
            yfree(w->instances);
        }
        w->instances = larger;
        w->instance_capacity = capacity;
    }
    const u64 size = sizeof(u32) * scope->source->proto.entity_count;
    INSTANCE instance = {.scope = scope, .root = NO_PLACE, .places = yallocate_aligned(size, 4, MEMORY_TAG_SCENE)};
    yzero_memory(instance.places, size);
    w->instances[w->instance_count++] = instance;
    scope->instance = w->instance_count;
    return w->instance_count - 1;
}

// The ID in this file of an entity that has one in another file, all of which is written here: made of the way to it and
// the scene's number, so that it is the same each time, whatever else is there.
static u32 id_derive(SCENE_ENTITY_COMP* scene_entity, ENTITY_HANDLE entity, SCENE_SCOPE* top, u64* state, MAP* used) {
    if (!top->number) top->number = (u32)mix(*state += ID_STEP) | 1U;
    if (!scene_entity->id) scene_entity->id = id_make(state, used);
    for (SCENE_SCOPE* scope = scene_entity->scope; scope != top; scope = scope->parent) {
        if (!scope->id_in_parent) scope->id_in_parent = id_make(state, used);
    }
    u64 own_state = scene_key_of_entity(scene_entity, entity, top) ^ mix(top->number);
    return id_claim(0, &own_state, used);
}

static void own_id_put(WRITER* w, SCENE_SCOPE* scope, u32 id, u32 written) {
    scene_scope_look(&w->document, scope);
    const u64 key = (u64)scope->index << 32 | id;
    if (id && !map_get(&w->own_ids, key)) map_put(&w->own_ids, key, written);
}

// Finds out how each entity is written, and with which ID.
static b8 places_find(WRITER* w) {
    YWORLD* world = w->tree->world;
    MAP used = {0};
    const ASSET_ID random = asset_id_generate();
    u64 state = random.hi ^ random.lo;
    const b8 ok = ids_claim(w, &used, &state);
    for (u32 i = 0; i < w->count && ok; ++i) {
        PLACE* at = &w->places_list[i];
        SCENE_ENTITY_COMP* scene_entity = yworld_get(world, at->entity, w->tree->scene_entity);
        const SCENE_PLACE place = scene_place_find(&w->document, scene_entity);
        if (place.instance) {
            const u32 proto = scene_proto_find(place.instance->source, scene_key_of_entity(scene_entity, at->entity, place.instance));
            const b8 is_root = entity_handle_equals(place.instance->root, at->entity);
            // Without the first entity of the other scene, the rest of it isn't an instance, but has all of its values.
            const b8 is_below = proto != NO_PLACE && proto && (!w->above || (place.instance->instance && w->instances[place.instance->instance - 1].root != NO_PLACE));
            if (is_root || is_below) {
                const u32 instance = instance_of(w, place.instance);
                u32* there = &w->instances[instance].places[is_root ? 0 : proto];
                if (!*there) {
                    *there = i + 1;
                    at->kind = is_root ? KIND_INSTANCE : KIND_INNER;
                    at->instance = instance;
                    at->proto = is_root ? 0 : proto;
                    if (is_root) w->instances[instance].root = i;
                }
            }
        }
        if (at->kind == KIND_INNER) continue;
        if (at->id) {
            // It is known already.
        } else if (!place.top) {
            at->id = scene_entity->id;
        } else if (at->kind == KIND_INSTANCE && place.instance == place.top) {
            at->id = place.top->id_in_parent;
        } else {
            at->id = id_derive(scene_entity, at->entity, place.top, &state, &used);
        }
        own_id_put(w, scene_entity->scope, scene_entity->id, at->id);
        for (SCENE_SCOPE* scope = scene_entity->scope; scope != w->scope && scope->parent; scope = scope->parent) {
            if (entity_handle_equals(scope->root, at->entity)) own_id_put(w, scope->parent, scope->id_in_parent, at->id);
        }
    }
    if (w->above) w->above = id_make(&state, &used);
    map_destroy(&used);
    return ok;
}

// A file that says where the entity is although that is the same place.
static b8 has_own_parent(const WRITER* w, u32 place) {
    const SCENE_ENTITY_COMP* scene_entity = scene_entity_of(w, place);
    static const char line[] = "\n[overrides parent=true]";
    if (scene_entity->kept_serial != w->scope->serial) return false;
    for (u32 i = 0; i + sizeof(line) - 1 <= scene_entity->kept_size; ++i) {
        if (memcmp(scene_entity->kept + i, line, sizeof(line) - 1) == 0) return true;
    }
    return false;
}

#define RANK_OF_FILE (1ULL << 32)

// Children are read in the order of the scene that they are in, then come those of this file. Those that are elsewhere now
// need to say before which one.
static void orders_find(WRITER* w) {
    if (!w->instance_count) return;
    u64 next = RANK_OF_FILE;
    for (u32 i = 0; i < w->count; ++i) {
        PLACE* at = &w->places_list[i];
        if (at->kind == KIND_INNER) continue;
        at->rank = next++;
        if (at->kind != KIND_INSTANCE) continue;
        const INSTANCE* instance = &w->instances[at->instance];
        const PROTO* proto = &instance->scope->source->proto;
        for (u32 k = 1; k < proto->entity_count; ++k) {
            if (!instance->places[k]) continue;
            PLACE* inner = &w->places_list[instance->places[k] - 1];
            inner->is_moved = instance->places[proto->entities[k].parent] != inner->parent + 1 || has_own_parent(w, instance->places[k] - 1);
            inner->rank = inner->is_moved ? next++ : k;
        }
    }
    for (u32 i = 0; i < w->count; ++i) {
        const HIERARCHY_COMP* links = yworld_get(w->tree->world, w->places_list[i].entity, w->tree->hierarchy);
        u64 lowest = UINT64_MAX;
        u32 after = NO_PLACE;
        for (ENTITY_HANDLE child = links ? links->last_child : ENTITY_HANDLE_INVALID; entity_handle_is_valid(child);) {
            const u32 place = (u32)map_get(&w->places, (u64)child.index + 1) - 1;
            PLACE* at = &w->places_list[place];
            if (at->rank < lowest) {
                lowest = at->rank;
            } else {
                at->before = after;
            }
            after = place;
            child = ((const HIERARCHY_COMP*)yworld_get(w->tree->world, child, w->tree->hierarchy))->prev_sibling;
        }
    }
}

// ---- The file ----

// Its ID, its assets, and sections that only others know. `is_part`: it is only a part of a scene, and has none of that.
static b8 file_write(WRITER* w, b8 is_part) {
    SCENE_SCOPE* scope = w->scope;
    const char* text = scope->text;
    u32 size = scope->text_size;
    if (!text && scope->source && !is_part) {
        if (!scene_source_ready(w->tree, scope->source)) return false;
        text = scope->source->text;
        size = scope->source->text_size;
    }
    w->text = text && !is_part ? ytext_parse(text, size, "a scene's file", false) : ytext_create();
    if (!w->text) return false;
    YTEXT_TABLE* root = ytext_root(w->text);
    if (!is_part) {
        if (!asset_id_is_valid(scope->id)) scope->id = asset_id_generate();
        ytext_set_id(w->text, root, "id", scope->id);
    }
    w->assets = assets_create(w->text);
    for (u32 i = 0; i < root->count; ++i) assets_mark_used(w->assets, &root->entries[i].value);
    for (const YTEXT_SECTION* section = ytext_sections(w->text); section; section = section->next) {
        if (strcmp(section->name, "ext_resource") == 0) continue;
        for (u32 i = 0; i < section->attributes.count; ++i) assets_mark_used(w->assets, &section->attributes.entries[i].value);
        for (u32 i = 0; i < section->values.count; ++i) assets_mark_used(w->assets, &section->values.entries[i].value);
    }
    return true;
}

// The next save starts with these assets, so that they keep their numbers.
static b8 file_remember(WRITER* w) {
    YTEXT* text = ytext_create();
    // Everything that isn't an entity. The values stay in the other document, which is written before that goes.
    *ytext_root(text) = *ytext_root(w->text);
    for (const YTEXT_SECTION* section = ytext_sections(w->text); section; section = section->next) {
        if (strcmp(section->name, "entity") == 0) continue;
        YTEXT_SECTION* copy = ytext_section_add(text, section->name);
        copy->attributes = section->attributes;
        copy->values = section->values;
    }
    char* kept;
    u32 kept_size;
    b8 ok = scene_text_keep(w->tree, text, &kept, &kept_size);
    const char* was = w->scope->text ? w->scope->text : w->scope->source ? w->scope->source->text : 0;
    const u32 was_size = w->scope->text ? w->scope->text_size : was ? w->scope->source->text_size : 0;
    if (ok && was && (was_size != kept_size || memcmp(was, kept, kept_size) != 0) && !scene_undo_note_text(w->tree, w->scope, was, was_size)) {
        ecs_free(&yworld_storage(w->tree->world)->memory, kept, kept_size);
        ok = false;
    }
    if (ok) {
        ecs_free(&yworld_storage(w->tree->world)->memory, w->scope->text, w->scope->text_size);
        w->scope->text = kept;
        w->scope->text_size = kept_size;
    }
    ytext_destroy(text);
    return ok;
}

static void values_allocate(WRITER* w) {
    u64 size = 1;
    for (COMPONENT_ID id = 1; id <= yworld_component_count(w->tree->world); ++id) {
        const COMPONENT_DESC* desc = yworld_component_desc(w->tree->world, id);
        if (desc->properties && desc->size > size) size = desc->size;
    }
    w->values = yallocate_aligned(size, YWORLD_MAX_COMPONENT_ALIGNMENT, MEMORY_TAG_SCENE);
}

// `path` can be 0: then the entity can also be a part of a scene that stays one.
// `copied`: instead of all of the scene, only these and what is below them, with an empty entity above. None is below another one.
static YTEXT* scene_document(SCENE_TREE* tree, ENTITY_HANDLE root, const char* path, const ENTITY_HANDLE* copied, u32 copied_count) {
    if (!yworld_is_alive(tree->world, root)) {
        PRINT_ERROR("A scene can't be saved, because its first entity is gone.");
        return 0;
    }
    if (yworld_is_busy(tree->world)) {
        PRINT_ERROR("A scene can't be saved while a query runs, or in a component's init or drop.");
        return 0;
    }
    ++tree->scene_sources->load;
    WRITER w = {.tree = tree, .scope = scene_scope_of_root(tree, root), .is_text = !path, .above = copied ? 1 : 0};
    b8 is_part = copied != 0;
    if (!w.scope && !path) {
        const SCENE_ENTITY_COMP* scene_entity = yworld_get(tree->world, root, tree->scene_entity);
        SCENE_SCOPE* scope = scene_entity ? scene_entity->scope : 0;
        w.scope = scope && scope->source && scope->source->is_model && entity_handle_equals(scope->root, root) ? scope->parent : scope;
        is_part = w.scope != 0;
    }
    if (!w.scope) w.scope = scene_scope_of_root_ensure(tree, root);
    b8 ok = w.scope != 0;
    if (ok) {
        const ENTITY_HANDLE* tops = copied ? copied : &root;
        const u32 top_count = copied ? copied_count : 1;
        for (u32 t = 0; t < top_count; ++t) {
            for (ENTITY_HANDLE entity = tops[t]; entity_handle_is_valid(entity); entity = scene_tree_next(tree, tops[t], entity)) ++w.count;
        }
        w.places_list = yallocate_aligned(sizeof(PLACE) * w.count, 8, MEMORY_TAG_SCENE);
        u32 i = 0;
        for (u32 t = 0; t < top_count; ++t) for (ENTITY_HANDLE entity = tops[t]; entity_handle_is_valid(entity); entity = scene_tree_next(tree, tops[t], entity)) {
            const HIERARCHY_COMP* links = !entity_handle_equals(entity, tops[t]) ? yworld_get(tree->world, entity, tree->hierarchy) : 0;
            w.places_list[i++] = (PLACE){.entity = entity, .before = NO_PLACE, .parent = links ? (u32)map_get(&w.places, (u64)links->parent.index + 1) - 1 : NO_PLACE};
            map_put(&w.places, (u64)entity.index + 1, i);
        }
        w.document = scene_document_begin(tree, root, w.scope);
        values_allocate(&w);
        ok = places_find(&w) && file_write(&w, is_part);
    }
    b8 is_circle = false;
    for (u32 i = 0; i < w.instance_count && ok && !is_circle; ++i) {
        const SCENE_SOURCE* source = w.instances[i].scope->source;
        if (is_part || !scene_source_uses(source, path, w.scope->id)) continue;
        PRINT_ERROR("The scene '%s' can't be saved, because it would be in itself: it has an instance of '%s'.", path ? path : "", source->path);
        is_circle = true;
    }
    if (ok && !is_circle) {
        orders_find(&w);
        if (w.above) {
            char id[SCENE_PATH_SIZE + 16];
            id_to_text(w.above, id);
            ytext_set_string(w.text, &ytext_section_add(w.text, "entity")->attributes, "id", id);
        }
        for (u32 i = 0; i < w.count; ++i) {
            if (w.places_list[i].kind == KIND_INNER) continue;
            entity_write(&w, i);
            if (w.places_list[i].kind == KIND_INSTANCE) instance_write(&w, w.places_list[i].instance);
        }
    }
    ok = ok && !w.is_out;
    if (w.assets) assets_destroy(w.assets, true);
    if (ok && !is_circle && !is_part) ok = file_remember(&w);
    if (!ok) PRINT_ERROR("A scene can't be saved, because there is no memory.");
    if ((!ok || is_circle) && w.text) {
        ytext_destroy(w.text);
        w.text = 0;
    }
    for (u32 i = 0; i < w.instance_count; ++i) yfree(w.instances[i].places);
    if (w.instances) yfree(w.instances);
    if (w.places_list) yfree(w.places_list);
    if (w.values) yfree(w.values);
    map_destroy(&w.places);
    map_destroy(&w.own_ids);
    return w.text;
}

char* scene_file_write(SCENE_TREE* tree, ENTITY_HANDLE root, u64* out_length) {
    YTEXT* text = scene_document(tree, root, 0, 0, 0);
    if (!text) return 0;
    char* written = ytext_write(text, out_length);
    ytext_destroy(text);
    return written;
}

char* scene_entities_write(SCENE_TREE* tree, ENTITY_HANDLE root, const ENTITY_HANDLE* entities, u32 count, u64* out_length) {
    YTEXT* text = scene_document(tree, root, 0, entities, count);
    if (!text) return 0;
    char* written = ytext_write(text, out_length);
    ytext_destroy(text);
    return written;
}

b8 scene_file_save(SCENE_TREE* tree, ENTITY_HANDLE root, const char* path, b8* out_changed) {
    b8 is_changed = false;
    if (out_changed) *out_changed = false;
    YTEXT* text = scene_document(tree, root, path, 0, 0);
    if (!text) return false;
    const b8 ok = ytext_save(text, path, &is_changed);
    ytext_destroy(text);
    if (!ok) return false;
    if (out_changed) *out_changed = is_changed;

    // Others can refer to it now. Copies of what the file was keep that, so that they still know what is different.
    SCENE_SCOPE* scope = scene_scope_of_root(tree, root);
    if (!is_changed && scope->source && strcmp(scope->source->path, path) == 0) return true;
    if (is_changed) scene_source_forget(tree, path);
    SCENE_SOURCE* source = scene_source_get(tree, path, scope->id);
    // Without memory it is saved, but a scene that it is in has all of it.
    scene_scope_source_set(tree, scope, source);
    scene_source_release(tree, source);
    return true;
}

ASSET_ID scene_file_id_get(const SCENE_TREE* tree, ENTITY_HANDLE root) {
    const SCENE_SCOPE* scope = scene_scope_of_root(tree, root);
    return scope ? scope->id : ASSET_ID_NONE;
}

b8 scene_file_id_set(SCENE_TREE* tree, ENTITY_HANDLE root, ASSET_ID id) {
    if (!yworld_is_alive(tree->world, root)) return false;
    SCENE_SCOPE* scope = scene_scope_of_root_ensure(tree, root);
    if (scope) scope->id = id;
    return scope != 0;
}

// ---- For editors ----

u64 scene_file_key_get(const SCENE_TREE* tree, ENTITY_HANDLE root, ENTITY_HANDLE entity) {
    const SCENE_SCOPE* scope = scene_scope_of_root(tree, root);
    const SCENE_ENTITY_COMP* scene_entity = yworld_get(tree->world, entity, tree->scene_entity);
    return scope && scene_entity ? scene_key_of_entity(scene_entity, entity, scope) : 0;
}

ENTITY_HANDLE scene_file_key_find(const SCENE_TREE* tree, ENTITY_HANDLE root, u64 key) {
    for (ENTITY_HANDLE entity = key ? root : ENTITY_HANDLE_INVALID; entity_handle_is_valid(entity); entity = scene_tree_next(tree, root, entity)) {
        if (scene_file_key_get(tree, root, entity) == key) return entity;
    }
    return ENTITY_HANDLE_INVALID;
}

void scene_file_used_visit(const SCENE_TREE* tree, void (*function)(const char* path, void* user), void* user) {
    for (const SCENE_SOURCE* source = tree->scene_sources->first; source; source = source->next) {
        // One reference is the list's own.
        if (source->refs > 1 && !source->is_model) function(source->path, user);
    }
}

static void unknown_visit(const char* kept, u32 size, void (*function)(const char*, const char*, void*), void* user) {
    YTEXT* text = kept ? kept_parse(kept, size) : 0;
    if (!text) return;
    const YTEXT_SECTION* whole = ytext_section(text, "entity");
    for (u32 i = 0; whole && i < whole->values.count; ++i) function(whole->values.entries[i].key, 0, user);
    const YTEXT_SECTION* fields = ytext_section(text, "fields");
    for (u32 i = 0; fields && i < fields->values.count; ++i) {
        const YTEXT_ENTRY* component = &fields->values.entries[i];
        if (component->value.type != YTEXT_TYPE_TABLE) continue;
        for (u32 k = 0; k < component->value.table->count; ++k) function(component->key, component->value.table->entries[k].key, user);
    }
    ytext_destroy(text);
}

void scene_file_unknown_visit(SCENE_TREE* tree, ENTITY_HANDLE entity, void (*function)(const char* component, const char* field, void* user), void* user) {
    if (entity_handle_is_valid(entity)) {
        const SCENE_ENTITY_COMP* scene_entity = yworld_get(tree->world, entity, tree->scene_entity);
        if (scene_entity) unknown_visit(scene_entity->kept, scene_entity->kept_size, function, user);
        return;
    }
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->scene_entity}});
    while (yquery_next(&query)) {
        const SCENE_ENTITY_COMP* entities = yquery_column(&query, tree->scene_entity);
        for (u32 i = 0; i < query.count; ++i) unknown_visit(entities[i].kept, entities[i].kept_size, function, user);
    }
    for (const SCENE_SOURCE* source = tree->scene_sources->first; source; source = source->next) {
        for (u32 i = 0; i < source->proto.entity_count && source->is_ready; ++i) unknown_visit(source->proto.entities[i].kept, source->proto.entities[i].kept_size, function, user);
    }
}
