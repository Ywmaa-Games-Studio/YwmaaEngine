#pragma once
// A small level builder for the lights of the running scene. It shows how a program uses the editor's Scene Tree and Inspector
// without the editor (edit_context.h): only lights are shown and made, there is a button and a slider of its own, and undo.

#include <defines.h>
#include <math/math_types.h>

#ifdef YUI_YWMAA
#include <panel_inspector.h>
#include <panel_scene_tree.h>

struct Camera;

typedef struct LEVEL_BUILDER_STATE {
    b8 open, initialized;
    Vector2 position, size;
    EDIT_CONTEXT edit;
    PANEL_SCENE_TREE_STATE lights;
    PANEL_INSPECTOR_STATE inspector;
    struct Camera* camera;
} LEVEL_BUILDER_STATE;

/** @brief Every frame. @param tree What the game shows now, or 0. @param camera Goes to a light when its button is pressed. Can be 0. */
void game_level_builder_build(LEVEL_BUILDER_STATE* state, SCENE_TREE* tree, struct Camera* camera);
/** @brief Before the tree goes, or something else edits it. */
void game_level_builder_scene_detach(LEVEL_BUILDER_STATE* state);
void game_level_builder_destroy(LEVEL_BUILDER_STATE* state);
#endif  // YUI_YWMAA
