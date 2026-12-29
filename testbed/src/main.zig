const std = @import("std");
const builtin = @import("builtin");
const build_options = @import("build_options");

pub extern fn engine_main(backend: RendererBackend) i32;
extern fn yengine_version_string() [*:0]const u8;
// Asks the engine to render in VR through OpenXR (Vulkan only), see engine/src/platform/xr/platform_xr.h
extern fn platform_xr_request() void;
extern fn engine_stress_rebuild_set(count: u32) void;
extern fn engine_stress_swap_set(count: u32) void;
extern fn engine_stress_reload_set(count: u32) void;
extern fn engine_gpu_cull_set(enabled: bool) void;
extern fn engine_hiz_occlusion_set(enabled: bool) void;
extern fn engine_vulkan_legacy_set(enabled: bool) void;
extern fn engine_texture_compression_set(enabled: bool) void;
extern fn engine_gpu_preference_set(preference: u32) void;
extern fn engine_cube_stress_set(count: u32) void;
extern fn engine_benchmark_frames_set(frames: u32) void;
extern fn engine_vsync_default_set(enabled: bool) void;
extern fn engine_autoload_scene_set(enabled: bool) void;
extern fn engine_bindless_mdi_set(enabled: bool) void;
extern fn engine_job_threads_set(count: i32) void;
extern fn engine_render_thread_mode_set(mode: u32) void;
extern fn engine_mesh_stress_set(count: u32) void;
extern fn engine_character_stress_set(count: u32) void;
extern fn engine_look_demo_set(enabled: bool) void;
extern fn engine_character_course_set(enabled: bool) void;
extern fn engine_fair_set(room: u32) void;
extern fn engine_flag_demo_set(enabled: bool) void;
extern fn engine_outline_demo_set(enabled: bool) void;
extern fn engine_example_set(name: [*:0]const u8) void;
extern fn engine_picture_demo_set(materials: [*:0]const u8) void;
const picture_demo_materials = "picture_fog,picture_grade,picture_lens";
extern fn engine_shader_cache_clear_set(enabled: bool) void;
extern fn engine_material_look_set(name: [*:0]const u8) bool;
extern fn engine_light_stress_set(count: u32) void;
extern fn engine_character_model_set(name: [*:0]const u8) void;
extern fn engine_moving_camera_set(enabled: bool) void;
extern fn engine_moving_object_set(enabled: bool) void;
extern fn engine_debug_lines_set(enabled: bool) void;
extern fn engine_shadows_set(enabled: bool) void;
extern fn engine_shadow_lag_set(enabled: bool) void;
extern fn engine_xr_foveation_set(strength: u32) void;
extern fn engine_antialiasing_set(mode: u32) void;
extern fn engine_ambient_occlusion_set(enabled: bool) void;
extern fn engine_sky_set(enabled: bool) void;
extern fn engine_pictures_set(folder: [*:0]const u8) void;
extern fn engine_ui_set(names: [*:0]const u8) void;
extern fn engine_project_set(path: [*:0]const u8) void;
extern fn engine_pak_set(path: [*:0]const u8) void;
extern fn engine_assets_folder_set(path: [*:0]const u8) void;

// The main entry point of the application.

// Define renderer options (matches C enum)
pub const RendererBackend = enum(c_int) {
    VULKAN, // 0 (default)
    WEBGPU, // 1
    _,
};
// Web entry point
extern fn emscripten_run_script_string(script: [*:0]const u8) ?[*:0]const u8;
// Only for the web, and only compiled there.
fn web_start_read() void {
    // As --fair and --example=lights: index.html?fair and index.html?example=lights
    if (emscripten_run_script_string("new URLSearchParams(location.search).has('fair') ? new URLSearchParams(location.search).get('fair') || '1' : ''")) |fair| {
        if (fair[0] != 0) engine_fair_set(std.fmt.parseInt(u32, std.mem.span(fair), 10) catch 1);
    }
    if (emscripten_run_script_string("new URLSearchParams(location.search).get('example') || ''")) |example| {
        if (example[0] != 0) engine_example_set(example);
    }
}
pub export fn start_web() void {
    if (builtin.target.os.tag == .emscripten) web_start_read();
    //std.debug.print("Zig starting C engine...\n", .{});
    const backend: RendererBackend = .WEBGPU;
    _ = engine_main(backend);
}

// Android entry point, called by android_native_app_glue on its own thread.
extern fn platform_android_set_app(app: *anyopaque) void;
extern fn performance_overlay_set_by_name(name: [*:0]const u8) bool;
extern fn platform_android_get_launch_extra(name: [*:0]const u8, out_value: [*]u8, out_size: u32) bool;
fn android_extra_bool(name: [*:0]const u8) bool {
    var buf: [16]u8 = undefined;
    if (platform_android_get_launch_extra(name, &buf, buf.len)) {
        const val = std.mem.sliceTo(&buf, 0);
        return std.mem.eql(u8, val, "1") or std.mem.eql(u8, val, "true");
    }
    return false;
}

fn android_extra_u32(name: [*:0]const u8) ?u32 {
    var buf: [32]u8 = undefined;
    if (platform_android_get_launch_extra(name, &buf, buf.len)) {
        const val = std.mem.sliceTo(&buf, 0);
        return std.fmt.parseInt(u32, val, 10) catch null;
    }
    return null;
}

fn android_main(app: *anyopaque) callconv(.c) void {
    platform_android_set_app(app);

    // Same as --renderer on desktop, passed as an Intent extra: adb shell am start ... --es renderer WEBGPU
    var backend: RendererBackend = .VULKAN;
    var value_buffer: [256]u8 = undefined;
    if (platform_android_get_launch_extra("renderer", &value_buffer, value_buffer.len)) {
        const value = std.mem.sliceTo(&value_buffer, 0);
        backend = std.meta.stringToEnum(RendererBackend, value) orelse .VULKAN;
    }
    if (android_extra_u32("cubes")) |count| {
        engine_cube_stress_set(count);
    }
    if (android_extra_u32("meshes")) |count| {
        engine_mesh_stress_set(count);
    }
    if (android_extra_u32("characters")) |count| {
        engine_character_stress_set(count);
    }
    if (android_extra_u32("lights")) |count| {
        engine_light_stress_set(count);
    }
    if (platform_android_get_launch_extra("character_model", &value_buffer, value_buffer.len)) {
        engine_character_model_set(@ptrCast(&value_buffer));
    }
    if (android_extra_bool("moving_camera")) {
        engine_moving_camera_set(true);
    }
    if (android_extra_bool("debug_lines")) {
        engine_debug_lines_set(true);
    }
    if (platform_android_get_launch_extra("example", &value_buffer, value_buffer.len)) {
        engine_example_set(@ptrCast(&value_buffer));
    }
    if (platform_android_get_launch_extra("fair", &value_buffer, value_buffer.len)) {
        const value = std.mem.sliceTo(&value_buffer, 0);
        engine_fair_set(if (std.mem.eql(u8, value, "false")) 0 else std.fmt.parseInt(u32, value, 10) catch 1);
    }
    if (android_extra_bool("character_course")) {
        engine_character_course_set(true);
    }
    if (android_extra_bool("look_demo")) {
        engine_look_demo_set(true);
    }
    if (android_extra_bool("flag_demo")) {
        engine_flag_demo_set(true);
    }
    if (android_extra_bool("outline_demo")) {
        engine_outline_demo_set(true);
    }
    // 1, or the names of materials.
    if (platform_android_get_launch_extra("picture_demo", &value_buffer, value_buffer.len)) {
        const names = std.mem.sliceTo(&value_buffer, 0);
        if (std.mem.eql(u8, names, "1")) engine_picture_demo_set(picture_demo_materials) else if (!std.mem.eql(u8, names, "0")) engine_picture_demo_set(@ptrCast(&value_buffer));
    }
    if (android_extra_bool("clear_shader_cache")) {
        engine_shader_cache_clear_set(true);
    }
    if (platform_android_get_launch_extra("look", &value_buffer, value_buffer.len)) {
        _ = engine_material_look_set(@ptrCast(&value_buffer));
    }
    if (android_extra_bool("moving_object")) {
        engine_moving_object_set(true);
    }
    if (android_extra_bool("no_shadows")) {
        engine_shadows_set(false);
    }
    if (android_extra_bool("no_shadow_lag")) {
        engine_shadow_lag_set(false);
    }
    if (android_extra_u32("foveation")) |strength| {
        engine_xr_foveation_set(strength);
    }
    if (android_extra_bool("fxaa")) {
        engine_antialiasing_set(1);
    }
    if (android_extra_bool("ao")) {
        engine_ambient_occlusion_set(true);
    }
    if (android_extra_u32("benchmark")) |frames| {
        engine_benchmark_frames_set(frames);
    }
    if (android_extra_bool("cpu_cull")) {
        engine_gpu_cull_set(false);
    }
    if (android_extra_bool("gpu_cull")) {
        engine_gpu_cull_set(true);
    }
    if (android_extra_bool("hiz")) {
        engine_hiz_occlusion_set(true);
    }
    if (platform_android_get_launch_extra("performance", &value_buffer, value_buffer.len)) {
        _ = performance_overlay_set_by_name(@ptrCast(&value_buffer));
    }
    if (android_extra_bool("no_vsync")) {
        engine_vsync_default_set(false);
    }
    if (android_extra_bool("load_scene")) {
        engine_autoload_scene_set(true);
    }
    if (android_extra_bool("no_mdi")) {
        engine_bindless_mdi_set(false);
    }
    if (android_extra_u32("job_threads")) |count| {
        engine_job_threads_set(@intCast(count));
    }
    if (platform_android_get_launch_extra("render_thread", &value_buffer, value_buffer.len)) {
        const value = std.mem.sliceTo(&value_buffer, 0);
        if (std.mem.eql(u8, value, "auto")) {
            engine_render_thread_mode_set(0);
        } else if (std.mem.eql(u8, value, "on")) {
            engine_render_thread_mode_set(1);
        } else if (std.mem.eql(u8, value, "off")) {
            engine_render_thread_mode_set(2);
        }
    }
    if (android_extra_bool("vulkan_legacy")) {
        engine_vulkan_legacy_set(true);
    }
    if (android_extra_bool("no_texture_compression")) {
        engine_texture_compression_set(false);
    }
    if (platform_android_get_launch_extra("ui", &value_buffer, value_buffer.len)) {
        engine_ui_set(@ptrCast(&value_buffer));
    }
    if (platform_android_get_launch_extra("gpu", &value_buffer, value_buffer.len)) {
        const value = std.mem.sliceTo(&value_buffer, 0);
        if (std.mem.eql(u8, value, "low")) {
            engine_gpu_preference_set(1);
        } else if (std.mem.eql(u8, value, "high")) {
            engine_gpu_preference_set(0);
        }
    }
    if (android_extra_u32("stress_rebuild")) |count| {
        engine_stress_rebuild_set(count);
    }
    if (android_extra_u32("stress_swap")) |count| {
        engine_stress_swap_set(count);
    }
    if (android_extra_u32("stress_reload")) |count| {
        engine_stress_reload_set(count);
    }
    // Headset builds (-Dopenxr=true) always run in VR, which needs Vulkan.
    if (build_options.openxr) {
        platform_xr_request();
        backend = .VULKAN;
    }
    _ = engine_main(backend);
    // The engine's global state can't be re-initialized, so don't let Android
    // reuse this process if the app is launched again. _exit skips static destructors,
    // which crash in some system libraries when run from this thread (seen on Quest).
    std.c._exit(0);
}
comptime {
    if (builtin.abi.isAndroid()) {
        @export(&android_main, .{ .name = "android_main" });
    }
}

pub fn main(init: std.process.Init) !void {
    var backend: RendererBackend = .VULKAN;

    var it = switch (builtin.os.tag) {
        .windows => blk: {
            const i = try std.process.Args.Iterator.initAllocator(init.minimal.args, init.gpa);
            break :blk i;
        },
        else => std.process.Args.Iterator.init(init.minimal.args),
    };
    defer it.deinit();
    _ = it.skip(); // skip argv[0]

    while (it.next()) |arg| {
        if (std.mem.eql(u8, arg, "--version") or std.mem.eql(u8, arg, "-V")) {
            std.debug.print("Ywmaa Engine {s}\n", .{std.mem.span(yengine_version_string())});
            return;
        } else if (std.mem.startsWith(u8, arg, "--renderer=")) {
            const value = arg["--renderer=".len..];
            backend = std.meta.stringToEnum(RendererBackend, value) orelse {
                std.debug.print("Unknown renderer: '{s}'. Using Vulkan.\n", .{value});
                continue;
            };
            std.debug.print("Renderer set to: {s}\n", .{value});
        } else if (std.mem.eql(u8, arg, "--xr")) {
            // Render in VR through OpenXR when a runtime and headset are available (Vulkan only).
            platform_xr_request();
            backend = .VULKAN;
        } else if (std.mem.startsWith(u8, arg, "--stress-rebuild=")) {
            const value = arg["--stress-rebuild=".len..];
            const count = std.fmt.parseInt(u32, value, 10) catch {
                std.debug.print("Invalid --stress-rebuild value: '{s}'.\n", .{value});
                continue;
            };
            engine_stress_rebuild_set(count);
        } else if (std.mem.startsWith(u8, arg, "--stress-swap=")) {
            const value = arg["--stress-swap=".len..];
            const count = std.fmt.parseInt(u32, value, 10) catch {
                std.debug.print("Invalid --stress-swap value: '{s}'.\n", .{value});
                continue;
            };
            engine_stress_swap_set(count);
        } else if (std.mem.startsWith(u8, arg, "--stress-reload=")) {
            const value = arg["--stress-reload=".len..];
            const count = std.fmt.parseInt(u32, value, 10) catch {
                std.debug.print("Invalid --stress-reload value: '{s}'.\n", .{value});
                continue;
            };
            engine_stress_reload_set(count);
        } else if (std.mem.eql(u8, arg, "--cpu-cull")) {
            engine_gpu_cull_set(false);
        } else if (std.mem.eql(u8, arg, "--gpu-cull")) {
            engine_gpu_cull_set(true);
        } else if (std.mem.eql(u8, arg, "--hiz")) {
            engine_hiz_occlusion_set(true);
        } else if (std.mem.eql(u8, arg, "--vulkan-legacy")) {
            engine_vulkan_legacy_set(true);
        } else if (std.mem.startsWith(u8, arg, "--performance=")) {
            // How fast it runs, in a corner: hidden, fps or detailed. F3 changes it.
            if (!performance_overlay_set_by_name(arg["--performance=".len..])) std.debug.print("Invalid --performance value (expected hidden|fps|detailed).\n", .{});
        } else if (std.mem.startsWith(u8, arg, "--ui=")) {
            // Which of the built UIs to run: ywmaa, imgui, both separated by a comma, or none.
            engine_ui_set(arg["--ui=".len..]);
        } else if (std.mem.startsWith(u8, arg, "--assets=")) {
            // Another folder than the one beside the program, such as that of the source.
            engine_assets_folder_set(arg["--assets=".len..]);
        } else if (std.mem.startsWith(u8, arg, "--pak=")) {
            // Run strictly from a single .ypak archive (no loose assets/ files).
            engine_pak_set(arg["--pak=".len..]);
        } else if (std.mem.startsWith(u8, arg, "--project=")) {
            // What the editor in the game (F7, only with -Deditor=true) opens: a folder with a project.yproj, or that file.
            engine_project_set(arg["--project=".len..]);
        } else if (std.mem.startsWith(u8, arg, "--gpu=")) {
            const value = arg["--gpu=".len..];
            if (std.mem.eql(u8, value, "low")) {
                engine_gpu_preference_set(1);
            } else if (std.mem.eql(u8, value, "high")) {
                engine_gpu_preference_set(0);
            } else {
                std.debug.print("Invalid --gpu value: '{s}' (expected high|low).\n", .{value});
            }
        } else if (std.mem.startsWith(u8, arg, "--cubes=")) {
            const value = arg["--cubes=".len..];
            const count = std.fmt.parseInt(u32, value, 10) catch {
                std.debug.print("Invalid --cubes value: '{s}'.\n", .{value});
                continue;
            };
            engine_cube_stress_set(count);
        } else if (std.mem.startsWith(u8, arg, "--benchmark=")) {
            const value = arg["--benchmark=".len..];
            const frames = std.fmt.parseInt(u32, value, 10) catch {
                std.debug.print("Invalid --benchmark value: '{s}'.\n", .{value});
                continue;
            };
            engine_benchmark_frames_set(frames);
        } else if (std.mem.eql(u8, arg, "--no-vsync")) {
            engine_vsync_default_set(false);
        } else if (std.mem.eql(u8, arg, "--load-scene")) {
            engine_autoload_scene_set(true);
        } else if (std.mem.startsWith(u8, arg, "--meshes=")) {
            // A scene of N boxes, each its own mesh, instead of the main scene.
            const value = arg["--meshes=".len..];
            const count = std.fmt.parseInt(u32, value, 10) catch {
                std.debug.print("Invalid --meshes value: '{s}'.\n", .{value});
                continue;
            };
            engine_mesh_stress_set(count);
        } else if (std.mem.startsWith(u8, arg, "--characters=")) {
            // A scene of N animated characters instead of the main scene.
            const value = arg["--characters=".len..];
            const count = std.fmt.parseInt(u32, value, 10) catch {
                std.debug.print("Invalid --characters value: '{s}'.\n", .{value});
                continue;
            };
            engine_character_stress_set(count);
        } else if (std.mem.startsWith(u8, arg, "--lights=")) {
            // N moving point lights in the main scene.
            const value = arg["--lights=".len..];
            const count = std.fmt.parseInt(u32, value, 10) catch {
                std.debug.print("Invalid --lights value: '{s}'.\n", .{value});
                return;
            };
            engine_light_stress_set(count);
        } else if (std.mem.startsWith(u8, arg, "--character-model=")) {
            engine_character_model_set(arg["--character-model=".len..]);
        } else if (std.mem.eql(u8, arg, "--moving-camera")) {
            engine_moving_camera_set(true);
        } else if (std.mem.eql(u8, arg, "--debug-lines")) {
            engine_debug_lines_set(true);
        } else if (std.mem.eql(u8, arg, "--character-course")) {
            // Stairs, slopes and platforms, to walk through.
            engine_character_course_set(true);
        } else if (std.mem.eql(u8, arg, "--fair")) {
            // A walk past all example scenes: assets/scenes/fair.y_scene.
            engine_fair_set(1);
        } else if (std.mem.startsWith(u8, arg, "--fair=")) {
            // Starts in one of its rooms, such as --fair=3.
            const value = arg["--fair=".len..];
            engine_fair_set(std.fmt.parseInt(u32, value, 10) catch {
                std.debug.print("Invalid --fair value: '{s}'.\n", .{value});
                continue;
            });
        } else if (std.mem.startsWith(u8, arg, "--example=")) {
            // A scene of assets/scenes/examples, such as --example=lights.
            engine_example_set(arg["--example=".len..]);
        } else if (std.mem.eql(u8, arg, "--look-demo")) {
            engine_look_demo_set(true);
        } else if (std.mem.eql(u8, arg, "--flag-demo")) {
            engine_flag_demo_set(true);
        } else if (std.mem.eql(u8, arg, "--outline-demo")) {
            engine_outline_demo_set(true);
        } else if (std.mem.eql(u8, arg, "--picture-demo")) {
            engine_picture_demo_set(picture_demo_materials);
        } else if (std.mem.startsWith(u8, arg, "--picture-demo=")) {
            // The names of materials, with commas in between.
            engine_picture_demo_set(arg["--picture-demo=".len..]);
        } else if (std.mem.eql(u8, arg, "--clear-shader-cache")) {
            // As in the first start, to measure it.
            engine_shader_cache_clear_set(true);
        } else if (std.mem.startsWith(u8, arg, "--look=")) {
            // Another look for all materials that don't choose one.
            const value = arg["--look=".len..];
            if (!engine_material_look_set(value)) std.debug.print("Unknown look: '{s}' (expected pbr|toon|blinn_phong|unlit).\n", .{value});
        } else if (std.mem.eql(u8, arg, "--moving-object")) {
            engine_moving_object_set(true);
        } else if (std.mem.eql(u8, arg, "--no-shadows")) {
            engine_shadows_set(false);
        } else if (std.mem.eql(u8, arg, "--no-shadow-lag")) {
            engine_shadow_lag_set(false);
        } else if (std.mem.startsWith(u8, arg, "--foveation=")) {
            // Less detail at the edge of view in VR, 0 (off) to 3.
            const value = arg["--foveation=".len..];
            const strength = std.fmt.parseInt(u32, value, 10) catch {
                std.debug.print("Invalid --foveation value: '{s}'.\n", .{value});
                continue;
            };
            engine_xr_foveation_set(strength);
        } else if (std.mem.eql(u8, arg, "--fxaa")) {
            engine_antialiasing_set(1);
        } else if (std.mem.eql(u8, arg, "--ao")) {
            engine_ambient_occlusion_set(true);
        } else if (std.mem.eql(u8, arg, "--no-sky")) {
            engine_sky_set(false);
        } else if (std.mem.eql(u8, arg, "--no-texture-compression")) {
            engine_texture_compression_set(false);
        } else if (std.mem.startsWith(u8, arg, "--pictures=")) {
            // Saves pictures of the main scene to a folder and quits, for `zig build pictures`.
            engine_pictures_set(arg["--pictures=".len..]);
            engine_autoload_scene_set(true);
            engine_vsync_default_set(false);
            engine_ui_set("none");
        } else if (std.mem.eql(u8, arg, "--no-mdi")) {
            engine_bindless_mdi_set(false);
        } else if (std.mem.startsWith(u8, arg, "--job-threads=")) {
            const value = arg["--job-threads=".len..];
            const count = std.fmt.parseInt(i32, value, 10) catch {
                std.debug.print("Invalid --job-threads value: '{s}'.\n", .{value});
                continue;
            };
            engine_job_threads_set(count);
        } else if (std.mem.startsWith(u8, arg, "--render-thread=")) {
            const value = arg["--render-thread=".len..];
            if (std.mem.eql(u8, value, "auto")) {
                engine_render_thread_mode_set(0);
            } else if (std.mem.eql(u8, value, "on")) {
                engine_render_thread_mode_set(1);
            } else if (std.mem.eql(u8, value, "off")) {
                engine_render_thread_mode_set(2);
            } else {
                std.debug.print("Invalid --render-thread value: '{s}' (expected auto|on|off).\n", .{value});
            }
        }
    }

    // Pass the parsed backend to C
    _ = engine_main(backend);
}
