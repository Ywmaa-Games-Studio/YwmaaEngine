const std = @import("std");

pub fn build(b: *std.Build) !void {
    const engine = engineFolder(b);
    const target = b.standardTargetOptions(.{});
    const library = b.addLibrary(.{
        .name = "my_game",
        .linkage = .dynamic,
        .root_module = b.createModule(.{
            .target = target,
            .optimize = b.standardOptimizeOption(.{}),
            .link_libc = true,
        }),
    });
    for ([_][]const u8{ "engine/src", "ywmaa_ui/src" }) |folder| {
        library.root_module.addIncludePath(.{ .cwd_relative = b.pathJoin(&.{ engine, folder }) });
    }
    library.root_module.addCSourceFiles(.{ .files = try cFiles(b, "src"), .flags = &.{"-DYIMPORT"} });

    // The engine's functions are in the program that loads this library. Windows wants to know which one.
    library.linker_allow_shlib_undefined = true;
    if (target.result.os.tag == .windows) {
        for ([_][]const u8{ "engine.lib", "ywmaa_ui.lib" }) |name| {
            library.root_module.addObjectFile(.{ .cwd_relative = b.pathJoin(&.{ engine, "zig-out/lib", name }) });
        }
    }
    b.installArtifact(library);
}

/// Every C file in a folder and the folders in it, so a new one needs no change here.
fn cFiles(b: *std.Build, folder: []const u8) ![]const []const u8 {
    const io = b.graph.io;
    var files: std.ArrayList([]const u8) = .empty;
    var dir = try b.root.openDir(io, folder, .{ .iterate = true });
    defer dir.close(io);
    var walker = try dir.walk(b.allocator);
    defer walker.deinit();
    b.dependOnDirectoryContents(b.path(folder));
    while (try walker.next(io)) |entry| {
        const path = b.pathJoin(&.{ folder, entry.path });
        if (entry.kind == .directory) b.dependOnDirectoryContents(b.path(path));
        if (entry.kind == .file and std.mem.endsWith(u8, path, ".c")) try files.append(b.allocator, path);
    }
    return files.items;
}

/// Where YwmaaEngine is on this computer. The editor writes it to a file when it opens the project.
fn engineFolder(b: *std.Build) []const u8 {
    if (b.option([]const u8, "engine", "The folder of YwmaaEngine")) |folder| return folder;
    const file = ".ywmaa/engine.txt";
    b.dependOnFileMetadata(b.path(file));
    const text = b.root.root_dir.handle.readFileAlloc(b.graph.io, file, b.allocator, .unlimited) catch
        std.process.fatal("Open this project in the editor once, so that it tells where the engine is. Or add -Dengine=<the folder of YwmaaEngine>.", .{});
    return std.mem.trim(u8, text, " \r\n");
}
