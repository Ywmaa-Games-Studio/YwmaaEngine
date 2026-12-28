#pragma once

#include "defines.h"
#include "core/ymemory.h"
#include "systems/ui_host_system.h"
#include "renderer/renderer_types.inl"

struct APPLICATION;
struct FRAME_DATA;

/** 
 * @brief Represents configuration for the application. The application config
 * is fed to the engine on creation, so it knows how to configure itself internally.
 */
typedef struct APPLICATION_CONFIG {
    // Window starting position x axis, if applicable.
    i16 start_pos_x;

    // Window starting position y axis, if applicable.
    i16 start_pos_y;

    // Window starting width, if applicable.
    i16 start_width;

    // Window starting height, if applicable.
    i16 start_height;

    // The renderer backend API to use.
    E_RENDERER_BACKEND_API renderer_backend_api;

    // The engine name used in windowing, if applicable.
    char* name;

    /** @brief The UIs to run, by plugin name. None by default. */
    UI_HOST_SYSTEM_CONFIG ui_config;

    /** @brief A darray of render view configurations. */
    RENDER_VIEW_CONFIG* render_views;    

    RENDERER_PLUGIN renderer_plugin;

    /** @brief How big the heap starts and how it grows. Has to be set in create_application. All zero is fine. */
    MEMORY_SYSTEM_CONFIG memory;

    /** @brief The size of the frame allocator. */
    u64 frame_allocator_size;

    /** @brief The size of the application-specific frame data. Set to 0 if not used. */
    u64 app_frame_data_size;
} APPLICATION_CONFIG;

/**
 * @brief Creates the engine, standing up the platform layer and all
 * underlying subsystems.
 * @param game_instance A pointer to the application instance associated with the engine
 * @returns True on success; otherwise false.
 */
YAPI b8 engine_create(struct APPLICATION* game_instance);

YAPI b8 engine_post_boot(void);

/**
 * @brief Starts the main engine loop.
 * @param game_instance A pointer to the application instance associated with the engine
 * @returns True on success; otherwise false.
 */
YAPI b8 engine_run(struct APPLICATION* game_instance);

/**
 * @brief A callback made when the event system is initialized,
 * which internally allows the engine to begin listening for events
 * required for initialization.
 */
void engine_on_event_system_initialized(void);

/**
 * @brief Obtains a constant pointer to the current frame data.
 * 
 * @param game_instance A pointer to the application instance.
 * @return A constant pointer to the current frame data.
 */
YAPI const struct FRAME_DATA* engine_frame_data_get(struct APPLICATION* game_instance);
/** @brief Enables or disables on-demand rendering (skips frames when idle). Off by default. */
YAPI void engine_idle_rendering_set(b8 enabled);
/** @brief Requests redraw frames when idle rendering is enabled. */
YAPI void engine_request_redraw(void);
/**
 * @brief With idle rendering and several windows: runs the next frames without drawing the main window, so that the others
 * can change (RENDER_WINDOW_PACKET). Input in one of them does this by itself.
 */
YAPI void engine_request_frame(void);
/**
 * @brief For platforms that take the main window away while the program goes on, and give another one later, such as
 * Android. Until then nothing is drawn or updated, but requests to the system are still answered. The renderer is rebuilt
 * for the new window, after platform_window_resized has told its size.
 */
void engine_window_lost(void);
/** @brief Schedules a mid-game same-backend renderer rebuild at the end of the current frame. */
YAPI void engine_renderer_rebuild_request(void);
/** @brief Synchronously tears down and rebuilds GPU systems on the active backend. */
YAPI b8 engine_renderer_rebuild_now(u64* out_leaked_bytes);
/** @brief Schedules an N-rebuild interactive test at the end of the current frame (does not exit). */
YAPI void engine_renderer_rebuild_test_request(u32 count);
/** @brief Returns true if swapping renderer backends at runtime is supported on this platform/session. */
YAPI b8 engine_renderer_backend_swap_supported(void);
/** @brief Schedules a runtime renderer backend swap at the end of the current frame. */
YAPI void engine_renderer_backend_swap_request(E_RENDERER_BACKEND_API target_api);
/** @brief Synchronously swaps the active renderer backend (or rebuilds if target matches current). */
YAPI b8 engine_renderer_backend_swap_now(E_RENDERER_BACKEND_API target_api, u64* out_leaked_bytes);
/** @brief Configures an automated N-rebuild stress test run that logs results and exits cleanly. */
YAPI void engine_stress_rebuild_set(u32 count);
/** @brief Configures an automated N-swap Vulkan<->WebGPU stress test run that logs results and exits cleanly. */
YAPI void engine_stress_swap_set(u32 count);
/**
 * @brief Loads everything again N times while the scene is drawn, as if all files had changed, then logs the longest frame and
 * how much more memory is used than after the first time, and ends the program.
 */
YAPI void engine_stress_reload_set(u32 count);
/** @brief Forces GPU (true) or CPU (false) frustum culling, turning automatic culling off (can be called before engine_create for CLI flags). */
YAPI void engine_gpu_cull_set(b8 enabled);
/** @brief Forces Vulkan to skip 1.2/1.3 modern extensions/features to verify the legacy fallback path. */
YAPI void engine_vulkan_legacy_set(b8 enabled);
/** @brief Returns true if --vulkan-legacy fallback mode is active. */
YAPI b8 engine_vulkan_legacy_get(void);
/** @brief Compressed textures for materials where the GPU has them, on by default. Has to be called before textures are loaded. */
YAPI void engine_texture_compression_set(b8 enabled);
YAPI b8 engine_texture_compression_get(void);
/** @brief Sets preferred GPU power mode (High Performance vs Low Power) for Vulkan and WebGPU. */
YAPI void engine_gpu_preference_set(E_RHI_GPU_PREFERENCE preference);
/** @brief Returns the preferred GPU power mode. */
YAPI E_RHI_GPU_PREFERENCE engine_gpu_preference_get(void);
/** @brief Configures the lazy 1M-cube GPU-driven stress scene count (0 = off). */
YAPI void engine_cube_stress_set(u32 count);
/** @brief Runs for N drawn frames, logs [PERF] summary including GPU timestamps, and exits cleanly. */
YAPI void engine_benchmark_frames_set(u32 frames);
/** @brief Overrides the initial vsync default before engine_create (used by --no-vsync). */
YAPI void engine_vsync_default_set(b8 enabled);
/** @brief Returns the initial vsync default. */
YAPI b8 engine_vsync_default_get(void);
/** @brief Asks the application to load its main scene at startup (used by --load-scene for repeatable benchmarks). */
YAPI void engine_autoload_scene_set(b8 enabled);
/** @brief Returns true if the application should load its main scene at startup. */
YAPI b8 engine_autoload_scene_get(void);
/** @brief Asks the application for a scene of N boxes, each its own mesh (used by --meshes for benchmarks, 0 = off). */
YAPI void engine_mesh_stress_set(u32 count);
YAPI u32 engine_mesh_stress_get(void);
/** @brief Asks the application for a scene of N animated characters (used by --characters, 0 = off). */
YAPI void engine_character_stress_set(u32 count);
YAPI u32 engine_character_stress_get(void);
/** @brief Asks the application to add N moving point lights to its main scene (used by --lights, 0 = none). */
YAPI void engine_light_stress_set(u32 count);
YAPI u32 engine_light_stress_get(void);
/**
 * @brief Where res:// and engine:// are, before the engine starts (used by --assets). "assets" without it, beside the program.
 * `zig build run` gives the folder of the source, so that files changed there are loaded again while the program runs.
 */
YAPI void engine_assets_folder_set(const char* path);
YAPI const char* engine_assets_folder_get(void);
/** @brief The project that the editor opens, a folder or a .yproj file (used by --project). "" without it. */
YAPI void engine_project_set(const char* path);
YAPI const char* engine_project_get(void);
/** @brief Mounts a single `.ypak` archive for res://, engine://, and cooked:// (used by --pak). "" without it. */
YAPI void engine_pak_set(const char* path);
YAPI const char* engine_pak_get(void);
/** @brief Which model the characters are, a name in assets/models without extension (used by --character-model). */
YAPI void engine_character_model_set(const char* name);
YAPI const char* engine_character_model_get(void);
/** @brief Asks the application to turn and move the camera the same way in every run (used by --moving-camera). */
YAPI void engine_moving_camera_set(b8 enabled);
YAPI b8 engine_moving_camera_get(void);
/** @brief Asks the application to add a box to its main scene that moves the same way in every run (used by --moving-object). */
YAPI void engine_moving_object_set(b8 enabled);
YAPI b8 engine_moving_object_get(void);
/** @brief Asks the application to show all kinds of debug lines (used by --debug-lines). */
YAPI void engine_debug_lines_set(b8 enabled);
YAPI b8 engine_debug_lines_get(void);
/** @brief Asks the application to load a course for walking through as a character, instead of its main scene (used by --character-course). */
YAPI void engine_character_course_set(b8 enabled);
YAPI b8 engine_character_course_get(void);
/** @brief Asks the application to load the fair, a walk past all example scenes, instead of its main scene (used by --fair). @param room Where to start, from 1. 0: no fair. */
YAPI void engine_fair_set(u32 room);
YAPI u32 engine_fair_get(void);
/** @brief Asks the application to add an object for each look of materials to its main scene (used by --look-demo). */
YAPI void engine_look_demo_set(b8 enabled);
YAPI b8 engine_look_demo_get(void);
/** @brief Makes all shaders again once, as in the first start (used by --clear-shader-cache, to measure it). */
YAPI void engine_shader_cache_clear_set(b8 enabled);
YAPI b8 engine_shader_cache_clear_get(void);
/** @brief Asks the application to add waving flags to its main scene (used by --flag-demo). */
YAPI void engine_flag_demo_set(b8 enabled);
YAPI b8 engine_flag_demo_get(void);
/** @brief Asks the application to add objects with outlines to its main scene (used by --outline-demo). */
YAPI void engine_outline_demo_set(b8 enabled);
YAPI b8 engine_outline_demo_get(void);
/** @brief Asks the application to load one of its example scenes instead of its main scene (used by --example). @param name Without folder and ending. */
YAPI void engine_example_set(const char* name);
/** @brief Empty for the main scene. */
YAPI const char* engine_example_get(void);
/**
 * @brief Asks the application to add effects over the whole picture to its scene (used by --picture-demo).
 * @param materials Names with commas in between, in their order.
 */
YAPI void engine_picture_demo_set(const char* materials);
/** @brief Empty if there should be none. */
YAPI const char* engine_picture_demo_get(void);
/**
 * @brief The look of all materials with the built-in shader that don't say which one they want, for comparing how fast they are
 * (used by --look). Before materials are loaded.
 * @param name pbr, toon, blinn_phong or unlit.
 */
YAPI b8 engine_material_look_set(const char* name);
YAPI E_MATERIAL_LOOK engine_material_look_get(void);
/** @brief Starts with shadows on or off (used by --no-shadows). */
YAPI void engine_shadows_set(b8 enabled);
/** @brief Starts with distant shadows that may show moving objects a few frames late, or not (used by --no-shadow-lag). */
YAPI void engine_shadow_lag_set(b8 enabled);
/** @brief Starts with less detail at the edge of view in VR, see RENDERER_GRAPHICS_SETTINGS.xr_foveation (used by --foveation). */
YAPI void engine_xr_foveation_set(u32 strength);
/** @brief Starts with smoothed edges, see RENDERER_GRAPHICS_SETTINGS.antialiasing (used by --fxaa). */
YAPI void engine_antialiasing_set(u32 mode);
/** @brief Starts with darkened corners and gaps, see RENDERER_GRAPHICS_SETTINGS.ambient_occlusion_enabled (used by --ao). */
YAPI void engine_ambient_occlusion_set(b8 enabled);
/** @brief Starts with the sky drawn or not (used by --no-sky, to check that the picture tests notice). */
YAPI void engine_sky_set(b8 enabled);
/**
 * @brief Asks the application to save pictures for the picture tests to a folder, and then to quit (used by --pictures).
 * Call it before engine_create. The engine then always draws at the size the application starts with, whatever size
 * the window gets, and the renderer lets its pictures be read back.
 */
YAPI void engine_pictures_set(const char* folder);
/** @brief Returns the folder for the pictures, or 0. */
YAPI const char* engine_pictures_get(void);
/** @brief Overrides bindless MDI enablement (used by --no-mdi). */
YAPI void engine_bindless_mdi_set(b8 enabled);
/** @brief Overrides job_system worker thread count (-1 = auto, 0 = single-threaded inline, 1..15 = explicit budget). */
YAPI void engine_job_threads_set(i32 count);
/** @brief Returns the configured job_system worker thread override (-1 = auto). */
YAPI i32 engine_job_threads_get(void);
/** @brief Configures Render Thread mode: 0 = auto, 1 = on (1-frame overlapped), 2 = off (0-lag inline). */
YAPI void engine_render_thread_mode_set(u32 mode);
/** @brief Returns the configured Render Thread mode (0 = auto, 1 = on, 2 = off). */
YAPI u32 engine_render_thread_mode_get(void);
/** @brief Enables or disables Hi-Z occlusion culling, turning automatic culling off (used by --hiz). */
YAPI void engine_hiz_occlusion_set(b8 enabled);
/** @brief Retrieves the outcome of the most recent rebuild/swap run, if any. */
YAPI b8 engine_renderer_last_rebuild_status(u32* out_count, u32* out_failures, u64* out_max_leaked);
#ifdef YPLATFORM_WEB
YAPI struct APPLICATION* get_application_instance(void);
#endif

