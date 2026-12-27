#pragma once
// What is around a scene that is opened by itself: the light and the sky of another scene, as its first entity's
// Surroundings says. An enemy or a lamp needs none of its own then, and looks good in the editor and when it is played alone.
//
//     SCENE_SURROUNDINGS surroundings = {0};
//     // Every frame, after scene_tree_update.
//     scene_surroundings_update(&surroundings, tree, scene, render_scene);
//     ...
//     scene_surroundings_destroy(&surroundings);  // before the render scene
//
// - They are in a tree of their own, so the game doesn't find them, nobody can select them, and they aren't saved. They are only
//   drawn: nothing in them collides, sounds or moves.
// - A sun or a sky of the scene itself counts in place of theirs.
// - A Surroundings anywhere else, such as in a scene that is put into another one, does nothing.

#include "scene_tree.h"

/** @brief Starts with zeros. */
typedef struct SCENE_SURROUNDINGS {
    SCENE_TREE* tree;  // 0: there are none
    ASSET_ID shown;    // also if it couldn't be loaded, so that it is only tried once
    b8 has_sun, has_sky;  // the scene itself
} SCENE_SURROUNDINGS;

/** @brief Loads them, or others if the Surroundings of `root` changed. Costs next to nothing if not. @param render_scene Where the scene is drawn. 0: nothing is loaded. */
YAPI void scene_surroundings_update(SCENE_SURROUNDINGS* surroundings, const SCENE_TREE* scene, ENTITY_HANDLE root, struct RENDER_SCENE* render_scene);
/** @brief Can be called twice. The next update loads them again, also if only their file changed. */
YAPI void scene_surroundings_destroy(SCENE_SURROUNDINGS* surroundings);
