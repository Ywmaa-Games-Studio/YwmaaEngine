#include "editor_new_project.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <io/filesystem.h>
#include <io/folder_view.h>
#include <platform/platform_process.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#include <stdio.h>
#include <string.h>

void editor_new_project_open(EDITOR* editor) {
    EDITOR_NEW_PROJECT* state = &editor->new_project;
    char zig[VFS_PATH_MAX];
    *state = (EDITOR_NEW_PROJECT){.is_open = true, .code = EDITOR_CODE_C, .has_zig = platform_process_find("zig", zig)};
    snprintf(state->name, sizeof(state->name), "My Game");
    // Beside the last one: its file, its folder, and what that is in.
    snprintf(state->folder, sizeof(state->folder), "%s", editor->settings.last_project);
    for (char* c = state->folder; *c; ++c) if (*c == '\\') *c = '/';
    for (u32 i = 0; i < 2; ++i) {
        char* slash = strrchr(state->folder, '/');
        if (slash) *slash = 0;
        else state->folder[0] = 0;
    }
    if (!state->folder[0] || !filesystem_exists(state->folder)) {
        char home[FOLDER_PATH_MAX];
        folder_home_get(home);
        snprintf(state->folder, sizeof(state->folder), "%s", home);
    }
}

void editor_new_project_folder_set(EDITOR* editor, const char* folder) {
    snprintf(editor->new_project.folder, sizeof(editor->new_project.folder), "%s", folder);
}

b8 editor_new_project_path(const EDITOR_NEW_PROJECT* state, char out_path[VFS_PATH_MAX]) {
    char name[EDITOR_CODE_NAME_MAX];
    editor_code_name(state->name, name);
    u64 length = strlen(state->folder);
    while (length && (state->folder[length - 1] == '/' || state->folder[length - 1] == '\\')) --length;
    return state->folder[0] && snprintf(out_path, VFS_PATH_MAX, "%.*s/%s", (int)length, state->folder, name) < VFS_PATH_MAX;
}

// True if a field was left with Enter.
static b8 form_build(EDITOR* editor) {
    EDITOR_NEW_PROJECT* state = &editor->new_project;
    UI_SIZE field = UI_GROW(1);
    field.min = editor_sizes()->font_size * 12.0f;
    UI_BOX* form = ui_grid_begin("form", (UI_SIZE[]){UI_FIT(), field}, 2);
    form->size[UI_AXIS_X] = UI_GROW(1);
    form->layout.cross_align = UI_ALIGN_CENTER;
    editor_muted(ui_label("Name"));
    b8 is_entered = (ui_text_input("##name", state->name, sizeof(state->name)) & UI_TEXT_INPUT_SUBMITTED) != 0;
    ui_accessible_name("Name");
    editor_muted(ui_label("In the folder"));
    UI_BOX* row = ui_row_begin("folder");
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->layout.cross_align = UI_ALIGN_CENTER;
    is_entered |= (ui_text_input("##folder", state->folder, sizeof(state->folder)) & UI_TEXT_INPUT_SUBMITTED) != 0;
    ui_accessible_name("In the folder");
    if (editor_icon_button("##choose", UI_ICON_FOLDER_OPEN, "Choose a Folder...")) editor_dialog_open(editor, EDITOR_DIALOG_PROJECT_NEW);
    ui_row_end();
    editor_muted(ui_label("Code"));
    static const char* const languages[EDITOR_CODE_COUNT] = {"No Code", "C", "Zig"};
    ui_tabs("##code", &state->code, languages, EDITOR_CODE_COUNT);
    ui_grid_end();
    return is_entered;
}

void editor_new_project_build(EDITOR* editor) {
    EDITOR_NEW_PROJECT* state = &editor->new_project;
    if (!state->is_open) return;
    b8 is_open = true;
    if (!ui_modal_begin_key("##new_project", "New Project", &is_open)) return;
    const b8 is_entered = form_build(editor);
    static const char* const notes[EDITOR_CODE_COUNT] = {
        "Only scenes and assets. Code can be added later, in the pane Project.",
        "Writes build.zig and a first source file, and builds them. Zig also compiles C.",
        "Writes build.zig and a first source file, and builds them."};
    editor_muted(ui_paragraph(notes[state->code]));
    if (state->code != EDITOR_CODE_NONE && !state->has_zig) {
        ui_paragraph(UI_ICON_ALERT_TRIANGLE " The Zig compiler wasn't found. To build the code, get version 0.17 from ziglang.org, and make sure that it is in PATH.")->style.text_color = ui_theme_get()->accent;
    }
    char path[VFS_PATH_MAX], text[VFS_PATH_MAX + 64];
    const b8 has_path = state->name[0] && editor_new_project_path(state, path);
    const b8 has_folder = has_path && filesystem_exists(state->folder), is_taken = has_folder && project_exists(path);
    if (!has_path) snprintf(text, sizeof(text), "It needs a name and a folder.");
    else if (!has_folder) snprintf(text, sizeof(text), "There is no folder %s.", state->folder);
    else snprintf(text, sizeof(text), is_taken ? "There is a project in %s already." : "The project is made in %s", path);
    ui_paragraph(text);
    editor_choices_begin();
    const b8 cancels = ui_button("Cancel");
    // Enter only makes a new one: opening another project is for the button.
    const b8 makes = has_folder && (ui_button_key("make", is_taken ? UI_ICON_FOLDER_OPEN " Open It" : UI_ICON_FOLDER_PLUS " Create") || (is_entered && !is_taken));
    ui_row_end();
    if ((cancels || makes) && is_open) ui_popup_close();
    ui_modal_end();
    if (cancels || makes || !is_open) state->is_open = false;
    if (makes) editor_request(editor, EDITOR_REQUEST_PROJECT_NEW, path);
}

void editor_code_add(EDITOR* editor, E_EDITOR_CODE language) {
    editor_project_save(editor);
    editor_error_begin(editor);
    if (!editor_code_create(&editor->project, language)) {
        editor_error_end(editor, "The code couldn't be added.");
        return;
    }
    editor->project_saved = editor->project;
    editor_engine_tell(&editor->project, editor->play.program);
    editor->new_project.builds_first = true;
    editor_game_lib_close(editor);
    editor_game_lib_open(editor);
    editor->new_project.builds_first = false;
    if (editor->game_lib.can_build) editor_game_lib_build(editor);
    panel_asset_browser_code_changed(editor);
}
#endif  // YUI_YWMAA
