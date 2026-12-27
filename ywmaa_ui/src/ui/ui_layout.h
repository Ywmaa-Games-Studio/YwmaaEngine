#pragma once
// Flexbox-subset layout for RENDERED panels. Every feature has a direct CSS equivalent
// (see UISystem.md, section 4). No renderer or platform includes.

#include "ui_types.h"

// What decides the size of a box's text.
YAPI UI_TEXT_DESC ui_box_text_desc(const UI_BOX* box);

/**
 * @brief Lays out the tree under root: sets natural, size_final, text_height, content_size and
 * rect on every box, and clamps scroll offsets. The root is placed at (0, 0).
 *
 * @param boxes The box pool; children are found through first_child/next_sibling.
 * @param root Pool index of the root box.
 * @param measure_text Text measurement used by UI_ROLE_TEXT boxes. May be 0 if there is no text.
 * @param measure_user_data Passed to measure_text.
 */
YAPI void ui_layout_compute(UI_BOX* boxes, u32 root, PFN_ui_measure_text measure_text, void* measure_user_data);

// A FIT box gets no bigger than its parent on the parent's cross axis, unless the parent scrolls or wraps. In a grid
// it is limited to the width of its columns. parent may be 0: the window. Used by both backends.
b8 ui_layout_is_limited(const UI_BOX* box, const UI_BOX* parent, E_UI_AXIS cross_axis);

// A box with columns. Used by both backends.
b8 ui_layout_is_grid(const UI_BOX* box);

// The columns of a grid are repeated as often as they fit. Used by both backends.
b8 ui_layout_repeats_columns(const UI_BOX* box);

// How many columns a child of a grid takes, or UI_COLUMN_SPAN_ALL. Used by both backends.
u32 ui_layout_column_span(const UI_BOX* box, const UI_BOX* grid);

// A row that continues on the next line. Used by both backends.
b8 ui_layout_wraps(const UI_BOX* box);

// A FIT box that scrolls gives up the space its parent doesn't have, unless the parent scrolls too. Used by both backends.
b8 ui_layout_can_shrink(const UI_BOX* box, const UI_BOX* parent, E_UI_AXIS axis);

// The square of a checkbox, and the room between it and the label.
static inline f32 ui_checkbox_mark_size(const UI_BOX* box) {
    if (box->value.mark_size) return (f32)box->value.mark_size;
    return (box->style.font_size > 0.0f ? box->style.font_size : 16.0f) * 1.05f;
}

static inline f32 ui_checkbox_gap(const UI_BOX* box) { return box->layout.gap > 0.0f ? box->layout.gap : 8.0f; }
