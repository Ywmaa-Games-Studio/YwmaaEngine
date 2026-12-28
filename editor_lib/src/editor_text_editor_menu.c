#include "editor_text_editor.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <core/ystring.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#include <stdio.h>
#include <string.h>

static void choose(EDITOR* editor, const char* id) {
    snprintf(editor->settings.text_editor.id, sizeof(editor->settings.text_editor.id), "%s", id);
}

void editor_text_editor_menu_build(EDITOR* editor) {
    EDITOR_TEXT_EDITOR_MENU* menu = &editor->text_editor_menu;
    if (!editor_text_editor_is_supported() || !ui_submenu_begin("Text Editor for Code")) {
        menu->was_built = false;
        return;
    }
    EDITOR_TEXT_EDITOR_INFO info;
    if (!menu->was_built) {
        menu->looked = 0;
        for (u32 i = 0; editor_text_editor_get(i, &info); ++i) if (info.is_there) menu->looked |= 1u << i;
    }
    menu->was_built = true;
    const char* now = editor->settings.text_editor.id;
    const char* first = 0;
    for (u32 i = 0; !first && editor_text_editor_name(i); ++i) if (menu->looked & (1u << i)) first = editor_text_editor_name(i);
    char text[96];
    snprintf(text, sizeof(text), "Automatic (%s)", first ? first : "as the System");
    if (ui_menu_item_key("automatic", text, &(UI_MENU_ITEM_CONFIG){.is_checked = !now[0]})) choose(editor, "");
    ui_separator(0);
    for (u32 i = 0; editor_text_editor_name(i); ++i) {
        if (!(menu->looked & (1u << i))) continue;
        const char* id = editor_text_editor_id(i);
        if (ui_menu_item_ex(editor_text_editor_name(i), &(UI_MENU_ITEM_CONFIG){.is_checked = strings_equal(now, id)})) choose(editor, id);
    }
    if (ui_menu_item_ex("As the System", &(UI_MENU_ITEM_CONFIG){.is_checked = strings_equal(now, "system")})) choose(editor, "system");
    if (ui_menu_item_ex("Another Program...", &(UI_MENU_ITEM_CONFIG){.is_checked = strings_equal(now, "own")})) {
        menu->is_open = true;
        const char* command = editor->settings.text_editor.command;
        snprintf(menu->command, sizeof(menu->command), "%s", command[0] ? command : "my_editor \"{file}\"");
    }
    ui_submenu_end();
}

void editor_text_editor_question_build(EDITOR* editor) {
    EDITOR_TEXT_EDITOR_MENU* menu = &editor->text_editor_menu;
    if (!menu->is_open) return;
    b8 is_open = true;
    if (!ui_modal_begin_key("##text_editor", "Text Editor for Code", &is_open)) return;
    ui_paragraph("The program, and what it gets. {file} is the file, {line} the line, and {project} the project's folder.");
    const b8 is_submitted = (ui_text_input("##command", menu->command, sizeof(menu->command)) & UI_TEXT_INPUT_SUBMITTED) != 0;
    ui_accessible_name("Command");
    if (ui_last_box()) ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
    char buffer[VFS_PATH_MAX + EDITOR_TEXT_EDITOR_COMMAND_MAX];
    const char* parts[EDITOR_COMMAND_PARTS_MAX];
    const b8 is_whole = editor_command_split(menu->command, "project", "file", 1, buffer, sizeof(buffer), parts);
    const b8 has_file = strstr(menu->command, "{file}") != 0;
    editor_muted(ui_paragraph(!is_whole ? "It is empty, or a quote has no end." : !has_file ? "Without {file} the program doesn't know what to open." : "Quotes keep a path with spaces together: \"{file}\""));
    editor_choices_begin();
    const b8 cancels = ui_button("Cancel");
    const b8 takes = (ui_button("Use It") || is_submitted) && is_whole && has_file;
    ui_row_end();
    if ((cancels || takes) && is_open) ui_popup_close();
    ui_modal_end();
    if (takes) {
        choose(editor, "own");
        snprintf(editor->settings.text_editor.command, sizeof(editor->settings.text_editor.command), "%s", menu->command);
    }
    if (cancels || takes || !is_open) menu->is_open = false;
}
#endif  // YUI_YWMAA
