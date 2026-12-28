#pragma once
// Makes AreaSwitch work, beside a scene tree and its physics: entities are on or off, depending on who is in an area. A running
// game does it by itself (core/game_run.h). In the editor everything is on, except for effects over the whole picture: those are on
// while its camera is in the area.

#include "scene_tree.h"

struct SCENE_PHYSICS;

/** @brief More than these in a scene are left out, with a warning. */
#define SCENE_SWITCHES_MAX 256

/** @brief After scene_physics_update and before scene_tree_update. @param physics Of the tree. 0: does nothing. */
YAPI void scene_switches_update(SCENE_TREE* tree, const struct SCENE_PHYSICS* physics);
/** @brief For an editor, in place of the other one: only switches entities with a PictureEffect, by who looks, and without physics. */
YAPI void scene_switches_effects_update(SCENE_TREE* tree, Vector3 eye);
