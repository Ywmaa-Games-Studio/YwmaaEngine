// The scenes of this project itself: the examples, and those for tests and benchmarks.

#include "project_scenes_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <assets/asset_registry.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <mover.h>
#include <player.h>
#include <scene/scene_file.h>
#include <stdio.h>
#include <string.h>

#define MAX_DEPTH 16

static void unknown_print(const char* component, const char* field, void* user) {
    printf("Nobody knows %s%s%s.\n", component, field ? "." : "", field ? field : "");
    *(b8*)user = false;
}

// Whether the asset is there with everything it needs, such as the textures of its materials and the scene with its surroundings.
static b8 is_complete(ASSET_REGISTRY* registry, ASSET_ID id, const char* needed_by, u32 depth) {
    char text[UUID_TEXT_SIZE];
    ASSET_INFO info;
    asset_id_to_string(id, text);
    if (asset_id_equal(id, SCENE_BOX_MESH)) return true;
    if (!asset_registry_get(registry, id, &info)) {
        printf("'%s' needs %s, which isn't there.\n", needed_by, text);
        return false;
    }
    b8 ok = depth < MAX_DEPTH;
    for (u32 i = 0; ok && i < info.dependency_count; ++i) ok = is_complete(registry, info.dependencies[i], info.path, depth + 1);
    return ok;
}

// Loads it without errors, finds all assets, and would save it as it is.
static b8 is_fine(ASSET_REGISTRY* registry, const ASSET_INFO* scene) {
    SCENE_TREE* tree = scene_tree_create(0);
    b8 ok = mover_type_register(tree->world) && player_type_register(tree->world);
    const ENTITY_HANDLE root = scene_file_load(tree, scene->path, ENTITY_HANDLE_INVALID);
    ok = ok && entity_handle_is_valid(root);
    if (ok) {
        scene_file_unknown_visit(tree, ENTITY_HANDLE_INVALID, unknown_print, &ok);
        u64 length = 0, file_length = 0;
        char* written = scene_file_write(tree, root, &length);
        char* file = filesystem_read_file(scene->path, &file_length);
        if (!written || !file || length != file_length || memcmp(written, file, length) != 0) {
            printf("The engine would save it as:\n%s\n", written ? written : "nothing");
            ok = false;
        }
        if (written) yfree(written);
        if (file) yfree(file);
    }
    scene_tree_destroy(tree);
    ok = is_complete(registry, scene->id, scene->path, 0) && ok;
    if (!ok) printf("'%s' isn't fine.\n", scene->path);
    return ok;
}

static u8 every_scene(void) {
    expect_to_be_true(yname_system_init());  // Unless it runs already.
    expect_to_be_true(vfs_mount("res", "assets", false));
    ASSET_REGISTRY* registry = asset_registry_create();
    expect_to_be_true(asset_registry_scan(registry, false, 0));
    u32 example_count = 0, test_count = 0;
    b8 ok = true;
    for (u32 i = 0; i < asset_registry_count(registry); ++i) {
        ASSET_INFO info;
        if (!asset_registry_at(registry, i, &info) || info.type != ASSET_TYPE_SCENE || info.key[0]) continue;
        example_count += strncmp(info.path, "res://scenes/examples/", 22) == 0;
        test_count += strncmp(info.path, "res://scenes/tests/", 19) == 0;
        ok = is_fine(registry, &info) && ok;
    }
    asset_registry_destroy(registry);
    vfs_unmount("res");
    expect_to_be_true(ok);
    expect_to_be_true(example_count >= 15 && test_count >= 3);
    return true;
}

void project_scenes_register_tests(void) {
    test_manager_register_test(every_scene, "Project: every scene loads, has all its assets, and stays the same when saved");
}
