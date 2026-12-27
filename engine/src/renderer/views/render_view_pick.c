#include "render_view_pick.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/engine.h"
#include "core/event.h"
#include "core/ystring.h"
#include "core/uuid.h"
#include "math/ymath.h"
#include "math/transform.h"
#include "memory/linear_allocator.h"
#include "memory/allocator.h"
#include "data_structures/darray.h"
#include "systems/material_shader_system.h"
#include "systems/material_system.h"
#include "systems/resource_system.h"
#include "systems/shader_system.h"
#include "systems/camera_system.h"
#include "systems/render_view_system.h"
#include "renderer/render_objects.h"
#include "renderer/render_scene.h"
#include "renderer/render_extract.h"
#include "renderer/renderer_frontend.h"
#include "ui/ui_host.h"

#if defined(RENDER_EXTRACT_NO_THREADS)
#define PICK_LOAD_ACQUIRE(p) (*(p))
#define PICK_STORE_RELEASE(p, v) (*(p) = (v))
#define PICK_FETCH_ADD(p, v) ((*(p)) += (v))
#define PICK_EXCHANGE(p, v) ({ b8 _old = *(p); *(p) = (v); _old; })
#else
#include <stdatomic.h>
#define PICK_LOAD_ACQUIRE(p) atomic_load_explicit((p), memory_order_acquire)
#define PICK_STORE_RELEASE(p, v) atomic_store_explicit((p), (v), memory_order_release)
#define PICK_FETCH_ADD(p, v) atomic_fetch_add_explicit((p), (v), memory_order_acq_rel)
#define PICK_EXCHANGE(p, v) atomic_exchange_explicit((p), (v), memory_order_acq_rel)
#endif

// Each thing drawn needs its own shader instance, and the renderers have this many per shader.
#define PICK_MAX_INSTANCES 1024

#define UI_NEAR_CLIP -100.0f
#define UI_FAR_CLIP 100.0f

typedef struct RENDER_VIEW_PICK_SHADER_INFO {
    SHADER* s;
    RENDERPASS* pass;
    u16 id_color_location;
    u16 model_location;
    u16 projection_location;
    u16 view_location;
    Matrice4 projection;
    Matrice4 view;
} RENDER_VIEW_PICK_SHADER_INFO;

typedef struct RENDER_VIEW_PICK_INTERNAL_DATA {
    RENDER_VIEW_PICK_SHADER_INFO ui_shader_info;
    RENDER_VIEW_PICK_SHADER_INFO world_shader_info;

    // Used as the color attachment for both renderpasses.
    TEXTURE color_target_attachment_texture;
    // The depth attachment.
    TEXTURE depth_target_attachment_texture;

    i32 instance_count;

    i16 mouse_x, mouse_y;
    // Incremented on Main Thread whenever pointer/viewport/resize/target changes.
#if defined(RENDER_EXTRACT_NO_THREADS)
    u64 pick_request_seq;
#else
    _Atomic u64 pick_request_seq;
#endif
    // Owned exclusively by Render Thread (or Main Thread in 0-lag mode).
    u64 handled_pick_seq;
    // The pixel under the pointer is copied in the frame that draws the pick image, and arrives a frame or two later.
    b8 read_wanted;
    // The request that the pixel on its way is for (0: the pointer), and the last one that was drawn.
    u32 read_request;
    u32 handled_request;
    Vector4 viewport;  // see render_view_pick_viewport_set
    // u32 render_mode;
} RENDER_VIEW_PICK_INTERNAL_DATA;

// Where the pointer was last. A rebuild of the renderer creates the view again, and the pointer may not move for a while after it.
static struct {
    b8 is_known;
    i16 x, y;
    Vector4 viewport;
} last_pointer;

// render_view_pick_request(). Only the main thread uses it.
static struct {
    u32 number;  // 0: there was none yet
    b8 is_open;
    struct RENDER_SCENE* scene;
    Camera camera;
    Vector4 viewport;
    i32 x, y;
#ifdef YPLATFORM_WEB
    u32 answer;
#endif
} request;

#ifndef YPLATFORM_WEB
// The number of the last answered request above the ID.
#if defined(RENDER_EXTRACT_NO_THREADS)
static u64 request_answer;
#else
static _Atomic u64 request_answer;
#endif

// Hover ID published by Render Thread and dispatched on Main Thread via render_view_pick_flush_events().
#if defined(RENDER_EXTRACT_NO_THREADS)
static u32 pending_hover_id = INVALID_ID;
static b8 pending_hover_valid = false;
#else
static _Atomic u32 pending_hover_id = INVALID_ID;
static _Atomic b8 pending_hover_valid = false;
#endif
#endif

u32 render_view_pick_request(struct RENDER_SCENE* scene, struct Camera* camera, Vector4 viewport, i32 x, i32 y) {
    if (++request.number == 0) request.number = 1;
    request.is_open = true;
    request.scene = scene;
    request.camera = *camera;
    request.viewport = viewport;
    request.x = x;
    request.y = y;
#ifdef YPLATFORM_WEB
    // Pixels can't be read there, so the nearest box around an object is the answer.
    Matrice4 view_projection = Matrice4_multiply(camera_view_get(&request.camera), camera_projection_get(&request.camera, viewport.z / viewport.w));
    Matrice4 to_world = Matrice4_inverse(view_projection);
    const f32 screen_x = 2.0f * ((f32)x + 0.5f - viewport.x) / viewport.z - 1.0f, screen_y = 1.0f - 2.0f * ((f32)y + 0.5f - viewport.y) / viewport.w;
    const Vector4 far_point = Vector4_multiply_Matrice4((Vector4){{{screen_x, screen_y, 1.0f, 1.0f}}}, to_world);
    const Vector3 target = {{{far_point.x / far_point.w, far_point.y / far_point.w, far_point.z / far_point.w}}};
    request.answer = render_scene_box_hit_by_ray(scene, request.camera.position, Vector3_sub(target, request.camera.position));
#endif
    engine_request_redraw();
    return request.number;
}

b8 render_view_pick_answer_get(u32 number, u32* out_id) {
    if (number != request.number) return false;
#ifdef YPLATFORM_WEB
    *out_id = request.answer;
#else
    const u64 answer = PICK_LOAD_ACQUIRE(&request_answer);
    if ((u32)(answer >> 32) != number) {
        engine_request_redraw();
        return false;
    }
    *out_id = (u32)answer;
#endif
    request.is_open = false;
    return true;
}

struct RENDER_SCENE* render_view_pick_requested_scene_get(void) {
#ifdef YPLATFORM_WEB
    return 0;
#else
    return request.is_open && (u32)(PICK_LOAD_ACQUIRE(&request_answer) >> 32) != request.number ? request.scene : 0;
#endif
}

static void pick_mark_dirty(RENDER_VIEW_PICK_INTERNAL_DATA* data) {
    PICK_FETCH_ADD(&data->pick_request_seq, 1u);
}

b8 on_mouse_moved(u16 code, void* sender, void* listener_inst, EVENT_CONTEXT event_data) {
    if (code == EVENT_CODE_MOUSE_MOVED) {
        if (ui_host_wants_pointer()) {
            return false;
        }
        RENDER_VIEW* self = (RENDER_VIEW*)listener_inst;
        RENDER_VIEW_PICK_INTERNAL_DATA* data = (RENDER_VIEW_PICK_INTERNAL_DATA*)self->internal_data;

        // Update position and regenerate the projection matrix.
        i16 y = event_data.data.i16[1];
        i16 x = event_data.data.i16[0];

        if (x != data->mouse_x || y != data->mouse_y) {
            data->mouse_x = x;
            data->mouse_y = y;
            pick_mark_dirty(data);
            last_pointer.is_known = true;
            last_pointer.x = x;
            last_pointer.y = y;
        }
        // Others want it, too: the UI has to know that the mouse is back from another window.
    }
    return false;
}

static b8 render_view_on_event(u16 code, void* sender, void* listener_inst, EVENT_CONTEXT context) {
    RENDER_VIEW* self = (RENDER_VIEW*)listener_inst;
    if (!self) {
        return false;
    }

    switch (code) {
        case EVENT_CODE_DEFAULT_RENDERTARGET_REFRESH_REQUIRED:
            render_view_system_render_targets_regenerate(self);
            // This needs to be consumed by other views, so consider it _not_ handled.
            return false;
    }

    return false;
}

void acquire_shader_instances(const struct RENDER_VIEW* self) {
    RENDER_VIEW_PICK_INTERNAL_DATA* data = self->internal_data;

    // Not saving the instance id because it doesn't matter.
    u32 instance;
    // UI shader
    if (!renderer_shader_instance_resources_acquire(data->ui_shader_info.s, 0, &instance)) {
        PRINT_ERROR("render_view_pick failed to acquire shader resources.");
        return;
    }
    // World shader
    if (!renderer_shader_instance_resources_acquire(data->world_shader_info.s, 0, &instance)) {
        PRINT_ERROR("render_view_pick failed to acquire shader resources.");
        return;
    }
    data->instance_count++;
}

#ifndef YPLATFORM_WEB
// Returns whether shader instance number `instance` can be used, creating it the first time.
static b8 pick_instance_ensure(const struct RENDER_VIEW* self, i32 instance) {
    RENDER_VIEW_PICK_INTERNAL_DATA* data = self->internal_data;
    if (instance >= data->instance_count && instance < PICK_MAX_INSTANCES) {
        acquire_shader_instances(self);
    }
    return instance < data->instance_count;
}
#endif

void release_shader_instances(const struct RENDER_VIEW* self) {
    RENDER_VIEW_PICK_INTERNAL_DATA* data = self->internal_data;

    for (i32 i = 0; i < data->instance_count; ++i) {
        // UI shader
        if (!renderer_shader_instance_resources_release(data->ui_shader_info.s, i)) {
            PRINT_WARNING("Failed to release shader resources.");
        }

        // World shader
        if (!renderer_shader_instance_resources_release(data->world_shader_info.s, i)) {
            PRINT_WARNING("Failed to release shader resources.");
        }
    }
}

b8 render_view_pick_on_create(struct RENDER_VIEW* self) {
    if (self) {
        self->internal_data = yallocate_aligned(sizeof(RENDER_VIEW_PICK_INTERNAL_DATA), 8, MEMORY_TAG_RENDERER);
        RENDER_VIEW_PICK_INTERNAL_DATA* data = self->internal_data;

        // NOTE: In this heavily-customized view, the exact number of passes is known, so
        // these index assumptions are fine.
        data->world_shader_info.pass = &self->passes[0];
        data->ui_shader_info.pass = &self->passes[1];
#ifndef YPLATFORM_WEB
        material_shaders_pick_pass_set(data->world_shader_info.pass);
#endif

        // Builtin UI Pick shader.
        const char* ui_shader_name = "shader.builtin.uipick";
        RESOURCE config_resource;
        if (!resource_system_load(ui_shader_name, RESOURCE_TYPE_SHADER, 0, &config_resource)) {
            PRINT_ERROR("Failed to load builtin UI Pick shader.");
            return false;
        }
        SHADER_CONFIG* config = (SHADER_CONFIG*)config_resource.data;
        if (!shader_system_create(data->ui_shader_info.pass, config, renderer_get_backend_api())) {
            PRINT_ERROR("Failed to load builtin UI Pick shader.");
            return false;
        }
        resource_system_unload(&config_resource);
        data->ui_shader_info.s = shader_system_get(ui_shader_name);

        // Extract uniform locations
        data->ui_shader_info.id_color_location = shader_system_uniform_index(data->ui_shader_info.s, "id_color");
        data->ui_shader_info.model_location = shader_system_uniform_index(data->ui_shader_info.s, "model");
        data->ui_shader_info.projection_location = shader_system_uniform_index(data->ui_shader_info.s, "projection");
        data->ui_shader_info.view_location = shader_system_uniform_index(data->ui_shader_info.s, "view");

        // Default UI properties
        data->ui_shader_info.projection = Matrice4_orthographic(0.0f, 1280.0f, 720.0f, 0.0f, UI_NEAR_CLIP, UI_FAR_CLIP);
        data->ui_shader_info.view = Matrice4_identity();

        // Builtin World Pick shader.
        const char* world_shader_name = "shader.builtin.worldpick";
        if (!resource_system_load(world_shader_name, RESOURCE_TYPE_SHADER, 0, &config_resource)) {
            PRINT_ERROR("Failed to load builtin World Pick shader.");
            return false;
        }
        config = (SHADER_CONFIG*)config_resource.data;
        if (!shader_system_create(data->world_shader_info.pass, config, renderer_get_backend_api())) {
            PRINT_ERROR("Failed to load builtin World Pick shader.");
            return false;
        }
        resource_system_unload(&config_resource);
        data->world_shader_info.s = shader_system_get(world_shader_name);

        // Extract uniform locations.
        data->world_shader_info.id_color_location = shader_system_uniform_index(data->world_shader_info.s, "id_color");
        data->world_shader_info.model_location = shader_system_uniform_index(data->world_shader_info.s, "model");
        data->world_shader_info.projection_location = shader_system_uniform_index(data->world_shader_info.s, "projection");
        data->world_shader_info.view_location = shader_system_uniform_index(data->world_shader_info.s, "view");

        // Default World properties
        data->world_shader_info.view = Matrice4_identity();

        data->instance_count = 0;
        data->mouse_x = last_pointer.x;
        data->mouse_y = last_pointer.y;
        PICK_STORE_RELEASE(&data->pick_request_seq, last_pointer.is_known ? 1u : 0u);
        data->handled_pick_seq = 0u;
        data->read_wanted = false;
        data->read_request = 0;
        data->handled_request = 0;
        data->viewport = last_pointer.viewport;

        yzero_memory(&data->color_target_attachment_texture, sizeof(TEXTURE));
        yzero_memory(&data->depth_target_attachment_texture, sizeof(TEXTURE));

        // Register for mouse move event.
        if (!event_register(EVENT_CODE_MOUSE_MOVED, self, on_mouse_moved)) {
            PRINT_ERROR("Unable to listen for mouse move event, creation failed.");
            return false;
        }

        if (!event_register(EVENT_CODE_DEFAULT_RENDERTARGET_REFRESH_REQUIRED, self, render_view_on_event)) {
            PRINT_ERROR("Unable to listen for refresh required event, creation failed.");
            return false;
        }

        return true;
    }
    PRINT_ERROR("render_view_pick_on_create - Requires a valid pointer to a view.");
    return false;
}

void render_view_pick_on_destroy(struct RENDER_VIEW* self) {
    if (self && self->internal_data) {
        RENDER_VIEW_PICK_INTERNAL_DATA* data = self->internal_data;

        // Unregister from the events.
        event_unregister(EVENT_CODE_MOUSE_MOVED, self, on_mouse_moved);
        event_unregister(EVENT_CODE_DEFAULT_RENDERTARGET_REFRESH_REQUIRED, self, render_view_on_event);

        release_shader_instances(self);
        material_shaders_pick_pass_set(0);

        renderer_texture_destroy(&data->color_target_attachment_texture);
        renderer_texture_destroy(&data->depth_target_attachment_texture);

        yfree(self->internal_data);
        self->internal_data = 0;
    }
}

static b8 has_viewport(const RENDER_VIEW_PICK_INTERNAL_DATA* data) {
    return data->viewport.z > 0.0f && data->viewport.w > 0.0f;
}

// Width by height of the world where it is shown. The pick image can have another shape, which is then stretched the same way.
static f32 world_aspect_get(const struct RENDER_VIEW* self) {
    const RENDER_VIEW_PICK_INTERNAL_DATA* data = self->internal_data;
    if (has_viewport(data)) {
        return data->viewport.z / data->viewport.w;
    }
    return self->width > 0 && self->height > 0 ? (f32)self->width / self->height : 1.0f;
}

static void world_projection_update(const struct RENDER_VIEW* self) {
    RENDER_VIEW_PICK_SHADER_INFO* world = &((RENDER_VIEW_PICK_INTERNAL_DATA*)self->internal_data)->world_shader_info;
    world->projection = camera_projection_get(camera_system_get_default(), world_aspect_get(self));
}

void render_view_pick_viewport_set(struct RENDER_VIEW* self, Vector4 rect) {
    if (!self || !self->internal_data) {
        return;
    }
    RENDER_VIEW_PICK_INTERNAL_DATA* data = self->internal_data;
    if (rect.x == data->viewport.x && rect.y == data->viewport.y && rect.z == data->viewport.z && rect.w == data->viewport.w) {
        return;
    }
    data->viewport = rect;
    last_pointer.viewport = rect;
    pick_mark_dirty(data);
}

b8 render_view_pick_pixel_get(Vector4 viewport, i32 pointer_x, i32 pointer_y, u32 width, u32 height, u16* out_x, u16* out_y) {
    if (!width || !height) {
        return false;
    }
    f32 x = (f32)pointer_x;
    f32 y = (f32)pointer_y;
    if (viewport.z > 0.0f && viewport.w > 0.0f) {
        // The middle of the pointer's pixel, so that a smaller picture doesn't favour one side.
        x = (x + 0.5f - viewport.x) * (f32)width / viewport.z;
        y = (y + 0.5f - viewport.y) * (f32)height / viewport.w;
        if (x < 0.0f || y < 0.0f || x >= (f32)width || y >= (f32)height) {
            return false;
        }
    }
    *out_x = (u16)YCLAMP(x, 0.0f, (f32)(width - 1));
    *out_y = (u16)YCLAMP(y, 0.0f, (f32)(height - 1));
    return true;
}

void render_view_pick_on_resize(struct RENDER_VIEW* self, u32 width, u32 height) {
    RENDER_VIEW_PICK_INTERNAL_DATA* data = self->internal_data;

    self->width = width;
    self->height = height;
    pick_mark_dirty(data);

    // UI
    data->ui_shader_info.projection = Matrice4_orthographic(0.0f, (f32)width, (f32)height, 0.0f, UI_NEAR_CLIP, UI_FAR_CLIP);

    for (u32 i = 0; i < self->renderpass_count; ++i) {
        self->passes[i].render_area.x = 0;
        self->passes[i].render_area.y = 0;
        self->passes[i].render_area.z = width;
        self->passes[i].render_area.w = height;
    }
}

b8 render_view_pick_on_packet_build(const struct RENDER_VIEW* self, struct LINEAR_ALLOCATOR* frame_allocator, void* data, struct RENDER_VIEW_PACKET* out_packet) {
    if (!self || !data || !out_packet) {
        PRINT_WARNING("render_view_pick_on_packet_build requires valid pointer to view, packet, and data.");
        return false;
    }

    PICK_PACKET_DATA* packet_data = (PICK_PACKET_DATA*)data;
    RENDER_VIEW_PICK_INTERNAL_DATA* internal_data = (RENDER_VIEW_PICK_INTERNAL_DATA*)self->internal_data;

    // Set the pick packet data to extended data before geometries so geometries sits at the top of frame_allocator and grows in place.
    packet_data->ui_geometry_count = 0;
    out_packet->extended_data = linear_allocator_allocate(frame_allocator, sizeof(PICK_PACKET_DATA));

    out_packet->geometries = darray_create_with(GEOMETRY_RENDER_DATA, allocator_linear(frame_allocator));
    out_packet->view = self;

    // Snapshot camera, viewport, and pointer state into PICK_PACKET_DATA so the Render Thread
    // never touches live camera or Main-Thread view fields.
    Camera* world_camera = camera_system_get_default();
    packet_data->viewport = internal_data->viewport;
    packet_data->has_viewport = has_viewport(internal_data);
    packet_data->world_aspect = world_aspect_get(self);
    packet_data->mouse_x = internal_data->mouse_x;
    packet_data->mouse_y = internal_data->mouse_y;
    packet_data->pick_request_seq = PICK_LOAD_ACQUIRE(&internal_data->pick_request_seq);
    if (packet_data->request_number) {
        world_camera = &request.camera;
        packet_data->request_number = request.number;
        packet_data->viewport = request.viewport;
        packet_data->has_viewport = true;
        packet_data->world_aspect = request.viewport.z / request.viewport.w;
        packet_data->mouse_x = (i16)request.x;
        packet_data->mouse_y = (i16)request.y;
    }
    if (world_camera) {
        packet_data->world_view = camera_view_get(world_camera);
        packet_data->world_projection = camera_projection_get(world_camera, packet_data->world_aspect);
        packet_data->camera_position = world_camera->position;
        packet_data->camera_forward = camera_forward(world_camera);
        packet_data->camera_right = camera_right(world_camera);
        packet_data->camera_up = camera_up(world_camera);
        packet_data->camera_fov = world_camera->fov;
    } else {
        packet_data->world_view = Matrice4_identity();
        packet_data->world_projection = Matrice4_identity();
        packet_data->camera_position = Vector3_zero();
        packet_data->camera_forward = Vector3_forward();
        packet_data->camera_right = Vector3_right();
        packet_data->camera_up = Vector3_up();
        packet_data->camera_fov = 0.0f;
    }
    (void)world_projection_update;

    // World objects are read straight from their list.
    for (u32 i = 0; i < packet_data->ui_quads.count; ++i) {
        darray_push(out_packet->geometries, packet_data->ui_quads.draws[i]);
        out_packet->geometry_count++;
        packet_data->ui_geometry_count++;
    }

    // Copy over the packet data.
    ycopy_memory(out_packet->extended_data, packet_data, sizeof(PICK_PACKET_DATA));

    return true;
}

void render_view_pick_on_packet_destroy(const struct RENDER_VIEW* self, struct RENDER_VIEW_PACKET* packet) {
    darray_destroy(packet->geometries);
    yzero_memory(packet, sizeof(RENDER_VIEW_PACKET));
}

#ifndef YPLATFORM_WEB
static void request_answered(u32 number, u32 id) {
    PICK_STORE_RELEASE(&request_answer, (u64)number << 32 | id);
}

static void hover_changed(u32 id) {
    PICK_STORE_RELEASE(&pending_hover_id, id);
    PICK_STORE_RELEASE(&pending_hover_valid, true);
}

void render_view_pick_flush_events(void) {
    if (!PICK_EXCHANGE(&pending_hover_valid, false)) {
        return;
    }
    EVENT_CONTEXT context = {0};
    context.data.u32[0] = PICK_LOAD_ACQUIRE(&pending_hover_id);
    event_fire(EVENT_CODE_OBJECT_HOVER_ID_CHANGED, 0, context);
}

// Tells everyone what an earlier frame drew under the pointer, once the GPU is done with it. False if it isn't.
static b8 pick_result_read(RENDER_VIEW_PICK_INTERNAL_DATA* data) {
    u8 pixel[4] = {0};
    E_RHI_PIXEL_READ read = renderer_texture_read_pixel_poll(pixel);
    if (read == RHI_PIXEL_READ_WAITING) {
        return false;
    }
    if (read == RHI_PIXEL_READ_READY && data->read_wanted) {
        // Extract the id from the sampled color.
        u32 id = INVALID_ID;
        rgbu_to_u32(pixel[0], pixel[1], pixel[2], &id);
        // Pure white is where nothing was drawn.
        if (id == 0x00FFFFFF) id = INVALID_ID;
        if (data->read_request) request_answered(data->read_request, id);
        else hover_changed(id);
    }
    data->read_wanted = false;
    return true;
}
#else
void render_view_pick_flush_events(void) {}
#endif

#ifndef YPLATFORM_WEB
static Vector3 id_color_get(u32 id) {
    Vector3 color;
    u32 r, g, b;
    u32_to_rgb(id, &r, &g, &b);
    rgb_u32_to_Vector3(r, g, b, &color);
    return color;
}

typedef struct PICK_RAY {
    Vector3 origin, direction;
    f32 spread;
} PICK_RAY;

// Objects whose material has a vertex(), each with the shader of its material. The others are drawn before.
static void moved_objects_draw(const PICK_PACKET_DATA* packet_data, PICK_RAY ray, u64 frame_number) {
    const RENDER_OBJECT_LIST* list = packet_data->objects;
    u32 used_shader = INVALID_ID, used_variant = 0;
    for (u32 i = 0; list && i < list->count; ++i) {
        RENDER_OBJECT* object = &list->objects[i];
        MATERIAL* m = material_system_drawn_get(object->draw.material);
        if (!m->has_vertex || !render_object_hit_by_ray(object, ray.origin, ray.direction, ray.spread)) continue;
        const MATERIAL_PICK_SHADER* pick = &material_shader_get(m->material_shader)->pick;
        SHADER* shader = pick->id != INVALID_ID ? shader_system_get_by_id(pick->id) : 0;
        if (!shader) continue;
        const u32 variant = m->variant & SHADER_VARIANT_DOUBLE_SIDED;
        if (used_shader != pick->id) {
            used_shader = INVALID_ID;
            if (!shader_system_use_by_id(pick->id) || !renderer_shader_use(shader)) continue;
            if (!material_system_apply_pick_global(m->material_shader, &packet_data->world_projection, &packet_data->world_view)) continue;
            used_shader = pick->id;
            used_variant = INVALID_ID;
        }
        if (used_variant != variant) {
            used_variant = INVALID_ID;
            if (!renderer_shader_variant_use(shader, variant)) continue;
            used_variant = variant;
        }
        if (material_system_apply_pick(m, frame_number, &object->draw.model, id_color_get(object->draw.unique_id))) renderer_geometry_draw(&object->draw);
    }
}
#endif

b8 render_view_pick_on_render(const struct RENDER_VIEW* self, const struct RENDER_VIEW_PACKET* packet, u64 frame_number, u64 render_target_index) {
    (void)render_target_index;
#ifdef YPLATFORM_WEB
    // Pixel readback is disabled on Web, so skip both pick passes completely.
    (void)self;
    (void)packet;
    (void)frame_number;
    return true;
#else
    RENDER_VIEW_PICK_INTERNAL_DATA* data = self->internal_data;
    PICK_PACKET_DATA* packet_data = (PICK_PACKET_DATA*)packet->extended_data;
    const u64 req_seq = packet_data->pick_request_seq;
    // While a pixel is on its way, a pointer that moves on is looked at in a later frame.
    const u32 request_number = packet_data->request_number;
    if (!pick_result_read(data) || (request_number ? request_number == data->handled_request : req_seq == data->handled_pick_seq)) {
        return true;
    }
    u16 pixel_x = 0, pixel_y = 0;
    if (!render_view_pick_pixel_get(packet_data->viewport, packet_data->mouse_x, packet_data->mouse_y, self->width, self->height, &pixel_x, &pixel_y)) {
        if (request_number) {
            data->handled_request = request_number;
            request_answered(request_number, INVALID_ID);
            return true;
        }
        data->handled_pick_seq = req_seq;
        hover_changed(INVALID_ID);
        return true;
    }

    u32 p = 0;
    RENDERPASS* pass = &self->passes[p];  // First pass

    if (!renderer_renderpass_begin(pass, &pass->targets[0])) {
        PRINT_ERROR("render_view_ui_on_render pass index %u failed to start.", p);
        return false;
    }

    i32 next_instance = 0;

    // World
    if (!shader_system_use_by_id(data->world_shader_info.s->id)) {
        PRINT_ERROR("Failed to use world pick shader. Render frame failed.");
        return false;
    }

    // Apply globals (from packet snapshot)
    if (!shader_system_uniform_set_by_index(data->world_shader_info.projection_location, &packet_data->world_projection)) {
        PRINT_ERROR("Failed to apply projection matrix");
    }
    if (!shader_system_uniform_set_by_index(data->world_shader_info.view_location, &packet_data->world_view)) {
        PRINT_ERROR("Failed to apply view matrix");
    }
    shader_system_apply_global();

    // Only the pixel under the pointer is read, so only objects a ray through it could hit are drawn.
    const RENDER_OBJECT_LIST* list = packet_data->objects;
    f32 view_width = self->width > 0 ? (f32)self->width : 1.0f;
    f32 view_height = self->height > 0 ? (f32)self->height : 1.0f;
    f32 half_height = ytan(packet_data->camera_fov * 0.5f);
    f32 world_aspect = packet_data->world_aspect > 0.0f ? packet_data->world_aspect : (view_width / view_height);
    f32 ray_x = (2.0f * ((f32)pixel_x + 0.5f) / view_width - 1.0f) * half_height * world_aspect;
    f32 ray_y = (1.0f - 2.0f * ((f32)pixel_y + 0.5f) / view_height) * half_height;
    f32 pixel_spread = 2.0f * half_height * YMAX(1.0f / view_height, world_aspect / view_width);
    Vector3 ray = Vector3_add(
        packet_data->camera_forward,
        Vector3_add(Vector3_multiply_scalar(packet_data->camera_right, ray_x), Vector3_multiply_scalar(packet_data->camera_up, ray_y)));

    for (u32 i = 0; list && i < list->count; ++i) {
        RENDER_OBJECT* object = &list->objects[i];
        if (material_system_drawn_get(object->draw.material)->has_vertex || !render_object_hit_by_ray(object, packet_data->camera_position, ray, pixel_spread)) {
            continue;
        }
        if (!pick_instance_ensure(self, next_instance)) {
            break;
        }
        shader_system_bind_instance(next_instance++);

        const Vector3 id_color = id_color_get(object->draw.unique_id);
        if (!shader_system_uniform_set_by_index(data->world_shader_info.id_color_location, &id_color)) {
            PRINT_ERROR("Failed to apply id color uniform.");
            return false;
        }
        shader_system_apply_instance(true);

        // Apply the locals
        if (!shader_system_uniform_set_by_index(data->world_shader_info.model_location, &object->draw.model)) {
            PRINT_ERROR("Failed to apply model matrix for world geometry.");
        }

        // Draw it.
        renderer_geometry_draw(&object->draw);
    }
    moved_objects_draw(packet_data, (PICK_RAY){packet_data->camera_position, ray, pixel_spread}, frame_number);

    if (!renderer_renderpass_end(pass)) {
        PRINT_ERROR("render_view_ui_on_render pass index %u failed to end.", p);
        return false;
    }
    if (!shader_system_after_renderpass(data->world_shader_info.s->id)) {
        PRINT_ERROR("render_view_ui_on_render pass index %u failed to end.", p);
        return false;
    }

    p++;
    pass = &self->passes[p];  // Second pass

    if (!renderer_renderpass_begin(pass, &pass->targets[0])) {
        PRINT_ERROR("render_view_ui_on_render pass index %u failed to start.", p);
        return false;
    }

    // UI
    if (!shader_system_use_by_id(data->ui_shader_info.s->id)) {
        PRINT_ERROR("Failed to use material shader. Render frame failed.");
        return false;
    }

    // Apply globals
    if (!shader_system_uniform_set_by_index(data->ui_shader_info.projection_location, &data->ui_shader_info.projection)) {
        PRINT_ERROR("Failed to apply projection matrix");
    }
    if (!shader_system_uniform_set_by_index(data->ui_shader_info.view_location, &data->ui_shader_info.view)) {
        PRINT_ERROR("Failed to apply view matrix");
    }
    shader_system_apply_global();

    // Draw geometries.
    for (u32 i = 0; i < packet->geometry_count && !packet_data->has_viewport; ++i) {
        GEOMETRY_RENDER_DATA* geo = &packet->geometries[i];
        if (!pick_instance_ensure(self, next_instance)) {
            break;
        }
        shader_system_bind_instance(next_instance++);

        const Vector3 id_color = id_color_get(geo->unique_id);
        if (!shader_system_uniform_set_by_index(data->ui_shader_info.id_color_location, &id_color)) {
            PRINT_ERROR("Failed to apply id color uniform.");
            return false;
        }

        shader_system_apply_instance(true);

        // Apply the locals
        if (!shader_system_uniform_set_by_index(data->ui_shader_info.model_location, &geo->model)) {
            PRINT_ERROR("Failed to apply model matrix for text");
        }

        // Draw it.
        renderer_geometry_draw(&packet->geometries[i]);
    }

    if (!renderer_renderpass_end(pass)) {
        PRINT_ERROR("render_view_ui_on_render pass index %u failed to end.", p);
        return false;
    }
    if (!shader_system_after_renderpass(data->ui_shader_info.s->id)) {
        PRINT_ERROR("render_view_ui_on_render pass index %u failed to end.", p);
        return false;
    }

    data->read_wanted = renderer_texture_read_pixel_begin(&data->color_target_attachment_texture, pixel_x, pixel_y);
    data->read_request = request_number;
    // Without a copy, the next frame tries again.
    if (!request_number) data->handled_pick_seq = req_seq;
    else if (data->read_wanted) data->handled_request = request_number;

    return true;
#endif
}

b8 render_view_pick_attachment_target_regenerate(struct RENDER_VIEW* self, u32 pass_index, struct RENDER_TARGET_ATTACHMENT* attachment) {
    RENDER_VIEW_PICK_INTERNAL_DATA* data = self->internal_data;

    if (attachment->type == RENDER_TARGET_ATTACHMENT_TYPE_COLOR) {
        attachment->texture = &data->color_target_attachment_texture;
    } else if (attachment->type == RENDER_TARGET_ATTACHMENT_TYPE_DEPTH) {
        attachment->texture = &data->depth_target_attachment_texture;
    } else {
        PRINT_ERROR("Unsupported attachment type 0x%x.", attachment->type);
        return false;
    }

    if (pass_index == 1) {
        // Do not need to regenerate for both passes since they both use the same attachment.
        // Just attach it and move on.
        return true;
    }

    // What was drawn is gone, so draw it again. A pixel still on its way is from before.
    data->read_wanted = false;
    data->handled_request = 0;
    pick_mark_dirty(data);

    // Destroy current attachment if it exists.
    if (attachment->texture->internal_data) {
        renderer_texture_destroy(attachment->texture);
        yzero_memory(attachment->texture, sizeof(TEXTURE));
    }

    // Setup a new texture.
    // Generate a UUID to act as the texture name.
    uuid texture_name_uuid = uuid_generate();

    u32 width = self->passes[pass_index].render_area.z;
    u32 height = self->passes[pass_index].render_area.w;
    b8 has_transparency = false;  // TODO: configurable

    attachment->texture->id = INVALID_ID;
    attachment->texture->type = TEXTURE_TYPE_2D;
    string_ncopy(attachment->texture->name, texture_name_uuid.value, TEXTURE_NAME_MAX_LENGTH);
    attachment->texture->width = width;
    attachment->texture->height = height;
    attachment->texture->channel_count = 4;  // TODO: configurable
    attachment->texture->generation = INVALID_ID;
    attachment->texture->flags |= has_transparency ? TEXTURE_FLAG_HAS_TRANSPARENCY : 0;
    attachment->texture->flags |= TEXTURE_FLAG_IS_WRITEABLE;
    if (attachment->type == RENDER_TARGET_ATTACHMENT_TYPE_DEPTH) {
        attachment->texture->flags |= TEXTURE_FLAG_DEPTH;
    }
    attachment->texture->internal_data = 0;

    renderer_texture_create_writeable(attachment->texture);

    return true;
}
