//! Picture tests: `zig build pictures`. See "Picture tests" in docs/roadmap-renderer.md.
//!
//! Starts the testbed once per render mode, the first alone and then the others at the same time. It saves what the window (or headset) shows, for every kind of culling and
//! every viewpoint (testbed_lib/src/game_pictures.c). Each picture is then compared twice:
//! - with the one Vulkan drew with CPU culling, strictly: all modes have to show the same on one machine;
//! - with the saved one in test/pictures/saved, loosely, because GPUs differ slightly. This is what notices
//!   something that is missing in all modes.
//!
//! Then come changes that need new shadows, such as the sun turning. The first frame after a change has to show the same
//! as one whose shadows were certainly drawn anew, so this notices shadows that are out of date.

const std = @import("std");
const Io = std.Io;
const builtin = @import("builtin");
const Allocator = std.mem.Allocator;

extern fn stbi_load_from_memory(buffer: [*]const u8, len: c_int, x: *c_int, y: *c_int, channels: *c_int, wanted: c_int) ?[*]u8;
extern fn stbi_image_free(pixels: *anyopaque) void;

const Mode = struct {
    name: []const u8,
    args: []const []const u8,
    vr: bool = false,
};

const modes = [_]Mode{
    .{ .name = "vulkan", .args = &.{"--renderer=VULKAN"} },
    .{ .name = "vulkan-legacy", .args = &.{ "--renderer=VULKAN", "--vulkan-legacy" } },
    .{ .name = "vulkan-no-mdi", .args = &.{ "--renderer=VULKAN", "--no-mdi" } },
    .{ .name = "webgpu", .args = &.{"--renderer=WEBGPU"} },
    .{ .name = "vr", .args = &.{"--xr"}, .vr = true },
};
const viewpoints = [_][]const u8{ "inside", "outside" };
const cullings = [_][]const u8{ "cpu", "gpu", "hiz" };

/// In the order they are made, see PICTURE_CHANGE in game_pictures.c.
const Change = struct { name: []const u8, visible: bool = true };
const changes = [_]Change{
    .{ .name = "sun-turned" },
    .{ .name = "box-added" },
    .{ .name = "box-moved" },
    .{ .name = "box-hidden" },
    .{ .name = "box-shown" },
    .{ .name = "material-changed" },
    .{ .name = "box-moving" },
    .{ .name = "box-removed" },
    .{ .name = "holes-added" },
    .{ .name = "holes-filled" },
    .{ .name = "holes-removed" },
    .{ .name = "shader-added" },
    .{ .name = "shader-changed" },
    .{ .name = "shader-wrong" },
    .{ .name = "shader-removed" },
    .{ .name = "looks-added" },
    .{ .name = "looks-removed" },
    .{ .name = "flags-added" },
    .{ .name = "flags-waved" },
    .{ .name = "flags-removed" },
    .{ .name = "moved-added" },
    .{ .name = "moved-back" },
    .{ .name = "outlines-added" },
    .{ .name = "outlines-changed" },
    .{ .name = "outlines-removed" },
    .{ .name = "effects-added" },
    .{ .name = "effects-changed" },
    .{ .name = "effects-removed" },
    .{ .name = "shadows-off" },
    .{ .name = "shadows-on" },
    .{ .name = "lines-shown" },
    .{ .name = "physics-shown" },
    .{ .name = "resized", .visible = false },
    .{ .name = "rebuilt", .visible = false },
    .{ .name = "camera-moved", .visible = false },
    .{ .name = "camera-turned", .visible = false },
};
const change_cullings = cullings[0..2];

/// Pictures are compared and saved at this width. Averaging pixels also hides differences nobody would see.
const compare_width = 320;

/// How much of a picture may differ, and by how much (0 to 255) a pixel has to differ to count.
const Tolerance = struct {
    pixel: u8,
    max_percent: f64,
};
const tolerance_modes: Tolerance = .{ .pixel = 6, .max_percent = 0.05 };
const tolerance_saved: Tolerance = .{ .pixel = 16, .max_percent = 1.0 };

/// Each mode then starts in a folder of its own, made of links, which need special rights on Windows.
const is_parallel = builtin.os.tag != .windows;

/// The testbed gives up by itself before that, see LOADING_MAX_SECONDS.
const testbed_max_seconds = 330;

const Picture = struct {
    width: u32,
    height: u32,
    rgb: []u8,
};

const Difference = struct {
    percent: f64,
    max: u8,
};

/// What came out of running the testbed in a mode.
const Run = struct {
    seconds: f64 = 0,
    skipped: bool = false,
    problem: ?[]const u8 = null,
};

const Context = struct {
    io: Io,
    arena: Allocator,
    environ: *std.process.Environ.Map,
    bin_dir: []const u8,
    saved_dir: []const u8,
    out_dir: []const u8,
    update: bool,
    extra_args: []const []const u8,
    failures: u32 = 0,
    checked: u32 = 0,

    fn path(self: *const Context, comptime format: []const u8, args: anytype) ![]const u8 {
        return std.fmt.allocPrint(self.arena, format, args);
    }

    fn fail(self: *Context, comptime format: []const u8, args: anytype) void {
        self.failures += 1;
        std.debug.print("  FAILED " ++ format ++ "\n", args);
    }
};

pub fn main(init: std.process.Init) !void {
    const arena = init.arena.allocator();
    const args = try init.minimal.args.toSlice(arena);
    if (args.len < 4) {
        std.debug.print("Usage: pictures <testbed folder> <saved pictures> <output folder> [--update] [testbed arguments]\n", .{});
        std.process.exit(2);
    }
    var extra_args: std.ArrayList([]const u8) = .empty;
    var update = false;
    for (args[4..]) |arg| {
        if (std.mem.eql(u8, arg, "--update")) update = true else try extra_args.append(arena, arg);
    }

    const cwd = Io.Dir.cwd();
    try cwd.createDirPath(init.io, args[2]);
    try cwd.createDirPath(init.io, args[3]);
    var context: Context = .{
        .io = init.io,
        .arena = arena,
        .environ = init.environ_map,
        .bin_dir = try cwd.realPathFileAlloc(init.io, args[1], arena),
        .saved_dir = try cwd.realPathFileAlloc(init.io, args[2], arena),
        .out_dir = try cwd.realPathFileAlloc(init.io, args[3], arena),
        .update = update,
        .extra_args = extra_args.items,
    };

    // The first mode runs alone, because it prepares the models and textures for all if they are new.
    var runs: [modes.len]Run = @splat(.{});
    var group: Io.Group = .init;
    for (modes, &runs, 0..) |mode, *run, i| {
        if (is_parallel and i > 0) {
            try group.concurrent(init.io, runMode, .{ &context, mode, run });
        } else {
            runMode(&context, mode, run);
        }
    }
    try group.await(init.io);

    var skipped = false;
    for (modes, runs) |mode, run| {
        if (run.skipped) {
            skipped = true;
            continue;
        }
        std.debug.print("{s} ({d:.1} s)\n", .{ mode.name, run.seconds });
        if (run.problem) |problem| context.fail("{s}: {s}", .{ mode.name, problem });
        try checkMode(&context, mode);
        try checkChanges(&context, mode);
    }

    if (context.failures > 0) {
        std.debug.print("\nPICTURES: {d} of {d} checks failed. The pictures are in {s}\n", .{ context.failures, context.checked, context.out_dir });
        std.debug.print("If the change is wanted, look at them, then save them with: zig build pictures -Doptimize=ReleaseFast -- --update\n", .{});
        std.process.exit(1);
    }
    std.debug.print("\nPICTURES: {s}{s}\n", .{
        if (update) "saved" else "all the same",
        if (skipped) ", but VR was NOT checked" else "",
    });
}

/// Compares every picture of a mode, and saves the first ones with --update.
fn checkMode(context: *Context, mode: Mode) !void {
    const eyes: []const []const u8 = if (mode.vr) &.{ "_left", "_right" } else &.{""};
    for (viewpoints) |viewpoint| {
        for (eyes) |eye| {
            // VR has a size and a point of view of its own, so its pictures are compared with each other.
            const base_mode = if (mode.vr) mode.name else modes[0].name;
            const base_path = try context.path("{s}/{s}/{s}-{s}{s}.png", .{ context.out_dir, base_mode, viewpoint, cullings[0], eye });
            const saved_name = try context.path("{s}{s}{s}", .{ if (mode.vr) "vr-" else "", viewpoint, eye });
            const saved_path = try context.path("{s}/{s}.png", .{ context.saved_dir, saved_name });

            for (cullings) |culling| {
                const name = try context.path("{s}/{s}-{s}{s}", .{ mode.name, viewpoint, culling, eye });
                const picture_path = try context.path("{s}/{s}.png", .{ context.out_dir, name });
                const picture = try pictureLoad(context, picture_path) orelse {
                    context.checked += 1;
                    context.fail("{s}: the testbed didn't save this picture, see {s}/{s}/log.txt", .{ name, context.out_dir, mode.name });
                    continue;
                };

                const is_base = std.mem.eql(u8, picture_path, base_path);
                if (is_base and context.update) {
                    try pictureSave(context, saved_path, picture);
                }
                if (!is_base) {
                    if (try pictureLoad(context, base_path)) |base| {
                        try compare(context, name, picture, base, base_mode, tolerance_modes);
                    }
                }
                if (try pictureLoad(context, saved_path)) |saved| {
                    try compare(context, name, picture, saved, "saved", tolerance_saved);
                } else {
                    context.checked += 1;
                    context.fail("{s}: there is no saved picture {s}", .{ name, saved_path });
                }
            }
        }
    }
}

/// Compares the pictures of all changes. If one can't be seen, comparing it proves nothing, so that fails too.
fn checkChanges(context: *Context, mode: Mode) !void {
    const eyes: []const []const u8 = if (mode.vr) &.{ "_left", "_right" } else &.{""};
    const base_mode = if (mode.vr) mode.name else modes[0].name;
    for (eyes) |eye| {
        for (change_cullings) |culling| {
            var previous: ?Picture = try pictureLoad(context, try context.path("{s}/{s}/outside-{s}{s}.png", .{ context.out_dir, mode.name, culling, eye }));
            for (changes) |change| {
                const name = try context.path("{s}/change-{s}-{s}{s}", .{ mode.name, change.name, culling, eye });
                const redrawn_path = try context.path("{s}/{s}/change-{s}-{s}-redrawn{s}.png", .{ context.out_dir, mode.name, change.name, culling, eye });
                const base_path = try context.path("{s}/{s}/change-{s}-{s}{s}.png", .{ context.out_dir, base_mode, change.name, cullings[0], eye });
                const picture = try pictureLoad(context, try context.path("{s}/{s}.png", .{ context.out_dir, name }));
                const redrawn = try pictureLoad(context, redrawn_path);
                if (picture == null or redrawn == null) {
                    context.checked += 1;
                    context.fail("{s}: the testbed didn't save this picture, see {s}/{s}/log.txt", .{ name, context.out_dir, mode.name });
                    continue;
                }
                try compare(context, name, picture.?, redrawn.?, "redrawn", tolerance_modes);
                if (try pictureLoad(context, base_path)) |base| {
                    try compare(context, name, picture.?, base, base_mode, tolerance_modes);
                }
                if (change.visible) {
                    context.checked += 1;
                    if (previous) |before| {
                        if (differingPercent(picture.?, before, tolerance_modes.pixel) <= tolerance_modes.max_percent) {
                            context.fail("{s}: the change can't be seen", .{name});
                        }
                    }
                }
                previous = picture;
            }
        }
    }
}

fn differingPercent(a: Picture, b: Picture, pixel_tolerance: u8) f64 {
    if (a.rgb.len != b.rgb.len) return 100.0;
    var differing: u32 = 0;
    var i: usize = 0;
    while (i < a.rgb.len) : (i += 3) {
        for (i..i + 3) |c| {
            if (@max(a.rgb[c], b.rgb[c]) - @min(a.rgb[c], b.rgb[c]) > pixel_tolerance) {
                differing += 1;
                break;
            }
        }
    }
    return 100.0 * @as(f64, @floatFromInt(differing)) / @as(f64, @floatFromInt(a.width * a.height));
}

fn compare(context: *Context, name: []const u8, a: Picture, b: Picture, b_name: []const u8, tolerance: Tolerance) !void {
    context.checked += 1;
    if (a.width != b.width or a.height != b.height) {
        context.fail("{s}: is {d}x{d}, but {s} is {d}x{d} (scaled sizes)", .{ name, a.width, a.height, b_name, b.width, b.height });
        return;
    }
    // Three times brighter, so small differences can be seen.
    const shown: Picture = .{ .width = a.width, .height = a.height, .rgb = try context.arena.alloc(u8, a.rgb.len) };
    var differing: u32 = 0;
    var max: u8 = 0;
    var i: usize = 0;
    while (i < a.rgb.len) : (i += 3) {
        var pixel_max: u8 = 0;
        for (i..i + 3) |c| {
            const d = @max(a.rgb[c], b.rgb[c]) - @min(a.rgb[c], b.rgb[c]);
            shown.rgb[c] = d *| 3;
            pixel_max = @max(pixel_max, d);
        }
        if (pixel_max > tolerance.pixel) differing += 1;
        max = @max(max, pixel_max);
    }
    const percent = 100.0 * @as(f64, @floatFromInt(differing)) / @as(f64, @floatFromInt(a.width * a.height));
    if (percent > tolerance.max_percent) {
        const difference_path = try context.path("{s}/{s}-difference-{s}.png", .{ context.out_dir, name, b_name });
        try pictureSave(context, difference_path, shown);
        context.fail("{s}: {d:.2}% differs from {s}, at most by {d}", .{ name, percent, b_name, max });
    } else if (context.environ.get("PICTURES_VERBOSE") != null) {
        std.debug.print("  {s}: {d:.3}% differs from {s}, at most by {d}\n", .{ name, percent, b_name, max });
    }
}

//START Running
/// Several run at the same time, so the context isn't changed here.
fn runMode(context: *const Context, mode: Mode, run: *Run) void {
    const start = Io.Timestamp.now(context.io, .awake);
    runModeIn(context, mode, run) catch |err| {
        run.problem = @errorName(err);
    };
    run.seconds = @as(f64, @floatFromInt(start.untilNow(context.io, .awake).toMilliseconds())) / 1000.0;
}

fn runModeIn(context: *const Context, mode: Mode, run: *Run) !void {
    const cwd = Io.Dir.cwd();
    const folder = try context.path("{s}/{s}", .{ context.out_dir, mode.name });
    // Pictures of an earlier run must not count for this one.
    try cwd.deleteTree(context.io, folder);
    try cwd.createDirPath(context.io, folder);
    if (mode.vr) try runInVr(context, mode, folder, run) else try runTestbed(context, mode, folder, context.environ, run);
}

/// The testbed writes its log and a copy of the game library where it is started. So each mode gets a folder with links to
/// what they share: the assets, the prepared models and the libraries.
fn startFolderMake(context: *const Context, folder: []const u8) ![]const u8 {
    const cwd = Io.Dir.cwd();
    const start_dir = try context.path("{s}/start/bin", .{folder});
    try cwd.createDirPath(context.io, start_dir);
    try cwd.createDirPath(context.io, try context.path("{s}/.ywmaa", .{context.bin_dir}));
    for ([_][]const u8{ "assets", ".ywmaa" }) |name| {
        try Io.Dir.symLinkAbsolute(context.io, try context.path("{s}/{s}", .{ context.bin_dir, name }), try context.path("{s}/{s}", .{ start_dir, name }), .{ .is_directory = true });
    }
    const lib_dir = try std.fs.path.resolve(context.arena, &.{ context.bin_dir, "../lib" });
    try Io.Dir.symLinkAbsolute(context.io, lib_dir, try context.path("{s}/start/lib", .{folder}), .{ .is_directory = true });
    return start_dir;
}

fn runTestbed(context: *const Context, mode: Mode, folder: []const u8, environ: *const std.process.Environ.Map, run: *Run) !void {
    const start_dir = if (is_parallel) try startFolderMake(context, folder) else context.bin_dir;
    var argv: std.ArrayList([]const u8) = .empty;
    try argv.append(context.arena, try context.path("{s}/testbed{s}", .{ context.bin_dir, builtin.target.exeFileExt() }));
    try argv.append(context.arena, try context.path("--pictures={s}", .{folder}));
    try argv.appendSlice(context.arena, mode.args);
    try argv.appendSlice(context.arena, context.extra_args);

    const result = std.process.run(context.arena, context.io, .{
        .argv = argv.items,
        .cwd = .{ .path = start_dir },
        .environ_map = environ,
        .timeout = (Io.Timeout{ .duration = .{ .raw = .fromSeconds(testbed_max_seconds), .clock = .awake } }).toDeadline(context.io),
    }) catch |err| {
        run.problem = try context.path("the testbed didn't finish ({s})", .{@errorName(err)});
        return;
    };
    const log = try std.mem.concat(context.arena, u8, &.{ result.stdout, result.stderr });
    try Io.Dir.cwd().writeFile(context.io, .{ .sub_path = try context.path("{s}/log.txt", .{folder}), .data = log });
    if (!result.term.success()) {
        run.problem = try context.path("the testbed crashed ({f}), see {s}/log.txt", .{ result.term, folder });
    }
}

/// Runs the testbed in Monado's simulated headset, without showing anything.
fn runInVr(context: *const Context, mode: Mode, folder: []const u8, run: *Run) !void {
    const io = context.io;
    const cwd = Io.Dir.cwd();
    const service = try findProgram(context, "monado-service") orelse {
        std.debug.print("vr: NOT checked, because monado-service isn't in PATH (nix-shell has it).\n", .{});
        run.skipped = true;
        return;
    };
    const prefix = std.fs.path.dirname(std.fs.path.dirname(service).?).?;

    // A runtime folder of its own, so it doesn't meet other Monado services. Monado crashes if the path is long.
    var random: [4]u8 = undefined;
    io.random(&random);
    const runtime_dir = try context.path("/tmp/ypictures-{x}", .{&random});
    try cwd.createDir(io, runtime_dir, .fromMode(0o700));
    defer cwd.deleteTree(io, runtime_dir) catch {};

    var environ = try context.environ.clone(context.arena);
    // The testbed still opens a window, and that folder is where Wayland's socket is.
    if (environ.get("WAYLAND_DISPLAY")) |display| {
        if (environ.get("XDG_RUNTIME_DIR")) |dir| {
            if (!std.fs.path.isAbsolute(display)) try environ.put("WAYLAND_DISPLAY", try context.path("{s}/{s}", .{ dir, display }));
        }
    }
    try environ.put("XDG_RUNTIME_DIR", runtime_dir);
    try environ.put("XR_RUNTIME_JSON", try context.path("{s}/share/openxr/1/openxr_monado.json", .{prefix}));
    try environ.put("XRT_COMPOSITOR_NULL", "1"); // draws nothing to the screen
    try environ.put("QWERTY_ENABLE", "1"); // a headset that stays still

    const log = try cwd.createFile(io, try context.path("{s}/monado.txt", .{folder}), .{});
    defer log.close(io);
    // It quits when its input ends, so give it a pipe.
    var monado = try std.process.spawn(io, .{
        .argv = &.{service},
        .environ_map = &environ,
        .stdin = .pipe,
        .stdout = .{ .file = log },
        .stderr = .{ .file = log },
    });
    defer monado.kill(io);

    const socket = try context.path("{s}/monado_comp_ipc", .{runtime_dir});
    var waited_ms: u32 = 0;
    while (true) : (waited_ms += 50) {
        if (cwd.access(io, socket, .{})) |_| break else |_| {}
        if (waited_ms > 10_000) {
            run.problem = try context.path("Monado didn't start, see {s}/monado.txt", .{folder});
            return;
        }
        try io.sleep(.fromMilliseconds(50), .awake);
    }
    try runTestbed(context, mode, folder, &environ, run);
}

fn findProgram(context: *const Context, name: []const u8) !?[]const u8 {
    var folders = std.mem.tokenizeScalar(u8, context.environ.get("PATH") orelse return null, std.fs.path.delimiter);
    while (folders.next()) |folder| {
        const candidate = try context.path("{s}/{s}", .{ folder, name });
        return Io.Dir.cwd().realPathFileAlloc(context.io, candidate, context.arena) catch continue;
    }
    return null;
}
//END Running

//START Pictures
/// Loads a picture and makes it compare_width wide. Returns null if there is no such file.
fn pictureLoad(context: *Context, path: []const u8) !?Picture {
    const bytes = Io.Dir.cwd().readFileAlloc(context.io, path, context.arena, .unlimited) catch |err| switch (err) {
        error.FileNotFound => return null,
        else => return err,
    };
    var width: c_int = 0;
    var height: c_int = 0;
    var channels: c_int = 0;
    const pixels = stbi_load_from_memory(bytes.ptr, @intCast(bytes.len), &width, &height, &channels, 3) orelse {
        std.debug.print("{s} is not a picture.\n", .{path});
        return error.InvalidPicture;
    };
    defer stbi_image_free(pixels);
    return try pictureShrink(context.arena, pixels, @intCast(width), @intCast(height));
}

fn pictureShrink(arena: Allocator, pixels: [*]const u8, width: u32, height: u32) !Picture {
    const factor = @max(1, width / compare_width);
    const small: Picture = .{
        .width = width / factor,
        .height = height / factor,
        .rgb = try arena.alloc(u8, @as(usize, width / factor) * (height / factor) * 3),
    };
    for (0..small.height) |y| {
        for (0..small.width) |x| {
            for (0..3) |c| {
                var sum: u32 = 0;
                for (0..factor) |dy| {
                    for (0..factor) |dx| {
                        sum += pixels[((y * factor + dy) * width + x * factor + dx) * 3 + c];
                    }
                }
                const count = factor * factor;
                small.rgb[(y * small.width + x) * 3 + c] = @intCast((sum + count / 2) / count);
            }
        }
    }
    return small;
}

fn pictureSave(context: *Context, path: []const u8, picture: Picture) !void {
    const arena = context.arena;
    // Each row is stored as the difference to the row above (filter 2), which compresses better.
    const row_size = picture.width * 3;
    const raw = try arena.alloc(u8, (row_size + 1) * picture.height);
    for (0..picture.height) |y| {
        const row = raw[y * (row_size + 1) ..][0 .. row_size + 1];
        row[0] = 2;
        for (0..row_size) |i| {
            const above = if (y > 0) picture.rgb[(y - 1) * row_size + i] else 0;
            row[1 + i] = picture.rgb[y * row_size + i] -% above;
        }
    }
    var compressed: Io.Writer.Allocating = try .initCapacity(arena, raw.len);
    const window = try arena.alloc(u8, std.compress.flate.max_window_len);
    var compress: std.compress.flate.Compress = try .init(&compressed.writer, window, .zlib, .best);
    try compress.writer.writeAll(raw);
    try compress.finish();

    var file: Io.Writer.Allocating = .init(arena);
    try file.writer.writeAll("\x89PNG\r\n\x1a\n");
    var header: [13]u8 = undefined;
    std.mem.writeInt(u32, header[0..4], picture.width, .big);
    std.mem.writeInt(u32, header[4..8], picture.height, .big);
    header[8..13].* = .{ 8, 2, 0, 0, 0 }; // 8 bits per channel, RGB
    try chunkWrite(&file.writer, "IHDR", &header);
    try chunkWrite(&file.writer, "IDAT", compressed.written());
    try chunkWrite(&file.writer, "IEND", "");
    try Io.Dir.cwd().writeFile(context.io, .{ .sub_path = path, .data = file.written() });
}

fn chunkWrite(writer: *Io.Writer, kind: *const [4]u8, data: []const u8) !void {
    var crc: std.hash.Crc32 = .init();
    crc.update(kind);
    crc.update(data);
    try writer.writeInt(u32, @intCast(data.len), .big);
    try writer.writeAll(kind);
    try writer.writeAll(data);
    try writer.writeInt(u32, crc.final(), .big);
}
//END Pictures
