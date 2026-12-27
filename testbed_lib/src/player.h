#pragma once
// "Player": somebody with a CharacterController whom the player moves: walk, jump, crouch, ride on platforms. The camera is behind
// the character, or in its head: always in VR, and elsewhere with C. Works in the testbed, on the desktop, on a phone and in VR, and
// in `ywmaa --run`, which uses this library as the project's game (game_library.c).

#include <core/game_lib.h>
#include <scene/scene_tree.h>

typedef struct PLAYER_COMP {
    ENTITY_HANDLE figure;  // what is seen of the character: a model with an Animator, below the entity
    ASSET_ID jump_sound;
    f32 speed;
    f32 jump_speed;
} PLAYER_COMP;

/** @brief Zero: there is none. */
typedef struct PLAYER {
    ENTITY_HANDLE hero;
    PLAYER_COMP settings;
    Vector3 start;
    // What the player wants, in this frame and until the next step.
    Vector2 move;
    b8 wants_jump;
    b8 wants_crouch;
    f32 camera_yaw;  // as it was after the last frame
    f32 eye_height;
    b8 had_jump;  // since it stood on something
    //START What is seen of the character
    f32 figure_yaw;  // from the hero's direction, in radians
    b8 is_first_person;
    b8 was_in_air;
    f32 camera_distance;
    //END What is seen of the character
} PLAYER;

b8 player_type_register(struct YWORLD* world);

/** @brief Looks for a Player in the scene, and puts the camera there. False if there is none. */
b8 player_start(PLAYER* player, const GAME* game);
static inline b8 player_is_there(const PLAYER* player) {
    return entity_handle_is_valid(player->hero);
}
/**
 * @brief What the player wants in this frame. May be called by several devices.
 * @param move x: right, y: forward, up to 1.
 * @param yaw The direction of `move`, from that of the camera, in radians.
 */
void player_input(PLAYER* player, Vector2 move, f32 yaw, b8 jump, b8 crouch);
/** @brief Changes between the camera in the character's head and the one behind it. */
void player_view_change(PLAYER* player);
/** @brief Before the physics of a frame. */
void player_turn(PLAYER* player, const GAME* game);
/** @brief Before each step of the physics. */
void player_step(PLAYER* player, const GAME* game);
/** @brief After everything has moved: the camera goes along. */
void player_look(PLAYER* player, const GAME* game);
