const std = @import("std");

pub fn build(b: *std.Build) void {
    const optimize = b.standardOptimizeOption(.{ .preferred_optimize_mode = .ReleaseSmall });
    const target = b.resolveTargetQuery(.{
        .cpu_arch = .wasm32,
        .os_tag = .freestanding,
    });
    const sdk = b.createModule(.{
        .root_source_file = b.path("../zig/ywmaa_wasm.zig"),
        .target = target,
        .optimize = optimize,
    });
    const mod = b.addExecutable(.{
        .name = "spinner_zig",
        .root_module = b.createModule(.{
            .root_source_file = b.path("src/spinner.zig"),
            .target = target,
            .optimize = optimize,
        }),
    });
    mod.entry = .disabled;
    mod.rdynamic = true;
    mod.stack_size = 32 * 1024;
    mod.initial_memory = 2 * 65536;
    mod.max_memory = 8 * 65536;
    mod.root_module.addImport("ywmaa_wasm", sdk);
    b.installArtifact(mod);
}
