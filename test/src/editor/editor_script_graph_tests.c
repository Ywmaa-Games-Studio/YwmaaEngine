#include "editor_script_graph_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#if defined(YUI_YWMAA) && defined(YSCRIPT_GRAPH_ENABLED) && YSCRIPT_GRAPH_ENABLED

#include <assets/asset_registry.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <editor_internal.h>
#include <io/file_watch.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <scripting/yscript_graph_bridge.h>
#include <systems/asset_system.h>
#include <systems/job_system.h>
#include <systems/resource_system.h>
#include <ui/ui_core.h>

#include <stdio.h>
#include <string.h>

#define SG_TEST_FOLDER ".zig-cache/editor_script_graph_test"
#define SG_TEST_PATH   "res://scripts/visual_test.yscript"

static const char sg_initial_src[] =
    "var speed: float = 3.0;\n"
    "\n"
    "func on_update(dt: float) {\n"
    "    yhost_translate(self, Vector3(speed * dt, 0.0, 0.0));\n"
    "}\n";

static Vector2 sg_measure_text(void* user_data, const UI_TEXT_DESC* desc, f32 max_width) {
    (void)user_data;
    (void)max_width;
    return (Vector2){{{(f32)desc->length * 8.0f, 18.0f}}};
}

static void sg_remove_entry(const char* name, b8 is_folder, void* user) {
    char path[VFS_PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", (const char*)user, name);
    if (is_folder) filesystem_list(path, sg_remove_entry, path);
    filesystem_remove(path);
}

static void* sg_system_start(b8 (*init)(u64*, void*, void*), void* config) {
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

static u8 test_editor_script_graph_panel_roundtrip_undo_save(void) {
    if (!yname_system_init()) return false;
    if (filesystem_exists(SG_TEST_FOLDER)) {
        filesystem_list(SG_TEST_FOLDER, sg_remove_entry, SG_TEST_FOLDER);
        filesystem_remove(SG_TEST_FOLDER);
    }
    expect_to_be_true(filesystem_create_parent_folders(SG_TEST_FOLDER "/assets/scripts/x"));
    expect_to_be_true(filesystem_create_parent_folders(SG_TEST_FOLDER "/.ywmaa/cache/x"));
    expect_to_be_true(filesystem_write_file(SG_TEST_FOLDER "/assets/scripts/visual_test.yscript", sg_initial_src, strlen(sg_initial_src)));
    expect_to_be_true(vfs_mount("cache", SG_TEST_FOLDER "/.ywmaa/cache", false));

    void* states[4];
    states[0] = sg_system_start(event_system_init, 0);
    states[1] = sg_system_start(resource_system_init, &(RESOURCE_SYSTEM_CONFIG){.max_loader_count = 16, .asset_base_path = SG_TEST_FOLDER "/assets"});
    states[2] = sg_system_start(job_system_init, &(JOB_SYSTEM_CONFIG){.frame_worker_count = 1, .io_worker_count = 1});
    states[3] = sg_system_start(asset_system_init, 0);
    for (u32 i = 0; i < 4; ++i) expect_to_be_true(states[i] != 0);

    EDITOR* editor = yallocate_aligned(sizeof(EDITOR), 8, MEMORY_TAG_GAME);
    memset(editor, 0, sizeof(EDITOR));
    snprintf(editor->project.folder, sizeof(editor->project.folder), "%s", SG_TEST_FOLDER);
    editor->has_project = editor->is_open = true;
    editor_context_init(editor);
    panel_script_graph_init(&editor->script_graph);
    panel_asset_browser_init(&editor->asset_browser);
    panel_asset_inspector_init(&editor->asset_inspector);
    editor_assets_init(editor);
    editor_scene_tabs_init(editor);
    editor_materials_init(editor);
    editor->assets.can_change = true;

    UI_CONTEXT ui;
    ui_context_create(&(UI_CONFIG){.measure_text = sg_measure_text, .default_backend = UI_BACKEND_RENDERED}, &ui);
    ui_context_set_current(&ui);
    asset_registry_scan(resource_system_registry(), true, 0);

    expect_to_be_true(panel_script_graph_open_path(editor, SG_TEST_PATH));
    PANEL_SCRIPT_GRAPH_STATE* st = &editor->script_graph;
    expect_to_be_true(st->graph != 0 && !panel_script_graph_is_unsaved(editor));

    // Render both Script Graph and separate dockable Script Code panes cleanly.
    ui_input_set(&(UI_INPUT){.delta_time = 0.016f});
    ui_begin_frame(1100.0f, 680.0f);
    panel_script_graph_build(editor);
    panel_script_code_build(editor);
    ui_end_frame();

    // Live text edit with unknown `for` syntax and comment -> rebuilds graph with a Code fallback node.
    const char* live_edit =
        "# Keep comment\n"
        "var speed: float = 4.0;\n"
        "\n"
        "func on_update(dt: float) {\n"
        "    for (var i: int = 0; i < 2; i += 1) {\n"
        "        yhost_log(1, \"loop\");\n"
        "    }\n"
        "}\n";
    expect_to_be_true(panel_script_graph_apply_source(editor, live_edit, strlen(live_edit), true, "Live Edit", 0));
    expect_to_be_true(panel_script_graph_is_unsaved(editor));
    b8 saw_code = false;
    for (u32 i = 0; i < st->graph->node_count; ++i) {
        if (st->graph->nodes[i].kind == YSGRAPH_NODE_CODE) saw_code = true;
    }
    expect_to_be_true(saw_code);

    // Undo / Redo restores previous text cleanly.
    expect_to_be_true(panel_script_graph_undo(editor));
    expect_to_be_true(strstr(st->current_text, "yhost_translate") != 0);
    expect_to_be_true(panel_script_graph_redo(editor));
    expect_to_be_true(strstr(st->current_text, "# Keep comment") != 0);

    // Add an unwired draft node, save, verify pure `.yscript` + `.yscript.graph` sidecar written cleanly.
    expect_to_be_true(yscript_graph_node_add(st->graph, YSGRAPH_NODE_MATH, "+", (Vector2){{{420.0f, 220.0f}}}) != YSGRAPH_NONE);
    expect_to_be_true(panel_script_graph_save(editor));
    expect_to_be_false(panel_script_graph_is_unsaved(editor));
    expect_to_be_true(filesystem_exists(SG_TEST_FOLDER "/assets/scripts/visual_test.yscript.graph"));
    // Self-triggered watch event after Save must be ignored without flagging a conflict.
    panel_script_graph_file_changed(editor, st->file_watch);
    expect_to_be_false(st->external_conflict);

    // Test tick executes inside sandboxed VM with fuel guard and lights up active nodes.
    expect_to_be_true(panel_script_graph_test_tick(editor, 0.016f));
    expect_to_be_true(st->last_test_fuel > 0);
    b8 any_lit = false;
    for (u32 i = 0; i < st->graph->node_count; ++i) {
        if (st->graph->nodes[i].exec_highlight > 0.0f) any_lit = true;
    }
    expect_to_be_true(any_lit);

    // External file edit triggers live reload when graph is clean.
    const char* ext_src =
        "var speed: float = 9.0;\n"
        "func on_update(dt: float) {\n"
        "    yhost_log(1, \"external\");\n"
        "}\n";
    expect_to_be_true(filesystem_write_file(SG_TEST_FOLDER "/assets/scripts/visual_test.yscript", ext_src, strlen(ext_src)));
    panel_script_graph_file_changed(editor, st->file_watch);
    expect_to_be_true(strstr(st->current_text, "external") != 0);
    expect_to_be_false(panel_script_graph_is_unsaved(editor));

    // External edit while dirty sets non-blocking conflict banner with undoable Reload vs Keep Editor.
    const char* dirty_src =
        "var speed: float = 11.0;\n"
        "func on_update(dt: float) {\n"
        "    yhost_log(1, \"editor_edit\");\n"
        "}\n";
    expect_to_be_true(panel_script_graph_apply_source(editor, dirty_src, strlen(dirty_src), true, "Edit", 0));
    expect_to_be_true(panel_script_graph_is_unsaved(editor));
    const char* conflict_src =
        "var speed: float = 99.0;\n"
        "func on_update(dt: float) {\n"
        "    yhost_log(1, \"disk_conflict\");\n"
        "}\n";
    expect_to_be_true(filesystem_write_file(SG_TEST_FOLDER "/assets/scripts/visual_test.yscript", conflict_src, strlen(conflict_src)));
    panel_script_graph_file_changed(editor, st->file_watch);
    expect_to_be_true(st->external_conflict);
    expect_to_be_true(strstr(st->current_text, "editor_edit") != 0);

    // Keep Editor clears conflict while retaining editor edits.
    panel_script_graph_keep_editor(editor);
    expect_to_be_false(st->external_conflict);
    expect_to_be_true(panel_script_graph_is_unsaved(editor));

    // Reload from Disk applies disk version and is recoverable with Undo.
    expect_to_be_true(panel_script_graph_reload_from_disk(editor));
    expect_to_be_true(strstr(st->current_text, "disk_conflict") != 0);
    expect_to_be_false(panel_script_graph_is_unsaved(editor));
    expect_to_be_true(panel_script_graph_undo(editor));
    expect_to_be_true(strstr(st->current_text, "editor_edit") != 0);

    panel_script_graph_destroy(st);
    editor_scene_tabs_destroy(editor);
    editor_materials_destroy(editor);
    panel_asset_inspector_destroy(&editor->asset_inspector);
    panel_asset_browser_destroy(&editor->asset_browser);
    editor_assets_destroy(editor);
    editor_clipboard_destroy(editor);
    ui_context_destroy(&ui);
    yfree(editor);
    job_system_drain();
    asset_system_shutdown(states[3]);
    job_system_shutdown(states[2]);
    resource_system_shutdown(states[1]);
    event_system_shutdown(states[0]);
    file_watch_stop();
    vfs_unmount("cache");
    for (u32 i = 0; i < 4; ++i) yfree(states[i]);
    return true;
}

void editor_script_graph_register_tests(void) {
    test_manager_register_test(test_editor_script_graph_panel_roundtrip_undo_save, "Script Graph Panel: live bi-directional sync, Code node, undo/redo, save, and test tick");
}

#else

void editor_script_graph_register_tests(void) {}

#endif
