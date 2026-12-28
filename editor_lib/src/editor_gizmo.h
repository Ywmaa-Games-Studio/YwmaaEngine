#pragma once
// Handles in the world to move, turn and scale the selected entities. They are debug lines (renderer/debug_lines.h), so they
// look the same in the editor's viewport and in a game's own view. One drag is one step for undo.

#include <defines.h>
#include <math/math_types.h>
#include <scene/scene_tree.h>

#include "editor_points.h"

struct Camera;
struct EDITOR;

typedef enum E_EDITOR_TOOL {
    EDITOR_TOOL_SELECT = 0,
    EDITOR_TOOL_MOVE,
    EDITOR_TOOL_ROTATE,
    EDITOR_TOOL_SCALE,
    EDITOR_TOOL_COUNT
} E_EDITOR_TOOL;

typedef enum E_GIZMO_HANDLE {
    GIZMO_HANDLE_NONE = 0,
    GIZMO_HANDLE_X,
    GIZMO_HANDLE_Y,
    GIZMO_HANDLE_Z,
    GIZMO_HANDLE_YZ,  // the plane without x, only for moving
    GIZMO_HANDLE_ZX,
    GIZMO_HANDLE_XY,
    GIZMO_HANDLE_ALL  // moves along the screen, turns around the view, scales evenly
} E_GIZMO_HANDLE;

/** @brief What a camera sees, for converting between the world and a picture. */
typedef struct EDITOR_VIEW {
    Vector3 position, forward, right, up;
    f32 near_clip;
    f32 half_height;  // of the picture, at distance 1
    Vector2 size;     // of the picture, in pixels
} EDITOR_VIEW;

/** @brief In pixels of the picture. */
typedef struct EDITOR_GIZMO_INPUT {
    Vector2 pointer;
    b8 is_over;  // the pointer is over the picture, and nothing is in front of it
    b8 is_pressed;  // it went down in this frame
    b8 is_down;
    b8 is_cancelled;
    b8 is_confirmed;  // only for a quick action, which has no button that is let go
    b8 is_slow;       // the same: a tenth of the pointer's way
    b8 inverts_snap;
    f32 ui_scale;  // pixels per UI unit
} EDITOR_GIZMO_INPUT;

/** @brief An entity that is changed, as it was before. */
typedef struct EDITOR_GIZMO_ITEM {
    ENTITY_HANDLE entity;
    TRANSFORM_COMP start;
    Vector3 world;        // its position
    Matrice4 to_parent;   // from the world
} EDITOR_GIZMO_ITEM;

typedef struct EDITOR_GIZMO {
    // Settings.
    E_EDITOR_TOOL tool;
    b8 is_local;
    b8 is_snapping;
    f32 snap_move, snap_degrees, snap_scale;

    // A point of a component that was clicked: it is moved in place of the entity, with every tool.
    EDITOR_POINT_ID point;
    Vector3 point_start;         // its value, while dragging
    EDITOR_POINT_ID hovered_point;
    b8 is_home_hovered;          // the entity's own place, which takes the gizmo back

    E_GIZMO_HANDLE hovered;
    E_GIZMO_HANDLE dragged;
    b8 waits_for_release;  // after a cancelled drag
    char text[64];         // how far, while dragging

    // While dragging. The items stay allocated.
    EDITOR_GIZMO_ITEM* items;
    u32 item_count;
    u32 item_capacity;
    Vector3 pivot;       // where it started
    Vector3 pivot_now;
    Vector3 axes[3];
    Vector2 start_pointer;
    Vector3 start_point;  // on the plane or the axis
    f32 start_distance;   // along the axis
    b8 is_edge_on;        // the ring is seen from the side: the pointer's way along it counts
    Vector2 edge_direction;
    f32 edge_radius;
    f32 last_angle, angle;

    // A quick action: the selection follows the pointer without a handle or a button.
    b8 is_quick;
    b8 is_in_step;               // it belongs to a step for undo that began before, such as duplicating
    b8 is_quick_local;           // which of the axes are in use
    E_EDITOR_TOOL tool_before;
    Vector3 quick_axes[2][3];    // the world's and the entity's own ones
    Vector2 quick_center;        // the pivot in the picture
    Vector2 quick_last;          // the pointer
    Vector2 quick_way;           // of the pointer since the start
    char typed[16];              // a number instead of the pointer
} EDITOR_GIZMO;

EDITOR_VIEW editor_view_create(const struct Camera* camera, Vector2 size);
/** @brief False behind the camera. */
b8 editor_view_project(const EDITOR_VIEW* view, Vector3 world, Vector2* out_point);
/** @brief Normalized. It starts at the camera. */
Vector3 editor_view_ray(const EDITOR_VIEW* view, Vector2 point);
/** @brief How long something is in the world that is as long as this in the picture, at a point's distance. */
f32 editor_view_length(const EDITOR_VIEW* view, Vector3 world, f32 pixels);

void editor_gizmo_init(EDITOR_GIZMO* gizmo);
void editor_gizmo_destroy(EDITOR_GIZMO* gizmo);
/** @brief Moves, turns or scales the selection. @return Whether the pointer is the gizmo's, so that nothing else may use it. */
b8 editor_gizmo_update(struct EDITOR* editor, const EDITOR_VIEW* view, const EDITOR_GIZMO_INPUT* input);
/** @brief The gizmo is the entity's again, and not that of one of its points. */
void editor_gizmo_point_leave(EDITOR_GIZMO* gizmo);
void editor_gizmo_draw(struct EDITOR* editor, const EDITOR_VIEW* view, f32 ui_scale);
/** @brief Ends a drag as if the button had been let go, before something else changes the scene. */
void editor_gizmo_finish(struct EDITOR* editor);

/**
 * @brief Starts to move, turn or scale the selection with the pointer, as Blender does with G, R and S. editor_gizmo_update goes
 * on with it until it is confirmed or cancelled. While one runs, another tool takes its place.
 * @param is_in_step A group of the journal is open that it belongs to. It is ended with the action, also if that is cancelled
 * or can't start.
 */
b8 editor_gizmo_quick_begin(struct EDITOR* editor, const EDITOR_VIEW* view, E_EDITOR_TOOL tool, Vector2 pointer, b8 is_in_step);
/** @brief Only along an axis (X to Z) or in a plane (YZ to XY). The same again: the entity's own axis or the world's, then none. */
void editor_gizmo_quick_axis(struct EDITOR* editor, E_GIZMO_HANDLE handle);
/** @brief A digit, '.', ',' or '-' (turns the sign around), or '\b' to delete the last one. */
void editor_gizmo_quick_type(struct EDITOR* editor, u32 codepoint);
static inline b8 editor_gizmo_is_dragging(const EDITOR_GIZMO* gizmo) { return gizmo->dragged != GIZMO_HANDLE_NONE; }
/** @brief Moves the selection in the world. Again and again is one step for undo. */
b8 editor_gizmo_nudge(struct EDITOR* editor, Vector3 distance);
