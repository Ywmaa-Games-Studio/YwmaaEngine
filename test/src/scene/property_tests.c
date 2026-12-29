// Properties of components in worlds and scene trees, and component types that become another struct. They run with the
// engine, and in the small programs of `zig build test-scene`. A library that is really reloaded: test/scene/reload_tests.c.

#include "property_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <math.h>
#include <scene/scene_tree.h>
#include <string.h>

static const YPROPERTY_DESC* property_of(const YWORLD* world, COMPONENT_ID component, const char* name) {
    const YSTRUCT_DESC* table = yworld_component_desc(world, component)->properties;
    return table ? ystruct_property_find(table, yname_hash(name)) : 0;
}

static b8 set(SCENE_TREE* tree, ENTITY_HANDLE entity, COMPONENT_ID component, const char* name, const void* value) {
    return yworld_property_set(tree->world, entity, component, yname_hash(name), value);
}

// ---- The components of scene trees ----

static u8 builtin_tables(void) {
    SCENE_TREE* tree = scene_tree_create(0);
    YWORLD* world = tree->world;
    const TRANSFORM_COMP transform = TRANSFORM_COMP_DEFAULT;
    const DIRECTIONAL_LIGHT_COMP sun = DIRECTIONAL_LIGHT_COMP_DEFAULT;
    const POINT_LIGHT_COMP light = POINT_LIGHT_COMP_DEFAULT;
    const CAMERA_COMP camera = CAMERA_COMP_DEFAULT;
    const NAME_COMP name = {0};
    const MESH_INSTANCE_COMP mesh = {0};
    // The fields are what scene files have: changing one needs an .old_name.
    static const MESH_MATERIALS_COMP materials = {0};
    const struct {
        COMPONENT_ID component;
        const void* normal;
        const char* name;
        const char* fields[18];
    } types[] = {
        {tree->transform, &transform, "Transform", {"position", "rotation", "scale"}},
        {tree->name, &name, "Name", {"name"}},
        {tree->mesh_instance, &mesh, "MeshInstance", {"mesh", "material_override", "is_hidden"}},
        {tree->directional_light, &sun, "DirectionalLight", {"color"}},
        {tree->point_light, &light, "PointLight", {"color", "range", "falloff_constant", "falloff_linear", "falloff_quadratic"}},
        {tree->camera, &camera, "Camera", {"fov_degrees", "near_clip", "far_clip", "is_active"}},
        {tree->sky, &SKY_COMP_DEFAULT, "Sky", {"sky", "brightness"}},
        {tree->surroundings, &(SURROUNDINGS_COMP){0}, "Surroundings", {"scene"}},
        {tree->picture_effect, &PICTURE_EFFECT_COMP_DEFAULT, "PictureEffect", {"material", "order", "is_active"}},
        {tree->text, &TEXT_COMP_DEFAULT, "Text", {"text", "font", "size", "width", "line_height", "alignment", "color"}},
        {tree->area_switch, &(AREA_SWITCH_COMP){0}, "AreaSwitch", {"on_inside", "off_inside"}},
        {tree->mesh_materials, &materials, "MeshMaterials", {"slots"}},
        {tree->rigid_body, &RIGID_BODY_COMP_DEFAULT, "RigidBody", {"type", "mass", "linear_damping", "angular_damping", "gravity_factor", "linear_velocity", "angular_velocity", "constant_force", "is_continuous", "never_sleeps", "reports_contacts", "reports_stay"}},
        {tree->collider, &COLLIDER_COMP_DEFAULT, "Collider", {"shape", "center", "size", "radius", "height", "mesh", "density", "friction", "restitution", "layer", "mask"}},
        {tree->trigger_area, &TRIGGER_AREA_COMP_DEFAULT, "TriggerArea", {"is_active", "detects_static", "reports_stay"}},
        {tree->audio_source, &AUDIO_SOURCE_COMP_DEFAULT, "AudioSource", {"sound", "volume", "pitch", "is_looping", "plays_at_start", "is_3d", "falloff", "min_distance", "max_distance", "max_voices", "bus"}},
        {tree->animator, &ANIMATOR_COMP_DEFAULT, "Animator", {"clip", "speed", "is_looping", "plays_at_start", "graph", "clip_overrides", "extra_clips", "root_motion", "root_joint", "root_motion_apply", "root_motion_target", "lod_mode"}},
        {tree->joint_attachment, &JOINT_ATTACHMENT_COMP_DEFAULT, "JointAttachment", {"target", "joint", "inherit_rotation", "inherit_scale"}},
        {tree->timeline_player, &TIMELINE_PLAYER_COMP_DEFAULT, "TimelinePlayer", {"clip", "speed", "is_looping", "plays_at_start"}},
        {tree->audio_listener, &AUDIO_LISTENER_COMP_DEFAULT, "AudioListener", {"is_active"}},
        {tree->character_controller, &CHARACTER_CONTROLLER_COMP_DEFAULT, "CharacterController", {"velocity", "motion", "height", "radius", "slope_limit", "step_height", "gravity_factor", "up", "mass", "push_force", "layer", "mask", "is_solid", "turns_with_ground", "is_on_ground", "air_time"}},
    };
    const ENTITY_HANDLE entity = yworld_spawn(world, 0, 0);
    for (u32 i = 0; i < sizeof(types) / sizeof(types[0]); ++i) {
        const COMPONENT_DESC* desc = yworld_component_desc(world, types[i].component);
        expect_to_be_true(strcmp(desc->name, types[i].name) == 0 && desc->properties);
        u32 count = 0;
        for (; types[i].fields[count]; ++count) {
            const YPROPERTY_DESC* property = property_of(world, types[i].component, types[i].fields[count]);
            // What only the running game knows isn't saved.
            const b8 is_result = strcmp(types[i].fields[count], "is_on_ground") == 0 || strcmp(types[i].fields[count], "air_time") == 0;
            expect_to_be_true(property && (property->flags & ~(u32)YPROP_POINT) == (is_result ? YPROP_INSPECT | YPROP_READONLY : YPROP_ALL));
        }
        expect_should_be(count, desc->properties->property_count);
        expect_to_be_true(yworld_add(world, entity, types[i].component, 0));
        const void* added = yworld_get(world, entity, types[i].component);
        expect_to_be_true(ystruct_equals(desc->properties, added, types[i].normal));
        expect_to_be_true(ystruct_equals(desc->properties, desc->properties->default_value, types[i].normal));
        // Every byte that isn't padding belongs to a property.
        u32 bytes = 0;
        for (u32 k = 0; k < count; ++k) bytes += desc->properties->properties[k].size;
        expect_to_be_true(desc->size - bytes < desc->alignment);
    }
    // These are made while the program runs.
    u32 with_properties = 0;
    for (COMPONENT_ID id = 1; id <= yworld_component_count(world); ++id) with_properties += yworld_component_desc(world, id)->properties != 0;
    expect_should_be(21, with_properties);
    scene_tree_destroy(tree);
    return true;
}

static u8 writing_marks(void) {
    SCENE_TREE* tree = scene_tree_create(0);
    YWORLD* world = tree->world;
    const ENTITY_HANDLE parent = yworld_spawn(world, (COMPONENT_VALUE[]){{tree->transform, 0}, {tree->point_light, 0}}, 2);
    const ENTITY_HANDLE child = yworld_spawn(world, (COMPONENT_VALUE[]){{tree->transform, 0}, {tree->camera, 0}, {tree->mesh_instance, 0}}, 3);
    scene_tree_parent_set(tree, child, parent);
    scene_tree_update(tree);
    expect_to_be_false(yworld_has(world, parent, tree->dirty));

    const Vector3 position = {{{5, 0, 0}}};
    expect_to_be_true(set(tree, parent, tree->transform, "position", &position));
    expect_to_be_true(yworld_has(world, parent, tree->dirty) && !yworld_has(world, child, tree->dirty));
    scene_tree_update(tree);
    expect_float_to_be(5.0f, ((const WORLD_TRANSFORM_COMP*)yworld_get(world, child, tree->world_transform))->matrix.data[12]);
    // What is the same changes nothing.
    expect_to_be_true(set(tree, parent, tree->transform, "position", &(Vector3){{{5, -0.0f, 0}}}));
    expect_to_be_true(yworld_property_reset(world, parent, tree->transform, yname_hash("scale")));
    expect_to_be_false(yworld_has(world, parent, tree->dirty));

    // Each of the types that are drawn.
    expect_to_be_true(set(tree, parent, tree->point_light, "range", &(f32){7}) && yworld_has(world, parent, tree->dirty));
    expect_to_be_true(set(tree, child, tree->camera, "is_active", &(b8){false}) && yworld_has(world, child, tree->dirty));
    scene_tree_update(tree);
    expect_to_be_true(set(tree, child, tree->mesh_instance, "mesh", &SCENE_BOX_MESH) && yworld_has(world, child, tree->dirty));
    scene_tree_update(tree);
    expect_to_be_true(yworld_add(world, child, tree->directional_light, 0));
    scene_tree_update(tree);
    expect_to_be_true(set(tree, child, tree->directional_light, "color", &(Color){{{1, 0, 0, 1}}}) && yworld_has(world, child, tree->dirty));
    scene_tree_update(tree);

    // At once in a query too. Undo puts the old value back in the same way.
    YQUERY query = yquery_begin(world, &(YQUERY_DESC){.with = {tree->transform}});
    while (yquery_next(&query)) {
        for (u32 i = 0; i < query.count; ++i) expect_to_be_true(yworld_property_reset(world, query.entities[i], tree->transform, yname_hash("position")));
    }
    expect_to_be_true(((const TRANSFORM_COMP*)yworld_get(world, parent, tree->transform))->position.x == 0);
    expect_to_be_true(yworld_has(world, parent, tree->dirty) && !yworld_has(world, child, tree->dirty));

    // What can't be written.
    expect_to_be_false(set(tree, parent, tree->transform, "color", &position));
    expect_to_be_false(set(tree, parent, tree->camera, "is_active", &(b8){true}));
    expect_to_be_false(set(tree, parent, tree->transform, "position", 0));
    expect_to_be_false(set(tree, parent, tree->hierarchy, "depth", &(u32){1}));
    expect_to_be_false(set(tree, parent, tree->dirty, "x", &position));
    yworld_despawn(world, child);
    expect_to_be_false(set(tree, child, tree->transform, "position", &position));
    scene_tree_destroy(tree);
    return true;
}

// ---- Callbacks ----

typedef struct GUARD {
    ENTITY_HANDLE friend;
    u32 value;
} GUARD;
YPROPERTY_STRUCT(GUARD, ((GUARD){.value = 3}), YPROPERTY_ENTITY_HANDLE(GUARD, friend, 0), YPROPERTY_U32(GUARD, value, YPROP_ALL));

typedef struct GUARDS {
    SCENE_TREE* tree;
    COMPONENT_ID guard;
    u32 init_saw, changed, dropped;
    b8 ok;
} GUARDS;

static void guard_init(void* components, u32 count, void* user_data) {
    ((GUARDS*)user_data)->init_saw = count == 1 ? ((GUARD*)components)->value : 0;
}

static void guard_changed(void* components, u32 count, void* user_data) {
    (void)components;
    ((GUARDS*)user_data)->changed += count;
}

// Moves another entity while this one is removed.
static void guard_drop(void* components, u32 count, void* user_data) {
    GUARDS* guards = user_data;
    guards->dropped += count;
    const GUARD* guard = components;
    if (!yworld_is_alive(guards->tree->world, guard->friend)) return;
    guards->ok = set(guards->tree, guard->friend, guards->tree->transform, "position", &(Vector3){{{1, 1, 1}}}) &&
                 yworld_has(guards->tree->world, guard->friend, guards->tree->dirty);
}

static u8 callbacks(void) {
    GUARDS guards = {.tree = scene_tree_create(0)};
    YWORLD* world = guards.tree->world;
    guards.guard = yworld_component_register(world, &COMPONENT_DESC_OF(GUARD, .properties = YSTRUCT_OF(GUARD), .init = guard_init, .drop = guard_drop, .changed = guard_changed, .user_data = &guards));
    const ENTITY_HANDLE friend = yworld_spawn(world, &(COMPONENT_VALUE){guards.tree->transform, 0}, 1);
    const ENTITY_HANDLE entity = yworld_spawn(world, &(COMPONENT_VALUE){guards.guard, 0}, 1);
    scene_tree_update(guards.tree);
    expect_should_be(3, guards.init_saw);  // The default is there before init.
    expect_to_be_true(set(guards.tree, entity, guards.guard, "friend", &friend) && set(guards.tree, entity, guards.guard, "friend", &friend));
    expect_to_be_true(set(guards.tree, entity, guards.guard, "value", &(u32){4}) && yworld_property_reset(world, entity, guards.guard, yname_hash("value")));
    expect_should_be(3, guards.changed);
    expect_should_be(0, guards.dropped);
    expect_to_be_true(yworld_despawn(world, entity) && guards.ok && guards.dropped == 1);
    scene_tree_destroy(guards.tree);
    return true;
}

// ---- Another struct with the same name ----

typedef struct SHIP_1 {
    f32 speed;
    u32 crew;
    char title[8];
    u32 hidden;
} SHIP_1;
YPROPERTY_STRUCT(SHIP_1, ((SHIP_1){.speed = 1}), YPROPERTY_F32(SHIP_1, speed, 0), YPROPERTY_U32(SHIP_1, crew, 0), YPROPERTY_STRING(SHIP_1, title, 0));

typedef struct SHIP_2 {
    _Alignas(32) char title[8];
    f64 armor;
    f64 sailors;
    f32 speed;
    u32 cargo[64];
} SHIP_2;
YPROPERTY_STRUCT(SHIP_2, ((SHIP_2){.armor = 50}), YPROPERTY_STRING(SHIP_2, title, 0), YPROPERTY_F64(SHIP_2, armor, 0), YPROPERTY_F64(SHIP_2, sailors, 0, .old_name = "crew"), YPROPERTY_F32(SHIP_2, speed, 0));

typedef struct SHIP_HUGE {
    f32 speed;
    u32 rooms[6000];  // More than a chunk.
} SHIP_HUGE;
YPROPERTY_STRUCT(SHIP_HUGE, ((SHIP_HUGE){0}), YPROPERTY_F32(SHIP_HUGE, speed, 0));

typedef struct WEIGHT {
    u64 value;
} WEIGHT;

static const COMPONENT_DESC ship_1 = {.name = "Ship", .size = sizeof(SHIP_1), .alignment = _Alignof(SHIP_1), .properties = YSTRUCT_OF(SHIP_1)};
static const COMPONENT_DESC ship_2 = {.name = "Ship", .size = sizeof(SHIP_2), .alignment = _Alignof(SHIP_2), .properties = YSTRUCT_OF(SHIP_2)};
static const COMPONENT_DESC ship_huge = {.name = "Ship", .size = sizeof(SHIP_HUGE), .alignment = _Alignof(SHIP_HUGE), .properties = YSTRUCT_OF(SHIP_HUGE)};

#define SHIPS 700

typedef struct FLEET {
    YWORLD* world;
    COMPONENT_ID ship, weight, tag, sparse;
    ENTITY_HANDLE entities[SHIPS];
    ENTITY_HANDLE waiting[2];
} FLEET;

typedef struct FAILING_MEMORY {
    u32 blocks;
    i32 fail_after;  // -1: never
} FAILING_MEMORY;

static void* failing_allocate(void* context, u64 size, u64 alignment, u8 tag) {
    FAILING_MEMORY* memory = context;
    if (memory->fail_after == 0) return 0;
    if (memory->fail_after > 0) --memory->fail_after;
    void* block = yallocate_aligned(size, (u16)alignment, (E_MEMORY_TAG)tag);
    if (block) ++memory->blocks;
    return block;
}

static void failing_free(void* context, void* block, u64 size) {
    (void)size;
    --((FAILING_MEMORY*)context)->blocks;
    yfree(block);
}

static const ALLOCATOR_VTABLE failing_vtable = {.allocate = failing_allocate, .free = failing_free};

static b8 fleet_create(FLEET* fleet, FAILING_MEMORY* memory) {
    *memory = (FAILING_MEMORY){.fail_after = -1};
    YWORLD* world = fleet->world = yworld_create(&(YWORLD_CONFIG){.allocator = {.vtable = &failing_vtable, .context = memory}});
    fleet->ship = yworld_component_register(world, &ship_1);
    fleet->weight = yworld_component_register(world, &COMPONENT_DESC_OF(WEIGHT));
    fleet->tag = yworld_component_register(world, &COMPONENT_DESC_TAG(TAG));
    fleet->sparse = yworld_component_register(world, &COMPONENT_DESC_SPARSE_TAG(SPARSE));
    for (u32 i = 0; i < SHIPS; ++i) {
        SHIP_1 ship = {.speed = (f32)i, .crew = i * 2, .title = "S", .hidden = 77};
        ship.title[1] = (char)('a' + i % 26);
        const WEIGHT weight = {i * 3ULL};
        // Some without a ship, some with more or fewer components around it.
        fleet->entities[i] = yworld_spawn(world, (COMPONENT_VALUE[]){{fleet->weight, &weight}, {i % 5 ? fleet->ship : fleet->tag, i % 5 ? &ship : 0}, {fleet->tag, 0}}, 2 + i % 2);
        if (i % 7 == 0) yworld_add(world, fleet->entities[i], fleet->sparse, 0);
    }
    for (u32 i = 0; i < SHIPS; i += 11) yworld_despawn(world, fleet->entities[i]);
    fleet->waiting[0] = yworld_cmd_spawn(world, (COMPONENT_VALUE[]){{fleet->ship, &(SHIP_1){.speed = 5, .crew = 6, .title = "wait"}}, {fleet->weight, &(WEIGHT){1000}}}, 2);
    fleet->waiting[1] = yworld_cmd_spawn(world, (COMPONENT_VALUE[]){{fleet->weight, &(WEIGHT){1001}}, {fleet->ship, 0}}, 2);
    yworld_cmd_add(world, fleet->entities[1], fleet->ship, &(SHIP_1){.speed = 9, .crew = 1, .title = "again"});
    return fleet->world != 0;
}

static b8 fleet_check(const FLEET* fleet, const char* crew_name) {
    const YPROPERTY_DESC* speed = property_of(fleet->world, fleet->ship, "speed");
    const YPROPERTY_DESC* crew = property_of(fleet->world, fleet->ship, crew_name);
    const YPROPERTY_DESC* title = property_of(fleet->world, fleet->ship, "title");
    for (u32 i = 0; i < SHIPS; ++i) {
        const ENTITY_HANDLE entity = fleet->entities[i];
        const void* ship = yworld_get(fleet->world, entity, fleet->ship);
        const WEIGHT* weight = yworld_get(fleet->world, entity, fleet->weight);
        if (i % 11 == 0) {
            if (ship || weight || yworld_is_alive(fleet->world, entity)) return false;
            continue;
        }
        if (!weight || weight->value != i * 3ULL || (ship != 0) != (i % 5 != 0)) return false;
        if (yworld_has(fleet->world, entity, fleet->sparse) != (i % 7 == 0) || yworld_has(fleet->world, entity, fleet->tag) != (i % 5 == 0 || i % 2)) return false;
        if (!ship) continue;
        if (*(const f32*)yproperty_get(speed, ship) != (f32)i) return false;
        if (crew && (crew->type == YPROPERTY_TYPE_F64 ? *(const f64*)yproperty_get(crew, ship) != i * 2.0 : *(const u32*)yproperty_get(crew, ship) != i * 2)) return false;
        const char wanted[] = {'S', (char)('a' + i % 26), 0};
        if (title && strcmp(yproperty_get(title, ship), wanted) != 0) return false;
    }
    return true;
}

static u8 another_struct(void) {
    static FLEET fleet;
    FAILING_MEMORY memory;
    expect_to_be_true(fleet_create(&fleet, &memory));
    YWORLD* world = fleet.world;
    expect_to_be_true(fleet_check(&fleet, "crew"));
    ((SHIP_1*)yworld_get(world, fleet.entities[1], fleet.ship))->hidden = 78;

    // Not while a query runs, and without the tables only if nobody has one.
    YQUERY query = yquery_begin(world, &(YQUERY_DESC){.with = {fleet.ship}});
    expect_to_be_true(yworld_component_register(world, &ship_2) == COMPONENT_ID_INVALID);
    yquery_end(&query);
    COMPONENT_DESC wrong = ship_2;
    wrong.properties = 0;
    expect_to_be_true(yworld_component_register(world, &wrong) == COMPONENT_ID_INVALID);
    wrong = ship_2;
    wrong.properties = YSTRUCT_OF(SHIP_1);
    expect_to_be_true(yworld_component_register(world, &wrong) == COMPONENT_ID_INVALID);
    expect_to_be_true(fleet_check(&fleet, "crew") && yworld_component_desc(world, fleet.ship)->size == sizeof(SHIP_1));

    // The same struct again converts nothing: what isn't in the table stays.
    expect_to_be_true(yworld_component_register(world, &ship_1) == fleet.ship);
    expect_should_be(78, ((SHIP_1*)yworld_get(world, fleet.entities[1], fleet.ship))->hidden);

    expect_to_be_true(yworld_component_register(world, &ship_2) == fleet.ship);
    expect_to_be_true(fleet_check(&fleet, "sailors") && fleet_check(&fleet, "crew"));
    const SHIP_2* ship = yworld_get(world, fleet.entities[1], fleet.ship);
    expect_to_be_true(ship->armor == 50 && ship->cargo[63] == 0 && (size_t)ship % 32 == 0);
    // Queries find the same entities.
    u32 count = 0;
    query = yquery_begin(world, &(YQUERY_DESC){.with = {fleet.ship}});
    while (yquery_next(&query)) {
        const SHIP_2* ships = yquery_column(&query, fleet.ship);
        for (u32 i = 0; i < query.count; ++i) count += ships[i].armor == 50 && (const void*)&ships[i] == yworld_get(world, query.entities[i], fleet.ship);
    }
    u32 wanted = 0;
    for (u32 i = 0; i < SHIPS; ++i) wanted += i % 5 && i % 11;
    expect_should_be(wanted, count);

    // What waited is converted too, and one without a value gets the new default.
    expect_to_be_true(yworld_flush(world));
    ship = yworld_get(world, fleet.waiting[0], fleet.ship);
    expect_to_be_true(ship && ship->speed == 5 && ship->sailors == 6 && ship->armor == 50 && strcmp(ship->title, "wait") == 0);
    ship = yworld_get(world, fleet.waiting[1], fleet.ship);
    expect_to_be_true(ship && ship->speed == 0 && ship->armor == 50);
    expect_should_be(1001, ((WEIGHT*)yworld_get(world, fleet.waiting[1], fleet.weight))->value);
    ship = yworld_get(world, fleet.entities[1], fleet.ship);
    expect_to_be_true(ship->speed == 9 && ship->sailors == 1 && strcmp(ship->title, "again") == 0);
    yworld_despawn(world, fleet.entities[1]);

    // To chunks of its own size, back, and with changes afterwards.
    expect_to_be_true(yworld_component_register(world, &ship_huge) == fleet.ship);
    expect_to_be_true(((SHIP_HUGE*)yworld_get(world, fleet.entities[2], fleet.ship))->speed == 2);
    for (u32 i = 0; i < 2; ++i) yworld_despawn(world, fleet.waiting[i]);  // Leaves unused chunks.
    expect_to_be_true(yworld_component_register(world, &ship_1) == fleet.ship);
    for (u32 i = 2; i < SHIPS; ++i) {
        const SHIP_1* small = yworld_get(world, fleet.entities[i], fleet.ship);
        expect_to_be_true((small != 0) == (i % 5 && i % 11) && (!small || (small->speed == (f32)i && small->crew == 0)));
        if (i % 3 == 0) yworld_despawn(world, fleet.entities[i]);
        if (i % 3 == 1 && small) yworld_remove(world, fleet.entities[i], fleet.ship);
    }
    yworld_destroy(world);
    expect_should_be(0, memory.blocks);
    return true;
}

// Without memory, everything stays as it was.
static u8 another_struct_without_memory(void) {
    static FLEET fleet;
    FAILING_MEMORY memory;
    expect_to_be_true(fleet_create(&fleet, &memory));
    const COMPONENT_DESC* const versions[] = {&ship_2, &ship_huge};
    for (u32 version = 0; version < 2; ++version) {
        const u32 size = yworld_component_desc(fleet.world, fleet.ship)->size;
        yworld_trim(fleet.world);
        const u32 blocks = memory.blocks;
        u32 failures = 0;
        for (;; ++failures) {
            memory.fail_after = (i32)failures;
            const COMPONENT_ID id = yworld_component_register(fleet.world, versions[version]);
            const b8 is_done = memory.fail_after != 0 || id != COMPONENT_ID_INVALID;
            memory.fail_after = -1;
            if (is_done) {
                expect_to_be_true(id == fleet.ship);
                break;
            }
            expect_to_be_true(fleet_check(&fleet, version ? "sailors" : "crew"));
            expect_should_be(size, yworld_component_desc(fleet.world, fleet.ship)->size);
            yworld_trim(fleet.world);
            expect_should_be(blocks, memory.blocks);
        }
        expect_to_be_true(failures > 10);
        expect_to_be_true(fleet_check(&fleet, version ? "" : "sailors"));
    }
    yworld_destroy(fleet.world);
    expect_should_be(0, memory.blocks);
    return true;
}

static void ship_drop(void* components, u32 count, void* user_data) {
    (void)components, (void)count, (void)user_data;
}

static u8 renamed_types(void) {
    // Each world has its own types and tables.
    YWORLD* a = yworld_create(0);
    YWORLD* b = yworld_create(0);
    const COMPONENT_ID ship = yworld_component_register(a, &ship_1);
    const COMPONENT_ID b_ship = yworld_component_register(b, &ship_1);
    const ENTITY_HANDLE entity = yworld_spawn(a, &(COMPONENT_VALUE){ship, &(SHIP_1){.speed = 4}}, 1);
    const ENTITY_HANDLE b_entity = yworld_spawn(b, &(COMPONENT_VALUE){b_ship, &(SHIP_1){.speed = 5}}, 1);

    char old_name[] = "Ship";
    COMPONENT_DESC boat = ship_2;
    boat.name = "Boat";
    boat.old_name = old_name;
    expect_to_be_true(yworld_component_register(a, &boat) == ship);
    memset(old_name, 'x', 4);
    expect_should_be(1, yworld_component_count(a));
    expect_to_be_true(strcmp(yworld_component_desc(a, ship)->old_name, "Ship") == 0);
    expect_to_be_true(((SHIP_2*)yworld_get(a, entity, ship))->speed == 4);
    expect_to_be_true(((SHIP_1*)yworld_get(b, b_entity, b_ship))->speed == 5 && yworld_component_desc(b, b_ship)->size == sizeof(SHIP_1));
    expect_to_be_true(yworld_component_find(a, yname_hash("Boat")) == ship && yworld_component_find(a, yname_hash("Ship")) == ship);
    expect_to_be_true(yworld_component_find(b, yname_hash("Boat")) == COMPONENT_ID_INVALID);
    // The old name is free for another type.
    const COMPONENT_ID new_ship = yworld_component_register(a, &ship_1);
    expect_to_be_true(new_ship != ship && new_ship != COMPONENT_ID_INVALID && yworld_component_find(a, yname_hash("Ship")) == new_ship);
    boat.old_name = "Ship";
    expect_to_be_true(yworld_component_register(a, &boat) == ship);

    // What owns something can't be converted, but can stay as it is.
    COMPONENT_DESC owner = ship_1;
    owner.drop = ship_drop;
    expect_to_be_true(yworld_component_register(b, &owner) == b_ship);
    expect_to_be_true(yworld_component_register(b, &ship_2) == COMPONENT_ID_INVALID);
    expect_to_be_true(((SHIP_1*)yworld_get(b, b_entity, b_ship))->speed == 5);
    expect_to_be_true(yworld_despawn(b, b_entity) && yworld_component_register(b, &ship_2) == b_ship);

    // Tags have no data.
    COMPONENT_DESC tag = COMPONENT_DESC_TAG(TAG);
    tag.properties = YSTRUCT_OF(SHIP_1);
    expect_to_be_true(yworld_component_register(b, &tag) == COMPONENT_ID_INVALID);
    yworld_destroy(a);
    yworld_destroy(b);
    return true;
}

void property_register_tests(void) {
    test_manager_register_test(builtin_tables, "Properties: the components of scene trees, their names and defaults");
    test_manager_register_test(writing_marks, "Properties: writing one moves and draws the entity");
    test_manager_register_test(callbacks, "Properties: init, changed and drop");
    test_manager_register_test(another_struct, "Properties: entities keep their values when their component becomes another struct");
    test_manager_register_test(another_struct_without_memory, "Properties: a component stays as it is if there is no memory to convert it");
    test_manager_register_test(renamed_types, "Properties: renamed component types, in several worlds");
}
