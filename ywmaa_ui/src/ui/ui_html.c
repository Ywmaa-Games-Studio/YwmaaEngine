#include "ui_html.h"
#include "ui_access.h"
#include "ui_font.h"
#include "ui_layout.h"
#include "ui_paint.h"
#include "ui_widgets.h"

#include "core/logger.h"
#include "core/ymemory.h"

#define UI_HTML_START_COMMAND_CAPACITY (16 * 1024)
#define UI_HTML_CSS_CAPACITY 1536

//START Hashing
static u64 hash_bytes(u64 hash, const void* data, u64 size) {  // FNV-1a
    const u8* bytes = data;
    for (u64 i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= 0x100000001B3ull;
    }
    return hash;
}

#define HASH_START 0xCBF29CE484222325ull

// Everything ui_html_css_build reads. The structs are made of 4-byte fields with no padding.
static u64 style_inputs_hash(const UI_BOX* box, const UI_BOX* parent) {
    u64 hash = HASH_START;
    u32 header[4] = {
        (u32)box->role,
        box->flags,
        parent ? (u32)parent->layout.axis : (u32)UI_AXIS_Y,
        (box->first_child != UI_INDEX_NONE ? 1u : 0u) | (box->text_length ? 2u : 0u) |
            (parent && (parent->flags & UI_BOX_FLAG_PASS_THROUGH) ? 4u : 0u) | (parent && (parent->flags & UI_BOX_FLAG_SCROLL_X) ? 8u : 0u) |
            (parent && (parent->flags & UI_BOX_FLAG_SCROLL_Y) ? 16u : 0u) | (parent && ui_layout_wraps(parent) ? 32u : 0u) |
            (parent && ui_layout_is_grid(parent) ? 64u | parent->column_count << 8 : 0u) |
            (parent && parent->size[parent->layout.axis].kind == UI_SIZE_FIT ? 128u : 0u),
    };
    hash = hash_bytes(hash, header, sizeof(header));
    hash = hash_bytes(hash, box->size, sizeof(box->size));
    hash = hash_bytes(hash, &box->layout, sizeof(box->layout));
    hash = hash_bytes(hash, &box->style, sizeof(box->style));
    if (parent && (box->flags & UI_BOX_FLAG_FLOATING)) hash = hash_bytes(hash, &parent->layout.padding, sizeof(UI_EDGES));
    if (ui_layout_is_grid(box)) hash = hash_bytes(hash, box->columns, sizeof(UI_SIZE) * box->column_count);
    if (box->style.image_source) {
        u32 len = 0;
        while (box->style.image_source[len]) len++;
        hash = hash_bytes(hash, box->style.image_source, len);
    }
    return hash;
}
//END Hashing

//START CSS
typedef struct CSS_WRITER {
    char* out;
    u32 length;
    u32 capacity;
} CSS_WRITER;

static void css_text(CSS_WRITER* w, const char* text) {
    for (; *text; ++text) {
        if (w->length + 1 >= w->capacity) return;
        w->out[w->length++] = *text;
    }
}

// Up to two decimals, no exponent, no locale.
static void css_number(CSS_WRITER* w, f32 value) {
    char digits[32];
    u32 count = 0;
    b8 negative = value < 0.0f;
    if (negative) value = -value;
    if (value > 1.0e9f) value = 1.0e9f;
    u64 hundredths = (u64)(value * 100.0f + 0.5f);
    u64 whole = hundredths / 100;
    u32 fraction = (u32)(hundredths % 100);
    if (negative && hundredths) digits[count++] = '-';
    char reversed[24];
    u32 reversed_count = 0;
    do {
        reversed[reversed_count++] = (char)('0' + whole % 10);
        whole /= 10;
    } while (whole);
    while (reversed_count) digits[count++] = reversed[--reversed_count];
    if (fraction) {
        digits[count++] = '.';
        digits[count++] = (char)('0' + fraction / 10);
        if (fraction % 10) digits[count++] = (char)('0' + fraction % 10);
    }
    digits[count] = 0;
    css_text(w, digits);
}

static void css_px(CSS_WRITER* w, const char* property, f32 value) {
    css_text(w, property);
    css_text(w, ":");
    css_number(w, value);
    css_text(w, "px;");
}

static void css_rgba(CSS_WRITER* w, Color c) {
    css_text(w, "rgba(");
    css_number(w, (f32)(u32)(c.r * 255.0f + 0.5f));
    css_text(w, ",");
    css_number(w, (f32)(u32)(c.g * 255.0f + 0.5f));
    css_text(w, ",");
    css_number(w, (f32)(u32)(c.b * 255.0f + 0.5f));
    css_text(w, ",");
    css_number(w, c.a);
    css_text(w, ")");
}

static void css_color(CSS_WRITER* w, const char* property, Color c) {
    css_text(w, property);
    css_text(w, ":");
    css_rgba(w, c);
    css_text(w, ";");
}

static void css_gradient(CSS_WRITER* w, const UI_STYLE* s) {
    static const char* const directions[] = {[UI_GRADIENT_DOWN] = "bottom", [UI_GRADIENT_RIGHT] = "right", [UI_GRADIENT_DOWN_RIGHT] = "bottom right"};
    // Without the origin, the gradient would start inside the border and repeat under it.
    css_text(w, "background-origin:border-box;background-image:linear-gradient(to ");
    css_text(w, directions[s->gradient]);
    css_text(w, ",");
    css_rgba(w, s->background);
    css_text(w, ",");
    css_rgba(w, s->background_end);
    css_text(w, ");");
}

static void css_shadow(CSS_WRITER* w, const UI_SHADOW* shadow) {
    const f32 lengths[4] = {shadow->offset.x, shadow->offset.y, shadow->blur > 0.0f ? shadow->blur : 0.0f, shadow->spread};
    css_text(w, "box-shadow:");
    for (u32 i = 0; i < 4; ++i) {
        css_number(w, lengths[i]);
        css_text(w, "px ");
    }
    css_rgba(w, shadow->color);
    css_text(w, ";");
}

static const char* css_align(E_UI_ALIGN align) {
    switch (align) {
        case UI_ALIGN_CENTER: return "center";
        case UI_ALIGN_END: return "flex-end";
        default: return "flex-start";
    }
}

static void css_min_max(CSS_WRITER* w, const UI_SIZE* size, E_UI_AXIS axis) {
    if (size->min > 0.0f) css_px(w, axis == UI_AXIS_X ? "min-width" : "min-height", size->min);
    if (size->max > 0.0f) css_px(w, axis == UI_AXIS_X ? "max-width" : "max-height", size->max);
}

// A FIT box is no bigger than its parent or its columns.
static void css_limit(CSS_WRITER* w, const UI_BOX* box, const UI_BOX* parent, E_UI_AXIS axis) {
    if (!ui_layout_is_limited(box, parent, axis)) return;
    css_text(w, axis == UI_AXIS_X ? "max-width:" : "max-height:");
    if (box->size[axis].max > 0.0f) {
        css_text(w, "min(100%,");
        css_number(w, box->size[axis].max);
        css_text(w, "px);");
    } else {
        css_text(w, "100%;");
    }
}

//START Grid
static void css_grid(CSS_WRITER* w, const UI_BOX* box) {
    b8 repeats = ui_layout_repeats_columns(box);
    css_text(w, "display:grid;grid-template-columns:");
    if (repeats) css_text(w, "repeat(auto-fill,");
    for (u32 i = 0; i < box->column_count; ++i) {
        const UI_SIZE* column = &box->columns[i];
        if (i) css_text(w, " ");
        if (column->kind == UI_SIZE_FIT) {
            css_text(w, "max-content");
            continue;
        }
        if (column->kind == UI_SIZE_GROW) css_text(w, "minmax(");
        f32 size = column->kind == UI_SIZE_FIXED ? column->value : column->min;
        css_number(w, size > 0.0f ? size : 0.0f);
        css_text(w, "px");
        if (column->kind != UI_SIZE_GROW) continue;
        css_text(w, ",");
        css_number(w, column->value > 0.0f ? column->value : 1.0f);
        css_text(w, "fr)");
    }
    css_text(w, repeats ? ");" : ";");
    // Rows are as high as their content, also in a grid that is lower or higher than that.
    css_text(w, "grid-auto-rows:max-content;place-content:start;");
    if (box->layout.gap > 0.0f) css_px(w, "gap", box->layout.gap);
    if (box->layout.line_gap > 0.0f) css_px(w, "row-gap", box->layout.line_gap);
    css_text(w, "justify-items:");
    css_text(w, css_align(box->layout.main_align));
    css_text(w, ";align-items:");
    css_text(w, css_align(box->layout.cross_align));
    css_text(w, ";");
}

static void css_grid_child(CSS_WRITER* w, const UI_BOX* box, const UI_BOX* grid) {
    u32 span = ui_layout_column_span(box, grid);
    if (span == UI_COLUMN_SPAN_ALL) {
        css_text(w, "grid-column:1/-1;");
    } else if (span > 1) {
        css_text(w, "grid-column:span ");
        css_number(w, (f32)span);
        css_text(w, ";");
    }
    const UI_SIZE* x = &box->size[UI_AXIS_X];
    const UI_SIZE* y = &box->size[UI_AXIS_Y];
    if (x->kind == UI_SIZE_FIXED) css_px(w, "width", x->value);
    if (x->kind == UI_SIZE_GROW) css_text(w, "width:100%;");
    css_min_max(w, x, UI_AXIS_X);
    css_limit(w, box, grid, UI_AXIS_X);
    if (y->kind == UI_SIZE_FIXED) css_px(w, "height", y->value);
    if (y->kind == UI_SIZE_GROW) css_text(w, "align-self:stretch;");
    css_min_max(w, y, UI_AXIS_Y);
}
//END Grid

//START Floating boxes
#define FLOAT_CENTER_ROOM 10000.0f

static void css_float_side(CSS_WRITER* w, E_UI_FLOAT_SIDE side, E_UI_AXIS axis, f32 offset) {
    b8 is_x = axis == UI_AXIS_X;
    if (side == UI_FLOAT_CENTER) {
        // Equal margins center it. The room on both sides is for a box that is bigger than its parent.
        css_px(w, is_x ? "left" : "top", offset - FLOAT_CENTER_ROOM);
        css_px(w, is_x ? "right" : "bottom", -offset - FLOAT_CENTER_ROOM);
        css_text(w, is_x ? "margin-left:auto;margin-right:auto;" : "margin-top:auto;margin-bottom:auto;");
        return;
    }
    const char* property = is_x ? "left" : "top";
    if (side == UI_FLOAT_RIGHT) property = is_x ? "right" : "bottom";
    if (is_x && side == UI_FLOAT_START) property = "inset-inline-start";
    if (is_x && side == UI_FLOAT_END) property = "inset-inline-end";
    css_px(w, property, offset);
}

static void css_float(CSS_WRITER* w, const UI_BOX* box, const UI_BOX* parent) {
    b8 in_parent = box->layout.float_anchor == UI_FLOAT_PARENT;
    const E_UI_FLOAT_SIDE sides[2] = {box->layout.float_x, box->layout.float_y};
    css_text(w, in_parent ? "position:absolute;" : "position:fixed;");
    for (u32 a = 0; a < 2; ++a) {
        E_UI_AXIS axis = (E_UI_AXIS)a;
        // ui_dom.js places a box that isn't in its parent: it reads left and top as the offset, and gets the sides with the flags.
        css_float_side(w, in_parent ? sides[a] : UI_FLOAT_LEFT, axis, box->layout.float_offset.elements[a]);
    }
    b8 has_own_width = box->role == UI_ROLE_TEXT_INPUT || box->role == UI_ROLE_SLIDER;
    b8 in_window = !parent;
    for (u32 a = 0; a < 2; ++a) {
        b8 is_x = a == UI_AXIS_X;
        const UI_SIZE* size = &box->size[a];
        if (size->kind == UI_SIZE_FIXED) {
            css_px(w, is_x ? "width" : "height", size->value);
        } else if (size->kind == UI_SIZE_GROW) {
            // 100% is with the parent's padding, which the box doesn't fill.
            const UI_EDGES* p = parent ? &parent->layout.padding : 0;
            f32 padding = !p || !in_parent ? 0.0f : (is_x ? p->left + p->right : p->top + p->bottom);
            css_text(w, is_x ? "width:" : "height:");
            if (padding > 0.0f) {
                css_text(w, "calc(100% - ");
                css_number(w, padding);
                css_text(w, "px);");
            } else {
                css_text(w, "100%;");
            }
        } else if (is_x && !has_own_width && in_parent && (!in_window || sides[a] != UI_FLOAT_LEFT)) {
            css_text(w, "width:max-content;");  // not narrower because it is near a side
        } else if (!is_x && in_parent && sides[a] == UI_FLOAT_CENTER) {
            css_text(w, "height:max-content;");  // or it fills the room
        }
        css_min_max(w, size, (E_UI_AXIS)a);
    }
}
//END Floating boxes

// The table in UISystem.md, section 4.
u32 ui_html_css_build(const UI_BOX* box, const UI_BOX* parent, char* out, u32 capacity) {
    if (!out || capacity == 0) return 0;
    CSS_WRITER w = {out, 0, capacity};
    b8 text_leaf = box->first_child == UI_INDEX_NONE && box->text_length > 0;
    b8 text_input = box->role == UI_ROLE_TEXT_INPUT;

    if (text_input && (box->flags & UI_BOX_FLAG_MULTILINE)) {
        css_text(&w, "display:block;min-width:0;resize:none;white-space:pre-wrap;overflow-wrap:break-word;");
        if (box->size[UI_AXIS_X].kind == UI_SIZE_FIT) css_text(&w, "width:10em;");
    } else if (text_input) {
        // An <input>: as wide as 10em unless sized, like the RENDERED layout (ui_layout.c).
        css_text(&w, "display:block;min-width:0;");
        if (box->size[UI_AXIS_X].kind == UI_SIZE_FIT) css_text(&w, box->value.kind == UI_VALUE_RANGE ? "width:5em;" : "width:10em;");
    } else if (box->role == UI_ROLE_SLIDER) {
        css_text(&w, "display:block;min-width:0;");
        if (box->size[UI_AXIS_X].kind == UI_SIZE_FIT) css_text(&w, "width:160px;");
    } else if (box->role == UI_ROLE_CHECKBOX) {
        css_text(&w, "display:flex;flex-direction:row;align-items:center;");
        css_px(&w, "gap", ui_checkbox_gap(box));
        if (box->value.mark_size) css_px(&w, "--ui-mark", (f32)box->value.mark_size);
    } else if (text_leaf) {
        css_text(&w, "display:block;white-space:pre-wrap;");
    } else if (ui_layout_is_grid(box)) {
        css_grid(&w, box);
    } else {
        css_text(&w, box->layout.axis == UI_AXIS_X ? "display:flex;flex-direction:row;" : "display:flex;flex-direction:column;");
        if (box->layout.gap > 0.0f) css_px(&w, "gap", box->layout.gap);
        if (ui_layout_wraps(box)) {
            css_text(&w, "flex-wrap:wrap;align-content:flex-start;");
            if (box->layout.line_gap > 0.0f) css_px(&w, "row-gap", box->layout.line_gap);
        }
        css_text(&w, "justify-content:");
        css_text(&w, css_align(box->layout.main_align));
        css_text(&w, ";align-items:");
        css_text(&w, css_align(box->layout.cross_align));
        css_text(&w, ";");
    }
    const UI_EDGES* p = &box->layout.padding;
    if (p->left > 0.0f || p->top > 0.0f || p->right > 0.0f || p->bottom > 0.0f) {
        css_text(&w, "padding:");
        css_number(&w, p->top);
        css_text(&w, "px ");
        css_number(&w, p->right);
        css_text(&w, "px ");
        css_number(&w, p->bottom);
        css_text(&w, "px ");
        css_number(&w, p->left);
        css_text(&w, "px;");
    }
    if (box->layout.direction == UI_DIRECTION_LTR) css_text(&w, "direction:ltr;");
    if (box->layout.direction == UI_DIRECTION_RTL) css_text(&w, "direction:rtl;");

    if (box->flags & UI_BOX_FLAG_FLOATING) {
        // position:absolute from the parent's top-left corner with explicit z-index tiers:
        // non-clickable custom layer (1) < floating nodes (10) < panels (50) < windows (51 and up, by rank)
        // < popups (200) < modals (300) < topmost (400).
        if (box->flags & UI_BOX_FLAG_TOPMOST) {
            css_text(&w, "z-index:400;");
        } else if (box->flags & UI_BOX_FLAG_MODAL) {
            css_text(&w, "z-index:300;");
        } else if (box->flags & UI_BOX_FLAG_POPUP) {
            css_text(&w, "z-index:200;");
        } else if (box->role == UI_ROLE_CUSTOM && !(box->flags & UI_BOX_FLAG_CLICKABLE)) {
            css_text(&w, "z-index:1;pointer-events:none;");
        } else if (box->role == UI_ROLE_TEXT) {
            css_text(&w, "z-index:10;");
        } else {
            css_text(&w, "z-index:");
            css_number(&w, 50.0f + (f32)box->layout.float_rank);
            css_text(&w, ";");
        }
        css_float(&w, box, parent);
    } else if (parent && ui_layout_is_grid(parent)) {
        css_grid_child(&w, box, parent);
    } else {
        E_UI_AXIS main = parent ? parent->layout.axis : UI_AXIS_Y;  // the UI root is a column
        E_UI_AXIS cross = main == UI_AXIS_X ? UI_AXIS_Y : UI_AXIS_X;
        const UI_SIZE* main_size = &box->size[main];
        switch (main_size->kind) {
            case UI_SIZE_FIXED:
                // Not as flex-basis: browsers ignore that when they measure a FIT parent.
                css_text(&w, "flex:0 0 auto;");
                css_px(&w, main == UI_AXIS_X ? "width" : "height", main_size->value);
                break;
            case UI_SIZE_GROW:
                if (parent && parent->size[main].kind == UI_SIZE_FIT) {  // as in the engine's grow_line
                    css_text(&w, "flex:0 0 auto;");
                    break;
                }
                css_text(&w, "flex:");
                css_number(&w, main_size->value > 0.0f ? main_size->value : 1.0f);
                css_text(&w, " 1 0px;");
                if (main_size->min <= 0.0f) css_text(&w, main == UI_AXIS_X ? "min-width:0;" : "min-height:0;");
                break;
            default:
                css_text(&w, ui_layout_can_shrink(box, parent, main) ? "flex:0 1 auto;" : "flex:0 0 auto;");
                break;
        }
        css_min_max(&w, main_size, main);

        const UI_SIZE* cross_size = &box->size[cross];
        if (cross_size->kind == UI_SIZE_FIXED) css_px(&w, cross == UI_AXIS_X ? "width" : "height", cross_size->value);
        if (cross_size->kind == UI_SIZE_GROW) {
            // A stretched element that stops at its min or max width is always at the start; one with a width follows align-items.
            css_text(&w, cross == UI_AXIS_X && (cross_size->min > 0.0f || cross_size->max > 0.0f) ? "width:100%;" : "align-self:stretch;");
            if (cross_size->min <= 0.0f) css_text(&w, cross == UI_AXIS_X ? "min-width:0;" : "min-height:0;");
        }
        if (cross_size->kind == UI_SIZE_FIT && cross == UI_AXIS_X && parent && (parent->flags & UI_BOX_FLAG_SCROLL_X)) css_text(&w, "width:max-content;");
        css_min_max(&w, cross_size, cross);
        css_limit(&w, box, parent, cross);
    }
    if (box->flags & UI_BOX_FLAG_PASS_THROUGH) css_text(&w, "pointer-events:none;");
    else if (parent && (parent->flags & UI_BOX_FLAG_PASS_THROUGH)) css_text(&w, "pointer-events:auto;");

    if (box->flags & (UI_BOX_FLAG_CLIP | UI_BOX_FLAG_SCROLL_X | UI_BOX_FLAG_SCROLL_Y)) {
        css_text(&w, "min-width:0;min-height:0;");
    }
    if (box->flags & UI_BOX_FLAG_CLIP) css_text(&w, "overflow:hidden;");
    if (box->flags & UI_BOX_FLAG_SCROLL_X) css_text(&w, "overflow-x:auto;");
    if (box->flags & UI_BOX_FLAG_SCROLL_Y) css_text(&w, "overflow-y:auto;");

    const UI_STYLE* s = &box->style;
    if (box->flags & UI_BOX_FLAG_DRAGGABLE) css_text(&w, "cursor:move;user-select:none;-webkit-user-select:none;");
    static const char* const cursors[] = {0, "default", "text", "pointer", "ew-resize", "ns-resize", "move", "crosshair", "not-allowed", "nwse-resize", "nesw-resize"};
    if (s->cursor > UI_CURSOR_DEFAULT && s->cursor < UI_CURSOR_COUNT) {
        css_text(&w, "cursor:");
        css_text(&w, cursors[s->cursor]);
        css_text(&w, ";");
    }
    b8 checkbox = box->role == UI_ROLE_CHECKBOX;  // its colors are for the tick square, which ui_dom.js draws
    if (ui_box_has_gradient(box)) css_gradient(&w, s);
    else if (s->background.a > 0.0f && !checkbox) css_color(&w, "background-color", s->background);
    if (ui_box_has_shadow(box)) css_shadow(&w, &s->shadow);
    if (s->image_source && s->image_source[0] &&
        (s->nine_slice.left > 0.0f || s->nine_slice.top > 0.0f || s->nine_slice.right > 0.0f || s->nine_slice.bottom > 0.0f)) {
        css_text(&w, "border-style:solid;border-image-source:url(\"");
        css_text(&w, s->image_source);
        css_text(&w, "\");border-image-slice:");
        css_number(&w, s->nine_slice.top); css_text(&w, " ");
        css_number(&w, s->nine_slice.right); css_text(&w, " ");
        css_number(&w, s->nine_slice.bottom); css_text(&w, " ");
        css_number(&w, s->nine_slice.left); css_text(&w, " fill;border-image-width:");
        css_number(&w, s->nine_slice.top); css_text(&w, "px ");
        css_number(&w, s->nine_slice.right); css_text(&w, "px ");
        css_number(&w, s->nine_slice.bottom); css_text(&w, "px ");
        css_number(&w, s->nine_slice.left); css_text(&w, "px;border-image-repeat:stretch;");
    } else if (s->border_width > 0.0f && !checkbox) {
        css_px(&w, "border-width", s->border_width);
        css_text(&w, "border-style:solid;");
        css_color(&w, "border-color", s->border_color);
    }
    if (s->corner_radius > 0.0f && !checkbox) css_px(&w, "border-radius", s->corner_radius);
    if (s->text_color.a > 0.0f) css_color(&w, "color", s->text_color);
    if (s->font_size > 0.0f) css_px(&w, "font-size", s->font_size);
    if (s->text_align == UI_TEXT_ALIGN_CENTER) css_text(&w, "text-align:center;");
    if (s->text_align == UI_TEXT_ALIGN_END) css_text(&w, "text-align:end;");
    if (s->text_max_lines == 1 && !text_input) {
        css_text(&w, "display:block;overflow:hidden;white-space:nowrap;text-overflow:ellipsis;");  // a clamped line would end at a word
    } else if (s->text_max_lines > 0 && !text_input) {
        css_text(&w, "display:-webkit-box;-webkit-box-orient:vertical;overflow:hidden;overflow-wrap:anywhere;-webkit-line-clamp:");
        css_number(&w, (f32)s->text_max_lines);
        css_text(&w, ";");
    }

    out[w.length] = 0;
    return w.length;
}
//END CSS

//START Commands
static b8 commands_reserve(UI_HTML_STATE* state, u32 bytes) {
    if (state->command_size + bytes <= state->command_capacity) return true;
    u32 capacity = state->command_capacity ? state->command_capacity : UI_HTML_START_COMMAND_CAPACITY;
    while (capacity < state->command_size + bytes) capacity *= 2;
    u8* commands = yallocate_aligned(capacity, 16, MEMORY_TAG_UI);
    if (!commands) return false;
    if (state->commands) {
        ycopy_memory(commands, state->commands, state->command_size);
        yfree(state->commands);
    }
    state->commands = commands;
    state->command_capacity = capacity;
    return true;
}

static void command_words(UI_HTML_STATE* state, const u32* words, u32 count) {
    if (!commands_reserve(state, count * 4)) return;
    ycopy_memory(state->commands + state->command_size, words, count * 4);
    state->command_size += count * 4;
}

static void command_string(UI_HTML_STATE* state, E_UI_HTML_OP op, u32 handle, const char* text, u32 length) {
    u32 padded = (length + 3) & ~3u;
    if (!commands_reserve(state, 12 + padded)) return;
    u32 header[3] = {op, handle, length};
    command_words(state, header, 3);
    ycopy_memory(state->commands + state->command_size, text, length);
    yzero_memory(state->commands + state->command_size + length, padded - length);
    state->command_size += padded;
}
//END Commands

//START Diff
b8 ui_html_create(u32 box_capacity, UI_HTML_STATE* out_state) {
    if (!out_state) return false;
    yzero_memory(out_state, sizeof(UI_HTML_STATE));
    out_state->node_capacity = box_capacity;
    u64 size = sizeof(UI_HTML_NODE) * box_capacity;
    out_state->nodes = yallocate_aligned(size, 16, MEMORY_TAG_UI);
    if (!out_state->nodes) return false;
    yzero_memory(out_state->nodes, size);
    return commands_reserve(out_state, UI_HTML_START_COMMAND_CAPACITY);
}

void ui_html_destroy(UI_HTML_STATE* state) {
    if (!state) return;
    if (state->nodes) yfree(state->nodes);
    if (state->commands) yfree(state->commands);
    yzero_memory(state, sizeof(UI_HTML_STATE));
}

static void node_remove(UI_HTML_STATE* state, u32 handle) {
    u32 words[2] = {UI_HTML_OP_REMOVE, handle};
    command_words(state, words, 2);
    yzero_memory(&state->nodes[handle], sizeof(UI_HTML_NODE));
}

static void css_font_family(CSS_WRITER* w, const UI_HTML_STATE* state, u32 font) {
    const char* family = font && state->fonts ? ui_fonts_web_family(state->fonts, font) : 0;
    if (!family) return;
    css_text(w, "font-family:");
    css_text(w, family);
    css_text(w, ",var(--ui-font);");
}

static void runs_diff(UI_HTML_STATE* state, const UI_BOX* box, UI_HTML_NODE* node, u32 index) {
    u64 hash = box->run_count ? hash_bytes(node->text_hash, box->runs, sizeof(UI_TEXT_RUN) * box->run_count) : 0;
    if (hash == node->runs_hash) return;
    node->runs_hash = hash;
    u32 header[3] = {UI_HTML_OP_SET_RUNS, index, box->run_count};
    command_words(state, header, 3);
    for (u32 i = 0; i < box->run_count; ++i) {
        const UI_TEXT_RUN* run = &box->runs[i];
        char css[256];
        CSS_WRITER w = {css, 0, sizeof(css)};
        if (run->color.a > 0.0f) css_color(&w, "color", run->color);
        if (run->font_size > 0.0f) css_px(&w, "font-size", run->font_size);
        css_font_family(&w, state, run->font);
        b8 under = (run->flags & UI_TEXT_RUN_FLAG_UNDERLINE) != 0, through = (run->flags & UI_TEXT_RUN_FLAG_STRIKETHROUGH) != 0;
        if (under || through) {
            css_text(&w, "text-decoration:");
            if (under) css_text(&w, "underline ");
            if (through) css_text(&w, "line-through");
            css_text(&w, ";");
        }
        u32 link = run->link;
        u32 place[2] = {run->start, run->end};
        command_words(state, place, 2);
        command_words(state, &link, 1);
        command_words(state, &w.length, 1);
        u32 padded = (w.length + 3) & ~3u;
        yzero_memory(css + w.length, padded - w.length);
        command_words(state, (const u32*)css, padded / 4);
    }
}

//START Accessibility
static void aria_diff(UI_HTML_STATE* state, const UI_CONTEXT* context, u32 index) {
    const UI_BOX* box = &context->boxes[index];
    UI_HTML_NODE* node = &state->nodes[index];
    UI_ACCESS_NAME name = ui_access_name_get(context, index, node->previous);
    u32 words[6] = {UI_HTML_OP_SET_ARIA, index, (u32)box->aria, box->aria_state, box->aria_index, box->aria_count};
    u64 hash = 0;
    if (words[2] || words[3] || name.length) hash = hash_bytes(hash_bytes(HASH_START, &words[2], 4 * sizeof(u32)), name.text, name.length);
    if (hash == node->aria_hash) return;
    node->aria_hash = hash;
    command_words(state, words, 6);
    command_words(state, &name.length, 1);
    u32 padded = (name.length + 3) & ~3u;
    if (!padded || !commands_reserve(state, padded)) return;
    yzero_memory(state->commands + state->command_size + padded - 4, 4);
    ycopy_memory(state->commands + state->command_size, name.text, name.length);
    state->command_size += padded;
}
//END Accessibility

//START Theme
static void theme_send(UI_HTML_STATE* state, u32 handle, const UI_THEME* t) {
    char vars[UI_HTML_CSS_CAPACITY];
    CSS_WRITER w = {vars, 0, sizeof(vars)};
    css_color(&w, "--ui-panel-bg", t->panel_background);
    css_color(&w, "--ui-panel-border", t->panel_border);
    css_color(&w, "--ui-text", t->text);
    css_color(&w, "--ui-text-muted", t->text_muted);
    css_color(&w, "--ui-accent", t->accent);
    css_color(&w, "--ui-accent-hot", t->accent_hot);
    css_color(&w, "--ui-accent-active", t->accent_active);
    css_color(&w, "--ui-focus-ring", t->focus_ring);
    css_color(&w, "--ui-tooltip-bg", t->tooltip_bg);
    css_color(&w, "--ui-scrollbar-track", t->scrollbar_track);
    css_color(&w, "--ui-scrollbar-thumb", t->scrollbar_thumb);
    css_px(&w, "--ui-radius", t->corner_radius);
    // What the browser draws by itself, such as an empty checkbox and a slider's track.
    b8 is_dark = t->text.r + t->text.g + t->text.b > 1.5f;
    css_text(&w, is_dark ? "--ui-color-scheme:dark;" : "--ui-color-scheme:light;");
    command_string(state, UI_HTML_OP_SET_THEME, handle, vars, w.length);
}

// Only where a theme starts: the elements inside inherit its variables, also popups in the browser's top layer.
static void theme_diff(UI_HTML_STATE* state, const UI_BOX* box, const UI_BOX* parent, UI_HTML_NODE* node, u32 index) {
    u64 hash = 0;
    const UI_THEME* theme = box->theme ? box->theme : ui_theme_get();
    if (box->theme != (parent ? parent->theme : 0)) hash = hash_bytes(HASH_START, theme, sizeof(UI_THEME));
    if (hash == node->theme_hash) return;
    node->theme_hash = hash;
    if (hash) theme_send(state, index, theme);
    else command_string(state, UI_HTML_OP_SET_THEME, index, "", 0);
}
//END Theme

// Tree order, so a box's parent and previous sibling are in place before it is inserted.
// parent_opacity: of all boxes it is in, multiplied.
static void diff_visit(UI_HTML_STATE* state, const UI_CONTEXT* context, u32 index, u32 parent_handle, u32 previous_handle, f32 parent_opacity) {
    const UI_BOX* box = &context->boxes[index];
    UI_HTML_NODE* node = &state->nodes[index];

    if (node->live && node->id != box->id) node_remove(state, index);  // the index was reused
    if (!node->live) {
        u32 kind = (u32)box->role;
        if (box->role == UI_ROLE_TEXT_INPUT && (box->flags & UI_BOX_FLAG_MULTILINE)) kind |= UI_HTML_CREATE_MULTILINE;
        if (box->role == UI_ROLE_TEXT_INPUT && box->value.kind == UI_VALUE_RANGE) kind |= UI_HTML_CREATE_NUMBER;
        u32 words[3] = {UI_HTML_OP_CREATE, index, kind};
        command_words(state, words, 3);
        node->live = true;
        node->id = box->id;
        node->parent = node->previous = 0xFFFFFFFFu;  // forces the insert below
        node->style_hash = 0;
        node->text_hash = HASH_START;  // a new element has no text
        node->tooltip_hash = HASH_START;
        node->image_hash = HASH_START;
        node->paint_hash = 0;
        node->value_hash = 0;
        node->runs_hash = 0;
        node->aria_hash = 0;
        node->theme_hash = 0;
        node->flags = 0xFFFFFFFFu;
    }
    node->seen_frame = state->frame;

    if (node->parent != parent_handle || node->previous != previous_handle) {
        u32 words[4] = {UI_HTML_OP_INSERT, index, parent_handle, previous_handle};
        command_words(state, words, 4);
        node->parent = parent_handle;
        node->previous = previous_handle;
    }

    const UI_BOX* parent = parent_handle ? &context->boxes[parent_handle] : 0;
    theme_diff(state, box, parent, node, index);
    // Elements in the browser's top layer don't fade with the ones they are in.
    b8 in_top_layer = (box->flags & UI_BOX_FLAG_FLOATING) && box->layout.float_anchor != UI_FLOAT_PARENT;
    const f32 opacity = parent_opacity * (1.0f - box->style.transparency);
    const f32 css_opacity = in_top_layer ? opacity : 1.0f - box->style.transparency;
    u64 style_hash = hash_bytes(style_inputs_hash(box, parent), &css_opacity, sizeof(css_opacity));
    // The page itself stays left-to-right, so what is directly in it gets the program's direction.
    const b8 gets_rtl = !parent && box->layout.direction == UI_DIRECTION_INHERIT && context->boxes[context->html_root].layout.direction == UI_DIRECTION_RTL;
    if (gets_rtl) style_hash = hash_bytes(style_hash, &gets_rtl, sizeof(gets_rtl));
    if (style_hash != node->style_hash) {
        char css[UI_HTML_CSS_CAPACITY];
        CSS_WRITER w = {css, ui_html_css_build(box, parent, css, sizeof(css)), sizeof(css)};
        css_font_family(&w, state, box->style.font);
        if (css_opacity < 1.0f) {
            css_text(&w, "opacity:");
            css_number(&w, css_opacity);
            css_text(&w, ";");
        }
        if (gets_rtl) {
            css_text(&w, "direction:rtl;");
            if (!(box->flags & UI_BOX_FLAG_FLOATING) && box->size[UI_AXIS_X].kind != UI_SIZE_GROW) css_text(&w, "align-self:flex-end;");
        }
        u32 length = w.length;
        command_string(state, UI_HTML_OP_SET_STYLE, index, css, length);
        node->style_hash = style_hash;
    }

    u64 text_hash = box->text_length ? hash_bytes(HASH_START, box->text, box->text_length) ^ box->text_length : HASH_START;
    if (text_hash != node->text_hash) {
        command_string(state, UI_HTML_OP_SET_TEXT, index, box->text ? box->text : "", box->text_length);
        node->text_hash = text_hash;
    }

    if (box->role == UI_ROLE_TEXT) runs_diff(state, box, node, index);

    u32 tooltip_len = 0;
    if (box->tooltip) {
        while (box->tooltip[tooltip_len]) tooltip_len++;
    }
    u64 tooltip_hash = tooltip_len ? hash_bytes(HASH_START, box->tooltip, tooltip_len) ^ tooltip_len : HASH_START;
    if (tooltip_hash != node->tooltip_hash) {
        command_string(state, UI_HTML_OP_SET_TOOLTIP, index, box->tooltip ? box->tooltip : "", tooltip_len);
        node->tooltip_hash = tooltip_hash;
    }

    aria_diff(state, context, index);

    if (box->role == UI_ROLE_IMAGE) {
        u32 img_len = 0;
        if (box->style.image_source) {
            while (box->style.image_source[img_len]) img_len++;
        }
        u64 img_hash = img_len ? hash_bytes(HASH_START, box->style.image_source, img_len) ^ img_len : HASH_START;
        if (img_hash != node->image_hash) {
            command_string(state, UI_HTML_OP_SET_IMAGE, index, box->style.image_source ? box->style.image_source : "", img_len);
            node->image_hash = img_hash;
        }
    }

    if (box->role == UI_ROLE_CUSTOM && box->paint) {
        if (box->paint->hash != node->paint_hash) {
            u32 cmd_bytes = box->paint->count * (u32)sizeof(UI_PAINT_CMD);
            u32 text_bytes = box->paint->text_length;
            u32 padded_text = (text_bytes + 3) & ~3u;
            if (commands_reserve(state, 16 + cmd_bytes + padded_text)) {
                u32 header[4] = {UI_HTML_OP_SET_PAINT, index, box->paint->count, text_bytes};
                command_words(state, header, 4);
                if (cmd_bytes) {
                    ycopy_memory(state->commands + state->command_size, box->paint->cmds, cmd_bytes);
                    state->command_size += cmd_bytes;
                }
                if (text_bytes) {
                    ycopy_memory(state->commands + state->command_size, box->paint->text, text_bytes);
                    yzero_memory(state->commands + state->command_size + text_bytes, padded_text - text_bytes);
                    state->command_size += padded_text;
                }
            }
            node->paint_hash = box->paint->hash;
        }
    }

    u32 flags = box->flags & (UI_BOX_FLAG_DISABLED | UI_BOX_FLAG_FOCUSABLE | UI_BOX_FLAG_DRAGGABLE | UI_BOX_FLAG_MODAL | UI_BOX_FLAG_POPUP | UI_BOX_FLAG_CONTEXT_MENU | UI_BOX_FLAG_READ_ONLY | UI_BOX_FLAG_WINDOW);
    if (box->flags & UI_BOX_FLAG_FLOATING) {
        flags |= (u32)box->layout.float_anchor << UI_HTML_FLAGS_ANCHOR_SHIFT;
        flags |= (u32)box->layout.float_x << UI_HTML_FLAGS_FLOAT_X_SHIFT | (u32)box->layout.float_y << UI_HTML_FLAGS_FLOAT_Y_SHIFT;
    }
    if (box->flags & UI_BOX_FLAG_TABS) flags |= UI_HTML_FLAG_TABS;
    if (box->flags & UI_BOX_FLAG_ZOOM) flags |= UI_HTML_FLAG_ZOOM;
    if (box->id == context->tool_id) flags |= UI_HTML_FLAG_TOOL;
    if (box->flags & UI_BOX_FLAG_DRAG_SOURCE) flags |= UI_HTML_FLAG_SOURCE;
    if (box->id == context->files_over_id && box->id != UI_ID_NONE) flags |= UI_HTML_FLAG_FILES_OVER;
    if (flags != node->flags) {
        u32 words[3] = {UI_HTML_OP_SET_FLAGS, index, flags};
        command_words(state, words, 3);
        node->flags = flags;
    }

    if (box->value.kind == UI_VALUE_CHECKED) {
        u32 checked = box->value.checked ? 1u : 0u;
        u64 vh = hash_bytes(HASH_START, &checked, sizeof(checked)) ^ 1u;
        if (vh != node->value_hash) {
            u32 words[3] = {UI_HTML_OP_SET_CHECKED, index, checked};
            command_words(state, words, 3);
            node->value_hash = vh;
        }
    } else if (box->value.kind == UI_VALUE_RANGE) {
        f32 range[4] = {box->value.value, box->value.min, box->value.max, box->value.step};
        u64 vh = hash_bytes(HASH_START, range, sizeof(range)) ^ 2u;
        if (vh != node->value_hash) {
            u32 words[6];
            words[0] = UI_HTML_OP_SET_RANGE;
            words[1] = index;
            ycopy_memory(&words[2], range, sizeof(range));
            command_words(state, words, 6);
            node->value_hash = vh;
        }
    }

    u32 previous = 0;
    for (u32 c = box->first_child; c != UI_INDEX_NONE; c = context->boxes[c].next_sibling) {
        diff_visit(state, context, c, index, previous, opacity);
        previous = c;
    }

    // After the children: an element that is still empty can't be scrolled.
    if (box->scroll_set_by_app) {
        f32 scroll[2] = {box->scroll[0], box->scroll[1]};
        u32 words[4];
        words[0] = UI_HTML_OP_SET_SCROLL;
        words[1] = index;
        ycopy_memory(&words[2], scroll, sizeof(scroll));
        command_words(state, words, 4);
    }
}

u32 ui_html_diff(UI_HTML_STATE* state, const UI_CONTEXT* context) {
    if (!state || !state->nodes || !context) return 0;
    state->command_size = 0;
    state->frame++;
    if (state->frame == 0) state->frame = 1;  // 0 means never seen

    u32 count = context->box_capacity < state->node_capacity ? context->box_capacity : state->node_capacity;

    u32 theme_version = ui_theme_version_get();
    if (state->theme_version != theme_version) {
        theme_send(state, 0, ui_theme_get());
        state->theme_version = theme_version;
    }

    if (context->html_root && context->html_root < count) {
        // The HTML root is the page's UI root element (handle 0); its children are the panels.
        const UI_BOX* root = &context->boxes[context->html_root];
        u32 previous = 0;
        for (u32 c = root->first_child; c != UI_INDEX_NONE; c = context->boxes[c].next_sibling) {
            diff_visit(state, context, c, 0, previous, 1.0f);
            previous = c;
        }
    }

    u32 focus = context->html_focus_id != UI_ID_NONE ? (u32)(ui_box_from_id(context->html_focus_id) - context->boxes) : 0;
    if (ui_box_from_id(context->html_focus_id) && focus < count && state->nodes[focus].live) {
        u32 words[2] = {UI_HTML_OP_FOCUS, focus};
        command_words(state, words, 2);
    }

    // Elements whose boxes were pruned or left the HTML tree.
    for (u32 i = 1; i < count; ++i) {
        if (state->nodes[i].live && state->nodes[i].seen_frame != state->frame) node_remove(state, i);
    }

    if (state->inspect || state->inspect_sent) {
        const UI_BOX* box = state->inspect ? ui_box_from_id(state->inspect_id) : 0;
        const u32 index = box ? (u32)(box - context->boxes) : 0;
        const u32 handle = index < count && state->nodes[index].live ? index : 0;
        if (state->inspect != state->inspect_sent || handle != state->inspect_sent_handle) {
            u32 words[3] = {UI_HTML_OP_INSPECT, handle, (u32)state->inspect};
            command_words(state, words, 3);
            state->inspect_sent = state->inspect;
            state->inspect_sent_handle = handle;
        }
    }
    return state->command_size;
}

UI_ID ui_html_handle_id(const UI_HTML_STATE* state, u32 handle) {
    if (!state || handle == 0 || handle >= state->node_capacity || !state->nodes[handle].live) return UI_ID_NONE;
    return state->nodes[handle].id;
}

void ui_html_events_apply(const UI_HTML_STATE* state, u32* buffer) {
    if (!state || !buffer) return;
    u32 used = buffer[0] < buffer[1] ? buffer[0] : buffer[1];
    const u32* records = buffer + UI_HTML_EVENT_HEADER_WORDS;
    for (u32 i = 0; i + 3 <= used;) {
        u32 type = records[i], handle = records[i + 1], length = records[i + 2];
        u32 words = 3 + ((length + 3) >> 2);
        if (i + words > used) break;  // cut short: ignore the rest
        const char* text = (const char*)&records[i + 3];
        // Handles are checked against the boxes they were made for, so an event from an element
        // that is already gone does nothing.
        if (type == UI_HTML_EVENT_OUTSIDE_CLICK) {
            ui_event_outside_click();
            i += words;
            continue;
        }
        if (type == UI_HTML_EVENT_HOVER || type == UI_HTML_EVENT_POPUP_CANCEL) {
            if (type == UI_HTML_EVENT_HOVER) ui_event_hover(ui_html_handle_id(state, handle));
            else ui_event_popup_cancel();
            i += words;
            continue;
        }
        if (type == UI_HTML_EVENT_INSPECT) {
            ui_event_tool_pointer(ui_html_handle_id(state, handle), length >= 4 && records[i + 3] != 0);
            i += words;
            continue;
        }
        if (type == UI_HTML_EVENT_FILES) {
            if (length >= 4) ui_event_files(ui_html_handle_id(state, handle), records[i + 3] != 0);
            i += words;
            continue;
        }
        if (type == UI_HTML_EVENT_SOURCE) {
            if (length >= 12) {
                Vector2 point = {0};
                ycopy_memory(&point, text, 8);
                ui_event_source((E_UI_SOURCE_EVENT)records[i + 5], ui_html_handle_id(state, handle), point);
            }
            i += words;
            continue;
        }
        if (type == UI_HTML_EVENT_WHEEL) {
            if (length >= 4) {
                f32 delta = 0.0f;
                ycopy_memory(&delta, text, sizeof(f32));
                ui_event_wheel(delta);
            }
            i += words;
            continue;
        }
        UI_ID id = ui_html_handle_id(state, handle);
        if (id != UI_ID_NONE) {
            switch (type) {
                case UI_HTML_EVENT_CLICK: ui_event_click(id); break;
                case UI_HTML_EVENT_FOCUS: ui_focus_set(id); break;
                case UI_HTML_EVENT_ZOOM_OVER: ui_event_zoom_over(id); break;
                case UI_HTML_EVENT_PRESS:
                    if (length >= 12) {
                        Vector2 point = {0};
                        ycopy_memory(&point, text, 8);
                        ui_event_press(id, point, records[i + 5] != 0);
                    }
                    break;
                case UI_HTML_EVENT_RELEASE: ui_event_release(id, length >= 4 && records[i + 3] != 0); break;
                case UI_HTML_EVENT_KEY:
                    if (length >= 4) ui_event_box_key(id, (E_UI_KEY)records[i + 3]);
                    break;
                case UI_HTML_EVENT_EXTRA_CLICK:
                    if (length >= 4 && records[i + 3] <= UI_EXTRA_CLICK_DOUBLE) ui_event_extra_click(id, (E_UI_EXTRA_CLICK)records[i + 3]);
                    break;
                case UI_HTML_EVENT_CONTEXT_MENU:
                    if (length >= 8) {
                        Vector2 point = {0};
                        ycopy_memory(&point, text, 8);
                        ui_event_context_menu(id, point);
                    }
                    break;
                case UI_HTML_EVENT_BLUR:
                    if (ui_focus_get() == id) ui_focus_set(UI_ID_NONE);
                    break;
                case UI_HTML_EVENT_TEXT_CHANGED:
                    // Focus comes first, but a script may change an unfocused input: take it.
                    if (ui_focus_get() != id) ui_focus_set(id);
                    ui_event_text_replace(text, length);
                    break;
                case UI_HTML_EVENT_SUBMIT:
                    if (ui_focus_get() == id) ui_event_key(UI_KEY_ENTER, UI_MODIFIER_SHORTCUT);  // not a newline in a text area
                    break;
                case UI_HTML_EVENT_VALUE_CHANGED:
                    if (length >= 4) {
                        f32 value = 0.0f;
                        ycopy_memory(&value, text, sizeof(f32));
                        ui_event_value(id, value);
                        if (length >= 8 && records[i + 4]) ui_event_touch(id);
                    }
                    break;
                case UI_HTML_EVENT_STEP:
                    if (length >= 4 && ui_focus_get() == id) {
                        f32 step = 0.0f;
                        ycopy_memory(&step, text, sizeof(f32));
                        ui_event_key(step > 0.0f ? UI_KEY_UP : UI_KEY_DOWN, 0);
                    }
                    break;
                case UI_HTML_EVENT_SCROLL:
                    if (length >= 8) {
                        f32 scroll[2] = {0.0f, 0.0f};
                        ycopy_memory(scroll, text, sizeof(scroll));
                        ui_event_scroll(id, scroll[0], scroll[1]);
                    }
                    break;
                case UI_HTML_EVENT_OUTSIDE_CLICK:
                    ui_event_outside_click();
                    break;
                case UI_HTML_EVENT_DRAG:
                    if (length >= 8) {
                        f32 delta[2] = {0.0f, 0.0f};
                        ycopy_memory(delta, text, sizeof(delta));
                        ui_event_drag(id, delta[0], delta[1]);
                        if (length >= 12 && records[i + 5]) ui_event_touch(id);
                    }
                    break;
                case UI_HTML_EVENT_POINTER:
                    if (length >= 16) {
                        f32 xy[2] = {0.0f, 0.0f};
                        u32 bp[2] = {0, 0};
                        ycopy_memory(xy, text, 8);
                        ycopy_memory(bp, text + 8, 8);
                        ui_event_pointer(id, xy[0], xy[1], bp[0], bp[1]);
                    }
                    break;
                case UI_HTML_EVENT_RECT:
                    if (length >= 16) {
                        UI_RECT rect = {0};
                        ycopy_memory(&rect, text, sizeof(UI_RECT));
                        ui_event_rect(id, rect);
                    }
                    break;
                default: break;
            }
        }
        i += words;
    }
    buffer[0] = 0;
}
//END Diff
