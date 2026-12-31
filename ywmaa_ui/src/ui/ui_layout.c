#include "ui_layout.h"

#include "core/logger.h"

// Six passes, in this order (UISystem.md, section 4):
//   1. Fit widths, bottom-up.      2. Grow widths, top-down.
//   3. Wrap text at final widths.
//   4. Fit heights, bottom-up.     5. Grow heights, top-down.
//   6. Positions, top-down, including scroll offset and RTL mirroring.
// Each pass is written once for an axis and run for X, then Y.
//
// Text inputs size like an HTML <input>: whatever they hold, their natural width is
// UI_TEXT_INPUT_WIDTH_EM em (half that for numbers) and their content is one line high (the text scrolls inside).

#define UI_TEXT_INPUT_WIDTH_EM 10.0f

typedef struct UI_LAYOUT_PASS {
    UI_BOX* boxes;
    PFN_ui_measure_text measure_text;
    void* measure_user_data;
    u32 root;
} UI_LAYOUT_PASS;

static b8 g_warned_grow_in_fit = false;

UI_TEXT_DESC ui_box_text_desc(const UI_BOX* box) {
    return (UI_TEXT_DESC){
        .text = box->text, .length = box->text_length, .font_size = box->style.font_size, .font = box->style.font, .max_lines = box->style.text_max_lines,
        .is_editable = box->role == UI_ROLE_TEXT_INPUT, .runs = box->runs, .run_count = box->run_count};
}

//START Helpers
static f32 max_f(f32 a, f32 b) { return a > b ? a : b; }
static f32 min_f(f32 a, f32 b) { return a < b ? a : b; }

// Applies min/max like CSS: max first, then min (min wins), never below zero.
static f32 clamp_size(f32 value, const UI_SIZE* size) {
    if (size->max > 0.0f && value > size->max) {
        value = size->max;
    }
    if (value < size->min) {
        value = size->min;
    }
    return value < 0.0f ? 0.0f : value;
}

static f32 inset_start(const UI_BOX* box, E_UI_AXIS axis) {
    return (axis == UI_AXIS_X ? box->layout.padding.left : box->layout.padding.top) + box->style.border_width;
}

static f32 inset_end(const UI_BOX* box, E_UI_AXIS axis) {
    return (axis == UI_AXIS_X ? box->layout.padding.right : box->layout.padding.bottom) + box->style.border_width;
}

static f32 inset(const UI_BOX* box, E_UI_AXIS axis) {
    return inset_start(box, axis) + inset_end(box, axis);
}

static b8 is_floating(const UI_BOX* box) {
    return (box->flags & UI_BOX_FLAG_FLOATING) != 0;
}

static b8 has_text(const UI_BOX* box) {
    return box->text && box->text_length > 0;  // any role: labels, buttons, inputs
}

static b8 is_scrolling(const UI_BOX* box, E_UI_AXIS axis) {
    return (box->flags & (axis == UI_AXIS_X ? UI_BOX_FLAG_SCROLL_X : UI_BOX_FLAG_SCROLL_Y)) != 0;
}

b8 ui_layout_is_grid(const UI_BOX* box) {
    return box->columns && box->column_count > 0;
}

b8 ui_layout_repeats_columns(const UI_BOX* box) {
    if (!ui_layout_is_grid(box) || !box->layout.columns_repeat || box->size[UI_AXIS_X].kind == UI_SIZE_FIT) return false;
    for (u32 i = 0; i < box->column_count; ++i) {
        const UI_SIZE* column = &box->columns[i];
        if (column->kind == UI_SIZE_FIT || (column->kind == UI_SIZE_FIXED ? column->value : column->min) < 1.0f) return false;
    }
    return true;
}

u32 ui_layout_column_span(const UI_BOX* box, const UI_BOX* grid) {
    u32 span = box->layout.column_span;
    if (span == UI_COLUMN_SPAN_ALL) return span;
    return span <= 1 ? 1 : (span < grid->column_count ? span : grid->column_count);
}

b8 ui_layout_can_shrink(const UI_BOX* box, const UI_BOX* parent, E_UI_AXIS axis) {
    if (parent && ui_layout_is_grid(parent)) return false;
    return box->size[axis].kind == UI_SIZE_FIT && is_scrolling(box, axis) && box->role != UI_ROLE_TEXT_INPUT && !(parent && is_scrolling(parent, axis));
}

b8 ui_layout_wraps(const UI_BOX* box) {
    return box->layout.wrap && box->layout.axis == UI_AXIS_X && !ui_layout_is_grid(box);
}

b8 ui_layout_is_limited(const UI_BOX* box, const UI_BOX* parent, E_UI_AXIS cross_axis) {
    if (parent && ui_layout_is_grid(parent)) return box->size[cross_axis].kind == UI_SIZE_FIT && cross_axis == UI_AXIS_X;
    return box->size[cross_axis].kind == UI_SIZE_FIT && !(parent && (is_scrolling(parent, cross_axis) || ui_layout_wraps(parent)));
}

static f32 grow_weight(const UI_BOX* box, E_UI_AXIS axis) {
    return box->size[axis].value > 0.0f ? box->size[axis].value : 1.0f;
}

static f32 align_offset(E_UI_ALIGN align, f32 free_space) {
    switch (align) {
        case UI_ALIGN_CENTER: return free_space * 0.5f;
        case UI_ALIGN_END: return free_space;
        default: return 0.0f;
    }
}

static Vector2 measure(UI_LAYOUT_PASS* pass, const UI_BOX* box, f32 max_width) {
    if (!pass->measure_text) {
        return (Vector2){{{0.0f, 0.0f}}};
    }
    UI_TEXT_DESC desc = ui_box_text_desc(box);
    return pass->measure_text(pass->measure_user_data, &desc, max_width);
}

static b8 is_text_input(const UI_BOX* box) {
    return box->role == UI_ROLE_TEXT_INPUT;
}

static b8 is_slider(const UI_BOX* box) {
    return box->role == UI_ROLE_SLIDER;
}

static b8 is_checkbox(const UI_BOX* box) {
    return box->role == UI_ROLE_CHECKBOX;
}

// The height of one line of the box's font.
static f32 line_height(UI_LAYOUT_PASS* pass, const UI_BOX* box) {
    if (!pass->measure_text) return 0.0f;
    return pass->measure_text(pass->measure_user_data, &(UI_TEXT_DESC){.text = "M", .length = 1, .font_size = box->style.font_size, .font = box->style.font}, 0.0f).y;
}
//END Helpers

// A grid fills its rows sideways, whatever its axis.
static E_UI_AXIS main_axis_get(const UI_BOX* box) {
    return ui_layout_is_grid(box) ? UI_AXIS_X : box->layout.axis;
}

// Its children are on lines below each other, each as high as its highest child.
static b8 has_lines(const UI_BOX* box) {
    return ui_layout_wraps(box) || ui_layout_is_grid(box);
}

//START Grid columns
typedef struct GRID {
    u32 count;
    f32 size[UI_GRID_MAX_REPEATED_COLUMNS];
} GRID;

static const UI_SIZE* grid_column(const UI_BOX* box, u32 column) {
    return &box->columns[column % box->column_count];
}

// width < 0: not known yet. Then CSS fills the box's max width, or else its min width, or else has the list once.
static u32 grid_column_count(const UI_BOX* box, f32 width) {
    if (!ui_layout_repeats_columns(box)) return box->column_count;
    b8 fills_min = false;
    if (width < 0.0f) {
        const UI_SIZE* size = &box->size[UI_AXIS_X];
        fills_min = size->max <= 0.0f;
        width = max_f(0.0f, max_f(size->max, size->min) - inset(box, UI_AXIS_X));
    }
    f32 list = box->layout.gap * (f32)box->column_count;
    for (u32 i = 0; i < box->column_count; ++i) list += box->columns[i].kind == UI_SIZE_FIXED ? box->columns[i].value : box->columns[i].min;
    f32 times = (width + box->layout.gap + 0.01f) / list;
    if (fills_min) times += 0.999f;  // the fewest that are at least as wide
    u32 most = UI_GRID_MAX_REPEATED_COLUMNS / box->column_count;
    return box->column_count * (times < 1.0f ? 1 : (times > (f32)most ? most : (u32)times));
}

typedef struct GRID_PLACE {
    u32 column, span;
    u32 next;  // the first free column after it
    b8 starts_row;
} GRID_PLACE;

static GRID_PLACE grid_place(const UI_BOX* child, const UI_BOX* grid, u32 column_count, u32 column) {
    u32 span = ui_layout_column_span(child, grid);
    if (span > column_count) span = column_count;
    GRID_PLACE place = {.column = column, .span = span};
    if (column + span > column_count) {
        place.column = 0;
        place.starts_row = true;
    }
    place.next = place.column + span;
    return place;
}

// The size of a weight of 1, so that the columns fill space. A column whose min is more than its share keeps the min.
static f32 grid_weight_size(const UI_BOX* box, const GRID* grid, u32 first, u32 end, f32 space) {
    b8 keeps_min[UI_GRID_MAX_REPEATED_COLUMNS] = {0};
    for (;;) {
        f32 left = space, weights = 0.0f;
        for (u32 i = first; i < end; ++i) {
            const UI_SIZE* column = grid_column(box, i);
            if (column->kind == UI_SIZE_GROW && !keeps_min[i]) weights += column->value > 0.0f ? column->value : 1.0f;
            else left -= grid->size[i];
        }
        if (weights <= 0.0f) return 0.0f;
        f32 one = left / max_f(weights, 1.0f);
        b8 changed = false;
        for (u32 i = first; i < end; ++i) {
            const UI_SIZE* column = grid_column(box, i);
            if (column->kind != UI_SIZE_GROW || keeps_min[i] || one * (column->value > 0.0f ? column->value : 1.0f) >= grid->size[i]) continue;
            keeps_min[i] = changed = true;
        }
        if (!changed) return max_f(one, 0.0f);
    }
}

// The widths of the columns, like CSS makes them, from the natural widths of the children. width < 0: as wide as the content wants.
// Returns the width of all of them.
static f32 grid_solve(UI_LAYOUT_PASS* pass, const UI_BOX* box, f32 width, GRID* grid) {
    f32 gap = box->layout.gap;
    grid->count = grid_column_count(box, width);
    b8 has_children[UI_GRID_MAX_REPEATED_COLUMNS] = {0};
    for (u32 i = 0; i < grid->count; ++i) {
        const UI_SIZE* column = grid_column(box, i);
        grid->size[i] = max_f(0.0f, column->kind == UI_SIZE_FIXED ? column->value : (column->kind == UI_SIZE_GROW ? column->min : 0.0f));
    }

    //START FIT columns: first the children in one column, then those over two, and so on
    u32 next_span = 1;
    while (next_span) {
        u32 span = next_span;
        next_span = 0;
        f32 added[UI_GRID_MAX_REPEATED_COLUMNS] = {0};
        b8 touched[UI_GRID_MAX_REPEATED_COLUMNS] = {0};
        u32 column = 0;
        for (u32 c = box->first_child; c != UI_INDEX_NONE; c = pass->boxes[c].next_sibling) {
            const UI_BOX* child = &pass->boxes[c];
            if (is_floating(child)) continue;
            GRID_PLACE place = grid_place(child, box, grid->count, column);
            column = place.next;
            if (place.span > span && (!next_span || place.span < next_span)) next_span = place.span;
            if (place.span != span) continue;
            f32 missing = child->natural[UI_AXIS_X] - gap * (f32)(span - 1);
            u32 fit = 0, empty = 0;
            b8 grows = false;
            for (u32 i = place.column; i < place.next; ++i) {
                missing -= grid->size[i];
                grows |= grid_column(box, i)->kind == UI_SIZE_GROW;
                if (grid_column(box, i)->kind != UI_SIZE_FIT) continue;
                fit++;
                if (!has_children[i]) empty++;
            }
            if (grows || !fit) continue;  // a GROW column gives the room
            // Columns that nothing has given a width yet take it first.
            for (u32 i = place.column; i < place.next; ++i) {
                if (grid_column(box, i)->kind != UI_SIZE_FIT) continue;
                touched[i] = true;
                if (!empty || !has_children[i]) added[i] = max_f(added[i], missing / (f32)(empty ? empty : fit));
            }
        }
        for (u32 i = 0; i < grid->count; ++i) {
            grid->size[i] += added[i];
            has_children[i] |= touched[i];
        }
    }
    //END FIT columns

    //START GROW columns
    f32 one = 0.0f;
    if (width >= 0.0f) {
        one = grid_weight_size(box, grid, 0, grid->count, width - gap * (f32)(grid->count - 1));
    } else {
        // Wide enough for every child, and with every min in proportion.
        for (u32 i = 0; i < grid->count; ++i) {
            const UI_SIZE* column = grid_column(box, i);
            if (column->kind == UI_SIZE_GROW) one = max_f(one, grid->size[i] / max_f(column->value > 0.0f ? column->value : 1.0f, 1.0f));
        }
        u32 column = 0;
        for (u32 c = box->first_child; c != UI_INDEX_NONE; c = pass->boxes[c].next_sibling) {
            const UI_BOX* child = &pass->boxes[c];
            if (is_floating(child)) continue;
            GRID_PLACE place = grid_place(child, box, grid->count, column);
            column = place.next;
            one = max_f(one, grid_weight_size(box, grid, place.column, place.next, child->natural[UI_AXIS_X] - gap * (f32)(place.span - 1)));
        }
    }
    f32 total = gap * (f32)(grid->count - 1);
    for (u32 i = 0; i < grid->count; ++i) {
        const UI_SIZE* column = grid_column(box, i);
        if (column->kind == UI_SIZE_GROW) grid->size[i] = max_f(grid->size[i], one * (column->value > 0.0f ? column->value : 1.0f));
        total += grid->size[i];
    }
    //END GROW columns
    return total;
}

static f32 grid_natural_width(UI_LAYOUT_PASS* pass, const UI_BOX* box) {
    GRID grid;
    return grid_solve(pass, box, -1.0f, &grid);
}

// Gives the children their widths. Where they start from the grid's start edge is kept in rect.x until position_pass.
static void grid_grow_widths(UI_LAYOUT_PASS* pass, UI_BOX* box, f32 content) {
    GRID grid;
    box->content_size[UI_AXIS_X] = grid_solve(pass, box, content, &grid);
    u32 column = 0;
    for (u32 c = box->first_child; c != UI_INDEX_NONE; c = pass->boxes[c].next_sibling) {
        UI_BOX* child = &pass->boxes[c];
        if (is_floating(child)) continue;
        GRID_PLACE place = grid_place(child, box, grid.count, column);
        column = place.next;
        f32 start = 0.0f, cell = box->layout.gap * (f32)(place.span - 1);
        for (u32 i = 0; i < place.column; ++i) start += grid.size[i] + box->layout.gap;
        for (u32 i = place.column; i < place.next; ++i) cell += grid.size[i];
        const UI_SIZE* size = &child->size[UI_AXIS_X];
        f32 width = child->natural[UI_AXIS_X];
        if (size->kind == UI_SIZE_GROW) width = clamp_size(cell, size);
        if (size->kind == UI_SIZE_FIT) width = clamp_size(min_f(width, cell), size);
        child->size_final[UI_AXIS_X] = width;
        child->rect.x = start + align_offset(box->layout.main_align, cell - width);
    }
}
//END Grid columns

//START Lines
// The children from first up to end, without end. A box without lines (has_lines) has one with all of them.
typedef struct LINE {
    u32 first, end;
    u32 flow_count;  // without floating children
} LINE;

// Where a line ends depends only on the width of the row, natural widths and minimums, so every pass
// after the row's width is known finds the same lines.
static LINE line_get(UI_LAYOUT_PASS* pass, const UI_BOX* box, u32 first) {
    LINE line = {.first = first};
    if (ui_layout_is_grid(box)) {
        u32 columns = grid_column_count(box, max_f(0.0f, box->size_final[UI_AXIS_X] - inset(box, UI_AXIS_X)));
        u32 column = 0;
        for (line.end = first; line.end != UI_INDEX_NONE; line.end = pass->boxes[line.end].next_sibling) {
            const UI_BOX* child = &pass->boxes[line.end];
            if (is_floating(child)) continue;
            GRID_PLACE place = grid_place(child, box, columns, column);
            if (place.starts_row) break;
            column = place.next;
            line.flow_count++;
        }
        return line;
    }
    b8 wraps = ui_layout_wraps(box);
    b8 grow_as_fit = box->size[UI_AXIS_X].kind == UI_SIZE_FIT;
    f32 width = max_f(0.0f, box->size_final[UI_AXIS_X] - inset(box, UI_AXIS_X));
    f32 used = 0.0f;
    u32 c = first;
    for (; c != UI_INDEX_NONE; c = pass->boxes[c].next_sibling) {
        const UI_BOX* child = &pass->boxes[c];
        if (is_floating(child)) continue;
        if (wraps) {
            // CSS breaks lines before anything grows: a GROW child counts with its minimum.
            f32 child_width = child->size[UI_AXIS_X].kind == UI_SIZE_GROW && !grow_as_fit ? max_f(child->size[UI_AXIS_X].min, inset(child, UI_AXIS_X))
                                                                                         : child->natural[UI_AXIS_X];
            f32 needed = used + child_width + (line.flow_count ? box->layout.gap : 0.0f);
            if (line.flow_count && needed > width + 0.01f) break;
            used = needed;
        }
        line.flow_count++;
    }
    line.end = c;
    return line;
}

static f32 line_gap(const UI_BOX* box) {
    return box->layout.line_gap > 0.0f ? box->layout.line_gap : box->layout.gap;
}

// The height of a line of a wrapping row or a grid: its highest child.
static f32 line_natural_height(UI_LAYOUT_PASS* pass, const LINE* line) {
    f32 height = 0.0f;
    for (u32 c = line->first; c != line->end; c = pass->boxes[c].next_sibling) {
        if (!is_floating(&pass->boxes[c])) height = max_f(height, pass->boxes[c].natural[UI_AXIS_Y]);
    }
    return height;
}
//END Lines

//START Passes 1 and 4: natural sizes, bottom-up
static void natural_pass(UI_LAYOUT_PASS* pass, u32 index, E_UI_AXIS axis) {
    UI_BOX* box = &pass->boxes[index];
    b8 is_main = main_axis_get(box) == axis;

    f32 content = 0.0f;
    u32 flow_count = 0;
    for (u32 c = box->first_child; c != UI_INDEX_NONE; c = pass->boxes[c].next_sibling) {
        natural_pass(pass, c, axis);
        UI_BOX* child = &pass->boxes[c];
        if (is_floating(child)) {
            continue;  // Out of flow, like position:absolute.
        }
        content = is_main ? content + child->natural[axis] : max_f(content, child->natural[axis]);
        flow_count++;
    }
    if (is_main && flow_count > 1) {
        content += box->layout.gap * (f32)(flow_count - 1);
    }
    if (axis == UI_AXIS_X && ui_layout_is_grid(box)) content = grid_natural_width(pass, box);
    if (axis == UI_AXIS_Y && flow_count > 0 && has_lines(box)) {
        content = 0.0f;
        for (LINE line = line_get(pass, box, box->first_child); line.flow_count; line = line_get(pass, box, line.end)) {
            content += line_natural_height(pass, &line) + (line.first == box->first_child ? 0.0f : line_gap(box));
        }
    }

    if (is_text_input(box)) {
        f32 font_size = box->style.font_size > 0.0f ? box->style.font_size : 16.0f;
        content = max_f(content, axis == UI_AXIS_X ? font_size * UI_TEXT_INPUT_WIDTH_EM * (box->value.kind == UI_VALUE_RANGE ? 0.5f : 1.0f) : box->text_height);
    } else if (is_slider(box)) {
        content = max_f(content, axis == UI_AXIS_X ? 160.0f : max_f(22.0f, (f32)box->value.mark_size));
    } else if (is_checkbox(box)) {
        f32 indicator = ui_checkbox_mark_size(box);
        if (axis == UI_AXIS_X) {
            f32 text_w = has_text(box) ? measure(pass, box, 0.0f).x : 0.0f;
            content = max_f(content, indicator + (text_w > 0.0f ? ui_checkbox_gap(box) + text_w : 0.0f));
        } else {
            content = max_f(content, max_f(indicator, box->text_height));
        }
    } else if (has_text(box)) {
        // Width: one unwrapped line (max-content). Height: wrapped at the final width (pass 3).
        f32 text = axis == UI_AXIS_X ? measure(pass, box, 0.0f).x : box->text_height;
        content = max_f(content, text);
    }

    f32 natural = box->size[axis].kind == UI_SIZE_FIXED ? box->size[axis].value : content + inset(box, axis);
    box->natural[axis] = clamp_size(natural, &box->size[axis]);
}
//END Passes 1 and 4

//START Passes 2 and 5: final sizes, top-down
// Shares free_space among a line's GROW children by weight. Like CSS flexbox: when clamping to min/max
// changes the total, freeze the children that violated in the direction of the total, and repeat.
static void distribute_grow(UI_LAYOUT_PASS* pass, const LINE* line, E_UI_AXIS axis, f32 free_space) {
    for (u32 c = line->first; c != line->end; c = pass->boxes[c].next_sibling) {
        pass->boxes[c].grow_frozen = false;
    }

    for (;;) {
        f32 total_weight = 0.0f;
        f32 insets = 0.0f;  // padding and borders come first, then the weights share the rest
        for (u32 c = line->first; c != line->end; c = pass->boxes[c].next_sibling) {
            UI_BOX* child = &pass->boxes[c];
            if (!is_floating(child) && child->size[axis].kind == UI_SIZE_GROW && !child->grow_frozen) {
                total_weight += grow_weight(child, axis);
                insets += inset(child, axis);
            }
        }
        if (total_weight <= 0.0f) {
            return;
        }

        f32 shared = max_f(0.0f, free_space - insets);
        f32 total_violation = 0.0f;
        for (u32 c = line->first; c != line->end; c = pass->boxes[c].next_sibling) {
            UI_BOX* child = &pass->boxes[c];
            if (is_floating(child) || child->size[axis].kind != UI_SIZE_GROW || child->grow_frozen) {
                continue;
            }
            f32 target = inset(child, axis) + shared * grow_weight(child, axis) / total_weight;
            child->size_final[axis] = max_f(clamp_size(target, &child->size[axis]), inset(child, axis));
            total_violation += child->size_final[axis] - target;
        }
        if (total_violation > -0.001f && total_violation < 0.001f) {
            return;  // Nothing clamped: every grow child has its share.
        }

        // Freeze the min violators if the total grew, the max violators if it shrank.
        f32 frozen_space = 0.0f;
        for (u32 c = line->first; c != line->end; c = pass->boxes[c].next_sibling) {
            UI_BOX* child = &pass->boxes[c];
            if (is_floating(child) || child->size[axis].kind != UI_SIZE_GROW || child->grow_frozen) {
                continue;
            }
            f32 target = inset(child, axis) + shared * grow_weight(child, axis) / total_weight;
            b8 violated_min = child->size_final[axis] > target;
            b8 violated_max = child->size_final[axis] < target;
            if ((total_violation > 0.0f && violated_min) || (total_violation < 0.0f && violated_max)) {
                child->grow_frozen = true;
                frozen_space += child->size_final[axis];
            }
        }
        free_space = max_f(0.0f, free_space - frozen_space);
    }
}

// Takes what doesn't fit from the children that can scroll it, by content size (flex-shrink: 1).
static void shrink_scrolling(UI_LAYOUT_PASS* pass, UI_BOX* box, const LINE* line, E_UI_AXIS axis, f32 excess) {
    f32 total = 0.0f;
    for (u32 c = line->first; c != line->end; c = pass->boxes[c].next_sibling) {
        const UI_BOX* child = &pass->boxes[c];
        if (!is_floating(child) && ui_layout_can_shrink(child, box, axis)) total += max_f(0.0f, child->natural[axis] - inset(child, axis));
    }
    if (total <= 0.0f) return;
    for (u32 c = line->first; c != line->end; c = pass->boxes[c].next_sibling) {
        UI_BOX* child = &pass->boxes[c];
        if (is_floating(child) || !ui_layout_can_shrink(child, box, axis)) continue;
        f32 insets = inset(child, axis);
        f32 inner = max_f(0.0f, child->natural[axis] - insets);
        child->size_final[axis] = clamp_size(insets + max_f(0.0f, inner - excess * inner / total), &child->size[axis]);
    }
}

// Main axis of one line. GROW inside a FIT parent is ambiguous: grow_as_fit treats it as FIT (in both backends).
static void grow_line(UI_LAYOUT_PASS* pass, UI_BOX* box, const LINE* line, E_UI_AXIS axis, f32 content, b8 grow_as_fit) {
    f32 used = box->layout.gap * (f32)(line->flow_count - 1);
    u32 grow_count = 0;
    for (u32 c = line->first; c != line->end; c = pass->boxes[c].next_sibling) {
        UI_BOX* child = &pass->boxes[c];
        if (is_floating(child)) {
            continue;
        }
        if (child->size[axis].kind == UI_SIZE_GROW && !grow_as_fit) {
            grow_count++;
            continue;
        }
        if (child->size[axis].kind == UI_SIZE_GROW && !g_warned_grow_in_fit) {
            g_warned_grow_in_fit = true;
            PRINT_DEBUG("UI: GROW box '%s' inside a FIT parent on its main axis is treated as FIT.", child->label ? child->label : "?");
        }
        // FIXED and FIT don't shrink on the main axis (flex-shrink: 0), except for FIT boxes that scroll (below).
        child->size_final[axis] = child->natural[axis];
        used += child->natural[axis];
    }
    if (grow_count > 0) {
        distribute_grow(pass, line, axis, max_f(0.0f, content - used));
    }
    if (used > content) shrink_scrolling(pass, box, line, axis, used - content);
}

static void grow_pass(UI_LAYOUT_PASS* pass, u32 index, E_UI_AXIS axis) {
    UI_BOX* box = &pass->boxes[index];
    f32 content = max_f(0.0f, box->size_final[axis] - inset(box, axis));

    if (axis == UI_AXIS_X && ui_layout_is_grid(box)) {
        grid_grow_widths(pass, box, content);
    } else if (main_axis_get(box) == axis) {
        b8 grow_as_fit = box->size[axis].kind == UI_SIZE_FIT;
        LINE line = line_get(pass, box, box->first_child);
        for (; line.flow_count; line = line_get(pass, box, line.end)) grow_line(pass, box, &line, axis, content, grow_as_fit);
    } else if (has_lines(box)) {
        // Like CSS, each line is as high as its highest child, and nothing is limited to the box's height.
        for (LINE line = line_get(pass, box, box->first_child); line.flow_count; line = line_get(pass, box, line.end)) {
            f32 height = line_natural_height(pass, &line);
            for (u32 c = line.first; c != line.end; c = pass->boxes[c].next_sibling) {
                UI_BOX* child = &pass->boxes[c];
                if (!is_floating(child)) child->size_final[axis] = child->size[axis].kind == UI_SIZE_GROW ? clamp_size(height, &child->size[axis]) : child->natural[axis];
            }
        }
    } else {
        // Cross axis: GROW stretches; FIT is its natural size, limited to the space available.
        for (u32 c = box->first_child; c != UI_INDEX_NONE; c = pass->boxes[c].next_sibling) {
            UI_BOX* child = &pass->boxes[c];
            if (is_floating(child)) {
                continue;
            }
            switch (child->size[axis].kind) {
                case UI_SIZE_GROW: child->size_final[axis] = clamp_size(content, &child->size[axis]); break;
                case UI_SIZE_FIT:
                    // Scrolling sideways shows what is wider.
                    child->size_final[axis] = clamp_size(ui_layout_is_limited(child, box, axis) ? min_f(child->natural[axis], content) : child->natural[axis], &child->size[axis]);
                    break;
                default: child->size_final[axis] = child->natural[axis]; break;
            }
        }
    }

    // Floating boxes: GROW fills the parent's content box, otherwise natural size.
    for (u32 c = box->first_child; c != UI_INDEX_NONE; c = pass->boxes[c].next_sibling) {
        UI_BOX* child = &pass->boxes[c];
        if (is_floating(child)) {
            child->size_final[axis] = child->size[axis].kind == UI_SIZE_GROW ? clamp_size(content, &child->size[axis]) : child->natural[axis];
        }
    }

    for (u32 c = box->first_child; c != UI_INDEX_NONE; c = pass->boxes[c].next_sibling) {
        grow_pass(pass, c, axis);
    }
}
//END Passes 2 and 5

//START Pass 3: wrap text at the final widths
static void wrap_pass(UI_LAYOUT_PASS* pass, u32 index) {
    UI_BOX* box = &pass->boxes[index];
    box->text_height = 0.0f;
    if (is_text_input(box)) {
        // One line, empty or not; a multi-line one is as high as its text.
        b8 multiline = (box->flags & UI_BOX_FLAG_MULTILINE) != 0;
        f32 width = box->size_final[UI_AXIS_X] - inset(box, UI_AXIS_X);
        box->text_height = multiline && box->text ? measure(pass, box, max_f(width, 0.001f)).y : line_height(pass, box);
    } else if (is_checkbox(box) && has_text(box)) {
        f32 width = box->size_final[UI_AXIS_X] - inset(box, UI_AXIS_X) - ui_checkbox_mark_size(box) - ui_checkbox_gap(box);
        box->text_height = measure(pass, box, max_f(width, 0.001f)).y;
    } else if (has_text(box)) {
        f32 width = box->size_final[UI_AXIS_X] - inset(box, UI_AXIS_X);
        // A zero-width box still wraps (every word on its own line); 0 would mean "don't wrap".
        box->text_height = measure(pass, box, max_f(width, 0.001f)).y;
    }
    for (u32 c = box->first_child; c != UI_INDEX_NONE; c = pass->boxes[c].next_sibling) {
        wrap_pass(pass, c);
    }
}
//END Pass 3

//START Pass 6: positions
// Where a box starts that is at a side of a space.
static f32 float_side_place(E_UI_FLOAT_SIDE side, f32 space_start, f32 space, f32 size, f32 offset, b8 rtl) {
    if (side == UI_FLOAT_START) side = rtl ? UI_FLOAT_RIGHT : UI_FLOAT_LEFT;
    if (side == UI_FLOAT_END) side = rtl ? UI_FLOAT_LEFT : UI_FLOAT_RIGHT;
    if (side == UI_FLOAT_CENTER) return space_start + (space - size) * 0.5f + offset;
    if (side == UI_FLOAT_RIGHT) return space_start + space - size - offset;
    return space_start + offset;
}

// Places a floating box by its anchor. web/ui_dom.js does the same for HTML boxes that aren't anchored in their parent.
static void float_position(UI_LAYOUT_PASS* pass, const UI_BOX* parent, UI_BOX* child, b8 rtl) {
    Vector2 offset = child->layout.float_offset;
    f32 w = child->size_final[UI_AXIS_X], h = child->size_final[UI_AXIS_Y];
    const UI_BOX* window = &pass->boxes[pass->root];
    const UI_EDGES* safe = &window->layout.padding;
    E_UI_FLOAT_SIDE side_x = child->layout.float_x, side_y = child->layout.float_y;
    b8 child_rtl = child->layout.direction == UI_DIRECTION_INHERIT ? rtl : child->layout.direction == UI_DIRECTION_RTL;
    f32 x = float_side_place(side_x, 0.0f, window->size_final[UI_AXIS_X], w, offset.x, child_rtl);
    f32 y = float_side_place(side_y, 0.0f, window->size_final[UI_AXIS_Y], h, offset.y, child_rtl);
    if (child->flags & UI_BOX_FLAG_OVERLAY) {  // in window coordinates
        child->rect.x = x;
        child->rect.y = y;
        return;
    }
    if (child->layout.float_anchor == UI_FLOAT_PARENT) {
        f32 border = parent->style.border_width;
        UI_RECT space = {parent->rect.x + border, parent->rect.y + border, parent->rect.w - border * 2.0f, parent->rect.h - border * 2.0f};
        if (parent == window && !(child->flags & (UI_BOX_FLAG_POPUP | UI_BOX_FLAG_MODAL))) {
            space.x += safe->left;
            space.y += safe->top;
            space.w -= safe->left + safe->right;
            space.h -= safe->top + safe->bottom;
        }
        f32 scroll_x = rtl ? -parent->scroll[UI_AXIS_X] : parent->scroll[UI_AXIS_X];  // it moves with the content
        child->rect.x = float_side_place(side_x, space.x, space.w, w, offset.x, child_rtl) - scroll_x;
        child->rect.y = float_side_place(side_y, space.y, space.h, h, offset.y, child_rtl) - parent->scroll[UI_AXIS_Y];
        return;
    }
    if (child->layout.float_anchor == UI_FLOAT_BELOW) {
        x = rtl ? parent->rect.x + parent->rect.w - w - offset.x : parent->rect.x + offset.x;
        y = parent->rect.y + parent->rect.h + offset.y;
        f32 above = parent->rect.y - offset.y - h;
        if (y + h > window->size_final[UI_AXIS_Y] - safe->bottom && above >= safe->top) y = above;
    }
    if (child->layout.float_anchor == UI_FLOAT_BESIDE) {
        f32 right = parent->rect.x + parent->rect.w + offset.x, left = parent->rect.x - offset.x - w;
        b8 fits_right = right + w <= window->size_final[UI_AXIS_X] - safe->right, fits_left = left >= safe->left;
        x = rtl ? (fits_left || !fits_right ? left : right) : (fits_right || !fits_left ? right : left);
        y = parent->rect.y + offset.y;
    }
    child->rect.x = max_f(safe->left, min_f(x, window->size_final[UI_AXIS_X] - safe->right - w));
    child->rect.y = max_f(safe->top, min_f(y, window->size_final[UI_AXIS_Y] - safe->bottom - h));
}

static f32 line_main_size(UI_LAYOUT_PASS* pass, const UI_BOX* box, const LINE* line) {
    f32 size = box->layout.gap * (f32)(line->flow_count - 1);
    for (u32 c = line->first; c != line->end; c = pass->boxes[c].next_sibling) {
        if (!is_floating(&pass->boxes[c])) size += pass->boxes[c].size_final[box->layout.axis];
    }
    return size;
}

static f32 line_cross_size(UI_LAYOUT_PASS* pass, const UI_BOX* box, const LINE* line) {
    E_UI_AXIS cross = main_axis_get(box) == UI_AXIS_X ? UI_AXIS_Y : UI_AXIS_X;
    f32 size = 0.0f;
    for (u32 c = line->first; c != line->end; c = pass->boxes[c].next_sibling) {
        if (!is_floating(&pass->boxes[c])) size = max_f(size, pass->boxes[c].size_final[cross]);
    }
    return size;
}

static void position_pass(UI_LAYOUT_PASS* pass, u32 index, b8 parent_rtl) {
    UI_BOX* box = &pass->boxes[index];
    b8 rtl = box->layout.direction == UI_DIRECTION_RTL || (box->layout.direction == UI_DIRECTION_INHERIT && parent_rtl);
    box->rect.w = box->size_final[UI_AXIS_X];
    box->rect.h = box->size_final[UI_AXIS_Y];
    {
        const f32 bw = box->style.border_width;
        const UI_EDGES* pad = &box->layout.padding;
        box->prev_text = (UI_PREV_TEXT){
            .content_rect = {
                box->rect.x + bw + pad->left,
                box->rect.y + bw + pad->top,
                box->rect.w - bw * 2.0f - pad->left - pad->right,
                box->rect.h - bw * 2.0f - pad->top - pad->bottom,
            },
            .font_size = box->style.font_size,
            .font = box->style.font,
            .max_lines = box->style.text_max_lines > 0xFFFFu ? 0xFFFFu : (u16)box->style.text_max_lines,
            .text_align = (u8)box->style.text_align,
            .valid = true,
        };
    }

    E_UI_AXIS main_axis = main_axis_get(box);
    E_UI_AXIS cross_axis = main_axis == UI_AXIS_X ? UI_AXIS_Y : UI_AXIS_X;
    f32 available[2] = {
        max_f(0.0f, box->rect.w - inset(box, UI_AXIS_X)),
        max_f(0.0f, box->rect.h - inset(box, UI_AXIS_Y)),
    };
    f32 content_left = box->rect.x + inset_start(box, UI_AXIS_X);
    f32 content_right = box->rect.x + box->rect.w - inset_end(box, UI_AXIS_X);
    f32 content_top = box->rect.y + inset_start(box, UI_AXIS_Y);

    //START Content extent and scroll range
    b8 is_grid = ui_layout_is_grid(box);
    f32 widest_main = 0.0f;
    f32 total_cross = 0.0f;
    for (LINE line = line_get(pass, box, box->first_child); line.flow_count; line = line_get(pass, box, line.end)) {
        widest_main = max_f(widest_main, line_main_size(pass, box, &line));
        total_cross += line_cross_size(pass, box, &line) + (line.first == box->first_child ? 0.0f : line_gap(box));
    }
    if (!is_grid) box->content_size[main_axis] = widest_main;  // a grid has it from grid_grow_widths
    box->content_size[cross_axis] = total_cross;
    if (is_text_input(box) && (box->flags & UI_BOX_FLAG_MULTILINE)) box->content_size[UI_AXIS_Y] = box->text_height;

    const u32 scroll_flags[2] = {UI_BOX_FLAG_SCROLL_X, UI_BOX_FLAG_SCROLL_Y};
    for (u32 a = 0; a < 2; ++a) {
        if (box->flags & scroll_flags[a]) {
            f32 max_scroll = max_f(0.0f, box->content_size[a] - available[a]);
            box->scroll[a] = min_f(max_f(box->scroll[a], 0.0f), max_scroll);
        } else {
            box->scroll[a] = 0.0f;
        }
    }
    //END Content extent and scroll range

    // Positions are computed in logical space (start = 0), then made physical.
    // In RTL the X axis is mirrored inside the content box, and scrolling X reveals the left side.
    for (u32 c = box->first_child; c != UI_INDEX_NONE; c = pass->boxes[c].next_sibling) {
        if (is_floating(&pass->boxes[c])) float_position(pass, box, &pass->boxes[c], rtl);
    }
    f32 line_start = 0.0f;
    for (LINE line = line_get(pass, box, box->first_child); line.flow_count; line = line_get(pass, box, line.end)) {
        f32 cursor = align_offset(box->layout.main_align, available[main_axis] - line_main_size(pass, box, &line));
        // A box without lines has one, as high as the box.
        f32 line_cross = has_lines(box) ? line_cross_size(pass, box, &line) : available[cross_axis];
        for (u32 c = line.first; c != line.end; c = pass->boxes[c].next_sibling) {
            UI_BOX* child = &pass->boxes[c];
            if (is_floating(child)) {
                continue;
            }
            f32 logical[2];
            logical[main_axis] = is_grid ? child->rect.x : cursor;
            // Like in CSS, a GROW child that stops at its max height stays at the top.
            E_UI_ALIGN align = cross_axis == UI_AXIS_Y && child->size[UI_AXIS_Y].kind == UI_SIZE_GROW ? UI_ALIGN_START : box->layout.cross_align;
            logical[cross_axis] = line_start + align_offset(align, line_cross - child->size_final[cross_axis]);
            cursor += child->size_final[main_axis] + box->layout.gap;

            if (rtl) {
                child->rect.x = content_right - logical[UI_AXIS_X] - child->size_final[UI_AXIS_X] + box->scroll[UI_AXIS_X];
            } else {
                child->rect.x = content_left + logical[UI_AXIS_X] - box->scroll[UI_AXIS_X];
            }
            child->rect.y = content_top + logical[UI_AXIS_Y] - box->scroll[UI_AXIS_Y];
        }
        line_start += line_cross + line_gap(box);
    }

    for (u32 c = box->first_child; c != UI_INDEX_NONE; c = pass->boxes[c].next_sibling) {
        position_pass(pass, c, rtl);
    }
}
//END Pass 6

void ui_layout_compute(UI_BOX* boxes, u32 root, PFN_ui_measure_text measure_text, void* measure_user_data) {
    if (!boxes || root == UI_INDEX_NONE) {
        return;
    }
    UI_LAYOUT_PASS pass = {boxes, measure_text, measure_user_data, root};
    UI_BOX* root_box = &boxes[root];

    //START Widths
    natural_pass(&pass, root, UI_AXIS_X);
    root_box->size_final[UI_AXIS_X] = root_box->natural[UI_AXIS_X];  // The root has no parent to grow in.
    grow_pass(&pass, root, UI_AXIS_X);
    //END Widths

    wrap_pass(&pass, root);

    //START Heights
    natural_pass(&pass, root, UI_AXIS_Y);
    root_box->size_final[UI_AXIS_Y] = root_box->natural[UI_AXIS_Y];
    grow_pass(&pass, root, UI_AXIS_Y);
    //END Heights

    root_box->rect.x = 0.0f;
    root_box->rect.y = root_box->layout.float_offset.y;  // moved up for an on-screen keyboard
    position_pass(&pass, root, false);
}
