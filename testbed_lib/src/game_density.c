#include "game_density.h"
#include "game_ui.h"

#ifdef YUI_YWMAA
#include <core/ystring.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

static void density_init(GAME_DENSITY_STATE* state) {
    state->position = (Vector2){{{60.0f, 40.0f}}};
    state->size = (Vector2){{{760.0f, 640.0f}}};
    for (u32 i = 0; i < UI_DENSITY_COUNT; ++i) {
        state->widgets[i] = (GAME_DENSITY_WIDGETS){.is_on = true, .is_checked = true, .section_open = true, .tree_open = true, .quality = 1, .volume = 0.6f, .number = 12.0f, .name = "Name"};
    }
    state->initialized = true;
}

static void menu_build(void) {
    ui_menu_bar_begin("menu_bar");
    if (ui_submenu_begin("File")) {
        ui_menu_item_ex("Open...", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_FOLDER_OPEN, .shortcut = "Ctrl+O"});
        ui_menu_item_ex("Save", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_SAVE, .shortcut = "Ctrl+S"});
        if (ui_submenu_begin("More")) {
            ui_menu_item("Export");
            ui_submenu_end();
        }
        ui_submenu_end();
    }
    if (ui_submenu_begin("View")) {
        ui_menu_item_ex("Grid", &(UI_MENU_ITEM_CONFIG){.is_checked = true});
        ui_submenu_end();
    }
    ui_menu_bar_end();
}

static void lists_build(GAME_DENSITY_WIDGETS* w) {
    static const UI_TABLE_COLUMN columns[] = {{"File", 130.0f, true, UI_TEXT_ALIGN_START}, {"Size", 100.0f, true, UI_TEXT_ALIGN_END}};
    const UI_VLIST_RANGE rows = ui_table_begin("table", &w->table, columns, 2, 20, 180.0f);
    for (u32 i = rows.first; i < rows.last; ++i) {
        char name[32], size[32];
        string_format(name, "File %u", i + 1);
        string_format(size, "%u KB", (i * 37) % 100);
        if (ui_table_row_begin(i, w->selected_row == i).clicked) w->selected_row = i;
        ui_table_cell(name);
        ui_table_cell(size);
        ui_table_row_end();
    }
    ui_table_end();
    if (ui_tree_item_begin("Scene", &w->tree_open, false)) {
        ui_tree_item_begin("Camera", 0, true);  // a leaf has no end
        ui_tree_item_begin("Light", 0, true);
        ui_tree_item_end();
    }
}

static void widgets_build(GAME_DENSITY_WIDGETS* w) {
    static const char* const items[] = {"Low", "Medium", "High"};
    menu_build();
    UI_BOX* row = ui_row_begin("buttons");
    row->layout.wrap = true;
    ui_button("Button");
    ui_button(UI_ICON_SAVE " Save");
    if (ui_button("Message")) ui_toast(UI_TOAST_INFO, "In the density of its button", 0.0f);
    ui_tooltip("A tooltip");
    ui_row_end();
    ui_checkbox("A checkbox", &w->is_checked);
    ui_switch("A switch", &w->is_on);
    row = ui_row_begin("choices");
    row->layout.wrap = true;
    for (i32 i = 0; i < 3; ++i) ui_radio(items[i], &w->choice, i);
    ui_row_end();
    ui_text_input("name", w->name, sizeof(w->name));
    ui_accessible_name("Name");
    ui_number_input("number", &w->number, 0.0f, 100.0f, 1.0f);
    ui_accessible_name("Number");
    ui_dropdown("quality", &w->quality, items, 3);
    ui_accessible_name("Quality");
    ui_slider("volume", &w->volume, 0.0f, 1.0f);
    ui_accessible_name("Volume");
    ui_progress("progress", w->volume);
    ui_accessible_name("Progress");
    ui_tabs("tabs", &w->tab, items, 3);
    if (ui_collapsible_begin("A section", &w->section_open)) {
        ui_label("What is inside");
        ui_collapsible_end();
    }
    ui_separator("Lists");
    lists_build(w);
}

static void side_build(GAME_DENSITY_STATE* state, E_UI_DENSITY density, const char* title, const char* text) {
    UI_THEME theme = *ui_theme_get();  // the program's look
    ui_theme_density_set(&theme, density);
    ui_theme_push(&theme);
    UI_BOX* panel = ui_panel_begin(title, 0);
    panel->size[UI_AXIS_X] = UI_GROW(1);
    ui_heading(title);
    ui_paragraph(text)->style.text_color = theme.text_muted;
    widgets_build(&state->widgets[density]);
    ui_panel_end();
    ui_theme_pop();
}

void game_density_build(GAME_DENSITY_STATE* state) {
    if (!state->open) return;
    if (!state->initialized) density_init(state);
    UI_WINDOW_CONFIG config = {.position = &state->position, .size = &state->size, .open = &state->open, .is_resizable = true, .min_size = {{{300.0f, 200.0f}}}};
    if (!ui_window_begin_ex("Density", &config)) return;

    // The program chooses: nothing changes by itself when a finger touches the screen.
    static const char* const names[] = {"The testbed's own", "Compact", "Touch"};
    i32 chosen = (i32)game_ui_density_get();
    b8 changed = false;
    ui_separator("The whole program");
    UI_BOX* row = ui_row_begin("program");
    row->layout.wrap = true;
    for (i32 i = 0; i < UI_DENSITY_COUNT; ++i) changed |= ui_radio(names[i], &chosen, i);
    ui_row_end();

    ui_separator("Beside each other");
    UI_SIZE column = UI_GROW(1);
    column.min = 260.0f;
    ui_grid_begin("sides", &column, 1)->layout.columns_repeat = true;
    side_build(state, UI_DENSITY_COMPACT, "Compact", "For a mouse: much fits on the screen.");
    side_build(state, UI_DENSITY_TOUCH, "Touch", "For fingers: what is pressed is at least 44 units high.");
    ui_grid_end();
    ui_window_end();
    if (changed) game_ui_density_choose((E_UI_DENSITY)chosen);
}
#endif  // YUI_YWMAA
