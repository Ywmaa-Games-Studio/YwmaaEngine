#include "editor.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <core/engine.h>
#include <core/event.h>
#include <core/logger.h>
#include <core/ymemory.h>
#include <core/ystring.h>
#include <input/input.h>
#include <io/filesystem.h>
#include <platform/platform.h>
#include <platform/platform_shell.h>
#include <systems/resource_system.h>
#include <ui/ui_core.h>
#include <ui/ui_host.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>
#include <ywmaa_ui_plugin_main.h>

#include <string.h>

#define SETTINGS_PATH "user://editor.cfg"

static const char* const pane_titles[EDITOR_PANE_COUNT] = {"Project", "Console", "Profiler"};

//START Layout
static void layout_reset(EDITOR* editor) {
    UI_DOCK_SPACE* dock = &editor->dock;
    ui_dock_init(dock);
    u32 top = 0, bottom = 0;
    ui_dock_split(dock, dock->root, UI_AXIS_Y, 0.55f, &top, &bottom);
    ui_dock_add_tab(dock, top, EDITOR_PANE_PROJECT);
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
    if (!editor_layout_load(&editor->project, editor->is_embedded, layout) || !ui_dock_deserialize(&editor->dock, layout) || !layout_is_known(&editor->dock)) {
        layout_reset(editor);
    }
    ycopy_memory(&editor->dock_seen, &editor->dock, sizeof(editor->dock));
    editor->layout_saved[0] = 0;
    ui_dock_serialize(&editor->dock, editor->layout_saved, sizeof(editor->layout_saved));
}

// Right after a change, so that a crash loses nothing, but not while something is dragged.
static void layout_save(EDITOR* editor) {
    if (memcmp(&editor->dock_seen, &editor->dock, sizeof(editor->dock)) == 0) return;
    ycopy_memory(&editor->dock_seen, &editor->dock, sizeof(editor->dock));
    char layout[EDITOR_LAYOUT_MAX] = {0};
    ui_dock_serialize(&editor->dock, layout, sizeof(layout));
    if (strings_equal(layout, editor->layout_saved)) return;
    ycopy_memory(editor->layout_saved, layout, sizeof(layout));
    editor_layout_save(&editor->project, editor->is_embedded, layout);
}
//END Layout

//START Project
// Compared by value: what is behind the end of a text can differ.
static b8 project_is_same(const PROJECT* a, const PROJECT* b) {
    return asset_id_equal(a->entry_scene, b->entry_scene) && a->initial_size_mib == b->initial_size_mib && strcmp(a->name, b->name) == 0 &&
           strcmp(a->renderer, b->renderer) == 0 && strcmp(a->game_lib, b->game_lib) == 0;
}

static void title_update(EDITOR* editor) {
    if (editor->is_embedded) return;
    char title[PROJECT_NAME_MAX + 32] = "Ywmaa Editor";
    if (editor->has_project) string_format(title, "%s - Ywmaa Editor", editor->project.name);
    platform_window_title_set(platform_window_main_get(), title);
}

static void project_save_changes(EDITOR* editor) {
    if (!editor->has_project || project_is_same(&editor->project, &editor->project_saved)) return;
    editor->project_saved = editor->project;
    title_update(editor);
    if (!project_save(&editor->project)) ui_toast(UI_TOAST_ERROR, "The project couldn't be saved. The console says why.", 0.0f);
}

static void editor_save(EDITOR* editor) {
    if (!editor->has_project) return;
    project_save_changes(editor);
    layout_save(editor);
}

static b8 assets_show(const PROJECT* project) {
    char assets[VFS_PATH_MAX], cache[VFS_PATH_MAX];
    if (!project_path(project, "assets", assets) || !project_path(project, ".ywmaa/cache", cache)) return false;
    // Source control doesn't keep empty folders.
    if (!filesystem_exists(assets)) filesystem_folder_create(assets);
    return resource_system_assets_folder_set(assets) && vfs_mount("cache", cache, false);
}

b8 editor_project_open(EDITOR* editor, const char* path) {
    PROJECT project;
    if (!project_load(path, &project) || (!editor->is_embedded && !assets_show(&project))) {
        string_format(editor->message, "The project couldn't be opened: %.200s", path ? path : "");
        return false;
    }
    editor_save(editor);
    editor->project = editor->project_saved = project;
    editor->has_project = true;
    editor->message[0] = 0;
    string_ncopy(editor->settings.last_project, project.path, sizeof(editor->settings.last_project) - 1);
    editor_scenes_find(editor);
    layout_load(editor);
    title_update(editor);
    PRINT_INFO("Opened the project '%s' (%s).", project.name, project.path);
    return true;
}

const PROJECT* editor_project_get(const EDITOR* editor) {
    return editor->has_project ? &editor->project : 0;
}

static void project_create_in(EDITOR* editor, const char* folder) {
    PROJECT project;
    if (project_exists(folder) || project_create(folder, 0, &project)) {
        editor_project_open(editor, folder);
    } else {
        string_format(editor->message, "No project could be made in %.200s", folder);
    }
}
//END Project

//START File dialogs
static b8 on_dialog(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    (void)code;
    (void)sender;
    EDITOR* editor = listener;
    if (!editor->dialog || context.data.u32[0] != editor->dialog) return false;
    editor->dialog = 0;
    // Opened with the next frame, not in the middle of an event.
    if (context.data.u32[1] == PLATFORM_FILE_DIALOG_CHOSEN && context.data.u32[2]) {
        string_ncopy(editor->pending_path, platform_file_dialog_path_get(0), sizeof(editor->pending_path) - 1);
        engine_request_redraw();
    }
    return false;
}

static void dialog_open(EDITOR* editor, b8 creates) {
    static const PLATFORM_FILE_FILTER filter = {"Projects", "*.yproj"};
    const PLATFORM_FILE_DIALOG_CONFIG config = {
        .kind = creates ? PLATFORM_FILE_DIALOG_FOLDER : PLATFORM_FILE_DIALOG_OPEN,
        .title = creates ? "A folder for the new project" : "Open a project",
        .filters = creates ? 0 : &filter,
        .filter_count = creates ? 0 : 1,
    };
    if (platform_file_dialog_open(&config, &editor->dialog) == PLATFORM_ERROR_SUCCESS) {
        editor->dialog_creates = creates;
    } else {
        ui_toast(UI_TOAST_WARNING, "The file dialog can't be opened now.", 0.0f);
    }
}

static void dialog_answer_take(EDITOR* editor) {
    if (!editor->pending_path[0]) return;
    if (editor->dialog_creates) project_create_in(editor, editor->pending_path);
    else editor_project_open(editor, editor->pending_path);
    if (editor->has_project && editor->message[0]) ui_toast(UI_TOAST_ERROR, editor->message, 0.0f);
    editor->pending_path[0] = 0;
}
//END File dialogs

//START Events
// Asked when the key goes down: by the next frame, Ctrl can be up again.
static b8 on_key(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    (void)code;
    (void)sender;
    if (input_is_key_pressed(KEY_LCONTROL) || input_is_key_pressed(KEY_RCONTROL)) ((EDITOR*)listener)->shortcut = (E_KEYS)context.data.u16[0];
    return false;
}

static void events_listen(EDITOR* editor, b8 listens) {
    if (editor->is_embedded) return;
    b8 (*change)(u16, void*, PFN_on_event) = listens ? event_register : event_unregister;
    change(EVENT_CODE_FILE_DIALOG, editor, on_dialog);
    change(EVENT_CODE_KEY_PRESSED, editor, on_key);
}
//END Events

//START Settings
static void theme_apply(EDITOR* editor) {
    if (editor->is_embedded) return;
    const UI_THEME light = ui_theme_default_light(), dark = ui_theme_default_dark();
    if (!editor->is_theme_set) ui_theme_set(&dark);  // until the system has answered
    editor->is_theme_set = true;
    if (editor->settings.theme == EDITOR_THEME_SYSTEM) {
        ui_theme_follow_system(&light, &dark);
        return;
    }
    ui_theme_follow_stop();
    ui_theme_set(editor->settings.theme == EDITOR_THEME_LIGHT ? &light : &dark);
}

static void settings_save_changes(EDITOR* editor) {
    const EDITOR_SETTINGS* now = &editor->settings;
    const EDITOR_SETTINGS* saved = &editor->settings_saved;
    if (now->theme == saved->theme && now->idle_rendering == saved->idle_rendering && strcmp(now->last_project, saved->last_project) == 0) return;
    editor->settings_saved = editor->settings;
    if (!editor->is_embedded) editor_settings_save(SETTINGS_PATH, now);
}
//END Settings

EDITOR* editor_create(const EDITOR_CONFIG* config) {
    EDITOR* editor = yallocate_aligned(sizeof(EDITOR), 8, MEMORY_TAG_GAME);
    yzero_memory(editor, sizeof(EDITOR));
    editor->is_embedded = config->is_embedded;
    editor_console_create(&editor->console);
    editor_memory_overlay_init(&editor->memory_overlay);
    panel_profiler_init(&editor->profiler);
    if (!editor->is_embedded) {
        events_listen(editor, true);
        editor_settings_load(SETTINGS_PATH, &editor->settings);
        editor->settings_saved = editor->settings;
        engine_idle_rendering_set(editor->settings.idle_rendering);
    }
    const char* path = config->project && config->project[0] ? config->project : editor->settings.last_project;
    if (path[0]) editor_project_open(editor, path);
    if (!editor->has_project) title_update(editor);
    return editor;
}

void editor_destroy(EDITOR* editor) {
    if (!editor) return;
    editor_save(editor);
    settings_save_changes(editor);
    events_listen(editor, false);
    editor_scenes_clear(editor);
    editor_console_destroy(&editor->console);
    yfree(editor);
}

void editor_code_unload(EDITOR* editor) {
    if (!editor) return;
    events_listen(editor, false);
    editor_console_code_unload(&editor->console);
}

void editor_code_load(EDITOR* editor) {
    if (!editor) return;
    events_listen(editor, true);
    editor_console_code_load(&editor->console);
}

//START Building
static void pane_build(u32 pane, void* user_data) {
    EDITOR* editor = user_data;
    if (pane == EDITOR_PANE_PROJECT) editor_project_pane_build(editor);
    else if (pane == EDITOR_PANE_CONSOLE) editor_console_build(&editor->console);
    else if (pane == EDITOR_PANE_PROFILER) panel_profiler_draw_contents(&editor->profiler);
}

static void quit(void) {
    event_fire(EVENT_CODE_APPLICATION_QUIT, 0, (EVENT_CONTEXT){0});
}

static void menus_build(EDITOR* editor) {
    UI_BOX* bar = ui_menu_bar_begin("menu");
    if (bar) bar->size[UI_AXIS_X] = UI_GROW(1);
    if (!editor->is_embedded && ui_submenu_begin("File")) {
        if (ui_menu_item_ex("New Project...", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_FOLDER_PLUS})) dialog_open(editor, true);
        if (ui_menu_item_ex("Open Project...", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_FOLDER_OPEN, .shortcut = "Ctrl+O"})) dialog_open(editor, false);
        ui_separator(0);
        if (ui_menu_item_ex("Quit", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_LOG_OUT, .shortcut = "Ctrl+Q"})) quit();
        ui_submenu_end();
    }
    if (ui_submenu_begin("View")) {
        for (u32 i = 0; i < EDITOR_PANE_COUNT && editor->has_project; ++i) {
            const b8 is_shown = ui_dock_find(&editor->dock, i) != UI_DOCK_NONE;
            if (!ui_menu_item_ex(pane_titles[i], &(UI_MENU_ITEM_CONFIG){.is_checked = is_shown, .keeps_open = true})) continue;
            if (is_shown) ui_dock_close(&editor->dock, i);
            else ui_dock_show(&editor->dock, i);
        }
        if (ui_menu_item_ex("Reset Layout", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_UNDO_2, .is_disabled = !editor->has_project})) layout_reset(editor);
        if (!editor->is_embedded) {
            ui_separator(0);
            if (ui_submenu_begin("Theme")) {
                static const char* const names[EDITOR_THEME_COUNT] = {"As the System", "Light", "Dark"};
                for (u32 i = 0; i < EDITOR_THEME_COUNT; ++i) {
                    if (!ui_menu_item_ex(names[i], &(UI_MENU_ITEM_CONFIG){.is_checked = editor->settings.theme == i, .keeps_open = true})) continue;
                    editor->settings.theme = (E_EDITOR_THEME)i;
                    theme_apply(editor);
                }
                ui_submenu_end();
            }
            if (ui_menu_item_ex("Draw Only Changes", &(UI_MENU_ITEM_CONFIG){.is_checked = editor->settings.idle_rendering, .keeps_open = true})) {
                editor->settings.idle_rendering = !editor->settings.idle_rendering;
                engine_idle_rendering_set(editor->settings.idle_rendering);
            }
        }
        ui_submenu_end();
    }
    if (ui_submenu_begin("Tools")) {
        const b8 is_inspecting = ui_system_inspector_is_open();
        if (ui_menu_item_ex("UI Inspector", &(UI_MENU_ITEM_CONFIG){.shortcut = "F8", .is_checked = is_inspecting})) ui_system_inspector_set(!is_inspecting);
        // A game has its own.
        if (!editor->is_embedded && ui_menu_item_ex("Memory", &(UI_MENU_ITEM_CONFIG){.shortcut = "F9", .is_checked = editor->memory_overlay.open})) editor->memory_overlay.open = !editor->memory_overlay.open;
        if (!editor->is_embedded && ui_menu_item_ex("Thread Profiler", &(UI_MENU_ITEM_CONFIG){.shortcut = "F10", .is_checked = editor->profiler.open})) editor->profiler.open = !editor->profiler.open;
        ui_submenu_end();
    }
    ui_menu_bar_end();
}

static void start_screen_build(EDITOR* editor) {
    UI_BOX* screen = ui_column_begin("start");
    screen->size[UI_AXIS_X] = screen->size[UI_AXIS_Y] = UI_GROW(1);
    screen->layout.main_align = screen->layout.cross_align = UI_ALIGN_CENTER;
    ui_label("Ywmaa Editor")->style.font_size = 28.0f;
    if (editor->message[0]) ui_label(editor->message);
    if (editor->is_embedded) {
        ui_label("Start the game with --project=<folder>.");
    } else {
        ui_row_begin("choices");
        if (ui_button(UI_ICON_FOLDER_OPEN " Open Project...")) dialog_open(editor, false);
        if (ui_button(UI_ICON_FOLDER_PLUS " New Project...")) dialog_open(editor, true);
        ui_row_end();
    }
    ui_column_end();
}

static void shortcuts_update(EDITOR* editor) {
    if (editor->is_embedded) return;
    if (input_is_key_just_pressed(KEY_F8)) ui_system_inspector_set(!ui_system_inspector_is_open());
    if (input_is_key_just_pressed(KEY_F9)) editor->memory_overlay.open = !editor->memory_overlay.open;
    if (input_is_key_just_pressed(KEY_F10)) editor->profiler.open = !editor->profiler.open;
    if (editor->shortcut == KEY_O && !editor->dialog) dialog_open(editor, false);
    if (editor->shortcut == KEY_Q) quit();
    editor->shortcut = (E_KEYS)0;
}

void editor_build(EDITOR* editor) {
    if (!editor || !ui_host_plugin_get("ywmaa_ui")) return;
    if (!editor->is_theme_set) theme_apply(editor);
    dialog_answer_take(editor);
    shortcuts_update(editor);

    UI_BOX* panel = ui_panel_begin("editor", 0);
    if (!panel) return;
    panel->flags |= UI_BOX_FLAG_FLOATING;
    panel->size[UI_AXIS_Y] = UI_GROW(1);
    if (editor->is_embedded) {
        const f32 width = ui_box_root()->rect.w * 0.4f;
        panel->size[UI_AXIS_X] = UI_FIXED(width > 420.0f ? width : 420.0f);
    } else {
        panel->size[UI_AXIS_X] = UI_GROW(1);
    }
    panel->style.corner_radius = panel->style.border_width = 0.0f;
    panel->layout.padding = UI_EDGES_ALL(4);
    menus_build(editor);
    if (editor->has_project) {
        ui_dock_render_ex(&editor->dock, "dock", &(UI_DOCK_CONFIG){.titles = pane_titles, .draw_pane = pane_build, .user_data = editor, .can_move = true, .can_close = true});
    } else {
        start_screen_build(editor);
    }
    ui_panel_end();
    if (!editor->is_embedded) {
        editor_memory_overlay_build(&editor->memory_overlay);
        panel_profiler_overlay_build(&editor->profiler);
    }

    // A text is saved when its field is left, everything else right away.
    if (editor->has_project && !ui_wants_keyboard()) project_save_changes(editor);
    if (editor->has_project && !input_is_button_pressed(BUTTON_LEFT)) layout_save(editor);
    settings_save_changes(editor);
}
//END Building
#endif  // YUI_YWMAA
