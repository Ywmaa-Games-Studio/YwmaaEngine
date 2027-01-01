#include "editor_graph_add_menu.h"

#ifdef YUI_YWMAA
#include "editor_graph_look.h"
#include "editor_theme.h"

#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#include <string.h>

#define ADD_MENU_MAX_CATEGORIES 32U

typedef struct ADD_MENU_CAT {
    const char* name;
    u32 group;
    b8 is_direct;
} ADD_MENU_CAT;

static b8 add_str_contains_ci(const char* hay, const char* needle) {
    if (!needle || !needle[0]) return true;
    if (!hay || !hay[0]) return false;
    const u64 nlen = strlen(needle);
    const u64 hlen = strlen(hay);
    if (nlen > hlen) return false;
    for (u64 i = 0; i + nlen <= hlen; ++i) {
        b8 match = true;
        for (u64 j = 0; j < nlen; ++j) {
            char a = hay[i + j];
            char b = needle[j];
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

static b8 add_item_matches(const EDITOR_GRAPH_ADD_ITEM* item, const char* filter) {
    if (!filter || !filter[0]) return true;
    return add_str_contains_ci(item->label, filter) ||
           add_str_contains_ci(item->category, filter) ||
           add_str_contains_ci(item->keywords, filter);
}

static void add_menu_divider(u32 id_salt, const UI_THEME* theme) {
    ui_push_id_u64(id_salt);
    UI_BOX* wrap = ui_box_begin("##add_div_wrap", 0);
    if (wrap) {
        wrap->size[UI_AXIS_X] = UI_GROW(1);
        wrap->layout.axis = UI_AXIS_Y;
        wrap->layout.padding = (UI_EDGES){6.0f, 3.0f, 6.0f, 3.0f};
        UI_BOX* line = ui_box_make("##add_div_line", 0);
        if (line) {
            Color div_color = theme->panel_border;
            div_color.a *= 0.7f;
            line->size[UI_AXIS_X] = UI_GROW(1);
            line->size[UI_AXIS_Y] = UI_FIXED(1.0f);
            line->style.background = div_color;
        }
        ui_box_end();
    }
    ui_pop_id();
}

static void add_menu_category_header(u32 id_salt, const char* name, const UI_THEME* theme, const UI_THEME* sizes) {
    ui_push_id_u64(id_salt);
    UI_BOX* hdr = ui_box_begin("##add_cat_hdr", 0);
    if (hdr) {
        hdr->size[UI_AXIS_X] = UI_GROW(1);
        hdr->layout.padding = (UI_EDGES){8.0f, 2.0f, 8.0f, 2.0f};
        UI_BOX* lbl = ui_label(name);
        if (lbl) {
            lbl->style.text_color = theme->text_muted;
            lbl->style.font_size = sizes->font_size * 0.85f;
        }
        ui_box_end();
    }
    ui_pop_id();
}

static b8 add_cat_eq(const char* a, const char* b) {
    const char* sa = a ? a : "";
    const char* sb = b ? b : "";
    return strcmp(sa, sb) == 0;
}

b8 editor_graph_add_menu_build(const EDITOR_GRAPH_ADD_MENU_DESC* desc, b8* out_picked, u32* out_user_index) {
    if (out_picked) *out_picked = false;
    if (out_user_index) *out_user_index = 0;
    if (!desc || !desc->menu_key || !desc->filter_key || !desc->filter_buf || desc->filter_cap == 0) return false;

    if (!ui_menu_begin(desc->menu_key, desc->anchor)) {
        return false;
    }

    const UI_THEME* theme = ui_theme_get();
    const UI_THEME* sizes = editor_sizes();

    // Keep the outer popup non-scrolling so header + search stay pinned above the scrollable list.
    UI_BOX* menu = ui_box_parent();
    const UI_ID menu_id = menu ? menu->id : ui_id_from_label(desc->menu_key);
    const f32 menu_w = desc->is_touch ? 296.0f : YMAX(248.0f, sizes->font_size * 18.0f);
    if (menu) {
        menu->flags &= ~UI_BOX_FLAG_SCROLL_Y;
        menu->size[UI_AXIS_X] = UI_FIXED(menu_w);
        menu->layout.gap = 2.0f;
    }

    // Header row
    UI_BOX* title_row = ui_box_begin("##add_title_row", 0);
    if (title_row) {
        title_row->size[UI_AXIS_X] = UI_GROW(1);
        title_row->layout.padding = (UI_EDGES){8.0f, 2.0f, 8.0f, 2.0f};
        editor_muted(ui_label(desc->title ? desc->title : "Add"));
        ui_box_end();
    }
    add_menu_divider(90001U, theme);

    // Pinned search bar with magnifying glass icon and "Search..." placeholder
    UI_BOX* srow = ui_row_begin("##add_search_row");
    if (srow) {
        srow->size[UI_AXIS_X] = UI_GROW(1);
        srow->layout.cross_align = UI_ALIGN_CENTER;
        srow->layout.gap = 0.0f;
    }
    const UI_ID filter_id = ui_id_from_label(desc->filter_key);
    const b8 is_new = desc->just_opened || !ui_box_from_id(filter_id);
    const u32 typed = ui_text_input(desc->filter_key, desc->filter_buf, desc->filter_cap);
    UI_BOX* field = ui_last_box();
    UI_BOX* sparent = ui_box_parent();
    if (field && sparent) {
        const f32 before = sizes->gap_small * 2.0f;
        const f32 icon_sz = sizes->icon_size > 0.0f ? sizes->icon_size : sizes->font_size;
        field->size[UI_AXIS_X] = UI_GROW(1);
        field->layout.padding.left = before + icon_sz + sizes->gap_small;
        ui_push_id_str(desc->filter_key);
        UI_BOX* sign = ui_box_begin("##add_search_sign", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_PASS_THROUGH);
        if (sign) {
            const f32 from = ui_direction_get() == UI_DIRECTION_RTL
                                 ? sparent->rect.x + sparent->rect.w - field->rect.x - field->rect.w
                                 : field->rect.x - sparent->rect.x;
            sign->layout.float_offset = (Vector2){{{from + before, field->rect.y - sparent->rect.y}}};
            sign->layout.gap = sizes->gap_small;
            sign->layout.cross_align = UI_ALIGN_CENTER;
            sign->size[UI_AXIS_Y] = UI_FIXED(sizes->control_height);
            editor_row_icon(UI_ICON_SEARCH, theme->text_muted);
            if (!desc->filter_buf[0]) {
                editor_muted(ui_label("Search..."));
            }
            ui_box_end();
        }
        ui_pop_id();
        ui_last_box_set(field);
    }
    ui_accessible_name(desc->search_name ? desc->search_name : "Search nodes");
    if (is_new) ui_focus_move(filter_id);
    if (srow) ui_row_end();

    add_menu_divider(90002U, theme);

    // Fixed-size scrollable body
    f32 body_h = desc->is_touch ? 320.0f : 272.0f;
    const UI_BOX* root = ui_box_root();
    if (root && root->size[UI_AXIS_Y].value > 220.0f) {
        body_h = YMIN(body_h, root->size[UI_AXIS_Y].value - 140.0f);
    }
    UI_BOX* scroll = ui_scroll_begin("##add_scroll", body_h);
    if (scroll) {
        scroll->layout.gap = 2.0f;
        scroll->layout.padding = (UI_EDGES){0.0f, 2.0f, 12.0f, 2.0f};
    }

    // Collect unique categories preserving order of first appearance.
    ADD_MENU_CAT cats[ADD_MENU_MAX_CATEGORIES];
    u32 cat_count = 0;
    for (u32 i = 0; i < desc->item_count; ++i) {
        const char* cname = desc->items[i].category ? desc->items[i].category : "General";
        b8 seen = false;
        for (u32 c = 0; c < cat_count; ++c) {
            if (add_cat_eq(cats[c].name, cname)) {
                seen = true;
                break;
            }
        }
        if (!seen && cat_count < ADD_MENU_MAX_CATEGORIES) {
            cats[cat_count].name = cname;
            cats[cat_count].group = desc->items[i].group;
            cats[cat_count].is_direct = desc->items[i].is_direct;
            cat_count++;
        }
    }

    const b8 has_icons = editor_graph_menu_has_icons();
    const b8 is_filtering = desc->filter_buf[0] != '\0';
    const b8 flat_mode = is_filtering || desc->force_flat_results;
    const b8 single_flat = !flat_mode && cat_count == 1 && desc->item_count <= 2;
    const b8 takes_first = !is_new && (typed & UI_TEXT_INPUT_SUBMITTED) && (flat_mode || single_flat);

    // Close any stale hover-opened submenu when switching into flat search/drop results.
    if (flat_mode) {
        while (ui_popup_top() != UI_ID_NONE && ui_popup_top() != menu_id) {
            ui_popup_close();
        }
    }

    b8 picked = false;
    b8 picked_by_key = false;
    u32 picked_idx = 0;

    const char* empty_text = desc->empty_label ? desc->empty_label : "(No matching nodes)";

    if (flat_mode || single_flat) {
        u32 shown_cats = 0;
        b8 any_shown = false;
        for (u32 c = 0; c < cat_count; ++c) {
            b8 cat_has_match = false;
            for (u32 i = 0; i < desc->item_count; ++i) {
                const char* cname = desc->items[i].category ? desc->items[i].category : "General";
                if (!add_cat_eq(cname, cats[c].name)) continue;
                if (add_item_matches(&desc->items[i], desc->filter_buf)) {
                    cat_has_match = true;
                    break;
                }
            }
            if (!cat_has_match) continue;
            if (shown_cats > 0) add_menu_divider(80000U + c, theme);
            if (!single_flat) add_menu_category_header(81000U + c, cats[c].name, theme, sizes);
            shown_cats++;

            for (u32 i = 0; i < desc->item_count; ++i) {
                const EDITOR_GRAPH_ADD_ITEM* item = &desc->items[i];
                const char* cname = item->category ? item->category : "General";
                if (!add_cat_eq(cname, cats[c].name)) continue;
                if (!add_item_matches(item, desc->filter_buf)) continue;
                any_shown = true;
                ui_push_id_u64(i);
                const b8 clicked = ui_menu_item_key(item->label, item->label, &(UI_MENU_ITEM_CONFIG){.icon = has_icons ? item->icon : 0});
                if (item->tooltip) ui_tooltip(item->tooltip);
                ui_pop_id();
                if (!picked && (clicked || takes_first)) {
                    picked = true;
                    picked_idx = item->user_index;
                    picked_by_key = !clicked;
                }
            }
        }
        if (!any_shown) {
            ui_menu_item_ex(empty_text, &(UI_MENU_ITEM_CONFIG){.is_disabled = true});
        }
    } else {
        u32 shown_cats = 0;
        u32 last_group = 0;
        for (u32 c = 0; c < cat_count; ++c) {
            if (shown_cats > 0 && cats[c].group != last_group) {
                add_menu_divider(70000U + c, theme);
            }
            last_group = cats[c].group;
            shown_cats++;
            ui_push_id_u64(1000U + c);
            if (cats[c].is_direct || ui_submenu_begin_key(cats[c].name, cats[c].name)) {
                UI_BOX* sub = ui_box_parent();
                if (sub && !cats[c].is_direct) {
                    sub->size[UI_AXIS_X].min = desc->is_touch ? 220.0f : 188.0f;
                    sub->size[UI_AXIS_Y].max = desc->is_touch ? 340.0f : 300.0f;
                }
                for (u32 i = 0; i < desc->item_count; ++i) {
                    const EDITOR_GRAPH_ADD_ITEM* item = &desc->items[i];
                    const char* cname = item->category ? item->category : "General";
                    if (!add_cat_eq(cname, cats[c].name)) continue;
                    ui_push_id_u64(i);
                    const b8 clicked = ui_menu_item_key(item->label, item->label, &(UI_MENU_ITEM_CONFIG){.icon = has_icons ? item->icon : 0});
                    if (item->tooltip) ui_tooltip(item->tooltip);
                    ui_pop_id();
                    if (clicked && !picked) {
                        picked = true;
                        picked_idx = item->user_index;
                    }
                }
                if (!cats[c].is_direct) ui_submenu_end();
            }
            ui_pop_id();
        }
        if (shown_cats == 0) {
            ui_menu_item_ex(empty_text, &(UI_MENU_ITEM_CONFIG){.is_disabled = true});
        }
    }

    ui_scroll_end();
    ui_menu_end();

    if (picked) {
        desc->filter_buf[0] = '\0';
        if (ui_focus_get() == filter_id) ui_focus_set(UI_ID_NONE);
        if (picked_by_key) ui_popup_close();
        if (out_picked) *out_picked = true;
        if (out_user_index) *out_user_index = picked_idx;
    }
    return true;
}

#endif
