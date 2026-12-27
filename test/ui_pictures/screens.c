// The screens of the UI's picture tests, painted without a GPU (ui_paint_software.h). See main.zig, which compares them.
//
// A screen is a function that builds it, and sometimes one that uses it: moves the pointer, clicks and types. To add one,
// write it, add it to the list at the end, and save its picture: zig build ui-pictures -- --update <name>
// Everything a screen changes has to be in `state`, which is new for each one: a picture must not depend on the others.

#include "ui_standalone.h"

#include "core/language.h"
#include "core/ymemory.h"
#include "ui/ui_color_picker.h"
#include "ui/ui_dock.h"
#include "ui/ui_graph.h"
#include "ui/ui_icons.h"
#include "ui/ui_file_picker.h"
#include "ui/ui_inspector.h"
#include "ui/ui_paint.h"
#include "ui/ui_paint_software.h"
#include "ui/ui_text_box.h"
#include "ui/ui_widgets.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

//START State, the same at the start of each screen
#define NODE_COUNT 3
typedef struct STATE {
    f32 volume, number;
    b8 is_on, is_off, is_open, is_closed;
    i32 chosen, tab;
    char name[32], notes[96];
    Vector2 position, size;
    UI_TABLE_STATE table;
    UI_DOCK_SPACE dock;
    Color color;
    UI_COLOR_PICKER_STATE picker;
    UI_GRAPH_STATE graph;
    Vector2 nodes[NODE_COUNT];
    b8 collapsed[NODE_COUNT];
    UI_INSPECTOR* inspector;
} STATE;
static STATE state;
extern const LANGUAGE language_en, language_ar;  // assets/languages, as C files
static UI_CONTEXT context;
static u32 problems;  // of the current screen

static void log_write(E_LOG_LEVEL level, const char* line) {
    if (level > LOG_LEVEL_WARNING) return;
    problems++;
    printf("  %s\n", line);
}

static const char* const items[] = {"Low", "Medium", "High"};
static const Color white = {{{1.0f, 1.0f, 1.0f, 1.0f}}}, red = {{{0.9f, 0.2f, 0.1f, 1.0f}}}, blue = {{{0.1f, 0.3f, 0.9f, 0.6f}}}, nothing = {{{0.0f, 0.0f, 0.0f, 0.0f}}};
//END State

//START Using a screen
// The first box with this label or text in the last frame. Not finding it fails the test.
static const UI_BOX* box_find(const char* name) {
    for (u32 i = 1; i < context.box_capacity; ++i) {
        const UI_BOX* box = &context.boxes[i];
        if (!box->id || box->last_frame_touched != context.frame_index) continue;
        if ((box->label && !strcmp(box->label, name)) || (box->text && box->text_length == strlen(name) && !memcmp(box->text, name, box->text_length))) return box;
    }
    printf("  There is no box \"%s\".\n", name);
    problems++;
    return 0;
}

static void point_at(UI_INPUT* input, const char* name, u32 buttons) {
    const UI_BOX* box = box_find(name);
    if (!box) return;
    input->pointers[0].position = (Vector2){{{floorf(box->rect.x + box->rect.w * 0.5f), floorf(box->rect.y + box->rect.h * 0.5f)}}};
    input->pointers[0].buttons = buttons;
}

// Points at it from `frame` on, and clicks.
static void click(UI_INPUT* input, u32 now, u32 frame, const char* name) {
    if (now >= frame && now < frame + 4) point_at(input, name, now == frame + 1 || now == frame + 2 ? UI_POINTER_BUTTON_LEFT : 0);
}
//END Using a screen

//START Screens
static Vector2 screen_size;  // of one with a density, whose panel fills it. 0: the panel has the size it asks for
static UI_BOX* panel_begin(f32 width, f32 height) {
    if (screen_size.x > 0.0f) width = screen_size.x, height = screen_size.y;
    UI_BOX* panel = ui_panel_begin("panel", 0);
    panel->size[0] = UI_FIXED(width);
    panel->size[1] = UI_FIXED(height);
    return panel;
}

static void settings_build(void) {
    panel_begin(320, 240);
    ui_label("Settings");
    ui_slider("Volume##volume", &state.volume, 0.0f, 1.0f);
    ui_button("Apply");
    ui_paragraph("This paragraph is long enough that it wraps to several lines on a small display.");
    ui_panel_end();
}

static void settings_arabic_build(void) {
    panel_begin(320, 270)->layout.direction = UI_DIRECTION_RTL;
    ui_label("الإعدادات");
    ui_slider("مستوى الصوت##volume", &state.volume, 0.0f, 1.0f);
    ui_checkbox("ملء الشاشة", &state.is_on);
    ui_button("تطبيق");
    ui_paragraph("هذه الفقرة طويلة بما يكفي لتمتد على عدة أسطر في شاشة صغيرة، وفيها كلمة English أيضًا.");
    ui_panel_end();
}

// The testbed's texts, with every plural form that Arabic has.
static void translated_build(void) {
    static const u32 counts[] = {0, 1, 2, 3, 11, 100};
    const char* tabs[] = {text_get("settings.general"), text_get("settings.graphics"), text_get("settings.tree")};
    const char* qualities[] = {text_get("widgets.low"), text_get("widgets.medium"), text_get("widgets.high")};
    char text[128];
    ui_direction_set(language_current()->is_rtl ? UI_DIRECTION_RTL : UI_DIRECTION_LTR);
    ui_words_set(text_get_or);
    panel_begin(400, 670);
    ui_label(text_get("settings.title"));
    ui_tabs("tabs", &state.tab, tabs, 3);
    ui_switch_key(TEXT_KEY("general.dark"), &state.is_on);
    ui_checkbox_key(TEXT_KEY("widgets.feature"), &state.is_off);
    ui_label(TEXT_FORMAT(text, "widgets.volume", TEXT_NUMBER("volume", state.volume)));
    ui_slider("##volume", &state.volume, 0.0f, 1.0f);
    ui_label(text_get("widgets.quality"));
    ui_dropdown("quality", &state.chosen, qualities, 3);
    ui_row_begin("name");
    ui_text_input("name", state.name, sizeof(state.name));
    ui_button_key(TEXT_KEY("general.apply"));
    ui_row_end();
    for (u32 i = 0; i < sizeof(counts) / sizeof(counts[0]); ++i) ui_label(TEXT_FORMAT(text, "settings.applied", TEXT_COUNT("count", counts[i])));
    if (ui_tree_item_begin_key(TEXT_KEY("tree.root"), &state.is_open, false)) {
        ui_tree_item_begin_key(TEXT_KEY("tree.camera"), 0, true);
        ui_tree_item_end();
    }
    ui_panel_end();
}

static void arabic_use(u32 now, UI_INPUT* input) {
    (void)now;
    (void)input;
    language_set("ar");
}
// Opens the dropdown, and changes the language half a second later: it has to stay open.
static void switched_use(u32 now, UI_INPUT* input) {
    click(input, now, 5, "quality");
    if (now == 30) language_set("ar");
}

// One of each control.
static void controls_build(void) {
    panel_begin(400, 500);
    ui_row_begin("buttons");
    ui_button("Button");
    ui_checkbox("Checked", &state.is_on);
    ui_checkbox("Not", &state.is_off);
    ui_row_end();
    ui_row_begin("choices");
    ui_radio("One", &state.chosen, 1);
    ui_radio("Two", &state.chosen, 2);
    ui_switch("On", &state.is_on);
    ui_switch("Off", &state.is_off);
    ui_row_end();
    ui_text_input("name", state.name, sizeof(state.name));
    ui_number_input("number", &state.number, 0.0f, 100.0f, 0.5f);
    ui_dropdown("quality", &state.chosen, items, 3);
    ui_slider("volume", &state.volume, 0.0f, 1.0f);
    ui_progress("progress", 0.7f);
    ui_tabs("tabs", &state.tab, items, 3);
    ui_separator("More");
    if (ui_collapsible_begin("Open section", &state.is_open)) {
        ui_label("Inside");
        ui_collapsible_end();
    }
    if (ui_collapsible_begin("Closed section", &state.is_closed)) ui_collapsible_end();
    ui_panel_end();
}

// The same few controls untouched, under the pointer, held down and with focus.
static void states_build(void) {
    panel_begin(200, 190);
    ui_button("Button");
    ui_checkbox("Check", &state.is_on);
    ui_slider("volume", &state.volume, 0.0f, 1.0f);
    ui_dropdown("quality", &state.chosen, items, 3);
    ui_panel_end();
}
static void hover_use(u32 now, UI_INPUT* input) {
    if (now > 2) point_at(input, "Button", 0);
}
static void pressed_use(u32 now, UI_INPUT* input) {
    if (now > 2) point_at(input, "Button", now > 4 ? UI_POINTER_BUTTON_LEFT : 0);
}
static void focus_use(u32 now, UI_INPUT* input) {
    (void)input;
    if (now == 3 || now == 5) ui_event_key(UI_KEY_TAB, 0);
}

static void text_build(void) {
    panel_begin(320, 240);
    ui_text_input("name", state.name, sizeof(state.name));
    ui_text_area("notes", state.notes, sizeof(state.notes), 90.0f);
    const UI_TEXT_SPAN spans[] = {{.text = "Rich "}, {.text = "red ", .color = red}, {.text = "large ", .font_size = 24.0f}, {.text = "a link", .link = 1}};
    ui_rich_text("rich", spans, 4);
    ui_panel_end();
}
static void text_use(u32 now, UI_INPUT* input) {
    click(input, now, 3, "notes");
    if (now == 10) ui_event_key(UI_KEY_HOME, UI_MODIFIER_SHORTCUT);
    if (now >= 28 && now < 40) ui_event_key(UI_KEY_RIGHT, UI_MODIFIER_SHIFT);
    if (now == 40) ui_event_key(UI_KEY_DOWN, UI_MODIFIER_SHIFT);
}

static void dropdown_build(void) {
    panel_begin(240, 200);
    ui_dropdown("quality", &state.chosen, items, 3);
    ui_paragraph("The list is over this text, with a shadow.");
    ui_panel_end();
}
static void dropdown_use(u32 now, UI_INPUT* input) {
    click(input, now, 3, "quality");
    if (now > 10) point_at(input, "High", 0);
}

static void menu_build(void) {
    ui_menu_bar_begin("bar");
    if (ui_submenu_begin("File")) {
        ui_menu_item_ex("Save", &(UI_MENU_ITEM_CONFIG){.icon = UI_ICON_SAVE, .shortcut = "Ctrl+S"});
        ui_menu_item_ex("Grid", &(UI_MENU_ITEM_CONFIG){.is_checked = true});
        ui_menu_item_ex("Undo", &(UI_MENU_ITEM_CONFIG){.is_disabled = true});
        if (ui_submenu_begin("Open")) {
            ui_menu_item("First");
            ui_menu_item("Second");
            ui_submenu_end();
        }
        ui_submenu_end();
    }
    if (ui_submenu_begin("Edit")) ui_submenu_end();
    ui_menu_bar_end();
}
static void menu_use(u32 now, UI_INPUT* input) {
    click(input, now, 3, "File");
    if (now > 10) point_at(input, "Open", 0);
}

static void window_build(void) {
    static const char* const texts[] = {"Information", "Saved", "Careful", "Failed"};
    panel_begin(600, 300);
    ui_paragraph("Under the window");
    ui_panel_end();
    if (ui_window_begin("Window", &state.position, &state.size, &state.is_open)) {
        ui_scroll_begin("scroll", 0);
        for (u32 i = 0; i < 9; ++i) {
            char line[16];
            snprintf(line, sizeof(line), "Line %u", i + 1);
            ui_label(line);
        }
        ui_scroll_end();
        ui_window_end();
    }
    if (context.frame_index == 2) for (u32 i = 0; i < 4; ++i) ui_toast((E_UI_TOAST)i, texts[i], 60.0f);
}

static void modal_build(void) {
    panel_begin(320, 200);
    ui_button("Behind it");
    ui_panel_end();
    if (ui_modal_begin("Delete it?", &state.is_open)) {
        ui_label("This can't be undone.");
        ui_row_begin("buttons");
        ui_button("Delete");
        ui_button("Cancel");
        ui_row_end();
        ui_modal_end();
    }
}

static void lists_build(void) {
    static const UI_TABLE_COLUMN columns[] = {{"Name", 120, true, 0}, {"Kind", 90, true, 0}, {"Size", 70, false, UI_TEXT_ALIGN_END}};
    panel_begin(340, 290);
    const UI_VLIST_RANGE rows = ui_table_begin("files", &state.table, columns, 3, 40, 150.0f);
    for (u32 i = rows.first; i < rows.last; ++i) {
        char text[24];
        ui_table_row_begin(i, i == 1);
        snprintf(text, sizeof(text), "File %u", i + 1);
        ui_table_cell(text);
        ui_table_cell(i % 2 ? "Mesh" : "Texture");
        snprintf(text, sizeof(text), "%u KB", i * 37 % 100);
        ui_table_cell(text);
        ui_table_row_end();
    }
    ui_table_end();
    if (ui_tree_item_begin("Scene", &state.is_open, false)) {
        ui_tree_item_begin("Camera", &state.is_off, true);
        if (ui_tree_item_begin("Lights", &state.is_closed, false)) ui_tree_item_end();
        ui_tree_item_end();
    }
    ui_panel_end();
}

static void pane_draw(u32 pane, void* user_data) {
    (void)user_data;
    char text[24];
    snprintf(text, sizeof(text), "Pane %u", pane + 1);
    ui_label(text);
}
static void dock_build(void) {
    static const char* const titles[] = {"Scene", "Files", "Details", "Floating"};
    if (state.dock.node_count == 0) {
        u32 left, right;
        ui_dock_init(&state.dock);
        ui_dock_split(&state.dock, state.dock.root, UI_AXIS_X, 0.6f, &left, &right);
        ui_dock_add_tab(&state.dock, left, 0);
        ui_dock_add_tab(&state.dock, left, 1);
        ui_dock_add_tab(&state.dock, right, 2);
        ui_dock_float(&state.dock, 3, (Vector2){{{120.0f, 110.0f}}}, (Vector2){{{170.0f, 130.0f}}});
    }
    ui_dock_render_ex(&state.dock, "dock", &(UI_DOCK_CONFIG){.titles = titles, .draw_pane = pane_draw, .can_move = true, .can_close = true});
}

static void color_picker_build(void) {
    ui_color_picker_window("Colour", &state.position, &state.is_open, &state.color, &state.picker, true);
}

static void graph_build(void) {
    static const char* const titles[] = {"Texture", "Mix", "Output"};
    static const Color headers[] = {{{{0.6f, 0.35f, 0.1f, 1.0f}}}, {{{0.2f, 0.5f, 0.3f, 1.0f}}}, {{{0.5f, 0.15f, 0.2f, 1.0f}}}};
    UI_GRAPH_STATE* graph = &state.graph;
    if (!ui_graph_begin("graph", graph, 420, 260)) return;
    UI_PAINT_LIST* wires = ui_paint_list_begin(512);
    ui_graph_draw_grid(wires, graph, graph->viewport_rect);
    ui_graph_wire(wires, graph, (Vector2){{{119, 73}}}, (Vector2){{{174, 134}}}, 2.5f, ui_socket_type_color(UI_SOCKET_COLOR));
    ui_graph_wire(wires, graph, (Vector2){{{258, 156}}}, (Vector2){{{313, 73}}}, 2.5f, ui_socket_type_color(UI_SOCKET_SHADER));
    UI_BOX* layer = ui_custom_canvas("wires", "Wires", 0.0f, 0.0f, wires);
    layer->flags = UI_BOX_FLAG_FLOATING;
    layer->size[0] = layer->size[1] = UI_GROW(1);
    layer->style.background = nothing;
    layer->style.border_width = 0.0f;
    for (u32 i = 0; i < NODE_COUNT; ++i) {
        b8 clicked;
        if (!ui_graph_node_begin(graph, i, titles[i], headers[i], &state.nodes[i], 110.0f, &state.collapsed[i], i == 1, &clicked)) continue;
        if (i != 0) ui_graph_socket(graph, i, 0, false, i == 1 ? UI_SOCKET_COLOR : UI_SOCKET_SHADER, nothing, "In", true, 0);
        if (i != 2) ui_graph_socket(graph, i, 1, true, i == 0 ? UI_SOCKET_COLOR : UI_SOCKET_SHADER, nothing, "Out", true, 0);
        if (i == 1) ui_graph_socket(graph, i, 2, false, UI_SOCKET_FLOAT, nothing, "Factor", false, 0);
        ui_graph_node_end();
    }
    ui_graph_end();
}

static UI_BOX* box_at(const char* label, f32 x, f32 y, f32 w, f32 h, Color color, f32 radius) {
    UI_BOX* box = ui_box_make(label, UI_BOX_FLAG_FLOATING);
    box->layout.float_offset = (Vector2){{{x, y}}};
    box->size[0] = UI_FIXED(w);
    box->size[1] = UI_FIXED(h);
    box->style.background = color;
    box->style.corner_radius = radius;
    return box;
}
static void border_set(UI_BOX* box, f32 width, Color color) {
    box->style.border_width = width;
    box->style.border_color = color;
}
static void shadow_set(UI_BOX* box, f32 x, f32 y, f32 blur, f32 spread) {
    box->style.shadow = (UI_SHADOW){.color = {{{0.0f, 0.0f, 0.1f, 0.6f}}}, .offset = {{{x, y}}}, .blur = blur, .spread = spread};
}

// Corners, borders, gradients, shadows and opacity, also at places between pixels.
static void boxes_build(void) {
    box_at("light", 0, 100, 320, 100, (Color){{{0.93f, 0.94f, 0.96f, 1.0f}}}, 0);
    box_at("sharp", 5.3f, 5.6f, 40.5f, 30.2f, red, 0);
    box_at("round", 55.25f, 5.5f, 50.0f, 32.0f, blue, 9.0f);
    box_at("circle", 115, 5, 32, 32, white, 50.0f);
    border_set(box_at("border", 157.4f, 5.3f, 60, 32, blue, 8.0f), 3.0f, (Color){{{1.0f, 0.9f, 0.2f, 0.7f}}});
    border_set(box_at("ring", 230, 5, 60, 32, nothing, 16.0f), 1.0f, white);
    ui_box_gradient_set(box_at("down", 5, 50, 60, 36, nothing, 10.0f), UI_GRADIENT_DOWN, red, blue);
    ui_box_gradient_set(box_at("right", 75, 50, 90, 36, nothing, 0.0f), UI_GRADIENT_RIGHT, white, nothing);
    ui_box_gradient_set(box_at("across", 175, 50, 60, 36, nothing, 6.0f), UI_GRADIENT_DOWN_RIGHT, blue, white);
    ui_box_opacity_set(box_at("faded", 245, 50, 60, 36, white, 6.0f), 0.4f);
    shadow_set(box_at("usual", 15, 120, 55, 45, white, 6.0f), 0, 4, 14, 0);
    shadow_set(box_at("hard", 90, 120, 50, 45, blue, 8.0f), 5, 5, 0, 2);
    shadow_set(box_at("away", 165, 115, 40, 35, white, 4.0f), 14, 26, 8, -3);
    shadow_set(box_at("glow", 245, 125, 40, 40, white, 20.0f), 0, 0, 24, 4);
}

static u32 image_pixels[16 * 16];
static const UI_PICTURE image_picture = {image_pixels, 16, 16, 64, UI_PICTURE_RGBA, 0};

// Lines and curves, icons, images, and letters from distance fields.
static void drawing_build(void) {
    UI_PAINT_LIST* paint = ui_paint_list_begin(16);
    ui_paint_line(paint, 5, 5, 90, 45, 2.5f, red);
    ui_paint_line(paint, 5, 50, 90, 50, 3, white);
    ui_paint_bezier(paint, 5, 60, 40, 0, 60, 90, 95, 20, 2, white);
    ui_paint_circle(paint, 75, 65, 9.5f, red);
    ui_paint_rect_outline(paint, 10, 60, 40, 14, 4, 1.5f, white);
    ui_paint_gradient_rect(paint, 100, 5, 40, 70, red, white, blue, nothing);
    ui_paint_text(paint, 105, 30, 14, white, "Text");
    panel_begin(320, 220);
    ui_row_begin("top");
    ui_custom_canvas("canvas", "Canvas", 150, 80, paint);
    ui_image("image", ui_picture_texture(&image_picture), 0, 48, 48);
    ui_image("small", ui_picture_texture(&image_picture), 0, 16, 16);
    ui_row_end();
    ui_row_begin("icons");
    ui_button(UI_ICON_SAVE " Save");
    ui_label(UI_ICON_SETTINGS " " UI_ICON_HEART " " UI_ICON_TRASH_2);
    ui_row_end();
    ui_label("Large 5%")->style.font_size = 54.0f;
    ui_panel_end();
}

// What takes files: a box with a text and a button in it, a picture, and a button.
static void files_build(void) {
    const b8 is_arabic = language_current() == &language_ar;
    static const UI_SIZE column = {.kind = UI_SIZE_GROW, .value = 1};
    panel_begin(320, 200)->layout.direction = is_arabic ? UI_DIRECTION_RTL : UI_DIRECTION_LTR;
    UI_BOX* box = ui_column_begin("box");
    box->size[UI_AXIS_X] = column;
    box->layout.padding = UI_EDGES_ALL(10);
    box->style.background = ui_theme_get()->button;
    box->style.corner_radius = 8.0f;
    ui_label(is_arabic ? "أفلت الملفات هنا" : "Drop files here");
    ui_button(is_arabic ? "اختر ملفًا" : "Choose a file");
    ui_column_end();
    ui_row_begin("row");
    ui_image("image", ui_picture_texture(&image_picture), 0, 48, 48);
    ui_file_target(ui_last_box(), 0);
    ui_button(is_arabic ? "الخامة" : "Texture");
    ui_file_target(ui_last_box(), 0);
    ui_row_end();
    ui_file_target(box, 0);
    ui_panel_end();
}

static void files_at(UI_INPUT* input, const char* name) {
    point_at(input, name, 0);
    input->files = (UI_FILES){.is_over = true, .position = input->pointers[0].position};
    input->pointers[0].position = (Vector2){{{-10.0f, -10.0f}}};
}
static void files_box_use(u32 now, UI_INPUT* input) { files_at(input, "box"); }
static void files_image_use(u32 now, UI_INPUT* input) { files_at(input, "image"); }
static void files_arabic_use(u32 now, UI_INPUT* input) {
    language_set("ar");
    files_at(input, "box");
}

// Next to the settings, with a button held in it.
static void inspector_build(void) {
    static u8 block[16 * 1024];
    static UI_MEMORY memory;  // new for each picture
    if (language_current() == &language_ar) settings_arabic_build();
    else settings_build();
    if (!state.inspector) {
        ui_memory_create(&(UI_MEMORY_CONFIG){.block = block, .block_size = sizeof(block)}, &memory);
        state.inspector = ui_inspector_create(&memory);
    }
    ui_inspector_update(state.inspector, "Screen");
    ui_inspector_window(state.inspector);
}
static void inspector_use(u32 now, UI_INPUT* input) { click(input, now, 3, "Apply"); }
static void inspector_arabic_use(u32 now, UI_INPUT* input) {
    language_set("ar");
    ui_direction_set(UI_DIRECTION_RTL);
    // Its window is dragged to the other side first, away from the panel.
    if (now >= 3 && now < 6) point_at(input, "##titlebar", now >= 4 ? UI_POINTER_BUTTON_LEFT : 0);
    if (now == 6) input->pointers[0] = (UI_POINTER){.id = 1, .position = {{{185.0f, 34.0f}}}, .buttons = UI_POINTER_BUTTON_LEFT};
    click(input, now, 9, "تطبيق");
}
//END Screens

//START Files to choose from
static FOLDER_ENTRY picker_files[] = {
    {.name = "Textures", .kind = FOLDER_ENTRY_FOLDER, .year = 2026, .month = 3, .day = 9, .hour = 18, .minute = 5}, {.name = "مجلد الصور", .kind = FOLDER_ENTRY_FOLDER, .year = 2026, .month = 1, .day = 31},
    {.name = "city 9.png", .size = 48213, .year = 2025, .month = 12, .day = 1, .hour = 9, .minute = 30},               {.name = "city 10.png", .size = 7340032, .year = 2025, .month = 12, .day = 1, .hour = 9, .minute = 31},
    {.name = "صورة 1.png", .size = 912, .year = 2026, .month = 2, .day = 14, .hour = 23, .minute = 59},                {.name = "a very long name of a picture that has no room in its column, so it is cut.png", .size = 1288490189, .year = 2024, .month = 7, .day = 4, .hour = 12},
};
static FOLDER_ENTRY picker_places[] = {{.name = "/home/user", .kind = FOLDER_ENTRY_HOME}, {.name = "/home/user/Documents", .kind = FOLDER_ENTRY_DOCUMENTS}, {.name = "/home/user/Pictures", .kind = FOLDER_ENTRY_PICTURES},
                                       {.name = "/", .kind = FOLDER_ENTRY_DRIVE}, {.name = "/media/user/USB", .kind = FOLDER_ENTRY_DRIVE}};
static UI_FILE_PICKER picker;
static E_UI_FILE_PICKER_KIND picker_kind;

static void picker_get(FOLDER_VIEW* view, const FOLDER_QUERY* query, FOLDER_RESULT* out) {
    static FOLDER_ENTRY* shown[6];
    (void)view, (void)query;
    for (u32 i = 0; i < 6; ++i) shown[i] = &picker_files[i];
    *out = (FOLDER_RESULT){.state = FOLDER_READY, .entries = shown, .count = 6};
}
static void picker_places_get(FOLDER_VIEW* view, FOLDER_RESULT* out) {
    static FOLDER_ENTRY* shown[5];
    (void)view;
    for (u32 i = 0; i < 5; ++i) shown[i] = &picker_places[i];
    *out = (FOLDER_RESULT){.state = FOLDER_READY, .entries = shown, .count = 5};
}
static void picker_folder_create(FOLDER_VIEW* view, const char* path) { (void)view, (void)path; }
static E_FOLDER_STATE picker_create_state(const FOLDER_VIEW* view) {
    (void)view;
    return FOLDER_READY;
}

static void picker_build(void) {
    static const UI_FILE_SOURCE source = {0, picker_get, picker_places_get, picker_folder_create, picker_create_state};
    static const UI_FILE_PICKER_FILTER filters[] = {{"Pictures", "*.png;*.jpg"}, {"*", "*"}};
    ui_words_set(text_get_or);
    UI_BOX* panel = panel_begin((f32)(picker_kind == UI_FILE_PICKER_SAVE ? 360 : 700), 380);
    panel->layout.direction = ui_direction_get();
    ui_file_picker("picker", &picker, &(UI_FILE_PICKER_CONFIG){.kind = picker_kind, .is_multiple = true, .filters = filters, .filter_count = 2, .is_alone = true}, &source);
    ui_panel_end();
}

static void picker_start(u32 now, E_UI_FILE_PICKER_KIND kind) {
    if (now != 1) return;
    memset(&picker, 0, sizeof(picker));
    picker_kind = kind;
    snprintf(picker.folder, sizeof(picker.folder), "/home/user/Pictures/صور");
    snprintf(picker.name, sizeof(picker.name), "city 9.png");
    for (u32 i = 0; i < 6; ++i) picker_files[i].is_selected = kind == UI_FILE_PICKER_OPEN && (i == 2 || i == 4);
}
static void picker_use(u32 now, UI_INPUT* input) {
    (void)input;
    picker_start(now, UI_FILE_PICKER_OPEN);
}
static void picker_arabic_use(u32 now, UI_INPUT* input) {
    arabic_use(now, input);
    ui_direction_set(UI_DIRECTION_RTL);
    picker_start(now, UI_FILE_PICKER_OPEN);
}
// In a narrow place, with its question.
static void picker_save_use(u32 now, UI_INPUT* input) {
    picker_start(now, UI_FILE_PICKER_SAVE);
    click(input, now, 6, "##accept");
}
//END Files to choose from

//START The list
typedef struct SCREEN {
    const char* name;
    u32 width, height;  // UI units
    void (*build)(void);
    void (*use)(u32 now, UI_INPUT* input);  // before each frame, from the second on
    f32 scale;          // pixels per unit; 0: 1
    b8 is_light;
    E_UI_DENSITY density;
} SCREEN;

static const SCREEN screens[] = {
    {"settings", 320, 240, settings_build},
    {"settings-arabic", 320, 270, settings_arabic_build},
    {"translated-english", 400, 670, translated_build},
    {"translated-arabic", 400, 670, translated_build, arabic_use},
    {"translated-switched", 400, 670, translated_build, switched_use},
    {"controls-dark", 400, 500, controls_build},
    {"controls-light", 400, 500, controls_build, .is_light = true},
    {"controls-double", 400, 500, controls_build, .scale = 2},
    {"controls-125", 400, 500, controls_build, .scale = 1.25f},
    {"controls-150", 400, 500, controls_build, .scale = 1.5f, .is_light = true},
    {"dock-125", 400, 260, dock_build, .scale = 1.25f},
    {"boxes-125", 320, 200, boxes_build, .scale = 1.25f},
    {"state-hover", 200, 190, states_build, hover_use},
    {"state-pressed", 200, 190, states_build, pressed_use},
    {"state-focus", 200, 190, states_build, focus_use},
    {"text", 320, 240, text_build, text_use},
    {"dropdown", 240, 200, dropdown_build, dropdown_use},
    {"menu", 320, 200, menu_build, menu_use},
    {"window", 600, 300, window_build},
    {"modal", 320, 200, modal_build},
    {"lists", 340, 290, lists_build},
    {"dock", 400, 260, dock_build},
    {"color-picker", 320, 480, color_picker_build},
    {"graph", 420, 260, graph_build},
    {"boxes", 320, 200, boxes_build},
    {"drawing", 320, 220, drawing_build},
    {"files-box", 320, 200, files_build, files_box_use},
    {"files-image", 320, 200, files_build, files_image_use, .is_light = true},
    {"files-arabic", 320, 200, files_build, files_arabic_use},
    {"inspector", 720, 640, inspector_build, inspector_use},
    {"inspector-arabic", 720, 640, inspector_build, inspector_arabic_use},
    {"file-picker", 700, 380, picker_build, picker_use},
    {"file-picker-arabic", 700, 380, picker_build, picker_arabic_use},
    {"file-picker-save", 360, 380, picker_build, picker_save_use},
    {"controls-compact", 300, 380, controls_build, .density = UI_DENSITY_COMPACT},
    {"controls-touch", 480, 760, controls_build, .density = UI_DENSITY_TOUCH},
    {"controls-touch-150", 480, 760, controls_build, .scale = 1.5f, .is_light = true, .density = UI_DENSITY_TOUCH},
    {"translated-arabic-compact", 300, 480, translated_build, arabic_use, .density = UI_DENSITY_COMPACT},
    {"translated-arabic-touch", 480, 900, translated_build, arabic_use, .density = UI_DENSITY_TOUCH},
    {"text-compact", 320, 200, text_build, text_use, .density = UI_DENSITY_COMPACT},
    {"text-touch", 320, 260, text_build, text_use, .density = UI_DENSITY_TOUCH},
    {"dropdown-compact", 240, 160, dropdown_build, dropdown_use, .density = UI_DENSITY_COMPACT},
    {"dropdown-touch", 240, 260, dropdown_build, dropdown_use, .density = UI_DENSITY_TOUCH},
    {"menu-compact", 320, 160, menu_build, menu_use, .density = UI_DENSITY_COMPACT},
    {"menu-touch", 480, 280, menu_build, menu_use, .density = UI_DENSITY_TOUCH},
    {"window-compact", 600, 300, window_build, .density = UI_DENSITY_COMPACT},
    {"window-touch", 600, 420, window_build, .density = UI_DENSITY_TOUCH},
    {"modal-compact", 320, 200, modal_build, .density = UI_DENSITY_COMPACT},
    {"modal-touch", 320, 260, modal_build, .density = UI_DENSITY_TOUCH},
    {"lists-compact", 340, 260, lists_build, .density = UI_DENSITY_COMPACT},
    {"lists-touch", 340, 560, lists_build, .density = UI_DENSITY_TOUCH},
    {"dock-compact", 400, 260, dock_build, .density = UI_DENSITY_COMPACT},
    {"dock-touch", 520, 320, dock_build, .density = UI_DENSITY_TOUCH},
    {"color-picker-compact", 320, 480, color_picker_build, .density = UI_DENSITY_COMPACT},
    {"color-picker-touch", 340, 880, color_picker_build, .density = UI_DENSITY_TOUCH},
    {"inspector-compact", 720, 640, inspector_build, inspector_use, .density = UI_DENSITY_COMPACT},
    {"inspector-touch", 720, 640, inspector_build, inspector_use, .density = UI_DENSITY_TOUCH},
    {"file-picker-compact", 700, 300, picker_build, picker_use, .density = UI_DENSITY_COMPACT},
    {"file-picker-touch", 700, 560, picker_build, picker_use, .density = UI_DENSITY_TOUCH},
    {"file-picker-arabic-touch", 700, 560, picker_build, picker_arabic_use, .density = UI_DENSITY_TOUCH},
};
//END The list

//START Large enough for fingers
// Everything that is pressed is at least 44 units high in Touch, except edges that are dragged and links in a text.
static void touch_sizes_check(void) {
    static const char* const edges[] = {"##handle", "##splitter", "##resize"};
    for (u32 i = 1; i < context.box_capacity; ++i) {
        const UI_BOX* box = &context.boxes[i];
        if (!box->id || box->last_frame_touched != context.frame_index || !(box->flags & UI_BOX_FLAG_CLICKABLE) || box->role == UI_ROLE_TEXT) continue;
        b8 is_edge = false;
        for (u32 k = 0; k < sizeof(edges) / sizeof(edges[0]); ++k) is_edge |= box->label && !strcmp(box->label, edges[k]);
        const f32 least = is_edge ? 0.0f : 44.0f;
        if (box->rect.h > least - 0.01f) continue;
        printf("  \"%s\" is only %.1f units high.\n", box->label ? box->label : "?", (double)box->rect.h);
        problems++;
    }
}
//END Large enough for fingers

//START For main.zig
#define FRAMES 60  // a second: long enough that nothing moves any more, and the caret shows

static const u8* font_files[2];
static u64 font_sizes[2];

static void* font_file_load(const char* name, u64* out_size) {
    const u32 i = !strcmp(name, "icons");
    *out_size = font_sizes[i];
    return (void*)font_files[i];
}
static void font_file_free(void* file) {
    (void)file;
}
static const UI_HOST_API host = {.texture_create = ui_software_texture_create, .texture_update = ui_software_texture_update, .texture_destroy = ui_software_texture_destroy,
                                 .font_file_load = font_file_load, .font_file_free = font_file_free};

static struct UI_FONTS* fonts;
static LINEAR_ALLOCATOR scratch;
static f32 scale;

static Vector2 measure(void* user_data, const UI_TEXT_DESC* text, f32 max_width) {
    (void)user_data;
    return ui_text_box_measure(fonts, text, scale, max_width, &scratch);
}
static void query(void* user_data, UI_TEXT_QUERY* q) {
    (void)user_data;
    ui_text_box_query(fonts, q, scale, &scratch);
}

static void send(void* user_data, UI_PIXEL_RECT area, const void* pixels) {
    // The whole picture at once: there is only one area, and the buffer has room for all rows.
    (void)user_data;
    (void)area;
    (void)pixels;
}

void screens_start(const u8* text_font, u64 text_font_size, const u8* icon_font, u64 icon_font_size) {
    ui_standalone_log_set(log_write);
    font_files[0] = text_font;
    font_sizes[0] = text_font_size;
    font_files[1] = icon_font;
    font_sizes[1] = icon_font_size;
    language_add(&language_en);
    language_add(&language_ar);
    for (u32 y = 0; y < 16; ++y) {
        for (u32 x = 0; x < 16; ++x) {
            const u8 rgba[4] = {(u8)(x * 17), (u8)(y * 17), (u8)(x * y), (u8)(x < 4 ? x * 60 : 255)};
            memcpy(&image_pixels[y * 16 + x], rgba, 4);
        }
    }
}

u32 screens_count(void) {
    return sizeof(screens) / sizeof(screens[0]);
}

const char* screens_name(u32 index) {
    return screens[index].name;
}

void screens_size(u32 index, u32* out_width, u32* out_height) {
    const f32 s = screens[index].scale > 0.0f ? screens[index].scale : 1.0f;
    *out_width = (u32)((f32)screens[index].width * s);
    *out_height = (u32)((f32)screens[index].height * s);
}

// rgba has room for the picture, aligned to 8 bytes. False if something went wrong, which was printed.
b8 screens_draw(u32 index, u8* rgba) {
    const SCREEN* screen = &screens[index];
    u32 width, height;
    screens_size(index, &width, &height);
    scale = screen->scale > 0.0f ? screen->scale : 1.0f;
    problems = 0;
    state = (STATE){.volume = 0.6f, .number = 12.5f, .is_on = true, .is_open = true, .chosen = 1, .name = "Name", .notes = "Some notes that are\nlonger than one line.",
                    .position = {{{20.0f, 20.0f}}}, .size = {{{200.0f, 180.0f}}}, .table = {.sort_column = 0}, .color = {{{0.2f, 0.6f, 0.9f, 0.8f}}},
                    .nodes = {{{{20, 30}}}, {{{160, 90}}}, {{{300, 30}}}}};
    ui_color_picker_init(&state.picker, state.color);
    ui_graph_init(&state.graph);
    UI_THEME theme = screen->is_light ? ui_theme_default_light() : ui_theme_default_dark();
    if (screen->density) ui_theme_density_set(&theme, screen->density);
    screen_size = screen->density ? (Vector2){{{(f32)screen->width, (f32)screen->height}}} : (Vector2){0};
    ui_theme_set(&theme);
    language_set("en");
    ui_direction_set(UI_DIRECTION_LTR);
    ui_words_set(0);

    fonts = ui_fonts_create(&host, &(UI_FONTS_CONFIG){.alpha_textures = true});
    ui_fonts_family_add(fonts, &(UI_FONT_CONFIG){.name = "text"});
    ui_fonts_fallback_add(fonts, &(UI_FONT_CONFIG){.name = "icons"});
    linear_allocator_create(256 * 1024, 0, &scratch);
    UI_SOFTWARE_PAINTER painter;
    const UI_SOFTWARE_CONFIG config = {.width = width, .height = height, .format = &ui_pixels_rgba, .buffers = {rgba}, .buffer_size = width * height * 4, .send = send,
                                       .background = {{{0.02f, 0.05f, 0.10f, 1.0f}}}, .command_memory = 256 * 1024, .parts = 2048};
    if (!ui_context_create(&(UI_CONFIG){.max_boxes = 1024, .measure_text = measure, .text_query = query}, &context) || !ui_software_create(&config, &painter)) {
        printf("  There is no memory.\n");
        return false;
    }
    ui_context_set_current(&context);
    ui_icons_enable(true);
    for (u32 i = 0; i < FRAMES; ++i) {
        UI_INPUT input = {.pointer_count = 1, .delta_time = 1.0f / 60.0f};
        input.pointers[0] = (UI_POINTER){.id = 1, .position = {{{-10.0f, -10.0f}}}};
        if (i && screen->use) screen->use(i, &input);
        ui_input_set(&input);
        ui_fonts_frame_begin(fonts);
        ui_begin_frame((f32)screen->width, (f32)screen->height);
        screen->build();
        ui_toasts_build();
        ui_drag_preview();
        ui_end_frame();
        ui_fonts_frame_end(fonts);
    }
    if (screen->density == UI_DENSITY_TOUCH) touch_sizes_check();
    const UI_DRAW_CONFIG draw = {.fonts = fonts, .text_arena = &scratch, .viewport_width = (f32)width, .viewport_height = (f32)height, .scale = scale, .theme = ui_theme_get()};
    ui_software_draw(&painter, &context, &draw);
    if (painter.stats.send_count != 1 || painter.stats.pixel_count != width * height) {
        printf("  The picture wasn't painted at once.\n");
        problems++;
    }
    ui_software_destroy(&painter);
    ui_context_destroy(&context);
    linear_allocator_destroy(&scratch);
    ui_fonts_destroy(fonts);
    return problems == 0;
}
//END For main.zig
