#include "asset_registry_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <assets/asset_import.h>
#include <assets/asset_model.h>
#include <assets/asset_registry.h>
#include <core/ymemory.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <stdio.h>
#include <string.h>

#define TEST_FOLDER ".zig-cache/asset_test"

static const char* const gltf = "{\"asset\":{\"version\":\"2.0\"},\"scenes\":[{\"name\":\"Yard\"},{}],"
                                "\"meshes\":[{\"name\":\"Fox\",\"primitives\":[]},{\"name\":\"Fox\",\"primitives\":[]},{\"primitives\":[]}],"
                                "\"materials\":[{\"name\":\"Fur 1\"}],\"skins\":[{\"name\":\"Bones\",\"joints\":[]}],"
                                "\"animations\":[{\"name\":\"Run\",\"channels\":[],\"samplers\":[]}],"
                                "\"images\":[{\"uri\":\"fur.png\"},{\"uri\":\"data:image/png;base64,AAAA\"},{\"name\":\"a/b\",\"uri\":\"data:image/png;base64,AAAA\"}]}";

static b8 write_file(const char* path, const char* text) {
    return filesystem_write_file(path, text, strlen(text));
}

static void remove_entry(const char* name, b8 is_folder, void* user) {
    char path[VFS_PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", (const char*)user, name);
    if (is_folder) {
        filesystem_list(path, remove_entry, path);
    } else {
        filesystem_remove(path);
    }
}

// An empty folder as res://. The folders in it stay, without their files.
static b8 test_begin(void) {
    filesystem_list(TEST_FOLDER, remove_entry, TEST_FOLDER);
    return vfs_mount("res", TEST_FOLDER, false) && write_file("res://textures/a.png", "image") && write_file("res://models/Fox.gltf", gltf) &&
           write_file("res://materials/m.y_material", "# By hand\n!version = 1\nshininess = 2.0  # kept\n") && write_file("res://notes.txt", "no asset");
}

static b8 same_file(const char* path, const char* expected) {
    u64 size = 0;
    char* bytes = filesystem_read_file(path, &size);
    const b8 result = bytes && strcmp(bytes, expected) == 0;
    if (bytes) yfree(bytes);
    return result;
}

static u8 assets_keep_their_ids(void) {
    expect_to_be_true(test_begin());
    ASSET_REGISTRY* registry = asset_registry_create();
    ASSET_SCAN_RESULT result;

    // Without permission to write, nothing is written.
    expect_to_be_true(asset_registry_scan(registry, false, &result));
    expect_should_be(0, result.file_count);
    expect_should_be(3, result.missing_count);
    expect_to_be_false(filesystem_exists("res://textures/a.png.import"));

    expect_to_be_true(asset_registry_scan(registry, true, &result));
    expect_should_be(3, result.file_count);
    expect_should_be(3, result.written_count);
    expect_should_be(0, result.missing_count);
    expect_should_be(0, result.error_count);
    const char* const keys[] = {"scene:Yard", "scene:#1", "mesh:Fox", "mesh:Fox#2", "mesh:#2", "mat:Fur 1", "skel:Bones", "anim:Run", "tex:#1", "tex:a/b"};
    expect_should_be(10, result.part_count);
    ASSET_INFO model, info;
    expect_to_be_true(asset_registry_find(registry, "res://models/Fox.gltf", "", &model) && model.type == ASSET_TYPE_MODEL);
    ASSET_ID ids[10];
    for (u32 i = 0; i < 10; ++i) {
        expect_to_be_true(asset_registry_find(registry, "res://models/Fox.gltf", keys[i], &info));
        expect_to_be_true(asset_id_equal(info.file_id, model.id) && info.type == asset_key_type(keys[i]) && !info.cooked_path[0]);
        ids[i] = info.id;
    }
    expect_to_be_true(asset_registry_find(registry, "res://textures/a.png", "", &info) && info.type == ASSET_TYPE_TEXTURE);
    const ASSET_ID texture = info.id;
    // The ID was put into the text without changing anything else in it.
    expect_to_be_true(asset_registry_find(registry, "res://materials/m.y_material", "", &info));
    char id[UUID_TEXT_SIZE], expected[256];
    asset_id_to_string(info.id, id);
    snprintf(expected, sizeof(expected), "# By hand\n!version = 1\nid = \"%s\"\nshininess = 2.0  # kept\n", id);
    expect_to_be_true(same_file("res://materials/m.y_material", expected));

    // Settings, overrides, unknown things and comments of a person stay. Then the model is exported with other parts.
    YTEXT* import = ytext_load("res://models/Fox.gltf.import", false);
    ytext_set_b8(import, &ytext_section_ensure(import, "sub_asset_overrides")->values, "anim:Run.loop", false);
    ytext_set_f32(import, &ytext_section_ensure(import, "settings")->values, "scale", 2.0f);
    ytext_set_string(import, ytext_root(import), "from_a_plugin", "x");
    expect_to_be_true(ytext_save(import, "res://models/Fox.gltf.import", 0));
    ytext_destroy(import);
    expect_to_be_true(asset_registry_scan(registry, true, &result));
    expect_should_be(0, result.written_count);
    expect_to_be_true(write_file("res://models/Fox.gltf", "{\"asset\":{\"version\":\"2.0\"},\"meshes\":[{\"name\":\"Tail\",\"primitives\":[]},{\"name\":\"Fox\",\"primitives\":[]}]}"));
    expect_to_be_true(asset_registry_scan(registry, true, &result));
    expect_should_be(1, result.written_count);
    expect_should_be(11, result.part_count);
    import = ytext_load("res://models/Fox.gltf.import", false);
    expect_to_be_false(ytext_get_b8(&ytext_section(import, "sub_asset_overrides")->values, "anim:Run.loop", true));
    expect_to_be_true(ytext_get_f64(&ytext_section(import, "settings")->values, "scale", 0.0) == 2.0);
    expect_to_be_true(strcmp(ytext_get_string(ytext_root(import), "from_a_plugin", ""), "x") == 0);
    ytext_destroy(import);

    // Moved together with their files.
    expect_to_be_true(filesystem_create_parent_folders("res://animals/Dog.gltf"));
    expect_to_be_true(filesystem_rename("res://models/Fox.gltf", "res://animals/Dog.gltf") && filesystem_rename("res://models/Fox.gltf.import", "res://animals/Dog.gltf.import"));
    expect_to_be_true(filesystem_rename("res://textures/a.png", "res://b.png") && filesystem_rename("res://textures/a.png.import", "res://b.png.import"));
    expect_to_be_true(asset_registry_scan(registry, true, &result));
    expect_should_be(0, result.written_count);
    for (u32 i = 0; i < 10; ++i) {
        expect_to_be_true(asset_registry_get(registry, ids[i], &info));
        expect_to_be_true(strcmp(info.path, "res://animals/Dog.gltf") == 0 && strcmp(info.key, keys[i]) == 0);
    }
    expect_to_be_false(asset_registry_find(registry, "res://textures/a.png", "", &info));

    // Found by ID wherever it is, and by the path if the ID is unknown.
    char path[VFS_PATH_MAX];
    expect_to_be_true(asset_registry_resolve(registry, (YTEXT_ASSET){texture, "res://textures/a.png"}, path) && strcmp(path, "res://b.png") == 0);
    expect_to_be_true(asset_registry_resolve(registry, (YTEXT_ASSET){{1, 2}, "res://c.png"}, path) && strcmp(path, "res://c.png") == 0);
    expect_to_be_false(asset_registry_resolve(registry, (YTEXT_ASSET){ids[2], "res://animals/Dog.gltf"}, path));
    expect_to_be_true(asset_registry_resolve(0, (YTEXT_ASSET){texture, "res://d.png"}, path) && strcmp(path, "res://d.png") == 0);
    asset_registry_destroy(registry);
    vfs_unmount("res");
    return true;
}

static u8 assets_find_mistakes(void) {
    expect_to_be_true(test_begin());
    ASSET_REGISTRY* registry = asset_registry_create();
    ASSET_SCAN_RESULT result;
    expect_to_be_true(asset_registry_scan(registry, true, &result));

    // A folder that is left out, also with everything below it.
    expect_to_be_true(write_file("res://raw/.yignore", "") && write_file("res://raw/x.png", "") && write_file("res://raw/deep/y.png", "") && write_file("res://.hidden.png", ""));
    expect_to_be_true(asset_registry_scan(registry, true, &result));
    expect_should_be(3, result.file_count);
    expect_to_be_false(filesystem_exists("res://raw/deep/y.png.import"));

    // A copy of a model with its .import file: one mistake, and all parts are those of the first one.
    ASSET_INFO model, part;
    expect_to_be_true(asset_registry_find(registry, "res://models/Fox.gltf", "", &model));
    const ASSET_ID model_id = model.id;
    u64 size = 0;
    char* bytes = filesystem_read_file("res://models/Fox.gltf.import", &size);
    expect_to_be_true(bytes && write_file("res://models/Wolf.gltf", gltf) && write_file("res://models/Wolf.gltf.import", bytes));
    yfree(bytes);
    expect_to_be_true(asset_registry_scan(registry, true, &result));
    expect_should_be(1, result.error_count);
    expect_should_be(10, result.part_count);
    expect_to_be_true(asset_registry_get(registry, model_id, &model) && strcmp(model.path, "res://models/Fox.gltf") == 0);
    expect_to_be_false(asset_registry_find(registry, "res://models/Wolf.gltf", "mesh:Fox", &part));
    expect_to_be_true(asset_id_renew("res://models/Wolf.gltf"));
    expect_to_be_true(asset_registry_scan(registry, true, &result));
    expect_should_be(0, result.error_count);
    expect_should_be(20, result.part_count);

    // The same for a text file, whose text stays.
    bytes = filesystem_read_file("res://materials/m.y_material", &size);
    expect_to_be_true(write_file("res://materials/n.y_material", bytes));
    yfree(bytes);
    expect_to_be_true(asset_registry_scan(registry, true, &result) && result.error_count == 1);
    expect_to_be_true(asset_id_renew("res://materials/n.y_material"));
    expect_to_be_true(asset_registry_scan(registry, true, &result) && result.error_count == 0);
    bytes = filesystem_read_file("res://materials/n.y_material", &size);
    expect_to_be_true(strstr(bytes, "# By hand\n!version = 1\nid = \"") == bytes && strstr(bytes, "\"\nshininess = 2.0  # kept\n"));
    yfree(bytes);

    // Broken files are told and left alone.
    const char* broken = "!version = 1\n<<<<<<< HEAD\nid = \"\"\n";
    expect_to_be_true(write_file("res://textures/a.png.import", broken));
    expect_to_be_true(asset_registry_scan(registry, true, &result) && result.error_count == 1);
    expect_to_be_true(same_file("res://textures/a.png.import", broken));
    expect_to_be_true(write_file("res://textures/a.png.import", "!version = 1\nid = \"6f1e\"\nimporter = \"image\"\ntype = \"texture\"\n"));
    expect_to_be_true(asset_registry_scan(registry, true, &result) && result.error_count == 1);

    // The old format of materials has no place for an ID.
    filesystem_remove("res://textures/a.png.import");
    expect_to_be_true(write_file("res://materials/old.y_material", "version=0.1\nname=old\n"));
    expect_to_be_true(asset_registry_scan(registry, true, &result) && result.error_count == 0 && result.missing_count == 1);
    asset_registry_destroy(registry);
    vfs_unmount("res");
    return true;
}

static b8 registry_same(ASSET_REGISTRY* a, ASSET_REGISTRY* b) {
    if (asset_registry_count(a) != asset_registry_count(b)) return false;
    for (u32 i = 0; i < asset_registry_count(a); ++i) {
        ASSET_INFO x, y;
        if (!asset_registry_at(a, i, &x) || !asset_registry_at(b, i, &y)) return false;
        if (!asset_id_equal(x.id, y.id) || !asset_id_equal(x.file_id, y.file_id) || x.type != y.type || strcmp(x.path, y.path) != 0 ||
            strcmp(x.key, y.key) != 0 || strcmp(x.cooked_path, y.cooked_path) != 0 || x.dependency_count != y.dependency_count) return false;
        for (u32 d = 0; d < x.dependency_count; ++d) {
            if (!asset_id_equal(x.dependencies[d], y.dependencies[d])) return false;
        }
    }
    return true;
}

static u8 assets_dependencies_and_index(void) {
    expect_to_be_true(test_begin());
    ASSET_REGISTRY* registry = asset_registry_create();
    ASSET_SCAN_RESULT result;
    // By ID, by path only, and one that is missing.
    expect_to_be_true(asset_id_ensure("res://textures/a.png", 0) && asset_registry_scan(registry, true, &result));
    ASSET_INFO texture, info, material;
    expect_to_be_true(asset_registry_find(registry, "res://textures/a.png", "", &texture));
    const ASSET_ID texture_id = texture.id;
    char id[UUID_TEXT_SIZE], text[512];
    asset_id_to_string(texture_id, id);
    snprintf(text, sizeof(text), "!version = 1\n[ext_resource]\n1 = { id = \"%s\", path = \"res://old/a.png\" }\n2 = { path = \"res://models/Fox.gltf\" }\n3 = { path = \"res://no.png\" }\n[entity]\nx = 1\n", id);
    expect_to_be_true(write_file("res://level.y_scene", text));
    expect_to_be_true(asset_registry_scan(registry, true, &result));
    expect_should_be(0, result.error_count);
    expect_should_be(4, result.file_count);
    expect_should_be(1, result.missing_dependency_count);

    // What the cooker made is found by the ID, with the target it was made for. Meshes can be in the file of their model.
    expect_to_be_true(vfs_mount("cooked", TEST_FOLDER "/../asset_test_cooked", false));
    char path[VFS_PATH_MAX], cooked[4][VFS_PATH_MAX];
    asset_registry_target_set(registry, ASSET_TARGET_WEB);
    const char* const cooked_keys[4] = {"", "mat:Fur 1", "tex:#1", "tex:a/b"};
    for (u32 i = 0; i < 4; ++i) {
        expect_to_be_true(asset_registry_find(registry, "res://models/Fox.gltf", cooked_keys[i], &info));
        asset_cooked_path(info.id, info.type, ASSET_TARGET_WEB, cooked[i]);
        snprintf(path, sizeof(path), "%s%s", cooked[i], i == 2 ? ".png" : i == 3 ? ".jpg" : "");
        snprintf(cooked[i], VFS_PATH_MAX, "%s", path);
        expect_to_be_true(write_file(cooked[i], ""));
    }
    expect_to_be_true(asset_registry_scan(registry, true, &result));
    expect_should_be(4, result.file_count);
    expect_to_be_true(asset_registry_find(registry, "res://models/Fox.gltf", "mesh:Fox", &info) && strcmp(info.cooked_path, cooked[0]) == 0);
    expect_to_be_true(asset_registry_find(registry, "res://models/Fox.gltf", "mat:Fur 1", &info) && strcmp(info.cooked_path, cooked[1]) == 0);
    expect_to_be_true(asset_registry_find(registry, "res://models/Fox.gltf", "tex:#1", &info) && strcmp(info.cooked_path, cooked[2]) == 0);
    expect_to_be_true(asset_registry_find(registry, "res://models/Fox.gltf", "tex:a/b", &info) && strcmp(info.cooked_path, cooked[3]) == 0);
    expect_to_be_true(asset_registry_resolve(registry, (YTEXT_ASSET){info.id, ""}, path) && strcmp(path, cooked[3]) == 0);

    expect_to_be_true(asset_registry_find(registry, "res://level.y_scene", "", &info) && info.dependency_count == 3 && info.type == ASSET_TYPE_SCENE);
    expect_to_be_true(asset_registry_get(registry, info.dependencies[1], &material) && material.type == ASSET_TYPE_MODEL);
    ASSET_ID users[2];
    expect_should_be(1, asset_registry_users(registry, texture_id, users, 2));
    expect_to_be_true(asset_id_equal(users[0], info.id));
    expect_should_be(0, asset_registry_users(registry, info.id, users, 2));

    ASSET_REGISTRY* loaded = asset_registry_create();
    expect_to_be_true(asset_registry_index_write(registry, "res://index.bin") && asset_registry_index_read(loaded, "res://index.bin"));
    expect_to_be_true(registry_same(registry, loaded));

    // A damaged index is refused, and what was known stays.
    u64 size = 0;
    u8* bytes = filesystem_read_file("res://index.bin", &size);
    for (u64 length = 0; length < size; length += 97) {
        expect_to_be_true(filesystem_write_file("res://damaged.bin", bytes, length));
        expect_to_be_false(asset_registry_index_read(loaded, "res://damaged.bin"));
    }
    memset(bytes + 24 + 36, 0xFF, 4);  // Where the path of the first asset is.
    expect_to_be_true(filesystem_write_file("res://damaged.bin", bytes, size));
    expect_to_be_false(asset_registry_index_read(loaded, "res://damaged.bin"));
    yfree(bytes);
    expect_to_be_true(registry_same(registry, loaded));

    // A program's own version of a file of the engine has the same ID, and wins.
    expect_to_be_true(vfs_mount("engine", TEST_FOLDER "/../asset_test_engine", true) && vfs_mount("etest", TEST_FOLDER "/../asset_test_engine", false));
    snprintf(text, sizeof(text), "!version = 1\nid = \"%s\"\n", id);
    expect_to_be_true(write_file("etest://textures/a.png", "") && write_file("etest://textures/a.png.import", text));
    expect_to_be_true(asset_registry_scan(registry, true, &result) && result.error_count == 0);
    expect_to_be_true(asset_registry_get(registry, texture_id, &info) && strcmp(info.path, "res://textures/a.png") == 0);
    filesystem_remove("res://textures/a.png");
    filesystem_remove("res://textures/a.png.import");
    expect_to_be_true(asset_registry_scan(registry, true, &result) && result.error_count == 0);
    expect_to_be_true(asset_registry_get(registry, texture_id, &info) && strcmp(info.path, "engine://textures/a.png") == 0);
    vfs_unmount("etest");
    vfs_unmount("engine");

    for (u32 i = 0; i < 4; ++i) filesystem_remove(cooked[i]);
    vfs_unmount("cooked");
    asset_registry_destroy(loaded);
    asset_registry_destroy(registry);
    vfs_unmount("res");
    expect_to_be_false(filesystem_list(TEST_FOLDER "/missing", remove_entry, 0));
    return true;
}

void asset_registry_register_tests(void) {
    test_manager_register_test(assets_keep_their_ids, "Assets keep their IDs when they are moved or exported again");
    test_manager_register_test(assets_find_mistakes, "Assets with the same ID, broken and ignored files are noticed");
    test_manager_register_test(assets_dependencies_and_index, "Dependencies of assets, and the list of them as a file");
}
