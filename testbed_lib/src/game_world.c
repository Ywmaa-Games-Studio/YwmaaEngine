#include "game_world.h"

#include "game_pictures.h"
#include "game_state.h"

#include <assets/asset_registry.h>
#include <core/engine.h>
#include <core/logger.h>
#include <core/ystring.h>
#include <data_structures/darray.h>
#include <math/transform.h>
#include <math/ymath.h>
#include <resources/resource_types.h>
#include <systems/job_system.h>
#include <systems/resource_system.h>

// ---- Adding entities ----

// The asset in a folder with that name and one of these extensions.
static ASSET_ID asset_find(const char* folder, const char* name, const char* const* extensions, u32 extension_count) {
    for (u32 i = 0; i < extension_count; ++i) {
        char path[256];
        ASSET_INFO info;
        string_format(path, "res://%s/%s%s", folder, name, extensions[i]);
        if (asset_registry_find(resource_system_registry(), path, "", &info)) return info.id;
    }
    PRINT_ERROR("There is no '%s' in %s.", name, folder);
    return ASSET_ID_NONE;
}

static ASSET_ID model_find(const char* name) {
    static const char* const extensions[] = {".obj", ".glb", ".gltf"};
    return asset_find("models", name, extensions, 3);
}

static ENTITY_HANDLE mesh_spawn(SCENE_TREE* tree, const char* name, ASSET_ID mesh, TRANSFORM_COMP place) {
    return yworld_spawn(tree->world, (COMPONENT_VALUE[]){
        {tree->name, &(NAME_COMP){yname_create(name)}},
        {tree->transform, &place},
        {tree->world_transform, 0},
        {tree->mesh_instance, &(MESH_INSTANCE_COMP){.mesh = mesh}}}, 4);
}

static ENTITY_HANDLE point_light_spawn(SCENE_TREE* tree, const char* name, Vector3 position, POINT_LIGHT_COMP light) {
    TRANSFORM_COMP place = TRANSFORM_COMP_DEFAULT;
    place.position = position;
    return yworld_spawn(tree->world, (COMPONENT_VALUE[]){
        {tree->name, &(NAME_COMP){yname_create(name)}},
        {tree->transform, &place},
        {tree->world_transform, 0},
        {tree->point_light, &light}}, 4);
}

static TRANSFORM_COMP place_make(Vector3 position, Vector3 scale) {
    return (TRANSFORM_COMP){.position = position, .rotation = Quaternion_identity(), .scale = scale};
}

// ---- Loading ----

// Makes a tree out of a .y_simple_scene file. The sky isn't an entity yet.
static b8 scene_load(TESTBED_GAME_STATE* state, const char* scene_name) {
    GAME_WORLD* world = &state->world;
    game_world_destroy(state);

    RESOURCE resource = {0};
    if (!resource_system_load(scene_name, RESOURCE_TYPE_SIMPLE_SCENE, 0, &resource)) {
        PRINT_ERROR("Failed to load the scene '%s', check above logs.", scene_name);
        return false;
    }
    world->tree = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = state->scene, .camera = state->world_camera});
    if (!world->tree) {
        resource_system_unload(&resource);
        return false;
    }
    SCENE_TREE* tree = world->tree;
    const SIMPLE_SCENE_CONFIG* config = resource.data;
    if (config->skybox_config.name && config->skybox_config.cubemap_name) {
        render_scene_skybox_set(state->scene, config->skybox_config.name, config->skybox_config.cubemap_name);
    }
    if (config->directional_light_config.name) {
        const Vector4 direction = config->directional_light_config.direction;
        TRANSFORM_COMP place = TRANSFORM_COMP_DEFAULT;
        place.rotation = Quaternion_from_direction((Vector3){{{direction.x, direction.y, direction.z}}});
        world->sun = yworld_spawn(tree->world, (COMPONENT_VALUE[]){
            {tree->name, &(NAME_COMP){yname_create(config->directional_light_config.name)}},
            {tree->transform, &place},
            {tree->directional_light, &(DIRECTIONAL_LIGHT_COMP){config->directional_light_config.color}}}, 3);
    }
    for (u32 i = 0; i < darray_length(config->point_lights); ++i) {
        const POINT_LIGHT_SIMPLE_SCENE_CONFIG* light = &config->point_lights[i];
        const ENTITY_HANDLE entity = point_light_spawn(tree, light->name, (Vector3){{{light->position.x, light->position.y, light->position.z}}},
            (POINT_LIGHT_COMP){.color = light->color, .range = light->range, .falloff_constant = light->constant_f, .falloff_linear = light->linear, .falloff_quadratic = light->quadratic});
        if (light->name && strings_equal(light->name, "point_light_1")) world->point_light_1 = entity;
    }
    for (u32 i = 0; i < darray_length(config->meshes); ++i) {
        const MESH_SIMPLE_SCENE_CONFIG* mesh = &config->meshes[i];
        const ENTITY_HANDLE entity = mesh_spawn(tree, mesh->name, model_find(mesh->resource_name),
            (TRANSFORM_COMP){.position = mesh->transform.position, .rotation = mesh->transform.rotation, .scale = mesh->transform.scale});
        if (i == 0) world->first_mesh = entity;
    }
    resource_system_unload(&resource);
    return true;
}

b8 game_world_load_main(TESTBED_GAME_STATE* state) {
    return scene_load(state, "test_scene");
}

// Houses hide the ones behind them.
b8 game_world_load_boxes(TESTBED_GAME_STATE* state, u32 count) {
    if (!scene_load(state, "box_scene")) return false;

    const f32 spacing = 3.0f;
    Vector3 center = camera_position_get(state->world_camera);
    u32 side = 1;
    while (side * side < count) {
        ++side;
    }
    for (u32 i = 0; i < count; ++i) {
        // The camera stands on a crossing, so it isn't inside a box.
        f32 x = center.x + ((f32)(i % side) - (f32)(side / 2) + 0.5f) * spacing;
        f32 z = center.z + ((f32)(i / side) - (f32)(side / 2) + 0.5f) * spacing;
        f32 height = 2.0f + (f32)((i * 7u) % 11u) * 0.6f;
        const ENTITY_HANDLE box = mesh_spawn(state->world.tree, "box", SCENE_BOX_MESH, place_make((Vector3){{{x, height * 0.5f, z}}}, (Vector3){{{2.0f, height, 2.0f}}}));
        if (!entity_handle_is_valid(box)) return false;
    }
    return true;
}

// None of them move alike.
b8 game_world_load_characters(TESTBED_GAME_STATE* state, u32 count) {
    if (!scene_load(state, "character_scene")) return false;

    SCENE_TREE* tree = state->world.tree;
    const char* model = engine_character_model_get();
    const ASSET_ID mesh = model_find(model);
    if (!asset_id_is_valid(mesh)) return false;
    b8 is_fox = strings_equal(model, "Fox");
    static const char* fox_animations[] = {"Survey", "Walk", "Run"};
    const f32 scale = is_fox ? 0.02f : 1.0f;  // The fox is 150 units long.
    const f32 spacing = 2.5f;
    u32 side = 1;
    while (side * side < count) {
        ++side;
    }
    const f32 width = (f32)side * spacing;

    // The characters stand on the floor, but aren't below it in the tree, because they would be stretched like it.
    mesh_spawn(tree, "floor", SCENE_BOX_MESH, place_make((Vector3){{{0.0f, -0.5f, 0.0f}}}, (Vector3){{{width + 20.0f, 1.0f, width + 20.0f}}}));
    TRANSFORM_COMP group_place = TRANSFORM_COMP_DEFAULT;
    const ENTITY_HANDLE group = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->name, &(NAME_COMP){yname_create("characters")}}, {tree->transform, &group_place}}, 2);
    for (u32 i = 0; i < count; ++i) {
        TRANSFORM_COMP place = place_make(
            (Vector3){{{((f32)(i % side) - (f32)(side - 1) * 0.5f) * spacing, 0.0f, ((f32)(i / side) - (f32)(side - 1) * 0.5f) * spacing}}},
            (Vector3){{{scale, scale, scale}}});
        place.rotation = Quaternion_from_axis_angle((Vector3){{{0.0f, 1.0f, 0.0f}}}, (f32)(i % 7u) * 0.4f, false);
        const ENTITY_HANDLE character = mesh_spawn(tree, "character", mesh, place);
        if (!scene_tree_parent_set(tree, character, group)) return false;
    }

    // Animations belong to what is drawn, which is there after an update.
    scene_tree_update(tree);
    u32 i = 0;
    for (ENTITY_HANDLE entity = scene_tree_next(tree, group, group); entity_handle_is_valid(entity); entity = scene_tree_next(tree, group, entity), ++i) {
        const RENDER_INSTANCE_HANDLE instance = scene_tree_render_instance_get(tree, entity);
        if (!render_instance_handle_is_valid(instance)) return false;
        render_scene_instance_animation_play(state->scene, instance, is_fox ? fox_animations[i % 3u] : 0, true, 0.0f);
        render_scene_instance_animation_time_set(state->scene, instance, (f32)(i % 11u) * 0.07f);
    }

    camera_position_set(state->world_camera, (Vector3){{{0.0f, 2.5f + width * 0.25f, width * 0.5f + 4.0f}}});
    camera_rotation_euler_set(state->world_camera, (Vector3){{{deg_to_rad(-25.0f), 0.0f, 0.0f}}});
    return true;
}

void game_world_unload(TESTBED_GAME_STATE* state) {
    state->world.is_unloading = state->world.tree != 0;
}

void game_world_destroy(TESTBED_GAME_STATE* state) {
    if (!state->world.tree) return;
    scene_tree_destroy(state->world.tree);
    render_scene_unload_world(state->scene);  // The sky.
    state->world = (GAME_WORLD){0};
}

// ---- Every frame ----

void game_world_box_place(GAME_WORLD* world, ENTITY_HANDLE* box, const char* name, Vector3 position, Vector3 scale) {
    if (!world->tree) return;
    const TRANSFORM_COMP place = place_make(position, scale);
    if (entity_handle_is_valid(*box)) {
        yworld_add(world->tree->world, *box, world->tree->transform, &place);
    } else {
        *box = mesh_spawn(world->tree, name, SCENE_BOX_MESH, place);
    }
}

void game_world_sun_direction_set(GAME_WORLD* world, Vector3 direction) {
    if (!world->tree) return;
    const TRANSFORM_COMP* place = yworld_get(world->tree->world, world->sun, world->tree->transform);
    if (!place) return;
    TRANSFORM_COMP turned = *place;
    turned.rotation = Quaternion_from_direction(direction);
    if (turned.rotation.x == place->rotation.x && turned.rotation.y == place->rotation.y && turned.rotation.z == place->rotation.z && turned.rotation.w == place->rotation.w) return;
    yworld_add(world->tree->world, world->sun, world->tree->transform, &turned);
}

void game_world_first_material_set(GAME_WORLD* world, const char* material_name) {
    if (!world->tree) return;
    const MESH_INSTANCE_COMP* mesh = yworld_get(world->tree->world, world->first_mesh, world->tree->mesh_instance);
    if (!mesh) return;
    static const char* const extensions[] = {".y_material"};
    MESH_INSTANCE_COMP changed = *mesh;
    changed.material_override = asset_find("materials", material_name, extensions, 1);
    yworld_add(world->tree->world, world->first_mesh, world->tree->mesh_instance, &changed);
}

static void point_light_1_animate(GAME_WORLD* world, f32 time) {
    SCENE_TREE* tree = world->tree;
    TRANSFORM_COMP* place = yworld_get(tree->world, world->point_light_1, tree->transform);
    POINT_LIGHT_COMP* light = yworld_get(tree->world, world->point_light_1, tree->point_light);
    if (!place || !light) return;
    light->color = (Color){{{
        (ysin(time + 0.0f) + 1.0f) * 0.5f,
        (ysin(time + 0.3f) + 1.0f) * 0.5f,
        (ysin(time + 0.6f) + 1.0f) * 0.5f,
        1.0f}}};
    place->position.x = ysin(time);
    yworld_add(tree->world, world->point_light_1, tree->dirty, 0);
}

// Moves a box to and fro in front of the start position. By frames instead of time, so that every run draws the same.
static void benchmark_object_update(GAME_WORLD* world) {
    static u32 frame = 0;
    if (!engine_moving_object_get()) return;
    game_world_box_place(world, &world->benchmark_box, "benchmark_box", (Vector3){{{10.5f + ysin((f32)frame * 0.05f) * 6.0f, 4.0f, -6.0f}}}, (Vector3){{{3.0f, 3.0f, 3.0f}}});
    ++frame;
}

// Small lights that fly in circles through the scene, on several floors. Also by frames.
static void benchmark_lights_update(GAME_WORLD* world) {
    static u32 frame = 0;
    const u32 count = YMIN(engine_light_stress_get(), MAX_POINT_LIGHTS);
    if (count == 0) return;
    SCENE_TREE* tree = world->tree;
    for (u32 i = 0; i < count; ++i) {
        // Spread by multiples of the golden ratio, which leaves no gaps and no rows.
        f32 along = (f32)i * 0.618034f - (f32)(u32)((f32)i * 0.618034f);
        f32 across = (f32)i * 0.754878f - (f32)(u32)((f32)i * 0.754878f);
        f32 angle = (f32)frame * 0.02f + (f32)i;
        const Vector3 position = {{{along * 100.0f - 50.0f + ycos(angle) * 2.0f, 1.5f + (f32)(i % 4) * 6.0f, across * 44.0f - 22.0f + ysin(angle) * 2.0f}}};
        TRANSFORM_COMP* place = yworld_get(tree->world, world->benchmark_lights[i], tree->transform);
        if (place) {
            place->position = position;
            yworld_add(tree->world, world->benchmark_lights[i], tree->dirty, 0);
            continue;
        }
        world->benchmark_lights[i] = point_light_spawn(tree, "benchmark_light", position, (POINT_LIGHT_COMP){
            .color = {{{1.5f + ysin((f32)i * 2.1f), 1.5f + ysin((f32)i * 2.1f + 2.1f), 1.5f + ysin((f32)i * 2.1f + 4.2f), 1.0f}}},
            .falloff_constant = 1.0f,
            .falloff_linear = 0.35f,
            .falloff_quadratic = 0.44f,
            .range = 8.0f});
    }
    frame = game_pictures_active() ? 1 : frame + 1;
}

void game_world_animate(TESTBED_GAME_STATE* state, f32 time) {
    GAME_WORLD* world = &state->world;
    if (!world->tree) return;
    benchmark_lights_update(world);
    benchmark_object_update(world);
    point_light_1_animate(world, time);
}

void game_world_update(TESTBED_GAME_STATE* state) {
    // Unloading has to wait for loading to finish. Doing it here, over several frames, keeps the app responsive.
    if (state->world.is_unloading && job_system_is_idle()) game_world_destroy(state);
    if (state->world.tree) scene_tree_update(state->world.tree);
}
