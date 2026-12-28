#include "asset_files_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <assets/asset_cooker.h>
#include <assets/asset_files.h>
#include <assets/asset_import.h>
#include <core/ymemory.h>
#include <data_structures/darray.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <platform/platform_trash.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <systems/geometry_system.h>
#ifdef YPLATFORM_LINUX
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>
#endif

#define TEST_FOLDER ".zig-cache/asset_files_test"
#define FOX_ID "11111111-1111-4111-8111-111111111111"
#define FUR_ID "22222222-2222-4222-8222-222222222222"
#define COAT_ID "33333333-3333-4333-8333-333333333333"
#define YARD_ID "44444444-4444-4444-8444-444444444444"
#define MESH_ID "55555555-5555-4555-8555-555555555555"

static const char* const fox = "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"byteLength\":36,\"uri\":\"fox.bin\"}],"
                               "\"bufferViews\":[{\"buffer\":0,\"byteLength\":36}],\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"}],"
                               "\"images\":[{\"uri\":\"../textures/fur.tga\"}],\"textures\":[{\"source\":0}],"
                               "\"meshes\":[{\"name\":\"Fox\",\"primitives\":[{\"attributes\":{\"POSITION\":0},\"material\":0}]}],"
                               "\"materials\":[{\"name\":\"Fur\",\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":0}}}],\"nodes\":[{\"mesh\":0}]}";
static const char* const fox_import = "!version = 1  # by hand\nid = \"" FOX_ID "\"\nimporter = \"gltf\"\ntype = \"model\"\n\n"
                                      "[sub_assets]\nmat:Fur = \"66666666-6666-4666-8666-666666666666\"\nmesh:Fox = \"" MESH_ID "\"\n\n[sub_asset_overrides]\nmat:Fur.material = \"%s\"  # the winter one\n";
static const char* const fur_import = "!version = 1\nid = \"" FUR_ID "\"\nimporter = \"image\"\ntype = \"texture\"\n";
static const char* const coat = "# A coat. \"res://textures/fur.tga\" is its picture\n!version = 1\nid = \"" COAT_ID "\"\nalbedo_map   =   @ext(1)\n\n"
                                "[ext_resource]\n1 = {path = \"%s\",id = \"" FUR_ID "\"}  # not in its usual form\n";
static const char* const yard = "!version = 1\nid = \"" YARD_ID "\"\nnote = \"res://textures/fur.tga is nice\"\n\n[ext_resource]\n"
                                "1 = { id = \"" MESH_ID "\", path = \"%s\" }\n2 = { path = \"%s\" }\n";

static b8 write_file(const char* path, const char* text) {
    return filesystem_write_file(path, text, strlen(text));
}

static b8 file_is(const char* path, const char* format, const char* a, const char* b) {
    char expected[2048];
    snprintf(expected, sizeof(expected), format, a, b);
    u64 size = 0;
    char* bytes = filesystem_exists(path) ? filesystem_read_file(path, &size) : 0;
    const b8 result = bytes && strcmp(bytes, expected) == 0;
    if (bytes) yfree(bytes);
    return result;
}

static void remove_entry(const char* name, b8 is_folder, void* user) {
    char path[VFS_PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", (const char*)user, name);
    if (is_folder) filesystem_list(path, remove_entry, path);
    filesystem_remove(path);
}

// The time of the last change of a file, in seconds from now. Files that were changed just now are always read again.
static void age_entry(const char* name, b8 is_folder, void* user) {
    char path[VFS_PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", (const char*)user, name);
    if (is_folder) {
        filesystem_list(path, age_entry, path);
        return;
    }
#ifdef YPLATFORM_LINUX
    struct utimbuf times = {.actime = time(0) - 100, .modtime = time(0) - 100};
    utime(path, &times);
#endif
}

static b8 picture_write(const char* path) {
    u8 bytes[18 + 64 * 32 * 4] = {0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 64, 0, 32, 0, 32, 8};
    for (u32 i = 18; i < sizeof(bytes); ++i) bytes[i] = (u8)(i * 7);
    return filesystem_write_file(path, bytes, sizeof(bytes));
}

typedef struct TEST {
    ASSET_REGISTRY* registry;
    ASSET_COOKER* cooker;
    char reason[ASSET_FILES_REASON_MAX];
    char log[2048];
} TEST;

static b8 test_begin(TEST* test) {
    *test = (TEST){0};
    filesystem_list(TEST_FOLDER, remove_entry, TEST_FOLDER);
    char text[2048];
    f32 corners[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    if (!vfs_mount("res", TEST_FOLDER "/assets", false) || !vfs_mount("cooked", TEST_FOLDER "/cooked", false)) return false;
    snprintf(text, sizeof(text), fox_import, "res://materials/coat.y_material");
    b8 result = write_file("res://models/fox.gltf", fox) && write_file("res://models/fox.gltf.import", text) && filesystem_write_file("res://models/fox.bin", corners, sizeof(corners));
    snprintf(text, sizeof(text), coat, "res://textures/fur.tga");
    result = result && write_file("res://materials/coat.y_material", text) && picture_write("res://textures/fur.tga") && write_file("res://textures/fur.tga.import", fur_import);
    snprintf(text, sizeof(text), yard, "res://models/fox.gltf", "res://textures/fur.tga");
    result = result && write_file("res://scenes/yard.y_scene", text) && filesystem_folder_create("res://empty");
    test->registry = asset_registry_create();
    asset_registry_target_set(test->registry, ASSET_TARGET_PC);
    test->cooker = asset_cooker_create(&(ASSET_COOKER_CONFIG){.registry = test->registry, .target = ASSET_TARGET_PC});
    return result && asset_registry_scan(test->registry, false, 0);
}

static void test_end(TEST* test) {
    asset_cooker_destroy(test->cooker);
    asset_registry_destroy(test->registry);
    vfs_unmount("cooked");
    vfs_unmount("res");
}

static b8 is_at(TEST* test, const char* id_text, const char* path) {
    ASSET_ID id;
    ASSET_INFO info;
    return asset_id_from_string(id_text, &id) && asset_registry_get(test->registry, id, &info) && strcmp(info.path, path) == 0;
}

static void log_add(TEST* test, const char* a, const char* b) {
    const u64 length = strlen(test->log);
    snprintf(test->log + length, sizeof(test->log) - length, "%s>%s;", a + 6, b[0] ? b + 6 : "");
}

static void on_moved(const char* from, const char* to, void* user) {
    log_add(user, from, to);
}

static void on_corrected(const char* path, void* user) {
    log_add(user, path, "");
}

static void on_use(const char* user_path, const char* path, void* user) {
    log_add(user, user_path, path);
}

static b8 move(TEST* test, const char* from, const char* to) {
    test->log[0] = test->reason[0] = 0;
    const ASSET_MOVE_EVENTS events = {on_moved, on_corrected, test};
    return asset_files_move(test->registry, &(ASSET_MOVE){from, to}, 1, &events, test->reason);
}

static b8 refused(TEST* test, const char* from, const char* to) {
    return !move(test, from, to) && test->reason[0] && !test->log[0] && !asset_files_move_check(&(ASSET_MOVE){from, to}, 1, test->reason);
}

static u8 files_take_everything_along(void) {
    TEST test;
    expect_to_be_true(test_begin(&test));
    expect_to_be_true(asset_cook_path(test.cooker, "res://models/fox.gltf", 0));

    // A new name: the paths beside the ID are right everywhere, and nothing else in the files is touched.
    expect_to_be_true(move(&test, "res://textures/fur.tga", "res://textures/red fur.tga"));
    expect_to_be_true(is_at(&test, FUR_ID, "res://textures/red fur.tga"));
    expect_to_be_true(!filesystem_exists("res://textures/fur.tga") && !filesystem_exists("res://textures/fur.tga.import"));
    expect_to_be_true(file_is("res://textures/red fur.tga.import", fur_import, "", ""));
    expect_to_be_true(file_is("res://materials/coat.y_material", coat, "res://textures/red fur.tga", ""));
    expect_to_be_true(file_is("res://scenes/yard.y_scene", yard, "res://models/fox.gltf", "res://textures/red fur.tga"));
    expect_to_be_true(strcmp(test.log, "textures/fur.tga>textures/red fur.tga;materials/coat.y_material>;scenes/yard.y_scene>;") == 0);

    // A model takes its .bin along into another folder, but that keeps its name, by which the model finds it.
    expect_to_be_true(filesystem_folder_create("res://animals"));
    expect_to_be_true(move(&test, "res://models/fox.gltf", "res://animals/red fox.gltf"));
    expect_to_be_true(is_at(&test, FOX_ID, "res://animals/red fox.gltf") && is_at(&test, MESH_ID, "res://animals/red fox.gltf"));
    expect_to_be_true(filesystem_exists("res://animals/fox.bin") && !filesystem_exists("res://models/fox.bin"));
    expect_to_be_true(file_is("res://scenes/yard.y_scene", yard, "res://animals/red fox.gltf", "res://textures/red fur.tga"));

    // A folder with everything in it, into another one. The path in the .import file is corrected as well, and its comments stay.
    expect_to_be_true(move(&test, "res://materials", "res://animals/coats"));
    expect_to_be_true(is_at(&test, COAT_ID, "res://animals/coats/coat.y_material"));
    expect_to_be_true(file_is("res://animals/red fox.gltf.import", fox_import, "res://animals/coats/coat.y_material", ""));
    expect_to_be_true(strcmp(test.log, "materials>animals/coats;animals/red fox.gltf.import>;") == 0);

    // A file that moves itself is corrected at its new place.
    const ASSET_MOVE both[] = {{"res://animals", "res://zoo"}, {"res://textures", "res://zoo pictures"}, {"res://animals/coats", "res://ignored"}};
    test.log[0] = 0;
    const ASSET_MOVE_EVENTS events = {on_moved, on_corrected, &test};
    expect_to_be_true(asset_files_move(test.registry, both, 3, &events, test.reason));
    expect_to_be_true(file_is("res://zoo/coats/coat.y_material", coat, "res://zoo pictures/red fur.tga", "") && !filesystem_exists("res://ignored"));
    expect_to_be_true(file_is("res://zoo/red fox.gltf.import", fox_import, "res://zoo/coats/coat.y_material", ""));
    ASSET_SCAN_RESULT result;
    expect_to_be_true(asset_registry_scan(test.registry, false, &result));
    expect_should_be(4, result.file_count);
    expect_should_be(0, result.missing_dependency_count + result.error_count + result.missing_count);
    test_end(&test);
    return true;
}

static u8 files_that_cant_move(void) {
    TEST test;
    expect_to_be_true(test_begin(&test));
    const u64 revision = asset_registry_revision_get(test.registry);
    expect_to_be_true(refused(&test, "res://textures/fur.tga", "res://textures/fur.png"));       // another kind
    expect_to_be_true(refused(&test, "res://textures/fur.tga", "res://textures/fur.tga"));       // the same
    expect_to_be_true(refused(&test, "res://textures/fur.tga", "res://missing/fur.tga"));
    expect_to_be_true(refused(&test, "res://textures/none.tga", "res://textures/new.tga"));
    expect_to_be_true(refused(&test, "res://textures/fur.tga", "res://textures/a:b.tga"));
    expect_to_be_true(refused(&test, "res://textures/fur.tga", "res://textures/../fur.tga"));
    expect_to_be_true(refused(&test, "res://textures/fur.tga", "engine://textures/fur.tga"));
    expect_to_be_true(refused(&test, "res://textures", "res://textures/inside") && refused(&test, "res://textures", "res://models"));
    expect_to_be_true(refused(&test, "res://", "res://all"));
    // The .import file of something that is gone must not become the one of another file.
    expect_to_be_true(write_file("res://textures/old.tga.import", fur_import) && refused(&test, "res://textures/fur.tga", "res://textures/old.tga"));
    static const char* const wrong[] = {"", ".hidden", "a/b", "a?", "end.", " a", "a ", "con", "LPT1.png", "nul.tga"};
    for (u32 i = 0; i < 10; ++i) expect_to_be_false(asset_files_name_check(wrong[i], test.reason));
    static const char* const right[] = {"fox.glb", "Füchse 2", "console.png", "com.tga", "com10", "a.b.c"};
    for (u32 i = 0; i < 6; ++i) expect_to_be_true(asset_files_name_check(right[i], test.reason));
    const ASSET_MOVE same[] = {{"res://textures/fur.tga", "res://a.tga"}, {"res://models/fox.gltf", "res://a.tga"}};
    expect_to_be_false(asset_files_move_check(same, 2, test.reason));
    expect_to_be_true(asset_registry_revision_get(test.registry) == revision && is_at(&test, FUR_ID, "res://textures/fur.tga"));

#ifdef YPLATFORM_LINUX
    // One that fails takes all others back.
    if (geteuid() != 0) {
        expect_to_be_true(chmod(TEST_FOLDER "/assets/empty", 0500) == 0);
        const ASSET_MOVE moves[] = {{"res://textures/fur.tga", "res://models/fur.tga"}, {"res://models/fox.gltf", "res://empty/fox.gltf"}};
        expect_to_be_false(asset_files_move(test.registry, moves, 2, 0, test.reason));
        chmod(TEST_FOLDER "/assets/empty", 0700);
        expect_to_be_true(filesystem_exists("res://textures/fur.tga") && filesystem_exists("res://textures/fur.tga.import") && filesystem_exists("res://models/fox.gltf.import"));
        expect_to_be_true(!filesystem_exists("res://models/fur.tga") && file_is("res://materials/coat.y_material", coat, "res://textures/fur.tga", ""));
    }
#endif
    test_end(&test);
    return true;
}

static u8 files_found_by_their_place(void) {
    TEST test;
    expect_to_be_true(test_begin(&test));
    const ASSET_MOVE deeper = {"res://models/fox.gltf", "res://models/wild/fox.gltf"}, beside = {"res://models/fox.gltf", "res://zoo/fox.gltf"};
    const ASSET_MOVE picture = {"res://textures/fur.tga", "res://textures/hair.tga"}, away = {"res://textures/fur.tga", "res://fur.tga"};
    // Not known before it was cooked.
    expect_should_be(0, asset_files_move_breaks(test.registry, &picture, 1, 0, 0));
    expect_to_be_true(asset_cook_path(test.cooker, "res://models/fox.gltf", 0));
    expect_should_be(1, asset_files_move_breaks(test.registry, &picture, 1, on_use, &test));
    expect_to_be_true(strcmp(test.log, "models/fox.gltf>textures/fur.tga;") == 0);
    expect_should_be(1, asset_files_move_breaks(test.registry, &away, 1, 0, 0));
    expect_should_be(0, asset_files_move_breaks(test.registry, &beside, 1, 0, 0));
    // From there the way is wrong, but pictures are also found in res://textures.
    expect_should_be(0, asset_files_move_breaks(test.registry, &deeper, 1, 0, 0));
    const ASSET_MOVE all[] = {{"res://models", "res://zoo/models"}, {"res://textures", "res://zoo/textures"}};
    expect_should_be(0, asset_files_move_breaks(test.registry, all, 2, 0, 0));
    expect_should_be(1, asset_files_move_breaks(test.registry, all + 1, 1, 0, 0));

    // Shaders and fonts are named by files that have no ID.
    static const char* const config = "# file=fonts/mono.ttf\nname=x\nwebgpu_stagefiles=shaders/a.wgsl,shaders/b.wgsl\r\nvulkan_stagefiles=shaders/a.wgsl\n%s";
    char text[512];
    snprintf(text, sizeof(text), config, "");
    expect_to_be_true(write_file("res://shaders/a.wgsl", "a") && write_file("res://shaders/b.wgsl", "b") && write_file("res://shaders/x.shadercfg", text));
    expect_to_be_true(write_file("res://fonts/mono.ttf", "") && write_file("res://fonts/a.fontcfg", "file=mono.ttf\n") && write_file("res://fonts/b.fontcfg", "file=fonts/mono.ttf\nface=mono.ttf.x"));
    expect_to_be_true(asset_registry_scan(test.registry, true, 0));
    expect_to_be_true(move(&test, "res://shaders/a.wgsl", "res://shaders/new.wgsl"));
    expect_to_be_true(file_is("res://shaders/x.shadercfg", "# file=fonts/mono.ttf\nname=x\nwebgpu_stagefiles=shaders/new.wgsl,shaders/b.wgsl\r\nvulkan_stagefiles=shaders/new.wgsl\n%s", "", ""));
    expect_to_be_true(move(&test, "res://fonts/mono.ttf", "res://fonts/sans.ttf"));
    expect_to_be_true(file_is("res://fonts/a.fontcfg", "file=fonts/sans.ttf\n%s", "", "") && file_is("res://fonts/b.fontcfg", "file=fonts/sans.ttf\nface=mono.ttf.x%s", "", ""));
    expect_to_be_true(write_file("res://fonts/a.fontcfg", "file=sans.ttf\n") && move(&test, "res://fonts", "res://letters"));
    expect_to_be_true(file_is("res://letters/a.fontcfg", "file=sans.ttf\n%s", "", "") && file_is("res://letters/b.fontcfg", "file=letters/sans.ttf\nface=mono.ttf.x%s", "", ""));
    test_end(&test);
    return true;
}

static b8 copy(TEST* test, const char* from, const char* to) {
    test->reason[0] = 0;
    return asset_files_copy(test->registry, &(ASSET_MOVE){from, to}, 1, test->reason);
}

// The copy is another asset with new IDs, and the first one is as it was.
static b8 is_copied(TEST* test, const char* from, const char* to) {
    ASSET_INFO first, second;
    ASSET_CONFLICT conflict;
    return asset_registry_find(test->registry, from, "", &first) && asset_registry_find(test->registry, to, "", &second) && !asset_id_equal(first.id, second.id) &&
           first.type == second.type && !asset_registry_conflict_at(test->registry, 0, &conflict);
}

static u8 files_are_copied(void) {
    TEST test;
    expect_to_be_true(test_begin(&test));
    // Beside it, with what its author wrote.
    expect_to_be_true(copy(&test, "res://materials/coat.y_material", "res://materials/coat 2.y_material"));
    expect_to_be_true(is_copied(&test, "res://materials/coat.y_material", "res://materials/coat 2.y_material") && is_at(&test, COAT_ID, "res://materials/coat.y_material"));
    expect_to_be_true(file_is("res://materials/coat.y_material", coat, "res://textures/fur.tga", ""));
    ASSET_INFO info;
    expect_to_be_true(asset_registry_find(test.registry, "res://materials/coat 2.y_material", "", &info) && info.dependency_count == 1);
    // A model has its parts and settings, and what is only there for it.
    expect_to_be_true(copy(&test, "res://models/fox.gltf", "res://models/fox 2.gltf") && is_copied(&test, "res://models/fox.gltf", "res://models/fox 2.gltf"));
    expect_to_be_false(filesystem_exists("res://models/fox 2.bin"));
    expect_to_be_true(copy(&test, "res://models/fox.gltf", "res://empty/fox.gltf") && is_copied(&test, "res://models/fox.gltf", "res://empty/fox.gltf"));
    expect_to_be_true(filesystem_exists("res://empty/fox.bin") && filesystem_exists("res://models/fox.bin"));
    ASSET_INFO part, copied_part;
    expect_to_be_true(asset_registry_find(test.registry, "res://models/fox.gltf", "mat:Fur", &part) && asset_registry_find(test.registry, "res://empty/fox.gltf", "mat:Fur", &copied_part));
    expect_to_be_false(asset_id_equal(part.id, copied_part.id));
    // A folder with everything in it.
    expect_to_be_true(copy(&test, "res://models", "res://empty/models") && is_copied(&test, "res://models/fox.gltf", "res://empty/models/fox.gltf"));
    expect_to_be_true(filesystem_exists("res://empty/models/fox.bin"));
    // Cooked, the pictures that a model finds by their place are known. Those in res://textures are found from everywhere.
    expect_to_be_true(asset_cook_path(test.cooker, "res://models/fox.gltf", 0));
    const ASSET_MOVE beside = {"res://models/fox.gltf", "res://models/fox 3.gltf"}, deeper = {"res://models/fox.gltf", "res://empty/a/fox.gltf"}, picture = {"res://textures/fur.tga", "res://hair.tga"};
    expect_should_be(0, asset_files_copy_breaks(test.registry, &beside, 1, 0, 0) + asset_files_copy_breaks(test.registry, &deeper, 1, 0, 0) + asset_files_copy_breaks(test.registry, &picture, 1, 0, 0));
    // What isn't possible.
    expect_to_be_true(!copy(&test, "res://models", "res://models/inside") && test.reason[0] && !filesystem_exists("res://models/inside"));
    expect_to_be_true(!copy(&test, "res://models/fox.gltf", "res://models/fox.gltf") && !copy(&test, "res://models/fox.gltf", "res://empty/fox.gltf"));
    expect_to_be_true(!copy(&test, "res://gone.glb", "res://there.glb") && !copy(&test, "res://", "res://all"));
    // One that can't get an ID: neither it nor what came before it.
    expect_to_be_true(write_file("res://broken.y_material", "!version = 1\nid = \"none\"\n"));
    const ASSET_MOVE both[] = {{"res://materials/coat.y_material", "res://coat.y_material"}, {"res://broken.y_material", "res://broken 2.y_material"}};
    expect_to_be_true(!asset_files_copy(test.registry, both, 2, test.reason) && test.reason[0]);
    expect_to_be_false(filesystem_exists("res://coat.y_material") || filesystem_exists("res://broken 2.y_material"));
    test_end(&test);
    return true;
}

static void on_need(const ASSET_COPY_NEED* need, void* user) {
    TEST* test = user;
    const u64 length = strlen(test->log);
    snprintf(test->log + length, sizeof(test->log) - length, "%s>%s%s;", need->path, need->to, need->is_there ? "!" : "");
}

static u8 files_come_with_what_they_need(void) {
    TEST test;
    expect_to_be_true(test_begin(&test));
    test_end(&test);
    // The same files, but in another place, as the engine's are for a project.
    expect_to_be_true(vfs_mount("engine", TEST_FOLDER "/assets", false) && vfs_mount("res", TEST_FOLDER "/mine", false) && vfs_mount("cooked", TEST_FOLDER "/cooked", false));
    static const char* const import = "!version = 1\nid = \"" FOX_ID "\"\nimporter = \"gltf\"\ntype = \"model\"\n\n[ext_resource]\n1 = { id = \"" COAT_ID "\", path = \"res://materials/coat.y_material\" }\n\n"
                                      "[sub_asset_overrides]\nmat:Fur.material = @ext(1)  # the winter one\n\n[sub_assets]\nmat:Fur = \"66666666-6666-4666-8666-666666666666\"\nmesh:Fox = \"" MESH_ID "\"\n";
    expect_to_be_true(write_file("engine://models/fox.gltf.import", import) && write_file("engine://models/fox_license.txt", "CC0") && write_file("engine://models/fo_license.txt", "no") && filesystem_create_parent_folders("res://zoo/x"));
    test.registry = asset_registry_create();
    asset_registry_target_set(test.registry, ASSET_TARGET_PC);
    test.cooker = asset_cooker_create(&(ASSET_COOKER_CONFIG){.registry = test.registry, .target = ASSET_TARGET_PC});
    expect_to_be_true(asset_registry_scan(test.registry, true, 0) && asset_cook_path(test.cooker, "engine://models/fox.gltf", 0));

    // The model needs a material by its ID, and a picture by its place, which the material needs too: only once.
    const ASSET_MOVE model = {"engine://models/fox.gltf", "res://zoo/fox.gltf"};
    test.log[0] = 0;
    expect_should_be(2, asset_files_copy_needs(test.registry, &model, 1, on_need, &test));
    expect_to_be_true(strcmp(test.log, "engine://materials/coat.y_material>res://materials/coat.y_material;engine://textures/fur.tga>res://textures/fur.tga;") == 0);
    // Only the picture and what the project has aren't asked for again.
    const ASSET_MOVE picture = {"engine://textures/fur.tga", "res://textures/fur.tga"}, all[] = {model, {"engine://materials/coat.y_material", "res://materials/coat.y_material"}};
    expect_to_be_true(asset_files_copy_linked(test.registry, &picture, 1, 0, 0, test.reason));
    test.log[0] = 0;
    expect_should_be(2, asset_files_copy_needs(test.registry, &model, 1, on_need, &test));
    expect_to_be_true(strstr(test.log, "res://textures/fur.tga!;") && !strstr(test.log, "coat.y_material!"));

    expect_to_be_true(asset_files_copy_linked(test.registry, all, 2, &picture, 1, test.reason));
    ASSET_INFO fox_copy, coat_copy, fur_copy;
    expect_to_be_true(asset_registry_find(test.registry, "res://zoo/fox.gltf", "", &fox_copy) && asset_registry_find(test.registry, "res://materials/coat.y_material", "", &coat_copy) && asset_registry_find(test.registry, "res://textures/fur.tga", "", &fur_copy));
    expect_to_be_true(fox_copy.dependency_count == 1 && asset_id_equal(fox_copy.dependencies[0], coat_copy.id));
    expect_to_be_true(coat_copy.dependency_count == 1 && asset_id_equal(coat_copy.dependencies[0], fur_copy.id));
    // What its author wrote stays, and the engine's files too.
    u64 size = 0;
    char* text = filesystem_read_file("res://materials/coat.y_material", &size);
    expect_to_be_true(text && strstr(text, "# A coat. \"res://textures/fur.tga\" is its picture") && strstr(text, "{path = \"res://textures/fur.tga\",id = \"") && strstr(text, "# not in its usual form") && !strstr(text, FUR_ID));
    yfree(text);
    expect_to_be_true(file_is("engine://materials/coat.y_material", coat, "res://textures/fur.tga", ""));
    // Its license, but not that of another one.
    expect_to_be_true(file_is("res://zoo/fox_license.txt", "CC0%s", "", "") && !filesystem_exists("res://zoo/fo_license.txt"));
    // A second copy has the license of the first one. Under another name it has its own.
    expect_to_be_true(copy(&test, "engine://models/fox.gltf", "res://zoo/fox 2.gltf") && !filesystem_exists("res://zoo/fox 2_license.txt"));
    expect_to_be_true(copy(&test, "engine://models/fox.gltf", "res://zoo/wolf.gltf") && file_is("res://zoo/wolf_license.txt", "CC0%s", "", ""));
    // Another file with its name is in the way: the copy gets a free one.
    expect_to_be_true(write_file("res://materials/coat.y_material", "!version = 1\nid = \"" COAT_ID "\"\n"));
    test.log[0] = 0;
    asset_files_copy_needs(test.registry, &model, 1, on_need, &test);
    expect_to_be_true(strstr(test.log, "engine://materials/coat.y_material>res://materials/coat 2.y_material;") != 0);
    vfs_unmount("engine");
    test_end(&test);
    return true;
}

static u8 files_are_deleted(void) {
    TEST test;
    expect_to_be_true(test_begin(&test) && asset_cook_path(test.cooker, "res://models/fox.gltf", 0));
    const char* const texture = "res://textures/fur.tga";
    expect_should_be(3, asset_files_users(test.registry, &texture, 1, on_use, &test));
    expect_to_be_true(strcmp(test.log, "materials/coat.y_material>textures/fur.tga;models/fox.gltf>textures/fur.tga;scenes/yard.y_scene>textures/fur.tga;") == 0);
    const char* const all[] = {"res://textures", "res://models", "res://models/fox.gltf", "res://materials/coat.y_material"};
    test.log[0] = 0;
    expect_should_be(1, asset_files_users(test.registry, all, 4, on_use, &test));

    // For good: the .import file and the .bin go with a model.
    const char* const model = "res://models/fox.gltf";
    expect_to_be_true(asset_files_remove(test.registry, &model, 1, false, test.reason));
    expect_to_be_true(!filesystem_exists(model) && !filesystem_exists("res://models/fox.gltf.import") && !filesystem_exists("res://models/fox.bin") && filesystem_exists("res://models"));
    expect_to_be_true(!is_at(&test, FOX_ID, model));
    const char* const root = "res://";
    expect_to_be_false(asset_files_remove(test.registry, &root, 1, false, test.reason));

#ifdef YPLATFORM_LINUX
    // Into a trash of its own.
    char folder[VFS_PATH_MAX], text[2048];
    expect_to_be_true(platform_trash_is_supported() && realpath(TEST_FOLDER, folder));
    const char* old = getenv("XDG_DATA_HOME");
    char* kept = old ? strdup(old) : 0;
    snprintf(text, sizeof(text), "%s/data", folder);
    setenv("XDG_DATA_HOME", text, 1);
    expect_to_be_true(write_file("res://textures/deep/ä b.txt", "x") && write_file("res://fur.tga", "another one"));
    const char* const both[] = {"res://textures", "res://textures/fur.tga", "res://fur.tga"};
    const b8 is_done = asset_files_remove(test.registry, both, 3, true, test.reason);
    const char* const deep = "res://materials/coat.y_material";
    const b8 is_second_done = write_file("res://fur.tga", "again") && asset_files_remove(test.registry, both + 2, 1, true, test.reason);
    expect_to_be_true(filesystem_exists(deep));
    if (kept) {
        setenv("XDG_DATA_HOME", kept, 1);
        free(kept);
    } else {
        unsetenv("XDG_DATA_HOME");
    }
    expect_to_be_true(is_done && is_second_done && !filesystem_exists("res://textures") && !filesystem_exists("res://fur.tga"));
    expect_to_be_true(filesystem_exists(TEST_FOLDER "/data/Trash/files/textures/deep/ä b.txt") && filesystem_exists(TEST_FOLDER "/data/Trash/files/textures/fur.tga.import"));
    expect_to_be_true(file_is(TEST_FOLDER "/data/Trash/files/fur.tga", "another one", "", "") && file_is(TEST_FOLDER "/data/Trash/files/fur.2.tga", "again", "", ""));
    u64 size;
    char* info = filesystem_read_file(TEST_FOLDER "/data/Trash/info/textures.trashinfo", &size);
    snprintf(text, sizeof(text), "[Trash Info]\nPath=%s/assets/textures\nDeletionDate=", folder);
    const b8 is_info_right = info && strncmp(info, text, strlen(text)) == 0;
    if (info) yfree(info);
    expect_to_be_true(is_info_right);
#endif

    // Folders.
    expect_to_be_true(asset_files_folder_create(test.registry, "res://new", test.reason) && filesystem_exists("res://new"));
    expect_to_be_false(asset_files_folder_create(test.registry, "res://new", test.reason));
    expect_to_be_false(asset_files_folder_create(test.registry, "res://no/deeper", test.reason));
    b8 is_listed = false;
    for (u32 i = 0; i < asset_registry_folder_count(test.registry); ++i) is_listed = is_listed || strcmp(asset_registry_folder_at(test.registry, i), "res://new") == 0;
    expect_to_be_true(is_listed && strcmp(asset_registry_folder_at(test.registry, 0), "res://") == 0 && !asset_registry_folder_at(test.registry, 100));
    test_end(&test);
    return true;
}

static u8 scans_read_only_changes(void) {
    TEST test;
    expect_to_be_true(test_begin(&test));
    ASSET_SCAN_RESULT result;
    expect_to_be_true(asset_registry_scan(test.registry, true, &result));
    filesystem_list(TEST_FOLDER, age_entry, TEST_FOLDER);
    expect_to_be_true(asset_registry_scan(test.registry, true, &result));
    const u32 files = result.file_count, parts = result.part_count;
    const u64 revision = asset_registry_revision_get(test.registry);
    ASSET_INFO before, after;
    expect_to_be_true(asset_registry_find(test.registry, "res://models/fox.gltf", "", &before));
#ifdef YPLATFORM_LINUX
    // yard.y_scene names a file without its ID, so another one can be meant each time.
    expect_to_be_true(asset_registry_scan(test.registry, true, &result));
    expect_should_be(1, result.read_count);
    expect_to_be_true(result.file_count == files && result.part_count == parts && asset_registry_revision_get(test.registry) == revision);
    // The same texts are still there for those who have them.
    expect_to_be_true(asset_registry_find(test.registry, "res://models/fox.gltf", "", &after) && after.path == before.path);
#endif

    // A copy with its .import file: the second one is left out, also in the next scans, and only it is named.
    char text[2048];
    snprintf(text, sizeof(text), fox_import, "res://materials/coat.y_material");
    expect_to_be_true(write_file("res://models/copy.gltf", fox) && write_file("res://models/copy.gltf.import", text));
    filesystem_list(TEST_FOLDER, age_entry, TEST_FOLDER);
    for (u32 i = 0; i < 3; ++i) {
        expect_to_be_true(asset_registry_scan(test.registry, false, &result));
        expect_should_be(1, result.error_count);
        ASSET_CONFLICT conflict;
        expect_should_be(1, asset_registry_conflict_count(test.registry));
        expect_to_be_true(asset_registry_conflict_at(test.registry, 0, &conflict) && !asset_registry_conflict_at(test.registry, 1, &conflict));
        expect_to_be_true(asset_registry_conflict_at(test.registry, 0, &conflict) && strcmp(conflict.other_path, "res://models/copy.gltf") == 0 && strcmp(conflict.path, "res://models/fox.gltf") == 0);
    }
    // The texts from before are valid until they are given back.
    expect_to_be_true(strcmp(before.path, "res://models/fox.gltf") == 0);
    asset_registry_old_free(test.registry);
    expect_to_be_true(asset_id_renew("res://models/copy.gltf") && asset_registry_scan(test.registry, true, &result) && result.error_count == 0);
    expect_to_be_true(is_at(&test, FOX_ID, "res://models/fox.gltf") && result.file_count == files + 1 && asset_registry_conflict_count(test.registry) == 0);

    // A result that is too old isn't taken.
    ASSET_SCAN* scan = asset_registry_scan_prepare(test.registry, false);
    expect_to_be_true(filesystem_remove("res://models/copy.gltf") && filesystem_remove("res://models/copy.gltf.import") && asset_registry_scan(test.registry, false, 0));
    asset_registry_old_free(test.registry);
    expect_to_be_false(asset_registry_scan_apply(scan, 0));
    expect_to_be_false(asset_registry_find(test.registry, "res://models/copy.gltf", "", &after));
    // What is cooked while a scan runs isn't lost.
    scan = asset_registry_scan_prepare(test.registry, false);
    expect_to_be_true(asset_cook_path(test.cooker, "res://models/fox.gltf", 0) && asset_registry_scan_apply(scan, 0));
    expect_to_be_true(asset_registry_find(test.registry, "res://models/fox.gltf", "", &after) && after.cooked_path[0]);
    test_end(&test);
    return true;
}

static b8 material_is(TEST* test, const char* name) {
    GEOMETRY_CONFIG* geometries = 0;
    SKELETON* skeleton = 0;
    ASSET_INFO info;
    if (!asset_registry_find(test->registry, "res://models/fox.gltf", "", &info) || !asset_cooked_model_load(info.cooked_path, &geometries, &skeleton)) return false;
    const b8 result = strcmp(geometries[0].material_name, name) == 0;
    for (u32 i = 0; i < darray_length(geometries); ++i) geometry_system_config_dispose(&geometries[i]);
    darray_destroy(geometries);
    return result;
}

static const char* event_path_get(ASSET_ID id, void* user) {
    (void)id;
    return user;
}

static u8 imports_have_events(void) {
    TEST test;
    expect_to_be_true(test_begin(&test));
    const char* const path = "res://models/fox.gltf.import";
    YTEXT* import = ytext_load(path, false);
    ANIMATION_EVENT events[ASSET_EVENTS_MAX], read[ASSET_EVENTS_MAX];
    expect_should_be(0, asset_import_events_get(import, "anim:Walk", events));
    ASSET_ID id;
    asset_id_from_string(COAT_ID, &id);
    events[0] = (ANIMATION_EVENT){.time = 0.7f, .volume = 0.5f, .sound = id, .name = "right"};
    events[1] = (ANIMATION_EVENT){.time = 0.2f, .volume = 1.0f, .name = "left \"1\""};
    expect_to_be_true(asset_import_events_set(import, "anim:Walk", events, 2, event_path_get, "res://materials/coat.y_material") && asset_import_events_set(import, "anim:Run", events + 1, 1, event_path_get, 0));
    expect_to_be_true(ytext_save(import, path, 0));
    ytext_destroy(import);
    import = ytext_load(path, false);
    YTEXT_ASSET asset;
    expect_to_be_true(import && asset_import_material_get(import, "mat:Fur", &asset));
    expect_should_be(2, asset_import_events_get(import, "anim:Walk", read));
    expect_to_be_true(strcmp(read[0].name, events[1].name) == 0 && read[0].time == 0.2f && read[0].volume == 1.0f && !asset_id_is_valid(read[0].sound));
    expect_to_be_true(strcmp(read[1].name, "right") == 0 && read[1].time == 0.7f && read[1].volume == 0.5f && asset_id_equal(read[1].sound, id));
    expect_to_be_true(asset_import_events_set(import, "anim:Walk", 0, 0, event_path_get, 0) && asset_import_events_get(import, "anim:Walk", read) == 0 && asset_import_events_get(import, "anim:Run", read) == 1);

    // Written by hand, with mistakes.
    ytext_destroy(import);
    expect_to_be_true(write_file(path, "!version = 1\n[sub_asset_overrides]\nanim:A.events = 5\nanim:B.events = [3, { name = \"no time\" }, { time = -1 }, { time = 2, volume = -1 }, { time = 1 }]\n"));
    import = ytext_load(path, false);
    expect_should_be(0, asset_import_events_get(import, "anim:A", read));
    expect_should_be(1, asset_import_events_get(import, "anim:B", read));
    expect_to_be_true(read[0].time == 1.0f && read[0].volume == 1.0f && !read[0].name[0]);
    ytext_destroy(import);
    expect_should_be(0, asset_import_events_get(0, "anim:A", read));
    test_end(&test);
    return true;
}

static u8 imports_name_materials_by_id(void) {
    TEST test;
    expect_to_be_true(test_begin(&test));
    // By hand with only its path, and by its ID.
    expect_to_be_true(asset_cook_path(test.cooker, "res://models/fox.gltf", 0) && material_is(&test, "coat"));
    YTEXT* import = ytext_load("res://models/fox.gltf.import", false);
    ASSET_ID id;
    YTEXT_ASSET asset;
    expect_to_be_true(asset_import_material_get(import, "mat:Fur", &asset) && strcmp(asset.path, "res://materials/coat.y_material") == 0 && !asset_id_is_valid(asset.id));
    expect_to_be_false(asset_import_material_get(import, "mat:Fu", &asset));
    asset_id_from_string(COAT_ID, &id);
    ytext_set_asset(import, &ytext_section(import, "sub_asset_overrides")->values, "mat:Fur.material", id, "res://materials/coat.y_material");
    expect_to_be_true(asset_import_material_get(import, "mat:Fur", &asset) && asset_id_equal(asset.id, id));
    expect_to_be_true(ytext_save(import, "res://models/fox.gltf.import", 0));
    ytext_destroy(import);
    expect_to_be_true(asset_registry_scan(test.registry, true, 0) && asset_cook_path(test.cooker, "res://models/fox.gltf", 0) && material_is(&test, "asset://" COAT_ID));
    // It counts as something the model needs.
    const char* const material = "res://materials/coat.y_material";
    expect_should_be(1, asset_files_users(test.registry, &material, 1, on_use, &test));
    expect_to_be_true(strcmp(test.log, "models/fox.gltf>materials/coat.y_material;") == 0);

    u32 count;
    expect_to_be_true(asset_import_settings(ASSET_TYPE_MODEL, &count) && count == 3 && asset_import_settings(ASSET_TYPE_TEXTURE, &count) && count == 1);
    expect_to_be_true(!asset_import_settings(ASSET_TYPE_AUDIO, &count) && count == 0);

    // What the Quest needs is known without cooking for it, and is the same as when it is.
    ASSET_COOKER* quest = asset_cooker_create(&(ASSET_COOKER_CONFIG){.registry = test.registry, .target = ASSET_TARGET_QUEST});
    static const char* const paths[] = {"res://models/fox.gltf", "res://textures/fur.tga"};
    for (u32 i = 0; i < 2; ++i) {
        ASSET_INFO info;
        ASSET_MEMORY_FOOTPRINT pc, guess, real;
        expect_to_be_true(asset_cook_path(test.cooker, paths[i], 0) && asset_registry_find(test.registry, paths[i], "", &info));
        expect_to_be_true(asset_registry_footprint(test.registry, info.id, &pc) && asset_registry_footprint_for(test.registry, info.id, ASSET_TARGET_QUEST, &guess));
        expect_to_be_false(asset_registry_footprint_for(test.registry, info.id, ASSET_TARGET_WEB, &real));
        expect_to_be_true(asset_cook_path(quest, paths[i], 0) && asset_registry_footprint_for(test.registry, info.id, ASSET_TARGET_QUEST, &real));
        expect_to_be_true(memcmp(&guess, &real, sizeof(real)) == 0 && memcmp(&pc, &real, sizeof(real)) == 0 && real.gpu_texture_bytes + real.gpu_vertex_bytes > 0);
    }
    asset_cooker_destroy(quest);
    test_end(&test);
    return true;
}

void asset_files_register_tests(void) {
    test_manager_register_test(files_take_everything_along, "Moved and renamed assets keep their IDs, and the paths in other files are corrected");
    test_manager_register_test(files_that_cant_move, "Moves that aren't possible change nothing");
    test_manager_register_test(files_found_by_their_place, "Files that are found by their place are named before a move, or corrected");
    test_manager_register_test(files_are_copied, "Copied files are assets of their own");
    test_manager_register_test(files_come_with_what_they_need, "Asset files: copies come with what they need, and with their licenses");
    test_manager_register_test(files_are_deleted, "What uses an asset is known before it is deleted, also into the trash");
    test_manager_register_test(scans_read_only_changes, "Scans read only what changed, and tell of files with the same ID");
    test_manager_register_test(imports_name_materials_by_id, "Models get other materials by their ID, and the memory on the Quest is known on a PC");
    test_manager_register_test(imports_have_events, "Import files: events of animations");
}
