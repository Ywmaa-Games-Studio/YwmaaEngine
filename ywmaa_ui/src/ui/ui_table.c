#include "ui_widgets_internal.h"
#include "core/ystring.h"

#define TABLE_ROW_HEIGHT 1.75f     // times the font size
#define TABLE_MIN_WIDTH 36.0f
#define TABLE_HANDLE 9.0f          // width of what can be dragged between two titles
#define TABLE_PADDING 4.0f         // of ui_scroll_begin, on the left

static f32 row_height_get(void) { return ui_control_row_height((f32)(i32)(ui_theme_get()->font_size * TABLE_ROW_HEIGHT)); }
static UI_EDGES cell_padding(void) {
    UI_EDGES edges = ui_control_padding(ui_theme_get(), 8.0f, 0.0f);
    edges.top = edges.bottom = 0.0f;  // rows have a height
    return edges;
}

static void title_build(UI_TABLE_STATE* state, const UI_TABLE_COLUMN* column, u32 index, f32 height) {
    const UI_THEME* theme = ui_theme_get();
    UI_CONTEXT* context = ui_context_get_current();
    ui_push_id_u64(index);
    // The handle is half in this column and half in the next one, so both are positioned from here.
    UI_BOX* cell = ui_box_begin("##title", 0);
    if (!cell) {
        ui_pop_id();
        return;
    }
    cell->aria = UI_ARIA_COLUMN_HEADER;
    cell->layout.axis = UI_AXIS_X;
    cell->size[UI_AXIS_X] = UI_FIXED(state->widths[index]);
    cell->size[UI_AXIS_Y] = UI_FIXED(height);

    b8 is_sorted = state->sort_column == (i32)index;
    if (is_sorted) cell->aria_state = state->is_descending ? UI_ARIA_SORTED_DOWN : UI_ARIA_SORTED_UP;
    UI_BOX* title = ui_box_begin("##button", column->can_sort ? UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE : 0);
    if (column->can_sort) title->role = UI_ROLE_BUTTON;
    title->layout.axis = UI_AXIS_X;
    title->layout.cross_align = UI_ALIGN_CENTER;
    title->layout.gap = ui_size_or(theme->gap_small, 4.0f);
    title->layout.padding = cell_padding();
    title->size[UI_AXIS_X] = title->size[UI_AXIS_Y] = UI_GROW(1);
    if (column->can_sort) title->style.background = ui_quiet_background(title);
    UI_BOX* text = ui_part_text(column->title ? column->title : "", column->title ? (u32)string_length(column->title) : 0, is_sorted ? theme->text : theme->text_muted, ui_text_small(theme, 0.9f));
    if (text) {
        text->size[UI_AXIS_X] = UI_GROW(1);
        text->style.text_max_lines = 1;
        text->style.text_align = column->text_align;
    }
    if (is_sorted) ui_part_icon(state->is_descending ? UI_ICON_CHEVRON_DOWN : UI_ICON_CHEVRON_UP, state->is_descending ? "v" : "^", theme->accent, ui_text_small(theme, 0.9f));
    ui_box_end();
    if (column->can_sort && ui_box_signal(title).clicked) {
        state->is_descending = is_sorted && !state->is_descending;
        state->sort_column = (i32)index;
        state->sort_changed = true;
    }

    UI_BOX* handle = ui_box_begin("##resize", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_DRAGGABLE);
    if (handle) {
        Vector2 moved;
        const f32 size = ui_handle_size(theme, TABLE_HANDLE), least = size * 3.0f > TABLE_MIN_WIDTH ? size * 3.0f : TABLE_MIN_WIDTH;  // room for the title
        u32 drag = ui_box_drag(handle, 0, &moved);
        if (drag & UI_DRAG_STARTED) context->drag_start.w = state->widths[index];
        if (drag) state->widths[index] = ui_clamp(context->drag_start.w + moved.x, least, 4000.0f);
        cell->size[UI_AXIS_X] = UI_FIXED(state->widths[index]);
        handle->style.cursor = UI_CURSOR_RESIZE_HORIZONTAL;
        handle->layout.axis = UI_AXIS_X;
        handle->layout.main_align = UI_ALIGN_CENTER;
        handle->layout.float_offset.x = state->widths[index] - size * 0.5f;
        handle->size[UI_AXIS_X] = UI_FIXED(size);
        handle->size[UI_AXIS_Y] = UI_FIXED(height);
        UI_BOX* line = ui_box_make(0, 0);
        line->size[UI_AXIS_X] = UI_FIXED(drag ? 3.0f : 1.0f);
        line->size[UI_AXIS_Y] = UI_GROW(1);
        line->style.background = ui_color_lerp(theme->panel_border, theme->accent, drag ? 1.0f : handle->hot_t);
        ui_box_end();
    }
    ui_box_end();
    ui_pop_id();
}

UI_VLIST_RANGE ui_table_begin(const char* label, UI_TABLE_STATE* state, const UI_TABLE_COLUMN* columns, u32 column_count, u32 row_count, f32 height) {
    const UI_THEME* theme = ui_theme_get();
    UI_CONTEXT* context = ui_context_get_current();
    if (!context || !state || !columns) return (UI_VLIST_RANGE){0, 0};
    if (column_count > UI_TABLE_MAX_COLUMNS) column_count = UI_TABLE_MAX_COLUMNS;
    if (!state->is_initialized) {
        for (u32 i = 0; i < column_count; ++i) state->widths[i] = columns[i].width > 0.0f ? columns[i].width : 120.0f;
        state->sort_column = -1;
        state->is_initialized = true;
    }
    state->sort_changed = false;
    context->table = state;
    context->table_columns = columns;
    context->table_column_count = column_count;

    UI_BOX* table = ui_box_begin(label, UI_BOX_FLAG_CLIP);
    if (!table) return (UI_VLIST_RANGE){0, 0};
    table->aria = UI_ARIA_GRID;
    table->aria_count = row_count + 1;  // with the titles
    table->layout.axis = UI_AXIS_Y;
    table->size[UI_AXIS_X] = UI_GROW(1);
    table->size[UI_AXIS_Y] = height > 0.0f ? UI_FIXED(height) : UI_GROW(1);
    table->style.background = theme->input;
    table->style.border_color = theme->panel_border;
    table->style.border_width = theme->border_width;
    table->style.corner_radius = theme->corner_radius;

    // The titles float in a box that clips them, moved like the rows are scrolled.
    const f32 row_height = row_height_get();
    const UI_BOX* rows = ui_box_from_id(ui_id_from_label("##rows"));
    UI_BOX* header = ui_box_begin("##header", UI_BOX_FLAG_CLIP);
    header->aria = UI_ARIA_ROW_GROUP;
    header->size[UI_AXIS_X] = UI_GROW(1);
    header->size[UI_AXIS_Y] = UI_FIXED(row_height);
    header->style.background = theme->window_title_bg;
    UI_BOX* titles = ui_box_begin("##titles", UI_BOX_FLAG_FLOATING);
    titles->aria = UI_ARIA_ROW;
    titles->aria_index = 1;
    titles->layout.axis = UI_AXIS_X;
    titles->layout.float_offset.x = TABLE_PADDING - (rows ? rows->scroll[UI_AXIS_X] : 0.0f);
    for (u32 i = 0; i < column_count; ++i) title_build(state, &columns[i], i, row_height);
    ui_box_end();
    ui_box_end();

    UI_VLIST_RANGE range = ui_vlist_begin("##rows", row_count, row_height, 0.0f);
    UI_BOX* body = ui_box_parent();
    body->flags |= UI_BOX_FLAG_SCROLL_X;
    body->aria = UI_ARIA_ROW_GROUP;
    context->table_row = range.first + 1;
    body->layout.padding.bottom = UI_SCROLLBAR_PADDING;
    return range;
}

void ui_table_end(void) {
    UI_CONTEXT* context = ui_context_get_current();
    if (!context || !context->table) return;
    ui_vlist_end();
    ui_box_end();
    context->table = 0;
}

UI_SIGNAL ui_table_row_begin(u64 key, b8 is_selected) {
    const UI_THEME* theme = ui_theme_get();
    UI_CONTEXT* context = ui_context_get_current();
    if (!context || !context->table) return (UI_SIGNAL){0};
    ui_push_id_u64(key);
    UI_BOX* row = ui_box_begin("##row", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    f32 width = 0.0f;
    for (u32 i = 0; i < context->table_column_count; ++i) width += context->table->widths[i];
    row->role = UI_ROLE_BUTTON;
    row->aria = UI_ARIA_ROW;
    row->aria_state = UI_ARIA_CAN_SELECT | (is_selected ? UI_ARIA_SELECTED : 0);
    row->aria_index = ++context->table_row;
    row->layout.axis = UI_AXIS_X;
    row->size[UI_AXIS_X] = UI_FIXED(width);
    row->size[UI_AXIS_Y] = UI_FIXED(row_height_get());
    row->style.background = is_selected ? ui_selected_background() : ui_quiet_background(row);
    row->style.corner_radius = theme->corner_radius * 0.5f;
    context->table_cell = 0;
    return ui_box_signal(row);
}

void ui_table_row_end(void) {
    ui_box_end();
    ui_pop_id();
}

UI_BOX* ui_table_cell_begin(void) {
    UI_CONTEXT* context = ui_context_get_current();
    if (!context || !context->table) return 0;
    u32 index = context->table_cell++;
    UI_BOX* cell = ui_box_begin(0, UI_BOX_FLAG_CLIP);
    cell->aria = UI_ARIA_CELL;
    cell->layout.axis = UI_AXIS_X;
    cell->layout.cross_align = UI_ALIGN_CENTER;
    cell->layout.gap = ui_size_or(ui_theme_get()->gap_small, 6.0f);
    cell->layout.padding = cell_padding();
    cell->size[UI_AXIS_X] = UI_FIXED(index < context->table_column_count ? context->table->widths[index] : 0.0f);
    cell->size[UI_AXIS_Y] = UI_GROW(1);
    return cell;
}

void ui_table_cell_end(void) {
    ui_box_end();
}

void ui_table_cell(const char* text) {
    const UI_THEME* theme = ui_theme_get();
    UI_CONTEXT* context = ui_context_get_current();
    if (!text) text = "";
    if (!ui_table_cell_begin()) return;
    UI_BOX* box = ui_part_text(text, (u32)string_length(text), theme->text, ui_text_normal(theme, 0.95f));
    if (box) {
        u32 index = context->table_cell - 1;
        box->size[UI_AXIS_X] = UI_GROW(1);
        box->style.text_max_lines = 1;
        box->style.text_align = index < context->table_column_count ? context->table_columns[index].text_align : UI_TEXT_ALIGN_START;
    }
    ui_table_cell_end();
}
