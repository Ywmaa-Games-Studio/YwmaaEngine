#include "ui_access.h"

#include "core/ymemory.h"
#include "core/ystring.h"
#include "ui_widgets.h"

#define ACCESS_MAX_TEXT 512  // bytes of a name put together from several texts

//START Names
static UI_ACCESS_NAME name_from(const char* text) {
    return (UI_ACCESS_NAME){text, (u32)string_length(text)};
}

static b8 is_name_needed(const UI_BOX* box) {
    switch (box->aria) {
        case UI_ARIA_COMBO_BOX:
        case UI_ARIA_LIST_BOX:
        case UI_ARIA_GRID:
        case UI_ARIA_PROGRESS:
        case UI_ARIA_DIALOG: return true;
        default: break;
    }
    return box->role == UI_ROLE_SLIDER || box->role == UI_ROLE_TEXT_INPUT || box->role == UI_ROLE_IMAGE || box->role == UI_ROLE_VIEWPORT;
}

static u32 previous_get(const UI_CONTEXT* context, u32 index) {
    u32 previous = 0;
    for (u32 c = context->boxes[context->boxes[index].parent].first_child; c != UI_INDEX_NONE && c != index; c = context->boxes[c].next_sibling) previous = c;
    return previous;
}

UI_ACCESS_NAME ui_access_name_get(const UI_CONTEXT* context, u32 index, u32 previous) {
    const UI_BOX* box = &context->boxes[index];
    if (box->aria_label) return name_from(box->aria_label);
    if (!is_name_needed(box)) return (UI_ACCESS_NAME){0};
    // The parts of a dropdown are in a box that has its label.
    if (box->aria == UI_ARIA_COMBO_BOX || box->aria == UI_ARIA_LIST_BOX) {
        index = box->parent;
        if (context->boxes[index].flags & UI_BOX_FLAG_POPUP) index = context->boxes[index].parent;
        const UI_BOX* trigger = &context->boxes[context->boxes[index].first_child];
        if (trigger->aria_label) return name_from(trigger->aria_label);
        box = &context->boxes[index];
        previous = previous_get(context, index);
    }
    const UI_BOX* before = previous ? &context->boxes[previous] : 0;
    if (before && box->role != UI_ROLE_IMAGE && before->role == UI_ROLE_TEXT && before->text_length && before->text_length <= 64) {
        return (UI_ACCESS_NAME){before->text, before->text_length};
    }
    if (!box->label) return (UI_ACCESS_NAME){0};
    u32 length = ui_label_display_length(box->label);
    if (length || box->role == UI_ROLE_IMAGE) return (UI_ACCESS_NAME){box->label, length};
    const char* key = box->label;
    while (*key == '#') key++;
    return name_from(key);
}
//END Names

//START Nodes
typedef struct ACCESS_BUILDER {
    const UI_CONTEXT* context;
    f32 scale;
    UI_ACCESS_NODE* nodes;
    u32 count, capacity;
} ACCESS_BUILDER;

// Texts put together, without icons: a reader can't say those characters.
typedef struct ACCESS_TEXT {
    char bytes[ACCESS_MAX_TEXT];
    u32 length;
} ACCESS_TEXT;

static void text_add(ACCESS_TEXT* to, const char* text, u32 length) {
    if (!text) return;
    b8 is_first = true;
    for (u32 i = 0; i < length;) {
        const u8 lead = (u8)text[i];
        u32 size = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
        if (i + size > length) break;
        // U+E000 to U+F8FF, where the icon font has its characters.
        b8 is_icon = lead == 0xEE || (lead == 0xEF && (u8)text[i + 1] < 0xA4);
        b8 is_space = lead == ' ' && (is_first || to->length == 0 || to->bytes[to->length - 1] == ' ');
        if (!is_icon && !is_space) {
            const b8 needs_gap = is_first && to->length > 0 && to->bytes[to->length - 1] != ' ';
            if (to->length + size + needs_gap > ACCESS_MAX_TEXT) return;
            if (needs_gap) to->bytes[to->length++] = ' ';
            for (u32 b = 0; b < size; ++b) to->bytes[to->length++] = text[i + b];
            is_first = false;
        }
        i += size;
    }
    while (to->length && to->bytes[to->length - 1] == ' ') to->length--;
}

// The texts of a box and what is in it, but not of a menu that hangs on it.
static void text_collect(const UI_CONTEXT* context, u32 index, ACCESS_TEXT* to) {
    const UI_BOX* box = &context->boxes[index];
    if (box->aria == UI_ARIA_HIDDEN) return;
    text_add(to, box->text, box->text_length);
    for (u32 c = box->first_child; c != UI_INDEX_NONE; c = context->boxes[c].next_sibling) {
        if (!(context->boxes[c].flags & (UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_OVERLAY))) text_collect(context, c, to);
    }
}

static const char* text_keep(const ACCESS_TEXT* text, u32* out_length) {
    char* copy = text->length ? ui_frame_allocate(text->length) : 0;
    if (copy) ycopy_memory(copy, text->bytes, text->length);
    *out_length = copy ? text->length : 0;
    return copy;
}

// False: the box only does layout.
static b8 role_get(const UI_BOX* box, E_UI_ACCESS_ROLE* out_role) {
    static const E_UI_ACCESS_ROLE roles[] = {
        [UI_ARIA_TAB_LIST] = UI_ACCESS_TAB_LIST, [UI_ARIA_TAB] = UI_ACCESS_TAB, [UI_ARIA_COMBO_BOX] = UI_ACCESS_COMBO_BOX,
        [UI_ARIA_LIST_BOX] = UI_ACCESS_LIST_BOX, [UI_ARIA_OPTION] = UI_ACCESS_OPTION, [UI_ARIA_MENU_BAR] = UI_ACCESS_MENU_BAR,
        [UI_ARIA_MENU] = UI_ACCESS_MENU, [UI_ARIA_MENU_ITEM] = UI_ACCESS_MENU_ITEM, [UI_ARIA_TREE] = UI_ACCESS_TREE,
        [UI_ARIA_TREE_ITEM] = UI_ACCESS_TREE_ITEM, [UI_ARIA_GRID] = UI_ACCESS_TABLE, [UI_ARIA_ROW_GROUP] = UI_ACCESS_ROW_GROUP,
        [UI_ARIA_ROW] = UI_ACCESS_ROW, [UI_ARIA_COLUMN_HEADER] = UI_ACCESS_COLUMN_HEADER, [UI_ARIA_CELL] = UI_ACCESS_CELL,
        [UI_ARIA_RADIO] = UI_ACCESS_RADIO, [UI_ARIA_SWITCH] = UI_ACCESS_SWITCH, [UI_ARIA_PROGRESS] = UI_ACCESS_PROGRESS,
        [UI_ARIA_DIALOG] = UI_ACCESS_DIALOG, [UI_ARIA_SEPARATOR] = UI_ACCESS_SEPARATOR, [UI_ARIA_STATUS] = UI_ACCESS_STATUS,
        [UI_ARIA_ALERT] = UI_ACCESS_ALERT};
    if (box->aria == UI_ARIA_TREE_GROUP) return false;  // the items know their level
    if (box->aria != UI_ARIA_NONE) {
        *out_role = roles[box->aria];
        return true;
    }
    switch (box->role) {
        case UI_ROLE_NONE: return false;
        case UI_ROLE_TEXT: *out_role = UI_ACCESS_TEXT; break;
        case UI_ROLE_BUTTON: *out_role = UI_ACCESS_BUTTON; break;
        case UI_ROLE_CHECKBOX: *out_role = UI_ACCESS_CHECK_BOX; break;
        case UI_ROLE_SLIDER: *out_role = UI_ACCESS_SLIDER; break;
        case UI_ROLE_TEXT_INPUT:
            *out_role = box->value.kind == UI_VALUE_RANGE ? UI_ACCESS_NUMBER_INPUT : box->flags & UI_BOX_FLAG_MULTILINE ? UI_ACCESS_TEXT_AREA : UI_ACCESS_TEXT_INPUT;
            break;
        case UI_ROLE_IMAGE:
        case UI_ROLE_CUSTOM:
        case UI_ROLE_VIEWPORT: *out_role = UI_ACCESS_IMAGE; break;
    }
    return true;
}

// Its name comes from the texts in it, and nothing in it is read by itself.
static b8 is_whole(const UI_BOX* box, E_UI_ACCESS_ROLE role) {
    switch (role) {
        case UI_ACCESS_GROUP:
        case UI_ACCESS_TAB_LIST:
        case UI_ACCESS_LIST_BOX:
        case UI_ACCESS_MENU_BAR:
        case UI_ACCESS_MENU:
        case UI_ACCESS_TREE:
        case UI_ACCESS_TABLE:
        case UI_ACCESS_ROW_GROUP:
        case UI_ACCESS_ROW:
        case UI_ACCESS_COLUMN_HEADER:
        case UI_ACCESS_CELL:
        case UI_ACCESS_DIALOG: return false;
        case UI_ACCESS_IMAGE: return box->role == UI_ROLE_IMAGE;  // canvases can have widgets on them
        default: return true;
    }
}

static void name_set(const ACCESS_BUILDER* builder, u32 index, u32 previous, UI_ACCESS_NODE* node) {
    const UI_BOX* box = &builder->context->boxes[index];
    UI_ACCESS_NAME given = ui_access_name_get(builder->context, index, previous);
    ACCESS_TEXT text;
    text.length = 0;
    text_add(&text, given.text, given.length);
    b8 has_content_name = is_whole(box, node->role) || node->role == UI_ACCESS_ROW || node->role == UI_ACCESS_COLUMN_HEADER || node->role == UI_ACCESS_CELL;
    if (node->role == UI_ACCESS_TEXT_INPUT || node->role == UI_ACCESS_TEXT_AREA || node->role == UI_ACCESS_NUMBER_INPUT) {
        node->value = box->text;
        node->value_length = box->text ? box->text_length : 0;
        node->has_caret = box->id == builder->context->focused_id;
        if (node->has_caret) {
            const UI_TEXT_EDIT_STATE* edit = &builder->context->focus_edit;
            node->caret = edit->cursor < node->value_length ? edit->cursor : node->value_length;
            node->anchor = edit->anchor < node->value_length ? edit->anchor : node->value_length;
        }
    } else if (node->role == UI_ACCESS_COMBO_BOX) {
        ACCESS_TEXT chosen;
        chosen.length = 0;
        text_collect(builder->context, index, &chosen);
        node->value = text_keep(&chosen, &node->value_length);
    } else if (!text.length && has_content_name) {
        text_collect(builder->context, index, &text);
    }
    const u32 tooltip_length = box->tooltip ? (u32)string_length(box->tooltip) : 0;
    if (!text.length) {
        text_add(&text, box->tooltip, tooltip_length);
    } else {
        node->description = box->tooltip;
        node->description_length = tooltip_length;
    }
    node->name = text_keep(&text, &node->name_length);
}

static void node_visit(ACCESS_BUILDER* builder, u32 index, u32 parent, u32 previous, b8 has_text) {
    const UI_CONTEXT* context = builder->context;
    const UI_BOX* box = &context->boxes[index];
    if (box->aria == UI_ARIA_HIDDEN || (box->flags & UI_BOX_FLAG_OVERLAY)) return;
    E_UI_ACCESS_ROLE role;
    b8 whole = false;
    if (role_get(box, &role) && builder->count < builder->capacity) {
        UI_ACCESS_NODE* node = &builder->nodes[builder->count];
        *node = (UI_ACCESS_NODE){.id = box->id, .parent = parent, .role = role};
        name_set(builder, index, previous, node);
        // Decoration: an image or canvas that nobody named, or a text that is an icon, or that the cell around it says.
        const b8 is_wanted = node->name_length ? role != UI_ACCESS_TEXT || !has_text : role != UI_ACCESS_IMAGE && role != UI_ACCESS_TEXT;
        whole = is_whole(box, role);
        if (is_wanted) {
            const f32 scale = builder->scale;
            node->rect = (UI_RECT){box->rect.x * scale, box->rect.y * scale, box->rect.w * scale, box->rect.h * scale};
            node->state = box->aria_state & ~(u32)UI_ARIA_HIGHLIGHTED;
            node->index = box->aria_index;
            node->count = box->aria_count;
            if (box->value.kind == UI_VALUE_RANGE) {
                node->has_range = true;
                node->number = box->value.value;
                node->min = box->value.min;
                node->max = box->value.max;
            } else if (box->value.kind == UI_VALUE_CHECKED) {
                node->state |= UI_ACCESS_CAN_CHECK | (box->value.checked ? UI_ACCESS_CHECKED : 0);
            }
            if (role == UI_ACCESS_PROGRESS && box->aria_count) {
                node->has_range = true;
                node->number = (f32)box->aria_index;
                node->max = (f32)box->aria_count;
            }
            if (box->flags & UI_BOX_FLAG_FOCUSABLE) node->state |= UI_ACCESS_CAN_FOCUS;
            if ((box->flags & UI_BOX_FLAG_CLICKABLE) && role != UI_ACCESS_DIALOG && !node->has_range) node->state |= UI_ACCESS_CAN_PRESS;
            if (box->flags & UI_BOX_FLAG_DISABLED) node->state |= UI_ACCESS_DISABLED;
            if (box->flags & UI_BOX_FLAG_READ_ONLY) node->state |= UI_ACCESS_READ_ONLY;
            // While typing in the filter of a dropdown, the option Enter would choose is what matters. It comes later, and the last one counts.
            if (box->id == context->focused_id || (box->aria_state & UI_ARIA_HIGHLIGHTED)) node->state |= UI_ACCESS_FOCUSED;
            parent = builder->count++;
        }
        if (role == UI_ACCESS_CELL || role == UI_ACCESS_COLUMN_HEADER) has_text = true;
    }
    u32 before = 0;
    for (u32 c = box->first_child; c != UI_INDEX_NONE; c = context->boxes[c].next_sibling) {
        // A menu that hangs on a button is read by itself.
        if (!whole || (context->boxes[c].flags & UI_BOX_FLAG_FLOATING)) node_visit(builder, c, parent, before, has_text);
        before = c;
    }
}

u32 ui_access_nodes_build(f32 scale, UI_ACCESS_NODE* out_nodes, u32 capacity) {
    const UI_CONTEXT* context = ui_context_get_current();
    if (!context || !out_nodes || !context->root) return 0;
    ACCESS_BUILDER builder = {.context = context, .scale = scale, .nodes = out_nodes, .capacity = capacity};
    u32 before = 0;
    for (u32 c = context->boxes[context->root].first_child; c != UI_INDEX_NONE; c = context->boxes[c].next_sibling) {
        node_visit(&builder, c, UI_ACCESS_NO_PARENT, before, false);
        before = c;
    }
    return builder.count;
}

void ui_access_action(E_UI_ACCESS_ACTION action, UI_ID id, f32 value) {
    const UI_BOX* box = id != UI_ID_NONE ? ui_box_from_id(id) : 0;
    if (!box || (box->flags & UI_BOX_FLAG_DISABLED)) return;
    const b8 can_focus = (box->flags & UI_BOX_FLAG_FOCUSABLE) != 0;
    if (can_focus && action != UI_ACCESS_ACTION_SHOW) ui_focus_set(id);
    switch (action) {
        case UI_ACCESS_ACTION_NONE: break;
        case UI_ACCESS_ACTION_PRESS:
            if (box->flags & UI_BOX_FLAG_CLICKABLE) ui_event_click(id);
            break;
        case UI_ACCESS_ACTION_FOCUS:
        case UI_ACCESS_ACTION_SHOW: ui_scroll_into_view(id); break;
        case UI_ACCESS_ACTION_INCREASE: ui_nav_action(UI_NAV_INCREASE); break;
        case UI_ACCESS_ACTION_DECREASE: ui_nav_action(UI_NAV_DECREASE); break;
        case UI_ACCESS_ACTION_SET_VALUE: ui_event_value(id, value); break;
    }
}
//END Nodes
