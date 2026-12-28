#include "systems_manager.h"

#include "core/logger.h"
#include "data_structures/darray.h"

// Systems
#include "core/ymemory.h"
#include "core/engine.h"
#include "core/console.h"
#include "core/yvar.h"
#include "core/event.h"
#include "input/input.h"
#include "platform/cpu_topology.h"
#include "platform/platform.h"
#include "io/vfs.h"
#include "core/yname.h"
#include "platform/xr/platform_xr.h"
#include "renderer/render_extract.h"
#include "systems/resource_system.h"
#include "systems/shader_system.h"
#include "renderer/renderer_frontend.h"
#include "systems/job_system.h"
#include "systems/texture_system.h"
#include "systems/asset_system.h"
#include "systems/model_system.h"
#include "resources/skybox.h"
#include "animation/yanim_clip_system.h"
#include "animation/yanim_graph_system.h"
#include "systems/camera_system.h"
#include "systems/render_view_system.h"
#include "systems/material_system.h"
#include "systems/geometry_system.h"
#include "systems/light_system.h"
#include "systems/layers_system.h"
#include "systems/ui_host_system.h"
#include "audio/audio_system.h"

static b8 register_known_systems_pre_boot(SYSTEMS_MANAGER_STATE* state, APPLICATION_CONFIG* app_config);
static b8 register_known_systems_post_boot(SYSTEMS_MANAGER_STATE* state, APPLICATION_CONFIG* app_config);
static void shutdown_known_systems(SYSTEMS_MANAGER_STATE* state);

// TODO: Find a way to have this not be static.
static SYSTEMS_MANAGER_STATE* g_state;

b8 systems_manager_is_gpu_system(u16 type) {
    switch (type) {
        case Y_SYSTEM_TYPE_SHADER:
        case Y_SYSTEM_TYPE_RENDERER:
        case Y_SYSTEM_TYPE_TEXTURE:
        case Y_SYSTEM_TYPE_RENDER_VIEW:
        case Y_SYSTEM_TYPE_MATERIAL:
        case Y_SYSTEM_TYPE_GEOMETRY:
        case Y_SYSTEM_TYPE_XR:
            return true;
        default:
            return false;
    }
}

b8 systems_manager_init(SYSTEMS_MANAGER_STATE* state, APPLICATION_CONFIG* app_config) {
    // Split state arenas so GPU/renderer systems can be torn down and rebuilt independently later.
    // Right-sized from Sponza peaks (systems ~356 KiB, gpu_systems ~39.02 MiB). Growable by chaining
    // chunks so pointers returned to systems stay stable if more systems are registered.
    linear_allocator_create_growable(KIBIBYTES(512), KIBIBYTES(256), &state->systems_allocator);
    linear_allocator_create_growable(MEBIBYTES(8), MEBIBYTES(4), &state->gpu_systems_allocator);

    g_state = state;

    // Register known systems
    return register_known_systems_pre_boot(state, app_config);
}

b8 systems_manager_post_boot_init(SYSTEMS_MANAGER_STATE* state, APPLICATION_CONFIG* app_config) {
    return register_known_systems_post_boot(state, app_config);
}

void systems_manager_shutdown(SYSTEMS_MANAGER_STATE* state) {
    shutdown_known_systems(state);
}

b8 systems_manager_shutdown_gpu_systems(SYSTEMS_MANAGER_STATE* state) {
    if (!state) {
        return false;
    }

    if (state->systems[Y_SYSTEM_TYPE_RENDER_VIEW].shutdown) {
        state->systems[Y_SYSTEM_TYPE_RENDER_VIEW].shutdown(state->systems[Y_SYSTEM_TYPE_RENDER_VIEW].state);
    }
    if (state->systems[Y_SYSTEM_TYPE_GEOMETRY].shutdown) {
        state->systems[Y_SYSTEM_TYPE_GEOMETRY].shutdown(state->systems[Y_SYSTEM_TYPE_GEOMETRY].state);
    }
    if (state->systems[Y_SYSTEM_TYPE_MATERIAL].shutdown) {
        state->systems[Y_SYSTEM_TYPE_MATERIAL].shutdown(state->systems[Y_SYSTEM_TYPE_MATERIAL].state);
    }
    if (state->systems[Y_SYSTEM_TYPE_TEXTURE].shutdown) {
        state->systems[Y_SYSTEM_TYPE_TEXTURE].shutdown(state->systems[Y_SYSTEM_TYPE_TEXTURE].state);
    }
    if (state->systems[Y_SYSTEM_TYPE_SHADER].shutdown) {
        state->systems[Y_SYSTEM_TYPE_SHADER].shutdown(state->systems[Y_SYSTEM_TYPE_SHADER].state);
    }
    if (state->systems[Y_SYSTEM_TYPE_RENDERER].shutdown) {
        state->systems[Y_SYSTEM_TYPE_RENDERER].shutdown(state->systems[Y_SYSTEM_TYPE_RENDERER].state);
    }
    if (state->systems[Y_SYSTEM_TYPE_XR].shutdown) {
        state->systems[Y_SYSTEM_TYPE_XR].shutdown(state->systems[Y_SYSTEM_TYPE_XR].state);
    }

    yzero_memory(&state->systems[Y_SYSTEM_TYPE_RENDER_VIEW], sizeof(Y_SYSTEM));
    yzero_memory(&state->systems[Y_SYSTEM_TYPE_GEOMETRY], sizeof(Y_SYSTEM));
    yzero_memory(&state->systems[Y_SYSTEM_TYPE_MATERIAL], sizeof(Y_SYSTEM));
    yzero_memory(&state->systems[Y_SYSTEM_TYPE_TEXTURE], sizeof(Y_SYSTEM));
    yzero_memory(&state->systems[Y_SYSTEM_TYPE_SHADER], sizeof(Y_SYSTEM));
    yzero_memory(&state->systems[Y_SYSTEM_TYPE_RENDERER], sizeof(Y_SYSTEM));
    yzero_memory(&state->systems[Y_SYSTEM_TYPE_XR], sizeof(Y_SYSTEM));

    linear_allocator_free_all(&state->gpu_systems_allocator);
    return true;
}

b8 systems_manager_init_gpu_systems(SYSTEMS_MANAGER_STATE* state, APPLICATION_CONFIG* app_config, u32 width, u32 height) {
    if (!state || !app_config) {
        return false;
    }

    // Shader system
    SHADER_SYSTEM_CONFIG shader_sys_config;
    shader_sys_config.max_shader_count = 1024;
    shader_sys_config.max_uniform_count = 128;
    shader_sys_config.max_global_textures = 31;
    shader_sys_config.max_instance_textures = 31;
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_SHADER, shader_system_init, shader_system_shutdown, 0, &shader_sys_config)) {
        PRINT_ERROR("systems_manager_init_gpu_systems: failed to register shader system.");
        return false;
    }

    // XR system (Vulkan only)
    if (platform_xr_requested()) {
        if (!systems_manager_register(state, Y_SYSTEM_TYPE_XR, platform_xr_system_startup, platform_xr_system_shutdown, platform_xr_system_update, (void*)app_config->name)) {
            PRINT_ERROR("systems_manager_init_gpu_systems: failed to register XR system.");
            return false;
        }
    }

    // Renderer system
    RENDERER_SYSTEM_CONFIG renderer_sys_config = {0};
    renderer_sys_config.application_name = app_config->name;
    renderer_sys_config.plugin = app_config->renderer_plugin;
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_RENDERER, renderer_system_init, renderer_system_shutdown, 0, &renderer_sys_config)) {
        PRINT_ERROR("systems_manager_init_gpu_systems: failed to register renderer system.");
        return false;
    }

    if (!renderer_post_device_init()) {
        PRINT_ERROR("systems_manager_init_gpu_systems: renderer post-device init failed.");
        return false;
    }

    // Texture system
    TEXTURE_SYSTEM_CONFIG texture_sys_config;
    texture_sys_config.max_texture_count = 65536;
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_TEXTURE, texture_system_init, texture_system_shutdown, 0, &texture_sys_config)) {
        PRINT_ERROR("systems_manager_init_gpu_systems: failed to register texture system.");
        return false;
    }

    // Render view system
    RENDER_VIEW_SYSTEM_CONFIG render_view_sys_config = {0};
    render_view_sys_config.max_view_count = 256;
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_RENDER_VIEW, render_view_system_init, render_view_system_shutdown, 0, &render_view_sys_config)) {
        PRINT_ERROR("systems_manager_init_gpu_systems: failed to register render view system.");
        return false;
    }

    RENDER_VIEW_CONFIG* views_to_create = app_config->render_views;
    b8 owns_default_views = false;
    if (!views_to_create) {
        if (!render_view_system_default_views_configure(width, height, &views_to_create)) {
            PRINT_ERROR("systems_manager_init_gpu_systems: failed to configure default render views.");
            return false;
        }
        owns_default_views = true;
    }

    u32 view_count = darray_length(views_to_create);
    for (u32 v = 0; v < view_count; ++v) {
        RENDER_VIEW_CONFIG* view = &views_to_create[v];
        if (!render_view_system_create(view)) {
            PRINT_ERROR("systems_manager_init_gpu_systems: failed to create view '%s'.", view->name);
            if (owns_default_views) {
                render_view_system_configs_destroy(views_to_create);
            }
            return false;
        }
    }
    if (owns_default_views) {
        render_view_system_configs_destroy(views_to_create);
    }

    // Material system
    MATERIAL_SYSTEM_CONFIG material_sys_config;
    material_sys_config.max_material_count = 4096;
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_MATERIAL, material_system_init, material_system_shutdown, 0, &material_sys_config)) {
        PRINT_ERROR("systems_manager_init_gpu_systems: failed to register material system.");
        return false;
    }

    // Geometry system
    GEOMETRY_SYSTEM_CONFIG geometry_sys_config;
    geometry_sys_config.max_geometry_count = 4096;
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_GEOMETRY, geometry_system_init, geometry_system_shutdown, 0, &geometry_sys_config)) {
        PRINT_ERROR("systems_manager_init_gpu_systems: failed to register geometry system.");
        return false;
    }

    return true;
}

b8 systems_manager_update(SYSTEMS_MANAGER_STATE* state, const struct FRAME_DATA* p_frame_data) {
    for (u32 i = 0; i < Y_SYSTEM_TYPE_MAX_COUNT; ++i) {
        Y_SYSTEM* s = &state->systems[i];
        if (s->update) {
            if (!s->update(s->state, p_frame_data)) {
                PRINT_ERROR("System update failed for type: %i", i);
            }
        }
    }
    return true;
}

b8 systems_manager_register(
    SYSTEMS_MANAGER_STATE* state,
    u16 type,
    PFN_system_init initialize,
    PFN_system_shutdown shutdown,
    PFN_system_update update,
    void* config) {
    Y_SYSTEM* sys = &state->systems[type];

    b8 is_gpu = systems_manager_is_gpu_system(type);
    sys->lifetime = is_gpu ? Y_SYSTEM_LIFETIME_GPU_RENDERER : Y_SYSTEM_LIFETIME_CPU_PERSISTENT;

    // Call initialize, alloc memory, call initialize again w/ allocated block.
    if (initialize) {
        sys->initialize = initialize;
        if (!sys->initialize(&sys->state_size, 0, config)) {
            PRINT_ERROR("Failed to register system - initialize call failed.");
            return false;
        }

        LINEAR_ALLOCATOR* target_allocator = is_gpu ? &state->gpu_systems_allocator : &state->systems_allocator;
        // 64: some states keep values of different threads in separate cache lines.
        sys->state = linear_allocator_allocate_aligned(target_allocator, sys->state_size, 64);
        if (!sys->state) {
            PRINT_ERROR("Failed to register system - out of arena memory (%llu bytes).", (unsigned long long)sys->state_size);
            yzero_memory(sys, sizeof(Y_SYSTEM));
            return false;
        }

        if (!sys->initialize(&sys->state_size, sys->state, config)) {
            PRINT_ERROR("Failed to register system - initialize call failed.");
            yzero_memory(sys, sizeof(Y_SYSTEM));
            return false;
        }
    } else {
        if (type != Y_SYSTEM_TYPE_MEMORY) {
            PRINT_ERROR("Initialize is required for types except Y_SYSTEM_TYPE_MEMORY.");
            return false;
        }
    }

    sys->shutdown = shutdown;
    sys->update = update;

    return true;
}

void* systems_manager_get_state(u16 type) {
    if (g_state) {
        return g_state->systems[type].state;
    }

    return 0;
}

static b8 register_known_systems_pre_boot(SYSTEMS_MANAGER_STATE* state, APPLICATION_CONFIG* app_config) {
    // Memory. The engine starts and stops it, as it holds this state too.
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_MEMORY, 0, 0, 0, 0)) {
        PRINT_ERROR("Failed to register memory system.");
        return false;
    }

    // Console
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_CONSOLE, console_init, console_shutdown, 0, 0)) {
        PRINT_ERROR("Failed to register console system.");
        return false;
    }

    // KVars
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_YVAR, yvar_init, yvar_shutdown, 0, 0)) {
        PRINT_ERROR("Failed to register KVar system.");
        return false;
    }

    // Events
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_EVENT, event_system_init, event_system_shutdown, 0, 0)) {
        PRINT_ERROR("Failed to register event system.");
        return false;
    }

    // Logging
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_LOGGING, logging_init, logging_shutdown, 0, 0)) {
        PRINT_ERROR("Failed to register logging system.");
        return false;
    }

    // Input
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_INPUT, input_system_init, input_system_shutdown, 0, 0)) {
        PRINT_ERROR("Failed to register input system.");
        return false;
    }

    // Platform
    PLATFORM_SYSTEM_CONFIG plat_config = {0};
    plat_config.application_name = app_config->name;
    plat_config.x = app_config->start_pos_x;
    plat_config.y = app_config->start_pos_y;
    plat_config.width = app_config->start_width;
    plat_config.height = app_config->start_height;
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_PLATFORM, platform_system_startup, platform_system_shutdown, 0, &plat_config)) {
        PRINT_ERROR("Failed to register platform system.");
        return false;
    }

    // cache:// and user://. The resource system adds res:// and engine://.
    if (!vfs_mount_defaults(app_config->name)) {
        PRINT_ERROR("Failed to mount the folders for cached files and settings.");
        return false;
    }

    // Resource system.
    RESOURCE_SYSTEM_CONFIG resource_sys_config;
    resource_sys_config.asset_base_path = engine_assets_folder_get();
    resource_sys_config.max_loader_count = 32;
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_RESOURCE, resource_system_init, resource_system_shutdown, 0, &resource_sys_config)) {
        PRINT_ERROR("Failed to register resource system.");
        return false;
    }

    // Shader system
    SHADER_SYSTEM_CONFIG shader_sys_config;
    shader_sys_config.max_shader_count = 1024;
    shader_sys_config.max_uniform_count = 128;
    shader_sys_config.max_global_textures = 31;
    shader_sys_config.max_instance_textures = 31;
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_SHADER, shader_system_init, shader_system_shutdown, 0, &shader_sys_config)) {
        PRINT_ERROR("Failed to register shader system.");
        return false;
    }

    // XR system, before the renderer since it renders through it.
    if (platform_xr_requested()) {
        if (!systems_manager_register(state, Y_SYSTEM_TYPE_XR, platform_xr_system_startup, platform_xr_system_shutdown, platform_xr_system_update, (void*)app_config->name)) {
            PRINT_ERROR("Failed to register XR system.");
            return false;
        }
    }

    // Renderer system
    RENDERER_SYSTEM_CONFIG renderer_sys_config = {0};
    renderer_sys_config.application_name = app_config->name;
    renderer_sys_config.plugin = app_config->renderer_plugin;

    if (!systems_manager_register(state, Y_SYSTEM_TYPE_RENDERER, renderer_system_init, renderer_system_shutdown, 0, &renderer_sys_config)) {
        PRINT_ERROR("Failed to register renderer system.");
        return false;
    }

    const CPU_TOPOLOGY* topo = cpu_topology_get();
#ifdef YPLATFORM_WEB
    const b8 is_web_build = true;
#else
    const b8 is_web_build = false;
#endif
    const b8 is_xr = platform_xr_requested();
    const b8 overlapped_rt = render_extract_resolve_mode_for_topology(
                                 (E_RENDER_THREAD_MODE)engine_render_thread_mode_get(),
                                 is_xr,
                                 is_web_build,
                                 topo) == RENDER_EXTRACT_MODE_OVERLAPPED;

    CPU_WORKER_BUDGET budget;
    cpu_topology_compute_budget(topo, engine_job_threads_get(), is_xr, overlapped_rt, &budget);

    PRINT_INFO(
        "[CPU] Topology: %u cores (%uP + %uE, clusters=%u, hetero=%u, hw=%u) -> job_system: %u Frame-Compute (pin=%u), %u Background/I/O (pin=%u)%s.",
        topo->total_core_count,
        topo->p_core_count,
        topo->e_core_count,
        topo->cluster_count,
        (u32)topo->is_heterogeneous,
        (u32)topo->detected_from_hw,
        (u32)budget.frame_worker_count,
        (u32)budget.pin_frame_workers,
        (u32)budget.io_worker_count,
        (u32)budget.pin_io_workers,
        budget.single_threaded ? " [inline]" : "");

    // Initialize the job system (v2 splits Frame-Compute and Background/I/O pools).
    JOB_SYSTEM_CONFIG job_sys_config = {0};
    job_sys_config.frame_worker_count = budget.frame_worker_count;
    job_sys_config.io_worker_count = budget.io_worker_count;
    job_sys_config.single_threaded = budget.single_threaded;
    job_sys_config.pin_frame_workers = budget.pin_frame_workers;
    job_sys_config.pin_io_workers = budget.pin_io_workers;
    job_sys_config.frame_affinity = budget.frame_affinity;
    job_sys_config.io_affinity = budget.io_affinity;
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_JOB, job_system_init, job_system_shutdown, job_system_update, &job_sys_config)) {
        PRINT_ERROR("Failed to register job system.");
        return false;
    }

    // Before the systems that add their kinds of assets. The main loop updates it, also without frames.
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_ASSET, asset_system_init, asset_system_shutdown, 0, 0)) {
        PRINT_ERROR("Failed to register asset system.");
        return false;
    }

    return true;
}

static void shutdown_known_systems(SYSTEMS_MANAGER_STATE* state) {
    state->systems[Y_SYSTEM_TYPE_LAYERS].shutdown(state->systems[Y_SYSTEM_TYPE_LAYERS].state);
    state->systems[Y_SYSTEM_TYPE_UI].shutdown(state->systems[Y_SYSTEM_TYPE_UI].state);

    state->systems[Y_SYSTEM_TYPE_CAMERA].shutdown(state->systems[Y_SYSTEM_TYPE_CAMERA].state);

    state->systems[Y_SYSTEM_TYPE_RENDER_VIEW].shutdown(state->systems[Y_SYSTEM_TYPE_RENDER_VIEW].state);
    // After those who use assets, and before the systems that assets are made with.
    state->systems[Y_SYSTEM_TYPE_ASSET].shutdown(state->systems[Y_SYSTEM_TYPE_ASSET].state);
    renderer_retired_run_all();
    state->systems[Y_SYSTEM_TYPE_AUDIO].shutdown(state->systems[Y_SYSTEM_TYPE_AUDIO].state);
    state->systems[Y_SYSTEM_TYPE_GEOMETRY].shutdown(state->systems[Y_SYSTEM_TYPE_GEOMETRY].state);
    state->systems[Y_SYSTEM_TYPE_MATERIAL].shutdown(state->systems[Y_SYSTEM_TYPE_MATERIAL].state);
    state->systems[Y_SYSTEM_TYPE_TEXTURE].shutdown(state->systems[Y_SYSTEM_TYPE_TEXTURE].state);

    state->systems[Y_SYSTEM_TYPE_JOB].shutdown(state->systems[Y_SYSTEM_TYPE_JOB].state);
    state->systems[Y_SYSTEM_TYPE_SHADER].shutdown(state->systems[Y_SYSTEM_TYPE_SHADER].state);
    state->systems[Y_SYSTEM_TYPE_RENDERER].shutdown(state->systems[Y_SYSTEM_TYPE_RENDERER].state);
    // After the renderer, which owns the XR swapchains and session.
    if (state->systems[Y_SYSTEM_TYPE_XR].shutdown) {
        state->systems[Y_SYSTEM_TYPE_XR].shutdown(state->systems[Y_SYSTEM_TYPE_XR].state);
    }

    state->systems[Y_SYSTEM_TYPE_RESOURCE].shutdown(state->systems[Y_SYSTEM_TYPE_RESOURCE].state);
    state->systems[Y_SYSTEM_TYPE_PLATFORM].shutdown(state->systems[Y_SYSTEM_TYPE_PLATFORM].state);
    state->systems[Y_SYSTEM_TYPE_INPUT].shutdown(state->systems[Y_SYSTEM_TYPE_INPUT].state);
    state->systems[Y_SYSTEM_TYPE_LOGGING].shutdown(state->systems[Y_SYSTEM_TYPE_LOGGING].state);
    state->systems[Y_SYSTEM_TYPE_EVENT].shutdown(state->systems[Y_SYSTEM_TYPE_EVENT].state);
    state->systems[Y_SYSTEM_TYPE_YVAR].shutdown(state->systems[Y_SYSTEM_TYPE_YVAR].state);
    state->systems[Y_SYSTEM_TYPE_CONSOLE].shutdown(state->systems[Y_SYSTEM_TYPE_CONSOLE].state);

    u64 renderer_remaining = ymemory_get_renderer_usage();
    if (renderer_remaining > 0) {
        PRINT_DEBUG("Renderer tagged memory remaining after subsystem shutdown: %llu bytes.", (unsigned long long)renderer_remaining);
    }

    linear_allocator_destroy(&state->gpu_systems_allocator);
    linear_allocator_destroy(&state->systems_allocator);
    g_state = 0;
}

static b8 register_known_systems_post_boot(SYSTEMS_MANAGER_STATE* state, APPLICATION_CONFIG* app_config) {
    // Finish renderer device initialization now that the GPU device is ready (sync on native, async on web).
    if (!renderer_post_device_init()) {
        PRINT_ERROR("Renderer post-device initialization failed.");
        return false;
    }

    // Texture system.
    TEXTURE_SYSTEM_CONFIG texture_sys_config;
    texture_sys_config.max_texture_count = 65536;
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_TEXTURE, texture_system_init, texture_system_shutdown, 0, &texture_sys_config)) {
        PRINT_ERROR("Failed to register texture system.");
        return false;
    }

    // Camera
    CAMERA_SYSTEM_CONFIG camera_sys_config;
    camera_sys_config.max_camera_count = 61;
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_CAMERA, camera_system_init, camera_system_shutdown, 0, &camera_sys_config)) {
        PRINT_ERROR("Failed to register camera system.");
        return false;
    }

    RENDER_VIEW_SYSTEM_CONFIG render_view_sys_config = {0};
    render_view_sys_config.max_view_count = 256;
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_RENDER_VIEW, render_view_system_init, render_view_system_shutdown, 0, &render_view_sys_config)) {
        PRINT_ERROR("Failed to register render view system.");
        return false;
    }

    // Load render views from app config, or fall back to the engine's default views.
    RENDER_VIEW_CONFIG* views_to_create = app_config->render_views;
    b8 owns_default_views = false;
    if (!views_to_create) {
        if (!render_view_system_default_views_configure(app_config->start_width, app_config->start_height, &views_to_create)) {
            PRINT_ERROR("Failed to configure default engine render views. Aborting application.");
            return false;
        }
        owns_default_views = true;
    }

    u32 view_count = darray_length(views_to_create);
    for (u32 v = 0; v < view_count; ++v) {
        RENDER_VIEW_CONFIG* view = &views_to_create[v];
        if (!render_view_system_create(view)) {
            PRINT_ERROR("Failed to create view '%s'. Aborting application.", view->name);
            if (owns_default_views) {
                render_view_system_configs_destroy(views_to_create);
            }
            return false;
        }
    }
    if (owns_default_views) {
        render_view_system_configs_destroy(views_to_create);
    }

    // Material system.
    MATERIAL_SYSTEM_CONFIG material_sys_config;
    material_sys_config.max_material_count = 4096;
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_MATERIAL, material_system_init, material_system_shutdown, 0, &material_sys_config)) {
        PRINT_ERROR("Failed to register material system.");
        return false;
    }

    // Geometry system.
    GEOMETRY_SYSTEM_CONFIG geometry_sys_config;
    geometry_sys_config.max_geometry_count = 4096;
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_GEOMETRY, geometry_system_init, geometry_system_shutdown, 0, &geometry_sys_config)) {
        PRINT_ERROR("Failed to register geometry system.");
        return false;
    }

    // In this order: what uses others comes after them.
    model_system_init();
    sky_system_init();
    anim_graph_system_init();
    anim_clip_system_init();

    // Light system.
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_LIGHT, light_system_init, light_system_shutdown, 0, 0)) {
        PRINT_ERROR("Failed to register light system.");
        return false;
    }

    // Audio. The output is opened by the first one who wants to play something. The main loop updates it, also without frames.
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_AUDIO, audio_system_init, audio_system_shutdown, 0, 0)) {
        PRINT_ERROR("Failed to register audio system.");
        return false;
    }

    // UI host, with the UIs the application asked for.
    UI_HOST_SYSTEM_CONFIG ui_sys_config = app_config->ui_config;
    if (!ui_sys_config.start_width) ui_sys_config.start_width = (u16)app_config->start_width;
    if (!ui_sys_config.start_height) ui_sys_config.start_height = (u16)app_config->start_height;
    ui_sys_config.title = app_config->name;
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_UI, ui_host_system_init, ui_host_system_shutdown, ui_host_system_update, &ui_sys_config)) {
        PRINT_ERROR("Failed to register the UI host.");
        return false;
    }

    // Layers system.
    if (!systems_manager_register(state, Y_SYSTEM_TYPE_LAYERS, layers_system_init, layers_system_shutdown, layers_system_update, 0)) {
        PRINT_ERROR("Failed to register layers system.");
        return false;
    }

    return true;
}
