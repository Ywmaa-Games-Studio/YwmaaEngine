#ifdef YUI_YWMAA
// Editor Script component integration: dynamic reflected Inspector properties, yundo overrides,
// reset-to-default, .y_scene save/load into headless GAME_RUN with zero game_lib, and live schema reload.
#include "editor_script_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <assets/asset_import.h>
#include <assets/asset_registry.h>
#include <core/event.h>
#include <core/game_run.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <editor_internal.h>
#include <io/file_watch.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <scene/scene_file.h>
#include <scripting/script_components.h>
#include <scripting/script_host.h>
#include <scripting/script_yscript.h>
#include <systems/asset_system.h>
#include <systems/job_system.h>
#include <systems/resource_system.h>
#include <ui/ui_core.h>

#include <stdio.h>
#include <string.h>

#define FOLDER ".zig-cache/editor_script_test"
#define SCRIPT_PATH "res://scripts/mover.yscript"
#define SCENE_PATH "res://scenes/main.y_scene"

static const char script_v1[] =
    "var speed: float = 10.0;\n"
    "var count: int = 3;\n"
    "var active: bool = true;\n"
    "var label: string = \"hero\";\n"
    "var offset: Vector3 = Vector3(1.0, 2.0, 3.0);\n"
    "func on_update(dt: float) {\n"
    "    yhost_translate(self, Vector3(speed * dt, 0.0, 0.0));\n"
    "}\n";

static const char script_broken[] =
    "var speed = ;\n";

static const char script_v2[] =
    "@old_name(\"speed\")\n"
    "var velocity: float = 1.0;\n"
    "var count: int = 3;\n"
    "var bonus: float = 42.5;\n"
    "func on_update(dt: float) {\n"
    "    yhost_translate(self, Vector3(velocity * dt, 0.0, 0.0));\n"
    "}\n";

static Vector2 measure_text(void* user_data, const UI_TEXT_DESC* desc, f32 max_width) {
    (void)user_data;
    (void)max_width;
    return (Vector2){{{(f32)desc->length * 8.0f, 18.0f}}};
}

static void remove_entry(const char* name, b8 is_folder, void* user) {
    char path[VFS_PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", (const char*)user, name);
    if (is_folder) filesystem_list(path, remove_entry, path);
    filesystem_remove(path);
}

static void* system_start(b8 (*init)(u64*, void*, void*), void* config) {
    u64 size = 0;
    init(&size, 0, config);
    void* state = yallocate_aligned(size ? size : 1, 64, MEMORY_TAG_ENGINE);
    yzero_memory(state, size);
    if (!init(&size, state, config)) {
        yfree(state);
        return 0;
    }
    return state;
}

typedef struct TEST_SCRIPTS {
    void* states[4];
    EDITOR* editor;
    UI_CONTEXT ui;
} TEST_SCRIPTS;

static b8 begin(TEST_SCRIPTS* test) {
    memset(test, 0, sizeof(*test));
    if (!yname_system_init()) return false;
    if (filesystem_exists(FOLDER)) {
        filesystem_list(FOLDER, remove_entry, FOLDER);
        filesystem_remove(FOLDER);
    }
    b8 ok = filesystem_create_parent_folders(FOLDER "/assets/scripts/x") &&
            filesystem_create_parent_folders(FOLDER "/assets/scenes/x") &&
            filesystem_create_parent_folders(FOLDER "/.ywmaa/cache/x") &&
            filesystem_write_file(FOLDER "/assets/scripts/mover.yscript", script_v1, strlen(script_v1)) &&
            vfs_mount("cache", FOLDER "/.ywmaa/cache", false);
    if (!ok) return false;
    test->states[0] = system_start(event_system_init, 0);
    test->states[1] = system_start(resource_system_init, &(RESOURCE_SYSTEM_CONFIG){.max_loader_count = 16, .asset_base_path = FOLDER "/assets"});
    test->states[2] = system_start(job_system_init, &(JOB_SYSTEM_CONFIG){.frame_worker_count = 1, .io_worker_count = 1});
    test->states[3] = system_start(asset_system_init, 0);
    for (u32 i = 0; i < 4; ++i) if (!test->states[i]) return false;

    EDITOR* editor = test->editor = yallocate_aligned(sizeof(EDITOR), 8, MEMORY_TAG_GAME);
    memset(editor, 0, sizeof(EDITOR));
    snprintf(editor->project.folder, sizeof(editor->project.folder), "%s", FOLDER);
    snprintf(editor->project.entry_scene_path, sizeof(editor->project.entry_scene_path), "%s", SCENE_PATH);
    editor->project_saved = editor->project;
    editor->has_project = editor->is_open = true;
    editor_context_init(editor);
    panel_scene_tree_init(&editor->scene_tree_panel);
    panel_inspector_init(&editor->inspector_panel);
    panel_viewport_init(&editor->viewport, 0, 0);
    editor_gizmo_init(&editor->gizmo);
    editor_assets_init(editor);
    editor_scene_tabs_init(editor);
    editor_materials_init(editor);
    panel_asset_browser_init(&editor->asset_browser);
    panel_asset_inspector_init(&editor->asset_inspector);
    editor_scripts_open(editor);
    ui_context_create(&(UI_CONFIG){.measure_text = measure_text, .default_backend = UI_BACKEND_RENDERED}, &test->ui);
    ui_context_set_current(&test->ui);
    asset_registry_scan(resource_system_registry(), true, 0);
    editor->assets.can_change = editor->assets.can_import = true;
    return true;
}

static void end(TEST_SCRIPTS* test) {
    EDITOR* editor = test->editor;
    editor_scripts_close(editor);
    editor_scene_tabs_close_all(editor);
    editor_scene_io_destroy(editor);
    editor_materials_destroy(editor);
    edit_context_destroy(&editor->edit);
    panel_scene_tree_destroy(&editor->scene_tree_panel);
    panel_inspector_destroy(&editor->inspector_panel);
    panel_viewport_destroy(&editor->viewport);
    editor_gizmo_destroy(&editor->gizmo);
    panel_asset_inspector_destroy(&editor->asset_inspector);
    panel_asset_browser_destroy(&editor->asset_browser);
    editor_assets_destroy(editor);
    editor_scene_tabs_destroy(editor);
    editor_clipboard_destroy(editor);
    editor_scenes_clear(editor);
    ui_context_destroy(&test->ui);
    yfree(editor);
    job_system_drain();
    asset_system_shutdown(test->states[3]);
    job_system_shutdown(test->states[2]);
    resource_system_shutdown(test->states[1]);
    event_system_shutdown(test->states[0]);
    file_watch_stop();
    vfs_unmount("cache");
    for (u32 i = 0; i < 4; ++i) yfree(test->states[i]);
}

static void inspector_frame(EDITOR* editor) {
    ui_input_set(&(UI_INPUT){.delta_time = 0.016f});
    ui_begin_frame(800.0f, 900.0f);
    editor_scripts_update(editor);
    editor_inspector_pane_build(editor);
    ui_end_frame();
}

static u8 editor_scripts_inspector_undo_and_save(void) {
    if (!script_yscript_is_available()) return true;
    TEST_SCRIPTS test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;

    ASSET_INFO script_info = {0};
    expect_to_be_true(asset_registry_find(resource_system_registry(), SCRIPT_PATH, "", &script_info));
    expect_should_be(ASSET_TYPE_SCRIPT, script_info.type);
    expect_to_be_true(asset_id_is_valid(script_info.id));

    // Zero game_lib: editor_scripts_open created a working edit-mode SCRIPT_HOST.
    expect_to_be_true(editor->scripts.host != 0);
    expect_to_be_true(editor->project.game_lib[0] == 0);

    // Create scene with an entity that has Transform + Script referencing the .yscript asset.
    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){0});
    expect_to_be_true(tree != 0);
    const ENTITY_HANDLE root = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->transform, 0}, {tree->name, &(NAME_COMP){.name = yname_create("Root")}}}, 2);
    SCRIPT_COMP sc = SCRIPT_COMP_DEFAULT;
    sc.script_asset = script_info.id;
    const ENTITY_HANDLE mover = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->transform, 0}, {tree->name, &(NAME_COMP){.name = yname_create("Mover")}}, {tree->script, &sc}}, 3);
    scene_tree_parent_set(tree, mover, root);
    expect_to_be_true(edit_context_open(&editor->edit, tree, root, true));
    edit_selection_set(&editor->edit, mover);

    // Build an Inspector frame: dynamically reflects the .yscript schema with no errors.
    inspector_frame(editor);
    const YSTRUCT_DESC* schema = editor_scripts_schema(editor, script_info.id);
    expect_to_be_true(schema != 0);
    expect_to_be_true(script_host_error(editor->scripts.host, script_info.id)[0] == 0);
    const YPROPERTY_DESC* p_speed = ystruct_property_find(schema, yname_hash("speed"));
    const YPROPERTY_DESC* p_count = ystruct_property_find(schema, yname_hash("count"));
    const YPROPERTY_DESC* p_active = ystruct_property_find(schema, yname_hash("active"));
    const YPROPERTY_DESC* p_label = ystruct_property_find(schema, yname_hash("label"));
    const YPROPERTY_DESC* p_offset = ystruct_property_find(schema, yname_hash("offset"));
    expect_to_be_true(p_speed && p_count && p_active && p_label && p_offset);

    // Default values come from the script schema.
    f32 speed_val = 0.0f;
    b8 is_ov = true;
    expect_to_be_true(editor_scripts_value_get(editor, mover, schema, p_speed, &speed_val, sizeof(speed_val), &is_ov));
    expect_float_to_be(10.0f, speed_val);
    expect_to_be_false(is_ov);

    // Edit reflected properties through yundo.
    const f32 new_speed = 2.5f;
    const i32 new_count = 9;
    const b8 new_active = false;
    const char new_label[] = "player";
    const Vector3 new_offset = {{{4.0f, 5.0f, 6.0f}}};
    expect_to_be_true(editor_scripts_override_set(editor, yname_create("speed"), YPROPERTY_TYPE_F32, &new_speed, sizeof(new_speed), "speed", false));
    expect_to_be_true(editor_scripts_override_set(editor, yname_create("count"), YPROPERTY_TYPE_I32, &new_count, sizeof(new_count), "count", false));
    expect_to_be_true(editor_scripts_override_set(editor, yname_create("active"), YPROPERTY_TYPE_BOOL, &new_active, sizeof(new_active), "active", false));
    expect_to_be_true(editor_scripts_override_set(editor, yname_create("label"), YPROPERTY_TYPE_STRING, new_label, (u32)strlen(new_label) + 1u, "label", false));
    expect_to_be_true(editor_scripts_override_set(editor, yname_create("offset"), YPROPERTY_TYPE_VEC3, &new_offset, sizeof(new_offset), "offset", false));

    expect_to_be_true(editor_scripts_value_get(editor, mover, schema, p_speed, &speed_val, sizeof(speed_val), &is_ov));
    expect_float_to_be(2.5f, speed_val);
    expect_to_be_true(is_ov);

    // Undo/redo last override.
    expect_to_be_true(edit_undo(&editor->edit));
    Vector3 offset_val = {0};
    expect_to_be_true(editor_scripts_value_get(editor, mover, schema, p_offset, &offset_val, sizeof(offset_val), &is_ov));
    expect_float_to_be(1.0f, offset_val.x);
    expect_to_be_false(is_ov);
    expect_to_be_true(edit_redo(&editor->edit));
    expect_to_be_true(editor_scripts_value_get(editor, mover, schema, p_offset, &offset_val, sizeof(offset_val), &is_ov));
    expect_float_to_be(4.0f, offset_val.x);
    expect_to_be_true(is_ov);

    // Reset-to-default is undoable too.
    expect_to_be_true(editor_scripts_override_reset(editor, yname_create("label"), "label"));
    char label_val[SCRIPT_PROPERTY_STR_MAX] = {0};
    expect_to_be_true(editor_scripts_value_get(editor, mover, schema, p_label, label_val, sizeof(label_val), &is_ov));
    expect_to_be_true(strcmp(label_val, "hero") == 0 && !is_ov);
    expect_to_be_true(edit_undo(&editor->edit));
    expect_to_be_true(editor_scripts_value_get(editor, mover, schema, p_label, label_val, sizeof(label_val), &is_ov));
    expect_to_be_true(strcmp(label_val, "player") == 0 && is_ov);

    // Rebuild Inspector frame with active overrides.
    inspector_frame(editor);

    // Save .y_scene and run it headless in GAME_RUN with zero game_lib.
    expect_to_be_true(scene_file_save(tree, root, SCENE_PATH, 0));
    edit_context_close(&editor->edit);
    scene_tree_destroy(tree);

    GAME_RUN run;
    expect_to_be_true(game_run_start(&run, &(GAME_RUN_CONFIG){.scene_path = SCENE_PATH}));
    game_run_update(&run, 0.5f);
    ENTITY_HANDLE found = ENTITY_HANDLE_INVALID;
    YQUERY q = yquery_begin(run.game.tree->world, &(YQUERY_DESC){.with = {run.game.tree->script}});
    while (yquery_next(&q)) {
        if (q.count) found = q.entities[0];
    }
    expect_to_be_true(entity_handle_is_valid(found));
    const TRANSFORM_COMP* tr = yworld_get(run.game.tree->world, found, run.game.tree->transform);
    expect_to_be_true(tr != 0);
    // Saved speed override was 2.5 (default was 10.0) -> 2.5 * 0.5 = 1.25.
    expect_float_to_be(1.25f, tr->position.x);
    game_run_stop(&run);

    end(&test);
    return true;
}

static u8 editor_scripts_live_schema_reload(void) {
    if (!script_yscript_is_available()) return true;
    TEST_SCRIPTS test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;

    ASSET_INFO script_info = {0};
    expect_to_be_true(asset_registry_find(resource_system_registry(), SCRIPT_PATH, "", &script_info));
    const YSTRUCT_DESC* s1 = editor_scripts_schema(editor, script_info.id);
    expect_to_be_true(s1 && ystruct_property_find(s1, yname_hash("speed")) && !ystruct_property_find(s1, yname_hash("bonus")));
    const u32 gen0 = script_host_generation(editor->scripts.host);

    // Broken save preserves previous schema and reports an error.
    expect_to_be_true(filesystem_write_file(SCRIPT_PATH, script_broken, strlen(script_broken)));
    expect_should_be(0u, script_host_reload_changed(editor->scripts.host));
    expect_should_be(0u, script_host_reload_changed(editor->scripts.host));
    expect_should_be(gen0, script_host_generation(editor->scripts.host));
    expect_to_be_true(script_host_error(editor->scripts.host, script_info.id)[0] != 0);
    const YSTRUCT_DESC* still_s1 = editor_scripts_schema(editor, script_info.id);
    expect_to_be_true(still_s1 && ystruct_property_find(still_s1, yname_hash("speed")));

    // Fixed save reloads live schema with renamed velocity + new bonus and clears error.
    expect_to_be_true(filesystem_write_file(SCRIPT_PATH, script_v2, strlen(script_v2)));
    expect_should_be(0u, script_host_reload_changed(editor->scripts.host));
    expect_should_be(1u, script_host_reload_changed(editor->scripts.host));
    expect_should_be(gen0 + 1u, script_host_generation(editor->scripts.host));
    expect_to_be_true(script_host_error(editor->scripts.host, script_info.id)[0] == 0);
    const YSTRUCT_DESC* s2 = editor_scripts_schema(editor, script_info.id);
    expect_to_be_true(s2 && ystruct_property_find(s2, yname_hash("velocity")) && ystruct_property_find(s2, yname_hash("bonus")));

    end(&test);
    return true;
}

void editor_script_register_tests(void) {
    test_manager_register_test(editor_scripts_inspector_undo_and_save, "Editor: Script Inspector reflects .yscript, edits with yundo, saves .y_scene and runs without game_lib");
    test_manager_register_test(editor_scripts_live_schema_reload, "Editor: Script host hot-reloads .yscript schemas and preserves previous schema on error");
}
#else
void editor_script_register_tests(void) {}
#endif
