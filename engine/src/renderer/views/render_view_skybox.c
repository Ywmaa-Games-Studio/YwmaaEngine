#include "render_view_skybox.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/event.h"
#include "math/ymath.h"
#include "math/transform.h"
#include "resources/skybox.h"
#include "memory/linear_allocator.h"
#include "data_structures/darray.h"
#include "systems/resource_system.h"
#include "systems/material_system.h"
#include "systems/shader_system.h"
#include "systems/camera_system.h"
#include "systems/render_view_system.h"
#include "renderer/renderer_frontend.h"

typedef struct RENDER_VIEW_SKYBOX_INTERNAL_DATA {
    SHADER* shader;
    Camera* world_camera;
    // uniform locations
    u16 projection_location;
    u16 view_location;
    u16 options_location;
    u16 cube_map_location;
} RENDER_VIEW_SKYBOX_INTERNAL_DATA;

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

b8 render_view_skybox_on_create(struct RENDER_VIEW* self) {
    if (self) {
        self->internal_data = yallocate_aligned(sizeof(RENDER_VIEW_SKYBOX_INTERNAL_DATA), 8, MEMORY_TAG_RENDERER);
        RENDER_VIEW_SKYBOX_INTERNAL_DATA* data = self->internal_data;

        // Builtin skybox shader.
        const char* shader_name = "shader.builtin.skybox";
        RESOURCE config_resource;
        if (!resource_system_load(shader_name, RESOURCE_TYPE_SHADER, 0, &config_resource)) {
            PRINT_ERROR("Failed to load builtin skybox shader.");
            return false;
        }
        SHADER_CONFIG* config = (SHADER_CONFIG*)config_resource.data;
        // NOTE: Assuming the first pass since that's all this view has.
        if (!shader_system_create(&self->passes[0], config, renderer_get_backend_api())) {
            PRINT_ERROR("Failed to load builtin skybox shader.");
            return false;
        }

        resource_system_unload(&config_resource);
        // Get a pointer to the shader.
        data->shader = shader_system_get(self->custom_shader_name ? self->custom_shader_name : shader_name);
        data->projection_location = shader_system_uniform_index(data->shader, "projection");
        data->view_location = shader_system_uniform_index(data->shader, "view");
        data->options_location = shader_system_uniform_index(data->shader, "options");
        data->cube_map_location = shader_system_uniform_index(data->shader, "cube_texture");

        data->world_camera = camera_system_get_default();

        if(!event_register(EVENT_CODE_DEFAULT_RENDERTARGET_REFRESH_REQUIRED, self, render_view_on_event)) {
            PRINT_ERROR("Unable to listen for refresh required event, creation failed.");
            return false;
        }
        return true;
    }
    PRINT_ERROR("render_view_skybox_on_create - Requires a valid pointer to a view.");
    return false;
}
void render_view_skybox_on_destroy(struct RENDER_VIEW* self) {
    if (self && self->internal_data) {
        // Unregister from the event.
        event_unregister(EVENT_CODE_DEFAULT_RENDERTARGET_REFRESH_REQUIRED, self, render_view_on_event);

        // NOTE: shader is automatically destroyed by that system on shutdown.

        yfree(self->internal_data);
        self->internal_data = 0;
    }
}
void render_view_skybox_on_resize(struct RENDER_VIEW* self, u32 width, u32 height) {
    // Check if different.
    if (width != self->width || height != self->height) {
        self->width = width;
        self->height = height;

        for (u32 i = 0; i < self->renderpass_count; ++i) {
            self->passes[i].render_area.x = 0;
            self->passes[i].render_area.y = 0;
            self->passes[i].render_area.z = width;
            self->passes[i].render_area.w = height;
        }
    }
}

b8 render_view_skybox_on_packet_build(const struct RENDER_VIEW* self, struct LINEAR_ALLOCATOR* frame_allocator, void* data, struct RENDER_VIEW_PACKET* out_packet) {
    if (!self || !data || !out_packet) {
        PRINT_WARNING("render_view_skybox_on_packet_build requires valid pointer to view, packet, and data.");
        return false;
    }

    SKYBOX_PACKET_DATA* skybox_data = (SKYBOX_PACKET_DATA*)data;
    RENDER_VIEW_SKYBOX_INTERNAL_DATA* internal_data = (RENDER_VIEW_SKYBOX_INTERNAL_DATA*)self->internal_data;

    out_packet->view = self;

    // Set matrices, etc.
    Camera* camera = skybox_data->camera ? skybox_data->camera : internal_data->world_camera;
    const f32 aspect = skybox_data->camera ? skybox_data->aspect : self->width > 0 && self->height > 0 ? (f32)self->width / self->height : 1280 / 720.0f;
    out_packet->eyes = render_eyes_single(camera_projection_get(camera, aspect), camera_view_get(camera), camera_position_get(camera));

    // Just set the extended data to the skybox data
    out_packet->extended_data = linear_allocator_allocate(frame_allocator, sizeof(SKYBOX_PACKET_DATA));
    ycopy_memory(out_packet->extended_data, skybox_data, sizeof(SKYBOX_PACKET_DATA));
    return true;
}

void render_view_skybox_on_packet_destroy(const struct RENDER_VIEW* self, struct RENDER_VIEW_PACKET* packet) {
    // Not much to do here, just zero out.
    yzero_memory(packet, sizeof(RENDER_VIEW_PACKET));
}

b8 render_view_skybox_on_render(const struct RENDER_VIEW* self, const struct RENDER_VIEW_PACKET* packet, u64 frame_number, u64 render_target_index) {
    RENDER_VIEW_SKYBOX_INTERNAL_DATA* data = self->internal_data;
    u32 shader_id = data->shader->id;

    SKYBOX_PACKET_DATA* skybox_data = (SKYBOX_PACKET_DATA*)packet->extended_data;

    for (u32 p = 0; p < self->renderpass_count; ++p) {
        RENDERPASS* pass = &self->passes[p];
        RENDER_TARGET* target = renderer_pass_target_get(pass, render_target_index);
        if (!target || !renderer_renderpass_begin(pass, target)) {
            PRINT_ERROR("render_view_skybox_on_render pass index %u failed to start.", p);
            return false;
        }
        renderer_viewport_reset();
        renderer_scissor_reset();

        if (skybox_data && skybox_data->sb) {
            material_system_ibl_maps_set(
                &skybox_data->sb->cubemap,
                skybox_data->sb->ibl_baked ? &skybox_data->sb->irradiance_map : 0,
                skybox_data->sb->ibl_baked ? &skybox_data->sb->prefilter_map : 0,
                skybox_data->brightness);
            if (!shader_system_use_by_id(shader_id)) {
                PRINT_ERROR("Failed to use skybox shader. Render frame failed.");
                return false;
            }

            // Get the view matrices, but zero out the position so the skybox stays put on screen.
            // Taken from the packet rather than the camera, because in XR there is one per eye.
            Matrice4 views[RENDER_MAX_EYES];
            for (u32 eye = 0; eye < RENDER_MAX_EYES; ++eye) {
                views[eye] = packet->eyes.views[eye];
                views[eye].data[12] = 0.0f;
                views[eye].data[13] = 0.0f;
                views[eye].data[14] = 0.0f;
            }

            // Apply globals
            // TODO: This is terrible. Need to bind by id.
            renderer_shader_bind_globals(shader_system_get_by_id(shader_id));
            if (!shader_system_uniform_set_by_index(data->projection_location, packet->eyes.projections)) {
                PRINT_ERROR("Failed to apply skybox projection uniform.");
                return false;
            }
            if (!shader_system_uniform_set_by_index(data->view_location, views)) {
                PRINT_ERROR("Failed to apply skybox view uniform.");
                return false;
            }
            const Vector4 options = {{{skybox_data->brightness, 0.0f, 0.0f, 0.0f}}};
            if (!shader_system_uniform_set_by_index(data->options_location, &options)) {
                PRINT_ERROR("Failed to apply skybox options uniform.");
                return false;
            }
            shader_system_apply_global();

            // Instance
            shader_system_bind_instance(skybox_data->sb->instance_id);
            if (!shader_system_uniform_set_by_index(data->cube_map_location, &skybox_data->sb->cubemap)) {
                PRINT_ERROR("Failed to apply skybox cube map uniform.");
                return false;
            }
            b8 needs_update = skybox_data->sb->render_frame_number != frame_number;
            shader_system_apply_instance(needs_update);

            // Sync the frame number.
            skybox_data->sb->render_frame_number = frame_number;

            // Draw it.
            if (renderer_graphics_settings_get().sky_enabled) {
                GEOMETRY_RENDER_DATA render_data = {0};
                render_data.geometry = skybox_data->sb->g;
                renderer_geometry_draw(&render_data);
            }
        } else {
            material_system_ibl_maps_set(0, 0, 0, 1.0f);
        }

        if (!renderer_renderpass_end(pass)) {
            PRINT_ERROR("render_view_skybox_on_render pass index %u failed to end.", p);
            return false;
        }
        if (skybox_data && skybox_data->sb) {
            if (!shader_system_after_renderpass(shader_id)) {
                PRINT_ERROR("render_view_skybox_on_render -> BUILTIN_RENDERPASS_SKYBOX failed. Render frame failed");
                return false;
            }
        }
    }

    return true;
}
