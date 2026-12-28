#pragma once
// The scene, seen by a camera of the editor's own, with everything to work in it: flying around, picking, handles
// (editor_gizmo.h), a grid, and signs for what can't be seen otherwise, such as lights and cameras. Inside a game the same works
// in the game's own view, without the pane, the grid and the camera.

#include "edit_context.h"
#include "editor_assets.h"
#include "editor_gizmo.h"

#include <core/clock.h>
#include <renderer/camera.h>

struct CAMERA_TEXTURE;
struct RENDER_SCENE;

typedef enum E_VIEWPORT_DRAG {
    VIEWPORT_DRAG_NONE = 0,
    VIEWPORT_DRAG_FLY,
    VIEWPORT_DRAG_ORBIT,
    VIEWPORT_DRAG_PAN
} E_VIEWPORT_DRAG;

typedef struct PANEL_VIEWPORT_STATE {
    struct RENDER_SCENE* render_scene;
    Camera* game_camera;  // inside a game, 0 otherwise

    struct CAMERA_TEXTURE* texture;
    struct COLLIDER_LINES* collider_lines;  // 0 until something with a Collider is selected
    Camera camera;
    f32 distance;   // to the point that the camera turns around
    f32 fly_speed;  // units per second
    b8 has_view;    // whether it was loaded or chosen for this scene
    char view_saved[256];
    b8 hides_grid;

    E_VIEWPORT_DRAG drag;
    b8 drag_ended;  // since the view was saved
    native_clock clock;
    b8 was_down;
    b8 can_click;  // the press can still become a click
    Vector2 press_point;

    // The menu of Shift+A.
    Vector2 add_anchor;
    EDITOR_PLACE add_place;

    u32 pick_request;  // 0: none
    b8 pick_adds;

    // This frame's picture.
    b8 is_shown;
    f32 ui_scale;
    EDITOR_VIEW view;
} PANEL_VIEWPORT_STATE;

void panel_viewport_init(PANEL_VIEWPORT_STATE* state, struct RENDER_SCENE* render_scene, Camera* game_camera);
void panel_viewport_destroy(PANEL_VIEWPORT_STATE* state);
/** @brief Before the scene is closed. */
void panel_viewport_scene_close(struct EDITOR* editor);

/** @brief The pane. */
void panel_viewport_build(struct EDITOR* editor);
/** @brief The same for a game's own view, before the editor's panel. */
void panel_viewport_game_build(struct EDITOR* editor);
/** @brief Puts a new entity where the pointer was, on a surface or above it, as one step to undo. */
ENTITY_HANDLE panel_viewport_create(struct EDITOR* editor, E_EDIT_PRESET preset, const EDITOR_PLACE* place);
/** @brief Takes assets that are dropped on the game's view, after all panels, which are in front of it. */
void panel_viewport_game_drop_update(struct EDITOR* editor);
/** @brief The buttons for the tools, a row. */
void panel_viewport_tools_build(struct EDITOR* editor);
/** @brief Adds the lines of this frame, after the scene tree's update. */
void panel_viewport_draw(struct EDITOR* editor);

/** @brief Looks at the selection, or at everything if nothing is selected. */
void panel_viewport_focus(struct EDITOR* editor);
/** @brief Turns the camera by radians around the point it looks at. */
void panel_viewport_orbit(PANEL_VIEWPORT_STATE* state, f32 yaw, f32 pitch);
/** @brief Looks along an axis at the same point, with radians as in Camera.euler_rotation. */
void panel_viewport_look(PANEL_VIEWPORT_STATE* state, f32 yaw, f32 pitch);
/** @brief Goes nearer (above 1) or farther. */
void panel_viewport_zoom(PANEL_VIEWPORT_STATE* state, f32 factor);

/** @brief While a quick action runs (editor_gizmo_quick_begin), all of the window is for it. After everything else. */
void panel_viewport_quick_cover_build(struct EDITOR* editor);

/** @brief All but the scene's first entity. */
void panel_viewport_select_all(struct EDITOR* editor);
/** @brief The meshes of the selection with everything below it. */
b8 panel_viewport_hide_selected(struct EDITOR* editor);
b8 panel_viewport_show_all(struct EDITOR* editor);
/** @brief Position, rotation or size as a new entity has them. */
b8 panel_viewport_reset(struct EDITOR* editor, E_EDITOR_TOOL tool);

/** @brief For .ywmaa/local.cfg. */
void panel_viewport_view_write(const struct EDITOR* editor, char out_text[256]);
b8 panel_viewport_view_read(struct EDITOR* editor, const char* text);
