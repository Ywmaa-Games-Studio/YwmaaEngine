// The physics of scenes (scene/scene_physics.h). Also built with -DYPHYSICS_NONE, where nothing may move or get lost.

#include "scene_physics_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/plugin_loader.h>
#include <math/ymath.h>
#include <scene/scene_physics.h>
#include <scene/scene_switch.h>
#include <scene/scene_undo.h>
#include <scene/yworld_internal.h>
#include <systems/job_system.h>

#ifndef YPHYSICS_NONE
#include <physics_jolt_plugin_main.h>
#endif

#include <math.h>

#define FOLDER "physics"
#include "../../scene/engine_mock.h"
#include "scene_test_tools.h"

#define STEP (1.0f / 60.0f)

//START Tools

// Not all are used without a backend.
#define TOOL static __attribute__((unused))

typedef struct STAGE {
    SCENE_TREE* tree;
    SCENE_PHYSICS* physics;
} STAGE;

TOOL STAGE stage_begin(const SCENE_PHYSICS_CONFIG* wanted) {
    STAGE stage = {.tree = tree_create()};
    SCENE_PHYSICS_CONFIG config = wanted ? *wanted : (SCENE_PHYSICS_CONFIG){0};
    config.tree = stage.tree;
    stage.physics = scene_physics_create(&config);
    return stage;
}

TOOL void stage_end(STAGE* stage) {
    scene_physics_destroy(stage->physics);
    scene_tree_destroy(stage->tree);
}

TOOL void steps_run(const STAGE* stage, u32 count) {
    for (u32 i = 0; i < count; ++i) scene_physics_step(stage->physics);
}

TOOL TRANSFORM_COMP at(f32 x, f32 y, f32 z) {
    TRANSFORM_COMP transform = TRANSFORM_COMP_DEFAULT;
    transform.position = (Vector3){{{x, y, z}}};
    return transform;
}

TOOL ENTITY_HANDLE body_spawn(const STAGE* stage, TRANSFORM_COMP place, const RIGID_BODY_COMP* rigid, const COLLIDER_COMP* collider) {
    const SCENE_TREE* tree = stage->tree;
    const COMPONENT_VALUE values[] = {{tree->transform, &place}, {tree->collider, collider}, {tree->rigid_body, rigid}};
    return yworld_spawn(tree->world, values, rigid ? 3 : 2);
}

TOOL ENTITY_HANDLE box_spawn(const STAGE* stage, f32 x, f32 y, f32 z) {
    return body_spawn(stage, at(x, y, z), &RIGID_BODY_COMP_DEFAULT, &COLLIDER_COMP_DEFAULT);
}

TOOL ENTITY_HANDLE area_spawn(const STAGE* stage, TRANSFORM_COMP place, f32 size, b8 reports_stay) {
    const SCENE_TREE* tree = stage->tree;
    COLLIDER_COMP collider = COLLIDER_COMP_DEFAULT;
    collider.size = (Vector3){{{size, size, size}}};
    TRIGGER_AREA_COMP area = TRIGGER_AREA_COMP_DEFAULT;
    area.reports_stay = reports_stay;
    return yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->transform, &place}, {tree->collider, &collider}, {tree->trigger_area, &area}}, 3);
}

// Its top is at 0.
TOOL ENTITY_HANDLE floor_spawn(const STAGE* stage) {
    COLLIDER_COMP collider = COLLIDER_COMP_DEFAULT;
    collider.size = (Vector3){{{100, 1, 100}}};
    return body_spawn(stage, at(0, -0.5f, 0), 0, &collider);
}

TOOL TRANSFORM_COMP* place_of(const STAGE* stage, ENTITY_HANDLE entity) {
    return yworld_get(stage->tree->world, entity, stage->tree->transform);
}

TOOL f32 height_of(const STAGE* stage, ENTITY_HANDLE entity) {
    return place_of(stage, entity)->position.y;
}

TOOL Vector3 drawn_at(const STAGE* stage, ENTITY_HANDLE entity) {
    const WORLD_TRANSFORM_COMP* world = yworld_get(stage->tree->world, entity, stage->tree->world_transform);
    return (Vector3){{{world->matrix.data[12], world->matrix.data[13], world->matrix.data[14]}}};
}

TOOL RIGID_BODY_COMP* rigid_of(const STAGE* stage, ENTITY_HANDLE entity) {
    return yworld_get(stage->tree->world, entity, stage->tree->rigid_body);
}

TOOL b8 near_to(f32 a, f32 b, f32 difference) {
    if (yabs(a - b) <= difference) return true;
    printf("%f should be %f\n", (double)b, (double)a);
    return false;
}

TOOL b8 property_set(const STAGE* stage, ENTITY_HANDLE entity, COMPONENT_ID component, const char* name, const void* value) {
    return yworld_property_set(stage->tree->world, entity, component, yname_hash(name), value);
}

TOOL void touch(const STAGE* stage, ENTITY_HANDLE entity) {
    yworld_add(stage->tree->world, entity, stage->tree->dirty, 0);
}

TOOL u32 area_events_count(const STAGE* stage, E_PHYSICS_EVENT kind, ENTITY_HANDLE area, ENTITY_HANDLE body) {
    u32 count, found = 0;
    const PHYSICS_AREA_EVENT* events = scene_physics_area_events(stage->physics, &count);
    for (u32 i = 0; i < count; ++i) found += events[i].kind == kind && entity_handle_equals(events[i].area, area) && entity_handle_equals(events[i].body, body);
    return found;
}

TOOL u32 contact_events_count(const STAGE* stage, E_PHYSICS_EVENT kind, ENTITY_HANDLE a, ENTITY_HANDLE b) {
    u32 count, found = 0;
    const PHYSICS_CONTACT_EVENT* events = scene_physics_contact_events(stage->physics, &count);
    for (u32 i = 0; i < count; ++i) {
        found += events[i].kind == kind && ((entity_handle_equals(events[i].a, a) && entity_handle_equals(events[i].b, b)) || (entity_handle_equals(events[i].a, b) && entity_handle_equals(events[i].b, a)));
    }
    return found;
}

//END Tools

// Everything stays in files, and undo works, also without a backend.
static const char* const saved_text = HEAD(LEVEL_ID)
    "\n[entity id=\"1\" name=\"Level\"]\nTransform = {}\n"
    "\n[entity id=\"2\" name=\"Floor\" parent=\"1\"]\nCollider = { size = [10.0, 1.0, 10.0] }\nTransform = { position = [0.0, -0.5, 0.0] }\n"
    "\n[entity id=\"3\" name=\"Ball\" parent=\"1\"]\nCollider = { layer = [\"2\"], mask = [\"1\", \"2\", \"32\"], shape = \"sphere\" }\n"
    "RigidBody = { linear_velocity = [0.0, 1.0, 0.0], mass = 3.0, never_sleeps = true, type = \"dynamic\" }\nTransform = { position = [0.0, 5.0, 0.0] }\n"
    "\n[entity id=\"4\" name=\"Door\" parent=\"1\"]\nCollider = { shape = \"capsule\" }\nTransform = {}\nTriggerArea = { detects_static = true }\n"
    "\n[entity id=\"5\" name=\"Hero\" parent=\"1\"]\nCharacterController = { height = 1.5, mask = [\"1\", \"3\"], motion = \"floating\", push_force = 0.0, velocity = [1.0, 0.0, 0.0] }\nTransform = { position = [4.0, 0.0, 0.0] }\n";

static u8 files_and_undo(void) {
    SCENE_TREE* tree = tree_create();
    ENTITY_HANDLE level = scene_file_read(tree, saved_text, strlen(saved_text), "test", NONE);
    expect_to_be_true(entity_handle_is_valid(level));
    const ENTITY_HANDLE ball = named(tree, level, "Ball"), door = named(tree, level, "Door");
    const COLLIDER_COMP* collider = yworld_get(tree->world, ball, tree->collider);
    expect_to_be_true(collider->shape == COLLIDER_SPHERE && collider->layer == 2U && collider->mask == 0x80000003U && collider->radius == 0.5f);
    const RIGID_BODY_COMP* rigid = yworld_get(tree->world, ball, tree->rigid_body);
    expect_to_be_true(rigid->mass == 3.0f && rigid->never_sleeps && rigid->linear_velocity.y == 1.0f && rigid->linear_damping == 0.05f);
    expect_to_be_true(((const TRIGGER_AREA_COMP*)yworld_get(tree->world, door, tree->trigger_area))->detects_static);
    const ENTITY_HANDLE hero = named(tree, level, "Hero");
    const CHARACTER_CONTROLLER_COMP* character = yworld_get(tree->world, hero, tree->character_controller);
    expect_to_be_true(character->height == 1.5f && character->mask == 5U && character->motion == CHARACTER_FLOATING && character->push_force == 0.0f && character->velocity.x == 1.0f && character->radius == 0.3f && character->is_solid);
    u64 length;
    char* before = scene_file_write(tree, level, &length);
    expect_to_be_true(strstr(before, "mask = [\"1\", \"2\", \"32\"]") && strstr(before, "shape = \"capsule\"") && strstr(before, "detects_static = true"));
    expect_to_be_true(strstr(before, "motion = \"floating\"") && !strstr(before, "air_time") && !strstr(before, "is_on_ground"));

    YUNDO* journal = yundo_create(0);
    SCENE_UNDO* undo = scene_undo_create(tree, journal);
    expect_to_be_true(scene_undo_property_set(undo, ball, tree->rigid_body, yname_hash("gravity_factor"), &(f32){0.25f}));
    expect_to_be_true(scene_undo_component_remove(undo, door, tree->trigger_area));
    expect_to_be_true(scene_undo_component_add(undo, level, tree->collider, 0));
    expect_to_be_true(scene_undo_property_set(undo, hero, tree->character_controller, yname_hash("height"), &(f32){1.0f}));
    expect_to_be_true(scene_undo_component_remove(undo, hero, tree->character_controller));
    expect_to_be_true(scene_undo_component_add(undo, level, tree->character_controller, 0));
    expect_to_be_false(yworld_has(tree->world, door, tree->trigger_area) || yworld_has(tree->world, hero, tree->character_controller));
    while (yundo_undo(journal)) {}
    expect_to_be_true(is_written_as(tree, level, before));
    expect_to_be_true(yworld_has(tree->world, door, tree->trigger_area) && ((const RIGID_BODY_COMP*)yworld_get(tree->world, ball, tree->rigid_body))->gravity_factor == 1.0f);

    // What the physics keep on entities is in no file.
    SCENE_PHYSICS* physics = scene_physics_create(&(SCENE_PHYSICS_CONFIG){.tree = tree});
    scene_physics_update(physics, 0.0f);
    scene_tree_update(tree);
    char* running = scene_file_write(tree, level, 0);
    expect_to_be_true(strcmp(running, before) == 0);
    expect_to_be_true(scene_physics_create(&(SCENE_PHYSICS_CONFIG){.tree = tree}) == 0);
    scene_physics_destroy(physics);
    expect_to_be_true(is_written_as(tree, level, before));
    yfree(before);
    yfree(running);
    scene_tree_destroy(tree);
    yundo_destroy(journal);
    clean();
    return true;
}

typedef struct CALLS {
    u32 before, after;
    f32 drawn_time;
} CALLS;

static void before_count(SCENE_PHYSICS* physics, void* user_data) {
    (void)physics;
    ++((CALLS*)user_data)->before;
}

static void after_count(SCENE_PHYSICS* physics, void* user_data) {
    CALLS* calls = user_data;
    if (++calls->after == calls->before) calls->drawn_time = (f32)scene_physics_step_count(physics) * scene_physics_step_time(physics);
}

static u8 steps_without_bodies(void) {
    CALLS calls = {0};
    STAGE stage = stage_begin(&(SCENE_PHYSICS_CONFIG){.steps_per_second = 100.0f, .before_step = before_count, .after_step = after_count, .user_data = &calls});
    expect_float_to_be(0.01f, scene_physics_step_time(stage.physics));
    for (u32 i = 0; i < 100; ++i) scene_physics_update(stage.physics, 0.0025f);
    expect_to_be_true(calls.before >= 24 && calls.before <= 25 && calls.after == calls.before);
    // After a long frame, not all of it.
    const u32 before = calls.before;
    scene_physics_update(stage.physics, 100.0f);
    expect_should_be(before + 8, calls.before);
    scene_physics_step(stage.physics);
    expect_should_be(before + 9, calls.after);
    // Without somebody to say otherwise, a body is a component like the others.
    const ENTITY_HANDLE box = box_spawn(&stage, 0, 5, 0);
    steps_run(&stage, 10);
    scene_tree_update(stage.tree);
    expect_to_be_true(yworld_has(stage.tree->world, box, stage.tree->rigid_body) && yworld_has(stage.tree->world, box, stage.tree->collider));
    expect_should_be(yphysics_is_available(), height_of(&stage, box) < 5.0f);
    PHYSICS_RAY_HIT hit;
    expect_should_be(yphysics_is_available(), scene_physics_ray_cast(stage.physics, (Vector3){{{0, 20, 0}}}, (Vector3){{{0, -1, 0}}}, 100.0f, 0, &hit));
    stage_end(&stage);
    clean();
    return true;
}

#ifndef YPHYSICS_NONE

static u8 a_box_lands(void) {
    STAGE stage = stage_begin(0);
    const ENTITY_HANDLE floor = floor_spawn(&stage), box = box_spawn(&stage, 1, 5, 2);
    steps_run(&stage, 30);
    // 5 - g/2 t², a bit more because of the steps and less because of damping.
    expect_to_be_true(near_to(3.72f, height_of(&stage, box), 0.05f));
    expect_to_be_true(near_to(-4.85f, rigid_of(&stage, box)->linear_velocity.y, 0.1f));
    steps_run(&stage, 200);
    expect_to_be_true(near_to(0.5f, height_of(&stage, box), 0.03f) && near_to(1.0f, place_of(&stage, box)->position.x, 0.01f));
    expect_float_to_be(-0.5f, height_of(&stage, floor));
    YPHYS_BODY_STATE state;
    expect_to_be_true(yphysics_body_state_get(scene_physics_world_get(stage.physics), scene_physics_body_get(stage.physics, box), &state) && !state.is_awake);
    expect_to_be_true(Vector3_length(rigid_of(&stage, box)->linear_velocity) == 0.0f);
    // Without its floor it falls again.
    yworld_despawn(stage.tree->world, floor);
    steps_run(&stage, 30);
    expect_to_be_true(height_of(&stage, box) < -0.5f);
    stage_end(&stage);
    clean();
    return true;
}

// Whatever the frame rate, it is drawn exactly between the last two steps.
static u8 drawn_smoothly(void) {
    f32 heights[400];
    STAGE stage = stage_begin(0);
    ENTITY_HANDLE box = box_spawn(&stage, 0, 100, 0);
    heights[0] = 100.0f;
    for (u32 i = 1; i < 400; ++i) {
        steps_run(&stage, 1);
        heights[i] = height_of(&stage, box);
    }
    stage_end(&stage);

    const f32 rates[] = {1000.0f, 144.0f, 75.0f, 60.0f, 59.94f, 37.0f, 20.0f};
    for (u32 r = 0; r <= 7; ++r) {
        stage = stage_begin(0);
        const ENTITY_HANDLE parent = yworld_spawn(stage.tree->world, (COMPONENT_VALUE[]){{stage.tree->transform, &(TRANSFORM_COMP){{{{0, 40, 0}}}, {0, 0, 0, 1}, {{{2, 2, 2}}}}}}, 1);
        box = box_spawn(&stage, 0, 30, 0);
        scene_tree_parent_set(stage.tree, box, parent);
        // Something that is drawn with it.
        const ENTITY_HANDLE hat = yworld_spawn(stage.tree->world, (COMPONENT_VALUE[]){{stage.tree->transform, &(TRANSFORM_COMP){{{{0, 1, 0}}}, {0, 0, 0, 1}, {{{1, 1, 1}}}}}}, 1);
        scene_tree_parent_set(stage.tree, hat, box);
        f64 time = 0;
        u32 random = 7;
        while (time < 1.5) {
            random = random * 1664525U + 1013904223U;
            const f32 seconds = r < 7 ? 1.0f / rates[r] : (f32)(random >> 16) / 65536.0f * 0.05f;  // the last one: always different
            time += (f64)seconds;
            scene_physics_update(stage.physics, seconds);
            scene_tree_update(stage.tree);
            const u64 steps = scene_physics_step_count(stage.physics);
            const f32 part = YCLAMP((f32)(time * 60.0 - (f64)steps), 0.0f, 1.0f);
            const f32 expected = steps ? heights[steps - 1] + (heights[steps] - heights[steps - 1]) * part : 100.0f;
            expect_to_be_true(near_to(expected, drawn_at(&stage, box).y, 0.01f));
            expect_to_be_true(near_to(expected + 2.0f, drawn_at(&stage, hat).y, 0.01f));
            expect_to_be_true(near_to(heights[steps], height_of(&stage, box) * 2.0f + 40.0f, 0.01f));
        }
        stage_end(&stage);
    }
    clean();
    return true;
}

// It comes to rest exactly where it is, and then costs nothing.
static u8 drawn_at_rest(void) {
    STAGE stage = stage_begin(0);
    floor_spawn(&stage);
    const ENTITY_HANDLE box = box_spawn(&stage, 0, 2, 0);
    for (u32 i = 0; i < 400; ++i) {
        scene_physics_update(stage.physics, 0.007f);
        scene_tree_update(stage.tree);
    }
    expect_to_be_true(drawn_at(&stage, box).y == height_of(&stage, box) && near_to(0.5f, height_of(&stage, box), 0.03f));
    scene_physics_update(stage.physics, STEP);
    expect_to_be_false(yworld_has(stage.tree->world, box, stage.tree->moved));
    // Another size is seen at once, and it isn't in the floor.
    expect_to_be_true(property_set(&stage, box, stage.tree->transform, "scale", &(Vector3){{{1, 3, 1}}}));
    scene_physics_update(stage.physics, 0.0f);
    scene_tree_update(stage.tree);
    expect_float_to_be(3.0f, ((const WORLD_TRANSFORM_COMP*)yworld_get(stage.tree->world, box, stage.tree->world_transform))->matrix.data[5]);
    steps_run(&stage, 200);
    expect_to_be_true(near_to(1.5f, height_of(&stage, box), 0.03f));
    // Without the physics it is where it was, and can be moved as before.
    scene_physics_destroy(stage.physics);
    stage.physics = 0;
    const TRANSFORM_COMP place = at(0, 9, 0);
    yworld_add(stage.tree->world, box, stage.tree->transform, &place);
    scene_tree_update(stage.tree);
    expect_float_to_be(9.0f, drawn_at(&stage, box).y);
    // And again.
    stage.physics = scene_physics_create(&(SCENE_PHYSICS_CONFIG){.tree = stage.tree});
    steps_run(&stage, 30);
    expect_to_be_true(height_of(&stage, box) < 8.0f);
    stage_end(&stage);
    clean();
    return true;
}

static u8 teleporting(void) {
    STAGE stage = stage_begin(0);
    floor_spawn(&stage);
    const ENTITY_HANDLE box = box_spawn(&stage, 0, 0.5f, 0), falling = box_spawn(&stage, 5, 50, 0);
    for (u32 i = 0; i < 120; ++i) scene_physics_update(stage.physics, STEP);
    place_of(&stage, box)->position = (Vector3){{{20, 0.51f, 0}}};
    touch(&stage, box);
    const f32 speed = rigid_of(&stage, falling)->linear_velocity.y;
    place_of(&stage, falling)->position.y += 1000.0f;
    touch(&stage, falling);
    scene_physics_update(stage.physics, 0.001f);
    scene_tree_update(stage.tree);
    // It is drawn there at once, not on the way.
    expect_float_to_be(20.0f, drawn_at(&stage, box).x);
    expect_to_be_true(drawn_at(&stage, falling).y > 900.0f);
    scene_physics_step(stage.physics);
    expect_to_be_true(near_to(0.0f, rigid_of(&stage, box)->linear_velocity.x, 0.001f) && yabs(rigid_of(&stage, box)->linear_velocity.y) < 0.5f);
    expect_to_be_true(near_to(speed, rigid_of(&stage, falling)->linear_velocity.y, 0.5f));
    steps_run(&stage, 60);
    expect_to_be_true(near_to(20.0f, place_of(&stage, box)->position.x, 0.01f) && near_to(0.5f, height_of(&stage, box), 0.03f));
    // A place that is none is left out.
    place_of(&stage, box)->position.x = NAN;
    touch(&stage, box);
    steps_run(&stage, 1);
    stage_end(&stage);
    clean();
    return true;
}

static u8 changes_reach_live_bodies(void) {
    STAGE stage = stage_begin(0);
    const SCENE_TREE* tree = stage.tree;
    const ENTITY_HANDLE floor = floor_spawn(&stage), box = box_spawn(&stage, 0, 50, 0);
    steps_run(&stage, 10);
    const YPHYS_BODY_HANDLE body = scene_physics_body_get(stage.physics, box);
    // Without gravity and damping, it keeps its speed.
    expect_to_be_true(property_set(&stage, box, tree->rigid_body, "gravity_factor", &(f32){0}) && property_set(&stage, box, tree->rigid_body, "linear_damping", &(f32){0}));
    const f32 speed = rigid_of(&stage, box)->linear_velocity.y;
    steps_run(&stage, 10);
    expect_to_be_true(near_to(speed, rigid_of(&stage, box)->linear_velocity.y, 0.0001f));
    expect_to_be_true(property_set(&stage, box, tree->rigid_body, "linear_velocity", &(Vector3){{{2, 0, 0}}}));
    steps_run(&stage, 60);
    expect_to_be_true(near_to(2.0f, place_of(&stage, box)->position.x, 0.001f));
    expect_to_be_true(property_set(&stage, box, tree->rigid_body, "linear_damping", &(f32){1}));
    steps_run(&stage, 60);
    expect_to_be_true(near_to(0.73f, rigid_of(&stage, box)->linear_velocity.x, 0.03f));
    // Mass: the same push, and the density again with 0.
    expect_to_be_true(property_set(&stage, box, tree->rigid_body, "linear_velocity", &(Vector3){0}) && property_set(&stage, box, tree->rigid_body, "mass", &(f32){2}));
    expect_to_be_true(scene_physics_impulse_add(stage.physics, box, (Vector3){{{10, 0, 0}}}));
    expect_to_be_true(near_to(5.0f, rigid_of(&stage, box)->linear_velocity.x, 0.001f));
    expect_to_be_true(property_set(&stage, box, tree->rigid_body, "mass", &(f32){0}) && scene_physics_velocity_set(stage.physics, box, Vector3_zero(), Vector3_zero()));
    expect_to_be_true(scene_physics_impulse_add(stage.physics, box, (Vector3){{{1000, 0, 0}}}) && near_to(1.0f, rigid_of(&stage, box)->linear_velocity.x, 0.001f));
    // All of this was the same body.
    const YPHYS_BODY_HANDLE same_body = scene_physics_body_get(stage.physics, box);
    expect_to_be_true(same_body.index == body.index && same_body.generation == body.generation);

    // A force that stays: 1000 N on 1000 kg.
    expect_to_be_true(property_set(&stage, box, tree->rigid_body, "linear_damping", &(f32){0}) && property_set(&stage, box, tree->rigid_body, "constant_force", &(Vector3){{{0, 0, 1000}}}));
    steps_run(&stage, 60);
    expect_to_be_true(near_to(1.0f, rigid_of(&stage, box)->linear_velocity.z, 0.001f));
    expect_to_be_true(property_set(&stage, box, tree->rigid_body, "constant_force", &(Vector3){0}));
    expect_to_be_true(scene_physics_force_add(stage.physics, box, (Vector3){{{0, 0, -60000}}}));
    steps_run(&stage, 5);
    expect_to_be_true(near_to(0.0f, rigid_of(&stage, box)->linear_velocity.z, 0.001f));

    // Lying on the floor with another shape and size, then it stays in the air, then it falls through.
    const TRANSFORM_COMP low = at(0, 1.0f, 0);
    yworld_add(tree->world, box, tree->transform, &low);
    yworld_property_reset(tree->world, box, tree->rigid_body, yname_hash("gravity_factor"));
    yworld_property_reset(tree->world, box, tree->rigid_body, yname_hash("linear_velocity"));
    steps_run(&stage, 200);
    expect_to_be_true(near_to(0.5f, height_of(&stage, box), 0.03f));
    expect_to_be_true(property_set(&stage, box, tree->collider, "size", &(Vector3){{{1, 0.2f, 1}}}));
    steps_run(&stage, 200);
    expect_to_be_true(near_to(0.1f, height_of(&stage, box), 0.03f));
    expect_to_be_true(property_set(&stage, box, tree->collider, "shape", &(E_COLLIDER_SHAPE){COLLIDER_SPHERE}));
    steps_run(&stage, 200);
    expect_to_be_true(near_to(0.5f, height_of(&stage, box), 0.03f));
    expect_to_be_true(property_set(&stage, box, tree->rigid_body, "type", &(E_RIGID_BODY_TYPE){RIGID_BODY_STATIC}));
    yworld_despawn(tree->world, floor);
    const ENTITY_HANDLE other_floor = floor_spawn(&stage);
    steps_run(&stage, 60);
    expect_to_be_true(near_to(0.5f, height_of(&stage, box), 0.03f));
    expect_to_be_true(property_set(&stage, box, tree->rigid_body, "type", &(E_RIGID_BODY_TYPE){RIGID_BODY_DYNAMIC}));
    steps_run(&stage, 60);
    expect_to_be_true(near_to(0.5f, height_of(&stage, box), 0.03f));
    expect_to_be_true(property_set(&stage, other_floor, tree->collider, "mask", &(u32){0}));
    steps_run(&stage, 60);
    expect_to_be_true(height_of(&stage, box) < -2.0f);

    // Without the RigidBody it stands still, and without the Collider it is no body.
    const f32 height = height_of(&stage, box);
    yworld_remove(tree->world, box, tree->rigid_body);
    steps_run(&stage, 30);
    expect_float_to_be(height, height_of(&stage, box));
    PHYSICS_RAY_HIT hit;
    const Vector3 origin = {{{place_of(&stage, box)->position.x - 10.0f, height, place_of(&stage, box)->position.z}}};
    expect_to_be_true(scene_physics_ray_cast(stage.physics, origin, (Vector3){{{1, 0, 0}}}, 20.0f, 0, &hit) && same(hit.entity, box) && near_to(9.5f, hit.distance, 0.01f) && hit.normal.x < -0.9f);
    yworld_remove(tree->world, box, tree->collider);
    steps_run(&stage, 1);
    expect_to_be_false(scene_physics_ray_cast(stage.physics, origin, (Vector3){{{1, 0, 0}}}, 20.0f, 0, &hit));
    expect_to_be_true(!scene_physics_body_get(stage.physics, box).generation);
    stage_end(&stage);
    clean();
    return true;
}

static u8 friction_changes(void) {
    STAGE stage = stage_begin(0);
    const ENTITY_HANDLE floor = floor_spawn(&stage);
    expect_to_be_true(property_set(&stage, floor, stage.tree->collider, "friction", &(f32){0}));
    const ENTITY_HANDLE box = box_spawn(&stage, 0, 0.5f, 0);
    rigid_of(&stage, box)->linear_velocity.x = 5.0f;
    steps_run(&stage, 60);
    expect_to_be_true(rigid_of(&stage, box)->linear_velocity.x > 4.5f);
    expect_to_be_true(property_set(&stage, floor, stage.tree->collider, "friction", &(f32){1}));
    steps_run(&stage, 120);
    expect_to_be_true(yabs(rigid_of(&stage, box)->linear_velocity.x) < 0.01f);
    stage_end(&stage);
    clean();
    return true;
}

static u8 scales(void) {
    STAGE stage = stage_begin(0);
    const SCENE_TREE* tree = stage.tree;
    floor_spawn(&stage);
    const struct {
        E_COLLIDER_SHAPE shape;
        Vector3 scale;
        f32 height;  // Of its middle, when it lies on the floor.
    } cases[] = {
        {COLLIDER_BOX, {{{2, 3, 4}}}, 1.5f},
        {COLLIDER_BOX, {{{-2, 3, 4}}}, 1.5f},
        {COLLIDER_SPHERE, {{{1, 1, 3}}}, 1.5f},
        {COLLIDER_CYLINDER, {{{3, 0.5f, 1}}}, 0.5f},
        {COLLIDER_CAPSULE, {{{2, 1, 2}}}, 1.0f},  // Only the round ends are left.
    };
    ENTITY_HANDLE entities[5], children[5];
    for (u32 i = 0; i < 5; ++i) {
        COLLIDER_COMP collider = COLLIDER_COMP_DEFAULT;
        collider.shape = cases[i].shape;
        TRANSFORM_COMP place = at((f32)i * 10.0f, 4, 0);
        place.scale = cases[i].scale;
        entities[i] = body_spawn(&stage, place, &RIGID_BODY_COMP_DEFAULT, &collider);
        // The same, but the scale is above it.
        place.position.z = 20.0f;
        const ENTITY_HANDLE parent = yworld_spawn(tree->world, &(COMPONENT_VALUE){tree->transform, &place}, 1);
        children[i] = body_spawn(&stage, at(0, 0, 0), &RIGID_BODY_COMP_DEFAULT, &collider);
        scene_tree_parent_set(stage.tree, children[i], parent);
    }
    steps_run(&stage, 300);
    for (u32 i = 0; i < 5; ++i) {
        expect_to_be_true(near_to(cases[i].height, height_of(&stage, entities[i]), 0.04f));
        Matrice4 matrix;
        expect_to_be_true(scene_tree_world_matrix_get(tree, children[i], &matrix) && near_to(cases[i].height, matrix.data[13], 0.04f));
        expect_to_be_true(near_to((f32)i * 10.0f, matrix.data[12], 0.05f) && place_of(&stage, children[i])->scale.x == 1.0f);
    }
    stage_end(&stage);
    clean();
    return true;
}

// The parent is turned, larger and mirrored: in the world, the body does the same as without it.
static u8 bodies_below_parents(void) {
    for (u32 variant = 0; variant < 4; ++variant) {
        STAGE stage = stage_begin(0);
        const SCENE_TREE* tree = stage.tree;
        TRANSFORM_COMP above = at(3, 7, -2);
        above.rotation = Quaternion_from_axis_angle((Vector3){{{0.6f, 0.0f, 0.8f}}}, 1.1f, true);
        if (variant & 1) above.scale = (Vector3){{{2, 2, 2}}};
        if (variant & 2) above.scale.y = -above.scale.y;
        const ENTITY_HANDLE parent = yworld_spawn(tree->world, &(COMPONENT_VALUE){tree->transform, &above}, 1);
        TRANSFORM_COMP place = at(1, 2, 3);
        place.rotation = Quaternion_from_axis_angle((Vector3){{{0, 1, 0}}}, 0.7f, true);
        RIGID_BODY_COMP rigid = RIGID_BODY_COMP_DEFAULT;
        rigid.gravity_factor = 0.0f;
        const ENTITY_HANDLE box = body_spawn(&stage, place, &rigid, &COLLIDER_COMP_DEFAULT);
        scene_tree_parent_set(stage.tree, box, parent);
        Matrice4 start, now;
        expect_to_be_true(scene_tree_world_matrix_get(tree, box, &start));
        steps_run(&stage, 20);
        expect_to_be_true(scene_tree_world_matrix_get(tree, box, &now));
        for (u32 i = 0; i < 16; ++i) expect_to_be_true(near_to(start.data[i], now.data[i], 0.0002f));
        // A turn around the world's up.
        rigid_of(&stage, box)->angular_velocity.y = 1.0f;
        rigid_of(&stage, box)->angular_damping = 0.0f;
        rigid_of(&stage, box)->linear_velocity.x = 1.0f;
        rigid_of(&stage, box)->linear_damping = 0.0f;
        touch(&stage, box);
        for (u32 i = 0; i < 60; ++i) scene_physics_update(stage.physics, STEP);
        scene_physics_step(stage.physics);
        const f32 seconds = (f32)scene_physics_step_count(stage.physics) * STEP - 20.0f * STEP;
        expect_to_be_true(scene_tree_world_matrix_get(tree, box, &now));
        const Matrice4 turned = Matrice4_multiply(start, Quaternion_to_Matrice4(Quaternion_from_axis_angle((Vector3){{{0, 1, 0}}}, seconds, true)));
        for (u32 i = 0; i < 12; ++i) expect_to_be_true(near_to(turned.data[i], now.data[i], 0.01f));
        expect_to_be_true(near_to(start.data[12] + seconds, now.data[12], 0.01f) && near_to(start.data[13], now.data[13], 0.01f) && near_to(start.data[14], now.data[14], 0.01f));
        scene_tree_update(stage.tree);
        expect_to_be_true(near_to(now.data[12], drawn_at(&stage, box).x, 0.001f));
        // It goes with a parent that is moved.
        const Vector3 speed = rigid_of(&stage, box)->linear_velocity;
        place_of(&stage, parent)->position.y += 100.0f;
        touch(&stage, parent);
        steps_run(&stage, 1);
        Matrice4 moved;
        expect_to_be_true(scene_tree_world_matrix_get(tree, box, &moved) && near_to(now.data[13] + 100.0f, moved.data[13], 0.01f));
        expect_to_be_true(near_to(speed.x, rigid_of(&stage, box)->linear_velocity.x, 0.001f) && near_to(0, rigid_of(&stage, box)->linear_velocity.y, 0.001f));
        stage_end(&stage);
    }
    clean();
    return true;
}

static u8 colliders_below_a_body(void) {
    STAGE stage = stage_begin(0);
    const SCENE_TREE* tree = stage.tree;
    floor_spawn(&stage);
    // A table: the plate on the entity itself, and two feet below it, of which one is below something else.
    COLLIDER_COMP plate = COLLIDER_COMP_DEFAULT, foot = COLLIDER_COMP_DEFAULT;
    plate.size = (Vector3){{{4, 0.2f, 1}}};
    foot.size = (Vector3){{{0.2f, 1, 1}}};
    const ENTITY_HANDLE table = body_spawn(&stage, at(0, 2, 0), &RIGID_BODY_COMP_DEFAULT, &plate);
    const ENTITY_HANDLE left = body_spawn(&stage, at(-1.5f, -0.5f, 0), 0, &foot), right = body_spawn(&stage, at(0, 0, 0), 0, &foot);
    const ENTITY_HANDLE group = yworld_spawn(tree->world, &(COMPONENT_VALUE){tree->transform, &(TRANSFORM_COMP){{{{1.5f, -0.5f, 0}}}, {0, 0, 0, 1}, {{{1, 1, 1}}}}}, 1);
    scene_tree_parent_set(stage.tree, left, table);
    scene_tree_parent_set(stage.tree, group, table);
    scene_tree_parent_set(stage.tree, right, group);
    // An area below it is none of its feet.
    const ENTITY_HANDLE area = area_spawn(&stage, at(0, -3, 0), 1.0f, false);
    scene_tree_parent_set(stage.tree, area, table);
    steps_run(&stage, 200);
    expect_to_be_true(near_to(1.0f, height_of(&stage, table), 0.03f) && near_to(1.0f, place_of(&stage, table)->rotation.w, 0.001f));
    const YPHYS_BODY_HANDLE body = scene_physics_body_get(stage.physics, table), part = scene_physics_body_get(stage.physics, right);
    expect_to_be_true(body.generation && body.index == part.index && body.generation == part.generation);
    expect_to_be_true(scene_physics_impulse_add(stage.physics, right, Vector3_zero()));
    PHYSICS_RAY_HIT hit;
    expect_to_be_true(scene_physics_ray_cast(stage.physics, (Vector3){{{1.5f, 0.3f, -9}}}, (Vector3){{{0, 0, 1}}}, 20.0f, 0, &hit) && same(hit.entity, table));
    // Without a foot, it falls over.
    yworld_despawn(tree->world, group);
    steps_run(&stage, 200);
    expect_to_be_true(height_of(&stage, table) < 0.9f && yabs(place_of(&stage, table)->rotation.w) < 0.999f);
    // The left one alone isn't a part of anything. It stays where it is now.
    scene_tree_parent_set(stage.tree, left, NONE);
    const TRANSFORM_COMP high = at(30, 5, 0);
    yworld_add(tree->world, left, tree->transform, &high);
    steps_run(&stage, 10);
    expect_to_be_true(height_of(&stage, left) == 5.0f && scene_physics_body_get(stage.physics, left).index != scene_physics_body_get(stage.physics, table).index);
    // With a RigidBody above it, it falls with that.
    const ENTITY_HANDLE cart = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->transform, 0}, {tree->rigid_body, 0}}, 2);
    steps_run(&stage, 10);
    expect_float_to_be(0.0f, height_of(&stage, cart));  // It has no Collider yet.
    scene_tree_parent_set(stage.tree, left, cart);
    steps_run(&stage, 20);
    expect_to_be_true(height_of(&stage, cart) < -0.2f && height_of(&stage, left) == 5.0f);
    stage_end(&stage);
    clean();
    return true;
}

static ENTITY_HANDLE platform;
static b8 platform_moves;

static void platform_move(SCENE_PHYSICS* physics, void* user_data) {
    (void)physics;
    const STAGE* stage = user_data;
    if (!platform_moves) return;
    place_of(stage, platform)->position.x += 1.0f / 60.0f;
    touch(stage, platform);
}

static u8 kinematic_bodies(void) {
    STAGE stage = {0};
    stage = stage_begin(&(SCENE_PHYSICS_CONFIG){.before_step = platform_move, .user_data = &stage});
    RIGID_BODY_COMP rigid = RIGID_BODY_COMP_DEFAULT;
    rigid.type = RIGID_BODY_KINEMATIC;
    COLLIDER_COMP plate = COLLIDER_COMP_DEFAULT;
    plate.size = (Vector3){{{4, 0.2f, 4}}};
    platform = body_spawn(&stage, at(0, 0, 0), &rigid, &plate);
    const ENTITY_HANDLE box = box_spawn(&stage, 0, 0.6f, 0);
    platform_moves = false;
    steps_run(&stage, 30);
    // Moved in the steps: it carries what is on it, and both are drawn between the steps.
    platform_moves = true;
    f32 last = 0;
    for (u32 i = 0; i < 288; ++i) {
        scene_physics_update(stage.physics, 1.0f / 144.0f);
        scene_tree_update(stage.tree);
        const f32 x = drawn_at(&stage, platform).x;
        if (i > 5) expect_to_be_true(near_to(1.0f / 144.0f, x - last, 0.0005f));
        last = x;
    }
    expect_to_be_true(near_to(place_of(&stage, platform)->position.x, place_of(&stage, box)->position.x, 0.15f));
    expect_to_be_true(near_to(0.6f, height_of(&stage, box), 0.03f));
    platform_moves = false;
    steps_run(&stage, 60);
    expect_to_be_true(near_to(0.0f, rigid_of(&stage, box)->linear_velocity.x, 0.01f));

    // Moved in frames: drawn exactly where the game puts it.
    for (u32 i = 0; i < 60; ++i) {
        place_of(&stage, platform)->position.x += 0.003f;
        touch(&stage, platform);
        scene_physics_update(stage.physics, 0.004f);
        scene_tree_update(stage.tree);
        expect_float_to_be(place_of(&stage, platform)->position.x, drawn_at(&stage, platform).x);
    }
    steps_run(&stage, 2);
    YPHYS_BODY_STATE state;
    expect_to_be_true(yphysics_body_state_get(scene_physics_world_get(stage.physics), scene_physics_body_get(stage.physics, platform), &state));
    expect_to_be_true(near_to(place_of(&stage, platform)->position.x, state.position.x, 0.001f) && Vector3_length(state.linear_velocity) == 0.0f);

    // A jump pushes nobody: the box stays, and falls.
    steps_run(&stage, 60);
    const f32 x = place_of(&stage, box)->position.x;
    place_of(&stage, platform)->position.x += 50.0f;
    touch(&stage, platform);
    expect_to_be_true(scene_physics_teleport(stage.physics, platform));
    steps_run(&stage, 30);
    expect_to_be_true(near_to(x, place_of(&stage, box)->position.x, 0.05f) && height_of(&stage, box) < 0.0f);
    expect_to_be_false(scene_physics_impulse_add(stage.physics, platform, (Vector3){{{1, 0, 0}}}));
    stage_end(&stage);
    clean();
    return true;
}

static u8 bodies_below_bodies(void) {
    STAGE stage = stage_begin(0);
    const SCENE_TREE* tree = stage.tree;
    RIGID_BODY_COMP flying = RIGID_BODY_COMP_DEFAULT, still = RIGID_BODY_COMP_DEFAULT;
    flying.gravity_factor = still.gravity_factor = 0.0f;
    flying.linear_damping = 0.0f;
    flying.linear_velocity.x = 6.0f;
    const ENTITY_HANDLE ship = body_spawn(&stage, at(0, 0, 0), &flying, &COLLIDER_COMP_DEFAULT);
    const ENTITY_HANDLE area = area_spawn(&stage, at(0, 0, 5), 1.0f, false);      // goes with it
    const ENTITY_HANDLE free = body_spawn(&stage, at(0, 3, 0), &still, &COLLIDER_COMP_DEFAULT);  // stays where it is
    scene_tree_parent_set(stage.tree, area, ship);
    scene_tree_parent_set(stage.tree, free, ship);
    const ENTITY_HANDLE target = body_spawn(&stage, at(12, 0, 5), &still, &COLLIDER_COMP_DEFAULT);
    u32 enters = 0, exits = 0;
    for (u32 i = 0; i < 180; ++i) {
        scene_physics_update(stage.physics, STEP);
        scene_tree_update(stage.tree);
        enters += area_events_count(&stage, PHYSICS_EVENT_ENTER, area, target);
        exits += area_events_count(&stage, PHYSICS_EVENT_EXIT, area, target);
        if (i < 2) continue;
        expect_to_be_true(near_to(0.0f, drawn_at(&stage, free).x, 0.001f) && near_to(3.0f, drawn_at(&stage, free).y, 0.001f));
        expect_to_be_true(near_to(drawn_at(&stage, ship).x, drawn_at(&stage, area).x, 0.0001f));
    }
    expect_to_be_true(near_to(18.0f, place_of(&stage, ship)->position.x, 0.15f) && near_to(-place_of(&stage, ship)->position.x, place_of(&stage, free)->position.x, 0.001f));
    expect_to_be_true(place_of(&stage, area)->position.z == 5.0f && enters == 1 && exits == 1);
    // The one that stays is asleep by now.
    expect_to_be_true(yworld_has(tree->world, free, tree->rigid_body) && Vector3_length(rigid_of(&stage, free)->linear_velocity) == 0.0f);
    stage_end(&stage);
    clean();
    return true;
}

static u8 areas(void) {
    STAGE stage = stage_begin(0);
    const SCENE_TREE* tree = stage.tree;
    const ENTITY_HANDLE floor = floor_spawn(&stage);
    const ENTITY_HANDLE area = area_spawn(&stage, at(0, 5, 0), 2.0f, true), wide = area_spawn(&stage, at(20, 1, 0), 4.0f, false);
    const ENTITY_HANDLE box = box_spawn(&stage, 0, 8, 0);
    u32 enter_step = 0, exit_step = 0, enters = 0, stays_in = 0, exits = 0;
    for (u32 i = 1; i <= 120; ++i) {
        steps_run(&stage, 1);
        const b8 is_inside = height_of(&stage, box) < 6.5f && height_of(&stage, box) > 3.5f;
        if (area_events_count(&stage, PHYSICS_EVENT_ENTER, area, box)) ++enters, enter_step = i;
        stays_in += area_events_count(&stage, PHYSICS_EVENT_STAY, area, box);
        if (area_events_count(&stage, PHYSICS_EVENT_EXIT, area, box)) ++exits, exit_step = i;
        ENTITY_HANDLE inside[4];
        const u32 count = scene_physics_area_bodies(stage.physics, area, inside, 4);
        expect_to_be_true(count == (enters && !exits) && (!count || same(inside[0], box)));
        // At most two steps late.
        if (is_inside != (b8)count) expect_to_be_true(yabs(height_of(&stage, box) - 6.5f) < 0.5f || yabs(height_of(&stage, box) - 3.5f) < 0.5f);
    }
    expect_to_be_true(enters == 1 && exits == 1 && exit_step > enter_step && stays_in == exit_step - enter_step - 1);

    // Asleep in an area: it doesn't leave.
    const ENTITY_HANDLE sleeper = box_spawn(&stage, 20, 0.5f, 0), other = box_spawn(&stage, 22, 0.5f, 1);
    steps_run(&stage, 1);
    expect_to_be_true(area_events_count(&stage, PHYSICS_EVENT_ENTER, wide, sleeper) == 1 && area_events_count(&stage, PHYSICS_EVENT_ENTER, wide, other) == 1);
    // The floor stands still, and it doesn't ask for that. The other area isn't told either.
    expect_to_be_true(area_events_count(&stage, PHYSICS_EVENT_ENTER, wide, floor) == 0);
    for (u32 i = 0; i < 200; ++i) {
        steps_run(&stage, 1);
        u32 count;
        scene_physics_area_events(stage.physics, &count);
        expect_should_be(0, count);
    }
    ENTITY_HANDLE inside[1];
    expect_to_be_true(scene_physics_area_bodies(stage.physics, wide, inside, 1) == 2);

    // Removed inside: it goes out, with a handle that isn't alive.
    yworld_despawn(tree->world, sleeper);
    expect_to_be_true(scene_physics_area_bodies(stage.physics, wide, inside, 1) == 1 && same(inside[0], other));
    steps_run(&stage, 1);
    expect_to_be_true(area_events_count(&stage, PHYSICS_EVENT_EXIT, wide, sleeper) == 1 && area_events_count(&stage, PHYSICS_EVENT_EXIT, wide, other) == 0);
    // Only its RigidBody or its Collider goes, or it is put somewhere else.
    yworld_remove(tree->world, other, tree->collider);
    steps_run(&stage, 1);
    expect_to_be_true(area_events_count(&stage, PHYSICS_EVENT_EXIT, wide, other) == 1);
    yworld_add(tree->world, other, tree->collider, 0);
    steps_run(&stage, 1);
    expect_to_be_true(area_events_count(&stage, PHYSICS_EVENT_ENTER, wide, other) == 1);
    place_of(&stage, other)->position.x += 30.0f;
    touch(&stage, other);
    steps_run(&stage, 1);
    expect_to_be_true(area_events_count(&stage, PHYSICS_EVENT_EXIT, wide, other) == 1);
    place_of(&stage, other)->position.x -= 30.0f;
    touch(&stage, other);
    steps_run(&stage, 1);
    expect_to_be_true(area_events_count(&stage, PHYSICS_EVENT_ENTER, wide, other) == 1);
    // Another size makes another body, which is the same for the area.
    expect_to_be_true(property_set(&stage, other, tree->collider, "size", &(Vector3){{{0.5f, 1, 0.5f}}}));
    for (u32 i = 0; i < 3; ++i) {
        steps_run(&stage, 1);
        expect_to_be_true(!area_events_count(&stage, PHYSICS_EVENT_EXIT, wide, other) && !area_events_count(&stage, PHYSICS_EVENT_ENTER, wide, other));
    }
    // Off, on, with what stands still, and gone.
    expect_to_be_true(property_set(&stage, wide, tree->trigger_area, "is_active", &(b8){false}));
    steps_run(&stage, 1);
    expect_to_be_true(area_events_count(&stage, PHYSICS_EVENT_EXIT, wide, other) == 1 && scene_physics_area_bodies(stage.physics, wide, 0, 0) == 0);
    expect_to_be_true(property_set(&stage, wide, tree->trigger_area, "is_active", &(b8){true}) && property_set(&stage, wide, tree->trigger_area, "detects_static", &(b8){true}));
    steps_run(&stage, 1);
    expect_to_be_true(area_events_count(&stage, PHYSICS_EVENT_ENTER, wide, other) == 1 && area_events_count(&stage, PHYSICS_EVENT_ENTER, wide, floor) == 1);
    yworld_despawn(tree->world, wide);
    steps_run(&stage, 1);
    expect_to_be_true(area_events_count(&stage, PHYSICS_EVENT_EXIT, wide, other) == 1 && area_events_count(&stage, PHYSICS_EVENT_EXIT, wide, floor) == 1);
    stage_end(&stage);
    clean();
    return true;
}

typedef struct SEEN_EVENTS {
    const STAGE* stage;
    ENTITY_HANDLE area;
    ENTITY_HANDLE gem;
    u32 before, after, collected;
} SEEN_EVENTS;

static void events_before(SCENE_PHYSICS* physics, void* user_data) {
    SEEN_EVENTS* seen = user_data;
    u32 count;
    scene_physics_area_events(physics, &count);
    seen->before += count;
}

static void events_after(SCENE_PHYSICS* physics, void* user_data) {
    SEEN_EVENTS* seen = user_data;
    u32 count;
    const PHYSICS_AREA_EVENT* events = scene_physics_area_events(physics, &count);
    seen->after += count;
    for (u32 i = 0; i < count; ++i) {
        // What is found is taken, at once.
        if (events[i].kind != PHYSICS_EVENT_ENTER || !entity_handle_equals(events[i].area, seen->gem)) continue;
        ++seen->collected;
        yworld_despawn(seen->stage->tree->world, seen->gem);
    }
}

// Nobody misses an event or gets it twice: not in the steps, and not in frames that are shorter or longer than one.
static u8 events_in_steps_and_frames(void) {
    const f32 frames[] = {0.004f, STEP, 0.05f};
    for (u32 r = 0; r < 3; ++r) {
        SEEN_EVENTS seen = {0};
        STAGE stage = stage_begin(&(SCENE_PHYSICS_CONFIG){.before_step = events_before, .after_step = events_after, .user_data = &seen});
        seen.stage = &stage;
        seen.area = area_spawn(&stage, at(0, 5, 0), 2.0f, false);
        seen.gem = area_spawn(&stage, at(0, 0, 0), 2.0f, false);
        box_spawn(&stage, 0, 8, 0);
        box_spawn(&stage, 0.1f, 12, 0);
        u32 in_frames = 0, collected = 0;
        for (f32 time = 0; time < 2.5f; time += frames[r]) {
            scene_physics_update(stage.physics, frames[r]);
            scene_tree_update(stage.tree);
            u32 count;
            const PHYSICS_AREA_EVENT* events = scene_physics_area_events(stage.physics, &count);
            in_frames += count;
            for (u32 i = 0; i < count; ++i) collected += events[i].kind == PHYSICS_EVENT_ENTER && entity_handle_equals(events[i].area, seen.gem);
        }
        // In and out of the first one twice, and the first box takes the second one.
        expect_to_be_true(in_frames == 6 && seen.after == 6 && seen.before == 6 && seen.collected == 1 && collected == 1);
        stage_end(&stage);
    }
    clean();
    return true;
}

static u8 contacts_are_told(void) {
    STAGE stage = stage_begin(0);
    const SCENE_TREE* tree = stage.tree;
    const ENTITY_HANDLE floor = floor_spawn(&stage), quiet = box_spawn(&stage, 5, 1, 0), box = box_spawn(&stage, 0, 1, 0);
    rigid_of(&stage, box)->reports_contacts = rigid_of(&stage, box)->reports_stay = true;
    u32 enters = 0, contacts = 0, exits = 0;
    for (u32 i = 0; i < 300; ++i) {
        steps_run(&stage, 1);
        enters += contact_events_count(&stage, PHYSICS_EVENT_ENTER, box, floor);
        exits += contact_events_count(&stage, PHYSICS_EVENT_EXIT, box, floor);
        contacts += contact_events_count(&stage, PHYSICS_EVENT_STAY, box, floor);
        expect_should_be(0, contact_events_count(&stage, PHYSICS_EVENT_ENTER, quiet, floor));
    }
    // It has been asleep for long, and still touches the floor.
    expect_to_be_true(enters == exits + 1 && contacts > 250);
    u32 count;
    const PHYSICS_CONTACT_EVENT* events = scene_physics_contact_events(stage.physics, &count);
    expect_should_be(1, count);
    expect_to_be_true(near_to(0.0f, events[0].position.y, 0.05f) && near_to(entity_handle_equals(events[0].a, box) ? -1.0f : 1.0f, events[0].normal.y, 0.001f));
    expect_to_be_true(scene_physics_impulse_add(stage.physics, box, (Vector3){{{0, 5000, 0}}}));
    exits = 0;
    for (u32 i = 0; i < 10; ++i) {
        steps_run(&stage, 1);
        exits += contact_events_count(&stage, PHYSICS_EVENT_EXIT, box, floor);
    }
    expect_should_be(1, exits);
    steps_run(&stage, 200);
    yworld_despawn(tree->world, floor);
    steps_run(&stage, 1);
    expect_to_be_true(contact_events_count(&stage, PHYSICS_EVENT_EXIT, box, floor) == 1);
    stage_end(&stage);
    clean();
    return true;
}

static u8 models_as_colliders(void) {
    STAGE stage = stage_begin(0);
    const SCENE_TREE* tree = stage.tree;
    // The wedge of test/physics/scene_main.c as a mesh, straight, mirrored and larger: what falls on it lands on its slope.
    COLLIDER_COMP mesh = COLLIDER_COMP_DEFAULT, hull = COLLIDER_COMP_DEFAULT, ball = COLLIDER_COMP_DEFAULT;
    mesh.shape = COLLIDER_MESH;
    mesh.mesh = MOCK_MODEL;
    hull.shape = COLLIDER_HULL;
    ball.shape = COLLIDER_SPHERE;
    ball.radius = 0.05f;
    ENTITY_HANDLE balls[3];
    for (u32 i = 0; i < 3; ++i) {
        TRANSFORM_COMP place = at((f32)i * 10.0f, 0, 0);
        if (i == 1) place.scale.x = -1.0f;
        if (i == 2) place.scale = (Vector3){{{2, 3, 2}}};
        body_spawn(&stage, place, 0, &mesh);
        PHYSICS_RAY_HIT hit;
        steps_run(&stage, 1);
        expect_to_be_true(scene_physics_ray_cast(stage.physics, (Vector3){{{place.position.x, 10, 0}}}, (Vector3){{{0, -1, 0}}}, 20.0f, 0, &hit));
        expect_to_be_true(near_to(10.0f - place.scale.y * 0.5f, hit.distance, 0.01f) && (i == 1 ? hit.normal.x < -0.1f : hit.normal.x > 0.1f));
        balls[i] = body_spawn(&stage, at(place.position.x, 4, 0), &RIGID_BODY_COMP_DEFAULT, &ball);
    }
    steps_run(&stage, 70);
    // They roll down: to the right, and in the mirrored one to the left.
    expect_to_be_true(place_of(&stage, balls[0])->position.x > 0.05f && place_of(&stage, balls[1])->position.x < 9.95f && place_of(&stage, balls[2])->position.x > 20.05f);

    // With the model of the MeshInstance: as a hull, and a mesh that moves is one, too. The engine's box is one as well.
    floor_spawn(&stage);
    const COMPONENT_VALUE values[] = {{tree->transform, &(TRANSFORM_COMP){{{{35, 1, 0}}}, {0, 0, 0, 1}, {{{1, 1, 1}}}}}, {tree->rigid_body, 0}, {tree->collider, &hull}, {tree->mesh_instance, &(MESH_INSTANCE_COMP){.mesh = MOCK_MODEL}}};
    const ENTITY_HANDLE wedge = yworld_spawn(tree->world, values, 4);
    const ENTITY_HANDLE cube = body_spawn(&stage, at(40, 1, 0), &RIGID_BODY_COMP_DEFAULT, &(COLLIDER_COMP){.shape = COLLIDER_MESH, .mesh = SCENE_BOX_MESH, .friction = 0.5f, .layer = 1, .mask = 1});
    // Nothing chosen: no shape.
    const ENTITY_HANDLE nothing = body_spawn(&stage, at(30, 1, 0), &RIGID_BODY_COMP_DEFAULT, &hull);
    steps_run(&stage, 200);
    expect_to_be_true(near_to(0.0f, height_of(&stage, wedge), 0.03f) && near_to(0.5f, height_of(&stage, cube), 0.03f) && height_of(&stage, nothing) == 1.0f);
    // Another model in the MeshInstance is another hull.
    expect_to_be_true(property_set(&stage, wedge, tree->mesh_instance, "mesh", &SCENE_BOX_MESH));
    place_of(&stage, wedge)->position.y = 1.0f;
    touch(&stage, wedge);
    steps_run(&stage, 200);
    expect_to_be_true(near_to(0.5f, height_of(&stage, wedge), 0.03f));
    stage_end(&stage);
    clean();
    return true;
}

//START Characters

static CHARACTER_CONTROLLER_COMP* character_of(const STAGE* stage, ENTITY_HANDLE entity) {
    return yworld_get(stage->tree->world, entity, stage->tree->character_controller);
}

static ENTITY_HANDLE character_spawn(const STAGE* stage, TRANSFORM_COMP place, const CHARACTER_CONTROLLER_COMP* character) {
    return yworld_spawn(stage->tree->world, (COMPONENT_VALUE[]){{stage->tree->transform, &place}, {stage->tree->character_controller, character}}, 2);
}

static ENTITY_HANDLE block_spawn(const STAGE* stage, Vector3 middle, Vector3 size) {
    COLLIDER_COMP collider = COLLIDER_COMP_DEFAULT;
    collider.size = size;
    return body_spawn(stage, at(middle.x, middle.y, middle.z), 0, &collider);
}

typedef struct WALK {
    STAGE stage;
    ENTITY_HANDLE hero;
    f32 speed;
    f32 turn_per_step;
} WALK;

static void hero_control(SCENE_PHYSICS* physics, void* user_data) {
    (void)physics;
    WALK* walk = user_data;
    CHARACTER_CONTROLLER_COMP* hero = character_of(&walk->stage, walk->hero);
    if (!hero) return;
    hero->velocity.x = walk->speed;
    if (walk->turn_per_step == 0.0f) return;
    TRANSFORM_COMP* place = place_of(&walk->stage, walk->hero);
    place->rotation = Quaternion_multiply(Quaternion_from_axis_angle((Vector3){{{0, 1, 0}}}, walk->turn_per_step, true), place->rotation);
    touch(&walk->stage, walk->hero);
}

static u8 a_character_walks(void) {
    STAGE stage = stage_begin(0);
    const ENTITY_HANDLE floor = floor_spawn(&stage);
    const ENTITY_HANDLE hero = character_spawn(&stage, at(0, 1, 0), 0);
    PHYSICS_CHARACTER_GROUND ground;
    scene_physics_step(stage.physics);
    expect_to_be_true(!character_of(&stage, hero)->is_on_ground && character_of(&stage, hero)->air_time > 0.0f && character_of(&stage, hero)->velocity.y < 0.0f && !scene_physics_character_ground(stage.physics, hero, &ground));
    steps_run(&stage, 60);
    expect_to_be_true(character_of(&stage, hero)->is_on_ground && character_of(&stage, hero)->air_time == 0.0f && character_of(&stage, hero)->velocity.y == 0.0f && near_to(0.0f, height_of(&stage, hero), 0.002f));
    expect_to_be_true(scene_physics_character_ground(stage.physics, hero, &ground) && entity_handle_equals(ground.entity, floor) && ground.normal.y > 0.999f && !ground.is_too_steep);
    // Up a step, and along a wall.
    block_spawn(&stage, (Vector3){{{3, 0, 0}}}, (Vector3){{{2, 0.5f, 6}}});
    block_spawn(&stage, (Vector3){{{4.5f, 2, 0}}}, (Vector3){{{1, 4, 40}}});
    for (u32 i = 0; i < 120; ++i) {
        character_of(&stage, hero)->velocity.x = 3.0f;
        character_of(&stage, hero)->velocity.z = 1.0f;
        scene_physics_step(stage.physics);
        expect_to_be_true(character_of(&stage, hero)->is_on_ground);
    }
    expect_to_be_true(near_to(3.7f, place_of(&stage, hero)->position.x, 0.01f) && near_to(0.25f, height_of(&stage, hero), 0.003f) && near_to(2.0f, place_of(&stage, hero)->position.z, 0.05f));
    expect_to_be_true(near_to(0.0f, character_of(&stage, hero)->velocity.x, 0.001f) && near_to(1.0f, character_of(&stage, hero)->velocity.z, 0.001f));
    // A jump is one line.
    character_of(&stage, hero)->velocity = (Vector3){{{0, 5, 0}}};
    f32 highest = 0, longest = 0;
    for (u32 i = 0; i < 90; ++i) {
        scene_physics_step(stage.physics);
        highest = YMAX(highest, height_of(&stage, hero));
        longest = YMAX(longest, character_of(&stage, hero)->air_time);
    }
    expect_to_be_true(near_to(0.25f + 5.0f * 5.0f / 2.0f / 9.81f, highest, 0.06f) && near_to(1.02f, longest, 0.05f) && character_of(&stage, hero)->is_on_ground);

    // Somebody puts it elsewhere: at once, and it goes on from there.
    place_of(&stage, hero)->position = (Vector3){{{-10, 3, 0}}};
    touch(&stage, hero);
    scene_physics_update(stage.physics, 0.0f);
    scene_tree_update(stage.tree);
    expect_float_to_be(-10.0f, drawn_at(&stage, hero).x);
    steps_run(&stage, 90);
    expect_to_be_true(near_to(-10.0f, place_of(&stage, hero)->position.x, 0.001f) && near_to(0.0f, height_of(&stage, hero), 0.002f));
    // Other gravity counts for it, too.
    scene_physics_gravity_set(stage.physics, (Vector3){{{0, -1.6f, 0}}});
    character_of(&stage, hero)->velocity.y = 2.0f;
    steps_run(&stage, 60);
    expect_to_be_true(near_to(2.0f - 0.8f, height_of(&stage, hero), 0.05f));
    // Floating: it goes where it is told, and nothing pulls it down.
    character_of(&stage, hero)->motion = CHARACTER_FLOATING;
    for (u32 i = 0; i < 60; ++i) {
        character_of(&stage, hero)->velocity = (Vector3){{{1, 2, 0}}};
        scene_physics_step(stage.physics);
    }
    expect_to_be_true(near_to(3.2f, height_of(&stage, hero), 0.06f) && near_to(-9.0f, place_of(&stage, hero)->position.x, 0.01f) && character_of(&stage, hero)->air_time == 0.0f && !character_of(&stage, hero)->is_on_ground);
    stage_end(&stage);
    clean();
    return true;
}

static u8 a_character_crouches(void) {
    STAGE stage = stage_begin(0);
    floor_spawn(&stage);
    block_spawn(&stage, (Vector3){{{4, 1.7f, 0}}}, (Vector3){{{4, 1, 4}}});  // 1.2 m above the floor, from 2 to 6.
    const ENTITY_HANDLE hero = character_spawn(&stage, at(0, 0, 0), 0);
    for (u32 i = 0; i < 90; ++i) character_of(&stage, hero)->velocity.x = 3.0f, scene_physics_step(stage.physics);
    expect_to_be_true(place_of(&stage, hero)->position.x < 1.9f);
    character_of(&stage, hero)->height = 1.0f;
    for (u32 i = 0; i < 60; ++i) character_of(&stage, hero)->velocity.x = 3.0f, scene_physics_step(stage.physics);
    const f32 x = place_of(&stage, hero)->position.x;
    expect_to_be_true(x > 3.0f && x < 5.0f && near_to(1.0f, scene_physics_character_height(stage.physics, hero), 0.001f));
    // No room to stand up. It tries until there is.
    character_of(&stage, hero)->height = 1.8f;
    character_of(&stage, hero)->velocity.x = 0.0f;
    steps_run(&stage, 30);
    expect_to_be_true(near_to(1.0f, scene_physics_character_height(stage.physics, hero), 0.001f) && near_to(x, place_of(&stage, hero)->position.x, 0.001f) && near_to(0.0f, height_of(&stage, hero), 0.002f));
    for (u32 i = 0; i < 60; ++i) character_of(&stage, hero)->velocity.x = 4.0f, scene_physics_step(stage.physics);
    expect_to_be_true(near_to(1.8f, scene_physics_character_height(stage.physics, hero), 0.001f));
    // Larger with the entity, and around an own `up`.
    TRANSFORM_COMP large = at(-10, 0, 0);
    large.scale = (Vector3){{{1, 2, 1}}};
    const ENTITY_HANDLE giant = character_spawn(&stage, large, 0);
    scene_physics_step(stage.physics);
    expect_to_be_true(near_to(3.6f, scene_physics_character_height(stage.physics, giant), 0.001f));
    PHYSICS_RAY_HIT hit;
    expect_to_be_true(scene_physics_ray_cast(stage.physics, (Vector3){{{-20, 3.3f, 0}}}, (Vector3){{{1, 0, 0}}}, 15.0f, 0, &hit) && entity_handle_equals(hit.entity, giant));
    block_spawn(&stage, (Vector3){{{-20, 5, 20}}}, (Vector3){{{1, 10, 10}}});
    CHARACTER_CONTROLLER_COMP climber = CHARACTER_CONTROLLER_COMP_DEFAULT;
    climber.up = (Vector3){{{7, 0, 0}}};
    const ENTITY_HANDLE spider = character_spawn(&stage, at(-18.5f, 3, 20), &climber);
    for (u32 i = 0; i < 120; ++i) character_of(&stage, spider)->velocity.y = 1.0f, scene_physics_step(stage.physics);
    expect_to_be_true(character_of(&stage, spider)->is_on_ground && near_to(-19.5f, place_of(&stage, spider)->position.x, 0.003f) && height_of(&stage, spider) > 4.3f);
    stage_end(&stage);
    clean();
    return true;
}

// The same place at any frame rate, and each picture shows an even movement.
static u8 a_character_is_drawn_smoothly(void) {
    const f32 rates[] = {24.0f, 60.0f, 90.0f, 144.0f, 1000.0f};
    f32 first = 0.0f;
    for (u32 rate = 0; rate < 5; ++rate) {
        WALK walk = {.speed = 3.0f, .turn_per_step = 0.02f};
        walk.stage = stage_begin(&(SCENE_PHYSICS_CONFIG){.before_step = hero_control, .user_data = &walk});
        const STAGE* stage = &walk.stage;
        floor_spawn(stage);
        walk.hero = character_spawn(stage, at(0, 0, 0), 0);
        f32 last = 0.0f;
        f64 time = 0.0;
        while (scene_physics_step_count(stage->physics) < 120) {
            scene_physics_update(stage->physics, 1.0f / rates[rate]);
            scene_tree_update(stage->tree);
            time += 1.0 / (f64)rates[rate];
            const f32 x = drawn_at(stage, walk.hero).x;
            if (time > 0.1) expect_to_be_true(near_to(3.0f / rates[rate], x - last, 0.0002f) && near_to(3.0f * ((f32)time - STEP), x, 0.003f));
            last = x;
        }
        while (scene_physics_step_count(stage->physics) < 125) scene_physics_step(stage->physics);
        const f32 x = place_of(stage, walk.hero)->position.x;
        if (rate == 0) first = x;
        expect_to_be_true(first == x && near_to(125 * 0.05f, x, 0.001f));
        stage_end(&walk.stage);
    }

    // Turned in a frame, it is drawn like that at once, also between two steps, and goes on as before.
    WALK walk = {.speed = 3.0f};
    walk.stage = stage_begin(&(SCENE_PHYSICS_CONFIG){.before_step = hero_control, .user_data = &walk});
    const STAGE* stage = &walk.stage;
    floor_spawn(stage);
    walk.hero = character_spawn(stage, at(0, 0, 0), 0);
    f32 last = 0.0f;
    for (u32 i = 1; i < 200; ++i) {
        const f32 angle = (f32)i * 0.01f;
        place_of(stage, walk.hero)->rotation = Quaternion_from_axis_angle((Vector3){{{0, 1, 0}}}, angle, true);
        touch(stage, walk.hero);
        scene_physics_update(stage->physics, 1.0f / 144.0f);
        scene_tree_update(stage->tree);
        const Matrice4* drawn = &((const WORLD_TRANSFORM_COMP*)yworld_get(stage->tree->world, walk.hero, stage->tree->world_transform))->matrix;
        expect_to_be_true(near_to(ycos(angle), drawn->data[0], 0.0005f));
        if (i > 10) expect_to_be_true(near_to(3.0f / 144.0f, drawn->data[12] - last, 0.0002f));
        last = drawn->data[12];
    }
    stage_end(&walk.stage);
    clean();
    return true;
}

typedef struct CARRIED_RIDE {
    STAGE stage;
    ENTITY_HANDLE platform;
    ENTITY_HANDLE riders[2];
    u32 step;
} CARRIED_RIDE;

static TRANSFORM_COMP ride_place(u32 step) {
    const f32 time = (f32)step * STEP;
    TRANSFORM_COMP place = at(ysin(time) * 6.0f, 3.0f + ysin(time * 1.7f), ycos(time * 0.6f) * 4.0f);
    place.rotation = Quaternion_from_axis_angle((Vector3){{{0, 1, 0}}}, time * 0.8f, true);
    return place;
}

static void ride_control(SCENE_PHYSICS* physics, void* user_data) {
    (void)physics;
    CARRIED_RIDE* ride = user_data;
    *place_of(&ride->stage, ride->platform) = ride_place(++ride->step);
    touch(&ride->stage, ride->platform);
    // They want to stand still on it.
    for (u32 i = 0; i < 2; ++i) character_of(&ride->stage, ride->riders[i])->velocity = Vector3_zero();
}

static u8 a_character_rides(void) {
    CARRIED_RIDE ride = {0};
    ride.stage = stage_begin(&(SCENE_PHYSICS_CONFIG){.before_step = ride_control, .user_data = &ride});
    const STAGE* stage = &ride.stage;
    RIGID_BODY_COMP rigid = RIGID_BODY_COMP_DEFAULT;
    rigid.type = RIGID_BODY_KINEMATIC;
    COLLIDER_COMP plate = COLLIDER_COMP_DEFAULT;
    plate.size = (Vector3){{{5, 0.5f, 5}}};
    ride.platform = body_spawn(stage, ride_place(0), &rigid, &plate);
    TRANSFORM_COMP place = ride_place(0);
    place.position = Vector3_add(place.position, (Vector3){{{1.5f, 0.25f, 0.5f}}});
    const ENTITY_HANDLE hero = character_spawn(stage, place, 0);
    // One that belongs to the platform rides in the same way.
    const ENTITY_HANDLE child = character_spawn(stage, at(-1.5f, 0.25f, -0.5f), 0);
    expect_to_be_true(scene_tree_parent_set(stage->tree, child, ride.platform));
    ride.riders[0] = hero;
    ride.riders[1] = child;
    // As seen from the platform, both stay where they are, in every picture, for a minute.
    Vector3 there[2] = {0};
    f32 furthest = 0.0f, turned = 0.0f;
    for (u32 i = 0; i < 100 * 60; ++i) {
        scene_physics_update(stage->physics, 0.01f);
        scene_tree_update(stage->tree);
        const Matrice4 platform_place = ((const WORLD_TRANSFORM_COMP*)yworld_get(stage->tree->world, ride.platform, stage->tree->world_transform))->matrix;
        const Matrice4 inside = Matrice4_inverse(platform_place);
        for (u32 k = 0; k < 2; ++k) {
            const Vector3 now = Vector3_transform(drawn_at(stage, k ? child : hero), inside);
            if (i == 20) there[k] = now;
            if (i > 20) furthest = YMAX(furthest, Vector3_distance(there[k], now));
        }
        const Matrice4* drawn = &((const WORLD_TRANSFORM_COMP*)yworld_get(stage->tree->world, hero, stage->tree->world_transform))->matrix;
        turned = YMAX(turned, yabs(drawn->data[0] - platform_place.data[0]));
    }
    expect_to_be_true(near_to(0.0f, furthest, 0.002f) && near_to(0.0f, turned, 0.02f));
    expect_to_be_true(character_of(stage, hero)->is_on_ground && Vector3_length(character_of(stage, hero)->velocity) < 0.001f);
    PHYSICS_CHARACTER_GROUND ground;
    expect_to_be_true(scene_physics_character_ground(stage->physics, hero, &ground) && entity_handle_equals(ground.entity, ride.platform) && Vector3_length(ground.velocity) > 0.1f);
    // Without turning along.
    character_of(stage, hero)->turns_with_ground = false;
    const Quaternion before = place_of(stage, hero)->rotation;
    steps_run(stage, 30);
    expect_to_be_true(memcmp(&before, &place_of(stage, hero)->rotation, sizeof(before)) == 0);
    stage_end(&ride.stage);
    clean();
    return true;
}

static u8 areas_and_children_of_characters(void) {
    STAGE stage = stage_begin(0);
    const SCENE_TREE* tree = stage.tree;
    floor_spawn(&stage);
    const ENTITY_HANDLE area = area_spawn(&stage, at(3, 1, 0), 2.0f, false);
    for (u32 pass = 0; pass < 2; ++pass) {
        const ENTITY_HANDLE hero = character_spawn(&stage, at(0, 0, 0), 0);
        character_of(&stage, hero)->is_solid = pass == 0;
        u32 enters = 0, exits = 0;
        for (u32 i = 0; i < 120; ++i) {
            character_of(&stage, hero)->velocity.x = 3.0f;
            scene_physics_step(stage.physics);
            enters += area_events_count(&stage, PHYSICS_EVENT_ENTER, area, hero);
            exits += area_events_count(&stage, PHYSICS_EVENT_EXIT, area, hero);
        }
        expect_to_be_true(enters == 1 && exits == 1);
        // Deleted inside.
        place_of(&stage, hero)->position.x = 3.0f;
        touch(&stage, hero);
        steps_run(&stage, 2);
        ENTITY_HANDLE inside;
        expect_to_be_true(scene_physics_area_bodies(stage.physics, area, &inside, 1) == 1 && entity_handle_equals(inside, hero));
        yworld_despawn(tree->world, hero);
        scene_physics_step(stage.physics);
        expect_should_be(1U, area_events_count(&stage, PHYSICS_EVENT_EXIT, area, hero));
        expect_should_be(0U, scene_physics_area_bodies(stage.physics, area, &inside, 1));
    }

    // What it carries, such as a shield, isn't in its way, but it is in that of others.
    const ENTITY_HANDLE hero = character_spawn(&stage, at(-10, 0, 0), 0);
    RIGID_BODY_COMP rigid = RIGID_BODY_COMP_DEFAULT;
    rigid.type = RIGID_BODY_KINEMATIC;
    COLLIDER_COMP plate = COLLIDER_COMP_DEFAULT;
    plate.size = (Vector3){{{0.1f, 1, 1}}};
    const ENTITY_HANDLE shield = body_spawn(&stage, at(0.35f, 1, 0), &rigid, &plate);
    expect_to_be_true(scene_tree_parent_set(stage.tree, shield, hero));
    const ENTITY_HANDLE eye = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->transform, &(TRANSFORM_COMP){.position = {{{0, 1.6f, 0}}}, .rotation = {{{0, 0, 0, 1}}}, .scale = {{{1, 1, 1}}}}}}, 1);
    expect_to_be_true(scene_tree_parent_set(stage.tree, eye, hero));
    const ENTITY_HANDLE box = box_spawn(&stage, -8, 0.5f, 0);
    f32 last = 0.0f;
    for (u32 i = 0; i < 90; ++i) {
        character_of(&stage, hero)->velocity.x = i < 60 ? -3.0f : 3.0f;
        scene_physics_update(stage.physics, STEP);
        scene_tree_update(stage.tree);
        const f32 x = drawn_at(&stage, hero).x;
        if (i > 3 && i < 60) expect_to_be_true(near_to(-0.05f, x - last, 0.001f));
        last = x;
        expect_to_be_true(near_to(x, drawn_at(&stage, eye).x, 0.0001f) && near_to(1.6f, drawn_at(&stage, eye).y, 0.003f) && near_to(x + 0.35f, drawn_at(&stage, shield).x, 0.0001f));
    }
    for (u32 i = 0; i < 90; ++i) character_of(&stage, hero)->velocity.x = 3.0f, scene_physics_step(stage.physics);
    expect_to_be_true(place_of(&stage, box)->position.x > -7.9f);

    // It wins over a RigidBody and its own Collider. Removed, those work again.
    const ENTITY_HANDLE mixed = box_spawn(&stage, 20, 0, 0);
    expect_to_be_true(yworld_add(tree->world, mixed, tree->character_controller, 0));
    steps_run(&stage, 30);
    expect_to_be_true(character_of(&stage, mixed)->is_on_ground && near_to(0.0f, height_of(&stage, mixed), 0.003f));
    yworld_remove(tree->world, mixed, tree->character_controller);
    place_of(&stage, mixed)->position.y = 3.0f;
    touch(&stage, mixed);
    steps_run(&stage, 90);
    expect_to_be_true(near_to(0.5f, height_of(&stage, mixed), 0.03f) && scene_physics_character_height(stage.physics, mixed) == 0.0f);
    stage_end(&stage);
    clean();
    return true;
}

//END Characters

//START The same every time

static u64 bytes_hash(u64 hash, const void* bytes, u64 size) {
    for (u64 i = 0; i < size; ++i) hash = (hash ^ ((const u8*)bytes)[i]) * 0x100000001B3ULL;
    return hash;
}

static u32 random_next(u32* state) {
    *state = *state * 1664525U + 1013904223U;
    return *state >> 8;
}

// Bodies, areas, parents and changes at random. What comes out only depends on `seed`.
static u64 random_world_run(u32 seed, u32 step_count, b8 has_frames) {
    STAGE stage = stage_begin(0);
    SCENE_TREE* tree = stage.tree;
    floor_spawn(&stage);
    ENTITY_HANDLE entities[160];
    u32 count = 0, random = seed;
    u64 hash = 0xCBF29CE484222325ULL;
    for (u32 step = 0; step < step_count; ++step) {
        for (u32 change = 0; change < 3; ++change) {
            const u32 what = random_next(&random) % 16;
            const u32 pick = count ? random_next(&random) % count : 0;
            const TRANSFORM_COMP place = at((f32)(random_next(&random) % 80) * 0.1f - 4.0f, 1.0f + (f32)(random_next(&random) % 60) * 0.1f, (f32)(random_next(&random) % 80) * 0.1f - 4.0f);
            if (what < 7 && count < 160) {
                COLLIDER_COMP collider = COLLIDER_COMP_DEFAULT;
                collider.shape = (E_COLLIDER_SHAPE)(random_next(&random) % 5);
                collider.mesh = MOCK_MODEL;
                collider.height = 1.0f + (f32)(random_next(&random) % 3);
                RIGID_BODY_COMP rigid = RIGID_BODY_COMP_DEFAULT;
                rigid.type = random_next(&random) % 5 ? RIGID_BODY_DYNAMIC : (E_RIGID_BODY_TYPE)(random_next(&random) % 3);
                rigid.reports_contacts = random_next(&random) % 2;
                rigid.reports_stay = random_next(&random) % 2;
                if (what == 0) entities[count++] = area_spawn(&stage, place, 3.0f, true);
                else entities[count++] = body_spawn(&stage, place, what == 1 ? 0 : &rigid, &collider);
            } else if (what == 7 && count > 40) {
                yworld_despawn(tree->world, entities[pick]);
                entities[pick] = entities[--count];
            } else if (what == 8 && count) {
                scene_tree_parent_set(tree, entities[pick], random_next(&random) % 2 ? entities[random_next(&random) % count] : NONE);
            } else if (what == 9 && count) {
                if (place_of(&stage, entities[pick])) yworld_add(tree->world, entities[pick], tree->transform, &place);
            } else if (what == 10 && count) {
                const COMPONENT_ID types[] = {tree->rigid_body, tree->collider, tree->trigger_area};
                const COMPONENT_ID component = types[random_next(&random) % 3];
                if (yworld_has(tree->world, entities[pick], component)) yworld_remove(tree->world, entities[pick], component);
                else yworld_add(tree->world, entities[pick], component, 0);
            } else if (what == 11 && count) {
                property_set(&stage, entities[pick], tree->collider, "radius", &(f32){0.2f + (f32)(random_next(&random) % 8) * 0.1f});
            } else if (what == 12 && count) {
                scene_physics_impulse_add(stage.physics, entities[pick], (Vector3){{{0, 3000, 500}}});
            } else if (what == 13 && count) {
                property_set(&stage, entities[pick], tree->rigid_body, "type", &(E_RIGID_BODY_TYPE){(E_RIGID_BODY_TYPE)(random_next(&random) % 3)});
            } else if (what >= 14 && count) {
                CHARACTER_CONTROLLER_COMP* character = yworld_get(tree->world, entities[pick], tree->character_controller);
                if (!character) {
                    yworld_add(tree->world, entities[pick], tree->character_controller, 0);
                } else if (random_next(&random) % 5 == 0) {
                    yworld_remove(tree->world, entities[pick], tree->character_controller);
                } else {
                    character->velocity = Vector3_sub(place.position, (Vector3){{{0, 3, 0}}});
                    character->height = 1.0f + (f32)(random_next(&random) % 10) * 0.1f;
                    character->motion = random_next(&random) % 4 ? CHARACTER_WALKING : CHARACTER_FLOATING;
                    character->is_solid = random_next(&random) % 3 != 0;
                }
            }
            // Children went with their parents.
            for (u32 i = 0; i < count; ++i) while (i < count && !yworld_is_alive(tree->world, entities[i])) entities[i] = entities[--count];
        }
        if (has_frames) {
            scene_physics_update(stage.physics, STEP);
            scene_tree_update(tree);
        } else {
            scene_physics_step(stage.physics);
            if (step % 7 == 0) scene_tree_update(tree);
        }
        u32 event_count;
        const PHYSICS_AREA_EVENT* areas_told = scene_physics_area_events(stage.physics, &event_count);
        hash = bytes_hash(hash, areas_told, (u64)event_count * sizeof(*areas_told));
        const PHYSICS_CONTACT_EVENT* contacts = scene_physics_contact_events(stage.physics, &event_count);
        hash = bytes_hash(hash, contacts, (u64)event_count * sizeof(*contacts));
        for (u32 i = 0; i < count; ++i) hash = bytes_hash(hash, place_of(&stage, entities[i]), sizeof(TRANSFORM_COMP));
    }
    stage_end(&stage);
    return hash;
}

static void* jobs_start(u8 workers) {
    JOB_SYSTEM_CONFIG config = {.frame_worker_count = workers, .io_worker_count = 1, .single_threaded = workers == 0};
    u64 size = 0;
    if (!job_system_init(&size, 0, &config)) return 0;
    void* state = yallocate_aligned(size, 64, MEMORY_TAG_JOB);
    if (state && job_system_init(&size, state, &config)) return state;
    if (state) yfree(state);
    return 0;
}

static u8 the_same_with_and_without_jobs(void) {
    enum { SEEDS = 3 };
    u64 expected[SEEDS * 2];
    for (u32 i = 0; i < SEEDS * 2; ++i) expected[i] = random_world_run(i / 2 + 1, 240, i % 2);
    for (u32 i = 0; i < SEEDS * 2; ++i) expect_should_be(expected[i], random_world_run(i / 2 + 1, 240, i % 2));
    const u8 workers[] = {0, 1, 4};
    for (u32 k = 0; k < 3; ++k) {
        void* jobs = jobs_start(workers[k]);
        expect_to_be_true(jobs);
        u32 same_count = 0;
        for (u32 i = 0; i < SEEDS * 2; ++i) same_count += expected[i] == random_world_run(i / 2 + 1, 240, i % 2);
        job_system_shutdown(jobs);
        yfree(jobs);
        expect_should_be(SEEDS * 2, same_count);
    }
    clean();
    return true;
}

//END The same every time

//START Switches

static void switches_steps_run(const STAGE* stage, u32 count) {
    steps_run(stage, count);
    scene_switches_update(stage->tree, stage->physics);
}

static u8 areas_switch_entities(void) {
    STAGE stage = stage_begin(0);
    const SCENE_TREE* tree = stage.tree;
    YWORLD* world = tree->world;
    floor_spawn(&stage);
    const ENTITY_HANDLE lamp = yworld_spawn(world, 0, 0), sun = yworld_spawn(world, 0, 0), own = yworld_spawn(world, 0, 0);
    // Two areas have the same lamp, side by side with a gap. The first one has the sun too.
    const ENTITY_HANDLE left = area_spawn(&stage, at(0, 1, 0), 4, false), right = area_spawn(&stage, at(10, 1, 0), 4, false);
    yworld_add(world, left, tree->area_switch, &(AREA_SWITCH_COMP){.on_inside = lamp, .off_inside = sun});
    yworld_add(world, right, tree->area_switch, &(AREA_SWITCH_COMP){.on_inside = lamp});
    scene_tree_off_set(stage.tree, own, true);
    // Before the first step, and while nobody can walk.
    scene_switches_update(stage.tree, stage.physics);
    box_spawn(&stage, 0, 1, 0);
    switches_steps_run(&stage, 2);
    expect_to_be_false(scene_tree_is_off(tree, lamp) || scene_tree_is_off(tree, sun));

    const ENTITY_HANDLE hero = character_spawn(&stage, at(5, 1, 0), &CHARACTER_CONTROLLER_COMP_DEFAULT);
    switches_steps_run(&stage, 2);
    expect_to_be_true(scene_tree_is_off(tree, lamp) && !scene_tree_is_off(tree, sun));
    const struct {
        f32 x;
        b8 lamp_is_off, sun_is_off;
    } places[] = {{0.5f, false, true}, {10, false, false}, {5, true, false}, {0.5f, false, true}};
    for (u32 i = 0; i < 4; ++i) {
        place_of(&stage, hero)->position.x = places[i].x;
        yworld_add(world, hero, tree->dirty, 0);
        switches_steps_run(&stage, 3);
        expect_should_be(places[i].lamp_is_off, scene_tree_is_off(tree, lamp));
        expect_should_be(places[i].sun_is_off, scene_tree_is_off(tree, sun));
    }
    // Without its switch, and without anybody to switch it, all is on again. What the code switched off stays off.
    yworld_remove(world, left, tree->area_switch);
    switches_steps_run(&stage, 1);
    expect_to_be_true(!scene_tree_is_off(tree, sun) && scene_tree_is_off(tree, lamp));
    yworld_despawn(world, hero);
    switches_steps_run(&stage, 1);
    expect_to_be_true(!scene_tree_is_off(tree, lamp) && scene_tree_is_off(tree, own));
    // One that is gone does no harm.
    yworld_despawn(world, lamp);
    character_spawn(&stage, at(5, 1, 0), &CHARACTER_CONTROLLER_COMP_DEFAULT);
    switches_steps_run(&stage, 2);
    stage_end(&stage);
    clean();
    return true;
}

// Only effects, by the camera, also without a character and before the physics runs.
static u8 an_editor_switches_effects(void) {
    STAGE stage = stage_begin(0);
    const SCENE_TREE* tree = stage.tree;
    TRANSFORM_COMP place = at(10, 0, 0);
    place.rotation = Quaternion_from_axis_angle((Vector3){{{0, 1, 0}}}, 0.5f * Y_PI, true);
    COLLIDER_COMP collider = COLLIDER_COMP_DEFAULT;
    collider.size = (Vector3){{{2, 2, 8}}};
    const ENTITY_HANDLE fog = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->transform, &place}, {tree->collider, &collider}, {tree->trigger_area, 0}, {tree->picture_effect, 0}}, 4);
    const ENTITY_HANDLE lamp = yworld_spawn(tree->world, 0, 0);
    yworld_add(tree->world, fog, tree->area_switch, &(AREA_SWITCH_COMP){.on_inside = fog, .off_inside = lamp});
    scene_tree_update(stage.tree);
    const struct {
        Vector3 eye;
        b8 is_off;
    } views[] = {{{{{0, 0, 0}}}, true}, {{{{13.5f, 0, 0}}}, false}, {{{{10, 0, 3.5f}}}, true}, {{{{6.5f, 0.5f, 0.5f}}}, false}};
    for (u32 i = 0; i < 4; ++i) {
        scene_switches_effects_update(stage.tree, views[i].eye);
        expect_should_be(views[i].is_off, scene_tree_is_off(tree, fog));
        expect_to_be_false(scene_tree_is_off(tree, lamp));
    }
    stage_end(&stage);
    clean();
    return true;
}

//END Switches

//START Snapshot Rollback

typedef struct PHYS_ROLLBACK_CTX {
    SCENE_PHYSICS* physics;
    SCENE_TREE* tree;
    ENTITY_HANDLE platform;
    ENTITY_HANDLE hero;
} PHYS_ROLLBACK_CTX;

static void phys_rollback_step(YWORLD* world, u64 tick, void* user_data) {
    (void)world;
    PHYS_ROLLBACK_CTX* ctx = user_data;
    TRANSFORM_COMP* plat = yworld_get(ctx->tree->world, ctx->platform, ctx->tree->transform);
    plat->position.x = ysim_sin((f32)tick * 0.1f) * 1.5f;
    yworld_add(ctx->tree->world, ctx->platform, ctx->tree->dirty, 0);

    CHARACTER_CONTROLLER_COMP* ch = yworld_get(ctx->tree->world, ctx->hero, ctx->tree->character_controller);
    ch->velocity.x = 2.0f * ysim_cos((f32)tick * 0.15f);
    ch->velocity.z = 1.0f;
    scene_physics_step(ctx->physics);
}

static u8 snapshot_rollback_bit_exact(void) {
    STAGE stage = stage_begin(0);
    const SCENE_TREE* tree = stage.tree;
    YWORLD* world = tree->world;

    floor_spawn(&stage);
    const ENTITY_HANDLE b0 = box_spawn(&stage, 0.0f, 3.0f, 0.0f);
    const ENTITY_HANDLE b1 = box_spawn(&stage, 0.2f, 4.5f, 0.1f);
    const ENTITY_HANDLE area = area_spawn(&stage, at(0.0f, 1.0f, 0.0f), 4.0f, true);
    (void)area;

    RIGID_BODY_COMP kin = RIGID_BODY_COMP_DEFAULT;
    kin.type = RIGID_BODY_KINEMATIC;
    const ENTITY_HANDLE platform = body_spawn(&stage, at(0.0f, 0.5f, 3.0f), &kin, &COLLIDER_COMP_DEFAULT);

    CHARACTER_CONTROLLER_COMP hero_desc = CHARACTER_CONTROLLER_COMP_DEFAULT;
    const ENTITY_HANDLE hero = character_spawn(&stage, at(3.0f, 1.0f, 0.0f), &hero_desc);

    PHYS_ROLLBACK_CTX rctx = {.physics = stage.physics, .tree = stage.tree, .platform = platform, .hero = hero};
    YWORLD_SNAPSHOT_HOOK hook = scene_physics_snapshot_hook(stage.physics);
    YWORLD_SNAPSHOT_RING* ring = yworld_snapshot_ring_create(world, &(YWORLD_SNAPSHOT_RING_CONFIG){.slot_count = 4U});
    expect_to_be_true(ring != 0);
    expect_to_be_true(yworld_snapshot_ring_add_hook(ring, &hook));

    // Warm up 20 ticks so all Jolt bodies/characters are initialized before snapshot.
    for (u64 t = 0; t < 20; ++t) phys_rollback_step(world, t, &rctx);
    expect_to_be_true(yworld_snapshot_ring_save(ring, 20ULL, 0));

    // Reference forward run (ticks 20..60).
    u64 ref_world_h[40];
    u64 ref_phys_h[40];
    for (u64 t = 20; t < 60; ++t) {
        phys_rollback_step(world, t, &rctx);
        YWORLD_HASH wh;
        expect_to_be_true(yworld_hash(world, ring, &wh));
        ref_world_h[t - 20] = wh.total;
        expect_to_be_true(scene_physics_snapshot_hash(stage.physics, &ref_phys_h[t - 20]));
    }
    const TRANSFORM_COMP ref_b0 = *(const TRANSFORM_COMP*)yworld_get_const(world, b0, tree->transform);
    const TRANSFORM_COMP ref_b1 = *(const TRANSFORM_COMP*)yworld_get_const(world, b1, tree->transform);
    const TRANSFORM_COMP ref_hero = *(const TRANSFORM_COMP*)yworld_get_const(world, hero, tree->transform);

    // Restore tick 20 TWICE and replay — every single tick must match bit-for-bit.
    for (u32 pass = 0; pass < 2U; ++pass) {
        expect_to_be_true(yworld_snapshot_ring_restore(ring, 20ULL));
        for (u64 t = 20; t < 60; ++t) {
            phys_rollback_step(world, t, &rctx);
            YWORLD_HASH wh;
            expect_to_be_true(yworld_hash(world, ring, &wh));
            u64 ph = 0ULL;
            expect_to_be_true(scene_physics_snapshot_hash(stage.physics, &ph));
            expect_should_be(ref_world_h[t - 20], wh.total);
            expect_should_be(ref_phys_h[t - 20], ph);
        }
        expect_should_be(0, memcmp(&ref_b0, yworld_get_const(world, b0, tree->transform), sizeof(ref_b0)));
        expect_should_be(0, memcmp(&ref_b1, yworld_get_const(world, b1, tree->transform), sizeof(ref_b1)));
        expect_should_be(0, memcmp(&ref_hero, yworld_get_const(world, hero, tree->transform), sizeof(ref_hero)));
    }

    // Run double-tick determinism checker across 20 ticks (with alternate_single_threaded).
    YWORLD_DET_CHECKER* checker = yworld_det_checker_create(world, &(YWORLD_DET_CHECK_CONFIG){
        .enabled = true,
        .alternate_single_threaded = true,
    });
    expect_to_be_true(checker != 0);
    expect_to_be_true(yworld_det_checker_add_hook(checker, &hook));
    for (u64 t = 60; t < 80; ++t) {
        YWORLD_DET_MISMATCH mm = {0};
        expect_to_be_true(yworld_det_checker_step(checker, t, phys_rollback_step, &rctx, &mm));
    }
    yworld_det_checker_destroy(checker);
    yworld_snapshot_ring_destroy(ring);
    stage_end(&stage);
    clean();
    return true;
}

//END Snapshot Rollback

#endif

void scene_physics_register_tests(void) {
    test_manager_register_test(files_and_undo, "Scene physics: components in files, with undo, and nothing else in files");
    test_manager_register_test(steps_without_bodies, "Scene physics: steps, also without a backend");
#ifndef YPHYSICS_NONE
    plugin_builtin_register("physics_jolt", physics_jolt_create);
    test_manager_register_test(a_box_lands, "Scene physics: a box falls, lands and sleeps");
    test_manager_register_test(drawn_smoothly, "Scene physics: smooth at any frame rate");
    test_manager_register_test(drawn_at_rest, "Scene physics: at rest, and with other sizes");
    test_manager_register_test(teleporting, "Scene physics: teleporting gives no speed");
    test_manager_register_test(changes_reach_live_bodies, "Scene physics: changes reach live bodies");
    test_manager_register_test(friction_changes, "Scene physics: friction can change");
    test_manager_register_test(scales, "Scene physics: colliders get larger with the entity");
    test_manager_register_test(bodies_below_parents, "Scene physics: bodies below turned, large and mirrored parents");
    test_manager_register_test(colliders_below_a_body, "Scene physics: several colliders are one body");
    test_manager_register_test(kinematic_bodies, "Scene physics: kinematic bodies push and carry");
    test_manager_register_test(bodies_below_bodies, "Scene physics: bodies and areas below other bodies");
    test_manager_register_test(areas, "Scene physics: areas tell what goes in and out");
    test_manager_register_test(events_in_steps_and_frames, "Scene physics: each event once, in steps and in frames");
    test_manager_register_test(contacts_are_told, "Scene physics: contacts, also while sleeping");
    test_manager_register_test(models_as_colliders, "Scene physics: models as hulls and meshes");
    test_manager_register_test(a_character_walks, "Scene physics: a character walks, jumps, floats and is put elsewhere");
    test_manager_register_test(a_character_crouches, "Scene physics: a character crouches, and is as large as its entity");
    test_manager_register_test(a_character_is_drawn_smoothly, "Scene physics: characters go equally far and are smooth at any frame rate");
    test_manager_register_test(a_character_rides, "Scene physics: characters ride on platforms, also as their children");
    test_manager_register_test(areas_and_children_of_characters, "Scene physics: areas notice characters, and what those carry");
    test_manager_register_test(areas_switch_entities, "Scene physics: areas switch entities on and off for characters");
    test_manager_register_test(an_editor_switches_effects, "Scene physics: an editor only switches effects, by its camera");
    test_manager_register_test(the_same_with_and_without_jobs, "Scene physics: the same with any number of threads");
    test_manager_register_test(snapshot_rollback_bit_exact, "Scene physics: CoW snapshot rollback & double-tick checker");
#endif
}
