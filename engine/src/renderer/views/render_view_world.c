#include "render_view_world.h"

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
#include "systems/camera_system.h"
#include "systems/light_system.h"
#include "renderer/renderer_frontend.h"
#include "renderer/shadow_map.h"
#include "renderer/gpu_driven.h"

#define WORLD_MAX_SHADOW_TARGETS 16
#define WORLD_GPU_CULL_MAX_INSTANCES 2048u
#define WORLD_GPU_CULL_FRUSTUM_STRIDE 256u

typedef struct RENDER_VIEW_WORLD_INTERNAL_DATA {
    SHADER* shader;
    f32 fov;
    f32 near_clip;
    f32 far_clip;
    Matrice4 projection_matrix;
    Camera* world_camera;
    Vector4 ambient_color;
    u32 render_mode;

    //START Directional shadow map pass state.
    SHADOW_MAP_CONFIG shadow_config;
    RENDERPASS shadow_pass;
    TEXTURE shadow_depth_textures[WORLD_MAX_SHADOW_TARGETS];
    TEXTURE_MAP shadow_maps[WORLD_MAX_SHADOW_TARGETS];
    b8 shadow_layout_ready[WORLD_MAX_SHADOW_TARGETS];
    u8 shadow_target_count;
    SHADER* shadow_shader;
    u16 shadow_light_space_location;
    u16 shadow_model_location;
    b8 shadow_ready;
    //END Directional shadow map pass state.

    //START GPU-driven compute frustum culling state.
    GPU_DRIVEN_CULLER gpu_culler;
    RENDER_BUFFER cull_frustum_ubo;
    RENDER_BUFFER cull_instances_ssbo;
    RENDER_BUFFER cull_buckets_ssbo;
    RENDER_BUFFER cull_indirect_buf;
    RENDER_BUFFER cull_visible_indices_ssbo;
    GPU_INSTANCE_DATA* cull_instances_cpu;
    GPU_DRAW_BUCKET* cull_buckets_cpu;
    RHI_DRAW_INDEXED_INDIRECT_COMMAND* cull_commands_cpu;
    RHI_MDI_WORLD_DRAW_ITEM* mdi_items_cpu;
    RENDER_BUFFER shadow_indirect_buf;
    Matrice4* shadow_models_cpu;
    RHI_DRAW_INDEXED_INDIRECT_COMMAND* shadow_commands_cpu;
    u32 cull_slot_count;
    b8 gpu_cull_ready;
    b8 shadow_mdi_ready;
    //END GPU-driven compute frustum culling state.

    //START Lazy 1M-cube GPU-driven stress scene state.
    GPU_CUBE_CULLER cube_culler;
    RENDER_BUFFER cube_instances_ssbo;
    RENDER_BUFFER cube_visible_indices_ssbo;
    RENDER_BUFFER cube_cull_ubo;
    RENDER_BUFFER cube_indirect_buf;
    Vector4* cube_cpu_pos_scale;
    u32* cube_cpu_visible_indices;
    u32 cube_allocated_count;
    u32 cube_slot_count;
    b8 cube_ready;
    //END Lazy 1M-cube GPU-driven stress scene state.

    //START Hi-Z depth pyramid occlusion culling state (2 ping-pong slots).
    GPU_HIZ_BUILDER hiz_builder;
    RENDER_BUFFER hiz_pyramid_ssbo;
    RENDER_BUFFER hiz_build_ubo;
    Matrice4 hiz_prev_view_proj;
    u32 hiz_last_slot;
    u32 hiz_next_slot;
    b8 hiz_ready;
    b8 hiz_history_valid;
    //END Hi-Z depth pyramid occlusion culling state.
} RENDER_VIEW_WORLD_INTERNAL_DATA;

static void world_hiz_destroy(RENDER_VIEW_WORLD_INTERNAL_DATA* data) {
    if (!data) {
        return;
    }
    gpu_hiz_builder_destroy(&data->hiz_builder);
    if (data->hiz_pyramid_ssbo.internal_data) {
        renderer_renderbuffer_unbind(&data->hiz_pyramid_ssbo);
        renderer_renderbuffer_destroy(&data->hiz_pyramid_ssbo);
    }
    if (data->hiz_build_ubo.internal_data) {
        renderer_renderbuffer_unbind(&data->hiz_build_ubo);
        renderer_renderbuffer_destroy(&data->hiz_build_ubo);
    }
    data->hiz_ready = false;
    data->hiz_history_valid = false;
    data->hiz_last_slot = 0;
    data->hiz_next_slot = 0;
}

static void world_cube_stress_destroy(RENDER_VIEW_WORLD_INTERNAL_DATA* data) {
    if (!data) {
        return;
    }
    gpu_cube_culler_destroy(&data->cube_culler);
    if (data->cube_instances_ssbo.internal_data) {
        renderer_renderbuffer_unbind(&data->cube_instances_ssbo);
        renderer_renderbuffer_destroy(&data->cube_instances_ssbo);
    }
    if (data->cube_visible_indices_ssbo.internal_data) {
        renderer_renderbuffer_unbind(&data->cube_visible_indices_ssbo);
        renderer_renderbuffer_destroy(&data->cube_visible_indices_ssbo);
    }
    if (data->cube_cull_ubo.internal_data) {
        renderer_renderbuffer_unbind(&data->cube_cull_ubo);
        renderer_renderbuffer_destroy(&data->cube_cull_ubo);
    }
    if (data->cube_indirect_buf.internal_data) {
        renderer_renderbuffer_unbind(&data->cube_indirect_buf);
        renderer_renderbuffer_destroy(&data->cube_indirect_buf);
    }
    if (data->cube_cpu_pos_scale) {
        yfree(data->cube_cpu_pos_scale);
        data->cube_cpu_pos_scale = 0;
    }
    if (data->cube_cpu_visible_indices) {
        yfree(data->cube_cpu_visible_indices);
        data->cube_cpu_visible_indices = 0;
    }
    data->cube_allocated_count = 0;
    data->cube_ready = false;
}

static b8 world_cube_stress_ensure(RENDER_VIEW_WORLD_INTERNAL_DATA* data, u32 requested_count) {
    if (!data) {
        return false;
    }
    if (requested_count == 0) {
        if (data->cube_allocated_count > 0 || data->cube_ready) {
            renderer_device_wait_idle();
            world_cube_stress_destroy(data);
        }
        return false;
    }
    if (requested_count > 1000000u) {
        requested_count = 1000000u;
    }
    if (data->cube_ready && data->cube_allocated_count == requested_count) {
        return true;
    }

    renderer_device_wait_idle();
    world_cube_stress_destroy(data);

    u32 slots = data->cull_slot_count > 0 ? data->cull_slot_count : 1;
    data->cube_slot_count = slots;
    if (!gpu_cube_culler_create(&data->cube_culler)) {
        PRINT_WARNING("world_cube_stress: failed to create GPU cube culler; continuing with CPU culling.");
    }

    u64 inst_bytes = (u64)requested_count * sizeof(GPU_CUBE_INSTANCE);
    u64 vis_bytes = (u64)requested_count * sizeof(u32);
    u64 ubo_bytes = (u64)slots * 256u;
    u64 ind_bytes = (u64)slots * 256u;

    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_STORAGE, inst_bytes, false, &data->cube_instances_ssbo) ||
        !renderer_renderbuffer_bind(&data->cube_instances_ssbo, 0) ||
        !renderer_renderbuffer_create(RENDERBUFFER_TYPE_STORAGE, vis_bytes, false, &data->cube_visible_indices_ssbo) ||
        !renderer_renderbuffer_bind(&data->cube_visible_indices_ssbo, 0) ||
        !renderer_renderbuffer_create(RENDERBUFFER_TYPE_UNIFORM, ubo_bytes, false, &data->cube_cull_ubo) ||
        !renderer_renderbuffer_bind(&data->cube_cull_ubo, 0) ||
        !renderer_renderbuffer_create(RENDERBUFFER_TYPE_INDIRECT, ind_bytes, false, &data->cube_indirect_buf) ||
        !renderer_renderbuffer_bind(&data->cube_indirect_buf, 0)) {
        PRINT_ERROR("world_cube_stress: failed to create/bind GPU buffers for %u cubes.", requested_count);
        world_cube_stress_destroy(data);
        return false;
    }

    data->cube_cpu_pos_scale = yallocate_aligned((u64)requested_count * sizeof(Vector4), 16, MEMORY_TAG_RENDERER);
    data->cube_cpu_visible_indices = yallocate_aligned(vis_bytes, 8, MEMORY_TAG_RENDERER);
    if (!data->cube_cpu_pos_scale || !data->cube_cpu_visible_indices) {
        PRINT_ERROR("world_cube_stress: failed to allocate CPU scratch for %u cubes.", requested_count);
        world_cube_stress_destroy(data);
        return false;
    }

    const u32 chunk_cap = 65536u;
    GPU_CUBE_INSTANCE* chunk = yallocate_aligned((u64)chunk_cap * sizeof(GPU_CUBE_INSTANCE), 16, MEMORY_TAG_RENDERER);
    if (!chunk) {
        world_cube_stress_destroy(data);
        return false;
    }

    u32 dim = 1;
    while ((u64)dim * (u64)dim * (u64)dim < (u64)requested_count) {
        dim++;
    }
    const f32 spacing = 3.2f;
    const f32 half_ext = 0.65f;
    const f32 offset_xy = (f32)(dim - 1) * 0.5f * spacing;
    const f32 center_z = -(f32)dim * 1.6f - 10.0f;
    const f32 inv_dim = (dim > 1) ? (1.0f / (f32)(dim - 1)) : 1.0f;

    b8 upload_ok = true;
    u32 generated = 0;
    while (generated < requested_count) {
        u32 batch = requested_count - generated;
        if (batch > chunk_cap) {
            batch = chunk_cap;
        }
        for (u32 k = 0; k < batch; ++k) {
            u32 idx = generated + k;
            u32 ix = idx % dim;
            u32 iy = (idx / dim) % dim;
            u32 iz = idx / (dim * dim);

            f32 px = (f32)ix * spacing - offset_xy;
            f32 py = (f32)iy * spacing - offset_xy;
            f32 pz = center_z - ((f32)iz - (f32)(dim - 1) * 0.5f) * spacing;
            Vector4 ps = {{{px, py, pz, half_ext}}};
            Vector4 col = {{{
                0.20f + 0.80f * ((f32)ix * inv_dim),
                0.20f + 0.80f * ((f32)iy * inv_dim),
                0.20f + 0.80f * ((f32)iz * inv_dim),
                (f32)(idx & 255u) * (1.0f / 255.0f)}}};

            chunk[k].pos_scale = ps;
            chunk[k].color_phase = col;
            data->cube_cpu_pos_scale[idx] = ps;
        }
        if (!renderer_renderbuffer_load_range(&data->cube_instances_ssbo, (u64)generated * sizeof(GPU_CUBE_INSTANCE), (u64)batch * sizeof(GPU_CUBE_INSTANCE), chunk)) {
            upload_ok = false;
            break;
        }
        generated += batch;
    }
    yfree(chunk);

    if (!upload_ok) {
        PRINT_ERROR("world_cube_stress: failed to upload cube instances.");
        world_cube_stress_destroy(data);
        return false;
    }

    data->cube_allocated_count = requested_count;
    data->cube_ready = true;
    PRINT_INFO("Cube stress scene ready: %u cubes (%ux%ux%u lattice, %.1f MiB SSBO).", requested_count, dim, dim, dim, (f64)inst_bytes / (1024.0 * 1024.0));
    return true;
}

static void world_gpu_cull_destroy(RENDER_VIEW_WORLD_INTERNAL_DATA* data) {
    if (!data) {
        return;
    }
    gpu_driven_culler_destroy(&data->gpu_culler);
    if (data->cull_frustum_ubo.internal_data) {
        renderer_renderbuffer_unbind(&data->cull_frustum_ubo);
        renderer_renderbuffer_destroy(&data->cull_frustum_ubo);
    }
    if (data->cull_instances_ssbo.internal_data) {
        renderer_renderbuffer_unbind(&data->cull_instances_ssbo);
        renderer_renderbuffer_destroy(&data->cull_instances_ssbo);
    }
    if (data->cull_buckets_ssbo.internal_data) {
        renderer_renderbuffer_unbind(&data->cull_buckets_ssbo);
        renderer_renderbuffer_destroy(&data->cull_buckets_ssbo);
    }
    if (data->cull_indirect_buf.internal_data) {
        renderer_renderbuffer_unbind(&data->cull_indirect_buf);
        renderer_renderbuffer_destroy(&data->cull_indirect_buf);
    }
    if (data->cull_visible_indices_ssbo.internal_data) {
        renderer_renderbuffer_unbind(&data->cull_visible_indices_ssbo);
        renderer_renderbuffer_destroy(&data->cull_visible_indices_ssbo);
    }
    if (data->cull_instances_cpu) {
        yfree(data->cull_instances_cpu);
        data->cull_instances_cpu = 0;
    }
    if (data->cull_buckets_cpu) {
        yfree(data->cull_buckets_cpu);
        data->cull_buckets_cpu = 0;
    }
    if (data->cull_commands_cpu) {
        yfree(data->cull_commands_cpu);
        data->cull_commands_cpu = 0;
    }
    if (data->mdi_items_cpu) {
        yfree(data->mdi_items_cpu);
        data->mdi_items_cpu = 0;
    }
    if (data->shadow_indirect_buf.internal_data) {
        renderer_renderbuffer_unbind(&data->shadow_indirect_buf);
        renderer_renderbuffer_destroy(&data->shadow_indirect_buf);
    }
    if (data->shadow_models_cpu) {
        yfree(data->shadow_models_cpu);
        data->shadow_models_cpu = 0;
    }
    if (data->shadow_commands_cpu) {
        yfree(data->shadow_commands_cpu);
        data->shadow_commands_cpu = 0;
    }
    data->cull_slot_count = 0;
    data->gpu_cull_ready = false;
    data->shadow_mdi_ready = false;
}

/** @brief A private structure used to sort geometry by distance from the camera. */
typedef struct GEOMETRY_DISTANCE {
    /** @brief The geometry render data. */
    GEOMETRY_RENDER_DATA g;
    /** @brief The distance from the camera. */
    f32 distance;
} GEOMETRY_DISTANCE;

/**
 * @brief A private, recursive, in-place sort function for geometry_distance structures.
 *
 * @param arr The array of geometry_distance structures to be sorted.
 * @param low_index The low index to start the sort from (typically 0)
 * @param high_index The high index to end with (typically the array length - 1)
 * @param ascending True to sort in ascending order; otherwise descending.
 */
static void quick_sort(GEOMETRY_DISTANCE arr[], i32 low_index, i32 high_index, b8 ascending);

static b8 render_view_on_event(u16 code, void* sender, void* listener_inst, EVENT_CONTEXT context) {
    RENDER_VIEW* self = (RENDER_VIEW*)listener_inst;
    if (!self) {
        return false;
    }
    RENDER_VIEW_WORLD_INTERNAL_DATA* data = (RENDER_VIEW_WORLD_INTERNAL_DATA*)self->internal_data;
    if (!data) {
        return false;
    }

    switch (code) {
        case EVENT_CODE_SET_RENDER_MODE: {
            i32 mode = context.data.i32[0];
            switch (mode) {
                default:
                case RENDERER_VIEW_MODE_DEFAULT:
                    PRINT_DEBUG("Renderer mode set to default.");
                    data->render_mode = RENDERER_VIEW_MODE_DEFAULT;
                    break;
                case RENDERER_VIEW_MODE_LIGHTING:
                    PRINT_DEBUG("Renderer mode set to lighting.");
                    data->render_mode = RENDERER_VIEW_MODE_LIGHTING;
                    break;
                case RENDERER_VIEW_MODE_NORMALS:
                    PRINT_DEBUG("Renderer mode set to normals.");
                    data->render_mode = RENDERER_VIEW_MODE_NORMALS;
                    break;
            }
            return true;
        }
        case EVENT_CODE_DEFAULT_RENDERTARGET_REFRESH_REQUIRED:
            render_view_system_render_targets_regenerate(self);
            // This needs to be consumed by other views, so consider it _not_ handled.
            return false;
    }

    // Event purposely not handled to allow other listeners to get this.
    return false;
}

b8 render_view_world_on_create(struct RENDER_VIEW* self) {
    if (self) {
        self->internal_data = yallocate_aligned(sizeof(RENDER_VIEW_WORLD_INTERNAL_DATA), 8, MEMORY_TAG_RENDERER);
        RENDER_VIEW_WORLD_INTERNAL_DATA* data = self->internal_data;

        // TODO: move to material system and get a reference here instead.
        // Builtin material shader.
        const char* shader_name = "shader.builtin.material";
        RESOURCE config_resource;
        if (!resource_system_load(shader_name, RESOURCE_TYPE_SHADER, 0, &config_resource)) {
            PRINT_ERROR("Failed to load builtin material shader.");
            return false;
        }
        SHADER_CONFIG* config = (SHADER_CONFIG*)config_resource.data;
        // NOTE: Assuming the first pass since that's all this view has.
        if (!shader_system_create(&self->passes[0], config, renderer_get_backend_api())) {
            PRINT_ERROR("Failed to load builtin material shader.");
            return false;
        }
        resource_system_unload(&config_resource);
        // Get either the custom shader override or the defined default.
        data->shader = shader_system_get(self->custom_shader_name ? self->custom_shader_name : shader_name);
        // TODO: Set from configuration.
        data->near_clip = 0.1f;
        data->far_clip = 1000.0f;
        data->fov = deg_to_rad(45.0f);

        // Default
        data->projection_matrix = Matrice4_perspective(data->fov, 1280 / 720.0f, data->near_clip, data->far_clip);

        data->world_camera = camera_system_get_default();

        // TODO: Obtain from scene
        data->ambient_color = (Vector4){0.25f, 0.25f, 0.25f, 1.0f};

        // Listen for mode changes.
        if (!event_register(EVENT_CODE_SET_RENDER_MODE, self, render_view_on_event)) {
            PRINT_ERROR("Unable to listen for render mode set event, creation failed.");
            return false;
        }

        if (!event_register(EVENT_CODE_DEFAULT_RENDERTARGET_REFRESH_REQUIRED, self, render_view_on_event)) {
            PRINT_ERROR("Unable to listen for refresh required event, creation failed.");
            return false;
        }

        //START Directional shadow map setup.
        data->shadow_ready = false;
        yzero_memory(data->shadow_layout_ready, sizeof(data->shadow_layout_ready));
        data->shadow_config = shadow_map_config_default();
        u32 shadow_res = data->shadow_config.resolution;
        u8 attachment_count = renderer_window_attachment_count_get();
        if (attachment_count == 0) {
            attachment_count = 1;
        }
        if (attachment_count > WORLD_MAX_SHADOW_TARGETS) {
            attachment_count = WORLD_MAX_SHADOW_TARGETS;
        }
        data->shadow_target_count = attachment_count;

        RENDER_TARGET_ATTACHMENT_CONFIG shadow_att_cfg = {0};
        shadow_att_cfg.type = RENDER_TARGET_ATTACHMENT_TYPE_DEPTH;
        shadow_att_cfg.source = RENDER_TARGET_ATTACHMENT_SOURCE_VIEW;
        shadow_att_cfg.load_operation = RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_DONT_CARE;
        shadow_att_cfg.store_operation = RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE;
        shadow_att_cfg.present_after = false;

        RENDERPASS_CONFIG shadow_pass_cfg = {0};
        shadow_pass_cfg.name = "renderpass.builtin.shadow";
        shadow_pass_cfg.depth = 1.0f;
        shadow_pass_cfg.stencil = 0;
        shadow_pass_cfg.render_area = (Vector4){{{0.0f, 0.0f, (f32)shadow_res, (f32)shadow_res}}};
        shadow_pass_cfg.clear_flags = RENDERPASS_CLEAR_DEPTH_BUFFER_FLAG;
        shadow_pass_cfg.render_target_count = data->shadow_target_count;
        shadow_pass_cfg.target.attachment_count = 1;
        shadow_pass_cfg.target.attachments = &shadow_att_cfg;

        if (renderer_renderpass_create(&shadow_pass_cfg, &data->shadow_pass)) {
            b8 maps_ok = true;
            for (u32 i = 0; i < data->shadow_target_count; ++i) {
                yzero_memory(&data->shadow_depth_textures[i], sizeof(TEXTURE));
                data->shadow_depth_textures[i].id = 0x7F000000u + i;
                data->shadow_depth_textures[i].type = TEXTURE_TYPE_2D;
                data->shadow_depth_textures[i].width = shadow_res;
                data->shadow_depth_textures[i].height = shadow_res;
                data->shadow_depth_textures[i].channel_count = 4;
                data->shadow_depth_textures[i].generation = 0;
                data->shadow_depth_textures[i].flags = TEXTURE_FLAG_DEPTH | TEXTURE_FLAG_IS_WRITEABLE;
                renderer_texture_create_writeable(&data->shadow_depth_textures[i]);

                RENDER_TARGET_ATTACHMENT shadow_att = {0};
                shadow_att.type = RENDER_TARGET_ATTACHMENT_TYPE_DEPTH;
                shadow_att.source = RENDER_TARGET_ATTACHMENT_SOURCE_VIEW;
                shadow_att.load_operation = RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_DONT_CARE;
                shadow_att.store_operation = RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE;
                shadow_att.present_after = false;
                shadow_att.texture = &data->shadow_depth_textures[i];
                renderer_render_target_create(1, &shadow_att, &data->shadow_pass, shadow_res, shadow_res, &data->shadow_pass.targets[i]);

                yzero_memory(&data->shadow_maps[i], sizeof(TEXTURE_MAP));
                data->shadow_maps[i].texture = &data->shadow_depth_textures[i];
                data->shadow_maps[i].filter_minify = TEXTURE_FILTER_MODE_NEAREST;
                data->shadow_maps[i].filter_magnify = TEXTURE_FILTER_MODE_NEAREST;
                data->shadow_maps[i].repeat_u = TEXTURE_REPEAT_CLAMP_TO_EDGE;
                data->shadow_maps[i].repeat_v = TEXTURE_REPEAT_CLAMP_TO_EDGE;
                data->shadow_maps[i].repeat_w = TEXTURE_REPEAT_CLAMP_TO_EDGE;
                data->shadow_maps[i].use = TEXTURE_USE_UNKNOWN;

                if (!renderer_texture_map_resources_acquire(&data->shadow_maps[i])) {
                    maps_ok = false;
                    break;
                }
            }

            RESOURCE shadow_shader_res;
            if (maps_ok && resource_system_load("shader.builtin.shadow", RESOURCE_TYPE_SHADER, 0, &shadow_shader_res)) {
                SHADER_CONFIG* shadow_shader_cfg = (SHADER_CONFIG*)shadow_shader_res.data;
                if (shader_system_create(&data->shadow_pass, shadow_shader_cfg, renderer_get_backend_api())) {
                    data->shadow_shader = shader_system_get("shader.builtin.shadow");
                    data->shadow_light_space_location = shader_system_uniform_index(data->shadow_shader, "light_space");
                    data->shadow_model_location = shader_system_uniform_index(data->shadow_shader, "model");
                    data->shadow_ready = true;
                    Matrice4 identities[SHADOW_MAP_CASCADE_COUNT];
                    for (u32 c = 0; c < SHADOW_MAP_CASCADE_COUNT; ++c) {
                        identities[c] = Matrice4_identity();
                    }
                    Vector4 zero_splits = Vector4_zero();
                    material_system_shadow_state_set(identities, &zero_splits, &data->shadow_maps[0]);
                }
                resource_system_unload(&shadow_shader_res);
            }
            if (!data->shadow_ready) {
                PRINT_WARNING("render_view_world_on_create: shadow map setup failed; continuing without shadows.");
            }
        }
        //END Directional shadow map setup.

        //START GPU-driven compute frustum culling setup.
        data->gpu_cull_ready = false;
        data->cull_slot_count = data->shadow_target_count > 0 ? data->shadow_target_count : 1;
        yzero_memory(&data->gpu_culler, sizeof(GPU_DRIVEN_CULLER));
        yzero_memory(&data->cull_frustum_ubo, sizeof(RENDER_BUFFER));
        yzero_memory(&data->cull_instances_ssbo, sizeof(RENDER_BUFFER));
        yzero_memory(&data->cull_buckets_ssbo, sizeof(RENDER_BUFFER));
        yzero_memory(&data->cull_indirect_buf, sizeof(RENDER_BUFFER));
        yzero_memory(&data->cull_visible_indices_ssbo, sizeof(RENDER_BUFFER));
        data->cull_instances_cpu = 0;
        data->cull_buckets_cpu = 0;
        data->cull_commands_cpu = 0;
        data->mdi_items_cpu = 0;
        yzero_memory(&data->shadow_indirect_buf, sizeof(RENDER_BUFFER));
        data->shadow_models_cpu = 0;
        data->shadow_commands_cpu = 0;
        data->shadow_mdi_ready = false;

        const u64 frustum_slot_size = WORLD_GPU_CULL_FRUSTUM_STRIDE;
        const u64 instances_slot_size = (u64)WORLD_GPU_CULL_MAX_INSTANCES * sizeof(GPU_INSTANCE_DATA);
        const u64 buckets_slot_size = (u64)WORLD_GPU_CULL_MAX_INSTANCES * sizeof(GPU_DRAW_BUCKET);
        const u64 indirect_slot_size = (u64)WORLD_GPU_CULL_MAX_INSTANCES * sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND);
        const u64 visible_slot_size = (u64)WORLD_GPU_CULL_MAX_INSTANCES * sizeof(u32);
        const u64 slots = (u64)data->cull_slot_count;

        b8 cull_ok = gpu_driven_culler_create(&data->gpu_culler);
        if (cull_ok) {
            cull_ok = renderer_renderbuffer_create(RENDERBUFFER_TYPE_UNIFORM, frustum_slot_size * slots, false, &data->cull_frustum_ubo) &&
                      renderer_renderbuffer_create(RENDERBUFFER_TYPE_STORAGE, instances_slot_size * slots, false, &data->cull_instances_ssbo) &&
                      renderer_renderbuffer_create(RENDERBUFFER_TYPE_STORAGE, buckets_slot_size * slots, false, &data->cull_buckets_ssbo) &&
                      renderer_renderbuffer_create(RENDERBUFFER_TYPE_INDIRECT, indirect_slot_size * slots, false, &data->cull_indirect_buf) &&
                      renderer_renderbuffer_create(RENDERBUFFER_TYPE_STORAGE, visible_slot_size * slots, false, &data->cull_visible_indices_ssbo);
        }
        if (cull_ok) {
            cull_ok = renderer_renderbuffer_bind(&data->cull_frustum_ubo, 0) &&
                      renderer_renderbuffer_bind(&data->cull_instances_ssbo, 0) &&
                      renderer_renderbuffer_bind(&data->cull_buckets_ssbo, 0) &&
                      renderer_renderbuffer_bind(&data->cull_indirect_buf, 0) &&
                      renderer_renderbuffer_bind(&data->cull_visible_indices_ssbo, 0);
        }
        if (cull_ok) {
            data->cull_instances_cpu = yallocate_aligned(instances_slot_size, 16, MEMORY_TAG_RENDERER);
            data->cull_buckets_cpu = yallocate_aligned(buckets_slot_size, 8, MEMORY_TAG_RENDERER);
            data->cull_commands_cpu = yallocate_aligned(indirect_slot_size, 8, MEMORY_TAG_RENDERER);
            data->mdi_items_cpu = yallocate_aligned((u64)WORLD_GPU_CULL_MAX_INSTANCES * sizeof(RHI_MDI_WORLD_DRAW_ITEM), 8, MEMORY_TAG_RENDERER);
            cull_ok = data->cull_instances_cpu && data->cull_buckets_cpu && data->cull_commands_cpu && data->mdi_items_cpu;
        }
        if (cull_ok) {
            data->gpu_cull_ready = true;
            PRINT_INFO("GPU-driven compute frustum culler ready (%u slots, max %u instances).", data->cull_slot_count, WORLD_GPU_CULL_MAX_INSTANCES);
        } else {
            PRINT_WARNING("render_view_world_on_create: GPU-driven culler setup failed; falling back to CPU culling.");
            world_gpu_cull_destroy(data);
            world_cube_stress_destroy(data);
        }
        if (data->gpu_cull_ready) {
            const u64 shadow_ind_total = (u64)data->cull_slot_count * SHADOW_MAP_CASCADE_COUNT * (u64)WORLD_GPU_CULL_MAX_INSTANCES * sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND);
            if (renderer_renderbuffer_create(RENDERBUFFER_TYPE_INDIRECT, shadow_ind_total, false, &data->shadow_indirect_buf) &&
                renderer_renderbuffer_bind(&data->shadow_indirect_buf, 0)) {
                data->shadow_models_cpu = yallocate_aligned((u64)WORLD_GPU_CULL_MAX_INSTANCES * sizeof(Matrice4), 16, MEMORY_TAG_RENDERER);
                data->shadow_commands_cpu = yallocate_aligned(SHADOW_MAP_CASCADE_COUNT * (u64)WORLD_GPU_CULL_MAX_INSTANCES * sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND), 8, MEMORY_TAG_RENDERER);
                if (data->shadow_models_cpu && data->shadow_commands_cpu) {
                    data->shadow_mdi_ready = true;
                }
            }
            if (!data->shadow_mdi_ready) {
                if (data->shadow_indirect_buf.internal_data) {
                    renderer_renderbuffer_unbind(&data->shadow_indirect_buf);
                    renderer_renderbuffer_destroy(&data->shadow_indirect_buf);
                }
                if (data->shadow_models_cpu) {
                    yfree(data->shadow_models_cpu);
                    data->shadow_models_cpu = 0;
                }
                if (data->shadow_commands_cpu) {
                    yfree(data->shadow_commands_cpu);
                    data->shadow_commands_cpu = 0;
                }
            }
        }
        //END GPU-driven compute frustum culling setup.

        //START Hi-Z depth pyramid occlusion culling setup.
        yzero_memory(&data->hiz_builder, sizeof(GPU_HIZ_BUILDER));
        yzero_memory(&data->hiz_pyramid_ssbo, sizeof(RENDER_BUFFER));
        yzero_memory(&data->hiz_build_ubo, sizeof(RENDER_BUFFER));
        data->hiz_prev_view_proj = Matrice4_identity();
        data->hiz_last_slot = 0;
        data->hiz_next_slot = 0;
        data->hiz_ready = false;
        data->hiz_history_valid = false;

        if (data->gpu_cull_ready) {
            const u64 hiz_total_bytes = (u64)2u * (u64)GPU_HIZ_SLOT_FLOATS * sizeof(f32);
            const u64 hiz_ubo_bytes = (u64)2u * 256u;
            if (gpu_hiz_builder_create(&data->hiz_builder) &&
                renderer_renderbuffer_create(RENDERBUFFER_TYPE_STORAGE, hiz_total_bytes, false, &data->hiz_pyramid_ssbo) &&
                renderer_renderbuffer_bind(&data->hiz_pyramid_ssbo, 0) &&
                renderer_renderbuffer_create(RENDERBUFFER_TYPE_UNIFORM, hiz_ubo_bytes, false, &data->hiz_build_ubo) &&
                renderer_renderbuffer_bind(&data->hiz_build_ubo, 0)) {
                data->hiz_ready = true;
                PRINT_INFO("Hi-Z depth pyramid occlusion culling ready (%ux%u, %u mips, 2 slots).",
                           GPU_HIZ_BASE_WIDTH, GPU_HIZ_BASE_HEIGHT, GPU_HIZ_MIP_COUNT);
            } else {
                PRINT_WARNING("render_view_world_on_create: Hi-Z setup failed; occlusion culling disabled.");
                world_hiz_destroy(data);
            }
        }
        //END Hi-Z depth pyramid occlusion culling setup.

        return true;
    }

    PRINT_ERROR("render_view_world_on_create - Requires a valid pointer to a view.");
    return false;
}

void render_view_world_on_destroy(struct RENDER_VIEW* self) {
    if (self && self->internal_data) {
        RENDER_VIEW_WORLD_INTERNAL_DATA* data = (RENDER_VIEW_WORLD_INTERNAL_DATA*)self->internal_data;
        world_gpu_cull_destroy(data);
        world_cube_stress_destroy(data);
        world_hiz_destroy(data);
        if (data->shadow_ready) {
            material_system_shadow_state_set(0, 0, 0);
            for (u32 i = 0; i < data->shadow_target_count; ++i) {
                renderer_texture_map_resources_release(&data->shadow_maps[i]);
            }
            renderer_renderpass_destroy(&data->shadow_pass);
            for (u32 i = 0; i < data->shadow_target_count; ++i) {
                renderer_texture_destroy(&data->shadow_depth_textures[i]);
            }
            data->shadow_ready = false;
        }
        event_unregister(EVENT_CODE_SET_RENDER_MODE, self, render_view_on_event);

        // Unregister from the event.
        event_unregister(EVENT_CODE_DEFAULT_RENDERTARGET_REFRESH_REQUIRED, self, render_view_on_event);

        yfree(self->internal_data);
        self->internal_data = 0;
    }
}

void render_view_world_on_resize(struct RENDER_VIEW* self, u32 width, u32 height) {
    // Check if different. If so, regenerate projection matrix.
    if (width != self->width || height != self->height) {
        RENDER_VIEW_WORLD_INTERNAL_DATA* data = self->internal_data;

        self->width = width;
        self->height = height;
        f32 aspect = (f32)self->width / self->height;
        data->projection_matrix = Matrice4_perspective(data->fov, aspect, data->near_clip, data->far_clip);
        data->hiz_history_valid = false;

        for (u32 i = 0; i < self->renderpass_count; ++i) {
            self->passes[i].render_area.x = 0;
            self->passes[i].render_area.y = 0;
            self->passes[i].render_area.z = width;
            self->passes[i].render_area.w = height;
        }
    }
}

b8 render_view_world_on_packet_build(const struct RENDER_VIEW* self, struct LINEAR_ALLOCATOR* frame_allocator, void* data, struct RENDER_VIEW_PACKET* out_packet) {
    if (!self || !data || !out_packet) {
        PRINT_WARNING("render_view_world_on_packet_build requires valid pointer to view, packet, and data.");
        return false;
    }

    WORLD_PACKET_DATA* world_data = (WORLD_PACKET_DATA*)data;
    GEOMETRY_RENDER_DATA* geometry_data = world_data->world_geometries;
    GEOMETRY_RENDER_DATA* shadow_geometry_data = world_data->shadow_geometries;
    RENDER_VIEW_WORLD_INTERNAL_DATA* internal_data = (RENDER_VIEW_WORLD_INTERNAL_DATA*)self->internal_data;

    out_packet->geometries = darray_create(GEOMETRY_RENDER_DATA);
    out_packet->geometry_count = 0;
    out_packet->shadow_geometries = darray_create(GEOMETRY_RENDER_DATA);
    out_packet->shadow_geometry_count = 0;
    out_packet->view = self;

    // Set matrices, etc.
    out_packet->projection_matrix = internal_data->projection_matrix;
    out_packet->view_matrix = camera_view_get(internal_data->world_camera);
    out_packet->view_position = camera_position_get(internal_data->world_camera);
    out_packet->ambient_color = internal_data->ambient_color;

    // Obtain all geometries from the current scene.

    GEOMETRY_DISTANCE* geometry_distances = darray_create(GEOMETRY_DISTANCE);

    u32 geometry_data_count = darray_length(geometry_data);
    for (u32 i = 0; i < geometry_data_count; ++i) {
        GEOMETRY_RENDER_DATA* g_data = &geometry_data[i];
        if(!g_data->geometry) {
            continue;
        }

        // TODO: Add something to material to check for transparency.
        if ((g_data->geometry->material->diffuse_map.texture->flags & TEXTURE_FLAG_HAS_TRANSPARENCY) == 0) {
            // Only add meshes with _no_ transparency.
            darray_push(out_packet->geometries, geometry_data[i]);
            out_packet->geometry_count++;
        } else {
            // For meshes _with_ transparency, add them to a separate list to be sorted by distance later.
            // Get the center, extract the global position from the model matrix and add it to the center,
            // then calculate the distance between it and the camera, and finally save it to a list to be sorted.
            // NOTE: This isn't perfect for translucent meshes that intersect, but is enough for our purposes now.
            Vector3 center = Vector3_transform(g_data->geometry->center, g_data->model);
            f32 distance = Vector3_distance(center, internal_data->world_camera->position);

            GEOMETRY_DISTANCE gdist;
            gdist.distance = yabs(distance);
            gdist.g = geometry_data[i];

            darray_push(geometry_distances, gdist);
        }
    }

    // Sort the distances
    u32 geometry_count = darray_length(geometry_distances);
    quick_sort(geometry_distances, 0, geometry_count - 1, false);

    // Add them to the packet geometry.
    for (u32 i = 0; i < geometry_count; ++i) {
        darray_push(out_packet->geometries, geometry_distances[i].g);
        out_packet->geometry_count++;
    }

    // Clean up.
    darray_destroy(geometry_distances);

    if (shadow_geometry_data) {
        u32 shadow_data_count = darray_length(shadow_geometry_data);
        for (u32 i = 0; i < shadow_data_count; ++i) {
            if (!shadow_geometry_data[i].geometry) {
                continue;
            }
            darray_push(out_packet->shadow_geometries, shadow_geometry_data[i]);
            out_packet->shadow_geometry_count++;
        }
    }

    return true;
}

void render_view_world_on_packet_destroy(const struct RENDER_VIEW* self, struct RENDER_VIEW_PACKET* packet) {
    darray_destroy(packet->geometries);
    if (packet->shadow_geometries) {
        darray_destroy(packet->shadow_geometries);
    }
    yzero_memory(packet, sizeof(RENDER_VIEW_PACKET));
}

b8 render_view_world_on_render(const struct RENDER_VIEW* self, const struct RENDER_VIEW_PACKET* packet, u64 frame_number, u64 render_target_index) {
    RENDER_VIEW_WORLD_INTERNAL_DATA* data = self->internal_data;
    u32 shader_id = data->shader->id;

    //START Directional 4-cascade shadow atlas pass (2x2 tiles).
    RENDERER_GRAPHICS_SETTINGS gfx = renderer_graphics_settings_get();
    GEOMETRY_RENDER_DATA* shadow_geoms = packet->shadow_geometries ? packet->shadow_geometries : packet->geometries;
    u32 shadow_count = packet->shadow_geometries ? packet->shadow_geometry_count : packet->geometry_count;
    u32 target_idx = (render_target_index < data->shadow_target_count) ? (u32)render_target_index : 0;
    if (gfx.shadows_enabled && data->shadow_ready && shadow_count > 0) {
        DIRECTIONAL_LIGHT* dir_light = light_system_directional_light_get();
        Vector3 light_dir = dir_light
            ? (Vector3){{{dir_light->data.direction.x, dir_light->data.direction.y, dir_light->data.direction.z}}}
            : (Vector3){{{-0.5f, -1.0f, -0.5f}}};
        Vector3 cam_forward = Matrice4_forward(packet->view_matrix);
        SHADOW_CASCADE_DATA cascades;
        shadow_map_compute_cascades(light_dir, packet->view_position, cam_forward, &data->shadow_config, &cascades);
        f32 half_res = (f32)(data->shadow_config.resolution / 2);

        const RHI_CAPABILITIES* shadow_caps = renderer_device_capabilities_get();
        b8 use_shadow_mdi = gfx.bindless_mdi_enabled && shadow_caps &&
                            shadow_caps->supports_multi_draw_indirect &&
                            data->shadow_mdi_ready && shadow_count <= WORLD_GPU_CULL_MAX_INSTANCES;
        u32 shadow_caster_count = 0;
        u32 shadow_total_cmds = 0;
        RHI_MDI_SHADOW_CASCADE_BATCH shadow_batches[SHADOW_MAP_CASCADE_COUNT];
        u64 shadow_slot_offset = 0;
        if (use_shadow_mdi) {
            for (u32 i = 0; i < shadow_count; ++i) {
                if (!shadow_geoms[i].geometry) {
                    use_shadow_mdi = false;
                    break;
                }
                u32 idx_count = 0, first_index = 0;
                i32 vertex_offset = 0;
                if (!renderer_geometry_mdi_info_get(shadow_geoms[i].geometry, &idx_count, &first_index, &vertex_offset)) {
                    use_shadow_mdi = false;
                    break;
                }
                data->shadow_models_cpu[shadow_caster_count++] = shadow_geoms[i].model;
            }
        }
        if (use_shadow_mdi && shadow_caster_count > 0) {
            u32 shadow_slot = (target_idx < data->cull_slot_count) ? target_idx : 0;
            u64 shadow_slot_size = (u64)SHADOW_MAP_CASCADE_COUNT * (u64)WORLD_GPU_CULL_MAX_INSTANCES * sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND);
            shadow_slot_offset = (u64)shadow_slot * shadow_slot_size;

            for (u32 c = 0; c < SHADOW_MAP_CASCADE_COUNT; ++c) {
                f32 tile_x = (f32)(c % 2) * half_res;
                f32 tile_y = (f32)(c / 2) * half_res;
                shadow_batches[c].light_space = cascades.light_spaces[c];
                shadow_batches[c].viewport = (Vector4){{{tile_x, tile_y + half_res, half_res, -half_res}}};
                shadow_batches[c].scissor = (Vector4){{{tile_x, tile_y, half_res, half_res}}};
                shadow_batches[c].indirect_offset = shadow_slot_offset + (u64)shadow_total_cmds * sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND);
                u32 c_draws = 0;
                for (u32 i = 0; i < shadow_caster_count; ++i) {
                    Matrice4 light_mvp = Matrice4_multiply(data->shadow_models_cpu[i], cascades.light_spaces[c]);
                    if (!shadow_map_aabb_intersects_light_space(
                            &light_mvp,
                            shadow_geoms[i].geometry->extents.min,
                            shadow_geoms[i].geometry->extents.max)) {
                        continue;
                    }
                    u32 idx_count = 0, first_index = 0;
                    i32 vertex_offset = 0;
                    renderer_geometry_mdi_info_get(shadow_geoms[i].geometry, &idx_count, &first_index, &vertex_offset);
                    RHI_DRAW_INDEXED_INDIRECT_COMMAND* cmd = &data->shadow_commands_cpu[shadow_total_cmds++];
                    cmd->index_count = idx_count;
                    cmd->instance_count = 1;
                    cmd->first_index = first_index;
                    cmd->vertex_offset = vertex_offset;
                    cmd->first_instance = i;
                    c_draws++;
                }
                shadow_batches[c].draw_count = c_draws;
            }
            if (shadow_total_cmds > 0) {
                use_shadow_mdi = renderer_renderbuffer_load_range(
                    &data->shadow_indirect_buf,
                    shadow_slot_offset,
                    (u64)shadow_total_cmds * sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND),
                    data->shadow_commands_cpu);
            }
        }

        renderer_gpu_timing_scope_begin(RHI_GPU_TIMING_SCOPE_SHADOW);
        if (renderer_renderpass_begin(&data->shadow_pass, &data->shadow_pass.targets[target_idx])) {
            b8 shadow_mdi_drawn = false;
            if (use_shadow_mdi && shadow_total_cmds > 0) {
                shadow_mdi_drawn = renderer_mdi_shadow_draw(
                    &data->shadow_pass,
                    data->shadow_models_cpu,
                    shadow_caster_count,
                    &data->shadow_indirect_buf,
                    shadow_batches,
                    SHADOW_MAP_CASCADE_COUNT);
            } else if (use_shadow_mdi && shadow_total_cmds == 0) {
                shadow_mdi_drawn = true;
            }

            if (!shadow_mdi_drawn && shader_system_use_by_id(data->shadow_shader->id)) {
                // Upload identity once so Vulkan's static global UBO is never overwritten mid-pass;
                // each draw multiplies model * light_spaces[c] into its per-draw local uniform / push constant.
                Matrice4 identity = Matrice4_identity();
                shader_system_uniform_set_by_index(data->shadow_light_space_location, &identity);
                shader_system_apply_global();

                for (u32 c = 0; c < SHADOW_MAP_CASCADE_COUNT; ++c) {
                    f32 tile_x = (f32)(c % 2) * half_res;
                    f32 tile_y = (f32)(c / 2) * half_res;
                    renderer_viewport_set((Vector4){{{tile_x, tile_y + half_res, half_res, -half_res}}});
                    renderer_scissor_set((Vector4){{{tile_x, tile_y, half_res, half_res}}});

                    for (u32 i = 0; i < shadow_count; ++i) {
                        Matrice4 light_mvp = Matrice4_multiply(shadow_geoms[i].model, cascades.light_spaces[c]);
                        if (shadow_geoms[i].geometry &&
                            !shadow_map_aabb_intersects_light_space(
                                &light_mvp,
                                shadow_geoms[i].geometry->extents.min,
                                shadow_geoms[i].geometry->extents.max)) {
                            continue;
                        }
                        shader_system_uniform_set_by_index(data->shadow_model_location, &light_mvp);
                        renderer_geometry_draw(&shadow_geoms[i]);
                    }
                }
            }

            renderer_renderpass_end(&data->shadow_pass);
            renderer_gpu_timing_scope_end(RHI_GPU_TIMING_SCOPE_SHADOW);
            renderer_texture_transition(&data->shadow_depth_textures[target_idx], RHI_RESOURCE_STATE_DEPTH_ATTACHMENT, RHI_RESOURCE_STATE_SHADER_READ);
            data->shadow_layout_ready[target_idx] = true;
            material_system_shadow_state_set(cascades.light_spaces, &cascades.split_depths, &data->shadow_maps[target_idx]);
        } else {
            renderer_gpu_timing_scope_end(RHI_GPU_TIMING_SCOPE_SHADOW);
        }
    } else if (data->shadow_ready) {
        if (!data->shadow_layout_ready[target_idx]) {
            renderer_texture_transition(&data->shadow_depth_textures[target_idx], RHI_RESOURCE_STATE_UNDEFINED, RHI_RESOURCE_STATE_SHADER_READ);
            data->shadow_layout_ready[target_idx] = true;
        }
        Matrice4 disabled_light_spaces[SHADOW_MAP_CASCADE_COUNT];
        for (u32 c = 0; c < SHADOW_MAP_CASCADE_COUNT; ++c) {
            disabled_light_spaces[c] = Matrice4_identity();
            disabled_light_spaces[c].data[14] = -1.0f;
            disabled_light_spaces[c].data[15] = 1.0f;
        }
        Vector4 disabled_splits = Vector4_zero();
        material_system_shadow_state_set(disabled_light_spaces, &disabled_splits, &data->shadow_maps[target_idx]);
    }
    //END Directional 4-cascade shadow atlas pass (2x2 tiles).

    //START GPU-driven compute frustum culling & bindless MDI preparation (outside any active renderpass).
    renderer_gpu_timing_scope_begin(RHI_GPU_TIMING_SCOPE_WORLD);
    const RHI_CAPABILITIES* caps = renderer_device_capabilities_get();
    b8 use_bindless_mdi = gfx.bindless_mdi_enabled && caps &&
                          caps->supports_bindless && caps->supports_multi_draw_indirect &&
                          data->gpu_cull_ready && data->mdi_items_cpu && packet->geometry_count > 0;
    u32 opaque_mdi_count = 0;
    b8 mdi_commands_ready = false;
    b8 gpu_cull_active = false;
    u32 gpu_cull_count = 0;
    u64 indirect_slot_offset = 0;

    if (data->gpu_cull_ready && packet->geometry_count > 0) {
        const u64 frustum_slot_size = WORLD_GPU_CULL_FRUSTUM_STRIDE;
        const u64 instances_slot_size = (u64)WORLD_GPU_CULL_MAX_INSTANCES * sizeof(GPU_INSTANCE_DATA);
        const u64 buckets_slot_size = (u64)WORLD_GPU_CULL_MAX_INSTANCES * sizeof(GPU_DRAW_BUCKET);
        const u64 indirect_slot_size = (u64)WORLD_GPU_CULL_MAX_INSTANCES * sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND);
        const u64 visible_slot_size = (u64)WORLD_GPU_CULL_MAX_INSTANCES * sizeof(u32);

        u32 cull_slot = (target_idx < data->cull_slot_count) ? target_idx : 0;
        u64 frustum_offset = (u64)cull_slot * frustum_slot_size;
        u64 instances_offset = (u64)cull_slot * instances_slot_size;
        u64 buckets_offset = (u64)cull_slot * buckets_slot_size;
        indirect_slot_offset = (u64)cull_slot * indirect_slot_size;
        u64 visible_offset = (u64)cull_slot * visible_slot_size;

        u32 max_count = packet->geometry_count < WORLD_GPU_CULL_MAX_INSTANCES ? packet->geometry_count : WORLD_GPU_CULL_MAX_INSTANCES;
        if (use_bindless_mdi) {
            for (u32 i = 0; i < max_count; ++i) {
                GEOMETRY* g = packet->geometries[i].geometry;
                if (!g) {
                    break;
                }
                MATERIAL* m = g->material ? g->material : material_system_get_default();
                if (!m || !m->diffuse_map.texture || (m->diffuse_map.texture->flags & TEXTURE_FLAG_HAS_TRANSPARENCY) != 0) {
                    break;
                }
                u32 idx_count = 0;
                u32 first_index = 0;
                i32 vertex_offset = 0;
                if (!renderer_geometry_mdi_info_get(g, &idx_count, &first_index, &vertex_offset)) {
                    break;
                }
                data->mdi_items_cpu[opaque_mdi_count].model = packet->geometries[i].model;
                data->mdi_items_cpu[opaque_mdi_count].diffuse_color = m->diffuse_color;
                data->mdi_items_cpu[opaque_mdi_count].shininess = m->shiness;
                data->mdi_items_cpu[opaque_mdi_count].diffuse_map = &m->diffuse_map;
                data->mdi_items_cpu[opaque_mdi_count].specular_map = &m->specular_map;
                data->mdi_items_cpu[opaque_mdi_count].normal_map = &m->normal_map;

                data->cull_commands_cpu[opaque_mdi_count].index_count = idx_count;
                data->cull_commands_cpu[opaque_mdi_count].instance_count = gfx.gpu_culling_enabled ? 0u : 1u;
                data->cull_commands_cpu[opaque_mdi_count].first_index = first_index;
                data->cull_commands_cpu[opaque_mdi_count].vertex_offset = vertex_offset;
                data->cull_commands_cpu[opaque_mdi_count].first_instance = opaque_mdi_count;
                opaque_mdi_count++;
            }
        }

        if (use_bindless_mdi && opaque_mdi_count > 0) {
            if (gfx.gpu_culling_enabled && data->world_camera) {
                f32 aspect = (self->width > 0 && self->height > 0) ? (f32)self->width / (f32)self->height : (1280.0f / 720.0f);
                Vector3 forward = camera_forward(data->world_camera);
                Vector3 right = camera_right(data->world_camera);
                Vector3 up = camera_up(data->world_camera);
                Frustum frustum = frustum_create(&data->world_camera->position, &forward, &right, &up, aspect, data->fov, data->near_clip, data->far_clip);
                GPU_FRUSTUM_UNIFORM frustum_ubo;
                gpu_driven_frustum_pack(&frustum, opaque_mdi_count, opaque_mdi_count, &frustum_ubo);
                if (gfx.hiz_occlusion_enabled && data->hiz_ready && data->hiz_history_valid) {
                    frustum_ubo.prev_view_proj = data->hiz_prev_view_proj;
                    frustum_ubo.hiz_enabled = 1u;
                    frustum_ubo.hiz_slot_offset_floats = data->hiz_last_slot * GPU_HIZ_SLOT_FLOATS;
                    frustum_ubo.hiz_width = GPU_HIZ_BASE_WIDTH;
                    frustum_ubo.hiz_height = GPU_HIZ_BASE_HEIGHT;
                }

                for (u32 i = 0; i < opaque_mdi_count; ++i) {
                    GEOMETRY* g = packet->geometries[i].geometry;
                    Vector3 extents_max = Vector3_multiply_Matrice4(g->extents.max, packet->geometries[i].model);
                    Vector3 center = Vector3_multiply_Matrice4(g->center, packet->geometries[i].model);
                    Vector3 half_extents = {
                        yabs(extents_max.x - center.x),
                        yabs(extents_max.y - center.y),
                        yabs(extents_max.z - center.z),
                    };
                    data->cull_instances_cpu[i].model = packet->geometries[i].model;
                    data->cull_instances_cpu[i].bounds_center_radius = (Vector4){{{center.x, center.y, center.z, 0.0f}}};
                    data->cull_instances_cpu[i].bounds_extents_pad = (Vector4){{{half_extents.x, half_extents.y, half_extents.z, 0.0f}}};
                    data->cull_instances_cpu[i].bucket_index = i;
                    data->cull_instances_cpu[i].unique_id = packet->geometries[i].unique_id;
                    data->cull_instances_cpu[i].flags = GPU_INSTANCE_FLAG_ACTIVE | GPU_INSTANCE_FLAG_VISIBLE;
                    data->cull_instances_cpu[i].pad = 0;

                    data->cull_buckets_cpu[i].index_count = data->cull_commands_cpu[i].index_count;
                    data->cull_buckets_cpu[i].first_index = data->cull_commands_cpu[i].first_index;
                    data->cull_buckets_cpu[i].vertex_offset = data->cull_commands_cpu[i].vertex_offset;
                    data->cull_buckets_cpu[i].first_instance = i;
                    data->cull_buckets_cpu[i].max_instances = 1;
                }

                b8 upload_ok = renderer_renderbuffer_load_range(&data->cull_frustum_ubo, frustum_offset, sizeof(GPU_FRUSTUM_UNIFORM), &frustum_ubo) &&
                               renderer_renderbuffer_load_range(&data->cull_instances_ssbo, instances_offset, (u64)opaque_mdi_count * sizeof(GPU_INSTANCE_DATA), data->cull_instances_cpu) &&
                               renderer_renderbuffer_load_range(&data->cull_buckets_ssbo, buckets_offset, (u64)opaque_mdi_count * sizeof(GPU_DRAW_BUCKET), data->cull_buckets_cpu) &&
                               renderer_renderbuffer_load_range(&data->cull_indirect_buf, indirect_slot_offset, (u64)opaque_mdi_count * sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND), data->cull_commands_cpu);
                if (upload_ok) {
                    RENDER_BUFFER* hiz_buf = data->hiz_ready ? &data->hiz_pyramid_ssbo : &data->cull_visible_indices_ssbo;
                    mdi_commands_ready = gpu_driven_culler_dispatch_slice(
                        &data->gpu_culler,
                        &data->cull_frustum_ubo, frustum_offset, frustum_slot_size,
                        &data->cull_instances_ssbo, instances_offset, instances_slot_size,
                        &data->cull_buckets_ssbo, buckets_offset, buckets_slot_size,
                        &data->cull_indirect_buf, indirect_slot_offset, indirect_slot_size,
                        &data->cull_visible_indices_ssbo, visible_offset, visible_slot_size,
                        hiz_buf,
                        opaque_mdi_count);
                }
            } else {
                mdi_commands_ready = renderer_renderbuffer_load_range(
                    &data->cull_indirect_buf,
                    indirect_slot_offset,
                    (u64)opaque_mdi_count * sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND),
                    data->cull_commands_cpu);
            }
        } else if (gfx.gpu_culling_enabled && data->world_camera) {
            gpu_cull_count = max_count;
            f32 aspect = (self->width > 0 && self->height > 0) ? (f32)self->width / (f32)self->height : (1280.0f / 720.0f);
            Vector3 forward = camera_forward(data->world_camera);
            Vector3 right = camera_right(data->world_camera);
            Vector3 up = camera_up(data->world_camera);
            Frustum frustum = frustum_create(&data->world_camera->position, &forward, &right, &up, aspect, data->fov, data->near_clip, data->far_clip);
            GPU_FRUSTUM_UNIFORM frustum_ubo;
            gpu_driven_frustum_pack(&frustum, gpu_cull_count, gpu_cull_count, &frustum_ubo);
            if (gfx.hiz_occlusion_enabled && data->hiz_ready && data->hiz_history_valid) {
                frustum_ubo.prev_view_proj = data->hiz_prev_view_proj;
                frustum_ubo.hiz_enabled = 1u;
                frustum_ubo.hiz_slot_offset_floats = data->hiz_last_slot * GPU_HIZ_SLOT_FLOATS;
                frustum_ubo.hiz_width = GPU_HIZ_BASE_WIDTH;
                frustum_ubo.hiz_height = GPU_HIZ_BASE_HEIGHT;
            }

            for (u32 i = 0; i < gpu_cull_count; ++i) {
                GEOMETRY* g = packet->geometries[i].geometry;
                if (g) {
                    Vector3 extents_max = Vector3_multiply_Matrice4(g->extents.max, packet->geometries[i].model);
                    Vector3 center = Vector3_multiply_Matrice4(g->center, packet->geometries[i].model);
                    Vector3 half_extents = {
                        yabs(extents_max.x - center.x),
                        yabs(extents_max.y - center.y),
                        yabs(extents_max.z - center.z),
                    };
                    data->cull_instances_cpu[i].model = packet->geometries[i].model;
                    data->cull_instances_cpu[i].bounds_center_radius = (Vector4){{{center.x, center.y, center.z, 0.0f}}};
                    data->cull_instances_cpu[i].bounds_extents_pad = (Vector4){{{half_extents.x, half_extents.y, half_extents.z, 0.0f}}};
                    data->cull_instances_cpu[i].bucket_index = i;
                    data->cull_instances_cpu[i].unique_id = packet->geometries[i].unique_id;
                    data->cull_instances_cpu[i].flags = GPU_INSTANCE_FLAG_ACTIVE | GPU_INSTANCE_FLAG_VISIBLE;
                    data->cull_instances_cpu[i].pad = 0;
                } else {
                    yzero_memory(&data->cull_instances_cpu[i], sizeof(GPU_INSTANCE_DATA));
                }
                u32 idx_count = g ? renderer_geometry_index_count_get(g) : 0;
                data->cull_buckets_cpu[i].index_count = idx_count;
                data->cull_buckets_cpu[i].first_index = 0;
                data->cull_buckets_cpu[i].vertex_offset = 0;
                data->cull_buckets_cpu[i].first_instance = i;
                data->cull_buckets_cpu[i].max_instances = 1;

                data->cull_commands_cpu[i].index_count = idx_count;
                data->cull_commands_cpu[i].instance_count = 0;
                data->cull_commands_cpu[i].first_index = 0;
                data->cull_commands_cpu[i].vertex_offset = 0;
                data->cull_commands_cpu[i].first_instance = 0;
            }

            b8 upload_ok = renderer_renderbuffer_load_range(&data->cull_frustum_ubo, frustum_offset, sizeof(GPU_FRUSTUM_UNIFORM), &frustum_ubo) &&
                           renderer_renderbuffer_load_range(&data->cull_instances_ssbo, instances_offset, (u64)gpu_cull_count * sizeof(GPU_INSTANCE_DATA), data->cull_instances_cpu) &&
                           renderer_renderbuffer_load_range(&data->cull_buckets_ssbo, buckets_offset, (u64)gpu_cull_count * sizeof(GPU_DRAW_BUCKET), data->cull_buckets_cpu) &&
                           renderer_renderbuffer_load_range(&data->cull_indirect_buf, indirect_slot_offset, (u64)gpu_cull_count * sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND), data->cull_commands_cpu);
            if (upload_ok) {
                RENDER_BUFFER* hiz_buf = data->hiz_ready ? &data->hiz_pyramid_ssbo : &data->cull_visible_indices_ssbo;
                gpu_cull_active = gpu_driven_culler_dispatch_slice(
                    &data->gpu_culler,
                    &data->cull_frustum_ubo, frustum_offset, frustum_slot_size,
                    &data->cull_instances_ssbo, instances_offset, instances_slot_size,
                    &data->cull_buckets_ssbo, buckets_offset, buckets_slot_size,
                    &data->cull_indirect_buf, indirect_slot_offset, indirect_slot_size,
                    &data->cull_visible_indices_ssbo, visible_offset, visible_slot_size,
                    hiz_buf,
                    gpu_cull_count);
            }
        }
    }
    //END GPU-driven compute frustum culling & bindless MDI preparation.

    //START Lazy 1M-cube stress scene update & culling pass (outside any active renderpass).
    b8 cubes_active = world_cube_stress_ensure(data, gfx.cube_stress_count);
    u64 cube_indirect_offset = 0;
    if (cubes_active && data->world_camera) {
        u32 cube_slot = (target_idx < data->cube_slot_count) ? target_idx : 0;
        u64 cube_ubo_offset = (u64)cube_slot * 256u;
        cube_indirect_offset = (u64)cube_slot * 256u;

        f32 aspect = (self->width > 0 && self->height > 0) ? (f32)self->width / (f32)self->height : (1280.0f / 720.0f);
        Vector3 forward = camera_forward(data->world_camera);
        Vector3 right = camera_right(data->world_camera);
        Vector3 up = camera_up(data->world_camera);
        Frustum frustum = frustum_create(&data->world_camera->position, &forward, &right, &up, aspect, data->fov, data->near_clip, data->far_clip);
        GPU_CUBE_CULL_UNIFORM cull_u;
        for (u32 i = 0; i < 6; ++i) {
            cull_u.planes[i].x = frustum.sides[i].normal.x;
            cull_u.planes[i].y = frustum.sides[i].normal.y;
            cull_u.planes[i].z = frustum.sides[i].normal.z;
            cull_u.planes[i].w = frustum.sides[i].distance;
        }
        cull_u.cube_count = data->cube_allocated_count;
        cull_u.pad0 = 0;
        cull_u.pad1 = 0;
        cull_u.pad2 = 0;
        if (gfx.hiz_occlusion_enabled && data->hiz_ready && data->hiz_history_valid) {
            cull_u.prev_view_proj = data->hiz_prev_view_proj;
            cull_u.hiz_enabled = 1u;
            cull_u.hiz_slot_offset_floats = data->hiz_last_slot * GPU_HIZ_SLOT_FLOATS;
            cull_u.hiz_width = GPU_HIZ_BASE_WIDTH;
            cull_u.hiz_height = GPU_HIZ_BASE_HEIGHT;
        } else {
            cull_u.prev_view_proj = Matrice4_identity();
            cull_u.hiz_enabled = 0u;
            cull_u.hiz_slot_offset_floats = 0u;
            cull_u.hiz_width = GPU_HIZ_BASE_WIDTH;
            cull_u.hiz_height = GPU_HIZ_BASE_HEIGHT;
        }

        if (gfx.gpu_culling_enabled && data->cube_culler.initialized) {
            RHI_DRAW_INDEXED_INDIRECT_COMMAND reset_cmd = {36u, 0u, 0u, 0, 0u};
            if (renderer_renderbuffer_load_range(&data->cube_cull_ubo, cube_ubo_offset, sizeof(GPU_CUBE_CULL_UNIFORM), &cull_u) &&
                renderer_renderbuffer_load_range(&data->cube_indirect_buf, cube_indirect_offset, sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND), &reset_cmd)) {
                RENDER_BUFFER* hiz_buf = data->hiz_ready ? &data->hiz_pyramid_ssbo : &data->cube_visible_indices_ssbo;
                cubes_active = gpu_cube_culler_dispatch_slice(
                    &data->cube_culler,
                    &data->cube_cull_ubo, cube_ubo_offset, 256u,
                    &data->cube_instances_ssbo,
                    &data->cube_indirect_buf, cube_indirect_offset, 256u,
                    &data->cube_visible_indices_ssbo,
                    hiz_buf,
                    data->cube_allocated_count);
            } else {
                cubes_active = false;
            }
        } else {
            GPU_FRUSTUM_UNIFORM cpu_frustum;
            gpu_driven_frustum_pack(&frustum, data->cube_allocated_count, 1, &cpu_frustum);
            u32 visible_count = 0;
            for (u32 i = 0; i < data->cube_allocated_count; ++i) {
                Vector4 ps = data->cube_cpu_pos_scale[i];
                Vector3 c = {{{ps.x, ps.y, ps.z}}};
                Vector3 e = {{{ps.w, ps.w, ps.w}}};
                if (gpu_driven_aabb_in_frustum(&cpu_frustum, c, e)) {
                    data->cube_cpu_visible_indices[visible_count++] = i;
                }
            }
            RHI_DRAW_INDEXED_INDIRECT_COMMAND cmd = {36u, visible_count, 0u, 0, 0u};
            b8 ok = renderer_renderbuffer_load_range(&data->cube_indirect_buf, cube_indirect_offset, sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND), &cmd);
            if (ok && visible_count > 0) {
                ok = renderer_renderbuffer_load_range(&data->cube_visible_indices_ssbo, 0, (u64)visible_count * sizeof(u32), data->cube_cpu_visible_indices);
            }
            cubes_active = ok;
        }
    } else {
        cubes_active = false;
    }
    //END Lazy 1M-cube stress scene update & culling pass.

    for (u32 p = 0; p < self->renderpass_count; ++p) {
        RENDERPASS* pass = &self->passes[p];
        if (!renderer_renderpass_begin(pass, &pass->targets[render_target_index])) {
            renderer_gpu_timing_scope_end(RHI_GPU_TIMING_SCOPE_WORLD);
            PRINT_ERROR("render_view_world_on_render pass index %u failed to start.", p);
            return false;
        }
        renderer_viewport_reset();
        renderer_scissor_reset();

        u32 count = packet->geometry_count;
        u32 start_idx = 0;
        b8 mdi_drawn = false;
        if (mdi_commands_ready && opaque_mdi_count > 0) {
            RHI_MDI_WORLD_GLOBALS mdi_globals;
            material_system_world_globals_get(
                &packet->projection_matrix,
                &packet->view_matrix,
                &packet->ambient_color,
                &packet->view_position,
                data->render_mode,
                &mdi_globals);
            if (renderer_mdi_world_draw(pass, &mdi_globals, data->mdi_items_cpu, opaque_mdi_count, &data->cull_indirect_buf, indirect_slot_offset)) {
                mdi_drawn = true;
                start_idx = opaque_mdi_count;
            }
        }

        if (!mdi_drawn || start_idx < count) {
            if (!shader_system_use_by_id(shader_id)) {
                renderer_renderpass_end(pass);
                renderer_gpu_timing_scope_end(RHI_GPU_TIMING_SCOPE_WORLD);
                PRINT_ERROR("Failed to use material shader. Render frame failed.");
                return false;
            }

            // Apply globals
            // TODO: Find a generic way to request data such as ambient color (which should be from a scene),
            // and mode (from the renderer)
            if (!material_system_apply_global(shader_id, frame_number, &packet->projection_matrix, &packet->view_matrix, &packet->ambient_color, &packet->view_position, data->render_mode)) {
                renderer_renderpass_end(pass);
                renderer_gpu_timing_scope_end(RHI_GPU_TIMING_SCOPE_WORLD);
                PRINT_ERROR("Failed to use apply globals for material shader. Render frame failed.");
                return false;
            }

            // Draw remaining (transparent or fallback) geometries.
            for (u32 i = start_idx; i < count; ++i) {
                MATERIAL* m = 0;
                if (packet->geometries[i].geometry->material) {
                    m = packet->geometries[i].geometry->material;
                } else {
                    m = material_system_get_default();
                }

                b8 needs_update = m->render_frame_number != frame_number;
                if (!material_system_apply_instance(m, needs_update)) {
                    PRINT_WARNING("Failed to apply material '%s'. Skipping draw.", m->name);
                    continue;
                } else {
                    m->render_frame_number = frame_number;
                }

                material_system_apply_local(m, &packet->geometries[i].model);

                if (gpu_cull_active && i < gpu_cull_count && data->cull_buckets_cpu[i].index_count > 0) {
                    renderer_geometry_draw_indirect(
                        &packet->geometries[i],
                        &data->cull_indirect_buf,
                        indirect_slot_offset + (u64)i * sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND));
                } else {
                    renderer_geometry_draw(&packet->geometries[i]);
                }
            }
        }

        if (cubes_active) {
            DIRECTIONAL_LIGHT* dir_light = light_system_directional_light_get();
            GPU_CUBE_DRAW_UNIFORM cube_draw_u;
            yzero_memory(&cube_draw_u, sizeof(cube_draw_u));
            cube_draw_u.view_proj = Matrice4_multiply(packet->view_matrix, packet->projection_matrix);
            cube_draw_u.light_dir = dir_light ? dir_light->data.direction : (Vector4){{{-0.5f, -1.0f, -0.5f, 0.0f}}};
            cube_draw_u.light_color = dir_light ? dir_light->data.color : (Vector4){{{1.0f, 0.96f, 0.90f, 1.0f}}};
            cube_draw_u.ambient_color = (Vector4){{{1.0f, 1.0f, 1.0f, 1.0f}}};
            cube_draw_u.camera_pos_time = (Vector4){{{packet->view_position.x, packet->view_position.y, packet->view_position.z, 0.0f}}};
            renderer_instanced_cubes_draw(
                pass,
                &cube_draw_u,
                sizeof(GPU_CUBE_DRAW_UNIFORM),
                &data->cube_instances_ssbo,
                &data->cube_visible_indices_ssbo,
                &data->cube_indirect_buf,
                cube_indirect_offset);
        }

        if (!renderer_renderpass_end(pass)) {
            renderer_gpu_timing_scope_end(RHI_GPU_TIMING_SCOPE_WORLD);
            PRINT_ERROR("render_view_world_on_render pass index %u failed to end.", p);
            return false;
        }

        if (!shader_system_after_renderpass(shader_id)) {
            renderer_gpu_timing_scope_end(RHI_GPU_TIMING_SCOPE_WORLD);
            PRINT_ERROR("shader_system_after_renderpass -> BUILTIN_RENDERPASS_WORLD failed. Render frame failed");
            return false;
        }
    }

    //START Build Hi-Z depth pyramid from this frame's depth buffer for next frame's occlusion culling.
    if (gfx.hiz_occlusion_enabled && gfx.gpu_culling_enabled && data->hiz_ready && self->renderpass_count > 0) {
        RENDERPASS* last_pass = &self->passes[self->renderpass_count - 1];
        RENDER_TARGET* rt = &last_pass->targets[render_target_index];
        TEXTURE* depth_tex = 0;
        for (u32 a = 0; a < rt->attachment_count; ++a) {
            if (rt->attachments[a].type == RENDER_TARGET_ATTACHMENT_TYPE_DEPTH && rt->attachments[a].texture) {
                depth_tex = rt->attachments[a].texture;
                break;
            }
        }
        if (depth_tex && (depth_tex->flags & TEXTURE_FLAG_DEPTH) != 0 && depth_tex->width > 0 && depth_tex->height > 0) {
            u32 write_slot = data->hiz_next_slot;
            u64 ubo_offset = (u64)write_slot * 256u;
            GPU_HIZ_BUILD_UNIFORM hiz_u;
            hiz_u.src_width = depth_tex->width;
            hiz_u.src_height = depth_tex->height;
            hiz_u.slot_offset_floats = write_slot * GPU_HIZ_SLOT_FLOATS;
            hiz_u.pad0 = 0;

            renderer_texture_transition(depth_tex, RHI_RESOURCE_STATE_DEPTH_ATTACHMENT, RHI_RESOURCE_STATE_SHADER_READ);
            if (renderer_renderbuffer_load_range(&data->hiz_build_ubo, ubo_offset, sizeof(GPU_HIZ_BUILD_UNIFORM), &hiz_u) &&
                gpu_hiz_builder_dispatch(&data->hiz_builder, &data->hiz_build_ubo, ubo_offset, 256u, depth_tex, &data->hiz_pyramid_ssbo)) {
                data->hiz_last_slot = write_slot;
                data->hiz_next_slot = (write_slot + 1u) % 2u;
                data->hiz_prev_view_proj = Matrice4_multiply(packet->view_matrix, packet->projection_matrix);
                data->hiz_history_valid = true;
            } else {
                data->hiz_history_valid = false;
            }
            renderer_texture_transition(depth_tex, RHI_RESOURCE_STATE_SHADER_READ, RHI_RESOURCE_STATE_DEPTH_ATTACHMENT);
        } else {
            data->hiz_history_valid = false;
        }
    } else {
        data->hiz_history_valid = false;
    }
    //END Build Hi-Z depth pyramid.

    renderer_gpu_timing_scope_end(RHI_GPU_TIMING_SCOPE_WORLD);
    return true;
}

// Quicksort for geometry_distance

static void swap(GEOMETRY_DISTANCE* a, GEOMETRY_DISTANCE* b) {
    GEOMETRY_DISTANCE temp = *a;
    *a = *b;
    *b = temp;
}

static i32 partition(GEOMETRY_DISTANCE arr[], i32 low_index, i32 high_index, b8 ascending) {
    GEOMETRY_DISTANCE pivot = arr[high_index];
    i32 i = (low_index - 1);

    for (i32 j = low_index; j <= high_index - 1; ++j) {
        if (ascending) {
            if (arr[j].distance < pivot.distance) {
                ++i;
                swap(&arr[i], &arr[j]);
            }
        } else {
            if (arr[j].distance > pivot.distance) {
                ++i;
                swap(&arr[i], &arr[j]);
            }
        }
    }
    swap(&arr[i + 1], &arr[high_index]);
    return i + 1;
}

static void quick_sort(GEOMETRY_DISTANCE arr[], i32 low_index, i32 high_index, b8 ascending) {
    if (low_index < high_index) {
        i32 partition_index = partition(arr, low_index, high_index, ascending);

        // Independently sort elements before and after the partition index.
        quick_sort(arr, low_index, partition_index - 1, ascending);
        quick_sort(arr, partition_index + 1, high_index, ascending);
    }
}
