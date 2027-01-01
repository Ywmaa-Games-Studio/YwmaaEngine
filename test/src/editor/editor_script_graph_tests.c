#include "editor_script_graph_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#if defined(YUI_YWMAA) && defined(YSCRIPT_GRAPH_ENABLED) && YSCRIPT_GRAPH_ENABLED

#include <assets/asset_registry.h>
#include <core/logger.h>
#include <core/ymemory.h>
#include <core/yname.h>
#include <core/ystring.h>
#include <editor_code_keys.h>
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
    "    translate(Vector3(speed * dt, 0.0, 0.0));\n"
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
        "        log(\"loop\");\n"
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
    expect_to_be_true(strstr(st->current_text, "translate") != 0);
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
        "    log(\"external\");\n"
        "}\n";
    expect_to_be_true(filesystem_write_file(SG_TEST_FOLDER "/assets/scripts/visual_test.yscript", ext_src, strlen(ext_src)));
    panel_script_graph_file_changed(editor, st->file_watch);
    expect_to_be_true(strstr(st->current_text, "external") != 0);
    expect_to_be_false(panel_script_graph_is_unsaved(editor));

    // External edit while dirty sets non-blocking conflict banner with undoable Reload vs Keep Editor.
    const char* dirty_src =
        "var speed: float = 11.0;\n"
        "func on_update(dt: float) {\n"
        "    log(\"editor_edit\");\n"
        "}\n";
    expect_to_be_true(panel_script_graph_apply_source(editor, dirty_src, strlen(dirty_src), true, "Edit", 0));
    expect_to_be_true(panel_script_graph_is_unsaved(editor));
    const char* conflict_src =
        "var speed: float = 99.0;\n"
        "func on_update(dt: float) {\n"
        "    log(\"disk_conflict\");\n"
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

static u8 test_editor_anim_and_script_graph_unification(void) {
    if (!yname_system_init()) return false;
    const UI_THEME saved_theme = *ui_theme_get();
    UI_CONTEXT ui;
    ui_context_create(&(UI_CONFIG){.measure_text = sg_measure_text, .default_backend = UI_BACKEND_RENDERED}, &ui);
    ui_context_set_current(&ui);
    UI_THEME compact = ui_theme_default_dark();
    ui_theme_density_set(&compact, UI_DENSITY_COMPACT);
    ui_theme_set(&compact);

    EDITOR* editor = yallocate_aligned(sizeof(EDITOR), 8, MEMORY_TAG_GAME);
    memset(editor, 0, sizeof(EDITOR));
    panel_anim_graph_init(&editor->anim_graph);
    panel_script_graph_init(&editor->script_graph);

    // 1. Anim Graph Pose DAG link-drop from output socket -> filters Clip, auto-wires Blend 1D sample 0.
    PANEL_ANIM_GRAPH_STATE* ag = &editor->anim_graph;
    ag->doc = anim_graph_doc_create_default(asset_id_generate());
    expect_to_be_true(ag->doc != 0 && ag->doc->node_count >= 1);
    const u32 initial_nodes = ag->doc->node_count;
    ag->pose_graph_ui.has_link_drop = true;
    ag->pose_graph_ui.link_drop = (UI_GRAPH_LINK_DROP){
        .from_node = 0,
        .from_socket = 0,
        .from_is_output = true,
        .drop_world_pos = {{{260.0f, 120.0f}}},
        .drop_screen_pos = {{{300.0f, 200.0f}}},
    };
    ui_input_set(&(UI_INPUT){.delta_time = 0.016f});
    ui_begin_frame(1100.0f, 680.0f);
    panel_anim_graph_build(editor);
    ui_end_frame();
    expect_to_be_true(ag->has_pending_drop && !ag->pending_drop_is_sm);
    expect_to_be_true(ui_popup_top() != UI_ID_NONE);

    // Pick "Blend 1D" (first visible item because Clip is hidden for output drops) via Enter.
    ui_event_key(UI_KEY_ENTER, 0);
    ui_input_set(&(UI_INPUT){.delta_time = 0.016f});
    ui_begin_frame(1100.0f, 680.0f);
    panel_anim_graph_build(editor);
    ui_end_frame();
    expect_should_be(initial_nodes + 1, ag->doc->node_count);
    expect_should_be(YANIM_NODE_BLEND_1D, ag->doc->nodes[initial_nodes].type);
    expect_should_be(1, ag->doc->nodes[initial_nodes].blend1d.sample_count);
    expect_to_be_true(strcmp(ag->doc->nodes[initial_nodes].blend1d.samples[0].node, ag->doc->nodes[0].name) == 0);
    expect_to_be_false(ag->has_pending_drop);

    // 2. Anim Graph link-drop from Output Pose input socket -> spawns Clip wired to doc->output_node.
    ag->pose_graph_ui.has_link_drop = true;
    ag->pose_graph_ui.link_drop = (UI_GRAPH_LINK_DROP){
        .from_node = ANIM_DOC_OUTPUT_NODE_ID,
        .from_socket = 0,
        .from_is_output = false,
        .drop_world_pos = {{{180.0f, 260.0f}}},
        .drop_screen_pos = {{{260.0f, 280.0f}}},
    };
    ui_input_set(&(UI_INPUT){.delta_time = 0.016f});
    ui_begin_frame(1100.0f, 680.0f);
    panel_anim_graph_build(editor);
    ui_end_frame();
    expect_to_be_true(ag->has_pending_drop && !ag->pending_drop.from_is_output);
    ui_event_key(UI_KEY_ENTER, 0);
    ui_input_set(&(UI_INPUT){.delta_time = 0.016f});
    ui_begin_frame(1100.0f, 680.0f);
    panel_anim_graph_build(editor);
    ui_end_frame();
    expect_should_be(initial_nodes + 2, ag->doc->node_count);
    expect_should_be(YANIM_NODE_CLIP, ag->doc->nodes[initial_nodes + 1].type);
    expect_to_be_true(strcmp(ag->doc->output_node, ag->doc->nodes[initial_nodes + 1].name) == 0);

    // 3. Anim Graph State Machine link-drop from Any State -> creates new state + transition from "*".
    const i32 sm_idx = anim_graph_doc_node_add(ag->doc, YANIM_NODE_STATE_MACHINE, "SM", (Vector2){{{40.0f, 40.0f}}});
    expect_to_be_true(sm_idx >= 0);
    ag->in_sm_view = true;
    ag->active_sm_node = (u32)sm_idx;
    ag->sm_graph_ui.has_link_drop = true;
    ag->sm_graph_ui.link_drop = (UI_GRAPH_LINK_DROP){
        .from_node = ANIM_DOC_ANY_STATE_ID,
        .from_socket = 0,
        .from_is_output = true,
        .drop_world_pos = {{{280.0f, 120.0f}}},
        .drop_screen_pos = {{{360.0f, 200.0f}}},
    };
    ui_input_set(&(UI_INPUT){.delta_time = 0.016f});
    ui_begin_frame(1100.0f, 680.0f);
    panel_anim_graph_build(editor);
    ui_end_frame();
    expect_to_be_true(ag->has_pending_drop && ag->pending_drop_is_sm);
    ui_event_key(UI_KEY_ENTER, 0);
    ui_input_set(&(UI_INPUT){.delta_time = 0.016f});
    ui_begin_frame(1100.0f, 680.0f);
    panel_anim_graph_build(editor);
    ui_end_frame();
    const ANIM_DOC_NODE* sm = &ag->doc->nodes[sm_idx];
    expect_should_be(1, sm->sm.state_count);
    expect_should_be(1, sm->sm.transition_count);
    expect_to_be_true(strcmp(sm->sm.transitions[0].from_state, "*") == 0);
    expect_to_be_true(strcmp(sm->sm.transitions[0].to_state, sm->sm.states[0].name) == 0);

    // 4. Script Graph preserves multi-selection across frames and switches presets cleanly.
    PANEL_SCRIPT_GRAPH_STATE* sg = &editor->script_graph;
    sg->graph = yscript_graph_from_source(sg_initial_src, strlen(sg_initial_src), 0);
    expect_to_be_true(sg->graph != 0);
    const u32 n1 = yscript_graph_node_add(sg->graph, YSGRAPH_NODE_MATH, "+", (Vector2){{{100.0f, 100.0f}}});
    const u32 n2 = yscript_graph_node_add(sg->graph, YSGRAPH_NODE_MATH, "*", (Vector2){{{260.0f, 100.0f}}});
    expect_to_be_true(n1 != YSGRAPH_NONE && n2 != YSGRAPH_NONE);
    for (u32 i = 0; i < sg->graph->node_count; ++i) {
        sg->graph->nodes[i].selected = (sg->graph->nodes[i].id == n1 || sg->graph->nodes[i].id == n2);
    }
    sg->selected_node_id = n1;
    ui_graph_preset_set(&sg->graph_ui, UI_GRAPH_PRESET_TOUCH);
    expect_should_be(UI_GRAPH_PRESET_TOUCH, ui_graph_preset_resolve(&sg->graph_ui));
    ui_input_set(&(UI_INPUT){.delta_time = 0.016f});
    ui_begin_frame(1100.0f, 680.0f);
    panel_script_graph_build(editor);
    ui_end_frame();
    const i32 i1 = yscript_graph_node_find(sg->graph, n1);
    const i32 i2 = yscript_graph_node_find(sg->graph, n2);
    expect_to_be_true(i1 >= 0 && i2 >= 0);
    expect_to_be_true(sg->graph->nodes[i1].selected && sg->graph->nodes[i2].selected);
    ui_graph_preset_set(&sg->graph_ui, UI_GRAPH_PRESET_BLENDER);
    expect_should_be(UI_GRAPH_PRESET_BLENDER, ui_graph_preset_resolve(&sg->graph_ui));

    panel_anim_graph_destroy(ag);
    panel_script_graph_destroy(sg);
    ui_theme_set(&saved_theme);
    ui_context_destroy(&ui);
    yfree(editor);
    return true;
}

static u8 test_editor_script_code_ide_and_debugger(void) {
    if (!yname_system_init()) return false;
    if (filesystem_exists(SG_TEST_FOLDER "_ide")) {
        filesystem_list(SG_TEST_FOLDER "_ide", sg_remove_entry, SG_TEST_FOLDER "_ide");
        filesystem_remove(SG_TEST_FOLDER "_ide");
    }
    expect_to_be_true(filesystem_create_parent_folders(SG_TEST_FOLDER "_ide/.ywmaa/x"));
    const char* api_json =
        "{\"components\":[{\"name\":\"Stamina\",\"doc\":\"Energy pool\",\"properties\":[{\"name\":\"current\",\"type\":\"float\",\"doc\":\"Current stamina\"}]}]}";
    expect_to_be_true(filesystem_write_file(SG_TEST_FOLDER "_ide/.ywmaa/yscript_api.json", api_json, strlen(api_json)));

    const char* script_src =
        "var speed: float = 3.0;\n"           // line 1
        "func calc(x: float) -> float {\n"    // line 2
        "    return x * 2.0;\n"               // line 3
        "}\n"                                 // line 4
        "func on_update(dt: float) {\n"       // line 5
        "    var d: float = speed * dt;\n"    // line 6
        "    var total: float = calc(d);\n"   // line 7
        "    speed = total;\n"                // line 8
        "}\n";                                // line 9

    EDITOR* editor = yallocate_aligned(sizeof(EDITOR), 8, MEMORY_TAG_GAME);
    memset(editor, 0, sizeof(EDITOR));
    snprintf(editor->project.folder, sizeof(editor->project.folder), "%s", SG_TEST_FOLDER "_ide");
    editor->has_project = editor->is_open = true;
    editor_context_init(editor);
    panel_script_graph_init(&editor->script_graph);
    PANEL_SCRIPT_GRAPH_STATE* st = &editor->script_graph;
    st->graph = yscript_graph_from_source(script_src, strlen(script_src), 0);
    st->current_text = string_duplicate(script_src);
    st->saved_text = string_duplicate(script_src);

    UI_CONTEXT ui;
    ui_context_create(&(UI_CONFIG){.measure_text = sg_measure_text, .default_backend = UI_BACKEND_RENDERED}, &ui);
    ui_context_set_current(&ui);

    // Build Script Code pane -> attaches syntax highlight runs and loads API JSON.
    ui_input_set(&(UI_INPUT){.delta_time = 0.016f});
    ui_begin_frame(1100.0f, 680.0f);
    panel_script_code_build(editor);
    ui_end_frame();
    UI_BOX* area = ui_box_from_id(st->code.area_id);
    expect_to_be_true(area != 0 && area->run_count > 0);
    expect_to_be_true((area->flags & UI_BOX_FLAG_ACCEPT_TAB) != 0);
    expect_to_be_true(st->code.api_catalog.component_count >= 1U);

    // Tab while focused in Script Code inserts 4 spaces and keeps focus inside the editor.
    ui_focus_set(st->code.area_id);
    ui.focus_edit = (UI_TEXT_EDIT_STATE){.cursor = 0, .anchor = 0};
    ui_event_key(UI_KEY_TAB, 0);
    ui_input_set(&(UI_INPUT){.delta_time = 0.016f});
    ui_begin_frame(1100.0f, 680.0f);
    panel_script_code_build(editor);
    ui_end_frame();
    expect_should_be(st->code.area_id, ui_focus_get());
    expect_to_be_true(strncmp(st->code_buf, "    var speed", 13) == 0);
    ui_event_key(UI_KEY_TAB, UI_MODIFIER_SHIFT);
    ui_input_set(&(UI_INPUT){.delta_time = 0.016f});
    ui_begin_frame(1100.0f, 680.0f);
    panel_script_code_build(editor);
    ui_end_frame();
    expect_should_be(st->code.area_id, ui_focus_get());
    expect_to_be_true(strncmp(st->code_buf, "var speed", 9) == 0);

    // Toggle breakpoint on line 7 -> syncs directly to graph node on line 7.
    expect_to_be_true(yscript_graph_breakpoint_toggle_line(st->graph, 7U));
    b8 bp_on_node = false;
    for (u32 i = 0; i < st->graph->node_count; ++i) {
        if (st->graph->nodes[i].source_line == 7U && st->graph->nodes[i].has_breakpoint) bp_on_node = true;
    }
    expect_to_be_true(bp_on_node);

    // Start interactive debug session -> pauses at line 7 and marks graph node current.
    expect_to_be_true(panel_script_code_debug_start(editor, false, 0.5f));
    YSCRIPT_DEBUG_STATE ds = {0};
    expect_to_be_true(script_yscript_debug_state_get(st->code.dbg.rt, st->code.dbg.inst, &ds));
    expect_to_be_true(ds.paused && ds.paused_line == 7U);
    b8 cur_on_node = false;
    for (u32 i = 0; i < st->graph->node_count; ++i) {
        if (st->graph->nodes[i].source_line == 7U && st->graph->nodes[i].is_debug_current) cur_on_node = true;
    }
    expect_to_be_true(cur_on_node);

    // Add watch expression & step into `calc`, then continue to finish.
    expect_to_be_true(panel_script_code_watch_add(editor, "d"));
    expect_to_be_true(panel_script_code_debug_step(editor, YSCRIPT_DEBUG_STEP_INTO));
    expect_to_be_true(script_yscript_debug_state_get(st->code.dbg.rt, st->code.dbg.inst, &ds));
    expect_to_be_true(ds.paused && strcmp(ds.paused_func, "calc") == 0);
    char wval[128], wtyp[32];
    expect_to_be_true(script_yscript_debug_eval_watch(st->code.dbg.rt, st->code.dbg.inst, 0, "x", wval, sizeof(wval), wtyp, sizeof(wtyp)));
    expect_to_be_true(strcmp(wval, "1.5") == 0);

    // Build both panes while paused with drawer open.
    ui_input_set(&(UI_INPUT){.delta_time = 0.016f});
    ui_begin_frame(1100.0f, 680.0f);
    panel_script_code_build(editor);
    panel_script_graph_build(editor);
    ui_end_frame();

    expect_to_be_true(panel_script_code_debug_continue(editor, 0.5f));
    panel_script_code_debug_stop(editor);

    // Inline diagnostic appears when editing invalid code; autocomplete completes & applies.
    const char* bad_src = "func on_update(dt: float) {\n    var x: float = ;\n}\n";
    expect_to_be_true(panel_script_graph_apply_source(editor, bad_src, strlen(bad_src), false, "Bad", 0));
    const YSCRIPT_ANALYSIS_DIAG* diags = 0;
    expect_to_be_true(yscript_analysis_diagnostics(st->code.analysis, &diags) >= 1U);

    // Completion apply test.
    const char* ac_src = "func on_update(dt: float) {\n    tran\n}\n";
    expect_to_be_true(panel_script_graph_apply_source(editor, ac_src, strlen(ac_src), false, "AC", 0));
    const u32 cur = (u32)(strstr(ac_src, "tran") - ac_src) + 4U;
    st->code.ac_count = yscript_analysis_complete(st->code.analysis, &st->code.api_catalog, cur, st->code.ac_items, SC_MAX_COMPLETIONS, &st->code.ac_replace_start, &st->code.ac_replace_end);
    u32 tr_idx = 0;
    b8 found_tr = false;
    for (u32 i = 0; i < st->code.ac_count; ++i) {
        if (strcmp(st->code.ac_items[i].label, "translate") == 0) { tr_idx = i; found_tr = true; break; }
    }
    expect_to_be_true(found_tr);
    expect_to_be_true(panel_script_code_apply_completion(editor, tr_idx));
    expect_to_be_true(strstr(st->code_buf, "translate") != 0);

    panel_script_graph_destroy(st);
    ui_context_destroy(&ui);
    yfree(editor);
    if (filesystem_exists(SG_TEST_FOLDER "_ide")) {
        filesystem_list(SG_TEST_FOLDER "_ide", sg_remove_entry, SG_TEST_FOLDER "_ide");
        filesystem_remove(SG_TEST_FOLDER "_ide");
    }
    return true;
}

// A "|" in a text is the caret, and a "[" the other end of what is selected.
static b8 code_key_gives(const char* before, E_UI_KEY key, u32 modifiers, const char* after) {
    char text[512], got[520];
    UI_TEXT_EDIT_STATE state = {0};
    u32 length = 0;
    b8 has_anchor = false;
    for (const char* c = before; *c; ++c) {
        if (*c == '|') state.cursor = length;
        else if (*c == '[') state.anchor = length, has_anchor = true;
        else text[length++] = *c;
    }
    text[length] = 0;
    if (!has_anchor) state.anchor = state.cursor;
    UI_TEXT_EDIT_BUFFER edit = {.text = text, .length = length, .capacity = sizeof(text), .is_multiline = true};
    const UI_KEY_EVENT event = {.type = UI_KEY_EVENT_KEY, .key = key, .modifiers = modifiers};
    (void)editor_code_key_apply(&edit, &state, &event);
    u32 count = 0;
    for (u32 i = 0; i <= edit.length; ++i) {
        if (state.anchor == i && state.anchor != state.cursor) got[count++] = '[';
        if (state.cursor == i) got[count++] = '|';
        if (i < edit.length) got[count++] = text[i];
    }
    got[count] = 0;
    if (strcmp(got, after) == 0) return true;
    PRINT_ERROR("Key %u (modifiers %u): got\n%s\ninstead of\n%s", key, modifiers, got, after);
    return false;
}

static u8 test_editor_code_keys(void) {
    const u32 ctrl = UI_MODIFIER_SHORTCUT, shift = UI_MODIFIER_SHIFT, alt = UI_MODIFIER_ALT;
    // Lines: move, delete, duplicate, join.
    expect_to_be_true(code_key_gives("a\nb|b\nc", UI_KEY_UP, alt, "b|b\na\nc"));
    expect_to_be_true(code_key_gives("a\nb|b\nc", UI_KEY_DOWN, alt, "a\nc\nb|b"));
    expect_to_be_true(code_key_gives("a|\nb", UI_KEY_UP, alt, "a|\nb"));
    expect_to_be_true(code_key_gives("a\nb|b\nc", UI_KEY_K, ctrl | shift, "a\nc|"));
    expect_to_be_true(code_key_gives("a|a\nb", UI_KEY_DOWN, ctrl | alt, "aa\na|a\nb"));
    // Comments: on, and off again.
    expect_to_be_true(code_key_gives("    a|b", UI_KEY_K, ctrl, "    # a|b"));
    expect_to_be_true(code_key_gives("    # a|b", UI_KEY_SLASH, ctrl, "    a|b"));
    // Indents.
    expect_to_be_true(code_key_gives("[a\nb|", UI_KEY_TAB, 0, "[    a\n    b|"));
    expect_to_be_true(code_key_gives("    a|", UI_KEY_TAB, shift, "a|"));
    expect_to_be_true(code_key_gives("{|", UI_KEY_ENTER, 0, "{\n    |"));
    // New lines around this one.
    expect_to_be_true(code_key_gives("a|b\nc", UI_KEY_ENTER, ctrl, "ab\n|\nc"));
    expect_to_be_true(code_key_gives("c\na|b", UI_KEY_ENTER, ctrl | shift, "c\n|\nab"));
    // Words, and upper and lower case.
    expect_to_be_true(code_key_gives("one tw|o", UI_KEY_G, alt, "one [two|"));
    expect_to_be_true(code_key_gives("[ab|", UI_KEY_F4, shift, "[AB|"));
    expect_to_be_true(code_key_gives("[AB|", UI_KEY_F5, shift, "[ab|"));
    expect_to_be_true(code_key_gives("[ab|", UI_KEY_F6, shift, "[Ab|"));

    char text[128] = "a_b = a + \"a\" # a\nA = a";
    UI_TEXT_EDIT_BUFFER edit = {.text = text, .length = (u32)strlen(text), .capacity = sizeof(text), .is_multiline = true};
    UI_TEXT_EDIT_STATE state = {0};
    expect_should_be(2U, editor_code_name_replace(&edit, &state, "a", "long"));
    expect_to_be_true(strcmp(text, "a_b = long + \"a\" # a\nA = long") == 0);
    u32 at = 0, index = 0;
    expect_to_be_true(editor_code_find(text, edit.length, "LONG", 7, false, false, &at) && at == 25U);
    expect_to_be_true(editor_code_find(text, edit.length, "long", 25U, true, true, &at) && at == 6U);
    expect_to_be_true(editor_code_find(text, edit.length, "long", 26U, false, true, &at) && at == 6U);  // around the end
    expect_to_be_false(editor_code_find(text, edit.length, "LONG", 0, false, true, &at));
    expect_should_be(2U, editor_code_find_count(text, edit.length, "long", true, 25U, &index));
    expect_should_be(2U, index);
    expect_should_be(2U, editor_code_replace_all(&edit, &state, "long", "x", true));
    expect_to_be_true(strcmp(text, "a_b = x + \"a\" # a\nA = x") == 0);
    return true;
}

static void sg_code_frame(EDITOR* editor) {
    ui_input_set(&(UI_INPUT){.delta_time = 0.016f});
    ui_begin_frame(1100.0f, 680.0f);
    panel_script_code_build(editor);
    ui_end_frame();
}

static void sg_code_type(EDITOR* editor, const char* text) {
    for (const char* c = text; *c; ++c) {
        ui_event_char((u32)(u8)*c);
        sg_code_frame(editor);
    }
}

static void sg_code_press(EDITOR* editor, E_UI_KEY key, u32 modifiers) {
    ui_event_key(key, modifiers);
    sg_code_frame(editor);
    sg_code_frame(editor);
}

static u8 test_editor_script_code_keys_in_pane(void) {
    if (!yname_system_init()) return false;
    const char* source = "func on_update(dt: float) {\n    \n}\n";
    EDITOR* editor = yallocate_aligned(sizeof(EDITOR), 8, MEMORY_TAG_GAME);
    memset(editor, 0, sizeof(EDITOR));
    editor->is_open = true;
    editor_context_init(editor);
    panel_script_graph_init(&editor->script_graph);
    PANEL_SCRIPT_GRAPH_STATE* st = &editor->script_graph;
    PANEL_SCRIPT_CODE_STATE* code = &st->code;
    st->graph = yscript_graph_from_source(source, strlen(source), 0);
    st->current_text = string_duplicate(source);
    st->saved_text = string_duplicate(source);
    UI_CONTEXT ui;
    ui_context_create(&(UI_CONFIG){.measure_text = sg_measure_text, .default_backend = UI_BACKEND_RENDERED}, &ui);
    ui_context_set_current(&ui);
    sg_code_frame(editor);
    ui_focus_set(code->area_id);
    ui.focus_edit = (UI_TEXT_EDIT_STATE){.cursor = 32, .anchor = 32};
    sg_code_frame(editor);

    // Typing opens the list; Enter puts in what is chosen, with the caret where its arguments go, and doesn't make a line.
    sg_code_type(editor, "transl");
    expect_to_be_true(code->ac_open && code->ac_count > 0);
    expect_to_be_true(strcmp(code->ac_items[0].label, "translate") == 0);
    sg_code_press(editor, UI_KEY_ENTER, 0);
    expect_to_be_false(code->ac_open);
    expect_to_be_true(strstr(st->code_buf, "{\n    translate()\n}") != 0);
    expect_should_be(32U + 10U, ui.focus_edit.cursor);

    // Escape closes it, and Ctrl+Space opens it again. Down goes to the next one.
    sg_code_type(editor, "d");
    expect_to_be_true(code->ac_open);
    sg_code_press(editor, UI_KEY_ESCAPE, 0);
    expect_to_be_false(code->ac_open);
    expect_should_be(code->area_id, ui_focus_get());
    sg_code_press(editor, UI_KEY_SPACE, UI_MODIFIER_SHORTCUT);
    expect_to_be_true(code->ac_open && code->ac_count > 1);
    sg_code_press(editor, UI_KEY_DOWN, 0);
    expect_should_be(1, code->ac_selected);
    sg_code_press(editor, UI_KEY_UP, 0);
    sg_code_press(editor, UI_KEY_UP, 0);
    expect_should_be((i32)code->ac_count - 1, code->ac_selected);
    sg_code_press(editor, UI_KEY_ESCAPE, 0);

    // Tab takes the place of the whole word.
    ui.focus_edit = (UI_TEXT_EDIT_STATE){.cursor = 35, .anchor = 35};  // tra|nslate
    sg_code_press(editor, UI_KEY_SPACE, UI_MODIFIER_SHORTCUT);
    expect_to_be_true(code->ac_open);
    for (u32 i = 0; i < code->ac_count && strcmp(code->ac_items[code->ac_selected].label, "translate") != 0; ++i) sg_code_press(editor, UI_KEY_DOWN, 0);
    sg_code_press(editor, UI_KEY_TAB, 0);
    expect_to_be_true(strstr(st->code_buf, "{\n    translate(d)\n}") != 0);

    // Undo goes back over it, also when the text area itself knows nothing anymore.
    sg_code_press(editor, UI_KEY_K, UI_MODIFIER_SHORTCUT);
    expect_to_be_true(strstr(st->code_buf, "#") != 0);
    sg_code_press(editor, UI_KEY_Z, UI_MODIFIER_SHORTCUT);
    expect_to_be_true(strstr(st->code_buf, "#") == 0);
    expect_to_be_true(strcmp(st->code_buf, st->current_text) == 0);

    // Breakpoint, find, go to a line.
    ui.focus_edit = (UI_TEXT_EDIT_STATE){.cursor = 33, .anchor = 33};
    sg_code_press(editor, UI_KEY_F9, 0);
    expect_to_be_true(yscript_graph_breakpoint_has_line(st->graph, 2U));
    sg_code_press(editor, UI_KEY_F, UI_MODIFIER_SHORTCUT);
    expect_should_be(SCRIPT_CODE_BAR_FIND, code->bar);
    expect_should_not_be(code->area_id, ui_focus_get());
    sg_code_type(editor, "dt");
    expect_should_be(15U, code->found_start);
    sg_code_press(editor, UI_KEY_ESCAPE, 0);
    expect_should_be(SCRIPT_CODE_BAR_NONE, code->bar);
    expect_should_be(code->area_id, ui_focus_get());
    expect_to_be_true(ui.focus_edit.anchor == 15U && ui.focus_edit.cursor == 17U);
    snprintf(code->find_buf, sizeof(code->find_buf), "t");
    ui.focus_edit = (UI_TEXT_EDIT_STATE){.cursor = 0, .anchor = 0};
    sg_code_press(editor, UI_KEY_F3, 0);
    const u32 first = ui.focus_edit.anchor;
    sg_code_press(editor, UI_KEY_F3, 0);
    expect_to_be_true(ui.focus_edit.anchor > first);
    sg_code_press(editor, UI_KEY_F3, UI_MODIFIER_SHIFT);
    expect_should_be(first, ui.focus_edit.anchor);
    sg_code_press(editor, UI_KEY_G, UI_MODIFIER_SHORTCUT);
    sg_code_type(editor, "3");
    sg_code_press(editor, UI_KEY_ENTER, 0);
    expect_should_be((u32)(strchr(st->code_buf, '}') - st->code_buf), ui.focus_edit.cursor);

    panel_script_graph_destroy(st);
    ui_context_destroy(&ui);
    yfree(editor);
    return true;
}

static const UI_BOX* sg_box_find(const UI_CONTEXT* ui, const char* name) {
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

static void sg_frame(EDITOR* editor, const UI_INPUT* input) {
    ui_input_set(input);
    ui_begin_frame(1100.0f, 680.0f);
    panel_script_graph_build(editor);
    ui_end_frame();
}

static b8 sg_click(EDITOR* editor, UI_CONTEXT* ui, const char* name) {
    const UI_BOX* box = sg_box_find(ui, name);
    if (!box) return false;
    const Vector2 pt = {{{box->rect.x + box->rect.w * 0.5f, box->rect.y + box->rect.h * 0.5f}}};
    UI_INPUT down = {.delta_time = 0.016f, .pointers = {{.position = pt, .buttons = UI_POINTER_BUTTON_LEFT}}, .pointer_count = 1};
    UI_INPUT up = {.delta_time = 0.016f, .pointers = {{.position = pt, .buttons = 0}}, .pointer_count = 1};
    sg_frame(editor, &down);
    sg_frame(editor, &up);
    return true;
}

static u8 test_editor_script_graph_categorized_add_menu(void) {
    if (!yname_system_init()) return false;
    const UI_THEME saved_theme = *ui_theme_get();
    UI_CONTEXT ui;
    ui_context_create(&(UI_CONFIG){.measure_text = sg_measure_text, .default_backend = UI_BACKEND_RENDERED}, &ui);
    ui_context_set_current(&ui);
    UI_THEME compact = ui_theme_default_dark();
    ui_theme_density_set(&compact, UI_DENSITY_COMPACT);
    ui_theme_set(&compact);

    EDITOR* editor = yallocate_aligned(sizeof(EDITOR), 8, MEMORY_TAG_GAME);
    memset(editor, 0, sizeof(EDITOR));
    panel_script_graph_init(&editor->script_graph);
    PANEL_SCRIPT_GRAPH_STATE* st = &editor->script_graph;
    st->graph = yscript_graph_from_source(sg_initial_src, strlen(sg_initial_src), 0);
    expect_to_be_true(st->graph != 0);
    const u32 orig_nodes = st->graph->node_count;
    UI_INPUT idle = {.delta_time = 0.016f};

    // Open categorized Add menu and verify fixed width, scrollable body, and category rows.
    st->add_menu_requested = true;
    st->add_menu_pos = (Vector2){{{200.0f, 120.0f}}};
    st->add_world_pos = (Vector2){{{260.0f, 180.0f}}};
    sg_frame(editor, &idle);
    sg_frame(editor, &idle);
    const UI_BOX* menu = sg_box_find(&ui, "##sg_add_menu");
    const UI_BOX* scroll = sg_box_find(&ui, "##add_scroll");
    expect_to_be_true(menu != 0 && menu->rect.w >= 240.0f && menu->rect.w <= 320.0f);
    expect_to_be_true(scroll != 0 && scroll->rect.h > 0.0f && scroll->rect.h <= 340.0f);
    expect_to_be_true(sg_box_find(&ui, "Flow") != 0);
    expect_to_be_true(sg_box_find(&ui, "Transform") != 0);
    expect_to_be_true(sg_box_find(&ui, "Math") != 0);
    expect_to_be_true(sg_box_find(&ui, "Variables") != 0);

    // Click "Math" category submenu -> click "Add (+)" -> spawns a Math node.
    expect_to_be_true(sg_click(editor, &ui, "Math"));
    sg_frame(editor, &idle);
    expect_to_be_true(sg_click(editor, &ui, "Add (+)"));
    expect_should_be(orig_nodes + 1, st->graph->node_count);
    expect_should_be(YSGRAPH_NODE_MATH, st->graph->nodes[orig_nodes].kind);

    // Re-open menu, filter for "translate", submit with Enter -> spawns translate call node.
    st->add_menu_requested = true;
    sg_frame(editor, &idle);
    strcpy(st->add_filter, "translate");
    sg_frame(editor, &idle);
    ui_event_key(UI_KEY_ENTER, 0);
    sg_frame(editor, &idle);
    expect_should_be(orig_nodes + 2, st->graph->node_count);
    expect_should_be(YSGRAPH_NODE_CALL, st->graph->nodes[orig_nodes + 1].kind);
    expect_to_be_true(strcmp(st->graph->nodes[orig_nodes + 1].name, "translate") == 0);

    panel_script_graph_destroy(st);
    ui_context_destroy(&ui);
    ui_theme_set(&saved_theme);
    yfree(editor);
    return true;
}

void editor_script_graph_register_tests(void) {
    test_manager_register_test(test_editor_script_graph_panel_roundtrip_undo_save, "Script Graph Panel: live bi-directional sync, Code node, undo/redo, save, and test tick");
    test_manager_register_test(test_editor_anim_and_script_graph_unification, "Graph Panels: anim link-drop auto-wiring, SM drop, multi-select, and presets");
    test_manager_register_test(test_editor_code_keys, "Script Code: lines, comments, indents, case, find and rename by keys");
    test_manager_register_test(test_editor_script_code_keys_in_pane, "Script Code Panel: completion list by keys, undo, breakpoint, find and go to line");
    test_manager_register_test(test_editor_script_code_ide_and_debugger, "Script Code Panel: highlight runs, diagnostics, autocomplete, synced breakpoints, VM debugger");
    test_manager_register_test(test_editor_script_graph_categorized_add_menu, "Script Graph Panel: categorized scrollable Add menu and search submit");
}

#else

void editor_script_graph_register_tests(void) {}

#endif
