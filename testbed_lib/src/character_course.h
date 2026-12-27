#pragma once
// A course for a CharacterController, to walk through as the character: stairs, slopes of which one is too steep, crooked walls, a
// low beam, boxes to push, and platforms that move, turn and lift. With --character-course, on the desktop, on a phone and in VR.
// The camera is behind the character, or in its head: always in VR, and elsewhere with C.

#include <defines.h>
#include <scene/scene_animation.h>
#include <scene/scene_audio.h>
#include <scene/scene_physics.h>
#include <scene/scene_tree.h>

struct GAME_WORLD;
struct TESTBED_GAME_STATE;

#define COURSE_PLATFORMS 3

typedef struct CHARACTER_COURSE {
    ENTITY_HANDLE hero;  // invalid while there is no course
    ENTITY_HANDLE platforms[COURSE_PLATFORMS];
    // What the player wants, in this frame and until the next step.
    Vector2 move;
    b8 wants_jump;
    b8 wants_crouch;
    f32 camera_yaw;  // as it was after the last frame
    f32 eye_height;
    b8 had_jump;  // since it stood on something
    AUDIO_SOURCE_COMP jump_sound;
    //START What is seen of the character
    ENTITY_HANDLE figure;  // below the hero, and looks where it walks
    f32 figure_yaw;        // from the hero's direction, in radians
    b8 is_first_person;
    b8 was_in_air;
    f32 camera_distance;
    //END What is seen of the character
} CHARACTER_COURSE;

/** @brief Adds everything to a loaded world, and puts the camera into the character's head. */
b8 character_course_build(struct TESTBED_GAME_STATE* state);
b8 character_course_is_active(const struct TESTBED_GAME_STATE* state);
/**
 * @brief What the player wants in this frame. May be called by several devices.
 * @param move x: right, y: forward, up to 1.
 * @param yaw The direction of `move`, from that of the camera, in radians.
 */
void character_course_input(struct TESTBED_GAME_STATE* state, Vector2 move, f32 yaw, b8 jump, b8 crouch);
/** @brief Changes between the camera in the character's head and the one behind it. */
void character_course_view_change(struct TESTBED_GAME_STATE* state);
/** @brief Before the physics of a frame. */
void character_course_turn(struct TESTBED_GAME_STATE* state);
/** @brief In each step of the physics. */
void character_course_step(SCENE_PHYSICS* physics, void* user_data);
/** @brief After everything has moved: the camera goes along. */
void character_course_look(struct TESTBED_GAME_STATE* state, f32 delta_time);
