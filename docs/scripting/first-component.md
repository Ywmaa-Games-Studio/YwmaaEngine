# A first component

An **entity** is a thing in the scene, such as a box or a lamp. On its own it is nothing: what it can do comes from its **components**. The engine has some, such as [Transform](reference/components/Transform.md) (where it is) and [PointLight](reference/components/PointLight.md) (it shines).

On this page you make your own. `SPINNER` turns an entity around. You need the project of [First steps](first-steps.md).

## 1. The code

Replace everything in `src/my_game.c` with this:

```c file=src/my_game.c
#include "ywmaa.h"

// What each spinner has.
typedef struct SPINNER {
    f32 speed;
} SPINNER;

// What the editor and the scene's file need to know about it: a new spinner has the speed 90.
YPROPERTY_STRUCT(SPINNER, ((SPINNER){.speed = 90.0f}),
    YPROPERTY_F32(SPINNER, speed, YPROP_ALL, .tooltip = YHELP("Degrees per second"), .min = -720.0, .max = 720.0));

static COMPONENT_ID spinner;

// Tells the engine about the component. The editor calls this too.
static b8 types_register(struct YWORLD* world) {
    spinner = yworld_component_register(world, &COMPONENT_DESC_OF(SPINNER,
        .description = YHELP("Turns the entity around, like a wheel that lies on the ground."),
        .properties = YSTRUCT_OF(SPINNER)));
    return spinner != COMPONENT_ID_INVALID;
}

// Called in every frame while the game is played.
static void update(GAME* game) {
    SCENE_TREE* tree = game->tree;
    // All entities that have a SPINNER and a Transform.
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {spinner, tree->transform}});
    while (yquery_next(&query)) {
        const SPINNER* spinners = yquery_column(&query, spinner);
        // Auto-marks tree->dirty for every entity in this chunk.
        TRANSFORM_COMP* transforms = yquery_transforms_mut(&query, tree);
        for (u32 i = 0; i < query.count; ++i) {
            ytransform_rotate_y(&transforms[i], spinners[i].speed * game->delta_time);
        }
    }
}

GAME_LIB_EXPORT b8 my_game_create(GAME_LIB* out_library) {
    *out_library = (GAME_LIB){.api_version = GAME_LIB_API_VERSION, .types_register = types_register, .update = update};
    return true;
}
```

Press **Ctrl+B**. When it is built, the editor loads it by itself.

## 2. Add it to the box

1. Click the box, in the view or in the Scene Tree.
2. In the Inspector, press **Add Component** and choose **SPINNER**.
3. It has one value, `speed`. Set it to `180`.
4. Press **F5**. The box turns, half a turn per second.

In the editor the box doesn't turn: your code only runs while the game is played.

Press the **?** next to SPINNER in the Inspector. The Help pane shows a page about your own component, made from the texts in your code. Rest with the pointer on `speed` to read what it does.

## How it works

- **`ywmaa.h`** is a single umbrella header for common gameplay APIs (ECS, reflection, math, input, physics, audio, animation, scripting helpers) and inline auto-dirty transform helpers. You can still include individual headers directly if you prefer.
- **The struct** is plain data. It can't have pointers that the scene's file should keep.
- **`YPROPERTY_STRUCT`** lists the fields that the editor and files should know. A field that isn't in the list is only for your code. There is a line for every kind of value, such as `YPROPERTY_BOOL`, `YPROPERTY_VEC3` and `YPROPERTY_COLOR`: see [Properties](reference/properties.md).
- **`YPROP_ALL`** means that the field is saved, shown in the Inspector and sent to other players.
- **`YPROP_ALL | YPROP_WAY`**, for a `YPROPERTY_VEC3`, gives the field a handle in the Viewport that can be dragged: how far something goes from where the entity is. With `YPROP_POINT` it is a place, counted from the entity.
- **`.min` and `.max`** are the limits in the Inspector.
- **`.tooltip` and `.description`** are what people read in the editor. With `YHELP` around them they can be left out of a small game: add `"-DYHELP_TEXTS_OFF"` to the flags in `build.zig`.
- **`yquery_transforms_mut`** returns the mutable `Transform` column and marks `tree->dirty` for the chunk automatically, so you don't forget to notify the scene tree. For single entities, `yentity_move`, `yentity_rotate_y`, `yentity_position_set`, and `yentity_scale_set` do the same.
- **`ytransform_rotate_y`** turns a `Transform` around the Y axis in degrees.
- **`COMPONENT_ID`** is the component's number. The engine's components have theirs in `game->tree`, such as `game->tree->transform`.
- **`delta_time`** is how many seconds the last frame took. With it, the box turns equally fast on every computer.

## Change it later

Your scenes keep their values when you build again.

- **A new field** has its default everywhere.
- **Another name for a field:** add the old one, so that files with it can still be read: `.old_name = "speed"`.
- **Another name for the component:** the same, `.old_name = "SPINNER"` next to `.description`.
- **A component that you removed from the code** stays in the scene's file until you remove it from the entity.

## Try this

- Add a second box with another speed. One loop turns both.
- Add a field `Vector3 axis` with `YPROPERTY_VEC3`, and turn around it with `ytransform_rotate_axis` instead of `ytransform_rotate_y`.

Next: [Start, update and stop](start-update-stop.md).
