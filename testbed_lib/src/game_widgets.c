#include "game_widgets.h"
#include "game_ui.h"

#ifdef YUI_YWMAA
#include <ywmaa_ui_plugin_main.h>
#include <core/ystring.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_paint.h>
#include <ui/ui_widgets.h>

#define WINDOW_TITLE UI_ICON_BLOCKS " Widgets"

static void widgets_init(GAME_WIDGETS_STATE* state) {
    state->position = (Vector2){{{700.0f, 40.0f}}};
    state->size = (Vector2){{{570.0f, 0.0f}}};  // room for the tabs
    state->second_position = (Vector2){{{780.0f, 200.0f}}};
    state->second_size = (Vector2){{{320.0f, 0.0f}}};
    state->country = 12;
    state->sounds = true;
    state->section_open = true;
    state->progress = 0.35f;
    state->difficulty = 3.0f;
    state->port = 7777.0f;
    state->volume = 0.6f;
    state->messages = 3;
    state->opacity = 0.5f;
    state->initialized = true;
}

static void controls_tab(GAME_WIDGETS_STATE* state) {
    ui_separator("Radio buttons and switches");
    UI_BOX* row = ui_row_begin("quality");
    row->layout.gap = 16.0f;
    row->layout.wrap = true;
    ui_radio("Low", &state->quality, 0);
    ui_radio("Medium", &state->quality, 1);
    ui_radio("High", &state->quality, 2);
    ui_row_end();
    ui_switch("Sounds", &state->sounds);
    ui_switch("إشعارات", &state->notifications);

    ui_separator("Sliders");
    char text[32];
    string_format(text, "Difficulty: %.0f", state->difficulty);
    ui_label(text);
    ui_slider_steps("difficulty", &state->difficulty, 1.0f, 10.0f, 1.0f);
    ui_accessible_name("Difficulty");
    ui_label("Progress, without steps:");
    ui_slider("progress_value", &state->progress, 0.0f, 1.0f);
    ui_accessible_name("Progress");
    ui_progress("progress", state->progress);
    ui_accessible_name("Progress");
    if (state->sounds) ui_progress("busy", -1.0f), ui_accessible_name("Busy");
    row = ui_row_begin("working");
    row->layout.cross_align = UI_ALIGN_CENTER;
    if (state->sounds) ui_spinner("spinner", 0.0f), ui_accessible_name("Working");
    ui_label(state->sounds ? "Working..." : "Turn on Sounds to see things move.");
    ui_row_end();

    ui_separator("Sections and icons");
    if (ui_collapsible_begin("Section", &state->section_open)) {
        ui_paragraph(UI_ICON_INFO " Icons are characters: they go in any text. " UI_ICON_HEART UI_ICON_STAR UI_ICON_MOON);
        if (ui_collapsible_begin("Details", &state->details_open)) {
            ui_paragraph("A section in a section.");
            ui_collapsible_end();
        }
        ui_collapsible_end();
    }
    row = ui_row_begin("tools");
    row->layout.wrap = true;
    row->layout.cross_align = UI_ALIGN_CENTER;
    ui_button(UI_ICON_SAVE " Save");
    ui_button(UI_ICON_FOLDER_OPEN " Open");
    ui_separator(0);
    ui_button(UI_ICON_TRASH_2 "##delete");
    ui_tooltip("Delete");
    ui_row_end();
}

static void windows_tab(GAME_WIDGETS_STATE* state) {
    ui_paragraph("Drag the edges or corners of this window. A press on a window brings it to the front.");
    if (ui_button(state->second_open ? "Close the second window##second" : "Open a second window##second")) state->second_open = !state->second_open;

    ui_separator("Messages");
    UI_BOX* row = ui_row_begin("toasts");
    row->layout.gap = 6.0f;
    row->layout.wrap = true;
    if (ui_button("Info")) ui_toast(UI_TOAST_INFO, "The lighting is being baked.", 0.0f);
    if (ui_button("Success")) ui_toast(UI_TOAST_SUCCESS, "The scene was saved.", 0.0f);
    if (ui_button("Warning")) ui_toast(UI_TOAST_WARNING, "3 textures are bigger than 4096 pixels. They are made smaller on phones.", 0.0f);
    if (ui_button("Error")) ui_toast(UI_TOAST_ERROR, "The shader has an error in line 12.", 8.0f);
    ui_row_end();

    ui_separator("Scrolling both ways");
    ui_scroll_area_begin("both_ways", 0.0f, 170.0f);
    for (u32 y = 0; y < 12; ++y) {
        ui_push_id_u64(y);
        ui_row_begin("cells");
        for (u32 x = 0; x < 12; ++x) {
            char text[32];
            string_format(text, "%c%u", (char)('A' + x), y + 1);
            UI_BOX* cell = ui_label(text);
            cell->size[UI_AXIS_X] = UI_FIXED(56.0f);
        }
        ui_row_end();
        ui_pop_id();
    }
    ui_scroll_end();
}

static void theme_set(UI_THEME theme) {
    ui_theme_follow_stop();
    ui_theme_set(&theme);
}

static void view_menu(GAME_WIDGETS_STATE* state) {
    if (ui_menu_item_ex("Grid", &(UI_MENU_ITEM_CONFIG){.shortcut = "G", .is_checked = state->show_grid, .keeps_open = true})) state->show_grid = !state->show_grid;
    if (ui_submenu_begin("Theme")) {
        if (ui_menu_item("Dark")) theme_set(game_ui_theme_get(true));
        if (ui_menu_item("Light")) theme_set(game_ui_theme_get(false));
        ui_submenu_end();
    }
    if (ui_submenu_begin("Panels")) {
        ui_menu_item("Scene");
        ui_menu_item("Assets");
        if (ui_submenu_begin("More")) {
            ui_menu_item("Console");
            ui_menu_item("Profiler");
            ui_submenu_end();
        }
        ui_submenu_end();
    }
}

static void menus_tab(GAME_WIDGETS_STATE* state) {
    const char* chosen = 0;
    ui_menu_bar_begin("menu_bar");
    if (ui_submenu_begin("File")) {
        if (ui_menu_item_ex("New", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_FILE_PLUS, .shortcut = "Ctrl+N"})) chosen = "New";
        if (ui_menu_item_ex("Open...", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_FOLDER_OPEN, .shortcut = "Ctrl+O"})) chosen = "Open";
        if (ui_menu_item_ex("Save", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_SAVE, .shortcut = "Ctrl+S"})) chosen = "Save";
        ui_separator(0);
        ui_menu_item_ex("Export", &(UI_MENU_ITEM_CONFIG){.is_disabled = true});
        ui_submenu_end();
    }
    if (ui_submenu_begin("Edit")) {
        if (ui_menu_item_ex("Undo", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_UNDO_2, .shortcut = "Ctrl+Z"})) chosen = "Undo";
        if (ui_menu_item_ex("Redo", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_REDO_2, .shortcut = "Ctrl+Y"})) chosen = "Redo";
        ui_submenu_end();
    }
    if (ui_submenu_begin("View")) {
        view_menu(state);
        ui_submenu_end();
    }
    ui_menu_bar_end();
    if (chosen) ui_toast(UI_TOAST_INFO, chosen, 2.0f);
    ui_paragraph("Arrow keys, Enter and Escape work in the menus too. A right click here opens the View menu.");
    if (ui_context_menu_begin("view_context", 0)) {
        view_menu(state);
        ui_menu_end();
    }

    ui_separator("A dropdown with a filter");
    static const char* const countries[] = {
        "Algeria", "Argentina", "Australia", "Austria", "Bahrain", "Belgium", "Brazil", "Canada", "Chile", "China", "Colombia", "Denmark", "Egypt", "Finland",
        "France", "Germany", "Greece", "India", "Indonesia", "Iraq", "Ireland", "Italy", "Japan", "Jordan", "Kenya", "Kuwait", "Lebanon", "Libya", "Malaysia", "Mexico",
        "Morocco", "Netherlands", "New Zealand", "Nigeria", "Norway", "Oman", "Pakistan", "Palestine", "Peru", "Philippines", "Poland", "Portugal", "Qatar",
        "Saudi Arabia", "Senegal", "South Africa", "South Korea", "Spain", "Sudan", "Sweden", "Switzerland", "Syria", "Tunisia", "Turkey",
        "United Arab Emirates", "United Kingdom", "United States", "Vietnam", "Yemen"};
    ui_combo("country", &state->country, countries, sizeof(countries) / sizeof(countries[0]));
    ui_accessible_name("Country");
}

static void lists_tab(GAME_WIDGETS_STATE* state) {
    ui_separator("A table: sort and resize it");
    game_assets_table_build(&state->assets, 220.0f);

    ui_separator("500 rows, each as high as its text");
    static const char* const texts[] = {
        "Hello!",
        "The build is ready. It has the new lighting, and the river level starts twice as fast as before because its textures are streamed.",
        "Thanks, I will try it on my phone.",
        "هذه رسالة طويلة بالعربية لنرى كيف يلتف النص على عدة أسطر داخل القائمة، وكيف يتغير ارتفاع الصف مع عرض النافذة.",
        "On the phone the text of the second menu is cut off when the font is large. Can the menu scroll there? Everything else looks right, also in the dark."};
    UI_VLIST_RANGE rows = ui_list_begin("messages", state->message_heights, 500, 40.0f, 200.0f);
    for (u32 i = rows.first; i < rows.last; ++i) {
        UI_BOX* row = ui_list_row_begin(i);
        row->layout.padding = (UI_EDGES){0.0f, 3.0f, 0.0f, 3.0f};
        char number[32];
        string_format(number, "Message %u", i + 1);
        UI_BOX* title = ui_label(number);
        title->style.text_color = ui_theme_get()->text_muted;
        title->style.font_size = ui_theme_get()->font_size * 0.8f;
        ui_paragraph(texts[(i * 7 + i / 5) % 5]);
        ui_list_row_end();
    }
    ui_list_end();
}

// The labels' column is as wide as the widest of them, and the fields take the rest.
static void form_build(GAME_WIDGETS_STATE* state) {
    UI_BOX* grid = ui_grid_begin("form", (UI_SIZE[]){UI_FIT(), UI_GROW(1)}, 2);
    grid->layout.cross_align = UI_ALIGN_CENTER;
    ui_label("Player");
    ui_text_input("player", state->player, sizeof(state->player));
    ui_accessible_name("Player");
    ui_label("Server address");
    ui_text_input("server", state->server, sizeof(state->server));
    ui_accessible_name("Server address");
    ui_label("Port");
    ui_number_input("port", &state->port, 1.0f, 65535.0f, 1.0f);
    ui_accessible_name("Port");
    ui_label("Volume");
    ui_slider("volume", &state->volume, 0.0f, 1.0f);
    ui_accessible_name("Volume");
    ui_paragraph("This text goes over both columns, and wraps at the width of the form.")->layout.column_span = UI_COLUMN_SPAN_ALL;
    ui_grid_end();
}

// As many columns as fit, each at least 96 wide.
static void gallery_build(void) {
    static const char* const icons[] = {UI_ICON_HEART, UI_ICON_STAR, UI_ICON_MOON, UI_ICON_SAVE, UI_ICON_FOLDER_OPEN, UI_ICON_INFO, UI_ICON_BLOCKS, UI_ICON_TRASH_2};
    UI_SIZE column = UI_GROW(1);
    column.min = 96.0f;
    UI_BOX* grid = ui_grid_begin("gallery", &column, 1);
    grid->layout.columns_repeat = true;
    for (u32 i = 0; i < 11; ++i) {
        ui_push_id_u64(i);
        UI_BOX* card = ui_column_begin("card");
        card->size[UI_AXIS_X] = UI_GROW(1);
        card->layout.padding = UI_EDGES_ALL(8);
        card->layout.cross_align = UI_ALIGN_CENTER;
        card->layout.gap = 2.0f;
        card->style.background = ui_theme_get()->button;
        card->style.corner_radius = ui_theme_get()->corner_radius;
        ui_label(icons[i % (sizeof(icons) / sizeof(icons[0]))])->style.font_size = 26.0f;
        char text[32];
        string_format(text, "Picture %u", i + 1);
        ui_label(text);
        ui_column_end();
        ui_pop_id();
    }
    ui_grid_end();
}

// A button with a number at its top right corner.
static b8 badge_button(const char* label, i32 count) {
    ui_push_id_str(label);
    ui_box_begin("holder", 0);
    b8 clicked = ui_button(label);
    if (count > 0) {
        UI_BOX* badge = ui_box_make("badge", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_PASS_THROUGH);
        char text[16];
        string_format(text, "%d", count);
        ui_box_text_set(badge, text);
        badge->role = UI_ROLE_TEXT;
        badge->layout.float_x = UI_FLOAT_RIGHT;
        badge->layout.float_y = UI_FLOAT_TOP;
        badge->layout.float_offset = (Vector2){{{-7.0f, -7.0f}}};
        badge->layout.padding = (UI_EDGES){8.0f, 0.0f, 8.0f, 0.0f};
        badge->style.background = (Color){{{0.78f, 0.16f, 0.18f, 1.0f}}};
        badge->style.text_color = (Color){{{1.0f, 1.0f, 1.0f, 1.0f}}};
        badge->style.corner_radius = 14.0f;  // half the height, or more
        badge->style.font_size = ui_theme_get()->font_size * 0.75f;
    }
    ui_box_end();
    ui_pop_id();
    return clicked;
}

static void floating_build(GAME_WIDGETS_STATE* state) {
    UI_BOX* row = ui_row_begin("floating");
    row->layout.gap = 16.0f;
    row->layout.wrap = true;
    row->layout.padding = (UI_EDGES){0.0f, 8.0f, 8.0f, 0.0f};  // for the badge
    if (badge_button("Messages", state->messages)) state->messages++;
    if (ui_button("Read all")) state->messages = 0;
    if (ui_button("Open a dialog")) state->dialog_open = true;
    ui_row_end();
}

static void dialog_build(GAME_WIDGETS_STATE* state) {
    Vector2 size = {{{320.0f, 0.0f}}};
    if (!ui_window_begin_ex("In the middle", &(UI_WINDOW_CONFIG){.size = &size, .open = &state->dialog_open, .is_centered = true})) return;
    ui_paragraph("This dialog stays in the middle when the size of the window changes, and gets no wider than that.");
    if (ui_button("Close")) state->dialog_open = false;
    ui_window_end();
}

static UI_BOX* style_card(const char* text, UI_SHADOW shadow, Color text_color) {
    UI_BOX* card = ui_box_begin(text, 0);
    card->size[UI_AXIS_X] = UI_GROW(1);
    card->layout.padding = UI_EDGES_ALL(12);
    card->style.background = ui_theme_get()->button;
    card->style.corner_radius = ui_theme_get()->corner_radius;
    card->style.shadow = shadow;
    ui_label(text)->style.text_color = text_color;
    ui_box_end();
    return card;
}

// Everything in it has its own theme, also what opens from it.
static void themed_panel(GAME_WIDGETS_STATE* state, u32 which) {
    static const char* const names[] = {"Dark", "Light"};
    static const char* const choices[] = {"First", "Second", "Third"};
    const UI_THEME theme = game_ui_theme_get(!which);
    ui_theme_push(&theme);
    UI_BOX* panel = ui_panel_begin(names[which], 0);
    panel->size[UI_AXIS_X] = UI_GROW(1);
    ui_label(names[which]);
    ui_dropdown("choice", &state->themed_choice[which], choices, 3);
    ui_accessible_name("Choice");
    ui_text_input("text", state->themed_text[which], sizeof(state->themed_text[which]));
    ui_accessible_name("Text");
    ui_checkbox("A checkbox", &state->themed_check[which]);
    UI_BOX* row = ui_row_begin("row");
    row->layout.wrap = true;
    ui_button("Tooltip");
    ui_tooltip("This tooltip has the theme of its button.");
    if (ui_button("Toast")) ui_toast(UI_TOAST_INFO, which ? "From the light panel" : "From the dark panel", 0.0f);
    ui_row_end();
    ui_scroll_begin("lines", 70.0f);
    for (u32 i = 0; i < 6; ++i) ui_label("A line to scroll");
    ui_scroll_end();
    ui_panel_end();
    ui_theme_pop();
}

static void opacity_build(GAME_WIDGETS_STATE* state) {
    static const char* const choices[] = {"Fades too", "Second", "Third"};
    const Color blue = {{{0.16f, 0.38f, 0.85f, 1.0f}}}, purple = {{{0.55f, 0.22f, 0.75f, 1.0f}}};
    ui_slider("opacity", &state->opacity, 0.0f, 1.0f);
    ui_accessible_name("Opacity");
    UI_BOX* box = ui_panel_begin("faded", 0);
    box->size[UI_AXIS_X] = UI_GROW(1);
    box->style.shadow = ui_theme_get()->popup_shadow;
    ui_box_opacity_set(box, state->opacity);
    ui_label(UI_ICON_HEART " Text, a gradient and a drawing");
    ui_dropdown("choice", &state->faded_choice, choices, 3);
    ui_accessible_name("Choice");
    ui_row_begin("row");
    ui_button("Gradient");
    ui_box_gradient_set(ui_last_box(), UI_GRADIENT_RIGHT, blue, purple);
    UI_PAINT_LIST* paint = ui_paint_list_begin(8);
    ui_paint_circle(paint, 24.0f, 22.0f, 16.0f, blue);
    ui_paint_circle(paint, 44.0f, 22.0f, 16.0f, purple);
    ui_paint_line(paint, 70.0f, 36.0f, 110.0f, 8.0f, 3.0f, ui_theme_get()->text);
    ui_custom_canvas("drawing", "Two circles and a line", 130.0f, 44.0f, paint);
    ui_row_end();
    ui_panel_end();
}

static void style_tab(GAME_WIDGETS_STATE* state) {
    const UI_THEME* theme = ui_theme_get();
    UI_SIZE column = UI_GROW(1);
    ui_separator("A theme for a part");
    column.min = 200.0f;
    ui_grid_begin("themes", &column, 1)->layout.columns_repeat = true;
    themed_panel(state, 0);
    themed_panel(state, 1);
    ui_grid_end();
    ui_separator("Opacity");
    opacity_build(state);

    column.min = 130.0f;
    ui_separator("Shadows");
    UI_BOX* grid = ui_grid_begin("shadows", &column, 1);
    grid->layout.columns_repeat = true;
    grid->layout.gap = 24.0f;
    grid->layout.padding = UI_EDGES_ALL(16);
    style_card("Popup", theme->popup_shadow, theme->text);
    style_card("Window", theme->window_shadow, theme->text);
    style_card("Sharp", (UI_SHADOW){.color = theme->accent, .offset = {{{4.0f, 4.0f}}}}, theme->text);
    style_card("Glow", (UI_SHADOW){.color = theme->accent, .blur = 16.0f, .spread = 3.0f}, theme->text);
    // Its shadow doesn't show through it.
    UI_BOX* clear = style_card("Translucent", (UI_SHADOW){.color = {{{0.0f, 0.0f, 0.0f, 0.8f}}}, .offset = {{{6.0f, 6.0f}}}, .blur = 8.0f}, theme->text);
    clear->style.background.a = 0.3f;
    clear->style.border_width = 4.0f;
    clear->style.border_color = theme->accent;
    clear->style.border_color.a = 0.4f;
    UI_BOX* corners = style_card("No corners", theme->window_shadow, theme->text);
    corners->style.corner_radius = 0.0f;
    ui_grid_end();

    ui_separator("Gradients");
    const Color blue = {{{0.16f, 0.38f, 0.85f, 1.0f}}}, purple = {{{0.55f, 0.22f, 0.75f, 1.0f}}}, white = {{{1.0f, 1.0f, 1.0f, 1.0f}}};
    grid = ui_grid_begin("gradients", &column, 1);
    grid->layout.columns_repeat = true;
    const char* names[] = {"Down", "Right", "Corner", "To nothing"};
    for (u32 i = 0; i < 4; ++i) {
        UI_BOX* card = style_card(names[i], (UI_SHADOW){0}, i < 3 ? white : theme->text);
        const Color none = {{{0.0f, 0.0f, 0.0f, 0.0f}}};
        ui_box_gradient_set(card, i < 3 ? (E_UI_GRADIENT)(UI_GRADIENT_DOWN + i) : UI_GRADIENT_RIGHT, blue, i < 3 ? purple : none);
        card->style.border_width = 3.0f;
        card->style.border_color = white;
        card->style.border_color.a = 0.3f;
    }
    ui_grid_end();

    UI_BOX* row = ui_row_begin("gradient_buttons");
    row->layout.gap = 16.0f;
    row->layout.wrap = true;
    row->layout.padding = UI_EDGES_ALL(8);
    if (ui_button("Play")) state->messages++;
    UI_BOX* play = ui_last_box();
    ui_box_gradient_set(play, UI_GRADIENT_DOWN, blue, purple);
    play->style.text_color = white;
    play->style.shadow = theme->popup_shadow;
    ui_button("A normal button");
    ui_row_end();
}

static void layout_tab(GAME_WIDGETS_STATE* state) {
    ui_separator("A badge and a dialog");
    floating_build(state);
    ui_separator("A form");
    form_build(state);
    ui_separator("A gallery: try other widths");
    gallery_build();
}

static void second_window(GAME_WIDGETS_STATE* state) {
    UI_WINDOW_CONFIG config = {.position = &state->second_position, .size = &state->second_size, .open = &state->second_open, .is_resizable = true, .min_size = {{{220.0f, 120.0f}}}};
    if (!ui_window_begin_ex("Second window", &config)) return;
    ui_paragraph("This text wraps to the width of the window, and scrolls when the window is lower than the text. Make it narrow and low to see both.");
    if (ui_button("Bring Widgets to the front")) ui_window_raise(WINDOW_TITLE);
    ui_window_end();
}

void game_widgets_build(GAME_WIDGETS_STATE* state) {
    if (!state->open) return;
    if (!state->initialized) widgets_init(state);
    second_window(state);
    dialog_build(state);
    UI_WINDOW_CONFIG config = {.position = &state->position, .size = &state->size, .open = &state->open, .is_resizable = true, .min_size = {{{300.0f, 160.0f}}}};
    if (!ui_window_begin_ex(WINDOW_TITLE, &config)) return;
    const char* tabs[] = {"Controls", "Windows", "Menus", "Lists", "Layout", "Style"};
    ui_tabs("widgets_tabs", &state->tab, tabs, sizeof(tabs) / sizeof(tabs[0]));
    if (state->tab == 0) controls_tab(state);
    if (state->tab == 1) windows_tab(state);
    if (state->tab == 2) menus_tab(state);
    if (state->tab == 3) lists_tab(state);
    if (state->tab == 4) layout_tab(state);
    if (state->tab == 5) style_tab(state);
    ui_window_end();
}
#endif  // YUI_YWMAA
