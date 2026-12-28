#include "editor_console.h"

#ifdef YUI_YWMAA
#include "editor_theme.h"
#include "edit_context.h"
#include "editor_text_editor.h"

#include <core/console.h>
#include <core/engine.h>
#include <core/ymemory.h>
#include <core/ystring.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

// Of the log. Its lines are only read, so they don't have to be as high as rows that are pressed.
static f32 line_height(void) { return roundf(editor_sizes()->font_size * 1.54f); }

//START Lines
static void line_add(EDITOR_CONSOLE* console, E_LOG_LEVEL level, const char* text, u64 length) {
    if (console->count == EDITOR_CONSOLE_LINES) {
        yfree(console->lines[console->first].text);
        console->first = (console->first + 1) % EDITOR_CONSOLE_LINES;
        console->count--;
    }
    char* copy = yallocate(length + 1, MEMORY_TAG_STRING);
    memcpy(copy, text, length);
    copy[length] = 0;
    console->lines[(console->first + console->count++) % EDITOR_CONSOLE_LINES] = (EDITOR_CONSOLE_LINE){.text = copy, .level = level};
    console->is_changed = true;
}

void editor_console_line_add(EDITOR_CONSOLE* console, E_LOG_LEVEL level, const char* text) {
    line_add(console, level, text, strlen(text));
}

static b8 on_log(void* instance, E_LOG_LEVEL level, const char* message) {
    EDITOR_CONSOLE* console = instance;
    if (!console || !message) return true;
    while (*message) {
        const u64 length = strcspn(message, "\r\n");
        if (length) line_add(console, level, message, length);
        if (length && level <= LOG_LEVEL_ERROR && !console->first_error[0]) {
            static const char mark[] = "[ERROR]: ";
            const u64 skipped = strncmp(message, mark, sizeof(mark) - 1) == 0 ? sizeof(mark) - 1 : 0;
            snprintf(console->first_error, sizeof(console->first_error), "%.*s", (int)(length - skipped), message + skipped);
        }
        message += length;
        message += strspn(message, "\r\n");
    }
    return true;
}

static void lines_clear(EDITOR_CONSOLE* console) {
    for (u32 i = 0; i < console->count; ++i) yfree(console->lines[(console->first + i) % EDITOR_CONSOLE_LINES].text);
    console->first = console->count = 0;
    console->is_changed = true;
}

static void shown_update(EDITOR_CONSOLE* console) {
    static const E_LOG_LEVEL levels[] = {LOG_LEVEL_TRACE, LOG_LEVEL_WARNING, LOG_LEVEL_ERROR};
    console->shown_count = 0;
    for (u32 i = 0; i < console->count; ++i) {
        const EDITOR_CONSOLE_LINE* line = &console->lines[(console->first + i) % EDITOR_CONSOLE_LINES];
        if (line->level <= levels[console->level] && edit_text_has(line->text, console->search)) console->shown[console->shown_count++] = i;
    }
}
//END Lines

void editor_console_create(EDITOR_CONSOLE* console) {
    console->follows = true;
    console_consumer_register(console, on_log, &console->consumer);
}

void editor_console_destroy(EDITOR_CONSOLE* console) {
    console_consumer_update(console->consumer, 0, 0);
    lines_clear(console);
}

void editor_console_code_unload(EDITOR_CONSOLE* console) {
    console_consumer_update(console->consumer, 0, 0);
}

void editor_console_code_load(EDITOR_CONSOLE* console) {
    console_consumer_update(console->consumer, console, on_log);
}

//START Commands
static void command_run(EDITOR_CONSOLE* console) {
    if (!console->input[0]) return;
    string_ncopy(console->commands[console->command_count++ % EDITOR_CONSOLE_COMMANDS], console->input, sizeof(console->input) - 1);
    console->command_back = 0;
    console->follows = true;
    console_command_execute(console->input);
    console->input[0] = 0;
}

static void command_recall(EDITOR_CONSOLE* console, i32 step) {
    const u32 kept = console->command_count < EDITOR_CONSOLE_COMMANDS ? console->command_count : EDITOR_CONSOLE_COMMANDS;
    const i32 back = (i32)console->command_back + step;
    if (back < 0 || back > (i32)kept) return;
    console->command_back = (u32)back;
    const char* text = back ? console->commands[(console->command_count - (u32)back) % EDITOR_CONSOLE_COMMANDS] : "";
    string_ncopy(console->input, text, sizeof(console->input) - 1);
}

static void command_line_build(EDITOR_CONSOLE* console) {
    UI_BOX* row = ui_row_begin("command");
    row->size[UI_AXIS_X] = UI_GROW(1);
    const u32 result = ui_text_input("##command", console->input, sizeof(console->input));
    ui_accessible_name("Command");
    UI_BOX* input = ui_last_box();
    if (input && ui_focus_get() == input->id) {
        u32 count = 0;
        const UI_KEY_EVENT* events = ui_key_events_get(&count);
        for (u32 i = 0; i < count; ++i) {
            if (events[i].type != UI_KEY_EVENT_KEY) continue;
            if (events[i].key == UI_KEY_UP) command_recall(console, 1);
            else if (events[i].key == UI_KEY_DOWN) command_recall(console, -1);
        }
    }
    if (ui_button("Run") || (result & UI_TEXT_INPUT_SUBMITTED)) command_run(console);
    ui_row_end();
}
//END Commands

static Color level_color(E_LOG_LEVEL level, const UI_THEME* theme) {
    const b8 is_dark = theme->text.r > 0.5f;
    if (level == LOG_LEVEL_ERROR) return is_dark ? (Color){{{0.98f, 0.45f, 0.45f, 1.0f}}} : (Color){{{0.72f, 0.08f, 0.08f, 1.0f}}};
    if (level == LOG_LEVEL_WARNING) return is_dark ? (Color){{{0.96f, 0.78f, 0.34f, 1.0f}}} : (Color){{{0.52f, 0.34f, 0.0f, 1.0f}}};
    return level == LOG_LEVEL_INFO ? theme->text : theme->text_muted;
}

const char* editor_console_build(EDITOR_CONSOLE* console, b8 can_open) {
    const char* opened = 0;
    UI_BOX* column = ui_column_begin("console");
    column->size[UI_AXIS_X] = column->size[UI_AXIS_Y] = UI_GROW(1);

    UI_BOX* tools = ui_row_begin("tools");
    tools->layout.cross_align = UI_ALIGN_CENTER;
    tools->size[UI_AXIS_X] = UI_GROW(1);
    static const char* const levels[] = {"All", "Warnings", "Errors"};
    // On a narrow pane the search has a row of its own.
    const UI_THEME* sizes = editor_sizes();
    const b8 is_narrow = tools->rect.w > 0.0f && tools->rect.w < sizes->font_size * 26.0f + sizes->control_padding.x * 6.0f + sizes->icon_button_size;
    if (is_narrow) {
        tools->layout.axis = UI_AXIS_Y;
        tools->layout.cross_align = UI_ALIGN_START;
    }
    if (ui_tabs("##level", &console->level, levels, 3)) console->is_changed = true;
    UI_BOX* search = ui_row_begin("search");
    search->layout.cross_align = UI_ALIGN_CENTER;
    search->size[UI_AXIS_X] = UI_GROW(1);
    editor_row_icon(UI_ICON_SEARCH, ui_theme_get()->text_muted);
    if (ui_text_input("##search", console->search, sizeof(console->search)) & UI_TEXT_INPUT_CHANGED) console->is_changed = true;
    ui_accessible_name("Search the log");
    ui_tooltip("Show only lines with this text");
    if (editor_icon_button("##clear", UI_ICON_TRASH_2, "Clear")) lines_clear(console);
    ui_row_end();
    ui_row_end();

    const b8 has_new = console->is_changed;
    if (has_new) shown_update(console);
    console->is_changed = false;

    const UI_THEME* theme = ui_theme_get();
    // Before the list is built, so that it has the rows for where it is then. Scrolled up to read something, it stays there.
    UI_BOX* box = ui_box_from_id(ui_id_from_label("lines"));
    const f32 height = line_height();
    const f32 end = box ? (f32)console->shown_count * height - box->rect.h : 0.0f;
    if (box && box->rect.h > 0.0f) {
        if (!has_new && !console->is_new) console->follows = box->scroll[UI_AXIS_Y] >= end - height;
        else if (console->follows) ui_scroll_set(box, box->scroll[UI_AXIS_X], end > 0.0f ? end : 0.0f);
        console->is_new = false;
    } else {
        // Its height is known from the next frame on. A pane that was hidden begins with the newest line again.
        console->follows = console->is_new = true;
        engine_request_redraw();
    }
    const UI_VLIST_RANGE range = ui_vlist_begin("lines", console->shown_count, height, 0.0f);
    for (u32 i = range.first; i < range.last; ++i) {
        const EDITOR_CONSOLE_LINE* line = &console->lines[(console->first + console->shown[i]) % EDITOR_CONSOLE_LINES];
        ui_push_id_u64(i);
        char path[VFS_PATH_MAX];
        u32 number;
        const b8 is_place = can_open && editor_text_place_find(line->text, path, &number);
        UI_BOX* row = is_place ? ui_box_begin("##line", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE) : 0;
        if (row) {
            row->size[UI_AXIS_X] = UI_GROW(1);
            row->size[UI_AXIS_Y] = UI_FIXED(height);
        }
        UI_BOX* label = ui_label(line->text);
        label->size[UI_AXIS_X] = UI_GROW(1);
        label->size[UI_AXIS_Y] = UI_FIXED(height);
        label->style.text_max_lines = 1;
        label->style.text_color = level_color(line->level, theme);
        if (is_place) ui_box_end();
        if (row) {
            const UI_SIGNAL signal = ui_box_signal(row);
            if (signal.hovered) row->style.background = theme->button_hot;
            if (signal.double_clicked) opened = line->text;
            char tip[640];
            snprintf(tip, sizeof(tip), "%.540s\nDouble-click: open it in the text editor", line->text);
            ui_last_box_set(row);
            ui_tooltip(tip);
            if (ui_context_menu_begin("##line_menu", row)) {
                if (ui_menu_item_ex("Open in Text Editor", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_EXTERNAL_LINK})) opened = line->text;
                ui_menu_end();
            }
        } else {
            ui_tooltip(line->text);
        }
        ui_pop_id();
    }
    ui_vlist_end();

    command_line_build(console);
    ui_column_end();
    return opened;
}
#endif  // YUI_YWMAA
