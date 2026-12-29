#include "editor.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <assets/asset_registry.h>
#include <core/version.h>
#include <core/ystring.h>
#include <data_structures/darray.h>
#include <systems/resource_system.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#include <stdio.h>
#include <string.h>

//START Scenes
void editor_scenes_clear(EDITOR* editor) {
    if (!editor->scenes.paths) return;
    for (u32 i = 0; i < darray_length(editor->scenes.paths); ++i) string_free(editor->scenes.paths[i]);
    darray_destroy(editor->scenes.paths);
    darray_destroy(editor->scenes.ids);
    editor->scenes = (EDITOR_SCENE_LIST){0};
}

void editor_scenes_find(EDITOR* editor) {
    editor_scenes_clear(editor);
    editor->scenes.paths = darray_create(char*);
    editor->scenes.ids = darray_create(ASSET_ID);
    ASSET_REGISTRY* registry = resource_system_registry();
    const u32 count = registry ? asset_registry_count(registry) : 0;
    for (u32 i = 0; i < count; ++i) {
        ASSET_INFO info;
        if (!asset_registry_at(registry, i, &info) || info.type != ASSET_TYPE_SCENE || strncmp(info.path, "res://", 6) != 0) continue;
        char* path = string_duplicate(info.path);
        darray_push(editor->scenes.paths, path);
        darray_push(editor->scenes.ids, info.id);
    }
}

static void scene_build(EDITOR* editor) {
    const u32 count = editor->scenes.paths ? (u32)darray_length(editor->scenes.paths) : 0;
    i32 chosen = -1;
    for (u32 i = 0; i < count; ++i) if (asset_id_equal(editor->scenes.ids[i], editor->project.entry_scene)) chosen = (i32)i;
    const char** names = ui_frame_allocate(sizeof(const char*) * (count + 1) * 2);
    char(*texts)[2][VFS_PATH_MAX] = ui_frame_allocate(sizeof(*texts) * (count + 1));
    if (!names || !texts) return;
    for (u32 i = 0; i < count; ++i) {
        edit_asset_name(editor->scenes.paths[i], texts[i][0], texts[i][1]);
        names[i] = texts[i][0];
        names[count + 1 + i] = texts[i][1];
    }
    if (ui_combo_details("##scene", &chosen, names, names + count + 1, count) && chosen >= 0 && chosen < (i32)count) {
        editor->project.entry_scene = editor->scenes.ids[chosen];
        string_ncopy(editor->project.entry_scene_path, editor->scenes.paths[chosen], sizeof(editor->project.entry_scene_path) - 1);
    }
    ui_accessible_name("Entry scene");
    if (chosen >= 0) ui_tooltip(editor->scenes.paths[chosen]);
}
//END Scenes

static void name_build(const char* name, const char* help) {
    editor_muted(ui_label(name));
    if (help) ui_tooltip(help);
}

static void library_build(EDITOR* editor, b8 is_narrow) {
    EDITOR_GAME_LIB* lib = &editor->game_lib;
    if (!editor_code_exists(&editor->project)) {
        if (!is_narrow) name_build("", 0);
        UI_BOX* row = ui_row_begin("code_add");
        row->size[UI_AXIS_X] = UI_GROW(1);
        row->layout.wrap = 1;
        if (ui_button(UI_ICON_FILE_PLUS " Add C Code")) editor_code_add(editor, EDITOR_CODE_C);
        ui_tooltip("Writes build.zig and src/ with a first file, and builds them");
        if (ui_button(UI_ICON_FILE_PLUS " Add Zig Code")) editor_code_add(editor, EDITOR_CODE_ZIG);
        ui_tooltip("Writes build.zig and src/ with a first file, and builds them");
        ui_row_end();
        if (!lib->name[0]) return;
        if (!is_narrow) name_build("", 0);
    }
    if (!lib->name[0] && !lib->can_build) return;
    if (!is_narrow) name_build("", 0);
    UI_BOX* column = ui_column_begin("library_state");
    column->size[UI_AXIS_X] = UI_GROW(1);
    if (lib->message[0]) {
        const b8 is_bad = lib->state == EDITOR_GAME_LIB_MISSING || lib->state == EDITOR_GAME_LIB_BROKEN;
        ui_paragraph(lib->message)->style.text_color = is_bad ? ui_theme_get()->accent : ui_theme_get()->text_muted;
    }
    if (lib->process) {
        ui_label("Building...");
    } else if (lib->can_build) {
        if (ui_button(UI_ICON_HAMMER " Build")) editor_game_lib_build(editor);
        ui_tooltip("Runs zig build in the project's folder. The library is also loaded again when it is built elsewhere.");
    }
    ui_column_end();
}

void editor_project_pane_build(EDITOR* editor) {
    PROJECT* project = &editor->project;
    UI_BOX* scroll = ui_scroll_begin("project", 0.0f);
    scroll->size[UI_AXIS_X] = UI_GROW(1);
    UI_SIZE field = UI_GROW(1);
    field.min = editor_sizes()->font_size * 9.0f;
    const UI_SIZE columns[] = {UI_FIT(), field};
    // Beside the Scene Tree there is no room for both: each name is above its field then.
    const b8 is_narrow = scroll->rect.w > 0.0f && scroll->rect.w < editor_sizes()->font_size * 22.0f;
    UI_BOX* form = is_narrow ? ui_grid_begin("form", &columns[1], 1) : ui_grid_begin("form", columns, 2);
    form->size[UI_AXIS_X] = UI_GROW(1);
    form->layout.cross_align = UI_ALIGN_CENTER;

    name_build("Name", 0);
    ui_text_input("##name", project->name, sizeof(project->name));
    ui_accessible_name("Name");

    name_build("Entry scene", "The scene the game starts with");
    scene_build(editor);

    name_build("Renderer", 0);
    static const char* const names[] = {"Vulkan", "WebGPU"};
    i32 renderer = strings_equal(project->renderer, "WEBGPU");
    if (ui_dropdown("##renderer", &renderer, names, 2)) string_ncopy(project->renderer, renderer ? "WEBGPU" : "VULKAN", sizeof(project->renderer) - 1);
    ui_accessible_name("Renderer");

    name_build("Start memory (MiB)", "What the game takes from the system when it starts. 0: the engine's default, 64 MiB");
    i32 size = (i32)project->initial_size_mib;
    if (ui_number_input_i32("##memory", &size, 0, 65536)) project->initial_size_mib = (u32)size;
    ui_accessible_name("Start memory in MiB");

    name_build("Physics steps per second", "How often bodies move. More is more exact, and costs more. 0: the engine's default, 60. Gravity can be set in project.yproj");
    i32 steps = (i32)project->physics_steps_per_second;
    if (ui_number_input_i32("##physics_steps", &steps, 0, 1000)) project->physics_steps_per_second = (u32)steps;
    ui_accessible_name("Physics steps per second");

    name_build("Game library", "The library with the game's C or Zig code, without lib and .so. Empty: there is none");
    ui_text_input("##library", project->game_lib, sizeof(project->game_lib));
    ui_accessible_name("Game library");
    if (!editor->is_embedded) library_build(editor, is_narrow);

    name_build("Engine version", "The Ywmaa Engine version recorded in project.yproj");
    UI_BOX* ver_row = ui_row_begin("engine_ver_row");
    ver_row->size[UI_AXIS_X] = UI_GROW(1);
    ver_row->layout.cross_align = UI_ALIGN_CENTER;
    const char* current_ver = yengine_version_string();
    const char* proj_ver = project->engine_version[0] ? project->engine_version : "Not set";
    ui_label(proj_ver);
    if (!strings_equal(project->engine_version, current_ver)) {
        const E_YVERSION_COMPAT compat = project_engine_version_check(project);
        char btn_lbl[64];
        snprintf(btn_lbl, sizeof(btn_lbl), compat == YVERSION_COMPAT_OLDER_ENGINE ? "Upgrade to v%s" : "Update to v%s", current_ver);
        if (ui_button(btn_lbl)) {
            if (project_migrate_to_current_engine(project)) {
                editor->project_saved = *project;
                char toast[128];
                snprintf(toast, sizeof(toast), "Project engine version updated to v%s.", current_ver);
                ui_toast(UI_TOAST_INFO, toast, 5.0f);
            } else {
                ui_toast(UI_TOAST_ERROR, "Failed to update project.yproj.", 6.0f);
            }
        }
    }
    ui_row_end();

    name_build("Folder", 0);
    ui_text_selectable(ui_paragraph(project->folder));
    ui_grid_end();
    ui_scroll_end();
}
#endif  // YUI_YWMAA
