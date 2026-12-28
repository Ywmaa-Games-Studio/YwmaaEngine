#include "asset_pak_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <assets/asset_memory_analyzer.h>
#include <assets/asset_pak_writer.h>
#include <assets/asset_registry.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <io/vfs_pak.h>
#include <memory/allocator.h>
#include <memory/linear_allocator.h>
#include <scene/scene_file.h>
#include <scene/scene_tree.h>

#include <stdio.h>
#include <string.h>

#define ASSET_PAK_TEST_DIR ".zig-cache/asset_pak_test"

static b8 write_text(const char* path, const char* text) {
    filesystem_create_parent_folders(path);
    return filesystem_write_file(path, text, strlen(text));
}

static void clean_entry(const char* name, b8 is_folder, void* user) {
    char path[VFS_PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", (const char*)user, name);
    if (is_folder) {
        filesystem_list(path, clean_entry, path);
    } else {
        filesystem_remove(path);
    }
}

static u8 deps_lifetime_pack_and_headless_arena_load(void) {
    filesystem_list(ASSET_PAK_TEST_DIR, clean_entry, ASSET_PAK_TEST_DIR);
    const char* assets_dir = ASSET_PAK_TEST_DIR "/assets";
    const char* cooked_dir = ASSET_PAK_TEST_DIR "/cooked";
    const char* pak_path = ASSET_PAK_TEST_DIR "/game.ypak";

    const char* mat_shared =
        "!version = 1\n"
        "id = \"10000000-0000-4000-8000-000000000001\"\n"
        "albedo = [1.0, 1.0, 1.0, 1.0]\n";
    const char* mat_a =
        "!version = 1\n"
        "id = \"10000000-0000-4000-8000-000000000002\"\n"
        "albedo = [1.0, 0.0, 0.0, 1.0]\n";
    const char* mat_b =
        "!version = 1\n"
        "id = \"10000000-0000-4000-8000-000000000003\"\n"
        "albedo = [0.0, 1.0, 0.0, 1.0]\n";

    const char* sub_scene =
        "!version = 1\n"
        "id = \"20000000-0000-4000-8000-000000000010\"\n"
        "[ext_resource]\n"
        "1 = { id = \"10000000-0000-4000-8000-000000000001\", path = \"res://materials/shared.y_material\" }\n"
        "[entity id=\"1\" name=\"SubRoot\"]\n"
        "Transform = {}\n"
        "[entity id=\"2\" name=\"SubBox\" parent=\"1\"]\n"
        "MeshInstance = { material_override = @ext(1) }\n"
        "Transform = { position = [1.0, 0.0, 0.0] }\n";

    const char* scene_a =
        "!version = 1\n"
        "id = \"20000000-0000-4000-8000-000000000001\"\n"
        "[ext_resource]\n"
        "1 = { id = \"20000000-0000-4000-8000-000000000010\", path = \"res://scenes/sub.y_scene\" }\n"
        "2 = { id = \"10000000-0000-4000-8000-000000000002\", path = \"res://materials/only_a.y_material\" }\n"
        "[entity id=\"1\" name=\"RootA\"]\n"
        "Transform = {}\n"
        "[entity id=\"2\" name=\"SubInst\" parent=\"1\" instance=@ext(1)]\n"
        "Transform = {}\n"
        "[entity id=\"3\" name=\"LampA\" parent=\"1\"]\n"
        "PointLight = { color = [1.0, 1.0, 1.0, 1.0] }\n"
        "Transform = { position = [0.0, 2.0, 0.0] }\n";

    const char* scene_b =
        "!version = 1\n"
        "id = \"20000000-0000-4000-8000-000000000002\"\n"
        "[ext_resource]\n"
        "1 = { id = \"10000000-0000-4000-8000-000000000001\", path = \"res://materials/shared.y_material\" }\n"
        "2 = { id = \"10000000-0000-4000-8000-000000000003\", path = \"res://materials/only_b.y_material\" }\n"
        "[entity id=\"1\" name=\"RootB\"]\n"
        "Transform = {}\n";

    expect_to_be_true(write_text(ASSET_PAK_TEST_DIR "/assets/materials/shared.y_material", mat_shared));
    expect_to_be_true(write_text(ASSET_PAK_TEST_DIR "/assets/materials/only_a.y_material", mat_a));
    expect_to_be_true(write_text(ASSET_PAK_TEST_DIR "/assets/materials/only_b.y_material", mat_b));
    expect_to_be_true(write_text(ASSET_PAK_TEST_DIR "/assets/scenes/sub.y_scene", sub_scene));
    expect_to_be_true(write_text(ASSET_PAK_TEST_DIR "/assets/scenes/scene_a.y_scene", scene_a));
    expect_to_be_true(write_text(ASSET_PAK_TEST_DIR "/assets/scenes/scene_b.y_scene", scene_b));

    expect_to_be_true(vfs_mount("res", assets_dir, false));
    expect_to_be_true(vfs_mount(ASSET_COOKED_MOUNT, cooked_dir, false));
    ASSET_REGISTRY* reg = asset_registry_create();
    expect_to_be_true(asset_registry_scan(reg, false, 0));

    // Lifetime classification across scene_a and scene_b.
    const char* scenes[] = {"res://scenes/scene_a.y_scene", "res://scenes/scene_b.y_scene"};
    ASSET_LEVEL_ANALYSIS analysis;
    expect_to_be_true(asset_level_analyze(reg, ASSET_TARGET_HEADLESS, scenes, 2, 0, 0, &analysis));
    expect_should_be(2, (u32)analysis.manifests[0].target == ASSET_TARGET_HEADLESS ? 2 : 0);

    ASSET_ID id_shared, id_a, id_b;
    expect_to_be_true(asset_id_from_string("10000000-0000-4000-8000-000000000001", &id_shared));
    expect_to_be_true(asset_id_from_string("10000000-0000-4000-8000-000000000002", &id_a));
    expect_to_be_true(asset_id_from_string("10000000-0000-4000-8000-000000000003", &id_b));

    b8 saw_shared = false, saw_a = false, saw_b = false;
    for (u32 i = 0; i < 64 && i < analysis.manifests[0].unique_asset_count + analysis.manifests[1].unique_asset_count + 4; ++i) {
        if (!analysis.assets) break;
        const ASSET_CLASSIFIED_ENTRY* e = &analysis.assets[i];
        if (asset_id_equal(e->id, id_shared)) {
            expect_should_be(ASSET_LIFETIME_SHARED, e->tier);
            expect_should_be(2, e->scene_ref_count);
            saw_shared = true;
        } else if (asset_id_equal(e->id, id_a)) {
            expect_should_be(ASSET_LIFETIME_LEVEL_EXCLUSIVE, e->tier);
            expect_should_be(1, e->scene_ref_count);
            saw_a = true;
        } else if (asset_id_equal(e->id, id_b)) {
            expect_should_be(ASSET_LIFETIME_LEVEL_EXCLUSIVE, e->tier);
            expect_should_be(1, e->scene_ref_count);
            saw_b = true;
        }
        if (saw_shared && saw_a && saw_b) break;
    }
    expect_to_be_true(saw_shared && saw_a && saw_b);
    asset_level_analysis_destroy(&analysis);

    // Pack into a single .ypak.
    ASSET_PAK_RESULT pack_res = {0};
    const ASSET_PAK_CONFIG pack_cfg = {
        .assets_folder = assets_dir,
        .cooked_folder = cooked_dir,
        .output_path = pak_path,
        .target = ASSET_TARGET_HEADLESS,
        .scene_paths = scenes,
        .scene_count = 2,
        .cooked_only = true,
        .compress = true,
        .include_engine_baseline = false,
        .pack_all_assets = false,
    };
    expect_to_be_true(asset_pak_write_from_registry(reg, &pack_cfg, &pack_res));
    expect_should_be(2, pack_res.scene_count);
    expect_to_be_true(pack_res.entry_count >= 7);  // 3 mats + 3 scenes + asset_index.bin

    asset_registry_destroy(reg);
    vfs_unmount("res");
    vfs_unmount(ASSET_COOKED_MOUNT);

    // Peek manifest without mounting (safe before memory_system_init).
    LEVEL_MEMORY_MANIFEST peeked;
    expect_to_be_true(vfs_pak_peek_manifest_file(pak_path, "res://scenes/scene_a.y_scene", &peeked));
    expect_should_be(1, peeked.light_count);
    expect_to_be_true(peeked.level_cpu_bytes > 0);

    // Pre-flight checks (pass + failure cases).
    LEVEL_PREFLIGHT_RESULT pf;
    LEVEL_MEMORY_BUDGETS ok_budgets = {.scene_cpu_budget_bytes = peeked.level_cpu_bytes, .max_geometries = 4096, .max_lights = 256};
    expect_to_be_true(asset_level_preflight_check(&peeked, &ok_budgets, &pf));
    expect_to_be_true(pf.ok);

    LEVEL_MEMORY_BUDGETS low_cpu = {.scene_cpu_budget_bytes = peeked.level_cpu_bytes - 1};
    expect_to_be_false(asset_level_preflight_check(&peeked, &low_cpu, &pf));
    expect_to_be_false(pf.cpu_ok);

    LEVEL_MEMORY_BUDGETS low_vram = {.has_vram_budget = true, .vram_available_bytes = 0};
    LEVEL_MEMORY_MANIFEST fake_vram = peeked;
    fake_vram.level_vram_bytes = 1024;
    expect_to_be_false(asset_level_preflight_check(&fake_vram, &low_vram, &pf));
    expect_to_be_false(pf.vram_ok);

    LEVEL_MEMORY_BUDGETS low_lights = {.max_lights = 0};
    LEVEL_MEMORY_MANIFEST many_lights = peeked;
    many_lights.light_count = 300;
    expect_to_be_false(asset_level_preflight_check(&many_lights, &low_lights, &pf));
    expect_to_be_false(pf.slots_ok);

    // Mount strictly from .ypak (zero loose files mounted!) and load into exact non-growable LINEAR_ALLOCATOR.
    VFS_PAK* game_pak = 0;
    expect_to_be_true(vfs_pak_mount_game(pak_path, 0, &game_pak));
    ASSET_REGISTRY* pak_reg = asset_registry_create();
    expect_to_be_true(asset_registry_index_read(pak_reg, ASSET_INDEX_PATH));
    expect_to_be_true(vfs_pak_manifest_find_path("res://scenes/scene_a.y_scene", &peeked));

    LINEAR_ALLOCATOR arena;
    linear_allocator_create(peeked.level_cpu_bytes, 0, &arena);
    expect_to_be_true(arena.memory != 0 && !arena.can_grow);

    yname_system_init();
    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.allocator = allocator_linear(&arena)});
    expect_to_be_true(tree != 0);
    ENTITY_HANDLE root = scene_file_load(tree, "res://scenes/scene_a.y_scene", ENTITY_HANDLE_INVALID);
    expect_to_be_true(entity_handle_is_valid(root));
    expect_should_be(0, arena.growth_count);
    expect_to_be_true(linear_allocator_allocated(&arena) <= peeked.level_cpu_bytes);

    scene_tree_destroy(tree);
    linear_allocator_destroy(&arena);
    asset_registry_destroy(pak_reg);
    vfs_pak_unmount(game_pak);
    return true;
}

void asset_pak_register_tests(void) {
    test_manager_register_test(deps_lifetime_pack_and_headless_arena_load, "asset_pak: dependency graph, lifetime tiers, manifest pre-flight, and zero-growth arena load");
}
