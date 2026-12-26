#include "scene_inherit.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "scene_source.h"
#include "scene_undo.h"

#include <string.h>

// Where an entity comes from.
typedef struct BASE {
    SCENE_DOCUMENT document;
    SCENE_SCOPE* instance;
    u32 place;
    const PROTO_ENTITY* entity;  // 0: it is the document's own.
} BASE;

static BASE base_find(SCENE_TREE* tree, ENTITY_HANDLE document, ENTITY_HANDLE entity) {
    BASE base = {.document = scene_document_begin(tree, document, scene_scope_of_root(tree, document))};
    const SCENE_ENTITY_COMP* scene_entity = yworld_get(tree->world, entity, tree->scene_entity);
    if (!scene_entity || !yworld_is_alive(tree->world, document)) return base;
    ++tree->scene_sources->load;
    base.instance = scene_place_find(&base.document, scene_entity).instance;
    if (!base.instance) return base;
    SCENE_SOURCE* source = base.instance->source;
    base.place = entity_handle_equals(base.instance->root, entity) ? 0 : scene_proto_find(source, scene_key_of_entity(scene_entity, entity, base.instance));
    if (base.place != NO_PLACE) base.entity = &source->proto.entities[base.place];
    return base;
}

// The spawned entities of the instance's PROTO. Free it with yfree.
static ENTITY_HANDLE* entities_find(const BASE* base) {
    SCENE_TREE* tree = base->document.tree;
    SCENE_SOURCE* source = base->instance->source;
    const u64 size = sizeof(ENTITY_HANDLE) * source->proto.entity_count;
    ENTITY_HANDLE* entities = yallocate_aligned(size, 8, MEMORY_TAG_SCENE);
    yzero_memory(entities, size);
    const ENTITY_HANDLE root = base->document.root;
    for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity); entity = scene_tree_next(tree, root, entity)) {
        const SCENE_ENTITY_COMP* scene_entity = yworld_get(tree->world, entity, tree->scene_entity);
        const u64 key = scene_entity ? scene_key_of_entity(scene_entity, entity, base->instance) : 0;
        const u32 place = entity_handle_equals(entity, base->instance->root) ? 0 : key ? scene_proto_find(source, key) : NO_PLACE;
        if (place != NO_PLACE && !entity_handle_is_valid(entities[place])) entities[place] = entity;
    }
    return entities;
}

// A component as it is in the other scene, with the entities of this one. Free it with yfree.
static void* value_make(const BASE* base, const PROTO_COMPONENT* component, const COMPONENT_DESC* desc, const ENTITY_HANDLE* entities) {
    void* value = yallocate_aligned(desc->size, YWORLD_MAX_COMPONENT_ALIGNMENT, MEMORY_TAG_SCENE);
    memcpy(value, component->value, desc->size);
    if (!component->has_handles) return value;
    ENTITY_HANDLE* found = entities ? 0 : entities_find(base);
    scene_handles_resolve(desc->properties, value, entities ? entities : found);
    if (found) yfree(found);
    return value;
}

// ---- What the file has on purpose ----

static b8 has_kept(const BASE* base, const SCENE_ENTITY_COMP* scene_entity) {
    return scene_entity->kept && base->document.scope && scene_entity->kept_serial == base->document.scope->serial;
}

static YTEXT* kept_parse(const SCENE_ENTITY_COMP* scene_entity) {
    return ytext_parse(scene_entity->kept, scene_entity->kept_size, "what an entity keeps", false);
}

static const YTEXT_VALUE* override_find(YTEXT* kept, const char* component) {
    const YTEXT_SECTION* section = ytext_section(kept, "overrides");
    return section ? ytext_get(&section->values, component) : 0;
}

// Without `property`: all of the component, also what isn't understood of it. `undo` can be 0, here and below.
static b8 override_forget(SCENE_TREE* tree, SCENE_UNDO* undo, const BASE* base, ENTITY_HANDLE entity, const char* component, const char* property) {
    SCENE_ENTITY_COMP* scene_entity = yworld_get(tree->world, entity, tree->scene_entity);
    if (!has_kept(base, scene_entity)) return true;
    YTEXT* kept = kept_parse(scene_entity);
    if (!kept) return false;
    b8 is_changed = false;
    YTEXT_SECTION* overrides = ytext_section(kept, "overrides");
    YTEXT_SECTION* fields = ytext_section(kept, "fields");
    if (property) {
        const YTEXT_VALUE* there = override_find(kept, component);
        if (there && there->type == YTEXT_TYPE_TABLE) {
            is_changed = ytext_remove(there->table, property);
            if (is_changed && !there->table->count) ytext_remove(&overrides->values, component);
        }
        const YTEXT_VALUE* unknown = fields ? ytext_get(&fields->values, component) : 0;
        if (unknown && unknown->type == YTEXT_TYPE_TABLE) is_changed |= ytext_remove(unknown->table, property);
    } else {
        if (overrides) is_changed = ytext_remove(&overrides->values, component);
        if (fields) is_changed |= ytext_remove(&fields->values, component);
    }
    b8 ok = true;
    if (is_changed) {
        char* text;
        u32 size;
        ok = (!undo || scene_undo_kept_push(undo, entity)) && scene_text_keep(tree, kept, &text, &size);
        if (ok) {
            scene_kept_free(tree, scene_entity);
            scene_entity->kept = text;
            scene_entity->kept_size = size;
        }
    }
    ytext_destroy(kept);
    return ok;
}

// ---- For everyone ----

ENTITY_HANDLE scene_inherit(SCENE_TREE* tree, const char* path, ENTITY_HANDLE parent) {
    ++tree->scene_sources->load;
    SCENE_SOURCE* source = scene_source_get(tree, path, scene_path_id(path));
    ENTITY_HANDLE root = source ? scene_source_spawn(tree, source, parent) : ENTITY_HANDLE_INVALID;
    scene_source_release(tree, source);
    if (!entity_handle_is_valid(root)) return root;
    SCENE_ENTITY_COMP* scene_entity = yworld_get(tree->world, root, tree->scene_entity);
    SCENE_SCOPE* base = scene_entity->scope;
    while (base->parent) base = base->parent;
    SCENE_SCOPE* scope = scene_scope_create(tree, 0, 0, root);
    if (!scope) {
        PRINT_ERROR("%s: there is no memory for this scene.", path);
        yworld_despawn(tree->world, root);
        return ENTITY_HANDLE_INVALID;
    }
    scene_scope_parent_set(tree, base, scope);
    scene_scope_release(tree, scope);
    return root;
}

ENTITY_HANDLE scene_instance_root(SCENE_TREE* tree, ENTITY_HANDLE document, ENTITY_HANDLE entity) {
    const BASE base = base_find(tree, document, entity);
    return base.entity ? base.instance->root : ENTITY_HANDLE_INVALID;
}

b8 scene_property_is_overridden(SCENE_TREE* tree, ENTITY_HANDLE document, ENTITY_HANDLE entity, COMPONENT_ID component, yname property_name) {
    const BASE base = base_find(tree, document, entity);
    const COMPONENT_DESC* desc = yworld_component_desc(tree->world, component);
    const YPROPERTY_DESC* property = desc && desc->properties ? ystruct_property_find(desc->properties, property_name) : 0;
    const void* there = yworld_get(tree->world, entity, component);
    if (!base.entity || !property || !there) return false;
    const PROTO_COMPONENT* was = scene_proto_component(base.entity, component);
    if (!was) return true;  // All of it is.
    void* value = value_make(&base, was, desc, 0);
    b8 is_other = !yproperty_equals(property, yproperty_get(property, there), yproperty_get(property, value));
    yfree(value);
    const SCENE_ENTITY_COMP* scene_entity = yworld_get(tree->world, entity, tree->scene_entity);
    if (is_other || !has_kept(&base, scene_entity)) return is_other;
    YTEXT* kept = kept_parse(scene_entity);
    if (!kept) return false;
    const YTEXT_VALUE* override = override_find(kept, desc->name);
    is_other = override && override->type == YTEXT_TYPE_TABLE && ytext_get(override->table, property->name);
    ytext_destroy(kept);
    return is_other;
}

E_SCENE_OVERRIDE scene_component_override_get(SCENE_TREE* tree, ENTITY_HANDLE document, ENTITY_HANDLE entity, COMPONENT_ID component, b8* out_properties) {
    const COMPONENT_DESC* desc = yworld_component_desc(tree->world, component);
    const YSTRUCT_DESC* properties = desc ? desc->properties : 0;
    const u32 count = properties ? properties->property_count : 0;
    for (u32 i = 0; i < count && out_properties; ++i) out_properties[i] = false;
    if (!scene_component_is_in_files(tree, component, desc)) return SCENE_OVERRIDE_NONE;
    const BASE base = base_find(tree, document, entity);
    if (!base.entity) return SCENE_OVERRIDE_NONE;
    const b8 is_there = yworld_has(tree->world, entity, component);
    const PROTO_COMPONENT* was = scene_proto_component(base.entity, component);
    if (!is_there) return was ? SCENE_OVERRIDE_REMOVED : SCENE_OVERRIDE_NONE;
    if (!was) {
        for (u32 i = 0; i < count && out_properties; ++i) out_properties[i] = true;
        return SCENE_OVERRIDE_ADDED;
    }
    if (!desc->size) return SCENE_OVERRIDE_NONE;
    const void* there = yworld_get(tree->world, entity, component);
    const SCENE_ENTITY_COMP* scene_entity = yworld_get(tree->world, entity, tree->scene_entity);
    void* made = was->has_handles ? value_make(&base, was, desc, 0) : 0;
    const void* value = made ? made : was->value;
    YTEXT* kept = has_kept(&base, scene_entity) ? kept_parse(scene_entity) : 0;
    const YTEXT_VALUE* override = kept ? override_find(kept, desc->name) : 0;
    E_SCENE_OVERRIDE state = SCENE_OVERRIDE_NONE;
    for (u32 i = 0; i < count; ++i) {
        const YPROPERTY_DESC* property = &properties->properties[i];
        const b8 is_other = !yproperty_equals(property, yproperty_get(property, there), yproperty_get(property, value)) ||
            (override && override->type == YTEXT_TYPE_TABLE && ytext_get(override->table, property->name));
        if (!is_other) continue;
        state = SCENE_OVERRIDE_CHANGED;
        if (out_properties) out_properties[i] = true;
    }
    if (kept) ytext_destroy(kept);
    if (made) yfree(made);
    return state;
}

const char* scene_instance_path(SCENE_TREE* tree, ENTITY_HANDLE document, ENTITY_HANDLE entity) {
    const BASE base = base_find(tree, document, entity);
    return base.entity ? base.instance->source->path : 0;
}

static b8 can_change(const SCENE_TREE* tree) {
    if (!yworld_is_busy(tree->world)) return true;
    PRINT_ERROR("Overrides can't be reverted while a query runs, or in a component's init or drop.");
    return false;
}

static b8 property_revert(SCENE_TREE* tree, SCENE_UNDO* undo, ENTITY_HANDLE document, ENTITY_HANDLE entity, COMPONENT_ID component, yname property_name) {
    if (!can_change(tree)) return false;
    const BASE base = base_find(tree, document, entity);
    const COMPONENT_DESC* desc = yworld_component_desc(tree->world, component);
    const YPROPERTY_DESC* property = desc && desc->properties ? ystruct_property_find(desc->properties, property_name) : 0;
    const PROTO_COMPONENT* was = base.entity ? scene_proto_component(base.entity, component) : 0;
    if (!was || !property || !yworld_has(tree->world, entity, component)) return false;
    void* value = value_make(&base, was, desc, 0);
    const b8 ok = override_forget(tree, undo, &base, entity, desc->name, property->name) &&
        (undo ? scene_undo_property_set(undo, entity, component, property_name, yproperty_get(property, value))
              : yworld_property_set(tree->world, entity, component, property_name, yproperty_get(property, value)));
    yfree(value);
    return ok;
}

b8 scene_property_revert(SCENE_TREE* tree, ENTITY_HANDLE document, ENTITY_HANDLE entity, COMPONENT_ID component, yname property_name) {
    return property_revert(tree, 0, document, entity, component, property_name);
}

static b8 component_add(SCENE_TREE* tree, SCENE_UNDO* undo, ENTITY_HANDLE entity, COMPONENT_ID component, const void* value) {
    return undo ? scene_undo_component_add(undo, entity, component, value) : yworld_add(tree->world, entity, component, value);
}

static b8 component_revert(SCENE_TREE* tree, SCENE_UNDO* undo, const BASE* base, ENTITY_HANDLE entity, COMPONENT_ID component, const COMPONENT_DESC* desc, const ENTITY_HANDLE* entities) {
    const PROTO_COMPONENT* was = scene_proto_component(base->entity, component);
    if (!was) {
        if (!yworld_has(tree->world, entity, component)) return true;
        return undo ? scene_undo_component_remove(undo, entity, component) : yworld_remove(tree->world, entity, component);
    }
    if (!desc->size) return component_add(tree, undo, entity, component, 0);
    void* value = value_make(base, was, desc, entities);
    const void* there = yworld_get(tree->world, entity, component);
    const b8 ok = (there && ystruct_equals(desc->properties, there, value)) || component_add(tree, undo, entity, component, value);
    yfree(value);
    return ok;
}

static b8 whole_component_revert(SCENE_TREE* tree, SCENE_UNDO* undo, ENTITY_HANDLE document, ENTITY_HANDLE entity, COMPONENT_ID component) {
    if (!can_change(tree)) return false;
    const BASE base = base_find(tree, document, entity);
    const COMPONENT_DESC* desc = yworld_component_desc(tree->world, component);
    if (!base.entity || !scene_component_is_in_files(tree, component, desc)) return false;
    return override_forget(tree, undo, &base, entity, desc->name, 0) && component_revert(tree, undo, &base, entity, component, desc, 0);
}

b8 scene_component_revert(SCENE_TREE* tree, ENTITY_HANDLE document, ENTITY_HANDLE entity, COMPONENT_ID component) {
    return whole_component_revert(tree, 0, document, entity, component);
}

// The scopes in the instance that are there. All of them are above an entity.
static void scopes_find(SCENE_TREE* tree, const PROTO* proto, const ENTITY_HANDLE* entities, SCENE_SCOPE** out_scopes) {
    for (u32 i = 0; i < proto->entity_count; ++i) {
        const SCENE_ENTITY_COMP* scene_entity = yworld_get(tree->world, entities[i], tree->scene_entity);
        SCENE_SCOPE* scope = scene_entity ? scene_entity->scope : 0;
        for (u32 k = proto->entities[i].scope; k && scope; k = proto->scopes[k].parent, scope = scope->parent) out_scopes[k] = scope;
    }
}

// Whether an entity of the PROTO is below a new one that comes at or after `first`.
static b8 is_below_new(const PROTO* proto, const b8* was_there, u32 place, u32 first) {
    while (!was_there[proto->entities[place].parent]) place = proto->entities[place].parent;
    return place >= first;
}

static b8 parent_change(SCENE_TREE* tree, SCENE_UNDO* undo, ENTITY_HANDLE entity, ENTITY_HANDLE parent) {
    return undo ? scene_undo_parent_set(undo, entity, parent) : scene_tree_parent_set(tree, entity, parent);
}

static b8 instance_revert(SCENE_TREE* tree, SCENE_UNDO* undo, ENTITY_HANDLE document, ENTITY_HANDLE root) {
    if (!can_change(tree)) return false;
    BASE base = base_find(tree, document, root);
    if (!base.entity || base.place) return false;
    YWORLD* world = tree->world;
    const PROTO* proto = &base.instance->source->proto;
    ENTITY_HANDLE* entities = entities_find(&base);
    b8* was_there = yallocate_aligned(proto->entity_count, 1, MEMORY_TAG_SCENE);
    for (u32 i = 0; i < proto->entity_count; ++i) was_there[i] = entity_handle_is_valid(entities[i]);
    SCENE_SCOPE** scopes = yallocate_aligned(sizeof(SCENE_SCOPE*) * proto->scope_count * 2, 8, MEMORY_TAG_SCENE);
    yzero_memory(scopes, sizeof(SCENE_SCOPE*) * proto->scope_count * 2);
    SCENE_SCOPE** old_scopes = scopes + proto->scope_count;
    scopes_find(tree, proto, entities, scopes);
    scopes[0] = base.instance;
    memcpy(old_scopes, scopes, sizeof(SCENE_SCOPE*) * proto->scope_count);

    b8 ok = scene_proto_spawn(tree, proto, ENTITY_HANDLE_INVALID, entities, scopes);
    for (u32 i = 1; i < proto->scope_count && ok; ++i) {
        if (proto->scopes[i].root != NO_PLACE) scopes[i]->root = entities[proto->scopes[i].root];
        if (!old_scopes[i]) scene_scope_release(tree, scopes[i]);
    }
    for (u32 i = 1; i < proto->entity_count && ok && undo; ++i) {
        // Below a new one is only what is new.
        if (was_there[i] || !was_there[proto->entities[i].parent]) continue;
        ok = scene_undo_spawned(undo, entities[i]);
        if (ok) continue;
        // These and the next ones aren't in the journal, which takes back the rest.
        for (u32 k = proto->entity_count; --k >= i;) {
            if (!was_there[k] && is_below_new(proto, was_there, k, i)) yworld_despawn(world, entities[k]);
        }
    }
    MAP known = {0};
    for (u32 i = 0; i < proto->entity_count && ok; ++i) map_put(&known, (u64)entities[i].index + 1, 1);
    if (ok) {
        // The root can have come below one that was elsewhere. Then it goes to where that one is.
        ENTITY_HANDLE above = ENTITY_HANDLE_INVALID;
        for (ENTITY_HANDLE at = root; entity_handle_is_valid(at);) {
            const HIERARCHY_COMP* links = yworld_get(world, at, tree->hierarchy);
            if (!links) break;
            if (!entity_handle_equals(at, root) && map_get(&known, (u64)at.index + 1)) above = links->parent;
            at = links->parent;
        }
        if (entity_handle_is_valid(above)) ok = parent_change(tree, undo, root, above);
    }
    // First to the root, so that none is below one that it has to be above.
    for (u32 i = 1; i < proto->entity_count && ok; ++i) ok = parent_change(tree, undo, entities[i], root);
    for (u32 i = 1; i < proto->entity_count && ok; ++i) ok = parent_change(tree, undo, entities[i], entities[proto->entities[i].parent]);
    if (ok) {
        // What is left was added.
        for (u32 i = 0; i < proto->entity_count && ok; ++i) {
            const HIERARCHY_COMP* links = yworld_get(world, entities[i], tree->hierarchy);
            for (ENTITY_HANDLE child = links ? links->first_child : ENTITY_HANDLE_INVALID; entity_handle_is_valid(child) && ok;) {
                const ENTITY_HANDLE next = ((const HIERARCHY_COMP*)yworld_get(world, child, tree->hierarchy))->next_sibling;
                if (!map_get(&known, (u64)child.index + 1)) ok = undo ? scene_undo_despawn(undo, child) : yworld_despawn(world, child);
                child = next;
            }
        }
    }
    map_destroy(&known);
    for (u32 i = 0; i < proto->entity_count && ok; ++i) {
        if (!was_there[i]) continue;
        base.entity = &proto->entities[i];
        SCENE_ENTITY_COMP* scene_entity = yworld_get(world, entities[i], tree->scene_entity);
        if (has_kept(&base, scene_entity)) {
            ok = !undo || scene_undo_kept_push(undo, entities[i]);
            if (!ok) break;
            scene_kept_free(tree, scene_entity);
        }
        for (COMPONENT_ID component = 1; component <= yworld_component_count(world) && ok; ++component) {
            const COMPONENT_DESC* desc = yworld_component_desc(world, component);
            if (!scene_component_is_in_files(tree, component, desc) || (!i && (component == tree->name || component == tree->transform))) continue;
            ok = component_revert(tree, undo, &base, entities[i], component, desc, entities);
        }
    }
    if (!ok) PRINT_ERROR("There is no memory to revert a scene.");
    yfree(scopes);
    yfree(was_there);
    yfree(entities);
    return ok;
}

b8 scene_instance_revert(SCENE_TREE* tree, ENTITY_HANDLE document, ENTITY_HANDLE root) {
    return instance_revert(tree, 0, document, root);
}

// ---- With undo ----

// All of it or nothing, also in a larger group.
static b8 group_end(SCENE_UNDO* undo, b8 ok) {
    YUNDO* journal = scene_undo_journal(undo);
    if (ok) {
        yundo_group_end(journal);
    } else {
        yundo_group_cancel(journal);
    }
    return ok;
}

b8 scene_undo_property_revert(SCENE_UNDO* undo, ENTITY_HANDLE document, ENTITY_HANDLE entity, COMPONENT_ID component, yname property) {
    if (!yundo_group_begin(scene_undo_journal(undo), 0)) return false;
    return group_end(undo, property_revert(scene_undo_tree(undo), undo, document, entity, component, property));
}

b8 scene_undo_component_revert(SCENE_UNDO* undo, ENTITY_HANDLE document, ENTITY_HANDLE entity, COMPONENT_ID component) {
    if (!yundo_group_begin(scene_undo_journal(undo), 0)) return false;
    return group_end(undo, whole_component_revert(scene_undo_tree(undo), undo, document, entity, component));
}

b8 scene_undo_instance_revert(SCENE_UNDO* undo, ENTITY_HANDLE document, ENTITY_HANDLE root) {
    if (!yundo_group_begin(scene_undo_journal(undo), 0)) return false;
    return group_end(undo, instance_revert(scene_undo_tree(undo), undo, document, root));
}
