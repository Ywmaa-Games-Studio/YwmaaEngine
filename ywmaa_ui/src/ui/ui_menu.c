#include "ui_widgets_internal.h"
#include "core/ystring.h"

#define MENU_HOVER_DELAY 0.18f  // seconds: moving across other items to a submenu doesn't close it

//START Levels
static UI_MENU_LEVEL* level_current(UI_CONTEXT* context) {
    return context->menu_depth ? &context->menu_levels[context->menu_depth - 1] : 0;
}

static void level_push(UI_CONTEXT* context, UI_MENU_LEVEL level) {
    if (context->menu_depth < UI_MAX_MENU_LEVELS) context->menu_levels[context->menu_depth++] = level;
}

static void level_pop(UI_CONTEXT* context) {
    if (context->menu_depth) context->menu_depth--;
}

// Closes the menus that were opened from this level.
static void level_close_above(UI_CONTEXT* context, const UI_MENU_LEVEL* level) {
    if (!level->is_bar && !ui_popup_is_open(level->popup)) return;
    while (context->popup_depth > 0) {
        UI_ID top = ui_popup_top();
        if (top == level->popup || (level->is_bar && !ui_box_is_inside(top, level->popup))) return;
        ui_popup_close();
    }
}

static void menus_close(UI_CONTEXT* context) {
    while (context->popup_depth > 0 && !context->popup_stack[context->popup_depth - 1].modal) ui_popup_close();
}

// True once, after the pointer has been on the item for some time.
static b8 hover_settled(UI_CONTEXT* context, const UI_BOX* item, f32 delay) {
    if (!ui_box_signal(item).hovered && context->external_hover_id != item->id) {
        if (context->menu_hover_id == item->id) context->menu_hover_id = UI_ID_NONE;
        return false;
    }
    if (context->menu_hover_id != item->id) {
        context->menu_hover_id = item->id;
        context->menu_hover_start = context->time;
        context->menu_hover_done = false;
    }
    if (context->menu_hover_done) return false;
    f32 left = delay - (f32)(context->time - context->menu_hover_start);
    if (left > 0.0f) {
        ui_redraw_after(left);
        return false;
    }
    context->menu_hover_done = true;
    return true;
}
//END Levels

//START Items
// Icon or check mark, label, shortcut, arrow.
static UI_BOX* item_build(const char* id, const char* label, u32 label_length, const UI_MENU_ITEM_CONFIG* config, b8 is_submenu) {
    const UI_THEME* theme = ui_theme_get();
    u32 flags = config->is_disabled ? UI_BOX_FLAG_DISABLED : 0;
    UI_BOX* item = ui_box_begin(id, UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE | flags);
    if (!item) return 0;
    const Color color = config->is_disabled ? ui_color_fade(theme->text_muted, 0.6f) : theme->text;
    item->role = UI_ROLE_BUTTON;
    item->aria = UI_ARIA_MENU_ITEM;
    ui_control_height_set(item);
    if (config->is_checked) item->aria_state = UI_ARIA_CAN_CHECK | UI_ARIA_CHECKED;
    item->size[UI_AXIS_X] = UI_GROW(1);
    item->layout.axis = UI_AXIS_X;
    item->layout.cross_align = UI_ALIGN_CENTER;
    item->layout.gap = ui_size_or(theme->gap_small, theme->gap);
    item->layout.padding = ui_icon_row_padding(theme, 8.0f, 4.0f);
    const f32 icon_size = ui_size_or(theme->icon_size, theme->font_size);
    item->style.background = ui_item_background(item);
    item->style.corner_radius = theme->corner_radius * 0.5f;
    if (config->is_checked) ui_part_icon(UI_ICON_CHECK, "*", color, icon_size);
    else if (config->icon) ui_part_icon(config->icon, "", color, icon_size);
    else ui_box_make(0, 0)->size[UI_AXIS_X] = UI_FIXED(icon_size);
    UI_BOX* text = ui_part_text(label, label_length, color, theme->font_size);
    if (text) text->size[UI_AXIS_X] = UI_GROW(1);
    if (config->shortcut) {
        ui_box_make(0, 0)->size[UI_AXIS_X] = UI_FIXED(theme->font_size);
        ui_part_text(config->shortcut, (u32)string_length(config->shortcut), theme->text_muted, ui_text_small(theme, 0.88f));
    }
    if (is_submenu) ui_part_icon(UI_ICON_CHEVRON_RIGHT, ">", theme->text_muted, theme->font_size);
    ui_box_end();
    return item;
}

// What every item does: the first one takes focus from the keyboard, and left and right leave the menu.
static void item_keys_update(UI_CONTEXT* context, const UI_BOX* item, b8 is_submenu) {
    const UI_MENU_LEVEL* level = level_current(context);
    if (!level || (item->flags & UI_BOX_FLAG_DISABLED)) return;
    if (context->menu_focus_id == level->popup) {
        context->menu_focus_id = UI_ID_NONE;
        ui_focus_move(item->id);
        return;  // the key that did this isn't for the item
    }
    const UI_MENU_LEVEL* outer = context->menu_depth > 1 ? level - 1 : 0;
    if (ui_box_key_pressed(item, UI_KEY_LEFT) && outer) {
        if (outer->is_bar) {
            context->menu_bar_step = -1;
        } else {
            level_close_above(context, outer);
            ui_focus_move(level->trigger);
        }
    }
    if (ui_box_key_pressed(item, UI_KEY_RIGHT) && !is_submenu && context->menu_levels[0].is_bar) context->menu_bar_step = 1;
}

b8 ui_menu_item_ex(const char* label, const UI_MENU_ITEM_CONFIG* config) { return ui_menu_item_key(label, label, config); }

b8 ui_menu_item_key(const char* key, const char* label, const UI_MENU_ITEM_CONFIG* config) {
    UI_CONTEXT* context = ui_context_get_current();
    if (!context || !label) return false;
    UI_BOX* item = item_build(key, label, ui_label_display_length(label), config ? config : &(UI_MENU_ITEM_CONFIG){0}, false);
    if (!item) return false;
    const UI_MENU_LEVEL* level = level_current(context);
    if (level && hover_settled(context, item, MENU_HOVER_DELAY)) level_close_above(context, level);
    item_keys_update(context, item, false);
    ui_last_box_set(item);
    if (!ui_box_signal(item).clicked || (item->flags & UI_BOX_FLAG_DISABLED)) return false;
    if (!config || !config->keeps_open) menus_close(context);
    return true;
}

b8 ui_menu_item(const char* label) {
    return ui_menu_item_ex(label, 0);
}
//END Items

//START Menus
static UI_BOX* menu_box_begin(const char* label) {
    UI_BOX* menu = ui_box_begin(label, UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_CLIP | UI_BOX_FLAG_POPUP | UI_BOX_FLAG_SCROLL_Y);
    if (!menu) return 0;
    const UI_BOX* root = ui_box_root();
    menu->aria = UI_ARIA_MENU;
    menu->layout.axis = UI_AXIS_Y;
    menu->layout.gap = 2.0f;
    menu->layout.padding = UI_EDGES_ALL(ui_size_or(ui_theme_get()->gap_small, 4.0f));
    menu->size[UI_AXIS_X].min = 160.0f;
    if (root) menu->size[UI_AXIS_Y].max = root->size[UI_AXIS_Y].value - root->layout.padding.top - root->layout.padding.bottom;
    ui_popup_style(menu);
    return menu;
}

b8 ui_menu_begin(const char* label, Vector2 anchor) {
    UI_CONTEXT* context = ui_context_get_current();
    UI_ID id = ui_id_from_label(label);
    if (!context || !ui_popup_is_open(id)) return false;
    UI_BOX* menu = menu_box_begin(label);
    if (!menu) return false;
    menu->layout.float_anchor = UI_FLOAT_WINDOW;
    menu->layout.float_offset = anchor;
    level_push(context, (UI_MENU_LEVEL){.popup = id});
    return true;
}

void ui_menu_end(void) {
    level_pop(ui_context_get_current());
    ui_box_end();
}

b8 ui_context_menu_begin(const char* label, UI_BOX* target) {
    UI_CONTEXT* context = ui_context_get_current();
    if (!target) target = ui_last_box();
    if (!context || !target) return false;
    target->flags |= UI_BOX_FLAG_CONTEXT_MENU;
    UI_ID id = ui_id_from_label(label);
    Vector2 point;
    if (ui_context_menu_requested(target, &point)) {
        ui_popup_open(id);
        context->context_menu_open_point = point;
        if (context->nav_active) context->menu_focus_id = id;
    }
    return ui_menu_begin(label, context->context_menu_open_point);
}

UI_BOX* ui_menu_bar_begin(const char* label) {
    UI_CONTEXT* context = ui_context_get_current();
    UI_BOX* bar = ui_box_begin(label, 0);
    if (!context || !bar) return 0;
    bar->aria = UI_ARIA_MENU_BAR;
    bar->layout.axis = UI_AXIS_X;
    bar->layout.gap = 2.0f;
    bar->size[UI_AXIS_X] = UI_GROW(1);
    level_push(context, (UI_MENU_LEVEL){.popup = bar->id, .is_bar = true});
    context->menu_bar_count = 0;
    return bar;
}

void ui_menu_bar_end(void) {
    UI_CONTEXT* context = ui_context_get_current();
    if (!context) return;
    const UI_MENU_LEVEL* level = level_current(context);
    const u32 count = context->menu_bar_count;
    if (level && context->menu_bar_step && count) {
        u32 open = 0;
        while (open < count && !ui_popup_is_open(context->menu_bar_ids[open])) open++;
        if (open < count) {
            u32 next = (open + count + (u32)context->menu_bar_step) % count;
            level_close_above(context, level);
            ui_popup_open(context->menu_bar_ids[next]);
            context->menu_focus_id = context->menu_bar_ids[next];
            ui_redraw_after(0.0f);
        }
    }
    context->menu_bar_step = 0;
    level_pop(context);
    ui_box_end();
}

static UI_BOX* bar_item_build(const char* label, b8 is_open) {
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* item = ui_box_make("##item", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE);
    if (!item) return 0;
    item->role = UI_ROLE_BUTTON;
    item->aria = UI_ARIA_MENU_ITEM;
    ui_control_height_set(item);
    item->layout.padding = ui_control_padding(theme, 10.0f, 3.0f);
    item->style.background = is_open ? ui_color_or(theme->item_hot, theme->button_hot) : ui_item_background(item);
    item->style.corner_radius = theme->corner_radius * 0.5f;
    item->style.text_color = theme->text;
    item->style.font_size = theme->font_size;
    ui_box_text_set_n(item, label, ui_label_display_length(label));
    return item;
}

b8 ui_submenu_begin(const char* label) { return ui_submenu_begin_key(label, label); }

b8 ui_submenu_begin_key(const char* key, const char* label) {
    UI_CONTEXT* context = ui_context_get_current();
    if (!context || !context->menu_depth || !label) return false;
    const UI_MENU_LEVEL level = *level_current(context);
    // Holds the item and the menu, so that a press on the item isn't one outside the menu.
    UI_BOX* holder = ui_box_begin(key, 0);
    if (!holder) return false;
    holder->layout.axis = UI_AXIS_Y;
    if (!level.is_bar) holder->size[UI_AXIS_X] = UI_GROW(1);
    const UI_ID id = holder->id;
    b8 is_open = ui_popup_is_open(id);
    UI_BOX* item = level.is_bar ? bar_item_build(label, is_open) : item_build("##item", label, ui_label_display_length(label), &(UI_MENU_ITEM_CONFIG){0}, true);
    if (!item) {
        ui_box_end();
        return false;
    }

    b8 opens = false, by_key = false;
    b8 was_clicked = ui_box_signal(item).clicked;
    if (level.is_bar) {
        // Once a menu is open, pointing at another one is enough.
        b8 any_open = context->popup_depth > 0 && ui_box_is_inside(ui_popup_top(), level.popup);
        if (context->menu_bar_count < UI_MAX_MENU_BAR) context->menu_bar_ids[context->menu_bar_count++] = id;
        b8 is_pointed_at = hover_settled(context, item, 0.0f) && any_open;
        if (was_clicked && is_open) level_close_above(context, &level);
        by_key = !is_open && (ui_box_key_pressed(item, UI_KEY_DOWN) || (was_clicked && ui_box_key_pressed(item, UI_KEY_ENTER)));
        opens = !is_open && (was_clicked || is_pointed_at || by_key);
    } else {
        item_keys_update(context, item, true);
        by_key = !is_open && (ui_box_key_pressed(item, UI_KEY_RIGHT) || (was_clicked && ui_box_key_pressed(item, UI_KEY_ENTER)));
        opens = !is_open && (was_clicked || hover_settled(context, item, MENU_HOVER_DELAY) || by_key);
    }
    if (opens) {
        level_close_above(context, &level);
        ui_popup_open(id);
        if (by_key) context->menu_focus_id = id;
    }
    is_open = ui_popup_is_open(id);
    item->aria_state = UI_ARIA_HAS_MENU | UI_ARIA_CAN_EXPAND | (is_open ? UI_ARIA_EXPANDED : 0);

    UI_BOX* menu = is_open ? menu_box_begin("##menu") : 0;
    if (!menu) {
        ui_box_end();
        return false;
    }
    menu->layout.float_anchor = level.is_bar ? UI_FLOAT_BELOW : UI_FLOAT_BESIDE;
    menu->layout.float_offset = level.is_bar ? (Vector2){{{0.0f, 2.0f}}} : (Vector2){{{2.0f, -4.0f}}};
    level_push(context, (UI_MENU_LEVEL){.popup = id, .trigger = item->id});
    return true;
}

void ui_submenu_end(void) {
    level_pop(ui_context_get_current());
    ui_box_end();  // the menu
    ui_box_end();  // the holder
}
//END Menus

//START Dropdown with a filter
static u8 to_lower(u8 c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static b8 text_matches(const char* text, const char* filter) {
    if (!filter[0]) return true;
    for (; *text; ++text) {
        u32 i = 0;
        while (filter[i] && to_lower((u8)text[i]) == to_lower((u8)filter[i])) i++;
        if (!filter[i]) return true;
    }
    return false;
}

b8 ui_combo(const char* label, i32* selected, const char* const* items, u32 item_count) {
    return ui_combo_details(label, selected, items, 0, item_count);
}

b8 ui_combo_details(const char* label, i32* selected, const char* const* items, const char* const* details, u32 item_count) {
    const UI_THEME* theme = ui_theme_get();
    UI_CONTEXT* context = ui_context_get_current();
    if (!context || !selected || !items) return false;
    UI_BOX* holder = ui_box_begin(label, 0);
    if (!holder) return false;
    holder->layout.axis = UI_AXIS_Y;
    holder->size[UI_AXIS_X] = UI_GROW(1);
    const UI_ID id = holder->id;
    b8 has_selection = *selected >= 0 && (u32)*selected < item_count && items[*selected];
    UI_BOX* trigger = ui_dropdown_trigger(has_selection ? items[*selected] : "", ui_popup_is_open(id));

    if (trigger && ui_box_signal(trigger).clicked) {
        if (ui_popup_is_open(id)) {
            ui_popup_close();
        } else {
            ui_popup_open(id);
            context->combo_id = id;
            context->combo_filter[0] = 0;
            context->combo_highlight = has_selection ? (u32)*selected : 0;
        }
    }
    b8 changed = false;
    u32* matches = ui_popup_is_open(id) && context->combo_id == id ? ui_frame_allocate(sizeof(u32) * (item_count + 1)) : 0;
    if (!matches) {
        ui_box_end();
        ui_last_box_set(trigger);
        return false;
    }

    UI_BOX* popup = ui_box_begin("##popup", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_CLIP | UI_BOX_FLAG_POPUP);
    popup->layout.axis = UI_AXIS_Y;
    popup->layout.gap = ui_size_or(theme->gap_small, 4.0f);
    popup->layout.padding = UI_EDGES_ALL(popup->layout.gap);
    popup->layout.float_anchor = UI_FLOAT_BELOW;
    popup->layout.float_offset.y = 2.0f;
    const f32 least = details ? theme->font_size * 24.0f : 180.0f;
    popup->size[UI_AXIS_X] = UI_FIXED(trigger && trigger->rect.w > least ? trigger->rect.w : least);
    ui_popup_style(popup);

    const UI_ID input_id = ui_id_from_label("##filter");
    const b8 is_new = !ui_box_from_id(input_id);  // just opened: the key that did it isn't for the items
    if (is_new) ui_focus_move(input_id);
    u32 typed = ui_text_input("##filter", context->combo_filter, UI_COMBO_FILTER);
    ui_accessible_name(ui_word("ui.filter", "Filter"));
    const UI_BOX* input = ui_box_from_id(input_id);
    u32 match_count = 0;
    for (u32 i = 0; i < item_count; ++i) {
        if (items[i] && (text_matches(items[i], context->combo_filter) || (details && details[i] && text_matches(details[i], context->combo_filter)))) matches[match_count++] = i;
    }
    u32* highlight = &context->combo_highlight;
    b8 moved = false;
    if (typed & UI_TEXT_INPUT_CHANGED) {
        *highlight = 0;
        moved = true;
    }
    if (ui_box_key_pressed(input, UI_KEY_DOWN) && *highlight + 1 < match_count) moved = true, ++*highlight;
    if (ui_box_key_pressed(input, UI_KEY_UP) && *highlight > 0) moved = true, --*highlight;
    i32 chosen = !is_new && (typed & UI_TEXT_INPUT_SUBMITTED) && *highlight < match_count ? (i32)matches[*highlight] : -1;

    if (match_count) {
        const f32 row = ui_control_row_height((f32)(i32)(theme->font_size * 1.9f)), height = row * (f32)match_count < 260.0f ? row * (f32)match_count + 8.0f : 260.0f;
        UI_VLIST_RANGE range = ui_vlist_begin("##items", match_count, row, height);
        UI_BOX* list = ui_box_parent();
        if (list) list->aria = UI_ARIA_LIST_BOX;
        b8 is_first = list && list->rect.h <= 0.0f;
        f32 top = row * (f32)*highlight, scroll = list ? list->scroll[UI_AXIS_Y] : 0.0f;
        if (list && (moved || is_first)) {
            f32 view = height - 8.0f;
            f32 target = top < scroll ? top : top + row > scroll + view ? top + row - view : scroll;
            if (target != scroll) ui_scroll_set(list, 0.0f, target);
            ui_redraw_after(0.0f);  // the rows for the new place
        }
        for (u32 i = range.first; i < range.last; ++i) {
            ui_push_id_u64(matches[i]);
            const char* text = items[matches[i]];
            const char* detail = details ? details[matches[i]] : 0;
            UI_BOX* item = detail ? ui_box_begin("##item", UI_BOX_FLAG_CLICKABLE) : ui_box_make("##item", UI_BOX_FLAG_CLICKABLE);
            item->role = UI_ROLE_BUTTON;
            item->aria = UI_ARIA_OPTION;
            item->aria_state = UI_ARIA_CAN_SELECT | ((i32)matches[i] == *selected ? UI_ARIA_SELECTED : 0) | (i == *highlight ? UI_ARIA_HIGHLIGHTED : 0);
            item->size[UI_AXIS_X] = UI_GROW(1);
            item->size[UI_AXIS_Y] = UI_FIXED(row);
            item->layout.padding = ui_control_padding(theme, 8.0f, 1.0f);
            item->style.background = (i32)matches[i] == *selected ? ui_selected_background() : i == *highlight ? ui_color_or(theme->item_hot, theme->button_hot) : ui_item_background(item);
            item->style.corner_radius = theme->corner_radius * 0.6f;
            item->style.text_color = theme->button_text;
            item->style.font_size = theme->font_size;
            item->style.text_max_lines = 1;
            if (detail) {
                item->layout.axis = UI_AXIS_X;
                item->layout.cross_align = UI_ALIGN_CENTER;
                item->layout.gap = 8.0f;
                // The name has all the room it needs before its folder has any.
                UI_BOX* name = ui_part_text(text, (u32)string_length(text), theme->button_text, theme->font_size);
                if (name) name->style.text_max_lines = 1;
                UI_BOX* place = ui_part_text(detail, (u32)string_length(detail), theme->text_muted, theme->font_size * 0.85f);
                if (place) {
                    place->size[UI_AXIS_X] = UI_GROW(1);
                    place->style.text_align = UI_TEXT_ALIGN_END;
                    place->style.text_max_lines = 1;
                }
                ui_box_end();
            } else {
                ui_box_text_set(item, text);
            }
            if (ui_box_signal(item).clicked) chosen = (i32)matches[i];
            ui_pop_id();
        }
        ui_vlist_end();
    } else {
        UI_BOX* none = ui_part_text("-", 1, theme->text_muted, theme->font_size);
        if (none) none->layout.padding = UI_EDGES_ALL(8.0f);
    }
    ui_box_end();

    if (chosen >= 0) {
        changed = chosen != *selected;
        *selected = chosen;
        ui_popup_close();
        if (trigger) ui_focus_move(trigger->id);
    }
    ui_box_end();
    ui_last_box_set(trigger);
    return changed;
}
//END Dropdown with a filter
