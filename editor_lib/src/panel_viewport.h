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

/** @brief What the camera turns around. */
typedef enum E_VIEWPORT_TURN {
    VIEWPORT_TURN_POINTER = 0,  // what is under the pointer, otherwise the middle of the view
    VIEWPORT_TURN_SELECTION,    // the same without a selection
    VIEWPORT_TURN_MIDDLE,
    VIEWPORT_TURN_COUNT
} E_VIEWPORT_TURN;

/** @brief Kept per project. */
typedef struct VIEWPORT_CAMERA_SETTINGS {
    f32 fov_degrees, near_clip, far_clip;
    f32 smoothness;  // of flying: seconds until it has most of its speed. 0: at once
    E_VIEWPORT_TURN turns_around;
    b8 zooms_to_middle;     // in place of the pointer
    b8 jumps;               // to another view, without a way there
    b8 keeps_perspective;   // from the front, the right and above, too
    b8 hides_camera_picture;
} VIEWPORT_CAMERA_SETTINGS;

/** @brief Where the camera is, as with a normal lens. */
typedef struct VIEWPORT_PLACE {
    Vector3 target;
    f32 yaw, pitch, distance;
    b8 is_orthographic;
} VIEWPORT_PLACE;

#define VIEWPORT_KEPT_COUNT 9
/** @brief A view of a scene that was kept with Ctrl and a digit. */
typedef struct VIEWPORT_KEPT {
    u64 scene;  // hash of its path
    u32 number;
    VIEWPORT_PLACE place;
} VIEWPORT_KEPT;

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
    // Parallel lines stay parallel: a very long lens from very far away, so everything that knows cameras works. `distance` is
    // that long, too.
    b8 is_orthographic;
    b8 is_from_axis;  // it came with a view from the front or the like, and goes when the camera turns
    VIEWPORT_CAMERA_SETTINGS settings;
    u64 settings_project;  // hash of its folder. 0: none is loaded
    char settings_saved[128];
    VIEWPORT_KEPT* kept;   // darray

    Vector3 velocity;
    f32 speed_shown;  // seconds that it still is
    b8 has_pivot;     // of the drag that turns
    Vector3 pivot;
    struct {
        b8 is_on;
        f32 time;
        VIEWPORT_PLACE from, to;
    } way;
    Vector2 menu_anchor;

    // A camera of the scene.
    ENTITY_HANDLE looked_through;  // steered with the view
    VIEWPORT_PLACE own_place;      // to come back to
    b8 own_is_from_axis;
    Vector3 looked_position, looked_rotation;  // what it was set to, to see what changed
    u32 steer_count;                           // one step to undo for each time
    struct CAMERA_TEXTURE* small_texture;
    Camera small_camera;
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
/** @brief The camera's place with a normal lens, also if the view is orthographic or another camera's. */
VIEWPORT_PLACE panel_viewport_place_get(const PANEL_VIEWPORT_STATE* state);
void panel_viewport_place_set(PANEL_VIEWPORT_STATE* state, const VIEWPORT_PLACE* place);
/** @brief The camera that it stands for. */
Camera panel_viewport_place_camera(const PANEL_VIEWPORT_STATE* state, const VIEWPORT_PLACE* place);
void panel_viewport_orthographic_set(PANEL_VIEWPORT_STATE* state, b8 is_orthographic);
/** @brief Keeps this view for the scene, 1 to VIEWPORT_KEPT_COUNT, and goes back to it. */
void panel_viewport_view_keep(struct EDITOR* editor, u32 number);
b8 panel_viewport_view_go(struct EDITOR* editor, u32 number);
/** @brief Looks through a camera of the scene, and steers it with the view, with steps to undo. INVALID: back to the own view. */
b8 panel_viewport_look_through(struct EDITOR* editor, ENTITY_HANDLE camera);
/** @brief The selected camera or a new one gets this view. */
b8 panel_viewport_camera_put(struct EDITOR* editor, b8 is_new);
/** @brief The selected camera, or the active one of the scene. */
ENTITY_HANDLE panel_viewport_scene_camera_get(const struct EDITOR* editor);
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
