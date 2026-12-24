#include "render_ui_draw.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "math/ymath.h"
#include "renderer/renderer_frontend.h"
#include "systems/resource_system.h"
#include "systems/shader_system.h"
#include "systems/texture_system.h"
#include "systems/ui_host_system.h"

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
    b8 failed;           // don't try again every frame
    b8 globals_applied;  // since the renderpass began, and since the other pipeline drew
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

static b8 pipeline_create(const UI_DRAWER_CONFIG* drawer_config, E_UI_VERTEX_FORMAT format, UI_PIPELINE* pipeline) {
    const char* file_name = format == UI_VERTEX_FORMAT_BOX ? "shader.builtin.uibox" : "shader.builtin.uimesh";
    pipeline->vertex_size = format == UI_VERTEX_FORMAT_BOX ? sizeof(UI_VERTEX) : sizeof(UI_MESH_VERTEX);
    pipeline->max_vertices = format == UI_VERTEX_FORMAT_BOX ? drawer_config->max_quads * 4 : drawer_config->max_mesh_vertices;
    pipeline->max_indices = format == UI_VERTEX_FORMAT_BOX ? 0 : drawer_config->max_mesh_indices;

    char shader_name[128];
    string_format(shader_name, "%s%s", file_name, drawer_config->shader_name_suffix);

    RESOURCE config_resource;
    if (!resource_system_load(file_name, RESOURCE_TYPE_SHADER, 0, &config_resource)) {
        PRINT_ERROR("ui_drawer: failed to load shader '%s'.", shader_name);
        return false;
    }
    SHADER_CONFIG shader_config = *(SHADER_CONFIG*)config_resource.data;
    shader_config.name = shader_name;
    b8 created = shader_system_create(drawer_config->pass, &shader_config, renderer_get_backend_api());
    resource_system_unload(&config_resource);
    if (!created) {
        PRINT_ERROR("ui_drawer: failed to create shader '%s'.", shader_name);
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
        PRINT_ERROR("ui_drawer: failed to acquire a texture map.");
        return false;
    }
    if (!pipeline_buffers_create(pipeline)) {
        PRINT_ERROR("ui_drawer: failed to create the buffers for '%s'.", shader_name);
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
            PRINT_ERROR("ui_drawer: more than %u UI textures; increase UI_MAX_TEXTURES.", UI_MAX_TEXTURES);
            return 0;
        }
        instance = &pipeline->textures[pipeline->texture_count++];
        yzero_memory(instance, sizeof(UI_TEXTURE_INSTANCE));
    }
    TEXTURE_MAP* maps[1] = {map};
    if (!renderer_shader_instance_resources_acquire(pipeline->shader, maps, &instance->instance_id)) {
        PRINT_ERROR("ui_drawer: unable to acquire shader resources for a UI texture.");
        return 0;
    }
    instance->map = map;
    instance->frame_number = INVALID_ID_U64;
    return instance;
}

void ui_drawer_texture_forget(UI_DRAWER* drawer, const TEXTURE_MAP* map) {
    for (u32 p = 0; p < 2; ++p) {
        UI_PIPELINE* pipeline = drawer->pipelines[p];
        for (u32 i = 0; pipeline && i < pipeline->texture_count; ++i) {
            if (!map || pipeline->textures[i].map != map) continue;
            renderer_shader_instance_resources_release(pipeline->shader, pipeline->textures[i].instance_id);
            pipeline->textures[i].map = 0;
        }
    }
}

b8 ui_drawer_draw(UI_DRAWER* drawer, const UI_DRAW_DATA* data, const Matrice4* projection, const Matrice4* view, const Matrice4* model, u64 frame_number) {
    UI_PIPELINE* pipeline = (u32)data->format < 2 ? drawer->pipelines[data->format] : 0;
    if (!pipeline || !pipeline->created) return true;  // its error was reported when it wasn't created
    u32* used_vertices = &drawer->used_vertices[data->format];
    u32* used_indices = &drawer->used_indices[data->format];
    u32 vertex_count = data->vertex_count;
    b8 quads = !data->indices;
    if (quads != !pipeline->max_indices) {
        PRINT_ERROR("ui_drawer: UI_VERTEX_FORMAT_BOX draws quads without indices, UI_VERTEX_FORMAT_MESH needs indices.");
        return false;
    }
    // Too much of it: quads are cut off at the end, but an indexed mesh would lose random triangles.
    if (vertex_count > pipeline->max_vertices - *used_vertices) {
        if (!quads) return false;
        vertex_count = (pipeline->max_vertices - *used_vertices) / 4 * 4;
    }
    if (!quads && data->index_count > pipeline->max_indices - *used_indices) return false;
    if (!vertex_count) return true;

    u64 region = drawer->region;
    u64 vertex_start = (region * pipeline->max_vertices + *used_vertices) * pipeline->vertex_size;
    u64 index_start = quads ? 0 : (region * pipeline->max_indices + *used_indices) * sizeof(u32);
    if (!renderer_renderbuffer_load_range(&pipeline->vertex_buffer, vertex_start, (u64)pipeline->vertex_size * vertex_count, data->vertices) ||
        (!quads && !renderer_renderbuffer_load_range(&pipeline->index_buffer, index_start, sizeof(u32) * (u64)data->index_count, data->indices))) {
        PRINT_ERROR("ui_drawer: failed to upload UI vertices.");
        return false;
    }
    *used_vertices += vertex_count;
    if (!quads) *used_indices += data->index_count;

    if (!shader_system_use_by_id(pipeline->shader->id)) {
        PRINT_ERROR("ui_drawer: failed to use the UI shader.");
        return false;
    }
    if (!pipeline->globals_applied) {
        renderer_shader_use(pipeline->shader);  // also if the pass before used it last
        shader_system_uniform_set_by_index(pipeline->projection_location, projection);
        shader_system_uniform_set_by_index(pipeline->view_location, view);
        shader_system_apply_global();
        UI_PIPELINE* other = drawer->pipelines[!data->format];
        if (other) other->globals_applied = false;
        pipeline->globals_applied = true;
    }

    static const Vector4 white = {{{1.0f, 1.0f, 1.0f, 1.0f}}};
    for (u32 c = 0; c < data->command_count; ++c) {
        const UI_DRAW_COMMAND* command = &data->commands[c];
        if (command->vertex_offset >= vertex_count) continue;
        u32 index_count = command->index_count;
        if (quads && command->vertex_offset + index_count / 6 * 4 > vertex_count) index_count = (vertex_count - command->vertex_offset) / 4 * 6;
        if (!index_count || (!quads && command->first_index + index_count > data->index_count)) continue;

        TEXTURE_MAP* map = command->texture ? ui_texture_map_get(command->texture) : &pipeline->white_map;
        UI_TEXTURE_INSTANCE* instance = texture_instance_get(pipeline, map);
        if (!instance) continue;
        shader_system_bind_instance(instance->instance_id);
        shader_system_uniform_set_by_index(pipeline->diffuse_map_location, map);
        shader_system_uniform_set_by_index(pipeline->diffuse_color_location, &white);
        b8 needs_update = instance->frame_number != frame_number;
        shader_system_apply_instance(needs_update);
        instance->frame_number = frame_number;
        shader_system_uniform_set_by_index(pipeline->model_location, model);

        renderer_scissor_set((Vector4){{{command->scissor.x, command->scissor.y, command->scissor.w, command->scissor.h}}});
        renderer_renderbuffer_draw(&pipeline->vertex_buffer, vertex_start + (u64)command->vertex_offset * pipeline->vertex_size, vertex_count - command->vertex_offset, true);
        renderer_renderbuffer_draw(&pipeline->index_buffer, index_start + (quads ? 0 : command->first_index) * sizeof(u32), index_count, false);
    }
    return true;
}

void ui_drawer_create(const UI_DRAWER_CONFIG* config, UI_DRAWER* out_drawer) {
    *out_drawer = (UI_DRAWER){.config = *config, .frame = INVALID_ID_U64};
}

void ui_drawer_destroy(UI_DRAWER* drawer) {
    for (u32 i = 0; i < 2; ++i) {
        if (!drawer->pipelines[i]) continue;
        pipeline_destroy(drawer->pipelines[i]);
        yfree(drawer->pipelines[i]);
    }
    yzero_memory(drawer, sizeof(UI_DRAWER));
}

b8 ui_drawer_prepare(UI_DRAWER* drawer, E_UI_VERTEX_FORMAT format) {
    if ((u32)format >= 2) return false;
    UI_PIPELINE* pipeline = drawer->pipelines[format];
    if (!pipeline) {
        pipeline = yallocate_aligned(sizeof(UI_PIPELINE), 8, MEMORY_TAG_RENDERER);
        yzero_memory(pipeline, sizeof(UI_PIPELINE));
        drawer->pipelines[format] = pipeline;
    }
    if (!pipeline->created && !pipeline->failed) {
        pipeline->created = pipeline_create(&drawer->config, format, pipeline);
        pipeline->failed = !pipeline->created;
    }
    return pipeline->created;
}

void ui_drawer_frame_begin(UI_DRAWER* drawer, u64 frame) {
    if (drawer->frame == frame) return;
    drawer->frame = frame;
    drawer->region = (drawer->region + 1) % UI_BUFFER_REGIONS;
    ui_drawer_rewind(drawer);
}

void ui_drawer_rewind(UI_DRAWER* drawer) {
    for (u32 i = 0; i < 2; ++i) drawer->used_vertices[i] = drawer->used_indices[i] = 0;
}

b8 ui_drawer_has_room(const UI_DRAWER* drawer, const UI_DRAW_DATA* data) {
    const UI_PIPELINE* pipeline = (u32)data->format < 2 ? drawer->pipelines[data->format] : 0;
    return !pipeline || (data->vertex_count <= pipeline->max_vertices - drawer->used_vertices[data->format] &&
                         (!data->indices || data->index_count <= pipeline->max_indices - drawer->used_indices[data->format]));
}

void ui_drawer_pass_begin(UI_DRAWER* drawer) {
    for (u32 i = 0; i < 2; ++i) {
        if (drawer->pipelines[i]) drawer->pipelines[i]->globals_applied = false;
    }
}

b8 ui_drawer_pass_ended(UI_DRAWER* drawer) {
    b8 ended = true;
    for (u32 i = 0; i < 2; ++i) {
        if (drawer->pipelines[i] && drawer->pipelines[i]->created) ended &= shader_system_after_renderpass(drawer->pipelines[i]->shader->id);
    }
    return ended;
}
