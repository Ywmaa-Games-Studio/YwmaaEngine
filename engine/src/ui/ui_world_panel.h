#pragma once
// UIs in the 3D world (UISystem.md, M6): a panel is one more instance of a UI plugin that is drawn to a
// picture, which the renderer shows on a rectangle in the scene. It works with and without a headset: XR
// controllers point at panels with rays, and so do the mouse and fingers wherever no UI on the screen is.
//
// Create a panel once with ui_host_panel_load (systems/ui_host_system.h), or from an interface with
// ui_world_panel_create. Then build it each frame, between the host's frame_begin and frame_end:
//
//     if (ui_world_panel_begin(panel)) {
//         if (gui_button("Open the door")) door_open();  // or the UI's own functions
//         ui_world_panel_end(panel);
//     }
//
// The picture is only drawn again when what the panel shows has changed. A panel that isn't built keeps its
// picture, so panels that are far away can be built less often. While it isn't built it can't be used.
//
// Engine-free, like the host. Limits: a ray hits a panel also through a wall, and transparent things in front
// of a panel are drawn behind it.

#include "ui_host.h"

typedef struct UI_WORLD_PANEL_CONFIG {
    u32 width, height;    // of the picture, in pixels
    f32 scale;            // pixels per UI unit; 0: 1
    f32 world_width;      // in world units, which are metres in XR; the height follows from the picture's
    Vector3 position;     // of the centre, in the world
    // Its front looks along +Z turned by this, and up is +Y, as in OpenXR. All 0: not turned.
    Quaternion orientation;
    // In a headset, hand the picture to the system as a layer of its own: sharper, but always in front of the scene and
    // of panels without a layer. It is drawn like the others where that isn't possible. See ui_world_panel_xr_layer_set.
    b8 xr_layer;
} UI_WORLD_PANEL_CONFIG;

typedef struct UI_WORLD_PANEL {
    UI_HOST_PLUGIN entry;
    UI_WORLD_PANEL_CONFIG config;
    b8 hidden;
    b8 building;
    b8 built;             // this frame
    b8 shown;             // it has a picture
    f32 waiting_time;     // seconds since it was last built
    u32 outer_gui_target_depth, outer_gui_window_depth;
    // This frame's pointers that are on it or pressed on it, in pixels of the picture.
    UI_POINTER pointers[UI_MAX_POINTERS];
    u32 pointer_count;
    // What to draw into the picture.
    u64 content_hash;
    b8 redraw;            // also if nothing changed
    b8 dirty;             // drawing waits to be drawn
    UI_DRAW_DATA drawing; // a copy
    void* drawing_memory;
    void* picture;        // the renderer's
} UI_WORLD_PANEL;

// Starts an instance of the plugin. 0 if it can't. plugin_config is the plugin's own config struct, or 0.
YAPI UI_WORLD_PANEL* ui_world_panel_create(const UI_PLUGIN* plugin, const UI_WORLD_PANEL_CONFIG* config, const void* plugin_config);
// Not while it is being built.
YAPI void ui_world_panel_destroy(UI_WORLD_PANEL* panel);

// False: don't build it and don't call ui_world_panel_end. Panels can't be built inside each other.
YAPI b8 ui_world_panel_begin(UI_WORLD_PANEL* panel);
YAPI void ui_world_panel_end(UI_WORLD_PANEL* panel);

YAPI void ui_world_panel_place(UI_WORLD_PANEL* panel, Vector3 position, Quaternion orientation);
// A hidden panel isn't built, drawn or hit.
YAPI void ui_world_panel_show(UI_WORLD_PANEL* panel, b8 show);
// UI_WORLD_PANEL_CONFIG.xr_layer, at any time.
YAPI void ui_world_panel_xr_layer_set(UI_WORLD_PANEL* panel, b8 xr_layer);
// Draws the picture again at the next ui_world_panel_end although nothing seems to have changed, such as when an image in
// the panel has other pixels.
YAPI void ui_world_panel_redraw(UI_WORLD_PANEL* panel);

YAPI f32 ui_world_panel_height(const UI_WORLD_PANEL* panel);
// Where a ray meets the front of the panel's plane, in pixels of the picture, also outside of it. distance is in
// units of the ray's direction. False if it doesn't.
YAPI b8 ui_world_panel_ray_point(const UI_WORLD_PANEL* panel, const UI_RAY* ray, Vector2* out_point, f32* out_distance);
// The world position of a point of the picture.
YAPI Vector3 ui_world_panel_point(const UI_WORLD_PANEL* panel, Vector2 point);

// For the renderer: a rectangle in the world, given by its centre and the directions of its right and up, as a pose in
// the space that to_space leads to. Its front looks along +Z of the orientation.
YAPI void ui_world_rectangle_pose(Vector3 centre, Vector3 right, Vector3 up, const Matrice4* to_space, Vector3* out_position, Quaternion* out_orientation);
// For the renderer: call it once the copy in drawing is in the picture.
YAPI void ui_world_panel_drawn(UI_WORLD_PANEL* panel);
