// BUILD.zig
//   by Youssef Abdelkareem (ywmaa)
//
// Created:
//   2025.04.14 -20:32
// Last edited:
//   2025.06.02 -05:01
// Auto updated?
//   Yes
//
// Description:
//   Build Script
//

const std = @import("std");
const builtin = @import("builtin");
const android = @import("android");
const zon = @import("build.zig.zon");

fn addEngineVersion(module: *std.Build.Module, version_dir: std.Build.LazyPath) void {
    module.addIncludePath(version_dir);
    module.addCMacro("YVERSION_HAS_BUILD_HEADER", "1");
}

pub fn build(b: *std.Build) !void {
    const io = b.graph.io;
    const exe_name: []const u8 = "testbed";
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});
    const is_web = target.result.os.tag == .emscripten;
    if (is_web) {
        std.debug.print("Building for the web...\n", .{});
    }
    // Web only: build standalone export template (template/src/) instead of testbed.
    const is_template = b.option(bool, "template", "Web: build standalone export template instead of testbed") orelse false;
    // Android is built for one ABI at a time, e.g. -Dtarget=aarch64-linux-android
    const is_android = target.result.abi.isAndroid();
    // Android only: an APK for standalone VR headsets (Meta Quest, ...) which always runs in OpenXR.
    // On desktop, XR is chosen at runtime instead (--xr).
    const openxr = b.option(bool, "openxr", "Android: build for standalone OpenXR headsets (Meta Quest, ...)") orelse false;
    // Android only: Vulkan validation layer to package, for debugging GPU errors on device.
    // Prebuilt ones: https://github.com/KhronosGroup/Vulkan-ValidationLayers/releases (android-binaries)
    const android_validation_layer = b.option([]const u8, "android-validation-layer", "Android: path to a libVkLayer_khronos_validation.so to package (enables Vulkan validation in Debug builds)");
    // Android only: renderer `zig build run` launches with (VULKAN/WEBGPU), passed as an Intent extra.
    const android_renderer = b.option([]const u8, "android-renderer", "Android: renderer to launch with on `zig build run` (VULKAN/WEBGPU)");
    // Which UIs to build (docs/UISystem.md, section 9). A program built without one can't use its functions directly.
    const ui_option = b.option([]const u8, "ui", "UIs to build, separated by commas: ywmaa (the engine's own), imgui (Dear ImGui), or none [default: ywmaa]") orelse "ywmaa";
    var ui_ywmaa = false;
    var ui_imgui = false;
    var ui_names = std.mem.tokenizeScalar(u8, ui_option, ',');
    while (ui_names.next()) |name| {
        if (std.mem.eql(u8, name, "ywmaa")) {
            ui_ywmaa = true;
        } else if (std.mem.eql(u8, name, "imgui")) {
            ui_imgui = true;
        } else if (!std.mem.eql(u8, name, "none")) {
            std.debug.panic("-Dui: unknown UI '{s}'. Use ywmaa, imgui, both separated by a comma, or none.", .{name});
        }
    }
    // Files under assets/ that only the UIs left out would use, by the end of their names.
    var unused_assets = std.array_list.Managed([]const u8).init(b.allocator);
    if (!ui_ywmaa) try unused_assets.appendSlice(&.{ "shader.builtin.uibox.shadercfg", "uibox_shader.wgsl" });
    if (!ui_imgui) try unused_assets.appendSlice(&.{ "shader.builtin.uimesh.shadercfg", "uimesh_shader.wgsl" });
    if (!ui_ywmaa and !ui_imgui) try unused_assets.appendSlice(&.{ "shader.builtin.uipanel.shadercfg", "uipanel_shader.wgsl", ".fontcfg", ".ttf", ".ttc", ".fnt" });
    if (is_android or is_web) {
        // Apps have the list that addAssetIndex makes of them.
        try unused_assets.appendSlice(&.{ ".import", ".yignore" });
    } else {
        // The file with the ID goes with its asset.
        for (0..unused_assets.items.len) |i| try unused_assets.append(b.fmt("{s}.import", .{unused_assets.items[i]}));
    }

    // Programs without importers get none of the sources: all that they need of them is in assets/cooked (addAppAssets).
    const runtime_importers = b.option(bool, "runtime-importers", "Programs can load models and pictures that aren't cooked (.glb, .gltf, .obj, .png, .jpg, .tga, .bmp). Without, they are smaller and get only cooked files [default: true]") orelse true;
    if (!runtime_importers) {
        try unused_assets.appendSlice(&.{ ".glb", ".gltf", ".bin", ".obj", ".mtl", ".png", ".jpg", ".tga", ".bmp" });
        if (!is_android and !is_web) try unused_assets.appendSlice(&.{ ".import", ".yignore" });
    }

    // Screen readers on desktop: prebuilt, see engine/thirdparty/accesskit/README.md. Other platforms build without it.
    const wants_accessibility = b.option(bool, "accessibility", "Screen readers on Linux (glibc) and Windows (x86_64), through AccessKit [default: true, false with -Dui=none]") orelse (ui_ywmaa or ui_imgui);
    const accesskit_file: ?[]const u8 = if (!wants_accessibility or is_android or target.result.cpu.arch != .x86_64) null else switch (target.result.os.tag) {
        // Built for glibc. Zig means musl by x86_64-linux when it cross-compiles, such as from Windows.
        .linux => if (target.result.abi.isMusl()) null else "engine/thirdparty/accesskit/bin/linux-x86_64/accesskit.o",
        .windows => "engine/thirdparty/accesskit/bin/windows-x86_64/libaccesskit.a",
        else => null,
    };

    // 3D physics (docs/roadmap-physics.md).
    const physics_option = b.option(enum { jolt, none }, "physics", "3D physics: jolt, or none to leave it out [default: jolt]") orelse .jolt;
    const physics_deterministic = b.option(bool, "physics-deterministic", "Cross-platform deterministic Jolt physics (disables FMA/fp-contract) [default: true]") orelse true;

    if (is_android) {
        std.debug.print("Building for Android...\n", .{});
    }

    const AudioBackend = enum { miniaudio, none };
    const audio = b.option(AudioBackend, "audio", "What plays sound: miniaudio, or none, which can still mix into memory [default: miniaudio]") orelse .miniaudio;

    // Networking (docs/roadmap-networking.md). Automatically off on freestanding targets.
    const net_enabled = b.option(bool, "net", "Networking subsystem: true, or false to compile it out completely [default: true, false on freestanding]") orelse (target.result.os.tag != .freestanding);
    // Optional native WebRTC DataChannel plugin (libdatachannel). Off by default so native builds stay lean.
    const webrtc_enabled = b.option(bool, "webrtc", "Native WebRTC DataChannel plugin (libdatachannel): true or false [default: false]") orelse false;
    const webrtc_native = net_enabled and webrtc_enabled and !is_web;

    // WebAssembly scripting backend (docs/roadmap-scripting.md): WAMR on native/Android/Quest,
    // native browser WebAssembly API on Web. Automatically off on freestanding targets.
    const script_wasm_enabled = b.option(bool, "script-wasm", "WebAssembly scripting backend (WAMR on native/Android/Quest, browser WebAssembly on Web) [default: true, false on freestanding]") orelse (target.result.os.tag != .freestanding);
    const script_wasm_native = script_wasm_enabled and !is_web;

    // Optional YScript language backend (docs/roadmap-scripting.md): arena Recursive Descent + Pratt parser,
    // lossless AST + canonical formatter, flat CFG YSCRIPT_IR, and register bytecode VM.
    // Automatically off on freestanding targets.
    const script_yscript_enabled = b.option(bool, "script-yscript", "YScript scripting language backend (AST, IR, register bytecode VM) [default: true, false on freestanding]") orelse (target.result.os.tag != .freestanding);
    // Live bi-directional visual scripting graph bridge and editor panel (docs/roadmap-scripting.md).
    const script_graph_option = b.option(bool, "script-graph", "Live bi-directional visual scripting graph bridge and editor panel [default: true when -Dscript-yscript=true, false on freestanding]") orelse (script_yscript_enabled and target.result.os.tag != .freestanding);
    const script_graph_enabled = script_graph_option and script_yscript_enabled;

    // Single source of truth: read semantic version from build.zig.zon.
    const version_str: []const u8 = zon.version;
    const semver = std.SemanticVersion.parse(version_str) catch @panic("Invalid semver in build.zig.zon");
    const pre_str: []const u8 = semver.pre orelse "";

    // Generate yversion_build.h (included by engine/src/core/version.h when YVERSION_HAS_BUILD_HEADER=1).
    const wf = b.addWriteFiles();
    _ = wf.add("yversion_build.h", try std.fmt.allocPrint(b.allocator,
        \\#pragma once
        \\
        \\#define YVERSION_MAJOR {d}
        \\#define YVERSION_MINOR {d}
        \\#define YVERSION_PATCH {d}
        \\#define YVERSION_PRERELEASE "{s}"
        \\#define YVERSION "{s}"
        \\
    , .{ semver.major, semver.minor, semver.patch, pre_str, version_str }));

    // Print it in the build output
    std.log.info("Engine version: {s}", .{version_str});

    // If building with Android, initialize the tools / build
    const asset_tool = addAssetTool(b);
    const android_apk: ?*android.Apk = blk: {
        if (!is_android) {
            break :blk null;
        }
        // Uses $ANDROID_HOME (or $ANDROID_SDK_ROOT), the versions below must be installed there.
        const android_sdk = android.Sdk.create(b, .{});
        const apk = android_sdk.createApk(.{
            .name = if (openxr) "YwmaaEngineXR" else "YwmaaEngine",
            .api_level = .android15,
            .build_tools_version = "35.0.0",
            .ndk_version = "28.0.13004108",
        });

        const key_store_file = android_sdk.createKeyStore(.example);
        apk.setKeyStore(key_store_file);
        apk.setAndroidManifest(b.path(if (openxr) "android/AndroidManifest.openxr.xml" else "android/AndroidManifest.xml"));
        if (openxr) {
            // The Khronos OpenXR loader, it finds the headset's runtime. Loaded at runtime by the engine.
            switch (target.result.cpu.arch) {
                .aarch64 => apk.addLibraryFile(.arm64_v8a, b.path("engine/thirdparty/openxr/android/arm64-v8a/libopenxr_loader.so")),
                .arm => apk.addLibraryFile(.armeabi_v7a, b.path("engine/thirdparty/openxr/android/armeabi-v7a/libopenxr_loader.so")),
                .x86_64 => apk.addLibraryFile(.x86_64, b.path("engine/thirdparty/openxr/android/x86_64/libopenxr_loader.so")),
                else => std.debug.print("No OpenXR loader for this Android target, XR won't be available.\n", .{}),
            }
        }
        apk.addResourceDirectory(b.path("android/res"));
        // The on-screen keyboard, see platform_android_text.c.
        apk.addJavaSourceFile(.{ .file = b.path("android/src/TextInput.java") });
        // See platform_android_vibration.c.
        apk.addJavaSourceFile(.{ .file = b.path("android/src/Vibration.java") });
        // See platform_gamepad_android.c.
        apk.addJavaSourceFile(.{ .file = b.path("android/src/Gamepads.java") });
        // See shell_android.c.
        apk.addJavaSourceFile(.{ .file = b.path("android/src/FileDialogs.java") });
        if (android_validation_layer) |layer_path| {
            switch (target.result.cpu.arch) {
                .aarch64 => apk.addLibraryFile(.arm64_v8a, .{ .cwd_relative = layer_path }),
                .arm => apk.addLibraryFile(.armeabi_v7a, .{ .cwd_relative = layer_path }),
                .x86_64 => apk.addLibraryFile(.x86_64, .{ .cwd_relative = layer_path }),
                else => {},
            }
        }

        // Assets are packed into the APK, then extracted to internal storage on first launch.
        // The manifest lists them, since Android can't enumerate APK asset subdirectories.
        const apk_assets = b.addWriteFiles();
        _ = apk_assets.addCopyDirectory(b.path("assets"), "", .{ .exclude_extensions = unused_assets.items });
        apk.addAssetDirectory(apk_assets.getDirectory());
        const manifest = try generateAssetManifest(b, io, "assets", version_str, unused_assets.items);
        const manifest_file = b.addWriteFiles().add("asset_manifest.txt", manifest);
        apk.addAssetDirectory(try addAppAssets(b, io, asset_tool, if (openxr) "quest" else "android", runtime_importers, manifest_file));

        break :blk apk;
    };

    const is_debug = optimize == .debug;

    var engine_flags = std.array_list.Managed([]const u8).init(b.allocator);
    defer engine_flags.deinit();

    try engine_flags.append("-DYEXPORT");
    if (is_debug) {
        try engine_flags.append("-D_DEBUG");
    }
    try engine_flags.append("-Wall");
    try engine_flags.append("-Wpedantic");
    try engine_flags.append("-Werror");
    try engine_flags.append("-Wno-gnu");
    try engine_flags.append("-Wno-missing-braces");
    try engine_flags.append("-ffp-contract=off");
    if (is_web) {
        try engine_flags.append("-fno-sanitize=undefined");
    }
    if (accesskit_file != null) try engine_flags.append("-DYACCESSKIT");
    if (is_android and openxr) try engine_flags.append("-DYASSET_TARGET_QUEST");
    if (audio == .miniaudio) try engine_flags.append("-DYAUDIO_MINIAUDIO");
    const editor_in_game = b.option(bool, "editor", "The editor inside the testbed, next to the running game (F7)") orelse false;
    if (editor_in_game and !ui_ywmaa) std.debug.panic("-Deditor=true needs the ywmaa UI.", .{});
    if (editor_in_game) try engine_flags.append("-DYEDITOR");
    if (!runtime_importers) try engine_flags.append("-DYASSETS_COOKED_ONLY");
    // For people in the editor, which phones, headsets and browsers don't have (YHELP in core/yreflect.h).
    const help_texts = b.option(bool, "help-texts", "Descriptions of components and their properties are in the program, for the editor [default: true on desktop and with -Deditor=true, otherwise false]") orelse (editor_in_game or !(is_android or is_web or target.result.os.tag == .freestanding));
    if (!help_texts) try engine_flags.append("-DYHELP_TEXTS_OFF");
    const use_malloc = b.option(bool, "malloc", "Every allocation of the engine from malloc, for tools like Valgrind") orelse false;
    if (use_malloc) try engine_flags.append("-DYMEMORY_MALLOC");
    var testbed_flags = std.array_list.Managed([]const u8).init(b.allocator);
    try testbed_flags.append("-DYIMPORT");
    if (is_debug) {
        try testbed_flags.append("-D_DEBUG");
    }
    if (audio == .miniaudio) try testbed_flags.append("-DYAUDIO_MINIAUDIO");
    // Tells the program which UIs it may call directly.
    if (ui_ywmaa) {
        try engine_flags.append("-DYUI_YWMAA");
        try testbed_flags.append("-DYUI_YWMAA");
    }
    if (ui_imgui) {
        try engine_flags.append("-DYUI_IMGUI");
        try testbed_flags.append("-DYUI_IMGUI");
    }
    if (physics_option == .none) {
        try engine_flags.append("-DYPHYSICS_NONE");
        try testbed_flags.append("-DYPHYSICS_NONE");
    }
    if (!net_enabled) {
        try engine_flags.append("-DYNET_DISABLED");
        try testbed_flags.append("-DYNET_DISABLED");
    }
    if (webrtc_native) {
        try engine_flags.append("-DYNET_WEBRTC_NATIVE=1");
        try testbed_flags.append("-DYNET_WEBRTC_NATIVE=1");
    }
    if (script_wasm_enabled) {
        try engine_flags.append("-DYSCRIPT_WASM_ENABLED=1");
        try testbed_flags.append("-DYSCRIPT_WASM_ENABLED=1");
    }
    if (script_yscript_enabled) {
        try engine_flags.append("-DYSCRIPT_YSCRIPT_ENABLED=1");
        try testbed_flags.append("-DYSCRIPT_YSCRIPT_ENABLED=1");
    }
    if (script_graph_enabled) {
        try engine_flags.append("-DYSCRIPT_GRAPH_ENABLED=1");
        try testbed_flags.append("-DYSCRIPT_GRAPH_ENABLED=1");
    }
    if (!help_texts) try testbed_flags.append("-DYHELP_TEXTS_OFF");
    // Engine Flag -DYEXPORT
    // Testbed Flag -DYIMPORT

    // The UI as a static library that doesn't need the engine (docs/UISystem.md, section 3).
    const assets_step = b.step("assets", "Give new files in assets/ their IDs, and cook the models and textures that changed (-- --target=pc). A copied file gets a new ID with -- --new-id <file>");
    const assets_run = b.addRunArtifact(asset_tool);
    assets_run.addArg("assets");
    assets_run.setCwd(b.path("."));
    assets_run.addPassthruArgs();
    assets_run.has_side_effects = true;
    assets_step.dependOn(&assets_run.step);

    const ui_library_step = b.step("ui-library", "Build the UI as a static library that doesn't need the engine");
    const ui_capacities = b.option([]const u8, "ui-capacities", "Only for ui-library: a header with shorter lists, such as ui/ui_capacities_small.h");
    const ui_library = try addUiLibrary(b, io, .static, target, optimize, engine_flags.items, ui_capacities);
    ui_library_step.dependOn(&b.addInstallArtifact(ui_library, .{}).step);

    // Standalone memory library (TLSF, YHEAP, lockless ymemory, linear/pool/freelist, darray).
    const memory_library_step = b.step("memory-library", "Build the standalone memory library (lockless on freestanding targets)");
    const memory_library = addMemoryLibrary(b, target, optimize, engine_flags.items);
    memory_library_step.dependOn(&b.addInstallArtifact(memory_library, .{}).step);

    // Language files: checked against each other and the code, or written as C files (docs/UISystem.md, section 13).
    const language_tool = addLanguageTool(b);
    const language_step = b.step("language", "Check the language files, or write one as a C file (-- <file.lang> --name <name> -o <file.c>)");
    const language_check = try addLanguageCheck(b, io, language_tool);
    language_step.dependOn(language_check);
    const language_run = b.addRunArtifact(language_tool); // without arguments it does nothing
    language_run.addPassthruArgs();
    language_run.has_side_effects = true;
    language_step.dependOn(&language_run.step);

    // Fonts inside a program: zig build ui-font -- <font> --size 18 --characters latin,arabic --name my_font -o my_font.c
    const ui_font_step = b.step("ui-font", "Write a font at one size as a C file, for programs without files (-- --help)");
    const ui_font_run = b.addRunArtifact(try addUiFontTool(b, io));
    ui_font_run.setCwd(b.path("."));
    ui_font_run.addPassthruArgs();
    ui_font_run.has_side_effects = true; // it writes where it is told to
    ui_font_step.dependOn(&ui_font_run.step);
    // The settings panel as on a small device, without a GPU: ywmaa_ui/tools/ui_window.c.
    const ui_window_step = b.step("ui-window", "Show a panel as a small device would, painted without a GPU (Linux)");
    if (target.result.os.tag == .linux and !target.result.abi.isAndroid()) {
        const small = "ui/ui_capacities_small.h";
        const window = b.addExecutable(.{
            .name = "ui_window",
            .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
        });
        for ([_][]const u8{ "engine/src", "ywmaa_ui/src", "ywmaa_ui/standalone", "engine/thirdparty/linuxbsd_headers" }) |path| window.root_module.addIncludePath(b.path(path));
        const window_flags = &.{ "-DYIMPORT", "-DUI_CAPACITIES=\"" ++ small ++ "\"" };
        window.root_module.addCSourceFile(.{ .file = b.path("ywmaa_ui/tools/ui_window.c"), .flags = window_flags });
        window.root_module.addCSourceFile(.{ .file = addUiTestFont(b, try addUiFontTool(b, io)), .flags = window_flags });
        window.root_module.linkLibrary(try addUiLibrary(b, io, .static, target, optimize, &.{"-DYEXPORT"}, small));
        ui_window_step.dependOn(&b.addRunArtifact(window).step);
    }
    if (target.result.os.tag == .freestanding) {
        // Zig has no C library for microcontrollers.
        const c_headers = b.option([]const []const u8, "c-headers", "Without an operating system: folder(s) with the C library's headers, such as newlib's");
        if (c_headers) |paths| {
            for (paths) |path| {
                ui_library.root_module.addSystemIncludePath(.{ .cwd_relative = path });
                memory_library.root_module.addSystemIncludePath(.{ .cwd_relative = path });
            }
        }
        return; // the engine can't be built for it
    }

    const libengine = if (is_web) blk: {
        var web_target = target.query;
        const wasm_features = std.Target.wasm.featureSet(&.{ .atomics, .bulk_memory });
        web_target.cpu_features_add = wasm_features;

        break :blk b.addLibrary(.{
            .name = "engine",
            .linkage = .static,
            .root_module = b.createModule(.{
                .target = b.resolveTargetQuery(web_target),
                .optimize = optimize,
                .root_source_file = b.path(if (is_template) "template/src/main.zig" else "testbed/src/main.zig"),
                .link_libc = true,
                .sanitize_c = .off, // disable UBSan for emscripten
            }),
        });
    } else b.addLibrary(.{
        .name = "engine",
        .linkage = .dynamic, // make it a shared library
        .root_module = b.createModule(.{
            .target = target,
            .optimize = optimize,
            .link_libc = true,
        }),
    });
    addEngineVersion(libengine.root_module, wf.getDirectory());
    libengine.root_module.addIncludePath(.{ .cwd_relative = "engine/src" });
    libengine.root_module.addIncludePath(.{ .cwd_relative = "engine/thirdparty/openxr/include" });
    if (target.result.os.tag == .linux) {
        libengine.root_module.addIncludePath(.{ .cwd_relative = "engine/thirdparty/linuxbsd_headers" });
        libengine.root_module.addIncludePath(.{ .cwd_relative = "engine/thirdparty/linuxbsd_headers/wayland" });
    }
    // Search for all C files in `src` and add them
    {
        const cwd = std.Io.Dir.cwd();
        var dir = try cwd.openDir(io, "engine/src", .{ .iterate = true });
        defer dir.close(io);
        var walker = try dir.walk(b.allocator);
        defer walker.deinit();

        const allowed_exts = [_][]const u8{ ".c", ".m" };
        // Zig adds an argument for the sanitizer on Windows, which is unused without it.
        const optimized_flags = try std.mem.concat(b.allocator, []const u8, &.{ engine_flags.items, if (is_debug) &.{ "-O2", "-fno-sanitize=undefined", "-Wno-unused-command-line-argument" } else &.{} });
        // Zig 0.17 caches the configure phase: declare walked directories so added or removed files rerun it.
        b.dependOnDirectoryContents(.{ .cwd_relative = "engine/src" });
        while (try walker.next(io)) |entry| {
            if (entry.kind == .directory) b.dependOnDirectoryContents(.{ .cwd_relative = b.pathJoin(&.{ "engine/src", entry.path }) });
            const ext = std.fs.path.extension(entry.basename);
            const include_file = for (allowed_exts) |e| {
                if (std.mem.eql(u8, ext, e)) break true;
            } else false;
            // Built with flags of its own, below.
            if (std.mem.eql(u8, entry.basename, "miniaudio.c") or std.mem.eql(u8, entry.basename, "stb_vorbis.c") or std.mem.eql(u8, entry.basename, "monocypher.c")) continue;
            if (!script_yscript_enabled and std.mem.eql(u8, entry.basename, "yscript_ir.c")) continue;
            if (!runtime_importers and isImporterFile(entry.path, is_web)) continue;
            if (include_file) {
                std.debug.print("Engine: Found {s} file to compile: '{s}'. path: '{s}'\n", .{ ext, entry.basename, entry.path });
                // Optimized in Debug too, as Sponza's textures take more than 5 minutes otherwise.
                const is_slow_in_debug = std.mem.eql(u8, entry.basename, "texture_compress.c");
                libengine.root_module.addCSourceFile(.{ .file = b.path(b.pathJoin(&.{ "engine/src", entry.path })), .flags = if (is_slow_in_debug) optimized_flags else engine_flags.items });
            }
        }
    }
    if (audio == .miniaudio) addMiniaudio(b, libengine.root_module);
    if (net_enabled) {
        addMonocypher(b, libengine.root_module);
        if (!is_web) {
            libengine.root_module.addIncludePath(b.path("engine/thirdparty/mbedtls"));
            libengine.root_module.addIncludePath(b.path("engine/thirdparty/mbedtls/include"));
            libengine.root_module.addIncludePath(b.path("engine/thirdparty/mbedtls/library"));
            libengine.root_module.addCMacro("MBEDTLS_USER_CONFIG_FILE", "\"ywmaa_mbedtls_config.h\"");
            libengine.root_module.linkLibrary(try addMbedTls(b, io, target, optimize, false));
        }
    }
    if (target.result.os.tag == .macos) {
        libengine.root_module.linkFramework("Foundation", .{});
        libengine.root_module.linkFramework("Cocoa", .{});
        libengine.root_module.linkFramework("QuartzCore", .{});
    }
    if (target.result.os.tag == .windows) {
        libengine.root_module.linkSystemLibrary("gdi32", .{});  // GetDeviceCaps
        libengine.root_module.linkSystemLibrary("imm32", .{});  // input methods
        libengine.root_module.linkSystemLibrary("ole32", .{});  // file dialogs
        libengine.root_module.linkSystemLibrary("shell32", .{});
        libengine.root_module.linkSystemLibrary("api-ms-win-core-synch-l1-2-0", .{});  // WaitOnAddress / WakeByAddress*
        if (net_enabled) {
            libengine.root_module.linkSystemLibrary("ws2_32", .{});  // Winsock2 UDP/TCP sockets
            libengine.root_module.linkSystemLibrary("bcrypt", .{});  // BCryptGenRandom CSPRNG
            libengine.root_module.linkSystemLibrary("crypt32", .{});  // Windows ROOT certificate store
        }
    }
    if (accesskit_file) |file| {
        libengine.root_module.addIncludePath(b.path("engine/thirdparty/accesskit/include"));
        libengine.root_module.addObjectFile(b.path(file));
        libengine.root_module.linkSystemLibrary("unwind", .{});  // it is Rust
        if (target.result.os.tag == .windows) {
            for ([_][]const u8{ "ntdll", "userenv", "ws2_32", "bcrypt", "ole32", "oleaut32", "uiautomationcore", "api-ms-win-core-synch-l1-2-0" }) |name| {
                libengine.root_module.linkSystemLibrary(name, .{});
            }
        }
    }
    // The NDK's android_native_app_glue, compiled into the testbed below and used by the engine's platform layer.
    const native_app_glue_dir: ?std.Build.LazyPath = if (android_apk) |apk|
        .{ .cwd_relative = b.pathJoin(&.{ apk.ndk.path, "sources", "android", "native_app_glue" }) }
    else
        null;
    if (native_app_glue_dir) |glue_dir| {
        libengine.root_module.addSystemIncludePath(glue_dir);
        libengine.root_module.linkSystemLibrary("android", .{});
        libengine.root_module.linkSystemLibrary("log", .{});
    }
    if (!is_web) {
        libengine.root_module.addRPathSpecial("$ORIGIN");
        libengine.root_module.addRPathSpecial("$ORIGIN/lib");
        libengine.root_module.addRPathSpecial("$ORIGIN/../lib");
        libengine.root_module.addRPathSpecial(".");
    }

    // On Android, NativeActivity loads the testbed as libtestbed.so (see android.app.lib_name in AndroidManifest.xml).
    var exe: *std.Build.Step.Compile = if (is_android) b.addLibrary(.{
        .name = exe_name,
        .linkage = .dynamic, // make it a shared library
        .root_module = b.createModule(.{
            .root_source_file = b.path("testbed/src/main.zig"),
            .target = target,
            .optimize = optimize,
            .link_libc = true,
        }),
    }) else b.addExecutable(.{
        .name = exe_name,
        .root_module = b.createModule(.{
            .root_source_file = b.path("testbed/src/main.zig"),
            .target = target,
            .optimize = optimize,
        }),
    });

    // Build options for testbed/src/main.zig (which is the engine's root on the web).
    const build_options = b.addOptions();
    build_options.addOption(bool, "openxr", openxr);
    exe.root_module.addOptions("build_options", build_options);
    if (is_web) {
        libengine.root_module.addOptions("build_options", build_options);
    }

    if (is_web and is_template) {
        libengine.root_module.addIncludePath(b.path("template/src"));
        libengine.root_module.addCSourceFile(.{ .file = b.path("template/src/runner.c"), .flags = testbed_flags.items });
    } else if (is_web) {
        libengine.root_module.addIncludePath(.{ .cwd_relative = "testbed/src" });
    } else {
        exe.root_module.addIncludePath(.{ .cwd_relative = "engine/src" });
        exe.root_module.addIncludePath(.{ .cwd_relative = "testbed/src" });
    }
    if (native_app_glue_dir) |glue_dir| {
        // Provides ANativeActivity_onCreate, which runs android_main (testbed/src/main.zig) on its own thread.
        exe.root_module.addCSourceFile(.{ .file = glue_dir.path(b, "android_native_app_glue.c") });
        exe.root_module.addSystemIncludePath(glue_dir);
        exe.root_module.linkSystemLibrary("android", .{});
        exe.root_module.linkSystemLibrary("log", .{});
    }
    // Search for all C files in `src` and add them
    if (!(is_web and is_template)) {
        var dir = try std.Io.Dir.cwd().openDir(io, "testbed/src", .{ .iterate = true });

        var walker = try dir.walk(b.allocator);
        defer walker.deinit();

        const allowed_exts = [_][]const u8{".c"};
        // Zig 0.17 caches the configure phase: declare walked directories so added or removed files rerun it.
        b.dependOnDirectoryContents(.{ .cwd_relative = "testbed/src" });
        while (try walker.next(io)) |entry| {
            if (entry.kind == .directory) b.dependOnDirectoryContents(.{ .cwd_relative = b.pathJoin(&.{ "testbed/src", entry.path }) });
            const ext = std.fs.path.extension(entry.basename);
            const include_file = for (allowed_exts) |e| {
                if (std.mem.eql(u8, ext, e))
                    break true;
            } else false;
            if (include_file) {
                std.debug.print("Testbed: Found {s} file to compile: '{s}'. path: '{s}'\n", .{ ext, entry.basename, entry.path });
                if (is_web) {
                    libengine.root_module.addCSourceFile(.{ .file = b.path(b.pathJoin(&.{ "testbed/src", entry.path })), .flags = testbed_flags.items });
                } else {
                    exe.root_module.addCSourceFile(.{ .file = b.path(b.pathJoin(&.{ "testbed/src", entry.path })), .flags = testbed_flags.items });
                }
            }
        }
    }

    //START ************ UI PLUGINS ************//
    // On web they are compiled into the program, like the renderer.
    const ywmaa_ui_plugin: ?*std.Build.Step.Compile = if (ui_ywmaa and !is_web) addUiPlugin(b, "ywmaa_ui", target, optimize, libengine) else null;
    const imgui_ui_plugin: ?*std.Build.Step.Compile = if (ui_imgui and !is_web) addUiPlugin(b, "imgui_ui", target, optimize, libengine) else null;
    if (ui_ywmaa) {
        const module = if (ywmaa_ui_plugin) |plugin| plugin.root_module else libengine.root_module;
        module.addIncludePath(b.path("ywmaa_ui/src"));
        try addCSources(b, io, module, "ywmaa_ui/src", engine_flags.items);
    }
    if (ui_imgui) {
        const module = if (imgui_ui_plugin) |plugin| plugin.root_module else libengine.root_module;
        module.addIncludePath(b.path("imgui_ui/src"));
        module.addSystemIncludePath(b.path("imgui_ui/thirdparty/cimgui"));
        try addCSources(b, io, module, "imgui_ui/src", engine_flags.items);
        // Built without exceptions, RTTI and guarded statics, it needs no C++ standard library.
        // On Windows a library exports everything, but only if nothing in it is marked for export: CIMGUI_NO_EXPORT.
        // Without destructors for statics it needs no atexit, which would clash with the one engine.dll exports.
        for ([_][]const u8{ "cimgui.cpp", "imgui/imgui.cpp", "imgui/imgui_draw.cpp", "imgui/imgui_tables.cpp", "imgui/imgui_widgets.cpp", "imgui/imgui_demo.cpp" }) |name| {
            module.addCSourceFile(.{
                .file = b.path(b.pathJoin(&.{ "imgui_ui/thirdparty/cimgui", name })),
                .flags = &.{ "-std=c++17", "-fno-exceptions", "-fno-rtti", "-fno-threadsafe-statics", "-fno-c++-static-destructors", "-fno-sanitize=undefined", "-DCIMGUI_NO_EXPORT", "-DIMGUI_DISABLE_OBSOLETE_FUNCTIONS" },
            });
        }
    }
    //END ************ UI PLUGINS ************//

    //START ************ EDITOR ************//
    // A static library, so a game takes only the parts that it uses: without -Deditor=true just the memory overlay.
    const editor_lib: ?*std.Build.Step.Compile = if (is_web) null else b.addLibrary(.{
        .linkage = .static,
        .name = "editor_lib",
        .root_module = b.createModule(.{
            .target = target,
            .optimize = optimize,
            .link_libc = true,
            .pic = true,
        }),
    });
    if (!(is_web and is_template)) {
        const module = if (editor_lib) |library| library.root_module else libengine.root_module;
        addEngineVersion(module, wf.getDirectory());
        module.addIncludePath(b.path("editor_lib/src"));
        module.addIncludePath(b.path("engine/src"));
        if (ui_ywmaa) module.addIncludePath(b.path("ywmaa_ui/src"));
        if (ui_imgui) {
            module.addIncludePath(b.path("imgui_ui/src"));
            module.addSystemIncludePath(b.path("imgui_ui/thirdparty/cimgui"));
        }
        try addCSources(b, io, module, "editor_lib/src", engine_flags.items);
        try addHelpFiles(b, io, module);
    }

    // It asks the engine itself, so it can only run where this build does, and needs the texts.
    const docs_tool: ?*std.Build.Step.Compile = if (editor_lib == null or is_android or !help_texts or !target.query.isNative()) null else b.addExecutable(.{
        .name = "docs_tool",
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
    });
    if (docs_tool) |tool| {
        tool.root_module.addIncludePath(b.path("engine/src"));
        tool.root_module.addIncludePath(b.path("editor_lib/src"));
        tool.root_module.addCSourceFile(.{ .file = b.path("engine/tools/docs_tool.c"), .flags = &.{ "-DYIMPORT", "-Wall", "-Werror", "-Wno-missing-braces" } });
        tool.root_module.linkLibrary(editor_lib.?);
        tool.root_module.linkLibrary(libengine);
    }
    //END ************ EDITOR ************//

    // Loaded when the first physics world is created. On web it is a library that is linked into the program.
    const physics_plugin: ?*std.Build.Step.Compile = if (physics_option == .jolt) try addPhysicsJolt(b, io, target, optimize, libengine, if (android_apk) |apk| apk.ndk.sysroot_path else null, physics_deterministic) else null;
    if (is_web and physics_plugin != null) libengine.root_module.addIncludePath(b.path("physics_jolt/src"));

    // Optional native WebRTC DataChannel plugin (libdatachannel), only built when -Dwebrtc=true.
    const webrtc_plugin: ?*std.Build.Step.Compile = if (webrtc_native) try addWebRtcPlugin(b, io, target, optimize, if (android_apk) |apk| apk.ndk.sysroot_path else null) else null;

    // WebAssembly scripting backend (WAMR classic interpreter), built when -Dscript-wasm=true on non-Web targets.
    if (script_wasm_native) {
        const script_wasm_lib = addScriptWasmLib(b, target, optimize, false, is_debug, true, wf.getDirectory());
        libengine.root_module.addIncludePath(b.path("script_wasm/src"));
        libengine.root_module.linkLibrary(script_wasm_lib);
    }

    // Optional YScript scripting backend (AST, formatter, IR lowering, bytecode VM), built when -Dscript-yscript=true.
    if (script_yscript_enabled) {
        libengine.root_module.addIncludePath(b.path("script_yscript/src"));
        if (is_web) {
            // On Web, compile directly into libengine so it shares emsdk sysroot headers (like ywmaa_ui/editor_lib).
            for ([_][]const u8{
                "script_yscript/src/yscript_lexer.c",
                "script_yscript/src/yscript_parser.c",
                "script_yscript/src/yscript_format.c",
                "script_yscript/src/yscript_lower.c",
                "script_yscript/src/yscript_vm.c",
                "script_yscript/src/yscript_analysis.c",
                "script_yscript/src/yscript_transpile.c",
                "script_yscript/src/script_yscript_backend.c",
            }) |src| {
                libengine.root_module.addCSourceFile(.{ .file = b.path(src), .flags = engine_flags.items });
            }
        } else {
            const script_yscript_lib = addScriptYScriptLib(b, target, optimize, false, is_debug, true, wf.getDirectory());
            libengine.root_module.linkLibrary(script_yscript_lib);
        }
    }

    //START ************ GAME LIB ************//
    const testbed_lib = b.addLibrary(.{ //addStaticLibrary/addSharedLibrary
        .linkage = .dynamic, // make it a shared library
        .name = "testbed_lib",
        .root_module = b.createModule(.{
            .target = target,
            .optimize = optimize,
            // Android needs this to find the NDK's libc headers and libraries.
            .link_libc = if (is_android) true else null,
        }),
    });
    if (is_web) {
        libengine.root_module.addIncludePath(.{ .cwd_relative = "testbed_lib/src" });
    } else {
        // we are using stuff from the engine
        testbed_lib.root_module.addIncludePath(.{ .cwd_relative = "engine/src" });
        testbed_lib.root_module.addIncludePath(.{ .cwd_relative = "testbed_lib/src" });
        testbed_lib.root_module.linkLibrary(libengine);
        testbed_lib.root_module.linkLibrary(editor_lib.?);
        testbed_lib.root_module.addIncludePath(b.path("editor_lib/src"));
        // It calls the UIs' own functions. The engine loads the same files as plugins.
        for ([_]?*std.Build.Step.Compile{ ywmaa_ui_plugin, imgui_ui_plugin }) |maybe_plugin| {
            const plugin = maybe_plugin orelse continue;
            testbed_lib.root_module.linkLibrary(plugin);
        }
        if (ui_ywmaa) testbed_lib.root_module.addIncludePath(b.path("ywmaa_ui/src"));
        if (ui_imgui) {
            testbed_lib.root_module.addIncludePath(b.path("imgui_ui/src"));
            testbed_lib.root_module.addSystemIncludePath(b.path("imgui_ui/thirdparty/cimgui"));
        }
        testbed_lib.root_module.addRPathSpecial("$ORIGIN");
        testbed_lib.root_module.addRPathSpecial("$ORIGIN/../lib");
    }
    if (!(is_web and is_template)) {
        var dir = try std.Io.Dir.cwd().openDir(io, "testbed_lib/src", .{ .iterate = true });

        var walker = try dir.walk(b.allocator);
        defer walker.deinit();

        const allowed_exts = [_][]const u8{".c"};
        // Zig 0.17 caches the configure phase: declare walked directories so added or removed files rerun it.
        b.dependOnDirectoryContents(.{ .cwd_relative = "testbed_lib/src" });
        while (try walker.next(io)) |entry| {
            if (entry.kind == .directory) b.dependOnDirectoryContents(.{ .cwd_relative = b.pathJoin(&.{ "testbed_lib/src", entry.path }) });
            const ext = std.fs.path.extension(entry.basename);
            const include_file = for (allowed_exts) |e| {
                if (std.mem.eql(u8, ext, e))
                    break true;
            } else false;
            if (include_file) {
                std.debug.print("Testbed Lib: Found {s} file to compile: '{s}'. path: '{s}'\n", .{ ext, entry.basename, entry.path });
                if (is_web) {
                    libengine.root_module.addCSourceFile(.{ .file = b.path(b.pathJoin(&.{ "testbed_lib/src", entry.path })), .flags = engine_flags.items });
                } else {
                    testbed_lib.root_module.addCSourceFile(.{ .file = b.path(b.pathJoin(&.{ "testbed_lib/src", entry.path })), .flags = engine_flags.items });
                }
            }
        }
    }
    //END ************ GAME LIB ************//

    //START ************ WEBGPU RENDERER PLUGIN ************//
    const webgpu_plugin = b.addLibrary(.{ //addStaticLibrary/addSharedLibrary
        .linkage = .dynamic, // make it a shared library
        .name = "webgpu_renderer",
        .root_module = b.createModule(.{
            .target = target,
            .optimize = optimize,
            .link_libc = true,
        }),
    });
    if (is_web) {
        libengine.root_module.addIncludePath(.{ .cwd_relative = "webgpu_renderer/src" });
    } else {
        // we are using stuff from the engine
        addEngineVersion(webgpu_plugin.root_module, wf.getDirectory());
        webgpu_plugin.root_module.addIncludePath(.{ .cwd_relative = "engine/src" });
        webgpu_plugin.root_module.addIncludePath(.{ .cwd_relative = "webgpu_renderer/src" });
        webgpu_plugin.root_module.addIncludePath(.{ .cwd_relative = "engine/thirdparty/linuxbsd_headers" });
        webgpu_plugin.root_module.addIncludePath(.{ .cwd_relative = "engine/thirdparty/linuxbsd_headers/wayland" });
    }
    {
        var dir = try std.Io.Dir.cwd().openDir(io, "webgpu_renderer/src", .{ .iterate = true });

        var walker = try dir.walk(b.allocator);
        defer walker.deinit();

        const allowed_exts = [_][]const u8{".c"};
        // Zig 0.17 caches the configure phase: declare walked directories so added or removed files rerun it.
        b.dependOnDirectoryContents(.{ .cwd_relative = "webgpu_renderer/src" });
        while (try walker.next(io)) |entry| {
            if (entry.kind == .directory) b.dependOnDirectoryContents(.{ .cwd_relative = b.pathJoin(&.{ "webgpu_renderer/src", entry.path }) });
            const ext = std.fs.path.extension(entry.basename);
            const include_file = for (allowed_exts) |e| {
                if (std.mem.eql(u8, ext, e))
                    break true;
            } else false;
            if (include_file) {
                std.debug.print("Webgpu Renderer Plugin: Found {s} file to compile: '{s}'. path: '{s}'\n", .{ ext, entry.basename, entry.path });
                if (is_web) {
                    libengine.root_module.addCSourceFile(.{ .file = b.path(b.pathJoin(&.{ "webgpu_renderer/src", entry.path })), .flags = engine_flags.items });
                } else {
                    webgpu_plugin.root_module.addCSourceFile(.{ .file = b.path(b.pathJoin(&.{ "webgpu_renderer/src", entry.path })), .flags = engine_flags.items });
                }
            }
        }
    }
    //In The Future I Should replace this with compiling WGPU from source to be able to statically link WGPU
    var lib_file = b.path("webgpu_renderer/thirdparty/wgpu/bin");
    if (is_android) {
        // Only arm builds of wgpu-native are vendored for Android.
        if (target.result.cpu.arch == .aarch64) {
            lib_file = b.path("webgpu_renderer/thirdparty/wgpu/bin/android-aarch64");
        } else if (target.result.cpu.arch == .arm) {
            lib_file = b.path("webgpu_renderer/thirdparty/wgpu/bin/android-armv7");
        }
    } else if (target.result.os.tag == .linux) {
        if (target.result.cpu.arch == .aarch64) {
            lib_file = b.path("webgpu_renderer/thirdparty/wgpu/bin/linux-aarch64");
        } else if (target.result.cpu.arch == .x86_64) {
            lib_file = b.path("webgpu_renderer/thirdparty/wgpu/bin/linux-x86_64");
        }
    } else if (target.result.os.tag == .windows) {
        if (target.result.cpu.arch == .aarch64) {
            lib_file = b.path("webgpu_renderer/thirdparty/wgpu/bin/windows-i686-msvc");
        } else if (target.result.cpu.arch == .x86_64) {
            lib_file = b.path("webgpu_renderer/thirdparty/wgpu/bin/windows-x86_64-msvc");
        }
    } else if (target.result.os.tag == .macos) {
        if (target.result.cpu.arch == .aarch64) {
            lib_file = b.path("webgpu_renderer/thirdparty/wgpu/bin/macos-aarch64");
        } else if (target.result.cpu.arch == .x86_64) {
            lib_file = b.path("webgpu_renderer/thirdparty/wgpu/bin/macos-x86_64");
        }
    }

    if (target.result.os.tag == .windows) {
        std.debug.print("Webgpu Renderer Plugin: Dynamic Linking {s}\n", .{lib_file.src_path.sub_path});
        b.installDirectory(.{
            .source_dir = lib_file,
            .install_dir = .prefix,
            .install_subdir = "bin/",
            .include_extensions = &.{".dll"},
        });
        webgpu_plugin.root_module.addLibraryPath(lib_file);
        webgpu_plugin.root_module.linkSystemLibrary("wgpu_native.dll", .{
            .use_pkg_config = .no,
            .preferred_link_mode = .dynamic,
        });
        //libengine.linkSystemLibrary("wgpu_native", .{
        //    .use_pkg_config = .no,
        //    .preferred_link_mode = .static,
        //});
    } else if (!is_web) {
        if (target.result.os.tag == .linux and !is_android) {
            // libwgpu_native.so has no SONAME. Zig 0.16 linked it by absolute path (only worked in
            // this checkout); Zig 0.17 links it by name. Ship it next to the plugin and find it via $ORIGIN.
            b.installDirectory(.{
                .source_dir = lib_file,
                .install_dir = .prefix,
                .install_subdir = "lib/",
                .include_extensions = &.{".so"},
            });
            webgpu_plugin.root_module.addRPathSpecial("$ORIGIN");
        }
        webgpu_plugin.root_module.addLibraryPath(lib_file);
        webgpu_plugin.root_module.linkSystemLibrary("wgpu_native", .{
            .use_pkg_config = .no,
            // On Android, link it into the plugin: the prebuilt .so isn't 16KB page aligned, and it's one less library to package.
            .preferred_link_mode = if (is_android) .static else .dynamic,
        });
        if (android_apk) |apk| {
            webgpu_plugin.root_module.linkSystemLibrary("android", .{});
            webgpu_plugin.root_module.linkSystemLibrary("log", .{});
            // wgpu-native is Rust, its standard library needs the unwinder (_Unwind_*).
            webgpu_plugin.root_module.addObjectFile(.{ .cwd_relative = try findNdkLibUnwind(b, io, apk.ndk.sysroot_path, target) });
        }
    }
    if (!is_web) {
        webgpu_plugin.root_module.linkLibrary(libengine);
    }
    //END ************ WEBGPU RENDERER PLUGIN ************//

    if (!is_web) {
        //START ************ VULKAN RENDERER PLUGIN ************//
        const vulkan_plugin = b.addLibrary(.{ //addStaticLibrary/addSharedLibrary
            .linkage = .dynamic, // make it a shared library
            .name = "vulkan_renderer",
            .root_module = b.createModule(.{
                .target = target,
                .optimize = optimize,
                .link_libc = true,
            }),
        });
        // we are using stuff from the engine
        addEngineVersion(vulkan_plugin.root_module, wf.getDirectory());
        vulkan_plugin.root_module.addIncludePath(.{ .cwd_relative = "engine/src" });
        vulkan_plugin.root_module.addIncludePath(.{ .cwd_relative = "vulkan_renderer/src" });
        vulkan_plugin.root_module.addIncludePath(.{ .cwd_relative = "engine/thirdparty/openxr/include" });
        vulkan_plugin.root_module.addIncludePath(.{ .cwd_relative = "engine/thirdparty/linuxbsd_headers" });
        vulkan_plugin.root_module.addIncludePath(.{ .cwd_relative = "engine/thirdparty/linuxbsd_headers/wayland" });
        // Vullkan Headers extracted from: https://github.com/hexops/vulkan-headers
        vulkan_plugin.root_module.addIncludePath(.{ .cwd_relative = "vulkan_renderer/thirdparty/vulkan_headers" });
        {
            var dir = try std.Io.Dir.cwd().openDir(io, "vulkan_renderer/src", .{ .iterate = true });

            var walker = try dir.walk(b.allocator);
            defer walker.deinit();

            const allowed_exts = [_][]const u8{".c"};
            // Zig 0.17 caches the configure phase: declare walked directories so added or removed files rerun it.
            b.dependOnDirectoryContents(.{ .cwd_relative = "vulkan_renderer/src" });
            while (try walker.next(io)) |entry| {
                if (entry.kind == .directory) b.dependOnDirectoryContents(.{ .cwd_relative = b.pathJoin(&.{ "vulkan_renderer/src", entry.path }) });
                const ext = std.fs.path.extension(entry.basename);
                const include_file = for (allowed_exts) |e| {
                    if (std.mem.eql(u8, ext, e))
                        break true;
                } else false;
                if (include_file) {
                    std.debug.print("Vulkan Renderer Plugin: Found {s} file to compile: '{s}'. path: '{s}'\n", .{ ext, entry.basename, entry.path });
                    vulkan_plugin.root_module.addCSourceFile(.{ .file = b.path(b.pathJoin(&.{ "vulkan_renderer/src", entry.path })), .flags = engine_flags.items });
                }
            }
        }

        // naga: compiles WGSL shaders to SPIR-V. Prebuilt, see vulkan_renderer/thirdparty/naga/README.md
        const naga_dir = nagaLibDir(target) orelse @panic("No prebuilt naga library for this target, see vulkan_renderer/thirdparty/naga/README.md");
        const naga_lib = b.fmt("vulkan_renderer/thirdparty/naga/bin/{s}/libynaga.a", .{naga_dir});
        vulkan_plugin.root_module.addObjectFile(b.path(naga_lib));
        // Kept SPIR-V is only for the naga that made it.
        vulkan_plugin.root_module.addCMacro("YNAGA_ID", b.fmt("\"{s}\"", .{try fileHash(b, io, naga_lib)}));
        // naga is Rust, its standard library needs the unwinder (_Unwind_*).
        if (android_apk) |apk| {
            vulkan_plugin.root_module.addObjectFile(.{ .cwd_relative = try findNdkLibUnwind(b, io, apk.ndk.sysroot_path, target) });
        } else {
            vulkan_plugin.root_module.linkSystemLibrary("unwind", .{});
        }
        if (target.result.os.tag == .windows) {
            for ([_][]const u8{ "ntdll", "userenv", "ws2_32", "bcrypt" }) |name| {
                vulkan_plugin.root_module.linkSystemLibrary(name, .{});
            }
        }

        vulkan_plugin.root_module.addRPathSpecial("$ORIGIN/Engine");
        vulkan_plugin.root_module.addRPathSpecial("$ORIGIN/../lib");
        vulkan_plugin.root_module.addRPathSpecial("$ORIGIN");
        vulkan_plugin.root_module.linkLibrary(libengine);
        //END ************ VULKAN RENDERER PLUGIN ************//

        exe.root_module.addRPathSpecial("$ORIGIN/Engine");
        exe.root_module.addRPathSpecial("$ORIGIN/../lib");
        exe.root_module.addRPathSpecial("$ORIGIN");
        exe.root_module.addRPathSpecial(".");
        exe.root_module.linkLibrary(libengine);

        if (android_apk) |apk| {
            // Linked libraries (engine) are packaged automatically,
            // the dynamically loaded ones are added explicitly.
            apk.addArtifact(exe);
            apk.addArtifact(vulkan_plugin);
            apk.addArtifact(webgpu_plugin);
            if (ywmaa_ui_plugin) |plugin| apk.addArtifact(plugin);
            if (imgui_ui_plugin) |plugin| apk.addArtifact(plugin);
            if (physics_plugin) |plugin| apk.addArtifact(plugin);
            if (webrtc_plugin) |plugin| apk.addArtifact(plugin);
            apk.addArtifact(testbed_lib);

            // Standalone Export Template APK (`zig build export-template -Dtarget=aarch64-linux-android [-Dopenxr=true] [-Druntime-importers=false]`).
            const tpl_step = b.step("export-template", "Build standalone export template APK (no testbed assets)");
            const tpl_lib = b.addLibrary(.{
                .name = "ywmaa_template",
                .linkage = .dynamic,
                .root_module = b.createModule(.{
                    .root_source_file = b.path("template/src/main.zig"),
                    .target = target,
                    .optimize = optimize,
                    .link_libc = true,
                }),
            });
            tpl_lib.root_module.addOptions("build_options", build_options);
            addEngineVersion(tpl_lib.root_module, wf.getDirectory());
            tpl_lib.root_module.addIncludePath(b.path("engine/src"));
            tpl_lib.root_module.addIncludePath(b.path("template/src"));
            if (ui_ywmaa) tpl_lib.root_module.addIncludePath(b.path("ywmaa_ui/src"));
            tpl_lib.root_module.addCSourceFile(.{ .file = b.path("template/src/runner.c"), .flags = testbed_flags.items });
            tpl_lib.root_module.linkLibrary(libengine);
            if (ywmaa_ui_plugin) |plugin| tpl_lib.root_module.linkLibrary(plugin);
            if (native_app_glue_dir) |glue_dir| {
                tpl_lib.root_module.addCSourceFile(.{ .file = glue_dir.path(b, "android_native_app_glue.c") });
                tpl_lib.root_module.addSystemIncludePath(glue_dir);
                tpl_lib.root_module.linkSystemLibrary("android", .{});
                tpl_lib.root_module.linkSystemLibrary("log", .{});
            }
            const tpl_sdk = android.Sdk.create(b, .{});
            const tpl_apk = tpl_sdk.createApk(.{
                .name = if (openxr) "ywmaa-template-quest" else "ywmaa-template-android",
                .api_level = .android15,
                .build_tools_version = "35.0.0",
                .ndk_version = "28.0.13004108",
            });
            tpl_apk.setKeyStore(tpl_sdk.createKeyStore(.example));
            tpl_apk.setAndroidManifest(b.path(if (openxr) "android/AndroidManifest.template.openxr.xml" else "android/AndroidManifest.template.xml"));
            if (openxr) {
                switch (target.result.cpu.arch) {
                    .aarch64 => tpl_apk.addLibraryFile(.arm64_v8a, b.path("engine/thirdparty/openxr/android/arm64-v8a/libopenxr_loader.so")),
                    .arm => tpl_apk.addLibraryFile(.armeabi_v7a, b.path("engine/thirdparty/openxr/android/armeabi-v7a/libopenxr_loader.so")),
                    .x86_64 => tpl_apk.addLibraryFile(.x86_64, b.path("engine/thirdparty/openxr/android/x86_64/libopenxr_loader.so")),
                    else => {},
                }
            }
            tpl_apk.addResourceDirectory(b.path("android/res"));
            tpl_apk.addJavaSourceFile(.{ .file = b.path("android/src/TextInput.java") });
            tpl_apk.addJavaSourceFile(.{ .file = b.path("android/src/Vibration.java") });
            tpl_apk.addJavaSourceFile(.{ .file = b.path("android/src/Gamepads.java") });
            tpl_apk.addJavaSourceFile(.{ .file = b.path("android/src/FileDialogs.java") });
            tpl_apk.addArtifact(tpl_lib);
            tpl_apk.addArtifact(vulkan_plugin);
            tpl_apk.addArtifact(webgpu_plugin);
            if (ywmaa_ui_plugin) |plugin| tpl_apk.addArtifact(plugin);
            if (physics_plugin) |plugin| tpl_apk.addArtifact(plugin);
            if (webrtc_plugin) |plugin| tpl_apk.addArtifact(plugin);
            const tpl_variant = if (openxr)
                (if (runtime_importers)
                    (if (script_yscript_enabled) "quest-importers" else "quest-importers-no-yscript")
                else
                    (if (script_yscript_enabled) "quest" else "quest-no-yscript"))
            else
                (if (runtime_importers)
                    (if (script_yscript_enabled) "android-importers" else "android-importers-no-yscript")
                else
                    (if (script_yscript_enabled) "android" else "android-no-yscript"));
            const tpl_apk_name = if (openxr) "ywmaa-template-quest.apk" else "ywmaa-template-android.apk";
            const tpl_apk_installed = tpl_apk.addInstallApk();
            const install_tpl_apk = b.addInstallFileWithDir(tpl_apk_installed.source, .prefix, b.fmt("templates/{s}/{s}", .{ tpl_variant, tpl_apk_name }));
            install_tpl_apk.step.dependOn(&tpl_apk_installed.step);
            tpl_step.dependOn(&install_tpl_apk.step);
        } else {
            b.installArtifact(vulkan_plugin); //use this when the vulkan_plugin is compiled as a shared library
            b.installArtifact(libengine); //use this when the engine is compiled as a shared library
            b.installArtifact(exe);
            b.installArtifact(webgpu_plugin); //use this when the webgpu_plugin is compiled as a shared library
            if (ywmaa_ui_plugin) |plugin| b.installArtifact(plugin);
            if (imgui_ui_plugin) |plugin| b.installArtifact(plugin);
            if (physics_plugin) |plugin| b.installArtifact(plugin);
            if (webrtc_plugin) |plugin| b.installArtifact(plugin);
            b.installArtifact(testbed_lib); //use this when the game is compiled as a shared library
            // Headless dedicated server sample (`zig build headless-server -Dui=none`).
            {
                const headless_step = b.step("headless-server", "Build the headless dedicated server sample (works with -Dui=none)");
                if (net_enabled) {
                    const headless = b.addExecutable(.{
                        .name = "headless_server",
                        .root_module = b.createModule(.{
                            .target = target,
                            .optimize = optimize,
                            .link_libc = true,
                        }),
                    });
                    addEngineVersion(headless.root_module, wf.getDirectory());
                    headless.root_module.addIncludePath(b.path("engine/src"));
                    headless.root_module.addCSourceFile(.{ .file = b.path("samples/headless_server/main.c"), .flags = testbed_flags.items });
                    headless.root_module.linkLibrary(libengine);
                    headless.root_module.addRPathSpecial("$ORIGIN/../lib");
                    headless.root_module.addRPathSpecial("$ORIGIN");
                    const install_headless = b.addInstallArtifact(headless, .{});
                    headless_step.dependOn(&install_headless.step);

                    const run_headless = b.addRunArtifact(headless);
                    run_headless.step.dependOn(&install_headless.step);
                    run_headless.addPassthruArgs();
                    run_headless.has_side_effects = true;
                    b.step("run-headless-server", "Run the headless dedicated server sample").dependOn(&run_headless.step);
                } else {
                    headless_step.dependOn(&b.addFail("headless-server requires -Dnet=true").step);
                }
            }
            // docs/scripting/reference, from the headers and the components: engine/tools/docs_tool.c.
            if (docs_tool) |tool| {
                const run_docs = b.addRunArtifact(tool);
                run_docs.setCwd(b.path("."));
                run_docs.addArgs(&.{ "generate", "docs/scripting" });
                run_docs.has_side_effects = true;
                b.step("docs", "Write the reference in docs/scripting/reference from the headers and components").dependOn(&run_docs.step);
            }
            // The editor as a program of its own: `zig build editor -- <project>`.
            if (runtime_importers) if (ywmaa_ui_plugin) |ui_plugin| {
                const editor = b.addExecutable(.{
                    .name = "ywmaa",
                    .root_module = b.createModule(.{
                        .root_source_file = b.path("editor/src/main.zig"),
                        .target = target,
                        .optimize = optimize,
                    }),
                });
                addEngineVersion(editor.root_module, wf.getDirectory());
                for ([_][]const u8{ "engine/src", "editor/src", "editor_lib/src", "ywmaa_ui/src" }) |path| editor.root_module.addIncludePath(b.path(path));
                try addCSources(b, io, editor.root_module, "editor/src", testbed_flags.items);
                editor.root_module.linkLibrary(editor_lib.?);
                editor.root_module.linkLibrary(libengine);
                editor.root_module.linkLibrary(ui_plugin);
                if (imgui_ui_plugin) |plugin| editor.root_module.linkLibrary(plugin);  // some panels can draw with it too
                editor.root_module.addRPathSpecial("$ORIGIN/../lib");
                editor.root_module.addRPathSpecial("$ORIGIN");
                b.installArtifact(editor);

                // The installed one, which has the assets next to it.
                const run_editor = std.Build.Step.Run.create(b, "run ywmaa");
                run_editor.addFileArg(b.graph.path(.install_bin, if (target.result.os.tag == .windows) "ywmaa.exe" else "ywmaa"));
                run_editor.has_side_effects = true;
                run_editor.step.dependOn(b.getInstallStep());
                // This folder is a project itself. One in the arguments comes later, and is taken instead.
                run_editor.setCwd(b.path("."));
                run_editor.addArg(".");
                run_editor.addPassthruArgs();
                b.step("editor", "Run the editor, with this folder's project or another one (-- <folder>)").dependOn(&run_editor.step);
            };

            // Standalone Desktop Export Template (`zig build export-template [-Druntime-importers=false] [-Dtarget=x86_64-windows]`).
            {
                const tpl_step = b.step("export-template", "Build standalone export template bundle in zig-out/templates/");
                const is_win = target.result.os.tag == .windows;
                const tpl_os = if (is_win) "windows" else if (target.result.os.tag == .macos) "macos" else "linux";
                const tpl_variant = if (runtime_importers)
                    (if (script_yscript_enabled) b.fmt("{s}-importers", .{tpl_os}) else b.fmt("{s}-importers-no-yscript", .{tpl_os}))
                else
                    (if (script_yscript_enabled) tpl_os else b.fmt("{s}-no-yscript", .{tpl_os}));
                const tpl_dir = b.fmt("templates/{s}", .{tpl_variant});
                const tpl_lib_dir = if (is_win) tpl_dir else b.fmt("{s}/lib", .{tpl_dir});
                const tpl_name = if (is_win) "ywmaa-template-windows" else if (target.result.os.tag == .macos) "ywmaa-template-macos" else "ywmaa-template-linux";

                const tpl_exe = b.addExecutable(.{
                    .name = tpl_name,
                    .root_module = b.createModule(.{
                        .root_source_file = b.path("template/src/main.zig"),
                        .target = target,
                        .optimize = optimize,
                    }),
                });
                tpl_exe.root_module.addOptions("build_options", build_options);
                addEngineVersion(tpl_exe.root_module, wf.getDirectory());
                tpl_exe.root_module.addIncludePath(b.path("engine/src"));
                tpl_exe.root_module.addIncludePath(b.path("template/src"));
                if (ui_ywmaa) tpl_exe.root_module.addIncludePath(b.path("ywmaa_ui/src"));
                tpl_exe.root_module.addCSourceFile(.{ .file = b.path("template/src/runner.c"), .flags = testbed_flags.items });
                tpl_exe.root_module.linkLibrary(libengine);
                if (ywmaa_ui_plugin) |plugin| tpl_exe.root_module.linkLibrary(plugin);
                tpl_exe.root_module.addRPathSpecial("$ORIGIN/lib");
                tpl_exe.root_module.addRPathSpecial("$ORIGIN");

                const install_tpl_exe = b.addInstallArtifact(tpl_exe, .{ .dest_dir = .{ .override = .{ .custom = tpl_dir } } });
                tpl_step.dependOn(&install_tpl_exe.step);
                for ([_]?*std.Build.Step.Compile{ libengine, vulkan_plugin, webgpu_plugin, ywmaa_ui_plugin, physics_plugin, webrtc_plugin }) |maybe_lib| {
                    const lib = maybe_lib orelse continue;
                    const inst = b.addInstallArtifact(lib, .{ .dest_dir = .{ .override = .{ .custom = tpl_lib_dir } } });
                    tpl_step.dependOn(&inst.step);
                }
                if (target.result.os.tag == .windows) {
                    const inst_wgpu = b.addInstallDirectory(.{
                        .source_dir = lib_file,
                        .install_dir = .prefix,
                        .install_subdir = tpl_lib_dir,
                        .include_extensions = &.{".dll"},
                    });
                    tpl_step.dependOn(&inst_wgpu.step);
                } else if (target.result.os.tag == .linux) {
                    const inst_wgpu = b.addInstallDirectory(.{
                        .source_dir = lib_file,
                        .install_dir = .prefix,
                        .install_subdir = tpl_lib_dir,
                        .include_extensions = &.{".so"},
                    });
                    tpl_step.dependOn(&inst_wgpu.step);
                }
            }
        }
    }

    if (is_web) {
        const emsdk_binary_name = if (target.result.os.tag == .windows) "/emsdk.bat" else "/emsdk";
        const emsdk_dir = "./deps/emsdk";
        const emsdk_sysroot = emsdk_dir ++ "/upstream/emscripten/cache/sysroot";
        const emsdk_emdawnwebgpu_pkg = emsdk_dir ++ "/upstream/emscripten/cache/ports/emdawnwebgpu/emdawnwebgpu_pkg";
        const install_marker = emsdk_dir ++ "/.emsdk_installed";
        const emsdk_path = b.pathJoin(&.{ emsdk_dir, emsdk_binary_name });

        const emcc_binary_name = if (target.result.os.tag == .windows) "/upstream/emscripten/emcc.bat" else "/upstream/emscripten/emcc";
        const emcc_path = b.pathJoin(&.{ emsdk_dir, emcc_binary_name });
        std.debug.print("Using emcc at: {s}\n", .{emcc_path});

        // Check if emsdk is already installed
        if (!fileExists(io, install_marker)) {
            std.debug.print("Installing emsdk latest...\n", .{});
            const install_args = [_][]const u8{ emsdk_path, "install", "latest" };
            if (!runCommand(io, install_args)) {
                std.debug.print("Failed to activate emsdk\n", .{});
                @panic("emsdk activate failed");
            }

            const activate_args = [_][]const u8{ emsdk_path, "activate", "latest" };
            if (!runCommand(io, activate_args)) {
                std.debug.print("Failed to activate emsdk\n", .{});
                @panic("emsdk activate failed");
            }

            // Create marker file to avoid re-installing next time
            createEmptyFile(io, install_marker) catch @panic("Failed to create marker file");
        } else {
            std.debug.print("emsdk already installed, skipping install.\n", .{});
        }

        // get headers like webgpu headers
        libengine.root_module.addSystemIncludePath(.{ .cwd_relative = b.pathJoin(&.{ emsdk_sysroot, "include" }) });
        const webgpu_include = b.pathJoin(&.{ emsdk_emdawnwebgpu_pkg, "webgpu", "include" });
        libengine.root_module.addSystemIncludePath(.{ .cwd_relative = webgpu_include });

        // --- emcc warm step ---
        var warmup_args: [][]const u8 = undefined;

        if (target.result.os.tag == .windows) {
            var arr: [3][]const u8 = .{
                "cmd",
                "/C",
                "echo int main(){} ^| " ++ emsdk_dir ++ "/upstream/emscripten/emcc.bat" ++ " -x c - --use-port=emdawnwebgpu -c -o warm.wasm",
            };
            warmup_args = arr[0..];
        } else {
            var arr: [3][]const u8 = .{
                "sh",
                "-c",
                "echo \"int main(){}\" | " ++ emsdk_dir ++ "/upstream/emscripten/emcc" ++ " -x c - --use-port=emdawnwebgpu -c -o warm.wasm",
            };
            warmup_args = arr[0..];
        }
        const emcc_warmup = b.addSystemCommand(warmup_args);

        // --- Delete warm output step (depends on warm‑up) ---
        var delete_args: [][]const u8 = undefined;
        if (target.result.os.tag == .windows) {
            var arr: [4][]const u8 = .{
                "cmd",
                "/C",
                "del /F warm.wasm",
                "",
            };
            delete_args = arr[0..3]; // drop the unused last slot
        } else {
            var arr: [4][]const u8 = .{
                "sh",
                "-c",
                "rm -f warm.wasm",
                "",
            };
            delete_args = arr[0..3];
        }
        const delete_step = b.addSystemCommand(delete_args);
        delete_step.step.dependOn(&emcc_warmup.step);

        std.debug.print("Engine: emcc linking..\n", .{});
        const emcc = b.addSystemCommand(&.{
            emcc_path,
            "--use-port=emdawnwebgpu",
            "-o",
            "zig-out/web/app.js",
            "-s FORCE_FILESYSTEM=1",
            "-s",
            "WASM=1",
            "-s",
            "MODULARIZE=1",
            "-s",
            "EXPORT_NAME=Module",
            "-s",
            "EXPORTED_FUNCTIONS=['_start_web', '_em_loop', '_render_loop']",
            "-s",
            "EXPORTED_RUNTIME_METHODS=['cwrap', 'FS']",
            "-s",
            "ALLOW_MEMORY_GROWTH=1",
            "-s",
            "INITIAL_MEMORY=256MB", // it grows
            "-s",
            "MAXIMUM_MEMORY=4GB", // 4GB max memory
            "-s",
            "USE_PTHREADS=1",
            //"-s",
            //"PROXY_TO_PTHREAD=1",
            "-s",
            "STACK_SIZE=10MB", // 10MB stack
            "--no-entry", // Don't require a main function
            "-s",
            "ENVIRONMENT=web,worker", // Target web environment
            "-s",
            "PTHREAD_POOL_SIZE=16",
            //"-sSAFE_HEAP=1", // Additional runtime checks (needed when hunting a segfault)
            //"-sEXCEPTION_DEBUG=1", // Debug exceptions (needed when hunting a throw)
            //"-v", //Verbose log
        });
        switch (optimize) {
            .debug => {
                emcc.addArgs(&.{ "-s", "ASSERTIONS=1", "-g", "--source-map" });
            },
            .fast => {
                emcc.addArgs(&.{ "-O3", "-s", "ASSERTIONS=0" });
            },
            .safe => {
                emcc.addArgs(&.{ "-O2", "-s", "ASSERTIONS=0" });
            },
            .small => {
                emcc.addArgs(&.{ "-Os", "-s", "ASSERTIONS=0" });
            },
        }

        emcc.setEnvironmentVariable("EMSDK", emsdk_dir);
        emcc.setEnvironmentVariable("EMSCRIPTEN_SYSROOT", emsdk_sysroot);

        if (!is_template) {
            emcc.addArg("--preload-file");
            const web_assets = b.addWriteFiles();
            _ = web_assets.addCopyDirectory(b.path("assets"), "", .{ .exclude_extensions = unused_assets.items });
            _ = web_assets.addCopyDirectory(try addAppAssets(b, io, asset_tool, "web", runtime_importers, null), "", .{});
            emcc.addDecoratedDirectoryArg("", web_assets.getDirectory(), "@/assets");
        }

        if (ui_ywmaa) {
            // The HTML UI backend's DOM side (UISystem.md, section 6); runs inside the module.
            emcc.addArg("--pre-js");
            emcc.addFileArg(b.path("web/ui_dom.js"));
        }
        if (net_enabled) {
            // Web Fetch, WebSocket & WebRTC bridges for net_http, net_ws and net_transport_webrtc; excluded under -Dnet=false.
            emcc.addArg("--pre-js");
            emcc.addFileArg(b.path("web/net_http.js"));
            emcc.addArg("--pre-js");
            emcc.addFileArg(b.path("web/net_ws.js"));
            emcc.addArg("--pre-js");
            emcc.addFileArg(b.path("web/net_webrtc.js"));
        }
        if (script_wasm_enabled) {
            // Thin browser native WebAssembly bridge (zero WAMR runtime bytes on Web); excluded under -Dscript-wasm=false.
            emcc.addArg("--pre-js");
            emcc.addFileArg(b.path("web/script_wasm.js"));
        }

        // Add the engine and testbed as inputs
        emcc.addFileArg(libengine.getEmittedBin());
        if (physics_plugin) |plugin| emcc.addFileArg(plugin.getEmittedBin());

        //emcc.step.dependOn(&emcc_config.step);
        // Make sure the engine and testbed are built first
        libengine.step.dependOn(&emcc_warmup.step);
        libengine.step.dependOn(&delete_step.step);
        emcc.step.dependOn(&libengine.step);

        // Add the emcc step to the install step
        b.getInstallStep().dependOn(&emcc.step);

        // Create web directory if it doesn't exist
        const mkdir_web = b.addSystemCommand(&.{ "mkdir", "-p", "zig-out/web" });
        emcc.step.dependOn(&mkdir_web.step);

        // Copy HTML template
        const copy_html = b.addSystemCommand(&.{ "cp", if (is_template) "web/template_index.html" else "web/index.html", "zig-out/web/index.html" });
        copy_html.step.dependOn(&mkdir_web.step);
        b.getInstallStep().dependOn(&copy_html.step);

        if (is_template) {
            const tpl_step = b.step("export-template", "Build standalone web export template zip in zig-out/templates/");
            const zip_tool = b.addExecutable(.{
                .name = "zip_tool",
                .root_module = b.createModule(.{ .target = b.graph.host, .optimize = .ReleaseSafe, .link_libc = true }),
            });
            zip_tool.root_module.addCSourceFile(.{ .file = b.path("engine/tools/zip_tool.c") });
            const tpl_variant = if (runtime_importers)
                (if (script_yscript_enabled) "web-importers" else "web-importers-no-yscript")
            else
                (if (script_yscript_enabled) "web" else "web-no-yscript");
            const out_zip = b.fmt("zig-out/templates/{s}/ywmaa-template-web.zip", .{tpl_variant});
            const mkdir_tpl = b.addSystemCommand(&.{ "mkdir", "-p", b.fmt("zig-out/templates/{s}", .{tpl_variant}) });
            const run_zip = b.addRunArtifact(zip_tool);
            run_zip.setCwd(b.path("."));
            run_zip.addArgs(&.{ out_zip, "zig-out/web/index.html=index.html", "zig-out/web/app.js=app.js", "zig-out/web/app.wasm=app.wasm" });
            run_zip.step.dependOn(&mkdir_tpl.step);
            run_zip.step.dependOn(&emcc.step);
            run_zip.step.dependOn(&copy_html.step);
            run_zip.has_side_effects = true;
            tpl_step.dependOn(&run_zip.step);
        }
    }

    if (android_apk) |apk| {
        const installed_apk = apk.addInstallApk();
        // addInstallApk keeps debug information in all but the smallest builds: 29 MB of it for Jolt.
        if (physics_plugin) |plugin| {
            if (!is_debug) plugin.root_module.strip = true;
        }
        b.getInstallStep().dependOn(&installed_apk.step);

        const run_step = b.step("run", "Install and run the app on a connected Android device");
        const adb_install = apk.sdk.addAdbInstall(installed_apk.source);
        const adb_start = apk.sdk.addAdbStart("com.ywmaa.ywmaaengine/android.app.NativeActivity");
        // Forward -Dandroid-renderer=X as an Intent extra, read by android_main (testbed/src/main.zig).
        // A build option, because since Zig 0.17 the build script can't read the `-- args`.
        if (android_renderer) |renderer| {
            adb_start.addArgs(&.{ "--es", "renderer", renderer });
        }
        adb_start.step.dependOn(&adb_install.step);
        run_step.dependOn(&adb_start.step);
    } else if (!is_web) {
        b.installDirectory(.{
            .source_dir = b.path("assets"),
            .install_dir = .prefix,
            .install_subdir = "bin/assets",
            .exclude_extensions = unused_assets.items,
        });

        if (runtime_importers) {
            // A build without importers leaves this here: with it, changed assets wouldn't be seen.
            const no_app = b.addRunArtifact(asset_tool);
            no_app.addDirectoryArg(b.graph.path(.install_bin, "assets"));
            no_app.addArg("--no-app");
            no_app.has_side_effects = true;
            b.getInstallStep().dependOn(&no_app.step);
        } else {
            b.installDirectory(.{ .source_dir = try addAppAssets(b, io, asset_tool, "pc", false, null), .install_dir = .prefix, .install_subdir = "bin/assets" });
        }

        const run_cmd = b.addRunArtifact(exe);
        //run_cmd.cwd = "zig-out/bin"; // (relative to project root)
        run_cmd.setCwd(b.graph.path(.install_bin, ""));
        run_cmd.step.dependOn(b.getInstallStep());

        // Not the installed copy, so that files changed here are loaded again while it runs.
        if (runtime_importers) run_cmd.addPrefixedDirectoryArg("--assets=", b.path("assets"));
        if (editor_in_game) run_cmd.addPrefixedDirectoryArg("--project=", b.path("."));
        // zig build run -- --renderer=WEBGPU
        run_cmd.addPassthruArgs();

        const run_step = b.step("run", "Run the app");
        run_step.dependOn(&run_cmd.step);
    } else {
        //b.installDirectory(.{
        //    .source_dir = b.path("assets"),
        //    .install_dir = .prefix,
        //    .install_subdir = "web/assets",
        //});
        const emrun_binary_name = if (target.result.os.tag == .windows) "emrun.bat" else "emrun"; // adjust path accordingly
        const emrun_path = b.pathJoin(&.{ "deps/emsdk/upstream/emscripten/", emrun_binary_name });
        const run_cmd = b.addSystemCommand(&.{
            emrun_path,
            //"--no_browser",
            //"--port",
            //"8080",
            "zig-out/web",
        });
        run_cmd.step.dependOn(b.getInstallStep());
        const run_step = b.step("run", "Run the web app");
        run_step.dependOn(&run_cmd.step);
    }

    // Unit tests: `zig build test`. Native desktop only; they link against the engine library.
    if (!is_web and !is_android) {
        const unit_tests = b.addExecutable(.{
            .name = "test",
            .root_module = b.createModule(.{
                .target = target,
                .optimize = optimize,
                .link_libc = true,
            }),
        });
        addEngineVersion(unit_tests.root_module, wf.getDirectory());
        unit_tests.root_module.addIncludePath(.{ .cwd_relative = "engine/src" });
        unit_tests.root_module.addIncludePath(.{ .cwd_relative = "test/src" });
        if (script_yscript_enabled) unit_tests.root_module.addIncludePath(b.path("script_yscript/src"));
        // The components of the testbed, which the project's scenes use.
        unit_tests.root_module.addIncludePath(b.path("testbed_lib/src"));
        for ([_][]const u8{ "mover", "player" }) |name| unit_tests.root_module.addCSourceFile(.{ .file = b.path(b.fmt("testbed_lib/src/{s}.c", .{name})), .flags = testbed_flags.items });
        {
            const cwd = std.Io.Dir.cwd();
            var dir = try cwd.openDir(io, "test/src", .{ .iterate = true });
            defer dir.close(io);
            var walker = try dir.walk(b.allocator);
            defer walker.deinit();

            // Zig 0.17 caches the configure phase: declare walked directories so added or removed files rerun it.

            b.dependOnDirectoryContents(.{ .cwd_relative = "test/src" });

            while (try walker.next(io)) |entry| {

                if (entry.kind == .directory) b.dependOnDirectoryContents(.{ .cwd_relative = b.pathJoin(&.{ "test/src", entry.path }) });
                if (std.mem.indexOf(u8, entry.path, "wasm_fixtures") != null) continue;
                if (std.mem.eql(u8, std.fs.path.extension(entry.basename), ".c")) {
                    unit_tests.root_module.addCSourceFile(.{ .file = b.path(b.pathJoin(&.{ "test/src", entry.path })), .flags = testbed_flags.items });
                }
            }
        }
        unit_tests.root_module.addIncludePath(b.path("editor_lib/src"));
        unit_tests.root_module.linkLibrary(editor_lib.?);
        unit_tests.root_module.linkLibrary(libengine);
        if (ywmaa_ui_plugin) |plugin| {
            unit_tests.root_module.addIncludePath(b.path("ywmaa_ui/src"));
            unit_tests.root_module.linkLibrary(plugin);
        }
        if (imgui_ui_plugin) |plugin| {
            unit_tests.root_module.addIncludePath(b.path("imgui_ui/src"));
            unit_tests.root_module.addSystemIncludePath(b.path("imgui_ui/thirdparty/cimgui"));
            unit_tests.root_module.linkLibrary(plugin);
        }

        if (physics_plugin) |plugin| {
            unit_tests.root_module.addIncludePath(b.path("physics_jolt/src"));
            unit_tests.root_module.linkLibrary(plugin);
        }
        if (webrtc_plugin) |plugin| {
            unit_tests.root_module.linkLibrary(plugin);
        }

        // The groups of tests are shared by several processes, see test/src/test_manager.h.
        var run_unit_tests: [4]*std.Build.Step.Run = undefined;
        for (&run_unit_tests, 1..) |*run, part| {
            run.* = b.addRunArtifact(unit_tests);
            run.*.addArg(b.fmt("--part={d}/{d}", .{ part, run_unit_tests.len }));
        }
        // One of them checks the scenes of the project: it runs again if they or what they need changed.
        {
            var dir = try std.Io.Dir.cwd().openDir(io, "assets", .{ .iterate = true });
            defer dir.close(io);
            var walker = try dir.walk(b.allocator);
            defer walker.deinit();
            b.dependOnDirectoryContents(.{ .cwd_relative = "assets" });
            while (try walker.next(io)) |entry| {
                const path = b.pathJoin(&.{ "assets", entry.path });
                if (entry.kind == .directory) b.dependOnDirectoryContents(.{ .cwd_relative = path });
                const extension = std.fs.path.extension(entry.basename);
                for ([_][]const u8{ ".y_scene", ".y_material", ".y_sky", ".y_anim_graph", ".import" }) |wanted| {
                    if (std.mem.eql(u8, extension, wanted)) for (run_unit_tests) |run| run.addFileInput(b.path(path));
                }
            }
        }
        // A project's library in several versions, which the editor loads one after another.
        if (ui_ywmaa) for (1..10) |version| {
            const game_lib = b.addLibrary(.{
                .linkage = .dynamic,
                .name = b.fmt("test_game_{d}", .{version}),
                .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
            });
            game_lib.root_module.addIncludePath(b.path("engine/src"));
            game_lib.root_module.addCSourceFile(.{ .file = b.path("test/game_lib/game_lib.c"), .flags = &.{ "-DYIMPORT", b.fmt("-DVERSION={d}", .{version}) } });
            // The engine is there already, in the program that loads it.
            if (target.result.os.tag == .windows) game_lib.root_module.linkLibrary(libengine) else game_lib.linker_allow_shlib_undefined = true;
            for (run_unit_tests) |run| run.addArtifactArg(game_lib);
        };
        const test_step = b.step("test", "Run unit tests");
        const test_docs_step = b.step("test-docs", "Check docs/scripting: the reference, the links, and that every example works. Part of test");
        if (docs_tool) |tool| {
            addDocsTests(b, test_docs_step, tool, libengine, physics_plugin, ywmaa_ui_plugin, target, testbed_flags.items);
            test_step.dependOn(test_docs_step);
        }
        if (ywmaa_ui_plugin) |ui| if (physics_plugin) |physics| {
            const test_games_step = b.step("test-games", "Play games/gem_run to its end without a window. Part of test");
            const play = b.addExecutable(.{ .name = "games_tests", .root_module = b.createModule(.{ .target = target, .optimize = .debug, .link_libc = true }) });
            for ([_][]const u8{ "engine/src", "ywmaa_ui/src", "physics_jolt/src" }) |path| play.root_module.addIncludePath(b.path(path));
            play.root_module.addCSourceFiles(.{ .files = &.{ "test/games/main.c", "games/gem_run/src/gem_run.c", "games/gem_run/src/level.c", "games/gem_run/src/menu.c", "games/gem_run/src/player.c" }, .flags = testbed_flags.items });
            for ([_]*std.Build.Step.Compile{ libengine, ui, physics }) |library| play.root_module.linkLibrary(library);
            const run_play = b.addRunArtifact(play);
            run_play.setCwd(b.path("."));
            for ([_][]const u8{ "main", "Gem", "Slider" }) |scene| run_play.addFileInput(b.path(b.fmt("games/gem_run/assets/scenes/{s}.y_scene", .{scene})));
            test_games_step.dependOn(&run_play.step);
            test_step.dependOn(test_games_step);
        };
        if (!runtime_importers) test_step.dependOn(&b.addFail("The tests need the importers. test-cooked-only checks a build without them.").step);
        if (!runtime_importers and target.result.ofmt == .elf) addSymbolCheck(b, b.step("test-cooked-only", "Check that nothing of the importers is left in the engine"), libengine, &.{ "+asset_cooked_model_load", "-cgltf_", "-stbi_", "-asset_cook_", "-asset_importer_", "-texture_compress_block" });
        const unit_test_step = b.step("test-unit", "Run only the unit tests, which are part of test");
        for (run_unit_tests) |run| unit_test_step.dependOn(&run.step);
        test_step.dependOn(unit_test_step);
        test_step.dependOn(language_check);
        test_step.dependOn(&(try addAssetCheck(b, io, asset_tool)).step);
        try addMemoryTests(b, test_step, target);
        addJobTests(b, test_step, target);
        addAnimationTests(b, test_step, target);
        addScheduleTests(b, test_step, target);
        addRenderExtractTests(b, test_step, target);
        addAudioTests(b, test_step, target, audio == .miniaudio);
        // Without audio, nothing of miniaudio is left in the engine.
        if (audio == .none and target.result.ofmt == .elf) addSymbolCheck(b, test_step, libengine, &.{ "+yaudio_render_frames", "-ma_", "-stb_vorbis_" });
        try addNetTests(b, io, test_step, target, webrtc_plugin);
        const wasm_fixtures = if (script_wasm_native) addWasmTestFixtures(b) else null;
        if (wasm_fixtures) |wf_src| {
            unit_tests.root_module.addCMacro("YSCRIPT_WASM_TEST_FIXTURES", "1");
            unit_tests.root_module.addCSourceFile(.{ .file = wf_src, .flags = &.{"-Wno-c23-extensions"} });
        }
        addScriptingTests(b, test_step, target, wf.getDirectory(), script_wasm_native, wasm_fixtures, script_yscript_enabled, script_graph_enabled);
        // Without WebAssembly scripting, zero WAMR runtime symbols remain in libengine.
        if (!script_wasm_enabled and target.result.ofmt == .elf) addSymbolCheck(
            b,
            test_step,
            libengine,
            &.{ "+script_wasm_is_available", "-wasm_runtime_full_init", "-wasm_runtime_load", "-wasm_interp_call_wasm", "-script_wasm_wamr_create_backend" },
        );
        // Without YScript, zero parser/formatter/IR/VM/transpiler implementation symbols remain in libengine.
        if (!script_yscript_enabled and target.result.ofmt == .elf) addSymbolCheck(
            b,
            test_step,
            libengine,
            &.{ "+script_yscript_is_available", "+yscript_aot_backend_register", "+yscript_transpiler_is_available", "-yscript_ir_create", "-yscript_ir_validate", "-yscript_parse", "-yscript_ast_format", "-yscript_ir_lower_ast", "-yscript_vm_compile", "-yscript_vm_exec", "-script_yscript_vm_create_backend" },
        );
        // Without Visual Script Graph, zero graph bridge implementation symbols remain in libengine.
        if (!script_graph_enabled and target.result.ofmt == .elf) addSymbolCheck(
            b,
            test_step,
            libengine,
            &.{ "+yscript_graph_is_available", "-yscript_graph_from_source", "-yscript_graph_to_source", "-yscript_graph_sync_from_source", "-yscript_graph_auto_layout", "-yscript_graph_node_add", "-yscript_graph_link_connect" },
        );
        // Without networking, no OS socket calls, DNS, crypto, TLS, or WebRTC implementation symbols are left in the engine.
        // Note: prebuilt Rust accesskit.o pulls in getsockname/getaddrinfo from libstd when enabled.
        if (!net_enabled and target.result.ofmt == .elf) addSymbolCheck(
            b,
            test_step,
            libengine,
            if (accesskit_file != null)
                &.{ "+net_is_available", "+ynet_crypto_is_available", "+net_tls_is_available", "+net_http_is_available", "+net_ws_is_available", "+net_transport_webrtc_is_available", "+net_webrtc_signal_encode", "+net_repl_is_available", "+net_rpc_is_available", "+net_interest_is_available", "+net_pred_is_available", "+net_lag_comp_is_available", "-sendto", "-recvfrom", "-crypto_aead_", "-crypto_x25519", "-crypto_blake2b", "-crypto_chacha20", "-crypto_poly1305", "-mbedtls_", "-psa_", "-rtcCreate", "-juice_", "-usrsctp_", "-net_webrtc_create" }
            else
                &.{ "+net_is_available", "+ynet_crypto_is_available", "+net_tls_is_available", "+net_http_is_available", "+net_ws_is_available", "+net_transport_webrtc_is_available", "+net_webrtc_signal_encode", "+net_repl_is_available", "+net_rpc_is_available", "+net_interest_is_available", "+net_pred_is_available", "+net_lag_comp_is_available", "-sendto", "-recvfrom", "-getsockname", "-getaddrinfo", "-crypto_aead_", "-crypto_x25519", "-crypto_blake2b", "-crypto_chacha20", "-crypto_poly1305", "-mbedtls_", "-psa_", "-rtcCreate", "-juice_", "-usrsctp_", "-net_webrtc_create" },
        );
        // With default -Dnet=true -Dwebrtc=false, no native WebRTC/libdatachannel symbols are compiled into the engine.
        if (net_enabled and !webrtc_enabled and target.result.ofmt == .elf) addSymbolCheck(
            b,
            test_step,
            libengine,
            &.{ "+net_transport_webrtc_is_available", "-rtcCreate", "-juice_", "-usrsctp_", "-net_webrtc_create", "-_ZN3rtc" },
        );
        addSceneTests(b, test_step, target);
        const jolt_test_lib = try addPhysicsTests(b, io, test_step, target, physics_deterministic);
        try addPhysicsBenchmark(b, io, target, physics_deterministic);
        try addDeterminismTests(b, test_step, target, jolt_test_lib, physics_deterministic);
        try addTsanTests(b, io, target, physics_deterministic);

        // The UI's tests again, with its library instead of the engine.
        if (ui_ywmaa) {
            const test_ui_step = b.step("test-ui", "Run only the UI's tests without the engine, which are part of test");
            test_step.dependOn(test_ui_step);
            const ui_tests = b.addExecutable(.{
                .name = "ui_test",
                .root_module = b.createModule(.{
                    .target = target,
                    .optimize = optimize,
                    .link_libc = true,
                }),
            });
            for ([_][]const u8{ "engine/src", "test/src", "ywmaa_ui/src" }) |path| ui_tests.root_module.addIncludePath(b.path(path));
            const ui_test_flags = &.{ "-DYIMPORT", "-DYUI_YWMAA", "-DYUI_STANDALONE" };
            ui_tests.root_module.addCSourceFile(.{ .file = b.path("test/ui_standalone/main.c"), .flags = ui_test_flags });
            for ([_][]const u8{ "access", "html", "inspector", "language", "layout", "nav", "text", "text_edit", "text_layout", "theme", "widget" }) |name| {
                ui_tests.root_module.addCSourceFile(.{ .file = b.path(b.fmt("test/src/ui/ui_{s}_tests.c", .{name})), .flags = ui_test_flags });
            }
            ui_tests.root_module.addCSourceFile(.{ .file = b.path("test/src/core/language_tests.c"), .flags = ui_test_flags });
            const ui_test_library = if (ui_capacities == null) ui_library else try addUiLibrary(b, io, .static, target, optimize, engine_flags.items, null);
            ui_tests.root_module.linkLibrary(ui_test_library);
            test_ui_step.dependOn(&b.addRunArtifact(ui_tests).step);
            // A program that has a GPU, or no display, doesn't get the software painter.
            if (target.result.ofmt == .elf) addSymbolCheck(b, test_ui_step, ui_tests, &.{ "+ui_draw_build", "-ui_software_", "-ui_pixels_" });
            // Fails if the library needs something of the engine. A static library is never linked, so nothing else would notice.
            const ui_library_check = try addUiLibrary(b, io, .dynamic, target, optimize, engine_flags.items, null);
            test_ui_step.dependOn(&ui_library_check.step);
            const ui_test_font = addUiTestFont(b, try addUiFontTool(b, io));
            ui_tests.root_module.addCSourceFile(.{ .file = ui_test_font, .flags = ui_test_flags });
            unit_tests.root_module.addCSourceFile(.{ .file = ui_test_font, .flags = testbed_flags.items });
            try addUiPaintTest(b, io, test_ui_step, target, ui_test_font);
            try addUiPicturesTest(b, io, language_tool, test_ui_step, target);
            addEditorPicturesTest(b, test_step, target, optimize, &.{ editor_lib, libengine, ywmaa_ui_plugin, imgui_ui_plugin }, testbed_flags.items, wf.getDirectory());
            if (target.query.isNative() and target.result.cpu.arch == .x86_64 and target.result.os.tag == .linux) {
                try addUiPaintTest(b, io, test_ui_step, b.resolveTargetQuery(.{ .cpu_arch = .x86, .os_tag = .linux, .abi = .musl }), ui_test_font);
            }
            for ([_]bool{ false, true }) |font_in_program| {
                try addUiMemoryTest(b, io, test_ui_step, target, optimize, if (font_in_program) ui_test_font else null);
                // Again as a 32-bit program, with the memory use of a microcontroller.
                if (target.query.isNative() and target.result.cpu.arch == .x86_64 and target.result.os.tag == .linux) {
                    try addUiMemoryTest(b, io, test_ui_step, b.resolveTargetQuery(.{ .cpu_arch = .x86, .os_tag = .linux, .abi = .musl }), optimize, if (font_in_program) ui_test_font else null);
                }
            }
        }

        // Picture tests: `zig build pictures -Doptimize=ReleaseFast`, see test/pictures/main.zig.
        const pictures = b.addExecutable(.{
            .name = "pictures",
            .root_module = b.createModule(.{
                .root_source_file = b.path("test/pictures/main.zig"),
                .target = target,
                .optimize = .ReleaseSafe,
                .link_libc = true,
            }),
        });
        pictures.root_module.addIncludePath(b.path("engine/src"));
        pictures.root_module.addCSourceFile(.{ .file = b.path("test/pictures/stb_image.c") });
        const run_pictures = b.addRunArtifact(pictures);
        run_pictures.addDirectoryArg(b.graph.path(.install_bin, ""));
        run_pictures.addDirectoryArg(b.path("test/pictures/saved"));
        run_pictures.addDirectoryArg(b.graph.path(.install_prefix, "pictures"));
        run_pictures.addPassthruArgs();
        run_pictures.has_side_effects = true; // always run it again, and show what it prints
        run_pictures.step.dependOn(b.getInstallStep());
        const pictures_step = b.step("pictures", "Check that all render modes show the same picture");
        pictures_step.dependOn(&run_pictures.step);
    }
}

/// The library of a UI, without its sources.
fn addUiPlugin(b: *std.Build, name: []const u8, target: std.Build.ResolvedTarget, optimize: std.builtin.OptimizeMode, engine: *std.Build.Step.Compile) *std.Build.Step.Compile {
    const plugin = b.addLibrary(.{
        .linkage = .dynamic,
        .name = name,
        .root_module = b.createModule(.{
            .target = target,
            .optimize = optimize,
            .link_libc = true,
        }),
    });
    plugin.root_module.addIncludePath(b.path("engine/src"));
    plugin.root_module.linkLibrary(engine);
    plugin.root_module.addRPathSpecial("$ORIGIN");
    plugin.root_module.addRPathSpecial("$ORIGIN/../lib");
    return plugin;
}

/// The UI without the engine: ywmaa_ui/src/ui, and ywmaa_ui/standalone in place of the engine.
fn addUiLibrary(b: *std.Build, io: std.Io, linkage: std.builtin.LinkMode, target: std.Build.ResolvedTarget, optimize: std.builtin.OptimizeMode, base_flags: []const []const u8, capacities: ?[]const u8) !*std.Build.Step.Compile {
    var flags_list: std.ArrayList([]const u8) = .empty;
    try flags_list.appendSlice(b.allocator, base_flags);
    if (capacities) |header| try flags_list.append(b.allocator, b.fmt("-DUI_CAPACITIES=\"{s}\"", .{header}));
    const flags = flags_list.items;
    const library = b.addLibrary(.{
        .linkage = linkage,
        .name = "ywmaa_ui_standalone",
        .root_module = b.createModule(.{
            .target = target,
            .optimize = optimize,
            .link_libc = target.result.os.tag != .freestanding,
        }),
    });
    library.linker_allow_shlib_undefined = false;
    library.root_module.addIncludePath(b.path("engine/src"));
    library.root_module.addIncludePath(b.path("ywmaa_ui/src"));
    try addCSources(b, io, library.root_module, "ywmaa_ui/src/ui", flags);
    try addCSources(b, io, library.root_module, "ywmaa_ui/standalone", flags);
    for ([_][]const u8{ "language.c", "language_parse.c", "language_plural.c" }) |name| {
        library.root_module.addCSourceFile(.{ .file = b.path(b.fmt("engine/src/core/{s}", .{name})), .flags = flags });
    }
    library.root_module.addCSourceFile(.{ .file = b.path("engine/src/memory/tlsf.c"), .flags = flags });
    return library;
}

/// Standalone memory library: TLSF, YHEAP, ymemory, linear/pool/freelist, darray.
fn addMemoryLibrary(b: *std.Build, target: std.Build.ResolvedTarget, optimize: std.builtin.OptimizeMode, base_flags: []const []const u8) *std.Build.Step.Compile {
    var flags_list: std.ArrayList([]const u8) = .empty;
    flags_list.appendSlice(b.allocator, base_flags) catch @panic("OOM");
    if (target.result.os.tag == .freestanding) {
        flags_list.append(b.allocator, "-DYMEMORY_NO_THREADS") catch @panic("OOM");
    }
    const flags = flags_list.items;
    const library = b.addLibrary(.{
        .linkage = .static,
        .name = "ywmaa_memory",
        .root_module = b.createModule(.{
            .target = target,
            .optimize = optimize,
            .link_libc = target.result.os.tag != .freestanding,
        }),
    });
    library.root_module.addIncludePath(b.path("engine/src"));
    for ([_][]const u8{
        "engine/src/memory/tlsf.c",
        "engine/src/memory/yheap.c",
        "engine/src/core/ymemory.c",
        "engine/src/memory/linear_allocator.c",
        "engine/src/memory/pool_allocator.c",
        "engine/src/memory/scratch_arena.c",
        "engine/src/memory/freelist.c",
        "engine/src/data_structures/darray.c",
    }) |path| {
        library.root_module.addCSourceFile(.{ .file = b.path(path), .flags = flags });
    }
    return library;
}

/// Checks language files and writes them as C files: engine/tools/language_tool.c, for this computer.
fn addLanguageTool(b: *std.Build) *std.Build.Step.Compile {
    const tool = b.addExecutable(.{
        .name = "language_tool",
        .root_module = b.createModule(.{ .target = b.graph.host, .optimize = .ReleaseSafe, .link_libc = true }),
    });
    tool.root_module.addIncludePath(b.path("engine/src"));
    for ([_][]const u8{ "engine/tools/language_tool.c", "engine/src/core/language_parse.c", "engine/src/core/language_plural.c" }) |path| {
        tool.root_module.addCSourceFile(.{ .file = b.path(path), .flags = &.{ "-DYIMPORT", "-Wall", "-Werror" } });
    }
    return tool;
}

/// Works on the assets folder without the engine: engine/tools/asset_tool.c, for this computer.
fn addAssetTool(b: *std.Build) *std.Build.Step.Compile {
    const tool = b.addExecutable(.{
        .name = "asset_tool",
        .root_module = b.createModule(.{ .target = b.graph.host, .optimize = .ReleaseSafe, .link_libc = true }),
    });
    tool.root_module.addIncludePath(b.path("engine/src"));
    for ([_][]const u8{
        "engine/tools/asset_tool.c",
        "engine/src/assets/asset_cook_file.c",
        "engine/src/assets/asset_cook_model.c",
        "engine/src/assets/asset_cook_texture.c",
        "engine/src/assets/asset_cooked.c",
        "engine/src/assets/asset_cooker.c",
        "engine/src/assets/asset_doc.c",
        "engine/src/assets/asset_import.c",
        "engine/src/assets/asset_memory_analyzer.c",
        "engine/src/assets/asset_model.c",
        "engine/src/assets/asset_pak_writer.c",
        "engine/src/assets/asset_registry.c",
        "engine/src/assets/asset_types.c",
        "engine/src/assets/importers/importer_gltf.c",
        "engine/src/assets/importers/importer_obj.c",
        "engine/src/core/content_hash.c",
        "engine/src/core/uuid.c",
        "engine/src/core/ytext.c",
        "engine/src/data_structures/darray.c",
        "engine/src/io/filesystem.c",
        "engine/src/io/vfs.c",
        "engine/src/io/vfs_pak.c",
        "engine/src/math/geometry_utils.c",
        "engine/src/math/ymath.c",
        "engine/src/math/ysim_math.c",
        "engine/src/memory/linear_allocator.c",
        "engine/src/resources/cgltf.c",
        "engine/src/resources/image_decode.c",
        "engine/src/resources/image_mips.c",
        "engine/src/resources/texture_compress.c",
        "engine/src/resources/texture_format.c",
    }) |path| {
        // Checks for undefined behavior double the time that textures take.
        const is_picture_code = std.mem.startsWith(u8, path, "engine/src/resources/image_") or std.mem.startsWith(u8, path, "engine/src/resources/texture_");
        const flags: []const []const u8 = &.{ "-DYIMPORT", "-Wall", "-Werror", "-Wno-missing-braces" };
        const fast_flags: []const []const u8 = &.{ "-DYIMPORT", "-Wall", "-Werror", "-Wno-missing-braces", "-O3", "-fno-sanitize=undefined" };
        tool.root_module.addCSourceFile(.{ .file = b.path(path), .flags = if (is_picture_code) fast_flags else flags });
    }
    return tool;
}

/// Which files of the engine only programs with importers have. Those on the web still read pictures.
fn isImporterFile(path: []const u8, is_web: bool) bool {
    if (std.mem.startsWith(u8, path, "assets/importers/") or std.mem.startsWith(u8, path, "assets/asset_cook_")) return true;
    if (std.mem.eql(u8, path, "resources/image_decode.c")) return !is_web;
    for ([_][]const u8{ "assets/asset_cooker.c", "assets/asset_doc.c", "assets/asset_model.c", "assets/asset_pak_writer.c", "assets/asset_pak_project.c", "tools/apk_sign.c", "tools/project_export.c", "resources/cgltf.c", "resources/texture_compress.c" }) |name| {
        if (std.mem.eql(u8, path, name)) return true;
    }
    return false;
}

/// What apps have besides the files in assets/: cooked models and textures, and the list of all assets in place of the .import files. With
/// a manifest, also that with these files in it. Zig keeps the result until one of the files changes, and then only that one is
/// cooked again: the tool has its own cache in .ywmaa/cache/assets, as `zig build assets`.
fn addAppAssets(b: *std.Build, io: std.Io, tool: *std.Build.Step.Compile, target_name: []const u8, has_importers: bool, manifest: ?std.Build.LazyPath) !std.Build.LazyPath {
    const run = b.addRunArtifact(tool);
    run.setCwd(b.path("."));
    run.addArgs(&.{ "assets", b.fmt("--target={s}", .{target_name}), "--app" });
    const folder = run.addOutputDirectoryArg("app_assets");
    if (!has_importers) run.addArg("--cooked-only");
    if (manifest) |file| {
        run.addArg("--manifest");
        run.addFileArg(file);
    }
    // Models, what belongs to them, and the pictures.
    try addAssetInputs(b, io, run, &.{ ".glb", ".gltf", ".bin", ".obj", ".mtl", ".tga", ".png", ".jpg", ".bmp" });
    return folder;
}

/// Fails if an asset has no ID, or two have the same.
fn addAssetCheck(b: *std.Build, io: std.Io, tool: *std.Build.Step.Compile) !*std.Build.Step.Run {
    const run = b.addRunArtifact(tool);
    run.setCwd(b.path("."));
    run.addArgs(&.{ "assets", "--check" });
    run.expectExitCode(0);
    try addAssetInputs(b, io, run, &.{});
    return run;
}

/// Runs it again when a file was added, renamed or removed, or one that it reads has changed.
fn addAssetInputs(b: *std.Build, io: std.Io, run: *std.Build.Step.Run, more_suffixes: []const []const u8) !void {
    var dir = try std.Io.Dir.cwd().openDir(io, "assets", .{ .iterate = true });
    defer dir.close(io);
    var walker = try dir.walk(b.allocator);
    defer walker.deinit();
    b.dependOnDirectoryContents(.{ .cwd_relative = "assets" });
    var name_sum: u64 = 0; // the order differs between systems
    while (try walker.next(io)) |entry| {
        const path = b.pathJoin(&.{ "assets", entry.path });
        if (entry.kind == .directory) b.dependOnDirectoryContents(.{ .cwd_relative = path });
        if (entry.kind != .file) continue;
        name_sum +%= std.hash.Wyhash.hash(0, entry.path);
        for ([_][]const u8{ ".import", ".y_material", ".y_scene", ".y_sky", ".y_prefab", ".y_anim", ".y_anim_graph", ".yignore" }) |suffix| {
            if (std.mem.endsWith(u8, entry.basename, suffix)) run.addFileInput(b.path(path));
        }
        for (more_suffixes) |suffix| {
            if (std.mem.endsWith(u8, entry.basename, suffix)) run.addFileInput(b.path(path));
        }
    }
    run.setEnvironmentVariable("YWMAA_ASSET_NAMES", b.fmt("{x}", .{name_sum}));
}

/// Compares assets/languages with English, and with the keys that the testbed, the UI and the engine use.
fn addLanguageCheck(b: *std.Build, io: std.Io, tool: *std.Build.Step.Compile) !*std.Build.Step {
    const run = b.addRunArtifact(tool);
    run.addArg("--check");
    run.addFileArg(b.path("assets/languages/en.lang"));
    for ([_][]const u8{ "assets/languages", "testbed_lib/src", "ywmaa_ui/src/ui", "ywmaa_ui/src", "engine/src/platform" }, 0..) |path, i| {
        if (i == 1) run.addArg("--code");
        var dir = try std.Io.Dir.cwd().openDir(io, path, .{ .iterate = true });
        defer dir.close(io);
        b.dependOnDirectoryContents(.{ .cwd_relative = path });
        var files = dir.iterate();
        while (try files.next(io)) |file| {
            if (!std.mem.endsWith(u8, file.name, if (i == 0) ".lang" else ".c") or std.mem.eql(u8, file.name, "en.lang")) continue;
            run.addFileArg(b.path(b.pathJoin(&.{ path, file.name })));
        }
    }
    run.expectExitCode(0);
    return &run.step;
}

/// A language file as a C file with a `const LANGUAGE`.
fn addLanguageSource(b: *std.Build, tool: *std.Build.Step.Compile, code: []const u8) std.Build.LazyPath {
    const run = b.addRunArtifact(tool);
    run.addFileArg(b.path(b.fmt("assets/languages/{s}.lang", .{code})));
    run.addArgs(&.{ "--name", b.fmt("language_{s}", .{code}), "-o" });
    return run.addOutputFileArg(b.fmt("language_{s}.c", .{code}));
}

/// Writes a font as a C file: ywmaa_ui/tools/ui_font_tool.c, for this computer.
fn addUiFontTool(b: *std.Build, io: std.Io) !*std.Build.Step.Compile {
    const target = b.graph.host;
    const tool = b.addExecutable(.{
        .name = "ui_font_tool",
        .root_module = b.createModule(.{ .target = target, .optimize = .ReleaseSafe, .link_libc = true }),
    });
    for ([_][]const u8{ "engine/src", "ywmaa_ui/src", "ywmaa_ui/standalone" }) |path| tool.root_module.addIncludePath(b.path(path));
    tool.root_module.addCSourceFile(.{ .file = b.path("ywmaa_ui/tools/ui_font_tool.c"), .flags = &.{ "-DYIMPORT", "-Wall", "-Werror" } });
    tool.root_module.linkLibrary(try addUiLibrary(b, io, .static, target, .ReleaseSafe, &.{"-DYEXPORT"}, null));
    return tool;
}

/// The font of the tests: 18 pixels, English and Arabic.
fn addUiTestFont(b: *std.Build, tool: *std.Build.Step.Compile) std.Build.LazyPath {
    const run = b.addRunArtifact(tool);
    run.addFileArg(b.path("assets/fonts/NotoSansArabic-Regular.ttf"));
    run.addArgs(&.{ "--size", "18", "--characters", "latin,arabic", "--name", "test_font", "-o" });
    _ = run.captureStdOut(.{}); // only errors are worth reading
    return run.addOutputFileArg("ui_test_font.c");
}

/// The UI in little memory (test/ui_standalone/memory.c), with its library for small programs.
/// Without a font it reads a font file. With one it must not contain anything for files.
fn addUiMemoryTest(b: *std.Build, io: std.Io, test_step: *std.Build.Step, target: std.Build.ResolvedTarget, optimize: std.builtin.OptimizeMode, font: ?std.Build.LazyPath) !void {
    const small = "ui/ui_capacities_small.h";
    // 32-bit ARM and RISC-V align 8-byte numbers to 8 bytes, x86 only to 4.
    const flags: []const []const u8 = if (target.result.cpu.arch == .x86) &.{ "-DYEXPORT", "-malign-double" } else &.{"-DYEXPORT"};
    const library = try addUiLibrary(b, io, .static, target, optimize, flags, small);
    const memory_test = b.addExecutable(.{
        .name = b.fmt("ui_memory_test_{s}{s}", .{ if (font == null) "" else "font_", @tagName(target.result.cpu.arch) }),
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true, .strip = false }),
    });
    for ([_][]const u8{ "engine/src", "ywmaa_ui/src", "ywmaa_ui/standalone" }) |path| memory_test.root_module.addIncludePath(b.path(path));
    var test_flags: std.ArrayList([]const u8) = .empty;
    try test_flags.appendSlice(b.allocator, flags[1..]);
    try test_flags.appendSlice(b.allocator, &.{ "-DYIMPORT", "-DUI_CAPACITIES=\"" ++ small ++ "\"" });
    if (font) |file| {
        try test_flags.append(b.allocator, "-DUI_TEST_FONT");
        memory_test.root_module.addCSourceFile(.{ .file = file, .flags = test_flags.items });
    }
    memory_test.root_module.addCSourceFile(.{ .file = b.path("test/ui_standalone/memory.c"), .flags = test_flags.items });
    memory_test.root_module.linkLibrary(library);
    const run = b.addRunArtifact(memory_test);
    if (font == null) run.addFileArg(b.path("assets/fonts/NotoSansArabic-Regular.ttf"));
    test_step.dependOn(&run.step);
    if (target.result.ofmt != .elf) return;
    // What the linker took: the readers for font files only if the program adds one, and only the pixel format that is used.
    addSymbolCheck(b, test_step, memory_test, if (font == null) &.{ "+stbtt_", "+ui_fonts_family_add", "+fopen" } else &.{ "+ui_fonts_data_family_add", "-stbtt_", "-ui_fonts_family_add", "-fopen" });
    addSymbolCheck(b, test_step, memory_test, &.{ "+ui_software_draw", "+ui_pixels_rgb565", "-ui_pixels_rgba", "-ui_pixels_grey", "-ui_inspector_" });
}

/// Which functions a program has (+) and must not have (-): test/ui_standalone/symbols.c.
fn addSymbolCheck(b: *std.Build, test_step: *std.Build.Step, program: *std.Build.Step.Compile, wanted: []const []const u8) void {
    const symbols = b.addExecutable(.{
        .name = "symbols",
        .root_module = b.createModule(.{ .target = b.graph.host, .optimize = .ReleaseSafe, .link_libc = true }),
    });
    symbols.root_module.addCSourceFile(.{ .file = b.path("test/ui_standalone/symbols.c") });
    const check = b.addRunArtifact(symbols);
    check.addArtifactArg(program);
    check.addArgs(wanted);
    test_step.dependOn(&check.step);
}

/// The software painter against a painter in floats (test/ui_standalone/paint.c). Optimized, because it paints about
/// 5000 whole pictures.
fn addUiPaintTest(b: *std.Build, io: std.Io, test_step: *std.Build.Step, target: std.Build.ResolvedTarget, font: std.Build.LazyPath) !void {
    const paint_test = b.addExecutable(.{
        .name = b.fmt("ui_paint_test_{s}", .{@tagName(target.result.cpu.arch)}),
        .root_module = b.createModule(.{ .target = target, .optimize = .ReleaseSafe, .link_libc = true }),
    });
    for ([_][]const u8{ "engine/src", "ywmaa_ui/src", "ywmaa_ui/standalone" }) |path| paint_test.root_module.addIncludePath(b.path(path));
    const flags = &.{ "-DYIMPORT", "-Wall", "-Werror", "-Wno-missing-braces" };
    paint_test.root_module.addCSourceFile(.{ .file = b.path("test/ui_standalone/paint.c"), .flags = flags });
    paint_test.root_module.addCSourceFile(.{ .file = font, .flags = flags });
    paint_test.root_module.linkLibrary(try addUiLibrary(b, io, .static, target, .ReleaseSafe, &.{"-DYEXPORT"}, null));
    const run = b.addRunArtifact(paint_test);
    run.addFileArg(b.path("assets/fonts/NotoSansArabic-Regular.ttf"));
    test_step.dependOn(&run.step);
}

/// The UI's screens against saved pictures, drawn without a GPU: test/ui_pictures/main.zig. The tests only compare;
/// `zig build ui-pictures -- --update` saves them.
fn addUiPicturesTest(b: *std.Build, io: std.Io, language_tool: *std.Build.Step.Compile, test_step: *std.Build.Step, target: std.Build.ResolvedTarget) !void {
    const pictures = b.addExecutable(.{
        .name = "ui_pictures",
        .root_module = b.createModule(.{
            .root_source_file = b.path("test/ui_pictures/main.zig"),
            .target = target,
            .optimize = .ReleaseSafe,
            .link_libc = true,
        }),
    });
    for ([_][]const u8{ "engine/src", "ywmaa_ui/src", "ywmaa_ui/standalone" }) |path| pictures.root_module.addIncludePath(b.path(path));
    for ([_][]const u8{ "screens.c", "painter.c" }) |name| pictures.root_module.addCSourceFile(.{ .file = b.path(b.fmt("test/ui_pictures/{s}", .{name})), .flags = &.{ "-DYIMPORT", "-Wall", "-Werror", "-Wno-missing-braces" } });
    for ([_][]const u8{ "en", "ar" }) |code| pictures.root_module.addCSourceFile(.{ .file = addLanguageSource(b, language_tool, code), .flags = &.{"-DYIMPORT"} });
    pictures.root_module.addCSourceFile(.{ .file = b.path("test/pictures/stb_image.c") });
    pictures.root_module.linkLibrary(try addUiLibrary(b, io, .static, target, .ReleaseSafe, &.{"-DYEXPORT"}, null));
    const pictures_step = b.step("ui-pictures", "Compare the UI's screens with saved pictures, or save them: -- --update [names]");
    addPicturesRuns(b, pictures, test_step, pictures_step, "test/ui_pictures/saved", "ui-pictures", 1);
}

/// The editor's panes: `zig build editor-pictures`, painted as the UI's screens. Unlike those, with the whole engine.
fn addEditorPicturesTest(b: *std.Build, test_step: *std.Build.Step, target: std.Build.ResolvedTarget, optimize: std.builtin.OptimizeMode, libraries: []const ?*std.Build.Step.Compile, flags: []const []const u8, version_dir: std.Build.LazyPath) void {
    const pictures = b.addExecutable(.{
        .name = "editor_pictures",
        .root_module = b.createModule(.{
            .root_source_file = b.path("test/ui_pictures/main.zig"),
            .target = target,
            .optimize = optimize,
            .link_libc = true,
        }),
    });
    addEngineVersion(pictures.root_module, version_dir);
    for ([_][]const u8{ "engine/src", "ywmaa_ui/src", "editor_lib/src", "testbed_lib/src" }) |path| pictures.root_module.addIncludePath(b.path(path));
    for ([_][]const u8{ "test/editor_pictures/screens.c", "test/ui_pictures/painter.c", "testbed_lib/src/game_level_builder.c" }) |path| pictures.root_module.addCSourceFile(.{ .file = b.path(path), .flags = flags });
    pictures.root_module.addCSourceFile(.{ .file = b.path("test/pictures/stb_image.c") });
    for (libraries) |maybe_library| if (maybe_library) |library| pictures.root_module.linkLibrary(library);
    addPicturesRuns(b, pictures, test_step, b.step("editor-pictures", "Compare the editor's panes with saved pictures, or save them: -- --update [names]"), "test/editor_pictures/saved", "editor-pictures", 4);
}

/// `parts`: how many of them run at the same time, each with some of the screens.
fn addPicturesRuns(b: *std.Build, pictures: *std.Build.Step.Compile, test_step: *std.Build.Step, pictures_step: *std.Build.Step, saved: []const u8, out: []const u8, parts: u32) void {
    for ([_]*std.Build.Step{ test_step, pictures_step }) |step| for (0..parts) |part| {
        const run = b.addRunArtifact(pictures);
        run.addFileArg(b.path("assets/fonts/NotoSansArabic-Regular.ttf"));
        run.addFileArg(b.path("assets/fonts/Lucide.ttf"));
        run.addDirectoryArg(b.path(saved));
        run.addDirectoryArg(b.graph.path(.install_prefix, out));
        run.addArg(b.fmt("{d}/{d}", .{ part + 1, parts }));
        if (step == pictures_step) run.addPassthruArgs();
        run.has_side_effects = true; // the saved pictures may have changed, and it writes what differs
        step.dependOn(&run.step);
    };
}

/// The heap in small programs of its own: `zig build test-memory` and `zig build memory-benchmark`.
fn addMemoryTests(b: *std.Build, test_step: *std.Build.Step, target: std.Build.ResolvedTarget) !void {
    const memory_step = b.step("test-memory", "Run only the memory system's tests, which are part of test");
    test_step.dependOn(memory_step);
    memory_step.dependOn(&b.addRunArtifact(addMemoryProgram(b, "memory_test", "main.c", target, .ReleaseSafe, false, false, false)).step);
    memory_step.dependOn(&b.addRunArtifact(addMemoryProgram(b, "memory_test_malloc", "main.c", target, .ReleaseSafe, true, false, false)).step);
    memory_step.dependOn(&b.addRunArtifact(addMemoryProgram(b, "memory_test_nothreads", "main.c", target, .ReleaseSafe, false, true, false)).step);
    memory_step.dependOn(&b.addRunArtifact(addMemoryProgram(b, "memory_test_debug", "main.c", target, .ReleaseSafe, false, false, true)).step);
    memory_step.dependOn(&b.addRunArtifact(addMemoryProgram(b, "memory_test_debug_malloc", "main.c", target, .ReleaseSafe, true, false, true)).step);
    memory_step.dependOn(&b.addRunArtifact(addMemoryProgram(b, "memory_test_debug_nothreads", "main.c", target, .ReleaseSafe, false, true, true)).step);
    if (target.query.isNative() and target.result.cpu.arch == .x86_64 and target.result.os.tag == .linux) {
        const target_32 = b.resolveTargetQuery(.{ .cpu_arch = .x86, .os_tag = .linux, .abi = .musl });
        memory_step.dependOn(&b.addRunArtifact(addMemoryProgram(b, "memory_test_32", "main.c", target_32, .ReleaseSafe, false, false, false)).step);
        memory_step.dependOn(&b.addRunArtifact(addMemoryProgram(b, "memory_test_debug_32", "main.c", target_32, .ReleaseSafe, false, false, true)).step);
    }
    const benchmark_step = b.step("memory-benchmark", "Compare the engine's heap with malloc");
    const run_benchmark = b.addRunArtifact(addMemoryProgram(b, "memory_benchmark", "benchmark.c", target, .ReleaseFast, false, false, false));
    run_benchmark.addPassthruArgs();
    run_benchmark.has_side_effects = true;
    benchmark_step.dependOn(&run_benchmark.step);
}

fn addMemoryProgram(b: *std.Build, name: []const u8, main: []const u8, target: std.Build.ResolvedTarget, optimize: std.builtin.OptimizeMode, use_malloc: bool, no_threads: bool, debug_memory: bool) *std.Build.Step.Compile {
    const program = b.addExecutable(.{
        .name = name,
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
    });
    program.root_module.addIncludePath(b.path("engine/src"));
    var flags_list: std.ArrayList([]const u8) = .empty;
    flags_list.appendSlice(b.allocator, &.{ "-DYEXPORT", "-Wall", "-Werror" }) catch @panic("OOM");
    if (use_malloc) flags_list.append(b.allocator, "-DYMEMORY_MALLOC") catch @panic("OOM");
    if (no_threads) flags_list.append(b.allocator, "-DYMEMORY_NO_THREADS") catch @panic("OOM");
    if (debug_memory) flags_list.append(b.allocator, "-DYMEMORY_DEBUG=1") catch @panic("OOM");
    const flags = flags_list.items;
    for ([_][]const u8{ b.fmt("test/memory/{s}", .{main}), "test/memory/platform.c", "engine/src/core/ymemory.c", "engine/src/memory/tlsf.c", "engine/src/memory/yheap.c", "engine/src/memory/freelist.c", "engine/src/memory/linear_allocator.c", "engine/src/memory/pool_allocator.c", "engine/src/memory/scratch_arena.c", "engine/src/data_structures/darray.c" }) |path| {
        program.root_module.addCSourceFile(.{ .file = b.path(path), .flags = flags });
    }
    if (!no_threads) {
        program.root_module.addCSourceFile(.{ .file = b.path("engine/src/memory/small_blocks.c"), .flags = flags });
    }
    return program;
}

/// Job system v2 standalone tests: `zig build test-jobs` (threaded + -DYMEMORY_NO_THREADS, ReleaseSafe + Debug).
fn addJobTests(b: *std.Build, test_step: *std.Build.Step, target: std.Build.ResolvedTarget) void {
    const jobs_step = b.step("test-jobs", "Run only the job system v2 tests (threaded + no-threads, ReleaseSafe + Debug)");
    test_step.dependOn(jobs_step);
    jobs_step.dependOn(&b.addRunArtifact(addJobProgram(b, "job_test", target, .ReleaseSafe, false, false)).step);
    jobs_step.dependOn(&b.addRunArtifact(addJobProgram(b, "job_test_debug", target, .Debug, false, true)).step);
    jobs_step.dependOn(&b.addRunArtifact(addJobProgram(b, "job_test_nothreads", target, .ReleaseSafe, true, false)).step);
    jobs_step.dependOn(&b.addRunArtifact(addJobProgram(b, "job_test_debug_nothreads", target, .Debug, true, true)).step);
}

/// Parallel skeletal animation standalone tests: `zig build test-animation` (threaded + -DYMEMORY_NO_THREADS, ReleaseSafe + Debug).
fn addAnimationTests(b: *std.Build, test_step: *std.Build.Step, target: std.Build.ResolvedTarget) void {
    const anim_step = b.step("test-animation", "Run only the parallel animation tests (threaded + no-threads, ReleaseSafe + Debug)");
    test_step.dependOn(anim_step);
    anim_step.dependOn(&b.addRunArtifact(addAnimationProgram(b, "animation_test", target, .ReleaseSafe, false, false)).step);
    anim_step.dependOn(&b.addRunArtifact(addAnimationProgram(b, "animation_test_debug", target, .Debug, false, true)).step);
    anim_step.dependOn(&b.addRunArtifact(addAnimationProgram(b, "animation_test_nothreads", target, .ReleaseSafe, true, false)).step);
    anim_step.dependOn(&b.addRunArtifact(addAnimationProgram(b, "animation_test_debug_nothreads", target, .Debug, true, true)).step);
    const bench_step = b.step("animation-benchmark", "Benchmark 1,000 animated characters evaluating a full YANIM_GRAPH (1T vs parallel)");
    const bench = addAnimationProgram(b, "animation_benchmark", target, .ReleaseFast, false, false);
    const run_bench = b.addRunArtifact(bench);
    run_bench.has_side_effects = true;
    bench_step.dependOn(&run_bench.step);
}

fn addAnimationProgram(b: *std.Build, name: []const u8, target: std.Build.ResolvedTarget, optimize: std.builtin.OptimizeMode, no_threads: bool, debug_memory: bool) *std.Build.Step.Compile {
    const is_bench = std.mem.eql(u8, name, "animation_benchmark");
    const program = b.addExecutable(.{
        .name = name,
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
    });
    program.root_module.addIncludePath(b.path("engine/src"));
    program.root_module.addIncludePath(b.path("test/src"));
    var flags_list: std.ArrayList([]const u8) = .empty;
    flags_list.appendSlice(b.allocator, &.{ "-DYEXPORT", "-DYANIM_STANDALONE", "-Wall", "-Wpedantic", "-Werror", "-Wno-gnu", "-Wno-missing-braces" }) catch @panic("OOM");
    if (optimize == .debug) flags_list.append(b.allocator, "-D_DEBUG") catch @panic("OOM");
    if (no_threads) flags_list.append(b.allocator, "-DYMEMORY_NO_THREADS") catch @panic("OOM");
    flags_list.append(b.allocator, if (debug_memory) "-DYMEMORY_DEBUG=1" else "-DYMEMORY_DEBUG=0") catch @panic("OOM");
    const flags = flags_list.items;
    const entry_files: []const []const u8 = if (is_bench)
        &.{"test/animation/benchmark.c"}
    else
        &.{ "test/animation/main.c", "test/src/test_manager.c", "test/src/resources/animation_tests.c", "test/src/animation/yanim_curve_tests.c", "test/src/animation/yanim_root_motion_tests.c", "test/src/animation/yanim_graph_tests.c" };
    for (entry_files) |path| {
        program.root_module.addCSourceFile(.{ .file = b.path(path), .flags = flags });
    }
    for ([_][]const u8{
        "test/jobs/platform.c",
        "engine/src/animation/yanim_blend.c",
        "engine/src/animation/yanim_curve.c",
        "engine/src/animation/yanim_clip.c",
        "engine/src/animation/yanim_root_motion.c",
        "engine/src/animation/yanim_graph.c",
        "engine/src/core/yname.c",
        "engine/src/core/ytext.c",
        "engine/src/core/uuid.c",
        "engine/src/io/filesystem.c",
        "engine/src/io/vfs.c",
        "engine/src/systems/animation_clip.c",
        "engine/src/systems/animation_system.c",
        "engine/src/systems/job_system.c",
        "engine/src/platform/cpu_topology.c",
        "engine/src/core/thread_profiler.c",
        "engine/src/core/ythread_park.c",
        "engine/src/data_structures/ring_queue.c",
        "engine/src/data_structures/darray.c",
        "engine/src/memory/scratch_arena.c",
        "engine/src/memory/linear_allocator.c",
        "engine/src/core/ymemory.c",
        "engine/src/memory/tlsf.c",
        "engine/src/memory/yheap.c",
        "engine/src/math/ymath.c",
        "engine/src/math/ysim_math.c",
        "engine/src/math/transform.c",
        "engine/src/core/clock.c",
        "engine/src/core/ystring.c",
    }) |path| {
        program.root_module.addCSourceFile(.{ .file = b.path(path), .flags = flags });
    }
    if (!no_threads) {
        program.root_module.addCSourceFile(.{ .file = b.path("engine/src/memory/small_blocks.c"), .flags = flags });
    }
    return program;
}

/// Render extract & pipelined Render Thread standalone tests: `zig build test-render-extract` (threaded + -DYMEMORY_NO_THREADS, ReleaseSafe + Debug).
fn addRenderExtractTests(b: *std.Build, test_step: *std.Build.Step, target: std.Build.ResolvedTarget) void {
    const extract_step = b.step("test-render-extract", "Run only the render_extract & Render Thread tests (threaded + no-threads, ReleaseSafe + Debug)");
    test_step.dependOn(extract_step);
    extract_step.dependOn(&b.addRunArtifact(addRenderExtractProgram(b, "render_extract_test", target, .ReleaseSafe, false, false)).step);
    extract_step.dependOn(&b.addRunArtifact(addRenderExtractProgram(b, "render_extract_test_debug", target, .Debug, false, true)).step);
    extract_step.dependOn(&b.addRunArtifact(addRenderExtractProgram(b, "render_extract_test_nothreads", target, .ReleaseSafe, true, false)).step);
    extract_step.dependOn(&b.addRunArtifact(addRenderExtractProgram(b, "render_extract_test_debug_nothreads", target, .Debug, true, true)).step);
}

fn addRenderExtractProgram(b: *std.Build, name: []const u8, target: std.Build.ResolvedTarget, optimize: std.builtin.OptimizeMode, no_threads: bool, debug_memory: bool) *std.Build.Step.Compile {
    const program = b.addExecutable(.{
        .name = name,
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
    });
    program.root_module.addIncludePath(b.path("engine/src"));
    program.root_module.addIncludePath(b.path("test/src"));
    var flags_list: std.ArrayList([]const u8) = .empty;
    flags_list.appendSlice(b.allocator, &.{ "-DYEXPORT", "-Wall", "-Wpedantic", "-Werror", "-Wno-gnu", "-Wno-missing-braces" }) catch @panic("OOM");
    if (optimize == .debug) flags_list.append(b.allocator, "-D_DEBUG") catch @panic("OOM");
    if (no_threads) flags_list.append(b.allocator, "-DYMEMORY_NO_THREADS") catch @panic("OOM");
    flags_list.append(b.allocator, if (debug_memory) "-DYMEMORY_DEBUG=1" else "-DYMEMORY_DEBUG=0") catch @panic("OOM");
    const flags = flags_list.items;
    for ([_][]const u8{
        "test/render_extract/main.c",
        "test/jobs/platform.c",
        "test/src/test_manager.c",
        "test/src/renderer/render_extract_tests.c",
        "engine/src/renderer/render_extract.c",
        "engine/src/renderer/render_objects.c",
        "engine/src/renderer/material_buffer.c",
        "engine/src/platform/cpu_topology.c",
        "engine/src/core/thread_profiler.c",
        "engine/src/core/ythread_park.c",
        "engine/src/data_structures/darray.c",
        "engine/src/memory/linear_allocator.c",
        "engine/src/core/ymemory.c",
        "engine/src/memory/tlsf.c",
        "engine/src/memory/yheap.c",
        "engine/src/math/ymath.c",
        "engine/src/math/ysim_math.c",
        "engine/src/math/transform.c",
        "engine/src/core/clock.c",
        "engine/src/core/ystring.c",
    }) |path| {
        program.root_module.addCSourceFile(.{ .file = b.path(path), .flags = flags });
    }
    if (!no_threads) {
        program.root_module.addCSourceFile(.{ .file = b.path("engine/src/memory/small_blocks.c"), .flags = flags });
    }
    return program;
}

/// Parallel schedule DAG standalone tests: `zig build test-schedule` (threaded + -DYMEMORY_NO_THREADS, ReleaseSafe + Debug).
fn addScheduleTests(b: *std.Build, test_step: *std.Build.Step, target: std.Build.ResolvedTarget) void {
    const schedule_step = b.step("test-schedule", "Run only the parallel schedule DAG tests (threaded + no-threads, ReleaseSafe + Debug)");
    test_step.dependOn(schedule_step);
    schedule_step.dependOn(&b.addRunArtifact(addScheduleProgram(b, "schedule_test", target, .ReleaseSafe, false, false)).step);
    schedule_step.dependOn(&b.addRunArtifact(addScheduleProgram(b, "schedule_test_debug", target, .Debug, false, true)).step);
    schedule_step.dependOn(&b.addRunArtifact(addScheduleProgram(b, "schedule_test_nothreads", target, .ReleaseSafe, true, false)).step);
    schedule_step.dependOn(&b.addRunArtifact(addScheduleProgram(b, "schedule_test_debug_nothreads", target, .Debug, true, true)).step);
}

fn addScheduleProgram(b: *std.Build, name: []const u8, target: std.Build.ResolvedTarget, optimize: std.builtin.OptimizeMode, no_threads: bool, debug_memory: bool) *std.Build.Step.Compile {
    const program = b.addExecutable(.{
        .name = name,
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
    });
    program.root_module.addIncludePath(b.path("engine/src"));
    program.root_module.addIncludePath(b.path("test/src"));
    var flags_list: std.ArrayList([]const u8) = .empty;
    flags_list.appendSlice(b.allocator, &.{ "-DYEXPORT", "-Wall", "-Wpedantic", "-Werror", "-Wno-gnu", "-Wno-missing-braces", "-ffp-contract=off" }) catch @panic("OOM");
    if (optimize == .debug) flags_list.append(b.allocator, "-D_DEBUG") catch @panic("OOM");
    if (no_threads) flags_list.append(b.allocator, "-DYMEMORY_NO_THREADS") catch @panic("OOM");
    flags_list.append(b.allocator, if (debug_memory) "-DYMEMORY_DEBUG=1" else "-DYMEMORY_DEBUG=0") catch @panic("OOM");
    const flags = flags_list.items;
    for ([_][]const u8{
        "test/schedule/main.c",
        "test/memory/platform.c",
        "test/scene/engine_mock.c",
        "test/src/core/plugin_schedule_tests.c",
        "engine/src/core/plugin_schedule.c",
        "engine/src/core/yname.c",
        "engine/src/core/yreflect.c",
        "engine/src/math/ymath.c",
        "engine/src/math/ysim_math.c",
        "engine/src/scene/yecs.c",
        "engine/src/scene/yworld.c",
        "engine/src/scene/yworld_jobs.c",
        "engine/src/systems/job_system.c",
        "engine/src/platform/cpu_topology.c",
        "engine/src/core/thread_profiler.c",
        "engine/src/core/ythread_park.c",
        "engine/src/data_structures/ring_queue.c",
        "engine/src/core/ymemory.c",
        "engine/src/memory/tlsf.c",
        "engine/src/memory/yheap.c",
        "engine/src/memory/linear_allocator.c",
    }) |path| {
        program.root_module.addCSourceFile(.{ .file = b.path(path), .flags = flags });
    }
    if (!no_threads) {
        program.root_module.addCSourceFile(.{ .file = b.path("engine/src/memory/small_blocks.c"), .flags = flags });
    }
    return program;
}

/// The library that opens audio devices. Not the engine's code, so without its warnings, and its functions stay inside.
fn addMiniaudio(b: *std.Build, module: *std.Build.Module) void {
    module.addCSourceFile(.{
        .file = b.path("engine/src/audio/vendor/miniaudio.c"),
        .flags = &.{ "-DYAUDIO_MINIAUDIO", "-w", "-fvisibility=hidden", "-fno-sanitize=undefined" },
    });
}

/// Audio without the engine: `zig build test-audio`, which needs no device, and `zig build audio-tone` to hear it.
fn addAudioTests(b: *std.Build, test_step: *std.Build.Step, target: std.Build.ResolvedTarget, has_device: bool) void {
    const audio_step = b.step("test-audio", "Run only the audio tests, without a device (ReleaseSafe + Debug)");
    test_step.dependOn(audio_step);
    audio_step.dependOn(&b.addRunArtifact(addAudioProgram(b, "audio_test", target, .ReleaseSafe, false, has_device, false)).step);
    audio_step.dependOn(&b.addRunArtifact(addAudioProgram(b, "audio_test_debug", target, .Debug, true, has_device, false)).step);
    if (has_device) {
        const tone = b.addRunArtifact(addAudioProgram(b, "audio_tone", target, .Debug, true, true, true));
        tone.has_side_effects = true;
        b.step("audio-tone", "Play three tones through the default output: left, middle, right").dependOn(&tone.step);
    }
}

fn addAudioProgram(b: *std.Build, name: []const u8, target: std.Build.ResolvedTarget, optimize: std.builtin.OptimizeMode, debug_memory: bool, has_miniaudio: bool, is_tone: bool) *std.Build.Step.Compile {
    const program = b.addExecutable(.{
        .name = name,
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
    });
    program.root_module.addIncludePath(b.path("engine/src"));
    program.root_module.addIncludePath(b.path("test/src"));
    var flags_list: std.ArrayList([]const u8) = .empty;
    flags_list.appendSlice(b.allocator, &.{ "-DYEXPORT", "-Wall", "-Wpedantic", "-Werror", "-Wno-gnu", "-Wno-missing-braces" }) catch @panic("OOM");
    flags_list.append(b.allocator, if (debug_memory) "-DYMEMORY_DEBUG=1" else "-DYMEMORY_DEBUG=0") catch @panic("OOM");
    if (has_miniaudio) flags_list.append(b.allocator, "-DYAUDIO_MINIAUDIO") catch @panic("OOM");
    const flags = flags_list.items;
    for ([_][]const u8{
        "test/jobs/platform.c",
        "engine/src/audio/yaudio.c",
        "engine/src/audio/yaudio_bus.c",
        "engine/src/audio/yaudio_graph.c",
        "engine/src/audio/yaudio_ring.c",
        "engine/src/audio/yaudio_clip.c",
        "engine/src/audio/yaudio_stream.c",
        "engine/src/audio/yaudio_decoder.c",
        "engine/src/audio/yaudio_memory.c",
        "engine/src/io/filesystem.c",
        "engine/src/io/vfs.c",
        "engine/src/systems/job_system.c",
        "engine/src/platform/cpu_topology.c",
        "engine/src/core/thread_profiler.c",
        "engine/src/core/ythread_park.c",
        "engine/src/data_structures/ring_queue.c",
        "engine/src/audio/audio_backend_none.c",
        "engine/src/audio/audio_backend_miniaudio.c",
        "engine/src/core/ymemory.c",
        "engine/src/core/ystring.c",
        "engine/src/math/ymath.c",
        "engine/src/math/ysim_math.c",
        "engine/src/math/transform.c",
        "engine/src/data_structures/darray.c",
        "engine/src/core/clock.c",
        "engine/src/memory/tlsf.c",
        "engine/src/memory/yheap.c",
        "engine/src/memory/linear_allocator.c",
        "engine/src/memory/small_blocks.c",
    }) |path| {
        program.root_module.addCSourceFile(.{ .file = b.path(path), .flags = flags });
    }
    if (is_tone) {
        program.root_module.addCSourceFile(.{ .file = b.path("test/audio/tone.c"), .flags = flags });
    } else {
        for ([_][]const u8{ "test/audio/main.c", "test/src/test_manager.c", "test/src/audio/yaudio_tests.c", "test/src/audio/yaudio_graph_tests.c" }) |path| {
            program.root_module.addCSourceFile(.{ .file = b.path(path), .flags = flags });
        }
    }
    if (has_miniaudio) addMiniaudio(b, program.root_module);
    return program;
}

/// Proven C99 cryptography library (Monocypher 4.0.2). Third-party code: keep warnings off and symbols hidden.
fn addMonocypher(b: *std.Build, module: *std.Build.Module) void {
    module.addCSourceFile(.{
        .file = b.path("engine/src/net/vendor/monocypher.c"),
        .flags = &.{ "-w", "-fvisibility=hidden", "-fno-sanitize=undefined" },
    });
}

fn collectMbedTlsSources(b: *std.Build, io: std.Io) ![][]const u8 {
    const dir_path = "engine/thirdparty/mbedtls/library";
    var list: std.ArrayList([]const u8) = .empty;
    var dir = try std.Io.Dir.cwd().openDir(io, dir_path, .{ .iterate = true });
    defer dir.close(io);
    b.dependOnDirectoryContents(.{ .cwd_relative = dir_path });
    var it = dir.iterate();
    while (try it.next(io)) |entry| {
        if (entry.kind != .file or !std.mem.endsWith(u8, entry.name, ".c")) continue;
        try list.append(b.allocator, b.pathJoin(&.{ dir_path, entry.name }));
    }
    std.mem.sort([]const u8, list.items, {}, struct {
        fn lessThan(_: void, a: []const u8, c: []const u8) bool {
            return std.mem.lessThan(u8, a, c);
        }
    }.lessThan);
    return list.items;
}

/// Proven TLS 1.2/1.3 library (mbedTLS 3.6.8 LTS). Third-party code: keep warnings off and symbols hidden.
fn addMbedTls(b: *std.Build, io: std.Io, target: std.Build.ResolvedTarget, optimize: std.builtin.OptimizeMode, no_threads: bool) !*std.Build.Step.Compile {
    const lib = b.addLibrary(.{
        .linkage = .static,
        .name = if (no_threads) "mbedtls_nothreads" else "mbedtls",
        .root_module = b.createModule(.{
            .target = target,
            .optimize = if (optimize == .debug) .ReleaseSafe else optimize,
            .link_libc = true,
            .pic = true,
            .sanitize_c = .off,
        }),
    });
    lib.root_module.addIncludePath(b.path("engine/thirdparty/mbedtls"));
    lib.root_module.addIncludePath(b.path("engine/thirdparty/mbedtls/include"));
    lib.root_module.addIncludePath(b.path("engine/thirdparty/mbedtls/library"));
    var flags_list: std.ArrayList([]const u8) = .empty;
    try flags_list.appendSlice(b.allocator, &.{ "-w", "-fvisibility=hidden", "-fno-sanitize=undefined", "-DMBEDTLS_USER_CONFIG_FILE=\"ywmaa_mbedtls_config.h\"" });
    if (no_threads) try flags_list.append(b.allocator, "-DYMEMORY_NO_THREADS");
    const flags = flags_list.items;
    for (try collectMbedTlsSources(b, io)) |path| {
        lib.root_module.addCSourceFile(.{ .file = b.path(path), .flags = flags });
    }
    return lib;
}

/// Networking standalone tests: `zig build test-net` (threaded + -DYMEMORY_NO_THREADS, ReleaseSafe + Debug, and -DYNET_DISABLED).
fn addNetTests(b: *std.Build, io: std.Io, test_step: *std.Build.Step, target: std.Build.ResolvedTarget, webrtc_plugin: ?*std.Build.Step.Compile) !void {
    const net_step = b.step("test-net", "Run only the networking tests (threaded + no-threads, ReleaseSafe + Debug, and disabled)");
    test_step.dependOn(net_step);
    const mbedtls_threaded = try addMbedTls(b, io, target, .ReleaseSafe, false);
    const mbedtls_nothreads = try addMbedTls(b, io, target, .ReleaseSafe, true);
    const net_test_rs = addNetProgram(b, "net_test", target, .ReleaseSafe, false, false, false, mbedtls_threaded, webrtc_plugin);
    net_step.dependOn(&b.addRunArtifact(net_test_rs).step);
    net_step.dependOn(&b.addRunArtifact(addNetProgram(b, "net_test_debug", target, .Debug, false, true, false, mbedtls_threaded, webrtc_plugin)).step);
    net_step.dependOn(&b.addRunArtifact(addNetProgram(b, "net_test_nothreads", target, .ReleaseSafe, true, false, false, mbedtls_nothreads, null)).step);
    net_step.dependOn(&b.addRunArtifact(addNetProgram(b, "net_test_debug_nothreads", target, .Debug, true, true, false, mbedtls_nothreads, null)).step);
    const disabled = addNetProgram(b, "net_test_disabled", target, .ReleaseSafe, false, true, true, null, null);
    net_step.dependOn(&b.addRunArtifact(disabled).step);
    if (target.result.ofmt == .elf) {
        addSymbolCheck(b, net_step, disabled, &.{ "+net_is_available", "+ynet_crypto_is_available", "+net_tls_is_available", "+net_http_is_available", "+net_ws_is_available", "+net_transport_webrtc_is_available", "+net_webrtc_signal_encode", "+net_repl_is_available", "+net_rpc_is_available", "+net_interest_is_available", "+net_pred_is_available", "+net_lag_comp_is_available", "-sendto", "-recvfrom", "-getsockname", "-setsockopt", "-connect", "-listen", "-accept", "-getaddrinfo", "-crypto_aead_", "-crypto_x25519", "-crypto_blake2b", "-crypto_chacha20", "-crypto_poly1305", "-mbedtls_", "-psa_", "-rtcCreate", "-juice_", "-usrsctp_", "-net_webrtc_create" });
        if (webrtc_plugin == null) {
            addSymbolCheck(b, net_step, net_test_rs, &.{ "+net_transport_webrtc_is_available", "-rtcCreate", "-juice_", "-usrsctp_", "-net_webrtc_create", "-_ZN3rtc" });
        }
    }
}

fn addNetProgram(b: *std.Build, name: []const u8, target: std.Build.ResolvedTarget, optimize: std.builtin.OptimizeMode, no_threads: bool, debug_memory: bool, net_disabled: bool, mbedtls_lib: ?*std.Build.Step.Compile, webrtc_plugin: ?*std.Build.Step.Compile) *std.Build.Step.Compile {
    const program = b.addExecutable(.{
        .name = name,
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
    });
    program.root_module.addIncludePath(b.path("engine/src"));
    program.root_module.addIncludePath(b.path("test/src"));
    var flags_list: std.ArrayList([]const u8) = .empty;
    flags_list.appendSlice(b.allocator, &.{ "-DYEXPORT", "-Wall", "-Wpedantic", "-Werror", "-Wno-gnu", "-Wno-missing-braces" }) catch @panic("OOM");
    if (optimize == .debug) flags_list.append(b.allocator, "-D_DEBUG") catch @panic("OOM");
    if (no_threads) flags_list.append(b.allocator, "-DYMEMORY_NO_THREADS") catch @panic("OOM");
    if (net_disabled) flags_list.append(b.allocator, "-DYNET_DISABLED=1") catch @panic("OOM");
    if (!net_disabled and !no_threads and webrtc_plugin != null) {
        flags_list.appendSlice(b.allocator, &.{ "-DYNET_WEBRTC_NATIVE=1", "-DYNET_WEBRTC_DIRECT=1" }) catch @panic("OOM");
    }
    flags_list.append(b.allocator, if (debug_memory) "-DYMEMORY_DEBUG=1" else "-DYMEMORY_DEBUG=0") catch @panic("OOM");
    const flags = flags_list.items;
    for ([_][]const u8{
        "test/net/main.c",
        "test/jobs/platform.c",
        "test/src/test_manager.c",
        "test/src/net/net_tests.c",
        "test/src/net/ybitstream_tests.c",
        "test/src/net/net_socket_tests.c",
        "test/src/net/net_transport_tests.c",
        "test/src/net/ynet_crypto_tests.c",
        "test/src/net/ynet_tests.c",
        "test/src/net/net_tls_tests.c",
        "test/src/net/net_http_tests.c",
        "test/src/net/net_ws_tests.c",
        "test/src/net/net_webrtc_tests.c",
        "test/src/net/net_replication_tests.c",
        "test/src/net/net_rpc_tests.c",
        "test/src/net/net_interest_tests.c",
        "test/src/net/net_prediction_tests.c",
        "test/src/net/net_lag_comp_tests.c",
        "engine/src/net/net_socket.c",
        "engine/src/net/net_transport.c",
        "engine/src/net/net_transport_udp.c",
        "engine/src/net/net_transport_sim.c",
        "engine/src/net/net_transport_ws.c",
        "engine/src/net/net_transport_webrtc.c",
        "engine/src/net/net_webrtc_signal.c",
        "engine/src/net/net_tls.c",
        "engine/src/net/net_http.c",
        "engine/src/net/net_ws.c",
        "engine/src/net/net_replication.c",
        "engine/src/net/net_rpc.c",
        "engine/src/net/net_interest.c",
        "engine/src/net/net_prediction.c",
        "engine/src/net/net_lag_comp.c",
        "engine/src/net/ybitstream.c",
        "engine/src/net/ynet_crypto.c",
        "engine/src/net/ynet_channels.c",
        "engine/src/net/ynet.c",
        "engine/src/scene/yworld.c",
        "engine/src/scene/yecs.c",
        "engine/src/core/yreflect.c",
        "engine/src/core/yname.c",
        "engine/src/core/uuid.c",
        "engine/src/systems/job_system.c",
        "engine/src/platform/cpu_topology.c",
        "engine/src/core/thread_profiler.c",
        "engine/src/core/ythread_park.c",
        "engine/src/data_structures/ring_queue.c",
        "engine/src/core/ymemory.c",
        "engine/src/core/clock.c",
        "engine/src/core/ystring.c",
        "engine/src/math/ymath.c",
        "engine/src/math/ysim_math.c",
        "engine/src/math/transform.c",
        "engine/src/data_structures/darray.c",
        "engine/src/memory/tlsf.c",
        "engine/src/memory/yheap.c",
        "engine/src/memory/linear_allocator.c",
        "engine/src/memory/pool_allocator.c",
    }) |path| {
        program.root_module.addCSourceFile(.{ .file = b.path(path), .flags = flags });
    }
    if (!no_threads) {
        program.root_module.addCSourceFile(.{ .file = b.path("engine/src/memory/small_blocks.c"), .flags = flags });
    }
    if (!net_disabled) {
        addMonocypher(b, program.root_module);
        program.root_module.addIncludePath(b.path("engine/thirdparty/mbedtls"));
        program.root_module.addIncludePath(b.path("engine/thirdparty/mbedtls/include"));
        program.root_module.addIncludePath(b.path("engine/thirdparty/mbedtls/library"));
        program.root_module.addCMacro("MBEDTLS_USER_CONFIG_FILE", "\"ywmaa_mbedtls_config.h\"");
        if (mbedtls_lib) |ml| program.root_module.linkLibrary(ml);
        if (!no_threads) {
            if (webrtc_plugin) |wp| {
                program.root_module.linkLibrary(wp);
                program.root_module.addRPathSpecial("$ORIGIN");
                program.root_module.addRPathSpecial("$ORIGIN/../lib");
            }
        }
    }
    if (target.result.os.tag == .windows and !net_disabled) {
        program.root_module.linkSystemLibrary("ws2_32", .{});
        program.root_module.linkSystemLibrary("bcrypt", .{});
        program.root_module.linkSystemLibrary("crypt32", .{});
    }
    return program;
}

/// Optional native WebRTC DataChannel plugin (libdatachannel v0.25.0 + libjuice + usrsctp + mbedTLS DTLS).
/// Only built when -Dwebrtc=true on non-Web targets. Exports only `net_webrtc_create`.
fn addWebRtcPlugin(b: *std.Build, io: std.Io, target: std.Build.ResolvedTarget, optimize: std.builtin.OptimizeMode, ndk_sysroot: ?[]const u8) !*std.Build.Step.Compile {
    const is_debug = optimize == .debug;
    const is_win = target.result.os.tag == .windows;
    const is_apple = target.result.os.tag == .macos or target.result.os.tag == .ios;
    const opt_mode: std.builtin.OptimizeMode = if (is_debug) .ReleaseSafe else optimize;

    // 1. Plugin-private mbedTLS 3.6.8 with DTLS 1.2 + SRTP + X509 write (reusing engine/thirdparty/mbedtls/library).
    const mbedtls_rtc = b.addLibrary(.{
        .linkage = .static,
        .name = "mbedtls_webrtc",
        .root_module = b.createModule(.{
            .target = target,
            .optimize = opt_mode,
            .link_libc = true,
            .pic = true,
            .sanitize_c = .off,
        }),
    });
    mbedtls_rtc.root_module.addIncludePath(b.path("net_webrtc/src"));
    mbedtls_rtc.root_module.addIncludePath(b.path("engine/thirdparty/mbedtls/include"));
    mbedtls_rtc.root_module.addIncludePath(b.path("engine/thirdparty/mbedtls/library"));
    const mbedtls_rtc_flags: []const []const u8 = &.{
        "-w",
        "-fvisibility=hidden",
        "-fno-sanitize=undefined",
        "-DMBEDTLS_USER_CONFIG_FILE=\"ywmaa_mbedtls_webrtc_config.h\"",
    };
    for (try collectMbedTlsSources(b, io)) |path| {
        mbedtls_rtc.root_module.addCSourceFile(.{ .file = b.path(path), .flags = mbedtls_rtc_flags });
    }

    // 2. libjuice (ICE/STUN/TURN in C11).
    const libjuice = b.addLibrary(.{
        .linkage = .static,
        .name = "juice_webrtc",
        .root_module = b.createModule(.{
            .target = target,
            .optimize = opt_mode,
            .link_libc = true,
            .pic = true,
            .sanitize_c = .off,
        }),
    });
    libjuice.root_module.addIncludePath(b.path("net_webrtc/thirdparty/libjuice/include"));
    libjuice.root_module.addIncludePath(b.path("net_webrtc/thirdparty/libjuice/include/juice"));
    libjuice.root_module.addIncludePath(b.path("net_webrtc/thirdparty/libjuice/src"));
    var juice_flags: std.ArrayList([]const u8) = .empty;
    try juice_flags.appendSlice(b.allocator, &.{
        "-std=c11",
        "-w",
        "-fvisibility=hidden",
        "-fno-sanitize=undefined",
        "-DUSE_NETTLE=0",
        "-DNO_SERVER",
        "-DJUICE_STATIC",
        "-DJUICE_EXPORTS",
        "-DJUICE_ENABLE_LOCALHOST_ADDRESS=1",
    });
    if (is_win) {
        try juice_flags.appendSlice(b.allocator, &.{ "-DWIN32_LEAN_AND_MEAN", "-D_WIN32_WINNT=0x0601" });
    } else if (!is_apple) {
        try juice_flags.append(b.allocator, "-D_GNU_SOURCE");
    }
    const juice_srcs = [_][]const u8{
        "net_webrtc/thirdparty/libjuice/src/addr.c",
        "net_webrtc/thirdparty/libjuice/src/agent.c",
        "net_webrtc/thirdparty/libjuice/src/base64.c",
        "net_webrtc/thirdparty/libjuice/src/conn.c",
        "net_webrtc/thirdparty/libjuice/src/conn_mux.c",
        "net_webrtc/thirdparty/libjuice/src/conn_poll.c",
        "net_webrtc/thirdparty/libjuice/src/conn_thread.c",
        "net_webrtc/thirdparty/libjuice/src/const_time.c",
        "net_webrtc/thirdparty/libjuice/src/crc32.c",
        "net_webrtc/thirdparty/libjuice/src/hash.c",
        "net_webrtc/thirdparty/libjuice/src/hmac.c",
        "net_webrtc/thirdparty/libjuice/src/ice.c",
        "net_webrtc/thirdparty/libjuice/src/juice.c",
        "net_webrtc/thirdparty/libjuice/src/log.c",
        "net_webrtc/thirdparty/libjuice/src/random.c",
        "net_webrtc/thirdparty/libjuice/src/server.c",
        "net_webrtc/thirdparty/libjuice/src/stun.c",
        "net_webrtc/thirdparty/libjuice/src/tcp.c",
        "net_webrtc/thirdparty/libjuice/src/timestamp.c",
        "net_webrtc/thirdparty/libjuice/src/turn.c",
        "net_webrtc/thirdparty/libjuice/src/udp.c",
    };
    for (juice_srcs) |path| {
        libjuice.root_module.addCSourceFile(.{ .file = b.path(path), .flags = juice_flags.items });
    }

    // 3. usrsctp (userspace SCTP for WebRTC DataChannels).
    const libusrsctp = b.addLibrary(.{
        .linkage = .static,
        .name = "usrsctp_webrtc",
        .root_module = b.createModule(.{
            .target = target,
            .optimize = opt_mode,
            .link_libc = true,
            .pic = true,
            .sanitize_c = .off,
        }),
    });
    libusrsctp.root_module.addIncludePath(b.path("net_webrtc/thirdparty/usrsctp/usrsctplib"));
    var sctp_flags: std.ArrayList([]const u8) = .empty;
    try sctp_flags.appendSlice(b.allocator, &.{
        "-w",
        "-fvisibility=hidden",
        "-fno-sanitize=undefined",
        "-D__Userspace__",
        "-DSCTP_SIMPLE_ALLOCATOR",
        "-DSCTP_PROCESS_LEVEL_LOCKS",
        "-DSCTP_STDINT_INCLUDE=<stdint.h>",
    });
    if (is_win) {
        try sctp_flags.appendSlice(b.allocator, &.{ "-DWIN32_LEAN_AND_MEAN", "-D_WIN32_WINNT=0x0601" });
    } else if (is_apple) {
        try sctp_flags.append(b.allocator, "-D__APPLE_USE_RFC_2292");
    } else {
        try sctp_flags.append(b.allocator, "-D_GNU_SOURCE");
    }
    const sctp_srcs = [_][]const u8{
        "net_webrtc/thirdparty/usrsctp/usrsctplib/netinet6/sctp6_usrreq.c",
        "net_webrtc/thirdparty/usrsctp/usrsctplib/netinet/sctp_asconf.c",
        "net_webrtc/thirdparty/usrsctp/usrsctplib/netinet/sctp_auth.c",
        "net_webrtc/thirdparty/usrsctp/usrsctplib/netinet/sctp_bsd_addr.c",
        "net_webrtc/thirdparty/usrsctp/usrsctplib/netinet/sctp_callout.c",
        "net_webrtc/thirdparty/usrsctp/usrsctplib/netinet/sctp_cc_functions.c",
        "net_webrtc/thirdparty/usrsctp/usrsctplib/netinet/sctp_crc32.c",
        "net_webrtc/thirdparty/usrsctp/usrsctplib/netinet/sctp_indata.c",
        "net_webrtc/thirdparty/usrsctp/usrsctplib/netinet/sctp_input.c",
        "net_webrtc/thirdparty/usrsctp/usrsctplib/netinet/sctp_output.c",
        "net_webrtc/thirdparty/usrsctp/usrsctplib/netinet/sctp_pcb.c",
        "net_webrtc/thirdparty/usrsctp/usrsctplib/netinet/sctp_peeloff.c",
        "net_webrtc/thirdparty/usrsctp/usrsctplib/netinet/sctp_sha1.c",
        "net_webrtc/thirdparty/usrsctp/usrsctplib/netinet/sctp_ss_functions.c",
        "net_webrtc/thirdparty/usrsctp/usrsctplib/netinet/sctp_sysctl.c",
        "net_webrtc/thirdparty/usrsctp/usrsctplib/netinet/sctp_timer.c",
        "net_webrtc/thirdparty/usrsctp/usrsctplib/netinet/sctp_userspace.c",
        "net_webrtc/thirdparty/usrsctp/usrsctplib/netinet/sctp_usrreq.c",
        "net_webrtc/thirdparty/usrsctp/usrsctplib/netinet/sctputil.c",
        "net_webrtc/thirdparty/usrsctp/usrsctplib/user_environment.c",
        "net_webrtc/thirdparty/usrsctp/usrsctplib/user_mbuf.c",
        "net_webrtc/thirdparty/usrsctp/usrsctplib/user_recv_thread.c",
        "net_webrtc/thirdparty/usrsctp/usrsctplib/user_socket.c",
    };
    for (sctp_srcs) |path| {
        libusrsctp.root_module.addCSourceFile(.{ .file = b.path(path), .flags = sctp_flags.items });
    }

    // 4. Shared plugin library net_webrtc (libdatachannel v0.25.0 + thin C++ wrapper).
    const plugin = b.addLibrary(.{
        .linkage = .dynamic,
        .name = "net_webrtc",
        .root_module = b.createModule(.{
            .target = target,
            .optimize = opt_mode,
            .link_libc = true,
            .link_libcpp = if (ndk_sysroot != null) null else true,
            .strip = if (is_debug) null else true,
            .sanitize_c = .off,
        }),
    });
    const mod = plugin.root_module;
    mod.addIncludePath(b.path("engine/src"));
    mod.addIncludePath(b.path("net_webrtc/src"));
    mod.addIncludePath(b.path("engine/thirdparty/mbedtls/include"));
    mod.addIncludePath(b.path("net_webrtc/thirdparty/libdatachannel/include"));
    mod.addIncludePath(b.path("net_webrtc/thirdparty/libdatachannel/include/rtc"));
    mod.addIncludePath(b.path("net_webrtc/thirdparty/libdatachannel/src"));
    mod.addIncludePath(b.path("net_webrtc/thirdparty/libdatachannel/src/impl"));
    mod.addIncludePath(b.path("net_webrtc/thirdparty/libjuice/include"));
    mod.addIncludePath(b.path("net_webrtc/thirdparty/usrsctp/usrsctplib"));
    mod.addIncludePath(b.path("net_webrtc/thirdparty/plog/include"));

    var common_cxx: std.ArrayList([]const u8) = .empty;
    if (ndk_sysroot) |sysroot| {
        const triple = switch (target.result.cpu.arch) {
            .aarch64 => "aarch64-linux-android",
            .arm => "arm-linux-androideabi",
            .x86_64 => "x86_64-linux-android",
            .x86 => "i686-linux-android",
            else => return error.UnsupportedAndroidArch,
        };
        mod.addIncludePath(.{ .cwd_relative = b.pathJoin(&.{ sysroot, "usr", "include", "c++", "v1" }) });
        for ([_][]const u8{ "libc++_static.a", "libc++abi.a" }) |name| {
            mod.addObjectFile(.{ .cwd_relative = b.pathJoin(&.{ sysroot, "usr", "lib", triple, name }) });
        }
        mod.addObjectFile(.{ .cwd_relative = try findNdkLibUnwind(b, io, sysroot, target) });
        try common_cxx.append(b.allocator, "-nostdinc++");
    }
    try common_cxx.appendSlice(b.allocator, &.{
        "-std=c++17",
        "-fvisibility=hidden",
        "-fvisibility-inlines-hidden",
        "-fno-sanitize=undefined",
        "-DRTC_STATIC=1",
        "-DRTC_ENABLE_MEDIA=0",
        "-DRTC_ENABLE_WEBSOCKET=0",
        "-DUSE_MBEDTLS=1",
        "-DUSE_NICE=0",
        "-DJUICE_STATIC",
        "-DMBEDTLS_USER_CONFIG_FILE=\"ywmaa_mbedtls_webrtc_config.h\"",
    });
    if (is_win) {
        try common_cxx.appendSlice(b.allocator, &.{ "-DWIN32_LEAN_AND_MEAN", "-DNOMINMAX" });
    }

    var dc_flags: std.ArrayList([]const u8) = .empty;
    try dc_flags.appendSlice(b.allocator, common_cxx.items);
    try dc_flags.append(b.allocator, "-w");
    const dc_srcs = [_][]const u8{
        "net_webrtc/thirdparty/libdatachannel/src/candidate.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/capi.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/channel.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/configuration.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/datachannel.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/description.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/global.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/iceudpmuxlistener.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/mediahandler.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/message.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/peerconnection.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/rtp.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/track.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/impl/certificate.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/impl/channel.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/impl/datachannel.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/impl/dtlssrtptransport.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/impl/dtlstransport.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/impl/icetransport.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/impl/iceudpmuxlistener.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/impl/init.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/impl/logcounter.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/impl/peerconnection.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/impl/pollinterrupter.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/impl/pollservice.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/impl/processor.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/impl/sctptransport.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/impl/sha.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/impl/threadpool.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/impl/tls.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/impl/track.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/impl/transport.cpp",
        "net_webrtc/thirdparty/libdatachannel/src/impl/utils.cpp",
    };
    for (dc_srcs) |path| {
        mod.addCSourceFile(.{ .file = b.path(path), .flags = dc_flags.items });
    }

    var wrap_flags: std.ArrayList([]const u8) = .empty;
    try wrap_flags.appendSlice(b.allocator, common_cxx.items);
    try wrap_flags.appendSlice(b.allocator, &.{ "-DYEXPORT", "-Wall", "-Werror" });
    mod.addCSourceFile(.{ .file = b.path("net_webrtc/src/net_webrtc_plugin_main.cpp"), .flags = wrap_flags.items });

    mod.linkLibrary(mbedtls_rtc);
    mod.linkLibrary(libjuice);
    mod.linkLibrary(libusrsctp);
    if (is_win) {
        mod.linkSystemLibrary("ws2_32", .{});
        mod.linkSystemLibrary("bcrypt", .{});
        mod.linkSystemLibrary("iphlpapi", .{});
    }
    return plugin;
}

/// Minimal vendored WAMR-2.4.6 classic interpreter + YHEAP platform layer (pure C, zero assembly).
fn addScriptWasmLib(
    b: *std.Build,
    target: std.Build.ResolvedTarget,
    optimize: std.builtin.OptimizeMode,
    no_threads: bool,
    debug_memory: bool,
    pic: bool,
    version_dir: std.Build.LazyPath,
) *std.Build.Step.Compile {
    const lib = b.addLibrary(.{
        .name = if (no_threads) "script_wasm_nt" else "script_wasm",
        .linkage = .static,
        .root_module = b.createModule(.{
            .target = target,
            .optimize = optimize,
            .link_libc = true,
            .pic = pic,
            .sanitize_c = .off,
        }),
    });
    const mod = lib.root_module;
    addEngineVersion(mod, version_dir);
    for ([_][]const u8{
        "engine/src",
        "script_wasm/src",
        "script_wasm/src/platform_ywmaa",
        "script_wasm/thirdparty/wamr/core",
        "script_wasm/thirdparty/wamr/core/iwasm/include",
        "script_wasm/thirdparty/wamr/core/iwasm/common",
        "script_wasm/thirdparty/wamr/core/iwasm/interpreter",
        "script_wasm/thirdparty/wamr/core/shared/utils",
        "script_wasm/thirdparty/wamr/core/shared/mem-alloc",
        "script_wasm/thirdparty/wamr/core/shared/platform/include",
    }) |inc| {
        mod.addIncludePath(b.path(inc));
    }

    const arch_macro: []const u8 = switch (target.result.cpu.arch) {
        .x86_64 => "-DBUILD_TARGET_X86_64",
        .aarch64 => "-DBUILD_TARGET_AARCH64",
        .arm => "-DBUILD_TARGET_ARM",
        .x86 => "-DBUILD_TARGET_X86_32",
        .riscv64 => "-DBUILD_TARGET_RISCV64_LP64D",
        .riscv32 => "-DBUILD_TARGET_RISCV32_ILP32",
        else => "-DBUILD_TARGET_X86_64",
    };

    var wamr_flags: std.ArrayList([]const u8) = .empty;
    wamr_flags.appendSlice(b.allocator, &.{
        "-w",
        "-fvisibility=hidden",
        "-fno-sanitize=undefined",
        "-DBH_MALLOC=wasm_runtime_malloc",
        "-DBH_FREE=wasm_runtime_free",
        "-DWASM_ENABLE_INTERP=1",
        "-DWASM_ENABLE_FAST_INTERP=0",
        "-DWASM_ENABLE_AOT=0",
        "-DWASM_ENABLE_JIT=0",
        "-DWASM_ENABLE_FAST_JIT=0",
        "-DWASM_ENABLE_BULK_MEMORY=1",
        "-DWASM_ENABLE_HW_BOUND_CHECK=0",
        "-DWASM_ENABLE_FUEL=1",
        "-DWASM_ENABLE_INSTRUCTION_METERING=0",
        "-DWASM_ENABLE_LIBC_BUILTIN=0",
        "-DWASM_ENABLE_LIBC_WASI=0",
        "-DWASM_ENABLE_MULTI_MODULE=0",
        "-DWASM_ENABLE_SHARED_MEMORY=0",
        "-DWASM_ENABLE_THREAD_MGR=0",
        "-DWAMR_BUILD_INVOKE_NATIVE_GENERAL=1",
        arch_macro,
    }) catch @panic("OOM");
    if (no_threads) wamr_flags.append(b.allocator, "-DYMEMORY_NO_THREADS") catch @panic("OOM");
    wamr_flags.append(b.allocator, if (debug_memory) "-DYMEMORY_DEBUG=1" else "-DYMEMORY_DEBUG=0") catch @panic("OOM");

    const wamr_srcs = [_][]const u8{
        "script_wasm/thirdparty/wamr/core/iwasm/common/arch/invokeNative_general.c",
        "script_wasm/thirdparty/wamr/core/iwasm/common/wasm_application.c",
        "script_wasm/thirdparty/wamr/core/iwasm/common/wasm_blocking_op.c",
        "script_wasm/thirdparty/wamr/core/iwasm/common/wasm_exec_env.c",
        "script_wasm/thirdparty/wamr/core/iwasm/common/wasm_loader_common.c",
        "script_wasm/thirdparty/wamr/core/iwasm/common/wasm_memory.c",
        "script_wasm/thirdparty/wamr/core/iwasm/common/wasm_native.c",
        "script_wasm/thirdparty/wamr/core/iwasm/common/wasm_runtime_common.c",
        "script_wasm/thirdparty/wamr/core/iwasm/interpreter/wasm_interp_classic.c",
        "script_wasm/thirdparty/wamr/core/iwasm/interpreter/wasm_loader.c",
        "script_wasm/thirdparty/wamr/core/iwasm/interpreter/wasm_runtime.c",
        "script_wasm/thirdparty/wamr/core/shared/mem-alloc/ems/ems_alloc.c",
        "script_wasm/thirdparty/wamr/core/shared/mem-alloc/ems/ems_gc.c",
        "script_wasm/thirdparty/wamr/core/shared/mem-alloc/ems/ems_hmu.c",
        "script_wasm/thirdparty/wamr/core/shared/mem-alloc/ems/ems_kfc.c",
        "script_wasm/thirdparty/wamr/core/shared/mem-alloc/mem_alloc.c",
        "script_wasm/thirdparty/wamr/core/shared/utils/bh_assert.c",
        "script_wasm/thirdparty/wamr/core/shared/utils/bh_bitmap.c",
        "script_wasm/thirdparty/wamr/core/shared/utils/bh_common.c",
        "script_wasm/thirdparty/wamr/core/shared/utils/bh_hashmap.c",
        "script_wasm/thirdparty/wamr/core/shared/utils/bh_leb128.c",
        "script_wasm/thirdparty/wamr/core/shared/utils/bh_list.c",
        "script_wasm/thirdparty/wamr/core/shared/utils/bh_log.c",
        "script_wasm/thirdparty/wamr/core/shared/utils/bh_queue.c",
        "script_wasm/thirdparty/wamr/core/shared/utils/bh_vector.c",
        "script_wasm/thirdparty/wamr/core/shared/utils/runtime_timer.c",
    };
    for (wamr_srcs) |path| {
        mod.addCSourceFile(.{ .file = b.path(path), .flags = wamr_flags.items });
    }

    var wrap_flags: std.ArrayList([]const u8) = .empty;
    wrap_flags.appendSlice(b.allocator, &.{
        "-DYEXPORT",
        "-fvisibility=hidden",
        "-Wall",
        "-Wpedantic",
        "-Werror",
        "-Wno-gnu",
        "-Wno-missing-braces",
        "-DBH_MALLOC=wasm_runtime_malloc",
        "-DBH_FREE=wasm_runtime_free",
        "-DWASM_ENABLE_INTERP=1",
        "-DWASM_ENABLE_FUEL=1",
        "-DWASM_ENABLE_INSTRUCTION_METERING=0",
        "-DWASM_ENABLE_THREAD_MGR=0",
        "-DWASM_ENABLE_MULTI_MODULE=0",
        "-DWASM_ENABLE_SHARED_MEMORY=0",
        "-DWASM_ENABLE_HW_BOUND_CHECK=0",
        "-DWASM_ENABLE_AOT=0",
        "-DWASM_ENABLE_JIT=0",
        arch_macro,
    }) catch @panic("OOM");
    if (optimize == .debug) wrap_flags.append(b.allocator, "-D_DEBUG") catch @panic("OOM");
    if (no_threads) wrap_flags.append(b.allocator, "-DYMEMORY_NO_THREADS") catch @panic("OOM");
    wrap_flags.append(b.allocator, if (debug_memory) "-DYMEMORY_DEBUG=1" else "-DYMEMORY_DEBUG=0") catch @panic("OOM");
    mod.addCSourceFiles(.{
        .files = &.{
            "script_wasm/src/platform_ywmaa/wamr_platform_ywmaa.c",
            "script_wasm/src/script_wasm_wamr.c",
        },
        .flags = wrap_flags.items,
    });
    return lib;
}

/// Compiles C/Zig wasm32-freestanding test fixtures & samples and embeds them (plus the prebuilt Rust sample).
fn addWasmTestFixtures(b: *std.Build) std.Build.LazyPath {
    const wasm_target = b.resolveTargetQuery(.{
        .cpu_arch = .wasm32,
        .os_tag = .freestanding,
    });
    const wf = b.addWriteFiles();
    const c_flags = &.{ "-O2", "-Wall", "-Werror", "-Wno-missing-braces", "-ffreestanding" };

    const CSpec = struct { sym: []const u8, src: []const u8 };
    for ([_]CSpec{
        .{ .sym = "wasm_fixture_v1", .src = "test/src/scripting/wasm_fixtures/v1_props.c" },
        .{ .sym = "wasm_fixture_v2", .src = "test/src/scripting/wasm_fixtures/v2_props.c" },
        .{ .sym = "wasm_fixture_hostile", .src = "test/src/scripting/wasm_fixtures/hostile.c" },
        .{ .sym = "wasm_sample_c_spinner", .src = "samples/wasm_scripts/c_spinner/src/spinner.c" },
    }) |spec| {
        const mod = b.addExecutable(.{
            .name = spec.sym,
            .root_module = b.createModule(.{
                .target = wasm_target,
                .optimize = .ReleaseSmall,
            }),
        });
        mod.entry = .disabled;
        mod.rdynamic = true;
        mod.import_memory = false;
        mod.stack_size = 32 * 1024;
        mod.initial_memory = 2 * 65536;
        mod.max_memory = 8 * 65536;
        mod.root_module.addIncludePath(b.path("samples/wasm_scripts/include"));
        mod.root_module.addCSourceFile(.{ .file = b.path(spec.src), .flags = c_flags });
        _ = wf.addCopyFile(mod.getEmittedBin(), b.fmt("{s}.wasm", .{spec.sym}));
    }

    const zig_spinner = b.addExecutable(.{
        .name = "wasm_sample_zig_spinner",
        .root_module = b.createModule(.{
            .root_source_file = b.path("samples/wasm_scripts/zig_spinner/src/spinner.zig"),
            .target = wasm_target,
            .optimize = .ReleaseSmall,
        }),
    });
    zig_spinner.entry = .disabled;
    zig_spinner.rdynamic = true;
    zig_spinner.stack_size = 32 * 1024;
    zig_spinner.initial_memory = 2 * 65536;
    zig_spinner.max_memory = 8 * 65536;
    zig_spinner.root_module.addImport("ywmaa_wasm", b.createModule(.{
        .root_source_file = b.path("samples/wasm_scripts/zig/ywmaa_wasm.zig"),
        .target = wasm_target,
        .optimize = .ReleaseSmall,
    }));
    _ = wf.addCopyFile(zig_spinner.getEmittedBin(), "wasm_sample_zig_spinner.wasm");
    _ = wf.addCopyFile(b.path("samples/wasm_scripts/rust_spinner/spinner_rust.wasm"), "wasm_sample_rust_spinner.wasm");

    return wf.add("wasm_test_fixtures_embed.c",
        \\#include <stddef.h>
        \\#include <stdint.h>
        \\const uint8_t g_wasm_fixture_v1[] = {
        \\#embed "wasm_fixture_v1.wasm"
        \\};
        \\const uint64_t g_wasm_fixture_v1_size = sizeof(g_wasm_fixture_v1);
        \\const uint8_t g_wasm_fixture_v2[] = {
        \\#embed "wasm_fixture_v2.wasm"
        \\};
        \\const uint64_t g_wasm_fixture_v2_size = sizeof(g_wasm_fixture_v2);
        \\const uint8_t g_wasm_fixture_hostile[] = {
        \\#embed "wasm_fixture_hostile.wasm"
        \\};
        \\const uint64_t g_wasm_fixture_hostile_size = sizeof(g_wasm_fixture_hostile);
        \\const uint8_t g_wasm_sample_c_spinner[] = {
        \\#embed "wasm_sample_c_spinner.wasm"
        \\};
        \\const uint64_t g_wasm_sample_c_spinner_size = sizeof(g_wasm_sample_c_spinner);
        \\const uint8_t g_wasm_sample_zig_spinner[] = {
        \\#embed "wasm_sample_zig_spinner.wasm"
        \\};
        \\const uint64_t g_wasm_sample_zig_spinner_size = sizeof(g_wasm_sample_zig_spinner);
        \\const uint8_t g_wasm_sample_rust_spinner[] = {
        \\#embed "wasm_sample_rust_spinner.wasm"
        \\};
        \\const uint64_t g_wasm_sample_rust_spinner_size = sizeof(g_wasm_sample_rust_spinner);
        \\
    );
}

fn addScriptYScriptLib(
    b: *std.Build,
    target: std.Build.ResolvedTarget,
    optimize: std.builtin.OptimizeMode,
    no_threads: bool,
    debug_memory: bool,
    pic: bool,
    version_dir: std.Build.LazyPath,
) *std.Build.Step.Compile {
    const lib = b.addLibrary(.{
        .name = if (no_threads) "script_yscript_nt" else "script_yscript",
        .linkage = .static,
        .root_module = b.createModule(.{
            .target = target,
            .optimize = optimize,
            .link_libc = true,
            .pic = pic,
        }),
    });
    const mod = lib.root_module;
    addEngineVersion(mod, version_dir);
    mod.addIncludePath(b.path("engine/src"));
    mod.addIncludePath(b.path("script_yscript/src"));
    var flags_list: std.ArrayList([]const u8) = .empty;
    flags_list.appendSlice(b.allocator, &.{ "-DYEXPORT", "-DYSCRIPT_YSCRIPT_ENABLED=1", "-Wall", "-Wpedantic", "-Werror", "-Wno-gnu", "-Wno-missing-braces" }) catch @panic("OOM");
    if (optimize == .debug) flags_list.append(b.allocator, "-D_DEBUG") catch @panic("OOM");
    if (no_threads) flags_list.append(b.allocator, "-DYMEMORY_NO_THREADS") catch @panic("OOM");
    flags_list.append(b.allocator, if (debug_memory) "-DYMEMORY_DEBUG=1" else "-DYMEMORY_DEBUG=0") catch @panic("OOM");
    for ([_][]const u8{
        "script_yscript/src/yscript_lexer.c",
        "script_yscript/src/yscript_parser.c",
        "script_yscript/src/yscript_format.c",
        "script_yscript/src/yscript_lower.c",
        "script_yscript/src/yscript_vm.c",
        "script_yscript/src/yscript_analysis.c",
        "script_yscript/src/yscript_transpile.c",
        "script_yscript/src/script_yscript_backend.c",
    }) |src| {
        mod.addCSourceFile(.{ .file = b.path(src), .flags = flags_list.items });
    }
    return lib;
}

fn addScriptTranspiler(b: *std.Build, target: std.Build.ResolvedTarget, version_dir: std.Build.LazyPath) *std.Build.Step.Compile {
    const exe = b.addExecutable(.{
        .name = "script_transpiler",
        .root_module = b.createModule(.{
            .target = target,
            .optimize = .ReleaseSafe,
            .link_libc = true,
        }),
    });
    const mod = exe.root_module;
    addEngineVersion(mod, version_dir);
    mod.addIncludePath(b.path("engine/src"));
    mod.addIncludePath(b.path("script_yscript/src"));
    const flags = &[_][]const u8{ "-DYEXPORT", "-DYSCRIPT_STANDALONE", "-DYSCRIPT_YSCRIPT_ENABLED=1", "-DYMEMORY_NO_THREADS", "-DYMEMORY_DEBUG=0", "-Wall", "-Wpedantic", "-Werror", "-Wno-gnu", "-Wno-missing-braces" };
    for ([_][]const u8{
        "tools/script_transpiler/main.c",
        "engine/src/scripting/yscript_ir.c",
        "engine/src/scripting/yscript_backend.c",
        "engine/src/core/version.c",
        "test/scripting/input_stub.c",
    }) |src| {
        mod.addCSourceFile(.{ .file = b.path(src), .flags = flags });
    }
    for (determinismCSources(true)) |src| {
        mod.addCSourceFile(.{ .file = b.path(src), .flags = flags });
    }
    mod.linkLibrary(addScriptYScriptLib(b, target, .ReleaseSafe, true, false, true, version_dir));
    return exe;
}

const AotTestFixtures = struct {
    kitchen_c99: std.Build.LazyPath,
    graph_c99: std.Build.LazyPath,
    zig_lib: *std.Build.Step.Compile,
};

fn addScriptingAotFixtures(
    b: *std.Build,
    target: std.Build.ResolvedTarget,
    optimize: std.builtin.OptimizeMode,
    version_dir: std.Build.LazyPath,
) AotTestFixtures {
    const transpiler = addScriptTranspiler(b, b.graph.host, version_dir);
    const install_tr = b.addInstallArtifact(transpiler, .{});
    b.step("script-transpiler", "Build standalone YScript IR -> C99/Zig AOT transpiler CLI").dependOn(&install_tr.step);

    const run_kc = b.addRunArtifact(transpiler);
    run_kc.addArgs(&.{ "--lang=c", "--input", "test/src/scripting/aot_fixtures/text_kitchen.yscript=11111111-2222-3333-4444-555555555555:text_kitchen_c99" });
    const kitchen_c99 = run_kc.addPrefixedOutputFileArg("--out=", "text_kitchen_c99.c");

    const run_gc = b.addRunArtifact(transpiler);
    run_gc.addArgs(&.{ "--lang=c", "--input", "test/src/scripting/aot_fixtures/graph_mover.yscript=aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee:graph_mover_c99" });
    const graph_c99 = run_gc.addPrefixedOutputFileArg("--out=", "graph_mover_c99.c");

    const run_kz = b.addRunArtifact(transpiler);
    run_kz.addArgs(&.{ "--lang=zig", "--input", "test/src/scripting/aot_fixtures/text_kitchen.yscript=11111111-2222-3333-4444-555555555556:text_kitchen_zig" });
    const kitchen_zig = run_kz.addPrefixedOutputFileArg("--out=", "text_kitchen_zig.zig");

    const run_gz = b.addRunArtifact(transpiler);
    run_gz.addArgs(&.{ "--lang=zig", "--input", "test/src/scripting/aot_fixtures/graph_mover.yscript=aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeef:graph_mover_zig" });
    const graph_zig = run_gz.addPrefixedOutputFileArg("--out=", "graph_mover_zig.zig");

    const rt_mod = b.createModule(.{
        .root_source_file = b.path("sdk/zig/yscript_aot_rt.zig"),
        .target = target,
        .optimize = optimize,
    });
    const k_mod = b.createModule(.{
        .root_source_file = kitchen_zig,
        .target = target,
        .optimize = optimize,
        .imports = &.{.{ .name = "yscript_aot_rt", .module = rt_mod }},
    });
    const g_mod = b.createModule(.{
        .root_source_file = graph_zig,
        .target = target,
        .optimize = optimize,
        .imports = &.{.{ .name = "yscript_aot_rt", .module = rt_mod }},
    });
    const wf_aot = b.addWriteFiles();
    const root_zig = wf_aot.add("aot_fixtures_root.zig",
        \\comptime {
        \\    _ = @import("text_kitchen_zig");
        \\    _ = @import("graph_mover_zig");
        \\}
        \\
    );
    const zig_lib = b.addLibrary(.{
        .name = "yscript_aot_test_zig",
        .linkage = .static,
        .root_module = b.createModule(.{
            .root_source_file = root_zig,
            .target = target,
            .optimize = optimize,
            .imports = &.{
                .{ .name = "text_kitchen_zig", .module = k_mod },
                .{ .name = "graph_mover_zig", .module = g_mod },
            },
        }),
    });
    return .{
        .kitchen_c99 = kitchen_c99,
        .graph_c99 = graph_c99,
        .zig_lib = zig_lib,
    };
}

/// Scripting standalone tests: `zig build test-scripting` (threaded + -DYMEMORY_NO_THREADS, ReleaseSafe + Debug + opt-out binaries).
fn addScriptingTests(
    b: *std.Build,
    test_step: *std.Build.Step,
    target: std.Build.ResolvedTarget,
    version_dir: std.Build.LazyPath,
    wasm_enabled: bool,
    wasm_fixtures: ?std.Build.LazyPath,
    yscript_enabled: bool,
    graph_enabled: bool,
) void {
    const scripting_step = b.step("test-scripting", "Run only the scripting tests (threaded + no-threads, ReleaseSafe + Debug + no-wasm + no-yscript + no-graph)");
    test_step.dependOn(scripting_step);
    const aot_fixtures = addScriptingAotFixtures(b, target, .ReleaseSafe, version_dir);
    scripting_step.dependOn(&b.addRunArtifact(addScriptingProgram(b, "scripting_test", target, .ReleaseSafe, false, false, version_dir, wasm_enabled, wasm_fixtures, yscript_enabled, graph_enabled, aot_fixtures)).step);
    scripting_step.dependOn(&b.addRunArtifact(addScriptingProgram(b, "scripting_test_debug", target, .Debug, false, true, version_dir, wasm_enabled, wasm_fixtures, yscript_enabled, graph_enabled, aot_fixtures)).step);
    scripting_step.dependOn(&b.addRunArtifact(addScriptingProgram(b, "scripting_test_nothreads", target, .ReleaseSafe, true, false, version_dir, wasm_enabled, wasm_fixtures, yscript_enabled, graph_enabled, aot_fixtures)).step);
    scripting_step.dependOn(&b.addRunArtifact(addScriptingProgram(b, "scripting_test_debug_nothreads", target, .Debug, true, true, version_dir, wasm_enabled, wasm_fixtures, yscript_enabled, graph_enabled, aot_fixtures)).step);
    const no_wasm = addScriptingProgram(b, "scripting_test_no_wasm", target, .ReleaseSafe, false, false, version_dir, false, null, yscript_enabled, graph_enabled, aot_fixtures);
    scripting_step.dependOn(&b.addRunArtifact(no_wasm).step);
    if (target.result.ofmt == .elf) {
        addSymbolCheck(b, scripting_step, no_wasm, &.{
            "+script_wasm_is_available",
            "-wasm_runtime_full_init",
            "-wasm_runtime_load",
            "-wasm_interp_call_wasm",
            "-script_wasm_wamr_create_backend",
        });
    }
    const no_yscript = addScriptingProgram(b, "scripting_test_no_yscript", target, .ReleaseSafe, false, false, version_dir, wasm_enabled, wasm_fixtures, false, false, aot_fixtures);
    scripting_step.dependOn(&b.addRunArtifact(no_yscript).step);
    if (target.result.ofmt == .elf) {
        addSymbolCheck(b, scripting_step, no_yscript, &.{
            "+script_yscript_is_available",
            "+yscript_aot_backend_register",
            "+yscript_transpiler_is_available",
            "-yscript_ir_create",
            "-yscript_ir_validate",
            "-yscript_parse",
            "-yscript_ast_format",
            "-yscript_ir_lower_ast",
            "-yscript_vm_compile",
            "-yscript_vm_exec",
            "-script_yscript_vm_create_backend",
            "-yscript_graph_from_source",
            "-yscript_graph_to_source",
            "-yscript_graph_sync_from_source",
            "-yscript_graph_auto_layout",
            "-yscript_graph_node_add",
            "-yscript_graph_link_connect",
        });
    }
    const no_graph = addScriptingProgram(b, "scripting_test_no_graph", target, .ReleaseSafe, false, false, version_dir, wasm_enabled, wasm_fixtures, yscript_enabled, false, aot_fixtures);
    scripting_step.dependOn(&b.addRunArtifact(no_graph).step);
    if (target.result.ofmt == .elf) {
        addSymbolCheck(b, scripting_step, no_graph, &.{
            "+yscript_graph_is_available",
            "-yscript_graph_from_source",
            "-yscript_graph_to_source",
            "-yscript_graph_sync_from_source",
            "-yscript_graph_auto_layout",
            "-yscript_graph_node_add",
            "-yscript_graph_link_connect",
        });
    }
}

fn addScriptingProgram(
    b: *std.Build,
    name: []const u8,
    target: std.Build.ResolvedTarget,
    optimize: std.builtin.OptimizeMode,
    no_threads: bool,
    debug_memory: bool,
    version_dir: std.Build.LazyPath,
    wasm_enabled: bool,
    wasm_fixtures: ?std.Build.LazyPath,
    yscript_enabled: bool,
    graph_enabled: bool,
    aot_fixtures: AotTestFixtures,
) *std.Build.Step.Compile {
    const program = b.addExecutable(.{
        .name = name,
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
    });
    const module = program.root_module;
    addEngineVersion(module, version_dir);
    module.addIncludePath(b.path("engine/src"));
    module.addIncludePath(b.path("test/src"));
    var flags_list: std.ArrayList([]const u8) = .empty;
    flags_list.appendSlice(b.allocator, &.{ "-DYEXPORT", "-DYSCRIPT_STANDALONE", "-DYSCRIPT_AOT_TEST_FIXTURES=1", "-DYPHYSICS_NONE", "-Wall", "-Wpedantic", "-Werror", "-Wno-gnu", "-Wno-missing-braces" }) catch @panic("OOM");
    if (optimize == .debug) flags_list.append(b.allocator, "-D_DEBUG") catch @panic("OOM");
    if (no_threads) flags_list.append(b.allocator, "-DYMEMORY_NO_THREADS") catch @panic("OOM");
    if (wasm_enabled) flags_list.append(b.allocator, "-DYSCRIPT_WASM_ENABLED=1") catch @panic("OOM");
    if (wasm_enabled and wasm_fixtures != null) flags_list.append(b.allocator, "-DYSCRIPT_WASM_TEST_FIXTURES=1") catch @panic("OOM");
    if (yscript_enabled) flags_list.append(b.allocator, "-DYSCRIPT_YSCRIPT_ENABLED=1") catch @panic("OOM");
    if (graph_enabled and yscript_enabled) flags_list.append(b.allocator, "-DYSCRIPT_GRAPH_ENABLED=1") catch @panic("OOM");
    flags_list.append(b.allocator, if (debug_memory) "-DYMEMORY_DEBUG=1" else "-DYMEMORY_DEBUG=0") catch @panic("OOM");
    const flags = flags_list.items;
    for ([_][]const u8{
        "test/scripting/main.c",
        "test/scripting/input_stub.c",
        "test/src/test_manager.c",
        "test/src/scripting/scripting_tests.c",
        "test/src/scripting/wasm_tests.c",
        "test/src/scripting/yscript_tests.c",
        "test/src/scripting/script_graph_tests.c",
        "test/src/scripting/mod_tests.c",
        "test/src/scripting/aot_tests.c",
        "engine/src/scripting/yscript_backend.c",
        "engine/src/scripting/yscript_aot.c",
        "engine/src/scripting/yhost_api.c",
        "engine/src/scripting/script_components.c",
        "engine/src/scripting/script_native.c",
        "engine/src/scripting/script_wasm.c",
        "engine/src/scripting/script_yscript.c",
        "engine/src/scripting/yscript_graph_bridge.c",
        "engine/src/scripting/ymod_loader.c",
        "engine/src/io/vfs_pak.c",
        "engine/src/core/version.c",
        "engine/src/input/input_action.c",
    }) |path| {
        module.addCSourceFile(.{ .file = b.path(path), .flags = flags });
    }
    const c99_flags = &[_][]const u8{ "-std=c11", "-DYEXPORT", "-Wall", "-Wpedantic", "-Werror", "-Wno-gnu", "-Wno-missing-braces" };
    module.addCSourceFile(.{ .file = aot_fixtures.kitchen_c99, .flags = c99_flags });
    module.addCSourceFile(.{ .file = aot_fixtures.graph_c99, .flags = c99_flags });
    module.linkLibrary(aot_fixtures.zig_lib);
    if (wasm_enabled) {
        module.addIncludePath(b.path("script_wasm/src"));
        module.linkLibrary(addScriptWasmLib(b, target, optimize, no_threads, debug_memory, true, version_dir));
        if (wasm_fixtures) |wf_src| {
            module.addCSourceFile(.{ .file = wf_src, .flags = &.{"-Wno-c23-extensions"} });
        }
    }
    if (yscript_enabled) {
        module.addIncludePath(b.path("script_yscript/src"));
        module.addCSourceFile(.{ .file = b.path("engine/src/scripting/yscript_ir.c"), .flags = flags });
        module.linkLibrary(addScriptYScriptLib(b, target, optimize, no_threads, debug_memory, true, version_dir));
    }
    for (determinismCSources(no_threads)) |path| {
        module.addCSourceFile(.{ .file = b.path(path), .flags = flags });
    }
    return program;
}

fn addJobProgram(b: *std.Build, name: []const u8, target: std.Build.ResolvedTarget, optimize: std.builtin.OptimizeMode, no_threads: bool, debug_memory: bool) *std.Build.Step.Compile {
    const program = b.addExecutable(.{
        .name = name,
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
    });
    program.root_module.addIncludePath(b.path("engine/src"));
    program.root_module.addIncludePath(b.path("test/src"));
    var flags_list: std.ArrayList([]const u8) = .empty;
    flags_list.appendSlice(b.allocator, &.{ "-DYEXPORT", "-Wall", "-Wpedantic", "-Werror", "-Wno-gnu", "-Wno-missing-braces" }) catch @panic("OOM");
    if (no_threads) flags_list.append(b.allocator, "-DYMEMORY_NO_THREADS") catch @panic("OOM");
    flags_list.append(b.allocator, if (debug_memory) "-DYMEMORY_DEBUG=1" else "-DYMEMORY_DEBUG=0") catch @panic("OOM");
    const flags = flags_list.items;
    for ([_][]const u8{
        "test/jobs/main.c",
        "test/jobs/platform.c",
        "test/src/test_manager.c",
        "test/src/core/job_system_tests.c",
        "engine/src/systems/job_system.c",
        "engine/src/platform/cpu_topology.c",
        "engine/src/core/thread_profiler.c",
        "engine/src/core/ythread_park.c",
        "engine/src/data_structures/ring_queue.c",
        "engine/src/data_structures/darray.c",
        "engine/src/core/clock.c",
        "engine/src/core/ystring.c",
        "engine/src/math/ymath.c",
        "engine/src/math/ysim_math.c",
        "engine/src/math/transform.c",
        "engine/src/core/ymemory.c",
        "engine/src/memory/tlsf.c",
        "engine/src/memory/yheap.c",
        "engine/src/memory/linear_allocator.c",
    }) |path| {
        program.root_module.addCSourceFile(.{ .file = b.path(path), .flags = flags });
    }
    if (!no_threads) {
        program.root_module.addCSourceFile(.{ .file = b.path("engine/src/memory/small_blocks.c"), .flags = flags });
    }
    return program;
}

/// Jolt Physics as the plugin physics_jolt, the only C++ of the engine besides Dear ImGui.
fn addPhysicsJolt(b: *std.Build, io: std.Io, target: std.Build.ResolvedTarget, optimize: std.builtin.OptimizeMode, engine: *std.Build.Step.Compile, ndk_sysroot: ?[]const u8, deterministic: bool) !*std.Build.Step.Compile {
    const is_web = target.result.os.tag == .emscripten;
    const is_debug = optimize == .debug;
    const plugin = b.addLibrary(.{
        .linkage = if (is_web) .static else .dynamic,
        .name = "physics_jolt",
        .root_module = b.createModule(.{
            .target = if (is_web) engine.root_module.resolved_target.? else target,
            // Without optimization it is too slow to be of use, so Debug only adds its checks.
            .optimize = if (is_debug) .ReleaseSafe else optimize,
            .link_libc = true,
            // Web and Android have a C++ standard library of their own.
            .link_libcpp = if (is_web or ndk_sysroot != null) null else true,
            // Its debug information is ten times as big as the library, which would all be in the APK.
            .strip = if (is_debug) null else true,
            .sanitize_c = .off,
        }),
    });
    const module = plugin.root_module;
    var flags: std.ArrayList([]const u8) = .empty;
    if (is_web) {
        const include = "deps/emsdk/upstream/emscripten/cache/sysroot/include";
        module.addIncludePath(.{ .cwd_relative = include ++ "/c++/v1" }); // before the C headers, also Zig's own
        for ([_][]const u8{ include ++ "/compat", include }) |path| module.addSystemIncludePath(.{ .cwd_relative = path });
        try flags.append(b.allocator, "-nostdinc++");
    } else if (ndk_sysroot) |sysroot| {
        const triple = switch (target.result.cpu.arch) {
            .aarch64 => "aarch64-linux-android",
            .arm => "arm-linux-androideabi",
            .x86_64 => "x86_64-linux-android",
            .x86 => "i686-linux-android",
            else => return error.UnsupportedAndroidArch,
        };
        module.addIncludePath(.{ .cwd_relative = b.pathJoin(&.{ sysroot, "usr", "include", "c++", "v1" }) });
        for ([_][]const u8{ "libc++_static.a", "libc++abi.a" }) |name| {
            module.addObjectFile(.{ .cwd_relative = b.pathJoin(&.{ sysroot, "usr", "lib", triple, name }) });
        }
        module.addObjectFile(.{ .cwd_relative = try findNdkLibUnwind(b, io, sysroot, target) });
        try flags.append(b.allocator, "-nostdinc++");
    }
    try joltFlags(b, &flags, is_debug, deterministic);
    try addJoltSources(b, io, module, flags.items);

    try flags.appendSlice(b.allocator, &.{ "-DYEXPORT", "-Wall", "-Werror" });
    if (is_debug) try flags.append(b.allocator, "-D_DEBUG");
    addJoltPluginSources(b, module, flags.items);
    if (!is_web) {
        module.linkLibrary(engine);
        module.addRPathSpecial("$ORIGIN");
        module.addRPathSpecial("$ORIGIN/../lib");
    }
    return plugin;
}

/// Has to be the same for Jolt and what uses its headers.
fn joltFlags(b: *std.Build, flags: *std.ArrayList([]const u8), checks: bool, deterministic: bool) !void {
    try flags.appendSlice(b.allocator, &.{ "-std=c++17", "-fno-exceptions", "-fno-rtti", "-fvisibility=hidden" });
    if (deterministic) try flags.appendSlice(b.allocator, &.{ "-DJPH_CROSS_PLATFORM_DETERMINISTIC", "-ffp-contract=off" });
    // They would run after the engine's heap is gone, if a world still exists when the program ends.
    try flags.append(b.allocator, "-fno-c++-static-destructors");
    try flags.append(b.allocator, if (checks) "-DJPH_ENABLE_ASSERTS" else "-DNDEBUG");
}

fn collectJoltSources(b: *std.Build, io: std.Io) ![][]const u8 {
    const dir_path = "physics_jolt/thirdparty/jolt/Jolt";
    var list: std.ArrayList([]const u8) = .empty;
    var dir = try std.Io.Dir.cwd().openDir(io, dir_path, .{ .iterate = true });
    defer dir.close(io);
    var walker = try dir.walk(b.allocator);
    defer walker.deinit();
    b.dependOnDirectoryContents(.{ .cwd_relative = dir_path });
    while (try walker.next(io)) |entry| {
        const path = b.pathJoin(&.{ dir_path, entry.path });
        if (entry.kind == .directory) b.dependOnDirectoryContents(.{ .cwd_relative = path });
        if (entry.kind != .file or !std.mem.eql(u8, std.fs.path.extension(entry.basename), ".cpp")) continue;
        // Its GPU backends and object stream are left out, as its own CMake file does when they are off.
        const parent = std.fs.path.basename(std.fs.path.dirname(path).?);
        const is_unused = for ([_][]const u8{ "CPU", "DX12", "MTL", "VK", "Shaders", "ObjectStream" }) |name| {
            if (std.mem.eql(u8, parent, name)) break true;
        } else false;
        if (is_unused and !std.mem.eql(u8, entry.basename, "SerializableObject.cpp")) continue;
        try list.append(b.allocator, path);
    }
    return list.items;
}

fn addJoltSources(b: *std.Build, io: std.Io, module: *std.Build.Module, flags: []const []const u8) !void {
    module.addSystemIncludePath(b.path("physics_jolt/thirdparty/jolt"));
    for (try collectJoltSources(b, io)) |path| {
        module.addCSourceFile(.{ .file = b.path(path), .flags = flags });
    }
}

const jolt_plugin_sources = [_][]const u8{
    "physics_jolt/src/jolt_runtime.cpp",
    "physics_jolt/src/jolt_shapes.cpp",
    "physics_jolt/src/jolt_queries.cpp",
    "physics_jolt/src/jolt_contacts.cpp",
    "physics_jolt/src/jolt_lines.cpp",
    "physics_jolt/src/jolt_character.cpp",
    "physics_jolt/src/jolt_snapshot.cpp",
    "physics_jolt/src/physics_jolt_plugin_main.cpp",
};

fn addJoltPluginSources(b: *std.Build, module: *std.Build.Module, flags: []const []const u8) void {
    module.addIncludePath(b.path("engine/src"));
    module.addSystemIncludePath(b.path("physics_jolt/thirdparty/jolt"));
    for (jolt_plugin_sources) |path| {
        module.addCSourceFile(.{ .file = b.path(path), .flags = flags });
    }
}

/// Physics without the engine: `zig build test-physics` (threaded + -DYMEMORY_NO_THREADS, ReleaseSafe + Debug, and none).
fn addPhysicsTests(b: *std.Build, io: std.Io, test_step: *std.Build.Step, target: std.Build.ResolvedTarget, deterministic: bool) !?*std.Build.Step.Compile {
    const physics_step = b.step("test-physics", "Run only the physics tests without the engine, which are part of test");
    test_step.dependOn(physics_step);
    const scene_physics_step = b.step("test-scene-physics", "Run only the tests of the physics of scenes, which are part of test-physics");
    physics_step.dependOn(scene_physics_step);
    // Jolt with its checks, once for all of them.
    const jolt = b.addLibrary(.{
        .linkage = .static,
        .name = "jolt_with_checks",
        .root_module = b.createModule(.{ .target = target, .optimize = .ReleaseSafe, .link_libc = true, .link_libcpp = true, .sanitize_c = .off }),
    });
    var jolt_flags: std.ArrayList([]const u8) = .empty;
    try joltFlags(b, &jolt_flags, true, deterministic);
    try addJoltSources(b, io, jolt.root_module, jolt_flags.items);
    for ([_]bool{ false, true }) |no_threads| {
        for ([_]bool{ false, true }) |debug_memory| {
            const name = b.fmt("physics_test{s}{s}", .{ if (debug_memory) "_debug" else "", if (no_threads) "_nothreads" else "" });
            physics_step.dependOn(&b.addRunArtifact(try addPhysicsProgram(b, name, target, jolt, no_threads, debug_memory, deterministic)).step);
            scene_physics_step.dependOn(&b.addRunArtifact(try addDeterminismProgram(b, b.fmt("scene_{s}", .{name}), &scene_physics_c_tests, target, jolt, no_threads, debug_memory, deterministic)).step);
        }
    }
    const none = try addPhysicsProgram(b, "physics_test_none", target, null, false, true, deterministic);
    physics_step.dependOn(&b.addRunArtifact(none).step);
    scene_physics_step.dependOn(&b.addRunArtifact(try addDeterminismProgram(b, "scene_physics_test_none", &scene_physics_c_tests, target, null, false, true, deterministic)).step);
    if (target.result.ofmt == .elf) addSymbolCheck(b, physics_step, none, &.{ "+yphysics_world_create", "-physics_jolt_", "-_ZN3JPH" });
    return jolt;
}

/// Standalone ReleaseFast physics & 100-world snapshot/reset benchmark: `zig build physics-benchmark`.
fn addPhysicsBenchmark(b: *std.Build, io: std.Io, target: std.Build.ResolvedTarget, deterministic: bool) !void {
    const bench_step = b.step("physics-benchmark", "Run the ReleaseFast physics determinism, snapshot, and 100-world reset benchmark");
    const jolt = b.addLibrary(.{
        .linkage = .static,
        .name = "jolt_benchmark",
        .root_module = b.createModule(.{ .target = target, .optimize = .ReleaseFast, .link_libc = true, .link_libcpp = true, .sanitize_c = .off }),
    });
    var jolt_flags: std.ArrayList([]const u8) = .empty;
    try joltFlags(b, &jolt_flags, false, deterministic);
    try addJoltSources(b, io, jolt.root_module, jolt_flags.items);

    const exe = b.addExecutable(.{
        .name = "physics_benchmark",
        .root_module = b.createModule(.{ .target = target, .optimize = .ReleaseFast, .link_libc = true, .link_libcpp = true, .sanitize_c = .off }),
    });
    const module = exe.root_module;
    module.addIncludePath(b.path("engine/src"));
    module.addIncludePath(b.path("physics_jolt/src"));
    var cpp_flags: std.ArrayList([]const u8) = .empty;
    try joltFlags(b, &cpp_flags, false, deterministic);
    try cpp_flags.appendSlice(b.allocator, &.{ "-DYEXPORT", "-Wall", "-Werror", "-DYMEMORY_DEBUG=0" });
    addJoltPluginSources(b, module, cpp_flags.items);
    module.linkLibrary(jolt);

    const c_flags: []const []const u8 = &.{ "-DYEXPORT", "-Wall", "-Wpedantic", "-Werror", "-Wno-gnu", "-Wno-missing-braces", "-DYMEMORY_DEBUG=0" };
    for ([_][]const u8{
        "test/physics/benchmark.c",
        "test/jobs/platform.c",
        "engine/src/physics/yphysics.c",
        "engine/src/core/plugin_loader.c",
        "engine/src/core/ystring.c",
        "engine/src/core/clock.c",
        "engine/src/platform/cpu_topology.c",
        "engine/src/core/thread_profiler.c",
        "engine/src/core/ythread_park.c",
        "engine/src/core/ymemory.c",
        "engine/src/data_structures/darray.c",
        "engine/src/data_structures/ring_queue.c",
        "engine/src/math/ymath.c",
        "engine/src/math/ysim_math.c",
        "engine/src/math/transform.c",
        "engine/src/memory/linear_allocator.c",
        "engine/src/memory/tlsf.c",
        "engine/src/memory/yheap.c",
        "engine/src/memory/small_blocks.c",
        "engine/src/systems/job_system.c",
    }) |path| {
        module.addCSourceFile(.{ .file = b.path(path), .flags = c_flags });
    }

    const run = b.addRunArtifact(exe);
    bench_step.dependOn(&run.step);
}

/// Multi-subsystem 1T vs N-thread determinism, CPU topology, and combined zero-spin idle tests: `zig build test-determinism`.
fn addDeterminismTests(b: *std.Build, test_step: *std.Build.Step, target: std.Build.ResolvedTarget, jolt: ?*std.Build.Step.Compile, deterministic: bool) !void {
    const det_step = b.step("test-determinism", "Run CPU topology, 1-vs-N determinism & combined idle tests (threaded + no-threads, ReleaseSafe + Debug)");
    test_step.dependOn(det_step);
    for ([_]bool{ false, true }) |no_threads| {
        for ([_]bool{ false, true }) |debug_memory| {
            const name = b.fmt("determinism_test{s}{s}", .{ if (debug_memory) "_debug" else "", if (no_threads) "_nothreads" else "" });
            det_step.dependOn(&b.addRunArtifact(try addDeterminismProgram(b, name, &determinism_c_tests, target, jolt, no_threads, debug_memory, deterministic)).step);
        }
    }
}

const determinism_c_tests = [_][]const u8{ "test/determinism/main.c", "test/src/core/threading_determinism_tests.c", "test/src/scene/yworld_snapshot_tests.c" };

const scene_physics_c_tests = [_][]const u8{
    "test/physics/scene_main.c",
    "test/src/scene/scene_physics_tests.c",
    "engine/src/scene/scene_physics.c",
    "engine/src/scene/scene_switch.c",
    "engine/src/scene/collider_shapes.c",
};

const determinism_c_base = [_][]const u8{
    "test/memory/platform.c",
    "test/scene/engine_mock.c",
    "engine/src/platform/cpu_topology.c",
    "engine/src/core/thread_profiler.c",
    "engine/src/core/plugin_schedule.c",
    "engine/src/core/plugin_loader.c",
    "engine/src/core/yname.c",
    "engine/src/core/yreflect.c",
    "engine/src/core/yundo.c",
    "engine/src/core/ytext.c",
    "engine/src/core/content_hash.c",
    "engine/src/core/uuid.c",
    "engine/src/core/ymemory.c",
    "engine/src/core/clock.c",
    "engine/src/core/ythread_park.c",
    "engine/src/assets/asset_types.c",
    "engine/src/io/filesystem.c",
    "engine/src/io/vfs.c",
    "engine/src/math/transform.c",
    "engine/src/math/ymath.c",
    "engine/src/math/ysim_math.c",
    "engine/src/renderer/camera.c",
    "engine/src/renderer/render_extract.c",
    "engine/src/renderer/render_objects.c",
    "engine/src/renderer/material_buffer.c",
    "engine/src/scene/yecs.c",
    "engine/src/scene/yworld.c",
    "engine/src/scene/yworld_jobs.c",
    "engine/src/scene/yworld_snapshot.c",
    "engine/src/scene/builtin_components.c",
    "engine/src/scene/scene_tree.c",
    "engine/src/scene/scene_sync.c",
    "engine/src/resources/text_model_name.c",
    "engine/src/scene/scene_text.c",
    "engine/src/scene/scene_source.c",
    "engine/src/scene/scene_read.c",
    "engine/src/scene/scene_file.c",
    "engine/src/scene/scene_inherit.c",
    "engine/src/scene/scene_copy.c",
    "engine/src/scene/scene_undo.c",
    "engine/src/systems/animation_clip.c",
    "engine/src/scene/scene_surroundings.c",
    "engine/src/animation/yanim_curve.c",
    "engine/src/systems/animation_system.c",
    "engine/src/systems/job_system.c",
    "engine/src/data_structures/ring_queue.c",
    "engine/src/data_structures/darray.c",
    "engine/src/memory/linear_allocator.c",
    "engine/src/memory/scratch_arena.c",
    "engine/src/memory/tlsf.c",
    "engine/src/memory/yheap.c",
    "engine/src/physics/yphysics.c",
};

const determinism_c_threaded = determinism_c_base ++ [_][]const u8{"engine/src/memory/small_blocks.c"};

const determinism_script_srcs = [_][]const u8{
    "engine/src/scripting/script_components.c",
    "engine/src/scripting/yscript_backend.c",
    "engine/src/scripting/yhost_api.c",
    "engine/src/input/input_action.c",
    "engine/src/io/vfs_pak.c",
    "test/scripting/input_stub.c",
};

fn determinismCSources(no_threads: bool) []const []const u8 {
    return if (no_threads) &determinism_c_base else &determinism_c_threaded;
}

/// Worlds, scenes, jobs and physics without the engine, for the tests in `tests`.
fn addDeterminismProgram(b: *std.Build, name: []const u8, tests: []const []const u8, target: std.Build.ResolvedTarget, jolt: ?*std.Build.Step.Compile, no_threads: bool, debug_memory: bool, deterministic: bool) !*std.Build.Step.Compile {
    const program = b.addExecutable(.{
        .name = name,
        .root_module = b.createModule(.{ .target = target, .optimize = if (debug_memory) .Debug else .ReleaseSafe, .link_libc = true, .link_libcpp = if (jolt != null) true else null }),
    });
    const module = program.root_module;
    module.addIncludePath(b.path("engine/src"));
    module.addIncludePath(b.path("test/src"));
    var shared: std.ArrayList([]const u8) = .empty;
    try shared.appendSlice(b.allocator, &.{ "-DYEXPORT", "-DYSCRIPT_STANDALONE", "-DYSCRIPT_INPUT_STUB_ONLY", "-Wall", "-Werror", if (debug_memory) "-DYMEMORY_DEBUG=1" else "-DYMEMORY_DEBUG=0" });
    if (debug_memory) try shared.append(b.allocator, "-D_DEBUG");
    if (no_threads) try shared.append(b.allocator, "-DYMEMORY_NO_THREADS");
    if (jolt) |library| {
        var flags: std.ArrayList([]const u8) = .empty;
        try joltFlags(b, &flags, true, deterministic);
        try flags.appendSlice(b.allocator, shared.items);
        module.addIncludePath(b.path("physics_jolt/src"));
        addJoltPluginSources(b, module, flags.items);
        module.linkLibrary(library);
    } else {
        try shared.append(b.allocator, "-DYPHYSICS_NONE");
    }
    try shared.appendSlice(b.allocator, &.{ "-Wpedantic", "-Wno-gnu", "-Wno-missing-braces", "-ffp-contract=off" });
    for (tests) |path| module.addCSourceFile(.{ .file = b.path(path), .flags = shared.items });
    for (determinismCSources(no_threads)) |path| {
        module.addCSourceFile(.{ .file = b.path(path), .flags = shared.items });
    }
    for (determinism_script_srcs) |path| {
        module.addCSourceFile(.{ .file = b.path(path), .flags = shared.items });
    }
    return program;
}

fn addTsanRunBinary(
    b: *std.Build,
    tsan_step: *std.Build.Step,
    name: []const u8,
    use_cpp: bool,
    c_sources: []const []const u8,
    extra_c_flags: []const []const u8,
    cpp_sources: []const []const u8,
    extra_archives: []const std.Build.LazyPath,
    jolt_deterministic: bool,
) void {
    const compile = b.addSystemCommand(&.{ b.graph.zig_exe, if (use_cpp) "c++" else "cc" });
    compile.addArgs(&.{ "-fsanitize=thread", "-O1", "-g", "-DYEXPORT", "-DYMEMORY_DEBUG=0", "-Wall", "-Wpedantic", "-Werror", "-Wno-gnu", "-Wno-missing-braces", "-ffp-contract=off", "-Iengine/src", "-Itest/src" });
    if (use_cpp) {
        compile.addArgs(&.{ "-Iphysics_jolt/src", "-Iphysics_jolt/thirdparty/jolt" });
    }
    compile.addArgs(extra_c_flags);
    for (c_sources) |src| {
        compile.addFileInput(b.path(src));
        compile.addArg(src);
    }
    if (cpp_sources.len > 0) {
        for (cpp_sources, 0..) |src, idx| {
            const cpp_obj_cmd = b.addSystemCommand(&.{
                b.graph.zig_exe, "c++", "-c", "-fsanitize=thread", "-O1", "-g",
                "-std=c++17", "-fno-exceptions", "-fno-rtti", "-fvisibility=hidden", "-fno-c++-static-destructors",
                "-DYEXPORT", "-DYMEMORY_DEBUG=0", "-DJPH_ENABLE_ASSERTS", "-Wall", "-Werror",
                "-Iengine/src", "-Iphysics_jolt/src", "-Iphysics_jolt/thirdparty/jolt",
            });
            if (jolt_deterministic) cpp_obj_cmd.addArgs(&.{ "-DJPH_CROSS_PLATFORM_DETERMINISTIC", "-ffp-contract=off" });
            cpp_obj_cmd.addFileInput(b.path(src));
            cpp_obj_cmd.addArg(src);
            cpp_obj_cmd.addArg("-o");
            const cpp_obj = cpp_obj_cmd.addOutputFileArg(b.fmt("{s}_cpp_{d}.o", .{ name, idx }));
            compile.addFileArg(cpp_obj);
        }
    }
    for (extra_archives) |arch| {
        compile.addFileArg(arch);
    }
    compile.addArg("-o");
    const bin = compile.addOutputFileArg(name);
    compile.expectExitCode(0);

    const run = std.Build.Step.Run.create(b, b.fmt("run {s}", .{name}));
    run.addFileArg(bin);
    run.setEnvironmentVariable("TSAN_OPTIONS", "halt_on_error=1:second_deadlock_stack=1:exitcode=66");
    run.expectExitCode(0);
    tsan_step.dependOn(&run.step);
}

/// ThreadSanitizer CI suite: `zig build test-tsan` across all multithreaded standalone suites + TSan-instrumented Jolt.
fn addTsanTests(b: *std.Build, io: std.Io, target: std.Build.ResolvedTarget, deterministic: bool) !void {
    const tsan_step = b.step("test-tsan", "Run ThreadSanitizer (-fsanitize=thread) across all multithreaded standalone suites");
    const os_tag = target.result.os.tag;
    if (!target.query.isNative() or (os_tag != .linux and os_tag != .macos)) {
        return;
    }

    const job_tsan_srcs = [_][]const u8{
        "test/jobs/main.c",
        "test/jobs/platform.c",
        "test/src/test_manager.c",
        "test/src/core/job_system_tests.c",
        "engine/src/systems/job_system.c",
        "engine/src/platform/cpu_topology.c",
        "engine/src/core/thread_profiler.c",
        "engine/src/core/ythread_park.c",
        "engine/src/data_structures/ring_queue.c",
        "engine/src/data_structures/darray.c",
        "engine/src/core/clock.c",
        "engine/src/core/ystring.c",
        "engine/src/math/ymath.c",
        "engine/src/math/ysim_math.c",
        "engine/src/math/transform.c",
        "engine/src/core/ymemory.c",
        "engine/src/memory/tlsf.c",
        "engine/src/memory/yheap.c",
        "engine/src/memory/linear_allocator.c",
        "engine/src/memory/small_blocks.c",
    };
    addTsanRunBinary(b, tsan_step, "job_test_tsan", false, &job_tsan_srcs, &.{}, &.{}, &.{}, false);

    const anim_tsan_srcs = [_][]const u8{
        "test/animation/main.c",
        "test/jobs/platform.c",
        "test/src/test_manager.c",
        "test/src/resources/animation_tests.c",
        "test/src/animation/yanim_curve_tests.c",
        "test/src/animation/yanim_root_motion_tests.c",
        "test/src/animation/yanim_graph_tests.c",
        "engine/src/animation/yanim_blend.c",
        "engine/src/animation/yanim_curve.c",
        "engine/src/animation/yanim_clip.c",
        "engine/src/animation/yanim_root_motion.c",
        "engine/src/animation/yanim_graph.c",
        "engine/src/core/yname.c",
        "engine/src/core/ytext.c",
        "engine/src/core/uuid.c",
        "engine/src/io/filesystem.c",
        "engine/src/io/vfs.c",
        "engine/src/systems/animation_clip.c",
        "engine/src/systems/animation_system.c",
        "engine/src/systems/job_system.c",
        "engine/src/platform/cpu_topology.c",
        "engine/src/core/thread_profiler.c",
        "engine/src/core/ythread_park.c",
        "engine/src/data_structures/ring_queue.c",
        "engine/src/data_structures/darray.c",
        "engine/src/memory/scratch_arena.c",
        "engine/src/memory/linear_allocator.c",
        "engine/src/core/ymemory.c",
        "engine/src/memory/tlsf.c",
        "engine/src/memory/yheap.c",
        "engine/src/math/ymath.c",
        "engine/src/math/ysim_math.c",
        "engine/src/math/transform.c",
        "engine/src/core/clock.c",
        "engine/src/core/ystring.c",
        "engine/src/memory/small_blocks.c",
    };
    addTsanRunBinary(b, tsan_step, "animation_test_tsan", false, &anim_tsan_srcs, &.{"-DYANIM_STANDALONE"}, &.{}, &.{}, false);

    const extract_tsan_srcs = [_][]const u8{
        "test/render_extract/main.c",
        "test/jobs/platform.c",
        "test/src/test_manager.c",
        "test/src/renderer/render_extract_tests.c",
        "engine/src/renderer/render_extract.c",
        "engine/src/renderer/render_objects.c",
        "engine/src/renderer/material_buffer.c",
        "engine/src/platform/cpu_topology.c",
        "engine/src/core/thread_profiler.c",
        "engine/src/core/ythread_park.c",
        "engine/src/data_structures/darray.c",
        "engine/src/memory/linear_allocator.c",
        "engine/src/core/ymemory.c",
        "engine/src/memory/tlsf.c",
        "engine/src/memory/yheap.c",
        "engine/src/math/ymath.c",
        "engine/src/math/ysim_math.c",
        "engine/src/math/transform.c",
        "engine/src/core/clock.c",
        "engine/src/core/ystring.c",
        "engine/src/memory/small_blocks.c",
    };
    addTsanRunBinary(b, tsan_step, "render_extract_test_tsan", false, &extract_tsan_srcs, &.{}, &.{}, &.{}, false);

    const schedule_tsan_srcs = [_][]const u8{
        "test/schedule/main.c",
        "test/memory/platform.c",
        "test/scene/engine_mock.c",
        "test/src/core/plugin_schedule_tests.c",
        "engine/src/core/plugin_schedule.c",
        "engine/src/core/yname.c",
        "engine/src/core/yreflect.c",
        "engine/src/math/ymath.c",
        "engine/src/math/ysim_math.c",
        "engine/src/scene/yecs.c",
        "engine/src/scene/yworld.c",
        "engine/src/scene/yworld_jobs.c",
        "engine/src/systems/job_system.c",
        "engine/src/platform/cpu_topology.c",
        "engine/src/core/thread_profiler.c",
        "engine/src/core/ythread_park.c",
        "engine/src/data_structures/ring_queue.c",
        "engine/src/core/ymemory.c",
        "engine/src/memory/tlsf.c",
        "engine/src/memory/yheap.c",
        "engine/src/memory/linear_allocator.c",
        "engine/src/memory/small_blocks.c",
    };
    addTsanRunBinary(b, tsan_step, "schedule_test_tsan", false, &schedule_tsan_srcs, &.{}, &.{}, &.{}, false);

    const audio_tsan_srcs = [_][]const u8{
        "test/jobs/platform.c",
        "test/audio/main.c",
        "test/src/test_manager.c",
        "test/src/audio/yaudio_tests.c",
        "test/src/audio/yaudio_graph_tests.c",
        "engine/src/audio/yaudio.c",
        "engine/src/audio/yaudio_bus.c",
        "engine/src/audio/yaudio_graph.c",
        "engine/src/audio/yaudio_ring.c",
        "engine/src/audio/yaudio_clip.c",
        "engine/src/audio/yaudio_stream.c",
        "engine/src/audio/yaudio_decoder.c",
        "engine/src/audio/yaudio_memory.c",
        "engine/src/io/filesystem.c",
        "engine/src/io/vfs.c",
        "engine/src/systems/job_system.c",
        "engine/src/platform/cpu_topology.c",
        "engine/src/core/thread_profiler.c",
        "engine/src/core/ythread_park.c",
        "engine/src/data_structures/ring_queue.c",
        "engine/src/audio/audio_backend_none.c",
        "engine/src/audio/audio_backend_miniaudio.c",
        "engine/src/core/ymemory.c",
        "engine/src/core/ystring.c",
        "engine/src/math/ymath.c",
        "engine/src/math/ysim_math.c",
        "engine/src/math/transform.c",
        "engine/src/data_structures/darray.c",
        "engine/src/core/clock.c",
        "engine/src/memory/tlsf.c",
        "engine/src/memory/yheap.c",
        "engine/src/memory/linear_allocator.c",
        "engine/src/memory/small_blocks.c",
    };
    addTsanRunBinary(b, tsan_step, "audio_test_tsan", false, &audio_tsan_srcs, &.{}, &.{}, &.{}, false);

    const monocypher_tsan_cmd = b.addSystemCommand(&.{
        b.graph.zig_exe, "cc", "-c", "-fsanitize=thread", "-O1", "-g", "-w", "-fvisibility=hidden",
    });
    monocypher_tsan_cmd.addFileInput(b.path("engine/src/net/vendor/monocypher.c"));
    monocypher_tsan_cmd.addArg("engine/src/net/vendor/monocypher.c");
    monocypher_tsan_cmd.addArg("-o");
    const monocypher_tsan_obj = monocypher_tsan_cmd.addOutputFileArg("monocypher_tsan.o");

    const mbedtls_sources = try collectMbedTlsSources(b, io);
    const mbedtls_ar = b.addSystemCommand(&.{ b.graph.zig_exe, "ar", "rcs" });
    const mbedtls_tsan_archive = mbedtls_ar.addOutputFileArg("libmbedtls_tsan.a");
    for (mbedtls_sources, 0..) |src, idx| {
        const obj_cmd = b.addSystemCommand(&.{
            b.graph.zig_exe, "cc", "-c", "-fsanitize=thread", "-O1", "-g", "-w", "-fvisibility=hidden",
            "-DMBEDTLS_USER_CONFIG_FILE=\"ywmaa_mbedtls_config.h\"",
            "-Iengine/thirdparty/mbedtls", "-Iengine/thirdparty/mbedtls/include", "-Iengine/thirdparty/mbedtls/library",
        });
        obj_cmd.addFileInput(b.path(src));
        obj_cmd.addArg(src);
        obj_cmd.addArg("-o");
        const obj = obj_cmd.addOutputFileArg(b.fmt("mbedtls_tsan_{d}.o", .{idx}));
        mbedtls_ar.addFileArg(obj);
    }

    const net_tsan_srcs = [_][]const u8{
        "test/net/main.c",
        "test/jobs/platform.c",
        "test/src/test_manager.c",
        "test/src/net/net_tests.c",
        "test/src/net/ybitstream_tests.c",
        "test/src/net/net_socket_tests.c",
        "test/src/net/net_transport_tests.c",
        "test/src/net/ynet_crypto_tests.c",
        "test/src/net/ynet_tests.c",
        "test/src/net/net_tls_tests.c",
        "test/src/net/net_http_tests.c",
        "test/src/net/net_ws_tests.c",
        "test/src/net/net_webrtc_tests.c",
        "test/src/net/net_replication_tests.c",
        "test/src/net/net_rpc_tests.c",
        "test/src/net/net_interest_tests.c",
        "test/src/net/net_prediction_tests.c",
        "test/src/net/net_lag_comp_tests.c",
        "engine/src/net/net_socket.c",
        "engine/src/net/net_transport.c",
        "engine/src/net/net_transport_udp.c",
        "engine/src/net/net_transport_sim.c",
        "engine/src/net/net_transport_ws.c",
        "engine/src/net/net_transport_webrtc.c",
        "engine/src/net/net_webrtc_signal.c",
        "engine/src/net/net_tls.c",
        "engine/src/net/net_http.c",
        "engine/src/net/net_ws.c",
        "engine/src/net/net_replication.c",
        "engine/src/net/net_rpc.c",
        "engine/src/net/net_interest.c",
        "engine/src/net/net_prediction.c",
        "engine/src/net/net_lag_comp.c",
        "engine/src/net/ybitstream.c",
        "engine/src/net/ynet_crypto.c",
        "engine/src/net/ynet_channels.c",
        "engine/src/net/ynet.c",
        "engine/src/scene/yworld.c",
        "engine/src/scene/yecs.c",
        "engine/src/core/yreflect.c",
        "engine/src/core/yname.c",
        "engine/src/core/uuid.c",
        "engine/src/systems/job_system.c",
        "engine/src/platform/cpu_topology.c",
        "engine/src/core/thread_profiler.c",
        "engine/src/core/ythread_park.c",
        "engine/src/data_structures/ring_queue.c",
        "engine/src/core/ymemory.c",
        "engine/src/core/clock.c",
        "engine/src/core/ystring.c",
        "engine/src/math/ymath.c",
        "engine/src/math/ysim_math.c",
        "engine/src/math/transform.c",
        "engine/src/data_structures/darray.c",
        "engine/src/memory/tlsf.c",
        "engine/src/memory/yheap.c",
        "engine/src/memory/linear_allocator.c",
        "engine/src/memory/pool_allocator.c",
        "engine/src/memory/small_blocks.c",
    };
    addTsanRunBinary(
        b,
        tsan_step,
        "net_test_tsan",
        false,
        &net_tsan_srcs,
        &.{ "-DMBEDTLS_USER_CONFIG_FILE=\"ywmaa_mbedtls_config.h\"", "-Iengine/thirdparty/mbedtls", "-Iengine/thirdparty/mbedtls/include", "-Iengine/thirdparty/mbedtls/library" },
        &.{},
        &.{ monocypher_tsan_obj, mbedtls_tsan_archive },
        false,
    );

    // scene_test_tsan compiles reload_library.c twice statically so dlopen never mixes runtimes.
    const reload_v1 = b.addSystemCommand(&.{ b.graph.zig_exe, "cc", "-c", "-fsanitize=thread", "-O1", "-g", "-DYIMPORT", "-DRELOAD_VERSION=1", "-DRELOAD_FUNCTION=turret_desc_1", "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-Iengine/src" });
    reload_v1.addFileInput(b.path("test/scene/reload_library.c"));
    reload_v1.addArg("test/scene/reload_library.c");
    reload_v1.addArg("-o");
    const reload_v1_obj = reload_v1.addOutputFileArg("reload_v1_tsan.o");

    const reload_v2 = b.addSystemCommand(&.{ b.graph.zig_exe, "cc", "-c", "-fsanitize=thread", "-O1", "-g", "-DYIMPORT", "-DRELOAD_VERSION=2", "-DRELOAD_FUNCTION=turret_desc_2", "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-Iengine/src" });
    reload_v2.addFileInput(b.path("test/scene/reload_library.c"));
    reload_v2.addArg("test/scene/reload_library.c");
    reload_v2.addArg("-o");
    const reload_v2_obj = reload_v2.addOutputFileArg("reload_v2_tsan.o");

    const scene_compile = b.addSystemCommand(&.{ b.graph.zig_exe, "cc", "-fsanitize=thread", "-O1", "-g", "-DYEXPORT", "-DYSCRIPT_STANDALONE", "-DYSCRIPT_INPUT_STUB_ONLY", "-DYMEMORY_DEBUG=0", "-DRELOAD_STATIC", "-Wall", "-Wpedantic", "-Werror", "-Wno-gnu", "-Wno-missing-braces", "-ffp-contract=off", "-Iengine/src", "-Itest/src" });
    const scene_tsan_srcs = [_][]const u8{
        "engine/src/scene/yecs.c",
        "engine/src/scene/yworld.c",
        "engine/src/scene/yworld_jobs.c",
        "engine/src/scene/yworld_snapshot.c",
        "engine/src/math/ysim_math.c",
        "engine/src/math/ymath.c",
        "engine/src/core/clock.c",
        "engine/src/scene/builtin_components.c",
        "engine/src/scene/scene_tree.c",
        "engine/src/scripting/script_components.c",
        "engine/src/scripting/yscript_backend.c",
        "engine/src/scripting/yhost_api.c",
        "engine/src/input/input_action.c",
        "engine/src/io/vfs_pak.c",
        "test/scripting/input_stub.c",
        "engine/src/scene/scene_sync.c",
        "engine/src/resources/text_model_name.c",
        "engine/src/scene/scene_text.c",
        "engine/src/scene/scene_source.c",
        "engine/src/scene/scene_read.c",
        "engine/src/scene/scene_file.c",
        "engine/src/scene/scene_inherit.c",
        "engine/src/scene/scene_copy.c",
        "engine/src/data_structures/darray.c",
        "engine/src/scene/scene_undo.c",
        "engine/src/scene/scene_surroundings.c",
        "engine/src/core/yundo.c",
        "engine/src/assets/asset_types.c",
        "engine/src/core/ytext.c",
        "engine/src/io/filesystem.c",
        "engine/src/io/vfs.c",
        "engine/src/systems/job_system.c",
        "engine/src/platform/cpu_topology.c",
        "engine/src/core/thread_profiler.c",
        "engine/src/core/ythread_park.c",
        "engine/src/data_structures/ring_queue.c",
        "engine/src/core/yreflect.c",
        "engine/src/math/transform.c",
        "engine/src/renderer/camera.c",
        "engine/src/core/content_hash.c",
        "engine/src/core/uuid.c",
        "engine/src/core/yname.c",
        "engine/src/core/ymemory.c",
        "engine/src/memory/tlsf.c",
        "engine/src/memory/yheap.c",
        "engine/src/memory/linear_allocator.c",
        "engine/src/memory/small_blocks.c",
        "test/memory/platform.c",
        "test/scene/main.c",
        "test/scene/engine_mock.c",
        "test/src/core/yreflect_tests.c",
        "test/src/scene/yworld_tests.c",
        "test/src/scene/yworld_jobs_tests.c",
        "test/src/scene/yworld_snapshot_tests.c",
        "test/src/scene/property_tests.c",
        "test/src/scene/scene_tree_tests.c",
        "test/src/scene/scene_file_tests.c",
        "test/src/scene/scene_inherit_tests.c",
        "test/src/scene/scene_undo_tests.c",
        "test/src/core/yundo_tests.c",
        "test/scene/scene_sync_tests.c",
        "test/scene/reload_tests.c",
    };
    for (scene_tsan_srcs) |src| {
        scene_compile.addFileInput(b.path(src));
        scene_compile.addArg(src);
    }
    scene_compile.addFileArg(reload_v1_obj);
    scene_compile.addFileArg(reload_v2_obj);
    scene_compile.addArg("-o");
    const scene_bin = scene_compile.addOutputFileArg("scene_test_tsan");
    scene_compile.expectExitCode(0);
    const scene_run = std.Build.Step.Run.create(b, "run scene_test_tsan");
    scene_run.addFileArg(scene_bin);
    scene_run.setEnvironmentVariable("TSAN_OPTIONS", "halt_on_error=1:second_deadlock_stack=1:exitcode=66");
    scene_run.expectExitCode(0);
    tsan_step.dependOn(&scene_run.step);

    // Build a shared TSan-instrumented Jolt static archive in parallel for physics & determinism suites.
    const jolt_sources = try collectJoltSources(b, io);
    const jolt_ar = b.addSystemCommand(&.{ b.graph.zig_exe, "ar", "rcs" });
    const jolt_tsan_archive = jolt_ar.addOutputFileArg("libjolt_tsan.a");
    for (jolt_sources, 0..) |src, idx| {
        const obj_cmd = b.addSystemCommand(&.{
            b.graph.zig_exe, "c++", "-c", "-fsanitize=thread", "-O1", "-g",
            "-std=c++17", "-fno-exceptions", "-fno-rtti", "-fvisibility=hidden", "-fno-c++-static-destructors",
            "-DJPH_ENABLE_ASSERTS", "-Iphysics_jolt/thirdparty/jolt",
        });
        if (deterministic) obj_cmd.addArgs(&.{ "-DJPH_CROSS_PLATFORM_DETERMINISTIC", "-ffp-contract=off" });
        obj_cmd.addFileInput(b.path(src));
        obj_cmd.addArg(src);
        obj_cmd.addArg("-o");
        const obj = obj_cmd.addOutputFileArg(b.fmt("jolt_tsan_{d}.o", .{idx}));
        jolt_ar.addFileArg(obj);
    }

    const physics_tsan_srcs = [_][]const u8{
        "test/physics/main.c",
        "test/jobs/platform.c",
        "test/src/physics/yphysics_tests.c",
        "test/src/physics/yphysics_character_tests.c",
        "test/src/physics/yphysics_snapshot_tests.c",
        "engine/src/physics/yphysics.c",
        "engine/src/core/plugin_loader.c",
        "engine/src/core/ystring.c",
        "engine/src/core/ythread_park.c",
        "engine/src/core/thread_profiler.c",
        "engine/src/platform/cpu_topology.c",
        "engine/src/core/ymemory.c",
        "engine/src/data_structures/darray.c",
        "engine/src/data_structures/ring_queue.c",
        "engine/src/math/ymath.c",
        "engine/src/math/ysim_math.c",
        "engine/src/math/transform.c",
        "engine/src/memory/linear_allocator.c",
        "engine/src/memory/tlsf.c",
        "engine/src/memory/yheap.c",
        "engine/src/systems/job_system.c",
        "engine/src/memory/small_blocks.c",
    };
    addTsanRunBinary(b, tsan_step, "physics_test_tsan", true, &physics_tsan_srcs, &.{}, &jolt_plugin_sources, &.{jolt_tsan_archive}, deterministic);
    addTsanRunBinary(b, tsan_step, "determinism_test_tsan", true, &(determinism_c_tests ++ determinism_c_threaded ++ determinism_script_srcs), &.{ "-DYSCRIPT_STANDALONE", "-DYSCRIPT_INPUT_STUB_ONLY" }, &jolt_plugin_sources, &.{jolt_tsan_archive}, deterministic);
    addTsanRunBinary(b, tsan_step, "scene_physics_test_tsan", true, &(scene_physics_c_tests ++ determinism_c_threaded ++ determinism_script_srcs), &.{ "-DYSCRIPT_STANDALONE", "-DYSCRIPT_INPUT_STUB_ONLY" }, &jolt_plugin_sources, &.{jolt_tsan_archive}, deterministic);
}

fn addPhysicsProgram(b: *std.Build, name: []const u8, target: std.Build.ResolvedTarget, jolt: ?*std.Build.Step.Compile, no_threads: bool, debug_memory: bool, deterministic: bool) !*std.Build.Step.Compile {
    const program = b.addExecutable(.{
        .name = name,
        .root_module = b.createModule(.{ .target = target, .optimize = if (debug_memory) .Debug else .ReleaseSafe, .link_libc = true, .link_libcpp = if (jolt != null) true else null }),
    });
    const module = program.root_module;
    module.addIncludePath(b.path("engine/src"));
    module.addIncludePath(b.path("test/src"));
    var shared: std.ArrayList([]const u8) = .empty;
    try shared.appendSlice(b.allocator, &.{ "-DYEXPORT", "-DYSCRIPT_STANDALONE", "-DYSCRIPT_INPUT_STUB_ONLY", "-Wall", "-Werror", if (debug_memory) "-DYMEMORY_DEBUG=1" else "-DYMEMORY_DEBUG=0" });
    if (no_threads) try shared.append(b.allocator, "-DYMEMORY_NO_THREADS");
    if (jolt) |library| {
        var flags: std.ArrayList([]const u8) = .empty;
        try joltFlags(b, &flags, true, deterministic);
        try flags.appendSlice(b.allocator, shared.items);
        module.addIncludePath(b.path("physics_jolt/src"));
        addJoltPluginSources(b, module, flags.items);
        module.linkLibrary(library);
    } else {
        try shared.append(b.allocator, "-DYPHYSICS_NONE");
    }
    try shared.appendSlice(b.allocator, &.{ "-Wpedantic", "-Wno-gnu", "-Wno-missing-braces" });
    for ([_][]const u8{
        "test/physics/main.c",
        "test/jobs/platform.c",
        "test/src/physics/yphysics_tests.c",
        "test/src/physics/yphysics_character_tests.c",
        "test/src/physics/yphysics_snapshot_tests.c",
        "engine/src/physics/yphysics.c",
        "engine/src/core/plugin_loader.c",
        "engine/src/core/ystring.c",
        "engine/src/platform/cpu_topology.c",
        "engine/src/core/thread_profiler.c",
        "engine/src/core/ythread_park.c",
        "engine/src/core/ymemory.c",
        "engine/src/data_structures/darray.c",
        "engine/src/data_structures/ring_queue.c",
        "engine/src/math/ymath.c",
        "engine/src/math/ysim_math.c",
        "engine/src/math/transform.c",
        "engine/src/memory/linear_allocator.c",
        "engine/src/memory/tlsf.c",
        "engine/src/memory/yheap.c",
        "engine/src/systems/job_system.c",
    }) |path| {
        module.addCSourceFile(.{ .file = b.path(path), .flags = shared.items });
    }
    if (!no_threads) module.addCSourceFile(.{ .file = b.path("engine/src/memory/small_blocks.c"), .flags = shared.items });
    return program;
}

/// Worlds without the engine: `zig build test-scene` and `zig build scene-benchmark`.
fn addSceneTests(b: *std.Build, test_step: *std.Build.Step, target: std.Build.ResolvedTarget) void {
    const scene_step = b.step("test-scene", "Run only the tests of worlds without the engine, which are part of test");
    test_step.dependOn(scene_step);
    scene_step.dependOn(addSceneTest(b, "scene_test", target, .ReleaseSafe, false, false));
    scene_step.dependOn(addSceneTest(b, "scene_test_debug", target, .Debug, true, false));
    scene_step.dependOn(addSceneTest(b, "scene_test_nothreads", target, .ReleaseSafe, false, true));
    scene_step.dependOn(addSceneTest(b, "scene_test_debug_nothreads", target, .Debug, true, true));
    if (target.query.isNative() and target.result.cpu.arch == .x86_64 and target.result.os.tag == .linux) {
        const target_32 = b.resolveTargetQuery(.{ .cpu_arch = .x86, .os_tag = .linux, .abi = .musl });
        scene_step.dependOn(addSceneTest(b, "scene_test_32", target_32, .ReleaseSafe, false, false));
        scene_step.dependOn(addSceneTest(b, "scene_test_debug_32", target_32, .Debug, true, false));
    }
    const benchmark_step = b.step("scene-benchmark", "What a world with 100,000 entities costs");
    const run_benchmark = b.addRunArtifact(addSceneProgram(b, "scene_benchmark", "benchmark.c", target, .ReleaseFast, false, false));
    run_benchmark.has_side_effects = true;
    benchmark_step.dependOn(&run_benchmark.step);
    const snap_bench_step = b.step("snapshot-benchmark", "Measure CoW snapshot time and memory for 10,000 entities (1%, 10%, 100% dirty)");
    const run_snap_bench = b.addRunArtifact(addSceneProgram(b, "snapshot_benchmark", "snapshot_benchmark.c", target, .ReleaseFast, false, false));
    run_snap_bench.has_side_effects = true;
    snap_bench_step.dependOn(&run_snap_bench.step);
}

/// Runs the tests, with two versions of a game's library that they load one after the other (test/scene/reload_tests.c).
fn addSceneTest(b: *std.Build, name: []const u8, target: std.Build.ResolvedTarget, optimize: std.builtin.OptimizeMode, debug_memory: bool, no_threads: bool) *std.Build.Step {
    const program = addSceneProgram(b, name, "main.c", target, optimize, debug_memory, no_threads);
    const run = b.addRunArtifact(program);
    // A 32-bit program can't load libraries here, so it has both in it.
    const is_static = target.result.abi == .musl or target.result.os.tag == .windows;
    if (is_static) program.root_module.addCMacro("RELOAD_STATIC", "");
    for ([_][]const u8{ "1", "2" }) |version| {
        const flags = b.allocator.dupe([]const u8, &.{ "-DYIMPORT", "-Wall", "-Wextra", "-Wpedantic", "-Werror", b.fmt("-DRELOAD_VERSION={s}", .{version}), if (is_static) b.fmt("-DRELOAD_FUNCTION=turret_desc_{s}", .{version}) else "-DRELOAD_LOADED" }) catch @panic("OOM");
        const source: std.Build.Module.CSourceFile = .{ .file = b.path("test/scene/reload_library.c"), .flags = flags };
        if (is_static) {
            program.root_module.addCSourceFile(source);
            continue;
        }
        const library = b.addLibrary(.{
            .name = b.fmt("reload_{s}", .{version}),
            .linkage = .dynamic,
            .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
        });
        library.root_module.addIncludePath(b.path("engine/src"));
        library.root_module.addCSourceFile(source);
        run.addArtifactArg(library);
    }
    return &run.step;
}

fn addSceneProgram(b: *std.Build, name: []const u8, main: []const u8, target: std.Build.ResolvedTarget, optimize: std.builtin.OptimizeMode, debug_memory: bool, no_threads: bool) *std.Build.Step.Compile {
    const program = b.addExecutable(.{
        .name = name,
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
    });
    program.root_module.addIncludePath(b.path("engine/src"));
    program.root_module.addIncludePath(b.path("test/src"));
    var flags_list: std.ArrayList([]const u8) = .empty;
    flags_list.appendSlice(b.allocator, &.{ "-DYEXPORT", "-DYSCRIPT_STANDALONE", "-DYSCRIPT_INPUT_STUB_ONLY", "-Wall", "-Werror", "-Wno-missing-braces", "-ffp-contract=off", if (debug_memory) "-DYMEMORY_DEBUG=1" else "-DYMEMORY_DEBUG=0" }) catch @panic("OOM");
    if (no_threads) flags_list.append(b.allocator, "-DYMEMORY_NO_THREADS") catch @panic("OOM");
    const flags = flags_list.items;
    for ([_][]const u8{
        "scene/yecs.c",
        "scene/yworld.c",
        "scene/yworld_jobs.c",
        "scene/yworld_snapshot.c",
        "math/ysim_math.c",
        "math/ymath.c",
        "core/clock.c",
        "scene/builtin_components.c",
        "scene/scene_tree.c",
        "scripting/script_components.c",
        "scripting/yscript_backend.c",
        "scripting/yhost_api.c",
        "input/input_action.c",
        "io/vfs_pak.c",
        "scene/scene_sync.c",
        "resources/text_model_name.c",
        "scene/scene_text.c",
        "scene/scene_source.c",
        "scene/scene_read.c",
        "scene/scene_file.c",
        "scene/scene_inherit.c",
        "scene/scene_copy.c",
        "scene/scene_undo.c",
        "scene/scene_surroundings.c",
        "core/yundo.c",
        "assets/asset_types.c",
        "core/ytext.c",
        "io/filesystem.c",
        "io/vfs.c",
        "systems/job_system.c",
        "platform/cpu_topology.c",
        "core/thread_profiler.c",
        "core/ythread_park.c",
        "data_structures/darray.c",
        "data_structures/ring_queue.c",
        "core/yreflect.c",
        "math/transform.c",
        "renderer/camera.c",
        "core/content_hash.c",
        "core/uuid.c",
        "core/yname.c",
        "core/ymemory.c",
        "memory/tlsf.c",
        "memory/yheap.c",
        "memory/linear_allocator.c",
    }) |path| {
        program.root_module.addCSourceFile(.{ .file = b.path(b.fmt("engine/src/{s}", .{path})), .flags = flags });
    }
    if (!no_threads) {
        program.root_module.addCSourceFile(.{ .file = b.path("engine/src/memory/small_blocks.c"), .flags = flags });
    }
    program.root_module.addCSourceFile(.{ .file = b.path("test/memory/platform.c"), .flags = flags });
    program.root_module.addCSourceFile(.{ .file = b.path("test/scripting/input_stub.c"), .flags = flags });
    program.root_module.addCSourceFile(.{ .file = b.path(b.fmt("test/scene/{s}", .{main})), .flags = flags });
    program.root_module.addCSourceFile(.{ .file = b.path("test/scene/engine_mock.c"), .flags = flags });
    if (std.mem.eql(u8, main, "main.c")) {
        for ([_][]const u8{ "test/src/core/yreflect_tests.c", "test/src/scene/yworld_tests.c", "test/src/scene/yworld_jobs_tests.c", "test/src/scene/yworld_snapshot_tests.c", "test/src/scene/property_tests.c", "test/src/scene/scene_tree_tests.c", "test/src/scene/scene_file_tests.c", "test/src/scene/scene_inherit_tests.c", "test/src/scene/scene_undo_tests.c", "test/src/core/yundo_tests.c", "test/scene/scene_sync_tests.c", "test/scene/reload_tests.c" }) |path| {
            program.root_module.addCSourceFile(.{ .file = b.path(path), .flags = flags });
        }
    }
    return program;
}

/// Adds every .c file under `dir_path`.
fn addCSources(b: *std.Build, io: std.Io, module: *std.Build.Module, dir_path: []const u8, flags: []const []const u8) !void {
    var dir = try std.Io.Dir.cwd().openDir(io, dir_path, .{ .iterate = true });
    defer dir.close(io);
    var walker = try dir.walk(b.allocator);
    defer walker.deinit();
    // Zig 0.17 caches the configure phase: declare walked directories so added or removed files rerun it.
    b.dependOnDirectoryContents(.{ .cwd_relative = dir_path });
    while (try walker.next(io)) |entry| {
        const path = b.pathJoin(&.{ dir_path, entry.path });
        if (entry.kind == .directory) b.dependOnDirectoryContents(.{ .cwd_relative = path });
        if (entry.kind != .file or !std.mem.eql(u8, std.fs.path.extension(entry.basename), ".c")) continue;
        module.addCSourceFile(.{ .file = b.path(path), .flags = flags });
    }
}

/// Every example of docs/scripting, taken out of the pages and compiled as somebody would who copies it.
fn addDocsTests(b: *std.Build, step: *std.Build.Step, tool: *std.Build.Step.Compile, libengine: *std.Build.Step.Compile, physics_plugin: ?*std.Build.Step.Compile, ui_plugin: ?*std.Build.Step.Compile, target: std.Build.ResolvedTarget, flags: []const []const u8) void {
    const check = b.addRunArtifact(tool);
    check.setCwd(b.path("."));
    check.addArgs(&.{ "check", "docs/scripting", "test/docs/reference_examples.c" });
    check.has_side_effects = true; // it looks into folders
    step.dependOn(&check.step);

    const take = b.addRunArtifact(tool);
    take.setCwd(b.path("."));
    take.addArgs(&.{ "examples", "docs/scripting" });
    const examples = take.addOutputDirectoryArg("examples");

    const tests = b.addExecutable(.{ .name = "docs_tests", .root_module = b.createModule(.{ .target = target, .optimize = .debug, .link_libc = true }) });
    tests.root_module.addIncludePath(b.path("engine/src"));
    tests.root_module.addCSourceFiles(.{ .files = &.{ "test/docs/main.c", "test/docs/reference_examples.c" }, .flags = flags });
    tests.root_module.linkLibrary(libengine);
    if (physics_plugin) |plugin| {
        tests.root_module.addIncludePath(b.path("physics_jolt/src"));
        tests.root_module.linkLibrary(plugin);
    }
    if (ui_plugin) |plugin| {
        tests.root_module.addIncludePath(b.path("ywmaa_ui/src"));
        tests.root_module.linkLibrary(plugin);
    }
    const run = b.addRunArtifact(tests);
    run.setCwd(b.path("."));
    step.dependOn(&run.step);

    const Page = struct { name: []const u8, page: []const u8, flag: []const u8 = "-Wall" };
    for ([_]Page{
        .{ .name = "first-component", .page = "first-component" },
        .{ .name = "first-component-small", .page = "first-component", .flag = "-DYHELP_TEXTS_OFF" },
        .{ .name = "start-update-stop", .page = "start-update-stop" },
        .{ .name = "input", .page = "input" },
        .{ .name = "scenes", .page = "scenes" },
        .{ .name = "physics", .page = "physics" },
        .{ .name = "characters", .page = "characters" },
        .{ .name = "sound", .page = "sound" },
        .{ .name = "animation", .page = "animation" },
        .{ .name = "menus", .page = "menus" },
        .{ .name = "systems", .page = "systems" },
        .{ .name = "finding-mistakes", .page = "finding-mistakes" },
    }) |page| {
        if (ui_plugin == null and std.mem.eql(u8, page.name, "menus")) continue;
        const library = b.addLibrary(.{ .name = b.fmt("docs_{s}", .{page.name}), .linkage = .dynamic, .root_module = b.createModule(.{ .target = target, .optimize = .debug, .link_libc = true }) });
        library.root_module.addIncludePath(b.path("engine/src"));
        library.root_module.addIncludePath(b.path("ywmaa_ui/src"));
        library.root_module.addCSourceFile(.{ .file = examples.path(b, b.fmt("{s}/src/my_game.c", .{page.page})), .flags = &.{ "-DYIMPORT", page.flag, "-Wall", "-Werror", "-Wno-missing-braces" } });
        if (target.result.os.tag == .windows) {
            library.root_module.linkLibrary(libengine);
            if (ui_plugin) |plugin| library.root_module.linkLibrary(plugin);
        } else library.linker_allow_shlib_undefined = true;
        run.addPrefixedArtifactArg(b.fmt("{s}=", .{page.name}), library);
    }
    // And as projects that the editor makes: as they are at first, and with the code of the page.
    const Project = struct { name: []const u8, template: []const u8, page: ?[]const u8 = null, file: []const u8 = "" };
    for ([_]Project{
        .{ .name = "first-steps", .template = "c" },
        .{ .name = "first-steps-zig", .template = "zig" },
        .{ .name = "zig", .template = "zig", .page = "zig", .file = "src/my_game.zig" },
    }) |project| {
        const files = b.addWriteFiles();
        const folder = files.addCopyDirectory(b.path(b.fmt("editor_lib/templates/{s}", .{project.template})), "project", .{ .exclude_extensions = if (project.page != null) &.{"my_game.zig"} else &.{} });
        if (project.page) |page| _ = files.addCopyFile(examples.path(b, b.pathJoin(&.{ page, project.file })), b.pathJoin(&.{ "project", project.file }));
        const build_it = b.addSystemCommand(&.{ b.graph.zig_exe, "build" });
        build_it.addPrefixedDirectoryArg("-Dengine=", b.path("."));
        build_it.setName(b.fmt("zig build of a new project, {s}", .{project.name}));
        build_it.setCwd(folder);
        build_it.addArg("--prefix");
        const out = build_it.addOutputDirectoryArg("out");
        build_it.has_side_effects = true; // headers can have changed
        run.addPrefixedFileArg(b.fmt("{s}=", .{project.name}), out.path(b, if (target.result.os.tag == .windows) "bin/my_game.dll" else b.fmt("lib/libmy_game{s}", .{target.result.dynamicLibSuffix()})));
    }
}

/// The pages of docs/scripting inside the program, for the Help pane: `help_files` in editor_lib/src/help_files.h.
fn addHelpFiles(b: *std.Build, io: std.Io, module: *std.Build.Module) !void {
    const folder = "docs/scripting";
    var dir = try std.Io.Dir.cwd().openDir(io, folder, .{ .iterate = true });
    defer dir.close(io);
    var walker = try dir.walk(b.allocator);
    defer walker.deinit();
    b.dependOnDirectoryContents(.{ .cwd_relative = folder });
    var pages = std.array_list.Managed([]const u8).init(b.allocator);
    while (try walker.next(io)) |entry| {
        if (entry.kind == .directory) b.dependOnDirectoryContents(.{ .cwd_relative = b.pathJoin(&.{ folder, entry.path }) });
        if (entry.kind != .file or !std.mem.endsWith(u8, entry.basename, ".md")) continue;
        const path = try b.allocator.dupe(u8, entry.path);
        std.mem.replaceScalar(u8, path, '\\', '/');
        try pages.append(path);
    }
    // The order differs between systems.
    std.mem.sort([]const u8, pages.items, {}, struct {
        fn lessThan(_: void, a: []const u8, c: []const u8) bool {
            return std.mem.lessThan(u8, a, c);
        }
    }.lessThan);
    const files = b.addWriteFiles();
    var texts: []const u8 = "#include \"help_files.h\"\n\n";
    var list: []const u8 = "";
    for (pages.items, 0..) |path, i| {
        _ = files.addCopyFile(b.path(b.pathJoin(&.{ folder, path })), b.pathJoin(&.{ "pages", path }));
        texts = b.fmt("{s}static const char page_{d}[] = {{\n#embed \"pages/{s}\"\n    , 0}};\n", .{ texts, i, path });
        list = b.fmt("{s}    {{\"{s}\", page_{d}, sizeof(page_{d}) - 1}},\n", .{ list, path[0 .. path.len - ".md".len], i, i });
    }
    const source = files.add("help_files.c", b.fmt("{s}\nconst HELP_FILE help_files[] = {{\n{s}}};\nconst u32 help_file_count = {d};\n", .{ texts, list, pages.items.len }));
    module.addCSourceFile(.{ .file = source, .flags = &.{"-Wno-c23-extensions"} });
}

/// A file's content in 32 digits. The build looks again when the file changes.
fn fileHash(b: *std.Build, io: std.Io, path: []const u8) ![]const u8 {
    b.dependOnFileMetadata(b.path(path));
    const bytes = try std.Io.Dir.cwd().readFileAlloc(io, path, b.allocator, .unlimited);
    defer b.allocator.free(bytes);
    var digest: [std.crypto.hash.Blake3.digest_length]u8 = undefined;
    std.crypto.hash.Blake3.hash(bytes, &digest, .{});
    return b.fmt("{x}", .{digest[0..16]});
}

/// Folder of the prebuilt naga library for the target, in vulkan_renderer/thirdparty/naga/bin.
fn nagaLibDir(target: std.Build.ResolvedTarget) ?[]const u8 {
    const arch = target.result.cpu.arch;
    if (target.result.abi.isAndroid()) return switch (arch) {
        .aarch64 => "android-aarch64",
        .arm => "android-armv7",
        else => null,
    };
    return switch (target.result.os.tag) {
        .linux => switch (arch) {
            .x86_64 => "linux-x86_64",
            .aarch64 => "linux-aarch64",
            else => null,
        },
        .windows => if (arch == .x86_64) "windows-x86_64" else null,
        .macos => switch (arch) {
            .x86_64 => "macos-x86_64",
            .aarch64 => "macos-aarch64",
            else => null,
        },
        else => null,
    };
}

/// Finds the NDK's static libunwind for the target, ie.
/// "{sysroot}/../lib/clang/{clang_version}/lib/linux/aarch64/libunwind.a"
fn findNdkLibUnwind(b: *std.Build, io: std.Io, ndk_sysroot_path: []const u8, target: std.Build.ResolvedTarget) ![]const u8 {
    const arch_dir = switch (target.result.cpu.arch) {
        .aarch64 => "aarch64",
        .arm => "arm",
        .x86_64 => "x86_64",
        .x86 => "i386",
        else => return error.UnsupportedAndroidArch,
    };
    const clang_dir_path = b.pathJoin(&.{ std.fs.path.dirname(ndk_sysroot_path).?, "lib", "clang" });

    var clang_dir = try std.Io.Dir.cwd().openDir(io, clang_dir_path, .{ .iterate = true });
    defer clang_dir.close(io);
    var it = clang_dir.iterate();
    while (try it.next(io)) |entry| {
        if (entry.kind != .directory) continue;
        const path = b.pathJoin(&.{ clang_dir_path, entry.name, "lib", "linux", arch_dir, "libunwind.a" });
        if (fileExists(io, path)) return path;
    }
    std.debug.print("libunwind.a for {s} not found in {s}\n", .{ arch_dir, clang_dir_path });
    return error.NdkLibUnwindNotFound;
}

/// Lists every file under `dir_path` (relative to it, '/' separated), with `<version>+<blake3>` as the first line.
/// Skips names that end in one of `excluded_suffixes`, and the names aapt2 leaves out of APKs by default (hidden files, '_' directories, '~' backups).
fn generateAssetManifest(b: *std.Build, io: std.Io, dir_path: []const u8, version: []const u8, excluded_suffixes: []const []const u8) ![]const u8 {
    var paths = std.array_list.Managed([]const u8).init(b.allocator);

    var dir = try std.Io.Dir.cwd().openDir(io, dir_path, .{ .iterate = true });
    defer dir.close(io);
    var walker = try dir.walk(b.allocator);
    defer walker.deinit();

    // Zig 0.17 caches the configure phase: declare walked directories so added or removed files rerun it.
    b.dependOnDirectoryContents(.{ .cwd_relative = dir_path });

    walk: while (try walker.next(io)) |entry| {
        if (entry.kind == .directory) b.dependOnDirectoryContents(.{ .cwd_relative = b.pathJoin(&.{ dir_path, entry.path }) });
        if (entry.kind != .file) continue;
        if (std.mem.startsWith(u8, entry.basename, ".") or std.mem.endsWith(u8, entry.basename, "~")) continue;
        for (excluded_suffixes) |suffix| if (std.mem.endsWith(u8, entry.basename, suffix)) continue :walk;

        var components = std.mem.tokenizeAny(u8, entry.path, "/\\");
        while (components.next()) |component| {
            if (component.ptr != entry.basename.ptr and (component[0] == '_' or component[0] == '.')) continue :walk;
        }

        const rel = try b.allocator.dupe(u8, entry.path);
        std.mem.replaceScalar(u8, rel, '\\', '/');
        try paths.append(rel);
    }

    std.mem.sort([]const u8, paths.items, {}, struct {
        fn lessThan(_: void, a: []const u8, c: []const u8) bool {
            return std.mem.lessThan(u8, a, c);
        }
    }.lessThan);

    // Deterministic content hash so edited assets trigger Android re-extraction without using build timestamps.
    var hasher = std.crypto.hash.Blake3.init(.{});
    hasher.update(version);
    hasher.update("\n");
    for (paths.items) |rel| {
        const full_path = b.pathJoin(&.{ dir_path, rel });
        // Edited assets need a new version line too, otherwise the app keeps its previously extracted copies.
        b.dependOnFileContents(.{ .cwd_relative = full_path });
        const bytes = try std.Io.Dir.cwd().readFileAlloc(io, full_path, b.allocator, .unlimited);
        defer b.allocator.free(bytes);
        hasher.update(rel);
        hasher.update("\x00");
        hasher.update(bytes);
        hasher.update("\x00");
    }
    var digest: [std.crypto.hash.Blake3.digest_length]u8 = undefined;
    hasher.final(&digest);

    var manifest = std.array_list.Managed(u8).init(b.allocator);
    try manifest.appendSlice(b.fmt("{s}+{x}\n", .{ version, digest[0..16] }));
    for (paths.items) |rel| {
        try manifest.appendSlice(rel);
        try manifest.append('\n');
    }
    return manifest.items;
}

fn fileExists(io: std.Io, path: []const u8) bool {
    const file_result = std.Io.Dir.cwd().openFile(io, path, .{}) catch return false;
    defer file_result.close(io);
    return true;
}

fn createEmptyFile(io: std.Io, path: []const u8) !void {
    const file = try std.Io.Dir.cwd().createFile(io, path, .{});
    file.close(io);
}

fn runCommand(io: std.Io, argv: [3][]const u8) bool {
    var child = std.process.spawn(io, .{
        .argv = &argv,
        .stdin = .ignore,
        // Since Zig 0.17 this script's stdout is the configuration file the build runner loads,
        // a child printing there corrupts it ("failed to load configuration file: OutOfMemory").
        .stdout = .{ .file = std.Io.File.stderr() },
    }) catch |err| {
        std.debug.print("Failed to spawn child process: {}\n", .{err});
        return false;
    };

    std.debug.print("Child process spawned successfully.\n", .{});

    const term = child.wait(io) catch |err| {
        std.debug.print("Error while waiting for child process: {}\n", .{err});
        return false;
    };

    return term == .exited and term.exited == 0;
}
