#include "render_view_ui.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/event.h"
#include "math/ymath.h"
#include "math/transform.h"
#include "memory/linear_allocator.h"
#include "data_structures/darray.h"
#include "systems/resource_system.h"
#include "systems/material_system.h"
#include "systems/render_view_system.h"
#include "systems/shader_system.h"
#include "renderer/renderer_frontend.h"
#include "resources/ui_text.h"
#include "systems/texture_system.h"
#include "ui/ui_draw.h"

// Quads the UI box buffers hold; the draw list is clamped to it.
#define UI_BOX_MAX_QUADS 16384
// The box vertex buffer has a region per frame in flight (at most 2 in Vulkan) plus one spare,
// so the CPU never writes vertices the GPU may still be reading.
#define UI_BOX_BUFFER_REGIONS 3
#define UI_BOX_MAX_TEXTURES 32

typedef struct UI_BOX_TEXTURE_INSTANCE {
    TEXTURE_MAP* map;
    u32 instance_id;
    u64 frame_number;  // last frame its instance uniforms were applied
} UI_BOX_TEXTURE_INSTANCE;

typedef struct RENDER_VIEW_UI_INTERNAL_DATA {
    SHADER* shader;
    f32 near_clip;
    f32 far_clip;
    Matrice4 projection_matrix;
    Matrice4 view_matrix;
    u16 diffuse_map_location;
    u16 diffuse_color_location;
    u16 model_location;
    // u32 render_mode;

    //START UI boxes (shader.builtin.uibox)
    SHADER* box_shader;
    u16 box_projection_location;
    u16 box_view_location;
    u16 box_diffuse_map_location;
    u16 box_diffuse_color_location;
    u16 box_model_location;
    RENDER_BUFFER box_vertex_buffer;  // RENDERBUFFER_TYPE_VERTEX_DYNAMIC, UI_BOX_BUFFER_REGIONS regions
    RENDER_BUFFER box_index_buffer;   // static quad pattern
    u64 box_region_size;
    TEXTURE_MAP box_default_map;      // for batches with no textured quads
    UI_BOX_TEXTURE_INSTANCE box_textures[UI_BOX_MAX_TEXTURES];
    u32 box_texture_count;
    //END UI boxes
} RENDER_VIEW_UI_INTERNAL_DATA;

static b8 box_resources_create(RENDER_VIEW_UI_INTERNAL_DATA* data) {
    data->box_region_size = sizeof(UI_VERTEX) * 4 * UI_BOX_MAX_QUADS;
    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_VERTEX_DYNAMIC, data->box_region_size * UI_BOX_BUFFER_REGIONS, false, &data->box_vertex_buffer) ||
        !renderer_renderbuffer_bind(&data->box_vertex_buffer, 0)) {
        PRINT_ERROR("render_view_ui: failed to create the UI box vertex buffer.");
        return false;
    }

    u64 index_size = sizeof(u32) * 6 * UI_BOX_MAX_QUADS;
    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_INDEX, index_size, false, &data->box_index_buffer) ||
        !renderer_renderbuffer_bind(&data->box_index_buffer, 0)) {
        PRINT_ERROR("render_view_ui: failed to create the UI box index buffer.");
        return false;
    }
    u32* indices = yallocate_aligned(index_size, 4, MEMORY_TAG_RENDERER);
    for (u32 q = 0; q < UI_BOX_MAX_QUADS; ++q) {
        ui_draw_quad_indices(q, &indices[q * 6]);
    }
    b8 loaded = renderer_renderbuffer_load_range(&data->box_index_buffer, 0, index_size, indices);
    yfree(indices);
    if (!loaded) {
        PRINT_ERROR("render_view_ui: failed to load the UI box index buffer.");
        return false;
    }

    data->box_default_map.texture = texture_system_get_default_texture();
    data->box_default_map.use = TEXTURE_USE_MAP_DIFFUSE;
    data->box_default_map.filter_minify = data->box_default_map.filter_magnify = TEXTURE_FILTER_MODE_LINEAR;
    data->box_default_map.repeat_u = data->box_default_map.repeat_v = data->box_default_map.repeat_w = TEXTURE_REPEAT_CLAMP_TO_EDGE;
    if (!renderer_texture_map_resources_acquire(&data->box_default_map)) {
        PRINT_ERROR("render_view_ui: failed to acquire the default UI box texture map.");
        return false;
    }
    return true;
}

static void box_resources_destroy(RENDER_VIEW_UI_INTERNAL_DATA* data) {
    for (u32 i = 0; i < data->box_texture_count; ++i) {
        renderer_shader_instance_resources_release(data->box_shader, data->box_textures[i].instance_id);
    }
    data->box_texture_count = 0;
    renderer_texture_map_resources_release(&data->box_default_map);
    renderer_renderbuffer_destroy(&data->box_vertex_buffer);
    renderer_renderbuffer_destroy(&data->box_index_buffer);
}

// The shader instance that samples this texture, made on first use.
static UI_BOX_TEXTURE_INSTANCE* box_texture_instance_get(RENDER_VIEW_UI_INTERNAL_DATA* data, TEXTURE_MAP* map) {
    for (u32 i = 0; i < data->box_texture_count; ++i) {
        if (data->box_textures[i].map == map) return &data->box_textures[i];
    }
    if (data->box_texture_count >= UI_BOX_MAX_TEXTURES) {
        PRINT_ERROR("render_view_ui: more than %u UI textures; increase UI_BOX_MAX_TEXTURES.", UI_BOX_MAX_TEXTURES);
        return 0;
    }
    UI_BOX_TEXTURE_INSTANCE* instance = &data->box_textures[data->box_texture_count];
    TEXTURE_MAP* maps[1] = {map};
    if (!renderer_shader_instance_resources_acquire(data->box_shader, maps, &instance->instance_id)) {
        PRINT_ERROR("render_view_ui: unable to acquire shader resources for a UI texture.");
        return 0;
    }
    instance->map = map;
    instance->frame_number = INVALID_ID_U64;
    data->box_texture_count++;
    return instance;
}

// Draws the UI system's batches: one draw per batch, from this frame's region of the vertex buffer.
static b8 box_batches_draw(RENDER_VIEW_UI_INTERNAL_DATA* data, const UI_DRAW_LIST* list, const Matrice4* projection, const Matrice4* view, u64 frame_number) {
    u32 quad_count = list->quad_count < UI_BOX_MAX_QUADS ? list->quad_count : UI_BOX_MAX_QUADS;
    if (quad_count == 0) return true;

    u64 region_offset = (frame_number % UI_BOX_BUFFER_REGIONS) * data->box_region_size;
    if (!renderer_renderbuffer_load_range(&data->box_vertex_buffer, region_offset, sizeof(UI_VERTEX) * 4 * quad_count, list->vertices)) {
        PRINT_ERROR("render_view_ui: failed to upload UI box vertices.");
        return false;
    }

    if (!shader_system_use_by_id(data->box_shader->id)) {
        PRINT_ERROR("render_view_ui: failed to use the UI box shader.");
        return false;
    }
    if (data->box_shader->render_frame_number != frame_number) {
        shader_system_uniform_set_by_index(data->box_projection_location, projection);
        shader_system_uniform_set_by_index(data->box_view_location, view);
        shader_system_apply_global();
        data->box_shader->render_frame_number = frame_number;
    }

    static const Vector4 white = {{{1.0f, 1.0f, 1.0f, 1.0f}}};
    Matrice4 identity = Matrice4_identity();
    for (u32 b = 0; b < list->batch_count; ++b) {
        const UI_DRAW_BATCH* batch = &list->batches[b];
        if (batch->first_quad >= quad_count) break;
        u32 batch_quads = batch->quad_count;
        if (batch->first_quad + batch_quads > quad_count) batch_quads = quad_count - batch->first_quad;

        TEXTURE_MAP* map = batch->texture ? batch->texture : &data->box_default_map;
        UI_BOX_TEXTURE_INSTANCE* instance = box_texture_instance_get(data, map);
        if (!instance) continue;
        shader_system_bind_instance(instance->instance_id);
        shader_system_uniform_set_by_index(data->box_diffuse_map_location, map);
        shader_system_uniform_set_by_index(data->box_diffuse_color_location, &white);
        b8 needs_update = instance->frame_number != frame_number;
        shader_system_apply_instance(needs_update);
        instance->frame_number = frame_number;
        shader_system_uniform_set_by_index(data->box_model_location, &identity);

        renderer_scissor_set((Vector4){{{batch->scissor.x, batch->scissor.y, batch->scissor.w, batch->scissor.h}}});
        u64 vertex_offset = region_offset + (u64)batch->first_quad * 4 * sizeof(UI_VERTEX);
        renderer_renderbuffer_draw(&data->box_vertex_buffer, vertex_offset, batch_quads * 4, true);
        renderer_renderbuffer_draw(&data->box_index_buffer, 0, batch_quads * 6, false);
    }
    renderer_scissor_reset();
    return true;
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
        data->diffuse_map_location = shader_system_uniform_index(data->shader, "diffuse_texture");
        data->diffuse_color_location = shader_system_uniform_index(data->shader, "diffuse_color");
        data->model_location = shader_system_uniform_index(data->shader, "model");

        // UI boxes from the UI system.
        const char* box_shader_name = "shader.builtin.uibox";
        RESOURCE box_config_resource;
        if (!resource_system_load(box_shader_name, RESOURCE_TYPE_SHADER, 0, &box_config_resource)) {
            PRINT_ERROR("Failed to load the UI box shader.");
            return false;
        }
        if (!shader_system_create(&self->passes[0], (SHADER_CONFIG*)box_config_resource.data, renderer_get_backend_api())) {
            PRINT_ERROR("Failed to create the UI box shader.");
            return false;
        }
        resource_system_unload(&box_config_resource);
        data->box_shader = shader_system_get(box_shader_name);
        data->box_projection_location = shader_system_uniform_index(data->box_shader, "projection");
        data->box_view_location = shader_system_uniform_index(data->box_shader, "view");
        data->box_diffuse_map_location = shader_system_uniform_index(data->box_shader, "diffuse_texture");
        data->box_diffuse_color_location = shader_system_uniform_index(data->box_shader, "diffuse_color");
        data->box_model_location = shader_system_uniform_index(data->box_shader, "model");
        data->box_texture_count = 0;
        if (!box_resources_create(data)) {
            return false;
        }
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

        box_resources_destroy(self->internal_data);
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

    out_packet->geometries = darray_create(GEOMETRY_RENDER_DATA);
    out_packet->view = self;

    // Set matrices, etc.
    out_packet->projection_matrix = internal_data->projection_matrix;
    out_packet->view_matrix = internal_data->view_matrix;

    // TODO: temp set extended data to the test text objects for now.
    out_packet->extended_data = linear_allocator_allocate(frame_allocator, sizeof(UI_PACKET_DATA));
    ycopy_memory(out_packet->extended_data, packet_data, sizeof(UI_PACKET_DATA));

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

b8 render_view_ui_on_render(const struct RENDER_VIEW* self, const struct RENDER_VIEW_PACKET* packet, u64 frame_number, u64 render_target_index) {
    RENDER_VIEW_UI_INTERNAL_DATA* data = self->internal_data;
    u32 shader_id = data->shader->id;

    for (u32 p = 0; p < self->renderpass_count; ++p) {
        RENDERPASS* pass = &self->passes[p];
        if (!renderer_renderpass_begin(pass, &pass->targets[render_target_index])) {
            PRINT_ERROR("render_view_ui_on_render pass index %u failed to start.", p);
            return false;
        }

        if (!shader_system_use_by_id(shader_id)) {
            PRINT_ERROR("Failed to use material shader. Render frame failed.");
            return false;
        }

        // Apply globals
        if (!material_system_apply_global(shader_id, frame_number, &packet->projection_matrix, &packet->view_matrix, 0, 0, 0)) {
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

 // Draw bitmap text
        UI_PACKET_DATA* packet_data = (UI_PACKET_DATA*)packet->extended_data;  // array of texts
        for (u32 i = 0; i < packet_data->text_count; ++i) {
            UI_TEXT* text = packet_data->texts[i];
            shader_system_bind_instance(text->instance_id);

            if (!shader_system_uniform_set_by_index(data->diffuse_map_location, &text->data->atlas)) {
                PRINT_ERROR("Failed to apply bitmap font diffuse map uniform.");
                return false;
            }

            // TODO: font color.
            static Vector4 white_color = (Vector4){1.0f, 1.0f, 1.0f, 1.0f};  // white
            if (!shader_system_uniform_set_by_index(data->diffuse_color_location, &white_color)) {
                PRINT_ERROR("Failed to apply bitmap font diffuse color uniform.");
                return false;
            }
            b8 needs_update = text->render_frame_number != frame_number;
            shader_system_apply_instance(needs_update);

            // Sync the frame number.
            text->render_frame_number = frame_number;

            // Apply the locals
            Matrice4 model = transform_world_get(&text->transform);
            if(!shader_system_uniform_set_by_index(data->model_location, &model)) {
                PRINT_ERROR("Failed to apply model matrix for text");
            }

            ui_text_draw(text);
        }

        // UI system boxes, on top.
        if (packet_data->draw_list) {
            if (!box_batches_draw(data, packet_data->draw_list, &packet->projection_matrix, &packet->view_matrix, frame_number)) {
                PRINT_ERROR("Failed to draw UI boxes.");
            }
        }

        if (!renderer_renderpass_end(pass)) {
            PRINT_ERROR("render_view_ui_on_render pass index %u failed to end.", p);
            return false;
        }

        if (!shader_system_after_renderpass(shader_id) || !shader_system_after_renderpass(data->box_shader->id)) {
            PRINT_ERROR("shader_system_after_renderpass -> BUILTIN_RENDERPASS_UI failed. Render frame failed");
            return false;
        }
    }

    return true;
}
