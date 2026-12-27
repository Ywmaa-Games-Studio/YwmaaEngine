#include "game_world.h"

#include "game_editor.h"
#include "game_pictures.h"
#include "game_state.h"

#include <assets/asset_registry.h>
#include <core/engine.h>
#include <core/logger.h>
#include <core/ystring.h>
#include <math/transform.h>
#include <math/ymath.h>
#include <scene/scene_file.h>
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

ASSET_ID game_world_sound_find(const char* name) {
    static const char* const extensions[] = {".wav"};
    return asset_find("sounds", name, extensions, 1);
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

// Below the scene's first entity.
static ENTITY_HANDLE entity_find(const SCENE_TREE* tree, ENTITY_HANDLE scene, const char* name) {
    for (ENTITY_HANDLE entity = scene; entity_handle_is_valid(entity); entity = scene_tree_next(tree, scene, entity)) {
        const NAME_COMP* known = yworld_get(tree->world, entity, tree->name);
        if (known && known->name == yname_hash(name)) return entity;
    }
    return ENTITY_HANDLE_INVALID;
}

// Makes a tree out of a .y_scene file.
static b8 scene_load(TESTBED_GAME_STATE* state, const char* scene_name) {
    GAME_WORLD* world = &state->world;
    game_world_destroy(state);

    world->tree = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = state->scene, .camera = state->world_camera});
    if (!world->tree) return false;
    char path[256];
    string_format(path, "res://scenes/%s.y_scene", scene_name);
    const ENTITY_HANDLE scene = scene_file_load(world->tree, path, ENTITY_HANDLE_INVALID);
    if (entity_handle_is_valid(scene)) world->physics = scene_physics_create(&(SCENE_PHYSICS_CONFIG){.tree = world->tree, .before_step = character_course_step, .user_data = state});
    // Only those who have an AudioSource need it, so without memory for it the scene is silent.
    if (world->physics) world->audio = scene_audio_create(&(SCENE_AUDIO_CONFIG){.tree = world->tree, .camera = state->world_camera});
    if (!world->physics) {
        scene_tree_destroy(world->tree);
        world->tree = 0;
        return false;
    }
    world->sun = entity_find(world->tree, scene, "sun");
    world->point_light_1 = entity_find(world->tree, scene, "point_light_1");
    world->first_mesh = entity_find(world->tree, scene, "sponza");
    game_world_picture_effects_set(world, engine_picture_demo_get());
    return true;
}

b8 game_world_load_main(TESTBED_GAME_STATE* state) {
    if (!scene_load(state, "test_scene")) return false;
    if (engine_look_demo_get()) {
        // Beside the building, because its courtyard is in the shade.
        const Vector3 position = {{{-88.0f, 40.0f, 60.0f}}};
        game_world_looks_place(&state->world, position, 0.0f, 1.0f);
        camera_position_set(state->world_camera, (Vector3){{{position.x, position.y + 2.2f, position.z + 9.0f}}});
        camera_rotation_euler_set(state->world_camera, (Vector3){{{deg_to_rad(-8.0f), 0.0f, 0.0f}}});
    } else if (engine_flag_demo_get()) {
        const Vector3 position = {{{-88.0f, 40.0f, 60.0f}}};
        game_world_flags_place(&state->world, position, 0.0f, 1.0f);
        camera_position_set(state->world_camera, (Vector3){{{position.x, position.y + 2.0f, position.z + 8.0f}}});
        camera_rotation_euler_set(state->world_camera, (Vector3){{{deg_to_rad(-4.0f), 0.0f, 0.0f}}});
    } else if (engine_outline_demo_get()) {
        const Vector3 position = {{{-88.0f, 40.0f, 60.0f}}};
        game_world_outlines_place(&state->world, position, 0.0f, 1.0f);
        camera_position_set(state->world_camera, (Vector3){{{position.x, position.y + 2.0f, position.z + 7.0f}}});
        camera_rotation_euler_set(state->world_camera, (Vector3){{{deg_to_rad(-6.0f), 0.0f, 0.0f}}});
    }
    return true;
}

b8 game_world_load_course(TESTBED_GAME_STATE* state) {
    return scene_load(state, "box_scene") && character_course_build(state);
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
    game_editor_scene_detach(state);
    scene_audio_destroy(state->world.audio);
    scene_physics_destroy(state->world.physics);
    scene_tree_destroy(state->world.tree);
    render_scene_unload_world(state->scene);  // Nothing is drawn without a world.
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

void game_world_material_set(GAME_WORLD* world, ENTITY_HANDLE entity, const char* material_name) {
    if (!world->tree) return;
    const MESH_INSTANCE_COMP* mesh = yworld_get(world->tree->world, entity, world->tree->mesh_instance);
    if (!mesh) return;
    static const char* const extensions[] = {".y_material"};
    MESH_INSTANCE_COMP changed = *mesh;
    changed.material_override = asset_find("materials", material_name, extensions, 1);
    yworld_add(world->tree->world, entity, world->tree->mesh_instance, &changed);
}

void game_world_looks_place(GAME_WORLD* world, Vector3 position, f32 yaw_deg, f32 scale) {
    static const char* const materials[] = {"look_pbr", "look_toon", "look_blinn_phong", "look_unlit", "look_own"};
    const u32 count = sizeof(materials) / sizeof(materials[0]);
    if (!world->tree || entity_handle_is_valid(world->looks)) return;
    SCENE_TREE* tree = world->tree;
    TRANSFORM_COMP place = place_make(position, (Vector3){{{scale, scale, scale}}});
    place.rotation = Quaternion_from_axis_angle((Vector3){{{0.0f, 1.0f, 0.0f}}}, deg_to_rad(yaw_deg), false);
    world->looks = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->name, &(NAME_COMP){yname_create("looks")}}, {tree->transform, &place}, {tree->world_transform, 0}}, 3);
    const f32 spacing = 2.0f, width = spacing * (f32)count + 1.0f;
    ENTITY_HANDLE parts[2 + sizeof(materials) / sizeof(materials[0])];
    parts[0] = mesh_spawn(tree, "looks_floor", SCENE_BOX_MESH, place_make((Vector3){{{0.0f, -0.1f, -0.3f}}}, (Vector3){{{width, 0.2f, 4.6f}}}));
    // The sun of the main scene is at a height of 35 degrees, behind someone who looks at them and to the right.
    parts[1] = mesh_spawn(tree, "looks_beam", SCENE_BOX_MESH, place_make((Vector3){{{0.0f, 2.4f, 1.6f}}}, (Vector3){{{width, 0.1f, 0.2f}}}));
    for (u32 i = 0; i < 2; ++i) game_world_material_set(world, parts[i], "look_floor");
    const ASSET_ID duck = model_find("Duck");
    for (u32 i = 0; i < count; ++i) {
        parts[2 + i] = mesh_spawn(tree, materials[i], duck, place_make((Vector3){{{((f32)i - (f32)(count - 1) * 0.5f) * spacing, 0.0f, 0.0f}}}, Vector3_one()));
        game_world_material_set(world, parts[2 + i], materials[i]);
    }
    for (u32 i = 0; i < 2 + count; ++i) scene_tree_parent_set(tree, parts[i], world->looks);
}

void game_world_looks_remove(GAME_WORLD* world) {
    if (!world->tree || !entity_handle_is_valid(world->looks)) return;
    yworld_despawn(world->tree->world, world->looks);
    world->looks = ENTITY_HANDLE_INVALID;
}

void game_world_flags_place(GAME_WORLD* world, Vector3 position, f32 yaw_deg, f32 scale) {
    static const char* const materials[] = {"flag", "flag_holes"};
    if (!world->tree || entity_handle_is_valid(world->flags)) return;
    SCENE_TREE* tree = world->tree;
    TRANSFORM_COMP place = place_make(position, (Vector3){{{scale, scale, scale}}});
    place.rotation = Quaternion_from_axis_angle((Vector3){{{0.0f, 1.0f, 0.0f}}}, deg_to_rad(yaw_deg), false);
    world->flags = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->name, &(NAME_COMP){yname_create("flags")}}, {tree->transform, &place}, {tree->world_transform, 0}}, 3);
    ENTITY_HANDLE parts[6];
    parts[0] = mesh_spawn(tree, "flags_floor", SCENE_BOX_MESH, place_make((Vector3){{{0.0f, -0.1f, 0.0f}}}, (Vector3){{{9.0f, 0.2f, 3.6f}}}));
    // The sun is behind someone who looks at them, so this is where the shadows are.
    parts[1] = mesh_spawn(tree, "flags_wall", SCENE_BOX_MESH, place_make((Vector3){{{0.0f, 1.7f, -1.7f}}}, (Vector3){{{9.0f, 3.4f, 0.2f}}}));
    for (u32 i = 0; i < 2; ++i) {
        const f32 x = -3.4f + 4.0f * (f32)i;
        parts[2 + i] = mesh_spawn(tree, "flags_pole", SCENE_BOX_MESH, place_make((Vector3){{{x - 0.03f, 1.6f, 0.0f}}}, (Vector3){{{0.06f, 3.2f, 0.06f}}}));
        parts[4 + i] = mesh_spawn(tree, materials[i], model_find("flag"), place_make((Vector3){{{x, 2.2f, 0.0f}}}, Vector3_one()));
        game_world_material_set(world, parts[4 + i], materials[i]);
    }
    for (u32 i = 0; i < 4; ++i) game_world_material_set(world, parts[i], "look_floor");
    for (u32 i = 0; i < 6; ++i) scene_tree_parent_set(tree, parts[i], world->flags);
}

void game_world_flags_remove(GAME_WORLD* world) {
    if (!world->tree || !entity_handle_is_valid(world->flags)) return;
    yworld_despawn(world->tree->world, world->flags);
    world->flags = ENTITY_HANDLE_INVALID;
}

void game_world_outlines_place(GAME_WORLD* world, Vector3 position, f32 yaw_deg, f32 scale) {
    static const char* const materials[] = {"outline_toon", "outline_box", "outline_flag", "outline_flag_holes"};
    if (!world->tree || entity_handle_is_valid(world->outlines)) return;
    SCENE_TREE* tree = world->tree;
    TRANSFORM_COMP place = place_make(position, (Vector3){{{scale, scale, scale}}});
    place.rotation = Quaternion_from_axis_angle((Vector3){{{0.0f, 1.0f, 0.0f}}}, deg_to_rad(yaw_deg), false);
    world->outlines = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->name, &(NAME_COMP){yname_create("outlines")}}, {tree->transform, &place}, {tree->world_transform, 0}}, 3);
    ENTITY_HANDLE parts[6];
    parts[0] = mesh_spawn(tree, "outlines_floor", SCENE_BOX_MESH, place_make((Vector3){{{0.0f, -0.1f, 0.0f}}}, (Vector3){{{10.0f, 0.2f, 3.6f}}}));
    parts[1] = mesh_spawn(tree, "outlines_wall", SCENE_BOX_MESH, place_make((Vector3){{{0.0f, 1.5f, -1.7f}}}, (Vector3){{{10.0f, 3.0f, 0.2f}}}));
    parts[2] = mesh_spawn(tree, materials[0], model_find("Duck"), place_make((Vector3){{{-3.9f, 0.0f, 0.0f}}}, Vector3_one()));
    TRANSFORM_COMP box = place_make((Vector3){{{-1.9f, 0.6f, 0.0f}}}, (Vector3){{{1.0f, 1.2f, 0.8f}}});
    box.rotation = Quaternion_from_axis_angle((Vector3){{{0.0f, 1.0f, 0.0f}}}, deg_to_rad(35.0f), false);
    parts[3] = mesh_spawn(tree, materials[1], SCENE_BOX_MESH, box);
    for (u32 i = 0; i < 2; ++i) {
        parts[4 + i] = mesh_spawn(tree, materials[2 + i], model_find("flag"), place_make((Vector3){{{-0.7f + 2.8f * (f32)i, 1.5f, 0.0f}}}, (Vector3){{{0.75f, 0.75f, 0.75f}}}));
    }
    for (u32 i = 0; i < 2; ++i) game_world_material_set(world, parts[i], "look_floor");
    for (u32 i = 0; i < 4; ++i) game_world_material_set(world, parts[2 + i], materials[i]);
    for (u32 i = 0; i < 6; ++i) scene_tree_parent_set(tree, parts[i], world->outlines);
}

void game_world_outlines_remove(GAME_WORLD* world) {
    if (!world->tree || !entity_handle_is_valid(world->outlines)) return;
    yworld_despawn(world->tree->world, world->outlines);
    world->outlines = ENTITY_HANDLE_INVALID;
}

void game_world_picture_effects_set(GAME_WORLD* world, const char* materials) {
    static const char* const extensions[] = {".y_material"};
    if (!world->tree) return;
    SCENE_TREE* tree = world->tree;
    if (entity_handle_is_valid(world->picture_effects)) yworld_despawn(tree->world, world->picture_effects);
    world->picture_effects = ENTITY_HANDLE_INVALID;
    if (!materials[0]) return;
    const TRANSFORM_COMP place = TRANSFORM_COMP_DEFAULT;
    world->picture_effects = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->name, &(NAME_COMP){yname_create("picture_effects")}}, {tree->transform, &place}, {tree->world_transform, 0}}, 3);
    for (i32 order = 0; materials[0]; ++order) {
        char name[128];
        u32 length = 0;
        while (materials[length] && materials[length] != ',') ++length;
        string_ncopy(name, materials, YMIN(length, (u32)sizeof(name) - 1));
        name[YMIN(length, (u32)sizeof(name) - 1)] = 0;
        materials += length + (materials[length] == ',');
        PICTURE_EFFECT_COMP effect = PICTURE_EFFECT_COMP_DEFAULT;
        effect.material = asset_find("materials", name, extensions, 1);
        effect.order = order;
        const ENTITY_HANDLE entity = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->name, &(NAME_COMP){yname_create(name)}}, {tree->transform, &place}, {tree->world_transform, 0}, {tree->picture_effect, &effect}}, 4);
        scene_tree_parent_set(tree, entity, world->picture_effects);
    }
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

void game_world_update(TESTBED_GAME_STATE* state, f32 delta_time) {
    // Unloading has to wait for loading to finish. Doing it here, over several frames, keeps the app responsive.
    if (state->world.is_unloading && job_system_is_idle()) game_world_destroy(state);
    if (!state->world.tree) return;
    const b8 has_course = character_course_is_active(state);
    if (has_course) character_course_turn(state);
    scene_physics_update(state->world.physics, delta_time);
    scene_tree_update(state->world.tree);
    if (has_course) character_course_look(state, delta_time);
    scene_audio_update(state->world.audio, delta_time);
}
