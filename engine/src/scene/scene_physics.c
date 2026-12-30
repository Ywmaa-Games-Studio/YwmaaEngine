#include "scene_physics.h"

#include "collider_shapes.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "math/ymath.h"
#include "scene_bodies.h"
#include "yworld_internal.h"
#include "yworld_jobs.h"

#include <stdlib.h>
#include <string.h>

#define NO_BODY 0xFFFFFFFFU
#define NOT_IN_LIST 0xFFFFFFFFU
#define AWAKE_BATCH 256U

typedef enum BODY_KIND {
    BODY_KIND_NONE,  // Nothing that collides, but the entity could.
    BODY_KIND_STATIC,
    BODY_KIND_KINEMATIC,
    BODY_KIND_DYNAMIC,
    BODY_KIND_AREA,
    BODY_KIND_CHARACTER,
} BODY_KIND;

typedef struct PLACE {
    Vector3 position;
    Quaternion rotation;
} PLACE;

// What the physics can be told about a body while it exists.
typedef struct BODY_SETTINGS {
    f32 friction, restitution;
    u32 layer, mask;
    f32 mass, linear_damping, angular_damping, gravity_factor;
    b8 is_continuous, never_sleeps, reports_contacts;
} BODY_SETTINGS;

typedef enum BODY_LIST {
    LIST_TOUCHED,    // To look at before the next step.
    LIST_MOVING,     // Drawn differently from the last picture.
    LIST_KINEMATIC,  // Kinematic ones that move, or did in the last step.
    LIST_FORCED,     // With a constant force.
    LIST_FOLLOWERS,  // Below another body.
    LIST_CHARACTERS,
    LIST_COUNT,
} BODY_LIST;

typedef struct CHARACTER {
    YPHYS_CHARACTER_HANDLE handle;
    YPHYS_CHARACTER_DESC desc;  // What the physics know.
    Matrice4 scale;
    YPHYS_CHARACTER_STATE state;  // After the last step.
    u32 first_carried;  // In `carried`: what is below it.
} CHARACTER;

typedef struct CARRIED {
    YPHYS_BODY_HANDLE body;
    u32 next;
} CARRIED;

typedef struct BODY {
    ENTITY_HANDLE entity;  // Invalid: unused, and `next_free` is the next one.
    u32 serial;            // Another one whenever the index is used again.
    u32 next_free;
    u32 at[LIST_COUNT];  // Where it is in each list.
    u8 kind;
    b8 has_target;   // Kinematic: it goes to `place` in the next step.
    b8 is_teleport;  // The next change of its Transform isn't a movement.
    b8 is_resting;   // Dynamic: it sleeps, and its last place is known. Character: it stands still.
    b8 has_parent;   // Something above it has a Transform that isn't at 0.
    b8 is_parent_mirrored;
    b8 reports_stay;
    b8 detects_static;
    u8 warnings;
    u32 depth;
    u64 awake_step;  // The last step after which it was awake.

    YPHYS_BODY_HANDLE body;
    COLLIDER_SHAPE* shape;
    CHARACTER* character;  // `body` is then its own, which others notice.
    BODY_SETTINGS settings;
    Vector3 constant_force;
    // What the components had when they were last looked at or written, to know what somebody else changed.
    TRANSFORM_COMP seen;
    Vector3 seen_linear, seen_angular;

    PLACE place;     // In the world, after the last step.
    PLACE from, to;  // Drawn between these. Dynamic and characters: in the world. Kinematic: as in its Transform.
    Matrice4 parent;  // Only with has_parent, as the next two.
    Matrice4 parent_inverse;
    Quaternion parent_rotation;
} BODY;

enum { WARNED_NO_COLLIDER = 1, WARNED_NO_TRANSFORM = 2, WARNED_MESH = 4, WARNED_SHEARED = 8, WARNED_AREA = 16, WARNED_CHARACTER = 32, WARNED_CHARACTER_SHAPE = 64 };

typedef struct PAIR {
    u32 a, b;  // Bodies. In an area's pair, a is the area.
    u32 serial_a, serial_b;
    ENTITY_HANDLE entity_a, entity_b;
    b8 is_area;
    b8 reports_stay;
    Vector3 position;
    Vector3 normal;
} PAIR;

typedef struct BUFFER {
    void* items;
    u32 count;
    u32 capacity;
} BUFFER;

struct SCENE_PHYSICS {
    SCENE_PHYSICS_CONFIG config;
    SCENE_TREE* tree;
    YFIXED_STEPPER stepper;
    COLLIDER_SHAPES shapes;
    b8 has_world;
    b8 has_no_world;  // It couldn't be created: there is no backend.
    b8 is_full;       // Somebody was told.
    b8 is_in_step;
    b8 is_updating;
    b8 is_drawing;  // scene_physics_update was used, so there are places between two steps.
    b8 is_closing;
    b8 warned_full;
    u64 step;

    BODY* bodies;
    u32 body_capacity;
    u32 body_count;
    u32 first_free;
    BUFFER lists[LIST_COUNT];  // u32
    b8 followers_unsorted;

    BUFFER marked;   // ENTITY_HANDLE
    BUFFER pieces;   // COLLIDER_PIECE
    BUFFER members;  // ENTITY_HANDLE: the Colliders of a body
    BUFFER carried;  // CARRIED
    BUFFER ignored;  // YPHYS_BODY_HANDLE

    BUFFER pairs[2];  // PAIR
    u32 pairs_now;    // Which of the two is that of the last step.
    BUFFER area_events;
    BUFFER contact_events;
    u32 area_events_step;  // Where those of the last step start.
    u32 contact_events_step;
    b8 is_new_frame;  // The next step starts the events again.
    b8 had_step;      // In the last scene_physics_update.
};

//START Memory

static void* buffer_add(BUFFER* buffer, u32 item_size) {
    if (buffer->count == buffer->capacity) {
        const u32 capacity = buffer->capacity ? buffer->capacity * 2 : 64;
        void* grown = yreallocate(buffer->items, (u64)buffer->capacity * item_size, (u64)capacity * item_size, MEMORY_TAG_PHYSICS);
        if (!grown) {
            PRINT_ERROR("No memory for the physics of a scene.");
            return 0;
        }
        buffer->items = grown;
        buffer->capacity = capacity;
    }
    return (u8*)buffer->items + (u64)buffer->count++ * item_size;
}
#define BUFFER_ADD(buffer, type, ...)                         \
    do {                                                      \
        type* new_item = buffer_add((buffer), sizeof(type));  \
        if (new_item) *new_item = (__VA_ARGS__);              \
    } while (0)

static void buffer_free(BUFFER* buffer) {
    if (buffer->items) yfree(buffer->items);
    *buffer = (BUFFER){0};
}

// The lists have room for all bodies, so adding never fails: it also happens while an entity is removed.
static void list_add(SCENE_PHYSICS* physics, BODY_LIST list, u32 index) {
    BODY* body = &physics->bodies[index];
    if (body->at[list] != NOT_IN_LIST) return;
    BUFFER* buffer = &physics->lists[list];
    body->at[list] = buffer->count;
    ((u32*)buffer->items)[buffer->count++] = index;
    if (list == LIST_FOLLOWERS) physics->followers_unsorted = true;
}

static void list_remove(SCENE_PHYSICS* physics, BODY_LIST list, u32 index) {
    BODY* body = &physics->bodies[index];
    const u32 at = body->at[list];
    if (at == NOT_IN_LIST) return;
    BUFFER* buffer = &physics->lists[list];
    const u32 last = ((u32*)buffer->items)[--buffer->count];
    ((u32*)buffer->items)[at] = last;
    physics->bodies[last].at[list] = at;
    body->at[list] = NOT_IN_LIST;
    if (list == LIST_FOLLOWERS) physics->followers_unsorted = true;
}

static void list_set(SCENE_PHYSICS* physics, BODY_LIST list, u32 index, b8 is_in) {
    if (is_in) list_add(physics, list, index);
    else list_remove(physics, list, index);
}

static b8 bodies_grow(SCENE_PHYSICS* physics) {
    const u32 old = physics->body_capacity, capacity = old ? old * 2 : 256;
    for (u32 i = 0; i < LIST_COUNT; ++i) {
        void* grown = yreallocate(physics->lists[i].items, (u64)old * sizeof(u32), (u64)capacity * sizeof(u32), MEMORY_TAG_PHYSICS);
        if (!grown) return false;
        physics->lists[i].items = grown;
    }
    BODY* grown = yreallocate_aligned(physics->bodies, (u64)old * sizeof(BODY), (u64)capacity * sizeof(BODY), _Alignof(BODY), MEMORY_TAG_PHYSICS);
    if (!grown) return false;
    physics->bodies = grown;
    for (u32 i = capacity; i-- > old;) {
        grown[i] = (BODY){.next_free = physics->first_free};
        physics->first_free = i;
    }
    physics->body_capacity = capacity;
    return true;
}

//END Memory

//START Places

// For a parent that is mirrored: turns as they are in the mirror.
static Quaternion mirrored(Quaternion q) {
    return (Quaternion){q.x, -q.y, -q.z, q.w};
}

static Quaternion unit(Quaternion q) {
    const f32 length = Quaternion_normal(q);
    return length > 0.0f ? (Quaternion){q.x / length, q.y / length, q.z / length, q.w / length} : Quaternion_identity();
}

static PLACE place_from_local(const BODY* body, PLACE local) {
    local.rotation = unit(local.rotation);
    if (!body->has_parent) return local;
    const Quaternion turn = body->is_parent_mirrored ? mirrored(local.rotation) : local.rotation;
    return (PLACE){Vector3_transform(local.position, body->parent), unit(Quaternion_multiply(body->parent_rotation, turn))};
}

static PLACE place_to_local(const BODY* body, PLACE place) {
    if (!body->has_parent) return place;
    const Quaternion turn = unit(Quaternion_multiply(Quaternion_conjugate(body->parent_rotation), place.rotation));
    return (PLACE){Vector3_transform(place.position, body->parent_inverse), body->is_parent_mirrored ? mirrored(turn) : turn};
}

static PLACE place_between(PLACE from, PLACE to, f32 part) {
    if (Quaternion_dot(from.rotation, to.rotation) < 0.0f) from.rotation = (Quaternion){-from.rotation.x, -from.rotation.y, -from.rotation.z, -from.rotation.w};
    PLACE place;
    for (u32 i = 0; i < 3; ++i) place.position.elements[i] = from.position.elements[i] + (to.position.elements[i] - from.position.elements[i]) * part;
    for (u32 i = 0; i < 4; ++i) place.rotation.elements[i] = from.rotation.elements[i] + (to.rotation.elements[i] - from.rotation.elements[i]) * part;
    place.rotation = unit(place.rotation);
    return place;
}

static b8 places_equal(const PLACE* a, const PLACE* b) {
    return memcmp(a, b, sizeof(PLACE)) == 0;
}

// Takes where the parent is. False if that is the same as before.
static b8 parent_take(BODY* body, const Matrice4* parent) {
    const Matrice4 none = Matrice4_identity();
    const b8 has_parent = memcmp(parent, &none, sizeof(none)) != 0;
    if (has_parent == body->has_parent && (!has_parent || memcmp(parent, &body->parent, sizeof(*parent)) == 0)) return false;
    body->has_parent = has_parent;
    body->is_parent_mirrored = false;
    if (!has_parent) return true;
    const PLACE_PARTS parts = place_parts_get(parent);
    body->parent = *parent;
    body->parent_inverse = Matrice4_inverse(*parent);
    body->parent_rotation = parts.rotation;
    body->is_parent_mirrored = parts.scale.x < 0.0f;
    return true;
}

static ENTITY_HANDLE parent_entity(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    const HIERARCHY_COMP* links = yworld_get(tree->world, entity, tree->hierarchy);
    return links ? links->parent : ENTITY_HANDLE_INVALID;
}

static void parent_matrix_get(const SCENE_TREE* tree, ENTITY_HANDLE entity, b8 is_drawn, Matrice4* out_matrix) {
    const ENTITY_HANDLE parent = parent_entity(tree, entity);
    if (!entity_handle_is_valid(parent) || !scene_tree_matrix_get(tree, parent, is_drawn, out_matrix)) *out_matrix = Matrice4_identity();
}

//END Places

//START Which Colliders are one body

static BODY* body_from_link(const SCENE_PHYSICS* physics, ENTITY_HANDLE entity, COMPONENT_ID link_type) {
    const PHYSICS_LINK_COMP* link = yworld_get(physics->tree->world, entity, link_type);
    if (!link || link->body >= physics->body_capacity) return 0;
    BODY* body = &physics->bodies[link->body];
    return body->serial == link->serial && entity_handle_is_valid(body->entity) ? body : 0;
}

// An entity that has a link, or is removed.
static void link_dropped(void* components, u32 count, void* user_data) {
    SCENE_PHYSICS* physics = user_data;
    if (physics->is_closing) return;
    for (u32 i = 0; i < count; ++i) {
        const PHYSICS_LINK_COMP* link = &((const PHYSICS_LINK_COMP*)components)[i];
        if (link->body >= physics->body_capacity) continue;
        const BODY* body = &physics->bodies[link->body];
        if (body->serial == link->serial && entity_handle_is_valid(body->entity)) list_add(physics, LIST_TOUCHED, link->body);
    }
}

static void link_set(SCENE_PHYSICS* physics, ENTITY_HANDLE entity, COMPONENT_ID link_type, u32 index) {
    const PHYSICS_LINK_COMP link = {index, physics->bodies[index].serial};
    PHYSICS_LINK_COMP* old = yworld_get(physics->tree->world, entity, link_type);
    if (old) *old = link;  // Not yworld_add: nobody has to look at the old body again.
    else yworld_add(physics->tree->world, entity, link_type, &link);
}

// The entity gets a body, or has one, which is looked at before the next step.
static void entity_touch(SCENE_PHYSICS* physics, ENTITY_HANDLE entity) {
    const BODY* body = body_from_link(physics, entity, physics->tree->physics_body);
    if (!body) {
        if (physics->first_free == NO_BODY && !bodies_grow(physics)) {
            PRINT_ERROR("No memory for the bodies of a scene.");
            return;
        }
        const u32 index = physics->first_free;
        BODY* taken = &physics->bodies[index];
        physics->first_free = taken->next_free;
        *taken = (BODY){.entity = entity, .serial = taken->serial + 1, .next_free = NO_BODY};
        for (u32 i = 0; i < LIST_COUNT; ++i) taken->at[i] = NOT_IN_LIST;
        ++physics->body_count;
        link_set(physics, entity, physics->tree->physics_body, index);
        body = taken;
    }
    list_add(physics, LIST_TOUCHED, (u32)(body - physics->bodies));
}

// Finds what could be a part of a body, or was.
static void entity_look(SCENE_PHYSICS* physics, ENTITY_HANDLE entity) {
    const SCENE_TREE* tree = physics->tree;
    const COMPONENT_ID links[] = {tree->physics_body, tree->physics_collider};
    for (u32 i = 0; i < 2; ++i) {
        const BODY* body = body_from_link(physics, entity, links[i]);
        if (body) list_add(physics, LIST_TOUCHED, (u32)(body - physics->bodies));
    }
    if (collider_is_group(tree, entity)) entity_touch(physics, entity);
    if (yworld_has(tree->world, entity, tree->collider)) {
        const ENTITY_HANDLE owner = collider_owner_get(tree, entity);
        entity_touch(physics, owner);
        const BODY* body = body_from_link(physics, owner, tree->physics_body);
        if (body) link_set(physics, entity, tree->physics_collider, (u32)(body - physics->bodies));
    } else if (yworld_has(tree->world, entity, tree->physics_collider)) {
        yworld_remove(tree->world, entity, tree->physics_collider);
    }
}

static void mark_new(SCENE_PHYSICS* physics, COMPONENT_ID component, COMPONENT_ID link) {
    YQUERY query = yquery_begin(physics->tree->world, &(YQUERY_DESC){.with = {component}, .without = {link}});
    while (yquery_next(&query)) yquery_tag_add(&query, physics->tree->unseen);
}

static void marked_collect(SCENE_PHYSICS* physics, COMPONENT_ID tag, COMPONENT_ID but_not) {
    const SCENE_TREE* tree = physics->tree;
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tag}, .without = {but_not}});
    while (yquery_next(&query)) {
        const HIERARCHY_COMP* links = yquery_column(&query, tree->hierarchy);
        // Most of what moves in a game has nothing to do with physics.
        const COMPONENT_ID types[] = {tree->physics_body, tree->physics_collider, tree->rigid_body, tree->collider, tree->trigger_area, tree->character_controller};
        b8 is_relevant = false;
        for (u32 i = 0; i < 6; ++i) is_relevant |= yquery_column(&query, types[i]) != 0;
        for (u32 i = 0; i < query.count; ++i) {
            if (is_relevant || (links && entity_handle_is_valid(links[i].first_child))) BUFFER_ADD(&physics->marked, ENTITY_HANDLE, query.entities[i]);
        }
    }
}

static b8 is_below_marked(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    for (ENTITY_HANDLE above = parent_entity(tree, entity); entity_handle_is_valid(above); above = parent_entity(tree, above)) {
        if (yworld_has(tree->world, above, tree->dirty) || yworld_has(tree->world, above, tree->unseen)) return true;
    }
    return false;
}

//END Which Colliders are one body

//START Looking at what changed

static void warn(BODY* body, const SCENE_TREE* tree, u8 warning, const char* text) {
    if (body->warnings & warning) return;
    body->warnings |= warning;
    const NAME_COMP* name = yworld_get(tree->world, body->entity, tree->name);
    (void)name, (void)text;
    PRINT_WARNING("Physics of '%s': %s", name && name->name ? yname_string(name->name) : "an entity", text);
}

static void physics_body_remove(SCENE_PHYSICS* physics, u32 index) {
    BODY* body = &physics->bodies[index];
    if (body->character) {
        yphysics_character_destroy(physics->shapes.world, body->character->handle);
        yfree(body->character);
        body->character = 0;
    } else if (body->body.generation) {
        yphysics_body_destroy(physics->shapes.world, body->body);
    }
    collider_shape_release(&physics->shapes, body->shape);
    body->body = (YPHYS_BODY_HANDLE){0};
    body->shape = 0;
    body->kind = BODY_KIND_NONE;
    body->has_target = false;
    list_remove(physics, LIST_KINEMATIC, index);
    list_remove(physics, LIST_FORCED, index);
    list_remove(physics, LIST_MOVING, index);
    list_remove(physics, LIST_CHARACTERS, index);
    // Then it is drawn where its Transform says.
    if (yworld_is_alive(physics->tree->world, body->entity)) yworld_remove(physics->tree->world, body->entity, physics->tree->drawn_transform);
}

static void body_release(SCENE_PHYSICS* physics, u32 index) {
    const SCENE_TREE* tree = physics->tree;
    BODY* body = &physics->bodies[index];
    physics_body_remove(physics, index);
    for (u32 i = 0; i < LIST_COUNT; ++i) list_remove(physics, (BODY_LIST)i, index);
    const ENTITY_HANDLE entity = body->entity;
    body->entity = ENTITY_HANDLE_INVALID;
    body->next_free = physics->first_free;
    physics->first_free = index;
    --physics->body_count;
    if (!yworld_is_alive(tree->world, entity)) return;
    yworld_remove(tree->world, entity, tree->physics_body);
}

static b8 world_ensure(SCENE_PHYSICS* physics) {
    if (physics->has_world) return true;
    if (physics->has_no_world) return false;
    const YPHYSICS_WORLD_CONFIG config = {
        .has_gravity = physics->config.has_gravity,
        .gravity = physics->config.gravity,
        .max_bodies = physics->config.max_bodies ? physics->config.max_bodies : YMAX(4096U, physics->body_count * 2U),
        .single_threaded = physics->config.single_threaded,
    };
    physics->has_world = yphysics_world_create(&config, &physics->shapes.world);
    physics->has_no_world = !physics->has_world;
    if (physics->has_no_world) PRINT_WARNING("The scene has bodies, but no physics: %s. Nothing falls.", yphysics_is_available() ? "their world can't be created" : "this program was built without them");
    return physics->has_world;
}

// From a Collider to the body that it is a part of. `scale` is what the body's own scale and those above make of it.
static Matrice4 member_place(const SCENE_TREE* tree, ENTITY_HANDLE member, ENTITY_HANDLE owner, const Matrice4* scale) {
    Matrice4 place = Matrice4_identity();
    b8 has_any = false;
    for (ENTITY_HANDLE entity = member; !entity_handle_equals(entity, owner); entity = parent_entity(tree, entity)) {
        const TRANSFORM_COMP* transform = yworld_get(tree->world, entity, tree->transform);
        if (!transform) continue;
        const Matrice4 local = transform_comp_matrix(transform);
        place = has_any ? Matrice4_multiply(place, local) : local;
        has_any = true;
    }
    return has_any ? Matrice4_multiply(place, *scale) : *scale;
}

// What is left of the entity's matrix when the body's place is taken out of it.
static Matrice4 scale_get(const BODY* body, const TRANSFORM_COMP* transform) {
    const Matrice4 scale = Matrice4_scale(transform->scale);
    if (!body->has_parent) return scale;
    Matrice4 parent = body->parent;
    parent.data[12] = parent.data[13] = parent.data[14] = 0.0f;
    const PLACE_PARTS parts = place_parts_get(&parent);
    const Vector3 size = parts.scale;
    // The usual ones without rounding, so that turning a parent makes no other shape.
    if (size.x > 0.0f && !parts.is_sheared && yabs(size.x - size.y) < 0.0001f * size.x && yabs(size.x - size.z) < 0.0001f * size.x) {
        return yabs(size.x - 1.0f) < 0.0001f ? scale : Matrice4_scale(Vector3_multiply_scalar(transform->scale, size.x));
    }
    TRANSFORM_COMP local = *transform;
    local.position = Vector3_zero();
    local.rotation = unit(local.rotation);
    const TRANSFORM_COMP turn = {.rotation = Quaternion_conjugate(place_from_local(body, (PLACE){.rotation = local.rotation}).rotation), .scale = {{{1, 1, 1}}}};
    return Matrice4_multiply(Matrice4_multiply(transform_comp_matrix(&local), parent), transform_comp_matrix(&turn));
}

// The entity itself, and what is below it up to other bodies.
static void members_collect(SCENE_PHYSICS* physics, ENTITY_HANDLE owner, b8 only_itself) {
    const SCENE_TREE* tree = physics->tree;
    physics->members.count = 0;
    ENTITY_HANDLE entity = owner;
    for (;;) {
        const HIERARCHY_COMP* links = yworld_get(tree->world, entity, tree->hierarchy);
        const b8 is_owner = entity_handle_equals(entity, owner);
        const b8 is_other = !is_owner && collider_is_group(tree, entity) && yworld_has(tree->world, entity, tree->transform);
        if (!is_other && yworld_has(tree->world, entity, tree->collider)) BUFFER_ADD(&physics->members, ENTITY_HANDLE, entity);
        if (only_itself || !links) return;
        if (!is_other && entity_handle_is_valid(links->first_child)) {
            entity = links->first_child;
            continue;
        }
        while (!entity_handle_equals(entity, owner) && !entity_handle_is_valid(links->next_sibling)) {
            entity = links->parent;
            links = yworld_get(tree->world, entity, tree->hierarchy);
        }
        if (entity_handle_equals(entity, owner)) return;
        entity = links->next_sibling;
    }
}

static void settings_apply(SCENE_PHYSICS* physics, BODY* body, const BODY_SETTINGS* now) {
    const YPHYSICS_WORLD world = physics->shapes.world;
    const BODY_SETTINGS* old = &body->settings;
    if (now->friction != old->friction || now->restitution != old->restitution) yphysics_body_material_set(world, body->body, now->friction, now->restitution);
    if (now->layer != old->layer || now->mask != old->mask) yphysics_body_layers_set(world, body->body, now->layer, now->mask);
    if (body->kind == BODY_KIND_DYNAMIC) {
        if (now->mass != old->mass) yphysics_body_mass_set(world, body->body, now->mass);
        if (now->linear_damping != old->linear_damping || now->angular_damping != old->angular_damping) yphysics_body_damping_set(world, body->body, now->linear_damping, now->angular_damping);
        if (now->gravity_factor != old->gravity_factor) yphysics_body_gravity_factor_set(world, body->body, now->gravity_factor);
        if (now->is_continuous != old->is_continuous) yphysics_body_continuous_set(world, body->body, now->is_continuous);
        if (now->never_sleeps != old->never_sleeps) yphysics_body_never_sleeps_set(world, body->body, now->never_sleeps);
    }
    if (now->reports_contacts != old->reports_contacts && body->kind != BODY_KIND_AREA) yphysics_body_reports_contacts_set(world, body->body, now->reports_contacts);
    body->settings = *now;
}

static b8 physics_body_create(SCENE_PHYSICS* physics, u32 index, const RIGID_BODY_COMP* rigid) {
    BODY* body = &physics->bodies[index];
    const BODY_SETTINGS* settings = &body->settings;
    const b8 is_dynamic = body->kind == BODY_KIND_DYNAMIC;
    const YPHYS_BODY_DESC desc = {
        .type = is_dynamic ? YPHYS_BODY_TYPE_DYNAMIC : body->kind == BODY_KIND_STATIC ? YPHYS_BODY_TYPE_STATIC : YPHYS_BODY_TYPE_KINEMATIC,
        .shape = body->shape->shape,
        .position = body->place.position,
        .rotation = body->place.rotation,
        .linear_velocity = is_dynamic ? rigid->linear_velocity : Vector3_zero(),
        .angular_velocity = is_dynamic ? rigid->angular_velocity : Vector3_zero(),
        .friction = settings->friction,
        .restitution = settings->restitution,
        .mass = settings->mass,
        .linear_damping = settings->linear_damping,
        .angular_damping = settings->angular_damping,
        .has_gravity_factor = true,
        .gravity_factor = settings->gravity_factor,
        .has_layers = true,
        .layer = settings->layer,
        .mask = settings->mask,
        .is_continuous = settings->is_continuous,
        .never_sleeps = settings->never_sleeps,
        .is_sensor = body->kind == BODY_KIND_AREA,
        .detects_static = body->detects_static,
        .reports_contacts = settings->reports_contacts,
        .user_data = (u64)body->serial << 32 | index,
    };
    if (yphysics_body_create(physics->shapes.world, &desc, &body->body)) return true;
    body->body = (YPHYS_BODY_HANDLE){0};
    return false;
}

static b8 is_number(f32 number) {
    return number - number == 0.0f;
}

static f32 at_least_0(f32 number) {
    return is_number(number) && number > 0.0f ? number : 0.0f;
}

static Vector3 only_numbers(Vector3 vector) {
    return is_number(vector.x) && is_number(vector.y) && is_number(vector.z) ? vector : Vector3_zero();
}

static b8 is_place(const PLACE* place) {
    b8 ok = true;
    for (u32 i = 0; i < 3; ++i) ok &= is_number(place->position.elements[i]);
    for (u32 i = 0; i < 4; ++i) ok &= is_number(place->rotation.elements[i]);
    return ok;
}

static void transform_write(SCENE_PHYSICS* physics, BODY* body, PLACE local) {
    const SCENE_TREE* tree = physics->tree;
    TRANSFORM_COMP* transform = yworld_get(tree->world, body->entity, tree->transform);
    if (!transform) return;
    transform->position = body->seen.position = local.position;
    transform->rotation = body->seen.rotation = local.rotation;
    yworld_add(tree->world, body->entity, tree->moved, 0);
}

// These go their own way, whatever is above them.
static b8 is_free(u8 kind) {
    return kind == BODY_KIND_DYNAMIC || kind == BODY_KIND_CHARACTER;
}

//START Characters

static YPHYS_CHARACTER_DESC character_desc_get(const BODY* body, u32 index, const CHARACTER_CONTROLLER_COMP* component, const Matrice4* scale) {
    YPHYS_CHARACTER_DESC desc;
    yzero_memory(&desc, sizeof(desc));  // It is compared with memcmp.
    character_size_get(component, scale, &desc.height, &desc.radius);
    desc.up = character_up_get(component);
    desc.slope_limit = deg_to_rad(YMIN(at_least_0(component->slope_limit), 90.0f));
    desc.step_height = at_least_0(component->step_height);
    desc.mass = at_least_0(component->mass);
    desc.push_force = at_least_0(component->push_force);
    desc.is_solid = component->is_solid;
    desc.has_layers = true;
    desc.layer = component->layer;
    desc.mask = component->mask;
    desc.user_data = (u64)body->serial << 32 | index;
    return desc;
}

static void character_state_take(SCENE_PHYSICS* physics, CHARACTER* character) {
    if (!yphysics_character_state_get(physics->shapes.world, character->handle, &character->state)) yzero_memory(&character->state, sizeof(character->state));
}

// `turn`: only turned by somebody, so it doesn't jump to another place.
static void character_refresh(SCENE_PHYSICS* physics, u32 index, const CHARACTER_CONTROLLER_COMP* component, const Matrice4* scale, b8 has_moved, b8 is_only_turned, Quaternion old_rotation) {
    BODY* body = &physics->bodies[index];
    if (!world_ensure(physics)) {
        physics_body_remove(physics, index);
        return;
    }
    if (!body->character) {
        CHARACTER* character = yallocate_aligned(sizeof(CHARACTER), _Alignof(CHARACTER), MEMORY_TAG_PHYSICS);
        if (!character) return;
        yzero_memory(character, sizeof(*character));
        character->desc = character_desc_get(body, index, component, scale);
        YPHYS_CHARACTER_DESC desc = character->desc;
        desc.position = body->place.position;
        if (!yphysics_character_create(physics->shapes.world, &desc, &character->handle)) {
            yfree(character);
            if (!physics->is_full) PRINT_ERROR("A character of the scene can't be created. If there are too many bodies, max_bodies has to be higher. The others aren't in the log.");
            physics->is_full = true;
            return;
        }
        body->character = character;
        body->kind = BODY_KIND_CHARACTER;
        yphysics_character_body_get(physics->shapes.world, character->handle, &body->body);
        character_state_take(physics, character);
        list_add(physics, LIST_CHARACTERS, index);
        body->from = body->to = body->place;
    } else if (is_only_turned) {
        if (!physics->is_in_step) body->from.rotation = unit(Quaternion_multiply(Quaternion_multiply(body->place.rotation, Quaternion_conjugate(old_rotation)), body->from.rotation));
        body->to.rotation = body->place.rotation;
    } else if (has_moved) {
        yphysics_character_position_set(physics->shapes.world, body->character->handle, body->place.position);
        character_state_take(physics, body->character);
        body->from = body->to = body->place;
    }
    body->character->scale = *scale;
    body->is_resting = false;
    list_add(physics, LIST_MOVING, index);
}

//END Characters

// Brings a body up to date with the components.
static void body_refresh(SCENE_PHYSICS* physics, u32 index) {
    const SCENE_TREE* tree = physics->tree;
    BODY* body = &physics->bodies[index];
    const ENTITY_HANDLE entity = body->entity;
    if (!yworld_is_alive(tree->world, entity)) {
        body_release(physics, index);
        return;
    }
    const RIGID_BODY_COMP* rigid = yworld_get(tree->world, entity, tree->rigid_body);
    const TRIGGER_AREA_COMP* area = yworld_get(tree->world, entity, tree->trigger_area);
    const TRANSFORM_COMP* transform = yworld_get(tree->world, entity, tree->transform);
    const CHARACTER_CONTROLLER_COMP* character = yworld_get(tree->world, entity, tree->character_controller);
    const b8 is_owner = (rigid || area || character) && transform;
    if (!rigid && !area && !character && (!yworld_has(tree->world, entity, tree->collider) || !entity_handle_equals(collider_owner_get(tree, entity), entity))) {
        body_release(physics, index);
        return;
    }
    if ((rigid || area || character) && !transform) {
        warn(body, tree, WARNED_NO_TRANSFORM, "it needs a Transform. Without, its RigidBody, TriggerArea or CharacterController does nothing.");
        if (!yworld_has(tree->world, entity, tree->collider) || !entity_handle_equals(collider_owner_get(tree, entity), entity)) {
            physics_body_remove(physics, index);
            return;
        }
        rigid = 0;
        area = 0;
        character = 0;
    }
    if (character && (rigid || area)) {
        warn(body, tree, WARNED_CHARACTER, "it has a CharacterController and also a RigidBody or a TriggerArea, and only the first one works. Put the others on an entity below it.");
        rigid = 0;
        area = 0;
    }
    if (rigid && area) {
        warn(body, tree, WARNED_AREA, "it has a RigidBody and a TriggerArea, and only the first one works. Put the TriggerArea on an entity below it.");
        area = 0;
    }
    static const TRANSFORM_COMP at_parent = TRANSFORM_COMP_DEFAULT;
    const TRANSFORM_COMP now = transform ? *transform : at_parent;

    //START Where it is
    BODY_KIND kind = BODY_KIND_STATIC;
    if (character) kind = BODY_KIND_CHARACTER;
    else if (area) kind = area->is_active ? BODY_KIND_AREA : BODY_KIND_NONE;
    else if (rigid && rigid->type == RIGID_BODY_DYNAMIC) kind = BODY_KIND_DYNAMIC;
    else if (rigid && rigid->type == RIGID_BODY_KINEMATIC) kind = BODY_KIND_KINEMATIC;

    if (body->kind != BODY_KIND_NONE && (body->kind == BODY_KIND_CHARACTER) != (kind == BODY_KIND_CHARACTER)) physics_body_remove(physics, index);

    Matrice4 parent;
    parent_matrix_get(tree, entity, false, &parent);
    const b8 parent_moved = parent_take(body, &parent);
    const HIERARCHY_COMP* links = yworld_get(tree->world, entity, tree->hierarchy);
    body->depth = links ? links->depth : 0;
    b8 is_follower = false;
    for (ENTITY_HANDLE above = parent_entity(tree, entity); is_owner && entity_handle_is_valid(above) && !is_follower; above = parent_entity(tree, above)) {
        is_follower = yworld_has(tree->world, above, tree->rigid_body) || yworld_has(tree->world, above, tree->character_controller);
    }
    list_set(physics, LIST_FOLLOWERS, index, is_follower);

    const b8 is_new = body->kind == BODY_KIND_NONE;
    const PLACE local = {now.position, unit(now.rotation)};
    const b8 local_moved = memcmp(&now.position, &body->seen.position, sizeof(Vector3)) != 0 || memcmp(&now.rotation, &body->seen.rotation, sizeof(Quaternion)) != 0;
    const Quaternion old_rotation = body->place.rotation;
    const b8 is_only_turned = !is_new && !parent_moved && memcmp(&now.position, &body->seen.position, sizeof(Vector3)) == 0;
    b8 has_moved = is_new || local_moved;
    if (!has_moved && parent_moved) {
        // Below another body, a dynamic one goes its own way.
        if (is_follower && is_free(kind) && body->kind == kind) transform_write(physics, body, place_to_local(body, body->place));
        else has_moved = true;
    }
    if (has_moved) {
        const PLACE place = place_from_local(body, local);
        if (!is_place(&place)) return;  // Nobody can say where that is, so it stays.
        body->place = place;
        body->seen = now;
    }
    body->seen.scale = now.scale;
    //END Where it is

    //START Its shape
    const Matrice4 scale = scale_get(body, &now);
    members_collect(physics, entity, !is_owner);
    if (character) {
        if (physics->members.count) warn(body, tree, WARNED_CHARACTER_SHAPE, "the shape of a CharacterController is always its capsule, so the Colliders on it and below it do nothing. One below it works with a RigidBody (Kinematic) or a TriggerArea of its own.");
        character_refresh(physics, index, character, &scale, has_moved, has_moved && is_only_turned, old_rotation);
        return;
    }
    BODY_SETTINGS settings = {.gravity_factor = 1.0f};
    physics->pieces.count = 0;
    for (u32 i = 0; i < physics->members.count; ++i) {
        const ENTITY_HANDLE member = ((const ENTITY_HANDLE*)physics->members.items)[i];
        const COLLIDER_COMP* collider = yworld_get(tree->world, member, tree->collider);
        const Matrice4 place = member_place(tree, member, entity, &scale);
        COLLIDER_PIECE piece;
        u32 flags;
        settings.friction += at_least_0(collider->friction);
        settings.restitution += at_least_0(collider->restitution);
        settings.layer |= collider->layer;
        settings.mask |= collider->mask;
        if (!collider_piece_create(collider, yworld_get(tree->world, member, tree->mesh_instance), &place, kind == BODY_KIND_DYNAMIC || kind == BODY_KIND_AREA, &piece, &flags)) continue;
        if ((flags & COLLIDER_PIECE_MESH_AS_HULL) && kind == BODY_KIND_DYNAMIC) warn(body, tree, WARNED_MESH, "a mesh can't move freely, so a hull around it is used. Choose Hull, or several simple Colliders.");
        if (flags & COLLIDER_PIECE_SHEARED) warn(body, tree, WARNED_SHEARED, "a Collider is turned in something that is larger in one direction. No shape is like that, so it is only about right.");
        BUFFER_ADD(&physics->pieces, COLLIDER_PIECE, piece);
    }
    if (physics->members.count) {
        settings.friction /= (f32)physics->members.count;
        settings.restitution /= (f32)physics->members.count;
    } else if (rigid || area) {
        warn(body, tree, WARNED_NO_COLLIDER, "it has no Collider, so it does nothing. Add one to the entity or below it.");
    }
    if (kind == BODY_KIND_NONE || !physics->pieces.count || !world_ensure(physics)) {
        physics_body_remove(physics, index);
        return;
    }
    const b8 same_shape = body->shape && collider_pieces_equal(body->shape->pieces, body->shape->piece_count, physics->pieces.items, physics->pieces.count);
    //END Its shape

    if (rigid) {
        settings.mass = at_least_0(rigid->mass);
        settings.linear_damping = at_least_0(rigid->linear_damping);
        settings.angular_damping = at_least_0(rigid->angular_damping);
        settings.gravity_factor = is_number(rigid->gravity_factor) ? rigid->gravity_factor : 1.0f;
        settings.is_continuous = rigid->is_continuous;
        settings.reports_contacts = rigid->reports_contacts;
    }
    body->constant_force = kind == BODY_KIND_DYNAMIC ? only_numbers(rigid->constant_force) : Vector3_zero();
    const b8 is_forced = Vector3_length_squared(body->constant_force) > 0.0f;
    settings.never_sleeps = rigid && (rigid->never_sleeps || is_forced);
    list_set(physics, LIST_FORCED, index, is_forced);
    body->reports_stay = area ? area->reports_stay : rigid && rigid->reports_stay;
    const b8 detects_static = area && area->detects_static;

    const YPHYSICS_WORLD world = physics->shapes.world;
    if (!same_shape || body->kind != kind || body->detects_static != detects_static || !body->body.generation) {
        // Another body in the same place, which goes on as the old one did.
        COLLIDER_SHAPE* shape = collider_shape_take(&physics->shapes, physics->pieces.items, physics->pieces.count);
        if (body->body.generation) yphysics_body_destroy(world, body->body);
        body->body = (YPHYS_BODY_HANDLE){0};
        collider_shape_release(&physics->shapes, body->shape);
        body->shape = shape;
        body->kind = kind;
        body->detects_static = detects_static;
        body->settings = settings;
        body->has_target = false;
        body->is_resting = false;
        if (kind != BODY_KIND_KINEMATIC) list_remove(physics, LIST_KINEMATIC, index);
        if (!shape || !shape->shape.generation) {
            yworld_remove(tree->world, entity, tree->drawn_transform);
            return;
        }
        if (!physics_body_create(physics, index, rigid)) {
            if (!physics->is_full) PRINT_ERROR("A body of the scene can't be created. If there are too many, max_bodies has to be higher. The others aren't in the log.");
            physics->is_full = true;
            return;
        }
        has_moved = true;
    } else {
        settings_apply(physics, body, &settings);
        if (kind == BODY_KIND_DYNAMIC && (memcmp(&rigid->linear_velocity, &body->seen_linear, sizeof(Vector3)) || memcmp(&rigid->angular_velocity, &body->seen_angular, sizeof(Vector3)))) {
            yphysics_body_velocity_set(world, body->body, only_numbers(rigid->linear_velocity), only_numbers(rigid->angular_velocity));
        }
        if (has_moved) {
            if (kind == BODY_KIND_KINEMATIC && !body->is_teleport) {
                body->has_target = true;
                list_add(physics, LIST_KINEMATIC, index);
            } else {
                yphysics_body_transform_set(world, body->body, body->place.position, body->place.rotation);
                body->has_target = false;
            }
            body->is_resting = false;
        }
    }
    if (rigid) {
        body->seen_linear = rigid->linear_velocity;
        body->seen_angular = rigid->angular_velocity;
    }

    if (kind == BODY_KIND_DYNAMIC) {
        if (has_moved) body->from = body->to = body->place;
        list_add(physics, LIST_MOVING, index);
    } else if (kind == BODY_KIND_KINEMATIC) {
        // In a step, it moves as smoothly as the dynamic ones. In a frame, whoever moves it does that already.
        if (has_moved) body->to = local;
        if (has_moved && (is_new || body->is_teleport || !physics->is_in_step)) body->from = local;
        list_add(physics, LIST_MOVING, index);
    } else {
        yworld_remove(tree->world, entity, tree->drawn_transform);
    }
    body->is_teleport = false;
}

// Everything that somebody changed since the last time.
static void changes_take(SCENE_PHYSICS* physics) {
    SCENE_TREE* tree = physics->tree;
    mark_new(physics, tree->rigid_body, tree->physics_body);
    mark_new(physics, tree->trigger_area, tree->physics_body);
    mark_new(physics, tree->character_controller, tree->physics_body);
    mark_new(physics, tree->collider, tree->physics_collider);
    physics->marked.count = 0;
    marked_collect(physics, tree->dirty, 0);
    marked_collect(physics, tree->unseen, tree->dirty);
    const ENTITY_HANDLE* marked = physics->marked.items;
    for (u32 i = 0; i < physics->marked.count; ++i) {
        if (is_below_marked(tree, marked[i])) continue;
        for (ENTITY_HANDLE entity = marked[i]; entity_handle_is_valid(entity); entity = scene_tree_next(tree, marked[i], entity)) entity_look(physics, entity);
    }
    BUFFER* touched = &physics->lists[LIST_TOUCHED];
    while (touched->count) {
        const u32 index = ((const u32*)touched->items)[touched->count - 1];
        list_remove(physics, LIST_TOUCHED, index);
        body_refresh(physics, index);
    }
    // They still have to be drawn, but needn't be looked at again.
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->dirty}});
    while (yquery_next(&query)) yquery_tag_add(&query, tree->moved);
    yworld_tag_clear(tree->world, tree->dirty);
    yworld_tag_clear(tree->world, tree->unseen);
}

//END Looking at what changed

//START Steps

static int followers_compare(const void* a, const void* b, const BODY* bodies) {
    const u32 left = *(const u32*)a, right = *(const u32*)b;
    if (bodies[left].depth != bodies[right].depth) return bodies[left].depth < bodies[right].depth ? -1 : 1;
    return left < right ? -1 : left > right;
}

// Parents before their children. There are few, and they are nearly always in order.
static void followers_sort(SCENE_PHYSICS* physics) {
    if (!physics->followers_unsorted) return;
    physics->followers_unsorted = false;
    u32* items = physics->lists[LIST_FOLLOWERS].items;
    const u32 count = physics->lists[LIST_FOLLOWERS].count;
    for (u32 gap = count / 2; gap; gap /= 2) {
        for (u32 i = gap; i < count; ++i) {
            const u32 item = items[i];
            u32 at = i;
            for (; at >= gap && followers_compare(&items[at - gap], &item, physics->bodies) > 0; at -= gap) items[at] = items[at - gap];
            items[at] = item;
        }
    }
    for (u32 i = 0; i < count; ++i) physics->bodies[items[i]].at[LIST_FOLLOWERS] = i;
}

static void places_before_step(SCENE_PHYSICS* physics) {
    BUFFER* moving = &physics->lists[LIST_MOVING];
    for (u32 i = moving->count; i-- > 0;) {
        const u32 index = ((const u32*)moving->items)[i];
        BODY* body = &physics->bodies[index];
        // Without pictures, nobody else takes it out.
        if (!physics->is_drawing && (body->is_resting || body->kind == BODY_KIND_KINEMATIC)) list_remove(physics, LIST_MOVING, index);
        body->from = body->to;
    }
}

static void forces_before_step(SCENE_PHYSICS* physics, f32 seconds) {
    const YPHYSICS_WORLD world = physics->shapes.world;
    BUFFER* kinematic = &physics->lists[LIST_KINEMATIC];
    for (u32 i = kinematic->count; i-- > 0;) {
        const u32 index = ((const u32*)kinematic->items)[i];
        BODY* body = &physics->bodies[index];
        if (body->has_target) {
            yphysics_body_move_to(world, body->body, body->place.position, body->place.rotation, seconds);
            body->has_target = false;
        } else {
            yphysics_body_velocity_set(world, body->body, Vector3_zero(), Vector3_zero());
            list_remove(physics, LIST_KINEMATIC, index);
        }
    }
    const BUFFER* forced = &physics->lists[LIST_FORCED];
    for (u32 i = 0; i < forced->count; ++i) {
        const BODY* body = &physics->bodies[((const u32*)forced->items)[i]];
        yphysics_body_force_add(world, body->body, body->constant_force, Vector3_zero());
    }
}

// What is below a character goes with it, so it can't be in its way.
static void carried_find(SCENE_PHYSICS* physics) {
    const SCENE_TREE* tree = physics->tree;
    const BUFFER* characters = &physics->lists[LIST_CHARACTERS];
    for (u32 i = 0; i < characters->count; ++i) physics->bodies[((const u32*)characters->items)[i]].character->first_carried = NO_BODY;
    physics->carried.count = 0;
    const BUFFER* followers = &physics->lists[LIST_FOLLOWERS];
    for (u32 i = 0; i < followers->count; ++i) {
        const BODY* body = &physics->bodies[((const u32*)followers->items)[i]];
        if (!body->body.generation || body->kind == BODY_KIND_AREA) continue;
        for (ENTITY_HANDLE above = parent_entity(tree, body->entity); entity_handle_is_valid(above); above = parent_entity(tree, above)) {
            const BODY* carrier = body_from_link(physics, above, tree->physics_body);
            if (!carrier || !carrier->character) continue;
            const u32 at = physics->carried.count;
            BUFFER_ADD(&physics->carried, CARRIED, (CARRIED){body->body, carrier->character->first_carried});
            if (physics->carried.count > at) carrier->character->first_carried = at;
        }
    }
}

// After the platforms know where they go, and before they are there.
static void characters_move(SCENE_PHYSICS* physics, f32 seconds) {
    const SCENE_TREE* tree = physics->tree;
    const YPHYSICS_WORLD world = physics->shapes.world;
    const BUFFER* characters = &physics->lists[LIST_CHARACTERS];
    if (!characters->count) return;
    carried_find(physics);
    const f32 gravity = physics->config.has_gravity ? Vector3_length(physics->config.gravity) : 9.81f;
    for (u32 i = 0; i < characters->count; ++i) {
        const u32 index = ((const u32*)characters->items)[i];
        BODY* body = &physics->bodies[index];
        CHARACTER* character = body->character;
        CHARACTER_CONTROLLER_COMP* component = yworld_get(tree->world, body->entity, tree->character_controller);
        if (!component) continue;
        const YPHYS_CHARACTER_DESC desc = character_desc_get(body, index, component, &character->scale);
        if (memcmp(&desc, &character->desc, sizeof(desc)) != 0 && yphysics_character_settings_set(world, character->handle, &desc)) character->desc = desc;

        physics->ignored.count = 0;
        for (u32 at = character->first_carried; at != NO_BODY; at = ((const CARRIED*)physics->carried.items)[at].next) {
            BUFFER_ADD(&physics->ignored, YPHYS_BODY_HANDLE, ((const CARRIED*)physics->carried.items)[at].body);
        }
        const f32 factor = is_number(component->gravity_factor) ? component->gravity_factor : 1.0f;
        const YPHYS_CHARACTER_MOVE move = {
            .velocity = only_numbers(component->velocity),
            .gravity = Vector3_multiply_scalar(desc.up, -gravity * factor),
            .is_floating = component->motion == CHARACTER_FLOATING,
            .ignored = physics->ignored.items,
            .ignored_count = physics->ignored.count,
        };
        if (!yphysics_character_move(world, character->handle, &move, seconds, &character->state)) continue;
        const YPHYS_CHARACTER_STATE* state = &character->state;
        component->velocity = state->velocity;
        component->is_on_ground = state->is_on_ground;
        component->air_time = state->is_on_ground || state->is_floating ? 0.0f : at_least_0(component->air_time) + seconds;

        PLACE place = {state->position, body->place.rotation};
        if (component->turns_with_ground && state->turn != 0.0f) place.rotation = unit(Quaternion_multiply(Quaternion_from_axis_angle(desc.up, state->turn, true), place.rotation));
        body->is_resting = places_equal(&place, &body->place);
        if (body->is_resting) continue;
        body->place = body->to = place;
        list_add(physics, LIST_MOVING, index);
        if (body->at[LIST_FOLLOWERS] == NOT_IN_LIST) transform_write(physics, body, place_to_local(body, place));
    }
}

static void state_take(SCENE_PHYSICS* physics, u32 index, const YPHYS_BODY_STATE* state) {
    const SCENE_TREE* tree = physics->tree;
    BODY* body = &physics->bodies[index];
    body->place = body->to = (PLACE){state->position, state->rotation};
    list_add(physics, LIST_MOVING, index);
    if (body->at[LIST_FOLLOWERS] == NOT_IN_LIST) transform_write(physics, body, place_to_local(body, body->place));
    RIGID_BODY_COMP* rigid = yworld_get(tree->world, body->entity, tree->rigid_body);
    if (!rigid) return;
    rigid->linear_velocity = body->seen_linear = state->linear_velocity;
    rigid->angular_velocity = body->seen_angular = state->angular_velocity;
}

static void states_take(SCENE_PHYSICS* physics) {
    const YPHYSICS_WORLD world = physics->shapes.world;
    YPHYS_AWAKE_BODY awake[AWAKE_BATCH];
    for (u32 first = 0;; first += AWAKE_BATCH) {
        const u32 count = yphysics_awake_bodies_get(world, first, awake, AWAKE_BATCH);
        for (u32 i = 0; i < count; ++i) {
            const u32 index = (u32)awake[i].user_data;
            BODY* body = &physics->bodies[index];
            body->awake_step = physics->step;
            if (body->kind != BODY_KIND_DYNAMIC) continue;
            body->is_resting = false;
            state_take(physics, index, &awake[i].state);
        }
        if (count < AWAKE_BATCH) break;
    }
    // Those that just fell asleep moved in this step, too.
    const BUFFER* moving = &physics->lists[LIST_MOVING];
    for (u32 i = 0; i < moving->count; ++i) {
        const u32 index = ((const u32*)moving->items)[i];
        BODY* body = &physics->bodies[index];
        if (body->kind != BODY_KIND_DYNAMIC || body->is_resting || body->awake_step == physics->step) continue;
        YPHYS_BODY_STATE state;
        if (yphysics_body_state_get(world, body->body, &state)) state_take(physics, index, &state);
        body->is_resting = true;
    }
}

static void followers_move(SCENE_PHYSICS* physics) {
    const SCENE_TREE* tree = physics->tree;
    const YPHYSICS_WORLD world = physics->shapes.world;
    followers_sort(physics);
    const BUFFER* followers = &physics->lists[LIST_FOLLOWERS];
    for (u32 i = 0; i < followers->count; ++i) {
        const u32 index = ((const u32*)followers->items)[i];
        BODY* body = &physics->bodies[index];
        if (body->kind == BODY_KIND_NONE || !body->body.generation) continue;
        Matrice4 parent;
        parent_matrix_get(tree, body->entity, false, &parent);
        const b8 has_moved = parent_take(body, &parent);
        if (is_free(body->kind)) {
            if (has_moved || body->awake_step == physics->step || !body->is_resting) transform_write(physics, body, place_to_local(body, body->place));
            continue;
        }
        if (!has_moved) continue;
        const PLACE place = place_from_local(body, (PLACE){body->seen.position, body->seen.rotation});
        if (!is_place(&place)) continue;
        body->place = place;
        if (body->kind == BODY_KIND_KINEMATIC) {
            body->has_target = true;
            list_add(physics, LIST_KINEMATIC, index);
        } else {
            yphysics_body_transform_set(world, body->body, place.position, place.rotation);
        }
    }
}

//END Steps

//START Pairs and events

static int pairs_compare(const void* left, const void* right) {
    const PAIR *a = left, *b = right;
    if (a->a != b->a) return a->a < b->a ? -1 : 1;
    if (a->b != b->b) return a->b < b->b ? -1 : 1;
    if (a->serial_a != b->serial_a) return a->serial_a < b->serial_a ? -1 : 1;
    if (a->serial_b != b->serial_b) return a->serial_b < b->serial_b ? -1 : 1;
    return 0;
}

static void event_add(SCENE_PHYSICS* physics, const PAIR* pair, E_PHYSICS_EVENT kind) {
    if (kind == PHYSICS_EVENT_STAY && !pair->reports_stay) return;
    if (pair->is_area) {
        BUFFER_ADD(&physics->area_events, PHYSICS_AREA_EVENT, (PHYSICS_AREA_EVENT){kind, pair->entity_a, pair->entity_b});
    } else {
        BUFFER_ADD(&physics->contact_events, PHYSICS_CONTACT_EVENT, (PHYSICS_CONTACT_EVENT){kind, pair->entity_a, pair->entity_b, pair->position, pair->normal});
    }
}

static const BODY* pair_body(const SCENE_PHYSICS* physics, u32 index, u32 serial) {
    const BODY* body = &physics->bodies[index];
    return body->serial == serial && entity_handle_is_valid(body->entity) && body->body.generation ? body : 0;
}

// The physics say nothing about two bodies that lie still, but they still touch.
static b8 pair_rests(const SCENE_PHYSICS* physics, const PAIR* pair) {
    if (pair->is_area) return false;
    const BODY* a = pair_body(physics, pair->a, pair->serial_a);
    const BODY* b = pair_body(physics, pair->b, pair->serial_b);
    return a && b && a->awake_step != physics->step && b->awake_step != physics->step && (a->settings.reports_contacts || b->settings.reports_contacts);
}

static void events_find(SCENE_PHYSICS* physics) {
    if (physics->is_new_frame) physics->area_events.count = physics->contact_events.count = 0;
    physics->is_new_frame = false;
    physics->area_events_step = physics->area_events.count;
    physics->contact_events_step = physics->contact_events.count;

    const BUFFER* old = &physics->pairs[physics->pairs_now];
    physics->pairs_now ^= 1U;
    BUFFER* now = &physics->pairs[physics->pairs_now];
    now->count = 0;
    const YPHYS_CONTACT* contacts = 0;
    const u32 contact_count = physics->has_world ? yphysics_contacts_get(physics->shapes.world, &contacts) : 0;
    for (u32 i = 0; i < contact_count; ++i) {
        const YPHYS_CONTACT* contact = &contacts[i];
        const u32 index_a = (u32)contact->user_data_a, index_b = (u32)contact->user_data_b;
        const BODY *a = &physics->bodies[index_a], *b = &physics->bodies[index_b];
        const b8 is_area = a->kind == BODY_KIND_AREA || b->kind == BODY_KIND_AREA;
        const b8 is_turned = is_area ? b->kind == BODY_KIND_AREA : index_a > index_b;
        PAIR pair = {
            .a = index_a, .b = index_b, .serial_a = a->serial, .serial_b = b->serial, .entity_a = a->entity, .entity_b = b->entity,
            .is_area = is_area,
            .position = contact->position,
            .normal = contact->normal,
        };
        if (is_turned) {
            pair.a = index_b, pair.b = index_a, pair.serial_a = b->serial, pair.serial_b = a->serial, pair.entity_a = b->entity, pair.entity_b = a->entity;
            pair.normal = Vector3_multiply_scalar(contact->normal, -1.0f);
        }
        const BODY* first = is_turned ? b : a;
        const BODY* second = is_turned ? a : b;
        pair.reports_stay = is_area ? first->reports_stay : (first->settings.reports_contacts && first->reports_stay) || (second->settings.reports_contacts && second->reports_stay);
        BUFFER_ADD(now, PAIR, pair);
    }
    const u32 new_count = now->count;
    if (new_count > 1) qsort(now->items, new_count, sizeof(PAIR), pairs_compare);

    b8 has_resting = false;
    for (u32 i = 0, k = 0; i < old->count || k < new_count;) {
        const PAIR* before = i < old->count ? &((const PAIR*)old->items)[i] : 0;
        const PAIR* after = k < new_count ? &((const PAIR*)now->items)[k] : 0;
        const int order = !before ? 1 : !after ? -1 : pairs_compare(before, after);
        if (order == 0) {
            event_add(physics, after, PHYSICS_EVENT_STAY);
            ++i, ++k;
        } else if (order > 0) {
            event_add(physics, after, PHYSICS_EVENT_ENTER);
            ++k;
        } else {
            ++i;
            if (pair_rests(physics, before)) {
                event_add(physics, before, PHYSICS_EVENT_STAY);
                BUFFER_ADD(now, PAIR, *before);
                has_resting = true;
            } else {
                event_add(physics, before, PHYSICS_EVENT_EXIT);
            }
        }
    }
    if (has_resting) qsort(now->items, now->count, sizeof(PAIR), pairs_compare);
}

//END Pairs and events

static void step_run(SCENE_PHYSICS* physics) {
    SCENE_TREE* tree = physics->tree;
    const f32 seconds = scene_physics_step_time(physics);
    physics->is_in_step = true;
    places_before_step(physics);
    if (physics->config.before_step) physics->config.before_step(physics, physics->config.user_data);
    yworld_flush(tree->world);
    changes_take(physics);
    ++physics->step;
    if (physics->has_world) {
        forces_before_step(physics, seconds);
        characters_move(physics, seconds);
        const u32 flags = yphysics_world_step(physics->shapes.world, seconds, 1);
        if (flags && !physics->warned_full) {
            PRINT_WARNING("Too many bodies touch each other for the physics of this scene, so some fall through others. With a higher max_bodies there is more room.");
            physics->warned_full = true;
        }
        states_take(physics);
        followers_move(physics);
    }
    events_find(physics);
    if (physics->config.after_step) physics->config.after_step(physics, physics->config.user_data);
    yworld_flush(tree->world);
    physics->is_in_step = false;
}

//START Drawing

static void drawn_write(SCENE_PHYSICS* physics, BODY* body, PLACE local) {
    const SCENE_TREE* tree = physics->tree;
    TRANSFORM_COMP* drawn = yworld_get(tree->world, body->entity, tree->drawn_transform);
    if (!drawn) {
        yworld_add(tree->world, body->entity, tree->drawn_transform, 0);
        drawn = yworld_get(tree->world, body->entity, tree->drawn_transform);
        if (!drawn) return;
    }
    *drawn = (TRANSFORM_COMP){local.position, local.rotation, body->seen.scale};
    yworld_add(tree->world, body->entity, tree->moved, 0);
}

// Everything that moves between its last two places.
static void places_draw(SCENE_PHYSICS* physics, f32 part) {
    BUFFER* moving = &physics->lists[LIST_MOVING];
    for (u32 i = moving->count; i-- > 0;) {
        const u32 index = ((const u32*)moving->items)[i];
        BODY* body = &physics->bodies[index];
        const b8 is_there = places_equal(&body->from, &body->to);
        const PLACE place = is_there ? body->to : place_between(body->from, body->to, part);
        const b8 goes_freely = is_free(body->kind);
        if (!goes_freely || body->at[LIST_FOLLOWERS] == NOT_IN_LIST) drawn_write(physics, body, goes_freely ? place_to_local(body, place) : place);
        if (is_there && (goes_freely ? body->is_resting : body->at[LIST_KINEMATIC] == NOT_IN_LIST)) list_remove(physics, LIST_MOVING, index);
    }
    // What is above these may be drawn somewhere else than it is.
    followers_sort(physics);
    const BUFFER* followers = &physics->lists[LIST_FOLLOWERS];
    for (u32 i = 0; i < followers->count; ++i) {
        BODY* body = &physics->bodies[((const u32*)followers->items)[i]];
        if (!is_free(body->kind)) continue;
        BODY drawn = {.has_parent = false};
        Matrice4 parent;
        parent_matrix_get(physics->tree, body->entity, true, &parent);
        parent_take(&drawn, &parent);
        drawn_write(physics, body, place_to_local(&drawn, place_between(body->from, body->to, part)));
    }
}

//END Drawing

//START Creating, and going on

static b8 links_register(SCENE_TREE* tree, SCENE_PHYSICS* physics) {
    const COMPONENT_ID ids[] = {tree->physics_body, tree->physics_collider};
    for (u32 i = 0; i < 2; ++i) {
        // Without functions, it doesn't refer to the physics.
        if (!physics && !yworld_component_detach(tree->world, ids[i])) return false;
        const COMPONENT_DESC desc = {
            .name = i ? "PhysicsCollider" : "PhysicsBody", .size = sizeof(PHYSICS_LINK_COMP), .alignment = _Alignof(PHYSICS_LINK_COMP),
            .drop = physics ? link_dropped : 0,
            .user_data = physics,
        };
        if (!yworld_component_register(tree->world, &desc)) return false;
    }
    return true;
}

static void physics_free(SCENE_PHYSICS* physics) {
    for (u32 i = 0; i < physics->body_capacity; ++i) {
        collider_shape_release(&physics->shapes, physics->bodies[i].shape);
        if (physics->bodies[i].character) yfree(physics->bodies[i].character);
    }
    if (physics->has_world) yphysics_world_destroy(physics->shapes.world);
    for (u32 i = 0; i < LIST_COUNT; ++i) buffer_free(&physics->lists[i]);
    BUFFER* const buffers[] = {&physics->marked, &physics->pieces, &physics->members, &physics->carried, &physics->ignored, &physics->pairs[0], &physics->pairs[1], &physics->area_events, &physics->contact_events};
    for (u32 i = 0; i < sizeof(buffers) / sizeof(buffers[0]); ++i) buffer_free(buffers[i]);
    if (physics->bodies) yfree(physics->bodies);
    yfree(physics);
}

SCENE_PHYSICS* scene_physics_create(const SCENE_PHYSICS_CONFIG* config) {
    SCENE_TREE* tree = config->tree;
    if (!tree || tree->physics || yworld_is_busy(tree->world)) {
        PRINT_ERROR("Physics need a scene tree that has none yet, and no query may run.");
        return 0;
    }
    SCENE_PHYSICS* physics = yallocate_aligned(sizeof(SCENE_PHYSICS), _Alignof(SCENE_PHYSICS), MEMORY_TAG_PHYSICS);
    if (!physics) return 0;
    *physics = (SCENE_PHYSICS){.config = *config, .tree = tree, .first_free = NO_BODY};
    const f32 rate = config->steps_per_second > 0.0f && is_number(config->steps_per_second) ? config->steps_per_second : 60.0f;
    yfixed_stepper_init(&physics->stepper, 1.0 / (f64)rate, 0);
    if (!bodies_grow(physics) || !links_register(tree, physics)) {
        PRINT_ERROR("No memory for the physics of a scene.");
        physics_free(physics);
        return 0;
    }
    tree->physics = physics;
    return physics;
}

void scene_physics_destroy(SCENE_PHYSICS* physics) {
    if (!physics) return;
    SCENE_TREE* tree = physics->tree;
    if (physics->is_in_step || yworld_is_busy(tree->world)) {
        PRINT_ERROR("scene_physics_destroy was called in a step or while a query runs. The physics stay.");
        return;
    }
    physics->is_closing = true;
    links_register(tree, 0);
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->drawn_transform}});
    while (yquery_next(&query)) {
        for (u32 i = 0; i < query.count; ++i) yworld_remove(tree->world, query.entities[i], tree->drawn_transform);
    }
    query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->moved}});
    while (yquery_next(&query)) yquery_tag_add(&query, tree->dirty);
    yworld_tag_clear(tree->world, tree->moved);
    yworld_tag_clear(tree->world, tree->unseen);
    tree->physics = 0;
    physics_free(physics);
}

static b8 can_run(const SCENE_PHYSICS* physics) {
    if (!physics->is_in_step && !physics->is_updating && !yworld_is_busy(physics->tree->world)) return true;
    PRINT_ERROR("The physics of a scene can't go on in a step or while a query runs.");
    return false;
}

static void stepper_step(YWORLD* world, f64 seconds, u64 tick, void* user_data) {
    (void)world, (void)seconds, (void)tick;
    step_run(user_data);
}

void scene_physics_update(SCENE_PHYSICS* physics, f32 delta_time) {
    if (!can_run(physics)) return;
    physics->is_updating = physics->is_drawing = true;
    yworld_flush(physics->tree->world);
    changes_take(physics);
    physics->is_new_frame = true;
    const u32 steps = yfixed_stepper_advance(&physics->stepper, is_number(delta_time) && delta_time > 0.0f ? delta_time : 0.0, stepper_step, physics->tree->world, physics);
    physics->had_step = steps != 0;
    // What the last step's own code changed.
    if (steps) {
        physics->is_in_step = true;
        changes_take(physics);
        physics->is_in_step = false;
    }
    places_draw(physics, (f32)yfixed_stepper_alpha(&physics->stepper));
    physics->is_updating = false;
}

void scene_physics_step(SCENE_PHYSICS* physics) {
    if (!can_run(physics)) return;
    physics->is_updating = physics->is_new_frame = true;
    step_run(physics);
    physics->had_step = true;
    if (physics->is_drawing) places_draw(physics, 1.0f);
    physics->is_updating = false;
}

f32 scene_physics_step_time(const SCENE_PHYSICS* physics) {
    return (f32)physics->stepper.fixed_dt;
}

u64 scene_physics_step_count(const SCENE_PHYSICS* physics) {
    return physics->step;
}

void scene_physics_gravity_set(SCENE_PHYSICS* physics, Vector3 gravity) {
    physics->config.has_gravity = true;
    physics->config.gravity = gravity;
    if (physics->has_world) yphysics_world_gravity_set(physics->shapes.world, gravity);
}

//END Creating, and going on

//START What others ask

static const void* events_get(const SCENE_PHYSICS* physics, const BUFFER* events, u32 step_start, u32 item_size, u32* out_count) {
    const u32 first = physics->is_in_step ? step_start : 0;
    *out_count = physics->is_in_step || physics->had_step ? events->count - first : 0;
    return *out_count ? (const u8*)events->items + (u64)first * item_size : 0;
}

const PHYSICS_AREA_EVENT* scene_physics_area_events(const SCENE_PHYSICS* physics, u32* out_count) {
    return events_get(physics, &physics->area_events, physics->area_events_step, sizeof(PHYSICS_AREA_EVENT), out_count);
}

const PHYSICS_CONTACT_EVENT* scene_physics_contact_events(const SCENE_PHYSICS* physics, u32* out_count) {
    return events_get(physics, &physics->contact_events, physics->contact_events_step, sizeof(PHYSICS_CONTACT_EVENT), out_count);
}

u32 scene_physics_area_bodies(const SCENE_PHYSICS* physics, ENTITY_HANDLE area, ENTITY_HANDLE* out_bodies, u32 max_count) {
    const BODY* body = body_from_link(physics, area, physics->tree->physics_body);
    if (!body || body->kind != BODY_KIND_AREA) return 0;
    const u32 index = (u32)(body - physics->bodies);
    const BUFFER* pairs = &physics->pairs[physics->pairs_now];
    const PAIR* items = pairs->items;
    u32 low = 0, high = pairs->count;
    while (low < high) {
        const u32 middle = low + (high - low) / 2;
        if (items[middle].a < index) low = middle + 1;
        else high = middle;
    }
    u32 count = 0;
    for (; low < pairs->count && items[low].a == index; ++low) {
        if (items[low].serial_a != body->serial || !yworld_is_alive(physics->tree->world, items[low].entity_b)) continue;
        if (count < max_count) out_bodies[count] = items[low].entity_b;
        ++count;
    }
    return count;
}

// The body that an entity has or is a part of. One that was just added gets it now, and one that was changed is brought up to date.
static BODY* body_find(SCENE_PHYSICS* physics, ENTITY_HANDLE entity) {
    const SCENE_TREE* tree = physics->tree;
    for (u32 i = 0; i < 2; ++i) {
        BODY* body = body_from_link(physics, entity, tree->physics_body);
        if (!body) body = body_from_link(physics, entity, tree->physics_collider);
        const b8 is_busy = yworld_is_busy(tree->world);
        if (body && !is_busy && yworld_has(tree->world, body->entity, tree->dirty)) {
            body_refresh(physics, (u32)(body - physics->bodies));
            if (!entity_handle_is_valid(body->entity)) body = 0;
        }
        if (body) return body;
        if (i || is_busy || !(collider_is_group(tree, entity) || yworld_has(tree->world, entity, tree->collider))) return 0;
        changes_take(physics);
    }
    return 0;
}

// Its RigidBody says how fast it is now, and that isn't somebody's wish.
static void velocity_show(SCENE_PHYSICS* physics, BODY* body) {
    YPHYS_BODY_STATE state;
    RIGID_BODY_COMP* rigid = yworld_get(physics->tree->world, body->entity, physics->tree->rigid_body);
    if (!rigid || !yphysics_body_state_get(physics->shapes.world, body->body, &state)) return;
    rigid->linear_velocity = body->seen_linear = state.linear_velocity;
    rigid->angular_velocity = body->seen_angular = state.angular_velocity;
}

b8 scene_physics_force_add(SCENE_PHYSICS* physics, ENTITY_HANDLE entity, Vector3 force) {
    const BODY* body = body_find(physics, entity);
    return body && yphysics_body_force_add(physics->shapes.world, body->body, force, Vector3_zero());
}

b8 scene_physics_torque_add(SCENE_PHYSICS* physics, ENTITY_HANDLE entity, Vector3 torque) {
    const BODY* body = body_find(physics, entity);
    return body && yphysics_body_force_add(physics->shapes.world, body->body, Vector3_zero(), torque);
}

b8 scene_physics_impulse_add(SCENE_PHYSICS* physics, ENTITY_HANDLE entity, Vector3 impulse) {
    BODY* body = body_find(physics, entity);
    if (!body || !yphysics_body_impulse_add(physics->shapes.world, body->body, impulse, Vector3_zero())) return false;
    velocity_show(physics, body);
    return true;
}

b8 scene_physics_impulse_add_at(SCENE_PHYSICS* physics, ENTITY_HANDLE entity, Vector3 impulse, Vector3 point) {
    BODY* body = body_find(physics, entity);
    if (!body || !yphysics_body_impulse_add_at(physics->shapes.world, body->body, impulse, point)) return false;
    velocity_show(physics, body);
    return true;
}

b8 scene_physics_velocity_set(SCENE_PHYSICS* physics, ENTITY_HANDLE entity, Vector3 linear, Vector3 angular) {
    BODY* body = body_find(physics, entity);
    if (!body || body->kind != BODY_KIND_DYNAMIC || !yphysics_body_velocity_set(physics->shapes.world, body->body, linear, angular)) return false;
    velocity_show(physics, body);
    return true;
}

b8 scene_physics_teleport(SCENE_PHYSICS* physics, ENTITY_HANDLE entity) {
    BODY* body = body_find(physics, entity);
    if (!body) return false;
    body->is_teleport = true;
    yworld_add(physics->tree->world, body->entity, physics->tree->dirty, 0);
    return true;
}

static const BODY* character_find(const SCENE_PHYSICS* physics, ENTITY_HANDLE entity) {
    const BODY* body = body_from_link(physics, entity, physics->tree->physics_body);
    return body && body->character ? body : 0;
}

b8 scene_physics_character_ground(const SCENE_PHYSICS* physics, ENTITY_HANDLE entity, PHYSICS_CHARACTER_GROUND* out_ground) {
    const BODY* body = character_find(physics, entity);
    if (!body || (!body->character->state.is_on_ground && !body->character->state.is_sliding)) return false;
    const YPHYS_CHARACTER_STATE* state = &body->character->state;
    *out_ground = (PHYSICS_CHARACTER_GROUND){scene_physics_entity_get(physics, state->ground_user_data), state->ground_position, state->ground_normal, state->ground_velocity, state->is_sliding};
    return true;
}

f32 scene_physics_character_height(const SCENE_PHYSICS* physics, ENTITY_HANDLE entity) {
    const BODY* body = character_find(physics, entity);
    return body ? body->character->state.height : 0.0f;
}

b8 scene_physics_ray_cast(const SCENE_PHYSICS* physics, Vector3 origin, Vector3 direction, f32 max_distance, const YPHYS_QUERY_FILTER* filter, PHYSICS_RAY_HIT* out_hit) {
    YPHYS_HIT hit;
    if (!physics->has_world || !yphysics_ray_cast(physics->shapes.world, origin, direction, max_distance, filter, &hit, 1)) return false;
    *out_hit = (PHYSICS_RAY_HIT){scene_physics_entity_get(physics, hit.user_data), hit.position, hit.normal, hit.distance};
    return true;
}

YPHYSICS_WORLD scene_physics_world_get(const SCENE_PHYSICS* physics) {
    return physics->has_world ? physics->shapes.world : (YPHYSICS_WORLD){0};
}

YPHYS_BODY_HANDLE scene_physics_body_get(SCENE_PHYSICS* physics, ENTITY_HANDLE entity) {
    const BODY* body = body_find(physics, entity);
    return body ? body->body : (YPHYS_BODY_HANDLE){0};
}

ENTITY_HANDLE scene_physics_entity_get(const SCENE_PHYSICS* physics, u64 user_data) {
    const u32 index = (u32)user_data;
    if (index >= physics->body_capacity || physics->bodies[index].serial != (u32)(user_data >> 32)) return ENTITY_HANDLE_INVALID;
    return physics->bodies[index].entity;
}

//START Snapshots

#define SCENE_PHYS_SNAP_MAGIC 0x31505359U  // "YSP1"
#define SCENE_PHYS_SNAP_VERSION 1U

typedef struct SP_BUF_WRITER {
    u8* dst;
    u64 cap;
    u64 pos;
    b8 overflow;
} SP_BUF_WRITER;

typedef struct SP_BUF_READER {
    const u8* src;
    u64 size;
    u64 pos;
} SP_BUF_READER;

static void sp_write(SP_BUF_WRITER* w, const void* data, u64 len) {
    if (w->dst && !w->overflow && w->pos + len <= w->cap) {
        if (len) memcpy(w->dst + w->pos, data, (size_t)len);
    } else if (w->dst) {
        w->overflow = true;
    }
    w->pos += len;
}

static b8 sp_read(SP_BUF_READER* r, void* out, u64 len) {
    if (r->pos > r->size || len > r->size - r->pos) return false;
    if (len && out) memcpy(out, r->src + r->pos, (size_t)len);
    r->pos += len;
    return true;
}

static u64 sp_fnv(u64 h, const void* data, u64 len) {
    const u8* p = (const u8*)data;
    for (u64 i = 0; i < len; ++i) {
        h ^= (u64)p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

typedef struct SP_SNAP_HEADER {
    u32 magic;
    u32 version;
    u64 step;
    YFIXED_STEPPER stepper;
    u8 has_world;
    u8 is_drawing;
    u8 followers_unsorted;
    u8 is_new_frame;
    u8 had_step;
    u8 _pad[3];
    u32 pairs_now;
    u32 area_events_step;
    u32 contact_events_step;
    u32 body_count;
    u32 live_body_count;
    u32 list_counts[LIST_COUNT];
    u32 pair_counts[2];
    u32 area_event_count;
    u32 contact_event_count;
    u32 carried_count;
    u64 jolt_size;
} SP_SNAP_HEADER;

typedef struct SP_SNAP_BODY_RECORD {
    u32 index;
    u32 serial;
    ENTITY_HANDLE entity;
    u8 kind;
    u8 has_target;
    u8 is_teleport;
    u8 is_resting;
    u8 has_parent;
    u8 is_parent_mirrored;
    u8 reports_stay;
    u8 detects_static;
    u8 warnings;
    u8 has_character;
    u8 _pad[2];
    u32 depth;
    u64 awake_step;
    YPHYS_BODY_HANDLE body;
    BODY_SETTINGS settings;
    Vector3 constant_force;
    TRANSFORM_COMP seen;
    Vector3 seen_linear;
    Vector3 seen_angular;
    PLACE place;
    PLACE from;
    PLACE to;
    Matrice4 parent;
    Matrice4 parent_inverse;
    Quaternion parent_rotation;
} SP_SNAP_BODY_RECORD;

typedef struct SP_SNAP_CHAR_RECORD {
    YPHYS_CHARACTER_HANDLE handle;
    YPHYS_CHARACTER_DESC desc;
    Matrice4 scale;
    YPHYS_CHARACTER_STATE state;
    u32 first_carried;
} SP_SNAP_CHAR_RECORD;

b8 scene_physics_snapshot_save(const SCENE_PHYSICS* physics, void* out_buffer, u64 buffer_capacity, u64* out_size) {
    if (!physics || !out_size) return false;

    u32 live_count = 0U;
    for (u32 i = 0; i < physics->body_capacity; ++i) {
        if (entity_handle_is_valid(physics->bodies[i].entity)) ++live_count;
    }

    u64 jolt_size = 0ULL;
    if (physics->has_world) {
        if (!yphysics_world_snapshot_save(physics->shapes.world, 0, 0, &jolt_size)) return false;
    }

    SP_SNAP_HEADER hdr = {0};
    hdr.magic = SCENE_PHYS_SNAP_MAGIC;
    hdr.version = SCENE_PHYS_SNAP_VERSION;
    hdr.step = physics->step;
    hdr.stepper = physics->stepper;
    hdr.has_world = physics->has_world ? 1U : 0U;
    hdr.is_drawing = physics->is_drawing ? 1U : 0U;
    hdr.followers_unsorted = physics->followers_unsorted ? 1U : 0U;
    hdr.is_new_frame = physics->is_new_frame ? 1U : 0U;
    hdr.had_step = physics->had_step ? 1U : 0U;
    hdr.pairs_now = physics->pairs_now;
    hdr.area_events_step = physics->area_events_step;
    hdr.contact_events_step = physics->contact_events_step;
    hdr.body_count = physics->body_count;
    hdr.live_body_count = live_count;
    for (u32 i = 0; i < LIST_COUNT; ++i) hdr.list_counts[i] = physics->lists[i].count;
    hdr.pair_counts[0] = physics->pairs[0].count;
    hdr.pair_counts[1] = physics->pairs[1].count;
    hdr.area_event_count = physics->area_events.count;
    hdr.contact_event_count = physics->contact_events.count;
    hdr.carried_count = physics->carried.count;
    hdr.jolt_size = jolt_size;

    SP_BUF_WRITER w = {.dst = (u8*)out_buffer, .cap = buffer_capacity, .pos = 0ULL, .overflow = false};
    sp_write(&w, &hdr, sizeof(hdr));

    for (u32 i = 0; i < physics->body_capacity; ++i) {
        const BODY* b = &physics->bodies[i];
        if (!entity_handle_is_valid(b->entity)) continue;
        SP_SNAP_BODY_RECORD rec = {0};
        rec.index = i;
        rec.serial = b->serial;
        rec.entity = b->entity;
        rec.kind = b->kind;
        rec.has_target = b->has_target;
        rec.is_teleport = b->is_teleport;
        rec.is_resting = b->is_resting;
        rec.has_parent = b->has_parent;
        rec.is_parent_mirrored = b->is_parent_mirrored;
        rec.reports_stay = b->reports_stay;
        rec.detects_static = b->detects_static;
        rec.warnings = b->warnings;
        rec.has_character = b->character ? 1U : 0U;
        rec.depth = b->depth;
        rec.awake_step = b->awake_step;
        rec.body = b->body;
        rec.settings = b->settings;
        rec.constant_force = b->constant_force;
        rec.seen = b->seen;
        rec.seen_linear = b->seen_linear;
        rec.seen_angular = b->seen_angular;
        rec.place = b->place;
        rec.from = b->from;
        rec.to = b->to;
        rec.parent = b->parent;
        rec.parent_inverse = b->parent_inverse;
        rec.parent_rotation = b->parent_rotation;
        sp_write(&w, &rec, sizeof(rec));
        if (b->character) {
            SP_SNAP_CHAR_RECORD cr = {
                .handle = b->character->handle,
                .desc = b->character->desc,
                .scale = b->character->scale,
                .state = b->character->state,
                .first_carried = b->character->first_carried,
            };
            sp_write(&w, &cr, sizeof(cr));
        }
    }

    for (u32 i = 0; i < LIST_COUNT; ++i) {
        if (physics->lists[i].count) sp_write(&w, physics->lists[i].items, (u64)physics->lists[i].count * sizeof(u32));
    }
    for (u32 i = 0; i < 2; ++i) {
        if (physics->pairs[i].count) sp_write(&w, physics->pairs[i].items, (u64)physics->pairs[i].count * sizeof(PAIR));
    }
    if (physics->area_events.count) sp_write(&w, physics->area_events.items, (u64)physics->area_events.count * sizeof(PHYSICS_AREA_EVENT));
    if (physics->contact_events.count) sp_write(&w, physics->contact_events.items, (u64)physics->contact_events.count * sizeof(PHYSICS_CONTACT_EVENT));
    if (physics->carried.count) sp_write(&w, physics->carried.items, (u64)physics->carried.count * sizeof(CARRIED));

    if (physics->has_world && jolt_size) {
        if (out_buffer && !w.overflow && w.pos + jolt_size <= w.cap) {
            u64 written = 0ULL;
            if (!yphysics_world_snapshot_save(physics->shapes.world, w.dst + w.pos, w.cap - w.pos, &written) || written != jolt_size) {
                return false;
            }
        } else if (out_buffer) {
            w.overflow = true;
        }
        w.pos += jolt_size;
    }

    *out_size = w.pos;
    return !out_buffer || !w.overflow;
}

static b8 sp_buffer_ensure(BUFFER* buf, u32 count, u32 item_size) {
    if (count <= buf->capacity) return true;
    u32 cap = buf->capacity ? buf->capacity : 64U;
    while (cap < count) cap *= 2U;
    void* grown = yreallocate(buf->items, (u64)buf->capacity * item_size, (u64)cap * item_size, MEMORY_TAG_PHYSICS);
    if (!grown) return false;
    buf->items = grown;
    buf->capacity = cap;
    return true;
}

b8 scene_physics_snapshot_restore(SCENE_PHYSICS* physics, const void* buffer, u64 size) {
    if (!physics || !buffer || size < sizeof(SP_SNAP_HEADER)) return false;

    SP_BUF_READER r = {.src = (const u8*)buffer, .size = size, .pos = 0ULL};
    SP_SNAP_HEADER hdr;
    if (!sp_read(&r, &hdr, sizeof(hdr))) return false;
    if (hdr.magic != SCENE_PHYS_SNAP_MAGIC || hdr.version != SCENE_PHYS_SNAP_VERSION) return false;
    if (hdr.pairs_now > 1U || (hdr.has_world != 0U) != (physics->has_world != 0U)) return false;
    if (hdr.live_body_count > physics->body_capacity) return false;
    for (u32 i = 0; i < LIST_COUNT; ++i) {
        if (hdr.list_counts[i] > physics->body_capacity) return false;
    }

    // Pass 1: validate body records & compute section offsets without mutating state.
    const u64 bodies_pos = r.pos;
    for (u32 k = 0; k < hdr.live_body_count; ++k) {
        SP_SNAP_BODY_RECORD rec;
        if (!sp_read(&r, &rec, sizeof(rec))) return false;
        if (rec.index >= physics->body_capacity) return false;
        const BODY* b = &physics->bodies[rec.index];
        if (!entity_handle_is_valid(b->entity) || b->serial != rec.serial) return false;
        if ((b->character != 0) != (rec.has_character != 0U)) return false;
        if (rec.has_character) {
            SP_SNAP_CHAR_RECORD cr;
            if (!sp_read(&r, &cr, sizeof(cr))) return false;
        }
    }

    const u64 lists_pos = r.pos;
    for (u32 i = 0; i < LIST_COUNT; ++i) {
        if (!sp_read(&r, 0, (u64)hdr.list_counts[i] * sizeof(u32))) return false;
    }
    const u64 pairs0_pos = r.pos;
    if (!sp_read(&r, 0, (u64)hdr.pair_counts[0] * sizeof(PAIR))) return false;
    const u64 pairs1_pos = r.pos;
    if (!sp_read(&r, 0, (u64)hdr.pair_counts[1] * sizeof(PAIR))) return false;
    const u64 area_pos = r.pos;
    if (!sp_read(&r, 0, (u64)hdr.area_event_count * sizeof(PHYSICS_AREA_EVENT))) return false;
    const u64 contact_pos = r.pos;
    if (!sp_read(&r, 0, (u64)hdr.contact_event_count * sizeof(PHYSICS_CONTACT_EVENT))) return false;
    const u64 carried_pos = r.pos;
    if (!sp_read(&r, 0, (u64)hdr.carried_count * sizeof(CARRIED))) return false;
    const u64 jolt_pos = r.pos;
    if (!sp_read(&r, 0, hdr.jolt_size)) return false;
    if (r.pos != size) return false;

    // Pre-grow dynamic buffers before mutating physics state.
    if (!sp_buffer_ensure(&physics->pairs[0], hdr.pair_counts[0], sizeof(PAIR)) ||
        !sp_buffer_ensure(&physics->pairs[1], hdr.pair_counts[1], sizeof(PAIR)) ||
        !sp_buffer_ensure(&physics->area_events, hdr.area_event_count, sizeof(PHYSICS_AREA_EVENT)) ||
        !sp_buffer_ensure(&physics->contact_events, hdr.contact_event_count, sizeof(PHYSICS_CONTACT_EVENT)) ||
        !sp_buffer_ensure(&physics->carried, hdr.carried_count, sizeof(CARRIED))) {
        return false;
    }

    // Restore underlying Jolt world first; abort cleanly if rejected.
    if (physics->has_world && hdr.jolt_size) {
        if (!yphysics_world_snapshot_restore(physics->shapes.world, r.src + jolt_pos, hdr.jolt_size)) {
            return false;
        }
    }

    // Pass 2: restore global state & bodies.
    physics->step = hdr.step;
    physics->stepper = hdr.stepper;
    physics->is_drawing = hdr.is_drawing != 0U;
    physics->followers_unsorted = hdr.followers_unsorted != 0U;
    physics->is_new_frame = hdr.is_new_frame != 0U;
    physics->had_step = hdr.had_step != 0U;
    physics->pairs_now = hdr.pairs_now;
    physics->area_events_step = hdr.area_events_step;
    physics->contact_events_step = hdr.contact_events_step;
    physics->body_count = hdr.body_count;

    r.pos = bodies_pos;
    for (u32 k = 0; k < hdr.live_body_count; ++k) {
        SP_SNAP_BODY_RECORD rec;
        sp_read(&r, &rec, sizeof(rec));
        BODY* b = &physics->bodies[rec.index];
        b->entity = rec.entity;
        b->serial = rec.serial;
        b->kind = rec.kind;
        b->has_target = rec.has_target;
        b->is_teleport = rec.is_teleport;
        b->is_resting = rec.is_resting;
        b->has_parent = rec.has_parent;
        b->is_parent_mirrored = rec.is_parent_mirrored;
        b->reports_stay = rec.reports_stay;
        b->detects_static = rec.detects_static;
        b->warnings = rec.warnings;
        b->depth = rec.depth;
        b->awake_step = rec.awake_step;
        b->body = rec.body;
        b->settings = rec.settings;
        b->constant_force = rec.constant_force;
        b->seen = rec.seen;
        b->seen_linear = rec.seen_linear;
        b->seen_angular = rec.seen_angular;
        b->place = rec.place;
        b->from = rec.from;
        b->to = rec.to;
        b->parent = rec.parent;
        b->parent_inverse = rec.parent_inverse;
        b->parent_rotation = rec.parent_rotation;
        for (u32 l = 0; l < LIST_COUNT; ++l) b->at[l] = NOT_IN_LIST;
        if (rec.has_character) {
            SP_SNAP_CHAR_RECORD cr;
            sp_read(&r, &cr, sizeof(cr));
            b->character->handle = cr.handle;
            b->character->desc = cr.desc;
            b->character->scale = cr.scale;
            b->character->state = cr.state;
            b->character->first_carried = cr.first_carried;
        }
    }

    r.pos = lists_pos;
    for (u32 i = 0; i < LIST_COUNT; ++i) {
        physics->lists[i].count = hdr.list_counts[i];
        if (hdr.list_counts[i]) {
            sp_read(&r, physics->lists[i].items, (u64)hdr.list_counts[i] * sizeof(u32));
            const u32* items = (const u32*)physics->lists[i].items;
            for (u32 k = 0; k < hdr.list_counts[i]; ++k) {
                physics->bodies[items[k]].at[i] = k;
            }
        }
    }
    r.pos = pairs0_pos;
    physics->pairs[0].count = hdr.pair_counts[0];
    if (hdr.pair_counts[0]) sp_read(&r, physics->pairs[0].items, (u64)hdr.pair_counts[0] * sizeof(PAIR));
    r.pos = pairs1_pos;
    physics->pairs[1].count = hdr.pair_counts[1];
    if (hdr.pair_counts[1]) sp_read(&r, physics->pairs[1].items, (u64)hdr.pair_counts[1] * sizeof(PAIR));
    r.pos = area_pos;
    physics->area_events.count = hdr.area_event_count;
    if (hdr.area_event_count) sp_read(&r, physics->area_events.items, (u64)hdr.area_event_count * sizeof(PHYSICS_AREA_EVENT));
    r.pos = contact_pos;
    physics->contact_events.count = hdr.contact_event_count;
    if (hdr.contact_event_count) sp_read(&r, physics->contact_events.items, (u64)hdr.contact_event_count * sizeof(PHYSICS_CONTACT_EVENT));
    r.pos = carried_pos;
    physics->carried.count = hdr.carried_count;
    if (hdr.carried_count) sp_read(&r, physics->carried.items, (u64)hdr.carried_count * sizeof(CARRIED));
    return true;
}

b8 scene_physics_snapshot_hash(const SCENE_PHYSICS* physics, u64* out_hash) {
    if (!physics || !out_hash) return false;
    u64 h = 14695981039346656037ULL;
    h = sp_fnv(h, &physics->step, sizeof(physics->step));
    h = sp_fnv(h, &physics->pairs_now, sizeof(physics->pairs_now));
    for (u32 i = 0; i < physics->body_capacity; ++i) {
        const BODY* b = &physics->bodies[i];
        if (!entity_handle_is_valid(b->entity)) continue;
        h = sp_fnv(h, &i, sizeof(i));
        h = sp_fnv(h, &b->serial, sizeof(b->serial));
        h = sp_fnv(h, &b->place, sizeof(b->place));
        h = sp_fnv(h, &b->seen_linear, sizeof(b->seen_linear));
        h = sp_fnv(h, &b->seen_angular, sizeof(b->seen_angular));
        if (b->character) {
            h = sp_fnv(h, &b->character->state, sizeof(b->character->state));
        }
    }
    const BUFFER* p = &physics->pairs[physics->pairs_now];
    if (p->count) h = sp_fnv(h, p->items, (u64)p->count * sizeof(PAIR));
    if (physics->area_events.count) h = sp_fnv(h, physics->area_events.items, (u64)physics->area_events.count * sizeof(PHYSICS_AREA_EVENT));
    if (physics->contact_events.count) h = sp_fnv(h, physics->contact_events.items, (u64)physics->contact_events.count * sizeof(PHYSICS_CONTACT_EVENT));
    if (physics->has_world) {
        u64 jh = 0ULL;
        if (!yphysics_world_snapshot_hash(physics->shapes.world, &jh)) return false;
        h = sp_fnv(h, &jh, sizeof(jh));
    }
    *out_hash = h;
    return true;
}

static b8 sp_hook_save(void* user_data, void* out_buf, u64 capacity, u64* out_size) {
    return scene_physics_snapshot_save((const SCENE_PHYSICS*)user_data, out_buf, capacity, out_size);
}

static b8 sp_hook_restore(void* user_data, const void* buf, u64 size) {
    return scene_physics_snapshot_restore((SCENE_PHYSICS*)user_data, buf, size);
}

static b8 sp_hook_hash(void* user_data, u64* out_hash) {
    return scene_physics_snapshot_hash((const SCENE_PHYSICS*)user_data, out_hash);
}

YWORLD_SNAPSHOT_HOOK scene_physics_snapshot_hook(SCENE_PHYSICS* physics) {
    return (YWORLD_SNAPSHOT_HOOK){
        .name = "scene_physics",
        .user_data = physics,
        .save = sp_hook_save,
        .restore = sp_hook_restore,
        .hash = sp_hook_hash,
    };
}

//END Snapshots

//END What others ask
