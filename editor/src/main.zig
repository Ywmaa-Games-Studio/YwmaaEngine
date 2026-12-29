const std = @import("std");
const builtin = @import("builtin");

extern fn engine_main(backend: RendererBackend) i32;
extern fn yengine_version_string() [*:0]const u8;
extern fn asset_cook_project(path: [*:0]const u8, target: [*:0]const u8) i32;
extern fn asset_pack_project(path: [*:0]const u8, target: [*:0]const u8, out_path: [*:0]const u8, scenes: [*]const [*:0]const u8, scene_count: u32, include_sources: bool, compress: bool) i32;
extern fn project_export_cli(
    project_path: [*:0]const u8,
    target_name: [*:0]const u8,
    output_path: [*:0]const u8,
    templates_dir: [*:0]const u8,
    program_path: [*:0]const u8,
    zig_override: [*:0]const u8,
    scenes: [*]const [*:0]const u8,
    scene_count: u32,
    pack_all_assets: bool,
    cooked_only_override: i32,
    compress_pak: bool,
    package_name: [*:0]const u8,
    app_label: [*:0]const u8,
    keep_original_override: i32,
    no_zig: bool,
    pack_only: bool,
) i32;
extern fn editor_program_set(path: [*:0]const u8) void;
extern fn run_prepare(project: [*:0]const u8, scene: [*:0]const u8, view: [*:0]const u8) i32;
extern fn run_prepare_pak(pak_path: [*:0]const u8, bundle_dir: [*:0]const u8, scene: [*:0]const u8, view: [*:0]const u8) i32;
extern fn engine_project_set(path: [*:0]const u8) void;
extern fn engine_benchmark_frames_set(frames: u32) void;
extern fn performance_overlay_set_by_name(name: [*:0]const u8) bool;
extern fn engine_vsync_default_set(enabled: bool) void;
extern fn engine_render_thread_mode_set(mode: u32) void;
extern fn engine_vulkan_legacy_set(enabled: bool) void;
extern fn engine_bindless_mdi_set(enabled: bool) void;
extern fn engine_stress_rebuild_set(count: u32) void;
extern fn engine_stress_swap_set(count: u32) void;

// As E_RENDERER_BACKEND_API.
const RendererBackend = enum(c_int) { VULKAN, WEBGPU };

const usage =
    \\ywmaa [project] [options]
    \\ywmaa run|--run <project|game.ypak|bundle_dir> [--scene <scene>] [--pak=<file.ypak>] [options]
    \\ywmaa cook [project] [--target=pc|android|quest|web|headless]
    \\ywmaa pack [project] [--target=pc|android|quest|web|headless] [--out <file.ypak>] [--scene <res://...>] [--include-sources] [--no-compress]
    \\ywmaa export [project] [--target=linux|windows|web|android|quest] [--out <path>] [--templates <dir>]
    \\             [--cooked-only|--runtime-importers] [--no-compress] [--scene <res://...>] [--all-assets]
    \\             [--package <com.x.y>] [--label <name>] [--keep-original-images] [--no-zig] [--zig <path>]
    \\
    \\  run, --run <target>          plays a project, .ypak archive, or exported bundle without the editor
    \\  --scene <scene>              starts with this scene, its ID or res:// path. Without: the project's entry scene
    \\  --pak=<file.ypak>            runs strictly from the given .ypak archive
    \\  cook                         gives new assets their IDs and cooks what changed, without a window
    \\  pack                         packs reachable cooked assets and manifests into a .ypak archive
    \\  export                       exports a runnable bundle, web zip/folder, or signed APK
    \\  project                      a folder with a project.yproj, or that file. Without: the last one
    \\  --renderer=VULKAN|WEBGPU     what the editor itself draws with. With --run: in place of the project's
    \\  --render-thread=auto|on|off  pipelined render thread mode
    \\  --benchmark=<frames>         draws this many frames and quits
    \\  --no-vsync
    \\  --performance=hidden|fps|detailed  shows how fast it runs. F3 changes it
    \\  --version, -V                prints the engine version and exits
    \\
    \\For testing, as in the testbed:
    \\  --vulkan-legacy  --no-mdi  --stress-rebuild=<times>  --stress-swap=<times>
    \\
;

pub fn main(init: std.process.Init) !u8 {
    const io = init.io;
    const allocator = init.arena.allocator();
    var chosen_backend: ?RendererBackend = null;
    var run_project: ?[:0]const u8 = null;
    var pak_override: ?[:0]const u8 = null;
    var scene: [:0]const u8 = "";
    var view: [:0]const u8 = "";
    const exe_path = try allocator.dupeSentinel(u8, try std.process.executablePathAlloc(io, allocator), 0);

    var it = try std.process.Args.Iterator.initAllocator(init.minimal.args, allocator);
    _ = it.skip();
    var is_first = true;
    while (it.next()) |arg| : (is_first = false) {
        if (is_first and std.mem.eql(u8, arg, "cook")) return cook(allocator, &it);
        if (is_first and std.mem.eql(u8, arg, "pack")) return pack(io, allocator, &it);
        if (is_first and std.mem.eql(u8, arg, "export")) return exportProject(io, allocator, exe_path, &it);
        if (is_first and std.mem.eql(u8, arg, "run")) {
            run_project = try pathResolve(io, allocator, it.next() orelse return fail(arg));
            continue;
        }
        if (std.mem.startsWith(u8, arg, "--renderer=")) {
            chosen_backend = std.meta.stringToEnum(RendererBackend, arg["--renderer=".len..]) orelse return fail(arg);
        } else if (std.mem.startsWith(u8, arg, "--benchmark=")) {
            engine_benchmark_frames_set(std.fmt.parseInt(u32, arg["--benchmark=".len..], 10) catch return fail(arg));
        } else if (std.mem.eql(u8, arg, "--run")) {
            run_project = try pathResolve(io, allocator, it.next() orelse return fail(arg));
        } else if (std.mem.startsWith(u8, arg, "--pak=")) {
            pak_override = try pathResolve(io, allocator, arg["--pak=".len..]);
        } else if (std.mem.eql(u8, arg, "--scene")) {
            scene = try allocator.dupeSentinel(u8, it.next() orelse return fail(arg), 0);
        } else if (std.mem.eql(u8, arg, "--view")) {
            // From the editor: where its own camera is, for scenes without one.
            view = try allocator.dupeSentinel(u8, it.next() orelse return fail(arg), 0);
        } else if (std.mem.eql(u8, arg, "--no-vsync")) {
            engine_vsync_default_set(false);
        } else if (std.mem.eql(u8, arg, "--vulkan-legacy")) {
            engine_vulkan_legacy_set(true);
        } else if (std.mem.eql(u8, arg, "--no-mdi")) {
            engine_bindless_mdi_set(false);
        } else if (std.mem.startsWith(u8, arg, "--performance=")) {
            if (!performance_overlay_set_by_name(try allocator.dupeSentinel(u8, arg["--performance=".len..], 0))) return fail(arg);
        } else if (std.mem.startsWith(u8, arg, "--stress-rebuild=")) {
            engine_stress_rebuild_set(std.fmt.parseInt(u32, arg["--stress-rebuild=".len..], 10) catch return fail(arg));
        } else if (std.mem.startsWith(u8, arg, "--stress-swap=")) {
            engine_stress_swap_set(std.fmt.parseInt(u32, arg["--stress-swap=".len..], 10) catch return fail(arg));
        } else if (std.mem.startsWith(u8, arg, "--render-thread=")) {
            const value = arg["--render-thread=".len..];
            if (std.mem.eql(u8, value, "auto")) {
                engine_render_thread_mode_set(0);
            } else if (std.mem.eql(u8, value, "on")) {
                engine_render_thread_mode_set(1);
            } else if (std.mem.eql(u8, value, "off")) {
                engine_render_thread_mode_set(2);
            } else {
                return fail(arg);
            }
        } else if (std.mem.eql(u8, arg, "--version") or std.mem.eql(u8, arg, "-V")) {
            std.debug.print("Ywmaa Engine {s}\n", .{std.mem.span(yengine_version_string())});
            return 0;
        } else if (std.mem.eql(u8, arg, "--help")) {
            std.debug.print("{s}", .{usage});
            return 0;
        } else if (std.mem.startsWith(u8, arg, "--")) {
            return fail(arg);
        } else {
            engine_project_set(try pathResolve(io, allocator, arg));
        }
    }

    // Asked now: after a new build, the system doesn't know the way to this program anymore.
    editor_program_set(exe_path);
    // The engine's own assets are next to the program, wherever it was started from.
    try std.process.setCurrentPath(io, try std.process.executableDirPathAlloc(io, allocator));
    var backend: RendererBackend = .VULKAN;
    if (run_project) |target| {
        // Also in release builds: a game that crashes says where.
        std.debug.attachSegfaultHandler();
        var rc: i32 = -1;
        if (pak_override) |pak_path| {
            rc = run_prepare_pak(pak_path, target, scene, view);
        } else if (std.mem.endsWith(u8, target, ".ypak")) {
            const bundle_dir = try allocator.dupeSentinel(u8, std.fs.path.dirname(target) orelse ".", 0);
            rc = run_prepare_pak(target, bundle_dir, scene, view);
        } else {
            const bundle_pak = try std.fs.path.joinZ(allocator, &.{ target, "game.ypak" });
            const proj_file = try std.fs.path.join(allocator, &.{ target, "project.yproj" });
            const has_proj = blk: {
                const f = std.Io.Dir.cwd().openFile(io, proj_file, .{}) catch break :blk false;
                f.close(io);
                break :blk true;
            };
            const has_pak = blk: {
                const f = std.Io.Dir.cwd().openFile(io, bundle_pak, .{}) catch break :blk false;
                f.close(io);
                break :blk true;
            };
            if (!has_proj and has_pak) {
                rc = run_prepare_pak(bundle_pak, target, scene, view);
            } else {
                rc = run_prepare(target, scene, view);
            }
        }
        backend = std.enums.fromInt(RendererBackend, rc) orelse return 1;
    } else if (pak_override) |pak_path| {
        std.debug.attachSegfaultHandler();
        const bundle_dir = try allocator.dupeSentinel(u8, std.fs.path.dirname(pak_path) orelse ".", 0);
        backend = std.enums.fromInt(RendererBackend, run_prepare_pak(pak_path, bundle_dir, scene, view)) orelse return 1;
    }
    return if (engine_main(chosen_backend orelse backend) == 0) 0 else 1;
}

// Before the folder changes.
fn pathResolve(io: std.Io, allocator: std.mem.Allocator, path: []const u8) ![:0]const u8 {
    const folder = try std.process.currentPathAlloc(io, allocator);
    return allocator.dupeSentinel(u8, try std.fs.path.resolve(allocator, &.{ folder, path }), 0);
}

fn cook(allocator: std.mem.Allocator, it: *std.process.Args.Iterator) !u8 {
    var project: [:0]const u8 = ".";
    var target: [:0]const u8 = "pc";
    while (it.next()) |arg| {
        if (std.mem.startsWith(u8, arg, "--target=")) {
            target = try allocator.dupeSentinel(u8, arg["--target=".len..], 0);
        } else if (std.mem.startsWith(u8, arg, "--")) {
            return fail(arg);
        } else {
            project = try allocator.dupeSentinel(u8, arg, 0);
        }
    }
    return if (asset_cook_project(project, target) == 0) 0 else 1;
}

fn pack(io: std.Io, allocator: std.mem.Allocator, it: *std.process.Args.Iterator) !u8 {
    var project: [:0]const u8 = ".";
    var target: [:0]const u8 = "pc";
    var out_path: [:0]const u8 = "";
    var include_sources = false;
    var compress = true;
    var scenes: [64][*:0]const u8 = undefined;
    var scene_count: u32 = 0;
    while (it.next()) |arg| {
        if (std.mem.startsWith(u8, arg, "--target=")) {
            target = try allocator.dupeSentinel(u8, arg["--target=".len..], 0);
        } else if (std.mem.eql(u8, arg, "--out")) {
            out_path = try pathResolve(io, allocator, it.next() orelse return fail(arg));
        } else if (std.mem.eql(u8, arg, "--scene")) {
            if (scene_count < scenes.len) {
                scenes[scene_count] = (try allocator.dupeSentinel(u8, it.next() orelse return fail(arg), 0)).ptr;
                scene_count += 1;
            }
        } else if (std.mem.eql(u8, arg, "--include-sources")) {
            include_sources = true;
        } else if (std.mem.eql(u8, arg, "--no-compress")) {
            compress = false;
        } else if (std.mem.startsWith(u8, arg, "--")) {
            return fail(arg);
        } else {
            project = try pathResolve(io, allocator, arg);
        }
    }
    return if (asset_pack_project(project, target, out_path, &scenes, scene_count, include_sources, compress) == 0) 0 else 1;
}

fn exportProject(io: std.Io, allocator: std.mem.Allocator, exe_path: [:0]const u8, it: *std.process.Args.Iterator) !u8 {
    var project: [:0]const u8 = try pathResolve(io, allocator, ".");
    var target: [:0]const u8 = "linux";
    var out_path: [:0]const u8 = "";
    var templates_dir: [:0]const u8 = "";
    var zig_override: [:0]const u8 = "";
    var package_name: [:0]const u8 = "";
    var app_label: [:0]const u8 = "";
    var pack_all = false;
    var cooked_only_override: i32 = -1;
    var keep_original_override: i32 = -1;
    var compress = true;
    var no_zig = false;
    var pack_only = false;
    var scenes: [64][*:0]const u8 = undefined;
    var scene_count: u32 = 0;

    while (it.next()) |arg| {
        if (std.mem.startsWith(u8, arg, "--target=")) {
            target = try allocator.dupeSentinel(u8, arg["--target=".len..], 0);
        } else if (std.mem.eql(u8, arg, "--out")) {
            out_path = try pathResolve(io, allocator, it.next() orelse return fail(arg));
        } else if (std.mem.eql(u8, arg, "--templates")) {
            templates_dir = try pathResolve(io, allocator, it.next() orelse return fail(arg));
        } else if (std.mem.eql(u8, arg, "--zig")) {
            zig_override = try pathResolve(io, allocator, it.next() orelse return fail(arg));
        } else if (std.mem.eql(u8, arg, "--package")) {
            package_name = try allocator.dupeSentinel(u8, it.next() orelse return fail(arg), 0);
        } else if (std.mem.eql(u8, arg, "--label")) {
            app_label = try allocator.dupeSentinel(u8, it.next() orelse return fail(arg), 0);
        } else if (std.mem.eql(u8, arg, "--scene")) {
            if (scene_count < scenes.len) {
                scenes[scene_count] = (try allocator.dupeSentinel(u8, it.next() orelse return fail(arg), 0)).ptr;
                scene_count += 1;
            }
        } else if (std.mem.eql(u8, arg, "--all-assets")) {
            pack_all = true;
        } else if (std.mem.eql(u8, arg, "--cooked-only")) {
            cooked_only_override = 1;
        } else if (std.mem.eql(u8, arg, "--runtime-importers")) {
            cooked_only_override = 0;
        } else if (std.mem.eql(u8, arg, "--keep-original-images")) {
            keep_original_override = 1;
        } else if (std.mem.eql(u8, arg, "--no-compress")) {
            compress = false;
        } else if (std.mem.eql(u8, arg, "--no-zig")) {
            no_zig = true;
        } else if (std.mem.eql(u8, arg, "--pack-only")) {
            pack_only = true;
        } else if (std.mem.startsWith(u8, arg, "--")) {
            return fail(arg);
        } else {
            project = try pathResolve(io, allocator, arg);
        }
    }
    return if (project_export_cli(
        project,
        target,
        out_path,
        templates_dir,
        exe_path,
        zig_override,
        &scenes,
        scene_count,
        pack_all,
        cooked_only_override,
        compress,
        package_name,
        app_label,
        keep_original_override,
        no_zig,
        pack_only,
    ) == 0) 0 else 1;
}

fn fail(arg: []const u8) u8 {
    std.debug.print("'{s}' isn't an option.\n\n{s}", .{ arg, usage });
    return 2;
}
