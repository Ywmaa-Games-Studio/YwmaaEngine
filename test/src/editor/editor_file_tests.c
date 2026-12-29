#ifdef YUI_YWMAA
// Scenes as files in the editor, scenes in scenes, the project's own library, and Play.
#include "editor_file_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/event.h>
#include <core/version.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <core/ystring.h>
#include <editor_internal.h>
#include <panel_viewport_camera.h>
#include <io/file_watch.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <platform/platform.h>
#include <platform/platform_process.h>
#include <scene/scene_file.h>
#include <scene/scene_inherit.h>
#include <systems/asset_system.h>
#include <systems/job_system.h>
#include <systems/resource_system.h>
#include <ui/ui_core.h>
#include <ui/ui_widgets.h>

#include <stdio.h>
#include <string.h>
#ifndef _WIN32
#include <sys/stat.h>
#endif

#define FOLDER ".zig-cache/editor_test/project"
#define MAIN "res://main.y_scene"
#define LAMP "res://lamp.y_scene"

static int library_count;
static char** libraries;

void editor_file_libraries_set(int count, char** paths) {
    library_count = count;
    libraries = paths;
}

static Vector2 measure_text(void* user_data, const UI_TEXT_DESC* desc, f32 max_width) {
    (void)user_data;
    (void)max_width;
    return (Vector2){{{(f32)desc->length * 8.0f, 18.0f}}};
}

static const char lamp_text[] =
    "!version = 1\n"
    "id = \"11111111-0000-4000-8000-000000000001\"\n\n"
    "[entity id=\"1\" name=\"Lamp\"]\n"
    "Transform = {}\n\n"
    "[entity id=\"2\" name=\"Light\" parent=\"1\"]\n"
    "PointLight = { range = 5.0 }\n"
    "Transform = {}\n";

static const char main_text[] =
    "!version = 1\n"
    "id = \"11111111-0000-4000-8000-000000000002\"\n\n"
    "[ext_resource]\n"
    "1 = { id = \"11111111-0000-4000-8000-000000000001\", path = \"res://lamp.y_scene\" }\n\n"
    "[entity id=\"1\" name=\"Main\"]\n"
    "Transform = {}\n\n"
    "[entity id=\"e5\" name=\"Lamp\" parent=\"1\" instance=@ext(1)]\n\n"
    "[entity id=\"e6\" name=\"Stone\" parent=\"1\"]\n"
    "Transform = { position = [1.0, 2.0, 3.0] }\n"
    "ENEMY = { health = 50.0, title = \"Rock\" }\n"
    "TURRET = { range = 7.0 }\n";

typedef struct TEST_EDITOR {
    EDITOR* editor;
    UI_CONTEXT ui;
} TEST_EDITOR;

static b8 text_write(const char* path, const char* text) {
    return filesystem_write_file(path, text, strlen(text));
}

static b8 begin(TEST_EDITOR* test) {
    if (!yname_system_init()) return false;
    filesystem_create_parent_folders(FOLDER "/assets/x");
    filesystem_create_parent_folders(FOLDER "/zig-out/lib/x");
#ifdef _WIN32
    filesystem_create_parent_folders(FOLDER "/zig-out/bin/x");
#endif
    if (!vfs_mount("res", FOLDER "/assets", false)) return false;
    if (!text_write(LAMP, lamp_text) || !text_write(MAIN, main_text)) return false;
    test->editor = yallocate_aligned(sizeof(EDITOR), 8, MEMORY_TAG_GAME);
    memset(test->editor, 0, sizeof(EDITOR));
    EDITOR* editor = test->editor;
    snprintf(editor->project.folder, sizeof(editor->project.folder), "%s", FOLDER);
    snprintf(editor->project.game_lib, sizeof(editor->project.game_lib), "test_game");
    editor->project_saved = editor->project;
    editor->has_project = editor->is_open = true;
    editor_context_init(editor);
    panel_scene_tree_init(&editor->scene_tree_panel);
    panel_inspector_init(&editor->inspector_panel);
    editor_assets_init(editor);
    editor_scene_tabs_init(editor);
    panel_asset_browser_init(&editor->asset_browser);
    panel_asset_inspector_init(&editor->asset_inspector);
    panel_viewport_init(&editor->viewport, 0, 0);
    editor_gizmo_init(&editor->gizmo);
    ui_context_create(&(UI_CONFIG){.measure_text = measure_text, .default_backend = UI_BACKEND_RENDERED}, &test->ui);
    ui_context_set_current(&test->ui);
    return true;
}

static void end(TEST_EDITOR* test) {
    EDITOR* editor = test->editor;
    editor_scene_tabs_close_all(editor);
    editor_game_lib_close(editor);
    editor_scene_io_destroy(editor);
    edit_context_destroy(&editor->edit);
    panel_scene_tree_destroy(&editor->scene_tree_panel);
    panel_inspector_destroy(&editor->inspector_panel);
    panel_asset_inspector_destroy(&editor->asset_inspector);
    panel_asset_browser_destroy(&editor->asset_browser);
    editor_assets_destroy(editor);
    editor_scene_tabs_destroy(editor);
    panel_viewport_destroy(&editor->viewport);
    editor_gizmo_destroy(&editor->gizmo);
    ui_context_destroy(&test->ui);
    yfree(editor);
    file_watch_stop();
    vfs_unmount("res");
}

static void frame(TEST_EDITOR* test) {
    ui_input_set(&(UI_INPUT){.delta_time = 0.016f});
    ui_begin_frame(1280.0f, 720.0f);
    UI_BOX* column = ui_column_begin("all");
    column->size[UI_AXIS_X] = UI_FIXED(420.0f);
    editor_scene_tree_pane_build(test->editor);
    editor_inspector_pane_build(test->editor);
    editor_project_pane_build(test->editor);
    ui_column_end();
    editor_inspector_popups_build(test->editor);
    editor_scene_io_build(test->editor);
    editor_scene_tabs_update(test->editor);
    ui_end_frame();
}

static ENTITY_HANDLE named(const EDITOR* editor, const char* name) {
    const SCENE_TREE* tree = editor->edit.tree;
    for (ENTITY_HANDLE e = editor->edit.root; entity_handle_is_valid(e); e = scene_tree_next(tree, editor->edit.root, e)) {
        const NAME_COMP* found = yworld_get(tree->world, e, tree->name);
        if (found && strcmp(yname_string(found->name), name) == 0) return e;
    }
    return ENTITY_HANDLE_INVALID;
}

static b8 is_text(const char* path, const char* text) {
    u64 size = 0;
    char* bytes = filesystem_read_file(path, &size);
    const b8 is_same = bytes && size == strlen(text) && memcmp(bytes, text, size) == 0;
    if (bytes) yfree(bytes);
    return is_same;
}

static b8 has_text(const char* path, const char* part) {
    u64 size = 0;
    char* bytes = filesystem_read_file(path, &size);
    const b8 has = bytes && strstr(bytes, part);
    if (bytes) yfree(bytes);
    return has;
}

static void changes_take(TEST_EDITOR* test) {
    EDITOR_SCENE_IO* io = &test->editor->scene_io;
    for (u32 i = 0; i < io->file_count; ++i) editor_scene_file_changed(test->editor, io->files[i].watch);
    frame(test);
}

static u8 scenes_are_saved(void) {
    TEST_EDITOR test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;
    expect_to_be_true(editor_scene_open(editor, MAIN));
    expect_to_be_false(editor_scene_is_unsaved(editor));
    // Without a change, the file isn't touched, even if it could be written in a nicer way.
    expect_to_be_true(editor_scene_save(editor));
    expect_to_be_true(is_text(MAIN, main_text));

    const ENTITY_HANDLE stone = named(editor, "Stone");
    expect_to_be_true(edit_rename(&editor->edit, stone, "Rock"));
    expect_to_be_true(editor_scene_is_unsaved(editor));
    expect_to_be_true(editor_undo(editor));
    expect_to_be_false(editor_scene_is_unsaved(editor));
    expect_to_be_true(editor_redo(editor));
    expect_to_be_true(editor_scene_save(editor));
    expect_to_be_false(editor_scene_is_unsaved(editor));
    expect_to_be_true(has_text(MAIN, "name=\"Rock\""));
    // What nobody understands without the library is still there.
    expect_to_be_true(has_text(MAIN, "ENEMY = { health = 50.0, title = \"Rock\" }"));

    // An entity can't get next to the first one, where it wouldn't be saved.
    expect_to_be_true(edit_reparent(&editor->edit, stone, named(editor, "Light"), ENTITY_HANDLE_INVALID));
    expect_to_be_true(edit_reparent(&editor->edit, stone, ENTITY_HANDLE_INVALID, ENTITY_HANDLE_INVALID));
    const HIERARCHY_COMP* links = yworld_get(editor->edit.tree->world, stone, editor->edit.tree->hierarchy);
    expect_to_be_true(entity_handle_equals(links->parent, editor->edit.root));

    // Another file gets another ID, and is the open one from now on.
    const ASSET_ID id = scene_file_id_get(editor->edit.tree, editor->edit.root);
    expect_to_be_true(editor_scene_save_as(editor, "res://other"));
    expect_to_be_true(strcmp(editor->scene_io.path, "res://other.y_scene") == 0 && !editor_scene_is_unsaved(editor));
    expect_to_be_false(asset_id_equal(id, scene_file_id_get(editor->edit.tree, editor->edit.root)));
    expect_to_be_true(asset_id_equal(id, scene_file_id_get(editor->edit.tree, editor->edit.root)) == false);

    // It can't be written: the file stays, and so does everything here.
    edit_rename(&editor->edit, stone, "Pebble");
    filesystem_create_parent_folders(FOLDER "/assets/folder.y_scene/x");
    const ASSET_ID other = scene_file_id_get(editor->edit.tree, editor->edit.root);
    expect_to_be_false(editor_scene_save_as(editor, "res://folder.y_scene"));
    expect_to_be_true(editor->scene_io.error[0] && editor_scene_is_unsaved(editor));
    expect_to_be_true(strcmp(editor->scene_io.path, "res://other.y_scene") == 0);
    expect_to_be_true(asset_id_equal(other, scene_file_id_get(editor->edit.tree, editor->edit.root)));
    expect_to_be_true(editor_scene_save(editor));
    expect_to_be_true(has_text("res://other.y_scene", "name=\"Pebble\""));

    // A scene that can't be opened leaves the one that is.
    expect_to_be_true(text_write("res://broken.y_scene", "{{{"));
    expect_to_be_false(editor_scene_open(editor, "res://broken.y_scene"));
    expect_to_be_true(strcmp(editor->scene_io.path, "res://other.y_scene") == 0 && yworld_is_alive(editor->edit.tree->world, stone));
    end(&test);
    return true;
}

static u8 changes_are_asked_about(void) {
    TEST_EDITOR test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;
    EDITOR_SCENE_IO* io = &editor->scene_io;
    expect_to_be_true(editor_scene_open(editor, MAIN));
    // Nothing to lose.
    editor_request(editor, EDITOR_REQUEST_SCENE_NEW, 0);
    frame(&test);
    expect_to_be_true(!io->path[0] && !io->is_asking && !editor_scene_is_unsaved(editor));
    editor_request(editor, EDITOR_REQUEST_SCENE_OPEN, MAIN);
    frame(&test);
    expect_to_be_true(strcmp(io->path, MAIN) == 0);

    edit_rename(&editor->edit, named(editor, "Stone"), "Rock");
    editor_request(editor, EDITOR_REQUEST_SCENE_CLOSE, 0);
    frame(&test);
    expect_to_be_true(io->is_asking && strcmp(io->path, MAIN) == 0);
    // Another request waits for the answer, also a click on the window's X.
    editor_request(editor, EDITOR_REQUEST_QUIT, 0);
    expect_to_be_true(io->request == EDITOR_REQUEST_SCENE_CLOSE);
    io->is_asking = false;
    io->request = EDITOR_REQUEST_NONE;

    // The file was changed by somebody else in the meantime: saving asks too.
    char other[sizeof(main_text) + 8];
    snprintf(other, sizeof(other), "%s", main_text);
    memcpy(strstr(other, "Stone"), "Stick", 5);
    expect_to_be_true(text_write(MAIN, other));
    editor_request(editor, EDITOR_REQUEST_SAVE, 0);
    frame(&test);
    expect_to_be_true(io->is_asking_disk && is_text(MAIN, other));
    io->is_asking_disk = io->saves_after_disk = false;
    io->request = EDITOR_REQUEST_NONE;
    // And when it is noticed.
    changes_take(&test);
    expect_to_be_true(io->is_asking_disk && entity_handle_is_valid(named(editor, "Rock")));
    io->is_asking_disk = false;
    // Without changes here, it is loaded.
    expect_to_be_true(editor_scene_open(editor, MAIN));
    expect_to_be_true(text_write(MAIN, main_text));
    changes_take(&test);
    expect_to_be_true(!io->is_asking_disk && entity_handle_is_valid(named(editor, "Stone")) && !editor_scene_is_unsaved(editor));
    // Half a file, such as in the middle of a merge: what is open stays, and isn't taken for saved.
    expect_to_be_true(text_write(MAIN, "<<<<<<< HEAD\n"));
    changes_take(&test);
    expect_to_be_true(entity_handle_is_valid(named(editor, "Stone")) && editor_scene_is_unsaved(editor));
    end(&test);
    return true;
}

static u8 scenes_in_scenes(void) {
    TEST_EDITOR test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;
    expect_to_be_true(editor_scene_open(editor, MAIN));
    SCENE_TREE* tree = editor->edit.tree;
    ENTITY_HANDLE light = named(editor, "Light");
    b8 overrides[32];
    expect_to_be_true(scene_component_override_get(tree, editor->edit.root, light, tree->point_light, overrides) == SCENE_OVERRIDE_NONE);
    expect_to_be_true(strcmp(scene_instance_path(tree, editor->edit.root, light), LAMP) == 0);
    expect_to_be_true(scene_instance_path(tree, editor->edit.root, named(editor, "Stone")) == 0);

    // What gets selected is unfolded. It can be folded again, and stays so.
    panel_scene_tree_collapse(&editor->scene_tree_panel, named(editor, "Lamp"));
    edit_selection_set(&editor->edit, light);
    frame(&test);
    expect_to_be_true(editor->scene_tree_panel.collapsed_count == 0);
    panel_scene_tree_collapse(&editor->scene_tree_panel, named(editor, "Lamp"));
    const f32 range = 20.0f;
    expect_to_be_true(scene_undo_property_set(editor->edit.undo, light, tree->point_light, yname_hash("range"), &range));
    expect_to_be_true(scene_component_override_get(tree, editor->edit.root, light, tree->point_light, overrides) == SCENE_OVERRIDE_CHANGED);
    const YSTRUCT_DESC* table = yworld_component_desc(tree->world, tree->point_light)->properties;
    for (u32 i = 0; i < table->property_count; ++i) expect_to_be_true(overrides[i] == (strcmp(table->properties[i].name, "range") == 0));
    frame(&test);
    expect_to_be_true(scene_undo_component_remove(editor->edit.undo, light, tree->transform));
    expect_to_be_true(scene_component_override_get(tree, editor->edit.root, light, tree->transform, 0) == SCENE_OVERRIDE_REMOVED);
    expect_to_be_true(scene_undo_component_add(editor->edit.undo, light, tree->camera, 0));
    expect_to_be_true(scene_component_override_get(tree, editor->edit.root, light, tree->camera, 0) == SCENE_OVERRIDE_ADDED);
    frame(&test);

    // The other scene changes: what is different here stays, everything else follows. Selection and folds stay too.
    char changed[sizeof(lamp_text) + 64];
    snprintf(changed, sizeof(changed), "%s", lamp_text);
    char* at = strstr(changed, "range = 5.0");
    memcpy(at, "range = 6.0", 11);
    snprintf(strstr(changed, "Transform = {}\n\n"), 128, "Transform = { position = [0.0, 9.0, 0.0] }\n\n%s", strstr(lamp_text, "[entity id=\"2\""));
    expect_to_be_true(text_write(LAMP, changed));
    changes_take(&test);
    tree = editor->edit.tree;
    light = named(editor, "Light");
    expect_to_be_true(entity_handle_is_valid(light) && editor_scene_is_unsaved(editor));
    expect_to_be_true(((const POINT_LIGHT_COMP*)yworld_get(tree->world, light, tree->point_light))->range == 20.0f);
    expect_to_be_true(((const TRANSFORM_COMP*)yworld_get(tree->world, named(editor, "Lamp"), tree->transform))->position.y == 9.0f);
    expect_to_be_true(!yworld_has(tree->world, light, tree->transform) && yworld_has(tree->world, light, tree->camera));
    expect_to_be_true(editor->edit.selection.count == 1 && entity_handle_equals(editor->edit.selection.primary, light));
    expect_to_be_true(editor->scene_tree_panel.collapsed_count == 1 && entity_handle_equals(editor->scene_tree_panel.collapsed[0], named(editor, "Lamp")));

    // Reverting, and undoing that.
    expect_to_be_true(edit_instance_revert(&editor->edit, named(editor, "Lamp")));
    expect_to_be_true(((const POINT_LIGHT_COMP*)yworld_get(tree->world, light, tree->point_light))->range == 5.0f);
    expect_to_be_true(editor_undo(editor));
    expect_to_be_true(((const POINT_LIGHT_COMP*)yworld_get(tree->world, light, tree->point_light))->range == 20.0f);
    expect_to_be_true(editor_scene_save(editor));
    expect_to_be_true(has_text(MAIN, "range = 20.0") && has_text(MAIN, "[entity id=\"e5/2\"]"));

    // A part of the scene becomes one of its own, and another copy of it is added.
    const ENTITY_HANDLE stone = named(editor, "Stone");
    TRANSFORM_COMP moved = *(const TRANSFORM_COMP*)yworld_get(tree->world, stone, tree->transform);
    moved.position = (Vector3){{{3.0f, 4.0f, 5.0f}}};
    moved.scale = (Vector3){{{2.0f, 2.0f, 2.0f}}};
    expect_to_be_true(scene_undo_property_set(editor->edit.undo, stone, tree->transform, yname_hash("position"), &moved.position));
    expect_to_be_true(scene_undo_property_set(editor->edit.undo, stone, tree->transform, yname_hash("scale"), &moved.scale));
    expect_to_be_true(editor_scene_branch_save(editor, stone, "res://stone"));
    // It stays where it is, and the other scene begins in the middle.
    expect_to_be_true(((const TRANSFORM_COMP*)yworld_get(tree->world, stone, tree->transform))->position.y == 4.0f);
    expect_to_be_true(!has_text("res://stone.y_scene", "position") && has_text("res://stone.y_scene", "scale"));
    expect_to_be_true(editor_scene_is_unsaved(editor) && strcmp(scene_instance_path(tree, editor->edit.root, stone), "res://stone.y_scene") == 0);
    expect_to_be_false(editor_scene_branch_save(editor, stone, "res://stone_2"));  // it has one already
    expect_to_be_true(editor_scene_add(editor, "res://stone.y_scene", editor->edit.root));
    expect_to_be_true(editor_scene_save(editor) && has_text(MAIN, "res://stone.y_scene") && has_text(MAIN, "position = [3.0, 4.0, 5.0]"));
    expect_to_be_true(editor_undo(editor) && editor_scene_is_unsaved(editor));
    // Not a scene in itself.
    expect_to_be_true(editor_scene_open(editor, LAMP));
    expect_to_be_false(editor_scene_add(editor, MAIN, editor->edit.root));
    expect_to_be_false(editor_scene_is_unsaved(editor));

    // A new scene on top of another one has only the difference.
    expect_to_be_true(editor_scene_inherit(editor, LAMP) && editor_scene_is_unsaved(editor));
    expect_to_be_true(editor_scene_save_as(editor, "res://red_lamp.y_scene"));
    expect_to_be_true(has_text("res://red_lamp.y_scene", "instance=@ext(1)") && !has_text("res://red_lamp.y_scene", "PointLight"));
    end(&test);
    return true;
}

static b8 library_put(u32 version) {
    u64 size = 0;
    char path[256];
#ifdef _WIN32
    snprintf(path, sizeof(path), FOLDER "/zig-out/bin/test_game.dll");
#else
    snprintf(path, sizeof(path), FOLDER "/zig-out/lib/libtest_game%s", platform_dynamic_library_extension());
#endif
    if (!version) return !filesystem_exists(path) || filesystem_remove(path);
    void* bytes = filesystem_read_file(libraries[version - 1], &size);
    const b8 ok = bytes && filesystem_write_file(path, bytes, size);
    if (bytes) yfree(bytes);
    return ok;
}

static const void* value_get(const EDITOR* editor, ENTITY_HANDLE entity, const char* type, const char* property) {
    const YWORLD* world = editor->edit.tree->world;
    const COMPONENT_ID component = yworld_component_find(world, yname_hash(type));
    const void* found = component ? yworld_get(world, entity, component) : 0;
    const YPROPERTY_DESC* of = found ? ystruct_property_find(yworld_component_desc(world, component)->properties, yname_hash(property)) : 0;
    return of ? yproperty_get(of, found) : 0;
}

static f32 number_get(const EDITOR* editor, ENTITY_HANDLE entity, const char* type, const char* property) {
    const f32* value = value_get(editor, entity, type, property);
    return value ? *value : -1.0f;
}

static u8 libraries_are_exchanged(void) {
    if (library_count < 9) return BYPASS;
    TEST_EDITOR test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;
    EDITOR_GAME_LIB* lib = &editor->game_lib;
    // Not built yet: the scene opens, and what it has isn't lost.
    expect_to_be_true(library_put(0));
    editor_game_lib_open(editor);
    expect_to_be_true(lib->state == EDITOR_GAME_LIB_MISSING && lib->message[0]);
    expect_to_be_true(editor_scene_open(editor, MAIN));
    ENTITY_HANDLE stone = named(editor, "Stone");
    edit_selection_set(&editor->edit, stone);
    frame(&test);

    // The first build brings the components to the open scene.
    expect_to_be_true(library_put(1) && editor_game_lib_reload(editor));
    stone = named(editor, "Stone");
    expect_to_be_true(lib->state == EDITOR_GAME_LIB_LOADED && !editor_scene_is_unsaved(editor));
    expect_to_be_true(number_get(editor, stone, "ENEMY", "health") == 50.0f && number_get(editor, stone, "TURRET", "range") == 7.0f);
    expect_to_be_true(editor->edit.selection.count == 1 && entity_handle_equals(editor->edit.selection.primary, stone));
    frame(&test);

    // From here on, entities and undo stay.
    const SCENE_TREE* tree = editor->edit.tree;
    const COMPONENT_ID enemy = yworld_component_find(tree->world, yname_hash("ENEMY"));
    const f32 health = 80.0f;
    expect_to_be_true(scene_undo_property_set(editor->edit.undo, stone, enemy, yname_hash("health"), &health));
    expect_to_be_true(library_put(2) && editor_game_lib_reload(editor));
    expect_to_be_true(editor->edit.tree == tree && number_get(editor, stone, "ENEMY", "health") == 80.0f);
    expect_to_be_true(value_get(editor, stone, "ENEMY", "armor") && strcmp(value_get(editor, stone, "ENEMY", "title"), "Rock") == 0);
    frame(&test);
    expect_to_be_true(editor_undo(editor) && number_get(editor, stone, "ENEMY", "health") == 50.0f && !editor_scene_is_unsaved(editor));

    // Another default: only what the file doesn't say follows it, and nothing is unsaved.
    const f32 none = 0.0f;
    expect_to_be_true(scene_undo_property_set(editor->edit.undo, stone, enemy, yname_hash("health"), &none) && editor_scene_save(editor));
    expect_to_be_true(library_put(9) && editor_game_lib_reload(editor));
    expect_to_be_true(editor->edit.tree == tree && number_get(editor, stone, "ENEMY", "health") == 15.0f && !editor_scene_is_unsaved(editor));
    expect_to_be_true(strcmp(value_get(editor, stone, "ENEMY", "title"), "Rock") == 0 && number_get(editor, stone, "TURRET", "range") == 7.0f);
    expect_to_be_true(library_put(1) && editor_game_lib_reload(editor) && number_get(editor, stone, "ENEMY", "health") == 0.0f);
    expect_to_be_true(editor_undo(editor) && number_get(editor, stone, "ENEMY", "health") == 50.0f && editor_scene_save(editor));

    // A field goes: the scene isn't what is in the file anymore.
    expect_to_be_true(library_put(3) && editor_game_lib_reload(editor));
    expect_to_be_true(editor->edit.tree == tree && !value_get(editor, stone, "ENEMY", "health") && editor_scene_is_unsaved(editor));
    expect_to_be_true(strcmp(value_get(editor, stone, "ENEMY", "title"), "Rock") == 0);
    frame(&test);

    // A type goes: it stays as data, is saved, and can be removed. Then it comes back.
    expect_to_be_true(library_put(4) && editor_game_lib_reload(editor));
    const COMPONENT_ID turret = yworld_component_find(tree->world, yname_hash("TURRET"));
    expect_to_be_true(yworld_component_is_detached(tree->world, turret) && number_get(editor, stone, "TURRET", "range") == 7.0f);
    frame(&test);
    expect_to_be_true(editor_scene_save(editor) && has_text(MAIN, "TURRET = { range = 7.0 }"));
    expect_to_be_true(scene_undo_component_remove(editor->edit.undo, stone, turret) && editor_undo(editor));
    expect_to_be_true(library_put(1) && editor_game_lib_reload(editor));
    expect_to_be_true(!yworld_component_is_detached(tree->world, turret) && number_get(editor, stone, "TURRET", "range") == 7.0f);

    // Libraries that can't be used: everything stays.
    for (u32 version = 6; version <= 8; ++version) {
        expect_to_be_true(library_put(version));
        expect_to_be_false(editor_game_lib_reload(editor));
        expect_to_be_true(lib->state == EDITOR_GAME_LIB_BROKEN && lib->is_loaded && number_get(editor, stone, "TURRET", "range") == 7.0f);
    }
    u64 size = 0;
    void* bytes = filesystem_read_file(libraries[0], &size);
    const char* path = lib->places[0];
#ifdef _WIN32
    path = lib->places[1];
#endif
    expect_to_be_true(bytes && filesystem_write_file(path, bytes, size / 2));
    yfree(bytes);
    expect_to_be_false(editor_game_lib_reload(editor));
    expect_to_be_true(text_write(path, "no library"));
    expect_to_be_false(editor_game_lib_reload(editor));
    expect_to_be_true(library_put(0));
    expect_to_be_false(editor_game_lib_reload(editor));
    expect_to_be_true(lib->is_loaded && number_get(editor, stone, "TURRET", "range") == 7.0f);
    frame(&test);

    // What owns memory can't be converted where it is, so the scene is read again.
    expect_to_be_true(library_put(5) && editor_game_lib_reload(editor));
    stone = named(editor, "Stone");
    expect_to_be_true(number_get(editor, stone, "TURRET", "range") == 7.0f && strcmp(value_get(editor, stone, "ENEMY", "title"), "Rock") == 0);
    expect_to_be_true(editor->edit.selection.count == 1 && entity_handle_equals(editor->edit.selection.primary, stone));
    expect_to_be_true(library_put(1) && editor_game_lib_reload(editor));
    end(&test);
    return true;
}

static u8 reloading_keeps_memory(void) {
    if (library_count < 9) return BYPASS;
    TEST_EDITOR test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;
    expect_to_be_true(library_put(1));
    editor_game_lib_open(editor);
    expect_to_be_true(editor_scene_open(editor, MAIN));
    static const u32 versions[] = {2, 1, 4, 1, 5, 1};
    MEMORY_HEAP_STATS before = {0}, after = {0};
    YMEMORY_CHECKPOINT checkpoint = {0};
    YMEMORY_LEAK_SUMMARY blocks_before = {0}, blocks_after = {0};
    for (u32 round = 0; round < 60; ++round) {
        expect_to_be_true(library_put(versions[round % 6]) && editor_game_lib_reload(editor));
        frame(&test);
        if (round != 23) continue;
        ymemory_quarantine_flush();
        ymemory_heap_stats(&before);
        ymemory_collect_leaks(&blocks_before, 0, 0);
        checkpoint = ymemory_checkpoint_begin();
    }
    ymemory_quarantine_flush();
    ymemory_heap_stats(&after);
    ymemory_collect_leaks(&blocks_after, 0, 0);
    // The heap leaves up to 16 bytes with a block when they are too few for one of their own, so bytes can differ a little.
    const b8 is_same = blocks_after.leak_count == blocks_before.leak_count && after.used < before.used + 36 * 16;
    if (!is_same) {
        static YMEMORY_LEAK_ENTRY entries[64];
        const u32 entry_count = ymemory_checkpoint_diff(&checkpoint, 0, entries, 64);
        PRINT_ERROR("%lld bytes more after 36 reloads. New blocks:", (long long)(after.used - before.used));
        for (u32 i = 0; i < entry_count; ++i) PRINT_ERROR("  %llu bytes from %s:%u", (unsigned long long)entries[i].size, entries[i].file, entries[i].line);
    }
    expect_to_be_true(is_same);
    expect_to_be_true(number_get(editor, named(editor, "Stone"), "ENEMY", "health") == 50.0f && !editor_scene_is_unsaved(editor));
    end(&test);
    return true;
}

static u32 lines;
static i32 end_code;
static char last_line[64];
static void line_count(const char* line, void* user) {
    (void)user;
    ++lines;
    snprintf(last_line, sizeof(last_line), "%s", line);
}
static void end_note(i32 code, void* user) {
    (void)user;
    end_code = code;
}

static u8 processes_run(void) {
#ifdef _WIN32
    const char* const shell = "cmd";
    const char* const arguments_text = "/c";
#else
    const char* const shell = "sh";
    const char* const arguments_text = "-c";
#endif
    char path[VFS_PATH_MAX];
    if (!platform_process_find(shell, path)) return BYPASS;
    expect_to_be_false(platform_process_find("no_such_program_here", (char[VFS_PATH_MAX]){0}));
    const char* const arguments[] = {path, arguments_text, "echo one&& echo two words&& exit 3", 0};
    const PLATFORM_PROCESS_CONFIG config = {.arguments = arguments, .on_line = line_count, .on_end = end_note};
    lines = 0;
    end_code = -1;
    u32 process = 0;
    expect_to_be_true(platform_process_start(&config, &process) == PLATFORM_ERROR_SUCCESS && process);
    for (u32 i = 0; i < 500 && end_code < 0; ++i) {
        platform_process_update();
        platform_sleep(10);
    }
    expect_to_be_true(end_code == 3 && lines == 2 && strcmp(last_line, "two words") == 0);
#ifndef _WIN32
    // One that doesn't end by itself.
    const char* const endless[] = {path, arguments_text, "while true; do sleep 1; done", 0};
    end_code = -1;
    expect_to_be_true(platform_process_start(&(PLATFORM_PROCESS_CONFIG){.arguments = endless, .on_end = end_note}, &process) == PLATFORM_ERROR_SUCCESS);
    platform_process_stop(process);
    platform_process_update();
    expect_to_be_true(end_code == -1);
#endif
    return true;
}

#ifndef _WIN32
//START Play
// A game that is a shell script, so that it can end in every way there is.
#define PLAY_SCRIPT ".zig-cache/editor_test/play.sh"

static b8 play_script_set(TEST_EDITOR* test, const char* text) {
    char all[512];
    snprintf(all, sizeof(all), "#!/bin/sh\n%s\n", text);
    snprintf(test->editor->play.program, sizeof(test->editor->play.program), "%s", PLAY_SCRIPT);
    // A new file: the old one may still run.
    return (!filesystem_exists(PLAY_SCRIPT) || filesystem_remove(PLAY_SCRIPT)) && text_write(PLAY_SCRIPT, all) && chmod(PLAY_SCRIPT, 0755) == 0;
}

static b8 console_has(const EDITOR* editor, const char* part, E_LOG_LEVEL level) {
    const EDITOR_CONSOLE* console = &editor->console;
    for (u32 i = 0; i < console->count; ++i) {
        const EDITOR_CONSOLE_LINE* line = &console->lines[(console->first + i) % EDITOR_CONSOLE_LINES];
        if (line->level == level && strstr(line->text, part)) return true;
    }
    return false;
}

static void play_turn(TEST_EDITOR* test) {
    platform_process_update();
    editor_play_update(test->editor);
    platform_sleep(5);
}

// Until it has ended. 10 seconds at most.
static b8 play_ends(TEST_EDITOR* test) {
    for (u32 i = 0; i < 2000 && editor_play_is_running(test->editor); ++i) play_turn(test);
    return !editor_play_is_running(test->editor);
}

static b8 play_prints(TEST_EDITOR* test, const char* text) {
    for (u32 i = 0; i < 2000 && !console_has(test->editor, text, LOG_LEVEL_INFO); ++i) play_turn(test);
    return console_has(test->editor, text, LOG_LEVEL_INFO);
}

static b8 play_begin(TEST_EDITOR* test) {
    if (!begin(test)) return false;
    EDITOR* editor = test->editor;
    editor_console_create(&editor->console);
    ui_dock_init(&editor->dock);
    snprintf(editor->project.path, sizeof(editor->project.path), "%s", FOLDER "/project.yproj");
    snprintf(editor->project.entry_scene_path, sizeof(editor->project.entry_scene_path), "%s", LAMP);
    editor->project_saved = editor->project;
    return editor_scene_open(editor, MAIN);
}

static void play_end(TEST_EDITOR* test) {
    editor_play_close(test->editor);
    editor_console_destroy(&test->editor->console);
    end(test);
}

static u8 scenes_are_saved_and_played(void) {
    TEST_EDITOR test;
    expect_to_be_true(play_begin(&test));
    EDITOR* editor = test.editor;
    expect_to_be_true(play_script_set(&test, "echo \"args: $*\"\nprintf '\\033[1;33m[WARN]:  careful\\033[0m\\n'\necho '[INFO]:  well'\nexit 0"));
    edit_rename(&editor->edit, named(editor, "Stone"), "Rock");
    editor_request(editor, EDITOR_REQUEST_PLAY_SCENE, 0);
    frame(&test);
    // Saved first, without a question.
    expect_to_be_true(editor_play_is_running(editor) && !editor->scene_io.is_asking && has_text(MAIN, "name=\"Rock\"") && !editor_scene_is_unsaved(editor));
    expect_to_be_true(play_ends(&test) && !editor->play.failed);
    expect_to_be_true(console_has(editor, "[game] args: --run " FOLDER "/project.yproj --scene 11111111-0000-4000-8000-000000000002", LOG_LEVEL_INFO));
    expect_to_be_true(console_has(editor, "[game] [WARN]:  careful", LOG_LEVEL_WARNING) && console_has(editor, "well", LOG_LEVEL_INFO));
    // The entry scene is what the project's file says.
    expect_to_be_true(play_script_set(&test, "echo \"entry: $*.\""));
    edit_rename(&editor->edit, named(editor, "Rock"), "Pebble");
    editor_request(editor, EDITOR_REQUEST_PLAY, 0);
    frame(&test);
    expect_to_be_true(has_text(MAIN, "name=\"Pebble\"") && play_ends(&test));
    expect_to_be_true(console_has(editor, "entry: --run " FOLDER "/project.yproj.", LOG_LEVEL_INFO));
    // A new scene: the entry scene can be played, and nobody asks where to save.
    editor_scene_new(editor);
    editor_request(editor, EDITOR_REQUEST_PLAY, 0);
    frame(&test);
    expect_to_be_true(editor_play_is_running(editor) && !editor->scene_io.waits_for_dialog && play_ends(&test));
    // None to start with.
    editor->project.entry_scene_path[0] = 0;
    editor_request(editor, EDITOR_REQUEST_PLAY, 0);
    frame(&test);
    expect_to_be_false(editor_play_is_running(editor));
    play_end(&test);
    return true;
}

static u8 crashes_are_told(void) {
    TEST_EDITOR test;
    expect_to_be_true(play_begin(&test));
    EDITOR* editor = test.editor;
    static const struct {
        const char *script, *text;
    } ends[] = {
        {"echo '[ERROR]: out of cheese'\nkill -SEGV $$", "(SIGSEGV)"},
        {"kill -KILL $$", "SIGKILL"},
        {"echo 'Segmentation fault at address 0x8' >&2\nkill -ABRT $$", "It crashed: Segmentation fault at address 0x8."},
        {"exit 3", "code 3"},
    };
    edit_rename(&editor->edit, named(editor, "Stone"), "Rock");
    const ENTITY_HANDLE rock = named(editor, "Rock");
    edit_selection_set(&editor->edit, rock);
    for (u32 i = 0; i < sizeof(ends) / sizeof(ends[0]); ++i) {
        expect_to_be_true(play_script_set(&test, ends[i].script));
        editor_play_start(editor, false);
        expect_to_be_true(play_ends(&test) && editor->play.failed && console_has(editor, ends[i].text, LOG_LEVEL_ERROR));
        if (i == 0) expect_to_be_true(strcmp(editor->play.first_error, "out of cheese") == 0);
        // The editor is as it was.
        frame(&test);
        expect_to_be_true(entity_handle_equals(editor->edit.selection.primary, rock) && editor_scene_is_unsaved(editor));
    }
    expect_to_be_true(editor_undo(editor) && entity_handle_is_valid(named(editor, "Stone")));
    // A program that isn't there.
    snprintf(editor->play.program, sizeof(editor->play.program), "%s", "/no/such/program");
    editor_play_start(editor, false);
    expect_to_be_true(play_ends(&test));
    play_end(&test);
    return true;
}

static u8 games_are_stopped(void) {
    TEST_EDITOR test;
    expect_to_be_true(play_begin(&test));
    EDITOR* editor = test.editor;
    // It is asked, and can still do something.
    expect_to_be_true(play_script_set(&test, "trap 'echo saved; exit 0' TERM\necho ready\nwhile true; do sleep 0.02; done"));
    editor_play_start(editor, false);
    expect_to_be_true(play_prints(&test, "ready"));
    editor_play_stop(editor);
    expect_to_be_true(editor->play.state == EDITOR_PLAY_STOPS && play_ends(&test) && !editor->play.failed && console_has(editor, "saved", LOG_LEVEL_INFO));
    // Play while it runs: another one, after the first has ended.
    expect_to_be_true(play_script_set(&test, "trap 'exit 0' TERM\necho second\nwhile true; do sleep 0.02; done"));
    editor_play_start(editor, false);
    const u32 first = editor->play.process;
    expect_to_be_true(play_prints(&test, "second"));
    expect_to_be_true(play_script_set(&test, "trap '' TERM\necho third\nwhile true; do sleep 0.02; done"));
    editor_play_start(editor, false);
    expect_to_be_true(play_prints(&test, "third") && editor->play.process != first && editor->play.state == EDITOR_PLAY_RUNS);
    // This one doesn't listen: the second Stop ends it at once.
    editor_play_stop(editor);
    for (u32 i = 0; i < 20; ++i) play_turn(&test);
    expect_to_be_true(editor->play.state == EDITOR_PLAY_STOPS);
    editor_play_stop(editor);
    expect_to_be_true(!editor_play_is_running(editor) && !editor->play.process);
    // Or the time.
    editor_play_start(editor, false);
    for (u32 i = 0; i < 40; ++i) play_turn(&test);
    editor_play_stop(editor);
    editor->play.stop_time -= 10.0;
    play_turn(&test);
    expect_to_be_true(!editor_play_is_running(editor) && console_has(editor, "didn't answer", LOG_LEVEL_WARNING));
    // While the library is built, it waits. Inside a game there is no Play.
    editor->game_lib.process = 12345;
    editor_play_start(editor, false);
    expect_to_be_true(editor->play.state == EDITOR_PLAY_WAITS && !editor->play.process);
    editor->game_lib.process = 0;
    snprintf(editor->game_lib.build_error, sizeof(editor->game_lib.build_error), "no");
    editor_play_update(editor);
    expect_to_be_false(editor_play_is_running(editor));
    editor->game_lib.build_error[0] = 0;
    editor->is_embedded = true;
    editor_play_start(editor, false);
    expect_to_be_false(editor_play_is_running(editor));
    editor->is_embedded = false;
    play_end(&test);
    return true;
}
//END Play
#endif

static u8 files_are_watched(void) {
    const char* path = ".zig-cache/editor_test/watched.txt";
    filesystem_create_parent_folders(path);
    expect_to_be_true(text_write(path, "1"));
    const FILE_LOOK one = file_look_get(path);
    expect_to_be_true(one.exists && one.size == 1 && file_look_is_same(one, file_look_get(path)));
    platform_sleep(20);
    expect_to_be_true(text_write(path, "2"));
    expect_to_be_false(file_look_is_same(one, file_look_get(path)));
    expect_to_be_true(filesystem_remove(path) && !file_look_get(path).exists);
    return true;
}

static b8 is_shown(EDITOR* editor, const char* path, u32 count) {
    return strcmp(editor->scene_io.path, path) == 0 && editor_scene_tabs_count(editor) == count && editor->edit.tree && !editor->scene_io.is_asking;
}

static u8 views_are_kept(void) {
    TEST_EDITOR test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;
    PANEL_VIEWPORT_STATE* state = &editor->viewport;
    expect_to_be_true(editor_scene_open(editor, MAIN));
    viewport_camera_settings_load(editor);
    const VIEWPORT_PLACE place = {.target = {{{1.0f, 2.0f, 3.0f}}}, .yaw = 1.0f, .pitch = -0.5f, .distance = 7.0f, .is_orthographic = true};
    panel_viewport_place_set(state, &place);
    panel_viewport_view_keep(editor, 3);
    panel_viewport_place_set(state, &(VIEWPORT_PLACE){.distance = 2.0f});
    panel_viewport_view_keep(editor, 9);
    state->settings.fov_degrees = 45.0f;
    state->settings.turns_around = VIEWPORT_TURN_SELECTION;
    viewport_camera_end(editor);

    // The next time they are there again, each for its scene.
    panel_viewport_destroy(state);
    panel_viewport_init(state, 0, 0);
    expect_to_be_false(panel_viewport_view_go(editor, 3));
    viewport_camera_settings_load(editor);
    expect_to_be_true(state->settings.fov_degrees == 45.0f && state->settings.turns_around == VIEWPORT_TURN_SELECTION);
    expect_to_be_true(panel_viewport_view_go(editor, 3) && !panel_viewport_view_go(editor, 1));
    const VIEWPORT_PLACE now = panel_viewport_place_get(state);
    expect_to_be_true(now.is_orthographic && yabs(now.distance - 7.0f) < 0.01f && Vector3_compare(now.target, place.target, 0.01f) && yabs(now.yaw - 1.0f) < 0.001f);
    expect_to_be_true(editor_scene_open(editor, LAMP) && !panel_viewport_view_go(editor, 3));

    // A new camera sees what the view shows, as one step.
    panel_viewport_place_set(state, &(VIEWPORT_PLACE){.yaw = 0.5f, .pitch = -0.2f, .distance = 6.0f});
    const Vector3 own = state->camera.position;
    expect_to_be_true(panel_viewport_camera_put(editor, true));
    scene_tree_update(editor->edit.tree);
    const ENTITY_HANDLE camera = panel_viewport_scene_camera_get(editor);
    const CAMERA_COMP* lens = yworld_get(editor->edit.tree->world, camera, editor->edit.tree->camera);
    expect_to_be_true(lens && lens->fov_degrees == 45.0f && panel_viewport_look_through(editor, camera) && Vector3_compare(state->camera.position, own, 0.001f));
    expect_to_be_true(editor_undo(editor) && !yworld_is_alive(editor->edit.tree->world, camera));
    end(&test);
    return true;
}

static u8 scenes_have_tabs(void) {
    TEST_EDITOR test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;
    expect_to_be_true(editor_scene_open(editor, MAIN));
    const ENTITY_HANDLE stone = named(editor, "Stone");
    edit_rename(&editor->edit, stone, "Rock");
    edit_selection_set(&editor->edit, stone);
    frame(&test);  // unfolds what is above it
    panel_scene_tree_collapse(&editor->scene_tree_panel, editor->edit.root);
    editor->viewport.has_view = true;
    editor->viewport.distance = 3.0f;

    // Another one opens beside it, without a question.
    editor_request(editor, EDITOR_REQUEST_SCENE_OPEN, LAMP);
    frame(&test);
    expect_to_be_true(is_shown(editor, LAMP, 2) && !editor_scene_is_unsaved(editor) && !editor->edit.selection.count);
    expect_to_be_true(editor_scene_tab_is_unsaved(editor, 0) && editor_scene_tabs_are_unsaved(editor) && !entity_handle_is_valid(named(editor, "Rock")));
    const EDITOR_SCENE_OPEN away = editor_scene_tab_get(editor, 0);
    expect_to_be_true(away.tree && scene_tree_is_off(away.tree, away.root));

    // Back, by opening it again: everything is as it was, and undo goes on.
    editor_request(editor, EDITOR_REQUEST_SCENE_OPEN, MAIN);
    frame(&test);
    expect_to_be_true(is_shown(editor, MAIN, 2) && !scene_tree_is_off(editor->edit.tree, editor->edit.root) && editor->viewport.distance == 3.0f);
    expect_to_be_true(entity_handle_equals(editor->edit.selection.primary, stone) && editor->scene_tree_panel.collapsed_count == 1);
    expect_to_be_true(editor_undo(editor) && entity_handle_is_valid(named(editor, "Stone")) && editor_redo(editor));

    // A scene that can't be read leaves everything.
    expect_to_be_true(text_write("res://broken.y_scene", "{{{"));
    expect_to_be_true(!editor_scene_tab_open(editor, "res://broken.y_scene") && is_shown(editor, MAIN, 2) && entity_handle_is_valid(named(editor, "Rock")));

    // Files that move are known in all of them.
    editor_scene_tab_show(editor, 1);
    editor_scene_files_moved(editor, MAIN, "res://moved.y_scene");
    expect_to_be_true(editor_scene_tab_find(editor, "res://moved.y_scene") == 0);
    editor_scene_files_moved(editor, "res://moved.y_scene", MAIN);

    // Leaving asks about the one that isn't shown, and shows it.
    editor_request(editor, EDITOR_REQUEST_QUIT, 0);
    for (u32 i = 0; i < 3; ++i) frame(&test);
    expect_to_be_true(editor->scene_io.is_asking && editor->scene_io.request == EDITOR_REQUEST_QUIT && strcmp(editor->scene_io.path, MAIN) == 0);
    editor->scene_io.is_asking = false;
    editor->scene_io.request = EDITOR_REQUEST_NONE;
    editor->scene_tabs.back_to = -1;

    // All are saved, and the same one is shown as before.
    editor_scene_tab_show(editor, 1);
    editor_request(editor, EDITOR_REQUEST_SAVE_ALL, 0);
    for (u32 i = 0; i < 5; ++i) frame(&test);
    expect_to_be_true(has_text(MAIN, "name=\"Rock\"") && is_shown(editor, LAMP, 2) && !editor_scene_tabs_are_unsaved(editor) && !editor->scene_io.request);

    // The order, and the next one.
    editor_scene_tab_move(editor, 1, 0);
    expect_to_be_true(editor->scene_tabs.shown == 0 && editor_scene_tab_find(editor, MAIN) == 1);
    editor_scene_tabs_step(editor, -1);
    frame(&test);
    expect_to_be_true(is_shown(editor, MAIN, 2));

    // They are there again the next time, and only loaded when they are shown.
    frame(&test);
    editor_scene_tabs_close_all(editor);
    editor_scene_io_destroy(editor);
    expect_to_be_true(editor_scene_tabs_restore(editor) && is_shown(editor, MAIN, 2) && !editor_scene_tab_get(editor, 0).tree);
    expect_to_be_true(editor_scene_tab_show(editor, 0) && is_shown(editor, LAMP, 2) && entity_handle_is_valid(named(editor, "Lamp")));

    // Closing shows another one, and a new scene comes after the last.
    editor_request(editor, EDITOR_REQUEST_SCENE_CLOSE, 0);
    frame(&test);
    expect_to_be_true(is_shown(editor, MAIN, 1));
    editor_request(editor, EDITOR_REQUEST_SCENE_CLOSE, 0);
    frame(&test);
    expect_to_be_true(is_shown(editor, "", 1));
    end(&test);
    return true;
}

static void* version_test_system_start(b8 (*init)(u64*, void*, void*), void* config) {
    u64 size = 0;
    init(&size, 0, config);
    void* state = yallocate_aligned(size ? size : 1, 64, MEMORY_TAG_ENGINE);
    yzero_memory(state, size);
    return init(&size, state, config) ? state : 0;
}

static u8 editor_version_title_and_modals(void) {
    TEST_EDITOR test;
    expect_to_be_true(begin(&test));
    EDITOR* editor = test.editor;

    char expected[256];
    editor->has_project = false;
    editor_title_update(editor);
    snprintf(expected, sizeof(expected), "Ywmaa Editor v%s", yengine_version_string());
    expect_to_be_true(strcmp(editor->title, expected) == 0);

    editor->has_project = true;
    snprintf(editor->project.name, sizeof(editor->project.name), "Demo");
    editor_title_update(editor);
    snprintf(expected, sizeof(expected), "v%s", yengine_version_string());
    expect_to_be_true(strstr(editor->title, expected) != 0 && strstr(editor->title, "Demo") != 0);

    // Start the minimal asset/resource/job/event systems needed by editor_project_open.
    void* states[4] = {0};
    states[0] = version_test_system_start(event_system_init, 0);
    states[1] = version_test_system_start(resource_system_init, &(RESOURCE_SYSTEM_CONFIG){.max_loader_count = 16, .asset_base_path = FOLDER "/assets"});
    states[2] = version_test_system_start(job_system_init, &(JOB_SYSTEM_CONFIG){.frame_worker_count = 1, .io_worker_count = 1});
    states[3] = version_test_system_start(asset_system_init, 0);
    b8 ok = states[0] && states[1] && states[2] && states[3];

    if (ok) {
        const char* old_proj = FOLDER "/project.yproj";
        ok = text_write(old_proj,
                        "!version = 1\n"
                        "id = \"4a7c9e20-1b3d-4f6a-8c9e-0d1e2f3a4b5c\"\n"
                        "name = \"OldProj\"\n"
                        "engine_version = \"0.0.1\"\n");
        ok = ok && editor_project_open(editor, FOLDER);
        ok = ok && editor->version_modal.is_open && editor->version_modal.compat == YVERSION_COMPAT_OLDER_ENGINE;
        ok = ok && strcmp(editor->version_modal.project_version, "0.0.1") == 0;
        ok = ok && project_migrate_to_current_engine(&editor->project);
        editor->project_saved = editor->project;
        ok = ok && strcmp(editor->project.engine_version, yengine_version_string()) == 0;

        const char* future_proj =
            "!version = 1\n"
            "id = \"4a7c9e20-1b3d-4f6a-8c9e-0d1e2f3a4b5c\"\n"
            "name = \"NewProj\"\n"
            "engine_version = \"99.0.0\"\n";
        ok = ok && text_write(old_proj, future_proj);
        ok = ok && editor_project_open(editor, FOLDER);
        ok = ok && editor->version_modal.is_open && editor->version_modal.compat == YVERSION_COMPAT_NEWER_ENGINE;
        ok = ok && strcmp(editor->version_modal.project_version, "99.0.0") == 0;
        ok = ok && is_text(old_proj, future_proj);
    }

    job_system_drain();
    end(&test);
    if (states[3]) { asset_system_shutdown(states[3]); yfree(states[3]); }
    if (states[2]) { job_system_shutdown(states[2]); yfree(states[2]); }
    if (states[1]) { resource_system_shutdown(states[1]); yfree(states[1]); }
    if (states[0]) { event_system_shutdown(states[0]); yfree(states[0]); }
    vfs_unmount("cache");
    expect_to_be_true(ok);
    return true;
}

void editor_file_register_tests(void) {
    test_manager_register_test(scenes_are_saved, "Editor: scenes are opened and saved, without a change the file stays, and a failed save loses nothing");
    test_manager_register_test(changes_are_asked_about, "Editor: unsaved changes and changed files are asked about");
    test_manager_register_test(views_are_kept, "Editor: views and the settings of the camera are kept, and a new camera sees what the view shows");
    test_manager_register_test(scenes_have_tabs, "Editor: several scenes are open in tabs, each with its own undo");
    test_manager_register_test(scenes_in_scenes, "Editor: overrides, a changed base scene, branches and inherited scenes");
    test_manager_register_test(libraries_are_exchanged, "Editor: the game library is loaded again with other fields and types, and broken ones aren't");
    test_manager_register_test(reloading_keeps_memory, "Editor: loading the game library again and again doesn't need more memory");
    test_manager_register_test(processes_run, "Programs run and give their lines");
#ifndef _WIN32
    test_manager_register_test(scenes_are_saved_and_played, "Play: the open scene is saved first, and what the game prints is in the console");
    test_manager_register_test(crashes_are_told, "Play: the console says how a game ended, and the editor stays as it was");
    test_manager_register_test(games_are_stopped, "Play: games are asked to stop, started again, and ended if they don't answer");
#endif
    test_manager_register_test(files_are_watched, "Files are seen to change");
    test_manager_register_test(editor_version_title_and_modals, "Editor: window title shows engine version and mismatch modal triggers cleanly");
}
#endif  // YUI_YWMAA
