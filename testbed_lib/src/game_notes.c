#include "game_notes.h"

#ifdef YUI_YWMAA
#include <core/ystring.h>
#include <ui/ui_core.h>
#include <ui/ui_widgets.h>
#include <ywmaa_ui_plugin_main.h>

static const char* const START_NOTES[GAME_NOTES_COUNT] = {
    "Notes in English.\n\nThis is a text area: it wraps, scrolls and selects. Double-click a word, triple-click a paragraph, "
    "and undo with Ctrl+Z.\n\n- first line\n- second line\n- third line",
    "ملاحظات بالعربية.\n\nهذا مربع نص متعدد الأسطر: يلتف النص تلقائيا، ويبدأ من اليمين. يمكن كتابة English في وسط السطر، وأرقام مثل 2026.\n\n- السطر الأول\n- السطر الثاني",
    "中文笔记。\n\n这是一个多行文本框：文字会自动换行，可以滚动、选择和撤销。标点符号不会出现在行首。\n\n日本語も한국어도 表示できます。\n\n- 第一行\n- 第二行"};

static void notes_init(GAME_NOTES_STATE* state) {
    for (u32 i = 0; i < GAME_NOTES_COUNT; ++i) string_ncopy(state->notes[i], START_NOTES[i], GAME_NOTES_CAPACITY - 1);
    state->position = (Vector2){{{720.0f, 24.0f}}};
    state->size = (Vector2){{{540.0f, 0.0f}}};
    state->title_size = 34;
    state->opacity = 1.0f;
    state->pixel_font = ui_system_font_add(&(UI_FONT_CONFIG){.name = "fonts/UbuntuMono21px.fnt", .kind = UI_FONT_KIND_BITMAP, .web_family = "monospace"});
    state->initialized = true;
}

void game_notes_build(GAME_NOTES_STATE* state) {
    if (!state->open) return;
    if (!state->initialized) notes_init(state);

    UI_WINDOW_CONFIG config = {.position = &state->position, .size = &state->size, .open = &state->open, .is_resizable = true, .min_size = {{{280.0f, 200.0f}}}};
    if (!ui_window_begin_ex("Notes", &config)) return;

    const char* tabs[GAME_NOTES_COUNT] = {"English", "العربية", "中文"};
    ui_tabs("notes_tabs", &state->tab, tabs, GAME_NOTES_COUNT);
    ui_push_id_u64((u64)state->tab);  // every note keeps its own scroll position
    // In a window with its own height it takes the space that is left.
    ui_text_area("note", state->notes[state->tab], GAME_NOTES_CAPACITY, state->size.y > 0.0f ? 0.0f : 210.0f);
    if (state->size.y > 0.0f) ui_last_box()->size[UI_AXIS_Y].min = 120.0f;
    ui_accessible_name("Note");
    ui_pop_id();

    UI_BOX* numbers = ui_row_begin("numbers");
    numbers->size[UI_AXIS_X] = UI_GROW(1);
    numbers->layout.wrap = true;
    numbers->layout.cross_align = UI_ALIGN_CENTER;
    ui_label("Title size");
    ui_number_input_i32("title_size", &state->title_size, 8, 200);
    ui_label("Opacity");
    ui_number_input("opacity", &state->opacity, 0.0f, 1.0f, 0.01f);
    ui_row_end();

    const UI_TEXT_SPAN spans[] = {
        {.text = "Rich text: "},
        {.text = "red, ", .color = {{{0.95f, 0.35f, 0.35f, 1.0f}}}},
        {.text = "big, ", .font_size = 26.0f},
        {.text = "struck out", .flags = UI_TEXT_RUN_FLAG_STRIKETHROUGH},
        {.text = ", and "},
        {.text = "a link", .link = 1},
        {.text = " with نص عربي ملون", .color = {{{0.4f, 0.8f, 0.5f, 1.0f}}}},
        {.text = "."}};
    if (ui_rich_text("rich", spans, sizeof(spans) / sizeof(spans[0]))) state->link_clicks++;

    char clicks[96];
    string_format(clicks, "Select and copy this. The link was clicked %u times.", state->link_clicks);
    ui_text_selectable(ui_paragraph(clicks));

    UI_BOX* shortened = ui_paragraph("One line that is too long for this window, so it ends with an ellipsis instead of going on to the next line.");
    shortened->style.text_max_lines = 1;

    if (state->pixel_font != INVALID_ID) {
        UI_BOX* pixels = ui_paragraph("Bitmap font: 0123456789 {}[]");
        pixels->style.font = state->pixel_font;
        pixels->style.font_size = 21.0f;
        pixels->style.text_align = UI_TEXT_ALIGN_END;
    }

    // Last, because it can be too big for the window.
    UI_BOX* title = ui_paragraph("Notes ملاحظات 笔记");
    title->style.font_size = (f32)state->title_size;
    title->style.text_align = UI_TEXT_ALIGN_CENTER;
    title->style.text_color.a = state->opacity;
    ui_window_end();
}
#endif  // YUI_YWMAA
