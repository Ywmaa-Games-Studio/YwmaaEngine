const std = @import("std");
const builtin = @import("builtin");
const build_options = @import("build_options");

pub extern fn engine_main(backend: RendererBackend) i32;
// Asks the engine to render in VR through OpenXR (Vulkan only), see engine/src/platform/xr/platform_xr.h
extern fn platform_xr_request() void;
extern fn engine_stress_rebuild_set(count: u32) void;
extern fn engine_stress_swap_set(count: u32) void;
extern fn engine_gpu_cull_set(enabled: bool) void;
extern fn engine_hiz_occlusion_set(enabled: bool) void;
extern fn engine_vulkan_legacy_set(enabled: bool) void;
extern fn engine_gpu_preference_set(preference: u32) void;
extern fn engine_cube_stress_set(count: u32) void;
extern fn engine_benchmark_frames_set(frames: u32) void;
extern fn engine_vsync_default_set(enabled: bool) void;
extern fn engine_bindless_mdi_set(enabled: bool) void;

// The main entry point of the application.

// Define renderer options (matches C enum)
pub const RendererBackend = enum(c_int) {
    VULKAN, // 0 (default)
    WEBGPU, // 1
    _,
};
// Web entry point
pub export fn start_web() void {
    //std.debug.print("Zig starting C engine...\n", .{});
    const backend: RendererBackend = .WEBGPU;
    _ = engine_main(backend);
}

// Android entry point, called by android_native_app_glue on its own thread.
extern fn platform_android_set_app(app: *anyopaque) void;
extern fn platform_android_get_launch_extra(name: [*:0]const u8, out_value: [*]u8, out_size: u32) bool;
fn android_main(app: *anyopaque) callconv(.c) void {
    platform_android_set_app(app);

    // Same as --renderer on desktop, passed as an Intent extra: adb shell am start ... --es renderer WEBGPU
    var backend: RendererBackend = .VULKAN;
    var value_buffer: [32]u8 = undefined;
    if (platform_android_get_launch_extra("renderer", &value_buffer, value_buffer.len)) {
        const value = std.mem.sliceTo(&value_buffer, 0);
        backend = std.meta.stringToEnum(RendererBackend, value) orelse .VULKAN;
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
        if (std.mem.startsWith(u8, arg, "--renderer=")) {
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
        } else if (std.mem.eql(u8, arg, "--gpu-cull")) {
            engine_gpu_cull_set(true);
        } else if (std.mem.eql(u8, arg, "--hiz")) {
            engine_hiz_occlusion_set(true);
        } else if (std.mem.eql(u8, arg, "--vulkan-legacy")) {
            engine_vulkan_legacy_set(true);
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
        } else if (std.mem.eql(u8, arg, "--no-mdi")) {
            engine_bindless_mdi_set(false);
        }
    }

    // Pass the parsed backend to C
    _ = engine_main(backend);
}
