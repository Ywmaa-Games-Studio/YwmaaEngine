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

b8 ui_layout_can_shrink(const UI_BOX* box, const UI_BOX* parent, E_UI_AXIS axis) {
    return box->size[axis].kind == UI_SIZE_FIT && is_scrolling(box, axis) && box->role != UI_ROLE_TEXT_INPUT && !(parent && is_scrolling(parent, axis));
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

//START Passes 1 and 4: natural sizes, bottom-up
static void natural_pass(UI_LAYOUT_PASS* pass, u32 index, E_UI_AXIS axis) {
    UI_BOX* box = &pass->boxes[index];
    b8 is_main = box->layout.axis == axis;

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

    if (is_text_input(box)) {
        f32 font_size = box->style.font_size > 0.0f ? box->style.font_size : 16.0f;
        content = max_f(content, axis == UI_AXIS_X ? font_size * UI_TEXT_INPUT_WIDTH_EM * (box->value.kind == UI_VALUE_RANGE ? 0.5f : 1.0f) : box->text_height);
    } else if (is_slider(box)) {
        content = max_f(content, axis == UI_AXIS_X ? 160.0f : 22.0f);
    } else if (is_checkbox(box)) {
        f32 font_size = box->style.font_size > 0.0f ? box->style.font_size : 16.0f;
        f32 indicator = font_size * 1.05f;
        if (axis == UI_AXIS_X) {
            f32 text_w = has_text(box) ? measure(pass, box, 0.0f).x : 0.0f;
            content = max_f(content, indicator + (text_w > 0.0f ? 8.0f + text_w : 0.0f));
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
// Shares free_space among the GROW children by weight. Like CSS flexbox: when clamping to min/max
// changes the total, freeze the children that violated in the direction of the total, and repeat.
static void distribute_grow(UI_LAYOUT_PASS* pass, UI_BOX* box, E_UI_AXIS axis, f32 free_space) {
    for (u32 c = box->first_child; c != UI_INDEX_NONE; c = pass->boxes[c].next_sibling) {
        pass->boxes[c].grow_frozen = false;
    }

    for (;;) {
        f32 total_weight = 0.0f;
        for (u32 c = box->first_child; c != UI_INDEX_NONE; c = pass->boxes[c].next_sibling) {
            UI_BOX* child = &pass->boxes[c];
            if (!is_floating(child) && child->size[axis].kind == UI_SIZE_GROW && !child->grow_frozen) {
                total_weight += grow_weight(child, axis);
            }
        }
        if (total_weight <= 0.0f) {
            return;
        }

        f32 total_violation = 0.0f;
        for (u32 c = box->first_child; c != UI_INDEX_NONE; c = pass->boxes[c].next_sibling) {
            UI_BOX* child = &pass->boxes[c];
            if (is_floating(child) || child->size[axis].kind != UI_SIZE_GROW || child->grow_frozen) {
                continue;
            }
            f32 target = free_space * grow_weight(child, axis) / total_weight;
            child->size_final[axis] = clamp_size(target, &child->size[axis]);
            total_violation += child->size_final[axis] - target;
        }
        if (total_violation > -0.001f && total_violation < 0.001f) {
            return;  // Nothing clamped: every grow child has its share.
        }

        // Freeze the min violators if the total grew, the max violators if it shrank.
        f32 frozen_space = 0.0f;
        for (u32 c = box->first_child; c != UI_INDEX_NONE; c = pass->boxes[c].next_sibling) {
            UI_BOX* child = &pass->boxes[c];
            if (is_floating(child) || child->size[axis].kind != UI_SIZE_GROW || child->grow_frozen) {
                continue;
            }
            f32 target = free_space * grow_weight(child, axis) / total_weight;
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
static void shrink_scrolling(UI_LAYOUT_PASS* pass, UI_BOX* box, E_UI_AXIS axis, f32 excess) {
    f32 total = 0.0f;
    for (u32 c = box->first_child; c != UI_INDEX_NONE; c = pass->boxes[c].next_sibling) {
        const UI_BOX* child = &pass->boxes[c];
        if (!is_floating(child) && ui_layout_can_shrink(child, box, axis)) total += max_f(0.0f, child->natural[axis] - inset(child, axis));
    }
    if (total <= 0.0f) return;
    for (u32 c = box->first_child; c != UI_INDEX_NONE; c = pass->boxes[c].next_sibling) {
        UI_BOX* child = &pass->boxes[c];
        if (is_floating(child) || !ui_layout_can_shrink(child, box, axis)) continue;
        f32 insets = inset(child, axis);
        f32 inner = max_f(0.0f, child->natural[axis] - insets);
        child->size_final[axis] = clamp_size(insets + max_f(0.0f, inner - excess * inner / total), &child->size[axis]);
    }
}

static void grow_pass(UI_LAYOUT_PASS* pass, u32 index, E_UI_AXIS axis) {
    UI_BOX* box = &pass->boxes[index];
    f32 content = max_f(0.0f, box->size_final[axis] - inset(box, axis));

    if (box->layout.axis == axis) {
        // Main axis. GROW inside a FIT parent is ambiguous: treat it as FIT (in both backends).
        b8 grow_as_fit = box->size[axis].kind == UI_SIZE_FIT;
        f32 used = 0.0f;
        u32 flow_count = 0;
        u32 grow_count = 0;
        for (u32 c = box->first_child; c != UI_INDEX_NONE; c = pass->boxes[c].next_sibling) {
            UI_BOX* child = &pass->boxes[c];
            if (is_floating(child)) {
                continue;
            }
            flow_count++;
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
        if (flow_count > 1) {
            used += box->layout.gap * (f32)(flow_count - 1);
        }
        if (grow_count > 0) {
            distribute_grow(pass, box, axis, max_f(0.0f, content - used));
        }
        if (used > content) shrink_scrolling(pass, box, axis, used - content);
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
                    child->size_final[axis] = clamp_size(is_scrolling(box, axis) ? child->natural[axis] : min_f(child->natural[axis], content), &child->size[axis]);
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
        f32 font_size = box->style.font_size > 0.0f ? box->style.font_size : 16.0f;
        f32 indicator = font_size * 1.05f;
        f32 width = box->size_final[UI_AXIS_X] - inset(box, UI_AXIS_X) - indicator - 8.0f;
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
// Places a floating box by its anchor. web/ui_dom.js does the same for HTML popups.
static void float_position(UI_LAYOUT_PASS* pass, const UI_BOX* parent, UI_BOX* child, b8 rtl) {
    Vector2 offset = child->layout.float_offset;
    f32 w = child->size_final[UI_AXIS_X], h = child->size_final[UI_AXIS_Y];
    const UI_BOX* window = &pass->boxes[pass->root];
    const UI_EDGES* safe = &window->layout.padding;
    if (child->flags & UI_BOX_FLAG_OVERLAY) {  // in window coordinates
        child->rect.x = offset.x;
        child->rect.y = offset.y;
        return;
    }
    if (child->layout.float_anchor == UI_FLOAT_PARENT) {
        child->rect.x = parent->rect.x + parent->style.border_width + offset.x - parent->scroll[UI_AXIS_X];
        child->rect.y = parent->rect.y + parent->style.border_width + offset.y - parent->scroll[UI_AXIS_Y];
        if (parent == window && !(child->flags & (UI_BOX_FLAG_POPUP | UI_BOX_FLAG_MODAL))) {
            child->rect.x += safe->left;
            child->rect.y += safe->top;
        }
        return;
    }
    f32 x = offset.x, y = offset.y;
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

static void position_pass(UI_LAYOUT_PASS* pass, u32 index, b8 parent_rtl) {
    UI_BOX* box = &pass->boxes[index];
    b8 rtl = box->layout.direction == UI_DIRECTION_RTL || (box->layout.direction == UI_DIRECTION_INHERIT && parent_rtl);
    box->rect.w = box->size_final[UI_AXIS_X];
    box->rect.h = box->size_final[UI_AXIS_Y];

    E_UI_AXIS main_axis = box->layout.axis;
    E_UI_AXIS cross_axis = main_axis == UI_AXIS_X ? UI_AXIS_Y : UI_AXIS_X;
    f32 available[2] = {
        max_f(0.0f, box->rect.w - inset(box, UI_AXIS_X)),
        max_f(0.0f, box->rect.h - inset(box, UI_AXIS_Y)),
    };
    f32 content_left = box->rect.x + inset_start(box, UI_AXIS_X);
    f32 content_right = box->rect.x + box->rect.w - inset_end(box, UI_AXIS_X);
    f32 content_top = box->rect.y + inset_start(box, UI_AXIS_Y);

    //START Content extent and scroll range
    f32 total_main = 0.0f;
    f32 max_cross = 0.0f;
    u32 flow_count = 0;
    for (u32 c = box->first_child; c != UI_INDEX_NONE; c = pass->boxes[c].next_sibling) {
        UI_BOX* child = &pass->boxes[c];
        if (is_floating(child)) {
            continue;
        }
        total_main += child->size_final[main_axis];
        max_cross = max_f(max_cross, child->size_final[cross_axis]);
        flow_count++;
    }
    if (flow_count > 1) {
        total_main += box->layout.gap * (f32)(flow_count - 1);
    }
    box->content_size[main_axis] = total_main;
    box->content_size[cross_axis] = max_cross;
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
    f32 cursor = align_offset(box->layout.main_align, available[main_axis] - total_main);
    for (u32 c = box->first_child; c != UI_INDEX_NONE; c = pass->boxes[c].next_sibling) {
        UI_BOX* child = &pass->boxes[c];
        if (is_floating(child)) {
            float_position(pass, box, child, rtl);
            continue;
        }
        f32 logical[2];
        logical[main_axis] = cursor;
        logical[cross_axis] = align_offset(box->layout.cross_align, available[cross_axis] - child->size_final[cross_axis]);
        cursor += child->size_final[main_axis] + box->layout.gap;

        if (rtl) {
            child->rect.x = content_right - logical[UI_AXIS_X] - child->size_final[UI_AXIS_X] + box->scroll[UI_AXIS_X];
        } else {
            child->rect.x = content_left + logical[UI_AXIS_X] - box->scroll[UI_AXIS_X];
        }
        child->rect.y = content_top + logical[UI_AXIS_Y] - box->scroll[UI_AXIS_Y];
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
