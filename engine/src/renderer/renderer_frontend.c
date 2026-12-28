#include "renderer_frontend.h"

#include "renderer/ambient_occlusion.h"
#include "renderer/picture_effects.h"
#include "renderer/camera_texture.h"
#include "renderer/skinning.h"
#include "renderer/debug_lines.h"
#include "renderer/render_commands.h"
#include "renderer/render_extract.h"
#include "renderer/render_graph.h"
#include "renderer/renderer_picture.h"
#include "renderer/views/render_view_ui.h"
#include "renderer/views/render_view_ui_depth.h"
#include "renderer/views/render_view_ui_panels.h"
#include "renderer/views/render_view_ui_windows.h"
#include "renderer/views/render_view_world.h"
#include <stdint.h>

#if defined(RENDER_EXTRACT_NO_THREADS)
#define RF_LOAD_ACQUIRE(p) (*(p))
#define RF_STORE_RELEASE(p, v) (*(p) = (v))
#define RF_FETCH_ADD(p, v) ((*(p)) += (v))
static void rf_stats_lock(u32* lock) { (void)lock; }
static void rf_stats_unlock(u32* lock) { (void)lock; }
#else
#include <stdatomic.h>
#define RF_LOAD_ACQUIRE(p) atomic_load_explicit((p), memory_order_acquire)
#define RF_STORE_RELEASE(p, v) atomic_store_explicit((p), (v), memory_order_release)
#define RF_FETCH_ADD(p, v) atomic_fetch_add_explicit((p), (v), memory_order_acq_rel)
static void rf_stats_lock(_Atomic u32* lock) {
    while (atomic_exchange_explicit(lock, 1u, memory_order_acquire) != 0u) {
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
        __asm__ volatile("pause" ::: "memory");
#elif defined(__aarch64__) || defined(__arm__)
        __asm__ volatile("yield" ::: "memory");
#endif
    }
}
static void rf_stats_unlock(_Atomic u32* lock) {
    atomic_store_explicit(lock, 0u, memory_order_release);
}
#endif

#include "core/logger.h"
#include "core/engine.h"
#include "core/thread_profiler.h"
#include "core/ymemory.h"
#include "core/yvar.h"
#include "core/metrics.h"
#include "core/frame_data.h"
#include "core/ystring.h"
#include "math/ymath.h"
#include "platform/cpu_topology.h"
#include "platform/platform.h"
#include "platform/platform_window.h"

#include "resources/resource_types.h"
#include "core/systems_manager.h"

#include "systems/resource_system.h"
#include "systems/texture_system.h"
#include "systems/material_shader_system.h"
#include "systems/material_system.h"
#include "systems/shader_system.h"
#include "systems/camera_system.h"
#include "systems/job_system.h"
#include "systems/light_system.h"
#include "systems/render_view_system.h"
#include "systems/layers_system.h"
#include "ui/ui_host.h"
#include "platform/xr/platform_xr.h"

// Max number of simultaneously uploaded geometries
#define RENDERER_MAX_GEOMETRY_COUNT 4096
// Of the vertex and index buffers all geometries share. They grow when they are full.
#define GEOMETRY_START_VERTICES (64 * 1024)
#define GEOMETRY_START_INDICES (128 * 1024)

typedef struct RENDERER_GEOMETRY_DATA {
    u32 id;
    u32 generation;
    u32 vertex_count;
    u32 vertex_element_size;
    u64 vertex_buffer_offset;
    u32 index_count;
    u32 index_element_size;
    u64 index_buffer_offset;
} RENDERER_GEOMETRY_DATA;

// Max number of cached GPU samplers shared across texture maps.
#define RENDERER_MAX_CACHED_SAMPLERS 64

// Everything between the world and a finished picture (HDR color, depth, bloom, ambient occlusion) exists once per output:
// one for each image of the window, and a few that the camera textures share. Outputs are told apart by their index.
#define RENDERER_MAX_HDR_TARGETS 20  // up to 16 images of the window, and the camera textures
#define CAMERA_OUTPUT_COUNT 4
#define CAMERA_OUTPUT_FIRST (RENDERER_MAX_HDR_TARGETS - CAMERA_OUTPUT_COUNT)
#define CAMERA_OUTPUT_MAX_PASSES 4
STATIC_ASSERT(PICTURE_EFFECTS_OUTPUTS == 1 + CAMERA_OUTPUT_COUNT && PICTURE_EFFECTS_MAX_TARGETS == RENDERER_MAX_HDR_TARGETS, "Effects over the picture have other outputs than the renderer.");
STATIC_ASSERT(RENDER_VIEW_UI_MAX_ATTACHMENTS == RENDERER_MAX_HDR_TARGETS, "Lines and panels would be missing in some outputs, such as the editor's Viewport.");

/** @brief The targets of a view's pass for a camera output. */
typedef struct CAMERA_OUTPUT_TARGET {
    const RENDERPASS* pass;
    RENDER_TARGET target;
    RENDER_TARGET_ATTACHMENT attachments[2];
} CAMERA_OUTPUT_TARGET;

/** @brief What camera textures are drawn with. They are drawn one after the other, so those of the same size share it. */
typedef struct CAMERA_OUTPUT {
    u32 width, height;                    // 0: never used
    const struct CAMERA_TEXTURE* user;    // the last one
    u64 used_frame;
    TEXTURE depth;
    u32 depth_generation;
    CAMERA_OUTPUT_TARGET targets[CAMERA_OUTPUT_MAX_PASSES];
    u32 target_count;
} CAMERA_OUTPUT;

typedef struct RENDERER_SAMPLER_CACHE_ENTRY {
    RHI_SAMPLER_DESC desc;
    RHI_SAMPLER handle;
} RENDERER_SAMPLER_CACHE_ENTRY;

typedef struct RENDERER_SYSTEM_STATE {
    RENDERER_PLUGIN plugin;
    RHI_CAPABILITIES capabilities;
    b8 capabilities_cached;
    b8 device_initialized;
    RENDER_BUFFER object_vertex_buffer;
    RENDER_BUFFER object_index_buffer;
    RENDERER_GEOMETRY_DATA geometries[RENDERER_MAX_GEOMETRY_COUNT];
    RENDERER_SAMPLER_CACHE_ENTRY sampler_cache[RENDERER_MAX_CACHED_SAMPLERS];
    u32 sampler_cache_count;
    RENDERER_FRAME_STATS current_frame_stats;
    RENDERER_FRAME_STATS last_frame_stats;
#if defined(RENDER_EXTRACT_NO_THREADS)
    u32 stats_lock;
    u64 presented_frames;
#else
    _Atomic u32 stats_lock;
    _Atomic u64 presented_frames;
#endif
    // Of about the last 256 frames. A moving camera needs new shadows only now and then.
    f32 average_shadow_draws;
    f32 average_gpu_shadow_ms;
    RENDER_GRAPH frame_graph;
    RENDER_EXTRACT_PIPELINE extract_pipeline;
    b8 render_flag_changed;
    //START HDR offscreen color targets & ACES tone-mapping pass.
    TEXTURE hdr_color_textures[RENDERER_MAX_HDR_TARGETS];
    b8 hdr_color_created[RENDERER_MAX_HDR_TARGETS];
    TEXTURE_MAP hdr_color_maps[RENDERER_MAX_HDR_TARGETS];
    b8 hdr_map_acquired[RENDERER_MAX_HDR_TARGETS];
    RENDERPASS tonemap_pass;
    SHADER* tonemap_shader;
    u16 tonemap_params_location;
    u16 tonemap_options_location;
    u16 tonemap_texture_location;
    u16 tonemap_bloom_texture_location;
    u16 tonemap_occlusion_texture_location;
    u32 tonemap_instance_ids[RENDERER_MAX_HDR_TARGETS];
    RENDER_BUFFER tonemap_vertex_buffer;
    u32 tonemap_target_widths[RENDERER_MAX_HDR_TARGETS];
    u32 tonemap_target_heights[RENDERER_MAX_HDR_TARGETS];
    u32 tonemap_target_generations[RENDERER_MAX_HDR_TARGETS];  // of the window's texture: a new swapchain can have the old size
    RENDERER_GRAPHICS_SETTINGS graphics_settings;
    SCENE_ANALYSIS scene_analysis;
    u8 tonemap_target_count;
    b8 tonemap_initialized;
    b8 tonemap_failed;
    //START Quarter-resolution HDR Bloom pass state (a = bright parts, b = blurred).
    TEXTURE bloom_a_textures[RENDERER_MAX_HDR_TARGETS];
    TEXTURE bloom_b_textures[RENDERER_MAX_HDR_TARGETS];
    b8 bloom_tex_created[RENDERER_MAX_HDR_TARGETS];
    TEXTURE_MAP bloom_a_maps[RENDERER_MAX_HDR_TARGETS];
    TEXTURE_MAP bloom_b_maps[RENDERER_MAX_HDR_TARGETS];
    b8 bloom_map_acquired[RENDERER_MAX_HDR_TARGETS];
    RENDERPASS bloom_pass;
    RENDER_TARGET bloom_targets_b[RENDERER_MAX_HDR_TARGETS];
    RENDER_TARGET_ATTACHMENT bloom_b_attachments[RENDERER_MAX_HDR_TARGETS];
    b8 bloom_target_created[RENDERER_MAX_HDR_TARGETS];
    u32 bloom_widths[RENDERER_MAX_HDR_TARGETS];
    u32 bloom_heights[RENDERER_MAX_HDR_TARGETS];
    SHADER* bloom_shader;
    u16 bloom_settings_location;
    u16 bloom_pass_params_location;
    u16 bloom_source_texture_location;
    u32 bloom_extract_instance_ids[RENDERER_MAX_HDR_TARGETS];
    u32 bloom_blur_instance_ids[RENDERER_MAX_HDR_TARGETS];
    b8 bloom_initialized;
    b8 bloom_failed;
    AMBIENT_OCCLUSION ambient_occlusion;
    b8 ambient_occlusion_drawn;  // in this frame
    PICTURE_EFFECTS picture_effects;
    // Of the picture that is being drawn.
    PICTURE_PLAN picture_plan;
    // Its linear light when all effects are done: the world's HDR color without any.
    TEXTURE_MAP* light_map;
    //END Quarter-resolution HDR Bloom pass state.
    //END HDR offscreen color targets & ACES tone-mapping pass.
    // Per-pass state cache (reset on renderpass begin/end).
    b8 in_renderpass;
    // For passes that continue in the one before them, see renderer_renderpass_keep_open().
    b8 keep_pass_open;
    RENDERPASS* open_pass;
    RENDER_TARGET* current_target;
    b8 post_timing_open;
    //START Camera textures
    CAMERA_OUTPUT camera_outputs[CAMERA_OUTPUT_COUNT];
    // While one is drawn. What it replaces is retired instead of waiting for the GPU.
    b8 is_drawing_camera;
    TEXTURE* camera_picture;
    RENDER_TARGET* camera_target;
    b8 camera_shows_lines;
    Vector4 camera_viewport, camera_scissor;
    //END Camera textures
    // Of the world view in the picture that is being drawn, and as the camera of the last frame had them (without a headset's eyes).
    b8 has_world_matrices, has_camera_matrices;
    RENDER_EYES world_eyes;
    Matrice4 camera_view, camera_projection;
    SHADER* bound_shader;
    b8 viewport_valid;
    Vector4 bound_viewport;
    b8 scissor_valid;
    Vector4 bound_scissor;
    // The number of render targets. Typically lines up with the amount of swapchain images.
    u8 window_render_target_count;
    // The current window framebuffer width.
    u32 framebuffer_width;
    // The current window framebuffer height.
    u32 framebuffer_height;

    // Indicates if the window is currently being resized.
    b8 resizing;
    // The current number of frames since the last resize operation.'
    // Only set if resizing = true. Otherwise 0.
    u8 frames_since_resize;
} RENDERER_SYSTEM_STATE;

static void renderer_pass_state_reset(RENDERER_SYSTEM_STATE* state_ptr) {
    state_ptr->bound_shader = 0;
    state_ptr->viewport_valid = false;
    state_ptr->scissor_valid = false;
}

static b8 draw_frame_from_extract(RENDER_EXTRACT_FRAME* extract, void* ctx);

static void camera_output_release(CAMERA_OUTPUT* output) {
    for (u32 i = 0; i < output->target_count; ++i) renderer_render_target_destroy(&output->targets[i].target, false);
    output->target_count = 0;
    if (output->depth.internal_data) renderer_texture_destroy(&output->depth);
    output->width = output->height = 0;
}

// For arrays with something for each output.
static u8 output_index_get(const RENDERER_SYSTEM_STATE* state_ptr, u8 index) {
    return index < state_ptr->tonemap_target_count || index >= CAMERA_OUTPUT_FIRST ? index : 0;
}

static void renderer_flush_if_main(void) {
    if (render_extract_is_render_thread()) {
        return;
    }
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (state_ptr && state_ptr->extract_pipeline.initialized) {
        render_extract_pipeline_flush(&state_ptr->extract_pipeline);
        // So that whoever waited finds everything made. Not in the middle of a picture.
        if (!render_extract_active_get()) render_commands_run();
    }
}

void renderer_render_thread_flush(void) {
    renderer_flush_if_main();
}

b8 renderer_render_thread_is_overlapped(void) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr && state_ptr->extract_pipeline.initialized &&
           state_ptr->extract_pipeline.mode == RENDER_EXTRACT_MODE_OVERLAPPED;
}

// A window closes: the backend frees its part first.
static void window_release(PLATFORM_WINDOW window) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (state_ptr && state_ptr->plugin.window_destroy) state_ptr->plugin.window_destroy(&state_ptr->plugin, window);
}

b8 renderer_system_init(u64* memory_requirement, void* state, void* config) {
    RENDERER_SYSTEM_CONFIG* typed_config = (RENDERER_SYSTEM_CONFIG*)config;
    *memory_requirement = sizeof(RENDERER_SYSTEM_STATE);
    if (state == 0) {
        return true;
    }
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)state;

   // Default framebuffer size. Overridden when window is created.
    state_ptr->framebuffer_width = 1280;
    state_ptr->framebuffer_height = 720;
    state_ptr->resizing = false;
    state_ptr->frames_since_resize = 0;

    state_ptr->plugin = typed_config->plugin;
    state_ptr->plugin.frame_number = 0;
    yzero_memory(&state_ptr->capabilities, sizeof(RHI_CAPABILITIES));
    state_ptr->capabilities_cached = false;
    state_ptr->device_initialized = false;
    state_ptr->sampler_cache_count = 0;
    yzero_memory(&state_ptr->current_frame_stats, sizeof(RENDERER_FRAME_STATS));
    yzero_memory(&state_ptr->last_frame_stats, sizeof(RENDERER_FRAME_STATS));
    render_graph_init(&state_ptr->frame_graph);
    yzero_memory(state_ptr->hdr_color_textures, sizeof(state_ptr->hdr_color_textures));
    yzero_memory(state_ptr->hdr_color_created, sizeof(state_ptr->hdr_color_created));
    yzero_memory(state_ptr->hdr_color_maps, sizeof(state_ptr->hdr_color_maps));
    yzero_memory(state_ptr->hdr_map_acquired, sizeof(state_ptr->hdr_map_acquired));
    yzero_memory(&state_ptr->tonemap_pass, sizeof(state_ptr->tonemap_pass));
    state_ptr->tonemap_shader = 0;
    state_ptr->tonemap_params_location = INVALID_ID_U16;
    state_ptr->tonemap_options_location = INVALID_ID_U16;
    state_ptr->tonemap_texture_location = INVALID_ID_U16;
    state_ptr->tonemap_bloom_texture_location = INVALID_ID_U16;
    state_ptr->tonemap_occlusion_texture_location = INVALID_ID_U16;
    yzero_memory(&state_ptr->ambient_occlusion, sizeof(state_ptr->ambient_occlusion));
    yzero_memory(&state_ptr->picture_effects, sizeof(state_ptr->picture_effects));
    yzero_memory(&state_ptr->picture_plan, sizeof(state_ptr->picture_plan));
    state_ptr->light_map = 0;
    for (u32 i = 0; i < RENDERER_MAX_HDR_TARGETS; ++i) {
        state_ptr->tonemap_instance_ids[i] = INVALID_ID;
        state_ptr->tonemap_target_widths[i] = 0;
        state_ptr->tonemap_target_heights[i] = 0;
        state_ptr->bloom_extract_instance_ids[i] = INVALID_ID;
        state_ptr->bloom_blur_instance_ids[i] = INVALID_ID;
        state_ptr->bloom_widths[i] = 0;
        state_ptr->bloom_heights[i] = 0;
    }
    yzero_memory(&state_ptr->tonemap_vertex_buffer, sizeof(state_ptr->tonemap_vertex_buffer));
    state_ptr->graphics_settings = renderer_graphics_settings_default();
    state_ptr->tonemap_target_count = 0;
    state_ptr->tonemap_initialized = false;
    state_ptr->tonemap_failed = false;
    yzero_memory(state_ptr->bloom_a_textures, sizeof(state_ptr->bloom_a_textures));
    yzero_memory(state_ptr->bloom_b_textures, sizeof(state_ptr->bloom_b_textures));
    yzero_memory(state_ptr->bloom_tex_created, sizeof(state_ptr->bloom_tex_created));
    yzero_memory(state_ptr->bloom_a_maps, sizeof(state_ptr->bloom_a_maps));
    yzero_memory(state_ptr->bloom_b_maps, sizeof(state_ptr->bloom_b_maps));
    yzero_memory(state_ptr->bloom_map_acquired, sizeof(state_ptr->bloom_map_acquired));
    yzero_memory(&state_ptr->bloom_pass, sizeof(state_ptr->bloom_pass));
    yzero_memory(state_ptr->bloom_targets_b, sizeof(state_ptr->bloom_targets_b));
    yzero_memory(state_ptr->bloom_b_attachments, sizeof(state_ptr->bloom_b_attachments));
    yzero_memory(state_ptr->bloom_target_created, sizeof(state_ptr->bloom_target_created));
    state_ptr->bloom_shader = 0;
    state_ptr->bloom_settings_location = INVALID_ID_U16;
    state_ptr->bloom_pass_params_location = INVALID_ID_U16;
    state_ptr->bloom_source_texture_location = INVALID_ID_U16;
    state_ptr->bloom_initialized = false;
    state_ptr->bloom_failed = false;
    state_ptr->in_renderpass = false;
    renderer_pass_state_reset(state_ptr);
    yzero_memory(state_ptr->camera_outputs, sizeof(state_ptr->camera_outputs));
    state_ptr->is_drawing_camera = false;

    RENDERER_BACKEND_CONFIG renderer_config = {0};
    renderer_config.application_name = typed_config->application_name;
    renderer_config.flags = engine_vsync_default_get() ? RENDERER_CONFIG_FLAG_VSYNC_ENABLED_BIT : 0;
    if (engine_gpu_preference_get() == RHI_GPU_PREFERENCE_LOW_POWER) {
        renderer_config.flags |= RENDERER_CONFIG_FLAG_POWER_SAVING_BIT;
    }

    // Create the vsync kvar once (avoid firing EVENT_CODE_YVAR_CHANGED before backend init on rebuild).
    i32 existing_vsync = 0;
    i32 vsync_val = (renderer_config.flags & RENDERER_CONFIG_FLAG_VSYNC_ENABLED_BIT) ? 1 : 0;
    if (!yvar_int_exists("vsync")) {
        yvar_int_create("vsync", vsync_val);
    } else if (yvar_int_get("vsync", &existing_vsync) && !existing_vsync) {
        renderer_config.flags &= ~RENDERER_CONFIG_FLAG_VSYNC_ENABLED_BIT;
    }

    // Initialize the backend.
    if (!state_ptr->plugin.init(&state_ptr->plugin, &renderer_config, &state_ptr->window_render_target_count)) {
        PRINT_ERROR("Renderer backend failed to initialize. Shutting down.");
        return false;
    }
    platform_windows_release_set(window_release);

    return true;
}

b8 renderer_post_device_init(void) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr) {
        PRINT_ERROR("renderer_post_device_init called before renderer system initialization.");
        return false;
    }
    if (state_ptr->device_initialized) {
        return true;
    }

    //START Query and cache backend capabilities.
    if (state_ptr->plugin.capabilities_get) {
        state_ptr->plugin.capabilities_get(&state_ptr->plugin, &state_ptr->capabilities);
        state_ptr->capabilities_cached = true;
        const char* gpu_type_str = "Unknown";
        switch (state_ptr->capabilities.device_type) {
            case RHI_GPU_TYPE_INTEGRATED: gpu_type_str = "Integrated"; break;
            case RHI_GPU_TYPE_DISCRETE: gpu_type_str = "Discrete"; break;
            case RHI_GPU_TYPE_VIRTUAL: gpu_type_str = "Virtual"; break;
            case RHI_GPU_TYPE_CPU: gpu_type_str = "CPU"; break;
            default: break;
        }
        PRINT_INFO(
            "Active GPU: %s (%s), pref=%s, hw_gpus=%u",
            state_ptr->capabilities.device_name[0] ? state_ptr->capabilities.device_name : "Unknown",
            gpu_type_str,
            engine_gpu_preference_get() == RHI_GPU_PREFERENCE_LOW_POWER ? "Low Power" : "High Performance",
            state_ptr->capabilities.hardware_gpu_count);
        PRINT_INFO(
            "Renderer device capabilities: push_constants=%u (%uB), min_ubo_align=%u, dynamic_rendering=%u, sync2=%u, anisotropy=%u (%.0fx), bindless=%u, mdi=%u, indirect_count=%u, timestamps=%u",
            (u32)state_ptr->capabilities.supports_push_constants,
            state_ptr->capabilities.max_push_constant_size,
            state_ptr->capabilities.min_uniform_buffer_offset_alignment,
            (u32)state_ptr->capabilities.supports_dynamic_rendering,
            (u32)state_ptr->capabilities.supports_sync2,
            (u32)state_ptr->capabilities.supports_anisotropy,
            state_ptr->capabilities.max_sampler_anisotropy,
            (u32)state_ptr->capabilities.supports_bindless,
            (u32)state_ptr->capabilities.supports_multi_draw_indirect,
            (u32)state_ptr->capabilities.supports_draw_indirect_count,
            (u32)state_ptr->capabilities.supports_timestamp_queries);
    }
    //END Query and cache backend capabilities.

    //START Initialize shared geometry vertex/index buffers.
    const u64 vertex_buffer_size = sizeof(Vertex3D) * GEOMETRY_START_VERTICES;
    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_VERTEX, vertex_buffer_size, true, &state_ptr->object_vertex_buffer)) {
        PRINT_ERROR("Error creating shared renderer vertex buffer.");
        return false;
    }
    renderer_renderbuffer_bind(&state_ptr->object_vertex_buffer, 0);

    const u64 index_buffer_size = sizeof(u32) * GEOMETRY_START_INDICES;
    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_INDEX, index_buffer_size, true, &state_ptr->object_index_buffer)) {
        PRINT_ERROR("Error creating shared renderer index buffer.");
        return false;
    }
    renderer_renderbuffer_bind(&state_ptr->object_index_buffer, 0);

    for (u32 i = 0; i < RENDERER_MAX_GEOMETRY_COUNT; ++i) {
        state_ptr->geometries[i].id = INVALID_ID;
        state_ptr->geometries[i].generation = INVALID_ID;
    }
    //END Initialize shared geometry vertex/index buffers.

    state_ptr->device_initialized = true;

    const CPU_TOPOLOGY* topo = cpu_topology_get();
    E_RENDER_EXTRACT_MODE extract_mode = render_extract_resolve_mode_for_topology(
        engine_render_thread_mode_get(),
        platform_xr_requested(),
#ifdef YPLATFORM_WEB
        true,
#else
        false,
#endif
        topo);
    if (!render_extract_pipeline_init(&state_ptr->extract_pipeline, extract_mode, draw_frame_from_extract, state_ptr)) {
        PRINT_ERROR("Failed to initialize render extract pipeline.");
        return false;
    }
    PRINT_INFO("Render thread mode: %s (requested=%d, cores=%u [%uP+%uE, hetero=%u], xr=%u).",
               state_ptr->extract_pipeline.mode == RENDER_EXTRACT_MODE_OVERLAPPED ? "1-frame overlapped" : "0-lag inline",
               (int)engine_render_thread_mode_get(),
               topo->total_core_count,
               topo->p_core_count,
               topo->e_core_count,
               (u32)topo->is_heterogeneous,
               (u32)platform_xr_requested());
    return true;
}

void renderer_system_shutdown(void* state) {
    if (state) {
        RENDERER_SYSTEM_STATE* typed_state = (RENDERER_SYSTEM_STATE*)state;
        // Stop Render Thread BEFORE touching device wait_idle or freeing any GPU resources.
        render_extract_pipeline_shutdown(&typed_state->extract_pipeline);
        render_commands_shutdown();
        if (typed_state->device_initialized) {
            if (typed_state->plugin.wait_idle) {
                typed_state->plugin.wait_idle(&typed_state->plugin);
            }
            //START Destroy HDR offscreen color targets, Bloom, & tone-mapping resources.
            // Note: shader_system_shutdown() runs before renderer_system_shutdown() and releases shader instances.
            ambient_occlusion_destroy(&typed_state->ambient_occlusion);
            picture_effects_destroy(&typed_state->picture_effects);
            for (u32 i = 0; i < CAMERA_OUTPUT_COUNT; ++i) camera_output_release(&typed_state->camera_outputs[i]);
            if (typed_state->bloom_initialized) {
                for (u32 i = 0; i < RENDERER_MAX_HDR_TARGETS; ++i) {
                    if (typed_state->bloom_target_created[i]) {
                        renderer_render_target_destroy(&typed_state->bloom_targets_b[i], false);
                        typed_state->bloom_target_created[i] = false;
                    }
                }
                renderer_renderpass_destroy(&typed_state->bloom_pass);
                typed_state->bloom_shader = 0;
                typed_state->bloom_initialized = false;
            }
            for (u32 i = 0; i < RENDERER_MAX_HDR_TARGETS; ++i) {
                if (typed_state->bloom_map_acquired[i]) {
                    renderer_texture_map_resources_release(&typed_state->bloom_a_maps[i]);
                    renderer_texture_map_resources_release(&typed_state->bloom_b_maps[i]);
                    typed_state->bloom_map_acquired[i] = false;
                }
                if (typed_state->bloom_tex_created[i]) {
                    renderer_texture_destroy(&typed_state->bloom_a_textures[i]);
                    renderer_texture_destroy(&typed_state->bloom_b_textures[i]);
                    typed_state->bloom_tex_created[i] = false;
                }
            }
            if (typed_state->tonemap_initialized) {
                renderer_renderbuffer_destroy(&typed_state->tonemap_vertex_buffer);
                renderer_renderpass_destroy(&typed_state->tonemap_pass);
                typed_state->tonemap_shader = 0;
                typed_state->tonemap_initialized = false;
            }
            for (u32 i = 0; i < RENDERER_MAX_HDR_TARGETS; ++i) {
                if (typed_state->hdr_map_acquired[i]) {
                    renderer_texture_map_resources_release(&typed_state->hdr_color_maps[i]);
                    typed_state->hdr_map_acquired[i] = false;
                }
                if (typed_state->hdr_color_created[i]) {
                    renderer_texture_destroy(&typed_state->hdr_color_textures[i]);
                    typed_state->hdr_color_created[i] = false;
                }
            }
            //END Destroy HDR offscreen color targets, Bloom, & tone-mapping resources.
            //START Destroy cached GPU samplers.
            if (typed_state->plugin.sampler_destroy) {
                for (u32 i = 0; i < typed_state->sampler_cache_count; ++i) {
                    if (RHI_HANDLE_IS_VALID(typed_state->sampler_cache[i].handle)) {
                        typed_state->plugin.sampler_destroy(&typed_state->plugin, typed_state->sampler_cache[i].handle);
                        typed_state->sampler_cache[i].handle.id = RHI_HANDLE_INVALID_ID;
                    }
                }
            }
            typed_state->sampler_cache_count = 0;
            //END Destroy cached GPU samplers.
            render_graph_shutdown(&typed_state->frame_graph);
            skinning_shutdown();
            renderer_renderbuffer_destroy(&typed_state->object_vertex_buffer);
            renderer_renderbuffer_destroy(&typed_state->object_index_buffer);
            typed_state->device_initialized = false;
        }
        platform_windows_release_set(0);
        typed_state->plugin.shutdown(&typed_state->plugin);
    }
}

void renderer_device_wait_idle(void) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (state_ptr && state_ptr->plugin.wait_idle) {
        state_ptr->plugin.wait_idle(&state_ptr->plugin);
    }
}

const RHI_CAPABILITIES* renderer_device_capabilities_get(void) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr) {
        return 0;
    }
    if (!state_ptr->capabilities_cached && state_ptr->plugin.capabilities_get) {
        state_ptr->plugin.capabilities_get(&state_ptr->plugin, &state_ptr->capabilities);
        state_ptr->capabilities_cached = true;
    }
    return &state_ptr->capabilities;
}

E_TEXTURE_FORMAT renderer_texture_format_get(void) {
#ifdef YPLATFORM_WEB
    // A browser would have to compress them again on every visit.
    return TEXTURE_FORMAT_RGBA8;
#else
    const RHI_CAPABILITIES* caps = renderer_device_capabilities_get();
    if (!caps || !engine_texture_compression_get()) {
        return TEXTURE_FORMAT_RGBA8;
    }
#ifdef YPLATFORM_ANDROID
    // Apps bring ASTC along. Some GPUs, such as the Quest's, also read BC7, but the device would have to compress it first.
    if (caps->supports_astc) {
        return TEXTURE_FORMAT_ASTC_4X4;
    }
#endif
    return caps->supports_bc7 ? TEXTURE_FORMAT_BC7 : (caps->supports_astc ? TEXTURE_FORMAT_ASTC_4X4 : TEXTURE_FORMAT_RGBA8);
#endif
}

b8 renderer_vram_budget_get(RHI_VRAM_BUDGET* out_budget) {
    if (!out_budget) return false;
    *out_budget = (RHI_VRAM_BUDGET){0};
    // Doesn't wait for the render thread: it only asks the graphics card, which any thread may do, and waiting would show in the
    // frame times that it is displayed with.
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || !state_ptr->device_initialized || !state_ptr->plugin.vram_budget_get) {
        return false;
    }
    return state_ptr->plugin.vram_budget_get(&state_ptr->plugin, out_budget);
}

RENDER_GRAPH* renderer_frame_graph_get(void) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr) {
        return 0;
    }
    return &state_ptr->frame_graph;
}

RENDERER_GRAPHICS_SETTINGS renderer_graphics_settings_default(void) {
    RENDERER_GRAPHICS_SETTINGS settings;
    settings.sky_enabled = true;
    settings.shadows_enabled = true;
    settings.shadow_lag_enabled = true;
    settings.debug_shadow_cascades = false;
    settings.bloom_enabled = true;
    settings.ibl_enabled = true;
    settings.culling_auto = true;
    settings.gpu_culling_enabled = false;
    settings.hiz_occlusion_enabled = false;
    settings.bindless_mdi_enabled = true;
    settings.xr_foveation = 2;
    settings.antialiasing = 0;
    settings.ambient_occlusion_enabled = false;
    settings.ibl_intensity = 0.45f;
    settings.tonemap_mode = 0;
    settings.cube_stress_count = 0;
    settings.tonemap_exposure = 1.15f;
    settings.tonemap_gamma = 1.0f;
    settings.bloom_threshold = 0.85f;
    settings.bloom_knee = 0.45f;
    settings.bloom_intensity = 0.28f;
    return settings;
}

void renderer_graphics_settings_resolve_culling(RENDERER_GRAPHICS_SETTINGS* settings, const SCENE_ANALYSIS* scene, const RHI_CAPABILITIES* caps) {
    if (!settings || !settings->culling_auto) {
        return;
    }
    u32 geometry_count = scene ? scene->geometry_count : 0;
    b8 multi_draw = settings->bindless_mdi_enabled && caps && caps->supports_bindless && caps->supports_multi_draw_indirect;
    u32 multi_draw_min = caps && caps->prefers_single_draws ? RENDERER_AUTO_GPU_CULL_MIN_MULTI_DRAW_GEOMETRIES_SINGLE_DRAWS : RENDERER_AUTO_GPU_CULL_MIN_MULTI_DRAW_GEOMETRIES;
    b8 dense = settings->cube_stress_count + geometry_count >= RENDERER_AUTO_GPU_CULL_MIN_INSTANCES ||
               (multi_draw && geometry_count >= multi_draw_min);
    settings->gpu_culling_enabled = dense;
    settings->hiz_occlusion_enabled = dense;
}

b8 renderer_graphics_settings_multi_draw(const RENDERER_GRAPHICS_SETTINGS* settings, const RHI_CAPABILITIES* caps) {
    if (!settings || !settings->bindless_mdi_enabled || !caps || !caps->supports_multi_draw_indirect) {
        return false;
    }
    return !(caps->prefers_single_draws && settings->culling_auto && !settings->gpu_culling_enabled);
}

RENDERER_GRAPHICS_SETTINGS renderer_graphics_settings_get(void) {
    const RENDER_EXTRACT_FRAME* active = render_extract_active_get();
    if (active) {
        return active->graphics_settings;
    }
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr) {
        return renderer_graphics_settings_default();
    }
    return state_ptr->graphics_settings;
}

static u64 graphics_settings_revision = 1;

u64 renderer_graphics_settings_revision_get(void) {
    return graphics_settings_revision;
}

void renderer_graphics_settings_set(const RENDERER_GRAPHICS_SETTINGS* settings) {
    ++graphics_settings_revision;
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || !settings) {
        return;
    }
    RENDERER_GRAPHICS_SETTINGS clamped = *settings;
    if (clamped.tonemap_mode > 2) {
        clamped.tonemap_mode = 0;
    }
    if (clamped.cube_stress_count > 1000000u) {
        clamped.cube_stress_count = 1000000u;
    }
    clamped.xr_foveation = YMIN(clamped.xr_foveation, 3u);
    clamped.antialiasing = YMIN(clamped.antialiasing, 1u);
    clamped.ibl_intensity = YCLAMP(clamped.ibl_intensity, 0.0f, 2.0f);
    clamped.tonemap_exposure = YCLAMP(clamped.tonemap_exposure, 0.05f, 10.0f);
    clamped.tonemap_gamma = YCLAMP(clamped.tonemap_gamma, 0.2f, 4.0f);
    clamped.bloom_threshold = YCLAMP(clamped.bloom_threshold, 0.0f, 10.0f);
    clamped.bloom_knee = YCLAMP(clamped.bloom_knee, 0.0f, 4.0f);
    clamped.bloom_intensity = YCLAMP(clamped.bloom_intensity, 0.0f, 4.0f);
    renderer_graphics_settings_resolve_culling(&clamped, &state_ptr->scene_analysis, &state_ptr->capabilities);
    state_ptr->graphics_settings = clamped;
}

void renderer_scene_analysis_set(const SCENE_ANALYSIS* scene) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || !scene) {
        return;
    }
    state_ptr->scene_analysis = *scene;
    renderer_graphics_settings_resolve_culling(&state_ptr->graphics_settings, scene, &state_ptr->capabilities);
}

SCENE_ANALYSIS renderer_scene_analysis_get(void) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr ? state_ptr->scene_analysis : (SCENE_ANALYSIS){0};
}

const char* renderer_plugin_name_get(E_RENDERER_BACKEND_API api) {
    switch (api) {
        case RENDERER_BACKEND_API_VULKAN: return "vulkan_renderer";
        case RENDERER_BACKEND_API_WEBGPU: return "webgpu_renderer";
        default: return 0;
    }
}

E_RENDERER_BACKEND_API renderer_get_backend_api(void) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (state_ptr) {
        return state_ptr->plugin.backend_api;
    } else {
        PRINT_ERROR("renderer system is not initialized!");
        return RENDERER_BACKEND_API_UNKNOWN;
    }
}

void renderer_on_resized(u16 width, u16 height) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (state_ptr) {
        // In XR, views render at the headset's eye image size, not the window's.
        u32 eye_width, eye_height;
        if (state_ptr->plugin.xr_eye_size_get && state_ptr->plugin.xr_eye_size_get(&state_ptr->plugin, &eye_width, &eye_height)) {
            width = (u16)eye_width;
            height = (u16)eye_height;
        }
        // Flag as resizing and store the change, but wait to regenerate.
        state_ptr->resizing = true;
        state_ptr->framebuffer_width = width;
        state_ptr->framebuffer_height = height;
        // Also reset the frame count since the last  resize operation.
        state_ptr->frames_since_resize = 0;
    }
    // The first size comes before the renderer, which asks for it itself.
}

// Clip planes for the XR eye projections, same as the world view's.
#define XR_NEAR_CLIP 0.1f
#define XR_FAR_CLIP 1000.0f
// Max views in a packet that XR can override matrices for.
#define XR_MAX_PACKET_VIEWS 16

// Asymmetric perspective projection from an XR eye's field of view, same conventions as Matrice4_perspective.
static Matrice4 xr_eye_projection(const PLATFORM_XR_EYE* eye, f32 near_clip, f32 far_clip) {
    f32 tan_left = ytan(eye->angle_left);
    f32 tan_right = ytan(eye->angle_right);
    f32 tan_up = ytan(eye->angle_up);
    f32 tan_down = ytan(eye->angle_down);

    Matrice4 out_matrix;
    yzero_memory(out_matrix.data, sizeof(f32) * 16);
    out_matrix.data[0] = 2.0f / (tan_right - tan_left);
    out_matrix.data[5] = 2.0f / (tan_up - tan_down);
    out_matrix.data[8] = (tan_right + tan_left) / (tan_right - tan_left);
    out_matrix.data[9] = (tan_up + tan_down) / (tan_up - tan_down);
    out_matrix.data[10] = -((far_clip + near_clip) / (far_clip - near_clip));
    out_matrix.data[11] = -1.0f;
    out_matrix.data[14] = -((2.0f * far_clip * near_clip) / (far_clip - near_clip));
    return out_matrix;
}

// The eye pose is in the XR tracking space, whose origin is the camera: undo the eye's pose after the camera's view.
static Matrice4 xr_eye_view(Matrice4 camera_view, const PLATFORM_XR_EYE* eye) {
    Matrice4 eye_inverse = Matrice4_multiply(
        Matrice4_translation(Vector3_multiply_scalar(eye->position, -1.0f)),
        Quaternion_to_Matrice4(Quaternion_conjugate(eye->orientation)));
    return Matrice4_multiply(camera_view, eye_inverse);
}

typedef struct RENDERER_VIEW_GRAPH_EXEC_DATA {
    RENDERER_SYSTEM_STATE* state_ptr;
    RENDER_VIEW_PACKET* view_packet;
    // Drawn before the view, in the same renderpass: another view, or the tonemap pass. Both optional.
    RENDER_VIEW_PACKET* first_packet;
    struct RENDERER_TONEMAP_GRAPH_EXEC_DATA* tonemap;
    u64 frame_number;
    u8 attachment_index;
    u32 view_index;
} RENDERER_VIEW_GRAPH_EXEC_DATA;

typedef struct RENDERER_TONEMAP_GRAPH_EXEC_DATA {
    RENDERER_SYSTEM_STATE* state_ptr;
    u8 attachment_index;
    // The renderpass goes on after tonemapping, so whoever ends it also ends the timing.
    b8 shares_pass;
    // There is no world: what comes next starts with an empty picture.
    b8 only_clears;
} RENDERER_TONEMAP_GRAPH_EXEC_DATA;

static b8 renderer_tonemap_pass_execute(const RENDER_GRAPH* graph, u32 pass_index, void* user_data);

static void renderer_post_timing_begin(RENDERER_SYSTEM_STATE* state_ptr) {
    if (!state_ptr->post_timing_open) {
        renderer_gpu_timing_scope_begin(RHI_GPU_TIMING_SCOPE_POST);
        state_ptr->post_timing_open = true;
    }
}

static void renderer_post_timing_end(RENDERER_SYSTEM_STATE* state_ptr) {
    if (state_ptr->post_timing_open) {
        renderer_gpu_timing_scope_end(RHI_GPU_TIMING_SCOPE_POST);
        state_ptr->post_timing_open = false;
    }
}

// The world's depth buffer is only needed after its pass for ambient occlusion, the Hi-Z pyramid, and for UI panels and lines in the world.
static void renderer_view_depth_store_set(const RENDER_VIEW* view, u8 attachment_index, b8 store) {
    for (u32 p = 0; p < view->renderpass_count; ++p) {
        RENDER_TARGET* target = renderer_pass_target_get(&view->passes[p], attachment_index);
        if (!target) {
            continue;
        }
        for (u32 a = 0; a < target->attachment_count; ++a) {
            if (target->attachments[a].type == RENDER_TARGET_ATTACHMENT_TYPE_DEPTH) {
                target->attachments[a].store_operation = store ? RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE : RENDER_TARGET_ATTACHMENT_STORE_OPERATION_DONT_CARE;
            }
        }
    }
}

typedef struct RENDERER_GRAPH_TRANSITION_CTX {
    TEXTURE* swapchain_color;
    TEXTURE* swapchain_depth;
} RENDERER_GRAPH_TRANSITION_CTX;

static void renderer_graph_transition_cb(TEXTURE* texture, E_RHI_RESOURCE_STATE old_state, E_RHI_RESOURCE_STATE new_state, void* user_data) {
    const RENDERER_GRAPH_TRANSITION_CTX* ctx = (const RENDERER_GRAPH_TRANSITION_CTX*)user_data;
    if (!texture) {
        return;
    }
    // Swapchain color/depth transitions are currently handled inside backend RENDERPASS begin/end.
    if (ctx && (texture == ctx->swapchain_color || texture == ctx->swapchain_depth)) {
        return;
    }
    renderer_texture_transition(texture, old_state, new_state);
}

static b8 renderer_graph_view_pass_execute(const RENDER_GRAPH* graph, u32 pass_index, void* user_data) {
    (void)graph;
    (void)pass_index;
    RENDERER_VIEW_GRAPH_EXEC_DATA* exec = (RENDERER_VIEW_GRAPH_EXEC_DATA*)user_data;
    // Phones can't time a part of a renderpass, so the UI counts towards the post-processing it shares the pass with.
    b8 time_ui = exec->view_packet && exec->view_packet->view && (!exec->tonemap || exec->tonemap->only_clears) &&
                 exec->view_packet->view->type == RENDERER_VIEW_KNOWN_TYPE_UI;
    RENDER_VIEW_PACKET* packets[2] = {exec->first_packet, exec->view_packet};
    for (u32 i = 0; i < 2; ++i) {
        if (packets[i] && !render_view_system_on_prepare(packets[i]->view, packets[i], exec->frame_number, exec->attachment_index)) {
            PRINT_ERROR("Error preparing view '%s'.", packets[i]->view->name);
            return false;
        }
    }

    if (exec->view_packet->view->type == RENDERER_VIEW_KNOWN_TYPE_WORLD) {
        RENDERER_GRAPHICS_SETTINGS gfx = renderer_graphics_settings_get();
        b8 store_depth = (gfx.hiz_occlusion_enabled && gfx.gpu_culling_enabled) || gfx.ambient_occlusion_enabled ||
                         exec->state_ptr->picture_plan.reads_depth || debug_lines_need_depth() || render_view_ui_panels_visible(&exec->view_packet->eyes);
        renderer_view_depth_store_set(exec->view_packet->view, exec->attachment_index, store_depth);
        if (exec->first_packet) {
            renderer_view_depth_store_set(exec->first_packet->view, exec->attachment_index, store_depth);
        }
    }
    if (exec->first_packet) {
        renderer_renderpass_keep_open();
        if (!render_view_system_on_render(exec->first_packet->view, exec->first_packet, exec->frame_number, exec->attachment_index)) {
            PRINT_ERROR("Error rendering view '%s' through render graph.", exec->first_packet->view->name);
            renderer_renderpass_close();
            return false;
        }
    }
    if (exec->tonemap) {
        renderer_renderpass_keep_open();
        if (!renderer_tonemap_pass_execute(graph, pass_index, exec->tonemap)) {
            renderer_renderpass_close();
            renderer_post_timing_end(exec->tonemap->state_ptr);
            return false;
        }
    }
    if (time_ui) {
        renderer_gpu_timing_scope_begin(RHI_GPU_TIMING_SCOPE_UI);
    }
    b8 ok = render_view_system_on_render(exec->view_packet->view, exec->view_packet, exec->frame_number, exec->attachment_index);
    renderer_renderpass_close();
    if (exec->tonemap) {
        renderer_post_timing_end(exec->tonemap->state_ptr);
    }
    if (time_ui) {
        renderer_gpu_timing_scope_end(RHI_GPU_TIMING_SCOPE_UI);
    }
    if (!ok) {
        PRINT_ERROR("Error rendering view index %u through render graph.", exec->view_index);
        return false;
    }
    return true;
}

typedef struct RENDERER_BLOOM_GRAPH_EXEC_DATA {
    RENDERER_SYSTEM_STATE* state_ptr;
    u8 attachment_index;
    u32 subpass; // 0 = extract+downsample into a, 1 = blur into b
} RENDERER_BLOOM_GRAPH_EXEC_DATA;

// Bloom is blurry anyway, so a quarter of the size is enough. It matters on phones, where every pass over many pixels is slow.
static u32 renderer_bloom_dimension(u32 hdr_dimension) {
    return hdr_dimension > 4 ? hdr_dimension / 4u : 1u;
}

// 2 in XR: what the eyes see is drawn at once, into textures with a layer for each.
static u8 renderer_eye_layer_count(RENDERER_SYSTEM_STATE* state_ptr) {
    u32 width = 0, height = 0;
    return state_ptr->plugin.xr_eye_size_get && state_ptr->plugin.xr_eye_size_get(&state_ptr->plugin, &width, &height) ? RENDER_MAX_EYES : 1;
}

void renderer_eye_layers_set(TEXTURE* texture) {
    u8 count = renderer_eye_layer_count((RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER));
    texture->type = count > 1 ? TEXTURE_TYPE_2D_ARRAY : TEXTURE_TYPE_2D;
    texture->layer_count = count > 1 ? count : 0;
}

static void renderer_bloom_create_tex_pair(RENDERER_SYSTEM_STATE* state_ptr, u8 idx, u32 bw, u32 bh) {
    u32 next_gen = 1;
    if (state_ptr->bloom_tex_created[idx]) {
        next_gen = state_ptr->bloom_a_textures[idx].generation + 1;
        renderer_texture_destroy(&state_ptr->bloom_a_textures[idx]);
        renderer_texture_destroy(&state_ptr->bloom_b_textures[idx]);
    }
    TEXTURE* ta = &state_ptr->bloom_a_textures[idx];
    TEXTURE* tb = &state_ptr->bloom_b_textures[idx];
    yzero_memory(ta, sizeof(TEXTURE));
    yzero_memory(tb, sizeof(TEXTURE));

    ta->id = 0x7D000000u + (u32)idx * 2u;
    renderer_eye_layers_set(ta);
    ta->width = bw;
    ta->height = bh;
    ta->channel_count = 4;
    ta->flags = TEXTURE_FLAG_HDR | TEXTURE_FLAG_IS_WRITEABLE;
    ta->generation = next_gen;
    string_ncopy(ta->name, "__bloom_a__", TEXTURE_NAME_MAX_LENGTH);
    renderer_texture_create_writeable(ta);

    tb->id = 0x7D000000u + (u32)idx * 2u + 1u;
    renderer_eye_layers_set(tb);
    tb->width = bw;
    tb->height = bh;
    tb->channel_count = 4;
    tb->flags = TEXTURE_FLAG_HDR | TEXTURE_FLAG_IS_WRITEABLE;
    tb->generation = next_gen;
    string_ncopy(tb->name, "__bloom_b__", TEXTURE_NAME_MAX_LENGTH);
    renderer_texture_create_writeable(tb);

    state_ptr->bloom_tex_created[idx] = true;
}

static void renderer_bloom_ensure_targets_for_index(RENDERER_SYSTEM_STATE* state_ptr, u8 idx, u32 hdr_w, u32 hdr_h) {
    u32 bw = renderer_bloom_dimension(hdr_w);
    u32 bh = renderer_bloom_dimension(hdr_h);
    if (state_ptr->bloom_target_created[idx] && state_ptr->bloom_widths[idx] == bw && state_ptr->bloom_heights[idx] == bh) {
        return;
    }

    if (state_ptr->bloom_target_created[idx]) {
        renderer_render_target_destroy(&state_ptr->bloom_pass.targets[idx], false);
        renderer_render_target_destroy(&state_ptr->bloom_targets_b[idx], false);
    }

    renderer_bloom_create_tex_pair(state_ptr, idx, bw, bh);

    RENDER_TARGET* target_a = &state_ptr->bloom_pass.targets[idx];
    target_a->attachments[0].texture = &state_ptr->bloom_a_textures[idx];
    renderer_render_target_create(1, target_a->attachments, &state_ptr->bloom_pass, bw, bh, target_a);

    RENDER_TARGET_ATTACHMENT* att_b = &state_ptr->bloom_b_attachments[idx];
    att_b->type = RENDER_TARGET_ATTACHMENT_TYPE_COLOR;
    att_b->source = RENDER_TARGET_ATTACHMENT_SOURCE_VIEW;
    att_b->load_operation = RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_DONT_CARE;
    att_b->store_operation = RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE;
    att_b->present_after = false;
    att_b->is_hdr = true;
    att_b->layer = target_a->attachments[0].layer;
    att_b->texture = &state_ptr->bloom_b_textures[idx];
    state_ptr->bloom_targets_b[idx].attachment_count = 1;
    state_ptr->bloom_targets_b[idx].attachments = att_b;
    state_ptr->bloom_targets_b[idx].sync_to_window_size = false;
    renderer_render_target_create(1, att_b, &state_ptr->bloom_pass, bw, bh, &state_ptr->bloom_targets_b[idx]);

    state_ptr->bloom_widths[idx] = bw;
    state_ptr->bloom_heights[idx] = bh;
    state_ptr->bloom_target_created[idx] = true;
}

static b8 post_map_create(TEXTURE_MAP* map, TEXTURE* texture) {
    yzero_memory(map, sizeof(TEXTURE_MAP));
    map->texture = texture;
    map->filter_minify = map->filter_magnify = TEXTURE_FILTER_MODE_LINEAR;
    map->repeat_u = map->repeat_v = map->repeat_w = TEXTURE_REPEAT_CLAMP_TO_EDGE;
    map->use = TEXTURE_USE_UNKNOWN;
    return renderer_texture_map_resources_acquire(map);
}

static b8 bloom_maps_create(RENDERER_SYSTEM_STATE* state_ptr, u8 index) {
    state_ptr->bloom_map_acquired[index] = post_map_create(&state_ptr->bloom_a_maps[index], &state_ptr->bloom_a_textures[index]) &&
                                           post_map_create(&state_ptr->bloom_b_maps[index], &state_ptr->bloom_b_textures[index]);
    return state_ptr->bloom_map_acquired[index];
}

static b8 bloom_instances_create(RENDERER_SYSTEM_STATE* state_ptr, u8 index) {
    TEXTURE_MAP* extract_maps[1] = {&state_ptr->hdr_color_maps[index]};
    TEXTURE_MAP* blur_maps[1] = {&state_ptr->bloom_a_maps[index]};
    return renderer_shader_instance_resources_acquire(state_ptr->bloom_shader, extract_maps, &state_ptr->bloom_extract_instance_ids[index]) &&
           renderer_shader_instance_resources_acquire(state_ptr->bloom_shader, blur_maps, &state_ptr->bloom_blur_instance_ids[index]);
}

static b8 renderer_bloom_ensure_initialized(RENDERER_SYSTEM_STATE* state_ptr) {
    if (state_ptr->bloom_initialized) {
        return true;
    }
    if (state_ptr->bloom_failed) {
        return false;
    }

    u8 target_count = state_ptr->tonemap_target_count;
    TEXTURE* hdr0 = renderer_hdr_attachment_get(0);
    u32 bw0 = hdr0 ? renderer_bloom_dimension(hdr0->width) : 1u;
    u32 bh0 = hdr0 ? renderer_bloom_dimension(hdr0->height) : 1u;

    RENDER_TARGET_ATTACHMENT_CONFIG att_cfg = {0};
    att_cfg.type = RENDER_TARGET_ATTACHMENT_TYPE_COLOR;
    att_cfg.source = RENDER_TARGET_ATTACHMENT_SOURCE_VIEW;
    att_cfg.load_operation = RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_DONT_CARE;
    att_cfg.store_operation = RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE;
    att_cfg.present_after = false;
    att_cfg.is_hdr = true;

    RENDERPASS_CONFIG pass_cfg = {0};
    pass_cfg.name = "renderpass.builtin.bloom";
    pass_cfg.per_eye = true;
    pass_cfg.depth = 1.0f;
    pass_cfg.stencil = 0;
    pass_cfg.render_area = (Vector4){{{0.0f, 0.0f, (f32)bw0, (f32)bh0}}};
    pass_cfg.clear_color = (Vector4){{{0.0f, 0.0f, 0.0f, 1.0f}}};
    pass_cfg.clear_flags = RENDERPASS_CLEAR_COLOR_BUFFER_FLAG;
    pass_cfg.render_target_count = RENDERER_MAX_HDR_TARGETS;
    pass_cfg.target.attachment_count = 1;
    pass_cfg.target.attachments = &att_cfg;

    if (!renderer_renderpass_create(&pass_cfg, &state_ptr->bloom_pass)) {
        PRINT_ERROR("renderer_bloom_ensure_initialized: failed to create bloom renderpass.");
        state_ptr->bloom_failed = true;
        return false;
    }

    for (u8 i = 0; i < target_count; ++i) {
        TEXTURE* hdr_i = renderer_hdr_attachment_get(i);
        u32 hw = hdr_i ? hdr_i->width : state_ptr->framebuffer_width;
        u32 hh = hdr_i ? hdr_i->height : state_ptr->framebuffer_height;
        renderer_bloom_ensure_targets_for_index(state_ptr, i, hw, hh);

        if (!bloom_maps_create(state_ptr, i)) {
            PRINT_ERROR("renderer_bloom_ensure_initialized: failed to acquire bloom maps %u.", i);
            state_ptr->bloom_failed = true;
            return false;
        }
    }

    RESOURCE shader_res;
    if (!resource_system_load("shader.builtin.bloom", RESOURCE_TYPE_SHADER, 0, &shader_res)) {
        PRINT_ERROR("renderer_bloom_ensure_initialized: failed to load shader.builtin.bloom.");
        state_ptr->bloom_failed = true;
        return false;
    }
    SHADER_CONFIG* shader_cfg = (SHADER_CONFIG*)shader_res.data;
    b8 created = shader_system_create(&state_ptr->bloom_pass, shader_cfg, renderer_get_backend_api());
    resource_system_unload(&shader_res);
    if (!created) {
        PRINT_ERROR("renderer_bloom_ensure_initialized: failed to create bloom shader.");
        state_ptr->bloom_failed = true;
        return false;
    }

    state_ptr->bloom_shader = shader_system_get("shader.builtin.bloom");
    state_ptr->bloom_settings_location = shader_system_uniform_index(state_ptr->bloom_shader, "bloom_settings");
    state_ptr->bloom_pass_params_location = shader_system_uniform_index(state_ptr->bloom_shader, "pass_params");
    state_ptr->bloom_source_texture_location = shader_system_uniform_index(state_ptr->bloom_shader, "source_texture");

    for (u8 i = 0; i < target_count; ++i) {
        if (!bloom_instances_create(state_ptr, i)) {
            PRINT_ERROR("renderer_bloom_ensure_initialized: failed to acquire bloom shader instances %u.", i);
            state_ptr->bloom_failed = true;
            return false;
        }
    }

    state_ptr->bloom_initialized = true;
    PRINT_INFO("HDR Bloom pipeline initialized (%u targets, quarter-res %ux%u).", target_count, bw0, bh0);
    return true;
}

static b8 renderer_bloom_pass_execute(const RENDER_GRAPH* graph, u32 pass_index, void* user_data) {
    (void)graph;
    (void)pass_index;
    RENDERER_BLOOM_GRAPH_EXEC_DATA* exec = (RENDERER_BLOOM_GRAPH_EXEC_DATA*)user_data;
    RENDERER_SYSTEM_STATE* state_ptr = exec->state_ptr;
    u8 idx = output_index_get(state_ptr, exec->attachment_index);

    u32 bw = state_ptr->bloom_widths[idx];
    u32 bh = state_ptr->bloom_heights[idx];
    if (bw == 0 || bh == 0) {
        return false;
    }

    RENDER_TARGET* target = (exec->subpass == 1) ? &state_ptr->bloom_targets_b[idx] : &state_ptr->bloom_pass.targets[idx];
    TEXTURE_MAP* src_map = 0;
    u32 inst_id = INVALID_ID;
    Vector4 pass_params = {0};

    if (exec->subpass == 0) {
        const TEXTURE* hdr_tex = state_ptr->light_map->texture;
        // Four bilinear samples between the pixels cover all 4x4 pixels.
        f32 step_x = (hdr_tex->width > 0) ? (1.0f / (f32)hdr_tex->width) : 0.0f;
        f32 step_y = (hdr_tex->height > 0) ? (1.0f / (f32)hdr_tex->height) : 0.0f;
        src_map = state_ptr->light_map;
        inst_id = state_ptr->bloom_extract_instance_ids[idx];
        pass_params = (Vector4){{{0.0f, step_x, step_y, 0.0f}}};
    } else {
        // Four bilinear samples at this distance are a 3x3 Gaussian. Together with the scaling down and up again
        // the glow is as wide as a Gaussian with a sigma of 3.5 pixels at full size.
        const f32 distance = 0.526f;
        src_map = &state_ptr->bloom_a_maps[idx];
        inst_id = state_ptr->bloom_blur_instance_ids[idx];
        pass_params = (Vector4){{{1.0f, distance / (f32)bw, distance / (f32)bh, 0.0f}}};
    }

    if (exec->subpass == 0) renderer_post_timing_begin(state_ptr);

    state_ptr->bloom_pass.render_area = (Vector4){{{0.0f, 0.0f, (f32)bw, (f32)bh}}};
    if (!renderer_renderpass_begin(&state_ptr->bloom_pass, target)) {
        PRINT_ERROR("renderer_bloom_pass_execute: failed to begin bloom pass (subpass %u).", exec->subpass);
        return false;
    }

    f32 fbw = (f32)bw;
    f32 fbh = (f32)bh;
    renderer_viewport_set((Vector4){{{0.0f, fbh, fbw, -fbh}}});
    renderer_scissor_set((Vector4){{{0.0f, 0.0f, fbw, fbh}}});

    if (shader_system_use_by_id(state_ptr->bloom_shader->id)) {
        // Ensure the pipeline is bound for this new render pass even when the previous pass used the same shader.
        renderer_shader_use(state_ptr->bloom_shader);
        renderer_shader_bind_globals(state_ptr->bloom_shader);
        Vector4 settings = {{{state_ptr->graphics_settings.bloom_threshold, state_ptr->graphics_settings.bloom_knee, 0.0f, 0.0f}}};
        shader_system_uniform_set_by_index(state_ptr->bloom_settings_location, &settings);
        shader_system_apply_global();

        shader_system_bind_instance(inst_id);
        shader_system_uniform_set_by_index(state_ptr->bloom_pass_params_location, &pass_params);
        shader_system_uniform_set_by_index(state_ptr->bloom_source_texture_location, src_map);
        shader_system_apply_instance(true);

        renderer_renderbuffer_draw(&state_ptr->tonemap_vertex_buffer, 0, 3, false);
    }

    if (!renderer_renderpass_end(&state_ptr->bloom_pass)) {
        PRINT_ERROR("renderer_bloom_pass_execute: failed to end bloom pass (subpass %u).", exec->subpass);
        return false;
    }
    return true;
}

typedef struct RENDERER_OCCLUSION_GRAPH_EXEC_DATA {
    RENDERER_SYSTEM_STATE* state_ptr;
    u8 attachment_index;
    E_AMBIENT_OCCLUSION_PASS pass;
} RENDERER_OCCLUSION_GRAPH_EXEC_DATA;

static b8 renderer_occlusion_pass_execute(const RENDER_GRAPH* graph, u32 pass_index, void* user_data) {
    (void)graph;
    (void)pass_index;
    RENDERER_OCCLUSION_GRAPH_EXEC_DATA* exec = (RENDERER_OCCLUSION_GRAPH_EXEC_DATA*)user_data;
    RENDERER_SYSTEM_STATE* state_ptr = exec->state_ptr;
    renderer_post_timing_begin(state_ptr);
    b8 is_foveated = state_ptr->capabilities.supports_xr_foveation && state_ptr->graphics_settings.xr_foveation > 0;
    if (!ambient_occlusion_pass_draw(&state_ptr->ambient_occlusion, exec->pass, exec->attachment_index, &state_ptr->world_eyes, is_foveated, &state_ptr->tonemap_vertex_buffer)) {
        PRINT_ERROR("Failed to draw ambient occlusion (pass %u).", exec->pass);
        return false;
    }
    return true;
}

static b8 tonemap_instance_create(RENDERER_SYSTEM_STATE* state_ptr, u8 index, b8 has_bloom) {
    TEXTURE_MAP* maps[3] = {
        &state_ptr->hdr_color_maps[index],
        has_bloom ? &state_ptr->bloom_b_maps[index] : &state_ptr->hdr_color_maps[index],
        &state_ptr->hdr_color_maps[index],
    };
    return renderer_shader_instance_resources_acquire(state_ptr->tonemap_shader, maps, &state_ptr->tonemap_instance_ids[index]);
}

// What bloom and tonemapping read and write for one output. Does nothing where it is there already.
static b8 output_maps_create(RENDERER_SYSTEM_STATE* state_ptr, u8 index) {
    TEXTURE* hdr = renderer_hdr_attachment_get(index);
    if (!hdr) return false;
    if (state_ptr->bloom_initialized) renderer_bloom_ensure_targets_for_index(state_ptr, index, hdr->width, hdr->height);
    if (!state_ptr->hdr_map_acquired[index]) {
        if (!post_map_create(&state_ptr->hdr_color_maps[index], hdr)) return false;
        if (state_ptr->bloom_initialized && (!bloom_maps_create(state_ptr, index) || !bloom_instances_create(state_ptr, index))) return false;
        if (!tonemap_instance_create(state_ptr, index, state_ptr->bloom_initialized)) return false;
        state_ptr->hdr_map_acquired[index] = true;
    }
    return true;
}

static u8 window_output_count_get(RENDERER_SYSTEM_STATE* state_ptr) {
    return YCLAMP(state_ptr->plugin.window_attachment_count_get(&state_ptr->plugin), 1, CAMERA_OUTPUT_FIRST);
}

// A new swapchain can have more images, as on phones that turn the window at the start. Each needs an output of its own, or
// it would be shown without being drawn.
static b8 window_outputs_grow(RENDERER_SYSTEM_STATE* state_ptr) {
    const u8 count = window_output_count_get(state_ptr);
    for (; state_ptr->tonemap_target_count < count; ++state_ptr->tonemap_target_count) {
        if (!output_maps_create(state_ptr, state_ptr->tonemap_target_count)) {
            PRINT_ERROR("The window's image %u can't be drawn to.", state_ptr->tonemap_target_count);
            return false;
        }
    }
    return true;
}

static b8 renderer_tonemap_ensure_initialized(RENDERER_SYSTEM_STATE* state_ptr) {
    if (state_ptr->tonemap_initialized) {
        return window_outputs_grow(state_ptr);
    }
    if (state_ptr->tonemap_failed) {
        return false;
    }

    const u8 target_count = window_output_count_get(state_ptr);
    state_ptr->tonemap_target_count = target_count;

    TEXTURE* win0 = state_ptr->plugin.window_attachment_get(&state_ptr->plugin, 0);
    u32 w = win0 ? win0->width : state_ptr->framebuffer_width;
    u32 h = win0 ? win0->height : state_ptr->framebuffer_height;

    RENDER_TARGET_ATTACHMENT_CONFIG att_cfg = {0};
    att_cfg.type = RENDER_TARGET_ATTACHMENT_TYPE_COLOR;
    att_cfg.source = RENDER_TARGET_ATTACHMENT_SOURCE_DEFAULT;
    att_cfg.load_operation = RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_DONT_CARE;
    att_cfg.store_operation = RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE;
    att_cfg.present_after = false;
    att_cfg.is_hdr = false;

    RENDERPASS_CONFIG pass_cfg = {0};
    pass_cfg.name = "renderpass.builtin.tonemap";
    pass_cfg.depth = 1.0f;
    pass_cfg.stencil = 0;
    pass_cfg.render_area = (Vector4){{{0.0f, 0.0f, (f32)w, (f32)h}}};
    pass_cfg.clear_color = (Vector4){{{0.0f, 0.0f, 0.0f, 1.0f}}};
    pass_cfg.clear_flags = RENDERPASS_CLEAR_COLOR_BUFFER_FLAG;
    pass_cfg.render_target_count = RENDERER_MAX_HDR_TARGETS;
    pass_cfg.target.attachment_count = 1;
    pass_cfg.target.attachments = &att_cfg;

    if (!renderer_renderpass_create(&pass_cfg, &state_ptr->tonemap_pass)) {
        PRINT_ERROR("renderer_tonemap_ensure_initialized: failed to create tonemap renderpass.");
        state_ptr->tonemap_failed = true;
        return false;
    }

    for (u8 i = 0; i < target_count; ++i) {
        TEXTURE* hdr_tex = renderer_hdr_attachment_get(i);
        if (!hdr_tex) {
            state_ptr->tonemap_failed = true;
            return false;
        }
        if (!post_map_create(&state_ptr->hdr_color_maps[i], hdr_tex)) {
            PRINT_ERROR("renderer_tonemap_ensure_initialized: failed to acquire HDR color map %u.", i);
            state_ptr->tonemap_failed = true;
            return false;
        }
        state_ptr->hdr_map_acquired[i] = true;
    }

    RESOURCE shader_res;
    if (!resource_system_load("shader.builtin.tonemap", RESOURCE_TYPE_SHADER, 0, &shader_res)) {
        PRINT_ERROR("renderer_tonemap_ensure_initialized: failed to load shader.builtin.tonemap.");
        state_ptr->tonemap_failed = true;
        return false;
    }
    SHADER_CONFIG* shader_cfg = (SHADER_CONFIG*)shader_res.data;
    b8 created = shader_system_create(&state_ptr->tonemap_pass, shader_cfg, renderer_get_backend_api());
    resource_system_unload(&shader_res);
    if (!created) {
        PRINT_ERROR("renderer_tonemap_ensure_initialized: failed to create tonemap shader.");
        state_ptr->tonemap_failed = true;
        return false;
    }

    state_ptr->tonemap_shader = shader_system_get("shader.builtin.tonemap");
    state_ptr->tonemap_params_location = shader_system_uniform_index(state_ptr->tonemap_shader, "params");
    state_ptr->tonemap_options_location = shader_system_uniform_index(state_ptr->tonemap_shader, "options");
    state_ptr->tonemap_texture_location = shader_system_uniform_index(state_ptr->tonemap_shader, "hdr_texture");
    state_ptr->tonemap_bloom_texture_location = shader_system_uniform_index(state_ptr->tonemap_shader, "bloom_texture");

    state_ptr->tonemap_occlusion_texture_location = shader_system_uniform_index(state_ptr->tonemap_shader, "occlusion_texture");

    // Initialize the Bloom pipeline so tonemap instances can bind bloom_b directly.
    b8 bloom_ok = renderer_bloom_ensure_initialized(state_ptr);

    for (u8 i = 0; i < target_count; ++i) {
        if (!tonemap_instance_create(state_ptr, i, bloom_ok)) {
            PRINT_ERROR("renderer_tonemap_ensure_initialized: failed to acquire shader instance %u.", i);
            state_ptr->tonemap_failed = true;
            return false;
        }
    }

    // Fullscreen triangle covering [-1,1]x[-1,1] with UV (0,0) at top-left, (1,1) at bottom-right.
    const f32 vertices[12] = {
        -1.0f, -1.0f, 0.0f,  1.0f,
         3.0f, -1.0f, 2.0f,  1.0f,
        -1.0f,  3.0f, 0.0f, -1.0f
    };
    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_VERTEX, sizeof(vertices), false, &state_ptr->tonemap_vertex_buffer) ||
        !renderer_renderbuffer_bind(&state_ptr->tonemap_vertex_buffer, 0) ||
        !renderer_renderbuffer_load_range(&state_ptr->tonemap_vertex_buffer, 0, sizeof(vertices), vertices)) {
        PRINT_ERROR("renderer_tonemap_ensure_initialized: failed to create fullscreen vertex buffer.");
        state_ptr->tonemap_failed = true;
        return false;
    }

    state_ptr->tonemap_initialized = true;
    PRINT_INFO("HDR ACES tone-mapping pass initialized (%u targets).", target_count);
    return true;
}

//START Effects of authors (renderer/picture_effects.h)
RENDERPASS* renderer_picture_pass_get(b8 is_light_stage) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (is_light_stage) return picture_effects_light_pass_get(&state_ptr->picture_effects);
    return renderer_tonemap_ensure_initialized(state_ptr) ? &state_ptr->tonemap_pass : 0;
}

static PICTURE_PLAN picture_plan_get(const RENDER_VIEW_PACKET* world) {
    const MATERIAL_SHADER_INFO* infos[PICTURE_EFFECTS_MAX] = {0};
    for (u32 i = 0; i < world->picture_effect_count; ++i) {
        const MATERIAL_SHADER_VERSION* version = material_shader_get(world->picture_effects[i]->material_shader);
        infos[i] = version ? &version->info : 0;
    }
    return picture_plan_create(world->picture_effects, infos, world->picture_effect_count);
}

static u32 picture_output_get(u8 idx) {
    return idx >= CAMERA_OUTPUT_FIRST ? 1u + idx - CAMERA_OUTPUT_FIRST : 0u;
}

static TEXTURE_MAP* occlusion_map_get(RENDERER_SYSTEM_STATE* state_ptr, u8 idx) {
    return state_ptr->ambient_occlusion_drawn ? &state_ptr->ambient_occlusion.stages[AMBIENT_OCCLUSION_PASS_SMOOTH].maps[idx] : 0;
}

// Effects before bloom. The world's light goes from one image to the other.
static b8 renderer_picture_light_execute(const RENDER_GRAPH* graph, u32 pass_index, void* user_data) {
    (void)graph;
    (void)pass_index;
    const RENDERER_TONEMAP_GRAPH_EXEC_DATA* exec = (const RENDERER_TONEMAP_GRAPH_EXEC_DATA*)user_data;
    RENDERER_SYSTEM_STATE* state_ptr = exec->state_ptr;
    PICTURE_EFFECTS* effects = &state_ptr->picture_effects;
    const PICTURE_PLAN* plan = &state_ptr->picture_plan;
    const u8 idx = output_index_get(state_ptr, exec->attachment_index);
    PICTURE_IMAGE* images = effects->light[picture_output_get(idx)];
    // Fog that comes over dark corners isn't darkened by them, so they come first.
    PICTURE_SOURCE source = {&state_ptr->hdr_color_maps[idx], occlusion_map_get(state_ptr, idx), &state_ptr->world_eyes, exec->attachment_index};
    renderer_post_timing_begin(state_ptr);
    for (u32 i = 0; i < plan->light_count; ++i) {
        const PICTURE_STEP* step = &plan->light[i];
        PICTURE_IMAGE* image = &images[i % 2];
        const b8 reads_depth = picture_step_reads_depth(step);
        if (reads_depth && !picture_depth_read_begin(effects, exec->attachment_index)) return false;
        const f32 width = (f32)image->texture.width, height = (f32)image->texture.height;
        effects->light_pass.render_area = (Vector4){{{0.0f, 0.0f, width, height}}};
        b8 is_drawn = renderer_renderpass_begin(&effects->light_pass, &image->target);
        if (is_drawn) {
            renderer_viewport_set((Vector4){{{0.0f, height, width, -height}}});
            renderer_scissor_set((Vector4){{{0.0f, 0.0f, width, height}}});
            is_drawn = picture_step_draw(effects, step, &source, &state_ptr->tonemap_vertex_buffer);
            is_drawn = renderer_renderpass_end(&effects->light_pass) && is_drawn;
        }
        if (reads_depth) picture_depth_read_end(exec->attachment_index);
        if (!is_drawn) {
            PRINT_ERROR("Failed to draw the effect '%s'.", step->material->name);
            return false;
        }
        // The graph does it for the last one.
        if (i + 1 < plan->light_count) renderer_texture_transition(&image->texture, RHI_RESOURCE_STATE_COLOR_ATTACHMENT, RHI_RESOURCE_STATE_SHADER_READ);
        source.picture = &image->map;
        source.occlusion = 0;
    }
    return true;
}

// Into the renderpass that is open, together with an effect that can be a part of it.
static b8 tonemap_draw(RENDERER_SYSTEM_STATE* state_ptr, u8 idx) {
    const PICTURE_STEP* fused = &state_ptr->picture_plan.fused;
    MATERIAL_PICTURE_SHADER* picture = fused->material ? material_picture_shader_get(fused->material->material_shader, true) : 0;
    SHADER* shader = picture ? shader_system_get_by_id(picture->id) : state_ptr->tonemap_shader;
    if (!shader || !shader_system_use_by_id(shader->id)) return false;

    const b8 use_bloom = state_ptr->bloom_initialized && state_ptr->graphics_settings.bloom_enabled;
    // Effects before bloom have applied it already.
    TEXTURE_MAP* occlusion = state_ptr->picture_plan.light_count ? 0 : occlusion_map_get(state_ptr, idx);
    // The shader doesn't read what is off, but something has to be there.
    TEXTURE_MAP* maps[3 + MATERIAL_MAX_TEXTURES] = {state_ptr->light_map, use_bloom ? &state_ptr->bloom_b_maps[idx] : state_ptr->light_map,
                                                    occlusion ? occlusion : state_ptr->light_map};
    u32 instance = state_ptr->tonemap_instance_ids[idx];
    if (picture) {
        for (u32 i = 0; i < fused->material->map_count; ++i) maps[3 + i] = &fused->material->maps[i];
        instance = picture_instance_get(picture, fused->place, maps);
        if (instance == INVALID_ID) return false;
    }

    renderer_shader_use(shader);
    renderer_shader_bind_globals(shader);
    const RENDERER_GRAPHICS_SETTINGS* settings = &state_ptr->graphics_settings;
    const Vector4 params = {{{settings->tonemap_exposure, settings->tonemap_gamma, (f32)settings->tonemap_mode, use_bloom ? settings->bloom_intensity : 0.0f}}};
    const Vector4 options = {{{(f32)settings->antialiasing, occlusion ? 1.0f : 0.0f, picture ? material_system_time_get() : 0.0f, 0.0f}}};
    // Both shaders have these uniforms at the same places.
    shader_system_uniform_set_by_index(state_ptr->tonemap_params_location, &params);
    shader_system_uniform_set_by_index(state_ptr->tonemap_options_location, &options);
    shader_system_apply_global();

    shader_system_bind_instance(instance);
    shader_system_uniform_set_by_index(state_ptr->tonemap_texture_location, maps[0]);
    shader_system_uniform_set_by_index(state_ptr->tonemap_bloom_texture_location, maps[1]);
    shader_system_uniform_set_by_index(state_ptr->tonemap_occlusion_texture_location, maps[2]);
    if (picture && !material_system_apply_values(fused->material, picture->values)) return false;
    shader_system_apply_instance(true);

    renderer_renderbuffer_draw(&state_ptr->tonemap_vertex_buffer, 0, 3, false);
    return true;
}

// Tonemapping into an image, and the effects after it, apart from the last one, which is drawn into the window.
static b8 renderer_picture_display_execute(const RENDER_GRAPH* graph, u32 pass_index, void* user_data) {
    (void)graph;
    (void)pass_index;
    const RENDERER_TONEMAP_GRAPH_EXEC_DATA* exec = (const RENDERER_TONEMAP_GRAPH_EXEC_DATA*)user_data;
    RENDERER_SYSTEM_STATE* state_ptr = exec->state_ptr;
    PICTURE_EFFECTS* effects = &state_ptr->picture_effects;
    const PICTURE_PLAN* plan = &state_ptr->picture_plan;
    const u8 idx = output_index_get(state_ptr, exec->attachment_index);
    PICTURE_IMAGE* images = effects->display[picture_output_get(idx)];
    renderer_post_timing_begin(state_ptr);
    for (u32 i = 0; i < plan->display_count; ++i) {
        const PICTURE_STEP* step = i > 0 ? &plan->display[i - 1] : 0;
        PICTURE_IMAGE* image = &images[i % 2];
        const b8 reads_depth = step && picture_step_reads_depth(step);
        if (reads_depth && !picture_depth_read_begin(effects, exec->attachment_index)) return false;
        state_ptr->tonemap_pass.render_area = (Vector4){{{0.0f, 0.0f, (f32)image->texture.width, (f32)image->texture.height}}};
        b8 is_drawn = renderer_renderpass_begin(&state_ptr->tonemap_pass, &image->target);
        if (is_drawn) {
            renderer_viewport_reset();
            renderer_scissor_reset();
            const PICTURE_SOURCE source = {&images[(i + 1) % 2].map, 0, &state_ptr->world_eyes, exec->attachment_index};
            is_drawn = step ? picture_step_draw(effects, step, &source, &state_ptr->tonemap_vertex_buffer) : tonemap_draw(state_ptr, idx);
            is_drawn = renderer_renderpass_end(&state_ptr->tonemap_pass) && is_drawn;
        }
        if (reads_depth) picture_depth_read_end(exec->attachment_index);
        if (!is_drawn) {
            PRINT_ERROR("Failed to draw the effect '%s'.", step ? step->material->name : "tonemapping");
            return false;
        }
        if (i + 1 < plan->display_count) renderer_texture_transition(&image->texture, RHI_RESOURCE_STATE_COLOR_ATTACHMENT, RHI_RESOURCE_STATE_SHADER_READ);
    }
    return true;
}
//END Effects of authors

// The last pass of all that change the picture: tonemapping, or the last effect.
static b8 renderer_tonemap_pass_execute(const RENDER_GRAPH* graph, u32 pass_index, void* user_data) {
    (void)graph;
    (void)pass_index;
    RENDERER_TONEMAP_GRAPH_EXEC_DATA* exec = (RENDERER_TONEMAP_GRAPH_EXEC_DATA*)user_data;
    RENDERER_SYSTEM_STATE* state_ptr = exec->state_ptr;
    u8 idx = output_index_get(state_ptr, exec->attachment_index);
    const b8 is_camera = idx >= CAMERA_OUTPUT_FIRST;

    TEXTURE* window_color = renderer_window_attachment_get(idx);
    if (!window_color) {
        return false;
    }

    const b8 has_lines = is_camera && state_ptr->camera_shows_lines && render_view_ui_lines_camera_prepare(idx);
    RENDER_TARGET* target = is_camera ? state_ptr->camera_target : &state_ptr->tonemap_pass.targets[idx];
    if (is_camera) {
        // Its picture comes with a target.
    } else if (state_ptr->tonemap_target_widths[idx] != window_color->width ||
        state_ptr->tonemap_target_heights[idx] != window_color->height ||
        state_ptr->tonemap_target_generations[idx] != window_color->generation ||
        target->attachments[0].texture != window_color) {
        if (state_ptr->tonemap_target_widths[idx] != 0) {
            renderer_render_target_destroy(target, false);
        }
        target->attachments[0].texture = window_color;
        renderer_render_target_create(1, target->attachments, &state_ptr->tonemap_pass, window_color->width, window_color->height, target);
        state_ptr->tonemap_target_widths[idx] = window_color->width;
        state_ptr->tonemap_target_heights[idx] = window_color->height;
        state_ptr->tonemap_target_generations[idx] = window_color->generation;
    }
    state_ptr->tonemap_pass.render_area = (Vector4){{{0.0f, 0.0f, (f32)window_color->width, (f32)window_color->height}}};

    if (!exec->only_clears) renderer_post_timing_begin(state_ptr);
    const PICTURE_PLAN* plan = &state_ptr->picture_plan;
    const PICTURE_STEP* last = !exec->only_clears && plan->display_count ? &plan->display[plan->display_count - 1] : 0;
    // Then the renderpass isn't shared, see renderer_execute_views_via_graph().
    const b8 reads_depth = last && picture_step_reads_depth(last);
    if (reads_depth && !picture_depth_read_begin(&state_ptr->picture_effects, exec->attachment_index)) return false;

    if (!renderer_renderpass_begin(&state_ptr->tonemap_pass, target)) {
        renderer_post_timing_end(state_ptr);
        PRINT_ERROR("renderer_tonemap_pass_execute: failed to begin tonemap renderpass.");
        return false;
    }
    renderer_viewport_reset();
    renderer_scissor_reset();

    b8 is_drawn = true;
    if (last) {
        const PICTURE_SOURCE source = {&state_ptr->picture_effects.display[picture_output_get(idx)][(plan->display_count - 1) % 2].map, 0, &state_ptr->world_eyes, exec->attachment_index};
        is_drawn = picture_step_draw(&state_ptr->picture_effects, last, &source, &state_ptr->tonemap_vertex_buffer);
    } else if (!exec->only_clears) {
        is_drawn = tonemap_draw(state_ptr, idx);
    }
    if (!is_drawn) PRINT_ERROR("Failed to draw %s.", last ? last->material->name : "tonemapping");
    if (has_lines) render_view_ui_lines_camera_draw(idx);

    if (!renderer_renderpass_end(&state_ptr->tonemap_pass)) {
        renderer_post_timing_end(state_ptr);
        PRINT_ERROR("renderer_tonemap_pass_execute: failed to end tonemap renderpass.");
        return false;
    }
    if (reads_depth) picture_depth_read_end(exec->attachment_index);
    if (!exec->shares_pass) {
        renderer_post_timing_end(state_ptr);
    }
    return true;
}

static b8 renderer_bloom_passes_add(RENDER_GRAPH* graph, RENDERER_BLOOM_GRAPH_EXEC_DATA* exec, RG_RESOURCE_HANDLE hdr, RG_RESOURCE_HANDLE bright, RG_RESOURCE_HANDLE blurred) {
    u32 extract = render_graph_add_pass(graph, "bloom_extract", renderer_bloom_pass_execute, &exec[0], false);
    u32 blur = render_graph_add_pass(graph, "bloom_blur", renderer_bloom_pass_execute, &exec[1], false);
    if (extract == INVALID_ID || blur == INVALID_ID) {
        return false;
    }
    render_graph_pass_read(graph, extract, hdr, RHI_RESOURCE_STATE_SHADER_READ);
    render_graph_pass_write(graph, extract, bright, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);
    render_graph_pass_read(graph, blur, bright, RHI_RESOURCE_STATE_SHADER_READ);
    render_graph_pass_write(graph, blur, blurred, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);
    return true;
}

static b8 renderer_occlusion_passes_add(RENDER_GRAPH* graph, RENDERER_OCCLUSION_GRAPH_EXEC_DATA* exec, RG_RESOURCE_HANDLE depth, const RG_RESOURCE_HANDLE* results) {
    u32 calculate = render_graph_add_pass(graph, "ambient_occlusion", renderer_occlusion_pass_execute, &exec[0], false);
    u32 smooth = render_graph_add_pass(graph, "ambient_occlusion_smooth", renderer_occlusion_pass_execute, &exec[1], false);
    if (calculate == INVALID_ID || smooth == INVALID_ID) {
        return false;
    }
    render_graph_pass_read(graph, calculate, depth, RHI_RESOURCE_STATE_SHADER_READ);
    render_graph_pass_write(graph, calculate, results[0], RHI_RESOURCE_STATE_COLOR_ATTACHMENT);
    render_graph_pass_read(graph, smooth, results[0], RHI_RESOURCE_STATE_SHADER_READ);
    render_graph_pass_write(graph, smooth, results[1], RHI_RESOURCE_STATE_COLOR_ATTACHMENT);
    return true;
}

// What the passes between the world and the UI read and write.
typedef struct POST_RESOURCES {
    RG_RESOURCE_HANDLE hdr, depth;
    RG_RESOURCE_HANDLE bloom[2];
    RG_RESOURCE_HANDLE occlusion[AMBIENT_OCCLUSION_PASS_COUNT];
    // After the effects for light: the same as hdr without any.
    RG_RESOURCE_HANDLE light;
    // After those for the display, apart from the last one.
    RG_RESOURCE_HANDLE display;
    b8 has_bloom;
} POST_RESOURCES;

static void renderer_tonemap_reads_add(RENDER_GRAPH* graph, const RENDERER_SYSTEM_STATE* state_ptr, u32 pass, const POST_RESOURCES* post) {
    render_graph_pass_read(graph, pass, post->light, RHI_RESOURCE_STATE_SHADER_READ);
    if (post->has_bloom) render_graph_pass_read(graph, pass, post->bloom[1], RHI_RESOURCE_STATE_SHADER_READ);
    if (state_ptr->ambient_occlusion_drawn) render_graph_pass_read(graph, pass, post->occlusion[AMBIENT_OCCLUSION_PASS_SMOOTH], RHI_RESOURCE_STATE_SHADER_READ);
}

static void renderer_last_pass_reads_add(RENDER_GRAPH* graph, const RENDERER_SYSTEM_STATE* state_ptr, u32 pass, const POST_RESOURCES* post) {
    if (state_ptr->picture_plan.display_count) {
        render_graph_pass_read(graph, pass, post->display, RHI_RESOURCE_STATE_SHADER_READ);
        if (state_ptr->picture_plan.reads_depth) render_graph_pass_read(graph, pass, post->depth, RHI_RESOURCE_STATE_SHADER_READ);
    } else {
        renderer_tonemap_reads_add(graph, state_ptr, pass, post);
    }
}

static b8 renderer_post_passes_add(RENDER_GRAPH* graph, const RENDERER_SYSTEM_STATE* state_ptr, RENDERER_OCCLUSION_GRAPH_EXEC_DATA* occlusion_exec,
                                   RENDERER_BLOOM_GRAPH_EXEC_DATA* bloom_exec, RENDERER_TONEMAP_GRAPH_EXEC_DATA* tonemap_exec, const POST_RESOURCES* post) {
    const PICTURE_PLAN* plan = &state_ptr->picture_plan;
    if (state_ptr->ambient_occlusion_drawn && !renderer_occlusion_passes_add(graph, occlusion_exec, post->depth, post->occlusion)) return false;
    if (plan->light_count) {
        const u32 pass = render_graph_add_pass(graph, "picture_light", renderer_picture_light_execute, tonemap_exec, false);
        if (pass == INVALID_ID) return false;
        render_graph_pass_read(graph, pass, post->hdr, RHI_RESOURCE_STATE_SHADER_READ);
        if (state_ptr->ambient_occlusion_drawn) render_graph_pass_read(graph, pass, post->occlusion[AMBIENT_OCCLUSION_PASS_SMOOTH], RHI_RESOURCE_STATE_SHADER_READ);
        if (plan->reads_depth) render_graph_pass_read(graph, pass, post->depth, RHI_RESOURCE_STATE_SHADER_READ);
        render_graph_pass_write(graph, pass, post->light, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);
    }
    if (post->has_bloom && !renderer_bloom_passes_add(graph, bloom_exec, post->light, post->bloom[0], post->bloom[1])) return false;
    if (plan->display_count) {
        const u32 pass = render_graph_add_pass(graph, "picture_display", renderer_picture_display_execute, tonemap_exec, false);
        if (pass == INVALID_ID) return false;
        renderer_tonemap_reads_add(graph, state_ptr, pass, post);
        if (plan->reads_depth) render_graph_pass_read(graph, pass, post->depth, RHI_RESOURCE_STATE_SHADER_READ);
        render_graph_pass_write(graph, pass, post->display, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);
    }
    return true;
}

static b8 renderer_last_pass_add(RENDER_GRAPH* graph, const RENDERER_SYSTEM_STATE* state_ptr, RENDERER_TONEMAP_GRAPH_EXEC_DATA* tonemap_exec, const POST_RESOURCES* post, RG_RESOURCE_HANDLE color) {
    const u32 pass = render_graph_add_pass(graph, "tonemap", renderer_tonemap_pass_execute, tonemap_exec, false);
    if (pass == INVALID_ID) return false;
    renderer_last_pass_reads_add(graph, state_ptr, pass, post);
    render_graph_pass_write(graph, pass, color, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);
    return true;
}

// Finds out which effects the picture has, and makes the images they need.
static void renderer_picture_plan_prepare(RENDERER_SYSTEM_STATE* state_ptr, const RENDER_VIEW_PACKET* world, u8 idx, const TEXTURE* hdr) {
    PICTURE_EFFECTS* effects = &state_ptr->picture_effects;
    PICTURE_PLAN* plan = &state_ptr->picture_plan;
    *plan = world->picture_effect_count ? picture_plan_get(world) : (PICTURE_PLAN){0};
    const u32 output = picture_output_get(idx);
    if (plan->light_count && (!picture_effects_light_pass_get(effects) ||
                              !picture_images_prepare(effects->light[output], plan->light_count, true, &effects->light_pass, hdr->width, hdr->height))) {
        plan->light_count = 0;
    }
    if (plan->display_count && !picture_images_prepare(effects->display[output], plan->display_count, false, &state_ptr->tonemap_pass, hdr->width, hdr->height)) {
        plan->display_count = 0;
    }
    if (plan->light_count) state_ptr->light_map = &effects->light[output][(plan->light_count - 1) % 2].map;
}

static const RENDER_VIEW_PACKET* world_packet_find(const RENDER_PACKET* packet) {
    for (u32 i = 0; i < packet->view_count; ++i) {
        const RENDER_VIEW_PACKET* view_packet = &packet->views[i];
        if (!view_packet->view || view_packet->view->type != RENDERER_VIEW_KNOWN_TYPE_WORLD) continue;
        return view_packet->eyes.projections[0].data[0] != 0.0f ? view_packet : 0;  // all 0: there is no world in this frame
    }
    return 0;
}

const RENDER_EYES* renderer_world_eyes_get(void) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr && state_ptr->has_world_matrices ? &state_ptr->world_eyes : 0;
}

b8 renderer_camera_matrices_get(Matrice4* out_view, Matrice4* out_projection) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || !state_ptr->has_camera_matrices) return false;
    *out_view = state_ptr->camera_view;
    *out_projection = state_ptr->camera_projection;
    return true;
}

static b8 renderer_execute_views_via_graph(
    RENDERER_SYSTEM_STATE* state_ptr,
    RENDER_PACKET* packet,
    u32 view_count,
    u8 attachment_index,
    b8 is_xr) {
    RENDER_GRAPH* graph = &state_ptr->frame_graph;
    render_graph_reset(graph);

    TEXTURE* window_color = renderer_window_attachment_get(attachment_index);
    TEXTURE* window_depth = renderer_depth_attachment_get(attachment_index);

    RENDERER_GRAPH_TRANSITION_CTX transition_ctx = {
        .swapchain_color = window_color,
        .swapchain_depth = window_depth,
    };
    render_graph_set_transition_callback(graph, renderer_graph_transition_cb, &transition_ctx);

    RG_RESOURCE_HANDLE color_res = render_graph_import_texture(
        graph,
        "swapchain_color",
        window_color,
        RHI_RESOURCE_STATE_UNDEFINED,
        is_xr ? RHI_RESOURCE_STATE_COLOR_ATTACHMENT : RHI_RESOURCE_STATE_PRESENT);
    RG_RESOURCE_HANDLE depth_res = render_graph_import_texture(
        graph,
        "swapchain_depth",
        window_depth,
        RHI_RESOURCE_STATE_UNDEFINED,
        RHI_RESOURCE_STATE_UNDEFINED);

    RENDERER_VIEW_GRAPH_EXEC_DATA exec_data[RENDER_GRAPH_MAX_PASSES];
    RENDERER_TONEMAP_GRAPH_EXEC_DATA tonemap_exec = {
        .state_ptr = state_ptr,
        .attachment_index = attachment_index,
    };
    RENDERER_BLOOM_GRAPH_EXEC_DATA bloom_exec[2] = {
        {.state_ptr = state_ptr, .attachment_index = attachment_index, .subpass = 0},
        {.state_ptr = state_ptr, .attachment_index = attachment_index, .subpass = 1},
    };
    RENDERER_OCCLUSION_GRAPH_EXEC_DATA occlusion_exec[AMBIENT_OCCLUSION_PASS_COUNT] = {
        {.state_ptr = state_ptr, .attachment_index = attachment_index, .pass = AMBIENT_OCCLUSION_PASS_CALCULATE},
        {.state_ptr = state_ptr, .attachment_index = attachment_index, .pass = AMBIENT_OCCLUSION_PASS_SMOOTH},
    };
    u32 clamped_count = YMIN(view_count, RENDER_GRAPH_MAX_PASSES);
    const RENDER_VIEW_PACKET* world = world_packet_find(packet);
    state_ptr->has_world_matrices = world != 0;
    if (world) {
        state_ptr->world_eyes = world->eyes;
    }

    b8 hdr_active = false;
    for (u32 i = 0; i < clamped_count; ++i) {
        const RENDER_VIEW* view = packet->views[i].view;
        if ((view->type == RENDERER_VIEW_KNOWN_TYPE_SKYBOX || view->type == RENDERER_VIEW_KNOWN_TYPE_WORLD) &&
            view->renderpass_count > 0 && view->passes[0].render_target_count > 0 &&
            view->passes[0].targets[0].attachment_count > 0 &&
            view->passes[0].targets[0].attachments[0].is_hdr) {
            hdr_active = true;
            break;
        }
    }

    // Without a world, the UI's pass only clears the window first.
    if (packet->has_no_world) {
        tonemap_exec.only_clears = true;
        tonemap_exec.shares_pass = true;
        hdr_active = renderer_tonemap_ensure_initialized(state_ptr);
    }

    RG_RESOURCE_HANDLE scene_color_res = color_res;
    POST_RESOURCES post = {.depth = depth_res};
    state_ptr->ambient_occlusion_drawn = false;
    state_ptr->picture_plan = (PICTURE_PLAN){0};
    b8 tonemap_pending = false;
    if (packet->has_no_world) {
        tonemap_pending = hdr_active;
    } else if (hdr_active && renderer_tonemap_ensure_initialized(state_ptr)) {
        TEXTURE* hdr_color = renderer_hdr_attachment_get(attachment_index);
        if (hdr_color) {
            const u8 output = output_index_get(state_ptr, attachment_index);
            state_ptr->light_map = &state_ptr->hdr_color_maps[output];
            if (world) renderer_picture_plan_prepare(state_ptr, world, output, hdr_color);
            const PICTURE_PLAN* plan = &state_ptr->picture_plan;
            post.hdr = render_graph_import_texture(
                graph,
                "hdr_color",
                hdr_color,
                RHI_RESOURCE_STATE_UNDEFINED,
                RHI_RESOURCE_STATE_UNDEFINED);
            post.light = post.hdr;
            if (plan->light_count) {
                post.light = render_graph_import_texture(graph, "picture_light", state_ptr->light_map->texture, RHI_RESOURCE_STATE_UNDEFINED, RHI_RESOURCE_STATE_UNDEFINED);
            }
            if (plan->display_count) {
                TEXTURE* display = &state_ptr->picture_effects.display[picture_output_get(output)][(plan->display_count - 1) % 2].texture;
                post.display = render_graph_import_texture(graph, "picture_display", display, RHI_RESOURCE_STATE_UNDEFINED, RHI_RESOURCE_STATE_UNDEFINED);
            }
            if (state_ptr->bloom_initialized && state_ptr->graphics_settings.bloom_enabled) {
                u8 b_idx = output_index_get(state_ptr, attachment_index);
                renderer_bloom_ensure_targets_for_index(state_ptr, b_idx, hdr_color->width, hdr_color->height);
                post.bloom[0] = render_graph_import_texture(
                    graph,
                    "bloom_a",
                    &state_ptr->bloom_a_textures[b_idx],
                    RHI_RESOURCE_STATE_UNDEFINED,
                    RHI_RESOURCE_STATE_UNDEFINED);
                post.bloom[1] = render_graph_import_texture(
                    graph,
                    "bloom_b",
                    &state_ptr->bloom_b_textures[b_idx],
                    RHI_RESOURCE_STATE_UNDEFINED,
                    RHI_RESOURCE_STATE_UNDEFINED);
                post.has_bloom = true;
            }
            if (world && state_ptr->graphics_settings.ambient_occlusion_enabled &&
                ambient_occlusion_prepare(&state_ptr->ambient_occlusion, RENDERER_MAX_HDR_TARGETS, attachment_index, hdr_color->width, hdr_color->height)) {
                const char* names[AMBIENT_OCCLUSION_PASS_COUNT] = {"ambient_occlusion", "ambient_occlusion_smooth"};
                for (u32 s = 0; s < AMBIENT_OCCLUSION_PASS_COUNT; ++s) {
                    post.occlusion[s] = render_graph_import_texture(
                        graph,
                        names[s],
                        &state_ptr->ambient_occlusion.stages[s].textures[attachment_index],
                        RHI_RESOURCE_STATE_UNDEFINED,
                        RHI_RESOURCE_STATE_UNDEFINED);
                }
                state_ptr->ambient_occlusion_drawn = true;
            }
            scene_color_res = post.hdr;
            tonemap_pending = true;
        }
    }

    const PICTURE_PLAN* plan = &state_ptr->picture_plan;
    const b8 last_reads_depth = plan->display_count && picture_step_reads_depth(&plan->display[plan->display_count - 1]);
    RENDER_VIEW_PACKET* skybox_packet = 0;
    for (u32 i = 0; i < clamped_count; ++i) {
        RENDER_VIEW_PACKET* view_packet = &packet->views[i];
        const RENDER_VIEW* view = view_packet->view;
        E_RENDER_VIEW_KNOWN_TYPE type = view->type;
        // Picking follows the mouse, which means nothing in a headset.
        if (is_xr && type == RENDERER_VIEW_KNOWN_TYPE_PICK) {
            continue;
        }

        // The world draws on top of the skybox, in the same pass.
        if (type == RENDERER_VIEW_KNOWN_TYPE_SKYBOX && i + 1 < clamped_count &&
            packet->views[i + 1].view->type == RENDERER_VIEW_KNOWN_TYPE_WORLD) {
            skybox_packet = view_packet;
            continue;
        }

        // Insert Bloom and ACES tone-mapping passes after scene passes and before SDR UI.
        RENDERER_TONEMAP_GRAPH_EXEC_DATA* tonemap = 0;
        if (tonemap_pending && type == RENDERER_VIEW_KNOWN_TYPE_UI) {
            if (!tonemap_exec.only_clears && !renderer_post_passes_add(graph, state_ptr, occlusion_exec, bloom_exec, &tonemap_exec, &post)) return false;
            if (last_reads_depth) {
                // What the UI draws may need the depth buffer again, and that can't change in the middle of a pass.
                if (!renderer_last_pass_add(graph, state_ptr, &tonemap_exec, &post, color_res)) return false;
            } else {
                tonemap = &tonemap_exec;  // In the same pass as the UI.
                tonemap_exec.shares_pass = true;
            }
            tonemap_pending = false;
        }

        exec_data[i].state_ptr = state_ptr;
        exec_data[i].view_packet = view_packet;
        exec_data[i].first_packet = skybox_packet;
        exec_data[i].tonemap = tonemap;
        exec_data[i].frame_number = state_ptr->plugin.frame_number;
        exec_data[i].attachment_index = attachment_index;
        exec_data[i].view_index = i;

        b8 has_side_effects = false;
        if (type == RENDERER_VIEW_KNOWN_TYPE_PICK) {
            has_side_effects = true;
        }

        u32 pass_idx = render_graph_add_pass(graph, view->name, renderer_graph_view_pass_execute, &exec_data[i], has_side_effects);
        if (pass_idx == INVALID_ID) {
            return false;
        }

        switch (type) {
            case RENDERER_VIEW_KNOWN_TYPE_SKYBOX:
                render_graph_pass_write(graph, pass_idx, scene_color_res, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);
                break;
            case RENDERER_VIEW_KNOWN_TYPE_WORLD:
                if (skybox_packet) {
                    render_graph_pass_write(graph, pass_idx, scene_color_res, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);
                    skybox_packet = 0;
                } else {
                    render_graph_pass_read_write(graph, pass_idx, scene_color_res, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);
                }
                render_graph_pass_write(graph, pass_idx, depth_res, RHI_RESOURCE_STATE_DEPTH_ATTACHMENT);
                break;
            case RENDERER_VIEW_KNOWN_TYPE_UI:
                if (tonemap && tonemap->only_clears) {
                    render_graph_pass_write(graph, pass_idx, color_res, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);
                } else if (tonemap) {
                    renderer_last_pass_reads_add(graph, state_ptr, pass_idx, &post);
                    render_graph_pass_write(graph, pass_idx, color_res, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);
                } else {
                    render_graph_pass_read_write(graph, pass_idx, color_res, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);
                }
                break;
            case RENDERER_VIEW_KNOWN_TYPE_PICK:
                // Offscreen pick target and CPU pixel readback (side-effect pass).
                break;
            default:
                graph->passes[pass_idx].has_side_effects = true;
                render_graph_pass_read_write(graph, pass_idx, color_res, RHI_RESOURCE_STATE_COLOR_ATTACHMENT);
                break;
        }
    }

    if (tonemap_pending && (!renderer_post_passes_add(graph, state_ptr, occlusion_exec, bloom_exec, &tonemap_exec, &post) ||
                            !renderer_last_pass_add(graph, state_ptr, &tonemap_exec, &post, color_res))) {
        return false;
    }

    if (!render_graph_compile(graph)) {
        PRINT_ERROR("renderer_execute_views_via_graph: render graph compilation failed.");
        return false;
    }

    return render_graph_execute(graph);
}

// Renders every view for both eyes at once, with matrices derived from the views' camera matrices.
static b8 render_xr_eyes(RENDERER_SYSTEM_STATE* state_ptr, RENDER_PACKET* packet, u8 eye_count) {
    PLATFORM_XR_EYE xr_eyes[RENDER_MAX_EYES];
    for (u8 eye = 0; eye < eye_count; ++eye) {
        if (!platform_xr_eye_get(eye, &xr_eyes[eye])) {
            return false;
        }
    }

    u32 view_count = YMIN(packet->view_count, XR_MAX_PACKET_VIEWS);
    for (u32 i = 0; i < view_count; ++i) {
        RENDER_VIEW_PACKET* view_packet = &packet->views[i];
        E_RENDER_VIEW_KNOWN_TYPE type = view_packet->view->type;
        if (type != RENDERER_VIEW_KNOWN_TYPE_WORLD && type != RENDERER_VIEW_KNOWN_TYPE_SKYBOX) {
            continue;
        }
        RENDER_EYES* eyes = &view_packet->eyes;
        Matrice4 camera_view = eyes->views[0];
        for (u8 eye = 0; eye < eye_count; ++eye) {
            eyes->projections[eye] = xr_eye_projection(&xr_eyes[eye], XR_NEAR_CLIP, XR_FAR_CLIP);
            eyes->views[eye] = xr_eye_view(camera_view, &xr_eyes[eye]);
            Matrice4 eye_to_world = Matrice4_inverse(eyes->views[eye]);
            eyes->positions[eye] = (Vector4){{{eye_to_world.data[12], eye_to_world.data[13], eye_to_world.data[14], 0.0f}}};
        }
        eyes->count = eye_count;
        if (type == RENDERER_VIEW_KNOWN_TYPE_WORLD) {
            view_packet->shadow_position = (Vector3){{{eyes->positions[0].x, eyes->positions[0].y, eyes->positions[0].z}}};
            view_packet->shadow_forward = Matrice4_forward(eyes->views[0]);
            view_packet->shadow_start = 0.0f;
            // The packet was culled for the window's camera, which sees less and doesn't turn with the head.
            render_view_world_packet_cull(view_packet);
        }
    }

    if (state_ptr->plugin.xr_foveation_set) {
        state_ptr->plugin.xr_foveation_set(&state_ptr->plugin, state_ptr->graphics_settings.xr_foveation);
    }
    u8 attachment_index = state_ptr->plugin.window_attachment_index_get(&state_ptr->plugin);
    if (!renderer_execute_views_via_graph(state_ptr, packet, view_count, attachment_index, true)) {
        PRINT_ERROR("Error rendering views for the eyes.");
        return false;
    }
    for (u8 eye = 0; eye < eye_count; ++eye) {
        renderer_picture_on_drawn(&state_ptr->plugin, attachment_index, eye, eye_count);
    }
    return true;
}

b8 renderer_main_window_ready(void) {
    u32 width, height;
    if (platform_window_size_get(platform_window_main_get(), &width, &height) && (width == 0 || height == 0)) return false;  // minimized
    return !renderer_flag_enabled_get(RENDERER_CONFIG_FLAG_VSYNC_ENABLED_BIT) || platform_window_can_draw(platform_window_main_get());
}

RENDER_TARGET* renderer_window_begin(PLATFORM_WINDOW window, u32 width, u32 height, RENDERPASS* pass) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr->plugin.window_begin ? state_ptr->plugin.window_begin(&state_ptr->plugin, window, width, height, pass) : 0;
}

//START Camera textures
static u8 camera_output_choose(RENDERER_SYSTEM_STATE* state_ptr, const RENDER_CAMERA_PACKET* camera) {
    CAMERA_OUTPUT* outputs = state_ptr->camera_outputs;
    i32 same_size = -1, own = -1, oldest = 0;
    for (i32 i = 0; i < CAMERA_OUTPUT_COUNT; ++i) {
        if (outputs[i].width == camera->width && outputs[i].height == camera->height) same_size = i;
        if (outputs[i].user == camera->texture) own = i;
        if (outputs[i].used_frame < outputs[oldest].used_frame) oldest = i;
    }
    return (u8)(CAMERA_OUTPUT_FIRST + (same_size >= 0 ? same_size : own >= 0 ? own : oldest));
}

// Makes what is missing, in the size of the camera texture.
static b8 camera_output_prepare(RENDERER_SYSTEM_STATE* state_ptr, const RENDER_CAMERA_PACKET* camera, u8 index) {
    CAMERA_OUTPUT* output = &state_ptr->camera_outputs[index - CAMERA_OUTPUT_FIRST];
    if (output->width != camera->width || output->height != camera->height) {
        const u32 generation = ++output->depth_generation;
        camera_output_release(output);
        output->width = camera->width;
        output->height = camera->height;
        output->depth = (TEXTURE){
            .id = 0x77000000u + index,
            .type = TEXTURE_TYPE_2D,
            .width = camera->width,
            .height = camera->height,
            .channel_count = 4,
            .flags = TEXTURE_FLAG_DEPTH | TEXTURE_FLAG_IS_WRITEABLE,
            .generation = generation};
        string_ncopy(output->depth.name, "__camera_depth__", TEXTURE_NAME_MAX_LENGTH);
        renderer_texture_create_writeable(&output->depth);
    }
    output->user = camera->texture;
    output->used_frame = state_ptr->plugin.frame_number;

    return output_maps_create(state_ptr, index);
}

// The same way as the world gets to the window, but into the texture.
static b8 camera_texture_draw(RENDERER_SYSTEM_STATE* state_ptr, const RENDER_CAMERA_PACKET* camera) {
    if (!renderer_tonemap_ensure_initialized(state_ptr)) return false;
    state_ptr->is_drawing_camera = true;
    state_ptr->camera_picture = camera_texture_picture_prepare(camera->texture, camera->width, camera->height, &state_ptr->tonemap_pass, &state_ptr->camera_target);
    state_ptr->camera_shows_lines = camera->shows_debug_lines;
    state_ptr->camera_viewport = (Vector4){{{0.0f, (f32)camera->height, (f32)camera->width, -(f32)camera->height}}};
    state_ptr->camera_scissor = (Vector4){{{0.0f, 0.0f, (f32)camera->width, (f32)camera->height}}};
    const u8 index = camera_output_choose(state_ptr, camera);
    b8 is_drawn = state_ptr->camera_picture && camera_output_prepare(state_ptr, camera, index);
    if (is_drawn) {
        RENDER_PACKET packet = {.view_count = (u16)camera->view_count, .views = camera->views};
        is_drawn = renderer_execute_views_via_graph(state_ptr, &packet, packet.view_count, index, false);
        renderer_texture_transition(state_ptr->camera_picture, RHI_RESOURCE_STATE_COLOR_ATTACHMENT, RHI_RESOURCE_STATE_SHADER_READ);
    }
    state_ptr->is_drawing_camera = false;
    state_ptr->camera_picture = 0;
    state_ptr->camera_target = 0;
    // The window has no world in this frame.
    state_ptr->has_world_matrices = false;
    if (!is_drawn) PRINT_ERROR("Failed to draw a camera texture.");
    return is_drawn;
}
//END Camera textures

static b8 draw_frame(RENDER_PACKET* packet, const struct FRAME_DATA* p_frame_data) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    state_ptr->plugin.frame_number++;
    b8 has_main_window = !packet->skips_main_window;
    // Make sure the window is not currently being resized by waiting a designated
    // number of frames after the last resize operation before performing the backend updates.
    if (state_ptr->resizing) {
        state_ptr->frames_since_resize++;

        // If the required number of frames have passed since the resize, go ahead and perform the actual updates.
        if (state_ptr->frames_since_resize >= 30) {
            f32 width = state_ptr->framebuffer_width;
            f32 height = state_ptr->framebuffer_height;
            renderer_device_wait_idle();
            render_graph_pool_clear(&state_ptr->frame_graph);
            render_view_system_on_window_resize(width, height);
            state_ptr->plugin.resized(&state_ptr->plugin, width, height);
            for (u32 i = 0; i < RENDERER_MAX_HDR_TARGETS; ++i) {
                if (state_ptr->tonemap_initialized && i < state_ptr->tonemap_target_count && state_ptr->tonemap_target_widths[i] != 0) {
                    renderer_render_target_destroy(&state_ptr->tonemap_pass.targets[i], false);
                }
                state_ptr->tonemap_target_widths[i] = 0;
                state_ptr->tonemap_target_heights[i] = 0;
            }

            // Notify views of the resize.
            render_view_system_on_window_resize(width, height);

            state_ptr->frames_since_resize = 0;
            state_ptr->resizing = false;
        } else {
            // Not drawn in this frame, try again next time, also with idle rendering.
            has_main_window = false;
            engine_request_redraw();
        }
    }
    const b8 has_windows = packet->window_count > 0 && render_view_ui_windows_prepare(packet);
    const b8 has_camera = packet->camera.texture && !state_ptr->resizing;
    if (packet->camera.texture && !has_camera) camera_texture_drawn_set(packet->camera.texture, false);
    if (!has_main_window && !has_windows && !has_camera) return true;

    // If the begin frame returned successfully, mid-frame operations may continue.
    yzero_memory(&state_ptr->current_frame_stats, sizeof(RENDERER_FRAME_STATS));
    state_ptr->post_timing_open = false;
    f64 t_total_start = platform_get_absolute_time();
    if (state_ptr->plugin.frame_begin(&state_ptr->plugin, p_frame_data, has_main_window)) {
        f64 t_after_begin = platform_get_absolute_time();
        state_ptr->current_frame_stats.cpu_frame_begin_ms = (t_after_begin - t_total_start) * 1000.0;

        u8 eye_count = state_ptr->plugin.xr_eye_count_get ? state_ptr->plugin.xr_eye_count_get(&state_ptr->plugin) : 0;
        if (has_camera) {
            // A picture of the window that can't show it yet is out of date.
            const b8 is_drawn = eye_count == 0 && camera_texture_draw(state_ptr, &packet->camera);
            camera_texture_drawn_set(packet->camera.texture, is_drawn || eye_count > 0);
            if (!has_main_window) engine_request_redraw();
        }
        if (eye_count == 0 && has_main_window) {
            u8 attachment_index = state_ptr->plugin.window_attachment_index_get(&state_ptr->plugin);
            if (!renderer_execute_views_via_graph(state_ptr, packet, packet->view_count, attachment_index, false)) {
                PRINT_ERROR("Error executing frame render graph.");
                return false;
            }
            renderer_picture_on_drawn(&state_ptr->plugin, attachment_index, 0, 0);
        } else if (eye_count > 0 && !render_xr_eyes(state_ptr, packet, eye_count)) {
            return false;
        }
        if (has_windows) {
            renderer_gpu_timing_scope_begin(RHI_GPU_TIMING_SCOPE_UI);
            render_view_ui_windows_draw(packet, state_ptr->plugin.frame_number);
            renderer_gpu_timing_scope_end(RHI_GPU_TIMING_SCOPE_UI);
        }

        f64 t_after_views = platform_get_absolute_time();
        state_ptr->current_frame_stats.cpu_render_views_ms = (t_after_views - t_after_begin) * 1000.0;

        // End the frame. If this fails, it is likely unrecoverable.
        b8 result = state_ptr->plugin.frame_end(&state_ptr->plugin, p_frame_data);

        f64 t_after_end = platform_get_absolute_time();
        state_ptr->current_frame_stats.cpu_frame_end_ms = (t_after_end - t_after_views) * 1000.0;
        state_ptr->current_frame_stats.cpu_total_render_ms = (t_after_end - t_total_start) * 1000.0;

        if (!result) {
            PRINT_ERROR("renderer_end_frame failed. Application shutting down...");
            return false;
        }
        render_commands_picture_drawn();
        if (!has_main_window) return true;
        renderer_picture_on_submitted(&state_ptr->plugin);
        if (state_ptr->plugin.gpu_timings_get) {
            RHI_GPU_FRAME_TIMINGS gpu_timings = {0};
            if (state_ptr->plugin.gpu_timings_get(&state_ptr->plugin, &gpu_timings)) {
                state_ptr->current_frame_stats.gpu_frame_ms = gpu_timings.frame_ms;
                state_ptr->current_frame_stats.gpu_shadow_ms = gpu_timings.shadow_ms;
                state_ptr->current_frame_stats.gpu_world_ms = gpu_timings.world_ms;
                state_ptr->current_frame_stats.gpu_post_ms = gpu_timings.post_ms;
                state_ptr->current_frame_stats.gpu_ui_ms = gpu_timings.ui_ms;
                state_ptr->current_frame_stats.gpu_timing_valid = gpu_timings.valid;
            }
        }
        u64 presented = RF_FETCH_ADD(&state_ptr->presented_frames, 1u) + 1u;
        rf_stats_lock(&state_ptr->stats_lock);
        state_ptr->last_frame_stats = state_ptr->current_frame_stats;
        f32 weight = 1.0f / (f32)YMIN(presented, 256u);
        state_ptr->average_shadow_draws += ((f32)state_ptr->last_frame_stats.shadow_draws - state_ptr->average_shadow_draws) * weight;
        state_ptr->average_gpu_shadow_ms += ((f32)state_ptr->last_frame_stats.gpu_shadow_ms - state_ptr->average_gpu_shadow_ms) * weight;
        rf_stats_unlock(&state_ptr->stats_lock);
    } else {
        if (has_camera) camera_texture_drawn_set(packet->camera.texture, false);
        // Swapchain recreation must execute on the Main Thread (fires events).
        if (render_extract_is_render_thread()) render_extract_pipeline_request_main_sync(&state_ptr->extract_pipeline);
    }

    return true;
}

static b8 draw_frame_from_extract(RENDER_EXTRACT_FRAME* extract, void* ctx) {
    (void)ctx;
    render_commands_run();
    return draw_frame(&extract->packet, &extract->frame_data);
}

b8 renderer_draw_frame(RENDER_PACKET* packet, const struct FRAME_DATA* p_frame_data) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || !packet || !p_frame_data) {
        return false;
    }

    // Update camera matrices on Main Thread before handing off to Render Thread.
    const RENDER_VIEW_PACKET* world = world_packet_find(packet);
    state_ptr->has_camera_matrices = world != 0;
    if (world) {
        state_ptr->camera_view = world->eyes.views[0];
        state_ptr->camera_projection = world->eyes.projections[0];
    }

    // Run application layer render callbacks on Main Thread (may mutate game/UI state).
    layers_system_render(p_frame_data);

    const UI_HOST* ui_host = ui_host_get_current();
    const b8 has_panels = ui_host && ui_host->panel_count > 0;
    const b8 overlapped = state_ptr->extract_pipeline.mode == RENDER_EXTRACT_MODE_OVERLAPPED;
    const b8 sync_requested = render_extract_pipeline_take_main_sync(&state_ptr->extract_pipeline);
    const b8 must_sync_main = !overlapped ||
                              state_ptr->resizing ||
                              state_ptr->render_flag_changed ||
                              sync_requested ||
                              renderer_picture_is_pending() ||
                              packet->window_count > 0 ||
                              has_panels ||
                              platform_xr_requested();

    RENDER_EXTRACT_FRAME* extract = render_extract_pipeline_begin_slot(&state_ptr->extract_pipeline);
    if (!extract) {
        return false;
    }

    extract->frame_data.delta_time = p_frame_data->delta_time;
    extract->frame_data.total_time = p_frame_data->total_time;
    extract->frame_data.drawn_mesh_count = p_frame_data->drawn_mesh_count;
    extract->frame_data.application_frame_data = p_frame_data->application_frame_data;
    extract->graphics_settings = state_ptr->graphics_settings;
    extract->has_world_camera = state_ptr->has_camera_matrices;
    extract->camera_view = state_ptr->camera_view;
    extract->camera_projection = state_ptr->camera_projection;
    extract->sync_after = renderer_picture_is_pending();

    // What is new is there for a picture that is drawn right now, and has its numbers in the snapshots.
    if (must_sync_main) renderer_flush_if_main();

    // STAGE_RENDER_EXTRACT: snapshot all inputs read by renderer_draw_frame.
    light_system_extract_snapshot(&extract->lights);
    if (packet->camera.texture && packet->camera.has_own_light) {
        // Nothing else in this frame is lit: the window shows no world then.
        extract->lights.has_dir_light = true;
        extract->lights.dir_light = (DIRECTIONAL_LIGHT_DATA){.color = packet->camera.light_color, .direction = packet->camera.light_direction};
        extract->lights.point_light_count = 0;
    }
    material_system_extract_snapshot(&extract->materials);
    skinning_extract_snapshot(&extract->skinning);
    u32 line_count = 0;
    b8 lines_need_depth = false;
    const DEBUG_LINE_VERTEX* line_verts = 0;
    debug_lines_raw_snapshot(&line_count, &lines_need_depth, &line_verts);
    render_extract_copy_debug_lines(extract, line_count, lines_need_depth, line_verts);
    if (!render_extract_frame_copy_packet(extract, packet)) {
        PRINT_ERROR("renderer_draw_frame: failed to snapshot frame packet.");
        return false;
    }

    if (must_sync_main) {
        renderer_flush_if_main();
        state_ptr->render_flag_changed = false;
        // A window that closes meanwhile stays until its picture is submitted.
        platform_windows_hold(true);
        const b8 is_drawn = render_extract_pipeline_submit(&state_ptr->extract_pipeline, extract, true);
        platform_windows_hold(false);
        return is_drawn;
    }

    return render_extract_pipeline_submit(&state_ptr->extract_pipeline, extract, false);
}

u64 renderer_frames_presented_get(void) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr ? RF_LOAD_ACQUIRE(&state_ptr->presented_frames) : 0;
}

void renderer_frame_stats_get(RENDERER_FRAME_STATS* out_stats) {
    if (!out_stats) {
        return;
    }
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr) {
        yzero_memory(out_stats, sizeof(RENDERER_FRAME_STATS));
        return;
    }
    rf_stats_lock(&state_ptr->stats_lock);
    *out_stats = state_ptr->last_frame_stats;
    rf_stats_unlock(&state_ptr->stats_lock);
}

void renderer_gpu_timing_scope_begin(E_RHI_GPU_TIMING_SCOPE scope) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (state_ptr && state_ptr->device_initialized && state_ptr->plugin.gpu_timing_scope_begin) {
        state_ptr->plugin.gpu_timing_scope_begin(&state_ptr->plugin, scope);
    }
}

void renderer_gpu_timing_scope_end(E_RHI_GPU_TIMING_SCOPE scope) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (state_ptr && state_ptr->device_initialized && state_ptr->plugin.gpu_timing_scope_end) {
        state_ptr->plugin.gpu_timing_scope_end(&state_ptr->plugin, scope);
    }
}

void renderer_frame_stats_log(void) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr) {
        return;
    }
    METRICS_FRAME_STATS ms;
    metrics_frame_stats(&ms);
    TEXTURE_SYSTEM_STATS textures;
    texture_system_stats_get(&textures);
    RENDERER_FRAME_STATS rs_copy;
    f32 avg_shadow_draws, avg_gpu_shadow_ms;
    rf_stats_lock(&state_ptr->stats_lock);
    rs_copy = state_ptr->last_frame_stats;
    avg_shadow_draws = state_ptr->average_shadow_draws;
    avg_gpu_shadow_ms = state_ptr->average_gpu_shadow_ms;
    rf_stats_unlock(&state_ptr->stats_lock);
    const RENDERER_FRAME_STATS* rs = &rs_copy;
    const RHI_CAPABILITIES* caps = &state_ptr->capabilities;
    const char* api_name = state_ptr->plugin.backend_api == RENDERER_BACKEND_API_VULKAN ? "vulkan"
        : (state_ptr->plugin.backend_api == RENDERER_BACKEND_API_WEBGPU ? "webgpu" : "unknown");
    const char* gpu_name = caps->device_name[0] ? caps->device_name : "Unknown";
    const char* gpu_type = "Unknown";
    switch (caps->device_type) {
        case RHI_GPU_TYPE_INTEGRATED: gpu_type = "Integrated"; break;
        case RHI_GPU_TYPE_DISCRETE: gpu_type = "Discrete"; break;
        case RHI_GPU_TYPE_VIRTUAL: gpu_type = "Virtual"; break;
        case RHI_GPU_TYPE_CPU: gpu_type = "CPU"; break;
        default: break;
    }
    char gpu_time_str[128];
    if (rs->gpu_timing_valid) {
        string_format(
            gpu_time_str,
            "gpu_ms(total=%.3f shadow=%.3f world=%.3f post=%.3f ui=%.3f)",
            rs->gpu_frame_ms, rs->gpu_shadow_ms, rs->gpu_world_ms, rs->gpu_post_ms, rs->gpu_ui_ms);
    } else {
        string_format(gpu_time_str, "gpu_ms=n/a");
    }
    const CPU_TOPOLOGY* topo = cpu_topology_get();
    THREAD_PROFILER_SNAPSHOT tp;
    thread_profiler_snapshot(&tp);
    PRINT_INFO(
        "[PERF] api=%s render_thread=%s gpu=\"%s (%s)\" cull=%s auto=%u hiz=%u mdi=%u foveation=%u aa=%u ao=%u cubes=%u scene(meshes=%u geometries=%u tris=%llu max_tris=%u) fps=%.1f frame_ms(avg=%.2f p50=%.2f p95=%.2f p99=%.2f) cpu_render_ms(total=%.3f begin=%.3f views=%.3f end=%.3f) %s passes=%u draws=%u(idx=%u) tris=%llu shaders=%u glob=%u inst=%u unif=%u vp=%u sc=%u trans=%u obj_updates=%u shadow_draws=%u shadow_avg(draws=%.2f gpu_ms=%.3f) textures(count=%u compressed=%u mib=%.1f load_s=%.2f) cpu(total=%u P=%u E=%u hetero=%u) workers(frame=%u io=%u) threads(main=%.1f%% render=%.1f%% frame_avg=%.1f%% io_avg=%.1f%% idle_park=%.1f%%)",
        api_name,
        state_ptr->extract_pipeline.mode == RENDER_EXTRACT_MODE_OVERLAPPED ? "1-frame" : "0-lag",
        gpu_name,
        gpu_type,
        state_ptr->graphics_settings.gpu_culling_enabled ? "gpu" : "cpu",
        (u32)state_ptr->graphics_settings.culling_auto,
        (u32)state_ptr->graphics_settings.hiz_occlusion_enabled,
        (u32)renderer_graphics_settings_multi_draw(&state_ptr->graphics_settings, &state_ptr->capabilities),
        state_ptr->capabilities.supports_xr_foveation ? state_ptr->graphics_settings.xr_foveation : 0u,
        state_ptr->graphics_settings.antialiasing,
        (u32)state_ptr->ambient_occlusion_drawn,
        state_ptr->graphics_settings.cube_stress_count,
        state_ptr->scene_analysis.mesh_count,
        state_ptr->scene_analysis.geometry_count,
        (unsigned long long)state_ptr->scene_analysis.triangle_count,
        state_ptr->scene_analysis.max_geometry_triangles,
        ms.fps,
        ms.avg_ms, ms.p50_ms, ms.p95_ms, ms.p99_ms,
        rs->cpu_total_render_ms, rs->cpu_frame_begin_ms, rs->cpu_render_views_ms, rs->cpu_frame_end_ms,
        gpu_time_str,
        rs->render_passes,
        rs->draw_calls, rs->indexed_draw_calls,
        (unsigned long long)rs->triangles,
        rs->shader_binds, rs->shader_global_applies, rs->shader_instance_applies, rs->uniform_sets,
        rs->viewport_sets, rs->scissor_sets, rs->texture_transitions, rs->object_updates, rs->shadow_draws,
        avg_shadow_draws, avg_gpu_shadow_ms,
        textures.count, textures.compressed_count, (f64)textures.bytes / MEBIBYTES(1), textures.loading_seconds,
        topo->total_core_count, topo->p_core_count, topo->e_core_count, (u32)topo->is_heterogeneous,
        job_system_worker_count(), job_system_io_worker_count(),
        tp.main_util_pct, tp.render_util_pct, tp.frame_avg_util_pct, tp.io_avg_util_pct, tp.idle_park_ratio_pct);
    if (tp.active_track_count > 0U) {
        char tracks_buf[1024];
        tracks_buf[0] = '\0';
        u64 offset = 0ULL;
        for (u32 i = 0U; i < THREAD_PROFILER_MAX_TRACKS; ++i) {
            const THREAD_TRACK_SNAPSHOT* tr = &tp.tracks[i];
            if (!tr->active) {
                continue;
            }
            const char* cls = tr->core_class == CPU_CORE_CLASS_PERFORMANCE ? "P"
                : (tr->core_class == CPU_CORE_CLASS_EFFICIENCY ? "E" : "A");
            char item[96];
            string_format(
                item,
                " %s[%s]:%.2fms/%.1f%%/park=%.1f%%/j=%llu",
                tr->name, cls, tr->busy_ms, tr->util_pct, tr->park_pct, (unsigned long long)tr->jobs_last_frame);
            u64 item_len = string_length(item);
            if (offset + item_len + 1ULL >= sizeof(tracks_buf)) {
                break;
            }
            ycopy_memory(tracks_buf + offset, item, item_len);
            offset += item_len;
            tracks_buf[offset] = '\0';
        }
        PRINT_INFO("[PERF][THREADS]%s", tracks_buf);
    }
}

void renderer_viewport_set(Vector4 rect) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (state_ptr->in_renderpass && state_ptr->viewport_valid &&
        state_ptr->bound_viewport.x == rect.x &&
        state_ptr->bound_viewport.y == rect.y &&
        state_ptr->bound_viewport.z == rect.z &&
        state_ptr->bound_viewport.w == rect.w) {
        return;
    }
    state_ptr->current_frame_stats.viewport_sets++;
    state_ptr->plugin.viewport_set(&state_ptr->plugin, rect);
    if (state_ptr->in_renderpass) {
        state_ptr->bound_viewport = rect;
        state_ptr->viewport_valid = true;
    }
}

void renderer_viewport_reset(void) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    state_ptr->viewport_valid = false;
    if (state_ptr->is_drawing_camera) {
        renderer_viewport_set(state_ptr->camera_viewport);  // backends only know the size of the window
        return;
    }
    state_ptr->current_frame_stats.viewport_sets++;
    state_ptr->plugin.viewport_reset(&state_ptr->plugin);
}

void renderer_scissor_set(Vector4 rect) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (state_ptr->in_renderpass && state_ptr->scissor_valid &&
        state_ptr->bound_scissor.x == rect.x &&
        state_ptr->bound_scissor.y == rect.y &&
        state_ptr->bound_scissor.z == rect.z &&
        state_ptr->bound_scissor.w == rect.w) {
        return;
    }
    state_ptr->current_frame_stats.scissor_sets++;
    state_ptr->plugin.scissor_set(&state_ptr->plugin, rect);
    if (state_ptr->in_renderpass) {
        state_ptr->bound_scissor = rect;
        state_ptr->scissor_valid = true;
    }
}

void renderer_scissor_reset(void) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    state_ptr->scissor_valid = false;
    if (state_ptr->is_drawing_camera) {
        renderer_scissor_set(state_ptr->camera_scissor);
        return;
    }
    state_ptr->current_frame_stats.scissor_sets++;
    state_ptr->plugin.scissor_reset(&state_ptr->plugin);
}

#if defined(RENDER_EXTRACT_NO_THREADS)
static u64 resources_revision = 1;
#else
static _Atomic u64 resources_revision = 1;
#endif

u64 renderer_resources_revision_get(void) {
    return RF_LOAD_ACQUIRE(&resources_revision);
}

void renderer_object_updates_add(u32 count) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (state_ptr) {
        state_ptr->current_frame_stats.object_updates += count;
    }
}

void renderer_shadow_draws_add(u32 count) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (state_ptr) {
        state_ptr->current_frame_stats.shadow_draws += count;
    }
}

void renderer_texture_create(const u8* pixels, struct TEXTURE* texture) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    RF_FETCH_ADD(&resources_revision, 1u);
    state_ptr->plugin.texture_create(&state_ptr->plugin, pixels, texture);
}

void renderer_texture_destroy(struct TEXTURE* texture) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr) {
        return;
    }
    if (state_ptr->is_drawing_camera) {
        state_ptr->plugin.texture_retire(&state_ptr->plugin, texture);
        return;
    }
    RF_FETCH_ADD(&resources_revision, 1u);
    state_ptr->plugin.texture_destroy(&state_ptr->plugin, texture);
}

//START Without waiting for the Render Thread
typedef struct TEXTURE_REPLACEMENT {
    TEXTURE* target;
    TEXTURE texture;
    const u8* pixels;
    void (*done)(void* user);
    void* user;
} TEXTURE_REPLACEMENT;

static void texture_retire(TEXTURE* texture) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (texture->internal_data) state_ptr->plugin.texture_retire(&state_ptr->plugin, texture);
}

static void texture_replace(const void* data) {
    TEXTURE_REPLACEMENT* replacement = *(TEXTURE_REPLACEMENT* const*)data;
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    TEXTURE* texture = &replacement->texture;
    state_ptr->plugin.texture_create(&state_ptr->plugin, replacement->pixels, texture);
    render_resources_lock();
    TEXTURE old = *replacement->target;
    texture->id = old.id;
    texture->generation = old.generation == INVALID_ID ? 0 : old.generation + 1;
    *replacement->target = *texture;
    render_resources_unlock();
    RF_FETCH_ADD(&resources_revision, 1u);
    // A picture that is being made can still have its number.
    texture_retire(&old);
    if (replacement->done) replacement->done(replacement->user);
    yfree(replacement);
    engine_request_redraw();
}

void renderer_texture_replace_later(TEXTURE* target, const TEXTURE* texture, const u8* pixels, void (*done)(void* user), void* user) {
    TEXTURE_REPLACEMENT* replacement = yallocate_aligned(sizeof(TEXTURE_REPLACEMENT), 8, MEMORY_TAG_TEXTURE);
    *replacement = (TEXTURE_REPLACEMENT){.target = target, .texture = *texture, .pixels = pixels, .done = done, .user = user};
    replacement->texture.internal_data = 0;
    replacement->texture.generation = INVALID_ID;
    render_command_add(texture_replace, &replacement, sizeof(replacement));
}

static void texture_free(const void* data) {
    TEXTURE* texture = *(TEXTURE* const*)data;
    texture_retire(texture);
    yfree(texture);
}

void renderer_texture_free_unused(TEXTURE* texture) {
    if (!texture->internal_data) return;
    TEXTURE* copy = yallocate_aligned(sizeof(TEXTURE), 8, MEMORY_TAG_TEXTURE);
    *copy = *texture;
    texture->internal_data = 0;
    render_command_add(texture_free, &copy, sizeof(copy));
}

void renderer_retired_run_all(void) {
    renderer_device_wait_idle();
    render_retired_run_all();
}

b8 renderer_idle_update(void) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || !state_ptr->device_initialized || !render_commands_are_waiting()) return false;
    if (render_extract_pipeline_submitted_seq(&state_ptr->extract_pipeline) != render_extract_pipeline_completed_seq(&state_ptr->extract_pipeline)) return false;
    renderer_flush_if_main();
    return true;
}
//END Without waiting for the Render Thread

void renderer_texture_create_writeable(TEXTURE* t) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    // No scene uses what camera textures are drawn with. Counting it would make all of them out of date again.
    if (!state_ptr->is_drawing_camera) RF_FETCH_ADD(&resources_revision, 1u);
    state_ptr->plugin.texture_create_writeable(&state_ptr->plugin, t);
}

void renderer_texture_write_data(TEXTURE* t, u32 offset, u32 size, const u8* pixels) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    state_ptr->plugin.texture_write_data(&state_ptr->plugin, t, offset, size, pixels);
}

void renderer_texture_read_data(TEXTURE* t, u32 offset, u32 size, void** out_memory) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    state_ptr->plugin.texture_read_data(&state_ptr->plugin, t, offset, size, out_memory);
}

b8 renderer_texture_read_pixel_begin(TEXTURE* t, u32 x, u32 y) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr->plugin.texture_read_pixel_begin(&state_ptr->plugin, t, x, y);
}

E_RHI_PIXEL_READ renderer_texture_read_pixel_poll(u8* out_rgba) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr->plugin.texture_read_pixel_poll(&state_ptr->plugin, out_rgba);
}

void renderer_texture_transition(TEXTURE* t, E_RHI_RESOURCE_STATE old_state, E_RHI_RESOURCE_STATE new_state) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (state_ptr && state_ptr->plugin.texture_transition && t) {
        state_ptr->current_frame_stats.texture_transitions++;
        state_ptr->plugin.texture_transition(&state_ptr->plugin, t, old_state, new_state);
    }
}

b8 renderer_xr_layer_create(u32 width, u32 height, u32* out_layer) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr && state_ptr->plugin.xr_layer_create && state_ptr->plugin.xr_layer_create(&state_ptr->plugin, width, height, out_layer);
}

void renderer_xr_layer_destroy(u32 layer) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (state_ptr && state_ptr->plugin.xr_layer_destroy) {
        state_ptr->plugin.xr_layer_destroy(&state_ptr->plugin, layer);
    }
}

b8 renderer_xr_layer_copy(u32 layer, TEXTURE* source) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr && state_ptr->plugin.xr_layer_copy && state_ptr->plugin.xr_layer_copy(&state_ptr->plugin, layer, source);
}

b8 renderer_xr_layer_show(u32 layer, const RENDERER_XR_LAYER* placement) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr && state_ptr->plugin.xr_layer_show && state_ptr->plugin.xr_layer_show(&state_ptr->plugin, layer, placement);
}

void renderer_texture_resize(TEXTURE* t, u32 new_width, u32 new_height) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    RF_FETCH_ADD(&resources_revision, 1u);
    state_ptr->plugin.texture_resize(&state_ptr->plugin, t, new_width, new_height);
}

u64 renderer_buffer_grown_size(u64 size, u64 needed, u64 max_size) {
    // WebGPU can only copy a multiple of 4 bytes.
    u64 min_size = (size + needed + 3) & ~3ull;
    max_size &= ~3ull;
    if (min_size > max_size) return 0;
    return YMIN(YMAX(size * 2, min_size), max_size);
}

// Makes the buffer larger if it has no space. What is in it stays at the same place.
static b8 geometry_allocate(RENDERER_SYSTEM_STATE* state_ptr, RENDER_BUFFER* buffer, u64 size, u64* out_offset) {
    if (freelist_largest_free_block(&buffer->buffer_freelist) < size) {
        u64 max_size = state_ptr->capabilities.max_storage_buffer_size;
        u64 new_size = renderer_buffer_grown_size(buffer->total_size, size, max_size);
        if (!new_size) {
            PRINT_ERROR("No space for a geometry of %llu bytes: this GPU allows buffers of %llu bytes, and %llu are in use.", size, max_size, buffer->total_size - freelist_free_space(&buffer->buffer_freelist));
            return false;
        }
        PRINT_DEBUG("%s buffer grows from %llu to %llu KiB.", buffer->type == RENDERBUFFER_TYPE_VERTEX ? "Vertex" : "Index", buffer->total_size / 1024, new_size / 1024);
        renderer_flush_if_main();
        if (!renderer_renderbuffer_resize(buffer, new_size)) return false;
    }
    return renderer_renderbuffer_allocate(buffer, size, out_offset);
}

typedef struct BUFFER_WRITE {
    RENDER_BUFFER* buffer;
    u64 offset, size;
    const void* data;
} BUFFER_WRITE;

static void buffer_write(const void* data) {
    const BUFFER_WRITE* write = data;
    if (!renderer_renderbuffer_load_range(write->buffer, write->offset, write->size, write->data)) PRINT_ERROR("Failed to upload %llu bytes of a geometry.", write->size);
}

void renderer_renderbuffer_load_range_later(RENDER_BUFFER* buffer, u64 offset, u64 size, const void* data) {
    render_command_add(buffer_write, &(BUFFER_WRITE){buffer, offset, size, data}, sizeof(BUFFER_WRITE));
}

static b8 geometry_create(GEOMETRY* geometry, u32 vertex_size, u32 vertex_count, const void* vertices, u32 index_size, u32 index_count, const void* indices, b8 is_later) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || !state_ptr->device_initialized) {
        PRINT_ERROR("renderer_geometry_create called before renderer device initialization.");
        return false;
    }
    if (!vertex_count || !vertices) {
        PRINT_ERROR("renderer_geometry_create requires vertex data, and none was supplied. vertex_count=%d, vertices=%p", vertex_count, vertices);
        return false;
    }

    RF_FETCH_ADD(&resources_revision, 1u);

    // Check if this is a re-upload. If it is, free the old range afterward.
    b8 is_reupload = geometry->internal_id != INVALID_ID;
    RENDERER_GEOMETRY_DATA old_range = {0};

    RENDERER_GEOMETRY_DATA* internal_data = 0;
    if (is_reupload) {
        internal_data = &state_ptr->geometries[geometry->internal_id];
        old_range = *internal_data;
    } else {
        for (u32 i = 0; i < RENDERER_MAX_GEOMETRY_COUNT; ++i) {
            if (state_ptr->geometries[i].id == INVALID_ID) {
                geometry->internal_id = i;
                state_ptr->geometries[i].id = i;
                internal_data = &state_ptr->geometries[i];
                break;
            }
        }
    }
    if (!internal_data) {
        PRINT_ERROR("renderer_geometry_create failed to find a free index for a new geometry upload. Adjust config to allow for more.");
        return false;
    }

    // Vertex data (padded to sizeof(Vertex3D) so every allocation offset works with single-bind MDI vertexOffset).
    internal_data->vertex_count = vertex_count;
    internal_data->vertex_element_size = vertex_size;
    u64 total_size = (u64)vertex_count * vertex_size;
    u64 aligned_vertex_alloc = ((total_size + sizeof(Vertex3D) - 1) / sizeof(Vertex3D)) * sizeof(Vertex3D);

    if (!geometry_allocate(state_ptr, &state_ptr->object_vertex_buffer, aligned_vertex_alloc, &internal_data->vertex_buffer_offset)) {
        PRINT_ERROR("renderer_geometry_create failed to allocate from the vertex buffer!");
        return false;
    }

    if (is_later) {
        renderer_renderbuffer_load_range_later(&state_ptr->object_vertex_buffer, internal_data->vertex_buffer_offset, total_size, vertices);
    } else if (!renderer_renderbuffer_load_range(&state_ptr->object_vertex_buffer, internal_data->vertex_buffer_offset, total_size, vertices)) {
        PRINT_ERROR("renderer_geometry_create failed to upload to the vertex buffer!");
        return false;
    }

    // Index data, if applicable.
    if (index_count && indices) {
        internal_data->index_count = index_count;
        internal_data->index_element_size = index_size;
        total_size = (u64)index_count * index_size;
        if (!geometry_allocate(state_ptr, &state_ptr->object_index_buffer, total_size, &internal_data->index_buffer_offset)) {
            PRINT_ERROR("renderer_geometry_create failed to allocate from the index buffer!");
            return false;
        }

        if (is_later) {
            renderer_renderbuffer_load_range_later(&state_ptr->object_index_buffer, internal_data->index_buffer_offset, total_size, indices);
        } else if (!renderer_renderbuffer_load_range(&state_ptr->object_index_buffer, internal_data->index_buffer_offset, total_size, indices)) {
            PRINT_ERROR("renderer_geometry_create failed to upload to the index buffer!");
            return false;
        }
    }

    if (internal_data->generation == INVALID_ID) {
        internal_data->generation = 0;
    } else {
        internal_data->generation++;
    }

    if (is_reupload) {
        u64 old_vertex_bytes = (u64)old_range.vertex_element_size * old_range.vertex_count;
        u64 old_aligned_vertex_alloc = ((old_vertex_bytes + sizeof(Vertex3D) - 1) / sizeof(Vertex3D)) * sizeof(Vertex3D);
        if (!renderer_renderbuffer_free(&state_ptr->object_vertex_buffer, old_aligned_vertex_alloc, old_range.vertex_buffer_offset)) {
            PRINT_ERROR("renderer_geometry_create free operation failed during reupload of vertex data.");
            return false;
        }
        if (old_range.index_element_size > 0) {
            if (!renderer_renderbuffer_free(&state_ptr->object_index_buffer, (u64)old_range.index_element_size * old_range.index_count, old_range.index_buffer_offset)) {
                PRINT_ERROR("renderer_geometry_create free operation failed during reupload of index data.");
                return false;
            }
        }
    }

    return true;
}

b8 renderer_geometry_create(GEOMETRY* geometry, u32 vertex_size, u32 vertex_count, const void* vertices, u32 index_size, u32 index_count, const void* indices) {
    renderer_flush_if_main();
    return geometry_create(geometry, vertex_size, vertex_count, vertices, index_size, index_count, indices, false);
}

b8 renderer_geometry_create_later(GEOMETRY* geometry, u32 vertex_size, u32 vertex_count, const void* vertices, u32 index_size, u32 index_count, const void* indices) {
    return geometry_create(geometry, vertex_size, vertex_count, vertices, index_size, index_count, indices, true);
}

void renderer_geometry_destroy(GEOMETRY* geometry) {
    renderer_device_wait_idle();
    renderer_geometry_free_unused(geometry);
}

void renderer_geometry_free_unused(GEOMETRY* geometry) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || !state_ptr->device_initialized) {
        return;
    }
    if (geometry && geometry->internal_id != INVALID_ID) {
        RF_FETCH_ADD(&resources_revision, 1u);
        RENDERER_GEOMETRY_DATA* internal_data = &state_ptr->geometries[geometry->internal_id];

        u64 vertex_bytes = (u64)internal_data->vertex_element_size * internal_data->vertex_count;
        u64 aligned_vertex_alloc = ((vertex_bytes + sizeof(Vertex3D) - 1) / sizeof(Vertex3D)) * sizeof(Vertex3D);
        if (!renderer_renderbuffer_free(&state_ptr->object_vertex_buffer, aligned_vertex_alloc, internal_data->vertex_buffer_offset)) {
            PRINT_ERROR("renderer_geometry_destroy failed to free vertex buffer range.");
        }

        if (internal_data->index_element_size > 0) {
            if (!renderer_renderbuffer_free(&state_ptr->object_index_buffer, (u64)internal_data->index_element_size * internal_data->index_count, internal_data->index_buffer_offset)) {
                PRINT_ERROR("renderer_geometry_destroy failed to free index buffer range.");
            }
        }

        yzero_memory(internal_data, sizeof(RENDERER_GEOMETRY_DATA));
        internal_data->id = INVALID_ID;
        internal_data->generation = INVALID_ID;
    }
}

void renderer_geometry_draw(GEOMETRY_RENDER_DATA* data) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || !state_ptr->device_initialized || !data || !data->geometry || data->geometry->internal_id == INVALID_ID) {
        return;
    }

    RENDERER_GEOMETRY_DATA* buffer_data = &state_ptr->geometries[data->geometry->internal_id];
    b8 includes_index_data = buffer_data->index_count > 0;
    if (!renderer_renderbuffer_draw(&state_ptr->object_vertex_buffer, buffer_data->vertex_buffer_offset, buffer_data->vertex_count, includes_index_data)) {
        PRINT_ERROR("renderer_geometry_draw failed to draw vertex buffer.");
        return;
    }

    if (includes_index_data) {
        if (!renderer_renderbuffer_draw(&state_ptr->object_index_buffer, buffer_data->index_buffer_offset, buffer_data->index_count, !includes_index_data)) {
            PRINT_ERROR("renderer_geometry_draw failed to draw index buffer.");
            return;
        }
    }
}

u32 renderer_geometry_index_count_get(GEOMETRY* geometry) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || !state_ptr->device_initialized || !geometry || geometry->internal_id == INVALID_ID) {
        return 0;
    }
    return state_ptr->geometries[geometry->internal_id].index_count;
}

b8 renderer_geometry_draw_indirect(GEOMETRY_RENDER_DATA* data, RENDER_BUFFER* indirect_buffer, u64 indirect_offset) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || !state_ptr->device_initialized || !data || !data->geometry || data->geometry->internal_id == INVALID_ID || !indirect_buffer) {
        return false;
    }

    RENDERER_GEOMETRY_DATA* buffer_data = &state_ptr->geometries[data->geometry->internal_id];
    if (buffer_data->index_count == 0) {
        renderer_geometry_draw(data);
        return true;
    }

    if (!renderer_renderbuffer_draw(&state_ptr->object_vertex_buffer, buffer_data->vertex_buffer_offset, buffer_data->vertex_count, true)) {
        PRINT_ERROR("renderer_geometry_draw_indirect failed to bind vertex buffer.");
        return false;
    }
    if (!renderer_renderbuffer_draw(&state_ptr->object_index_buffer, buffer_data->index_buffer_offset, buffer_data->index_count, true)) {
        PRINT_ERROR("renderer_geometry_draw_indirect failed to bind index buffer.");
        return false;
    }
    return renderer_draw_indexed_indirect(indirect_buffer, indirect_offset, 1, sizeof(RHI_DRAW_INDEXED_INDIRECT_COMMAND));
}

b8 renderer_geometry_mdi_info_get(GEOMETRY* geometry, u32* out_index_count, u32* out_first_index, i32* out_vertex_offset) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || !state_ptr->device_initialized || !geometry || geometry->internal_id == INVALID_ID ||
        !out_index_count || !out_first_index || !out_vertex_offset) {
        return false;
    }
    RENDERER_GEOMETRY_DATA* buffer_data = &state_ptr->geometries[geometry->internal_id];
    if (buffer_data->index_count == 0 ||
        buffer_data->vertex_element_size != sizeof(Vertex3D) ||
        buffer_data->index_element_size != sizeof(u32) ||
        (buffer_data->vertex_buffer_offset % sizeof(Vertex3D)) != 0 ||
        (buffer_data->index_buffer_offset % sizeof(u32)) != 0) {
        return false;
    }
    *out_index_count = buffer_data->index_count;
    *out_first_index = (u32)(buffer_data->index_buffer_offset / sizeof(u32));
    *out_vertex_offset = (i32)(buffer_data->vertex_buffer_offset / sizeof(Vertex3D));
    return true;
}

RENDER_BUFFER* renderer_geometry_vertex_buffer_get(void) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr && state_ptr->device_initialized ? &state_ptr->object_vertex_buffer : 0;
}

b8 renderer_geometry_bind_shared_buffers(void) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || !state_ptr->device_initialized) {
        return false;
    }
    return renderer_renderbuffer_draw(&state_ptr->object_vertex_buffer, 0, 0, true) &&
           renderer_renderbuffer_draw(&state_ptr->object_index_buffer, 0, 0, true);
}

b8 renderer_mdi_objects_update(RENDERPASS* pass, const RHI_MDI_OBJECT* objects, u32 object_count, u64 revision) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || !state_ptr->device_initialized || !pass || !objects || object_count == 0) {
        return false;
    }
    if (!state_ptr->plugin.mdi_objects_update) {
        return false;
    }
    return state_ptr->plugin.mdi_objects_update(&state_ptr->plugin, pass, objects, object_count, revision);
}

b8 renderer_light_grid_set(const struct RENDER_LIGHT_GRID* grid) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || !state_ptr->device_initialized || !state_ptr->plugin.light_grid_set) {
        return false;
    }
    return state_ptr->plugin.light_grid_set(&state_ptr->plugin, grid);
}

b8 renderer_material_buffer_update(const struct RENDER_MATERIAL_BUFFER* materials) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || !state_ptr->device_initialized || !state_ptr->plugin.material_buffer_update) {
        return false;
    }
    return state_ptr->plugin.material_buffer_update(&state_ptr->plugin, materials);
}

u32 renderer_texture_number_get(const TEXTURE_MAP* map) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || !state_ptr->device_initialized || !state_ptr->plugin.texture_number_get) {
        return 0;
    }
    return state_ptr->plugin.texture_number_get(&state_ptr->plugin, map);
}

b8 renderer_mdi_world_draw(
    RENDERPASS* pass,
    const RHI_MDI_WORLD_GLOBALS* globals,
    RENDER_BUFFER* indirect_buffer,
    RENDER_BUFFER* count_buffer,
    const RHI_MDI_DRAW_RANGE* ranges,
    u32 range_count) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || !state_ptr->device_initialized || !pass || !globals || !indirect_buffer || range_count == 0) {
        return false;
    }
    if (!state_ptr->plugin.mdi_world_draw) {
        return false;
    }
    const RHI_CAPABILITIES* caps = renderer_device_capabilities_get();
    if (!caps || !caps->supports_bindless || !caps->supports_multi_draw_indirect) {
        return false;
    }
    if (!renderer_geometry_bind_shared_buffers()) {
        return false;
    }
    b8 ok = state_ptr->plugin.mdi_world_draw(&state_ptr->plugin, pass, globals, indirect_buffer, count_buffer, ranges, range_count);
    if (ok) {
        state_ptr->current_frame_stats.draw_calls += range_count;
        state_ptr->current_frame_stats.indexed_draw_calls += range_count;
    }
    return ok;
}

b8 renderer_mdi_shadow_draw(
    RENDERPASS* pass,
    RENDER_BUFFER* indirect_buffer,
    RENDER_BUFFER* count_buffer,
    const RHI_MDI_SHADOW_CASCADE_BATCH* cascades,
    u32 cascade_count) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || !state_ptr->device_initialized || !pass || !indirect_buffer || !cascades || cascade_count == 0) {
        return false;
    }
    if (!state_ptr->plugin.mdi_shadow_draw) {
        return false;
    }
    const RHI_CAPABILITIES* caps = renderer_device_capabilities_get();
    if (!caps || !caps->supports_multi_draw_indirect) {
        return false;
    }
    if (!renderer_geometry_bind_shared_buffers()) {
        return false;
    }
    b8 ok = state_ptr->plugin.mdi_shadow_draw(&state_ptr->plugin, pass, indirect_buffer, count_buffer, cascades, cascade_count);
    if (ok) {
        for (u32 c = 0; c < cascade_count; ++c) {
            if (cascades[c].draw_count > 0) {
                state_ptr->current_frame_stats.draw_calls += 1;
                state_ptr->current_frame_stats.indexed_draw_calls += 1;
            }
        }
    }
    return ok;
}

b8 renderer_instanced_cubes_draw(
    RENDERPASS* pass,
    const void* draw_ubo_data,
    u64 draw_ubo_size,
    RENDER_BUFFER* instances_ssbo,
    RENDER_BUFFER* visible_indices_ssbo,
    RENDER_BUFFER* indirect_buffer,
    u64 indirect_offset) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || !state_ptr->device_initialized || !pass || !draw_ubo_data || draw_ubo_size == 0 ||
        !instances_ssbo || !visible_indices_ssbo || !indirect_buffer) {
        return false;
    }
    if (!state_ptr->plugin.instanced_cubes_draw) {
        return false;
    }
    b8 ok = state_ptr->plugin.instanced_cubes_draw(
        &state_ptr->plugin, pass, draw_ubo_data, draw_ubo_size, instances_ssbo, visible_indices_ssbo, indirect_buffer, indirect_offset);
    if (ok) {
        state_ptr->current_frame_stats.draw_calls += 1;
        state_ptr->current_frame_stats.indexed_draw_calls += 1;
    }
    return ok;
}

void renderer_renderpass_keep_open(void) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    state_ptr->keep_pass_open = true;
}

void renderer_renderpass_close(void) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    state_ptr->keep_pass_open = false;
    if (state_ptr->open_pass) {
        state_ptr->plugin.renderpass_end(&state_ptr->plugin, state_ptr->open_pass);
        state_ptr->open_pass = 0;
    }
}

static b8 renderer_targets_match(const RENDER_TARGET* a, const RENDER_TARGET* b) {
    if (a->attachment_count != b->attachment_count) {
        return false;
    }
    for (u32 i = 0; i < a->attachment_count; ++i) {
        if (a->attachments[i].type != b->attachments[i].type || a->attachments[i].texture != b->attachments[i].texture ||
            a->attachments[i].layer != b->attachments[i].layer) {
            return false;
        }
    }
    return true;
}

b8 renderer_renderpass_begin(RENDERPASS* pass, RENDER_TARGET* target) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (state_ptr->open_pass) {
        if (renderer_targets_match(state_ptr->current_target, target)) {
            state_ptr->plugin.renderpass_continue(&state_ptr->plugin, state_ptr->open_pass, pass, target);
            state_ptr->open_pass = 0;
            state_ptr->current_target = target;
            state_ptr->in_renderpass = true;
            renderer_pass_state_reset(state_ptr);
            return true;
        }
        renderer_renderpass_close();
    }
    state_ptr->current_frame_stats.render_passes++;
    renderer_pass_state_reset(state_ptr);
    b8 result = state_ptr->plugin.renderpass_begin(&state_ptr->plugin, pass, target);
    if (result) {
        state_ptr->in_renderpass = true;
        state_ptr->current_target = target;
    }
    return result;
}

b8 renderer_renderpass_end(RENDERPASS* pass) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    b8 result = true;
    if (state_ptr->keep_pass_open) {
        state_ptr->keep_pass_open = false;
        state_ptr->open_pass = pass;
    } else {
        result = state_ptr->plugin.renderpass_end(&state_ptr->plugin, pass);
    }
    state_ptr->in_renderpass = false;
    renderer_pass_state_reset(state_ptr);
    return result;
}

b8 renderer_shader_create(SHADER* s, const SHADER_CONFIG* config, RENDERPASS* pass, u8 stage_count, const char** stage_filenames, E_SHADER_STAGE* stages) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr->plugin.shader_create(&state_ptr->plugin, s, config, pass, stage_count, stage_filenames, stages);
}

void renderer_shader_destroy(SHADER* s) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    state_ptr->plugin.shader_destroy(&state_ptr->plugin, s);
}

b8 renderer_shader_init(SHADER* s) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr->plugin.shader_init(&state_ptr->plugin, s);
}

b8 renderer_shader_use(SHADER* s) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (state_ptr->in_renderpass && state_ptr->bound_shader == s) {
        return true;
    }
    state_ptr->current_frame_stats.shader_binds++;
    b8 result = state_ptr->plugin.shader_use(&state_ptr->plugin, s);
    if (result && state_ptr->in_renderpass) {
        state_ptr->bound_shader = s;
    }
    return result;
}

b8 renderer_shader_variant_use(SHADER* s, u32 variant) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr->plugin.shader_variant_use(&state_ptr->plugin, s, variant);
}

E_RHI_SHADER_STATUS renderer_shader_variant_prepare(SHADER* s, u32 variant) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr->plugin.shader_variant_prepare(&state_ptr->plugin, s, variant);
}

b8 renderer_mdi_shader_prepare(RENDERPASS* pass, const char* shader, u32 variant, b8 is_shadow) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return !state_ptr->plugin.mdi_shader_prepare || state_ptr->plugin.mdi_shader_prepare(&state_ptr->plugin, pass, shader, variant, is_shadow);
}

void renderer_mdi_shader_release(const char* shader) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (state_ptr->plugin.mdi_shader_release) state_ptr->plugin.mdi_shader_release(&state_ptr->plugin, shader);
}

b8 renderer_shader_bind_globals(SHADER* s) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr->plugin.shader_bind_globals(&state_ptr->plugin, s);
}

b8 renderer_shader_bind_instance(SHADER* s, u32 instance_id) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr->plugin.shader_bind_instance(&state_ptr->plugin, s, instance_id);
}

b8 renderer_shader_apply_globals(SHADER* s) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    state_ptr->current_frame_stats.shader_global_applies++;
    return state_ptr->plugin.shader_apply_globals(&state_ptr->plugin, s);
}

b8 renderer_shader_apply_instance(SHADER* s, b8 needs_update) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    state_ptr->current_frame_stats.shader_instance_applies++;
    return state_ptr->plugin.shader_apply_instance(&state_ptr->plugin, s, needs_update);
}

// The Render Thread doesn't have to stop: it uses other instances, and makes some only for shaders of its own.
b8 renderer_shader_instance_resources_acquire(SHADER* s, TEXTURE_MAP** maps, u32* out_instance_id) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr->plugin.shader_instance_resources_acquire(&state_ptr->plugin, s, maps, out_instance_id);
}

b8 renderer_shader_instance_resources_release(SHADER* s, u32 instance_id) {
    renderer_device_wait_idle();
    return renderer_shader_instance_resources_free_unused(s, instance_id);
}

b8 renderer_shader_instance_resources_free_unused(SHADER* s, u32 instance_id) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr->plugin.shader_instance_resources_release(&state_ptr->plugin, s, instance_id);
}

b8 renderer_shader_uniform_set(SHADER* s, SHADER_UNIFORM* uniform, const void* value) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    state_ptr->current_frame_stats.uniform_sets++;
    return state_ptr->plugin.shader_uniform_set(&state_ptr->plugin, s, uniform, value);
}

b8 renderer_shader_after_renderpass(SHADER* s) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr->plugin.shader_after_renderpass(&state_ptr->plugin, s);
}

RHI_SAMPLER renderer_sampler_create(const RHI_SAMPLER_DESC* desc) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    RHI_SAMPLER invalid = {RHI_HANDLE_INVALID_ID};
    if (!state_ptr || !desc || !state_ptr->plugin.sampler_create) {
        return invalid;
    }
    return state_ptr->plugin.sampler_create(&state_ptr->plugin, desc);
}

void renderer_sampler_destroy(RHI_SAMPLER sampler) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || !RHI_HANDLE_IS_VALID(sampler) || !state_ptr->plugin.sampler_destroy) {
        return;
    }
    state_ptr->plugin.sampler_destroy(&state_ptr->plugin, sampler);
}

static b8 sampler_find(RENDERER_SYSTEM_STATE* state_ptr, struct TEXTURE_MAP* map) {

    RHI_SAMPLER_DESC desc = {0};
    desc.min_filter = map->filter_minify;
    desc.mag_filter = map->filter_magnify;
    desc.repeat_u = map->repeat_u;
    desc.repeat_v = map->repeat_v;
    desc.repeat_w = map->repeat_w;

    const RHI_CAPABILITIES* caps = renderer_device_capabilities_get();
    if (map->filter_minify == TEXTURE_FILTER_MODE_LINEAR &&
        map->filter_magnify == TEXTURE_FILTER_MODE_LINEAR &&
        caps && caps->supports_anisotropy) {
        desc.max_anisotropy = YMIN(caps->max_sampler_anisotropy, 16.0f);
    } else {
        desc.max_anisotropy = 1.0f;
    }

    //START Lookup cached sampler.
    for (u32 i = 0; i < state_ptr->sampler_cache_count; ++i) {
        RENDERER_SAMPLER_CACHE_ENTRY* entry = &state_ptr->sampler_cache[i];
        if (entry->desc.min_filter == desc.min_filter &&
            entry->desc.mag_filter == desc.mag_filter &&
            entry->desc.repeat_u == desc.repeat_u &&
            entry->desc.repeat_v == desc.repeat_v &&
            entry->desc.repeat_w == desc.repeat_w &&
            entry->desc.max_anisotropy == desc.max_anisotropy) {
            map->internal_data = (void*)(uintptr_t)entry->handle.id;
            return true;
        }
    }
    //END Lookup cached sampler.

    if (state_ptr->sampler_cache_count >= RENDERER_MAX_CACHED_SAMPLERS) {
        PRINT_ERROR("Renderer sampler cache exhausted (%u entries).", RENDERER_MAX_CACHED_SAMPLERS);
        return false;
    }

    RHI_SAMPLER handle = renderer_sampler_create(&desc);
    if (!RHI_HANDLE_IS_VALID(handle)) {
        PRINT_ERROR("Failed to create GPU sampler for texture map.");
        return false;
    }

    RENDERER_SAMPLER_CACHE_ENTRY* entry = &state_ptr->sampler_cache[state_ptr->sampler_cache_count++];
    entry->desc = desc;
    entry->handle = handle;
    map->internal_data = (void*)(uintptr_t)handle.id;
    return true;
}

b8 renderer_texture_map_resources_acquire(struct TEXTURE_MAP* map) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || !map) {
        return false;
    }
    // Only the thread that draws can say whether that is for a camera texture.
    if (!render_extract_active_get() || !state_ptr->is_drawing_camera) RF_FETCH_ADD(&resources_revision, 1u);
    render_resources_lock();
    const b8 result = sampler_find(state_ptr, map);
    render_resources_unlock();
    return result;
}

void renderer_texture_map_resources_release(struct TEXTURE_MAP* map) {
    if (map) {
        renderer_flush_if_main();
        // Shared samplers are owned by the renderer sampler cache and destroyed on shutdown.
        map->internal_data = 0;
        RF_FETCH_ADD(&resources_revision, 1u);
    }
}

void renderer_render_target_create(u8 attachment_count, RENDER_TARGET_ATTACHMENT* attachments, RENDERPASS* pass, u32 width, u32 height, RENDER_TARGET* out_target) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    state_ptr->plugin.render_target_create(&state_ptr->plugin, attachment_count, attachments, pass, width, height, out_target);
}

void renderer_render_target_destroy(RENDER_TARGET* target, b8 free_internal_memory) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (state_ptr->is_drawing_camera && !free_internal_memory) {
        state_ptr->plugin.render_target_retire(&state_ptr->plugin, target);
        return;
    }
    state_ptr->plugin.render_target_destroy(&state_ptr->plugin, target, free_internal_memory);

    if (free_internal_memory) {
        yzero_memory(target, sizeof(RENDER_TARGET));
    }
}

TEXTURE* renderer_window_attachment_get(u8 index) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (index >= CAMERA_OUTPUT_FIRST) return state_ptr->camera_picture;
    return state_ptr->plugin.window_attachment_get(&state_ptr->plugin, index);
}

TEXTURE* renderer_depth_attachment_get(u8 index) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (index >= CAMERA_OUTPUT_FIRST) return &state_ptr->camera_outputs[index - CAMERA_OUTPUT_FIRST].depth;
    return state_ptr->plugin.depth_attachment_get(&state_ptr->plugin, index);
}

u32 renderer_frame_slot_get(u64 output_index) {
    return output_index >= CAMERA_OUTPUT_FIRST ? renderer_window_attachment_index_get() : (u32)output_index;
}

RENDER_TARGET* renderer_pass_target_get(RENDERPASS* pass, u64 output_index) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    RENDER_TARGET* found = 0;
    if (output_index < CAMERA_OUTPUT_FIRST) {
        found = output_index < pass->render_target_count ? &pass->targets[output_index] : 0;
    } else {
        CAMERA_OUTPUT* output = &state_ptr->camera_outputs[output_index - CAMERA_OUTPUT_FIRST];
        for (u32 i = 0; i < output->target_count && !found; ++i) {
            if (output->targets[i].pass == pass) found = &output->targets[i].target;
        }
        if (!found && output->target_count < CAMERA_OUTPUT_MAX_PASSES && pass->targets[0].attachment_count <= 2) {
            // The same as for the window, with other textures.
            CAMERA_OUTPUT_TARGET* made = &output->targets[output->target_count++];
            *made = (CAMERA_OUTPUT_TARGET){.pass = pass};
            made->target.attachment_count = pass->targets[0].attachment_count;
            made->target.attachments = made->attachments;
            for (u32 i = 0; i < made->target.attachment_count; ++i) {
                made->attachments[i] = pass->targets[0].attachments[i];
                made->attachments[i].texture = made->attachments[i].type == RENDER_TARGET_ATTACHMENT_TYPE_DEPTH ? &output->depth : renderer_hdr_attachment_get((u8)output_index);
            }
            renderer_render_target_create(made->target.attachment_count, made->attachments, pass, output->width, output->height, &made->target);
            found = &made->target;
        }
    }
    if (found && found->attachment_count > 0 && found->attachments[0].texture) {
        // The outputs have different sizes.
        const TEXTURE* texture = found->attachments[0].texture;
        pass->render_area = (Vector4){{{0.0f, 0.0f, (f32)texture->width, (f32)texture->height}}};
    }
    return found;
}

void renderer_depth_texture_copy(TEXTURE* copy, const TEXTURE* depth, u32 id) {
    *copy = *depth;
    copy->id = id;
    copy->generation = depth->generation & 0x7F;  // WebGPU keeps 8 bits, and the highest values mean invalid
}

TEXTURE* renderer_hdr_attachment_get(u8 index) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || index >= RENDERER_MAX_HDR_TARGETS) {
        return 0;
    }
    TEXTURE* win_tex = renderer_window_attachment_get(index);
    u32 target_w = (win_tex && win_tex->width > 0) ? win_tex->width : state_ptr->framebuffer_width;
    u32 target_h = (win_tex && win_tex->height > 0) ? win_tex->height : state_ptr->framebuffer_height;

    TEXTURE* tex = &state_ptr->hdr_color_textures[index];
    if (!state_ptr->hdr_color_created[index] || tex->width != target_w || tex->height != target_h) {
        u32 next_gen = 1;
        if (state_ptr->hdr_color_created[index]) {
            next_gen = tex->generation + 1;
            renderer_texture_destroy(tex);
        }
        yzero_memory(tex, sizeof(TEXTURE));
        tex->id = 0x7E000000u + index;
        renderer_eye_layers_set(tex);
        tex->width = target_w;
        tex->height = target_h;
        tex->channel_count = 4;
        tex->flags = TEXTURE_FLAG_HDR | TEXTURE_FLAG_IS_WRITEABLE;
        tex->generation = next_gen;
        string_ncopy(tex->name, "__hdr_color_target__", TEXTURE_NAME_MAX_LENGTH);
        renderer_texture_create_writeable(tex);
        state_ptr->hdr_color_created[index] = true;
    }
    return tex;
}

u8 renderer_window_attachment_index_get(void) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr->plugin.window_attachment_index_get(&state_ptr->plugin);
}

u8 renderer_window_attachment_count_get(void) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr->plugin.window_attachment_count_get(&state_ptr->plugin);
}

b8 renderer_renderpass_create(const RENDERPASS_CONFIG* config, RENDERPASS* out_renderpass) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!config) {
        PRINT_ERROR("Renderpass config is required.");
        return false;
    }

    if (config->render_target_count == 0) {
        PRINT_ERROR("Cannot have a renderpass target count of 0, ya dingus.");
        return false;
    }

    b8 per_eye = config->per_eye;
    for (u32 a = 0; a < config->target.attachment_count; ++a) {
        per_eye |= config->target.attachments[a].source == RENDER_TARGET_ATTACHMENT_SOURCE_DEFAULT;
    }
    out_renderpass->eye_count = per_eye ? renderer_eye_layer_count(state_ptr) : 1;

    out_renderpass->render_target_count = config->render_target_count;
    out_renderpass->targets = yallocate_aligned(sizeof(RENDER_TARGET) * out_renderpass->render_target_count, 8, MEMORY_TAG_ARRAY);
    out_renderpass->clear_flags = config->clear_flags;
    out_renderpass->clear_color = config->clear_color;
    out_renderpass->render_area = config->render_area;
    out_renderpass->name = string_duplicate(config->name);

    // Copy over config for each target.
    for (u32 t = 0; t < out_renderpass->render_target_count; ++t) {
        RENDER_TARGET* target = &out_renderpass->targets[t];
        target->attachment_count = config->target.attachment_count;
        target->attachments = yallocate_aligned(sizeof(RENDER_TARGET_ATTACHMENT) * target->attachment_count, 8, MEMORY_TAG_ARRAY);

        // Each attachment for the target.
        for (u32 a = 0; a < target->attachment_count; ++a) {
            RENDER_TARGET_ATTACHMENT* attachment = &target->attachments[a];
            RENDER_TARGET_ATTACHMENT_CONFIG* attachment_config = &config->target.attachments[a];

            attachment->source = attachment_config->source;
            attachment->type = attachment_config->type;
            attachment->load_operation = attachment_config->load_operation;
            attachment->store_operation = attachment_config->store_operation;
            attachment->present_after = attachment_config->present_after;
            attachment->is_hdr = attachment_config->is_hdr;
            attachment->layer = out_renderpass->eye_count > 1 ? RENDER_TARGET_LAYER_PER_EYE : 0;
            attachment->texture = 0;
        }
    }

    return state_ptr->plugin.renderpass_create(&state_ptr->plugin, config, out_renderpass);
}

void renderer_renderpass_destroy(RENDERPASS* pass) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    // Destroy its rendertargets.
    for (u32 i = 0; i < pass->render_target_count; ++i) {
        renderer_render_target_destroy(&pass->targets[i], true);
    }
    if (pass->targets) {
        yfree(pass->targets);
        pass->targets = 0;
    }
    pass->render_target_count = 0;

    if (pass->name) {
        yfree(pass->name);
        pass->name = 0;
    }

    state_ptr->plugin.renderpass_destroy(&state_ptr->plugin, pass);
}

b8 renderer_is_multithreaded(void) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr->plugin.is_multithreaded(&state_ptr->plugin);
}

b8 renderer_flag_enabled_get(RENDERER_CONFIG_FLAGS flag) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr->plugin.flag_enabled_get(&state_ptr->plugin, flag);
}

void renderer_flag_enabled_set(RENDERER_CONFIG_FLAGS flag, b8 enabled) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (state_ptr->plugin.flag_enabled_get(&state_ptr->plugin, flag) != enabled) {
        state_ptr->render_flag_changed = true;
    }
    state_ptr->plugin.flag_enabled_set(&state_ptr->plugin, flag, enabled);
}


b8 renderer_renderbuffer_create(E_RENDERBUFFER_TYPE type, u64 total_size, b8 use_freelist, RENDER_BUFFER* out_buffer) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!out_buffer) {
        PRINT_ERROR("renderer_renderbuffer_create requires a valid pointer to hold the created buffer.");
        return false;
    }

    yzero_memory(out_buffer, sizeof(RENDER_BUFFER));

    out_buffer->type = type;
    out_buffer->total_size = total_size;

    // Create the freelist, if needed.
    if (use_freelist) {
        freelist_create(total_size, &out_buffer->freelist_memory_requirement, 0, 0);
        out_buffer->freelist_block = yallocate_aligned(out_buffer->freelist_memory_requirement, 8, MEMORY_TAG_RENDERER);
        freelist_create(total_size, &out_buffer->freelist_memory_requirement, out_buffer->freelist_block, &out_buffer->buffer_freelist);
    }

    // Create the internal buffer from the backend.
    if (!state_ptr->plugin.renderbuffer_internal_create(&state_ptr->plugin, out_buffer)) {
        PRINT_ERROR("Unable to create backing buffer for RENDER_BUFFER. Application cannot continue.");
        return false;
    }

    return true;
}

void renderer_renderbuffer_destroy(RENDER_BUFFER* buffer) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (buffer) {
        if (buffer->freelist_memory_requirement > 0) {
            freelist_destroy(&buffer->buffer_freelist);
            yfree(buffer->freelist_block);
            buffer->freelist_memory_requirement = 0;
        }

        // Free up the backend resources.
        state_ptr->plugin.renderbuffer_internal_destroy(&state_ptr->plugin, buffer);
        buffer->internal_data = 0;
    }
}

b8 renderer_renderbuffer_bind(RENDER_BUFFER* buffer, u64 offset) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!buffer) {
        PRINT_ERROR("renderer_renderbuffer_bind requires a valid pointer to a buffer.");
        return false;
    }

    return state_ptr->plugin.renderbuffer_bind(&state_ptr->plugin, buffer, offset);
}

b8 renderer_renderbuffer_unbind(RENDER_BUFFER* buffer) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr->plugin.renderbuffer_unbind(&state_ptr->plugin, buffer);
}

void* renderer_renderbuffer_map_memory(RENDER_BUFFER* buffer, u64 offset, u64 size) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr->plugin.renderbuffer_map_memory(&state_ptr->plugin, buffer, offset, size);
}

void renderer_renderbuffer_unmap_memory(RENDER_BUFFER* buffer, u64 offset, u64 size) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    state_ptr->plugin.renderbuffer_unmap_memory(&state_ptr->plugin, buffer, offset, size);
}

b8 renderer_renderbuffer_flush(RENDER_BUFFER* buffer, u64 offset, u64 size) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr->plugin.renderbuffer_flush(&state_ptr->plugin, buffer, offset, size);
}

b8 renderer_renderbuffer_read(RENDER_BUFFER* buffer, u64 offset, u64 size, void** out_memory) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr->plugin.renderbuffer_read(&state_ptr->plugin, buffer, offset, size, out_memory);
}

b8 renderer_renderbuffer_resize(RENDER_BUFFER* buffer, u64 new_total_size) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    // Sanity check.
    if (new_total_size <= buffer->total_size) {
        PRINT_ERROR("renderer_renderbuffer_resize requires that new size be larger than the old. Not doing this could lead to data loss.");
        return false;
    }

    // First, because it can fail if there isn't enough memory.
    if (!state_ptr->plugin.renderbuffer_resize(&state_ptr->plugin, buffer, new_total_size)) {
        PRINT_ERROR("Failed to resize internal RENDER_BUFFER resources.");
        return false;
    }
    buffer->total_size = new_total_size;

    if (buffer->freelist_memory_requirement > 0) {
        u64 new_memory_requirement = 0;
        freelist_resize(&buffer->buffer_freelist, &new_memory_requirement, 0, new_total_size, 0);
        void* new_block = yallocate_aligned(new_memory_requirement, 8, MEMORY_TAG_RENDERER);
        void* old_block = 0;
        if (!freelist_resize(&buffer->buffer_freelist, &new_memory_requirement, new_block, new_total_size, &old_block)) {
            PRINT_ERROR("renderer_renderbuffer_resize failed to resize internal free list.");
            yfree(new_block);
            return false;
        }

        // Clean up the old memory, then assign the new properties over.
        yfree(old_block);
        buffer->freelist_memory_requirement = new_memory_requirement;
        buffer->freelist_block = new_block;
    }
    return true;
}

b8 renderer_renderbuffer_allocate(RENDER_BUFFER* buffer, u64 size, u64* out_offset) {
    if (!buffer || !size || !out_offset) {
        PRINT_ERROR("renderer_renderbuffer_allocate requires valid buffer, a nonzero size and valid pointer to hold offset.");
        return false;
    }

    if (buffer->freelist_memory_requirement == 0) {
        PRINT_WARNING("renderer_renderbuffer_allocate called on a buffer not using freelists. Offset will not be valid. Call renderer_renderbuffer_load_range instead.");
        *out_offset = 0;
        return true;
    }
    return freelist_allocate_block(&buffer->buffer_freelist, size, out_offset);
}

b8 renderer_renderbuffer_free(RENDER_BUFFER* buffer, u64 size, u64 offset) {
    if (!buffer || !size) {
        PRINT_ERROR("renderer_renderbuffer_free requires valid buffer and a nonzero size.");
        return false;
    }

    if (buffer->freelist_memory_requirement == 0) {
        PRINT_WARNING("renderer_renderbuffer_free called on a buffer not using freelists. Nothing was done.");
        return true;
    }
    return freelist_free_block(&buffer->buffer_freelist, size, offset);
}

b8 renderer_renderbuffer_load_range(RENDER_BUFFER* buffer, u64 offset, u64 size, const void* data) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr->plugin.renderbuffer_load_range(&state_ptr->plugin, buffer, offset, size, data);
}

b8 renderer_renderbuffer_copy_range(RENDER_BUFFER* source, u64 source_offset, RENDER_BUFFER* dest, u64 dest_offset, u64 size) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    return state_ptr->plugin.renderbuffer_copy_range(&state_ptr->plugin, source, source_offset, dest, dest_offset, size);
}

b8 renderer_renderbuffer_draw(RENDER_BUFFER* buffer, u64 offset, u32 element_count, b8 bind_only) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!bind_only) {
        state_ptr->current_frame_stats.draw_calls++;
        if (buffer->type == RENDERBUFFER_TYPE_INDEX || buffer->type == RENDERBUFFER_TYPE_INDEX_DYNAMIC) {
            state_ptr->current_frame_stats.indexed_draw_calls++;
        }
        state_ptr->current_frame_stats.triangles += element_count / 3;
    }
    return state_ptr->plugin.renderbuffer_draw(&state_ptr->plugin, buffer, offset, element_count, bind_only);
}

b8 renderer_draw_indexed_indirect(RENDER_BUFFER* indirect_buffer, u64 offset, u32 draw_count, u32 stride) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || !state_ptr->plugin.draw_indexed_indirect || !indirect_buffer) {
        return false;
    }
    if (draw_count == 0) {
        return true;
    }
    state_ptr->current_frame_stats.draw_calls += draw_count;
    state_ptr->current_frame_stats.indexed_draw_calls += draw_count;
    return state_ptr->plugin.draw_indexed_indirect(&state_ptr->plugin, indirect_buffer, offset, draw_count, stride);
}

RHI_COMPUTE_PIPELINE renderer_compute_pipeline_create(const RHI_COMPUTE_PIPELINE_DESC* desc) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    RHI_COMPUTE_PIPELINE invalid = {RHI_HANDLE_INVALID_ID};
    if (!state_ptr || !desc || !desc->shader_path_base || !state_ptr->plugin.compute_pipeline_create) {
        return invalid;
    }
    return state_ptr->plugin.compute_pipeline_create(&state_ptr->plugin, desc);
}

void renderer_compute_pipeline_destroy(RHI_COMPUTE_PIPELINE pipeline) {
    renderer_flush_if_main();
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || !RHI_HANDLE_IS_VALID(pipeline) || !state_ptr->plugin.compute_pipeline_destroy) {
        return;
    }
    state_ptr->plugin.compute_pipeline_destroy(&state_ptr->plugin, pipeline);
}

b8 renderer_compute_dispatch(RHI_COMPUTE_PIPELINE pipeline, const RHI_COMPUTE_BINDING* bindings, u32 binding_count, u32 group_count_x, u32 group_count_y, u32 group_count_z) {
    RENDERER_SYSTEM_STATE* state_ptr = (RENDERER_SYSTEM_STATE*)systems_manager_get_state(Y_SYSTEM_TYPE_RENDERER);
    if (!state_ptr || !RHI_HANDLE_IS_VALID(pipeline) || !state_ptr->plugin.compute_dispatch) {
        return false;
    }
    if (binding_count > RHI_COMPUTE_MAX_BINDINGS || (binding_count > 0 && !bindings)) {
        return false;
    }
    if (group_count_x == 0 || group_count_y == 0 || group_count_z == 0) {
        return true;
    }
    return state_ptr->plugin.compute_dispatch(&state_ptr->plugin, pipeline, bindings, binding_count, group_count_x, group_count_y, group_count_z);
}
