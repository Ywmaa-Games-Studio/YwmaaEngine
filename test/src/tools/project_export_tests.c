#include "project_export_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/game_run.h>
#include <core/project.h>
#include <core/version.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <io/vfs_pak.h>
#include <scene/scene_tree.h>
#include <scripting/yscript_aot.h>
#include <tools/apk_sign.h>
#include <tools/project_export.h>

#include <stdio.h>
#include <string.h>

#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

#define EXPORT_TEST_DIR ".zig-cache/project_export_test"

static b8 write_text(const char* path, const char* text) {
    return filesystem_create_parent_folders(path) && filesystem_write_file(path, text, strlen(text));
}

static void clean_dir(const char* name, b8 is_folder, void* user) {
    char path[VFS_PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", (const char*)user, name);
    if (is_folder) filesystem_list(path, clean_dir, path);
    filesystem_remove(path);
}

static u32 build_min_axml(u8 out[256]) {
    const char* s0 = "com.ywmaa.template";
    const char* s1 = "YwmaaGame";
    u8 sd[128];
    u32 pos = 0;
    const u32 off0 = pos;
    sd[pos++] = (u8)strlen(s0); sd[pos++] = (u8)strlen(s0);
    memcpy(sd + pos, s0, strlen(s0)); pos += (u32)strlen(s0); sd[pos++] = 0;
    const u32 off1 = pos;
    sd[pos++] = (u8)strlen(s1); sd[pos++] = (u8)strlen(s1);
    memcpy(sd + pos, s1, strlen(s1)); pos += (u32)strlen(s1); sd[pos++] = 0;
    while (pos & 3u) sd[pos++] = 0;
    const u32 ss = 28u + 8u;
    const u32 sps = ss + pos;
    const u32 total = 8u + sps;
    memset(out, 0, total);
    out[0] = 3; out[2] = 8; out[4] = (u8)total; out[5] = (u8)(total >> 8);
    out[8] = 1; out[10] = 28; out[12] = (u8)sps; out[13] = (u8)(sps >> 8);
    out[16] = 2; out[24] = 0; out[25] = 1;  // UTF-8 flag
    out[28] = (u8)ss;
    out[36] = (u8)off0; out[40] = (u8)off1;
    memcpy(out + 8 + ss, sd, pos);
    return total;
}

static u8 tier1_linux_android_export_and_pak_boot(void) {
    filesystem_list(EXPORT_TEST_DIR, clean_dir, EXPORT_TEST_DIR);

#define PROJ_DIR EXPORT_TEST_DIR "/proj"
#define TPL_DIR EXPORT_TEST_DIR "/templates"
    const char* linux_out = "../out_linux";
    const char* apk_out = "../out_game.apk";

    PROJECT proj;
    expect_to_be_true(filesystem_create_parent_folders(PROJ_DIR "/x"));
    expect_to_be_true(project_create(PROJ_DIR, "Export Demo", &proj));

    // Create mock Linux template binary + shared lib.
    expect_to_be_true(write_text(TPL_DIR "/linux/ywmaa-template-linux", "MOCK_ELF"));
    expect_to_be_true(write_text(TPL_DIR "/linux/lib/libengine.so", "MOCK_LIBENGINE"));

    // Create mock Android template APK.
    u8 axml[256];
    const u32 axml_size = build_min_axml(axml);
    expect_to_be_true(filesystem_create_parent_folders(EXPORT_TEST_DIR "/axml/AndroidManifest.xml"));
    expect_to_be_true(filesystem_write_file(EXPORT_TEST_DIR "/axml/AndroidManifest.xml", axml, axml_size));
    const YZIP_INPUT_FILE tpl_files[] = {{EXPORT_TEST_DIR "/axml/AndroidManifest.xml", "AndroidManifest.xml", 4}};
    char err[256] = {0};
    expect_to_be_true(filesystem_create_parent_folders(TPL_DIR "/android/x"));
    expect_to_be_true(yzip_write_stored(TPL_DIR "/android/ywmaa-template-android.apk", tpl_files, 1, err, sizeof(err)));

    // Tier 1 Linux export with no_zig = true.
    PROJECT_EXPORT_PRESET linux_preset;
    project_export_preset_defaults(&linux_preset);
    snprintf(linux_preset.output_path, sizeof(linux_preset.output_path), "%s", linux_out);
    EXPORT_RUN_RESULT res;
    const EXPORT_RUN_CONFIG lcfg = {
        .project_in_memory = &proj,
        .target = EXPORT_TARGET_LINUX,
        .preset_override = &linux_preset,
        .templates_dir = TPL_DIR,
        .no_zig = true,
    };
    expect_to_be_true(export_project_run(&lcfg, &res));
    expect_to_be_true(res.ok && !res.used_zig);
    expect_to_be_true(filesystem_exists(EXPORT_TEST_DIR "/out_linux/export_demo"));
    expect_to_be_true(filesystem_exists(EXPORT_TEST_DIR "/out_linux/lib/libengine.so"));
    expect_to_be_true(filesystem_exists(EXPORT_TEST_DIR "/out_linux/game.ypak"));
    expect_to_be_false(filesystem_exists(EXPORT_TEST_DIR "/out_linux/assets"));

    // Verify embedded project.yproj and zero-growth level arena boot strictly from game.ypak!
    PROJECT from_pak;
    expect_to_be_true(project_load_from_pak(EXPORT_TEST_DIR "/out_linux/game.ypak", &from_pak));
    expect_to_be_true(strcmp(from_pak.name, "Export Demo") == 0);
    expect_to_be_true(strcmp(from_pak.engine_version, yengine_version_string()) == 0);
    expect_to_be_true(asset_id_equal(from_pak.id, proj.id));

    VFS_PAK* pak = 0;
    expect_to_be_true(vfs_pak_mount_game(EXPORT_TEST_DIR "/out_linux/game.ypak", 0, &pak));
    yname_system_init();
    GAME_RUN run;
    expect_to_be_true(game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = from_pak.entry_scene_path, .leaves_audio_output_closed = true}));
    expect_to_be_true(run.has_level_arena && run.level_arena.growth_count == 0);
    game_run_stop(&run);
    vfs_pak_unmount(pak);

    // Tier 1 Android APK export with no_zig = true.
    PROJECT_EXPORT_PRESET apk_preset;
    project_export_preset_defaults(&apk_preset);
    snprintf(apk_preset.output_path, sizeof(apk_preset.output_path), "%s", apk_out);
    snprintf(apk_preset.package_name, sizeof(apk_preset.package_name), "com.example.exportdemo");
    snprintf(apk_preset.app_label, sizeof(apk_preset.app_label), "Export Demo");
    const EXPORT_RUN_CONFIG acfg = {
        .project_in_memory = &proj,
        .target = EXPORT_TARGET_ANDROID,
        .preset_override = &apk_preset,
        .templates_dir = TPL_DIR,
        .no_zig = true,
    };
    expect_to_be_true(export_project_run(&acfg, &res));
    expect_to_be_true(res.ok && !res.used_zig);
    APK_VERIFY_RESULT vr = {0};
    expect_to_be_true(apk_v2_verify_file(EXPORT_TEST_DIR "/out_game.apk", &vr) && vr.ok);

    // Tier 1 Web export patches <meta name="generator" ...> with engine version.
    expect_to_be_true(write_text(EXPORT_TEST_DIR "/web_tpl/index.html",
                                 "<!DOCTYPE html><html><head><meta name=\"generator\" content=\"Ywmaa Engine\"><title>YwmaaGame</title></head><body></body></html>"));
    const YZIP_INPUT_FILE web_tpl_files[] = {{EXPORT_TEST_DIR "/web_tpl/index.html", "index.html", 0}};
    expect_to_be_true(filesystem_create_parent_folders(TPL_DIR "/web/x"));
    expect_to_be_true(yzip_write_stored(TPL_DIR "/web/ywmaa-template-web.zip", web_tpl_files, 1, err, sizeof(err)));
    PROJECT_EXPORT_PRESET web_preset;
    project_export_preset_defaults(&web_preset);
    snprintf(web_preset.output_path, sizeof(web_preset.output_path), "%s", "../out_web");
    const EXPORT_RUN_CONFIG wcfg = {
        .project_in_memory = &proj,
        .target = EXPORT_TARGET_WEB,
        .preset_override = &web_preset,
        .templates_dir = TPL_DIR,
        .no_zig = true,
    };
    expect_to_be_true(export_project_run(&wcfg, &res));
    expect_to_be_true(res.ok && !res.used_zig);
    u64 html_size = 0;
    char* html = filesystem_read_file(EXPORT_TEST_DIR "/out_web/index.html", &html_size);
    char expected_meta[128];
    snprintf(expected_meta, sizeof(expected_meta), "<meta name=\"generator\" content=\"Ywmaa Engine %s\">", yengine_version_string());
    expect_to_be_true(html && strstr(html, expected_meta) != 0 && strstr(html, "<title>Export Demo</title>") != 0);
    if (html) yfree(html);
    return true;
}

static u8 tier2_zig_export_without_template(void) {
#define T2_DIR ".zig-cache/project_export_tier2_test"
#define T2_PROJ T2_DIR "/proj"
#define T2_EMPTY_TPL T2_DIR "/empty_templates"
#define T2_ENGINE T2_DIR "/mock_engine"
#define T2_NO_BUILD_ENGINE T2_DIR "/engine_no_build"
    filesystem_list(T2_DIR, clean_dir, T2_DIR);

    // 1. export_engine_source_find requires both engine/src/core/game_lib.h and build.zig.
    expect_to_be_true(write_text(T2_ENGINE "/engine/src/core/game_lib.h", "// header\n"));
    expect_to_be_true(write_text(T2_ENGINE "/build.zig", "// build\n"));
    expect_to_be_true(write_text(T2_NO_BUILD_ENGINE "/engine/src/core/game_lib.h", "// header\n"));
    char found_root[VFS_PATH_MAX] = {0};
    expect_to_be_true(export_engine_source_find(0, T2_ENGINE, 0, found_root));
    expect_to_be_true(strcmp(found_root, T2_ENGINE) == 0);
    expect_to_be_false(export_engine_source_find(0, T2_NO_BUILD_ENGINE, 0, found_root));

    PROJECT proj;
    expect_to_be_true(filesystem_create_parent_folders(T2_PROJ "/x"));
    expect_to_be_true(project_create(T2_PROJ, "Export Demo", &proj));

    // Seed an empty template dir so ambient templates are never picked up.
    expect_to_be_true(filesystem_create_parent_folders(T2_EMPTY_TPL "/x"));

    // 2. Missing template with no_zig = true fails cleanly.
    PROJECT_EXPORT_PRESET preset;
    project_export_preset_defaults(&preset);
    snprintf(preset.output_path, sizeof(preset.output_path), "../out_no_zig");
    EXPORT_RUN_RESULT res;
    const EXPORT_RUN_CONFIG no_zig_cfg = {
        .project_in_memory = &proj,
        .target = EXPORT_TARGET_LINUX,
        .preset_override = &preset,
        .templates_dir = T2_EMPTY_TPL,
        .engine_root_override = T2_ENGINE,
        .no_zig = true,
    };
    expect_to_be_false(export_project_run(&no_zig_cfg, &res));
    expect_to_be_true(!res.ok && res.error[0] != 0);

    // 3. Missing template with preset.aot_on_export = EXPORT_AOT_OFF fails cleanly.
    project_export_preset_defaults(&preset);
    preset.aot_on_export = EXPORT_AOT_OFF;
    snprintf(preset.output_path, sizeof(preset.output_path), "../out_aot_off");
    const EXPORT_RUN_CONFIG aot_off_cfg = {
        .project_in_memory = &proj,
        .target = EXPORT_TARGET_LINUX,
        .preset_override = &preset,
        .templates_dir = T2_EMPTY_TPL,
        .engine_root_override = T2_ENGINE,
    };
    expect_to_be_false(export_project_run(&aot_off_cfg, &res));
    expect_to_be_true(!res.ok && res.error[0] != 0);

#ifndef _WIN32
    char cwd[VFS_PATH_MAX];
    expect_to_be_true(getcwd(cwd, sizeof(cwd)) != 0);

    // Prepare valid seed web zip and seed android apk inside T2_ENGINE.
    expect_to_be_true(write_text(T2_DIR "/web_seed/index.html", "<html><head><title>Template</title></head></html>"));
    const YZIP_INPUT_FILE web_files[] = {{T2_DIR "/web_seed/index.html", "index.html", 0}};
    char err[256] = {0};
    expect_to_be_true(yzip_write_stored(T2_ENGINE "/seed_web.zip", web_files, 1, err, sizeof(err)));

    u8 axml[256];
    const u32 axml_size = build_min_axml(axml);
    expect_to_be_true(filesystem_create_parent_folders(T2_DIR "/axml/AndroidManifest.xml"));
    expect_to_be_true(filesystem_write_file(T2_DIR "/axml/AndroidManifest.xml", axml, axml_size));
    const YZIP_INPUT_FILE tpl_files[] = {{T2_DIR "/axml/AndroidManifest.xml", "AndroidManifest.xml", 4}};
    expect_to_be_true(yzip_write_stored(T2_ENGINE "/seed_android.apk", tpl_files, 1, err, sizeof(err)));

    // Write executable mock zig scripts using absolute paths because run_sync chdirs into engine_root.
    const char* mock_zig_rel = T2_DIR "/mock_zig.sh";
    const char* fail_zig_rel = T2_DIR "/fail_zig.sh";
    const char* mock_zig_script =
        "#!/bin/sh\n"
        "printf '%s\\n' \"$*\" >> ./mock_zig_args.txt\n"
        "is_tpl=0\n"
        "has_imp=0\n"
        "is_openxr=0\n"
        "tgt=linux\n"
        "for a in \"$@\"; do\n"
        "  case \"$a\" in\n"
        "    export-template) is_tpl=1 ;;\n"
        "    -Druntime-importers=true) has_imp=1 ;;\n"
        "    -Dopenxr=true) is_openxr=1 ;;\n"
        "    -Dtarget=x86_64-windows) tgt=windows ;;\n"
        "    -Dtarget=wasm32-emscripten) tgt=web ;;\n"
        "    -Dtarget=aarch64-linux-android) tgt=android ;;\n"
        "  esac\n"
        "done\n"
        "if [ \"$is_tpl\" -ne 1 ]; then exit 2; fi\n"
        "if [ \"$tgt\" = android ] && [ \"$is_openxr\" -eq 1 ]; then tgt=quest; fi\n"
        "var=\"$tgt\"\n"
        "if [ \"$has_imp\" -eq 1 ]; then var=\"$tgt-importers\"; fi\n"
        "dir=\"./zig-out/templates/$var\"\n"
        "mkdir -p \"$dir\"\n"
        "case \"$tgt\" in\n"
        "  linux) mkdir -p \"$dir/lib\"; printf 'MOCK_ELF' > \"$dir/ywmaa-template-linux\"; printf 'MOCK_LIB' > \"$dir/lib/libengine.so\" ;;\n"
        "  windows) printf 'MOCK_PE' > \"$dir/ywmaa-template-windows.exe\"; printf 'MOCK_DLL' > \"$dir/engine.dll\" ;;\n"
        "  web) cp ./seed_web.zip \"$dir/ywmaa-template-web.zip\" ;;\n"
        "  android) cp ./seed_android.apk \"$dir/ywmaa-template-android.apk\" ;;\n"
        "  quest) cp ./seed_android.apk \"$dir/ywmaa-template-quest.apk\" ;;\n"
        "esac\n"
        "exit 0\n";
    expect_to_be_true(write_text(mock_zig_rel, mock_zig_script));
    expect_to_be_true(chmod(mock_zig_rel, 0755) == 0);
    expect_to_be_true(write_text(fail_zig_rel, "#!/bin/sh\nexit 1\n"));
    expect_to_be_true(chmod(fail_zig_rel, 0755) == 0);

    char mock_zig_abs[VFS_PATH_MAX], fail_zig_abs[VFS_PATH_MAX], engine_abs[VFS_PATH_MAX];
    expect_to_be_true(snprintf(mock_zig_abs, sizeof(mock_zig_abs), "%s/%s", cwd, mock_zig_rel) < (i32)sizeof(mock_zig_abs));
    expect_to_be_true(snprintf(fail_zig_abs, sizeof(fail_zig_abs), "%s/%s", cwd, fail_zig_rel) < (i32)sizeof(fail_zig_abs));
    expect_to_be_true(snprintf(engine_abs, sizeof(engine_abs), "%s/%s", cwd, T2_ENGINE) < (i32)sizeof(engine_abs));

    // 4. Missing template with zig present but engine root missing build.zig fails cleanly.
    project_export_preset_defaults(&preset);
    snprintf(preset.output_path, sizeof(preset.output_path), "../out_no_build");
    const EXPORT_RUN_CONFIG no_build_cfg = {
        .project_in_memory = &proj,
        .target = EXPORT_TARGET_LINUX,
        .preset_override = &preset,
        .templates_dir = T2_EMPTY_TPL,
        .engine_root_override = T2_NO_BUILD_ENGINE,
        .zig_override = mock_zig_abs,
    };
    expect_to_be_false(export_project_run(&no_build_cfg, &res));
    expect_to_be_true(!res.ok && res.error[0] != 0);

    // 5a. Linux (cooked_only = true)
    filesystem_remove(T2_ENGINE "/mock_zig_args.txt");
    project_export_preset_defaults(&preset);
    preset.cooked_only = true;
    snprintf(preset.output_path, sizeof(preset.output_path), "../out_linux");
    EXPORT_RUN_CONFIG cfg = {
        .project_in_memory = &proj,
        .target = EXPORT_TARGET_LINUX,
        .preset_override = &preset,
        .templates_dir = T2_EMPTY_TPL,
        .engine_root_override = engine_abs,
        .zig_override = mock_zig_abs,
    };
    expect_to_be_true(export_project_run(&cfg, &res));
    expect_to_be_true(res.ok && res.used_zig);
    u64 args_size = 0;
    char* args_txt = filesystem_read_file(T2_ENGINE "/mock_zig_args.txt", &args_size);
    expect_to_be_true(args_txt && strstr(args_txt, "export-template") && strstr(args_txt, "-Druntime-importers=false"));
    if (args_txt) yfree(args_txt);
    expect_to_be_true(filesystem_exists(T2_DIR "/out_linux/export_demo"));
    expect_to_be_true(filesystem_exists(T2_DIR "/out_linux/lib/libengine.so"));
    expect_to_be_true(filesystem_exists(T2_DIR "/out_linux/game.ypak"));
    PROJECT from_pak;
    expect_to_be_true(project_load_from_pak(T2_DIR "/out_linux/game.ypak", &from_pak));
    expect_to_be_true(strcmp(from_pak.name, "Export Demo") == 0);

    // 5b. Windows (cooked_only = false)
    filesystem_remove(T2_ENGINE "/mock_zig_args.txt");
    project_export_preset_defaults(&preset);
    preset.cooked_only = false;
    snprintf(preset.output_path, sizeof(preset.output_path), "../out_windows");
    cfg.target = EXPORT_TARGET_WINDOWS;
    expect_to_be_true(export_project_run(&cfg, &res));
    expect_to_be_true(res.ok && res.used_zig);
    args_txt = filesystem_read_file(T2_ENGINE "/mock_zig_args.txt", &args_size);
    expect_to_be_true(args_txt && strstr(args_txt, "export-template") && strstr(args_txt, "-Dtarget=x86_64-windows") && strstr(args_txt, "-Druntime-importers=true"));
    if (args_txt) yfree(args_txt);
    expect_to_be_true(filesystem_exists(T2_DIR "/out_windows/export_demo.exe"));
    expect_to_be_true(filesystem_exists(T2_DIR "/out_windows/engine.dll"));
    expect_to_be_true(filesystem_exists(T2_DIR "/out_windows/game.ypak"));

    // 5c. Web (cooked_only = true)
    filesystem_remove(T2_ENGINE "/mock_zig_args.txt");
    project_export_preset_defaults(&preset);
    preset.cooked_only = true;
    snprintf(preset.output_path, sizeof(preset.output_path), "../out_web");
    cfg.target = EXPORT_TARGET_WEB;
    expect_to_be_true(export_project_run(&cfg, &res));
    expect_to_be_true(res.ok && res.used_zig);
    args_txt = filesystem_read_file(T2_ENGINE "/mock_zig_args.txt", &args_size);
    expect_to_be_true(args_txt && strstr(args_txt, "export-template") && strstr(args_txt, "-Dtarget=wasm32-emscripten") && strstr(args_txt, "-Dtemplate=true") && strstr(args_txt, "-Druntime-importers=false"));
    if (args_txt) yfree(args_txt);
    expect_to_be_true(filesystem_exists(T2_DIR "/out_web/index.html"));
    expect_to_be_true(filesystem_exists(T2_DIR "/out_web/game.ypak"));

    // 5d. Android (cooked_only = true)
    filesystem_remove(T2_ENGINE "/mock_zig_args.txt");
    project_export_preset_defaults(&preset);
    preset.cooked_only = true;
    snprintf(preset.output_path, sizeof(preset.output_path), "../out_android.apk");
    snprintf(preset.package_name, sizeof(preset.package_name), "com.example.t2android");
    snprintf(preset.app_label, sizeof(preset.app_label), "T2 Android");
    cfg.target = EXPORT_TARGET_ANDROID;
    expect_to_be_true(export_project_run(&cfg, &res));
    expect_to_be_true(res.ok && res.used_zig);
    args_txt = filesystem_read_file(T2_ENGINE "/mock_zig_args.txt", &args_size);
    expect_to_be_true(args_txt && strstr(args_txt, "export-template") && strstr(args_txt, "-Dtarget=aarch64-linux-android") && strstr(args_txt, "-Druntime-importers=false") && !strstr(args_txt, "-Dopenxr=true"));
    if (args_txt) yfree(args_txt);
    APK_VERIFY_RESULT vr = {0};
    expect_to_be_true(apk_v2_verify_file(T2_DIR "/out_android.apk", &vr) && vr.ok);

    // 5e. Quest (cooked_only = true)
    filesystem_remove(T2_ENGINE "/mock_zig_args.txt");
    project_export_preset_defaults(&preset);
    preset.cooked_only = true;
    snprintf(preset.output_path, sizeof(preset.output_path), "../out_quest.apk");
    snprintf(preset.package_name, sizeof(preset.package_name), "com.example.t2quest");
    snprintf(preset.app_label, sizeof(preset.app_label), "T2 Quest");
    cfg.target = EXPORT_TARGET_QUEST;
    expect_to_be_true(export_project_run(&cfg, &res));
    expect_to_be_true(res.ok && res.used_zig);
    args_txt = filesystem_read_file(T2_ENGINE "/mock_zig_args.txt", &args_size);
    expect_to_be_true(args_txt && strstr(args_txt, "export-template") && strstr(args_txt, "-Dtarget=aarch64-linux-android") && strstr(args_txt, "-Dopenxr=true") && strstr(args_txt, "-Druntime-importers=false"));
    if (args_txt) yfree(args_txt);
    vr = (APK_VERIFY_RESULT){0};
    expect_to_be_true(apk_v2_verify_file(T2_DIR "/out_quest.apk", &vr) && vr.ok);

    // 6. Failing zig returns false with an error message.
    project_export_preset_defaults(&preset);
    snprintf(preset.output_path, sizeof(preset.output_path), "../out_fail");
    cfg.target = EXPORT_TARGET_LINUX;
    cfg.zig_override = fail_zig_abs;
    expect_to_be_false(export_project_run(&cfg, &res));
    expect_to_be_true(!res.ok && res.error[0] != 0);
#endif
    return true;
}

static u8 yscript_aot_export_fallback_and_zig_find(void) {
#define AOT_EXP_DIR ".zig-cache/project_export_aot_test"
    filesystem_list(AOT_EXP_DIR, clean_dir, AOT_EXP_DIR);
    PROJECT proj;
    expect_to_be_true(filesystem_create_parent_folders(AOT_EXP_DIR "/proj/assets/scripts/x"));
    expect_to_be_true(project_create(AOT_EXP_DIR "/proj", "AOT Demo", &proj));
    expect_to_be_true(write_text(AOT_EXP_DIR "/proj/assets/scripts/spin.yscript",
                                 "var speed: float = 2.0;\nfunc on_update(dt: float) { translate(Vector3(speed * dt, 0.0, 0.0)); }\n"));
    expect_to_be_true(write_text(AOT_EXP_DIR "/tpl/linux/ywmaa-template-linux", "MOCK_ELF"));
    expect_to_be_true(write_text(AOT_EXP_DIR "/tpl/linux/lib/libengine.so", "MOCK_LIB"));

    // 1. Export with no_zig=true falls back cleanly to interpreted (.yscript remains in game.ypak).
    PROJECT_EXPORT_PRESET preset;
    project_export_preset_defaults(&preset);
    snprintf(preset.output_path, sizeof(preset.output_path), "../out_interp");
    EXPORT_RUN_RESULT res;
    const EXPORT_RUN_CONFIG cfg_no_zig = {
        .project_in_memory = &proj,
        .target = EXPORT_TARGET_LINUX,
        .preset_override = &preset,
        .templates_dir = AOT_EXP_DIR "/tpl",
        .no_zig = true,
    };
    expect_to_be_true(export_project_run(&cfg_no_zig, &res));
    expect_to_be_true(res.ok && !res.aot_scripts_compiled && !res.interpreter_stripped);
    expect_to_be_false(filesystem_exists(AOT_EXP_DIR "/out_interp/lib/libywmaa_aot_scripts.so"));

    // 2. export_zig_find_ex discovers <project>/.ywmaa/toolchain/zig.
#ifndef _WIN32
    expect_to_be_true(write_text(AOT_EXP_DIR "/proj/.ywmaa/toolchain/zig", "#!/bin/sh\nexit 0\n"));
    chmod(AOT_EXP_DIR "/proj/.ywmaa/toolchain/zig", 0755);
    char found_zig[VFS_PATH_MAX] = {0};
    expect_to_be_true(export_zig_find_ex(&proj, 0, 0, 0, found_zig));
    expect_to_be_true(strstr(found_zig, ".ywmaa/toolchain/zig") != 0);
#endif
    return true;
}

static u8 yscript_aot_export_c99_and_zig_end_to_end(void) {
#if defined(_WIN32) || !defined(YSCRIPT_YSCRIPT_ENABLED) || !YSCRIPT_YSCRIPT_ENABLED
    return true;
#else
#define AOT_E2E_DIR ".zig-cache/project_export_aot_e2e"
    filesystem_list(AOT_E2E_DIR, clean_dir, AOT_E2E_DIR);

    char zig_bin[VFS_PATH_MAX] = {0};
    if (!export_zig_find_ex(0, 0, 0, 0, zig_bin)) {
        // Real zig compiler not on PATH/env in this environment; skip gracefully.
        return true;
    }

    PROJECT proj;
    expect_to_be_true(filesystem_create_parent_folders(AOT_E2E_DIR "/proj/assets/scripts/x"));
    expect_to_be_true(project_create(AOT_E2E_DIR "/proj", "AOT E2E", &proj));

    static const char script_id_str[] = "9a8b7c6d-5e4f-4321-89ab-0123456789ab";
    expect_to_be_true(write_text(AOT_E2E_DIR "/proj/assets/scripts/spin.yscript",
                                 "var speed: float = 4.0;\n"
                                 "func on_update(dt: float) {\n"
                                 "    translate(Vector3(speed * dt, 0.0, 0.0));\n"
                                 "}\n"));
    char sidecar[256];
    snprintf(sidecar, sizeof(sidecar),
             "!version = 1\nid = \"%s\"\n", script_id_str);
    expect_to_be_true(write_text(AOT_E2E_DIR "/proj/assets/scripts/spin.yscript.import", sidecar));

    const char* scene_src =
        "!version = 1\n"
        "id = \"7f6e5d4c-3b2a-4109-8fed-cba987654321\"\n\n"
        "[ext_resource]\n"
        "1 = { id = \"9a8b7c6d-5e4f-4321-89ab-0123456789ab\", path = \"res://scripts/spin.yscript\" }\n\n"
        "[entity id=\"1\" name=\"Main\"]\n"
        "Transform = {}\n\n"
        "[entity id=\"2\" name=\"Mover\" parent=\"1\"]\n"
        "Transform = {}\n"
        "Script = { script_asset = @ext(1) }\n";
    expect_to_be_true(write_text(AOT_E2E_DIR "/proj/assets/scenes/main.y_scene", scene_src));

    // Mock both standard and -no-yscript templates.
    expect_to_be_true(write_text(AOT_E2E_DIR "/tpl/linux/ywmaa-template-linux", "MOCK_ELF"));
    expect_to_be_true(write_text(AOT_E2E_DIR "/tpl/linux/lib/libengine.so", "MOCK_LIB"));
    expect_to_be_true(write_text(AOT_E2E_DIR "/tpl/linux-no-yscript/ywmaa-template-linux", "MOCK_ELF_STRIPPED"));
    expect_to_be_true(write_text(AOT_E2E_DIR "/tpl/linux-no-yscript/lib/libengine.so", "MOCK_LIB_STRIPPED"));

    const E_EXPORT_AOT_MODE modes[2] = {EXPORT_AOT_C, EXPORT_AOT_ZIG};
    const char* outs[2] = {"../out_c", "../out_zig"};
    f32 moved_x[2] = {0.0f, 0.0f};

    yname_system_init();
    for (u32 m = 0; m < 2; ++m) {
        PROJECT_EXPORT_PRESET preset;
        project_export_preset_defaults(&preset);
        preset.aot_on_export = modes[m];
        snprintf(preset.output_path, sizeof(preset.output_path), "%s", outs[m]);
        proj.scripting_strip_interpreter_when_aot = true;

        EXPORT_RUN_RESULT res;
        const EXPORT_RUN_CONFIG cfg = {
            .project_in_memory = &proj,
            .target = EXPORT_TARGET_LINUX,
            .preset_override = &preset,
            .templates_dir = AOT_E2E_DIR "/tpl",
            .zig_override = zig_bin,
        };
        expect_to_be_true(export_project_run(&cfg, &res));
        expect_to_be_true(res.ok && res.used_zig && res.aot_scripts_compiled);
        expect_should_be(1U, res.aot_script_count);
        expect_to_be_true(res.interpreter_stripped);

        char bundle_dir[VFS_PATH_MAX], aot_so[VFS_PATH_MAX], pak_path[VFS_PATH_MAX];
        snprintf(bundle_dir, sizeof(bundle_dir), AOT_E2E_DIR "/%s", m == 0 ? "out_c" : "out_zig");
        snprintf(aot_so, sizeof(aot_so), "%s/lib/libywmaa_aot_scripts.so", bundle_dir);
        snprintf(pak_path, sizeof(pak_path), "%s/game.ypak", bundle_dir);
        expect_to_be_true(filesystem_exists(aot_so));

        // Raw .yscript source must be stripped from game.ypak when strip_interpreter_when_aot = true.
        void* peek_data = 0;
        u64 peek_size = 0;
        expect_to_be_false(vfs_pak_peek_file(pak_path, "res://scripts/spin.yscript", &peek_data, &peek_size));
        expect_to_be_false(vfs_pak_peek_file(pak_path, "scripts/spin.yscript", &peek_data, &peek_size));

        // Load compiled AOT bundle, boot stripped game.ypak, tick one frame, and verify entity moved!
        yscript_aot_registry_clear();
        YSCRIPT_AOT_LIBRARY aot_lib = {0};
        expect_to_be_true(yscript_aot_library_load(bundle_dir, &aot_lib));
        expect_should_be(1U, yscript_aot_registry_count());

        VFS_PAK* pak = 0;
        expect_to_be_true(vfs_pak_mount_game(pak_path, 0, &pak));
        GAME_RUN run;
        expect_to_be_true(game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = "res://scenes/main.y_scene", .leaves_audio_output_closed = true}));
        game_run_update(&run, 0.5f);
        b8 found_mover = false;
        YQUERY q = yquery_begin(run.game.tree->world, &(YQUERY_DESC){.with = {run.game.tree->script, run.game.tree->transform}});
        while (yquery_next(&q)) {
            const TRANSFORM_COMP* trs = yquery_column(&q, run.game.tree->transform);
            if (q.count > 0) {
                moved_x[m] = trs[0].position.x;
                found_mover = true;
            }
        }
        expect_to_be_true(found_mover);
        game_run_stop(&run);
        vfs_pak_unmount(pak);
        yscript_aot_library_unload(&aot_lib);
        expect_should_be(0U, yscript_aot_registry_count());
    }

    expect_float_to_be(2.0f, moved_x[0]);
    expect_float_to_be(moved_x[0], moved_x[1]);
    return true;
#endif
}

void project_export_register_tests(void) {
    test_manager_register_test(tier1_linux_android_export_and_pak_boot, "project_export: Tier 1 Linux bundle, signed APK, embedded project.yproj, and pak-only GAME_RUN arena");
    test_manager_register_test(tier2_zig_export_without_template, "project_export: Tier 2 builds missing export template with zig independently");
    test_manager_register_test(yscript_aot_export_fallback_and_zig_find, "project_export: YScript AOT fallback & toolchain detection");
    test_manager_register_test(yscript_aot_export_c99_and_zig_end_to_end, "project_export: YScript AOT C & Zig end-to-end export + stripped .ypak execution");
}
