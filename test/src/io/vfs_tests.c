#include "vfs_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <core/ymemory.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <resources/resource_types.h>
#include <systems/resource_system.h>
#include <stdio.h>
#include <string.h>

#define TEST_FOLDER ".zig-cache/vfs_test"

static b8 normal_is(const char* path, const char* expected) {
    char normal[VFS_PATH_MAX];
    if (!vfs_path_normalize(path, normal, sizeof(normal))) return expected == 0;
    if (expected && strcmp(normal, expected) == 0) return true;
    PRINT_ERROR("'%s' became '%s'.", path, normal);
    return false;
}

static u8 vfs_paths_have_one_form(void) {
    expect_to_be_true(normal_is("res://textures/logo.png", "res://textures/logo.png"));
    expect_to_be_true(normal_is("res://", "res://"));
    expect_to_be_true(normal_is("res:///", "res://"));
    expect_to_be_true(normal_is("res:///a//b/./c/", "res://a/b/c"));
    expect_to_be_true(normal_is("res://a\\b\\c.png", "res://a/b/c.png"));
    expect_to_be_true(normal_is("res://models/../materials/x", "res://materials/x"));
    expect_to_be_true(normal_is("res://a/b/../../c", "res://c"));
    expect_to_be_true(normal_is("res://a/..", "res://"));
    expect_to_be_true(normal_is("res://a/..b/...", "res://a/..b/..."));

    // Out of the mount.
    expect_to_be_true(normal_is("res://..", 0));
    expect_to_be_true(normal_is("res://a/../../b", 0));
    expect_to_be_true(normal_is("res://..\\b", 0));

    expect_to_be_true(vfs_path_is("my-plugin_2://a"));
    const char* others[] = {0, "", "assets/logo.png", "/tmp/a", "C:/a", "C://a", "res:/a", "://a", "2d://a", "a/b://c"};
    for (u32 i = 0; i < sizeof(others) / sizeof(others[0]); ++i) expect_to_be_false(vfs_path_is(others[i]));

    // It fits exactly, or not at all.
    char small[10];
    expect_to_be_true(vfs_path_normalize("res://abc", small, sizeof(small)));
    expect_to_be_false(vfs_path_normalize("res://abcd", small, sizeof(small)));
    return true;
}

static u8 vfs_mounts_find_folders(void) {
    char path[VFS_PATH_MAX];
    expect_to_be_true(vfs_mount("test-a", "some/folder/", false));
    expect_to_be_true(vfs_mount("test-b", "/", true));
    expect_to_be_true(vfs_resolve("test-a://x/../y.png", false, path, sizeof(path)));
    expect_to_be_true(strcmp(path, "some/folder/y.png") == 0);
    expect_to_be_true(vfs_resolve("test-b://y.png", false, path, sizeof(path)));
    expect_to_be_true(strcmp(path, "/y.png") == 0);

    expect_to_be_false(vfs_resolve("test-b://y.png", true, path, sizeof(path)));
    expect_to_be_false(vfs_resolve("test-a://../y.png", false, path, sizeof(path)));
    expect_to_be_false(vfs_resolve("test-://y.png", false, path, sizeof(path)));
    expect_to_be_false(vfs_resolve("test-a://y.png", false, path, 10));

    // Mounting again changes the folder.
    expect_to_be_false(vfs_mounts_same("test-a", "test-b"));
    expect_to_be_true(vfs_mount("test-a", "/", false));
    expect_to_be_true(vfs_mounts_same("test-a", "test-b"));

    vfs_unmount("test-a");
    vfs_unmount("test-b");
    expect_to_be_false(vfs_resolve("test-a://y.png", false, path, sizeof(path)));

    expect_to_be_false(vfs_mount("a", "folder", false));
    expect_to_be_false(vfs_mount("test://", "folder", false));
    expect_to_be_false(vfs_mount("test-a", "", false));

    expect_to_be_true(vfs_mount_defaults("Game: \"1/2\"?"));
    expect_to_be_true(vfs_resolve("user://save", true, path, sizeof(path)));
    expect_to_be_true(strstr(path, "Game_ _1_2__/save") != 0);
    vfs_unmount("user");
    vfs_unmount("cache");
    return true;
}

static b8 text_write(const char* path, const char* text) {
    FILE_HANDLE file;
    if (!filesystem_open(path, FILE_MODE_WRITE, true, &file)) return false;
    u64 written = 0;
    const b8 result = filesystem_write(&file, strlen(text), text, &written);
    filesystem_close(&file);
    return result;
}

static b8 resource_is(const char* name, const char* expected_path, const char* expected_text) {
    RESOURCE resource = {0};
    if (!resource_system_load(name, RESOURCE_TYPE_TEXT, 0, &resource)) return false;
    const b8 result = strcmp(resource.full_path, expected_path) == 0 && strncmp(resource.data, expected_text, strlen(expected_text)) == 0;
    resource_system_unload(&resource);
    return result;
}

static b8 resources_check(void) {
    // The engine's assets in a folder of their own.
    b8 ok = vfs_mount("res", TEST_FOLDER "/game", false) && vfs_mount("engine", TEST_FOLDER "/engine", false);
    ok = ok && text_write("res://both.txt", "game") && text_write("engine://both.txt", "engine");
    // Writing creates folders.
    ok = ok && text_write("engine://some/folders/only.txt", "only");
    ok = ok && filesystem_exists(TEST_FOLDER "/engine/some/folders/only.txt") && !filesystem_exists("res://some/folders/only.txt");
    vfs_mount("engine", TEST_FOLDER "/engine", true);
    ok = ok && !text_write("engine://both.txt", "changed");

    ok = ok && filesystem_rename("res://both.txt", "res://moved.txt") && !filesystem_exists("res://both.txt");
    ok = ok && filesystem_rename("res://moved.txt", "res://both.txt") && !filesystem_remove("engine://both.txt");
    ok = ok && filesystem_create_parent_folders("res://new/file.txt") && filesystem_exists(TEST_FOLDER "/game/new");

    ok = ok && resource_is("both.txt", "res://both.txt", "game");
    ok = ok && resource_is("engine://both.txt", "engine://both.txt", "engine");
    ok = ok && resource_is("some//folders/only.txt", "engine://some/folders/only.txt", "only");
    ok = ok && !resource_is("res://some/folders/only.txt", "", "");
    ok = ok && !resource_is("../../build.zig", "", "");
    return ok;
}

static u8 resources_come_from_mounts(void) {
    RESOURCE_SYSTEM_CONFIG config = {.max_loader_count = 16, .asset_base_path = TEST_FOLDER "/game"};
    u64 size = 0;
    resource_system_init(&size, 0, &config);
    void* state = yallocate(size, MEMORY_TAG_ARRAY);
    expect_to_be_true(resource_system_init(&size, state, &config));
    const b8 ok = resources_check();
    resource_system_shutdown(state);
    yfree(state);
    remove(TEST_FOLDER "/game/both.txt");
    remove(TEST_FOLDER "/engine/both.txt");
    remove(TEST_FOLDER "/engine/some/folders/only.txt");
    expect_to_be_true(ok);
    return true;
}

void vfs_register_tests(void) {
    test_manager_register_test(vfs_paths_have_one_form, "Paths with a mount have one form and can't leave it");
    test_manager_register_test(vfs_mounts_find_folders, "Mounts lead to their folders");
    test_manager_register_test(resources_come_from_mounts, "Resources come from res:// first, then engine://");
}
