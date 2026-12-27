#include "ui_inspector.h"

#include "ui_widgets_internal.h"

#include "core/ymemory.h"

#include <stdarg.h>
#include <stdio.h>

#define OUTLINE_KEY "##ui_inspector_outline"
#define WINDOW_KEY "##ui_inspector"
#define PICK_AGAIN_DISTANCE 4.0f  // a press this close to the last one takes the box below
#define PUSHED_NUMBERS 4096       // tried to find the number that a box was pushed with
#define REDRAW_SECONDS 0.1f       // so that the values are those of now, also when nothing else moves
#define REVEAL_FRAMES 4           // a page says where it scrolled to a frame later, and may still have had fewer rows then
#define TREE_ROW_HEIGHT 20.0f
#define TREE_INDENT 10.0f
#define TREE_MAX_INDENT 14        // or no room would be left for the names
#define TREE_NAME_BYTES 48
#define LINE_BYTES 256
#define PATH_BYTES 512

//START State
typedef struct TARGET {
    UI_CONTEXT* context;  // 0: none
    UI_ID id;
} TARGET;

typedef struct SEEN_CONTEXT {
    UI_CONTEXT* context;
    const char* name;
    u32 number;  // stays the same as long as it is there
} SEEN_CONTEXT;

typedef enum E_PUSHED {
    PUSHED_NOTHING = 0,
    PUSHED_NUMBER,
    PUSHED_OTHER
} E_PUSHED;

struct UI_INSPECTOR {
    UI_MEMORY* memory;
    SEEN_CONTEXT contexts[UI_INSPECTOR_MAX_CONTEXTS];
    u32 context_count;
    u32 context_number;
    b8 is_picking;
    b8 is_held;          // hovering doesn't change the target
    TARGET target;       // what the window shows
    TARGET pointed;      // the one of the tree's row under the pointer: outlined instead
    UI_CONTEXT* pressed_context;
    Vector2 pressed_point;
    TARGET open[UI_INSPECTOR_MAX_OPEN];  // in the tree, the oldest first
    u32 open_count;
    u32 reveal_frames;   // so long the tree is scrolled to the target
    // The window
    UI_CONTEXT* window_context;
    b8 is_placed;
    Vector2 position, size;
    // What the target was pushed with: found once, because it takes some thousand tries.
    TARGET pushed_target;
    E_PUSHED pushed;
    u32 pushed_number;
};

static b8 is_same_target(TARGET a, TARGET b) { return a.context == b.context && a.id == b.id; }

// Also one that isn't built yet in this frame, or not any more: its texts are gone, the rest is of the last frame.
static UI_BOX* box_find_old(const UI_CONTEXT* context, UI_ID id) {
    if (!context || id == UI_ID_NONE) return 0;
    UI_CONTEXT* before = ui_context_get_current();
    ui_context_set_current((UI_CONTEXT*)context);
    UI_BOX* box = ui_box_from_id(id);
    ui_context_set_current(before);
    return box;
}

static UI_BOX* box_find(const UI_CONTEXT* context, UI_ID id) {
    UI_BOX* box = box_find_old(context, id);
    return box && box->last_frame_touched == context->frame_index ? box : 0;
}

static u32 index_of(const UI_CONTEXT* context, const UI_BOX* box) { return (u32)(box - context->boxes); }

static b8 is_inside(const UI_CONTEXT* context, u32 index, UI_ID ancestor) {
    for (u32 b = index; ancestor != UI_ID_NONE && b != UI_INDEX_NONE; b = context->boxes[b].parent) {
        if (context->boxes[b].id == ancestor) return true;
    }
    return false;
}

static b8 rect_has(UI_RECT rect, Vector2 point) {
    return point.x >= rect.x && point.y >= rect.y && point.x < rect.x + rect.w && point.y < rect.y + rect.h;
}

static b8 is_open(const UI_INSPECTOR* inspector, TARGET box) {
    for (u32 i = 0; i < inspector->open_count; ++i) {
        if (is_same_target(inspector->open[i], box)) return true;
    }
    return false;
}

static void open_remove(UI_INSPECTOR* inspector, u32 index) {
    inspector->open_count--;
    for (u32 i = index; i < inspector->open_count; ++i) inspector->open[i] = inspector->open[i + 1];
}

static void open_set(UI_INSPECTOR* inspector, TARGET box, b8 wanted) {
    for (u32 i = 0; i < inspector->open_count; ++i) {
        if (!is_same_target(inspector->open[i], box)) continue;
        if (!wanted) open_remove(inspector, i);
        return;
    }
    if (!wanted) return;
    if (inspector->open_count == UI_INSPECTOR_MAX_OPEN) open_remove(inspector, 0);
    inspector->open[inspector->open_count++] = box;
}

static void target_set(UI_INSPECTOR* inspector, UI_CONTEXT* context, UI_ID id, b8 is_held) {
    const TARGET target = {context, id};
    if (!is_same_target(inspector->target, target)) {
        inspector->target = target;
        inspector->reveal_frames = REVEAL_FRAMES;
        ui_redraw_after(0.0f);
    }
    inspector->is_held = is_held;
    const UI_BOX* box = is_held ? box_find(context, id) : 0;
    if (!box) return;
    // From here on they are open like those the user opened, so they can be closed too.
    for (u32 b = box->parent; b != UI_INDEX_NONE; b = context->boxes[b].parent) {
        const b8 is_top = b == context->html_root || b == context->root;
        open_set(inspector, (TARGET){context, is_top ? UI_ID_NONE : context->boxes[b].id}, true);
    }
}

UI_INSPECTOR* ui_inspector_create(UI_MEMORY* memory) {
    UI_INSPECTOR* inspector = ui_memory_allocate(memory, sizeof(UI_INSPECTOR));
    if (!inspector) return 0;
    inspector->memory = memory;
    inspector->is_picking = true;
    return inspector;
}

static void context_release(UI_CONTEXT* context) {
    context->tool_id = UI_ID_NONE;
    context->tool_hover_id = UI_ID_NONE;
    context->tool_takes_pointer = false;
    context->tool_clicked = false;
}

void ui_inspector_destroy(UI_INSPECTOR* inspector) {
    if (!inspector) return;
    for (u32 i = 0; i < inspector->context_count; ++i) context_release(inspector->contexts[i].context);
    ui_memory_free(inspector->memory, inspector);
}

void ui_inspector_context_forget(UI_INSPECTOR* inspector, const UI_CONTEXT* context) {
    if (!inspector || !context) return;
    for (u32 i = 0; i < inspector->context_count; ++i) {
        if (inspector->contexts[i].context != context) continue;
        context_release(inspector->contexts[i].context);
        inspector->context_count--;
        for (u32 c = i; c < inspector->context_count; ++c) inspector->contexts[c] = inspector->contexts[c + 1];
        break;
    }
    for (u32 i = inspector->open_count; i > 0; --i) {
        if (inspector->open[i - 1].context == context) open_remove(inspector, i - 1);
    }
    if (inspector->target.context == context) {
        inspector->target = (TARGET){0};
        inspector->is_held = false;
    }
    if (inspector->pointed.context == context) inspector->pointed = (TARGET){0};
    if (inspector->pushed_target.context == context) inspector->pushed_target = (TARGET){0};
    if (inspector->pressed_context == context) inspector->pressed_context = 0;
    if (inspector->window_context == context) inspector->window_context = 0;
}

b8 ui_inspector_is_picking(const UI_INSPECTOR* inspector) { return inspector && inspector->is_picking; }

void ui_inspector_pick(UI_INSPECTOR* inspector, b8 is_picking) {
    if (!inspector || inspector->is_picking == is_picking) return;
    inspector->is_picking = is_picking;
    if (is_picking) inspector->is_held = false;
    inspector->pressed_context = 0;
    // An instance that isn't built for a while must not keep it.
    for (u32 i = 0; i < inspector->context_count; ++i) inspector->contexts[i].context->tool_takes_pointer = is_picking;
}

// The window is built after the picking, so it is the one of the last frame.
static b8 is_in_window(const UI_CONTEXT* context, UI_ID id) {
    const UI_BOX* box = box_find_old(context, id);
    return box && is_inside(context, index_of(context, box), context->tool_id);
}

static b8 pointer_is_on_window(const UI_CONTEXT* context) {
    if (!context || context->tool_id == UI_ID_NONE) return false;
    if (is_in_window(context, context->tool_hover_id)) return true;
    const UI_BOX* window = box_find_old(context, context->tool_id);
    return window && context->pointer_present && rect_has(window->rect, context->pointer.position);
}

b8 ui_inspector_is_used(const UI_INSPECTOR* inspector) {
    return inspector && (inspector->is_picking || pointer_is_on_window(inspector->window_context));
}

UI_ID ui_inspector_shown(const UI_INSPECTOR* inspector, const UI_CONTEXT** out_context, b8* out_is_held) {
    if (out_context) *out_context = inspector ? inspector->target.context : 0;
    if (out_is_held) *out_is_held = inspector && inspector->is_held;
    return inspector ? inspector->target.id : UI_ID_NONE;
}

UI_ID ui_inspector_outlined(const UI_INSPECTOR* inspector, const UI_CONTEXT* context) {
    if (!inspector) return UI_ID_NONE;
    const TARGET* target = inspector->pointed.context ? &inspector->pointed : &inspector->target;
    return target->context == context ? target->id : UI_ID_NONE;
}
//END State

//START Picking
// Whether it shows anything itself. A row that only holds others doesn't.
static b8 is_visible(const UI_BOX* box) {
    return box->role != UI_ROLE_NONE || box->text_length || box->style.background.a > 0.0f || (box->style.border_width > 0.0f && box->style.border_color.a > 0.0f) ||
           (box->flags & (UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_SCROLL_X | UI_BOX_FLAG_SCROLL_Y));
}

// The next box at the point, from above, as drawn last frame. *place counts down from draw_order_count.
static u32 box_below(const UI_CONTEXT* context, Vector2 point, u32* place) {
    while (*place > 0) {
        const UI_DRAW_ITEM* item = &context->draw_order[--*place];
        const UI_BOX* box = &context->boxes[item->box];
        if (item->box == context->root || box->id == UI_ID_NONE || box->last_frame_touched != context->frame_index) continue;
        if (box->flags & (UI_BOX_FLAG_OVERLAY | UI_BOX_FLAG_PASS_THROUGH)) continue;
        if (!rect_has(box->rect, point) || !rect_has(item->clip, point) || is_inside(context, item->box, context->tool_id)) continue;
        return item->box;
    }
    return UI_INDEX_NONE;
}

// The topmost one. One that shows nothing counts only inside the first that does, or a layer for the whole screen would
// be in the way of everything.
static u32 box_pick(const UI_CONTEXT* context, Vector2 point) {
    u32 place = context->draw_order_count;
    const u32 first = box_below(context, point, &place);
    u32 visible = first;
    while (visible != UI_INDEX_NONE && !is_visible(&context->boxes[visible])) visible = box_below(context, point, &place);
    if (visible == UI_INDEX_NONE) return first;
    place = context->draw_order_count;
    u32 box = first;
    while (box != visible && !is_inside(context, box, context->boxes[visible].id)) box = box_below(context, point, &place);
    return box;
}

static u32 box_pick_next(const UI_CONTEXT* context, Vector2 point, UI_ID last) {
    u32 place = context->draw_order_count;
    u32 box;
    while ((box = box_below(context, point, &place)) != UI_INDEX_NONE) {
        if (context->boxes[box].id != last) continue;
        const u32 next = box_below(context, point, &place);
        if (next != UI_INDEX_NONE) return next;
        break;
    }
    return box_pick(context, point);
}

static void pick(UI_INSPECTOR* inspector, UI_CONTEXT* context) {
    if (context->external_wants_pointer || context->tool_clicked) {  // the page knows what is there
        const UI_BOX* box = box_find(context, context->tool_hover_id);
        if (!box || is_in_window(context, box->id)) return;
        if (context->tool_clicked || !inspector->is_held) target_set(inspector, context, box->id, context->tool_clicked);
        return;
    }
    if (!context->pointer_present || pointer_is_on_window(context)) return;
    if (is_in_window(context, context->active_id)) return;  // it is being dragged
    if (inspector->is_held && !context->press_started) return;

    const Vector2 point = context->pointer.position;
    const f32 x = point.x - inspector->pressed_point.x, y = point.y - inspector->pressed_point.y;
    const b8 is_again = context->press_started && inspector->is_held && inspector->pressed_context == context && inspector->target.context == context &&
                        x * x + y * y <= PICK_AGAIN_DISTANCE * PICK_AGAIN_DISTANCE;
    const u32 box = is_again ? box_pick_next(context, point, inspector->target.id) : box_pick(context, point);
    if (context->press_started) {
        inspector->pressed_context = context;
        inspector->pressed_point = point;
    }
    if (box != UI_INDEX_NONE) target_set(inspector, context, context->boxes[box].id, context->press_started);
}

static void outline_build(const UI_CONTEXT* context, UI_ID id) {
    const UI_BOX* target = box_find(context, id);
    if (!target || is_inside(context, index_of(context, target), context->boxes[context->html_root].id)) return;  // the page draws that one
    const UI_RECT rect = target->rect, root = context->boxes[context->root].rect;
    ui_root_scope_begin();
    UI_BOX* outline = ui_box_make(OUTLINE_KEY, UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_TOPMOST | UI_BOX_FLAG_OVERLAY);
    if (outline) {
        const Color accent = ui_theme_default_dark().accent;
        outline->aria = UI_ARIA_HIDDEN;
        outline->layout.direction = UI_DIRECTION_LTR;
        outline->layout.float_offset = (Vector2){{{rect.x - root.x, rect.y - root.y}}};
        outline->size[UI_AXIS_X] = UI_FIXED(rect.w);
        outline->size[UI_AXIS_Y] = UI_FIXED(rect.h);
        outline->style.background = ui_color_fade(accent, 0.25f);
        outline->style.border_color = accent;
        outline->style.border_width = 1.0f;
    }
    ui_root_scope_end();
}

static b8 context_add(UI_INSPECTOR* inspector, UI_CONTEXT* context, const char* name) {
    for (u32 i = 0; i < inspector->context_count; ++i) {
        if (inspector->contexts[i].context == context) return true;
    }
    if (inspector->context_count == UI_INSPECTOR_MAX_CONTEXTS) return false;
    inspector->contexts[inspector->context_count++] = (SEEN_CONTEXT){context, name, ++inspector->context_number};
    return true;
}

void ui_inspector_update(UI_INSPECTOR* inspector, const char* name) {
    UI_CONTEXT* context = ui_context_get_current();
    if (!inspector || !context || !context->in_frame || !context_add(inspector, context, name)) return;
    context->tool_takes_pointer = inspector->is_picking;
    if (inspector->is_picking) pick(inspector, context);
    context->tool_clicked = false;
    outline_build(context, ui_inspector_outlined(inspector, context));
}
//END Picking

//START Names
static const char* const role_names[] = {"box", "text", "button", "checkbox", "slider", "text input", "image", "canvas", "viewport"};
static const char* const aria_names[] = {"none", "hidden", "tab list", "tab", "combo box", "list box", "option", "menu bar", "menu", "menu item", "tree", "tree group",
                                         "tree item", "table", "row group", "table row", "column header", "cell", "radio", "switch", "progress", "dialog", "separator", "status", "alert"};
static const char* const flag_names[] = {"clickable", "focusable", "scrolls x", "scrolls y", "clips", "floating", "disabled", "draggable", "modal", "popup", "overlay",
                                         "context menu", "several lines", "read only", "selectable", "window", "topmost", "pass through", "tabs", "zoom", "takes files", "drag source"};
static const char* const align_names[] = {"start", "center", "end"};
static const char* const direction_names[] = {"from parent", "left to right", "right to left"};
static const char* const anchor_names[] = {"parent", "below parent", "window", "beside parent"};
#define NAME(names, i) ((u32)(i) < sizeof(names) / sizeof((names)[0]) ? (names)[i] : "?")

// In one word, for the tree.
static const char* box_kind(const UI_BOX* box) {
    if (box->flags & UI_BOX_FLAG_WINDOW) return "window";
    if (box->flags & UI_BOX_FLAG_MODAL) return "modal";
    if (box->aria > UI_ARIA_HIDDEN) return NAME(aria_names, box->aria);
    if (box->role != UI_ROLE_NONE) return NAME(role_names, box->role);
    if (box->flags & UI_BOX_FLAG_POPUP) return "popup";
    if (box->flags & (UI_BOX_FLAG_SCROLL_X | UI_BOX_FLAG_SCROLL_Y)) return "scroll";
    if (box->column_count) return "grid";
    if (!box->first_child) return "box";
    return box->layout.axis == UI_AXIS_X ? "row" : "column";
}

// Appends as many whole characters as fit. Returns the new length.
static u32 text_append(char* out, u32 capacity, u32 length, const char* text, u32 text_length) {
    u32 fitting = text_length < capacity - 1 - length ? text_length : capacity - 1 - length;
    while (fitting < text_length && fitting > 0 && ((u8)text[fitting] & 0xC0) == 0x80) fitting--;
    for (u32 i = 0; i < fitting; ++i) out[length + i] = (u8)text[i] < 0x20 ? ' ' : text[i];
    out[length + fitting] = 0;
    return length + fitting;
}

static u32 text_length(const char* text) {
    u32 length = 0;
    while (text && text[length]) length++;
    return length;
}

static u32 string_append(char* out, u32 capacity, u32 length, const char* text) { return text_append(out, capacity, length, text, text_length(text)); }

// Names line up at the left and are read in their order, also when they are Arabic.
static const char* left_to_right(const char* text) {
    b8 is_ascii = true;
    for (const char* c = text; *c; ++c) is_ascii &= (u8)*c < 0x80;
    const u32 length = text_length(text);
    char* marked = is_ascii ? 0 : ui_frame_allocate(length + 4);
    if (!marked) return text;
    text_append(marked, length + 4, string_append(marked, length + 4, 0, "\xE2\x80\x8E"), text, length);  // U+200E
    return marked;
}

static u32 sibling_number(const UI_CONTEXT* context, const UI_BOX* box) {
    u32 number = 1;
    for (u32 b = context->boxes[box->parent].first_child; b != UI_INDEX_NONE && &context->boxes[b] != box; b = context->boxes[b].next_sibling) number++;
    return number;
}

// The key, or which child it is if it has none.
static u32 key_append(char* out, u32 capacity, u32 length, const UI_CONTEXT* context, const UI_BOX* box) {
    if (box->label) return string_append(out, capacity, length, box->label);
    char number[16];
    snprintf(number, sizeof(number), "#%u", sibling_number(context, box));
    return string_append(out, capacity, length, number);
}

typedef struct NUMBER { char text[24]; } NUMBER;

static NUMBER number_text(f32 value) {
    NUMBER number;
    const i32 whole = (i32)(ui_clamp(value, -1.0e6f, 1.0e6f) + (value < 0.0f ? -0.5f : 0.5f));
    const f32 rest = value - (f32)whole;
    if (rest > -0.005f && rest < 0.005f) snprintf(number.text, sizeof(number.text), "%d", whole);
    else snprintf(number.text, sizeof(number.text), rest > -1.0f && rest < 1.0f ? "%.2f" : "%.4g", (f64)value);
    return number;
}
#define N(value) number_text(value).text

static NUMBER color_text(Color color) {
    NUMBER text;
    u32 parts[4];
    for (u32 i = 0; i < 4; ++i) parts[i] = (u32)(ui_clamp(color.elements[i], 0.0f, 1.0f) * 255.0f + 0.5f);
    snprintf(text.text, sizeof(text.text), "#%02X%02X%02X%02X", parts[0], parts[1], parts[2], parts[3]);
    return text;
}

static u32 size_append(char* out, u32 capacity, u32 length, const UI_SIZE* size) {
    char part[96];
    if (size->kind == UI_SIZE_FIXED) snprintf(part, sizeof(part), "fixed %s", N(size->value));
    else if (size->kind == UI_SIZE_GROW) snprintf(part, sizeof(part), "grow %s", N(size->value > 0.0f ? size->value : 1.0f));
    else snprintf(part, sizeof(part), "fit");
    length = string_append(out, capacity, length, part);
    if (size->min > 0.0f) {
        snprintf(part, sizeof(part), ", min %s", N(size->min));
        length = string_append(out, capacity, length, part);
    }
    if (size->max > 0.0f) {
        snprintf(part, sizeof(part), ", max %s", N(size->max));
        length = string_append(out, capacity, length, part);
    }
    return length;
}
//END Names

//START Tree
typedef struct TREE_WALK {
    UI_INSPECTOR* inspector;
    const SEEN_CONTEXT* seen;
    u32 row;              // the next one
    u32 first, last;      // the rows to build; none while counting
    u32 target_row;       // INVALID_ID: it isn't there
    UI_ID target_path[UI_MAX_DEPTH];  // what the target is in
    u32 target_depth;
    TARGET pointed;
} TREE_WALK;

static b8 is_on_target_path(const TREE_WALK* walk, UI_ID id) {
    for (u32 i = 0; i < walk->target_depth; ++i) {
        if (walk->target_path[i] == id) return true;
    }
    return false;
}

// box is 0 for an instance.
static void tree_row_build(TREE_WALK* walk, const UI_BOX* box, u32 depth, b8 has_children, b8 is_row_open) {
    const UI_THEME* theme = ui_theme_get();
    UI_INSPECTOR* inspector = walk->inspector;
    UI_CONTEXT* context = walk->seen->context;
    const TARGET self = {context, box ? box->id : UI_ID_NONE};
    char name[TREE_NAME_BYTES * 2 + 8];
    if (box) {
        u32 length = key_append(name, TREE_NAME_BYTES, 0, context, box);
        const b8 is_key = box->label && box->text_length == length && length < TREE_NAME_BYTES - 1;
        b8 is_same = is_key;
        for (u32 i = 0; is_same && i < length; ++i) is_same = box->text[i] == name[i];
        if (box->text_length && !is_same) {
            length = string_append(name, sizeof(name), length, ": ");
            text_append(name, length + TREE_NAME_BYTES < sizeof(name) ? length + TREE_NAME_BYTES : (u32)sizeof(name), length, box->text, box->text_length);
        }
    } else {
        const UI_RECT rect = context->boxes[context->root].rect;
        snprintf(name, sizeof(name), "%s x %s", N(rect.w), N(rect.h));
    }

    ui_push_id_u64(walk->seen->number);
    ui_push_id_u64(self.id);
    UI_BOX* row = ui_box_begin("row", 0);
    if (row) {
        row->layout.axis = UI_AXIS_X;
        row->layout.cross_align = UI_ALIGN_CENTER;
        row->layout.padding.left = TREE_INDENT * (f32)(depth < TREE_MAX_INDENT ? depth : TREE_MAX_INDENT);
        row->size[UI_AXIS_X] = UI_GROW(1);
        row->size[UI_AXIS_Y] = UI_FIXED(ui_control_row_height(TREE_ROW_HEIGHT));
        // Side by side, because a button can't be in another one on a page.
        if (has_children) {
            if (ui_icon_button("arrow", is_row_open ? UI_ICON_CHEVRON_DOWN : UI_ICON_CHEVRON_RIGHT, is_row_open ? "v" : ">")) {
                open_set(inspector, self, !is_row_open);
                ui_redraw_after(0.0f);
            }
            UI_BOX* arrow = ui_last_box();
            arrow->layout.padding.left = arrow->layout.padding.right = 2.0f;
            if (!ui_theme_has_density(theme)) arrow->size[UI_AXIS_X] = UI_FIXED(20);
            arrow->style.text_align = UI_TEXT_ALIGN_CENTER;
        } else {
            ui_box_make("no_arrow", 0)->size[UI_AXIS_X] = UI_FIXED(ui_size_or(theme->icon_button_size, 20.0f));
        }

        UI_BOX* content = ui_box_begin("name", box ? UI_BOX_FLAG_CLICKABLE : 0);
        const UI_SIGNAL signal = box ? ui_box_signal(content) : (UI_SIGNAL){0};
        const b8 is_target = box && is_same_target(inspector->target, self);
        if (box) content->role = UI_ROLE_BUTTON;
        content->aria = UI_ARIA_TREE_ITEM;
        content->aria_index = depth + 1;
        content->aria_state = (is_target ? UI_ARIA_CAN_SELECT | UI_ARIA_SELECTED : UI_ARIA_CAN_SELECT) | (has_children ? UI_ARIA_CAN_EXPAND : 0) | (is_row_open ? UI_ARIA_EXPANDED : 0);
        content->layout.axis = UI_AXIS_X;
        content->layout.gap = 6.0f;
        content->layout.cross_align = UI_ALIGN_CENTER;
        content->layout.padding.left = content->layout.padding.right = 3.0f;
        content->size[UI_AXIS_X] = content->size[UI_AXIS_Y] = UI_GROW(1);
        content->style.background = is_target ? ui_selected_background() : ui_quiet_background(content);
        content->style.corner_radius = 3.0f;
        const char* kind = box ? box_kind(box) : walk->seen->name;
        ui_part_text(kind, text_length(kind), box ? theme->accent_hot : theme->text, theme->font_size);
        const char* shown_name = left_to_right(name);
        UI_BOX* text = ui_part_text(shown_name, text_length(shown_name), box ? theme->text : theme->text_muted, theme->font_size);
        text->size[UI_AXIS_X] = UI_GROW(1);
        text->style.text_max_lines = 1;
        ui_box_end();
        if (signal.hovered || (box && ui_context_get_current()->tool_hover_id == content->id)) walk->pointed = self;
        if (signal.clicked) {
            target_set(inspector, context, self.id, true);
            inspector->reveal_frames = 0;  // it is where the pointer is
            inspector->pressed_context = 0;
        }
    }
    ui_box_end();
    ui_pop_id();
    ui_pop_id();
}

static void tree_visit(TREE_WALK* walk, u32 index, u32 depth);

static void tree_visit_children(TREE_WALK* walk, u32 parent, u32 depth) {
    const UI_CONTEXT* context = walk->seen->context;
    if (!parent) return;
    for (u32 b = context->boxes[parent].first_child; b != UI_INDEX_NONE; b = context->boxes[b].next_sibling) tree_visit(walk, b, depth);
}

// Counts the box and what is open in it, and builds the rows that show.
static void tree_visit(TREE_WALK* walk, u32 index, u32 depth) {
    const UI_CONTEXT* context = walk->seen->context;
    const UI_BOX* box = &context->boxes[index];
    // Without the inspector itself.
    if (box->id == context->tool_id || (box->flags & (UI_BOX_FLAG_TOPMOST | UI_BOX_FLAG_OVERLAY)) == (UI_BOX_FLAG_TOPMOST | UI_BOX_FLAG_OVERLAY)) return;
    const TARGET self = {walk->seen->context, box->id};
    const u32 row = walk->row++;
    if (is_same_target(self, walk->inspector->target)) walk->target_row = row;
    const b8 has_children = box->first_child != UI_INDEX_NONE;
    const b8 is_row_open = has_children && (is_open(walk->inspector, self) || (walk->inspector->target.context == context && is_on_target_path(walk, box->id)));
    if (row >= walk->first && row < walk->last) tree_row_build(walk, box, depth, has_children, is_row_open);
    if (is_row_open) tree_visit_children(walk, index, depth + 1);
}

static void tree_walk(TREE_WALK* walk, u32 first, u32 last) {
    UI_INSPECTOR* inspector = walk->inspector;
    walk->row = 0;
    walk->first = first;
    walk->last = last;
    walk->target_row = INVALID_ID;
    for (u32 i = 0; i < inspector->context_count; ++i) {
        const SEEN_CONTEXT* seen = walk->seen = &inspector->contexts[i];
        const b8 has_target = !inspector->is_held && inspector->target.context == seen->context;
        const b8 is_row_open = has_target || is_open(inspector, (TARGET){seen->context, UI_ID_NONE});
        const u32 row = walk->row++;
        if (row >= first && row < last) tree_row_build(walk, 0, 0, true, is_row_open);
        if (!is_row_open) continue;
        tree_visit_children(walk, seen->context->html_root, 1);
        tree_visit_children(walk, seen->context->root, 1);
    }
}

static void tree_build(UI_INSPECTOR* inspector) {
    TREE_WALK* walk = ui_frame_allocate(sizeof(TREE_WALK));
    if (!walk) return;
    walk->inspector = inspector;
    const UI_BOX* target = inspector->is_held ? 0 : box_find(inspector->target.context, inspector->target.id);
    // While it only follows the pointer, what the target is in is open for that long.
    for (u32 b = target ? target->parent : UI_INDEX_NONE; b != UI_INDEX_NONE && walk->target_depth < UI_MAX_DEPTH; b = inspector->target.context->boxes[b].parent) {
        walk->target_path[walk->target_depth++] = inspector->target.context->boxes[b].id;
    }
    tree_walk(walk, 0, 0);

    const f32 height = ui_control_row_height(TREE_ROW_HEIGHT);
    UI_BOX* list = ui_box_from_id(ui_id_from_label("tree"));
    b8 is_scrolled = false;
    if (inspector->reveal_frames && list && list->rect.h > 0.0f) {
        inspector->reveal_frames--;
        if (walk->target_row != INVALID_ID) {
            const f32 top = (f32)walk->target_row * height, room = list->rect.h - 8.0f;
            const f32 before = list->scroll[UI_AXIS_Y];
            if (top < before) list->scroll[UI_AXIS_Y] = top;
            else if (top + height > before + room) list->scroll[UI_AXIS_Y] = top + height - room;
            is_scrolled = list->scroll[UI_AXIS_Y] != before || !inspector->reveal_frames;
        }
    }
    if (inspector->reveal_frames) ui_redraw_after(0.0f);
    const UI_VLIST_RANGE range = ui_vlist_begin("tree", walk->row, height, 0.0f);
    list = ui_box_parent();
    if (list) {
        if (is_scrolled) list->scroll_set_by_app = true;
        list->aria = UI_ARIA_TREE;
        list->aria_label = "Boxes";
        list->size[UI_AXIS_Y] = UI_GROW(2);
        list->style.background = ui_theme_get()->input;
        list->style.corner_radius = 4.0f;
    }
    tree_walk(walk, range.first, range.last);
    ui_vlist_end();

    if (!is_same_target(walk->pointed, inspector->pointed)) ui_redraw_after(0.0f);  // for the outline
    inspector->pointed = walk->pointed;
}
//END Tree

//START Details
static void section_begin(const char* title) {
    ui_separator(title);
    UI_BOX* grid = ui_grid_begin(title, (UI_SIZE[]){UI_FIXED(84), UI_GROW(1)}, 2);
    if (grid) grid->layout.line_gap = 2.0f;
}

static void section_end(void) { ui_grid_end(); }

static void line_name(const char* name) {
    UI_BOX* box = ui_label(name);
    if (box) box->style.text_color = ui_theme_get()->text_muted;
}

static void line(const char* name, const char* format, ...) {
    char text[LINE_BYTES];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(text, sizeof(text), format, arguments);
    va_end(arguments);
    line_name(name);
    ui_paragraph(text);
}

static void line_color(const char* name, Color color) {
    if (color.a <= 0.0f) return;
    line_name(name);
    UI_BOX* row = ui_row_begin(name);
    if (row) row->layout.cross_align = UI_ALIGN_CENTER;
    UI_BOX* swatch = ui_box_make("swatch", 0);
    swatch->size[UI_AXIS_X] = swatch->size[UI_AXIS_Y] = UI_FIXED(12);
    swatch->style.background = color;
    swatch->style.border_color = ui_theme_get()->panel_border;
    swatch->style.border_width = 1.0f;
    ui_label(color_text(color).text);
    ui_row_end();
}

static void line_edges(const char* name, UI_EDGES edges) {
    if (edges.left == edges.top && edges.left == edges.right && edges.left == edges.bottom) {
        if (edges.left != 0.0f) line(name, "%s", N(edges.left));
        return;
    }
    line(name, "left %s, top %s, right %s, bottom %s", N(edges.left), N(edges.top), N(edges.right), N(edges.bottom));
}

// A box doesn't know what was pushed. Numbers are mostly small, so trying finds them.
static void pushed_find(UI_INSPECTOR* inspector, const UI_CONTEXT* context, const UI_BOX* box) {
    const TARGET target = {inspector->target.context, box->id};
    if (is_same_target(inspector->pushed_target, target)) return;
    inspector->pushed_target = target;
    ui_push_id_absolute(context->boxes[box->parent].id);
    inspector->pushed = ui_id_from_label(box->label) == box->id ? PUSHED_NOTHING : PUSHED_OTHER;
    for (u32 i = 0; i < PUSHED_NUMBERS && inspector->pushed == PUSHED_OTHER; ++i) {
        ui_push_id_u64(i);
        if (ui_id_from_label(box->label) == box->id) {
            inspector->pushed = PUSHED_NUMBER;
            inspector->pushed_number = i;
        }
        ui_pop_id();
    }
    ui_pop_id();
}

// From the instance's root, "a / b / c". If it is too long, the start is missing.
static void path_line(const UI_CONTEXT* context, const UI_BOX* box) {
    u32 path[UI_MAX_DEPTH];
    u32 depth = 0;
    for (u32 b = index_of(context, box); b != UI_INDEX_NONE && b != context->root && b != context->html_root && depth < UI_MAX_DEPTH; b = context->boxes[b].parent) path[depth++] = b;
    char text[PATH_BYTES], key[64];
    u32 length = 0, shown = 0;
    while (shown < depth) {
        length += key_append(key, sizeof(key), 0, context, &context->boxes[path[shown]]) + 3;
        if (length + 8 > sizeof(text)) break;
        shown++;
    }
    length = 0;
    text[0] = 0;
    if (shown < depth) length = string_append(text, sizeof(text), length, "... / ");
    for (u32 i = shown; i > 0; --i) {
        key_append(key, sizeof(key), 0, context, &context->boxes[path[i - 1]]);
        length = string_append(text, sizeof(text), length, key);
        if (i > 1) length = string_append(text, sizeof(text), length, " / ");
    }
    line_name("Path");
    ui_paragraph(left_to_right(text));
}

static void identity_build(UI_INSPECTOR* inspector, const UI_CONTEXT* context, const UI_BOX* box) {
    char text[LINE_BYTES];
    section_begin("Box");
    line("Kind", "%s", box_kind(box));
    if (box->label) line("Key", "%s", left_to_right(box->label));
    else line("Key", "none, child %u", sibling_number(context, box));
    if (box->text_length) {
        text_append(text, sizeof(text), 0, box->text, box->text_length);
        line_name(box->text_length < sizeof(text) ? "Text" : "Text (start)");
        ui_paragraph(text);
    }
    if (box->aria_label) line("Name", "%s", box->aria_label);
    if (box->tooltip) line("Tooltip", "%s", box->tooltip);
    path_line(context, box);
    line("ID", "%016llX", (unsigned long long)box->id);
    if (inspector->is_held && box->label) {
        pushed_find(inspector, context, box);
        if (inspector->pushed == PUSHED_NUMBER) line("Pushed ID", "number %u", inspector->pushed_number);
        else if (inspector->pushed == PUSHED_OTHER) line("Pushed ID", "yes, not a small number");
    }
    u32 length = 0;
    text[0] = 0;
    for (u32 i = 0; i < sizeof(flag_names) / sizeof(flag_names[0]); ++i) {
        if (!(box->flags & (1u << i))) continue;
        if (length) length = string_append(text, sizeof(text), length, ", ");
        length = string_append(text, sizeof(text), length, flag_names[i]);
    }
    if (length) line("Flags", "%s", text);
    section_end();
}

static const UI_DRAW_ITEM* draw_item_find(const UI_CONTEXT* context, u32 index) {
    for (u32 i = 0; i < context->draw_order_count; ++i) {
        if (context->draw_order[i].box == index) return &context->draw_order[i];
    }
    return 0;
}

static void layout_build(const UI_CONTEXT* context, const UI_BOX* box, b8 is_html) {
    char text[LINE_BYTES];
    const UI_RECT* rect = &box->rect;
    const UI_LAYOUT* layout = &box->layout;
    section_begin("Layout");
    line("Position", "%s, %s", N(rect->x), N(rect->y));
    line("Size", "%s x %s", N(rect->w), N(rect->h));
    if (!is_html) {
        const UI_DRAW_ITEM* item = draw_item_find(context, index_of(context, box));
        if (item) {
            const f32 x0 = ui_clamp(rect->x, item->clip.x, item->clip.x + item->clip.w), x1 = ui_clamp(rect->x + rect->w, item->clip.x, item->clip.x + item->clip.w);
            const f32 y0 = ui_clamp(rect->y, item->clip.y, item->clip.y + item->clip.h), y1 = ui_clamp(rect->y + rect->h, item->clip.y, item->clip.y + item->clip.h);
            if (x1 <= x0 || y1 <= y0) line("Visible", "nothing, clipped");
            else if (x1 - x0 < rect->w - 0.01f || y1 - y0 < rect->h - 0.01f) line("Visible", "%s x %s at %s, %s", N(x1 - x0), N(y1 - y0), N(x0), N(y0));
        } else {
            line("Visible", "not drawn");
        }
    }
    size_append(text, sizeof(text), 0, &box->size[UI_AXIS_X]);
    line("Width", "%s", text);
    size_append(text, sizeof(text), 0, &box->size[UI_AXIS_Y]);
    line("Height", "%s", text);
    line_edges("Padding", layout->padding);
    if (box->first_child) {
        if (box->column_count) {
            u32 length = 0;
            text[0] = 0;
            for (u32 i = 0; i < box->column_count; ++i) {
                if (i) length = string_append(text, sizeof(text), length, " | ");
                length = size_append(text, sizeof(text), length, &box->columns[i]);
            }
            line("Columns", "%s%s", text, layout->columns_repeat ? ", repeated" : "");
        } else {
            line("Children", "%u in a %s%s", box->child_count, layout->axis == UI_AXIS_X ? "row" : "column", layout->wrap ? ", wrapped" : "");
        }
        if (layout->gap > 0.0f) line("Gap", "%s", N(layout->gap));
        if (layout->line_gap > 0.0f) line("Line gap", "%s", N(layout->line_gap));
        if (layout->main_align || layout->cross_align) line("Align", "%s along, %s across", NAME(align_names, layout->main_align), NAME(align_names, layout->cross_align));
        if (!is_html) line("Content", "%s x %s", N(box->content_size[UI_AXIS_X]), N(box->content_size[UI_AXIS_Y]));
    }
    if (layout->column_span) {
        if (layout->column_span == UI_COLUMN_SPAN_ALL) line("Column span", "all");
        else line("Column span", "%u", layout->column_span);
    }
    u32 decider = index_of(context, box);
    while (context->boxes[decider].parent && !context->boxes[decider].layout.direction) decider = context->boxes[decider].parent;
    const u32 direction = context->boxes[decider].layout.direction;
    line("Direction", "%s%s", NAME(direction_names, direction ? direction : UI_DIRECTION_LTR), layout->direction ? "" : ", from a parent");
    if (box->flags & UI_BOX_FLAG_FLOATING) {
        line("Floats in", "%s, x %s, y %s", NAME(anchor_names, layout->float_anchor),
             layout->float_x == UI_FLOAT_START ? "start" : layout->float_x == UI_FLOAT_END ? "end" : layout->float_x == UI_FLOAT_LEFT ? "left" : layout->float_x == UI_FLOAT_RIGHT ? "right" : "center",
             layout->float_y == UI_FLOAT_TOP ? "top" : layout->float_y == UI_FLOAT_BOTTOM ? "bottom" : "center");
        line("Offset", "%s, %s", N(layout->float_offset.x), N(layout->float_offset.y));
    }
    section_end();
}

static void style_build(const UI_BOX* box) {
    const UI_STYLE* style = &box->style;
    section_begin("Style");
    line_color("Background", style->background);
    if (ui_box_has_gradient(box)) line_color("Gradient to", style->background_end);
    if (style->border_width > 0.0f) {
        line_color("Border", style->border_color);
        line("Border width", "%s", N(style->border_width));
    }
    if (style->corner_radius > 0.0f) line("Corners", "%s", N(style->corner_radius));
    if (box->text_length || box->role == UI_ROLE_TEXT_INPUT) {
        line_color("Text", style->text_color);
        line("Font", "size %s, number %u", N(style->font_size), style->font);
        if (style->text_align) line("Text align", "%s", NAME(align_names, style->text_align));
        if (style->text_max_lines) line("Lines", "at most %u", style->text_max_lines);
    }
    if (ui_box_has_shadow(box)) {
        line_color("Shadow", style->shadow.color);
        line("Shadow size", "blur %s, spread %s, offset %s, %s", N(style->shadow.blur), N(style->shadow.spread), N(style->shadow.offset.x), N(style->shadow.offset.y));
    }
    if (style->transparency > 0.0f) line("Opacity", "%s", N(1.0f - style->transparency));
    if (style->image_source) line("Image", "%s", style->image_source);
    section_end();
}

static void state_build(const UI_CONTEXT* context, const UI_BOX* box) {
    const b8 scrolls = (box->flags & (UI_BOX_FLAG_SCROLL_X | UI_BOX_FLAG_SCROLL_Y)) != 0;
    const b8 is_focused = context->focused_id == box->id, is_hot = context->hot_id == box->id, is_active = context->active_id == box->id;
    if (!scrolls && !is_focused && !is_hot && !is_active && !box->value.kind) return;
    section_begin("State");
    if (is_focused || is_hot || is_active) line("Now", "%s%s%s", is_focused ? "focused " : "", is_hot ? "hovered " : "", is_active ? "pressed" : "");
    if (scrolls) line("Scrolled", "%s, %s", N(box->scroll[UI_AXIS_X]), N(box->scroll[UI_AXIS_Y]));
    if (box->value.kind == UI_VALUE_CHECKED) line("Value", "%s", box->value.checked ? "checked" : "not checked");
    if (box->value.kind == UI_VALUE_RANGE) line("Value", "%s, from %s to %s", N(box->value.value), N(box->value.min), N(box->value.max));
    section_end();
}

static void details_build(UI_INSPECTOR* inspector) {
    UI_BOX* area = ui_scroll_begin("details", 0.0f);
    if (area) area->size[UI_AXIS_Y] = UI_GROW(3);
    const UI_CONTEXT* context = inspector->target.context;
    const UI_BOX* box = box_find(inspector->target.context, inspector->target.id);
    if (box) {
        const b8 is_html = is_inside(context, index_of(context, box), context->boxes[context->html_root].id);
        identity_build(inspector, context, box);
        layout_build(context, box, is_html);
        style_build(box);
        state_build(context, box);
    } else {
        ui_paragraph(context ? "This box isn't built at the moment." : "Point at something, or choose a box in the tree.");
    }
    ui_scroll_end();
}
//END Details

//START Window
// Without the keyboard's focus: that stays with what is inspected.
static b8 tool_button(const char* label, b8 is_on, b8 is_disabled) {
    const UI_THEME* theme = ui_theme_get();
    const b8 is_clicked = ui_button(label);
    UI_BOX* box = ui_last_box();
    if (!box) return false;
    box->flags &= ~(u32)UI_BOX_FLAG_FOCUSABLE;
    if (is_on) box->style.background = ui_color_lerp(theme->accent, theme->accent_hot, box->hot_t);
    if (is_disabled) {
        box->flags |= UI_BOX_FLAG_DISABLED;
        box->style.text_color = theme->text_muted;
    }
    return is_clicked && !is_disabled;
}

static void buttons_build(UI_INSPECTOR* inspector) {
    UI_BOX* row = ui_row_begin("buttons");
    if (row) {
        row->layout.cross_align = UI_ALIGN_CENTER;
        row->size[UI_AXIS_X] = UI_GROW(1);  // the hint wraps
    }
    if (tool_button("Pick", inspector->is_picking, false)) {
        ui_inspector_pick(inspector, !inspector->is_picking);
        ui_redraw_after(0.0f);
    }
    UI_CONTEXT* context = inspector->target.context;
    const UI_BOX* box = box_find(context, inspector->target.id);
    const u32 parent = box ? box->parent : UI_INDEX_NONE;
    const b8 has_parent = parent != UI_INDEX_NONE && parent != context->root && parent != context->html_root;
    if (tool_button("Parent", false, !has_parent) && has_parent) target_set(inspector, context, context->boxes[parent].id, true);
    const char* hint = !inspector->is_picking ? "The UI works as usual." : inspector->is_held ? "Click again for the box below." : "Click to keep a box.";
    UI_BOX* text = ui_paragraph(hint);
    if (text) text->style.text_color = ui_theme_get()->text_muted;
    ui_row_end();
}

static UI_THEME theme_make(void) {
    const f32 control_height = ui_theme_get()->control_height;
    UI_THEME theme = ui_theme_default_dark();
    theme.font_size = 13.0f;
    theme.gap = 4.0f;
    theme.padding = 8.0f;
    theme.control_height = control_height > 0.0f ? 36.0f : 0.0f;  // for fingers, but smaller than in a program
    if (ui_theme_has_density(ui_theme_get())) ui_theme_sizes_copy(&theme, ui_theme_get());
    theme.panel_background.a = 1.0f;
    return theme;
}

b8 ui_inspector_window(UI_INSPECTOR* inspector) {
    UI_CONTEXT* context = ui_context_get_current();
    if (!inspector || !context || !context->in_frame) return inspector != 0;
    inspector->window_context = context;
    if (!inspector->is_placed) {
        const UI_BOX* root = &context->boxes[context->root];
        const f32 width = root->size[UI_AXIS_X].value, height = root->size[UI_AXIS_Y].value;
        inspector->is_placed = true;
        inspector->size = (Vector2){{{width < 392.0f ? width - 32.0f : 360.0f, height < 672.0f ? height - 32.0f : 640.0f}}};
        inspector->position = (Vector2){{{width - inspector->size.x - 16.0f, 16.0f}}};
        open_set(inspector, (TARGET){context, UI_ID_NONE}, true);
    }
    const UI_THEME theme = theme_make();
    ui_theme_push(&theme);
    b8 open = true;
    const UI_WINDOW_CONFIG config = {
        .position = &inspector->position, .size = &inspector->size, .open = &open, .is_resizable = true, .min_size = {{{240.0f, 200.0f}}}, .key = WINDOW_KEY, .is_tool = true};
    if (ui_window_begin_ex("Inspector", &config)) {
        buttons_build(inspector);
        tree_build(inspector);
        details_build(inspector);
        ui_window_end();
    }
    ui_theme_pop();
    ui_redraw_after(REDRAW_SECONDS);
    return open;
}
//END Window
