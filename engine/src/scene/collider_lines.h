#pragma once
// Shows Colliders with debug lines (renderer/debug_lines.h) in a tree that has no physics, such as in the editor. What a running
// game's bodies look like: physics/yphysics_debug.h.

#include "renderer/debug_lines.h"
#include "scene_tree.h"

typedef struct COLLIDER_LINES COLLIDER_LINES;

/** @brief 0 if there is no memory. */
YAPI COLLIDER_LINES* collider_lines_create(void);
YAPI void collider_lines_destroy(COLLIDER_LINES* lines);
/** @brief Before the first one of a frame. Shapes that weren't drawn in the last frame are forgotten. */
YAPI void collider_lines_begin(COLLIDER_LINES* lines);
/** @brief The entity's own Collider or CharacterController, exactly as it would collide. Draws nothing if it has none, or with -Dphysics=none. */
YAPI void collider_lines_draw(COLLIDER_LINES* lines, const SCENE_TREE* tree, ENTITY_HANDLE entity, const DEBUG_LINE_STYLE* style);
/** @brief Whether its Collider belongs to a TriggerArea. */
YAPI b8 collider_lines_is_area(const SCENE_TREE* tree, ENTITY_HANDLE entity);
