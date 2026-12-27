#pragma once
// The testbed's world: a scene tree (scene/scene_tree.h) filled from the scenes in assets/scenes, and what moves in it.

#include <defines.h>
#include <scene/scene_animation.h>
#include <scene/scene_audio.h>
#include <scene/scene_physics.h>
#include <scene/scene_tree.h>
#include <systems/light_system.h>

#include "character_course.h"

struct TESTBED_GAME_STATE;

typedef struct GAME_WORLD {
    SCENE_TREE* tree;  // 0: nothing is loaded
    SCENE_PHYSICS* physics;
    b8 is_unloading;   // as soon as nothing loads anymore
    ENTITY_HANDLE sun;
    ENTITY_HANDLE point_light_1;
    ENTITY_HANDLE first_mesh;
    ENTITY_HANDLE pictures_box;
    ENTITY_HANDLE benchmark_box;
    ENTITY_HANDLE looks;
    CHARACTER_COURSE course;
    ENTITY_HANDLE flags;
    ENTITY_HANDLE outlines;
    ENTITY_HANDLE picture_effects;
    ENTITY_HANDLE benchmark_lights[MAX_POINT_LIGHTS];
    SCENE_AUDIO* audio;
    SCENE_ANIMATION* animation;
} GAME_WORLD;

/** @brief The asset "res://sounds/<name>.wav". */
ASSET_ID game_world_sound_find(const char* name);
/** @brief The asset "res://models/<name>", whatever its format is. */
ASSET_ID game_world_model_find(const char* name);

b8 game_world_load_main(struct TESTBED_GAME_STATE* state);
/** @brief A town of boxes around the camera, for benchmarks with many meshes. */
b8 game_world_load_boxes(struct TESTBED_GAME_STATE* state, u32 count);
/** @brief Rows of animated characters on a floor, in front of the camera. */
b8 game_world_load_characters(struct TESTBED_GAME_STATE* state, u32 count);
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
 * @brief One duck for each look that a material can have, on a floor, and a beam whose shadow falls on them. From the left: pbr,
 * toon, blinn_phong, unlit, and the look of an author's shader.
 * @param position The middle of the floor.
 */
void game_world_looks_place(GAME_WORLD* world, Vector3 position, f32 yaw_deg, f32 scale);
void game_world_looks_remove(GAME_WORLD* world);

/**
 * @brief Two flags that wave in front of a wall with their shadows. The right one has holes.
 * @param position The middle of the floor.
 */
void game_world_flags_place(GAME_WORLD* world, Vector3 position, f32 yaw_deg, f32 scale);
void game_world_flags_remove(GAME_WORLD* world);

/**
 * @brief Outlines, from the left: around something round, something with hard edges, a cloth that waves, and one with holes.
 * @param position The middle of the floor.
 */
void game_world_outlines_place(GAME_WORLD* world, Vector3 position, f32 yaw_deg, f32 scale);
void game_world_outlines_remove(GAME_WORLD* world);

/** @brief Effects over the whole picture, in place of those from here before. @param materials Names with commas in between, in their order. */
void game_world_picture_effects_set(GAME_WORLD* world, const char* materials);
