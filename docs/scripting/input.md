# Input

There are two ways to ask what the player does:

- **Actions**, such as "move" and "jump". You say once which keys and buttons belong to them. Use them for the game itself: keyboard and gamepad then work with the same code, and players can change the keys.
- **Keys directly.** Good for a quick test, or for Escape.

## A player that moves

This moves everything that has a `PLAYER` component, with **W A S D** or the left stick of a gamepad. **Space**, or the lower button of the gamepad, makes it twice as fast. **Escape** ends the game.

```c file=src/my_game.c
#include "core/game_lib.h"
#include "input/input.h"
#include "input/input_action.h"
#include "math/ymath.h"
#include "scene/scene_tree.h"

typedef struct PLAYER {
    f32 speed;
} PLAYER;
YPROPERTY_STRUCT(PLAYER, ((PLAYER){.speed = 4.0f}),
    YPROPERTY_F32(PLAYER, speed, YPROP_ALL, .tooltip = YHELP("Meters per second"), .min = 0.0));

static COMPONENT_ID player;
static INPUT_ACTION_MAP actions;        // Which keys belong to which action.
static INPUT_ACTION_SNAPSHOT controls;  // What the player does in this frame.
static INPUT_ACTION move, run;

static b8 types_register(struct YWORLD* world) {
    player = yworld_component_register(world, &COMPONENT_DESC_OF(PLAYER,
        .description = YHELP("The entity is moved by the player."),
        .properties = YSTRUCT_OF(PLAYER)));
    return player != COMPONENT_ID_INVALID;
}

static b8 start(GAME* game) {
    (void)game;
    controls = (INPUT_ACTION_SNAPSHOT){0};
    input_action_map_init(&actions);

    move = input_action_add(&actions, "move", INPUT_ACTION_VECTOR2, 0);
    // The two numbers are the direction: right and up are 1, left and down are -1.
    input_action_bind(&actions, move, input_binding_key(KEY_D, 0, 1.0f, 0.0f));
    input_action_bind(&actions, move, input_binding_key(KEY_A, 0, -1.0f, 0.0f));
    input_action_bind(&actions, move, input_binding_key(KEY_W, 0, 0.0f, 1.0f));
    input_action_bind(&actions, move, input_binding_key(KEY_S, 0, 0.0f, -1.0f));
    input_action_bind(&actions, move, input_binding_gamepad(INPUT_GAMEPAD_LEFT_STICK, 1.0f, 1.0f));

    run = input_action_add(&actions, "run", INPUT_ACTION_BUTTON, 0);
    input_action_bind(&actions, run, input_binding_key(KEY_SPACE, 0, 1.0f, 0.0f));
    input_action_bind(&actions, run, input_binding_gamepad(GAMEPAD_BUTTON_SOUTH, 1.0f, 0.0f));
    return true;
}

static void update(GAME* game) {
    if (input_is_key_just_pressed(KEY_ESCAPE)) game->quits = true;

    // Once per frame, before asking for actions.
    input_action_map_update(&actions, &controls);
    const Vector2 direction = input_action_vector2(&controls, move);
    const f32 factor = input_action_down(&controls, run) ? 2.0f : 1.0f;

    SCENE_TREE* tree = game->tree;
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {player, tree->transform}});
    while (yquery_next(&query)) {
        const PLAYER* players = yquery_column(&query, player);
        TRANSFORM_COMP* transforms = yquery_column(&query, tree->transform);
        for (u32 i = 0; i < query.count; ++i) {
            const f32 way = players[i].speed * factor * game->delta_time;
            transforms[i].position.x += direction.x * way;
            transforms[i].position.z -= direction.y * way;  // Forward is -Z.
        }
        yquery_tag_add(&query, tree->dirty);
    }
}

GAME_LIB_EXPORT b8 my_game_create(GAME_LIB* out_library) {
    *out_library = (GAME_LIB){.api_version = GAME_LIB_API_VERSION, .types_register = types_register, .start = start, .update = update};
    return true;
}
```

1. Press **Ctrl+B**.
2. Add **PLAYER** to the box, as in [A first component](first-component.md#2-add-it-to-the-box). If the box still has a SPINNER, the Inspector says that the library doesn't have this type anymore, because the new code is without it. Remove it with the button with the bin.
3. Press **F5**, and move the box with **W A S D**.

## Pressed, or held?

| Question | Action | Key |
|---|---|---|
| Is it held down? | `input_action_down` | `input_is_key_pressed` |
| Did it go down in this frame? | `input_action_just_pressed` | `input_is_key_just_pressed` |
| Was it let go in this frame? | `input_action_just_released` | `input_is_key_just_released` |

For moving, use "held", together with `delta_time`. For jumping or shooting, use "in this frame": otherwise it happens again in every frame.

## Directions

X is right, Y is up, and -Z is forward, away from a camera that wasn't turned. One unit is one meter.

## Let players change the keys

- `input_binding_capture` waits for the next key or button, for a line like "press a key".
- `input_action_rebind` puts it in place of the old one.
- `input_action_map_save` and `input_action_map_load` keep them in a file, such as `user://controls.txt`. `user://` is a folder that belongs to the player.

More: [Input](reference/input.md) has every key, the mouse, touch and headsets, and [Input actions](reference/input-actions.md) the rest about actions.

Next: [Scenes and entities](scenes.md).
