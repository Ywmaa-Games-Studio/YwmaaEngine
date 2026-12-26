#include "render_view_ui.h"
#include "render_view_ui_depth.h"
#include "render_view_ui_lines.h"
#include "render_view_ui_panels.h"
#include "render_view_ui_windows.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/event.h"
#include "math/ymath.h"
#include "math/transform.h"
#include "memory/linear_allocator.h"
#include "memory/allocator.h"
#include "data_structures/darray.h"
#include "systems/resource_system.h"
#include "systems/material_system.h"
#include "systems/render_view_system.h"
#include "systems/shader_system.h"
#include "renderer/renderer_frontend.h"
#include "renderer/render_ui_draw.h"
#include "systems/ui_host_system.h"
#include "ui/ui_host.h"

typedef struct RENDER_VIEW_UI_INTERNAL_DATA {
    SHADER* shader;
    f32 near_clip;
    f32 far_clip;
    Matrice4 projection_matrix;
    Matrice4 view_matrix;
    UI_DRAWER drawer;              // of the screen
    RENDER_VIEW_UI_PANELS panels;  // in the world
    RENDER_VIEW_UI_LINES lines;    // in the world, too
    RENDER_VIEW_UI_DEPTH depth;    // of the world, for both
} RENDER_VIEW_UI_INTERNAL_DATA;

// The view whose shader instances sample the UIs' textures.
static RENDER_VIEW_UI_INTERNAL_DATA* active_data = 0;

void render_view_ui_texture_forget(const TEXTURE_MAP* map) {
    if (!active_data) return;
    ui_drawer_texture_forget(&active_data->drawer, map);
    render_view_ui_panels_texture_forget(&active_data->panels, map);
    render_view_ui_windows_texture_forget(map);
}

b8 render_view_ui_lines_camera_prepare(u8 output_index) {
    if (!active_data || !render_view_ui_lines_prepare(&active_data->lines, &active_data->depth, output_index)) return false;
    render_view_ui_depth_prepare(&active_data->depth, output_index);
    return true;
}

void render_view_ui_lines_camera_draw(u8 output_index) {
    render_view_ui_lines_draw(&active_data->lines, &active_data->depth, output_index);
}

static void layers_draw(RENDER_VIEW_UI_INTERNAL_DATA* data, const UI_DRAW_LAYERS* layers, const Matrice4* projection, const Matrice4* view, u64 frame_number) {
    const UI_HOST* host = ui_host_get_current();
    Matrice4 model = Matrice4_identity();
    ui_drawer_frame_begin(&data->drawer, host ? host->frame_count : frame_number);
    ui_drawer_rewind(&data->drawer);  // without a new frame of the host, the same is drawn again
    for (u32 i = 0; i < layers->count; ++i) {
        const UI_DRAW_DATA* layer = layers->layers[i];
        if (!ui_drawer_draw(&data->drawer, layer, projection, view, &model, frame_number)) {
            PRINT_ERROR("render_view_ui: UI layer %u not drawn: %u vertices, %u indices.", i, layer->vertex_count, layer->index_count);
        }
    }
    renderer_scissor_reset();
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

b8 render_view_ui_on_create(struct RENDER_VIEW* self) {
    if (self) {
        self->internal_data = yallocate_aligned(sizeof(RENDER_VIEW_UI_INTERNAL_DATA), 8, MEMORY_TAG_RENDERER);
        RENDER_VIEW_UI_INTERNAL_DATA* data = self->internal_data;
        yzero_memory(data, sizeof(RENDER_VIEW_UI_INTERNAL_DATA));

        // Get either the custom shader override or the defined default.
        const char* shader_name = "shader.builtin.ui";
        RESOURCE config_resource;
        if (!resource_system_load(shader_name, RESOURCE_TYPE_SHADER, 0, &config_resource)) {
            PRINT_ERROR("Failed to load builtin UI shader.");
            return false;
        }
        SHADER_CONFIG* config = (SHADER_CONFIG*)config_resource.data;
        // NOTE: Assuming the first pass since that's all this view has.
        if (!shader_system_create(&self->passes[0], config, renderer_get_backend_api())) {
            PRINT_ERROR("Failed to load builtin UI shader.");
            return false;
        }
        resource_system_unload(&config_resource);

        // Get either the custom shader override or the defined default.
        data->shader = shader_system_get(self->custom_shader_name ? self->custom_shader_name : shader_name);

        ui_drawer_create(&(UI_DRAWER_CONFIG){.pass = &self->passes[0], .shader_name_suffix = "", .max_quads = 16384,
                                             .max_mesh_vertices = 128 * 1024, .max_mesh_indices = 384 * 1024}, &data->drawer);
        render_view_ui_panels_create(&self->passes[0], &data->panels);
        render_view_ui_lines_create(&self->passes[0], &data->lines);
        render_view_ui_windows_create();
        active_data = data;
        // TODO: Set from configuration.
        data->near_clip = -100.0f;
        data->far_clip = 100.0f;

        // Default
        data->projection_matrix = Matrice4_orthographic(0.0f, 1280.0f, 720.0f, 0.0f, data->near_clip, data->far_clip);
        data->view_matrix = Matrice4_identity();

        if (!event_register(EVENT_CODE_DEFAULT_RENDERTARGET_REFRESH_REQUIRED, self, render_view_on_event)) {
            PRINT_ERROR("Unable to listen for refresh required event, creation failed.");
            return false;
        }

        return true;
    }
    PRINT_ERROR("render_view_ui_on_create - Requires a valid pointer to a view.");
    return false;
}

void render_view_ui_on_destroy(struct RENDER_VIEW* self) {
    if (self && self->internal_data) {
        // Unregister from the event.
        event_unregister(EVENT_CODE_DEFAULT_RENDERTARGET_REFRESH_REQUIRED, self, render_view_on_event);

        RENDER_VIEW_UI_INTERNAL_DATA* data = self->internal_data;
        render_view_ui_windows_destroy();
        render_view_ui_panels_destroy(&data->panels);
        render_view_ui_lines_destroy(&data->lines);
        render_view_ui_depth_destroy(&data->depth);
        ui_drawer_destroy(&data->drawer);
        if (active_data == data) active_data = 0;
        yfree(self->internal_data);
        self->internal_data = 0;
    }
}

void render_view_ui_on_resize(struct RENDER_VIEW* self, u32 width, u32 height) {
    // Check if different. If so, regenerate projection matrix.
    if (width != self->width || height != self->height) {
        RENDER_VIEW_UI_INTERNAL_DATA* data = self->internal_data;

        self->width = width;
        self->height = height;
        data->projection_matrix = Matrice4_orthographic(0.0f, (f32)self->width, (f32)self->height, 0.0f, data->near_clip, data->far_clip);

        for (u32 i = 0; i < self->renderpass_count; ++i) {
            self->passes[i].render_area.x = 0;
            self->passes[i].render_area.y = 0;
            self->passes[i].render_area.z = width;
            self->passes[i].render_area.w = height;
        }
    }
}

b8 render_view_ui_on_packet_build(const struct RENDER_VIEW* self, struct LINEAR_ALLOCATOR* frame_allocator, void* data, struct RENDER_VIEW_PACKET* out_packet) {
    if (!self || !data || !out_packet) {
        PRINT_WARNING("render_view_ui_on_packet_build requires valid pointer to view, packet, and data.");
        return false;
    }

    UI_PACKET_DATA* packet_data = (UI_PACKET_DATA*)data;
    RENDER_VIEW_UI_INTERNAL_DATA* internal_data = (RENDER_VIEW_UI_INTERNAL_DATA*)self->internal_data;

    // Allocate extended_data before geometries so geometries sits at the top of frame_allocator and grows in place.
    out_packet->extended_data = linear_allocator_allocate(frame_allocator, sizeof(UI_PACKET_DATA));
    ycopy_memory(out_packet->extended_data, packet_data, sizeof(UI_PACKET_DATA));

    out_packet->geometries = darray_create_with(GEOMETRY_RENDER_DATA, allocator_linear(frame_allocator));
    out_packet->view = self;

    // Set matrices, etc.
    out_packet->eyes = render_eyes_single(internal_data->projection_matrix, internal_data->view_matrix, Vector3_zero());

    // Obtain all geometries from the current scene.
    // Iterate all meshes and add them to the packet's geometries collection
    for (u32 i = 0; i < packet_data->mesh_data.mesh_count; ++i) {
        Mesh* m = packet_data->mesh_data.meshes[i];
        for (u32 j = 0; j < m->geometry_count; ++j) {
            GEOMETRY_RENDER_DATA render_data;
            render_data.geometry = m->geometries[j];
            render_data.model = transform_world_get(&m->transform);
            darray_push(out_packet->geometries, render_data);
            out_packet->geometry_count++;
        }
    }

    return true;
}
void render_view_ui_on_packet_destroy(const struct RENDER_VIEW* self, struct RENDER_VIEW_PACKET* packet) {
    darray_destroy(packet->geometries);
    yzero_memory(packet, sizeof(RENDER_VIEW_PACKET));
}

b8 render_view_ui_on_prepare(const struct RENDER_VIEW* self, const struct RENDER_VIEW_PACKET* packet, u64 frame_number, u64 render_target_index) {
    RENDER_VIEW_UI_INTERNAL_DATA* data = self->internal_data;
    const UI_PACKET_DATA* packet_data = (const UI_PACKET_DATA*)packet->extended_data;
    // Prepare UI drawer pipelines here (Render Thread safe, outside any active renderpass).
    for (u32 i = 0; packet_data && packet_data->ui_layers && i < packet_data->ui_layers->count; ++i) {
        ui_drawer_prepare(&data->drawer, packet_data->ui_layers->layers[i]->format);
    }
    b8 depth_needed = render_view_ui_panels_prepare(&data->panels, &data->depth, frame_number, (u8)render_target_index);
    depth_needed |= render_view_ui_lines_prepare(&data->lines, &data->depth, (u8)render_target_index);
    if (depth_needed) render_view_ui_depth_prepare(&data->depth, (u8)render_target_index);
    return true;
}

b8 render_view_ui_on_render(const struct RENDER_VIEW* self, const struct RENDER_VIEW_PACKET* packet, u64 frame_number, u64 render_target_index) {
    RENDER_VIEW_UI_INTERNAL_DATA* data = self->internal_data;
    u32 shader_id = data->shader->id;

    for (u32 p = 0; p < self->renderpass_count; ++p) {
        RENDERPASS* pass = &self->passes[p];
        if (!renderer_renderpass_begin(pass, &pass->targets[render_target_index])) {
            PRINT_ERROR("render_view_ui_on_render pass index %u failed to start.", p);
            return false;
        }

        // Panels are drawn into pictures of other sizes before this.
        renderer_viewport_reset();
        renderer_scissor_reset();
        ui_drawer_pass_begin(&data->drawer);
        render_view_ui_lines_draw(&data->lines, &data->depth, (u8)render_target_index);
        render_view_ui_panels_draw(&data->panels, &data->depth, frame_number, (u8)render_target_index);

        if (!shader_system_use_by_id(shader_id)) {
            PRINT_ERROR("Failed to use material shader. Render frame failed.");
            return false;
        }

        // Apply globals
        if (!material_system_apply_global(shader_id, frame_number, &packet->eyes, 0, 0)) {
            PRINT_ERROR("Failed to use apply globals for material shader. Render frame failed.");
            return false;
        }

        // Draw geometries.
        u32 count = packet->geometry_count;
        for (u32 i = 0; i < count; ++i) {
            MATERIAL* m = 0;
            if (packet->geometries[i].geometry->material) {
                m = packet->geometries[i].geometry->material;
            } else {
                m = material_system_get_default();
            }

            // Update the material if it hasn't already been this frame. This keeps the
            // same material from being updated multiple times. It still needs to be bound
            // either way, so this check result gets passed to the backend which either
            // updates the internal shader bindings and binds them, or only binds them.
            b8 needs_update = m->render_frame_number != frame_number;
            if (!material_system_apply_instance(m, needs_update)) {
                PRINT_WARNING("Failed to apply material '%s'. Skipping draw.", m->name);
                continue;
            } else {
                // Sync the frame number.
                m->render_frame_number = frame_number;
            }

            // Apply the locals
            material_system_apply_local(m, &packet->geometries[i].model);

            // Draw it.
            renderer_geometry_draw(&packet->geometries[i]);
        }

        // The UI plugins, on top.
        UI_PACKET_DATA* packet_data = (UI_PACKET_DATA*)packet->extended_data;
        if (packet_data->ui_layers) {
            layers_draw(data, packet_data->ui_layers, &packet->eyes.projections[0], &packet->eyes.views[0], frame_number);
        }

        if (!renderer_renderpass_end(pass)) {
            PRINT_ERROR("render_view_ui_on_render pass index %u failed to end.", p);
            return false;
        }

        b8 ended = shader_system_after_renderpass(shader_id);
        ended &= ui_drawer_pass_ended(&data->drawer);
        if (!ended) {
            PRINT_ERROR("shader_system_after_renderpass -> BUILTIN_RENDERPASS_UI failed. Render frame failed");
            return false;
        }
    }

    return true;
}
