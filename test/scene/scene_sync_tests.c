// What a scene tree does with a RENDER_SCENE, with one that counts the calls (engine_mock.h).

#include "scene_sync_tests.h"
#include "engine_mock.h"
#include "expect.h"
#include "test_manager.h"

#include <core/yname.h>
#include <scene/scene_tree.h>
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

static u8 headless(void) {
    MOCK_RENDER_SCENE* scene = mock_render_scene_create(false);
    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = scene});
    const ENTITY_HANDLE parent = spawn_mesh(tree, 1, MOCK_MODEL), child = spawn_mesh(tree, 2, MOCK_MODEL);
    scene_tree_parent_set(tree, child, parent);
    yworld_add(tree->world, parent, tree->point_light, 0);
    yworld_add(tree->world, parent, tree->directional_light, 0);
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

void scene_sync_register_tests(void) {
    test_manager_register_test(meshes, "Scene sync: meshes, and no calls for what didn't change");
    test_manager_register_test(meshes_that_fail, "Scene sync: meshes that can't be shown");
    test_manager_register_test(lights, "Scene sync: lights");
    test_manager_register_test(headless, "Scene sync: without a GPU nothing is called");
    test_manager_register_test(two_trees, "Scene sync: two trees in one RENDER_SCENE");
}
