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
#include <tools/apk_sign.h>
#include <tools/project_export.h>

#include <stdio.h>
#include <string.h>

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

void project_export_register_tests(void) {
    test_manager_register_test(tier1_linux_android_export_and_pak_boot, "project_export: Tier 1 Linux bundle, signed APK, embedded project.yproj, and pak-only GAME_RUN arena");
}
