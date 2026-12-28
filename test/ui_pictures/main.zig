//! Picture tests of the UI: part of `zig build test-ui`. See "Picture tests" in docs/UISystem.md.
//!
//! Draws the screens of screens.c without a GPU or a window, and compares each with its picture in test/ui_pictures/saved.
//! The same pixels come out on every computer, so hardly anything may differ. If something does, the output folder gets
//! the new picture, and one with the saved picture, the new one and what differs next to each other.
//!
//!     zig build ui-pictures                        compares them, too
//!     zig build ui-pictures -- --update [names]    saves all pictures, or only these

const std = @import("std");
const Io = std.Io;
const Allocator = std.mem.Allocator;

extern fn stbi_load_from_memory(buffer: [*]const u8, len: c_int, x: *c_int, y: *c_int, channels: *c_int, wanted: c_int) ?[*]u8;
extern fn stbi_image_free(pixels: *anyopaque) void;

// screens.c, or that of test/editor_pictures
extern fn screens_start(text_font: [*]const u8, text_font_size: u64, icon_font: [*]const u8, icon_font_size: u64, part: u32) void;
extern fn screens_step() [*:0]const u8; // of zig build
extern fn screens_count() u32;
extern fn screens_name(index: u32) [*:0]const u8;
extern fn screens_size(index: u32, width: *u32, height: *u32) void;
extern fn screens_draw(index: u32, rgba: [*]align(8) u8) bool;

/// A pixel differs if one of its colours is further away than this, of 255. That leaves room for how another compiler
/// rounds, and for nothing else.
const pixel_tolerance = 2;
/// How many pixels of a screen may differ. A number and not a percentage: a corner has only a few.
const max_different_pixels = 4;

const Picture = struct {
    width: u32,
    height: u32,
    rgb: []u8,
};

const Difference = struct {
    count: u32 = 0,
    most: u8 = 0,
    // Around the pixels that differ. The last ones are inside.
    x0: u32 = std.math.maxInt(u32),
    y0: u32 = std.math.maxInt(u32),
    x1: u32 = 0,
    y1: u32 = 0,
};

pub fn main(init: std.process.Init) !void {
    const arena = init.arena.allocator();
    const io = init.io;
    const cwd = Io.Dir.cwd();
    const args = try init.minimal.args.toSlice(arena);
    if (args.len < 6) usage();
    const saved_dir = args[3];
    const out_dir = args[4];
    // "2/4" draws every fourth screen, from the second on, so that four of these can run at the same time.
    const slash = std.mem.indexOfScalar(u8, args[5], '/') orelse usage();
    const part = std.fmt.parseInt(u32, args[5][0..slash], 10) catch usage();
    const parts = std.fmt.parseInt(u32, args[5][slash + 1 ..], 10) catch usage();
    if (part < 1 or part > parts) usage();
    const update = args.len > 6;
    if (update and !std.mem.eql(u8, args[6], "--update")) usage();
    const update_names = if (update) args[7..] else args[6..];

    const text_font = try cwd.readFileAlloc(io, args[1], arena, .unlimited);
    const icon_font = try cwd.readFileAlloc(io, args[2], arena, .unlimited);
    screens_start(text_font.ptr, text_font.len, icon_font.ptr, icon_font.len, part);

    const count = screens_count();
    for (update_names) |wanted| {
        for (0..count) |i| {
            if (std.mem.eql(u8, wanted, std.mem.span(screens_name(@intCast(i))))) break;
        } else {
            std.debug.print("There is no screen \"{s}\". The names are in its screens.c.\n", .{wanted});
            std.process.exit(2);
        }
    }

    var failures: u32 = 0;
    const pictures = try arena.alloc(Picture, count);
    for (pictures, 0..) |*picture, i| {
        if (i % parts == part - 1) picture.* = try draw(arena, @intCast(i), &failures);
    }
    // Again, the other way round: a picture must not depend on what was drawn before.
    for (0..count) |k| {
        const i = count - 1 - k;
        if (i % parts != part - 1) continue;
        const again = try draw(arena, @intCast(i), &failures);
        if (!std.mem.eql(u8, again.rgb, pictures[i].rgb)) {
            std.debug.print("  FAILED {s}: looks different when it is drawn again\n", .{screens_name(@intCast(i))});
            failures += 1;
        }
    }
    if (update and failures > 0) {
        std.debug.print("{s}: nothing was saved.\n", .{screens_step()});
        std.process.exit(1);
    }

    try cwd.createDirPath(io, out_dir);
    var saved_count: u32 = 0;
    var drawn: u32 = 0;
    for (pictures, 0..) |picture, i| {
        if (i % parts != part - 1) continue;
        drawn += 1;
        const name = std.mem.span(screens_name(@intCast(i)));
        const saved_path = try std.fmt.allocPrint(arena, "{s}/{s}.png", .{ saved_dir, name });
        const new_path = try std.fmt.allocPrint(arena, "{s}/{s}.png", .{ out_dir, name });
        const difference_path = try std.fmt.allocPrint(arena, "{s}/{s}-difference.png", .{ out_dir, name });
        // Those of an earlier run would be misleading.
        for ([_][]const u8{ new_path, difference_path }) |path| cwd.deleteFile(io, path) catch |err| if (err != error.FileNotFound) return err;

        const saved = try pictureLoad(io, arena, saved_path);
        if (update) {
            if (!isWanted(update_names, name)) continue;
            if (saved) |old| if (old.width == picture.width and old.height == picture.height and std.mem.eql(u8, old.rgb, picture.rgb)) continue;
            try cwd.createDirPath(io, saved_dir);
            try pictureSave(io, arena, saved_path, picture);
            std.debug.print("  saved {s}\n", .{saved_path});
            saved_count += 1;
            continue;
        }
        const old = saved orelse {
            std.debug.print("  FAILED {s}: has no saved picture\n", .{name});
            try pictureSave(io, arena, new_path, picture);
            failures += 1;
            continue;
        };
        if (old.width != picture.width or old.height != picture.height) {
            std.debug.print("  FAILED {s}: is {d}x{d}, but was {d}x{d}\n", .{ name, picture.width, picture.height, old.width, old.height });
            try pictureSave(io, arena, new_path, picture);
            failures += 1;
            continue;
        }
        const difference = compare(old, picture);
        if (difference.count <= max_different_pixels) continue;
        std.debug.print("  FAILED {s}: {d} pixels differ by up to {d} of 255, between ({d}, {d}) and ({d}, {d}): {s}\n", .{
            name, difference.count, difference.most, difference.x0, difference.y0, difference.x1, difference.y1, difference_path,
        });
        try pictureSave(io, arena, new_path, picture);
        try pictureSave(io, arena, difference_path, try differenceShow(arena, old, picture));
        failures += 1;
    }

    if (update) {
        std.debug.print("{s}: {d} saved. Look at them before you commit them.\n", .{ screens_step(), saved_count });
        return;
    }
    if (part == 1) failures += try leftoversFind(io, saved_dir, count);
    if (failures > 0) {
        std.debug.print("{s}: {d} problems. In {s}, *-difference.png has the saved picture, the new one, and what differs in red.\n", .{ screens_step(), failures, out_dir });
        std.debug.print("If the change is wanted, look at them, then save them with: zig build {s} -- --update [names]\n", .{screens_step()});
        std.process.exit(1);
    }
    std.debug.print("{s}: {d} screens look as saved.\n", .{ screens_step(), drawn });
}

fn usage() noreturn {
    std.debug.print("Usage: ui_pictures <text font> <icon font> <saved pictures> <output folder> <part>/<parts> [--update [names]]\n", .{});
    std.process.exit(2);
}

fn isWanted(names: []const [:0]const u8, name: []const u8) bool {
    if (names.len == 0) return true;
    for (names) |wanted| if (std.mem.eql(u8, wanted, name)) return true;
    return false;
}

fn draw(arena: Allocator, index: u32, failures: *u32) !Picture {
    var width: u32 = 0;
    var height: u32 = 0;
    screens_size(index, &width, &height);
    const pixels = @as(usize, width) * height;
    const rgba = try arena.alignedAlloc(u8, .@"8", pixels * 4);
    if (!screens_draw(index, rgba.ptr)) {
        std.debug.print("  FAILED {s}: see above\n", .{screens_name(index)});
        failures.* += 1;
    }
    const rgb = try arena.alloc(u8, pixels * 3);
    for (0..pixels) |i| rgb[i * 3 ..][0..3].* = rgba[i * 4 ..][0..3].*;
    return .{ .width = width, .height = height, .rgb = rgb };
}

/// Saved pictures without a screen, such as after it was renamed.
fn leftoversFind(io: Io, saved_dir: []const u8, count: u32) !u32 {
    var found: u32 = 0;
    var dir = try Io.Dir.cwd().openDir(io, saved_dir, .{ .iterate = true });
    defer dir.close(io);
    var files = dir.iterate();
    while (try files.next(io)) |file| {
        const name = std.fs.path.stem(file.name);
        for (0..count) |i| {
            if (std.mem.eql(u8, name, std.mem.span(screens_name(@intCast(i))))) break;
        } else {
            std.debug.print("  FAILED {s}/{s} belongs to no screen: delete it\n", .{ saved_dir, file.name });
            found += 1;
        }
    }
    return found;
}

//START Comparing
fn pixelDifference(a: Picture, b: Picture, pixel: usize) u8 {
    var most: u8 = 0;
    for (pixel * 3..pixel * 3 + 3) |c| most = @max(most, @max(a.rgb[c], b.rgb[c]) - @min(a.rgb[c], b.rgb[c]));
    return most;
}

fn compare(a: Picture, b: Picture) Difference {
    var result: Difference = .{};
    for (0..a.height) |y| {
        for (0..a.width) |x| {
            const d = pixelDifference(a, b, y * a.width + x);
            result.most = @max(result.most, d);
            if (d <= pixel_tolerance) continue;
            result.count += 1;
            result.x0 = @min(result.x0, @as(u32, @intCast(x)));
            result.y0 = @min(result.y0, @as(u32, @intCast(y)));
            result.x1 = @max(result.x1, @as(u32, @intCast(x)));
            result.y1 = @max(result.y1, @as(u32, @intCast(y)));
        }
    }
    return result;
}

/// The saved picture, the new one, and the new one in dark grey with what differs in red, brighter where it differs more.
fn differenceShow(arena: Allocator, saved: Picture, new: Picture) !Picture {
    const gap = 8;
    const width = saved.width;
    const shown: Picture = .{ .width = width * 3 + gap * 2, .height = saved.height, .rgb = try arena.alloc(u8, @as(usize, width * 3 + gap * 2) * saved.height * 3) };
    @memset(shown.rgb, 255);
    for (0..saved.height) |y| {
        for (0..width) |x| {
            const from = y * width + x;
            const to = y * shown.width + x;
            shown.rgb[to * 3 ..][0..3].* = saved.rgb[from * 3 ..][0..3].*;
            shown.rgb[(to + width + gap) * 3 ..][0..3].* = new.rgb[from * 3 ..][0..3].*;
            const d = pixelDifference(saved, new, from);
            const c = new.rgb[from * 3 ..][0..3];
            const grey: u8 = @intCast((@as(u32, c[0]) + c[1] + c[2]) / 9);
            shown.rgb[(to + (width + gap) * 2) * 3 ..][0..3].* = if (d > pixel_tolerance) .{ 155 +| d, 0, 0 } else .{ grey, grey, grey };
        }
    }
    return shown;
}
//END Comparing

//START Files
/// Returns null if there is no such file.
fn pictureLoad(io: Io, arena: Allocator, path: []const u8) !?Picture {
    const bytes = Io.Dir.cwd().readFileAlloc(io, path, arena, .unlimited) catch |err| switch (err) {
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
    const size = @as(usize, @intCast(width)) * @as(usize, @intCast(height)) * 3;
    return .{ .width = @intCast(width), .height = @intCast(height), .rgb = try arena.dupe(u8, pixels[0..size]) };
}

fn pictureSave(io: Io, arena: Allocator, path: []const u8, picture: Picture) !void {
    // Each row is stored as the difference to the row above (filter 2), which compresses better.
    const row_size = picture.width * 3;
    const raw = try arena.alloc(u8, @as(usize, row_size + 1) * picture.height);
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
    try Io.Dir.cwd().writeFile(io, .{ .sub_path = path, .data = file.written() });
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
//END Files
