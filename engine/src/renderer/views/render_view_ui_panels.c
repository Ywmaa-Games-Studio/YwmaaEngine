#include "render_view_ui_panels.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "math/ymath.h"
#include "renderer/renderer_frontend.h"
#include "systems/resource_system.h"
#include "systems/shader_system.h"
#include "systems/texture_system.h"
#include "ui/ui_host.h"

#define SHADER_NAME "shader.builtin.uipanel"
#define PICTURE_ID_FIRST 0x7C000000u  // the renderer's own textures have IDs that the texture system never gives
#define DEPTH_ID_FIRST 0x7B000000u
#define PICTURE_MAX_SIZE 8192
#define POINTER_CELL 64  // of the pointers' picture, in pixels
#define POINTER_RIM 1.35f  // as in uipanel_shader.wgsl
#define BEAM_WIDTH 0.004f

// UI_WORLD_PANEL.picture
typedef struct PANEL_PICTURE {
    TEXTURE texture;
    TEXTURE_MAP map;
    RENDER_TARGET target;
    RENDER_VIEW_UI_PANELS* owner;
    u32 instance_id;   // of the shader that shows it
    u64 frame_number;  // last frame its instance was applied
    b8 drawn;
    //START Its copy in a layer of the headset's compositor
    b8 has_layer, layer_refused;
    b8 layer_outdated;
    u32 layer;
    u64 layer_frame;  // UI_HOST.frame_count when it was last shown in it
    //END Its copy in a layer of the headset's compositor
} PANEL_PICTURE;

// A rectangle in the world, as in uipanel_shader.wgsl.
typedef struct PANEL_UNIFORM {
    Matrice4 model;       // from -0.5..0.5
    Vector4 size;         // of the picture in pixels, z: 1 for a beam
    Vector4 pointers[2];  // on the picture, z: radius (0: none), w: 1 when pressed
    Vector4 color;        // of a beam and the pointers
} PANEL_UNIFORM;

static const Vector4 pointer_color = {{{0.35f, 0.65f, 1.0f, 1.0f}}};

//START Placement
static Matrice4 rectangle_matrix(Vector3 centre, Vector3 right, Vector3 up) {
    Vector3 normal = Vector3_normalized(Vector3_cross(right, up));
    Matrice4 model = Matrice4_identity();
    for (u32 i = 0; i < 3; ++i) {
        model.data[i] = right.elements[i];
        model.data[4 + i] = up.elements[i];
        model.data[8 + i] = normal.elements[i];
        model.data[12 + i] = centre.elements[i];
    }
    return model;
}

static Matrice4 panel_matrix(const UI_WORLD_PANEL* panel) {
    f32 width = (f32)panel->config.width, height = (f32)panel->config.height;
    Vector3 corner = ui_world_panel_point(panel, (Vector2){{{0.0f, height}}});
    Vector3 right = Vector3_sub(ui_world_panel_point(panel, (Vector2){{{width, height}}}), corner);
    Vector3 up = Vector3_sub(ui_world_panel_point(panel, (Vector2){{{0.0f, 0.0f}}}), corner);
    return rectangle_matrix(panel->config.position, right, up);
}

static Vector3 eyes_middle(const RENDER_EYES* eyes) {
    Vector3 sum = Vector3_zero();
    for (u32 i = 0; i < eyes->count; ++i) {
        sum = Vector3_add(sum, (Vector3){{{eyes->positions[i].x, eyes->positions[i].y, eyes->positions[i].z}}});
    }
    return Vector3_multiply_scalar(sum, 1.0f / (f32)eyes->count);
}

static b8 panel_visible_from(const UI_WORLD_PANEL* panel, Vector3 eye, const Matrice4* view_projection) {
    f32 width = (f32)panel->config.width, height = (f32)panel->config.height;
    Vector2 corners[4] = {{{{0.0f, 0.0f}}}, {{{width, 0.0f}}}, {{{0.0f, height}}}, {{{width, height}}}};
    Vector3 points[4];
    u32 outside[5] = {0};  // of the left, right, bottom, top and near planes
    for (u32 i = 0; i < 4; ++i) {
        points[i] = ui_world_panel_point(panel, corners[i]);
        Vector4 clip = Vector4_multiply_Matrice4((Vector4){{{points[i].x, points[i].y, points[i].z, 1.0f}}}, *view_projection);
        outside[0] += clip.x < -clip.w;
        outside[1] += clip.x > clip.w;
        outside[2] += clip.y < -clip.w;
        outside[3] += clip.y > clip.w;
        outside[4] += clip.w <= 0.0f;
    }
    for (u32 i = 0; i < 5; ++i) {
        if (outside[i] == 4) return false;
    }
    // Only its front is shown.
    Vector3 front = Vector3_cross(Vector3_sub(points[1], points[0]), Vector3_sub(points[0], points[2]));
    return Vector3_dot(front, Vector3_sub(eye, points[0])) > 0.0f;
}

static b8 panel_visible(const UI_WORLD_PANEL* panel, const RENDER_EYES* eyes) {
    if (panel->hidden || !panel->shown) return false;
    for (u32 i = 0; i < eyes->count; ++i) {
        Matrice4 view_projection = Matrice4_multiply(eyes->views[i], eyes->projections[i]);
        Vector3 eye = {{{eyes->positions[i].x, eyes->positions[i].y, eyes->positions[i].z}}};
        if (panel_visible_from(panel, eye, &view_projection)) return true;
    }
    return false;
}

// If it was in a layer in the last frame, or already is in this one, it will be: then the eyes don't show it.
static b8 panel_layer_expected(const UI_HOST* host, const UI_WORLD_PANEL* panel) {
    const PANEL_PICTURE* picture = panel->picture;
    return panel->config.xr_layer && picture && picture->has_layer && picture->layer_frame != INVALID_ID_U64 && picture->layer_frame + 1 >= host->frame_count;
}

b8 render_view_ui_panels_visible(const RENDER_EYES* eyes) {
    const UI_HOST* host = ui_host_get_current();
    if (!host || !host->panel_count) return false;
    for (u32 i = 0; i < host->panel_count; ++i) {
        if (!panel_layer_expected(host, host->panels[i]) && panel_visible(host->panels[i], eyes)) return true;
    }
    return false;
}
//END Placement

//START Pictures
void render_view_ui_panel_picture_destroy(UI_WORLD_PANEL* panel) {
    PANEL_PICTURE* picture = panel->picture;
    if (!picture) return;
    panel->picture = 0;
    for (u32 i = 0; i < picture->owner->visible_count; ++i) {
        if (picture->owner->visible[i] == panel) picture->owner->visible_count = 0;
    }
    if (picture->has_layer) renderer_xr_layer_destroy(picture->layer);
    renderer_shader_instance_resources_release(picture->owner->shader, picture->instance_id);
    renderer_texture_map_resources_release(&picture->map);
    renderer_render_target_destroy(&picture->target, true);
    renderer_texture_destroy(&picture->texture);
    yfree(picture);
}

static PANEL_PICTURE* picture_create(RENDER_VIEW_UI_PANELS* panels, UI_WORLD_PANEL* panel) {
    u32 width = panel->config.width, height = panel->config.height;
    if (width > PICTURE_MAX_SIZE || height > PICTURE_MAX_SIZE) return 0;
    PANEL_PICTURE* picture = yallocate_aligned(sizeof(PANEL_PICTURE), 16, MEMORY_TAG_RENDERER);
    yzero_memory(picture, sizeof(PANEL_PICTURE));
    picture->owner = panels;
    picture->frame_number = picture->layer_frame = INVALID_ID_U64;

    TEXTURE* texture = &picture->texture;
    string_ncopy(texture->name, "__ui_panel_picture__", TEXTURE_NAME_MAX_LENGTH);
    texture->id = PICTURE_ID_FIRST + panels->next_picture_id++;
    texture->type = TEXTURE_TYPE_2D;
    texture->width = width;
    texture->height = height;
    texture->channel_count = 4;
    texture->flags = TEXTURE_FLAG_HAS_TRANSPARENCY | TEXTURE_FLAG_IS_WRITEABLE;
    renderer_texture_create_writeable(texture);
    texture->generation = 1;

    RENDER_TARGET* target = &picture->target;
    target->attachment_count = 1;
    target->attachments = yallocate_aligned(sizeof(RENDER_TARGET_ATTACHMENT), 8, MEMORY_TAG_ARRAY);
    target->attachments[0] = panels->picture_pass.targets[0].attachments[0];
    target->attachments[0].texture = texture;
    renderer_render_target_create(1, target->attachments, &panels->picture_pass, width, height, target);

    TEXTURE_MAP* map = &picture->map;
    map->texture = texture;
    map->use = TEXTURE_USE_MAP_DIFFUSE;
    map->filter_minify = map->filter_magnify = TEXTURE_FILTER_MODE_LINEAR;
    map->repeat_u = map->repeat_v = map->repeat_w = TEXTURE_REPEAT_CLAMP_TO_EDGE;
    TEXTURE_MAP* maps[1] = {map};
    if (!renderer_texture_map_resources_acquire(map) || !renderer_shader_instance_resources_acquire(panels->shader, maps, &picture->instance_id)) {
        PRINT_ERROR("UI panel: no resources left for its picture.");
        renderer_render_target_destroy(target, true);
        renderer_texture_destroy(texture);
        yfree(picture);
        return 0;
    }
    return picture;
}

static void picture_draw(RENDER_VIEW_UI_PANELS* panels, UI_WORLD_PANEL* panel, u64 frame_number) {
    PANEL_PICTURE* picture = panel->picture;
    const UI_DRAW_DATA* drawing = &panel->drawing;
    if (drawing->vertex_count && !ui_drawer_prepare(&panels->drawer, drawing->format)) return;
    // More panels changed than fit into the buffers: this one's turn is next frame. One that never fits is cut off.
    b8 first = !panels->drawer.used_vertices[0] && !panels->drawer.used_vertices[1];
    if (!first && !ui_drawer_has_room(&panels->drawer, drawing)) return;

    f32 width = (f32)panel->config.width, height = (f32)panel->config.height;
    panels->picture_pass.render_area = (Vector4){{{0.0f, 0.0f, width, height}}};
    if (!renderer_renderpass_begin(&panels->picture_pass, &picture->target)) return;
    renderer_viewport_set((Vector4){{{0.0f, height, width, -height}}});
    renderer_scissor_set((Vector4){{{0.0f, 0.0f, width, height}}});
    ui_drawer_pass_begin(&panels->drawer);
    // The projection is the same for pictures of all sizes, because shaders have one per frame.
    Matrice4 projection = Matrice4_orthographic(0.0f, 1.0f, 1.0f, 0.0f, -100.0f, 100.0f);
    Matrice4 view = Matrice4_identity();
    Matrice4 model = Matrice4_scale((Vector3){{{1.0f / width, 1.0f / height, 1.0f}}});
    if (drawing->vertex_count && !ui_drawer_draw(&panels->drawer, drawing, &projection, &view, &model, frame_number)) {
        PRINT_ERROR("UI panel not drawn: %u vertices, %u indices.", drawing->vertex_count, drawing->index_count);
    }
    renderer_renderpass_end(&panels->picture_pass);
    ui_drawer_pass_ended(&panels->drawer);
    renderer_texture_transition(&picture->texture, RHI_RESOURCE_STATE_COLOR_ATTACHMENT, RHI_RESOURCE_STATE_SHADER_READ);
    picture->drawn = picture->layer_outdated = true;
    ui_world_panel_drawn(panel);
}
//END Pictures

//START Layers of the headset's compositor
// A dot, a pressed dot and a beam next to each other, as uipanel_shader.wgsl draws them.
static b8 pointer_layer_create(RENDER_VIEW_UI_PANELS* panels) {
    if (panels->has_pointer_layer || panels->pointer_layer_failed) return panels->has_pointer_layer;
    panels->pointer_layer_failed = true;
    if (!renderer_xr_layer_create(3 * POINTER_CELL, POINTER_CELL, &panels->pointer_layer)) return false;

    static u8 pixels[POINTER_CELL][3 * POINTER_CELL][4];
    f32 rim = POINTER_CELL * 0.5f - 1.0f, radius = rim / POINTER_RIM;
    for (u32 y = 0; y < POINTER_CELL; ++y) {
        for (u32 x = 0; x < 3 * POINTER_CELL; ++x) {
            u32 cell = x / POINTER_CELL;
            f32 from_left = ((f32)(x % POINTER_CELL) + 0.5f) / POINTER_CELL, from_top = ((f32)y + 0.5f) / POINTER_CELL;
            f32 color[4] = {pointer_color.x, pointer_color.y, pointer_color.z, 0.0f};
            if (cell == 2) {
                color[3] = 0.7f * (1.0f - yabs(from_left * 2.0f - 1.0f)) * YMIN((1.0f - from_top) * 2.0f, 1.0f);
            } else {
                f32 across = (from_left - 0.5f) * POINTER_CELL, down = (from_top - 0.5f) * POINTER_CELL;
                f32 distance = ysqrt(across * across + down * down);
                f32 dot = YMIN(YMAX(radius - distance + 0.5f, 0.0f), 1.0f);
                f32 dark = 0.6f * YMIN(YMAX(rim - distance + 0.5f, 0.0f), 1.0f);
                color[3] = dot + dark * (1.0f - dot);
                for (u32 i = 0; i < 3; ++i) color[i] = color[3] > 0.0f ? (cell == 0 ? 1.0f : color[i]) * dot / color[3] : 0.0f;
            }
            for (u32 i = 0; i < 4; ++i) pixels[y][x][i] = (u8)(color[i] * 255.0f + 0.5f);
        }
    }
    TEXTURE* texture = &panels->pointer_picture;
    string_ncopy(texture->name, "__ui_panel_pointers__", TEXTURE_NAME_MAX_LENGTH);
    texture->id = PICTURE_ID_FIRST + panels->next_picture_id++;
    texture->type = TEXTURE_TYPE_2D;
    texture->width = 3 * POINTER_CELL;
    texture->height = POINTER_CELL;
    texture->channel_count = 4;
    texture->flags = TEXTURE_FLAG_HAS_TRANSPARENCY;
    renderer_texture_create(&pixels[0][0][0], texture);
    if (!renderer_xr_layer_copy(panels->pointer_layer, texture)) {
        renderer_xr_layer_destroy(panels->pointer_layer);
        return false;
    }
    panels->has_pointer_layer = true;
    return true;
}

static void pointer_layer_show(RENDER_VIEW_UI_PANELS* panels, u32 cell, Vector3 centre, Vector3 right, Vector3 up, Vector2 size, const Matrice4* to_tracking) {
    RENDERER_XR_LAYER layer = {.x = cell * POINTER_CELL, .width = POINTER_CELL, .height = POINTER_CELL, .size = size, .on_top = true, .straight_alpha = true};
    ui_world_rectangle_pose(centre, right, up, to_tracking, &layer.position, &layer.orientation);
    renderer_xr_layer_show(panels->pointer_layer, &layer);
}

// The controllers' beams and dots on a panel in a layer. eye: about where the head is.
static void layer_pointers_show(RENDER_VIEW_UI_PANELS* panels, const UI_HOST* host, const UI_WORLD_PANEL* panel, Vector3 eye, const Matrice4* to_tracking) {
    f32 width = (f32)panel->config.width, height = (f32)panel->config.height;
    for (u32 r = 0; r < host->ray_count; ++r) {
        const UI_HOST_RAY* ray = &host->rays[r];
        if (ray->panel != panel || !pointer_layer_create(panels)) continue;
        Vector3 along = Vector3_multiply_scalar(ray->ray.direction, ray->distance);
        Vector3 centre = Vector3_add(ray->ray.origin, Vector3_multiply_scalar(along, 0.5f));
        Vector3 side = Vector3_cross(ray->ray.direction, Vector3_sub(eye, centre));
        if (Vector3_dot(side, side) > 0.000001f && ray->distance > 0.0f) {
            pointer_layer_show(panels, 2, centre, side, along, (Vector2){{{BEAM_WIDTH, ray->distance}}}, to_tracking);
        }
        if (ray->point.x < 0.0f || ray->point.y < 0.0f || ray->point.x > width || ray->point.y > height) continue;
        b8 pressed = ray->pointer.buttons != 0;
        // The rim touches the cell's border but for a pixel.
        f32 size = 2.0f * YMAX(ray->distance, 0.2f) * 0.006f * (pressed ? 0.7f : 1.0f) * POINTER_RIM * POINTER_CELL / (POINTER_CELL - 2.0f);
        Vector3 corner = ui_world_panel_point(panel, (Vector2){{{0.0f, 0.0f}}});
        Vector3 right = Vector3_sub(ui_world_panel_point(panel, (Vector2){{{width, 0.0f}}}), corner);
        Vector3 up = Vector3_sub(corner, ui_world_panel_point(panel, (Vector2){{{0.0f, height}}}));
        pointer_layer_show(panels, pressed ? 1 : 0, ui_world_panel_point(panel, ray->point), right, up, (Vector2){{{size, size}}}, to_tracking);
    }
}

// Hands a panel with a drawn picture to the compositor. False: draw it into the eyes.
static b8 layer_show(RENDER_VIEW_UI_PANELS* panels, const UI_HOST* host, UI_WORLD_PANEL* panel) {
    PANEL_PICTURE* picture = panel->picture;
    if (!panel->config.xr_layer) {
        if (picture->has_layer) renderer_xr_layer_destroy(picture->layer);
        picture->has_layer = picture->layer_refused = false;
        return false;
    }
    Matrice4 to_tracking, projection;  // the tracking space's origin is at the camera
    if (picture->layer_refused || !renderer_camera_matrices_get(&to_tracking, &projection)) return false;
    if (!picture->has_layer) {
        picture->has_layer = renderer_xr_layer_create(panel->config.width, panel->config.height, &picture->layer);
        picture->layer_refused = !picture->has_layer;
        picture->layer_outdated = true;
        if (!picture->has_layer) return false;
    }
    if (picture->layer_outdated) {
        if (!renderer_xr_layer_copy(picture->layer, &picture->texture)) {
            renderer_xr_layer_destroy(picture->layer);
            picture->has_layer = false;
            picture->layer_refused = true;
            return false;
        }
        picture->layer_outdated = false;
    }

    RENDERER_XR_LAYER layer = {.width = panel->config.width, .height = panel->config.height};
    Vector3 corner = ui_world_panel_point(panel, (Vector2){{{0.0f, 0.0f}}});
    Vector3 right = Vector3_sub(ui_world_panel_point(panel, (Vector2){{{(f32)panel->config.width, 0.0f}}}), corner);
    Vector3 up = Vector3_sub(corner, ui_world_panel_point(panel, (Vector2){{{0.0f, (f32)panel->config.height}}}));
    ui_world_rectangle_pose(panel->config.position, right, up, &to_tracking, &layer.position, &layer.orientation);
    layer.size = (Vector2){{{panel->config.world_width, ui_world_panel_height(panel)}}};
    Vector3 offset = Vector3_sub(panel->config.position, panels->eye);
    layer.distance = ysqrt(Vector3_dot(offset, offset));
    if (!renderer_xr_layer_show(picture->layer, &layer)) return false;
    picture->layer_frame = host->frame_count;
    layer_pointers_show(panels, host, panel, panels->eye, &to_tracking);
    return true;
}
//END Layers of the headset's compositor

//START Life
static b8 resources_create(RENDER_VIEW_UI_PANELS* panels) {
    RENDER_TARGET_ATTACHMENT_CONFIG attachment = {0};
    attachment.type = RENDER_TARGET_ATTACHMENT_TYPE_COLOR;
    attachment.source = RENDER_TARGET_ATTACHMENT_SOURCE_VIEW;
    attachment.load_operation = RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_DONT_CARE;
    attachment.store_operation = RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE;
    RENDERPASS_CONFIG pass = {0};
    pass.name = "renderpass.builtin.uipanel_picture";
    pass.depth = 1.0f;
    pass.clear_flags = RENDERPASS_CLEAR_COLOR_BUFFER_FLAG;  // to transparent
    pass.render_target_count = 1;
    pass.target.attachment_count = 1;
    pass.target.attachments = &attachment;
    if (!renderer_renderpass_create(&pass, &panels->picture_pass)) return false;
    ui_drawer_create(&(UI_DRAWER_CONFIG){.pass = &panels->picture_pass, .shader_name_suffix = ".panel", .max_quads = 8192,
                                         .max_mesh_vertices = 64 * 1024, .max_mesh_indices = 192 * 1024}, &panels->drawer);

    RESOURCE config_resource;
    if (!resource_system_load(SHADER_NAME, RESOURCE_TYPE_SHADER, 0, &config_resource)) return false;
    b8 created = shader_system_create(panels->screen_pass, (SHADER_CONFIG*)config_resource.data, renderer_get_backend_api());
    resource_system_unload(&config_resource);
    if (!created) return false;
    panels->shader = shader_system_get(SHADER_NAME);
    panels->projection_location = shader_system_uniform_index(panels->shader, "projection");
    panels->view_location = shader_system_uniform_index(panels->shader, "view");
    panels->panel_location = shader_system_uniform_index(panels->shader, "panel");
    panels->picture_location = shader_system_uniform_index(panels->shader, "picture");
    panels->depth_location = shader_system_uniform_index(panels->shader, "world_depth");

    TEXTURE_MAP* white = &panels->white_map;
    white->texture = texture_system_get_default_diffuse_texture();
    white->use = TEXTURE_USE_MAP_DIFFUSE;
    white->filter_minify = white->filter_magnify = TEXTURE_FILTER_MODE_LINEAR;
    white->repeat_u = white->repeat_v = white->repeat_w = TEXTURE_REPEAT_CLAMP_TO_EDGE;
    TEXTURE_MAP* maps[1] = {white};
    if (!renderer_texture_map_resources_acquire(white) || !renderer_shader_instance_resources_acquire(panels->shader, maps, &panels->white_instance)) return false;
    for (u32 i = 0; i < UI_PANELS_MAX_ATTACHMENTS; ++i) {
        TEXTURE_MAP* map = &panels->depth_maps[i];
        map->texture = &panels->depth_textures[i];
        map->use = TEXTURE_USE_UNKNOWN;
        map->filter_minify = map->filter_magnify = TEXTURE_FILTER_MODE_NEAREST;
        map->repeat_u = map->repeat_v = map->repeat_w = TEXTURE_REPEAT_CLAMP_TO_EDGE;
        if (!renderer_texture_map_resources_acquire(map)) return false;
    }

    const Vector2 corners[6] = {{{{-0.5f, -0.5f}}}, {{{0.5f, -0.5f}}}, {{{0.5f, 0.5f}}}, {{{-0.5f, -0.5f}}}, {{{0.5f, 0.5f}}}, {{{-0.5f, 0.5f}}}};
    return renderer_renderbuffer_create(RENDERBUFFER_TYPE_VERTEX, sizeof(corners), false, &panels->vertex_buffer) &&
           renderer_renderbuffer_bind(&panels->vertex_buffer, 0) &&
           renderer_renderbuffer_load_range(&panels->vertex_buffer, 0, sizeof(corners), corners);
}

void render_view_ui_panels_create(RENDERPASS* screen_pass, RENDER_VIEW_UI_PANELS* out_panels) {
    yzero_memory(out_panels, sizeof(RENDER_VIEW_UI_PANELS));
    out_panels->screen_pass = screen_pass;
}

void render_view_ui_panels_destroy(RENDER_VIEW_UI_PANELS* panels) {
    UI_HOST* host = ui_host_get_current();
    for (u32 i = 0; host && i < host->panel_count; ++i) render_view_ui_panel_picture_destroy(host->panels[i]);
    if (panels->has_pointer_layer) renderer_xr_layer_destroy(panels->pointer_layer);
    if (panels->pointer_picture.internal_data) renderer_texture_destroy(&panels->pointer_picture);
    if (panels->created) {
        renderer_shader_instance_resources_release(panels->shader, panels->white_instance);
        renderer_texture_map_resources_release(&panels->white_map);
        for (u32 i = 0; i < UI_PANELS_MAX_ATTACHMENTS; ++i) renderer_texture_map_resources_release(&panels->depth_maps[i]);
        renderer_renderbuffer_destroy(&panels->vertex_buffer);
        ui_drawer_destroy(&panels->drawer);
        renderer_renderpass_destroy(&panels->picture_pass);
    }
    yzero_memory(panels, sizeof(RENDER_VIEW_UI_PANELS));
}

void render_view_ui_panels_targets_changed(RENDER_VIEW_UI_PANELS* panels) {
    panels->depth_generation++;
}

void render_view_ui_panels_texture_forget(RENDER_VIEW_UI_PANELS* panels, const TEXTURE_MAP* map) {
    if (panels->created) ui_drawer_texture_forget(&panels->drawer, map);
}
//END Life

//START Frame
// The world's depth buffer. Backends tell textures apart by ID and generation, which the window's have none of.
static void depth_texture_update(RENDER_VIEW_UI_PANELS* panels, u8 attachment_index, const TEXTURE* depth) {
    TEXTURE* copy = &panels->depth_textures[attachment_index];
    if (copy->internal_data != depth->internal_data || copy->width != depth->width || copy->height != depth->height) panels->depth_generation++;
    *copy = *depth;
    copy->id = DEPTH_ID_FIRST + attachment_index;
    copy->generation = panels->depth_generation & 0x7F;  // WebGPU keeps 8 bits, and the highest values mean invalid
}

void render_view_ui_panels_prepare(RENDER_VIEW_UI_PANELS* panels, u64 frame_number, u8 attachment_index) {
    panels->visible_count = 0;
    UI_HOST* host = ui_host_get_current();
    const RENDER_EYES* eyes = renderer_world_eyes_get();
    if (!host || !host->panel_count || attachment_index >= UI_PANELS_MAX_ATTACHMENTS || !eyes) return;
    TEXTURE* depth = renderer_depth_attachment_get(attachment_index);
    if (!depth || !depth->internal_data) return;

    panels->eye = eyes_middle(eyes);
    ui_drawer_frame_begin(&panels->drawer, host->frame_count);
    f32 distances[UI_HOST_MAX_PANELS];
    for (u32 i = 0; i < host->panel_count; ++i) {
        UI_WORLD_PANEL* panel = host->panels[i];
        if (!panel_visible(panel, eyes)) continue;
        if (!panels->created) {
            if (panels->failed) return;
            panels->created = resources_create(panels);
            panels->failed = !panels->created;
            if (panels->failed) {
                PRINT_ERROR("UI panels can't be drawn.");
                return;
            }
        }
        if (!panel->picture) panel->picture = picture_create(panels, panel);
        if (!panel->picture) continue;
        if (panel->dirty) picture_draw(panels, panel, frame_number);
        if (!((PANEL_PICTURE*)panel->picture)->drawn) continue;
        if (layer_show(panels, host, panel)) continue;

        Vector3 offset = Vector3_sub(panel->config.position, panels->eye);
        f32 distance = Vector3_dot(offset, offset);
        u32 at = panels->visible_count++;
        for (; at > 0 && distances[at - 1] < distance; --at) {
            distances[at] = distances[at - 1];
            panels->visible[at] = panels->visible[at - 1];
        }
        distances[at] = distance;
        panels->visible[at] = panel;
    }
    if (!panels->visible_count) return;
    depth_texture_update(panels, attachment_index, depth);
    // Nobody needs it as it was: the next world clears it.
    renderer_texture_transition(depth, RHI_RESOURCE_STATE_DEPTH_ATTACHMENT, RHI_RESOURCE_STATE_SHADER_READ);
}

static void rectangle_draw(RENDER_VIEW_UI_PANELS* panels, TEXTURE_MAP* picture, u32 instance_id, b8 update, const PANEL_UNIFORM* uniform) {
    shader_system_bind_instance(instance_id);
    shader_system_uniform_set_by_index(panels->picture_location, picture);
    shader_system_apply_instance(update);
    shader_system_uniform_set_by_index(panels->panel_location, uniform);
    renderer_renderbuffer_draw(&panels->vertex_buffer, 0, 6, false);
}

void render_view_ui_panels_draw(RENDER_VIEW_UI_PANELS* panels, u64 frame_number, u8 attachment_index) {
    UI_HOST* host = ui_host_get_current();
    const RENDER_EYES* eyes = renderer_world_eyes_get();
    if (!host || !panels->visible_count || !eyes) return;
    if (!shader_system_use_by_id(panels->shader->id) || !renderer_shader_use(panels->shader)) return;
    shader_system_uniform_set_by_index(panels->projection_location, eyes->projections);
    shader_system_uniform_set_by_index(panels->view_location, eyes->views);
    shader_system_uniform_set_by_index(panels->depth_location, &panels->depth_maps[attachment_index]);
    shader_system_apply_global();

    for (u32 i = 0; i < panels->visible_count; ++i) {
        UI_WORLD_PANEL* panel = panels->visible[i];
        PANEL_PICTURE* picture = panel->picture;
        PANEL_UNIFORM uniform = {.model = panel_matrix(panel), .color = pointer_color};
        uniform.size = (Vector4){{{(f32)panel->config.width, (f32)panel->config.height, 0.0f, 0.0f}}};
        u32 pointer_count = 0;
        for (u32 r = 0; r < host->ray_count && pointer_count < 2; ++r) {
            const UI_HOST_RAY* ray = &host->rays[r];
            if (ray->panel != panel) continue;
            // As large from everywhere: about half a degree for whoever points.
            f32 radius = YMAX(ray->distance, 0.2f) * 0.006f * (f32)panel->config.width / panel->config.world_width;
            uniform.pointers[pointer_count++] = (Vector4){{{ray->point.x, ray->point.y, radius, ray->pointer.buttons ? 1.0f : 0.0f}}};
        }
        rectangle_draw(panels, &picture->map, picture->instance_id, picture->frame_number != frame_number, &uniform);
        picture->frame_number = frame_number;
    }

    // From the controllers to what they point at.
    for (u32 r = 0; r < host->ray_count; ++r) {
        const UI_HOST_RAY* ray = &host->rays[r];
        if (!ray->panel || ray->panel->hidden) continue;
        const PANEL_PICTURE* picture = ray->panel->picture;
        if (picture && picture->layer_frame == host->frame_count) continue;  // its beam is a layer, too
        Vector3 along = Vector3_multiply_scalar(ray->ray.direction, ray->distance);
        Vector3 centre = Vector3_add(ray->ray.origin, Vector3_multiply_scalar(along, 0.5f));
        Vector3 side = Vector3_cross(ray->ray.direction, Vector3_sub(panels->eye, centre));
        if (Vector3_dot(side, side) < 0.000001f) continue;  // looking along it
        side = Vector3_multiply_scalar(Vector3_normalized(side), BEAM_WIDTH);
        PANEL_UNIFORM uniform = {.model = rectangle_matrix(centre, side, along), .size = {{{0.0f, 0.0f, 1.0f, 0.0f}}}, .color = pointer_color};
        rectangle_draw(panels, &panels->white_map, panels->white_instance, true, &uniform);
    }
    shader_system_after_renderpass(panels->shader->id);
}
//END Frame
