#pragma once
// The camera of the viewport: how it flies, turns and zooms, what its menu can change, views to come back to, and the scene's own
// cameras. For panel_viewport.c; what other parts of the editor need is in panel_viewport.h.

#include "panel_viewport.h"

#ifdef YUI_YWMAA
struct UI_BOX;

/** @brief Of the camera that is used: the game's, or the editor's own. */
Camera* viewport_camera_get(PANEL_VIEWPORT_STATE* state);
/** @brief Everything about the camera as in a new scene. The settings stay. */
void viewport_camera_reset(PANEL_VIEWPORT_STATE* state);
/** @brief Before another scene is shown: nothing goes on moving, and the view is the editor's own again. */
void viewport_camera_stop(PANEL_VIEWPORT_STATE* state);
/** @brief What is kept per project, once for each. */
void viewport_camera_settings_load(struct EDITOR* editor);

/** @brief Turns around the middle of these. @param has_any False: around what it looks at. */
void viewport_camera_goal_set(PANEL_VIEWPORT_STATE* state, Vector3 center, f32 radius);
/** @brief Before the picture's input: goes on with what moves, and takes the place of the scene's camera that it looks through. */
void viewport_camera_begin(struct EDITOR* editor, f32 seconds);
/** @brief After it: the same for that camera, as a step to undo. And its lens. */
void viewport_camera_end(struct EDITOR* editor);

/** @brief When a drag begins. @param pointer In pixels of the picture. */
void viewport_camera_drag_begin(struct EDITOR* editor, Vector2 pointer);
/** @brief While it goes on, by pixels. */
void viewport_camera_drag(PANEL_VIEWPORT_STATE* state, Vector2 moved);
/** @brief Flying by the keys. In every frame, because it doesn't stop at once. */
void viewport_camera_fly(PANEL_VIEWPORT_STATE* state, f32 seconds);
/** @brief The wheel, over a point of the picture. */
void viewport_camera_zoom_at(PANEL_VIEWPORT_STATE* state, f32 factor, Vector2 pointer);
/** @brief The wheel while flying: the speed is shown for a moment. */
void viewport_camera_speed_change(PANEL_VIEWPORT_STATE* state, f32 factor);
/** @brief All its keys but F. @returns True if one was pressed. */
b8 viewport_camera_keys(struct EDITOR* editor);

/** @brief The button in the row of tools, with its menu. */
void viewport_camera_menu_build(struct EDITOR* editor);
/** @brief Over the picture: the ball with the axes, what is looked at, the speed, and the picture of the selected camera. */
void viewport_camera_overlay_build(struct EDITOR* editor, const struct UI_BOX* picture);
#endif
