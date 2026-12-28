// What a scene tree does with a RENDER_SCENE, with one that counts the calls (engine_mock.h).

#include "scene_sync_tests.h"
#include "engine_mock.h"
#include "expect.h"
#include "test_manager.h"

#include <core/ymemory.h>
#include <core/yname.h>
#include <resources/resource_types.h>
#include <io/filesystem.h>
#include <scene/scene_file.h>
#include <scene/scene_surroundings.h>
#include <scene/scene_tree.h>
#include <systems/job_system.h>
#include <stdio.h>
#include <string.h>

static ENTITY_HANDLE spawn_mesh(SCENE_TREE* tree, f32 x, ASSET_ID mesh) {
    TRANSFORM_COMP place = TRANSFORM_COMP_DEFAULT;
    place.position.x = x;
    return yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->transform, &place}, {tree->mesh_instance, &(MESH_INSTANCE_COMP){.mesh = mesh}}}, 2);
}

static const MOCK_INSTANCE* shown(const SCENE_TREE* tree, const MOCK_RENDER_SCENE* scene, ENTITY_HANDLE entity) {
    return mock_instance(scene, scene_tree_render_instance_get(tree, entity));
}

static u64 calls_of_update(SCENE_TREE* tree, MOCK_RENDER_SCENE* scene) {
    const u64 before = scene->calls;
    scene_tree_update(tree);
    return scene->calls - before;
}

static u8 meshes(void) {
    MOCK_RENDER_SCENE* scene = mock_render_scene_create(true);
    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = scene});
    YWORLD* world = tree->world;
    expect_to_be_true(scene->is_loaded);
    const ENTITY_HANDLE fox = spawn_mesh(tree, 1, MOCK_MODEL), box = spawn_mesh(tree, 2, SCENE_BOX_MESH), part = spawn_mesh(tree, 3, MOCK_MODEL_PART);
    yworld_add(world, fox, tree->name, &(NAME_COMP){yname_create("Foxy")});
    scene_tree_parent_set(tree, box, fox);
    expect_to_be_true(shown(tree, scene, fox) == 0);
    expect_should_be(3, calls_of_update(tree, scene));
    expect_to_be_true(strcmp(shown(tree, scene, fox)->resource, "fox") == 0);
    expect_to_be_true(strcmp(shown(tree, scene, fox)->name, "Foxy") == 0);
    expect_to_be_true(strcmp(shown(tree, scene, part)->resource, "fox") == 0);
    expect_to_be_true(strcmp(shown(tree, scene, box)->resource, RENDER_SCENE_BOX_RESOURCE_NAME) == 0);
    expect_float_to_be(3.0f, shown(tree, scene, box)->matrix.data[12]);
    expect_should_be(0, calls_of_update(tree, scene));

    // Only it and what is below it.
    TRANSFORM_COMP* place = yworld_get(world, fox, tree->transform);
    place->position.x = 10;
    yworld_add(world, fox, tree->dirty, 0);
    expect_should_be(2, calls_of_update(tree, scene));
    expect_float_to_be(12.0f, shown(tree, scene, box)->matrix.data[12]);
    expect_should_be(0, calls_of_update(tree, scene));

    // Another material, hidden, another mesh.
    yworld_add(world, fox, tree->mesh_instance, &(MESH_INSTANCE_COMP){.mesh = MOCK_MODEL, .material_override = MOCK_MATERIAL});
    scene_tree_update(tree);
    expect_to_be_true(strcmp(shown(tree, scene, fox)->material, "fur") == 0);
    yworld_add(world, fox, tree->mesh_instance, &(MESH_INSTANCE_COMP){.mesh = MOCK_MODEL, .is_hidden = true});
    scene_tree_update(tree);
    expect_to_be_true(shown(tree, scene, fox)->is_hidden && !shown(tree, scene, fox)->material[0]);
    yworld_add(world, fox, tree->mesh_instance, &(MESH_INSTANCE_COMP){.mesh = SCENE_BOX_MESH, .material_override = MOCK_MATERIAL, .is_hidden = true});
    scene_tree_update(tree);
    expect_to_be_true(strcmp(shown(tree, scene, fox)->resource, RENDER_SCENE_BOX_RESOURCE_NAME) == 0);
    expect_to_be_true(shown(tree, scene, fox)->is_hidden && strcmp(shown(tree, scene, fox)->material, "fur") == 0);

    // For one part of the model. Only when they change.
    MESH_MATERIALS_COMP materials = {.slots = {.count = 1, .items = {{yname_create("mat:Fur"), MOCK_MATERIAL}}}};
    yworld_add(world, fox, tree->mesh_materials, &materials);
    expect_should_be(2, calls_of_update(tree, scene));  // Its materials and its matrix.
    expect_to_be_true(strcmp(shown(tree, scene, fox)->slots, "mat:Fur=fur;") == 0);
    yworld_add(world, fox, tree->dirty, 0);
    expect_should_be(2, calls_of_update(tree, scene));
    // Shown for a while, without a change to the entity.
    scene_tree_material_preview(tree, fox, yname_create("mat:Eye"), MOCK_MATERIAL);
    expect_to_be_true(strcmp(shown(tree, scene, fox)->slots, "mat:Fur=fur;mat:Eye=fur;") == 0);
    scene_tree_material_preview(tree, fox, YNAME_NONE, MOCK_MATERIAL);
    expect_to_be_true(!shown(tree, scene, fox)->slots[0]);
    scene_tree_material_preview(tree, fox, YNAME_NONE, ASSET_ID_NONE);
    expect_to_be_true(strcmp(shown(tree, scene, fox)->slots, "mat:Fur=fur;") == 0 && strcmp(shown(tree, scene, fox)->material, "fur") == 0);
    yworld_remove(world, fox, tree->mesh_materials);
    scene_tree_update(tree);
    expect_to_be_true(!shown(tree, scene, fox)->slots[0]);
    expect_should_be(3, scene->instance_count);

    // A copy of a component has an instance of its own.
    const MESH_INSTANCE_COMP* original = yworld_get(world, box, tree->mesh_instance);
    const ENTITY_HANDLE copy = yworld_spawn(world, (COMPONENT_VALUE[]){{tree->transform, 0}, {tree->mesh_instance, original}}, 2);
    scene_tree_update(tree);
    expect_should_be(4, scene->instance_count);
    yworld_despawn(world, copy);
    expect_should_be(3, scene->instance_count);

    // Removed in every way.
    yworld_remove(world, part, tree->mesh_instance);
    scene_tree_update(tree);
    expect_should_be(2, scene->instance_count);
    yworld_remove(world, box, tree->transform);
    scene_tree_update(tree);
    expect_should_be(1, scene->instance_count);
    yworld_add(world, box, tree->transform, 0);
    scene_tree_update(tree);
    expect_should_be(2, scene->instance_count);
    yworld_despawn(world, fox);  // The box goes too.
    expect_should_be(0, scene->instance_count);

    spawn_mesh(tree, 0, MOCK_MODEL);
    scene_tree_update(tree);
    expect_should_be(1, scene->instance_count);
    scene_tree_destroy(tree);
    expect_should_be(0, scene->instance_count);
    expect_should_be(0, scene->errors);
    mock_render_scene_destroy(scene);
    return true;
}

static u8 meshes_that_fail(void) {
    MOCK_RENDER_SCENE* scene = mock_render_scene_create(true);
    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = scene});
    const ENTITY_HANDLE none = spawn_mesh(tree, 0, ASSET_ID_NONE), missing = spawn_mesh(tree, 0, (ASSET_ID){99, 99}), wrong = spawn_mesh(tree, 0, MOCK_MATERIAL);
    expect_should_be(0, calls_of_update(tree, scene));
    // Not tried again when it moves, only with another mesh.
    yworld_add(tree->world, missing, tree->dirty, 0);
    expect_should_be(0, calls_of_update(tree, scene));
    const ENTITY_HANDLE all[] = {none, missing, wrong};
    scene->refuses = true;
    for (u32 i = 0; i < 3; ++i) yworld_add(tree->world, all[i], tree->mesh_instance, &(MESH_INSTANCE_COMP){.mesh = MOCK_MODEL});
    expect_should_be(3, calls_of_update(tree, scene));
    scene->refuses = false;
    for (u32 i = 0; i < 3; ++i) yworld_add(tree->world, all[i], tree->mesh_instance, &(MESH_INSTANCE_COMP){.mesh = SCENE_BOX_MESH});
    scene_tree_update(tree);
    expect_should_be(3, scene->instance_count);
    // A material that is missing: the model's own.
    yworld_add(tree->world, none, tree->mesh_instance, &(MESH_INSTANCE_COMP){.mesh = SCENE_BOX_MESH, .material_override = {99, 99}});
    scene_tree_update(tree);
    expect_to_be_true(!shown(tree, scene, none)->material[0]);
    scene_tree_destroy(tree);
    expect_should_be(0, scene->instance_count);
    expect_should_be(0, scene->errors);
    mock_render_scene_destroy(scene);
    return true;
}

static u8 lights(void) {
    MOCK_RENDER_SCENE* scene = mock_render_scene_create(true);
    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = scene});
    YWORLD* world = tree->world;
    TRANSFORM_COMP place = TRANSFORM_COMP_DEFAULT;
    place.position.x = 4;
    const ENTITY_HANDLE holder = yworld_spawn(world, &(COMPONENT_VALUE){tree->transform, &place}, 1);
    const ENTITY_HANDLE lamp = yworld_spawn(world, (COMPONENT_VALUE[]){{tree->transform, &place}, {tree->point_light, 0}}, 2);
    scene_tree_parent_set(tree, lamp, holder);
    expect_should_be(1, calls_of_update(tree, scene));
    expect_float_to_be(8.0f, scene->lights[0].desc.position.x);
    expect_float_to_be(1.0f, scene->lights[0].desc.constant_f);
    POINT_LIGHT_COMP* light = yworld_get(world, lamp, tree->point_light);
    light->range = 12;
    yworld_add(world, lamp, tree->dirty, 0);
    expect_should_be(1, calls_of_update(tree, scene));
    expect_float_to_be(12.0f, scene->lights[0].desc.range);
    expect_should_be(0, calls_of_update(tree, scene));

    // Without rotation the sun shines along -Z.
    const ENTITY_HANDLE sun = yworld_spawn(world, (COMPONENT_VALUE[]){{tree->transform, 0}, {tree->directional_light, 0}}, 2);
    expect_should_be(1, calls_of_update(tree, scene));
    expect_float_to_be(-1.0f, scene->sun_direction.z);
    const ENTITY_HANDLE second = yworld_spawn(world, (COMPONENT_VALUE[]){{tree->transform, 0}, {tree->directional_light, &(DIRECTIONAL_LIGHT_COMP){{{{0.5f, 0, 0, 1}}}}}}, 2);
    expect_should_be(0, calls_of_update(tree, scene));
    // Turned around, and scaled, which doesn't matter.
    place.rotation = (Quaternion){{{0, 1, 0, 0}}};
    place.scale = (Vector3){{{5, 5, 5}}};
    yworld_add(world, sun, tree->transform, &place);
    scene_tree_update(tree);
    expect_float_to_be(1.0f, scene->sun_direction.z);
    // The next one takes over.
    yworld_remove(world, sun, tree->directional_light);
    scene_tree_update(tree);
    expect_to_be_true(scene->has_sun);
    expect_float_to_be(0.5f, scene->sun_color.r);
    expect_float_to_be(-1.0f, scene->sun_direction.z);
    yworld_despawn(world, second);
    scene_tree_update(tree);
    expect_to_be_false(scene->has_sun);

    yworld_remove(world, lamp, tree->point_light);
    scene_tree_update(tree);
    expect_should_be(0, scene->light_count);
    yworld_add(world, lamp, tree->point_light, 0);
    yworld_add(world, sun, tree->directional_light, 0);
    scene_tree_update(tree);
    expect_should_be(1, scene->light_count);
    yworld_despawn(world, holder);
    expect_should_be(0, scene->light_count);
    yworld_add(world, sun, tree->point_light, 0);
    scene_tree_update(tree);
    scene_tree_destroy(tree);
    expect_should_be(0, scene->light_count);
    expect_to_be_false(scene->has_sun);
    expect_should_be(0, scene->errors);
    mock_render_scene_destroy(scene);
    return true;
}

static u8 sky(void) {
    MOCK_RENDER_SCENE* scene = mock_render_scene_create(true);
    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = scene});
    YWORLD* world = tree->world;
    // It needs no Transform.
    const ENTITY_HANDLE day = yworld_spawn(world, &(COMPONENT_VALUE){tree->sky, &(SKY_COMP){MOCK_SKY, 1}}, 1);
    const ENTITY_HANDLE night = yworld_spawn(world, (COMPONENT_VALUE[]){{tree->transform, 0}, {tree->sky, &(SKY_COMP){MOCK_SKY_2, 1}}}, 2);
    expect_should_be(1, calls_of_update(tree, scene));
    expect_to_be_true(strcmp(scene->sky, "clouds") == 0);
    expect_should_be(0, calls_of_update(tree, scene));
    // The next one takes over.
    yworld_despawn(world, day);
    scene_tree_update(tree);
    expect_to_be_true(strcmp(scene->sky, "night") == 0);
    // Another one, none, one that is missing, one of the wrong type, and one that can't be loaded. Each is tried once.
    yworld_property_set(world, night, tree->sky, yname_hash("sky"), &MOCK_SKY);
    scene_tree_update(tree);
    expect_to_be_true(strcmp(scene->sky, "clouds") == 0);
    const ASSET_ID wrong[] = {ASSET_ID_NONE, {99, 99}, MOCK_MATERIAL};
    for (u32 i = 0; i < 3; ++i) {
        yworld_property_set(world, night, tree->sky, yname_hash("sky"), &wrong[i]);
        scene_tree_update(tree);
        expect_to_be_true(!scene->sky[0]);
        expect_should_be(0, calls_of_update(tree, scene));
    }
    scene->refuses = true;
    yworld_property_set(world, night, tree->sky, yname_hash("sky"), &MOCK_SKY);
    expect_should_be(1, calls_of_update(tree, scene));
    expect_should_be(0, calls_of_update(tree, scene));
    scene->refuses = false;
    yworld_property_set(world, night, tree->sky, yname_hash("sky"), &MOCK_SKY_2);
    scene_tree_update(tree);

    // Another tree shows its own. That one stays when this one goes.
    SCENE_TREE* other = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = scene});
    yworld_spawn(other->world, &(COMPONENT_VALUE){other->sky, &(SKY_COMP){MOCK_SKY, 1}}, 1);
    scene_tree_update(other);
    scene_tree_destroy(tree);
    expect_to_be_true(strcmp(scene->sky, "clouds") == 0);
    scene_tree_destroy(other);
    expect_to_be_true(!scene->sky[0]);
    mock_render_scene_destroy(scene);
    return true;
}

static u8 sky_brightness(void) {
    MOCK_RENDER_SCENE* scene = mock_render_scene_create(true);
    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = scene});
    const ENTITY_HANDLE night = yworld_spawn(tree->world, &(COMPONENT_VALUE){tree->sky, &(SKY_COMP){MOCK_SKY, 0.25f}}, 1);
    scene_tree_update(tree);
    expect_float_to_be(0.25f, scene->sky_brightness);
    expect_should_be(0, calls_of_update(tree, scene));
    // Without loading the sky again.
    const u32 generation = scene->sky_generation;
    ((SKY_COMP*)yworld_get(tree->world, night, tree->sky))->brightness = 0.5f;
    expect_should_be(1, calls_of_update(tree, scene));
    expect_float_to_be(0.5f, scene->sky_brightness);
    expect_should_be(generation, scene->sky_generation);
    // One with another brightness takes its place, but not its pictures.
    yworld_spawn(tree->world, &(COMPONENT_VALUE){tree->sky, &(SKY_COMP){MOCK_SKY, 1.0f}}, 1);
    scene_tree_off_set(tree, night, true);
    scene_tree_update(tree);
    expect_float_to_be(1.0f, scene->sky_brightness);
    expect_should_be(generation, scene->sky_generation);
    scene_tree_destroy(tree);
    expect_should_be(0, scene->errors);
    mock_render_scene_destroy(scene);
    return true;
}

static ENTITY_HANDLE spawn_text(SCENE_TREE* tree, const char* words) {
    TEXT_COMP text = TEXT_COMP_DEFAULT;
    snprintf(text.text, sizeof(text.text), "%s", words);
    return yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->transform, 0}, {tree->text, &text}}, 2);
}

static u8 texts(void) {
    MOCK_RENDER_SCENE* scene = mock_render_scene_create(true);
    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = scene});
    YWORLD* world = tree->world;
    const ENTITY_HANDLE sign = spawn_text(tree, "Hi"), empty = spawn_text(tree, "");
    expect_should_be(1, calls_of_update(tree, scene));
    expect_should_be(1, scene->instance_count);
    expect_to_be_true(shown(tree, scene, sign) && !shown(tree, scene, empty));
    expect_to_be_true(strncmp(shown(tree, scene, sign)->resource, TEXT_MODEL_NAME, sizeof(TEXT_MODEL_NAME) - 1) == 0);
    const RENDER_INSTANCE_HANDLE first = scene_tree_render_instance_get(tree, sign);
    expect_should_be(sign.index, scene_tree_entity_from_instance(tree, first).index);
    expect_should_be(0, calls_of_update(tree, scene));

    // Only its place, and then its words.
    ((TRANSFORM_COMP*)yworld_get(world, sign, tree->transform))->position.x = 7;
    yworld_add(world, sign, tree->dirty, 0);
    expect_should_be(1, calls_of_update(tree, scene));
    expect_float_to_be(7.0f, shown(tree, scene, sign)->matrix.data[12]);
    expect_should_be(first.generation, scene_tree_render_instance_get(tree, sign).generation);
    char words[TEXT_MODEL_TEXT_MAX] = "Bye";
    yworld_property_set(world, sign, tree->text, yname_hash("text"), words);
    expect_should_be(2, calls_of_update(tree, scene));
    expect_should_be(1, scene->instance_count);
    yworld_property_set(world, empty, tree->text, yname_hash("text"), words);
    scene_tree_update(tree);
    expect_should_be(2, scene->instance_count);

    // Removed in every way.
    yworld_property_set(world, sign, tree->text, yname_hash("size"), &(f32){0});
    scene_tree_update(tree);
    expect_should_be(1, scene->instance_count);
    yworld_remove(world, empty, tree->text);
    scene_tree_update(tree);
    expect_should_be(0, scene->instance_count);
    yworld_property_set(world, sign, tree->text, yname_hash("size"), &(f32){1});
    scene_tree_update(tree);
    expect_should_be(1, scene->instance_count);
    yworld_despawn(world, sign);
    expect_should_be(0, scene->instance_count);
    expect_should_be(0, scene->errors);
    scene_tree_destroy(tree);
    mock_render_scene_destroy(scene);
    return true;
}

static u8 off_and_on(void) {
    MOCK_RENDER_SCENE* scene = mock_render_scene_create(true);
    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = scene});
    YWORLD* world = tree->world;
    // A room with everything that can be seen in it, and a second sun and sky outside.
    const ENTITY_HANDLE room = yworld_spawn(world, &(COMPONENT_VALUE){tree->transform, 0}, 1);
    const ENTITY_HANDLE shelf = yworld_spawn(world, &(COMPONENT_VALUE){tree->transform, 0}, 1);
    scene_tree_parent_set(tree, shelf, room);
    const ENTITY_HANDLE fox = spawn_mesh(tree, 0, MOCK_MODEL), sign = spawn_text(tree, "Fox");
    const ENTITY_HANDLE lamp = yworld_spawn(world, (COMPONENT_VALUE[]){{tree->transform, 0}, {tree->point_light, 0}}, 2);
    const ENTITY_HANDLE moon = yworld_spawn(world, (COMPONENT_VALUE[]){{tree->transform, 0}, {tree->directional_light, &(DIRECTIONAL_LIGHT_COMP){.color = {{{0.25f, 0, 0, 1}}}}}}, 2);
    const ENTITY_HANDLE night = yworld_spawn(world, &(COMPONENT_VALUE){tree->sky, &(SKY_COMP){MOCK_SKY_2, 1}}, 1);
    const ENTITY_HANDLE gray = yworld_spawn(world, &(COMPONENT_VALUE){tree->picture_effect, &(PICTURE_EFFECT_COMP){MOCK_MATERIAL, 0, true}}, 1);
    const ENTITY_HANDLE all[] = {fox, sign, lamp, moon, night, gray};
    for (u32 i = 0; i < 6; ++i) scene_tree_parent_set(tree, all[i], shelf);
    const ENTITY_HANDLE day = yworld_spawn(world, (COMPONENT_VALUE[]){{tree->transform, 0}, {tree->directional_light, &(DIRECTIONAL_LIGHT_COMP){.color = {{{0.75f, 0, 0, 1}}}}}, {tree->sky, &(SKY_COMP){MOCK_SKY, 1}}}, 3);
    scene_tree_off_set(tree, day, true);
    scene_tree_update(tree);
    expect_float_to_be(0.25f, scene->sun_color.r);

    for (u32 round = 0; round < 2; ++round) {
        scene_tree_off_set(tree, room, true);
        scene_tree_off_set(tree, day, false);
        expect_to_be_true(scene_tree_is_off(tree, room) && scene_tree_is_off(tree, fox));
        scene_tree_update(tree);
        expect_should_be(2, scene->instance_count);
        expect_to_be_true(shown(tree, scene, fox)->is_hidden && shown(tree, scene, sign)->is_hidden);
        expect_should_be(0, scene->light_count);
        expect_float_to_be(0.75f, scene->sun_color.r);
        expect_to_be_true(strcmp(scene->sky, "clouds") == 0 && !scene->effects[0]);
        expect_should_be(0, calls_of_update(tree, scene));
        scene_tree_off_set(tree, room, true);
        expect_should_be(0, calls_of_update(tree, scene));

        scene_tree_off_set(tree, room, false);
        scene_tree_off_set(tree, day, true);
        scene_tree_update(tree);
        expect_float_to_be(0.25f, scene->sun_color.r);
        expect_to_be_true(strcmp(scene->sky, "night") == 0);
        expect_to_be_true(!shown(tree, scene, fox)->is_hidden && !shown(tree, scene, sign)->is_hidden);
        expect_should_be(1, scene->light_count);
        expect_to_be_true(strcmp(scene->effects, "fur;") == 0);
    }

    // What comes while it is off is off too, and what is hidden stays hidden.
    scene_tree_off_set(tree, room, true);
    const ENTITY_HANDLE late = spawn_mesh(tree, 0, MOCK_MODEL);
    scene_tree_parent_set(tree, late, shelf);
    yworld_property_set(world, fox, tree->mesh_instance, yname_hash("is_hidden"), &(b8){true});
    scene_tree_update(tree);
    expect_to_be_true(shown(tree, scene, late)->is_hidden);
    scene_tree_off_set(tree, room, false);
    scene_tree_update(tree);
    expect_to_be_true(!shown(tree, scene, late)->is_hidden && shown(tree, scene, fox)->is_hidden);
    // One that is moved out of it is on again.
    scene_tree_off_set(tree, room, true);
    scene_tree_update(tree);
    scene_tree_parent_set(tree, late, ENTITY_HANDLE_INVALID);
    scene_tree_update(tree);
    expect_to_be_true(!shown(tree, scene, late)->is_hidden);
    expect_should_be(0, scene->errors);
    scene_tree_destroy(tree);
    mock_render_scene_destroy(scene);
    return true;
}

static u8 picture_effects(void) {
    MOCK_RENDER_SCENE* scene = mock_render_scene_create(true);
    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = scene});
    YWORLD* world = tree->world;
    // They need no Transform, and come in the order that they ask for, or else as they were made.
    const ENTITY_HANDLE last = yworld_spawn(world, &(COMPONENT_VALUE){tree->picture_effect, &(PICTURE_EFFECT_COMP){MOCK_MATERIAL, 5, true}}, 1);
    const ENTITY_HANDLE first = yworld_spawn(world, &(COMPONENT_VALUE){tree->picture_effect, &(PICTURE_EFFECT_COMP){MOCK_MATERIAL_2, -1, true}}, 1);
    expect_should_be(1, calls_of_update(tree, scene));
    expect_to_be_true(strcmp(scene->effects, "gray;fur;") == 0);
    expect_should_be(0, calls_of_update(tree, scene));
    yworld_property_set(world, first, tree->picture_effect, yname_hash("order"), &(i32){5});
    scene_tree_update(tree);
    expect_to_be_true(strcmp(scene->effects, "fur;gray;") == 0);
    // Switched off, without a material, and with one that isn't there.
    yworld_property_set(world, last, tree->picture_effect, yname_hash("is_active"), &(b8){false});
    scene_tree_update(tree);
    expect_to_be_true(strcmp(scene->effects, "gray;") == 0);
    yworld_property_set(world, last, tree->picture_effect, yname_hash("is_active"), &(b8){true});
    yworld_property_set(world, first, tree->picture_effect, yname_hash("material"), &(ASSET_ID){99, 99});
    scene_tree_update(tree);
    expect_to_be_true(strcmp(scene->effects, "fur;") == 0);
    expect_should_be(0, calls_of_update(tree, scene));
    yworld_despawn(world, first);
    yworld_despawn(world, last);
    expect_should_be(1, calls_of_update(tree, scene));
    expect_to_be_true(!scene->effects[0]);

    // More than there is room for: the first ones stay, also if they were made last.
    for (i32 i = 0; i < 2 * PICTURE_EFFECTS_MAX; ++i) {
        yworld_spawn(world, &(COMPONENT_VALUE){tree->picture_effect, &(PICTURE_EFFECT_COMP){i < PICTURE_EFFECTS_MAX ? MOCK_MATERIAL : MOCK_MATERIAL_2, -i, true}}, 1);
    }
    scene_tree_update(tree);
    expect_to_be_true(strcmp(scene->effects, "gray;gray;gray;gray;gray;gray;gray;gray;") == 0);
    expect_should_be(0, calls_of_update(tree, scene));

    // Another tree shows its own. Those stay when this one goes.
    SCENE_TREE* other = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = scene});
    yworld_spawn(other->world, &(COMPONENT_VALUE){other->picture_effect, &(PICTURE_EFFECT_COMP){MOCK_MATERIAL, 0, true}}, 1);
    scene_tree_update(other);
    scene_tree_destroy(tree);
    expect_to_be_true(strcmp(scene->effects, "fur;") == 0);
    scene_tree_destroy(other);
    expect_to_be_true(!scene->effects[0]);
    expect_should_be(0, scene->errors);
    mock_render_scene_destroy(scene);
    return true;
}

static u8 headless(void) {
    MOCK_RENDER_SCENE* scene = mock_render_scene_create(false);
    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = scene});
    const ENTITY_HANDLE parent = spawn_mesh(tree, 1, MOCK_MODEL), child = spawn_mesh(tree, 2, MOCK_MODEL);
    scene_tree_parent_set(tree, child, parent);
    yworld_add(tree->world, parent, tree->point_light, 0);
    yworld_add(tree->world, parent, tree->directional_light, 0);
    yworld_add(tree->world, parent, tree->sky, &(SKY_COMP){MOCK_SKY, 1});
    scene_tree_update(tree);
    expect_float_to_be(3.0f, ((WORLD_TRANSFORM_COMP*)yworld_get(tree->world, child, tree->world_transform))->matrix.data[12]);
    expect_to_be_false(render_instance_handle_is_valid(scene_tree_render_instance_get(tree, child)));
    yworld_remove(tree->world, child, tree->mesh_instance);
    yworld_despawn(tree->world, parent);
    scene_tree_update(tree);
    scene_tree_destroy(tree);
    expect_should_be(0, scene->calls);
    expect_to_be_false(scene->is_loaded);
    mock_render_scene_destroy(scene);
    return true;
}

// Two trees in the same RENDER_SCENE: a level, and a preview in it.
static u8 two_trees(void) {
    MOCK_RENDER_SCENE* scene = mock_render_scene_create(true);
    SCENE_TREE* trees[2];
    for (u32 i = 0; i < 2; ++i) {
        trees[i] = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = scene});
        for (u32 k = 0; k < 10; ++k) spawn_mesh(trees[i], (f32)k, MOCK_MODEL);
        scene_tree_update(trees[i]);
    }
    expect_should_be(20, scene->instance_count);
    scene_tree_destroy(trees[0]);
    expect_should_be(10, scene->instance_count);
    scene_tree_destroy(trees[1]);
    expect_should_be(0, scene->instance_count);
    expect_should_be(0, scene->errors);
    mock_render_scene_destroy(scene);
    return true;
}

static u8 parallel_sync_parity(void) {
    enum { GROUPS = 100 };
    u64 calls[2] = {0, 0};
    f32 sums[2] = {0.0f, 0.0f};
    for (u32 mode = 0; mode < 2; ++mode) {
        JOB_SYSTEM_CONFIG cfg = {.frame_worker_count = mode ? 4 : 0, .io_worker_count = 1, .single_threaded = mode == 0};
        u64 mem_req = 0;
        expect_to_be_true(job_system_init(&mem_req, 0, &cfg));
        void* job_state = yallocate_aligned(mem_req, 64, MEMORY_TAG_ENGINE);
        expect_to_be_true(job_state != 0 && job_system_init(&mem_req, job_state, &cfg));

        MOCK_RENDER_SCENE* scene = mock_render_scene_create(true);
        SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = scene});
        ENTITY_HANDLE nodes[GROUPS * 5];
        for (u32 g = 0; g < GROUPS; ++g) {
            for (u32 k = 0; k < 5; ++k) {
                nodes[g * 5 + k] = spawn_mesh(tree, (f32)(k + 1), SCENE_BOX_MESH);
                if (k) scene_tree_parent_set(tree, nodes[g * 5 + k], nodes[g * 5 + (k == 1 || k == 2 ? 0 : 1)]);
            }
        }
        scene_tree_update(tree);
        // Move only roots; descendants must still be staged dirty for serialized RENDER_SCENE sync.
        const u64 before = scene->calls;
        for (u32 g = 0; g < GROUPS; ++g) {
            TRANSFORM_COMP* tr = yworld_get(tree->world, nodes[g * 5], tree->transform);
            tr->position.x += 3.0f;
            yworld_add(tree->world, nodes[g * 5], tree->dirty, 0);
        }
        scene_tree_update(tree);
        calls[mode] = scene->calls - before;
        f32 sum = 0.0f;
        for (u32 i = 0; i < GROUPS * 5; ++i) {
            const MOCK_INSTANCE* inst = shown(tree, scene, nodes[i]);
            expect_to_be_true(inst != 0);
            sum += inst->matrix.data[12];
        }
        sums[mode] = sum;
        expect_should_be(0, calls_of_update(tree, scene));
        scene_tree_destroy(tree);
        expect_should_be(0, scene->instance_count);
        expect_should_be(0, scene->errors);
        mock_render_scene_destroy(scene);
        job_system_shutdown(job_state);
        yfree(job_state);
    }
    expect_should_be(GROUPS * 5, calls[0]);
    expect_should_be(calls[0], calls[1]);
    expect_float_to_be(sums[0], sums[1]);
    return true;
}

// Files know assets by their ID. The path is where they were, and enough if somebody wrote only that.
static u8 assets_in_files(void) {
    static const char* text = "!version = 1\n[ext_resource]\n1 = { id = \"00000000-0000-0001-0000-000000000001\", path = \"res://old/place.glb\" }\n2 = { path = \"res://models/fox.glb\" }\n"
        "[entity id=\"1\"]\nMeshInstance = { mesh = @ext(1) }\n[entity id=\"2\" parent=\"1\"]\nMeshInstance = { mesh = @ext(2) }\n";
    SCENE_TREE* tree = scene_tree_create(0);
    const ENTITY_HANDLE root = scene_file_read(tree, text, strlen(text), "test", ENTITY_HANDLE_INVALID);
    const MESH_INSTANCE_COMP* mesh = yworld_get(tree->world, scene_tree_next(tree, root, root), tree->mesh_instance);
    expect_to_be_true(asset_id_equal(mesh->mesh, MOCK_MODEL));
    char* written = scene_file_write(tree, root, 0);
    expect_to_be_true(strstr(written, "\n1 = { id = \"00000000-0000-0001-0000-000000000001\", path = \"res://models/fox.glb\" }\n") && !strstr(written, "\n2 = {") && !strstr(written, "@ext(2)"));
    yfree(written);
    scene_tree_destroy(tree);
    return true;
}

static u8 surroundings(void) {
    static const char text[] =
        "!version = 1\nid = \"00000000-0000-0001-0000-000000000006\"\n\n[ext_resource]\n1 = { id = \"00000000-0000-0001-0000-000000000004\", path = \"res://skies/clouds.y_sky\" }\n\n"
        "[entity id=\"1\" name=\"day\"]\nSky = { sky = @ext(1) }\n\n[entity id=\"2\" name=\"sun\" parent=\"1\"]\nDirectionalLight = { color = [0.5, 0.0, 0.0, 1.0] }\nTransform = {}\n";
    snprintf(mock_scene_path, sizeof(mock_scene_path), ".zig-cache/scene-%016llx.y_scene", (unsigned long long)asset_id_generate().lo);
    expect_to_be_true(filesystem_write_file(mock_scene_path, text, sizeof(text) - 1));
    MOCK_RENDER_SCENE* scene = mock_render_scene_create(true);
    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = scene});
    YWORLD* world = tree->world;
    SCENE_SURROUNDINGS around = {0};
    const ENTITY_HANDLE root = yworld_spawn(world, &(COMPONENT_VALUE){tree->transform, 0}, 1), inner = yworld_spawn(world, &(COMPONENT_VALUE){tree->transform, 0}, 1);
    scene_tree_parent_set(tree, inner, root);
    YWORLD_STATS before, after;
    yworld_stats(world, &before);
    // Only the first entity's count, as those further down are from scenes in this one.
    yworld_add(world, inner, tree->surroundings, &(SURROUNDINGS_COMP){MOCK_SCENE});
    scene_tree_update(tree);
    scene_surroundings_update(&around, tree, root, scene);
    expect_to_be_true(!around.tree && !scene->has_sun && !scene->sky[0]);
    yworld_add(world, root, tree->surroundings, &(SURROUNDINGS_COMP){MOCK_SCENE});
    scene_surroundings_update(&around, tree, root, scene);
    expect_to_be_true(around.tree && scene->has_sun && strcmp(scene->sky, "clouds") == 0);
    expect_float_to_be(0.5f, scene->sun_color.r);
    yworld_stats(world, &after);
    expect_to_be_true(before.entity_count == after.entity_count);
    const u64 calls = scene->calls;
    scene_surroundings_update(&around, tree, root, scene);
    expect_to_be_true(scene->calls == calls);

    // The scene gets a sun of its own, and loses it again.
    const ENTITY_HANDLE sun = yworld_spawn(world, (COMPONENT_VALUE[]){{tree->transform, 0}, {tree->directional_light, 0}}, 2);
    scene_tree_update(tree);
    scene_surroundings_update(&around, tree, root, scene);
    expect_float_to_be(1.0f, scene->sun_color.r);
    expect_to_be_true(scene->has_sun && strcmp(scene->sky, "clouds") == 0);
    yworld_despawn(world, sun);
    scene_tree_update(tree);
    expect_to_be_false(scene->has_sun);
    scene_surroundings_update(&around, tree, root, scene);
    expect_float_to_be(0.5f, scene->sun_color.r);
    // The same with a sky.
    const ENTITY_HANDLE night = yworld_spawn(world, &(COMPONENT_VALUE){tree->sky, &(SKY_COMP){MOCK_SKY_2, 1}}, 1);
    scene_tree_update(tree);
    scene_surroundings_update(&around, tree, root, scene);
    expect_to_be_true(scene->has_sun && strcmp(scene->sky, "night") == 0);
    yworld_despawn(world, night);
    scene_tree_update(tree);
    scene_surroundings_update(&around, tree, root, scene);
    expect_to_be_true(scene->has_sun && strcmp(scene->sky, "clouds") == 0);

    // What isn't there, or isn't a scene, is tried once.
    const ASSET_ID wrong[] = {{99, 99}, MOCK_MODEL};
    for (u32 i = 0; i < 2; ++i) {
        yworld_add(world, root, tree->surroundings, &(SURROUNDINGS_COMP){wrong[i]});
        scene_surroundings_update(&around, tree, root, scene);
        expect_to_be_true(!around.tree && asset_id_equal(around.shown, wrong[i]) && !scene->has_sun && !scene->sky[0]);
    }
    yworld_add(world, root, tree->surroundings, &(SURROUNDINGS_COMP){MOCK_SCENE});
    scene_surroundings_update(&around, tree, root, 0);
    expect_to_be_true(!around.tree);
    scene_surroundings_update(&around, tree, root, scene);
    expect_to_be_true(around.tree != 0);
    scene_surroundings_destroy(&around);
    scene_surroundings_destroy(&around);
    expect_to_be_true(!scene->has_sun && !scene->sky[0]);
    scene_tree_destroy(tree);
    mock_render_scene_destroy(scene);
    filesystem_remove(mock_scene_path);
    return true;
}

void scene_sync_register_tests(void) {
    test_manager_register_test(assets_in_files, "Scene files: assets that were moved, or have only a path");
    test_manager_register_test(meshes, "Scene sync: meshes, and no calls for what didn't change");
    test_manager_register_test(meshes_that_fail, "Scene sync: meshes that can't be shown");
    test_manager_register_test(lights, "Scene sync: lights");
    test_manager_register_test(sky, "Scene sync: the sky");
    test_manager_register_test(sky_brightness, "Scene sync: how bright the sky is");
    test_manager_register_test(texts, "Scene sync: texts");
    test_manager_register_test(off_and_on, "Scene sync: a room that is switched off and on");
    test_manager_register_test(picture_effects, "Scene sync: effects over the whole picture");
    test_manager_register_test(surroundings, "Scene surroundings: light and sky of another scene, only around the first entity, and only until there are own ones");
    test_manager_register_test(headless, "Scene sync: without a GPU nothing is called");
    test_manager_register_test(two_trees, "Scene sync: two trees in one RENDER_SCENE");
    test_manager_register_test(parallel_sync_parity, "Scene sync: parallel scene_tree_update matches single-threaded");
}
