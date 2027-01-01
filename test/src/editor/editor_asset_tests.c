#ifdef YUI_YWMAA
// The Asset Browser and the Inspector for assets, with real files in a project of their own.
#include "editor_asset_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <animation/yanim_graph_system.h>
#include <assets/asset_import.h>
#include <assets/asset_registry.h>
#include <core/event.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <core/ystring.h>
#include <data_structures/darray.h>
#include <editor_internal.h>
#include <io/file_watch.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <math/ymath.h>
#include <platform/platform.h>
#include <renderer/camera.h>
#include <scene/scene_file.h>
#include <scene/scene_inherit.h>
#include <systems/asset_system.h>
#include <systems/job_system.h>
#include <systems/model_system.h>
#include <systems/resource_system.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#include <stdio.h>
#include <string.h>

#define expect_string_to_be(wanted, actual) expect_to_be_true(strcmp(wanted, actual) == 0)

#define FOLDER ".zig-cache/editor_asset_test"
#define MAIN "res://scenes/main.y_scene"
#define LAMP "res://scenes/lamp.y_scene"
#define CRATE "res://models/crate.obj"
#define HOUSE "res://models/house.obj"
#define RED "res://materials/red.y_material"

static const char main_text[] =
    "!version = 1\nid = \"21111111-0000-4000-8000-000000000001\"\n\n"
    "[ext_resource]\n"
    "1 = { id = \"21111111-0000-4000-8000-000000000002\", path = \"res://scenes/lamp.y_scene\" }\n"
    "2 = { id = \"21111111-0000-4000-8000-000000000003\", path = \"res://models/crate.obj\" }\n\n"
    "[entity id=\"1\" name=\"Main\"]\nTransform = {}\n\n"
    "[entity id=\"e5\" name=\"Lamp\" parent=\"1\" instance=@ext(1)]\n\n"
    "[entity id=\"e6\" name=\"Crate\" parent=\"1\"]\nMeshInstance = { mesh = @ext(2) }\nTransform = { position = [0.0, 1.0, 0.0] }\n";
static const char lamp_text[] =
    "!version = 1\nid = \"21111111-0000-4000-8000-000000000002\"\n\n[entity id=\"1\" name=\"Lamp\"]\nPointLight = { range = 5.0 }\nTransform = {}\n";
static const char crate_text[] =
    "mtllib crate.mtl\nv -1 -1 -1\nv 1 -1 -1\nv 1 1 -1\nv -1 1 -1\nv -1 -1 1\nv 1 -1 1\nv 1 1 1\nv -1 1 1\nusemtl Wood\n"
    "f 1 3 2\nf 1 4 3\nf 5 6 7\nf 5 7 8\nf 1 2 6\nf 1 6 5\nf 4 7 3\nf 4 8 7\nf 1 5 8\nf 1 8 4\nf 2 3 7\nf 2 7 6\n";
// Written by hand in a way that the editor wouldn't.
static const char crate_import[] =
    "# A crate\n!version = 1\nid   =   \"21111111-0000-4000-8000-000000000003\"\nimporter = \"obj\"\ntype = \"model\"\n\n"
    "[settings]\nscale = 1.0   # as it is\n\n[sub_assets]\n%s";
static const char red_text[] = "!version = 1\nid = \"21111111-0000-4000-8000-000000000004\"\ntype = \"PBR\"\n";

typedef struct TEST_ASSETS {
    EDITOR* editor;
    UI_CONTEXT ui;
    void* states[4];
} TEST_ASSETS;

static void* system_start(b8 (*init)(u64*, void*, void*), void* config) {
    u64 size = 0;
    init(&size, 0, config);
    void* state = yallocate_aligned(size ? size : 1, 64, MEMORY_TAG_ENGINE);
    yzero_memory(state, size);
    return init(&size, state, config) ? state : 0;
}

static void remove_entry(const char* name, b8 is_folder, void* user) {
    char path[VFS_PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", (const char*)user, name);
    if (is_folder) filesystem_list(path, remove_entry, path);
    filesystem_remove(path);
}

static b8 text_write(const char* path, const char* text) {
    return filesystem_create_parent_folders(path) && filesystem_write_file(path, text, strlen(text));
}

static b8 text_is(const char* path, const char* text) {
    u64 size = 0;
    char* bytes = filesystem_exists(path) ? filesystem_read_file(path, &size) : 0;
    const b8 is_same = bytes && size == strlen(text) && memcmp(bytes, text, size) == 0;
    if (bytes) yfree(bytes);
    return is_same;
}

static b8 text_has(const char* path, const char* part) {
    u64 size = 0;
    char* bytes = filesystem_exists(path) ? filesystem_read_file(path, &size) : 0;
    const b8 has = bytes && strstr(bytes, part);
    if (bytes) yfree(bytes);
    return has;
}

static Vector2 measure_text(void* user_data, const UI_TEXT_DESC* desc, f32 max_width) {
    (void)user_data;
    (void)max_width;
    return (Vector2){{{(f32)desc->length * 8.0f, 18.0f}}};
}

static b8 begin(TEST_ASSETS* test) {
    *test = (TEST_ASSETS){0};
    if (!yname_system_init()) return false;
    filesystem_list(FOLDER, remove_entry, FOLDER);
    b8 ok = text_write(FOLDER "/assets/scenes/main.y_scene", main_text) && text_write(FOLDER "/assets/scenes/lamp.y_scene", lamp_text) &&
            text_write(FOLDER "/assets/models/crate.obj", crate_text) && text_write(FOLDER "/assets/materials/red.y_material", red_text) &&
            text_write(FOLDER "/assets/models/crate.mtl", "newmtl Wood\nKd 1 0 0\n");
    char import[1024];
    snprintf(import, sizeof(import), crate_import, "");
    ok = ok && text_write(FOLDER "/assets/models/crate.obj.import", import) && vfs_mount("cache", FOLDER "/cache", false);
    if (!ok) return false;
    test->states[0] = system_start(event_system_init, 0);
    test->states[1] = system_start(resource_system_init, &(RESOURCE_SYSTEM_CONFIG){.max_loader_count = 16, .asset_base_path = FOLDER "/assets"});
    test->states[2] = system_start(job_system_init, &(JOB_SYSTEM_CONFIG){.frame_worker_count = 1, .io_worker_count = 1});
    test->states[3] = system_start(asset_system_init, 0);
    for (u32 i = 0; i < 4; ++i) if (!test->states[i]) return false;

    EDITOR* editor = test->editor = yallocate_aligned(sizeof(EDITOR), 8, MEMORY_TAG_GAME);
    memset(editor, 0, sizeof(EDITOR));
    snprintf(editor->project.folder, sizeof(editor->project.folder), "%s", FOLDER);
    snprintf(editor->project.entry_scene_path, sizeof(editor->project.entry_scene_path), "%s", MAIN);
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
    ui_dock_init(&editor->dock);
    ui_dock_add_tab(&editor->dock, editor->dock.root, EDITOR_PANE_ASSETS);
    ui_context_create(&(UI_CONFIG){.measure_text = measure_text, .default_backend = UI_BACKEND_RENDERED}, &test->ui);
    ui_context_set_current(&test->ui);
    asset_registry_scan(resource_system_registry(), true, 0);
    editor->assets.can_change = editor->assets.can_import = true;
    return true;
}

static void end(TEST_ASSETS* test) {
    EDITOR* editor = test->editor;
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

static void frame(TEST_ASSETS* test) {
    ui_input_set(&(UI_INPUT){.delta_time = 0.016f});
    ui_begin_frame(1280.0f, 720.0f);
    editor_assets_update(test->editor);
    editor_materials_update(test->editor);
    UI_BOX* row = ui_row_begin("all");
    row->size[UI_AXIS_X] = row->size[UI_AXIS_Y] = UI_GROW(1);
    static const char* const keys[] = {"tree", "inspector", "assets"};
    for (u32 i = 0; i < 3; ++i) {
        UI_BOX* column = ui_column_begin(keys[i]);
        column->size[UI_AXIS_X] = UI_GROW(1);
        column->size[UI_AXIS_Y] = UI_GROW(1);
        if (i == 0) editor_scene_tree_pane_build(test->editor);
        else if (i == 1) editor_inspector_pane_build(test->editor);
        else panel_asset_browser_build(test->editor);
        ui_column_end();
    }
    ui_row_end();
    panel_asset_browser_dialogs_build(test->editor);
    editor_scene_io_build(test->editor);
    ui_end_frame();
}

static void work_wait(void) {
    for (u32 i = 0; i < 5; ++i) {
        asset_system_update();
        job_system_drain();
    }
}

// As if every watched file was reported.
static void changes_take(TEST_ASSETS* test) {
    EDITOR_SCENE_IO* io = &test->editor->scene_io;
    for (u32 i = 0; i < io->file_count; ++i) editor_scene_file_changed(test->editor, io->files[i].watch);
    frame(test);
}

static ENTITY_HANDLE named(const EDITOR* editor, const char* name) {
    const SCENE_TREE* tree = editor->edit.tree;
    for (ENTITY_HANDLE e = editor->edit.root; entity_handle_is_valid(e); e = scene_tree_next(tree, editor->edit.root, e)) {
        const NAME_COMP* found = yworld_get(tree->world, e, tree->name);
        if (found && strcmp(yname_string(found->name), name) == 0) return e;
    }
    return ENTITY_HANDLE_INVALID;
}

static u32 entity_count(const EDITOR* editor) {
    YWORLD_STATS stats;
    yworld_stats(editor->edit.tree->world, &stats);
    return stats.entity_count;
}

static void drag(EDITOR* editor, const char* path) {
    char** dragged = editor->assets.dragged;
    for (u32 i = 0; i < darray_length(dragged); ++i) string_free(dragged[i]);
    darray_clear(dragged);
    char* copy = string_duplicate(path);
    darray_push(editor->assets.dragged, copy);
}

static ASSET_ID id_of(const char* path) {
    ASSET_INFO info;
    return asset_registry_find(resource_system_registry(), path, "", &info) ? info.id : ASSET_ID_NONE;
}

static b8 row_is(const EDITOR* editor, u32 row, const char* path) {
    const PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    return row < darray_length(state->rows) && strcmp(state->texts + state->rows[row].path, path) == 0;
}

static u8 folders_are_shown(void) {
    TEST_ASSETS test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    frame(&test);
    expect_should_be(3, darray_length(state->rows));
    expect_to_be_true(row_is(editor, 0, "res://materials") && row_is(editor, 1, "res://models") && row_is(editor, 2, "res://scenes"));
    expect_should_be(4, darray_length(state->folders));
    // The lists are only made when something changed.
    state->file_count = 1000;
    frame(&test);
    expect_should_be(1000, state->file_count);
    panel_asset_browser_folder_open(editor, "res://scenes");
    frame(&test);
    expect_to_be_true(row_is(editor, 0, LAMP) && row_is(editor, 1, MAIN) && darray_length(state->rows) == 2);
    // Everywhere, and without big and small letters.
    snprintf(state->search, sizeof(state->search), "CRA");
    frame(&test);
    expect_to_be_true(darray_length(state->rows) == 1 && row_is(editor, 0, CRATE));
    state->search[0] = 0;
    state->filter = 1;
    state->is_grid = true;
    frame(&test);
    frame(&test);
    expect_to_be_true(darray_length(state->rows) == 2 && row_is(editor, 1, MAIN));

    // A folder that is ignored isn't there, and one that is gone isn't shown anymore.
    panel_asset_browser_folder_open(editor, "res://materials");
    expect_to_be_true(text_write("res://scenes/.yignore", "") && text_write("res://materials/.yignore", ""));
    asset_system_look(true);
    work_wait();
    frame(&test);
    expect_to_be_true(strcmp(state->folder, "res://") == 0);
    expect_to_be_true(darray_length(state->rows) == 1 && row_is(editor, 0, "res://models"));
    end(&test);
    return true;
}

static u8 open_scenes_follow_files(void) {
    TEST_ASSETS test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;
    EDITOR_SCENE_IO* io = &editor->scene_io;
    expect_to_be_true(editor_scene_open(editor, MAIN));
    expect_to_be_true(edit_rename(&editor->edit, named(editor, "Crate"), "Box"));
    expect_to_be_true(editor_scene_is_unsaved(editor));
    const ENTITY_HANDLE box = named(editor, "Box");

    // The model that it uses gets another name. The scene's file is corrected, and nobody asks about it.
    editor_assets_select(editor, CRATE);
    panel_asset_browser_rename_begin(editor);
    expect_to_be_true(strcmp(editor->asset_browser.rename_text, "crate") == 0);
    panel_asset_browser_rename_commit(editor, "chest.obj");  // With the ending, which isn't doubled.
    expect_to_be_true(filesystem_exists("res://models/chest.obj") && filesystem_exists("res://models/chest.obj.import") && !filesystem_exists(CRATE));
    expect_to_be_true(text_has(MAIN, "path = \"res://models/chest.obj\""));
    expect_to_be_true(editor_assets_is_selected(editor, "res://models/chest.obj"));
    changes_take(&test);
    expect_to_be_true(!io->is_asking_disk && editor_scene_is_unsaved(editor) && yworld_is_alive(editor->edit.tree->world, box));
    const MESH_INSTANCE_COMP* mesh = yworld_get(editor->edit.tree->world, box, editor->edit.tree->mesh_instance);
    expect_to_be_true(asset_id_equal(mesh->mesh, id_of("res://models/chest.obj")));

    // The folder that the scene itself and the one in it are in.
    editor_assets_select(editor, "res://scenes");
    panel_asset_browser_rename_begin(editor);
    panel_asset_browser_rename_commit(editor, "levels");
    expect_to_be_true(strcmp(io->path, "res://levels/main.y_scene") == 0);
    expect_to_be_true(strcmp(editor->project.entry_scene_path, "res://levels/main.y_scene") == 0);
    expect_to_be_true(strcmp(scene_instance_path(editor->edit.tree, editor->edit.root, named(editor, "Lamp")), "res://levels/lamp.y_scene") == 0);
    changes_take(&test);
    expect_to_be_true(!io->is_asking_disk && yworld_is_alive(editor->edit.tree->world, box));
    // Undo is still there, and saving goes to the new place.
    expect_to_be_true(editor_undo(editor) && !editor_scene_is_unsaved(editor) && editor_redo(editor));
    editor_request(editor, EDITOR_REQUEST_SAVE, 0);
    frame(&test);
    expect_to_be_true(!io->is_asking_disk && !editor_scene_is_unsaved(editor));
    expect_to_be_true(text_has("res://levels/main.y_scene", "name=\"Box\"") && text_has("res://levels/main.y_scene", "path = \"res://levels/lamp.y_scene\""));
    expect_to_be_false(filesystem_exists(MAIN));

    // What another program changed before is still asked about.
    expect_to_be_true(edit_rename(&editor->edit, box, "Mine"));
    expect_to_be_true(text_write("res://levels/main.y_scene", main_text));
    editor_assets_select(editor, "res://levels");
    panel_asset_browser_rename_begin(editor);
    panel_asset_browser_rename_commit(editor, "places");
    changes_take(&test);
    expect_to_be_true(io->is_asking_disk);
    io->is_asking_disk = false;

    // Names that can't be, and those that are taken.
    editor_assets_select(editor, "res://places");
    panel_asset_browser_rename_begin(editor);
    panel_asset_browser_rename_commit(editor, "a/b");
    panel_asset_browser_rename_begin(editor);
    panel_asset_browser_rename_commit(editor, "models");
    expect_to_be_true(filesystem_exists("res://places/main.y_scene") && !editor->asset_browser.is_asking_move);

    // Into another folder by dragging, and not into itself.
    drag(editor, "res://models");
    panel_asset_browser_move_dragged(editor, "res://models");
    panel_asset_browser_move_dragged(editor, "res://places");
    expect_to_be_true(filesystem_exists("res://places/models/chest.obj.import"));
    expect_to_be_true(asset_id_is_valid(id_of("res://places/models/chest.obj")));
    end(&test);
    return true;
}

static u8 import_settings_are_kept(void) {
    TEST_ASSETS test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;
    PANEL_ASSET_INSPECTOR_STATE* state = &editor->asset_inspector;
    // The parts of the model got their IDs, and a person wrote the rest again as they like it.
    ASSET_INFO part;
    char parts[128], id[64], text[1024];
    expect_to_be_true(asset_registry_find(resource_system_registry(), CRATE, "mat:Wood", &part));
    const u32 count = asset_registry_count(resource_system_registry());
    char all[512] = "";
    for (u32 i = 0; i < count; ++i) {
        ASSET_INFO info;
        if (!asset_registry_at(resource_system_registry(), i, &info) || !info.key[0]) continue;
        asset_id_to_string(info.id, id);
        snprintf(parts, sizeof(parts), strchr(info.key, '#') ? "\"%s\" = \"%s\"\n" : "%s = \"%s\"\n", info.key, id);
        strncat(all, parts, sizeof(all) - strlen(all) - 1);
    }
    snprintf(text, sizeof(text), crate_import, all);
    expect_to_be_true(text_write(CRATE ".import", text));
    asset_registry_scan(resource_system_registry(), true, 0);

    editor_assets_select(editor, CRATE);
    frame(&test);
    work_wait();
    frame(&test);
    expect_to_be_true(state->is_known && state->has_pc && state->has_quest);
    expect_to_be_true(state->pc.gpu_vertex_bytes > 0 && state->pc.gpu_vertex_bytes == state->quest.gpu_vertex_bytes);
    expect_to_be_true(strcmp(state->users[0], MAIN) == 0 && darray_length(state->users) == 1);
    expect_to_be_true(text_is(CRATE ".import", text));

    // Changed and changed back: there is nothing to write, not even in another form.
    panel_asset_inspector_setting_set(state, "scale", 2.0);
    expect_to_be_true(panel_asset_inspector_is_changed(state) && text_is(CRATE ".import", text));
    panel_asset_inspector_setting_set(state, "scale", 1.0);
    expect_to_be_false(panel_asset_inspector_is_changed(state));
    panel_asset_inspector_material_set(state, "mat:Wood", id_of(RED));
    panel_asset_inspector_revert(state);
    expect_to_be_true(panel_asset_inspector_import(editor));
    work_wait();
    frame(&test);
    expect_to_be_true(asset_system_import_state(id_of(CRATE)) == ASSET_IMPORT_DONE);
    expect_to_be_true(text_is(CRATE ".import", text));

    // Several changes wait for one import.
    const ASSET_MEMORY_FOOTPRINT before = state->pc;
    Extents3D box;
    expect_to_be_true(editor_place_box_get(editor, id_of(CRATE), &box) && box.max.x == 1.0f);
    panel_asset_inspector_setting_set(state, "scale", 3.0);
    panel_asset_inspector_setting_set(state, "separate_parts", 1.0);
    panel_asset_inspector_material_set(state, "mat:Wood", id_of(RED));
    // They wait also while something else is looked at.
    editor_assets_select(editor, RED);
    frame(&test);
    expect_to_be_true(state->type == ASSET_TYPE_MATERIAL && !panel_asset_inspector_is_changed(state));
    editor_assets_select(editor, CRATE);
    frame(&test);
    expect_to_be_true(panel_asset_inspector_setting_get(state, "scale") == 3.0);
    expect_to_be_true(panel_asset_inspector_import(editor));
    expect_to_be_true(text_has(CRATE ".import", "scale = 3.0") && text_has(CRATE ".import", "separate_parts = true") && text_has(CRATE ".import", "mat:Wood.material = @ext("));
    expect_to_be_true(text_has(CRATE ".import", all));
    work_wait();
    frame(&test);
    expect_to_be_false(panel_asset_inspector_is_changed(state));
    expect_to_be_true(asset_system_import_state(id_of(CRATE)) == ASSET_IMPORT_DONE && state->pc.gpu_vertex_bytes == before.gpu_vertex_bytes);
    editor_place_models_free(editor);
    expect_to_be_true(editor_place_box_get(editor, id_of(CRATE), &box) && box.max.x == 3.0f);
    editor_assets_select(editor, RED);
    frame(&test);
    expect_to_be_true(strcmp(state->users[0], CRATE) == 0);

    // The default needs no line.
    editor_assets_select(editor, CRATE);
    frame(&test);
    panel_asset_inspector_setting_set(state, "scale", 1.0);
    panel_asset_inspector_setting_set(state, "separate_parts", 0.0);
    panel_asset_inspector_material_set(state, "mat:Wood", ASSET_ID_NONE);
    expect_to_be_true(panel_asset_inspector_import(editor));
    expect_to_be_true(!text_has(CRATE ".import", "scale") && !text_has(CRATE ".import", "separate_parts") && !text_has(CRATE ".import", ".material"));
    expect_to_be_true(text_has(CRATE ".import", all));
    work_wait();
    end(&test);
    return true;
}

static u8 assets_are_dropped(void) {
    TEST_ASSETS test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;
    expect_to_be_true(editor_scene_open(editor, MAIN));
    SCENE_TREE* tree = editor->edit.tree;
    expect_to_be_true(asset_system_import(id_of(CRATE), false));
    work_wait();
    const u32 count = entity_count(editor);
    const ENTITY_HANDLE crate = named(editor, "Crate"), lamp = named(editor, "Lamp");

    // Into the Scene Tree, in front of another entity.
    drag(editor, LAMP);
    editor_assets_select(editor, LAMP);
    expect_to_be_true(editor_assets_drop(editor, editor->edit.root, lamp, 0, Vector3_zero()));
    expect_should_be(count + 1, entity_count(editor));
    expect_to_be_true(editor->edit.selection.count == 1 && !editor->assets.is_active);
    const HIERARCHY_COMP* links = yworld_get(tree->world, editor->edit.selection.primary, tree->hierarchy);
    expect_to_be_true(entity_handle_equals(links->next_sibling, lamp) && entity_handle_equals(links->parent, editor->edit.root));
    // One step.
    expect_to_be_true(editor_undo(editor));
    expect_should_be(count, entity_count(editor));
    expect_to_be_true(editor_redo(editor) && entity_count(editor) == count + 1 && editor_undo(editor));
    // A scene can't be in itself.
    drag(editor, MAIN);
    expect_to_be_false(editor_assets_drop(editor, editor->edit.root, ENTITY_HANDLE_INVALID, 0, Vector3_zero()));
    expect_should_be(count, entity_count(editor));

    // Into the Viewport, straight down: on the crate, which is 2 high around 1.
    scene_tree_update(tree);
    Camera camera = camera_create();
    camera_position_set(&camera, (Vector3){{{0.2f, 10.0f, 0.1f}}});
    camera_rotation_euler_set(&camera, (Vector3){{{deg_to_rad(-89.0f), 0.0f, 0.0f}}});
    camera_lens_set(&camera, deg_to_rad(60.0f), 0.05f, 1000.0f);
    const EDITOR_VIEW view = editor_view_create(&camera, (Vector2){{{800.0f, 600.0f}}});
    EDITOR_PLACE place = editor_place_find(editor, &view, (Vector2){{{400.0f, 300.0f}}}, false);
    expect_to_be_true(entity_handle_equals(place.entity, crate));
    expect_float_to_be(2.0f, place.position.y);
    expect_float_to_be(1.0f, place.normal.y);
    drag(editor, CRATE);
    expect_to_be_true(editor_assets_drop(editor, editor->edit.root, ENTITY_HANDLE_INVALID, &place, Vector3_zero()));
    const TRANSFORM_COMP* transform = yworld_get(tree->world, editor->edit.selection.primary, tree->transform);
    // On it and not in it.
    expect_float_to_be(3.0f, transform->position.y);
    expect_float_to_be(0.2f, transform->position.x);
    expect_to_be_true(editor_undo(editor) && entity_count(editor) == count);
    // At a wall it stands before it, if there is room.
    const Extents3D box = {.min = {{{-1.0f, -1.0f, -1.0f}}}, .max = {{{1.0f, 1.0f, 1.0f}}}};
    EDITOR_PLACE wall = {.position = {{{0.0f, 1.0f, -5.0f}}}, .normal = {{{0.0f, 0.0f, 1.0f}}}, .room = 5.0f};
    expect_float_to_be(-4.0f, editor_place_stand(&wall, &box).z);
    wall.room = 0.5f;
    expect_float_to_be(-5.0f, editor_place_stand(&wall, &box).z);
    // Shift+A: a new box stands on the crate, a lamp is above it. One step each.
    expect_to_be_true(entity_handle_is_valid(panel_viewport_create(editor, EDIT_PRESET_MESH, &place)));
    transform = yworld_get(tree->world, editor->edit.selection.primary, tree->transform);
    expect_float_to_be(0.2f, transform->position.x);
    expect_to_be_true(transform->position.y > 2.4f && transform->position.y <= 3.0f);
    expect_to_be_true(entity_handle_is_valid(panel_viewport_create(editor, EDIT_PRESET_POINT_LIGHT, &place)));
    transform = yworld_get(tree->world, editor->edit.selection.primary, tree->transform);
    expect_float_to_be(3.0f, transform->position.y);
    expect_should_be(count + 2, entity_count(editor));
    expect_to_be_true(editor_undo(editor) && editor_undo(editor) && entity_count(editor) == count);
    // Beside it is the ground, in steps of half a unit.
    place = editor_place_find(editor, &view, (Vector2){{{690.0f, 300.0f}}}, true);
    expect_to_be_false(entity_handle_is_valid(place.entity));
    expect_float_to_be(0.0f, place.position.y);
    expect_to_be_true(place.position.x > 1.0f && place.position.x * 2.0f == (f32)(i32)(place.position.x * 2.0f));

    // A material goes on what was hit.
    drag(editor, RED);
    place.entity = crate;
    expect_to_be_true(editor_assets_drop(editor, editor->edit.root, ENTITY_HANDLE_INVALID, &place, Vector3_zero()));
    const MESH_INSTANCE_COMP* mesh = yworld_get(tree->world, crate, tree->mesh_instance);
    expect_to_be_true(asset_id_equal(mesh->material_override, id_of(RED)));
    expect_to_be_true(editor_undo(editor));
    mesh = yworld_get(tree->world, crate, tree->mesh_instance);
    expect_to_be_false(asset_id_is_valid(mesh->material_override));
    place.entity = ENTITY_HANDLE_INVALID;
    expect_to_be_false(editor_assets_drop(editor, editor->edit.root, ENTITY_HANDLE_INVALID, &place, Vector3_zero()));
    expect_to_be_false(editor_scene_is_unsaved(editor));
    end(&test);
    return true;
}

// The roughness that the engine reads for the red material now, or -1.
static f32 roughness_loaded(const char* path) {
    RESOURCE resource = {0};
    if (!resource_system_load(path, RESOURCE_TYPE_MATERIAL, 0, &resource)) return -1.0f;
    const f32 roughness = ((const MATERIAL_CONFIG*)resource.data)->roughness;
    resource_system_unload(&resource);
    return roughness;
}

static b8 roughness_set(EDITOR* editor, ASSET_ID id, f32 roughness) {
    return editor_material_numbers_set(editor, id, "roughness", &roughness, 1, "Roughness");
}

static u8 materials_are_edited(void) {
    TEST_ASSETS test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;
    expect_to_be_true(editor_scene_open(editor, MAIN));
    const ASSET_ID red = id_of(RED);
    expect_to_be_true(editor_material_get(editor, red) != 0 && !editor_material_get(editor, id_of(MAIN)));
    expect_to_be_true(!editor_is_unsaved(editor) && roughness_loaded(RED) == 1.0f);

    // It is there at once, but not in the file.
    expect_to_be_true(roughness_set(editor, red, 0.5f) && !roughness_set(editor, red, 0.5f));
    expect_to_be_true(editor_is_unsaved(editor) && roughness_loaded(RED) == 0.5f && text_is(RED, red_text));
    expect_to_be_true(editor_undo(editor) && !editor_is_unsaved(editor) && roughness_loaded(RED) == 1.0f);
    expect_to_be_true(editor_redo(editor) && roughness_loaded(RED) == 0.5f);
    // Dragging is one step.
    yundo_group_begin(editor->edit.journal, "Roughness");
    for (u32 i = 1; i < 5; ++i) roughness_set(editor, red, 0.5f + 0.1f * (f32)i);
    yundo_group_end(editor->edit.journal);
    expect_to_be_true(roughness_loaded(RED) > 0.89f && editor_undo(editor) && roughness_loaded(RED) == 0.5f);

    // It is saved together with the scene.
    editor_request(editor, EDITOR_REQUEST_SAVE, 0);
    frame(&test);
    expect_to_be_true(text_has(RED, "roughness = 0.5\n") && text_has(RED, "type = \"PBR\"") && !editor_is_unsaved(editor) && roughness_loaded(RED) == 0.5f);
    expect_to_be_true(editor_undo(editor) && editor_is_unsaved(editor) && roughness_loaded(RED) == 1.0f);
    editor_request(editor, EDITOR_REQUEST_QUIT, 0);
    frame(&test);
    expect_to_be_true(editor->scene_io.is_asking);
    editor->scene_io.is_asking = false;
    editor->scene_io.request = EDITOR_REQUEST_NONE;
    editor_materials_forget_changes(editor);
    expect_to_be_true(!editor_materials_are_unsaved(editor) && roughness_loaded(RED) == 0.5f);
    // Another scene has another journal.
    expect_to_be_true(editor_scene_open(editor, LAMP) && roughness_set(editor, red, 0.25f) && editor_undo(editor) && roughness_loaded(RED) == 0.5f);

    // A new one, and what the Inspector shows of it.
    panel_asset_browser_folder_open(editor, "res://materials");
    expect_to_be_true(panel_asset_browser_material_new(editor));
    const char* path = editor_assets_shown_get(editor);
    expect_to_be_true(path && strcmp(path, "res://materials/new_material.y_material") == 0);
    const ASSET_ID made = id_of(path);
    expect_to_be_true(asset_id_is_valid(made) && editor_material_get(editor, made));
    for (u32 i = 0; i < 3; ++i) frame(&test);
    expect_to_be_true(editor_material_text_set(editor, made, "light", "toon", "Look") && editor_material_switch_set(editor, made, "double_sided", true, "Both Sides"));
    for (u32 i = 0; i < 3; ++i) frame(&test);
    expect_to_be_true(editor_material_save(editor, made) && text_has("res://materials/new_material.y_material", "light = \"toon\"") && !editor_materials_are_unsaved(editor));
    expect_to_be_true(editor_material_value_remove(editor, made, "light", "Look") && editor_materials_are_unsaved(editor));
    expect_to_be_true(editor_material_revert(editor, made) && !editor_materials_are_unsaved(editor) && editor_undo(editor) && editor_materials_are_unsaved(editor));
    end(&test);
    return true;
}

static u8 materials_change_outside(void) {
    TEST_ASSETS test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;
    expect_to_be_true(editor_scene_open(editor, MAIN));
    const ASSET_ID red = id_of(RED);
    expect_to_be_true(editor_material_get(editor, red) != 0);
    static const char head[] = "!version = 1\nid = \"21111111-0000-4000-8000-000000000004\"\n";
    char text[512];
    snprintf(text, sizeof(text), "%s# by hand\nroughness = 0.125\n", head);
    expect_to_be_true(text_write(RED, text));
    EDITOR_MATERIAL* material = editor_material_get(editor, red);
    expect_to_be_true(ytext_get_f64(ytext_root(material->values), "roughness", 0.0) == 0.125 && !editor_material_is_unsaved(material));
    // Here and there: what is here stays until somebody decides.
    expect_to_be_true(roughness_set(editor, red, 0.75f));
    snprintf(text, sizeof(text), "%smetallic = 0.5\nroughness = 0.375\n", head);
    expect_to_be_true(text_write(RED, text));
    material = editor_material_get(editor, red);
    expect_to_be_true(material->is_changed_outside && roughness_loaded(RED) == 0.75f);
    expect_to_be_true(editor_material_revert(editor, red) && roughness_loaded(RED) == 0.375f && !material->is_changed_outside && !editor_materials_are_unsaved(editor));

    // Changes go along with a file that moves.
    expect_to_be_true(roughness_set(editor, red, 0.25f));
    static const char moved[] = "res://materials/old/brick.y_material";
    expect_to_be_true(filesystem_create_parent_folders(moved) && editor_assets_move(editor, &(ASSET_MOVE){RED, moved}, 1));
    frame(&test);
    expect_to_be_true(roughness_loaded(moved) == 0.25f && editor_materials_save(editor) && text_has(moved, "roughness = 0.25") && !filesystem_exists(RED));

    // With a shader of its own, it has only the values of that one.
    static const char shader_text[] = "struct material_values {\n    tint: vec4f,  // @color @default(0.1, 0.3, 0.4, 1)\n    wave_speed: f32,  // @range(0, 4) @default(1)\n};\n// @texture ripples: normal\n"
                                      "fn fragment(in: surface_input, m: material_values, s: ptr<function, surface>) {\n    (*s).albedo = m.tint.rgb;\n}\n";
    expect_to_be_true(text_write("res://shaders/water.y_shader.wgsl", shader_text) && asset_registry_scan(resource_system_registry(), true, 0));
    const ASSET_ID water = id_of("res://shaders/water.y_shader.wgsl");
    expect_to_be_true(asset_id_is_valid(water) && editor_material_asset_set(editor, red, "shader", water, "Shader"));
    material = editor_material_get(editor, red);
    expect_to_be_true(material->shader_info && material->shader_info->value_count == 2 && !ytext_get(ytext_root(material->values), "roughness"));
    expect_to_be_true(editor_material_numbers_set(editor, red, "tint", (f32[4]){1.0f, 0.0f, 0.0f, 1.0f}, 4, "Tint"));
    editor_assets_select(editor, moved);
    for (u32 i = 0; i < 3; ++i) frame(&test);
    expect_to_be_true(asset_id_equal(editor_material_asset_get(material, "shader"), water) && editor_materials_save(editor) && text_has(moved, "[ext_resource]"));
    expect_to_be_true(editor_material_asset_set(editor, red, "shader", ASSET_ID_NONE, "Shader") && !material->shader[0] && !ytext_get(ytext_root(material->values), "tint"));
    expect_to_be_true(editor_materials_save(editor) && !text_has(moved, "[ext_resource]"));
    expect_to_be_true(editor_undo(editor) && material->shader_info && ytext_get(ytext_root(material->values), "tint"));
    // Without a file there is nothing to edit, and nothing is left behind.
    const char* const paths[] = {moved};
    expect_to_be_true(editor_assets_remove(editor, paths, 1, false));
    frame(&test);
    expect_to_be_true(!editor_materials_are_unsaved(editor) && !editor_material_get(editor, red) && !editor_undo(editor) && !editor_material_get(editor, red));
    end(&test);
    return true;
}

static u8 twins_get_own_ids(void) {
    TEST_ASSETS test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    expect_to_be_true(editor_scene_open(editor, MAIN));
    const ASSET_ID crate = id_of(CRATE), lamp = id_of(LAMP);
    // Copied by another program, a model and a scene.
    u64 size = 0;
    char* import = filesystem_read_file(CRATE ".import", &size);
    platform_sleep(20);
    expect_to_be_true(text_write("res://models/a crate.obj", crate_text) && text_write("res://models/a crate.obj.import", import) && text_write("res://scenes/lamp copy.y_scene", lamp_text));
    yfree(import);
    asset_system_look(true);
    work_wait();
    panel_asset_browser_folder_open(editor, "res://models");
    frame(&test);
    expect_to_be_true(state->conflict_count > 1 && darray_length(state->rows) == 2);
    panel_asset_browser_twins_ask(editor);
    // Files, not each of their parts. The newer ones are the copies.
    expect_should_be(2, darray_length(state->twins));
    frame(&test);
    panel_asset_browser_twins_fix(editor);
    frame(&test);
    expect_should_be(0, state->conflict_count);
    expect_to_be_true(asset_id_equal(crate, id_of(CRATE)) && asset_id_equal(lamp, id_of(LAMP)));
    const ASSET_ID other = id_of("res://models/a crate.obj");
    expect_to_be_true(asset_id_is_valid(other) && !asset_id_equal(other, crate) && asset_id_is_valid(id_of("res://scenes/lamp copy.y_scene")));

    // What uses them is said before they are deleted.
    panel_asset_browser_folder_new(editor);
    expect_to_be_true(filesystem_exists("res://models/New Folder") && editor->asset_browser.rename_path[0]);
    panel_asset_browser_rename_commit(editor, "old");
    expect_to_be_true(filesystem_exists("res://models/old"));
    editor_assets_select(editor, CRATE);
    editor_assets_select_add(editor, "res://models/old");
    panel_asset_browser_delete_ask(editor);
    expect_to_be_true(state->is_asking_delete && darray_length(state->delete_users) == 1 && strstr(state->delete_users[0], "scenes/main.y_scene"));
    frame(&test);
    // Not into the trash of who runs the tests.
    expect_to_be_true(editor_assets_remove(editor, (const char* const*)state->delete_paths, (u32)darray_length(state->delete_paths), false));
    state->is_asking_delete = false;
    frame(&test);
    expect_to_be_true(!filesystem_exists(CRATE) && !filesystem_exists(CRATE ".import") && !filesystem_exists("res://models/old"));
    expect_to_be_true(darray_length(state->rows) == 1 && !asset_id_is_valid(id_of(CRATE)));
    end(&test);
    return true;
}

// A box whose upper side is another material.
static b8 house_write(void) {
    static const char text[] =
        "mtllib house.mtl\nv -1 -1 -1\nv 1 -1 -1\nv 1 1 -1\nv -1 1 -1\nv -1 -1 1\nv 1 -1 1\nv 1 1 1\nv -1 1 1\nusemtl Stone\n"
        "f 1 3 2\nf 1 4 3\nf 5 6 7\nf 5 7 8\nf 1 2 6\nf 1 6 5\nf 1 5 8\nf 1 8 4\nf 2 3 7\nf 2 7 6\nusemtl Roof\nf 4 7 3\nf 4 8 7\n";
    if (!text_write(HOUSE, text) || !text_write("res://models/house.mtl", "newmtl Stone\nKd 1 1 1\nnewmtl Roof\nKd 1 0 0\n")) return false;
    asset_registry_scan(resource_system_registry(), true, 0);
    return asset_system_import(id_of(HOUSE), false);
}

static u8 parts_get_materials(void) {
    TEST_ASSETS test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;
    expect_to_be_true(editor_scene_open(editor, MAIN) && house_write());
    work_wait();
    SCENE_TREE* tree = editor->edit.tree;
    const ENTITY_HANDLE crate = named(editor, "Crate");
    const yname roof = yname_create("mat:Roof"), stone = yname_create("mat:Stone");
    ((MESH_INSTANCE_COMP*)yworld_get(tree->world, crate, tree->mesh_instance))->mesh = id_of(HOUSE);
    scene_tree_update(tree);
    const EDIT_MATERIAL_SLOT* slots;
    expect_should_be(2, edit_materials_slots(&editor->edit, id_of(HOUSE), &slots));
    expect_to_be_true(slots[0].slot == roof && strcmp(slots[1].name, "Stone") == 0);
    expect_should_be(1, edit_materials_slots(&editor->edit, id_of(CRATE), &slots));
    expect_should_be(0, edit_materials_slots(&editor->edit, SCENE_BOX_MESH, &slots));

    // From above it is the roof, from below the stone.
    Camera camera = camera_create();
    camera_position_set(&camera, (Vector3){{{0.2f, 10.0f, 0.1f}}});
    camera_rotation_euler_set(&camera, (Vector3){{{deg_to_rad(-89.0f), 0.0f, 0.0f}}});
    camera_lens_set(&camera, deg_to_rad(60.0f), 0.05f, 1000.0f);
    EDITOR_VIEW view = editor_view_create(&camera, (Vector2){{{800.0f, 600.0f}}});
    EDITOR_PLACE place = editor_place_find(editor, &view, (Vector2){{{400.0f, 300.0f}}}, false);
    expect_to_be_true(entity_handle_equals(place.entity, crate) && editor_place_slot(editor, &place) == roof);
    drag(editor, RED);
    expect_to_be_true(editor_assets_drop(editor, editor->edit.root, ENTITY_HANDLE_INVALID, &place, Vector3_zero()));
    expect_to_be_true(asset_id_equal(edit_materials_get(&editor->edit, crate, roof), id_of(RED)) && !asset_id_is_valid(edit_materials_get(&editor->edit, crate, stone)));
    expect_to_be_false(asset_id_is_valid(((const MESH_INSTANCE_COMP*)yworld_get(tree->world, crate, tree->mesh_instance))->material_override));
    camera_position_set(&camera, (Vector3){{{0.2f, -10.0f, 0.1f}}});
    camera_rotation_euler_set(&camera, (Vector3){{{deg_to_rad(89.0f), 0.0f, 0.0f}}});
    view = editor_view_create(&camera, (Vector2){{{800.0f, 600.0f}}});
    place = editor_place_find(editor, &view, (Vector2){{{400.0f, 300.0f}}}, false);
    expect_to_be_true(editor_place_slot(editor, &place) == stone);
    expect_to_be_true(edit_materials_set(&editor->edit, crate, stone, id_of(RED)));
    expect_should_be(2, ((const MESH_MATERIALS_COMP*)yworld_get(tree->world, crate, tree->mesh_materials))->slots.count);
    // Each is one step, and the last one takes the component along.
    expect_to_be_true(editor_undo(editor) && editor_undo(editor) && !yworld_has(tree->world, crate, tree->mesh_materials));
    expect_to_be_true(editor_redo(editor) && editor_redo(editor));
    expect_to_be_true(edit_materials_set(&editor->edit, crate, roof, ASSET_ID_NONE) && asset_id_is_valid(edit_materials_get(&editor->edit, crate, stone)));
    expect_to_be_true(edit_materials_set(&editor->edit, crate, stone, ASSET_ID_NONE) && !yworld_has(tree->world, crate, tree->mesh_materials));
    expect_to_be_true(editor_undo(editor));

    // It is in the file, and nothing that is only for showing.
    expect_to_be_true(editor_scene_save(editor) && text_has(MAIN, "MeshMaterials = { slots = [{ material = @ext(") && text_has(MAIN, "slot = \"mat:Stone\"") && !text_has(MAIN, "Render"));
    // The Inspector shows it with the mesh.
    edit_selection_set(&editor->edit, crate);
    frame(&test);
    frame(&test);

    // All of it.
    drag(editor, RED);
    expect_to_be_true(editor_assets_drop(editor, crate, ENTITY_HANDLE_INVALID, 0, Vector3_zero()));
    expect_to_be_true(!yworld_has(tree->world, crate, tree->mesh_materials) && asset_id_equal(((const MESH_INSTANCE_COMP*)yworld_get(tree->world, crate, tree->mesh_instance))->material_override, id_of(RED)));
    expect_to_be_true(editor_undo(editor) && asset_id_is_valid(edit_materials_get(&editor->edit, crate, stone)));
    end(&test);
    return true;
}

// The fox, whose Walk is 0.708 s long.
static u8 animations_are_shown(void) {
    TEST_ASSETS test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;
    PANEL_ASSET_INSPECTOR_STATE* state = &editor->asset_inspector;
    u64 size = 0;
    void* bytes = filesystem_read_file("assets/models/Fox.glb", &size);
    expect_to_be_true(bytes && filesystem_write_file("res://models/fox.glb", bytes, size) && editor_scene_open(editor, MAIN) && asset_registry_scan(resource_system_registry(), true, 0));
    yfree(bytes);
    model_system_init();
    SCENE_TREE* tree = editor->edit.tree;
    const ENTITY_HANDLE crate = named(editor, "Crate");
    const char* const* names;
    expect_should_be(0, edit_clips(&editor->edit, id_of(CRATE), &names));
    edit_selection_set(&editor->edit, crate);
    yworld_add(tree->world, crate, tree->animator, 0);
    frame(&test);
    expect_to_be_false(editor_animation_is_shown(editor, crate));
    ((MESH_INSTANCE_COMP*)yworld_get(tree->world, crate, tree->mesh_instance))->mesh = id_of("res://models/fox.glb");
    scene_tree_update(tree);
    expect_should_be(3, edit_clips(&editor->edit, id_of("res://models/fox.glb"), &names));
    expect_to_be_true(strcmp(names[0], "Run") == 0 && strcmp(names[2], "Walk") == 0);
    frame(&test);

    // It plays, and nothing of it is a change of the scene.
    ANIMATOR_COMP* animator = yworld_get(tree->world, crate, tree->animator);
    animator->clip = yname_create("Walk");
    expect_to_be_true(editor_animation_can_show(editor) && editor_animation_show(editor, crate));
    editor_animation_step(editor, 0.0f);
    work_wait();
    editor_animation_step(editor, 0.1f);
    SCENE_ANIMATION_STATE now;
    expect_to_be_true(scene_animation_state_get(editor->animation.scene, crate, &now) && now.clip == yname_hash("Walk") && yabs(now.time - 0.1f) < 0.001f);
    frame(&test);
    // Another clip and no loop, as the component says.
    animator->clip = yname_create("Run");
    editor_animation_step(editor, 0.0f);
    editor_animation_step(editor, 0.1f);
    animator->is_looping = false;
    editor_animation_step(editor, 0.1f);
    expect_to_be_true(scene_animation_state_get(editor->animation.scene, crate, &now) && now.clip == yname_hash("Run") && yabs(now.time - 0.2f) < 0.001f && !now.is_looping);
    editor_animation_step(editor, 5.0f);
    expect_to_be_true(scene_animation_has_ended(editor->animation.scene, crate) && editor_animation_is_shown(editor, crate));
    frame(&test);
    // One that isn't there can still be seen in the list.
    animator->clip = yname_create("Fly");
    frame(&test);
    editor_animation_step(editor, 0.1f);
    expect_to_be_false(editor_animation_is_shown(editor, crate));
    // It ends with the selection, and with its entity.
    animator->clip = YNAME_NONE;
    expect_to_be_true(editor_animation_show(editor, crate));
    edit_selection_clear(&editor->edit);
    editor_animation_step(editor, 0.1f);
    expect_to_be_true(!editor_animation_is_shown(editor, crate) && !scene_animation_is_playing(editor->animation.scene, crate, 0));
    edit_selection_set(&editor->edit, crate);
    expect_to_be_true(editor_animation_show(editor, crate) && scene_undo_component_remove(editor->edit.undo, crate, tree->animator));
    editor_animation_step(editor, 0.1f);
    expect_to_be_true(!editor_animation_is_shown(editor, crate) && editor_undo(editor) && yworld_has(tree->world, crate, tree->animator));

    // Events wait for the import too.
    editor_assets_select(editor, "res://models/fox.glb");
    frame(&test);
    frame(&test);
    ANIMATION_EVENT events[ASSET_EVENTS_MAX] = {{.time = 0.5f, .volume = 1.0f, .name = "right"}, {.time = 0.1f, .volume = 0.5f, .name = "left"}};
    expect_should_be(0, panel_asset_inspector_events_get(state, "anim:Walk", events + 2));
    panel_asset_inspector_events_set(state, "anim:Walk", events, 2);
    state->open_animation = yname_hash("anim:Walk");
    frame(&test);
    frame(&test);
    expect_to_be_true(panel_asset_inspector_is_changed(state) && !text_has("res://models/fox.glb.import", "events"));
    panel_asset_inspector_events_set(state, "anim:Walk", 0, 0);
    expect_to_be_false(panel_asset_inspector_is_changed(state));
    panel_asset_inspector_events_set(state, "anim:Walk", events, 2);
    expect_to_be_true(panel_asset_inspector_import(editor) && !panel_asset_inspector_is_changed(state));
    work_wait();
    frame(&test);
    expect_to_be_true(text_has("res://models/fox.glb.import", "anim:Walk.events = [{ "));
    expect_to_be_true(panel_asset_inspector_events_get(state, "anim:Walk", events + 2) == 2 && strcmp(events[2].name, "left") == 0 && events[2].volume == 0.5f);
    panel_asset_inspector_events_set(state, "anim:Walk", 0, 0);
    expect_to_be_true(panel_asset_inspector_import(editor) && !text_has("res://models/fox.glb.import", "events"));
    work_wait();
    end(&test);
    return true;
}

static u8 drags_are_shown(void) {
    TEST_ASSETS test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;
    EDITOR_PREVIEW* preview = &editor->preview;
    expect_to_be_true(editor_scene_open(editor, MAIN) && asset_system_import(id_of(CRATE), false));
    work_wait();
    const u32 count = entity_count(editor);
    // A scene, a material that has no place, and a model. The two are beside each other as they will be.
    drag(editor, LAMP);
    editor_assets_select(editor, LAMP);
    char* others[] = {string_duplicate(RED), string_duplicate(CRATE)};
    for (u32 i = 0; i < 2; ++i) darray_push(editor->assets.dragged, others[i]);
    editor->assets.is_dragging = editor->assets.has_place = true;
    editor->assets.place = (EDITOR_PLACE){.position = {{{3.0f, 0.0f, 2.0f}}}, .normal = {{{0.0f, 1.0f, 0.0f}}}, .room = 10.0f};
    editor->assets.sideways = (Vector3){{{1.0f, 0.0f, 0.0f}}};
    editor_preview_update(editor);
    expect_to_be_true(preview->tree && !preview->is_hidden && darray_length(preview->roots) == 3 && !entity_handle_is_valid(preview->roots[1]));
    expect_to_be_true(darray_length(preview->meshes) == 1 && darray_length(preview->lamps) == 1);
    SCENE_TREE* tree = preview->tree;
    const Vector3 lamp = ((const TRANSFORM_COMP*)yworld_get(tree->world, preview->roots[0], tree->transform))->position;
    const Vector3 crate = ((const TRANSFORM_COMP*)yworld_get(tree->world, preview->roots[2], tree->transform))->position;
    expect_to_be_true(lamp.x == 3.0f && crate.y == 1.0f && crate.x > 4.0f);
    // The scene knows nothing of it.
    expect_to_be_true(entity_count(editor) == count && !editor_scene_is_unsaved(editor));
    // Outside of the Viewport it is dark, and still there.
    editor->assets.has_place = false;
    editor_preview_update(editor);
    const POINT_LIGHT_COMP* light = yworld_get(tree->world, preview->lamps[0].entity, tree->point_light);
    expect_to_be_true(preview->tree == tree && light->color.r == 0.0f && ((const MESH_INSTANCE_COMP*)yworld_get(tree->world, preview->meshes[0], tree->mesh_instance))->is_hidden);
    editor->assets.has_place = true;
    editor_preview_update(editor);
    light = yworld_get(tree->world, preview->lamps[0].entity, tree->point_light);
    expect_to_be_true(light->color.r > 0.0f && !((const MESH_INSTANCE_COMP*)yworld_get(tree->world, preview->meshes[0], tree->mesh_instance))->is_hidden);
    // Dropped, it is where it was shown.
    expect_to_be_true(editor_assets_drop(editor, editor->edit.root, ENTITY_HANDLE_INVALID, &editor->assets.place, editor->assets.sideways) || entity_count(editor) == count + 2);
    const TRANSFORM_COMP* dropped = yworld_get(editor->edit.tree->world, editor->edit.selection.primary, editor->edit.tree->transform);
    expect_to_be_true(Vector3_compare(dropped->position, crate, 0.0001f));
    editor->assets.is_dragging = editor->assets.has_place = false;
    for (u32 i = 0; i < 4; ++i) editor_preview_update(editor);
    expect_to_be_true(!preview->tree && !preview->roots);
    // Still there when the scene is opened again.
    const u32 dropped_count = entity_count(editor);
    expect_to_be_true(editor_scene_save(editor) && editor_scene_open(editor, LAMP) && editor_scene_open(editor, MAIN) && entity_count(editor) == dropped_count);
    const ENTITY_HANDLE again = named(editor, "crate");
    const MESH_INSTANCE_COMP* mesh = entity_handle_is_valid(again) ? yworld_get(editor->edit.tree->world, again, editor->edit.tree->mesh_instance) : 0;
    expect_to_be_true(mesh && asset_id_equal(mesh->mesh, id_of(CRATE)));
    // Another scene in the middle of it.
    editor->assets.is_dragging = editor->assets.has_place = true;
    editor_preview_material(editor, named(editor, "Crate"), YNAME_NONE, id_of(RED));
    editor_preview_update(editor);
    expect_to_be_true(preview->tree && entity_handle_is_valid(preview->shown.entity) && editor_scene_open(editor, LAMP) && !preview->tree && !entity_handle_is_valid(preview->shown.entity));
    end(&test);
    return true;
}

static const char* name_at(const EDITOR* editor, ENTITY_HANDLE entity) {
    const NAME_COMP* name = yworld_get(editor->edit.tree->world, entity, editor->edit.tree->name);
    return name ? yname_string(name->name) : "";
}

static b8 order_is(const EDITOR* editor, ENTITY_HANDLE parent, const char* expected) {
    char names[512] = "";
    const SCENE_TREE* tree = editor->edit.tree;
    const HIERARCHY_COMP* links = yworld_get(tree->world, parent, tree->hierarchy);
    for (ENTITY_HANDLE entity = links ? links->first_child : ENTITY_HANDLE_INVALID; entity_handle_is_valid(entity);
         entity = ((const HIERARCHY_COMP*)yworld_get(tree->world, entity, tree->hierarchy))->next_sibling) {
        const u64 length = strlen(names);
        snprintf(names + length, sizeof(names) - length, "%s%s", length ? "," : "", name_at(editor, entity));
    }
    if (strcmp(names, expected) == 0) return true;
    PRINT_ERROR("The order is %s, and not %s.", names, expected);
    return false;
}

static u8 entities_are_copied(void) {
    TEST_ASSETS test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;
    expect_to_be_true(editor_scene_open(editor, MAIN) && !editor_can_copy(editor) && !editor_can_paste(editor) && !editor_can_duplicate(editor));
    const ENTITY_HANDLE root = editor->edit.root;
    // Each right behind the first one, with names that are free.
    edit_selection_set(&editor->edit, named(editor, "Crate"));
    edit_selection_add(&editor->edit, named(editor, "Lamp"));
    expect_to_be_true(editor_duplicate(editor) && order_is(editor, root, "Lamp,Lamp 2,Crate,Crate 2"));
    expect_to_be_true(editor->edit.selection.count == 2 && strcmp(name_at(editor, editor->edit.selection.entities[1]), "Crate 2") == 0);
    expect_to_be_true(editor_duplicate(editor) && order_is(editor, root, "Lamp,Lamp 2,Lamp 3,Crate,Crate 2,Crate 3"));
    expect_to_be_true(editor_undo(editor) && editor_undo(editor) && order_is(editor, root, "Lamp,Crate") && !editor_scene_is_unsaved(editor));
    expect_to_be_true(editor_redo(editor) && order_is(editor, root, "Lamp,Lamp 2,Crate,Crate 2") && editor_undo(editor));
    // The scene itself has no place for a second one. What is selected below it has.
    edit_selection_set(&editor->edit, root);
    expect_to_be_true(!editor_can_duplicate(editor) && !editor_can_cut(editor) && editor_can_copy(editor));
    edit_selection_add(&editor->edit, named(editor, "Lamp"));
    expect_to_be_true(editor_duplicate(editor) && order_is(editor, root, "Lamp,Lamp 2,Crate") && editor_undo(editor));

    // Cut has its own step, and the name is free again.
    edit_selection_set(&editor->edit, named(editor, "Lamp"));
    expect_to_be_true(editor_cut(editor) && order_is(editor, root, "Crate") && strcmp(yundo_undo_label(editor->edit.journal), "Cut") == 0);
    expect_to_be_true(editor_paste(editor) && order_is(editor, root, "Crate,Lamp"));
    // Below another one.
    expect_to_be_true(edit_paste_below(&editor->edit, named(editor, "Crate")) && order_is(editor, named(editor, "Crate"), "Lamp"));
    // Beside what is selected.
    edit_selection_set(&editor->edit, named(editor, "Crate"));
    expect_to_be_true(editor_paste(editor) && order_is(editor, root, "Crate,Lamp 2,Lamp"));
    expect_to_be_true(editor_undo(editor) && editor_undo(editor) && editor_undo(editor) && editor_undo(editor) && order_is(editor, root, "Lamp,Crate"));

    // Into another scene. There the lamp would be in itself, but not the crate.
    edit_selection_set(&editor->edit, named(editor, "Lamp"));
    expect_to_be_true(editor_copy(editor) && editor_scene_open(editor, LAMP));
    expect_to_be_false(editor_paste(editor));
    expect_to_be_true(entity_count(editor) == 1 && !editor_scene_is_unsaved(editor));
    expect_to_be_true(editor_scene_open(editor, MAIN));
    edit_selection_set(&editor->edit, named(editor, "Crate"));
    expect_to_be_true(editor_copy(editor) && editor_scene_open(editor, LAMP) && editor_paste(editor));
    expect_to_be_true(order_is(editor, editor->edit.root, "Crate") && editor_scene_save(editor) && text_has(LAMP, "crate.obj"));

    // In a running game a scene has no first entity that belongs to the editor, and can be there twice.
    const ENTITY_HANDLE first = editor->edit.root;
    char second_name[64];
    snprintf(second_name, sizeof(second_name), "%s 2", name_at(editor, first));
    editor->edit.root = ENTITY_HANDLE_INVALID;
    editor->edit.is_document = false;
    edit_selection_set(&editor->edit, first);
    expect_to_be_true(editor_duplicate(editor) && entity_count(editor) == 4 && strcmp(name_at(editor, editor->edit.selection.entities[0]), second_name) == 0);
    expect_to_be_true(editor_undo(editor) && entity_count(editor) == 2);
    editor->edit.root = first;
    editor->edit.is_document = true;
    end(&test);
    return true;
}

static u8 files_are_copied(void) {
    TEST_ASSETS test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    panel_asset_browser_reset(state);
    editor_assets_select(editor, RED);
    expect_to_be_true(editor_can_copy(editor) && !editor_can_cut(editor) && editor_duplicate(editor));
    expect_to_be_true(editor_assets_is_selected(editor, "res://materials/red 2.y_material") && strcmp(state->folder, "res://materials") == 0);
    expect_to_be_true(editor_duplicate(editor) && editor_assets_is_selected(editor, "res://materials/red 3.y_material"));
    expect_to_be_false(asset_id_equal(id_of(RED), id_of("res://materials/red 2.y_material")));
    // Into another folder, twice, and a model with its .mtl file.
    editor_assets_select(editor, RED);
    editor_assets_select_add(editor, CRATE);
    expect_to_be_true(editor_copy(editor));
    editor_assets_select_clear(editor);
    panel_asset_browser_folder_open(editor, "res://scenes");
    expect_to_be_true(editor_paste(editor) && filesystem_exists("res://scenes/red.y_material") && filesystem_exists("res://scenes/crate.mtl"));
    expect_to_be_true(editor_paste(editor) && filesystem_exists("res://scenes/red 2.y_material") && filesystem_exists("res://scenes/crate 2.obj") && !filesystem_exists("res://scenes/crate 2.mtl"));
    expect_to_be_true(filesystem_exists(CRATE) && editor_assets_selected_count(editor) == 2);
    ASSET_CONFLICT conflict;
    expect_to_be_false(asset_registry_conflict_at(resource_system_registry(), 0, &conflict));
    // A folder, and not into itself.
    editor_assets_select(editor, "res://materials");
    expect_to_be_true(editor_duplicate(editor) && filesystem_exists("res://materials 2/red 3.y_material") && editor_copy(editor));
    panel_asset_browser_folder_open(editor, "res://materials 2");
    expect_to_be_false(editor_paste(editor));
    // What was copied last counts, and it knows where the files went.
    editor_assets_select(editor, RED);
    expect_to_be_true(editor_copy(editor) && editor_assets_move(editor, &(ASSET_MOVE){RED, "res://red.y_material"}, 1));
    panel_asset_browser_folder_open(editor, "res://models");
    expect_to_be_true(editor_paste(editor) && filesystem_exists("res://models/red.y_material"));
    end(&test);
    return true;
}

static const ASSET_FOLDER_ROW* tree_row(const EDITOR* editor, E_ASSET_FOLDER_ROW kind, const char* path) {
    const PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    for (u32 i = 0; i < darray_length(state->folders); ++i) if (state->folders[i].kind == kind && strcmp(state->texts + state->folders[i].path, path) == 0) return &state->folders[i];
    return 0;
}

static u8 places_are_kept(void) {
    TEST_ASSETS test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    ASSET_BROWSER_PLACES* places = &state->places;
    frame(&test);
    // What people type and paste.
    char path[VFS_PATH_MAX], real[VFS_PATH_MAX];
    b8 is_folder;
    static const char* const folders[] = {"models", "/models/", "res://models", "res://models/", " res://models ", "\"models\"", "res://scenes/../models"};
    for (u32 i = 0; i < sizeof(folders) / sizeof(folders[0]); ++i) {
        expect_to_be_true(asset_browser_path_read(editor, folders[i], path, &is_folder) && is_folder);
        expect_string_to_be("res://models", path);
    }
    expect_to_be_true(asset_browser_path_read(editor, "", path, &is_folder) && is_folder && strcmp(path, "res://") == 0);
    expect_to_be_true(asset_browser_path_read(editor, "models/crate.obj", path, &is_folder) && !is_folder && strcmp(path, CRATE) == 0);
    expect_to_be_true(vfs_resolve(CRATE, false, real, sizeof(real)) && asset_browser_path_read(editor, real, path, &is_folder) && strcmp(path, CRATE) == 0);
    expect_to_be_false(asset_browser_path_read(editor, "nothing", path, &is_folder) || asset_browser_path_read(editor, "res://../../etc", path, &is_folder) || asset_browser_path_read(editor, "/etc/passwd", path, &is_folder));

    // Back and forward.
    expect_to_be_true(panel_asset_browser_path_open(editor, "models") && panel_asset_browser_path_open(editor, "scenes") && !panel_asset_browser_path_open(editor, "nothing"));
    expect_string_to_be("res://scenes", state->folder);
    panel_asset_browser_step(editor, -1);
    expect_string_to_be("res://models", state->folder);
    panel_asset_browser_step(editor, -1);
    panel_asset_browser_step(editor, -1);
    expect_string_to_be("res://", state->folder);
    panel_asset_browser_step(editor, 1);
    expect_string_to_be("res://models", state->folder);
    panel_asset_browser_folder_open(editor, "res://materials");
    expect_to_be_false(asset_browser_visited_can(places, 1));
    for (u32 i = 0; i < 200; ++i) panel_asset_browser_folder_open(editor, i % 2 ? "res://models" : "res://scenes");
    expect_to_be_true(darray_length(places->visited) <= 64 && strcmp(state->folder, "res://models") == 0);

    // Favorites, also those that are moved, and the look, after the project was opened again.
    asset_browser_favorite_toggle(editor, "res://models");
    asset_browser_favorite_toggle(editor, CRATE);
    asset_browser_favorite_toggle(editor, RED);
    asset_browser_favorite_toggle(editor, RED);
    places->sort = ASSET_SORT_NAME_DOWN;
    places->tree_width = 20.0f;
    state->is_grid = true;
    frame(&test);
    expect_to_be_true(editor_assets_move(editor, &(ASSET_MOVE){"res://models", "res://things"}, 1));
    frame(&test);
    expect_to_be_true(tree_row(editor, ASSET_FOLDER_ROW_FAVORITES, "favorites:") && tree_row(editor, ASSET_FOLDER_ROW_FAVORITE, "res://things"));
    panel_asset_browser_reset(state);
    state->is_grid = false;
    expect_should_be(0, darray_length(places->favorites));
    frame(&test);
    frame(&test);
    expect_to_be_true(places->sort == ASSET_SORT_NAME_DOWN && places->tree_width == 20.0f && state->is_grid && darray_length(places->favorites) == 2);
    const ASSET_FOLDER_ROW* file = tree_row(editor, ASSET_FOLDER_ROW_FAVORITE, "res://things/crate.obj");
    expect_to_be_true(file && file->is_file && !tree_row(editor, ASSET_FOLDER_ROW_FAVORITE, RED));
    end(&test);
    return true;
}

static u8 files_are_sorted_and_made(void) {
    TEST_ASSETS test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;
    PANEL_ASSET_BROWSER_STATE* state = &editor->asset_browser;
    frame(&test);
    state->places.sort = ASSET_SORT_NAME_DOWN;
    frame(&test);
    expect_to_be_true(row_is(editor, 0, "res://scenes") && row_is(editor, 2, "res://materials"));
    state->filter = 0;
    snprintf(state->search, sizeof(state->search), "r");  // crate, red, ...
    for (u32 sort = 0; sort < ASSET_SORT_COUNT; ++sort) {
        state->places.sort = (E_ASSET_SORT)sort;
        frame(&test);
        ASSET_ROW* rows = state->rows;
        for (u32 i = 1; i < darray_length(rows); ++i) {
            if (rows[i - 1].is_folder != rows[i].is_folder) {
                expect_to_be_true(rows[i - 1].is_folder);
                continue;
            }
            if (sort == ASSET_SORT_NEWEST) expect_to_be_true(rows[i - 1].time >= rows[i].time);
            if (sort == ASSET_SORT_OLDEST) expect_to_be_true(rows[i - 1].time <= rows[i].time);
            if (sort == ASSET_SORT_KIND && !rows[i].is_folder) expect_to_be_true(strcmp(asset_type_name(rows[i - 1].type), asset_type_name(rows[i].type)) <= 0);
        }
    }
    state->places.sort = ASSET_SORT_NAME;

    // Made in the folder that is shown, with their names ready to be typed.
    panel_asset_browser_folder_open(editor, "res://scenes");
    expect_to_be_true(panel_asset_browser_scene_new(editor) && filesystem_exists("res://scenes/new_scene.y_scene") && asset_id_is_valid(id_of("res://scenes/new_scene.y_scene")));
    expect_string_to_be("new_scene", state->rename_text);
    panel_asset_browser_rename_commit(editor, "level");
    expect_to_be_true(filesystem_exists("res://scenes/level.y_scene") && editor_scene_open(editor, "res://scenes/level.y_scene"));
    editor_scene_close(editor);

    // A shader stays one, with both of its endings.
    expect_to_be_true(text_write("res://materials/glow.y_shader.wgsl", "// nothing\n"));
    asset_registry_scan(resource_system_registry(), false, 0);
    panel_asset_browser_folder_open(editor, "res://materials");
    editor_assets_select(editor, "res://materials/glow.y_shader.wgsl");
    panel_asset_browser_rename_begin(editor);
    expect_string_to_be("glow", state->rename_text);
    panel_asset_browser_rename_commit(editor, "shine");
    expect_to_be_true(filesystem_exists("res://materials/shine.y_shader.wgsl"));

    // A folder that isn't in the list gets its name in the tree. A file is shown first.
    panel_asset_browser_folder_open(editor, "res://models");
    panel_asset_browser_expand_all(editor, "res://", false);
    state->has_tree = true;
    editor_assets_select(editor, "res://materials");
    panel_asset_browser_rename_begin(editor);
    expect_to_be_true(state->rename_in_tree && strcmp(state->folder, "res://models") == 0);
    frame(&test);
    expect_to_be_true(tree_row(editor, ASSET_FOLDER_ROW_FOLDER, "res://materials") != 0);
    panel_asset_browser_rename_commit(editor, "paints");
    expect_to_be_true(filesystem_exists("res://paints/red.y_material"));
    editor_assets_select(editor, "res://paints/red.y_material");
    panel_asset_browser_rename_begin(editor);
    expect_to_be_true(!state->rename_in_tree && strcmp(state->folder, "res://paints") == 0);
    state->rename_path[0] = 0;

    // What uses it, and what may be moved.
    panel_asset_browser_users_show(editor, "res://paints/red.y_material");
    expect_to_be_true(state->is_showing_users && panel_asset_browser_is_asking(state));
    frame(&test);
    frame(&test);
    state->is_showing_users = false;
    editor_assets_select(editor, "res://");
    panel_asset_browser_move_ask(editor);
    expect_to_be_false(state->is_asking_folder);
    editor_assets_select(editor, "res://paints");
    panel_asset_browser_move_ask(editor);
    expect_to_be_true(state->is_asking_folder && darray_length(state->going) == 1);
    frame(&test);
    frame(&test);
    expect_to_be_true(state->is_asking_folder);
    state->is_asking_folder = false;
    end(&test);
    return true;
}

static u8 graph_preview_in_editor(void) {
    TEST_ASSETS test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;
    u64 size = 0;
    void* bytes = filesystem_read_file("assets/models/Fox.glb", &size);
    const char* graph_text =
        "!version = 1\n"
        "id = \"21111111-0000-4000-8000-000000000099\"\n"
        "output = \"upper_slot\"\n"
        "\n[param name=\"speed\"]\ntype = \"float\"\nmin = 0\nmax = 4\n"
        "\n[param name=\"jump\"]\ntype = \"trigger\"\n"
        "\n[node name=\"loco\" type=\"blend_1d\"]\nparam = \"speed\"\nsamples = [{ clip = \"Survey\", x = 0 }, { clip = \"Walk\", x = 1 }]\n"
        "\n[node name=\"sm\" type=\"state_machine\"]\nentry = \"ground\"\n"
        "\n[state machine=\"sm\" name=\"ground\"]\nnode = \"loco\"\n"
        "\n[node name=\"upper_slot\" type=\"slot\"]\nslot = \"Upper\"\nsource = \"sm\"\n";
    expect_to_be_true(bytes && filesystem_write_file("res://models/fox.glb", bytes, size));
    yfree(bytes);
    expect_to_be_true(text_write(FOLDER "/assets/animations/fox_preview.y_anim_graph", graph_text));
    expect_to_be_true(editor_scene_open(editor, MAIN) && asset_registry_scan(resource_system_registry(), true, 0));
    model_system_init();
    anim_graph_system_init();

    SCENE_TREE* tree = editor->edit.tree;
    const ENTITY_HANDLE crate = named(editor, "Crate");
    ((MESH_INSTANCE_COMP*)yworld_get(tree->world, crate, tree->mesh_instance))->mesh = id_of("res://models/fox.glb");
    ANIMATOR_COMP anim = ANIMATOR_COMP_DEFAULT;
    anim.graph = id_of("res://animations/fox_preview.y_anim_graph");
    yworld_add(tree->world, crate, tree->animator, &anim);
    scene_tree_update(tree);
    edit_selection_set(&editor->edit, crate);

    expect_to_be_true(editor_animation_can_show(editor) && editor_animation_show(editor, crate));
    editor_animation_step(editor, 0.0f);
    work_wait();
    editor_animation_step(editor, 0.05f);
    expect_to_be_true(editor_animation_is_shown(editor, crate));
    expect_to_be_true(scene_animation_graph_get(editor->animation.scene, crate) != 0);
    expect_to_be_true(scene_animation_float_set(editor->animation.scene, crate, "speed", 1.0f));
    expect_to_be_true(scene_animation_slot_play(editor->animation.scene, crate, "Upper", "Run", 0.05f, 0.05f, 1.0f));
    editor_animation_step(editor, 0.05f);
    expect_float_to_be(1.0f, scene_animation_float_get(editor->animation.scene, crate, "speed"));
    expect_to_be_true(scene_animation_slot_is_playing(editor->animation.scene, crate, "Upper"));
    // Build Inspector preview UI (live state, param slider/trigger, slot selector).
    frame(&test);
    editor_animation_hide(editor);
    expect_to_be_false(editor_animation_is_shown(editor, crate));
    end(&test);
    return true;
}

static u8 anim_graph_doc_roundtrip_and_mutations(void) {
    u64 src_size = 0;
    char* src = filesystem_read_file("assets/animations/character_locomotion.y_anim_graph", &src_size);
    expect_to_be_true(src != 0 && src_size > 0);
    ANIM_GRAPH_DOC* doc = anim_graph_doc_parse(src, src_size, "character_locomotion.y_anim_graph");
    yfree(src);
    expect_to_be_true(doc != 0);
    expect_to_be_true(doc->node_count >= 3 && doc->param_count >= 3 && doc->mask_count >= 1);

    char msg[160] = {0};
    expect_to_be_true(anim_graph_doc_validate(doc, msg, sizeof(msg)));

    // Reroutes of a wire of a state, and of the output's. One of a wire that doesn't exist goes.
    {
        const i32 sm = anim_graph_doc_node_find(doc, "main_sm");
        expect_to_be_true(sm >= 0);
        ANIM_DOC_REROUTE reroute = {.pos = {{{40.0f, 50.0f}}}};
        snprintf(reroute.from, sizeof(reroute.from), "locomotion");
        snprintf(reroute.to, sizeof(reroute.to), "main_sm");
        expect_to_be_true(anim_graph_doc_reroute_insert(doc, &reroute, 0));
        reroute.to[0] = 0;
        snprintf(reroute.from, sizeof(reroute.from), "%s", doc->output_node);
        expect_to_be_true(anim_graph_doc_reroute_insert(doc, &reroute, 0));
        snprintf(reroute.from, sizeof(reroute.from), "nothing");
        expect_to_be_true(anim_graph_doc_reroute_insert(doc, &reroute, 0));
        anim_graph_doc_reroutes_update(doc);
        expect_should_be(2, doc->reroute_count);
    }

    // Canonical round-trip idempotency.
    u64 len1 = 0, len2 = 0;
    char* w1 = anim_graph_doc_write(doc, true, &len1);
    expect_to_be_true(w1 != 0 && len1 > 0);
    ANIM_GRAPH_DOC* doc2 = anim_graph_doc_parse(w1, len1, "rt.y_anim_graph");
    expect_to_be_true(doc2 != 0);
    expect_should_be(2, doc2->reroute_count);
    expect_float_to_be(50.0f, doc2->reroutes[1].pos.y);
    char* w2 = anim_graph_doc_write(doc2, true, &len2);
    expect_to_be_true(w2 != 0 && len1 == len2 && strcmp(w1, w2) == 0);
    yfree(w1);
    yfree(w2);
    anim_graph_doc_destroy(doc2);

    // Reference-safe node rename updates output & slot/state refs.
    const i32 loco_idx = anim_graph_doc_node_find(doc, "locomotion");
    expect_to_be_true(loco_idx >= 0);
    expect_to_be_true(anim_graph_doc_node_rename(doc, (u32)loco_idx, "loco_renamed"));
    const i32 sm_idx = anim_graph_doc_node_find(doc, "main_sm");
    expect_to_be_true(sm_idx >= 0);
    expect_string_to_be("loco_renamed", doc->nodes[sm_idx].sm.states[0].node);
    expect_string_to_be("loco_renamed", doc->reroutes[0].from);
    anim_graph_doc_reroutes_update(doc);
    expect_should_be(2, doc->reroute_count);

    // Param rename updates blend1d and transition conditions.
    const i32 speed_idx = anim_graph_doc_param_find(doc, "speed");
    expect_to_be_true(speed_idx >= 0);
    expect_to_be_true(anim_graph_doc_param_rename(doc, (u32)speed_idx, "move_speed"));
    expect_string_to_be("move_speed", doc->nodes[loco_idx].blend1d.param);
    expect_to_be_true(anim_graph_doc_validate(doc, msg, sizeof(msg)));

    // State rename & delete keeps transitions clean.
    const i32 g_idx = anim_graph_doc_sm_state_find(&doc->nodes[sm_idx], "ground");
    expect_to_be_true(g_idx >= 0);
    expect_to_be_true(anim_graph_doc_sm_state_rename(&doc->nodes[sm_idx], (u32)g_idx, "loco_state"));
    expect_string_to_be("loco_state", doc->nodes[sm_idx].sm.entry_state);

    // Duplicate + wire + cycle detection.
    const i32 l1 = anim_graph_doc_node_add(doc, YANIM_NODE_SLOT, "cyc_a", (Vector2){{{0, 0}}});
    const i32 l2 = anim_graph_doc_node_add(doc, YANIM_NODE_SLOT, "cyc_b", (Vector2){{{100, 0}}});
    expect_to_be_true(l1 >= 0 && l2 >= 0);
    expect_to_be_true(anim_graph_doc_wire_connect(doc, (u32)l1, (u32)l2, 0));
    expect_to_be_true(anim_graph_doc_wire_connect(doc, (u32)l2, (u32)l1, 0));
    expect_to_be_false(anim_graph_doc_validate(doc, msg, sizeof(msg)));
    expect_to_be_true(anim_graph_doc_node_delete(doc, (u32)l2));
    expect_to_be_true(anim_graph_doc_node_delete(doc, (u32)l1));

    // Duplicate node & mask rename.
    const i32 dup = anim_graph_doc_node_duplicate(doc, (u32)loco_idx);
    expect_to_be_true(dup >= 0);
    expect_to_be_true(anim_graph_doc_mask_rename(doc, 0, "Torso"));
    expect_to_be_true(anim_graph_doc_validate(doc, msg, sizeof(msg)));
    expect_to_be_true(anim_graph_doc_node_delete(doc, (u32)dup));

    // Auto-layout sets output_pos & node positions.
    anim_graph_doc_auto_layout(doc);
    expect_to_be_true(doc->has_output_pos);

    anim_graph_doc_destroy(doc);
    return true;
}

static u8 anim_graph_panel_edit_undo_save_reload(void) {
    TEST_ASSETS test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;
    u64 size = 0;
    void* bytes = filesystem_read_file("assets/models/Fox.glb", &size);
    const char* graph_path = "res://animations/panel_test.y_anim_graph";
    const char* graph_text =
        "!version = 1\n"
        "id = \"21111111-0000-4000-8000-0000000000aa\"\n"
        "output = \"sm\"\n"
        "\n[param name=\"speed\"]\ntype = \"float\"\nmin = 0\nmax = 4\n"
        "\n[node name=\"loco\" type=\"blend_1d\"]\nparam = \"speed\"\nsamples = [{ clip = \"Survey\", x = 0 }, { clip = \"Walk\", x = 1 }]\n"
        "\n[node name=\"sm\" type=\"state_machine\"]\nentry = \"ground\"\n"
        "\n[state machine=\"sm\" name=\"ground\"]\nnode = \"loco\"\n";
    expect_to_be_true(bytes && filesystem_write_file("res://models/fox.glb", bytes, size));
    yfree(bytes);
    expect_to_be_true(text_write(FOLDER "/assets/animations/panel_test.y_anim_graph", graph_text));
    expect_to_be_true(editor_scene_open(editor, MAIN) && asset_registry_scan(resource_system_registry(), true, 0));
    model_system_init();
    anim_graph_system_init();

    // Open in Animation Graph panel & verify initial clean/valid state.
    expect_to_be_true(panel_anim_graph_open_path(editor, graph_path));
    PANEL_ANIM_GRAPH_STATE* st = &editor->anim_graph;
    expect_to_be_true(st->doc != 0 && st->is_valid && !panel_anim_graph_is_unsaved(editor));

    // Attach to entity & start live preview.
    SCENE_TREE* tree = editor->edit.tree;
    const ENTITY_HANDLE crate = named(editor, "Crate");
    ((MESH_INSTANCE_COMP*)yworld_get(tree->world, crate, tree->mesh_instance))->mesh = id_of("res://models/fox.glb");
    ANIMATOR_COMP anim = ANIMATOR_COMP_DEFAULT;
    anim.graph = id_of(graph_path);
    yworld_add(tree->world, crate, tree->animator, &anim);
    scene_tree_update(tree);
    edit_selection_set(&editor->edit, crate);
    expect_to_be_true(editor_animation_show(editor, crate));
    editor_animation_step(editor, 0.0f);
    work_wait();
    editor_animation_step(editor, 0.05f);

    // Edit: add a Slot node, wire sm -> slot -> output, verify dirty + undo/redo.
    const u32 orig_nodes = st->doc->node_count;
    u64 before_len = 0;
    char* before = anim_graph_doc_write(st->doc, true, &before_len);
    const i32 slot_i = anim_graph_doc_node_add(st->doc, YANIM_NODE_SLOT, "upper", (Vector2){{{420, 120}}});
    const i32 sm_i = anim_graph_doc_node_find(st->doc, "sm");
    expect_to_be_true(slot_i >= 0 && sm_i >= 0);
    expect_to_be_true(anim_graph_doc_wire_connect(st->doc, (u32)sm_i, (u32)slot_i, 0));
    expect_to_be_true(anim_graph_doc_wire_connect(st->doc, (u32)slot_i, ANIM_DOC_OUTPUT_NODE_ID, 0));
    // Push via panel undo machinery by simulating a save-free edit with undo group.
    yundo_group_begin(st->undo, "Add slot");
    const u64 blen = strlen(before) + 1;
    void* step_mem = yundo_push(st->undo, st->undo_type, 1U, 0, blen);
    if (step_mem) memcpy(step_mem, before, blen);
    yundo_group_end(st->undo);
    yfree(before);
    u64 after_len = 0;
    char* after = anim_graph_doc_write(st->doc, true, &after_len);
    string_free(st->current_text);
    st->current_text = string_duplicate(after);
    yfree(after);
    st->is_dirty = strcmp(st->current_text, st->saved_text) != 0;
    expect_to_be_true(panel_anim_graph_is_unsaved(editor));
    expect_to_be_true(st->doc->node_count == orig_nodes + 1);

    // Build both Pose Graph and State Machine views.
    st->selected_node = sm_i;
    frame(&test);
    st->in_sm_view = true;
    st->active_sm_node = (u32)sm_i;
    st->selected_state = 0;
    frame(&test);
    st->in_sm_view = false;

    // Undo and redo.
    expect_to_be_true(panel_anim_graph_undo(editor));
    expect_to_be_true(st->doc->node_count == orig_nodes);
    expect_to_be_false(panel_anim_graph_is_unsaved(editor));
    expect_to_be_true(panel_anim_graph_redo(editor));
    expect_to_be_true(st->doc->node_count == orig_nodes + 1);
    expect_to_be_true(panel_anim_graph_is_unsaved(editor));

    // Save & verify reload.
    expect_to_be_true(panel_anim_graph_save(editor));
    expect_to_be_false(panel_anim_graph_is_unsaved(editor));
    work_wait();
    editor_animation_step(editor, 0.05f);
    expect_to_be_true(scene_animation_graph_get(editor->animation.scene, crate) != 0);

    editor_animation_hide(editor);
    panel_anim_graph_reset(st);
    end(&test);
    return true;
}

static const UI_BOX* ag_box_find(UI_CONTEXT* ui, const char* name) {
    for (u32 i = 1; i < ui->box_capacity; ++i) {
        const UI_BOX* box = &ui->boxes[i];
        if (!box->id || box->last_frame_touched != ui->frame_index) continue;
        if ((box->label && strcmp(box->label, name) == 0) ||
            (box->text && box->text_length == strlen(name) && memcmp(box->text, name, box->text_length) == 0)) {
            return box;
        }
    }
    return 0;
}

static void ag_frame(TEST_ASSETS* test, const UI_INPUT* input) {
    ui_input_set(input);
    ui_begin_frame(1280.0f, 720.0f);
    panel_anim_graph_build(test->editor);
    ui_end_frame();
}

static b8 ag_click(TEST_ASSETS* test, const char* name) {
    const UI_BOX* box = ag_box_find(&test->ui, name);
    if (!box) return false;
    const Vector2 pt = {{{box->rect.x + box->rect.w * 0.5f, box->rect.y + box->rect.h * 0.5f}}};
    UI_INPUT down = {.delta_time = 0.016f, .pointers = {{.position = pt, .buttons = UI_POINTER_BUTTON_LEFT}}, .pointer_count = 1};
    UI_INPUT up = {.delta_time = 0.016f, .pointers = {{.position = pt, .buttons = 0}}, .pointer_count = 1};
    ag_frame(test, &down);
    ag_frame(test, &up);
    return true;
}

static u8 anim_graph_add_menu_and_shortcuts(void) {
    TEST_ASSETS test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;
    const char* graph_path = "res://animations/add_menu_test.y_anim_graph";
    const char* graph_text =
        "!version = 1\n"
        "id = \"21111111-0000-4000-8000-0000000000ab\"\n"
        "output = \"sm\"\n"
        "\n[node name=\"sm\" type=\"state_machine\"]\nentry = \"idle\"\n"
        "\n[state machine=\"sm\" name=\"idle\"]\nclip = \"Idle\"\n";
    expect_to_be_true(text_write(FOLDER "/assets/animations/add_menu_test.y_anim_graph", graph_text));
    expect_to_be_true(asset_registry_scan(resource_system_registry(), true, 0));
    anim_graph_system_init();
    expect_to_be_true(panel_anim_graph_open_path(editor, graph_path));

    PANEL_ANIM_GRAPH_STATE* st = &editor->anim_graph;
    const u32 orig_nodes = st->doc->node_count;
    UI_INPUT idle = {.delta_time = 0.016f};
    ag_frame(&test, &idle);
    ag_frame(&test, &idle);

    // 1. Click "+ Add" toolbar button -> categorized fixed-size scrollable menu opens -> Source -> Clip adds a node.
    expect_to_be_true(ag_click(&test, UI_ICON_PLUS " Add"));
    ag_frame(&test, &idle);
    expect_to_be_true(ag_box_find(&test.ui, "##ag_add_menu") != 0);
    const UI_BOX* add_scroll = ag_box_find(&test.ui, "##add_scroll");
    expect_to_be_true(add_scroll != 0 && add_scroll->rect.h > 0.0f && add_scroll->rect.h <= 340.0f);
    expect_to_be_true(ag_click(&test, "Source"));
    ag_frame(&test, &idle);
    expect_to_be_true(ag_click(&test, "Clip"));
    expect_to_be_true(st->doc->node_count == orig_nodes + 1);

    // 2. Shift+A over Pose Graph canvas -> live search for "Slot" -> click "Slot" adds a node.
    const UI_BOX* pose_canvas = ag_box_find(&test.ui, "##ag_pose_canvas");
    expect_to_be_true(pose_canvas != 0);
    const Vector2 mid = {{{pose_canvas->rect.x + pose_canvas->rect.w * 0.5f, pose_canvas->rect.y + pose_canvas->rect.h * 0.5f}}};
    UI_INPUT hover = {.delta_time = 0.016f, .pointers = {{.position = mid}}, .pointer_count = 1};
    ag_frame(&test, &hover);
    ag_frame(&test, &hover);
    ui_event_char('A');
    ag_frame(&test, &hover);
    expect_to_be_true(ag_box_find(&test.ui, "##ag_add_menu") != 0);
    strcpy(st->add_filter, "Slot");
    ag_frame(&test, &hover);
    expect_to_be_true(ag_click(&test, "Slot"));
    expect_to_be_true(st->doc->node_count == orig_nodes + 2);

    // 3. Switch to State Machine view -> Shift+A -> click "New State" adds a state.
    st->in_sm_view = true;
    st->active_sm_node = (u32)anim_graph_doc_node_find(st->doc, "sm");
    st->needs_frame_all = true;
    const u32 orig_states = st->doc->nodes[st->active_sm_node].sm.state_count;
    ag_frame(&test, &idle);
    ag_frame(&test, &idle);
    const UI_BOX* sm_canvas = ag_box_find(&test.ui, "##ag_sm_canvas");
    expect_to_be_true(sm_canvas != 0);
    const Vector2 sm_mid = {{{sm_canvas->rect.x + sm_canvas->rect.w * 0.5f, sm_canvas->rect.y + sm_canvas->rect.h * 0.5f}}};
    UI_INPUT sm_hover = {.delta_time = 0.016f, .pointers = {{.position = sm_mid}}, .pointer_count = 1};
    ag_frame(&test, &sm_hover);
    ag_frame(&test, &sm_hover);
    ui_event_char('A');
    ag_frame(&test, &sm_hover);
    expect_to_be_true(ag_box_find(&test.ui, "##ag_add_menu") != 0);
    expect_to_be_true(ag_click(&test, "New State"));
    expect_to_be_true(st->doc->nodes[st->active_sm_node].sm.state_count == orig_states + 1);

    panel_anim_graph_reset(st);
    end(&test);
    return true;
}

void editor_asset_register_tests(void) {
    test_manager_register_test(places_are_kept, "Asset Browser: typed paths, back and forward, favorites and the look are kept");
    test_manager_register_test(files_are_sorted_and_made, "Asset Browser: the order of files, new scenes, renaming in the tree, and who uses what");
    test_manager_register_test(anim_graph_doc_roundtrip_and_mutations, "Animation Graph Doc: canonical round-trip, ref-safe mutations and cycle validation");
    test_manager_register_test(anim_graph_panel_edit_undo_save_reload, "Animation Graph Panel: open, edit, Pose/SM views, undo/redo, save and live reload");
    test_manager_register_test(anim_graph_add_menu_and_shortcuts, "Animation Graph Panel: + Add button and Shift+A add nodes and states");
    test_manager_register_test(folders_are_shown, "Asset Browser: folders, files, search and filters, without what is ignored");
    test_manager_register_test(open_scenes_follow_files, "Asset Browser: files are renamed and moved while the open scene uses them");
    test_manager_register_test(import_settings_are_kept, "Asset Inspector: settings wait for the import, and without a change the .import file stays");
    test_manager_register_test(assets_are_dropped, "Asset Browser: scenes, models and materials are dropped into the scene, with undo");
    test_manager_register_test(parts_get_materials, "Editor materials: each part of a model can have its own");
    test_manager_register_test(animations_are_shown, "Editor animation: clips are chosen and previewed, and their events are edited");
    test_manager_register_test(graph_preview_in_editor, "Editor animation: .y_anim_graph live preview, parameters and slot controls");
    test_manager_register_test(drags_are_shown, "Editor preview: what is dragged is shown, and isn't in the scene");
    test_manager_register_test(entities_are_copied, "Editor clipboard: entities are copied, cut, pasted and duplicated, also into another scene");
    test_manager_register_test(files_are_copied, "Editor clipboard: files are copied and get their own IDs");
    test_manager_register_test(materials_are_edited, "Editor materials: values are changed, undone, saved with the scene and taken back");
    test_manager_register_test(materials_change_outside, "Editor materials: other programs, moving, shaders of their own, and the engine's");
    test_manager_register_test(twins_get_own_ids, "Asset Browser: copies get their own IDs, and what uses an asset is said before it is deleted");
}
#endif  // YUI_YWMAA
