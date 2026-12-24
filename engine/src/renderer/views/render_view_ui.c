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
#include "systems/ui_host_system.h"
#include "ui/ui_host.h"

// What all layers of one vertex format can draw in a frame; more is dropped.
#define UI_BOX_MAX_QUADS 16384
#define UI_MESH_MAX_VERTICES (128 * 1024)
#define UI_MESH_MAX_INDICES (384 * 1024)
// Buffers written every frame have a region per frame in flight (at most 2 in Vulkan) plus one spare, so
// the CPU never writes what the GPU may still be reading.
#define UI_BUFFER_REGIONS 3
#define UI_MAX_TEXTURES 64

typedef struct UI_TEXTURE_INSTANCE {
    const TEXTURE_MAP* map;  // 0: forgotten
    u32 instance_id;
    u64 frame_number;  // last frame its instance uniforms were applied
} UI_TEXTURE_INSTANCE;

// Draws one E_UI_VERTEX_FORMAT. Created when a UI first draws with it.
typedef struct UI_PIPELINE {
    b8 created;
    b8 failed;  // don't try again every frame
    SHADER* shader;
    u16 projection_location;
    u16 view_location;
    u16 diffuse_map_location;
    u16 diffuse_color_location;
    u16 model_location;
    u32 vertex_size;
    u32 max_vertices;           // per region
    u32 max_indices;            // per region; 0: only quads, without indices
    RENDER_BUFFER vertex_buffer;  // UI_BUFFER_REGIONS regions
    RENDER_BUFFER index_buffer;   // the same, or the quad pattern when max_indices is 0
    TEXTURE_MAP white_map;        // for commands without a texture
    UI_TEXTURE_INSTANCE textures[UI_MAX_TEXTURES];
    u32 texture_count;
} UI_PIPELINE;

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

    UI_PIPELINE pipelines[2];  // by E_UI_VERTEX_FORMAT
} RENDER_VIEW_UI_INTERNAL_DATA;

// The view whose shader instances sample the UIs' textures.
static RENDER_VIEW_UI_INTERNAL_DATA* active_data = 0;

//START UI plugins' draw data
static b8 pipeline_buffers_create(UI_PIPELINE* pipeline) {
    u64 vertex_bytes = (u64)pipeline->vertex_size * pipeline->max_vertices * UI_BUFFER_REGIONS;
    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_VERTEX_DYNAMIC, vertex_bytes, false, &pipeline->vertex_buffer) ||
        !renderer_renderbuffer_bind(&pipeline->vertex_buffer, 0)) {
        return false;
    }
    if (pipeline->max_indices) {
        return renderer_renderbuffer_create(RENDERBUFFER_TYPE_INDEX_DYNAMIC, sizeof(u32) * (u64)pipeline->max_indices * UI_BUFFER_REGIONS, false, &pipeline->index_buffer) &&
               renderer_renderbuffer_bind(&pipeline->index_buffer, 0);
    }
    u32 quad_count = pipeline->max_vertices / 4;
    u64 index_bytes = sizeof(u32) * 6 * (u64)quad_count;
    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_INDEX, index_bytes, false, &pipeline->index_buffer) ||
        !renderer_renderbuffer_bind(&pipeline->index_buffer, 0)) {
        return false;
    }
    u32* indices = yallocate_aligned(index_bytes, 4, MEMORY_TAG_RENDERER);
    for (u32 q = 0; q < quad_count; ++q) ui_quad_indices(q, &indices[q * 6]);
    b8 loaded = renderer_renderbuffer_load_range(&pipeline->index_buffer, 0, index_bytes, indices);
    yfree(indices);
    return loaded;
}

static b8 pipeline_create(RENDERPASS* pass, E_UI_VERTEX_FORMAT format, UI_PIPELINE* pipeline) {
    const char* shader_name = format == UI_VERTEX_FORMAT_BOX ? "shader.builtin.uibox" : "shader.builtin.uimesh";
    pipeline->vertex_size = format == UI_VERTEX_FORMAT_BOX ? sizeof(UI_VERTEX) : sizeof(UI_MESH_VERTEX);
    pipeline->max_vertices = format == UI_VERTEX_FORMAT_BOX ? UI_BOX_MAX_QUADS * 4 : UI_MESH_MAX_VERTICES;
    pipeline->max_indices = format == UI_VERTEX_FORMAT_BOX ? 0 : UI_MESH_MAX_INDICES;

    RESOURCE config_resource;
    if (!resource_system_load(shader_name, RESOURCE_TYPE_SHADER, 0, &config_resource)) {
        PRINT_ERROR("render_view_ui: failed to load shader '%s'.", shader_name);
        return false;
    }
    b8 created = shader_system_create(pass, (SHADER_CONFIG*)config_resource.data, renderer_get_backend_api());
    resource_system_unload(&config_resource);
    if (!created) {
        PRINT_ERROR("render_view_ui: failed to create shader '%s'.", shader_name);
        return false;
    }
    pipeline->shader = shader_system_get(shader_name);
    pipeline->projection_location = shader_system_uniform_index(pipeline->shader, "projection");
    pipeline->view_location = shader_system_uniform_index(pipeline->shader, "view");
    pipeline->diffuse_map_location = shader_system_uniform_index(pipeline->shader, "diffuse_texture");
    pipeline->diffuse_color_location = shader_system_uniform_index(pipeline->shader, "diffuse_color");
    pipeline->model_location = shader_system_uniform_index(pipeline->shader, "model");

    TEXTURE_MAP* white = &pipeline->white_map;
    white->texture = texture_system_get_default_diffuse_texture();
    white->use = TEXTURE_USE_MAP_DIFFUSE;
    white->filter_minify = white->filter_magnify = TEXTURE_FILTER_MODE_LINEAR;
    white->repeat_u = white->repeat_v = white->repeat_w = TEXTURE_REPEAT_CLAMP_TO_EDGE;
    if (!renderer_texture_map_resources_acquire(white)) {
        PRINT_ERROR("render_view_ui: failed to acquire a texture map.");
        return false;
    }
    if (!pipeline_buffers_create(pipeline)) {
        PRINT_ERROR("render_view_ui: failed to create the buffers for '%s'.", shader_name);
        return false;
    }
    return true;
}

static void pipeline_destroy(UI_PIPELINE* pipeline) {
    if (!pipeline->created) return;
    for (u32 i = 0; i < pipeline->texture_count; ++i) {
        if (pipeline->textures[i].map) renderer_shader_instance_resources_release(pipeline->shader, pipeline->textures[i].instance_id);
    }
    renderer_texture_map_resources_release(&pipeline->white_map);
    renderer_renderbuffer_destroy(&pipeline->vertex_buffer);
    renderer_renderbuffer_destroy(&pipeline->index_buffer);
    yzero_memory(pipeline, sizeof(UI_PIPELINE));
}

// The shader instance that samples this texture, made on first use.
static UI_TEXTURE_INSTANCE* texture_instance_get(UI_PIPELINE* pipeline, TEXTURE_MAP* map) {
    UI_TEXTURE_INSTANCE* instance = 0;
    for (u32 i = 0; i < pipeline->texture_count; ++i) {
        if (pipeline->textures[i].map == map) return &pipeline->textures[i];
        if (!pipeline->textures[i].map) instance = &pipeline->textures[i];
    }
    if (!instance) {
        if (pipeline->texture_count >= UI_MAX_TEXTURES) {
            PRINT_ERROR("render_view_ui: more than %u UI textures; increase UI_MAX_TEXTURES.", UI_MAX_TEXTURES);
            return 0;
        }
        instance = &pipeline->textures[pipeline->texture_count++];
        yzero_memory(instance, sizeof(UI_TEXTURE_INSTANCE));
    }
    TEXTURE_MAP* maps[1] = {map};
    if (!renderer_shader_instance_resources_acquire(pipeline->shader, maps, &instance->instance_id)) {
        PRINT_ERROR("render_view_ui: unable to acquire shader resources for a UI texture.");
        return 0;
    }
    instance->map = map;
    instance->frame_number = INVALID_ID_U64;
    return instance;
}

void render_view_ui_texture_forget(const TEXTURE_MAP* map) {
    if (!active_data || !map) return;
    for (u32 p = 0; p < 2; ++p) {
        UI_PIPELINE* pipeline = &active_data->pipelines[p];
        for (u32 i = 0; i < pipeline->texture_count; ++i) {
            if (pipeline->textures[i].map != map) continue;
            renderer_shader_instance_resources_release(pipeline->shader, pipeline->textures[i].instance_id);
            pipeline->textures[i].map = 0;
        }
    }
}

// Draws one plugin's commands. used: vertices and indices of earlier layers in this frame's region.
static b8 layer_draw(UI_PIPELINE* pipeline, const UI_DRAW_DATA* layer, u32* used_vertices, u32* used_indices, const Matrice4* projection, const Matrice4* view, u64 frame_number) {
    u32 vertex_count = layer->vertex_count;
    b8 quads = !layer->indices;
    if (quads != !pipeline->max_indices) {
        PRINT_ERROR("render_view_ui: UI_VERTEX_FORMAT_BOX draws quads without indices, UI_VERTEX_FORMAT_MESH needs indices.");
        return false;
    }
    // Too much of it: quads are cut off at the end, but an indexed mesh would lose random triangles.
    if (vertex_count > pipeline->max_vertices - *used_vertices) {
        if (!quads) return false;
        vertex_count = (pipeline->max_vertices - *used_vertices) / 4 * 4;
    }
    if (!quads && layer->index_count > pipeline->max_indices - *used_indices) return false;
    if (!vertex_count) return true;

    u64 region = frame_number % UI_BUFFER_REGIONS;
    u64 vertex_start = (region * pipeline->max_vertices + *used_vertices) * pipeline->vertex_size;
    u64 index_start = quads ? 0 : (region * pipeline->max_indices + *used_indices) * sizeof(u32);
    if (!renderer_renderbuffer_load_range(&pipeline->vertex_buffer, vertex_start, (u64)pipeline->vertex_size * vertex_count, layer->vertices) ||
        (!quads && !renderer_renderbuffer_load_range(&pipeline->index_buffer, index_start, sizeof(u32) * (u64)layer->index_count, layer->indices))) {
        PRINT_ERROR("render_view_ui: failed to upload UI vertices.");
        return false;
    }
    *used_vertices += vertex_count;
    if (!quads) *used_indices += layer->index_count;

    if (!shader_system_use_by_id(pipeline->shader->id)) {
        PRINT_ERROR("render_view_ui: failed to use the UI shader.");
        return false;
    }
    if (pipeline->shader->render_frame_number != frame_number) {
        shader_system_uniform_set_by_index(pipeline->projection_location, projection);
        shader_system_uniform_set_by_index(pipeline->view_location, view);
        shader_system_apply_global();
        pipeline->shader->render_frame_number = frame_number;
    }

    static const Vector4 white = {{{1.0f, 1.0f, 1.0f, 1.0f}}};
    Matrice4 identity = Matrice4_identity();
    for (u32 c = 0; c < layer->command_count; ++c) {
        const UI_DRAW_COMMAND* command = &layer->commands[c];
        if (command->vertex_offset >= vertex_count) continue;
        u32 index_count = command->index_count;
        if (quads && command->vertex_offset + index_count / 6 * 4 > vertex_count) index_count = (vertex_count - command->vertex_offset) / 4 * 6;
        if (!index_count || (!quads && command->first_index + index_count > layer->index_count)) continue;

        TEXTURE_MAP* map = command->texture ? ui_texture_map_get(command->texture) : &pipeline->white_map;
        UI_TEXTURE_INSTANCE* instance = texture_instance_get(pipeline, map);
        if (!instance) continue;
        shader_system_bind_instance(instance->instance_id);
        shader_system_uniform_set_by_index(pipeline->diffuse_map_location, map);
        shader_system_uniform_set_by_index(pipeline->diffuse_color_location, &white);
        b8 needs_update = instance->frame_number != frame_number;
        shader_system_apply_instance(needs_update);
        instance->frame_number = frame_number;
        shader_system_uniform_set_by_index(pipeline->model_location, &identity);

        renderer_scissor_set((Vector4){{{command->scissor.x, command->scissor.y, command->scissor.w, command->scissor.h}}});
        renderer_renderbuffer_draw(&pipeline->vertex_buffer, vertex_start + (u64)command->vertex_offset * pipeline->vertex_size, vertex_count - command->vertex_offset, true);
        renderer_renderbuffer_draw(&pipeline->index_buffer, index_start + (quads ? 0 : command->first_index) * sizeof(u32), index_count, false);
    }
    renderer_scissor_reset();
    return true;
}

static void layers_draw(RENDER_VIEW_UI_INTERNAL_DATA* data, const UI_DRAW_LAYERS* layers, const Matrice4* projection, const Matrice4* view, u64 frame_number) {
    u32 used_vertices[2] = {0}, used_indices[2] = {0};
    for (u32 i = 0; i < layers->count; ++i) {
        const UI_DRAW_DATA* layer = layers->layers[i];
        if ((u32)layer->format >= 2 || !data->pipelines[layer->format].created) continue;
        if (!layer_draw(&data->pipelines[layer->format], layer, &used_vertices[layer->format], &used_indices[layer->format], projection, view, frame_number)) {
            PRINT_ERROR("render_view_ui: UI layer %u not drawn: %u vertices, %u indices.", i, layer->vertex_count, layer->index_count);
        }
    }
}
//END UI plugins' draw data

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
        data->diffuse_map_location = shader_system_uniform_index(data->shader, "diffuse_texture");
        data->diffuse_color_location = shader_system_uniform_index(data->shader, "diffuse_color");
        data->model_location = shader_system_uniform_index(data->shader, "model");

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
        for (u32 i = 0; i < 2; ++i) pipeline_destroy(&data->pipelines[i]);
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

    out_packet->geometries = darray_create(GEOMETRY_RENDER_DATA);
    out_packet->view = self;

    // Set matrices, etc.
    out_packet->projection_matrix = internal_data->projection_matrix;
    out_packet->view_matrix = internal_data->view_matrix;

    // TODO: temp set extended data to the test text objects for now.
    out_packet->extended_data = linear_allocator_allocate(frame_allocator, sizeof(UI_PACKET_DATA));
    ycopy_memory(out_packet->extended_data, packet_data, sizeof(UI_PACKET_DATA));

    // Made here, before the frame's commands are recorded.
    for (u32 i = 0; packet_data->ui_layers && i < packet_data->ui_layers->count; ++i) {
        E_UI_VERTEX_FORMAT format = packet_data->ui_layers->layers[i]->format;
        if ((u32)format >= 2) continue;
        UI_PIPELINE* pipeline = &internal_data->pipelines[format];
        if (pipeline->created || pipeline->failed) continue;
        pipeline->created = pipeline_create(&self->passes[0], format, pipeline);
        pipeline->failed = !pipeline->created;
    }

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

        // The UI plugins, on top.
        if (packet_data->ui_layers) {
            layers_draw(data, packet_data->ui_layers, &packet->projection_matrix, &packet->view_matrix, frame_number);
        }

        if (!renderer_renderpass_end(pass)) {
            PRINT_ERROR("render_view_ui_on_render pass index %u failed to end.", p);
            return false;
        }

        b8 ended = shader_system_after_renderpass(shader_id);
        for (u32 i = 0; i < 2; ++i) {
            if (data->pipelines[i].created) ended &= shader_system_after_renderpass(data->pipelines[i].shader->id);
        }
        if (!ended) {
            PRINT_ERROR("shader_system_after_renderpass -> BUILTIN_RENDERPASS_UI failed. Render frame failed");
            return false;
        }
    }

    return true;
}
