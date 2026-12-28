# Scenes and entities

`game->tree` is the running scene. With it you find entities, change them, make new ones and remove them.

## An example

Your scene needs an entity named `Lamp`: in the Scene Tree, press **+**, choose **Point Light**, press **F2** and type `Lamp`. Lift it up a bit: the middle number of `position`, to `2`.

- **Space** drops a box from above. When it is far below, it is removed.
- **L** switches the lamp between white and red.
- **E** adds a whole scene, `assets/scenes/enemy.y_scene`. How to make one is [below](#scenes-in-scenes). It stands where it stood when you saved it, so move it to a free place before.

```c file=src/my_game.c
#include "core/game_lib.h"
#include "core/logger.h"
#include "core/yname.h"
#include "input/input.h"
#include "scene/scene_file.h"
#include "scene/scene_tree.h"

// Only for the code: without properties, the editor doesn't offer it and files don't have it.
typedef struct FALLING {
    f32 speed;
} FALLING;

static COMPONENT_ID falling;
static ENTITY_HANDLE lamp;
static b8 is_red;

static b8 types_register(struct YWORLD* world) {
    falling = yworld_component_register(world, &COMPONENT_DESC_OF(FALLING));
    return falling != COMPONENT_ID_INVALID;
}

// The first entity with this name in the scene.
static ENTITY_HANDLE entity_find(const GAME* game, const char* text) {
    const SCENE_TREE* tree = game->tree;
    const yname wanted = yname_create(text);
    for (ENTITY_HANDLE entity = game->scene; entity_handle_is_valid(entity); entity = scene_tree_next(tree, game->scene, entity)) {
        const NAME_COMP* name = yworld_get(tree->world, entity, tree->name);
        if (name && name->name == wanted) return entity;
    }
    return ENTITY_HANDLE_INVALID;
}

static void box_drop(GAME* game) {
    SCENE_TREE* tree = game->tree;
    TRANSFORM_COMP transform = TRANSFORM_COMP_DEFAULT;
    transform.position.y = 4.0f;
    const MESH_INSTANCE_COMP mesh = {.mesh = SCENE_BOX_MESH};
    const COMPONENT_VALUE values[] = {
        {tree->transform, &transform},
        {tree->mesh_instance, &mesh},
        {falling, 0},  // 0: everything is zero
    };
    const ENTITY_HANDLE box = yworld_spawn(tree->world, values, 3);
    // Below the scene, so that it goes when the scene goes.
    scene_tree_parent_set(tree, box, game->scene);
}

static void boxes_fall(GAME* game) {
    SCENE_TREE* tree = game->tree;
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {falling, tree->transform}});
    while (yquery_next(&query)) {
        FALLING* fallings = yquery_column(&query, falling);
        TRANSFORM_COMP* transforms = yquery_column(&query, tree->transform);
        for (u32 i = 0; i < query.count; ++i) {
            fallings[i].speed += 9.81f * game->delta_time;
            transforms[i].position.y -= fallings[i].speed * game->delta_time;
            // Fine inside the loop: it is removed when the loop is over.
            if (transforms[i].position.y < -10.0f) yworld_despawn(tree->world, query.entities[i]);
        }
        yquery_tag_add(&query, tree->dirty);
    }
}

static void lamp_switch(GAME* game) {
    SCENE_TREE* tree = game->tree;
    POINT_LIGHT_COMP* light = yworld_get(tree->world, lamp, tree->point_light);
    if (!light) return;  // The lamp is gone, or it doesn't shine.
    is_red = !is_red;
    light->color = is_red ? (Color){1.0f, 0.1f, 0.1f, 1.0f} : (Color){1.0f, 1.0f, 1.0f, 1.0f};
    yworld_add(tree->world, lamp, tree->dirty, 0);  // It was changed.
}

static b8 start(GAME* game) {
    is_red = false;
    lamp = entity_find(game, "Lamp");
    if (!entity_handle_is_valid(lamp)) PRINT_WARNING("The scene has no entity named Lamp.");
    return true;
}

static void update(GAME* game) {
    if (input_is_key_just_pressed(KEY_SPACE)) box_drop(game);
    if (input_is_key_just_pressed(KEY_L)) lamp_switch(game);
    if (input_is_key_just_pressed(KEY_E)) scene_file_load(game->tree, "res://scenes/enemy.y_scene", game->scene);
    boxes_fall(game);
}

GAME_LIB_EXPORT b8 my_game_create(GAME_LIB* out_library) {
    *out_library = (GAME_LIB){.api_version = GAME_LIB_API_VERSION, .types_register = types_register, .start = start, .update = update};
    return true;
}
```

## Refer to an entity

An `ENTITY_HANDLE` says which entity you mean. You can keep it. When the entity is gone, `yworld_get` returns 0 and nothing bad happens. So always look at what `yworld_get` returns.

The **pointer** from `yworld_get` is different: use it right away and don't keep it. It is wrong as soon as any entity or component is added or removed.

In a component, a field with `YPROPERTY_ENTITY_HANDLE` can be filled in the Inspector: choose the entity there, and you don't have to look for a name.

## Tell the engine what you changed

If you change one of the engine's components through a pointer, tell the engine. Otherwise you see nothing:

- For one entity: `yworld_add(tree->world, entity, tree->dirty, 0);`
- For all of a query's group: `yquery_tag_add(&query, tree->dirty);`

New entities, removed ones and other parents are noticed without it. Your own components never need it.

## Parents and children

- `scene_tree_parent_set(tree, entity, parent)` puts an entity below another one. It then moves with it.
- An entity's `position` counts from its parent. Where it is in the world is in `WORLD_TRANSFORM_COMP`, which is only for reading.
- Removing an entity removes everything below it.

## Change how things look

A material says which color something has, how rough it is and how light falls on it.

1. In the **Asset Browser**, right-click in a folder below **Assets**, and choose **New Material**. Type its name.
2. Change its color and other values in the **Inspector**. The ball at the top shows it at once.
3. Drag it from the Asset Browser onto something in the Viewport.
4. Press **Ctrl+S**. It saves the materials together with the scene.

You can also select something in the scene and open **Edit** below its material. Everything that uses this material changes. A material of the engine can't be changed: press **Copy to the Project** first.

## Change the whole picture

Fog, pale colors or lines as in a comic: a `PictureEffect` changes everything the camera sees, but not the UI.

1. Add an entity with a `PictureEffect`.
2. Choose its material, such as `picture_fog`. The engine's examples are in `assets/materials`, and their names start with `picture_`.
3. To switch it from code, get its component with `yworld_get(tree->world, entity, tree->picture_effect)` and change `is_active`. It works right away, without `tree->dirty`.

If there are several, those with a lower `order` come first. How to write one is at the top of `engine/src/renderer/material_shader.h`.

## Write on a sign

1. Press **+** in the Scene Tree and choose **Text**.
2. In the Inspector, write your words in `text`. `size` is how high a line is, in meters. With a `width`, longer lines go on in the next one.
3. The letters look along the blue arrow. Put them a little in front of the board, 1 cm is enough.

No light falls on a Text, so it can be read in the dark. A color above 1 glows. Languages whose letters are joined or that go from right to left, such as Arabic, aren't possible yet.

To change it from code, write to `text` of its component and tell the engine with `tree->dirty`, as [above](#tell-the-engine-what-you-changed).

## Switch something on when somebody comes

Light in a room, fog in a valley, or a whole room that nobody sees from elsewhere: an [AreaSwitch](reference/components/AreaSwitch.md) does it without code.

1. Add an **Empty** with a **TriggerArea**, a **Collider** as large as the area, and an **AreaSwitch**.
2. In `on_inside`, choose what is only on while somebody is in the area. In `off_inside`, choose what is off then.

Everything below the chosen entity is switched too. What is off isn't drawn, gives no light, changes no picture and plays no animation. That also makes a large scene faster. Its bodies still stand, fall and collide, and its sounds are still heard.

- **Somebody** is an entity with a CharacterController. If the scene has none, everything is on.
- **In the editor** everything is on, so that you can work on it. Only a PictureEffect waits until the editor's camera is in its area.
- An entity can switch itself: the TriggerArea of what is off still works.
- From code: `scene_tree_off_set(tree, entity, true)`.

For a dark room in a bright scene, switch between two skies: one with `brightness` 1 and one with 0.03, with the same pictures. The sun belongs to the bright one. If the pictures are different ones, loading them takes a moment.

## Scenes in scenes

An enemy, a tree or a room is best a scene of its own. You build it once and use it often.

1. Build it in the editor from some entities, with one of them on top.
2. Right-click the one on top and choose **Save as Scene...** Give it the name `enemy`, in the folder `scenes`.
3. In code, `scene_file_load` adds it, as often as you like. It returns the entity on top, or an invalid one if the file can't be read. The Console then says why.

What is changed in the scene's file is changed in every copy.

## Light for a scene that has none

An enemy or a room has no sun of its own: the level has one. So that it isn't dark when you open it by itself, give its first entity the component `Surroundings`, and choose a scene with a sun and a sky, such as `scenes/examples/daylight.y_scene`. You see it in the editor and when you play this scene. When the scene is inside another one, it does nothing.

## Scenes to learn from

`assets/scenes/examples` in the engine's folder has a small scene for each topic. Open one in the editor, change it, and press Play:

| Scene | What it shows |
|---|---|
| `metal_roughness` | Smooth and rough, plastic and metal, stones with textures |
| `cutout_glow` | A fence with holes, and things that shine |
| `looks` | The same duck, realistic, as a cartoon, and in a look of its own |
| `outlines` | Lines around things |
| `flags` | Shaders that move their vertices |
| `picture_effects` | Fog, the lines of a comic (`ink`, switched off), colors and the edge of a lens, each between two gates |
| `lights` | 64 lamps of four colors |
| `shadows` | Posts, a corner, and things that float |
| `sky` | What the sky does to mirrors, plastic and something white |
| `animated_characters` | Animals and a character with an `Animator`, and steps that are heard |
| `physics` | A ball, dominoes, things that bounce, and a tower |
| `sound` | Three sounds that come from somewhere |
| `character_course` | Stairs, slopes and moving platforms for a player |

**All of them in one walk:** `assets/scenes/fair.y_scene` is a hall with four rooms, and every example is a stand with a sign that names its file. Open it and press Play, or start it with `zig build run -- --fair`. It is made of the example scenes, so a change to one of them is also seen there. It also shows how signs, a dark room and rooms that are switched off are made.

`character_course` and the fair need code: `Player` and `Mover` in `testbed_lib/src` are components of that project, not of the engine. Build it first with `zig build -Doptimize=ReleaseFast`.

More: [The running scene](reference/scene-tree.md), [Entities and components](reference/world.md), [The engine's components in code](reference/components-in-code.md) and [Scene files](reference/scene-files.md).

Next: [Physics](physics.md).
