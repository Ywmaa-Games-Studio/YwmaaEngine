#include "audio/audio_system.h"
#include "engine.h"
#include "application_types.h"

#include "core/version.h"

#include "platform/cpu_topology.h"
#include "platform/platform.h"
#include "platform/platform_process.h"
#include "io/file_read_async.h"
#include "io/file_watch.h"
#include "io/picked.h"
#include "io/vfs.h"
#include "io/vfs_pak.h"
#include "platform/platform_shell.h"
#include "platform/platform_window.h"
#include "platform/xr/platform_xr.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "core/event.h"
#include "input/input.h"
#include "platform/platform_gamepad.h"
#include "core/clock.h"
#include "core/ystring.h"
#include "core/yname.h"
#include "core/metrics.h"
#include "core/identifier.h"
#include "core/thread_profiler.h"
#include "core/frame_data.h"

#include "data_structures/darray.h"

#include "renderer/debug_lines.h"
#include "renderer/material_shader.h"
#include "renderer/renderer_frontend.h"
#include "renderer/camera_texture.h"
#include "renderer/render_commands.h"
#include "renderer/render_scene.h"
#include "renderer/views/render_view_pick.h"
#include "renderer/views/render_view_ui_windows.h"
#include "systems/asset_system.h"
#include "systems/material_system.h"
#include "systems/job_system.h"
#include "memory/linear_allocator.h"
#include "memory/scratch_arena.h"

// systems
#include "core/systems_manager.h"
#include "core/console.h"
#include "core/plugin_loader.h"
#include "systems/performance_overlay.h"
#include "systems/ui_host_system.h"

typedef struct ENGINE_STATE_T {
    APPLICATION* game_instance;
    b8 is_running;
    b8 is_minimized;  // the main window
    b8 is_window_lost;  // the renderer still has the old one, see engine_window_lost
    i16 width;
    i16 height;
    native_clock clock;
    f64 last_time;
    SYSTEMS_MANAGER_STATE sys_manager_state;
    // An allocator used for per-frame allocations, that is reset every frame.
    LINEAR_ALLOCATOR frame_allocator;
    FRAME_DATA p_frame_data;
    b8 idle_rendering;
    u32 redraw_frames;
    u32 other_frames;  // to run for windows besides the main one, see engine_request_frame
    u32 lost_count;  // platform_window_lost_count of the main window
    //START When the last frame ran, with several windows open
    u32 windows_shown;
    f64 windows_time;
    //END When the last frame ran, with several windows open
    b8 rebuild_requested;
    u32 rebuild_test_requested_count;
    b8 swap_requested;
    E_RENDERER_BACKEND_API swap_target_api;
    u32 frame_count;
    u32 drawn_frames;
    u64 last_presented_frames;
    u32 stress_rebuild_target;
    u32 stress_rebuild_post_frames;
    b8 stress_rebuild_done;
    u32 stress_swap_target;
    u32 stress_swap_completed;
    u32 stress_swap_failures;
    u64 stress_swap_max_leaked;
    u32 stress_swap_next_drawn_frame;
    b8 stress_swap_done;
    b8 has_rebuild_status;
    u32 last_rebuild_count;
    u32 last_rebuild_failures;
    u64 last_rebuild_max_leaked;
    u64 last_frame_heap_allocs;
    u64 steady_frame_heap_allocs_total;
    u64 steady_frame_heap_allocs_max;
    u32 steady_frame_count;
    f64 memory_history_accum;
} ENGINE_STATE_T;

static ENGINE_STATE_T* engine_state;
static u32 pending_stress_rebuild_count = 0;
static u32 pending_stress_swap_count = 0;
static struct {
    u32 target;
    u32 rounds;        // started so far
    u32 quiet_frames;  // since the last one was done
    u64 used_at_first;
    f64 longest_frame;
    // Afterwards one after the other.
    b8 is_one_by_one;
    u32 place;
    f64 longest_frame_of_one, normal_frame;
    char longest_path[VFS_PATH_MAX];
} stress_reload;
static b8 has_culling_override = false;
static b8 pending_gpu_cull_enabled = false;
static b8 pending_hiz_occlusion_enabled = false;
static b8 force_vulkan_legacy = false;
static b8 texture_compression_enabled = true;
#ifdef YPLATFORM_WEB
static E_RHI_GPU_PREFERENCE preferred_gpu_power = RHI_GPU_PREFERENCE_LOW_POWER;
#else
static E_RHI_GPU_PREFERENCE preferred_gpu_power = RHI_GPU_PREFERENCE_HIGH_PERFORMANCE;
#endif
static u32 pending_cube_stress_count = 0;
static u32 benchmark_target_frames = 0;
static b8 moving_camera_enabled = false;
static b8 moving_object_enabled = false;
static b8 debug_lines_enabled = false;
static b8 default_vsync_enabled = true;
static b8 autoload_scene_enabled = false;
static u32 mesh_stress_count = 0;
static u32 character_stress_count = 0;
static u32 light_stress_count = 0;
static char character_model[64] = "Fox";
static char project_to_open[512] = {0};
static char pak_file[512] = {0};
static b8 pending_shadows_enabled = true;
static b8 pending_shadow_lag_enabled = true;
static b8 has_xr_foveation_override = false;
static u32 pending_xr_foveation = 0;
static u32 pending_antialiasing = 0;
static b8 pending_ambient_occlusion_enabled = false;
static b8 pending_sky_enabled = true;
static char pictures_folder[256] = {0};
static b8 has_bindless_mdi_override = false;
static b8 pending_bindless_mdi_enabled = true;
static i32 job_threads_override = -1;
static u32 render_thread_mode = 0;  // 0 = auto, 1 = on, 2 = off

// Event handlers
static b8 engine_on_event(u16 code, void* sender, void* listener_instance, EVENT_CONTEXT context);
static b8 engine_on_resized(u16 code, void* sender, void* listener_instance, EVENT_CONTEXT context);

// When the engine began to start.
static f64 create_time = 0.0;

b8 engine_create(APPLICATION* game_instance) {
    if (game_instance->engine_state) {
        PRINT_ERROR("engine_create called more than once.");
        return false;
    }

    create_time = platform_get_absolute_time();
    // When booting from a .ypak, peek its manifest before memory_system_init so loading triggers 0 heap growths.
    if (pak_file[0] && game_instance->app_config.memory.max_size == 0) {
        LEVEL_MEMORY_MANIFEST manifest;
        if (vfs_pak_peek_manifest_file(pak_file, "res://scenes/tests/test_scene.y_scene", &manifest) ||
            vfs_pak_peek_manifest_file(pak_file, 0, &manifest)) {
            const u64 min_needed = MEMORY_DEFAULT_INITIAL_SIZE + manifest.level_cpu_bytes + manifest.shared_cpu_bytes +
                                   manifest.level_scratch_peak_bytes + (manifest.level_vram_bytes / 2u);
            const u64 aligned_needed = (min_needed + MEBIBYTES(1) - 1) & ~(MEBIBYTES(1) - 1);
            if (game_instance->app_config.memory.initial_size < aligned_needed) {
                game_instance->app_config.memory.initial_size = aligned_needed;
            }
        }
    }
    // Memory system must be the first thing to be stood up.
    if (!memory_system_init(game_instance->app_config.memory)) {
        PRINT_ERROR("Failed to initialize memory system; shutting down.");
        return false;
    }

    if (!yname_system_init()) {
        PRINT_ERROR("Failed to initialize the table of names; shutting down.");
        return false;
    }

    // Metrics & per-thread profiler track
    metrics_init();
    const CPU_TOPOLOGY* topo = cpu_topology_get();
    thread_profiler_track_register(
        THREAD_TRACK_MAIN,
        THREAD_TRACK_KIND_MAIN,
        (topo && topo->is_heterogeneous) ? CPU_CORE_CLASS_PERFORMANCE : CPU_CORE_CLASS_UNKNOWN,
        false,
        "Main");

    // Allocate the game state.
    // TODO:
    //should I make the linear allocator switch to malloc instead of using the engine's allocator?
    // mainly the reasons for this is that we won't track its allocations, it is almost static
    // and it consumes the large pool
    //game_instance->state = yallocate(game_instance->state_memory_requirement, MEMORY_TAG_GAME);

    game_instance->engine_state = yallocate_aligned(sizeof(ENGINE_STATE_T), 8, MEMORY_TAG_ENGINE);
    engine_state = game_instance->engine_state;
    engine_state->game_instance = game_instance;
    engine_state->is_running = false;
    engine_state->is_minimized = false;
    engine_state->idle_rendering = false;
    engine_state->redraw_frames = 4;
    engine_state->rebuild_requested = false;
    engine_state->rebuild_test_requested_count = 0;
    engine_state->swap_requested = false;
    engine_state->swap_target_api = RENDERER_BACKEND_API_UNKNOWN;
    engine_state->frame_count = 0;
    engine_state->drawn_frames = 0;
    engine_state->last_presented_frames = 0;
    engine_state->stress_rebuild_target = pending_stress_rebuild_count;
    engine_state->stress_rebuild_post_frames = 0;
    engine_state->stress_rebuild_done = false;
    engine_state->stress_swap_target = pending_stress_swap_count;
    engine_state->stress_swap_completed = 0;
    engine_state->stress_swap_failures = 0;
    engine_state->stress_swap_max_leaked = 0;
    engine_state->stress_swap_next_drawn_frame = 3;
    engine_state->stress_swap_done = false;
    engine_state->has_rebuild_status = false;
    engine_state->last_rebuild_count = 0;
    engine_state->last_rebuild_failures = 0;
    engine_state->last_rebuild_max_leaked = 0;

    game_instance->app_config.renderer_plugin = game_instance->render_plugin;

    platform_shell_name_set(game_instance->app_config.name);
    if (!systems_manager_init(&engine_state->sys_manager_state, &game_instance->app_config)) {
        PRINT_ERROR("Systems manager failed to initialize. Aborting process.");
        return false;
    }

    // Perform the game's boot sequence.
    game_instance->stage = APPLICATION_STAGE_BOOTING;
    if (!game_instance->boot(game_instance)) {
        PRINT_ERROR("Game boot sequence failed; aborting application.");
        return false;
    }
    // Setup the frame allocator (growable by chaining chunks).
    u64 frame_alloc_size = game_instance->app_config.frame_allocator_size ? game_instance->app_config.frame_allocator_size : MEBIBYTES(1);
    linear_allocator_create_growable(frame_alloc_size, frame_alloc_size, &engine_state->frame_allocator);
    engine_state->p_frame_data.frame_allocator = &engine_state->frame_allocator;
    if (game_instance->app_config.app_frame_data_size > 0) {
        engine_state->p_frame_data.application_frame_data = yallocate_aligned(game_instance->app_config.app_frame_data_size, 8, MEMORY_TAG_GAME);
    } else {
        engine_state->p_frame_data.application_frame_data = 0;
    }
    game_instance->stage = APPLICATION_STAGE_BOOT_COMPLETE;
#ifndef YPLATFORM_WEB
    return engine_post_boot();
#else
    return true;
#endif
}

b8 engine_post_boot(void) {
    if (!systems_manager_post_boot_init(&engine_state->sys_manager_state, &engine_state->game_instance->app_config)) {
        PRINT_ERROR("Post-boot system manager initialization failed!");
        return false;
    }

    if (has_culling_override || pending_cube_stress_count > 0 || has_bindless_mdi_override || !pending_shadows_enabled || !pending_shadow_lag_enabled || !pending_sky_enabled || has_xr_foveation_override || pending_antialiasing > 0 || pending_ambient_occlusion_enabled) {
        RENDERER_GRAPHICS_SETTINGS gfx = renderer_graphics_settings_get();
        if (has_culling_override) {
            gfx.culling_auto = false;
            gfx.gpu_culling_enabled = pending_gpu_cull_enabled;
            gfx.hiz_occlusion_enabled = pending_hiz_occlusion_enabled;
        }
        if (pending_cube_stress_count > 0) {
            gfx.cube_stress_count = pending_cube_stress_count;
        }
        if (has_bindless_mdi_override) {
            gfx.bindless_mdi_enabled = pending_bindless_mdi_enabled;
        }
        gfx.shadows_enabled = gfx.shadows_enabled && pending_shadows_enabled;
        gfx.shadow_lag_enabled = gfx.shadow_lag_enabled && pending_shadow_lag_enabled;
        gfx.sky_enabled = gfx.sky_enabled && pending_sky_enabled;
        gfx.ambient_occlusion_enabled = gfx.ambient_occlusion_enabled || pending_ambient_occlusion_enabled;
        if (has_xr_foveation_override) {
            gfx.xr_foveation = pending_xr_foveation;
        }
        if (pending_antialiasing > 0) {
            gfx.antialiasing = pending_antialiasing;
        }
        renderer_graphics_settings_set(&gfx);
    }

    // Report engine version
    PRINT_INFO("Ywmaa Engine v%s", yengine_version_string());

    // Initialize the game.
    engine_state->game_instance->stage = APPLICATION_STAGE_INITIALIZING;
    if (!engine_state->game_instance->init(engine_state->game_instance)) {
        PRINT_ERROR("Game failed to initialize.");
        return false;
    }
    engine_state->game_instance->stage = APPLICATION_STAGE_INITIALIZED;

    // Call resize once to ensure the proper size has been set.
    renderer_on_resized(engine_state->width, engine_state->height);
    ui_host_system_on_resized(engine_state->width, engine_state->height);
    engine_state->game_instance->on_resize(engine_state->game_instance, engine_state->width, engine_state->height);

    return true;
}

#ifdef YPLATFORM_WEB
b8 web_pause = false;
#endif
f64 running_time = 0;
//u8 frame_count = 0;
f64 target_frame_seconds = 1.0f / 60;
f64 frame_elapsed_time = 0;

//START Which frames to run
typedef enum E_FRAME_NEED {
    FRAME_NEED_NONE,   // nothing changed
    FRAME_NEED_LATER,  // something did, but no window is ready for its picture
    FRAME_NEED_OTHERS, // the main window isn't drawn
    FRAME_NEED_ALL
} E_FRAME_NEED;

static E_FRAME_NEED frame_need_get(void) {
    ENGINE_STATE_T* state = engine_state;
    if (state->lost_count != platform_window_lost_count(0)) {
        state->lost_count = platform_window_lost_count(0);
        engine_request_redraw();
    }
    const b8 is_idle = state->idle_rendering && performance_overlay_get() == PERFORMANCE_OVERLAY_HIDDEN && state->redraw_frames == 0 && !input_needs_frame() && !ui_host_system_needs_frame();
    if (platform_windows_open_count() <= 1) {
        state->other_frames = 0;
        return is_idle ? FRAME_NEED_NONE : FRAME_NEED_ALL;
    }
    // With several windows none waits for another. The program runs when any of them wants a picture, and at 60 Hz when none
    // does: hidden windows never do.
    const b8 is_main_ready = renderer_main_window_ready();
    const b8 has_others = state->other_frames > 0 || render_view_ui_windows_waiting() || ui_host_system_windows_need_frame();
    E_FRAME_NEED need = FRAME_NEED_ALL;
    if (is_idle || !is_main_ready) {
        need = has_others ? FRAME_NEED_OTHERS : is_idle ? FRAME_NEED_NONE : FRAME_NEED_LATER;
        if (need == FRAME_NEED_LATER && state->idle_rendering) return need;  // redraw_frames waits for the main window
        if (need == FRAME_NEED_NONE) return need;
        const b8 is_due = platform_windows_shown_count() != state->windows_shown || platform_get_absolute_time() - state->windows_time >= 1.0 / 60.0;
        if (!is_due) return FRAME_NEED_LATER;
        need = FRAME_NEED_OTHERS;
    }
    state->windows_shown = platform_windows_shown_count();
    state->windows_time = platform_get_absolute_time();
    if (state->other_frames > 0) state->other_frames--;
    return need;
}
//END Which frames to run

#ifndef YPLATFORM_WEB
// True while the system runs a loop of its own, see platform_windows_frame_set.
static b8 in_system_loop = false;
#endif

// Nothing to do: gives the time back. The system's own loop does that itself, and would only become slower.
static void frame_skip(u64 ms) {
#ifndef YPLATFORM_WEB
    if (!in_system_loop) {
        thread_profiler_park_begin(THREAD_TRACK_MAIN);
        platform_sleep(ms);
        thread_profiler_park_end(THREAD_TRACK_MAIN);
    }
#endif
}

static void stress_reload_update(void) {
    ASSET_USE last;
    if (stress_reload.is_one_by_one) {
        if (stress_reload.quiet_frames) stress_reload.normal_frame = YMAX(stress_reload.normal_frame, frame_elapsed_time);
        if (frame_elapsed_time > stress_reload.longest_frame_of_one && stress_reload.place && asset_system_place_get(stress_reload.place - 1, &last)) {
            stress_reload.longest_frame_of_one = frame_elapsed_time;
            string_ncopy(stress_reload.longest_path, last.path, VFS_PATH_MAX - 1);
        }
    } else if (stress_reload.rounds) {
        stress_reload.longest_frame = YMAX(stress_reload.longest_frame, frame_elapsed_time);
    }
    b8 is_quiet = job_system_is_idle() && !render_retired_update();
    ASSET_USE use;
    for (u32 i = 0; i < asset_system_place_count(); ++i) {
        if (asset_system_place_get(i, &use) && use.state == ASSET_STATE_LOADING) is_quiet = false;
    }
    stress_reload.quiet_frames = is_quiet ? stress_reload.quiet_frames + 1 : 0;
    if (stress_reload.quiet_frames < 10) return;
    stress_reload.quiet_frames = 0;
    MEMORY_HEAP_STATS heap;
    ymemory_heap_stats(&heap);
    // The first one makes some lists longer.
    if (stress_reload.rounds == 1) stress_reload.used_at_first = heap.used;
    if (stress_reload.rounds <= stress_reload.target) {
        ++stress_reload.rounds;
        for (u32 i = 0; i < asset_system_place_count(); ++i) {
            if (asset_system_place_get(i, &use)) asset_system_reload(use.handle);
        }
        return;
    }
    stress_reload.is_one_by_one = true;
    while (stress_reload.place < asset_system_place_count()) {
        if (!asset_system_place_get(stress_reload.place++, &use)) continue;
        asset_system_reload(use.handle);
        return;
    }
    PRINT_INFO("STRESS_RELOAD_RESULT count=%u more_memory=%lld longest_frame=%.1f ms, one by one %.1f ms (%s), otherwise %.1f ms", stress_reload.target,
               (long long)(heap.used - stress_reload.used_at_first), stress_reload.longest_frame * 1000.0, stress_reload.longest_frame_of_one * 1000.0, stress_reload.longest_path,
               stress_reload.normal_frame * 1000.0);
    engine_state->is_running = false;
}

// False if the program should end.
static b8 frame_run(void) {
    platform_shell_update();
    picked_update();
    file_reads_update();
    file_watch_update();
    platform_process_update();
    if (platform_process_quit_was_asked()) {
        engine_state->is_running = false;
        return true;
    }
    asset_system_update();
    // What pictures still use goes after a few more of them.
    if (render_retired_update()) engine_request_redraw();
    // With other windows open, those go on, and only the main one isn't drawn.
    const b8 is_suspended = engine_state->is_minimized && platform_windows_open_count() <= 1;
    // Music goes on while nothing is drawn.
    audio_system_update(is_suspended);
    if (is_suspended) frame_skip(8);
    if (!is_suspended) {
        if (engine_state->is_window_lost && !engine_state->is_minimized) {
            engine_state->is_window_lost = false;
            const f64 start = platform_get_absolute_time();
            if (!engine_renderer_rebuild_now(0)) {
                PRINT_ERROR("The renderer couldn't start again in the new window.");
                return false;
            }
            PRINT_INFO("The renderer is in the new window, after %.0f ms.", (platform_get_absolute_time() - start) * 1000.0);
            clock_update(&engine_state->clock);
            engine_state->last_time = engine_state->clock.elapsed;  // the program didn't live through the time without a window
        }
        const E_FRAME_NEED need = frame_need_get();
        if (need == FRAME_NEED_NONE || need == FRAME_NEED_LATER) {
            // What was loaded meanwhile asks for a picture once it is ready.
            job_system_update(0, 0);
            renderer_idle_update();
            frame_skip(need == FRAME_NEED_NONE ? 8 : 1);
            return true;
        }
        if (need == FRAME_NEED_ALL && engine_state->redraw_frames > 0) engine_state->redraw_frames--;
        thread_profiler_work_begin(THREAD_TRACK_MAIN);
        // Update clock and get delta time.
        clock_update(&engine_state->clock);
        f64 current_time = engine_state->clock.elapsed;
        f64 delta = (current_time - engine_state->last_time);
    #ifndef YPLATFORM_WEB
        f64 frame_start_time = platform_get_absolute_time();
    #endif
        engine_state->p_frame_data.total_time = current_time;
        engine_state->p_frame_data.delta_time = (f32)delta;
        input_frame_begin(&engine_state->p_frame_data);

        MEMORY_HEAP_STATS frame_heap_before;
        ymemory_heap_stats(&frame_heap_before);

        // Reset the frame allocator
        linear_allocator_free_all(&engine_state->frame_allocator);

        // Update systems.
        systems_manager_update(&engine_state->sys_manager_state, &engine_state->p_frame_data);
        // Log lines written by job/render threads since the last frame.
        console_flush_pending();
        // Deliver hover ID events published by the Render Thread on the Main Thread.
        render_view_pick_flush_events();

        // update metrics
        metrics_update(frame_elapsed_time);
        performance_overlay_frame_begin(delta, need != FRAME_NEED_OTHERS);
        const f64 update_start = platform_get_absolute_time();

        debug_lines_clear();
        if (!engine_state->game_instance->update(engine_state->game_instance, &engine_state->p_frame_data)) {
            PRINT_ERROR("Game update failed, shutting down.");
            engine_state->is_running = false;
            return false;
        }

        performance_overlay_frame_build();
        // The UI built during update is laid out here, before the game's render reads it.
        ui_host_system_end_frame(need != FRAME_NEED_OTHERS);

        // First, because what is drawn is picked with the boxes of the materials' vertex().
        material_system_update();

        // TODO: refactor packet creation
        RENDER_PACKET packet = {0};

        // Call the game's render routine.
        if (!engine_state->game_instance->render(engine_state->game_instance, &packet, &engine_state->p_frame_data)) {
            PRINT_ERROR("Game render failed, shutting down.");
            engine_state->is_running = false;
            return false;
        }

        ui_host_system_windows_add(&packet);
        packet.skips_main_window = need == FRAME_NEED_OTHERS;
        performance_overlay_game_time_add(platform_get_absolute_time() - update_start);
        if (renderer_draw_frame(&packet, &engine_state->p_frame_data)) {
            u64 now_presented = renderer_frames_presented_get();
            if (now_presented < engine_state->last_presented_frames) {
                engine_state->last_presented_frames = 0;
            }
            if (now_presented > engine_state->last_presented_frames) {
                engine_state->drawn_frames += (u32)(now_presented - engine_state->last_presented_frames);
                engine_state->last_presented_frames = now_presented;
                static b8 is_first_told = false;
                if (!is_first_told) {
                    is_first_told = true;
                    PRINT_INFO("[PERF] start first_frame_s=%.3f", platform_get_absolute_time() - create_time);
                }
            }
        }

        // Cleanup the packet.
        for (u32 i = 0; i < packet.view_count; ++i) {
            packet.views[i].view->on_packet_destroy(packet.views[i].view, &packet.views[i]);
        }

    #ifndef YPLATFORM_WEB
        // Figure out how long the frame took and, if below
        f64 frame_end_time = platform_get_absolute_time();
        frame_elapsed_time = frame_end_time - frame_start_time;
    #endif
        thread_profiler_work_end(THREAD_TRACK_MAIN, 1ULL, 0ULL);
        thread_profiler_frame_end(frame_elapsed_time);
        running_time += frame_elapsed_time;
        f64 remaining_seconds = target_frame_seconds - frame_elapsed_time;

        if (remaining_seconds > 0) {
            u64 remaining_ms = (remaining_seconds * 1000);

            // If there is time left, give it back to the OS.
            b8 limit_frames = false;
            if (remaining_ms > 0 && limit_frames) {
                #ifndef YPLATFORM_WEB
                platform_sleep(remaining_ms - 1);
                #else

                #endif
            }

            //frame_count++;
        }

        // NOTE: Input update/state copying should always be handled
        // after any input should be recorded; I.E. before this line.
        // As a safety, input is the last thing to be updated before
        // this frame ends.
        input_state_set_current(0);
        input_update(&engine_state->p_frame_data);

        // Update last time
        engine_state->last_time = current_time;
        engine_state->frame_count++;

        MEMORY_HEAP_STATS frame_heap_after;
        ymemory_heap_stats(&frame_heap_after);
        u64 frame_allocs = frame_heap_after.total_allocations >= frame_heap_before.total_allocations
            ? (frame_heap_after.total_allocations - frame_heap_before.total_allocations)
            : 0;
        engine_state->last_frame_heap_allocs = frame_allocs;
        if (engine_state->drawn_frames >= 10) {
            engine_state->steady_frame_heap_allocs_total += frame_allocs;
            if (frame_allocs > engine_state->steady_frame_heap_allocs_max) {
                engine_state->steady_frame_heap_allocs_max = frame_allocs;
            }
            engine_state->steady_frame_count++;
        }

        engine_state->memory_history_accum += delta;
        if (ymemory_history_count() == 0 || engine_state->memory_history_accum >= 0.25) {
            ymemory_history_record();
            engine_state->memory_history_accum = 0.0;
        }

        // A renderer can't start on a minimized window, which has no size. It waits until that is back.
        if (engine_state->is_minimized) return true;

        // Handle deferred mid-game renderer rebuild request.
        if (engine_state->rebuild_requested) {
            engine_state->rebuild_requested = false;
            u64 leaked = 0;
            b8 ok = engine_renderer_rebuild_now(&leaked);
            engine_state->has_rebuild_status = true;
            engine_state->last_rebuild_count = 1;
            engine_state->last_rebuild_failures = ok ? 0 : 1;
            engine_state->last_rebuild_max_leaked = leaked;
            if (!ok) {
                PRINT_ERROR("Mid-game renderer rebuild failed.");
            } else {
                PRINT_INFO("Mid-game renderer rebuild completed (renderer bytes remaining at teardown: %llu).", (unsigned long long)leaked);
            }
        }

        // Handle deferred interactive N-rebuild test request (stays running).
        if (engine_state->rebuild_test_requested_count > 0) {
            u32 count = engine_state->rebuild_test_requested_count;
            engine_state->rebuild_test_requested_count = 0;
            u32 failures = 0;
            u64 max_leaked = 0;
            for (u32 i = 0; i < count; ++i) {
                u64 leaked = 0;
                if (!engine_renderer_rebuild_now(&leaked)) {
                    failures++;
                }
                if (leaked > max_leaked) {
                    max_leaked = leaked;
                }
            }
            engine_state->has_rebuild_status = true;
            engine_state->last_rebuild_count = count;
            engine_state->last_rebuild_failures = failures;
            engine_state->last_rebuild_max_leaked = max_leaked;
            PRINT_INFO("REBUILD_TEST_RESULT count=%u failures=%u max_leaked=%llu", count, failures, (unsigned long long)max_leaked);
        }

        // Handle deferred runtime renderer backend swap request.
        if (engine_state->swap_requested) {
            E_RENDERER_BACKEND_API target = engine_state->swap_target_api;
            engine_state->swap_requested = false;
            u64 leaked = 0;
            b8 ok = engine_renderer_backend_swap_now(target, &leaked);
            engine_state->has_rebuild_status = true;
            engine_state->last_rebuild_count = 1;
            engine_state->last_rebuild_failures = ok ? 0 : 1;
            engine_state->last_rebuild_max_leaked = leaked;
            if (!ok) {
                PRINT_ERROR("Runtime renderer backend swap failed.");
            } else {
                PRINT_INFO("Runtime renderer backend swap completed (renderer bytes remaining at teardown: %llu).", (unsigned long long)leaked);
            }
        }

        // Handle automated --stress-rebuild=<N> benchmark/verification run.
        if (engine_state->stress_rebuild_target > 0) {
            if (!engine_state->stress_rebuild_done && engine_state->drawn_frames >= 3) {
                u32 count = engine_state->stress_rebuild_target;
                u32 failures = 0;
                u64 max_leaked = 0;
                for (u32 i = 0; i < count; ++i) {
                    u64 leaked = 0;
                    if (!engine_renderer_rebuild_now(&leaked)) {
                        failures++;
                    }
                    if (leaked > max_leaked) {
                        max_leaked = leaked;
                    }
                }
                engine_state->stress_rebuild_done = true;
                engine_state->stress_rebuild_post_frames = 0;
                engine_state->has_rebuild_status = true;
                engine_state->last_rebuild_count = count;
                engine_state->last_rebuild_failures = failures;
                engine_state->last_rebuild_max_leaked = max_leaked;
                PRINT_INFO("STRESS_REBUILD_RESULT count=%u failures=%u max_leaked=%llu", count, failures, (unsigned long long)max_leaked);
            } else if (engine_state->stress_rebuild_done) {
                engine_state->stress_rebuild_post_frames++;
                if (engine_state->stress_rebuild_post_frames >= 2) {
                    engine_state->is_running = false;
                }
            }
        }

        // Handle automated --stress-swap=<N> Vulkan<->WebGPU verification run (frame-paced).
        if (engine_state->stress_swap_target > 0) {
            if (!engine_state->stress_swap_done &&
                engine_state->stress_swap_completed < engine_state->stress_swap_target &&
                engine_state->drawn_frames >= engine_state->stress_swap_next_drawn_frame) {
                E_RENDERER_BACKEND_API current = renderer_get_backend_api();
                E_RENDERER_BACKEND_API next = (current == RENDERER_BACKEND_API_VULKAN)
                    ? RENDERER_BACKEND_API_WEBGPU
                    : RENDERER_BACKEND_API_VULKAN;
                u64 leaked = 0;
                if (!engine_renderer_backend_swap_now(next, &leaked)) {
                    engine_state->stress_swap_failures++;
                }
                if (leaked > engine_state->stress_swap_max_leaked) {
                    engine_state->stress_swap_max_leaked = leaked;
                }
                engine_state->stress_swap_completed++;
                engine_state->stress_swap_next_drawn_frame = engine_state->drawn_frames + 3;
                if (engine_state->stress_swap_completed == engine_state->stress_swap_target) {
                    engine_state->stress_swap_done = true;
                    engine_state->has_rebuild_status = true;
                    engine_state->last_rebuild_count = engine_state->stress_swap_target;
                    engine_state->last_rebuild_failures = engine_state->stress_swap_failures;
                    engine_state->last_rebuild_max_leaked = engine_state->stress_swap_max_leaked;
                }
            } else if (engine_state->stress_swap_done &&
                       engine_state->drawn_frames >= engine_state->stress_swap_next_drawn_frame - 1) {
                PRINT_INFO(
                    "STRESS_SWAP_RESULT count=%u failures=%u max_leaked=%llu",
                    engine_state->stress_swap_target,
                    engine_state->stress_swap_failures,
                    (unsigned long long)engine_state->stress_swap_max_leaked);
                engine_state->is_running = false;
            }
        }

        if (stress_reload.target) stress_reload_update();

        // Handle automated --benchmark=<N> run (logs [PERF] summary and exits).
        if (benchmark_target_frames > 0 && engine_state->drawn_frames >= benchmark_target_frames) {
            renderer_frame_stats_log();
            engine_state->is_running = false;
        }
    }
    return true;
}

b8 render_loop(void) {
    // The platform feeds the engine's own input state, whatever the game left current.
    input_state_set_current(0);
    if (!platform_pump_messages()) {
        engine_state->is_running = false;
    }

    platform_gamepads_update();
    input_mouse_lock_update();
    return frame_run();
}

#ifndef YPLATFORM_WEB
// Runs inside platform_pump_messages above, which comes before everything else of a frame. The mouse belongs to the system
// meanwhile, so it isn't locked.
static void frame_in_system_loop(void) {
    if (!engine_state->is_running) return;
    in_system_loop = true;
    input_state_set_current(0);
    platform_gamepads_update();
    if (!frame_run()) engine_state->is_running = false;
    in_system_loop = false;
}
#endif

void post_render_shutdown(void) {
    engine_state->is_running = false;
    engine_state->game_instance->stage = APPLICATION_STAGE_SHUTTING_DOWN;

    // Quiesce Render Thread & loading jobs before shutting down the game.
    renderer_render_thread_flush();
    render_view_pick_flush_events();
    job_system_stop();

    // Shut down the game.
    engine_state->game_instance->shutdown(engine_state->game_instance);

    // Unregister from events.
    event_unregister(EVENT_CODE_APPLICATION_QUIT, 0, engine_on_event);

    engine_state->game_instance->stage = APPLICATION_STAGE_UNINITIALIZED;

    MEMORY_HEAP_STATS heap;
    ymemory_heap_stats(&heap);
    PRINT_INFO("[MEMORY] The heap used %.1f MiB at the peak, had %.1f MiB, and grew %u times. APPLICATION_CONFIG.memory sets how it starts.",
               (f64)heap.used_peak / MEBIBYTES(1), (f64)heap.reserved_peak / MEBIBYTES(1), heap.growth_count);
    PRINT_INFO("[MEMORY] Arenas peak/reserved (growths): systems %.1f/%.1f KiB (%u), gpu_systems %.2f/%.2f MiB (%u), frame %.1f/%.1f KiB (%u).",
               (f64)linear_allocator_peak(&engine_state->sys_manager_state.systems_allocator) / KIBIBYTES(1),
               (f64)linear_allocator_reserved(&engine_state->sys_manager_state.systems_allocator) / KIBIBYTES(1),
               engine_state->sys_manager_state.systems_allocator.growth_count,
               (f64)linear_allocator_peak(&engine_state->sys_manager_state.gpu_systems_allocator) / MEBIBYTES(1),
               (f64)linear_allocator_reserved(&engine_state->sys_manager_state.gpu_systems_allocator) / MEBIBYTES(1),
               engine_state->sys_manager_state.gpu_systems_allocator.growth_count,
               (f64)linear_allocator_peak(&engine_state->frame_allocator) / KIBIBYTES(1),
               (f64)linear_allocator_reserved(&engine_state->frame_allocator) / KIBIBYTES(1),
               engine_state->frame_allocator.growth_count);
    if (engine_state->steady_frame_count > 0) {
        PRINT_INFO("[MEMORY] Steady-state per-frame heap allocations (frames >= 10): %llu total over %u frames (max %llu, last %llu).",
                   (unsigned long long)engine_state->steady_frame_heap_allocs_total,
                   engine_state->steady_frame_count,
                   (unsigned long long)engine_state->steady_frame_heap_allocs_max,
                   (unsigned long long)engine_state->last_frame_heap_allocs);
    }

    linear_allocator_destroy(&engine_state->frame_allocator);
    engine_state->p_frame_data.frame_allocator = 0;
    yfree(engine_state->p_frame_data.application_frame_data);
    engine_state->p_frame_data.application_frame_data = 0;

    // Shut down all systems.
    scratch_arena_shutdown();
    platform_gamepads_shutdown();
    platform_shell_stop();  // before the UI, which may draw a dialog itself
    file_reads_stop();
    file_watch_stop();
    platform_process_stop_all();
    picked_stop();
    renderer_device_wait_idle();  // Shaders are destroyed before the renderer, and the last frame may still use them.
    systems_manager_shutdown(&engine_state->sys_manager_state);

    // What was made before the systems. The memory system is last, and reports what is left.
    APPLICATION* game_instance = engine_state->game_instance;
    dynamic_library_names_free(&game_instance->game_library);
    plugin_loader_shutdown();
    identifier_shutdown();
    metrics_shutdown();
    yname_system_shutdown();
    yfree(engine_state);
    engine_state = 0;
    game_instance->engine_state = 0;
    memory_system_shutdown(0);
}
#ifdef YPLATFORM_WEB
#include <emscripten.h>
#include <emscripten/html5.h>

static double last_time = 0.0;
// Callback type takes one argument of type 'void*' and returns nothing
//typedef void (*em_arg_callback_func)(void*);
EMSCRIPTEN_KEEPALIVE
EM_BOOL em_loop(double time, void *userData) {
    double current_time = time * 0.001; // convert ms to seconds
    frame_elapsed_time = current_time - last_time;
    if (last_time == 0.0) {
        last_time = current_time;
        emscripten_request_animation_frame(em_loop, NULL);
        return EM_TRUE;
    }

    double dt = current_time - last_time;
    b8 limit_frames = false;
    if (dt < target_frame_seconds && limit_frames == true) {
        // Not enough time passed, skip this frame, request next one
        emscripten_request_animation_frame(em_loop, NULL);
        return EM_TRUE;
    }

    last_time = current_time;

    int result = render_loop();

    if (result == 0) {
        post_render_shutdown();
        return EM_FALSE;
    }

    emscripten_request_animation_frame(em_loop, NULL);
    return EM_TRUE;
}

APPLICATION* get_application_instance(void) {
    return engine_state->game_instance;
}
#endif

b8 engine_run(APPLICATION* game_instance) {
    game_instance->stage = APPLICATION_STAGE_RUNNING;
    engine_state->is_running = true;
    clock_start(&engine_state->clock);
    clock_update(&engine_state->clock);
    engine_state->last_time = engine_state->clock.elapsed;

    char* mem_usage = get_memory_usage_str();
    PRINT_INFO(mem_usage);
    string_free(mem_usage);

#ifndef YPLATFORM_WEB
    platform_windows_frame_set(frame_in_system_loop);
    while (engine_state->is_running) { // Game Loop
        if (!render_loop()){
            break;
        }
    }
    platform_windows_frame_set(0);
    post_render_shutdown();

#else
    emscripten_request_animation_frame(em_loop, NULL);
    //emscripten_request_animation_frame_loop(em_loop, game_instance);
#endif

    return true;
}

void engine_get_framebuffer_size(u32* width, u32* height) {
    *width = engine_state->width;
    *height = engine_state->height;
}

static b8 engine_on_input_redraw(u16 code, void* sender, void* listener_inst, EVENT_CONTEXT context) {
    (void)code; (void)sender; (void)listener_inst; (void)context;
    engine_request_redraw();
    return false;
}

static b8 engine_on_window_event(u16 code, void* sender, void* listener_inst, EVENT_CONTEXT context) {
    (void)code; (void)sender; (void)listener_inst; (void)context;
    engine_request_frame();
    return false;
}

void engine_idle_rendering_set(b8 enabled) {
    if (engine_state) {
        engine_state->idle_rendering = enabled;
        engine_state->redraw_frames = 4;
    }
}

void engine_request_redraw(void) {
    if (engine_state && engine_state->redraw_frames < 2) {
        engine_state->redraw_frames = 2;
    }
}

void engine_request_frame(void) {
    if (engine_state && engine_state->other_frames < 2) {
        engine_state->other_frames = 2;
    }
}

void engine_renderer_rebuild_request(void) {
    if (engine_state) {
        engine_state->rebuild_requested = true;
        engine_request_redraw();
    }
}

void engine_stress_rebuild_set(u32 count) {
    pending_stress_rebuild_count = count;
    if (engine_state) {
        engine_state->stress_rebuild_target = count;
    }
}

void engine_stress_reload_set(u32 count) {
    stress_reload.target = count;
}

void engine_stress_swap_set(u32 count) {
    pending_stress_swap_count = count;
    if (engine_state) {
        engine_state->stress_swap_target = count;
    }
}

static void engine_culling_override_apply(void) {
    has_culling_override = true;
    if (engine_state) {
        RENDERER_GRAPHICS_SETTINGS gfx = renderer_graphics_settings_get();
        gfx.culling_auto = false;
        gfx.gpu_culling_enabled = pending_gpu_cull_enabled;
        gfx.hiz_occlusion_enabled = pending_hiz_occlusion_enabled;
        renderer_graphics_settings_set(&gfx);
    }
}

void engine_gpu_cull_set(b8 enabled) {
    pending_gpu_cull_enabled = enabled;
    if (!enabled) {
        pending_hiz_occlusion_enabled = false;  // Hi-Z needs GPU culling.
    }
    engine_culling_override_apply();
}

void engine_vulkan_legacy_set(b8 enabled) {
    force_vulkan_legacy = enabled;
}

b8 engine_vulkan_legacy_get(void) {
    return force_vulkan_legacy;
}

void engine_texture_compression_set(b8 enabled) {
    texture_compression_enabled = enabled;
}

b8 engine_texture_compression_get(void) {
    return texture_compression_enabled;
}

void engine_gpu_preference_set(E_RHI_GPU_PREFERENCE preference) {
    preferred_gpu_power = (preference == RHI_GPU_PREFERENCE_LOW_POWER)
        ? RHI_GPU_PREFERENCE_LOW_POWER
        : RHI_GPU_PREFERENCE_HIGH_PERFORMANCE;
}

E_RHI_GPU_PREFERENCE engine_gpu_preference_get(void) {
    return preferred_gpu_power;
}

void engine_cube_stress_set(u32 count) {
    pending_cube_stress_count = count;
    if (engine_state) {
        RENDERER_GRAPHICS_SETTINGS gfx = renderer_graphics_settings_get();
        gfx.cube_stress_count = count;
        renderer_graphics_settings_set(&gfx);
    }
}

void engine_benchmark_frames_set(u32 frames) {
    benchmark_target_frames = frames;
}

void engine_vsync_default_set(b8 enabled) {
    default_vsync_enabled = enabled;
}

b8 engine_vsync_default_get(void) {
    return default_vsync_enabled;
}

void engine_autoload_scene_set(b8 enabled) {
    autoload_scene_enabled = enabled;
}

b8 engine_autoload_scene_get(void) {
    return autoload_scene_enabled;
}

void engine_mesh_stress_set(u32 count) {
    mesh_stress_count = count;
}

u32 engine_mesh_stress_get(void) {
    return mesh_stress_count;
}

void engine_character_stress_set(u32 count) {
    character_stress_count = count;
}

u32 engine_character_stress_get(void) {
    return character_stress_count;
}

void engine_light_stress_set(u32 count) {
    light_stress_count = count;
}

u32 engine_light_stress_get(void) {
    return light_stress_count;
}

void engine_character_model_set(const char* name) {
    string_ncopy(character_model, name, sizeof(character_model) - 1);
}

const char* engine_character_model_get(void) {
    return character_model;
}

static char assets_folder[VFS_PATH_MAX] = "assets";

void engine_assets_folder_set(const char* path) {
    string_ncopy(assets_folder, path, sizeof(assets_folder) - 1);
}

const char* engine_assets_folder_get(void) {
    return assets_folder;
}

void engine_project_set(const char* path) {
    string_ncopy(project_to_open, path, sizeof(project_to_open) - 1);
}

const char* engine_project_get(void) {
    return project_to_open;
}

void engine_pak_set(const char* path) {
    string_ncopy(pak_file, path, sizeof(pak_file) - 1);
}

const char* engine_pak_get(void) {
    return pak_file;
}

void engine_moving_camera_set(b8 enabled) {
    moving_camera_enabled = enabled;
}

b8 engine_moving_camera_get(void) {
    return moving_camera_enabled;
}

static b8 character_course_enabled = false;

void engine_character_course_set(b8 enabled) {
    character_course_enabled = enabled;
}

b8 engine_character_course_get(void) {
    return character_course_enabled;
}

static u32 fair_room = 0;

void engine_fair_set(u32 room) {
    fair_room = room;
}

u32 engine_fair_get(void) {
    return fair_room;
}

static b8 look_demo_enabled = false;
static b8 flag_demo_enabled = false;
static b8 outline_demo_enabled = false;
static char picture_demo[256] = "";
static char example[128] = "";
static E_MATERIAL_LOOK material_look = MATERIAL_LOOK_OF_SHADER;

void engine_look_demo_set(b8 enabled) {
    look_demo_enabled = enabled;
}

b8 engine_look_demo_get(void) {
    return look_demo_enabled;
}

static b8 shader_cache_clear_enabled = false;

void engine_shader_cache_clear_set(b8 enabled) {
    shader_cache_clear_enabled = enabled;
}

b8 engine_shader_cache_clear_get(void) {
    return shader_cache_clear_enabled;
}

void engine_flag_demo_set(b8 enabled) {
    flag_demo_enabled = enabled;
}

b8 engine_flag_demo_get(void) {
    return flag_demo_enabled;
}

void engine_outline_demo_set(b8 enabled) {
    outline_demo_enabled = enabled;
}

b8 engine_outline_demo_get(void) {
    return outline_demo_enabled;
}

void engine_example_set(const char* name) {
    string_ncopy(example, name, sizeof(example) - 1);
}

const char* engine_example_get(void) {
    return example;
}

void engine_picture_demo_set(const char* materials) {
    string_ncopy(picture_demo, materials, sizeof(picture_demo) - 1);
}

const char* engine_picture_demo_get(void) {
    return picture_demo;
}

b8 engine_material_look_set(const char* name) {
    material_look = material_look_find(name);
    return material_look != MATERIAL_LOOK_OF_SHADER;
}

E_MATERIAL_LOOK engine_material_look_get(void) {
    return material_look;
}

void engine_debug_lines_set(b8 enabled) {
    debug_lines_enabled = enabled;
}

b8 engine_debug_lines_get(void) {
    return debug_lines_enabled;
}

void engine_moving_object_set(b8 enabled) {
    moving_object_enabled = enabled;
}

b8 engine_moving_object_get(void) {
    return moving_object_enabled;
}

void engine_shadows_set(b8 enabled) {
    pending_shadows_enabled = enabled;
    if (engine_state) {
        RENDERER_GRAPHICS_SETTINGS gfx = renderer_graphics_settings_get();
        gfx.shadows_enabled = enabled;
        renderer_graphics_settings_set(&gfx);
    }
}

void engine_shadow_lag_set(b8 enabled) {
    pending_shadow_lag_enabled = enabled;
    if (engine_state) {
        RENDERER_GRAPHICS_SETTINGS gfx = renderer_graphics_settings_get();
        gfx.shadow_lag_enabled = enabled;
        renderer_graphics_settings_set(&gfx);
    }
}

void engine_xr_foveation_set(u32 strength) {
    has_xr_foveation_override = true;
    pending_xr_foveation = strength;
    if (engine_state) {
        RENDERER_GRAPHICS_SETTINGS gfx = renderer_graphics_settings_get();
        gfx.xr_foveation = strength;
        renderer_graphics_settings_set(&gfx);
    }
}

void engine_antialiasing_set(u32 mode) {
    pending_antialiasing = mode;
    if (engine_state) {
        RENDERER_GRAPHICS_SETTINGS gfx = renderer_graphics_settings_get();
        gfx.antialiasing = mode;
        renderer_graphics_settings_set(&gfx);
    }
}

void engine_ambient_occlusion_set(b8 enabled) {
    pending_ambient_occlusion_enabled = enabled;
    if (engine_state) {
        RENDERER_GRAPHICS_SETTINGS gfx = renderer_graphics_settings_get();
        gfx.ambient_occlusion_enabled = enabled;
        renderer_graphics_settings_set(&gfx);
    }
}

void engine_sky_set(b8 enabled) {
    pending_sky_enabled = enabled;
    if (engine_state) {
        RENDERER_GRAPHICS_SETTINGS gfx = renderer_graphics_settings_get();
        gfx.sky_enabled = enabled;
        renderer_graphics_settings_set(&gfx);
    }
}

void engine_pictures_set(const char* folder) {
    if (string_length(folder) >= sizeof(pictures_folder)) {
        PRINT_ERROR("The path of the folder for the pictures is too long: '%s'.", folder);
        return;
    }
    string_ncopy(pictures_folder, folder, sizeof(pictures_folder));
}

const char* engine_pictures_get(void) {
    return pictures_folder[0] ? pictures_folder : 0;
}

void engine_bindless_mdi_set(b8 enabled) {
    has_bindless_mdi_override = true;
    pending_bindless_mdi_enabled = enabled;
    if (engine_state) {
        RENDERER_GRAPHICS_SETTINGS gfx = renderer_graphics_settings_get();
        gfx.bindless_mdi_enabled = enabled;
        renderer_graphics_settings_set(&gfx);
    }
}

void engine_job_threads_set(i32 count) {
    job_threads_override = count;
}

i32 engine_job_threads_get(void) {
    return job_threads_override;
}

void engine_render_thread_mode_set(u32 mode) {
    render_thread_mode = mode <= 2u ? mode : 0u;
}

u32 engine_render_thread_mode_get(void) {
    return render_thread_mode;
}

void engine_hiz_occlusion_set(b8 enabled) {
    pending_hiz_occlusion_enabled = enabled;
    if (enabled) {
        pending_gpu_cull_enabled = true;
    }
    engine_culling_override_apply();
}

void engine_renderer_rebuild_test_request(u32 count) {
    if (engine_state && count > 0) {
        engine_state->rebuild_test_requested_count = count;
        engine_request_redraw();
    }
}

b8 engine_renderer_backend_swap_supported(void) {
#ifdef YPLATFORM_WEB
    return false;
#else
    if (platform_xr_requested()) {
        return false;
    }
    return true;
#endif
}

void engine_renderer_backend_swap_request(E_RENDERER_BACKEND_API target_api) {
    if (!engine_state) {
        return;
    }
    engine_state->swap_target_api = target_api;
    engine_state->swap_requested = true;
    engine_request_redraw();
}

b8 engine_renderer_last_rebuild_status(u32* out_count, u32* out_failures, u64* out_max_leaked) {
    if (!engine_state || !engine_state->has_rebuild_status) {
        return false;
    }
    if (out_count) *out_count = engine_state->last_rebuild_count;
    if (out_failures) *out_failures = engine_state->last_rebuild_failures;
    if (out_max_leaked) *out_max_leaked = engine_state->last_rebuild_max_leaked;
    return true;
}

b8 engine_renderer_backend_swap_now(E_RENDERER_BACKEND_API target_api, u64* out_leaked_bytes) {
    if (out_leaked_bytes) {
        *out_leaked_bytes = 0;
    }
#ifdef YPLATFORM_WEB
    (void)target_api;
    PRINT_WARNING("engine_renderer_backend_swap_now: unsupported on Web.");
    return false;
#else
    if (!engine_state) {
        return false;
    }
    E_RENDERER_BACKEND_API current_api = renderer_get_backend_api();
    if (target_api == current_api) {
        return engine_renderer_rebuild_now(out_leaked_bytes);
    }
    if (platform_xr_requested()) {
        PRINT_WARNING("engine_renderer_backend_swap_now: backend swap disabled while OpenXR is active (Vulkan only).");
        return false;
    }

    // Loaded before anything is torn down, so that a missing library changes nothing.
    const char* plugin_name = renderer_plugin_name_get(target_api);
    if (!plugin_name || !plugin_load(plugin_name)) {
        PRINT_ERROR("engine_renderer_backend_swap_now: unsupported target backend API (%d).", (int)target_api);
        return false;
    }

    APPLICATION* app = engine_state->game_instance;

    // 1. Quiesce Render Thread, GPU, and drain async jobs.
    renderer_render_thread_flush();
    render_view_pick_flush_events();
    renderer_device_wait_idle();
    job_system_drain();

    // 2. Snapshot runtime graphics settings & vsync flag.
    RENDERER_GRAPHICS_SETTINGS saved_gfx = renderer_graphics_settings_get();
    b8 saved_vsync = renderer_flag_enabled_get(RENDERER_CONFIG_FLAG_VSYNC_ENABLED_BIT);

    // 3. Release GPU resources held by CPU-persistent owners.
    render_scene_gpu_release_all();
    camera_textures_gpu_release_all();
    ui_host_gpu_release();
    asset_system_gpu_release();
    renderer_retired_run_all();

    // 4. Shut down GPU-lifetime systems and reset gpu_systems_allocator.
    if (!systems_manager_shutdown_gpu_systems(&engine_state->sys_manager_state)) {
        PRINT_ERROR("engine_renderer_backend_swap_now: failed to shut down GPU systems.");
        return false;
    }
    engine_state->last_presented_frames = 0;

    // 5. Measure leaked renderer-tagged bytes after full GPU teardown.
    u64 leaked = ymemory_get_renderer_usage();
    if (out_leaked_bytes) {
        *out_leaked_bytes = leaked;
    }
    if (leaked > 0) {
        PRINT_WARNING(
            "engine_renderer_backend_swap_now: %llu renderer-tagged bytes remaining (REN=%llu VK=%llu WGPU=%llu TEX=%llu MAT=%llu)!",
            (unsigned long long)leaked,
            (unsigned long long)ymemory_get_tag_usage(MEMORY_TAG_RENDERER),
            (unsigned long long)ymemory_get_tag_usage(MEMORY_TAG_VULKAN),
            (unsigned long long)ymemory_get_tag_usage(MEMORY_TAG_WEBGPU),
            (unsigned long long)ymemory_get_tag_usage(MEMORY_TAG_TEXTURE),
            (unsigned long long)ymemory_get_tag_usage(MEMORY_TAG_MATERIAL_INSTANCE));
    }

    // 6. Create the other renderer. The plugin loader keeps the old one's library loaded.
    if (!plugin_create_interface(plugin_name, &app->render_plugin, sizeof(RENDERER_PLUGIN))) {
        PRINT_ERROR("engine_renderer_backend_swap_now: failed to create '%s'.", plugin_name);
        return false;
    }
    app->app_config.renderer_plugin = app->render_plugin;
    app->app_config.renderer_backend_api = target_api;

    // 7. Re-initialize GPU-lifetime systems on the new backend.
    if (!systems_manager_init_gpu_systems(
            &engine_state->sys_manager_state,
            &app->app_config,
            (u32)engine_state->width,
            (u32)engine_state->height)) {
        PRINT_ERROR("engine_renderer_backend_swap_now: failed to re-initialize GPU systems on '%s'.", plugin_name);
        return false;
    }

    // 8. Restore graphics settings, vsync, and framebuffer size.
    renderer_graphics_settings_set(&saved_gfx);
    renderer_flag_enabled_set(RENDERER_CONFIG_FLAG_VSYNC_ENABLED_BIT, saved_vsync);
    renderer_on_resized((u16)engine_state->width, (u16)engine_state->height);

    // 9. Re-hydrate CPU-persistent resource owners and drain newly queued GPU jobs.
    asset_system_gpu_restore();
    b8 ok = true;
    if (!ui_host_gpu_rebuild()) {
        ok = false;
    }
    if (!render_scene_gpu_rebuild_all()) {
        ok = false;
    }
    job_system_drain();

    engine_request_redraw();
    PRINT_INFO("Swapped renderer backend to '%s'.", plugin_name);
    return ok;
#endif
}

void engine_window_lost(void) {
    if (!engine_state || !engine_state->is_running) return;
    renderer_device_wait_idle();
    engine_state->is_window_lost = true;
    platform_window_resized(0, 0, 0, platform_display_scale_get());
}

b8 engine_renderer_rebuild_now(u64* out_leaked_bytes) {
    if (out_leaked_bytes) {
        *out_leaked_bytes = 0;
    }
#ifdef YPLATFORM_WEB
    PRINT_WARNING("engine_renderer_rebuild_now: unsupported on Web (async WebGPU device init).");
    return false;
#else
    if (!engine_state) {
        return false;
    }

    // 1. Quiesce Render Thread, GPU, and drain async resource/GPU jobs.
    renderer_render_thread_flush();
    render_view_pick_flush_events();
    renderer_device_wait_idle();
    job_system_drain();

    // 2. Snapshot runtime graphics settings & vsync flag.
    RENDERER_GRAPHICS_SETTINGS saved_gfx = renderer_graphics_settings_get();
    b8 saved_vsync = renderer_flag_enabled_get(RENDERER_CONFIG_FLAG_VSYNC_ENABLED_BIT);

    // 3. Release GPU resources held by CPU-persistent owners (preserving handles & recipes).
    render_scene_gpu_release_all();
    camera_textures_gpu_release_all();
    ui_host_gpu_release();
    asset_system_gpu_release();
    renderer_retired_run_all();

    // 4. Shut down GPU-lifetime systems and reset gpu_systems_allocator.
    if (!systems_manager_shutdown_gpu_systems(&engine_state->sys_manager_state)) {
        PRINT_ERROR("engine_renderer_rebuild_now: failed to shut down GPU systems.");
        return false;
    }
    engine_state->last_presented_frames = 0;

    // 5. Measure leaked renderer-tagged bytes after full GPU teardown.
    u64 leaked = ymemory_get_renderer_usage();
    if (out_leaked_bytes) {
        *out_leaked_bytes = leaked;
    }
    if (leaked > 0) {
        PRINT_WARNING(
            "engine_renderer_rebuild_now: %llu renderer-tagged bytes remaining (REN=%llu VK=%llu WGPU=%llu TEX=%llu MAT=%llu)!",
            (unsigned long long)leaked,
            (unsigned long long)ymemory_get_tag_usage(MEMORY_TAG_RENDERER),
            (unsigned long long)ymemory_get_tag_usage(MEMORY_TAG_VULKAN),
            (unsigned long long)ymemory_get_tag_usage(MEMORY_TAG_WEBGPU),
            (unsigned long long)ymemory_get_tag_usage(MEMORY_TAG_TEXTURE),
            (unsigned long long)ymemory_get_tag_usage(MEMORY_TAG_MATERIAL_INSTANCE));
    }

    // 6. Re-initialize GPU-lifetime systems on the active backend.
    if (!systems_manager_init_gpu_systems(
            &engine_state->sys_manager_state,
            &engine_state->game_instance->app_config,
            (u32)engine_state->width,
            (u32)engine_state->height)) {
        PRINT_ERROR("engine_renderer_rebuild_now: failed to re-initialize GPU systems.");
        return false;
    }

    // 7. Restore graphics settings, vsync, and framebuffer size.
    renderer_graphics_settings_set(&saved_gfx);
    renderer_flag_enabled_set(RENDERER_CONFIG_FLAG_VSYNC_ENABLED_BIT, saved_vsync);
    renderer_on_resized((u16)engine_state->width, (u16)engine_state->height);

    // 8. Re-hydrate CPU-persistent resource owners and drain newly queued GPU jobs.
    asset_system_gpu_restore();
    b8 ok = true;
    if (!ui_host_gpu_rebuild()) {
        ok = false;
    }
    if (!render_scene_gpu_rebuild_all()) {
        ok = false;
    }
    job_system_drain();

    // 9. Request redraw.
    engine_request_redraw();
    return ok;
#endif
}

void engine_on_event_system_initialized(void) {
    // Register for engine-level events.
    event_register(EVENT_CODE_APPLICATION_QUIT, 0, engine_on_event);
    event_register(EVENT_CODE_RESIZED, 0, engine_on_resized);
    event_register(EVENT_CODE_KEY_PRESSED, 0, engine_on_input_redraw);
    event_register(EVENT_CODE_KEY_RELEASED, 0, engine_on_input_redraw);
    event_register(EVENT_CODE_KEY_REPEATED, 0, engine_on_input_redraw);
    event_register(EVENT_CODE_KEY_CHAR, 0, engine_on_input_redraw);
    event_register(EVENT_CODE_TEXT_COMPOSITION, 0, engine_on_input_redraw);
    event_register(EVENT_CODE_KEYBOARD_INSET, 0, engine_on_input_redraw);
    event_register(EVENT_CODE_FILES_DRAGGED, 0, engine_on_input_redraw);
    event_register(EVENT_CODE_FILES_DROPPED, 0, engine_on_input_redraw);
    event_register(EVENT_CODE_BUTTON_PRESSED, 0, engine_on_input_redraw);
    event_register(EVENT_CODE_BUTTON_RELEASED, 0, engine_on_input_redraw);
    event_register(EVENT_CODE_MOUSE_MOVED, 0, engine_on_input_redraw);
    event_register(EVENT_CODE_MOUSE_WHEEL, 0, engine_on_input_redraw);
    event_register(EVENT_CODE_TOUCHPAD_PINCH, 0, engine_on_input_redraw);
    event_register(EVENT_CODE_TOUCH_PRESSED, 0, engine_on_input_redraw);
    event_register(EVENT_CODE_TOUCH_MOVED, 0, engine_on_input_redraw);
    event_register(EVENT_CODE_TOUCH_RELEASED, 0, engine_on_input_redraw);
    event_register(EVENT_CODE_WINDOW_INPUT, 0, engine_on_window_event);
    event_register(EVENT_CODE_WINDOW_RESIZED, 0, engine_on_window_event);
    event_register(EVENT_CODE_WINDOW_DRAG, 0, engine_on_window_event);
    event_register(EVENT_CODE_WINDOW_DRAG, 0, engine_on_input_redraw);
    event_register(EVENT_CODE_WINDOW_CLOSED, 0, engine_on_input_redraw);
    event_register(EVENT_CODE_FILE_DIALOG, 0, engine_on_input_redraw);
    event_register(EVENT_CODE_NOTIFICATION, 0, engine_on_input_redraw);
    event_register(EVENT_CODE_TRAY, 0, engine_on_input_redraw);
    event_register(EVENT_CODE_SHELL_SUPPORT, 0, engine_on_input_redraw);
}

const struct FRAME_DATA* engine_frame_data_get(struct APPLICATION* game_instance) {
    return &((ENGINE_STATE_T*)game_instance->engine_state)->p_frame_data;
}

static b8 engine_on_event(u16 code, void* sender, void* listener_instance, EVENT_CONTEXT context) {
    switch (code) {
        case EVENT_CODE_APPLICATION_QUIT: {
            PRINT_INFO("EVENT_CODE_APPLICATION_QUIT recieved, shutting down.\n");
            engine_state->is_running = false;
            return true;
        }
    }

    return false;
}

static b8 engine_on_resized(u16 code, void* sender, void* listener_inst, EVENT_CONTEXT context) {
    if (code == EVENT_CODE_RESIZED && engine_state) {
        u16 width = context.data.u16[0];
        u16 height = context.data.u16[1];

        // Pictures are compared pixel by pixel, so they need the same size on every screen.
        if (pictures_folder[0] && width != 0 && height != 0) {
            width = (u16)engine_state->game_instance->app_config.start_width;
            height = (u16)engine_state->game_instance->app_config.start_height;
        }

        // Handle minimization. The last size stays: other windows and the game go on with it.
        if (width == 0 || height == 0) {
            if (!engine_state->is_minimized) PRINT_INFO("Window minimized.");
            engine_state->is_minimized = true;
            return true;
        }

        // Check if different. If so, trigger a resize event.
        if (width != engine_state->width || height != engine_state->height || engine_state->is_minimized) {
            if (engine_state->is_minimized) PRINT_INFO("Window restored.");
            engine_state->is_minimized = false;
            engine_state->width = width;
            engine_state->height = height;
            engine_request_redraw();

            PRINT_DEBUG("Window resize: %i, %i", width, height);
            engine_state->game_instance->on_resize(engine_state->game_instance, width, height);
            renderer_on_resized(width, height);
        }
    }

    // Event purposely not handled to allow other listeners to get this.
    return false;
}
