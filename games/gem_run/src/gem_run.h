#pragma once
// Gem Run: collect all gems, keep away from what is red, and reach the gate. What is in the level, and where, is only in
// assets/scenes: the code finds everything by its components.

#include "core/game_lib.h"
#include "input/input_action.h"
#include "scene/scene_tree.h"

#define START_LIVES 3
#define LIFE_POINTS 250
#define TIME_POINTS 5         // for each second that is left
#define TIME_FOR_POINTS 120   // seconds

//START Components, for the Inspector
/** @brief The player's character, on an entity with a CharacterController. The figure is below it. */
typedef struct PLAYER {
    f32 speed;
    f32 jump_speed;
    ENTITY_HANDLE figure;  // with the Animator
    ENTITY_HANDLE camera;
    f32 camera_distance;
} PLAYER;

/** @brief To be collected, on a TriggerArea. */
typedef struct GEM {
    i32 points;
} GEM;

/** @brief Costs a life, on a TriggerArea. */
typedef struct HAZARD {
    f32 push;  // in m/s, away from it
} HAZARD;

/** @brief Moves to and fro: `way` from where it was put, and back. */
typedef struct MOVER {
    Vector3 way;
    f32 seconds;  // for both ways
    f32 start;    // 0 to 1: where in that time it begins
    // Not in files.
    Vector3 origin;
    b8 has_origin;
} MOVER;

typedef struct SPINNER {
    f32 speed;  // degrees per second
} SPINNER;

typedef struct GAME_COMPONENTS {
    COMPONENT_ID player, gem, hazard, mover, spinner;
    // Tags, on TriggerAreas: the end of the level, and where one comes back to after a fall.
    COMPONENT_ID goal, checkpoint;
} GAME_COMPONENTS;
extern GAME_COMPONENTS components;
//END Components

typedef enum E_SCREEN {
    SCREEN_START,
    SCREEN_PLAY,
    SCREEN_PAUSE,
    SCREEN_WON,
    SCREEN_LOST,
} E_SCREEN;

typedef enum E_MENU_CHOICE {
    MENU_NOTHING,
    MENU_PLAY,  // from the beginning
    MENU_GO_ON,
    MENU_TO_START,
    MENU_QUIT,
} E_MENU_CHOICE;

typedef struct GEM_RUN {
    E_SCREEN screen;
    i32 score, best;
    b8 is_new_best;
    i32 lives;
    u32 gems, gem_count;
    f32 seconds;
    char message[64];
    f32 message_seconds;

    INPUT_ACTION_MAP actions;
    INPUT_ACTION_SNAPSHOT controls;
    INPUT_ACTION move, look, look_by, jump, pause, confirm;

    // The player. It is searched again in each level.
    ENTITY_HANDLE player;
    Vector3 come_back;  // the last checkpoint
    f32 yaw, pitch;     // of the camera around the player
    f32 figure_yaw;
    f32 camera_distance;
    f32 safe_seconds;   // after a hit, nothing can happen
    f32 pushed_seconds; // the push counts and not the keys
    b8 wants_jump, has_jumped, was_in_air;
} GEM_RUN;

//START level.c
b8 components_register(struct YWORLD* world);
u32 gems_count(const GAME* game);
/** @brief In every step: what goes to and fro, and what turns. */
void level_move(GAME* game);
/** @brief The first entity with this component. */
ENTITY_HANDLE entity_with(const GAME* game, COMPONENT_ID component);
/** @brief Where it is in the world. */
Vector3 place_get(const GAME* game, ENTITY_HANDLE entity);
/** @brief The sound of the entity with this name, below "Sounds". */
void sound_play(GAME* game, const char* name);
//END level.c

//START player.c
void player_begin(GAME* game);
/** @brief In every step. */
void player_walk(GAME* game);
/** @brief In every frame, also behind menus. */
void player_show(GAME* game);
void player_hit(GAME* game, ENTITY_HANDLE hazard);
void player_come_back(GAME* game);
//END player.c

/** @brief Builds the screen, and tells what was chosen in it. */
E_MENU_CHOICE menu_build(const GEM_RUN* run);
