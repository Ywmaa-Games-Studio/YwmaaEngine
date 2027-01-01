#include "editor.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <assets/asset_registry.h>
#include <core/engine.h>
#include <core/event.h>
#include <core/game_lib.h>
#include <core/logger.h>
#include <core/version.h>
#include <core/ymemory.h>
#include <core/ystring.h>
#include <core/ytext.h>
#include <input/input.h>
#include <data_structures/darray.h>
#include <io/filesystem.h>
#include <platform/platform.h>
#include <platform/platform_shell.h>
#include <renderer/render_scene.h>
#include <renderer/renderer_frontend.h>
#include <scene/scene_file.h>
#include <scene/scene_switch.h>
#include <scripting/yscript_backend.h>
#include <systems/job_system.h>
#include <systems/performance_overlay.h>
#include <systems/resource_system.h>
#include <ui/ui_core.h>
#include <ui/ui_host.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>
#include <ywmaa_ui_plugin_main.h>

#include <stdio.h>
#include <string.h>

#define SETTINGS_PATH "user://editor.cfg"

static const char* const pane_titles[EDITOR_PANE_COUNT] = {"Project", "Console", "Profiler", "Scene Tree", "Inspector", "Viewport", "Assets", "Help", "Export", "Animation Graph", "Script Graph", "Script Code"};

//START Scene lifecycle & undo
// At once, not when they are built: what is folded can be asked for before that.
static void panes_sync(EDITOR* editor) {
    panel_scene_tree_sync(&editor->edit, &editor->scene_tree_panel);
    panel_inspector_sync(&editor->edit, &editor->inspector_panel);
}

void editor_scene_close(EDITOR* editor) {
    editor_preview_close(editor);
    editor_animation_scene_close(editor);
    scene_surroundings_destroy(&editor->surroundings);
    panel_viewport_scene_close(editor);
    // Its own scene. A game's stays with the game.
    SCENE_TREE* own = editor->edit.is_document ? editor->edit.tree : 0;
    edit_context_close(&editor->edit);
    editor_materials_journal_set(editor);
    if (own) {
        scene_tree_destroy(own);
        if (editor->viewport.render_scene) render_scene_unload_world_deferred(editor->viewport.render_scene);
    }
    panes_sync(editor);
}

// "" if the project has none.
static void entry_scene_find(const EDITOR* editor, char out_path[VFS_PATH_MAX]) {
    ASSET_INFO info;
    const b8 is_known = asset_id_is_valid(editor->project.entry_scene) && asset_registry_get(resource_system_registry(), editor->project.entry_scene, &info) && info.path[0];
    snprintf(out_path, VFS_PATH_MAX, "%s", is_known ? info.path : editor->project.entry_scene_path);
}

// The view is that of the entry scene. Others are seen from where all of them fits in.
static b8 is_entry_scene(const EDITOR* editor) {
    char path[VFS_PATH_MAX];
    entry_scene_find(editor, path);
    return strings_equal(path, editor->scene_io.path);
}

void editor_entry_view_load(EDITOR* editor) {
    if (!is_entry_scene(editor) || !editor_view_load(&editor->project, editor->viewport.view_saved)) return;
    panel_viewport_view_read(editor, editor->viewport.view_saved);
}

static void scene_open_entry(EDITOR* editor) {
    char path[VFS_PATH_MAX];
    entry_scene_find(editor, path);
    if (!path[0] || !editor_scene_open(editor, path)) {
        // Without the path, so that saving doesn't write an empty scene over a file that only can't be read.
        if (path[0]) PRINT_WARNING("Couldn't open entry scene '%s'; starting with an empty scene.", path);
        editor_scene_new(editor);
        return;
    }
    editor_entry_view_load(editor);
}

void editor_scene_set(EDITOR* editor, SCENE_TREE* tree) {
    if (!editor || editor->edit.tree == tree) return;
    editor_scene_close(editor);
    if (!tree) return;
    edit_context_open(&editor->edit, tree, ENTITY_HANDLE_INVALID, false);
    editor_materials_journal_set(editor);
}

void editor_active_set(EDITOR* editor, b8 is_active) {
    if (!editor) return;
    editor->is_open = is_active;
    if (!is_active) {
        editor->shortcut = (E_KEYS)0;
        editor->shortcut_shift = false;
        editor_gizmo_finish(editor);
        editor_preview_close(editor);
        if (editor->edit.journal) panel_inspector_edit_finish(&editor->edit, &editor->inspector_panel);
    }
}

static b8 undo_or_redo(EDITOR* editor, b8 is_redo) {
    if (!editor || !(is_redo ? edit_redo(&editor->edit) : edit_undo(&editor->edit))) return false;
    panes_sync(editor);
    if (editor->edit.is_document) scene_tree_update(editor->edit.tree);
    return true;
}

b8 editor_undo(EDITOR* editor) {
    return undo_or_redo(editor, false);
}

b8 editor_redo(EDITOR* editor) {
    return undo_or_redo(editor, true);
}
//END Scene lifecycle & undo

//START Layout
static void layout_reset(EDITOR* editor) {
    UI_DOCK_SPACE* dock = &editor->dock;
    ui_dock_init(dock);
    u32 top = 0, bottom = 0;
    if (editor->is_embedded) {
        // All three at once, so that assets can be dragged into the other two.
        u32 middle = 0;
        ui_dock_split(dock, dock->root, UI_AXIS_Y, 0.7f, &top, &bottom);
        ui_dock_split(dock, top, UI_AXIS_Y, 0.45f, &top, &middle);
        ui_dock_add_tab(dock, top, EDITOR_PANE_SCENE_TREE);
        ui_dock_add_tab(dock, top, EDITOR_PANE_PROJECT);
        ui_dock_add_tab(dock, middle, EDITOR_PANE_INSPECTOR);
        ui_dock_add_tab(dock, middle, EDITOR_PANE_CONSOLE);
        ui_dock_add_tab(dock, middle, EDITOR_PANE_HELP);
        ui_dock_add_tab(dock, bottom, EDITOR_PANE_ASSETS);
        return;
    }
    u32 left = 0, middle = 0, right = 0;
    ui_dock_split(dock, dock->root, UI_AXIS_Y, 0.66f, &top, &bottom);
    b8 is_touch = false;  // names and fields need more room then
#ifdef YUI_YWMAA
    is_touch = editor_density_get(editor->settings.density) == UI_DENSITY_TOUCH;
#endif
    ui_dock_split(dock, top, UI_AXIS_X, is_touch ? 0.24f : 0.18f, &left, &right);
    ui_dock_split(dock, right, UI_AXIS_X, is_touch ? 0.58f : 0.62f, &middle, &right);
    ui_dock_add_tab(dock, left, EDITOR_PANE_SCENE_TREE);
    ui_dock_add_tab(dock, left, EDITOR_PANE_PROJECT);
    ui_dock_add_tab(dock, middle, EDITOR_PANE_VIEWPORT);
    ui_dock_add_tab(dock, middle, EDITOR_PANE_HELP);
    ui_dock_add_tab(dock, right, EDITOR_PANE_INSPECTOR);
    ui_dock_add_tab(dock, bottom, EDITOR_PANE_ASSETS);
    ui_dock_add_tab(dock, bottom, EDITOR_PANE_CONSOLE);
}

// A layout of a newer editor can have panes that this one doesn't know.
static b8 layout_is_known(const UI_DOCK_SPACE* dock) {
    for (u32 i = 0; i < dock->node_count; ++i) {
        for (u32 tab = 0; tab < dock->nodes[i].tab_count; ++tab) if (dock->nodes[i].tab_ids[tab] >= EDITOR_PANE_COUNT) return false;
    }
    return true;
}

static void layout_load(EDITOR* editor) {
    char layout[EDITOR_LAYOUT_MAX];
    u32 pane_count = EDITOR_PANE_COUNT;
    if (!editor_layout_load(&editor->project, editor->is_embedded, layout, &pane_count) || !ui_dock_deserialize(&editor->dock, layout) || !layout_is_known(&editor->dock)) {
        layout_reset(editor);
        pane_count = EDITOR_PANE_COUNT;
    }
    // Panes that this editor has got since the layout was saved. Afterwards they stay closed if somebody closes them.
    const b8 has_new = pane_count < EDITOR_PANE_COUNT;
    for (u32 pane = pane_count; pane < EDITOR_PANE_COUNT; ++pane) {
        if (pane == EDITOR_PANE_EXPORT || pane == EDITOR_PANE_ANIM_GRAPH || pane == EDITOR_PANE_SCRIPT_GRAPH || pane == EDITOR_PANE_SCRIPT_CODE) continue;  // opened on demand or from View menu
        const u32 console = ui_dock_find(&editor->dock, EDITOR_PANE_CONSOLE);
        if (ui_dock_find(&editor->dock, pane) != UI_DOCK_NONE) continue;
        // Long texts need room. It stays behind the pane that is there.
        const u32 large = pane == EDITOR_PANE_HELP ? ui_dock_find(&editor->dock, editor->is_embedded ? EDITOR_PANE_INSPECTOR : EDITOR_PANE_VIEWPORT) : UI_DOCK_NONE;
        if (large != UI_DOCK_NONE) ui_dock_add_tab(&editor->dock, large, pane);
        if (ui_dock_find(&editor->dock, pane) != UI_DOCK_NONE) continue;
        if (console == UI_DOCK_NONE || !ui_dock_place(&editor->dock, pane, console, UI_DOCK_CENTER, 0)) ui_dock_show(&editor->dock, pane);
    }
    ycopy_memory(&editor->dock_seen, &editor->dock, sizeof(editor->dock));
    editor->layout_saved[0] = 0;
    ui_dock_serialize(&editor->dock, editor->layout_saved, sizeof(editor->layout_saved));
    if (has_new) editor_layout_save(&editor->project, editor->is_embedded, editor->layout_saved, EDITOR_PANE_COUNT);
}

// Right after a change, so that a crash loses nothing, but not while something is dragged.
static void layout_save(EDITOR* editor) {
    if (memcmp(&editor->dock_seen, &editor->dock, sizeof(editor->dock)) == 0) return;
    ycopy_memory(&editor->dock_seen, &editor->dock, sizeof(editor->dock));
    char layout[EDITOR_LAYOUT_MAX] = {0};
    ui_dock_serialize(&editor->dock, layout, sizeof(layout));
    if (strings_equal(layout, editor->layout_saved)) return;
    ycopy_memory(editor->layout_saved, layout, sizeof(layout));
    editor_layout_save(&editor->project, editor->is_embedded, layout, EDITOR_PANE_COUNT);
}
//END Layout

//START Project
// Compared by value: what is behind the end of a text can differ.
static b8 project_is_same(const PROJECT* a, const PROJECT* b) {
    if (!(asset_id_equal(a->entry_scene, b->entry_scene) && a->initial_size_mib == b->initial_size_mib && a->physics_steps_per_second == b->physics_steps_per_second && strcmp(a->name, b->name) == 0 &&
          strcmp(a->engine_version, b->engine_version) == 0 &&
          strcmp(a->renderer, b->renderer) == 0 && strcmp(a->game_lib, b->game_lib) == 0 && strcmp(a->entry_scene_path, b->entry_scene_path) == 0)) return false;
    for (u32 t = 0; t < EXPORT_TARGET_COUNT; ++t) {
        const PROJECT_EXPORT_PRESET* pa = &a->exports[t];
        const PROJECT_EXPORT_PRESET* pb = &b->exports[t];
        if (pa->enabled != pb->enabled || pa->cooked_only != pb->cooked_only || pa->compress_pak != pb->compress_pak ||
            pa->embed_editor != pb->embed_editor || pa->aot_on_export != pb->aot_on_export || pa->version_code != pb->version_code ||
            pa->keep_original_images != pb->keep_original_images || !asset_id_equal(pa->icon, pb->icon) ||
            strcmp(pa->output_path, pb->output_path) != 0 || strcmp(pa->package_name, pb->package_name) != 0 ||
            strcmp(pa->app_label, pb->app_label) != 0 || strcmp(pa->version_name, pb->version_name) != 0 ||
            strcmp(pa->icon_path, pb->icon_path) != 0 || strcmp(pa->keystore_path, pb->keystore_path) != 0) return false;
    }
    return true;
}

void editor_title_update(EDITOR* editor) {
    if (editor->is_embedded) return;
    char title[sizeof(editor->title)];
    if (editor->has_project) {
        snprintf(title, sizeof(title), "%.200s%s - %s - Ywmaa Editor v%s", editor_scene_name(editor), editor_is_unsaved(editor) ? "*" : "", editor->project.name, yengine_version_string());
    } else {
        snprintf(title, sizeof(title), "Ywmaa Editor v%s", yengine_version_string());
    }
    if (strings_equal(title, editor->title)) return;
    memcpy(editor->title, title, sizeof(title));
    platform_window_title_set(platform_window_main_get(), title);
}

void editor_project_save(EDITOR* editor) {
    if (!editor->has_project || project_is_same(&editor->project, &editor->project_saved)) return;
    editor->project_saved = editor->project;
    editor_title_update(editor);
    if (!project_save(&editor->project)) ui_toast(UI_TOAST_ERROR, "The project couldn't be saved. The console says why.", 0.0f);
}

static void view_save(EDITOR* editor) {
    PANEL_VIEWPORT_STATE* viewport = &editor->viewport;
    viewport->drag_ended = false;
    if (editor->is_embedded || !viewport->has_view || !is_entry_scene(editor)) return;
    char view[sizeof(viewport->view_saved)];
    panel_viewport_view_write(editor, view);
    if (strings_equal(view, viewport->view_saved)) return;
    ycopy_memory(viewport->view_saved, view, sizeof(view));
    editor_view_save(&editor->project, view);
}

static void editor_save(EDITOR* editor) {
    if (!editor->has_project) return;
    view_save(editor);
    editor_project_save(editor);
    layout_save(editor);
}

static b8 assets_show(const PROJECT* project) {
    char assets[VFS_PATH_MAX], cache[VFS_PATH_MAX];
    if (!project_path(project, "assets", assets) || !project_path(project, ".ywmaa/cache", cache)) return false;
    // Source control doesn't keep empty folders.
    if (!filesystem_exists(assets)) filesystem_folder_create(assets);
    // Nothing may be loading: a file, or a look for new ones in the folder from before.
    job_system_drain();
    // The cooked files are in the cache.
    return vfs_mount("cache", cache, false) && resource_system_assets_folder_set(assets);
}

b8 editor_project_open(EDITOR* editor, const char* path) {
    PROJECT project;
    if (!project_load(path, &project) || (!editor->is_embedded && !assets_show(&project))) {
        string_format(editor->message, "The project couldn't be opened: %.200s", path ? path : "");
        return false;
    }
    editor_save(editor);
    if (!editor->is_embedded) {
        editor_play_close(editor);
        editor_scene_tabs_close_all(editor);
        editor_scene_io_destroy(editor);
        editor_scripts_close(editor);
        editor_game_lib_close(editor);
    }
    editor->project = editor->project_saved = project;
    editor->has_project = true;
    editor->message[0] = 0;
    editor->version_modal.is_open = false;
    if (!editor->is_embedded) {
        string_ncopy(editor->settings.last_project, project.path, sizeof(editor->settings.last_project) - 1);
        const E_YVERSION_COMPAT compat = project_engine_version_check(&project);
        if (compat == YVERSION_COMPAT_OLDER_ENGINE || compat == YVERSION_COMPAT_NEWER_ENGINE) {
            editor->version_modal.is_open = true;
            editor->version_modal.compat = compat;
            snprintf(editor->version_modal.project_version, sizeof(editor->version_modal.project_version), "%s", project.engine_version);
        } else if (compat == YVERSION_COMPAT_COMPATIBLE) {
            char msg[192];
            snprintf(msg, sizeof(msg), "Project targets engine v%s (compatible with v%s).", project.engine_version, yengine_version_string());
            ui_toast(UI_TOAST_INFO, msg, 6.0f);
        }
    }
    editor_scenes_find(editor);
    editor_materials_clear(editor);
    panel_asset_browser_reset(&editor->asset_browser);
    panel_asset_inspector_reset(&editor->asset_inspector);
    panel_export_reset(&editor->export_panel);
    panel_anim_graph_reset(&editor->anim_graph);
    panel_script_graph_reset(&editor->script_graph);
    editor_assets_project_opened(editor);
    editor_code_files_open(editor);
    if (!editor->is_embedded) {
        editor_engine_tell(&editor->project, editor->play.program);
        editor_game_lib_open(editor);  // first, so that the scene's components have their types
        editor_scripts_open(editor);   // always open, even with no game_lib
        if (!editor_scene_tabs_restore(editor)) scene_open_entry(editor);
    }
    layout_load(editor);
    editor_title_update(editor);
    PRINT_INFO("Opened the project '%s' (%s).", project.name, project.path);
    return true;
}

const PROJECT* editor_project_get(const EDITOR* editor) {
    return editor->has_project ? &editor->project : 0;
}

void editor_project_create(EDITOR* editor, const char* folder) {
    EDITOR_NEW_PROJECT* wanted = &editor->new_project;
    if (project_exists(folder)) {
        editor_project_open(editor, folder);
        return;
    }
    PROJECT project;
    if (!filesystem_exists(folder)) filesystem_folder_create(folder);
    if (!project_create(folder, wanted->name, &project)) {
        string_format(editor->message, "No project could be made in %.200s", folder);
        return;
    }
    const b8 has_code = wanted->code != EDITOR_CODE_NONE && !editor_code_exists(&project);
    const b8 is_whole = !has_code || editor_code_create(&project, (E_EDITOR_CODE)wanted->code);
    wanted->builds_first = has_code && is_whole;
    if (editor_project_open(editor, folder)) {
        if (!is_whole) ui_toast(UI_TOAST_ERROR, "The project has no code: its files couldn't be written. The console says why.", 10.0f);
        if (has_code && is_whole) {
            panel_asset_browser_code_changed(editor);
            if (editor->game_lib.can_build) editor_game_lib_build(editor);
        }
    }
    wanted->builds_first = false;
}
//END Project

//START File dialogs
static b8 on_dialog(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    (void)code;
    (void)sender;
    EDITOR* editor = listener;
    if (!editor->dialog || context.data.u32[0] != editor->dialog) return false;
    editor->dialog = 0;
    // Used with the next frame, not in the middle of an event.
    editor->is_answered = true;
    editor->pending_path[0] = 0;
    if (context.data.u32[1] == PLATFORM_FILE_DIALOG_CHOSEN && context.data.u32[2]) {
        snprintf(editor->pending_path, sizeof(editor->pending_path), "%s", platform_file_dialog_path_get(0));
    }
    engine_request_redraw();
    return false;
}

b8 editor_dialog_open(EDITOR* editor, E_EDITOR_DIALOG kind) {
    static const PLATFORM_FILE_FILTER projects = {"Projects", "*.yproj"}, scenes = {"Scenes", "*" EDIT_SCENE_ENDING},
                                      all[] = {{"Scenes and models", "*" EDIT_SCENE_ENDING ";*.glb;*.gltf;*.obj;*.fbx"}, {"All files", "*"}};
    static const struct {
        E_PLATFORM_FILE_DIALOG kind;
        const char* title;
        const PLATFORM_FILE_FILTER* filters;
        u32 filter_count;
    } dialogs[] = {
        [EDITOR_DIALOG_PROJECT_OPEN] = {PLATFORM_FILE_DIALOG_OPEN, "Open a project", &projects, 1},
        [EDITOR_DIALOG_PROJECT_NEW] = {PLATFORM_FILE_DIALOG_FOLDER, "The folder that the new project's folder goes into", 0, 0},
        [EDITOR_DIALOG_SCENE_OPEN] = {PLATFORM_FILE_DIALOG_OPEN, "Open a scene", &scenes, 1},
        [EDITOR_DIALOG_SCENE_INHERIT] = {PLATFORM_FILE_DIALOG_OPEN, "The scene that the new one is based on", all, 2},
        [EDITOR_DIALOG_SCENE_ADD] = {PLATFORM_FILE_DIALOG_OPEN, "A scene or model to add", all, 2},
        [EDITOR_DIALOG_SCENE_SAVE] = {PLATFORM_FILE_DIALOG_SAVE, "Save the scene as", &scenes, 1},
        [EDITOR_DIALOG_BRANCH_SAVE] = {PLATFORM_FILE_DIALOG_SAVE, "Save the entity as a scene", &scenes, 1},
    };
    if (editor->dialog) return false;
    PLATFORM_FILE_DIALOG_CONFIG config = {.kind = dialogs[kind].kind, .title = dialogs[kind].title, .filters = dialogs[kind].filters, .filter_count = dialogs[kind].filter_count};
    char folder[VFS_PATH_MAX], name[VFS_PATH_MAX];
    if (kind > EDITOR_DIALOG_PROJECT_NEW) {
        // Where the open scene is, or in the assets.
        const char* path = editor->scene_io.path[0] ? editor->scene_io.path : "res://scenes/";
        char inside[VFS_PATH_MAX];
        snprintf(inside, sizeof(inside), "assets/%.*s", (int)(strrchr(path, '/') - (path + 5)), path + 6);
        u64 length = strlen(inside);
        while (length && inside[length - 1] == '/') inside[--length] = 0;
        if ((project_path(&editor->project, inside, folder) && filesystem_exists(folder)) || project_path(&editor->project, "assets", folder)) config.folder = folder;
    }
    if (config.kind == PLATFORM_FILE_DIALOG_SAVE) {
        if (kind == EDITOR_DIALOG_BRANCH_SAVE) {
            char shown[128];
            edit_entity_name(editor->edit.tree, editor->dialog_entity, shown, sizeof(shown));
            for (char* c = shown; *c; ++c) if (strchr("/\\:*?\"<>|", *c)) *c = '_';
            snprintf(name, sizeof(name), "%s" EDIT_SCENE_ENDING, shown);
        } else {
            snprintf(name, sizeof(name), "%s", editor->scene_io.path[0] ? editor_scene_name(editor) : "new_scene" EDIT_SCENE_ENDING);
        }
        config.file_name = name;
    }
    if (platform_file_dialog_open(&config, &editor->dialog) != PLATFORM_ERROR_SUCCESS) {
        ui_toast(UI_TOAST_WARNING, "The file dialog can't be opened now.", 0.0f);
        return false;
    }
    editor->dialog_kind = kind;
    return true;
}

static void dialog_answer_take(EDITOR* editor) {
    if (!editor->is_answered) return;
    editor->is_answered = false;
    const E_EDITOR_DIALOG kind = editor->dialog_kind;
    const char* path = editor->pending_path[0] ? editor->pending_path : 0;
    char asset[VFS_PATH_MAX];
    if (path && kind > EDITOR_DIALOG_PROJECT_NEW) {
        // Others couldn't be found from another computer, or in the finished game.
        if (editor_asset_path(editor, path, asset)) {
            path = asset;
        } else {
            ui_toast(UI_TOAST_WARNING, "That isn't in the project. Scenes and models have to be in its assets folder.", 8.0f);
            path = 0;
        }
    }
    if (kind == EDITOR_DIALOG_SCENE_SAVE) {
        editor_scene_save_answer(editor, path);
        return;
    }
    if (!path) return;
    if (kind == EDITOR_DIALOG_PROJECT_NEW) editor_new_project_folder_set(editor, path);
    else if (kind == EDITOR_DIALOG_PROJECT_OPEN) editor_request(editor, EDITOR_REQUEST_PROJECT_OPEN, path);
    else if (kind == EDITOR_DIALOG_SCENE_OPEN) editor_request(editor, EDITOR_REQUEST_SCENE_OPEN, path);
    else if (kind == EDITOR_DIALOG_SCENE_INHERIT) editor_request(editor, EDITOR_REQUEST_SCENE_INHERIT, path);
    else if (kind == EDITOR_DIALOG_SCENE_ADD) editor_scene_add(editor, path, editor->dialog_entity);
    else if (kind == EDITOR_DIALOG_BRANCH_SAVE) editor_scene_branch_save(editor, editor->dialog_entity, path);
}

const char* editor_scene_items_build(EDITOR* editor, E_EDITOR_DIALOG dialog) {
    const char* chosen = 0;
    const u32 count = editor->scenes.paths ? (u32)darray_length(editor->scenes.paths) : 0;
    for (u32 i = 0; i < count && i < 20; ++i) {
        // The rest is in the dialog.
        if (ui_menu_item_key(editor->scenes.paths[i], editor->scenes.paths[i] + 6, &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_FILE_BOX})) chosen = editor->scenes.paths[i];
    }
    if (count) ui_separator(0);
    if (ui_menu_item_ex("Choose a File...", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_FOLDER_OPEN})) editor_dialog_open(editor, dialog);
    return chosen;
}
//END File dialogs

//START Events
// Asked when the key goes down: by the next frame, Ctrl can be up again.
static b8 on_key(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    (void)code;
    (void)sender;
    EDITOR* editor = listener;
    if (!editor->is_open) return false;
    const E_KEYS key = (E_KEYS)context.data.u16[0];
    if (key != KEY_LSHIFT && key != KEY_RSHIFT && key != KEY_LCONTROL && key != KEY_RCONTROL && key != KEY_LALT && key != KEY_RALT) {
        editor->key_shift = input_is_key_pressed(KEY_LSHIFT) || input_is_key_pressed(KEY_RSHIFT);
        editor->key_control = input_is_key_pressed(KEY_LCONTROL) || input_is_key_pressed(KEY_RCONTROL);
        editor->key_alt = input_is_key_pressed(KEY_LALT) || input_is_key_pressed(KEY_RALT);
    }
    if (input_is_key_pressed(KEY_LCONTROL) || input_is_key_pressed(KEY_RCONTROL)) {
        editor->shortcut = (E_KEYS)context.data.u16[0];
        editor->shortcut_shift = input_is_key_pressed(KEY_LSHIFT) || input_is_key_pressed(KEY_RSHIFT);
    }
    return false;
}

// The window's close button. True: it stays open.
static b8 on_close(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    (void)code;
    (void)sender;
    EDITOR* editor = listener;
    if (context.data.u32[0] != 0 || (!editor_scene_tabs_are_unsaved(editor) && !editor_is_typing())) return false;
    editor_request(editor, EDITOR_REQUEST_QUIT, 0);
    return true;
}

static b8 on_file(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    (void)code;
    (void)sender;
    editor_scene_file_changed(listener, context.data.u32[0]);
    editor_game_lib_file_changed(listener, context.data.u32[0]);
    editor_scripts_file_changed(listener, context.data.u32[0]);
    panel_script_graph_file_changed(listener, context.data.u32[0]);
    return false;
}

static b8 on_appearance(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    (void)code;
    (void)sender;
    (void)listener;
    (void)context;
    engine_request_redraw();  // theme_update does the rest
    return false;
}

static void events_listen(EDITOR* editor, b8 listens) {
    b8 (*change)(u16, void*, PFN_on_event) = listens ? event_register : event_unregister;
    if (!editor->is_embedded) {
        change(EVENT_CODE_FILE_DIALOG, editor, on_dialog);
        change(EVENT_CODE_WINDOW_CLOSE_REQUESTED, editor, on_close);
        change(EVENT_CODE_FILE_CHANGED, editor, on_file);
    }
    change(EVENT_CODE_KEY_PRESSED, editor, on_key);
    change(EVENT_CODE_APPEARANCE, editor, on_appearance);
}
//END Events

//START Settings
// In a program of its own the theme is that of the whole program. A game keeps its theme: there, only what the editor builds has it.
static void theme_update(EDITOR* editor) {
    const E_EDITOR_THEME look = editor->settings.theme;
    const E_EDITOR_DENSITY density = editor->settings.density;
    // Dark until the system has answered, and where it can't.
    const b8 is_light = look == EDITOR_THEME_SYSTEM && platform_appearance_get().colors == PLATFORM_COLORS_LIGHT;
    if (editor->is_theme_set && editor->theme_shown == look && editor->density_shown == density && editor->is_light == is_light) return;
    editor->is_theme_set = true;
    editor->theme_shown = look;
    editor->density_shown = density;
    editor->is_light = is_light;
    const E_UI_DENSITY sizes = editor_density_get(density);
    editor->theme = editor_theme_get(look, is_light, sizes);
    editor->backdrop = editor_theme_backdrop(look, is_light);
    if (editor->is_embedded) return;
    if (look == EDITOR_THEME_SYSTEM) {
        // Also for less motion.
        const UI_THEME light = editor_theme_get(look, true, sizes), dark = editor_theme_get(look, false, sizes);
        ui_theme_follow_system(&light, &dark);
    } else {
        ui_theme_follow_stop();
    }
    ui_theme_set(&editor->theme);
}

static void settings_save_changes(EDITOR* editor) {
    const EDITOR_SETTINGS* now = &editor->settings;
    // F3 changes it, too.
    if (!editor->is_embedded) editor->settings.performance = performance_overlay_get();
    const EDITOR_SETTINGS* saved = &editor->settings_saved;
    if (now->theme == saved->theme && now->density == saved->density && now->idle_rendering == saved->idle_rendering && now->performance == saved->performance && strcmp(now->last_project, saved->last_project) == 0 &&
        strcmp(now->text_editor.id, saved->text_editor.id) == 0 && strcmp(now->text_editor.command, saved->text_editor.command) == 0) return;
    editor->settings_saved = editor->settings;
    editor_settings_save(SETTINGS_PATH, now);
}
//END Settings

EDITOR* editor_create(const EDITOR_CONFIG* config) {
    EDITOR* editor = yallocate_aligned(sizeof(EDITOR), 8, MEMORY_TAG_GAME);
    yzero_memory(editor, sizeof(EDITOR));
    editor->is_embedded = config->is_embedded;
    editor->is_open = !config->is_embedded;
    if (!config->is_embedded && config->program) snprintf(editor->play.program, sizeof(editor->play.program), "%s", config->program);
    editor_console_create(&editor->console);
    editor_memory_overlay_init(&editor->memory_overlay);
    panel_profiler_init(&editor->profiler);
    editor_context_init(editor);
    panel_scene_tree_init(&editor->scene_tree_panel);
    panel_inspector_init(&editor->inspector_panel);
    panel_help_init(&editor->help);
    panel_export_init(&editor->export_panel);
    panel_anim_graph_init(&editor->anim_graph);
    panel_script_graph_init(&editor->script_graph);
    panel_viewport_init(&editor->viewport, config->render_scene, config->is_embedded ? config->camera : 0);
    editor_gizmo_init(&editor->gizmo);
    editor_assets_init(editor);
    editor_scene_tabs_init(editor);
    editor_materials_init(editor);
    panel_asset_browser_init(&editor->asset_browser);
    panel_asset_inspector_init(&editor->asset_inspector);
    events_listen(editor, true);
    editor_settings_load(SETTINGS_PATH, &editor->settings);
    layout_reset(editor);
    editor->settings_saved = editor->settings;
    if (!editor->is_embedded) engine_idle_rendering_set(editor->settings.idle_rendering);
    // What the command line says goes first.
    if (!editor->is_embedded && performance_overlay_get() == PERFORMANCE_OVERLAY_HIDDEN) performance_overlay_set(editor->settings.performance);
    const char* path = config->project && config->project[0] ? config->project : editor->is_embedded ? "" : editor->settings.last_project;
    if (path[0]) editor_project_open(editor, path);
    if (!editor->has_project) editor_title_update(editor);
    return editor;
}

void editor_destroy(EDITOR* editor) {
    if (!editor) return;
    editor_save(editor);
    settings_save_changes(editor);
    events_listen(editor, false);
    editor_play_close(editor);
    editor_scene_tabs_close_all(editor);
    if (!editor->is_embedded) editor_game_lib_close(editor);
    editor_scripts_close(editor);
    editor_scene_io_destroy(editor);
    editor_scene_tabs_destroy(editor);
    editor_materials_destroy(editor);
    edit_context_destroy(&editor->edit);
    panel_scene_tree_destroy(&editor->scene_tree_panel);
    panel_inspector_destroy(&editor->inspector_panel);
    panel_viewport_destroy(&editor->viewport);
    panel_help_destroy(&editor->help);
    panel_export_destroy(&editor->export_panel);
    panel_anim_graph_destroy(&editor->anim_graph);
    panel_script_graph_destroy(&editor->script_graph);
    editor_gizmo_destroy(&editor->gizmo);
    panel_asset_inspector_destroy(&editor->asset_inspector);
    panel_asset_browser_destroy(&editor->asset_browser);
    editor_assets_destroy(editor);
    editor_code_files_destroy(editor);
    editor_clipboard_destroy(editor);
    editor_scenes_clear(editor);
    editor_console_destroy(&editor->console);
    yfree(editor);
}

void editor_code_unload(EDITOR* editor) {
    if (!editor) return;
    events_listen(editor, false);
    // The journal has functions of this code. What was changed stays, but can't be undone anymore.
    if (editor->edit.journal && editor->materials.undo_type) yundo_type_remove(editor->edit.journal, editor->materials.undo_type);
    editor->materials.undo_type = 0;
    for (u32 i = 0; i < editor_scene_tabs_count(editor); ++i) {
        EDITOR_SCENE_TAB* tab = &editor->scene_tabs.items[i];
        if (tab->journal && tab->material_undo_type) yundo_type_remove(tab->journal, tab->material_undo_type);
        tab->material_undo_type = 0;
    }
    editor_console_code_unload(&editor->console);
    panel_anim_graph_code_unload(editor);
    panel_script_graph_code_unload(editor);
}

void editor_code_load(EDITOR* editor) {
    if (!editor) return;
    events_listen(editor, true);
    editor_materials_journal_set(editor);
    editor_console_code_load(&editor->console);
    panel_anim_graph_code_load(editor);
    panel_script_graph_code_load(editor);
    panel_help_project_changed(&editor->help);
}

//START Building
// The console knows nothing of the project, only which line was opened.
static void console_build(EDITOR* editor) {
    char path[VFS_PATH_MAX];
    u32 line;
    const char* opened = editor_console_build(&editor->console, editor->has_project && editor_text_editor_is_supported());
    if (!opened) return;
    if (editor_console_place(editor, opened, path, &line)) editor_text_open(editor, path, line);
    else ui_toast(UI_TOAST_INFO, "This line names no file that is on this computer.", 0.0f);
}

static void pane_build(u32 pane, void* user_data) {
    EDITOR* editor = user_data;
    if (pane == EDITOR_PANE_PROJECT) editor_project_pane_build(editor);
    else if (pane == EDITOR_PANE_CONSOLE) console_build(editor);
    else if (pane == EDITOR_PANE_PROFILER) panel_profiler_draw_contents(&editor->profiler);
    else if (pane == EDITOR_PANE_SCENE_TREE) editor_scene_tree_pane_build(editor);
    else if (pane == EDITOR_PANE_INSPECTOR) editor_inspector_pane_build(editor);
    else if (pane == EDITOR_PANE_VIEWPORT) panel_viewport_build(editor);
    else if (pane == EDITOR_PANE_ASSETS) panel_asset_browser_build(editor);
    else if (pane == EDITOR_PANE_HELP) panel_help_build(editor);
    else if (pane == EDITOR_PANE_EXPORT) panel_export_build(editor);
    else if (pane == EDITOR_PANE_ANIM_GRAPH) panel_anim_graph_build(editor);
    else if (pane == EDITOR_PANE_SCRIPT_GRAPH) panel_script_graph_build(editor);
    else if (pane == EDITOR_PANE_SCRIPT_CODE) panel_script_code_build(editor);
}

static void look_menus_build(EDITOR* editor) {
    if (ui_submenu_begin("Theme")) {
        static const char* const names[EDITOR_THEME_COUNT] = {"As the System", "Light", "Dark", "Ywmaa", "Cyberpunk", "Like Unreal", "Like Blender", "Like Godot"};
        for (u32 i = 0; i < EDITOR_THEME_COUNT; ++i) {
            if (i == EDITOR_THEME_YWMAA || i == EDITOR_THEME_UNREAL) ui_separator(0);
            if (ui_menu_item_ex(names[i], &(UI_MENU_ITEM_CONFIG){.is_checked = editor->settings.theme == i, .keeps_open = true})) editor->settings.theme = (E_EDITOR_THEME)i;
        }
        ui_submenu_end();
    }
    if (ui_submenu_begin("Density")) {
        const char* names[EDITOR_DENSITY_COUNT] = {"Automatic (Compact)", "Compact, for a Mouse", "Touch, for Fingers"};
        if (editor_density_get(EDITOR_DENSITY_AUTO) == UI_DENSITY_TOUCH) names[EDITOR_DENSITY_AUTO] = "Automatic (Touch)";
        for (u32 i = 0; i < EDITOR_DENSITY_COUNT; ++i) {
            // It closes: the item isn't under the pointer anymore.
            if (ui_menu_item_ex(names[i], &(UI_MENU_ITEM_CONFIG){.is_checked = editor->settings.density == i})) editor->settings.density = (E_EDITOR_DENSITY)i;
        }
        ui_submenu_end();
    }
}

static void menus_build(EDITOR* editor) {
    UI_BOX* bar = ui_menu_bar_begin("menu");
    if (bar) bar->size[UI_AXIS_X] = UI_GROW(1);
    const b8 can_play = editor_play_is_there(editor);
    if (ui_submenu_begin("File")) {
        const b8 is_embedded = editor->is_embedded, has_scene = editor->has_project && !is_embedded;
        if (!is_embedded) {
            if (ui_menu_item_ex("New Scene", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_FILE_PLUS, .shortcut = "Ctrl+N", .is_disabled = !has_scene})) editor_request(editor, EDITOR_REQUEST_SCENE_NEW, 0);
            if (has_scene && ui_submenu_begin("New Inherited Scene")) {
                const char* path = editor_scene_items_build(editor, EDITOR_DIALOG_SCENE_INHERIT);
                if (path) editor_request(editor, EDITOR_REQUEST_SCENE_INHERIT, path);
                ui_submenu_end();
            }
            if (has_scene && ui_submenu_begin("Open Scene")) {
                const char* path = editor_scene_items_build(editor, EDITOR_DIALOG_SCENE_OPEN);
                if (path) editor_request(editor, EDITOR_REQUEST_SCENE_OPEN, path);
                ui_submenu_end();
            }
        }
        if (ui_menu_item_ex("Save Scene", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_SAVE, .shortcut = is_embedded ? 0 : "Ctrl+S", .is_disabled = !has_scene})) editor_request(editor, EDITOR_REQUEST_SAVE, 0);
        if (is_embedded) {
            ui_label("The game owns this scene and changes it while\nit runs. Open the project in the editor to save.")->style.text_color = ui_theme_get()->text_muted;
        } else {
            if (ui_menu_item_ex("Save Scene As...", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_SAVE_ALL, .shortcut = "Ctrl+Shift+S", .is_disabled = !has_scene})) editor_request(editor, EDITOR_REQUEST_SAVE_AS, 0);
            if (ui_menu_item_ex("Save All Scenes", &(UI_MENU_ITEM_CONFIG){.is_disabled = !has_scene})) editor_request(editor, EDITOR_REQUEST_SAVE_ALL, 0);
            if (ui_menu_item_ex("Close Scene", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_X, .shortcut = "Ctrl+W", .is_disabled = !has_scene})) editor_request(editor, EDITOR_REQUEST_SCENE_CLOSE, 0);
            ui_separator(0);
            if (ui_menu_item_ex("New Project...", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_FOLDER_PLUS})) editor_new_project_open(editor);
            if (ui_menu_item_ex("Open Project...", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_FOLDER_OPEN, .shortcut = "Ctrl+Shift+O"})) editor_dialog_open(editor, EDITOR_DIALOG_PROJECT_OPEN);
#ifndef YASSETS_COOKED_ONLY
            if (ui_menu_item_ex("Export Project...", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_ARCHIVE, .shortcut = "Ctrl+Shift+E", .is_disabled = !has_scene})) ui_dock_show(&editor->dock, EDITOR_PANE_EXPORT);
#endif
            ui_separator(0);
            if (ui_menu_item_ex("Quit", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_LOG_OUT, .shortcut = "Ctrl+Q"})) editor_request(editor, EDITOR_REQUEST_QUIT, 0);
        }
        ui_submenu_end();
    }
    if ((editor->has_project || editor->edit.tree) && ui_submenu_begin("Edit")) {
        const char* undo_label = editor->edit.journal ? yundo_undo_label(editor->edit.journal) : 0;
        const char* redo_label = editor->edit.journal ? yundo_redo_label(editor->edit.journal) : 0;
        char text[96];
        if (undo_label && undo_label[0]) string_format(text, "Undo %.80s", undo_label);
        else string_format(text, "Undo");
        if (ui_menu_item_key("undo", text, &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_UNDO_2, .shortcut = "Ctrl+Z", .is_disabled = !undo_label})) editor_undo(editor);

        if (redo_label && redo_label[0]) string_format(text, "Redo %.80s", redo_label);
        else string_format(text, "Redo");
        if (ui_menu_item_key("redo", text, &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_REDO_2, .shortcut = "Ctrl+Shift+Z", .is_disabled = !redo_label})) editor_redo(editor);

        ui_separator(0);
        // Of what was chosen last: assets or entities.
        const b8 has_assets = editor->assets.is_active;
        const u32 count = has_assets ? editor_assets_selected_count(editor) : editor->edit.selection.count;
        const b8 is_fixed = has_assets && !editor->assets.can_change;
        if (ui_menu_item_ex("Cut", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_SCISSORS, .shortcut = "Ctrl+X", .is_disabled = !editor_can_cut(editor)})) editor_cut(editor);
        if (ui_menu_item_ex("Copy", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_COPY, .shortcut = "Ctrl+C", .is_disabled = !editor_can_copy(editor)})) editor_copy(editor);
        if (ui_menu_item_ex("Paste", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_CLIPBOARD_PASTE, .shortcut = "Ctrl+V", .is_disabled = !editor_can_paste(editor)})) editor_paste(editor);
        if (ui_menu_item_ex("Duplicate", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_COPY_PLUS, .shortcut = "Ctrl+D", .is_disabled = !editor_can_duplicate(editor)})) editor_duplicate(editor);
        if (ui_menu_item_ex("Rename", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_PENCIL, .shortcut = "F2", .is_disabled = count != 1u || is_fixed})) {
            if (has_assets) panel_asset_browser_rename_begin(editor);
            else panel_scene_tree_rename_begin(&editor->edit, &editor->scene_tree_panel, editor->edit.selection.primary);
        }
        if (ui_menu_item_key("delete", has_assets ? "Delete..." : "Delete", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_TRASH_2, .shortcut = "Del", .is_disabled = count == 0u || is_fixed})) {
            if (has_assets) panel_asset_browser_delete_ask(editor);
            else edit_selection_delete(&editor->edit);
        }
        ui_submenu_end();
    }
    const b8 has_dock = editor->has_project || editor->edit.tree != 0;
    if (ui_submenu_begin("View")) {
        for (u32 i = 0; i < EDITOR_PANE_COUNT && has_dock; ++i) {
            if (i == EDITOR_PANE_VIEWPORT && editor->is_embedded) continue;
#ifdef YASSETS_COOKED_ONLY
            if (i == EDITOR_PANE_EXPORT) continue;
#endif
            if ((i == EDITOR_PANE_SCRIPT_GRAPH || i == EDITOR_PANE_SCRIPT_CODE) && !yscript_graph_is_available()) continue;
            const b8 is_shown = ui_dock_find(&editor->dock, i) != UI_DOCK_NONE;
            if (!ui_menu_item_ex(pane_titles[i], &(UI_MENU_ITEM_CONFIG){.is_checked = is_shown, .keeps_open = true})) continue;
            if (is_shown) ui_dock_close(&editor->dock, i);
            else ui_dock_show(&editor->dock, i);
        }
        if (ui_menu_item_ex("Reset Layout", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_UNDO_2, .is_disabled = !has_dock})) layout_reset(editor);
        ui_separator(0);
        look_menus_build(editor);
        if (!editor->is_embedded && ui_submenu_begin("Performance")) {
            static const char* const names[PERFORMANCE_OVERLAY_COUNT] = {"Hidden", "Frame Rate", "Detailed"};
            for (u32 i = 0; i < PERFORMANCE_OVERLAY_COUNT; ++i) {
                if (ui_menu_item_ex(names[i], &(UI_MENU_ITEM_CONFIG){.shortcut = i ? 0 : "F3", .is_checked = performance_overlay_get() == i, .keeps_open = true})) performance_overlay_set((E_PERFORMANCE_OVERLAY)i);
            }
            ui_submenu_end();
        }
        if (!editor->is_embedded && ui_menu_item_ex("Draw Only Changes", &(UI_MENU_ITEM_CONFIG){.is_checked = editor->settings.idle_rendering, .keeps_open = true})) {
            editor->settings.idle_rendering = !editor->settings.idle_rendering;
            engine_idle_rendering_set(editor->settings.idle_rendering);
        }
        ui_submenu_end();
    }
    if (can_play && ui_submenu_begin("Play")) {
        const b8 is_playing = editor_play_is_running(editor);
        if (ui_menu_item_key("play", is_playing ? "Play Again" : "Play", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_PLAY, .shortcut = "F5"})) editor_request(editor, EDITOR_REQUEST_PLAY, 0);
        if (ui_menu_item_ex("Play Current Scene", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_CLAPPERBOARD, .shortcut = "F6"})) editor_request(editor, EDITOR_REQUEST_PLAY_SCENE, 0);
        if (ui_menu_item_ex("Stop", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_SQUARE, .shortcut = "Shift+F5", .is_disabled = !is_playing})) editor_play_stop(editor);
        ui_submenu_end();
    }
    if (ui_submenu_begin("Tools")) {
        const b8 is_inspecting = ui_system_inspector_is_open();
        if (ui_menu_item_ex("UI Inspector", &(UI_MENU_ITEM_CONFIG){.shortcut = "F8", .is_checked = is_inspecting})) ui_system_inspector_set(!is_inspecting);
        // A game has its own.
        if (!editor->is_embedded && ui_menu_item_ex("Memory", &(UI_MENU_ITEM_CONFIG){.shortcut = "F9", .is_checked = editor->memory_overlay.open})) editor->memory_overlay.open = !editor->memory_overlay.open;
        if (!editor->is_embedded && ui_menu_item_ex("Thread Profiler", &(UI_MENU_ITEM_CONFIG){.shortcut = "F10", .is_checked = editor->profiler.open})) editor->profiler.open = !editor->profiler.open;
        if (!editor->is_embedded && editor->has_project) {
            const b8 is_building = editor->game_lib.process != 0;
            ui_separator(0);
            if (ui_menu_item_ex(is_building ? "Building the Game Library..." : "Build Game Library", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_HAMMER, .shortcut = "Ctrl+B", .is_disabled = is_building || !editor->game_lib.can_build})) {
                editor_game_lib_build(editor);
            }
            editor_text_editor_menu_build(editor);
        }
        ui_submenu_end();
    }
    if (ui_submenu_begin("Help")) {
        if (ui_menu_item_ex("Search Help", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_SEARCH, .shortcut = "F1"})) panel_help_search_begin(editor);
        ui_separator(0);
        if (ui_menu_item_ex("First Steps", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_BOOK_OPEN})) panel_help_open(editor, "first-steps");
        if (ui_menu_item("Scripting")) panel_help_open(editor, "README");
        if (ui_menu_item("Components, Functions and Types")) panel_help_open(editor, "reference/README");
        ui_separator(0);
        if (ui_menu_item_ex("About Ywmaa Engine", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_INFO})) editor->about_open = true;
        ui_submenu_end();
    }
    ui_menu_bar_end();
}

static void about_modal_build(EDITOR* editor) {
    if (!editor->about_open) return;
    b8 is_open = true;
    if (!ui_modal_begin_key("##about_engine", "About Ywmaa Engine", &is_open)) {
        if (!is_open) editor->about_open = false;
        return;
    }
    const YENGINE_VERSION ver = yengine_version();
#ifdef _DEBUG
    const char* build_kind = "Debug";
#else
    const char* build_kind = "Release";
#endif
    const char* renderer_name = renderer_plugin_name_get(renderer_get_backend_api());
    if (!renderer_name || !renderer_name[0]) renderer_name = "none";

    char line[256];
    ui_label("Ywmaa Engine")->style.font_size = editor_sizes()->font_size_heading * 1.25f;
    snprintf(line, sizeof(line), "Version %s (%s)", ver.string, build_kind);
    ui_label(line);
    snprintf(line, sizeof(line), "Renderer: %s", renderer_name);
    editor_muted(ui_label(line));
    snprintf(line, sizeof(line), "Game Library API v%u | Script API v%u | File Format v%u",
             (u32)GAME_LIB_API_VERSION, (u32)YSCRIPT_API_VERSION, (u32)YTEXT_VERSION);
    editor_muted(ui_paragraph(line));
    if (editor->has_project) {
        snprintf(line, sizeof(line), "Project: %s (targets %s)",
                 editor->project.name,
                 editor->project.engine_version[0] ? editor->project.engine_version : "not set");
        editor_muted(ui_paragraph(line));
    }

    editor_choices_begin();
    const b8 copies = ui_button("Copy Version Info");
    const b8 closes = ui_button("Close");
    ui_row_end();
    if (copies) {
        char info[384];
        snprintf(info, sizeof(info), "Ywmaa Engine v%s (%s)\nRenderer: %s\nGame Library API: v%u\nScript API: v%u\nFile Format: v%u",
                 ver.string, build_kind, renderer_name,
                 (u32)GAME_LIB_API_VERSION, (u32)YSCRIPT_API_VERSION, (u32)YTEXT_VERSION);
        platform_clipboard_set_text(info, (u32)strlen(info));
        ui_toast(UI_TOAST_INFO, "Version info copied to clipboard.", 4.0f);
    }
    if ((closes || copies) && is_open) ui_popup_close();
    ui_modal_end();
    if (closes || copies || !is_open) editor->about_open = false;
}

static void version_modal_build(EDITOR* editor) {
    if (!editor->version_modal.is_open || !editor->has_project) return;
    const b8 is_older = editor->version_modal.compat == YVERSION_COMPAT_OLDER_ENGINE;
    const char* title = is_older ? "Project from an Older Engine" : "Project from a Newer Engine";
    b8 is_open = true;
    if (!ui_modal_begin_key("##engine_version", title, &is_open)) {
        if (!is_open) editor->version_modal.is_open = false;
        return;
    }
    const char* current = yengine_version_string();
    const char* proj_ver = editor->version_modal.project_version;
    char msg[384];
    b8 keeps = false;
    b8 upgrades = false;
    if (is_older) {
        snprintf(msg, sizeof(msg),
                 "This project targets Ywmaa Engine v%s, but you are running v%s. Upgrading will update engine_version in project.yproj.",
                 proj_ver, current);
        ui_paragraph(msg);
        char keep_lbl[64], upgrade_lbl[64];
        snprintf(keep_lbl, sizeof(keep_lbl), "Keep v%s", proj_ver);
        snprintf(upgrade_lbl, sizeof(upgrade_lbl), "Upgrade to v%s", current);
        editor_choices_begin();
        keeps = ui_button(keep_lbl);
        upgrades = ui_button(upgrade_lbl);
        ui_row_end();
    } else {
        snprintf(msg, sizeof(msg),
                 "This project was created with Ywmaa Engine v%s, which is newer than the running v%s. Saving may drop settings added in newer versions.",
                 proj_ver, current);
        ui_paragraph(msg);
        editor_choices_begin();
        keeps = ui_button("Continue Anyway");
        ui_row_end();
    }
    if ((keeps || upgrades) && is_open) ui_popup_close();
    ui_modal_end();
    if (upgrades) {
        if (project_migrate_to_current_engine(&editor->project)) {
            editor->project_saved = editor->project;
            char toast[128];
            snprintf(toast, sizeof(toast), "Project upgraded to engine v%s.", current);
            ui_toast(UI_TOAST_INFO, toast, 5.0f);
        } else {
            ui_toast(UI_TOAST_ERROR, "Failed to update project.yproj.", 6.0f);
        }
    }
    if (keeps || upgrades || !is_open) editor->version_modal.is_open = false;
}

static void start_screen_build(EDITOR* editor) {
    UI_BOX* screen = ui_column_begin("start");
    screen->size[UI_AXIS_X] = screen->size[UI_AXIS_Y] = UI_GROW(1);
    screen->layout.main_align = screen->layout.cross_align = UI_ALIGN_CENTER;
    ui_label("Ywmaa Editor")->style.font_size = editor_sizes()->font_size_heading * 1.75f;
    char ver[80];
    snprintf(ver, sizeof(ver), "Version %s", yengine_version_string());
    editor_muted(ui_label(ver));
    if (editor->message[0]) ui_label(editor->message);
    if (editor->is_embedded) {
        ui_label("Start the game with --project=<folder>.");
    } else {
        ui_row_begin("choices");
        if (ui_button(UI_ICON_FOLDER_OPEN " Open Project...")) editor_dialog_open(editor, EDITOR_DIALOG_PROJECT_OPEN);
        if (ui_button(UI_ICON_FOLDER_PLUS " New Project...")) editor_new_project_open(editor);
        if (ui_button(UI_ICON_CIRCLE_HELP " First Steps")) panel_help_open(editor, "first-steps");
        ui_row_end();
    }
    ui_column_end();
}

b8 editor_is_typing(void) {
    const UI_BOX* focused = ui_box_from_id(ui_focus_get());
    return focused && focused->role == UI_ROLE_TEXT_INPUT;
}

static void shortcuts_update(EDITOR* editor) {
    // A question or a file dialog has all keys.
    if (editor->dialog || editor->new_project.is_open || editor->text_editor_menu.is_open || editor->copy_question.is_asking || editor->scene_io.is_asking || editor->scene_io.is_asking_disk || panel_asset_browser_is_asking(&editor->asset_browser) || editor->about_open || editor->version_modal.is_open || ui_modal_is_active()) {
        editor->shortcut = (E_KEYS)0;
        return;
    }
    // While something is dragged, the scene is the gizmo's.
    const b8 is_typing = editor_is_typing() || editor_gizmo_is_dragging(&editor->gizmo);

    if (input_is_key_just_pressed(KEY_F1)) panel_help_search_begin(editor);

    if (!editor->is_embedded) {
        if (input_is_key_just_pressed(KEY_F8)) ui_system_inspector_set(!ui_system_inspector_is_open());
        // The code has some of these itself: breakpoints and steps, and with Shift upper and lower case.
        const b8 is_code = panel_script_code_has_keys(editor);
        performance_overlay_key_set(is_code ? (E_KEYS)0 : KEY_F3);  // the next match there
        if (input_is_key_just_pressed(KEY_F9) && !is_code) editor->memory_overlay.open = !editor->memory_overlay.open;
        if (input_is_key_just_pressed(KEY_F10) && !is_code) editor->profiler.open = !editor->profiler.open;
        const b8 has_scene = editor->has_project, shift = editor->shortcut_shift;
        if (editor->shortcut == KEY_O) editor_dialog_open(editor, has_scene && !shift ? EDITOR_DIALOG_SCENE_OPEN : EDITOR_DIALOG_PROJECT_OPEN);
        if (editor->shortcut == KEY_N && has_scene) editor_request(editor, EDITOR_REQUEST_SCENE_NEW, 0);
        if (editor->shortcut == KEY_S && has_scene) {
            if (panel_script_graph_wants_save(editor) && !shift) panel_script_graph_save(editor);
            else if (panel_anim_graph_wants_shortcuts(editor) && !is_typing && !shift) panel_anim_graph_save(editor);
            else editor_request(editor, shift ? EDITOR_REQUEST_SAVE_AS : EDITOR_REQUEST_SAVE, 0);
        }
        if (editor->shortcut == KEY_W && has_scene) editor_request(editor, EDITOR_REQUEST_SCENE_CLOSE, 0);
#ifndef YASSETS_COOKED_ONLY
        if (editor->shortcut == KEY_E && shift && has_scene) ui_dock_show(&editor->dock, EDITOR_PANE_EXPORT);
#endif
        if (editor->shortcut == KEY_TAB && has_scene) editor_scene_tabs_step(editor, shift ? -1 : 1);
        if (editor->shortcut == KEY_B && has_scene) editor_game_lib_build(editor);
        if (editor->shortcut == KEY_Q) editor_request(editor, EDITOR_REQUEST_QUIT, 0);
        if (editor_play_is_there(editor) && !(is_code && editor->key_shift)) {
            if (input_is_key_just_pressed(KEY_F5)) {
                if (editor->key_shift) editor_play_stop(editor);
                else editor_request(editor, EDITOR_REQUEST_PLAY, 0);
            }
            if (input_is_key_just_pressed(KEY_F6)) editor_request(editor, EDITOR_REQUEST_PLAY_SCENE, 0);
        }
    }
    if (!is_typing && panel_anim_graph_wants_shortcuts(editor)) {
        if (editor->shortcut == KEY_Z && !editor->shortcut_shift) {
            panel_anim_graph_undo(editor);
            editor->shortcut = (E_KEYS)0;
        } else if ((editor->shortcut == KEY_Z && editor->shortcut_shift) || editor->shortcut == KEY_Y) {
            panel_anim_graph_redo(editor);
            editor->shortcut = (E_KEYS)0;
        }
    }
    if (!is_typing && panel_script_graph_wants_shortcuts(editor)) {
        if (editor->shortcut == KEY_Z && !editor->shortcut_shift) {
            panel_script_graph_undo(editor);
            editor->shortcut = (E_KEYS)0;
        } else if ((editor->shortcut == KEY_Z && editor->shortcut_shift) || editor->shortcut == KEY_Y) {
            panel_script_graph_redo(editor);
            editor->shortcut = (E_KEYS)0;
        }
    }
    if (editor->edit.journal && !is_typing) {
        if (editor->shortcut == KEY_Z && !editor->shortcut_shift) editor_undo(editor);
        else if ((editor->shortcut == KEY_Z && editor->shortcut_shift) || editor->shortcut == KEY_Y) editor_redo(editor);
    }
    // Not while the camera flies: D is a direction then, and Ctrl may be held.
    if (!is_typing && !editor->viewport.drag && !editor->assets.is_dragging) {
        if (editor->shortcut == KEY_C) editor_copy(editor);
        else if (editor->shortcut == KEY_X) editor_cut(editor);
        else if (editor->shortcut == KEY_V) editor_paste(editor);
        else if (editor->shortcut == KEY_D) editor_duplicate(editor);
    }
    if (editor->assets.is_active && !is_typing) {
        if (input_is_key_just_pressed(KEY_F2)) panel_asset_browser_rename_begin(editor);
        if (input_is_key_just_pressed(KEY_DELETE)) panel_asset_browser_delete_ask(editor);
    } else if (editor->edit.tree && !is_typing) {
        if (input_is_key_just_pressed(KEY_F2) && editor->edit.selection.count == 1u) panel_scene_tree_rename_begin(&editor->edit, &editor->scene_tree_panel, editor->edit.selection.primary);
        if (input_is_key_just_pressed(KEY_DELETE) && editor->edit.selection.count > 0u) edit_selection_delete(&editor->edit);
    }
    editor->shortcut = (E_KEYS)0;
    editor->shortcut_shift = false;
}

f32 editor_game_panel_width(const EDITOR* editor) {
    const f32 width = ui_box_root()->rect.w * 0.4f, least = YMAX(420.0f, editor->theme.font_size * 32.0f);
    return YMAX(width, least);
}

static void parts_build(EDITOR* editor) {
    dialog_answer_take(editor);
    edit_selection_prune(&editor->edit);
    editor_assets_update(editor);
    editor_materials_update(editor);
    shortcuts_update(editor);

    const EDITOR_ARRANGEMENT* arrangement = editor_theme_arrangement_get(editor->settings.theme);
    editor_theme_arrangement_use(arrangement);
    if (editor->is_embedded) panel_viewport_game_build(editor);

    // Scrolled as before after another tab, and after playing with the editor in the game.
    ui_scroll_keep_begin();
    UI_BOX* panel = ui_panel_begin("editor", 0);
    if (!panel) {
        ui_scroll_keep_end();
        return;
    }
    panel->flags |= UI_BOX_FLAG_FLOATING;
    panel->size[UI_AXIS_Y] = UI_GROW(1);
    if (editor->is_embedded) {
        panel->size[UI_AXIS_X] = UI_FIXED(editor_game_panel_width(editor));
    } else {
        panel->size[UI_AXIS_X] = UI_GROW(1);
    }
    panel->style.corner_radius = panel->style.border_width = 0.0f;
    panel->style.background = editor->backdrop;
    panel->layout.padding = UI_EDGES_ALL(editor->theme.gap_small);
    panel->layout.gap = editor->theme.gap_small;
    UI_BOX* top = ui_row_begin("top");
    top->size[UI_AXIS_X] = UI_GROW(1);
    top->layout.cross_align = UI_ALIGN_CENTER;
    menus_build(editor);
    editor_play_tools_build(editor);
    ui_row_end();
    if (editor->is_embedded && editor->edit.tree && editor->viewport.game_camera) panel_viewport_tools_build(editor);
    if (editor->has_project || editor->edit.tree) {
        const char* titles[EDITOR_PANE_COUNT];
        memcpy(titles, pane_titles, sizeof(titles));
        ui_dock_render_ex(&editor->dock, "dock", &(UI_DOCK_CONFIG){.tabs = arrangement->tabs, .gap = arrangement->pane_gap, .titles = titles, .draw_pane = pane_build, .user_data = editor, .can_move = true, .can_close = true, .hides_close = true});
    } else if (editor->help.is_on_start_screen) {
        panel_help_build(editor);
    } else {
        start_screen_build(editor);
    }
    ui_panel_end();
    ui_scroll_keep_end();
    if (editor->is_embedded) panel_viewport_game_drop_update(editor);
    editor_inspector_popups_build(editor);
    if (editor->has_project) panel_asset_browser_dialogs_build(editor);
    if (editor->has_project) editor_copy_question_build(editor);
    about_modal_build(editor);
    if (!editor->is_embedded) {
        version_modal_build(editor);
        editor_memory_overlay_build(&editor->memory_overlay);
        panel_profiler_overlay_build(&editor->profiler);
        editor_game_lib_update(editor);
        editor_scripts_update(editor);
        panel_export_update(editor);
        editor_new_project_build(editor);
        editor_text_editor_question_build(editor);
        editor_scene_io_build(editor);
        editor_scene_tabs_update(editor);
        editor_play_update(editor);
        editor_title_update(editor);
        panel_viewport_quick_cover_build(editor);
    }

    if (editor->edit.is_document && editor->edit.tree) {
        const VIEWPORT_PLACE place = panel_viewport_place_get(&editor->viewport);
        scene_switches_effects_update(editor->edit.tree, panel_viewport_place_camera(&editor->viewport, &place).position);
        scene_tree_update(editor->edit.tree);
        scene_surroundings_update(&editor->surroundings, editor->edit.tree, editor->edit.root, editor->viewport.render_scene);
    }
    editor_animation_update(editor);
    editor_preview_update(editor);
    // Loads what is new and removes what is gone. Only editor_animation_show lets an animation move.
    if (!editor->is_embedded && editor->viewport.render_scene) render_scene_update(editor->viewport.render_scene, 0.0f);
    panel_viewport_draw(editor);

    // A text is saved when its field is left, everything else right away.
    if (editor->has_project && !ui_wants_keyboard()) editor_project_save(editor);
    if (editor->has_project && !input_is_button_pressed(BUTTON_LEFT)) layout_save(editor);
    if (editor->has_project && editor->viewport.drag_ended) view_save(editor);
}

void editor_build(EDITOR* editor) {
    if (!editor || !ui_host_plugin_get("ywmaa_ui")) return;
    theme_update(editor);
    ui_theme_push(&editor->theme);
    parts_build(editor);
    ui_theme_pop();
    settings_save_changes(editor);
}

//END Building
#endif  // YUI_YWMAA
