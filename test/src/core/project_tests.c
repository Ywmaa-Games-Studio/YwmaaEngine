#include "project_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/project.h>
#include <core/ymemory.h>
#include <core/ytext.h>
#include <io/filesystem.h>
#include <stdio.h>
#include <string.h>

#define FOLDER ".zig-cache/project_test"

static b8 file_write(const char* text) {
    return filesystem_create_parent_folders(FOLDER "/project.yproj") && filesystem_write_file(FOLDER "/project.yproj", text, strlen(text));
}

static b8 file_is(const char* path, const char* expected) {
    u64 size = 0;
    char* text = filesystem_read_file(path, &size);
    const b8 result = text && strcmp(text, expected) == 0;
    if (text) yfree(text);
    return result;
}

static const char full[] =
    "!version = 1\n"
    "id = \"4a7c9e20-1b3d-4f6a-8c9e-0d1e2f3a4b5c\"\n"
    "name = \"My Game\"\n"
    "\n"
    "[ext_resource]\n"
    "1 = { id = \"9b2a4c10-7e31-4f8a-9c12-3d4e5f607182\", path = \"res://scenes/main.y_scene\" }\n"
    "2 = { id = \"0b2a4c10-7e31-4f8a-9c12-3d4e5f607182\", path = \"res://textures/icon.png\" }\n"
    "\n"
    "[app]\n"
    "entry_scene = @ext(1)\n"
    "renderer = \"WEBGPU\"\n"
    "\n"
    "[memory]\n"
    "initial_size_mib = 64\n"
    "\n"
    "[physics]\n"
    "gravity = [0.0, -1.62, 0.0]\n"
    "max_bodies = 20000\n"
    "steps_per_second = 120\n"
    "\n"
    "[plugins]\n"
    "game_lib = \"my_game_lib\"\n"
    "\n"
    "[export.android]\n"
    "icon = @ext(2)\n"
    "keep_original_images = true\n";

static u8 project_keeps_its_file(void) {
    PROJECT project;
    expect_to_be_true(file_write(full));
    expect_to_be_true(project_load(FOLDER, &project));
    expect_to_be_true(strcmp(project.name, "My Game") == 0 && strcmp(project.renderer, "WEBGPU") == 0 && strcmp(project.game_lib, "my_game_lib") == 0);
    expect_to_be_true(project.initial_size_mib == 64 && strcmp(project.entry_scene_path, "res://scenes/main.y_scene") == 0);
    expect_to_be_true(strcmp(project.folder, FOLDER) == 0 && strcmp(project.path, FOLDER "/project.yproj") == 0);
    expect_to_be_true(project.has_gravity && project.gravity.y == -1.62f && project.physics_steps_per_second == 120 && project.physics_max_bodies == 20000);
    // Nothing changed, so not a byte does.
    expect_to_be_true(project_save(&project) && file_is(FOLDER "/project.yproj", full));

    // By the file, with slashes at the end, and from Windows.
    PROJECT same;
    expect_to_be_true(project_load(FOLDER "/project.yproj", &same) && strcmp(same.folder, FOLDER) == 0);
    expect_to_be_true(project_load(FOLDER "//", &same) && strcmp(same.folder, FOLDER) == 0);
    expect_to_be_true(project_load(".zig-cache\\project_test\\", &same) && strcmp(same.folder, FOLDER) == 0);

    // Defaults aren't written, a scene that isn't used anymore goes, and what this code doesn't know stays.
    project.entry_scene = ASSET_ID_NONE;
    project.entry_scene_path[0] = project.game_lib[0] = 0;
    project.initial_size_mib = project.physics_steps_per_second = project.physics_max_bodies = 0;
    project.has_gravity = false;
    expect_to_be_true(project_save(&project));
    expect_to_be_true(file_is(FOLDER "/project.yproj",
        "!version = 1\nid = \"4a7c9e20-1b3d-4f6a-8c9e-0d1e2f3a4b5c\"\nname = \"My Game\"\n\n"
        "[ext_resource]\n2 = { id = \"0b2a4c10-7e31-4f8a-9c12-3d4e5f607182\", path = \"res://textures/icon.png\" }\n\n"
        "[app]\nrenderer = \"WEBGPU\"\n\n[export.android]\nicon = @ext(2)\nkeep_original_images = true\n"));

    // Changed by someone else in between.
    project_export_preset_defaults(&project.exports[EXPORT_TARGET_ANDROID]);
    expect_to_be_true(file_write("!version = 1\nid = \"4a7c9e20-1b3d-4f6a-8c9e-0d1e2f3a4b5c\"\nname = \"My Game\"\nauthor = \"Me\"\n"));
    expect_to_be_true(project_save(&project));
    expect_to_be_true(file_is(FOLDER "/project.yproj", "!version = 1\nid = \"4a7c9e20-1b3d-4f6a-8c9e-0d1e2f3a4b5c\"\nauthor = \"Me\"\nname = \"My Game\"\n\n[app]\nrenderer = \"WEBGPU\"\n"));
    return true;
}

static u8 project_notices_mistakes(void) {
    PROJECT project = {.name = "Before"};
    expect_to_be_false(project_load(".zig-cache/no_such_project", &project));
    expect_to_be_false(project_load("", &project));
    expect_to_be_false(project_load(0, &project));
    expect_to_be_true(file_write("!version = 1\nname = \"No ID\"\n"));
    expect_to_be_false(project_load(FOLDER, &project));
    const char* broken = "!version = 1\nid = \n";
    expect_to_be_true(file_write(broken));
    expect_to_be_false(project_load(FOLDER, &project));
    expect_to_be_true(strcmp(project.name, "Before") == 0);

    // A broken file isn't replaced.
    PROJECT other = {.path = FOLDER "/project.yproj", .folder = FOLDER, .name = "Other", .renderer = "VULKAN"};
    expect_to_be_false(project_save(&other));
    expect_to_be_true(file_is(FOLDER "/project.yproj", broken));

    // Values that make no sense become the defaults.
    expect_to_be_true(file_write("!version = 1\nid = \"4a7c9e20-1b3d-4f6a-8c9e-0d1e2f3a4b5c\"\n\n[app]\nentry_scene = @ext(7)\nrenderer = \"GLIDE\"\n\n[memory]\ninitial_size_mib = -5\n\n[physics]\ngravity = 3\nsteps_per_second = 9999999\n"));
    expect_to_be_true(project_load(FOLDER, &project));
    expect_to_be_true(strcmp(project.renderer, "VULKAN") == 0 && project.initial_size_mib == 0 && !project.has_gravity && !project.physics_steps_per_second && !asset_id_is_valid(project.entry_scene));
    return true;
}

static u8 project_new_is_whole(void) {
    static const char* const files[] = {FOLDER "/new/project.yproj", FOLDER "/new/.gitignore", FOLDER "/new/assets/scenes/main.y_scene"};
    for (u32 i = 0; i < 3; ++i) if (filesystem_exists(files[i])) filesystem_remove(files[i]);
    expect_to_be_true(filesystem_create_parent_folders(files[0]));
    PROJECT project, loaded;
    expect_to_be_false(project_exists(FOLDER "/new"));
    expect_to_be_true(project_create(FOLDER "/new", 0, &project));
    expect_to_be_true(project_exists(FOLDER "/new") && project_load(FOLDER "/new", &loaded));
    expect_to_be_true(strcmp(loaded.name, "new") == 0 && asset_id_equal(loaded.id, project.id));
    for (u32 i = 0; i < 3; ++i) expect_to_be_true(filesystem_exists(files[i]));

    // Its scene has the ID that the project names, and the one form of the format.
    b8 changed = true;
    YTEXT* scene = ytext_load(files[2], false);
    expect_to_be_true(scene && asset_id_equal(ytext_get_id(ytext_root(scene), "id"), loaded.entry_scene));
    expect_to_be_true(ytext_save(scene, files[2], &changed) && !changed);
    ytext_destroy(scene);

    // Never over another one.
    expect_to_be_false(project_create(FOLDER "/new", "Again", &project));
    expect_to_be_true(project_load(FOLDER "/new", &loaded) && strcmp(loaded.name, "new") == 0);
    // In a folder that has a scene already, that one is taken.
    const ASSET_ID scene_id = loaded.entry_scene;
    filesystem_remove(files[0]);
    expect_to_be_true(project_create(FOLDER "/new", "Again", &project) && asset_id_equal(project.entry_scene, scene_id));
    return true;
}

static u8 project_export_presets_roundtrip(void) {
    PROJECT project, loaded;
    filesystem_remove(FOLDER "/project.yproj");
    expect_to_be_true(project_create(FOLDER, "Gem Run!", &project));

    char pkg[128];
    project_export_default_package_name(&project, pkg);
    expect_to_be_true(strcmp(pkg, "com.ywmaa.gemrun") == 0);

    E_EXPORT_TARGET parsed = EXPORT_TARGET_LINUX;
    expect_to_be_true(export_target_from_name("quest", &parsed) && parsed == EXPORT_TARGET_QUEST);
    expect_to_be_true(export_target_asset_target(EXPORT_TARGET_LINUX) == ASSET_TARGET_PC);
    expect_to_be_true(export_target_asset_target(EXPORT_TARGET_WINDOWS) == ASSET_TARGET_PC);
    expect_to_be_true(export_target_asset_target(EXPORT_TARGET_WEB) == ASSET_TARGET_WEB);
    expect_to_be_true(export_target_asset_target(EXPORT_TARGET_ANDROID) == ASSET_TARGET_ANDROID);
    expect_to_be_true(export_target_asset_target(EXPORT_TARGET_QUEST) == ASSET_TARGET_QUEST);

    project.exports[EXPORT_TARGET_LINUX].enabled = true;
    snprintf(project.exports[EXPORT_TARGET_LINUX].output_path, VFS_PATH_MAX, "dist/linux/gem_run");
    project.exports[EXPORT_TARGET_LINUX].cooked_only = false;
    project.exports[EXPORT_TARGET_LINUX].compress_pak = false;
    project.exports[EXPORT_TARGET_LINUX].aot_on_export = EXPORT_AOT_ON;
    project.exports[EXPORT_TARGET_LINUX].embed_editor = true;

    ASSET_ID icon_id;
    expect_to_be_true(asset_id_from_string("0b2a4c10-7e31-4f8a-9c12-3d4e5f607182", &icon_id));
    project.exports[EXPORT_TARGET_ANDROID].enabled = true;
    snprintf(project.exports[EXPORT_TARGET_ANDROID].package_name, 128, "com.example.gemrun");
    snprintf(project.exports[EXPORT_TARGET_ANDROID].app_label, 128, "Gem Run Mobile");
    project.exports[EXPORT_TARGET_ANDROID].version_code = 7;
    snprintf(project.exports[EXPORT_TARGET_ANDROID].version_name, 32, "1.2.0");
    project.exports[EXPORT_TARGET_ANDROID].icon = icon_id;
    snprintf(project.exports[EXPORT_TARGET_ANDROID].icon_path, VFS_PATH_MAX, "res://textures/icon.png");
    project.exports[EXPORT_TARGET_ANDROID].keep_original_images = true;
    snprintf(project.exports[EXPORT_TARGET_ANDROID].keystore_path, VFS_PATH_MAX, ".ywmaa/release.key");

    expect_to_be_true(project_save(&project));
    expect_to_be_true(project_load(FOLDER, &loaded));

    expect_to_be_true(loaded.exports[EXPORT_TARGET_LINUX].enabled);
    expect_to_be_true(strcmp(loaded.exports[EXPORT_TARGET_LINUX].output_path, "dist/linux/gem_run") == 0);
    expect_to_be_false(loaded.exports[EXPORT_TARGET_LINUX].cooked_only);
    expect_to_be_false(loaded.exports[EXPORT_TARGET_LINUX].compress_pak);
    expect_to_be_true(loaded.exports[EXPORT_TARGET_LINUX].embed_editor);
    expect_to_be_true(loaded.exports[EXPORT_TARGET_LINUX].aot_on_export == EXPORT_AOT_ON);

    // [scripting] round-trip (non-default zig + strip=false).
    loaded.scripting_aot_on_export = EXPORT_AOT_ZIG;
    loaded.scripting_strip_interpreter_when_aot = false;
    expect_to_be_true(project_save(&loaded));
    PROJECT s_loaded;
    expect_to_be_true(project_load(FOLDER, &s_loaded));
    expect_should_be((long long)EXPORT_AOT_ZIG, (long long)s_loaded.scripting_aot_on_export);
    expect_to_be_false(s_loaded.scripting_strip_interpreter_when_aot);
    expect_should_be((long long)EXPORT_AOT_ZIG, (long long)project_effective_aot_mode(&s_loaded, &s_loaded.exports[EXPORT_TARGET_WEB]));
    expect_should_be((long long)EXPORT_AOT_C, (long long)project_effective_aot_mode(&s_loaded, &s_loaded.exports[EXPORT_TARGET_LINUX]));
    // Reset [scripting] to defaults -> section omitted canonically.
    s_loaded.scripting_aot_on_export = EXPORT_AOT_AUTO;
    s_loaded.scripting_strip_interpreter_when_aot = true;
    loaded = s_loaded;

    expect_to_be_true(loaded.exports[EXPORT_TARGET_ANDROID].enabled);
    expect_to_be_true(strcmp(loaded.exports[EXPORT_TARGET_ANDROID].package_name, "com.example.gemrun") == 0);
    expect_to_be_true(strcmp(loaded.exports[EXPORT_TARGET_ANDROID].app_label, "Gem Run Mobile") == 0);
    expect_to_be_true(loaded.exports[EXPORT_TARGET_ANDROID].version_code == 7);
    expect_to_be_true(strcmp(loaded.exports[EXPORT_TARGET_ANDROID].version_name, "1.2.0") == 0);
    expect_to_be_true(asset_id_equal(loaded.exports[EXPORT_TARGET_ANDROID].icon, icon_id));
    expect_to_be_true(strcmp(loaded.exports[EXPORT_TARGET_ANDROID].icon_path, "res://textures/icon.png") == 0);
    expect_to_be_true(loaded.exports[EXPORT_TARGET_ANDROID].keep_original_images);
    expect_to_be_true(strcmp(loaded.exports[EXPORT_TARGET_ANDROID].keystore_path, ".ywmaa/release.key") == 0);

    // Also test in-memory parsing.
    u64 size = 0;
    char* bytes = filesystem_read_file(FOLDER "/project.yproj", &size);
    expect_to_be_true(bytes != 0);
    PROJECT from_mem;
    expect_to_be_true(project_load_memory(bytes, size, ".", &from_mem));
    expect_to_be_true(strcmp(from_mem.exports[EXPORT_TARGET_ANDROID].package_name, "com.example.gemrun") == 0);
    expect_to_be_true(from_mem.exports[EXPORT_TARGET_WEB].enabled == false && from_mem.exports[EXPORT_TARGET_WEB].cooked_only == true);
    yfree(bytes);

    // Canonical default omission: resetting Linux fields removes all keys from [export.linux].
    project_export_preset_defaults(&loaded.exports[EXPORT_TARGET_LINUX]);
    loaded.exports[EXPORT_TARGET_LINUX].enabled = true;
    expect_to_be_true(project_save(&loaded));
    char* after = filesystem_read_file(FOLDER "/project.yproj", &size);
    expect_to_be_true(after && strstr(after, "[export.linux]") == 0 && strstr(after, "[export.android]") != 0 && strstr(after, "[scripting]") == 0);
    yfree(after);
    return true;
}

static u8 project_engine_version_and_migration(void) {
    PROJECT project, loaded;
    filesystem_remove(FOLDER "/project.yproj");
    expect_to_be_true(project_create(FOLDER, "Versioned Game", &project));
    expect_to_be_true(strcmp(project.engine_version, yengine_version_string()) == 0);
    expect_should_be(YVERSION_COMPAT_EXACT, project_engine_version_check(&project));

    expect_to_be_true(project_load(FOLDER, &loaded));
    expect_to_be_true(strcmp(loaded.engine_version, yengine_version_string()) == 0);

    // Older breaking version with an unknown custom field preserved on migration.
    expect_to_be_true(file_write(
        "!version = 1\n"
        "id = \"4a7c9e20-1b3d-4f6a-8c9e-0d1e2f3a4b5c\"\n"
        "name = \"Old Game\"\n"
        "engine_version = \"0.0.1\"\n"
        "custom_note = \"keep me\"\n"));
    expect_to_be_true(project_load(FOLDER, &loaded));
    expect_to_be_true(strcmp(loaded.engine_version, "0.0.1") == 0);
    expect_should_be(YVERSION_COMPAT_OLDER_ENGINE, project_engine_version_check(&loaded));
    expect_to_be_true(project_migrate_to_current_engine(&loaded));
    expect_to_be_true(strcmp(loaded.engine_version, yengine_version_string()) == 0);
    expect_should_be(YVERSION_COMPAT_EXACT, project_engine_version_check(&loaded));

    u64 size = 0;
    char* text = filesystem_read_file(FOLDER "/project.yproj", &size);
    expect_to_be_true(text && strstr(text, "custom_note = \"keep me\"") != 0);
    char expected_line[96];
    snprintf(expected_line, sizeof(expected_line), "engine_version = \"%s\"", yengine_version_string());
    expect_to_be_true(strstr(text, expected_line) != 0);
    yfree(text);

    // Newer engine version is reported as newer.
    expect_to_be_true(file_write(
        "!version = 1\n"
        "id = \"4a7c9e20-1b3d-4f6a-8c9e-0d1e2f3a4b5c\"\n"
        "name = \"Future Game\"\n"
        "engine_version = \"99.0.0\"\n"));
    expect_to_be_true(project_load(FOLDER, &loaded));
    expect_should_be(YVERSION_COMPAT_NEWER_ENGINE, project_engine_version_check(&loaded));

    // Legacy project without engine_version reports unknown.
    expect_to_be_true(file_write(
        "!version = 1\n"
        "id = \"4a7c9e20-1b3d-4f6a-8c9e-0d1e2f3a4b5c\"\n"
        "name = \"Legacy Game\"\n"));
    expect_to_be_true(project_load(FOLDER, &loaded));
    expect_to_be_true(loaded.engine_version[0] == 0);
    expect_should_be(YVERSION_COMPAT_UNKNOWN, project_engine_version_check(&loaded));
    return true;
}

void project_register_tests(void) {
    test_manager_register_test(project_keeps_its_file, "A project is saved as it was, with what else is in its file");
    test_manager_register_test(project_notices_mistakes, "Projects with mistakes aren't opened or replaced");
    test_manager_register_test(project_new_is_whole, "A new project has a scene and can be opened");
    test_manager_register_test(project_export_presets_roundtrip, "Export presets serialize canonically in project.yproj");
    test_manager_register_test(project_engine_version_and_migration, "Project engine_version is recorded, checked, and migrated cleanly");
}
