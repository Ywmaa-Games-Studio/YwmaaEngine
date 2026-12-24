#include "render_view_pick.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/event.h"
#include "core/ystring.h"
#include "core/uuid.h"
#include "math/ymath.h"
#include "math/transform.h"
#include "memory/linear_allocator.h"
#include "data_structures/darray.h"
#include "systems/resource_system.h"
#include "systems/shader_system.h"
#include "systems/camera_system.h"
#include "systems/render_view_system.h"
#include "renderer/render_objects.h"
#include "renderer/renderer_frontend.h"
#include "resources/ui_text.h"
#include "ui/ui_host.h"

// Each thing drawn needs its own shader instance, and the renderers have this many per shader.
#define PICK_MAX_INSTANCES 1024

typedef struct RENDER_VIEW_PICK_SHADER_INFO {
    SHADER* s;
    RENDERPASS* pass;
    u16 id_color_location;
    u16 model_location;
    u16 projection_location;
    u16 view_location;
    Matrice4 projection;
    Matrice4 view;
    f32 near_clip;
    f32 far_clip;
    f32 fov;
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
    b8 pick_dirty;
    // The pick image is drawn in one frame and read in the next, once that frame was submitted.
    b8 read_pending;
    u16 read_x, read_y;
    // u32 render_mode;
} RENDER_VIEW_PICK_INTERNAL_DATA;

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
            data->pick_dirty = true;
        }

        return true;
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
        data->ui_shader_info.near_clip = -100.0f;
        data->ui_shader_info.far_clip = 100.0f;
        data->ui_shader_info.fov = 0;
        data->ui_shader_info.projection = Matrice4_orthographic(0.0f, 1280.0f, 720.0f, 0.0f, data->ui_shader_info.near_clip, data->ui_shader_info.far_clip);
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
        data->world_shader_info.near_clip = 0.1f;
        data->world_shader_info.far_clip = 1000.0f;
        data->world_shader_info.fov = deg_to_rad(45.0f);
        data->world_shader_info.projection = Matrice4_perspective(data->world_shader_info.fov, 1280 / 720.0f, data->world_shader_info.near_clip, data->world_shader_info.far_clip);
        data->world_shader_info.view = Matrice4_identity();

        data->instance_count = 0;
        data->pick_dirty = false;
        data->read_pending = false;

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

        renderer_texture_destroy(&data->color_target_attachment_texture);
        renderer_texture_destroy(&data->depth_target_attachment_texture);

        yfree(self->internal_data);
        self->internal_data = 0;
    }
}

void render_view_pick_on_resize(struct RENDER_VIEW* self, u32 width, u32 height) {
    RENDER_VIEW_PICK_INTERNAL_DATA* data = self->internal_data;

    self->width = width;
    self->height = height;
    data->pick_dirty = true;

    // UI
    data->ui_shader_info.projection = Matrice4_orthographic(0.0f, (f32)width, (f32)height, 0.0f, data->ui_shader_info.near_clip, data->ui_shader_info.far_clip);

    // World
    f32 aspect = (f32)self->width / self->height;
    data->world_shader_info.projection = Matrice4_perspective(data->world_shader_info.fov, aspect, data->world_shader_info.near_clip, data->world_shader_info.far_clip);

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

    out_packet->geometries = darray_create(GEOMETRY_RENDER_DATA);
    out_packet->view = self;

    // TODO: Get active camera.
    Camera* world_camera = camera_system_get_default();
    internal_data->world_shader_info.view = camera_view_get(world_camera);

    // Set the pick packet data to extended data.
    packet_data->ui_geometry_count = 0;
    out_packet->extended_data = linear_allocator_allocate(frame_allocator, sizeof(PICK_PACKET_DATA));

    // Iterate all meshes in UI data. World objects are read straight from their list.
    for (u32 i = 0; i < packet_data->ui_mesh_data.mesh_count; ++i) {
        Mesh* m = packet_data->ui_mesh_data.meshes[i];
        for (u32 j = 0; j < m->geometry_count; ++j) {
            GEOMETRY_RENDER_DATA render_data;
            render_data.geometry = m->geometries[j];
            render_data.model = transform_world_get(&m->transform);
            render_data.unique_id = m->unique_id;
            darray_push(out_packet->geometries, render_data);
            out_packet->geometry_count++;
            packet_data->ui_geometry_count++;
        }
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
// Reads the id drawn under the pointer in an earlier frame and tells everyone about it.
static void pick_result_read(RENDER_VIEW_PICK_INTERNAL_DATA* data) {
    data->read_pending = false;

    u8 pixel_rgba[4] = {0};
    u8* pixel = &pixel_rgba[0];
    renderer_texture_read_pixel(&data->color_target_attachment_texture, data->read_x, data->read_y, &pixel);

    // Extract the id from the sampled color.
    u32 id = INVALID_ID;
    rgbu_to_u32(pixel[0], pixel[1], pixel[2], &id);
    if (id == 0x00FFFFFF) {
        // This is pure white.
        id = INVALID_ID;
    }

    EVENT_CONTEXT context;
    context.data.u32[0] = id;
    event_fire(EVENT_CODE_OBJECT_HOVER_ID_CHANGED, 0, context);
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
    if (data->read_pending) {
        pick_result_read(data);
    }
    if (!data->pick_dirty) {
        return true;
    }

    u32 p = 0;
    RENDERPASS* pass = &self->passes[p];  // First pass

    if (!renderer_renderpass_begin(pass, &pass->targets[0])) {
        PRINT_ERROR("render_view_ui_on_render pass index %u failed to start.", p);
        return false;
    }

    PICK_PACKET_DATA* packet_data = (PICK_PACKET_DATA*)packet->extended_data;

    i32 next_instance = 0;

    // World
    if (!shader_system_use_by_id(data->world_shader_info.s->id)) {
        PRINT_ERROR("Failed to use world pick shader. Render frame failed.");
        return false;
    }

    // Apply globals
    if (!shader_system_uniform_set_by_index(data->world_shader_info.projection_location, &data->world_shader_info.projection)) {
        PRINT_ERROR("Failed to apply projection matrix");
    }
    if (!shader_system_uniform_set_by_index(data->world_shader_info.view_location, &data->world_shader_info.view)) {
        PRINT_ERROR("Failed to apply view matrix");
    }
    shader_system_apply_global();

    // Only the pixel under the pointer is read, so only objects a ray through it could hit are drawn.
    const RENDER_OBJECT_LIST* list = packet_data->objects;
    const Camera* camera = camera_system_get_default();
    f32 view_width = self->width > 0 ? (f32)self->width : 1.0f;
    f32 view_height = self->height > 0 ? (f32)self->height : 1.0f;
    f32 half_height = ytan(data->world_shader_info.fov * 0.5f);
    f32 ray_x = (2.0f * ((f32)data->mouse_x + 0.5f) / view_width - 1.0f) * half_height * (view_width / view_height);
    f32 ray_y = (1.0f - 2.0f * ((f32)data->mouse_y + 0.5f) / view_height) * half_height;
    f32 pixel_spread = 2.0f * half_height / view_height;
    Vector3 ray = Vector3_add(
        camera_forward((Camera*)camera),
        Vector3_add(Vector3_multiply_scalar(camera_right((Camera*)camera), ray_x), Vector3_multiply_scalar(camera_up((Camera*)camera), ray_y)));

    for (u32 i = 0; list && i < list->count; ++i) {
        RENDER_OBJECT* object = &list->objects[i];
        if (!render_object_hit_by_ray(object, camera->position, ray, pixel_spread)) {
            continue;
        }
        if (!pick_instance_ensure(self, next_instance)) {
            break;
        }
        shader_system_bind_instance(next_instance++);

        // Get color based on id
        Vector3 id_color;
        u32 r, g, b;
        u32_to_rgb(object->draw.unique_id, &r, &g, &b);
        rgb_u32_to_Vector3(r, g, b, &id_color);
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
    for (u32 i = 0; i < packet->geometry_count; ++i) {
        GEOMETRY_RENDER_DATA* geo = &packet->geometries[i];
        if (!pick_instance_ensure(self, next_instance)) {
            break;
        }
        shader_system_bind_instance(next_instance++);

        // Get color based on id
        Vector3 id_color;
        u32 r, g, b;
        u32_to_rgb(geo->unique_id, &r, &g, &b);
        rgb_u32_to_Vector3(r, g, b, &id_color);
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

    // Draw bitmap text
    for (u32 i = 0; i < packet_data->text_count; ++i) {
        UI_TEXT* text = packet_data->texts[i];
        if (!pick_instance_ensure(self, next_instance)) {
            break;
        }
        shader_system_bind_instance(next_instance++);

        // Get color based on id
        Vector3 id_color;
        u32 r, g, b;
        u32_to_rgb(text->unique_id, &r, &g, &b);
        rgb_u32_to_Vector3(r, g, b, &id_color);
        if (!shader_system_uniform_set_by_index(data->ui_shader_info.id_color_location, &id_color)) {
            PRINT_ERROR("Failed to apply id color uniform.");
            return false;
        }

        shader_system_apply_instance(true);

        // Apply the locals
        Matrice4 model = transform_world_get(&text->transform);
        if (!shader_system_uniform_set_by_index(data->ui_shader_info.model_location, &model)) {
            PRINT_ERROR("Failed to apply model matrix for text");
        }

        ui_text_draw(text);
    }

    if (!renderer_renderpass_end(pass)) {
        PRINT_ERROR("render_view_ui_on_render pass index %u failed to end.", p);
        return false;
    }
    if (!shader_system_after_renderpass(data->ui_shader_info.s->id)) {
        PRINT_ERROR("render_view_ui_on_render pass index %u failed to end.", p);
        return false;
    }

    // Clamp to image size
    data->read_x = YCLAMP(data->mouse_x, 0, self->width - 1);
    data->read_y = YCLAMP(data->mouse_y, 0, self->height - 1);
    data->read_pending = true;
    data->pick_dirty = false;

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

    // What was drawn is gone, so draw it again.
    data->read_pending = false;
    data->pick_dirty = true;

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
