#pragma once
// The testbed's world: a scene tree (scene/scene_tree.h) filled from the scenes in assets/scenes, and what moves in it.

#include <assets/asset_memory_analyzer.h>
#include <defines.h>
#include <memory/linear_allocator.h>
#include <scene/scene_animation.h>
#include <scene/scene_audio.h>
#include <scene/scene_physics.h>
#include <scene/scene_surroundings.h>
#include <scene/scene_tree.h>
#include <systems/light_system.h>

#include "player.h"

struct TESTBED_GAME_STATE;

typedef struct GAME_WORLD {
    SCENE_TREE* tree;  // 0: nothing is loaded
    SCENE_PHYSICS* physics;
    ENTITY_HANDLE scene;
    b8 is_example;  // opened by itself, so it has its surroundings
    SCENE_SURROUNDINGS surroundings;
    b8 is_unloading;   // as soon as nothing loads anymore
    ENTITY_HANDLE sun;
    ENTITY_HANDLE point_light_1;
    ENTITY_HANDLE first_mesh;
    ENTITY_HANDLE pictures_box;
    ENTITY_HANDLE benchmark_box;
    ENTITY_HANDLE looks;
    PLAYER player;
    ENTITY_HANDLE flags;
    ENTITY_HANDLE outlines;
    ENTITY_HANDLE picture_effects;
    ENTITY_HANDLE benchmark_lights[MAX_POINT_LIGHTS];
    SCENE_AUDIO* audio;
    SCENE_ANIMATION* animation;
    LINEAR_ALLOCATOR level_arena;
    b8 has_level_arena;
    LEVEL_MEMORY_MANIFEST level_manifest;
} GAME_WORLD;

b8 game_world_load_main(struct TESTBED_GAME_STATE* state);
/** @brief A town of boxes around the camera, for benchmarks with many meshes. */
b8 game_world_load_boxes(struct TESTBED_GAME_STATE* state, u32 count);
/** @brief Rows of animated characters on a floor, in front of the camera. */
b8 game_world_load_characters(struct TESTBED_GAME_STATE* state, u32 count);
/** @brief A scene of assets/scenes/examples by itself. @param name Without its folder and ending. */
b8 game_world_load_example(struct TESTBED_GAME_STATE* state, const char* name);
/** @brief assets/scenes/fair.y_scene: a walk past all of them. @param room Where to start, 1 to 4. */
b8 game_world_load_fair(struct TESTBED_GAME_STATE* state, u32 room);
/** @brief Stairs, slopes and platforms, to walk through. */
b8 game_world_load_course(struct TESTBED_GAME_STATE* state);
/** @brief Unloads in one of the next frames, when loading is finished. */
void game_world_unload(struct TESTBED_GAME_STATE* state);
/** @brief Unloads now. */
void game_world_destroy(struct TESTBED_GAME_STATE* state);
static inline b8 game_world_is_loaded(const GAME_WORLD* world) {
    return world->tree != 0;
}

/** @brief Moves the lights and the boxes of the benchmarks. */
void game_world_animate(struct TESTBED_GAME_STATE* state, f32 time);
/** @brief Bodies move on, and this frame's changes are shown. After everything that makes some. */
void game_world_update(struct TESTBED_GAME_STATE* state, f32 delta_time);

/** @brief Turns the sun, if it doesn't shine in that direction already. */
void game_world_sun_direction_set(GAME_WORLD* world, Vector3 direction);
/** @brief Another material for everything that an entity shows. */
void game_world_material_set(GAME_WORLD* world, ENTITY_HANDLE entity, const char* material_name);
/** @brief Adds a box, or moves the one that is there. */
void game_world_box_place(GAME_WORLD* world, ENTITY_HANDLE* box, const char* name, Vector3 position, Vector3 scale);

/**
 * @brief Puts a scene of assets/scenes/examples into the world, if `example` isn't there already.
 * @param position The middle of its floor.
 */
void game_world_example_place(GAME_WORLD* world, ENTITY_HANDLE* example, const char* name, Vector3 position, f32 yaw_deg, f32 scale);
void game_world_example_remove(GAME_WORLD* world, ENTITY_HANDLE* example);

/** @brief Effects over the whole picture, in place of those from here before. @param materials Names with commas in between, in their order. */
void game_world_picture_effects_set(GAME_WORLD* world, const char* materials);
