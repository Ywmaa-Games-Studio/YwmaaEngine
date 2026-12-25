#include "ui_dock.h"
#include "ui_core.h"
#include "ui_widgets_internal.h"
#include "core/ymemory.h"
#include "core/ystring.h"

#include <stdio.h>

static f32 clamp_ratio(f32 r) {
    if (r < 0.1f) return 0.1f;
    if (r > 0.9f) return 0.9f;
    return r;
}

//START Tree
static u64 reachable_from(const UI_DOCK_SPACE* dock, u32 node, u64 seen) {
    if (node >= dock->node_count || (seen & (1ull << node))) return seen;
    seen |= 1ull << node;
    const UI_DOCK_NODE* n = &dock->nodes[node];
    if (n->type != UI_DOCK_SPLIT_X && n->type != UI_DOCK_SPLIT_Y) return seen;
    return reachable_from(dock, n->right, reachable_from(dock, n->left, seen));
}

// A bit for every node that is in the tree or in a window.
static u64 nodes_used(const UI_DOCK_SPACE* dock) {
    u64 used = reachable_from(dock, dock->root, 0);
    for (u32 i = 0; i < dock->float_count; ++i) used = reachable_from(dock, dock->floats[i].root, used);
    return used;
}

static u32 node_alloc(UI_DOCK_SPACE* dock) {
    if (!dock) return UI_DOCK_NONE;
    u64 used = nodes_used(dock);
    u32 idx = 0;
    while (idx < dock->node_count && (dock->nodes[idx].type != UI_DOCK_EMPTY || (used & (1ull << idx)))) idx++;
    if (idx >= UI_DOCK_MAX_NODES) return UI_DOCK_NONE;
    if (idx == dock->node_count) dock->node_count++;
    dock->nodes[idx] = (UI_DOCK_NODE){.type = UI_DOCK_TABS, .left = UI_DOCK_NONE, .right = UI_DOCK_NONE, .ratio = 0.5f};
    return idx;
}

static void node_free(UI_DOCK_SPACE* dock, u32 node) {
    dock->nodes[node] = (UI_DOCK_NODE){.type = UI_DOCK_EMPTY, .left = UI_DOCK_NONE, .right = UI_DOCK_NONE, .ratio = 0.5f};
}

static u32 node_parent(const UI_DOCK_SPACE* dock, u32 node) {
    for (u32 i = 0; i < dock->node_count; ++i) {
        const UI_DOCK_NODE* n = &dock->nodes[i];
        if ((n->type == UI_DOCK_SPLIT_X || n->type == UI_DOCK_SPLIT_Y) && (n->left == node || n->right == node)) return i;
    }
    return UI_DOCK_NONE;
}

// Whatever led to a node leads to another one now.
static void node_replace(UI_DOCK_SPACE* dock, u32 node, u32 with) {
    u32 parent = node_parent(dock, node);
    if (parent != UI_DOCK_NONE) {
        if (dock->nodes[parent].left == node) dock->nodes[parent].left = with;
        else dock->nodes[parent].right = with;
        return;
    }
    if (dock->root == node) dock->root = with;
    for (u32 i = 0; i < dock->float_count; ++i) {
        if (dock->floats[i].root == node) dock->floats[i].root = with;
    }
}

static void tab_insert(UI_DOCK_NODE* node, u32 pane_id, u32 index) {
    if (index > node->tab_count) index = node->tab_count;
    for (u32 i = node->tab_count; i > index; --i) node->tab_ids[i] = node->tab_ids[i - 1];
    node->tab_ids[index] = pane_id;
    node->tab_count++;
    node->active_tab = (i32)index;
}

static void tab_remove(UI_DOCK_NODE* node, u32 index) {
    for (u32 i = index; i + 1 < node->tab_count; ++i) node->tab_ids[i] = node->tab_ids[i + 1];
    node->tab_count--;
    if (node->active_tab > (i32)index || node->active_tab >= (i32)node->tab_count) node->active_tab--;
    if (node->active_tab < 0) node->active_tab = 0;
}

// Takes a pane out, and its node too if that was the last one. The root stays, even when empty.
static void pane_remove(UI_DOCK_SPACE* dock, u32 node, u32 pane_id) {
    UI_DOCK_NODE* n = &dock->nodes[node];
    for (u32 i = 0; i < n->tab_count; ++i) {
        if (n->tab_ids[i] == pane_id) {
            tab_remove(n, i);
            break;
        }
    }
    if (n->tab_count > 0) return;
    u32 parent = node_parent(dock, node);
    if (parent != UI_DOCK_NONE) {
        const UI_DOCK_NODE* p = &dock->nodes[parent];
        node_replace(dock, parent, p->left == node ? p->right : p->left);
        node_free(dock, parent);
        node_free(dock, node);
        return;
    }
    for (u32 i = 0; i < dock->float_count; ++i) {
        if (dock->floats[i].root != node) continue;
        for (; i + 1 < dock->float_count; ++i) dock->floats[i] = dock->floats[i + 1];
        dock->float_count--;
        node_free(dock, node);
        return;
    }
}

void ui_dock_init(UI_DOCK_SPACE* dock) {
    if (!dock) return;
    yzero_memory(dock, sizeof(UI_DOCK_SPACE));
    dock->root = node_alloc(dock);
}

u32 ui_dock_split(UI_DOCK_SPACE* dock, u32 node, E_UI_AXIS axis, f32 ratio, u32* out_first, u32* out_second) {
    if (!dock || node >= dock->node_count) return UI_DOCK_NONE;
    u32 first = node_alloc(dock);
    u32 second = node_alloc(dock);
    if (first == UI_DOCK_NONE || second == UI_DOCK_NONE) return UI_DOCK_NONE;

    // Move existing tabs into the first child.
    UI_DOCK_NODE* parent = &dock->nodes[node];
    dock->nodes[first].type = UI_DOCK_TABS;
    dock->nodes[first].active_tab = parent->active_tab;
    dock->nodes[first].tab_count = parent->tab_count;
    for (u32 i = 0; i < parent->tab_count; ++i) {
        dock->nodes[first].tab_ids[i] = parent->tab_ids[i];
    }

    dock->nodes[second].type = UI_DOCK_TABS;
    parent->type = axis == UI_AXIS_X ? UI_DOCK_SPLIT_X : UI_DOCK_SPLIT_Y;
    parent->ratio = clamp_ratio(ratio);
    parent->left = first;
    parent->right = second;
    parent->tab_count = 0;
    parent->active_tab = 0;

    if (out_first) *out_first = first;
    if (out_second) *out_second = second;
    return node;
}

void ui_dock_add_tab(UI_DOCK_SPACE* dock, u32 node, u32 pane_id) {
    if (!dock || node >= dock->node_count) return;
    UI_DOCK_NODE* n = &dock->nodes[node];
    if (n->type == UI_DOCK_EMPTY) n->type = UI_DOCK_TABS;
    if (n->type != UI_DOCK_TABS || n->tab_count >= UI_DOCK_MAX_TABS) return;
    n->tab_ids[n->tab_count++] = pane_id;
}

u32 ui_dock_find(const UI_DOCK_SPACE* dock, u32 pane_id) {
    if (!dock) return UI_DOCK_NONE;
    u64 used = nodes_used(dock);
    for (u32 i = 0; i < dock->node_count; ++i) {
        const UI_DOCK_NODE* node = &dock->nodes[i];
        if (!(used & (1ull << i)) || node->type != UI_DOCK_TABS) continue;
        for (u32 t = 0; t < node->tab_count; ++t) {
            if (node->tab_ids[t] == pane_id) return i;
        }
    }
    return UI_DOCK_NONE;
}

// Puts a node next to another one, both as the sides of a new split.
static void split_insert(UI_DOCK_SPACE* dock, u32 split, u32 node, u32 added, E_UI_DOCK_SIDE side) {
    node_replace(dock, node, split);
    b8 is_first = side == UI_DOCK_LEFT || side == UI_DOCK_TOP;
    dock->nodes[split].type = side == UI_DOCK_LEFT || side == UI_DOCK_RIGHT ? UI_DOCK_SPLIT_X : UI_DOCK_SPLIT_Y;
    dock->nodes[split].left = is_first ? added : node;
    dock->nodes[split].right = is_first ? node : added;
}

b8 ui_dock_place(UI_DOCK_SPACE* dock, u32 pane_id, u32 node, E_UI_DOCK_SIDE side, u32 index) {
    if (!dock || node >= dock->node_count || !(nodes_used(dock) & (1ull << node)) || dock->nodes[node].type != UI_DOCK_TABS) return false;
    UI_DOCK_NODE* target = &dock->nodes[node];
    const u32 from = ui_dock_find(dock, pane_id);
    if (side == UI_DOCK_CENTER) {
        if (from == node) {
            u32 at = 0;
            while (target->tab_ids[at] != pane_id) at++;
            tab_remove(target, at);
            tab_insert(target, pane_id, index > at ? index - 1 : index);
            return true;
        }
        if (target->tab_count >= UI_DOCK_MAX_TABS) return false;
        tab_insert(target, pane_id, index);
        if (from != UI_DOCK_NONE) pane_remove(dock, from, pane_id);
        return true;
    }

    if (from == node && target->tab_count == 1) return false;  // next to itself
    if (target->tab_count == 0) return ui_dock_place(dock, pane_id, node, UI_DOCK_CENTER, 0);
    u32 split = node_alloc(dock), added = node_alloc(dock);
    if (split == UI_DOCK_NONE || added == UI_DOCK_NONE) {
        if (split != UI_DOCK_NONE) node_free(dock, split);
        return false;
    }
    if (from != UI_DOCK_NONE) pane_remove(dock, from, pane_id);
    split_insert(dock, split, node, added, side);
    tab_insert(&dock->nodes[added], pane_id, 0);
    return true;
}

b8 ui_dock_float(UI_DOCK_SPACE* dock, u32 pane_id, Vector2 position, Vector2 size) {
    if (!dock) return false;
    u32 from = ui_dock_find(dock, pane_id);
    // Alone in its window: only the window moves.
    for (u32 i = 0; i < dock->float_count; ++i) {
        if (dock->floats[i].root != from || dock->nodes[from].type != UI_DOCK_TABS || dock->nodes[from].tab_count != 1) continue;
        if (dock->floats[i].is_system) dock->floats[i].size = size;
        dock->floats[i].is_system = false;
        dock->floats[i].position = position;
        return true;
    }
    if (dock->float_count >= UI_DOCK_MAX_FLOATS) return false;
    u32 root = node_alloc(dock);
    if (root == UI_DOCK_NONE) return false;
    if (from != UI_DOCK_NONE) pane_remove(dock, from, pane_id);
    tab_insert(&dock->nodes[root], pane_id, 0);
    u32 number = 0;
    for (u32 i = 0; i < dock->float_count; ++i) {
        if (dock->floats[i].number == number) number++, i = (u32)-1;
    }
    dock->floats[dock->float_count++] = (UI_DOCK_FLOAT){.number = number, .root = root, .position = position, .size = size, .home_pane = UI_DOCK_NONE};
    return true;
}

//START Windows of the system
// What is next to a pane, to find the place again.
static void home_find(const UI_DOCK_SPACE* dock, u32 pane_id, UI_DOCK_FLOAT* out) {
    out->home_pane = UI_DOCK_NONE;
    const u32 node = ui_dock_find(dock, pane_id);
    if (node == UI_DOCK_NONE) return;
    const UI_DOCK_NODE* n = &dock->nodes[node];
    if (n->tab_count > 1) {
        u32 index = 0;
        while (n->tab_ids[index] != pane_id) index++;
        out->home_side = UI_DOCK_CENTER;
        out->home_index = index;
        out->home_pane = n->tab_ids[index > 0 ? index - 1 : 1];
        return;
    }
    const u32 parent = node_parent(dock, node);
    if (parent == UI_DOCK_NONE) return;
    const UI_DOCK_NODE* p = &dock->nodes[parent];
    const b8 is_first = p->left == node;
    out->home_side = p->type == UI_DOCK_SPLIT_X ? (is_first ? UI_DOCK_LEFT : UI_DOCK_RIGHT) : (is_first ? UI_DOCK_TOP : UI_DOCK_BOTTOM);
    out->home_ratio = p->ratio;
    out->home_levels = 0;
    u32 sibling = is_first ? p->right : p->left;
    for (; dock->nodes[sibling].type != UI_DOCK_TABS && out->home_levels < UI_DOCK_MAX_NODES; sibling = dock->nodes[sibling].left) out->home_levels++;
    if (dock->nodes[sibling].tab_count > 0) out->home_pane = dock->nodes[sibling].tab_ids[0];
}

b8 ui_dock_float_system(UI_DOCK_SPACE* dock, u32 pane_id, const Vector2* position, Vector2 size) {
    if (!dock) return false;
    const u32 from = ui_dock_find(dock, pane_id);
    UI_DOCK_FLOAT* window = 0;
    for (u32 i = 0; i < dock->float_count; ++i) {
        if (dock->floats[i].root == from && dock->nodes[from].type == UI_DOCK_TABS && dock->nodes[from].tab_count == 1) window = &dock->floats[i];
    }
    if (window && window->is_system && !position) return true;
    if (window) {
        if (!window->is_system) window->size = size;
    } else {
        UI_DOCK_FLOAT home = {0};
        home_find(dock, pane_id, &home);
        if (!ui_dock_float(dock, pane_id, (Vector2){0}, size)) return false;
        window = &dock->floats[dock->float_count - 1];
        home.number = window->number;
        home.root = window->root;
        home.size = size;
        *window = home;
    }
    window->is_system = true;
    window->must_place = window->has_position = position != 0;
    if (position) window->position = *position;
    return true;
}

static void float_remove(UI_DOCK_SPACE* dock, u32 index) {
    for (u32 i = index; i + 1 < dock->float_count; ++i) dock->floats[i] = dock->floats[i + 1];
    dock->float_count--;
}

// A bit for every node that the UI's own window shows, with the windows inside it.
static u64 nodes_inside(const UI_DOCK_SPACE* dock) {
    u64 nodes = reachable_from(dock, dock->root, 0);
    for (u32 i = 0; i < dock->float_count; ++i) {
        if (!dock->floats[i].is_system) nodes = reachable_from(dock, dock->floats[i].root, nodes);
    }
    return nodes;
}

// Puts a pane with the tabs of the preferred node, or of any other inside that has room.
static b8 pane_return(UI_DOCK_SPACE* dock, u32 pane_id, u32 preferred, u32 index) {
    if (preferred != UI_DOCK_NONE && ui_dock_place(dock, pane_id, preferred, UI_DOCK_CENTER, index)) return true;
    for (u64 nodes = nodes_inside(dock); nodes; nodes &= nodes - 1) {
        if (ui_dock_place(dock, pane_id, (u32)__builtin_ctzll(nodes), UI_DOCK_CENTER, UI_DOCK_MAX_TABS)) return true;
    }
    return false;
}

void ui_dock_window_return(UI_DOCK_SPACE* dock, u32 index) {
    if (!dock || index >= dock->float_count || !dock->floats[index].is_system) return;
    const UI_DOCK_FLOAT window = dock->floats[index];
    const u64 own = reachable_from(dock, window.root, 0);
    u32 home = window.home_pane == UI_DOCK_NONE ? UI_DOCK_NONE : ui_dock_find(dock, window.home_pane);
    if (home != UI_DOCK_NONE && (own & (1ull << home))) home = UI_DOCK_NONE;

    // As it is, with all of its splits.
    const UI_DOCK_NODE* root = &dock->nodes[dock->root];
    if (root->type == UI_DOCK_TABS && root->tab_count == 0) {
        const u32 empty = dock->root;
        float_remove(dock, index);
        dock->root = window.root;
        node_free(dock, empty);
        return;
    }
    if (home != UI_DOCK_NONE && window.home_side != UI_DOCK_CENTER) {
        const u32 split = node_alloc(dock);
        if (split != UI_DOCK_NONE) {
            for (u32 i = 0; i < window.home_levels && node_parent(dock, home) != UI_DOCK_NONE; ++i) home = node_parent(dock, home);
            float_remove(dock, index);
            split_insert(dock, split, home, window.root, (E_UI_DOCK_SIDE)window.home_side);
            dock->nodes[split].ratio = clamp_ratio(window.home_ratio);
            return;
        }
    }

    u32 panes[UI_DOCK_MAX_NODES], count = 0, active = UI_DOCK_NONE;
    for (u64 nodes = own; nodes; nodes &= nodes - 1) {
        const UI_DOCK_NODE* node = &dock->nodes[__builtin_ctzll(nodes)];
        for (u32 i = 0; node->type == UI_DOCK_TABS && i < node->tab_count && count < UI_DOCK_MAX_NODES; ++i) {
            if (active == UI_DOCK_NONE && (i32)i == node->active_tab) active = node->tab_ids[i];
            panes[count++] = node->tab_ids[i];
        }
    }
    b8 has_room = true;
    for (u32 i = 0; i < count && has_room; ++i) has_room = pane_return(dock, panes[i], home, window.home_index + i);
    if (active != UI_DOCK_NONE) ui_dock_show(dock, active);
    for (u32 i = 0; i < dock->float_count && !has_room; ++i) {
        if (dock->floats[i].number != window.number) continue;
        dock->floats[i].is_system = false;
        dock->floats[i].position = (Vector2){{{40.0f, 40.0f}}};
    }
}
//END Windows of the system

void ui_dock_close(UI_DOCK_SPACE* dock, u32 pane_id) {
    u32 node = ui_dock_find(dock, pane_id);
    if (node != UI_DOCK_NONE) pane_remove(dock, node, pane_id);
}

b8 ui_dock_show(UI_DOCK_SPACE* dock, u32 pane_id) {
    if (!dock) return false;
    u32 node = ui_dock_find(dock, pane_id);
    if (node != UI_DOCK_NONE) {
        for (u32 i = 0; i < dock->nodes[node].tab_count; ++i) {
            if (dock->nodes[node].tab_ids[i] == pane_id) dock->nodes[node].active_tab = (i32)i;
        }
        return true;
    }
    u64 used = nodes_used(dock);
    for (u32 i = 0; i < dock->node_count; ++i) {
        if ((used & (1ull << i)) && ui_dock_place(dock, pane_id, i, UI_DOCK_CENTER, UI_DOCK_MAX_TABS)) return true;
    }
    return false;
}
//END Tree

//START Drawing
#define DOCK_TAB_WIDTH 180.0f      // at most
#define DOCK_DRAG_START 5.0f       // how far a tab is pulled before it moves
#define DOCK_TOUCH_DRAG_START 10.0f  // the same for a finger, which trembles
#define DOCK_SIDE 0.25f            // how much of a pane belongs to each side

#define DOCK_EDGE 6.0f             // to resize a window of the system that has no title bar

typedef struct DOCK_TARGET {
    u32 node, index, window;
    E_UI_DOCK_SIDE side;
    UI_RECT rect;  // what to show
} DOCK_TARGET;

typedef struct DOCK_RENDER {
    UI_DOCK_SPACE* dock;
    const UI_DOCK_CONFIG* config;
    UI_ID id;
    b8 is_rtl;
    UI_CONTEXT* main;           // the one the dock is in
    const UI_WINDOWS* windows;  // 0: only that one
    const UI_DOCK_FLOAT* window;  // of the system, that is being built. 0: main
    // In the window that is being built.
    b8 is_dragging, is_released;
    // Done after everything is built.
    u32 close_pane, float_pane, return_pane;
    Vector2 float_size;
    u32 returned[UI_DOCK_MAX_FLOATS + 1], returned_count;  // numbers of the windows whose panes go back
    u32 drop_pane;
    b8 drop_has_target, drop_is_main;
    DOCK_TARGET drop_target;
    Vector2 drop_point;
} DOCK_RENDER;

static const char* pane_title(const DOCK_RENDER* r, u32 pane_id) { return r->config->titles ? r->config->titles[pane_id] : "Pane"; }

// Panes and tabs keep their IDs wherever they are, so moving one doesn't reset what is in it or next to it.
static void node_id_push(const DOCK_RENDER* r, u32 node) {
    ui_push_id_absolute(r->id);
    ui_push_id_u64(node);
}

static void pane_id_push(const DOCK_RENDER* r, u32 pane_id) {
    ui_push_id_absolute(r->id);
    ui_push_id_u64(0x100000000ull | pane_id);
}

static void id_pop(void) {
    ui_pop_id();
    ui_pop_id();
}

static f32 tab_width(const char* title, u32 length, f32 font_size, f32 rest) {
    const UI_CONFIG* config = &ui_context_get_current()->config;
    if (!config->measure_text) return DOCK_TAB_WIDTH;
    UI_TEXT_DESC desc = {.text = title, .length = length, .font_size = font_size};
    // A browser may use a wider font than the one measured here.
    f32 width = config->measure_text(config->measure_user_data, &desc, 0.0f).x * (ui_in_html_scope() ? 1.25f : 1.0f) + 2.0f + rest;
    return width < DOCK_TAB_WIDTH ? width : DOCK_TAB_WIDTH;
}

// The tab that the system drags, if it is one of this dock.
static const UI_HOST_DRAG* system_drag_get(const DOCK_RENDER* r) {
    if (!r->windows || r->main->dock_system_drag != r->dock) return 0;
    return r->windows->drag_get(r->windows->user_data);
}

// The box that follows the pointer.
static void drag_name_build(void* data) {
    const UI_THEME* theme = ui_theme_get();
    const char* title = data;
    UI_BOX* name = ui_box_begin("##dock_tab", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_TOPMOST | UI_BOX_FLAG_PASS_THROUGH);
    ui_popup_style(name);
    name->layout.float_anchor = UI_FLOAT_WINDOW;
    name->layout.padding = (UI_EDGES){8.0f, 4.0f, 8.0f, 4.0f};
    ui_part_text(title, ui_label_display_length(title), theme->button_text, theme->font_size * 0.9f);
    ui_box_end();
}

static Vector2 pane_size(const DOCK_RENDER* r, u32 pane_id);

static void tab_build(DOCK_RENDER* r, UI_DOCK_NODE* node, u32 index) {
    const UI_THEME* theme = ui_theme_get();
    UI_CONTEXT* context = ui_context_get_current();
    const u32 pane = node->tab_ids[index];
    const char* title = pane_title(r, pane);
    const u32 length = ui_label_display_length(title);
    const b8 is_active = (i32)index == node->active_tab, can_close = r->config->can_close, can_move = r->config->can_move;
    const f32 font_size = theme->font_size * 0.9f;

    pane_id_push(r, pane);
    UI_BOX* tab = ui_box_begin("##tab", UI_BOX_FLAG_CLIP);
    tab->layout.axis = UI_AXIS_X;
    tab->layout.cross_align = UI_ALIGN_CENTER;
    tab->size[UI_AXIS_X] = UI_GROW(1);
    tab->size[UI_AXIS_X].max = tab_width(title, length, font_size, 16.0f + (can_close ? font_size + 12.0f : 0.0f) + theme->border_width * 2.0f);
    tab->style.corner_radius = theme->corner_radius * 0.6f;
    tab->style.border_width = theme->border_width;
    tab->style.border_color = is_active ? theme->accent : theme->panel_border;

    UI_BOX* button = ui_box_make("##button", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_FOCUSABLE | (can_move ? UI_BOX_FLAG_DRAGGABLE : 0));
    UI_SIGNAL signal = ui_box_signal(button);
    button->role = UI_ROLE_BUTTON;
    button->aria = UI_ARIA_TAB;
    button->aria_state = UI_ARIA_CAN_SELECT | (is_active ? UI_ARIA_SELECTED : 0);
    button->layout.padding = (UI_EDGES){8.0f, 3.0f, 8.0f, 3.0f};
    button->size[UI_AXIS_X] = UI_GROW(1);
    button->style.text_color = is_active ? theme->text : theme->text_muted;
    button->style.font_size = font_size;
    button->style.text_max_lines = 1;
    ui_box_text_set_n(button, title, length);
    tab->style.background = is_active ? theme->tab_active : ui_quiet_background(button);
    if (signal.clicked) node->active_tab = (i32)index;
    i32 step = (ui_box_key_pressed(button, UI_KEY_RIGHT) && index + 1 < node->tab_count) - (ui_box_key_pressed(button, UI_KEY_LEFT) && index > 0);
    if (step) {
        node->active_tab = (i32)index + step;
        pane_id_push(r, node->tab_ids[index + (u32)step]);
        ui_push_id_absolute(ui_id_from_label("##tab"));
        ui_focus_move(ui_id_from_label("##button"));
        ui_pop_id();
        id_pop();
    }
    if (can_close && signal.middle_clicked) r->close_pane = pane;

    if (can_move) {
        Vector2 point, moved;
        u32 drag = ui_box_drag(button, &point, &moved);
        b8 is_mine = context->dock_drag == r->dock && context->dock_drag_pane == pane;
        if (drag & UI_DRAG_STARTED) {
            node->active_tab = (i32)index;
            is_mine = context->dock_drag_over = false;
        }
        if (drag && system_drag_get(r)) context->dock_drag_over = true;
        if (context->dock_drag_over) drag = 0;
        const f32 start = context->press_is_touch ? DOCK_TOUCH_DRAG_START : DOCK_DRAG_START;
        if (drag && !is_mine && moved.x * moved.x + moved.y * moved.y > start * start) {
            is_mine = true;
            ui_haptic(UI_HAPTIC_LONG_PRESS);
            // It takes a moment, and may be refused: until system_drag_get says something, it is dragged here.
            if (r->windows && r->windows->drag_begin(r->windows->user_data, drag_name_build, (void*)title)) {
                r->main->dock_system_drag = r->dock;
                r->main->dock_system_pane = pane;
                r->main->dock_system_size = pane_size(r, pane);
            }
        }
        if (drag && is_mine) {
            context->dock_drag = r->dock;
            context->dock_drag_pane = pane;
            context->dock_drag_point = (Vector2){{{point.x + moved.x, point.y + moved.y}}};
            r->is_dragging = true;
            r->is_released = (drag & UI_DRAG_RELEASED) != 0;
        }
    }
    if ((can_move || can_close) && ui_context_menu_begin("##tab_menu", button)) {
        const b8 is_alone = r->window && r->dock->nodes[r->window->root].type == UI_DOCK_TABS && node->tab_count == 1;
        if (can_move && !is_alone && ui_menu_item_key("##float", ui_word("ui.open_in_window", "Open in a window"), 0)) {
            r->float_pane = pane;
            r->float_size = pane_size(r, pane);
        }
        if (can_move && r->window && ui_menu_item_key("##return", ui_word("ui.back_to_main_window", "Back to the main window"), 0)) r->return_pane = pane;
        if (can_close && ui_menu_item_key("##close", ui_word("ui.close", "Close"), 0)) r->close_pane = pane;
        ui_menu_end();
    }
    if (can_close && ui_icon_button("##close", UI_ICON_X, "x")) r->close_pane = pane;
    ui_box_end();
    id_pop();
}

static void tabs_node_build(DOCK_RENDER* r, u32 node_idx) {
    const UI_THEME* theme = ui_theme_get();
    UI_DOCK_NODE* node = &r->dock->nodes[node_idx];
    node_id_push(r, node_idx);
    UI_BOX* pane = ui_box_begin("##pane", UI_BOX_FLAG_CLIP);
    if (!pane) {
        id_pop();
        return;
    }
    pane->layout.axis = UI_AXIS_Y;
    pane->layout.gap = 4.0f;
    pane->layout.padding = UI_EDGES_ALL(6.0f);
    pane->layout.direction = r->is_rtl ? UI_DIRECTION_RTL : UI_DIRECTION_LTR;
    pane->size[UI_AXIS_X] = pane->size[UI_AXIS_Y] = UI_GROW(1);
    pane->style.background = theme->panel_background;
    pane->style.border_color = theme->panel_border;
    pane->style.border_width = theme->border_width;
    pane->style.corner_radius = theme->corner_radius;
    if (node->active_tab >= (i32)node->tab_count) node->active_tab = (i32)node->tab_count - 1;
    if (node->active_tab < 0) node->active_tab = 0;

    if (node->tab_count > 0) {
        UI_BOX* tabs = ui_box_begin("##tabs", 0);
        tabs->aria = UI_ARIA_TAB_LIST;
        tabs->layout.axis = UI_AXIS_X;
        tabs->layout.gap = 4.0f;
        tabs->size[UI_AXIS_X] = UI_GROW(1);
        for (u32 i = 0; i < node->tab_count; ++i) tab_build(r, node, i);
        ui_box_end();

        u32 pane_id = node->tab_ids[node->active_tab];
        pane_id_push(r, pane_id);
        UI_BOX* content = ui_box_begin("##content", UI_BOX_FLAG_CLIP);
        content->layout.axis = UI_AXIS_Y;
        content->layout.gap = 4.0f;
        content->size[UI_AXIS_X] = content->size[UI_AXIS_Y] = UI_GROW(1);
        if (r->config->draw_pane) r->config->draw_pane(pane_id, r->config->user_data);
        ui_box_end();
        id_pop();
    }
    ui_box_end();
    id_pop();
}

static void node_build(DOCK_RENDER* r, u32 node_idx) {
    UI_DOCK_SPACE* dock = r->dock;
    if (node_idx >= dock->node_count) return;
    UI_DOCK_NODE* node = &dock->nodes[node_idx];
    if (node->type == UI_DOCK_TABS) tabs_node_build(r, node_idx);
    if (node->type != UI_DOCK_SPLIT_X && node->type != UI_DOCK_SPLIT_Y) return;

    const UI_THEME* theme = ui_theme_get();
    UI_CONTEXT* context = ui_context_get_current();
    const E_UI_AXIS axis = node->type == UI_DOCK_SPLIT_X ? UI_AXIS_X : UI_AXIS_Y, cross = axis == UI_AXIS_X ? UI_AXIS_Y : UI_AXIS_X;
    node_id_push(r, node_idx);
    UI_BOX* split = ui_box_begin("##split", UI_BOX_FLAG_CLIP);
    if (!split) {
        id_pop();
        return;
    }
    split->layout.axis = axis;
    split->layout.direction = UI_DIRECTION_LTR;  // left and right are what they say
    split->size[UI_AXIS_X] = split->size[UI_AXIS_Y] = UI_GROW(1);

    UI_BOX* first = ui_box_begin("##first", UI_BOX_FLAG_CLIP);
    first->layout.axis = UI_AXIS_Y;
    first->size[axis] = UI_GROW(clamp_ratio(node->ratio));
    first->size[cross] = UI_GROW(1);
    node_build(r, node->left);
    ui_box_end();

    UI_BOX* bar = ui_box_make("##splitter", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_DRAGGABLE);
    UI_SIGNAL sig = ui_box_signal(bar);
    bar->style.cursor = axis == UI_AXIS_X ? UI_CURSOR_RESIZE_HORIZONTAL : UI_CURSOR_RESIZE_VERTICAL;
    bar->size[axis] = UI_FIXED(6.0f);
    bar->size[cross] = UI_GROW(1);
    bar->style.background = sig.hovered || sig.pressed ? theme->accent : theme->panel_border;
    f32 extent = axis == UI_AXIS_X ? split->rect.w : split->rect.h;
    if (extent <= 10.0f) extent = 600.0f;
    f32 dx = 0.0f, dy = 0.0f;
    if (ui_box_external_drag(bar, &dx, &dy)) {
        node->ratio = clamp_ratio(node->ratio + (axis == UI_AXIS_X ? dx : dy) / extent);
    } else if (sig.pressed) {
        f32 origin = axis == UI_AXIS_X ? split->rect.x : split->rect.y;
        f32 pointer = axis == UI_AXIS_X ? context->pointer.position.x : context->pointer.position.y;
        node->ratio = clamp_ratio((pointer - origin) / extent);
    }

    UI_BOX* second = ui_box_begin("##second", UI_BOX_FLAG_CLIP);
    second->layout.axis = UI_AXIS_Y;
    second->size[axis] = UI_GROW(1.0f - clamp_ratio(node->ratio));
    second->size[cross] = UI_GROW(1);
    node_build(r, node->right);
    ui_box_end();
    ui_box_end();
    id_pop();
}

static void float_build(DOCK_RENDER* r, UI_DOCK_FLOAT* window) {
    b8 is_open = true;
    ui_root_scope_begin();
    ui_push_id_absolute(r->id);
    ui_push_id_u64(0x200000000ull | window->number);
    UI_WINDOW_CONFIG config = {.position = &window->position, .size = &window->size, .open = r->config->can_close ? &is_open : 0, .is_resizable = true, .min_size = {{{180.0f, 120.0f}}}};
    if (ui_window_begin_ex("##dock_window", &config)) {
        UI_BOX* body = ui_box_parent();
        body->flags &= ~(u32)UI_BOX_FLAG_SCROLL_Y;
        body->layout.padding = UI_EDGES_ALL(0.0f);
        node_build(r, window->root);
        ui_window_end();
    }
    id_pop();
    ui_root_scope_end();
    if (!is_open) r->close_pane = 0x80000000u | window->number;
}

static b8 is_inside(UI_RECT r, Vector2 p) { return p.x >= r.x && p.y >= r.y && p.x < r.x + r.w && p.y < r.y + r.h; }

// How far in front the window around a box is. 0: in none.
static u32 window_rank(const UI_CONTEXT* context, const UI_BOX* box) {
    for (u32 b = (u32)(box - context->boxes); b; b = context->boxes[b].parent) {
        if (!(context->boxes[b].flags & UI_BOX_FLAG_WINDOW)) continue;
        for (u32 i = 0; i < context->window_count; ++i) {
            if (context->window_order[i] == context->boxes[b].id) return i + 1;
        }
    }
    return 0;
}

static u32 tab_index_at(const DOCK_RENDER* r, const UI_DOCK_NODE* node, Vector2 p, UI_RECT* out_mark) {
    u32 index = 0;
    for (u32 i = 0; i < node->tab_count; ++i) {
        pane_id_push(r, node->tab_ids[i]);
        const UI_BOX* tab = ui_box_from_id(ui_id_from_label("##tab"));
        id_pop();
        if (!tab) continue;
        const f32 middle = tab->rect.x + tab->rect.w * 0.5f;
        const b8 is_after = r->is_rtl ? p.x < middle : p.x > middle;
        if (is_after) index = i + 1;
        if (is_after || i == 0) *out_mark = (UI_RECT){(is_after != r->is_rtl ? tab->rect.x + tab->rect.w : tab->rect.x - 4.0f), tab->rect.y, 4.0f, tab->rect.h};
    }
    return index;
}

static b8 target_find(const DOCK_RENDER* r, u32 pane_id, Vector2 p, DOCK_TARGET* out) {
    const UI_CONTEXT* context = ui_context_get_current();
    const u64 used = r->window ? reachable_from(r->dock, r->window->root, 0) : r->windows ? nodes_inside(r->dock) : nodes_used(r->dock);
    const u32 from = ui_dock_find(r->dock, pane_id);
    b8 found = false;
    for (u32 i = 0; i < r->dock->node_count; ++i) {
        const UI_DOCK_NODE* node = &r->dock->nodes[i];
        if (!(used & (1ull << i)) || node->type != UI_DOCK_TABS) continue;
        node_id_push(r, i);
        const UI_BOX* pane = ui_box_from_id(ui_id_from_label("##pane"));
        id_pop();
        if (!pane || !is_inside(pane->rect, p)) continue;
        u32 window = window_rank(context, pane);
        if (found && window <= out->window) continue;
        found = true;

        const UI_RECT rect = pane->rect;
        *out = (DOCK_TARGET){.node = i, .index = node->tab_count, .window = window, .side = UI_DOCK_CENTER, .rect = rect};
        UI_RECT mark = {0};
        u32 index = tab_index_at(r, node, p, &mark);
        if (mark.h > 0.0f && p.y < mark.y + mark.h + 4.0f) {
            out->index = index;
            out->rect = mark;
            continue;
        }
        if (node->tab_count == 0 || (from == i && node->tab_count == 1)) continue;
        const f32 near[4] = {(p.x - rect.x) / rect.w, (rect.x + rect.w - p.x) / rect.w, (p.y - rect.y) / rect.h, (rect.y + rect.h - p.y) / rect.h};
        u32 side = 0;
        for (u32 s = 1; s < 4; ++s) {
            if (near[s] < near[side]) side = s;
        }
        if (near[side] >= DOCK_SIDE) continue;
        out->side = (E_UI_DOCK_SIDE)(UI_DOCK_LEFT + side);
        if (side < 2) out->rect.w *= 0.5f;
        else out->rect.h *= 0.5f;
        if (side == 1) out->rect.x += out->rect.w;
        if (side == 3) out->rect.y += out->rect.h;
    }
    return found;
}

// Where the tab would go, and its title next to the pointer. Either may be 0.
static void drag_preview_build(const DOCK_TARGET* target, const char* title, Vector2 p) {
    const UI_THEME* theme = ui_theme_get();
    ui_root_scope_begin();
    if (ui_backend_resolve(UI_BACKEND_AUTO) == UI_BACKEND_HTML) ui_html_scope_begin();
    if (target) {
        UI_BOX* area = ui_box_make("##dock_target", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_TOPMOST | UI_BOX_FLAG_PASS_THROUGH);
        area->layout.float_anchor = UI_FLOAT_WINDOW;
        area->layout.float_offset = (Vector2){{{target->rect.x, target->rect.y}}};
        area->size[UI_AXIS_X] = UI_FIXED(target->rect.w);
        area->size[UI_AXIS_Y] = UI_FIXED(target->rect.h);
        area->style.background = ui_color_fade(theme->accent, target->rect.w > 8.0f ? 0.3f : 1.0f);
        area->style.border_color = theme->accent;
        area->style.border_width = 2.0f;
        area->style.corner_radius = target->rect.w > 8.0f ? theme->corner_radius : 2.0f;
    }
    if (title) {
        drag_name_build((void*)title);
        UI_BOX* name = ui_box_from_id(ui_id_from_label("##dock_tab"));
        if (name) name->layout.float_offset = (Vector2){{{p.x + 12.0f, p.y + 14.0f}}};
    }
    ui_html_scope_end();
    ui_root_scope_end();
}

// The size of a pane as it is now.
static Vector2 pane_size(const DOCK_RENDER* r, u32 pane_id) {
    node_id_push(r, ui_dock_find(r->dock, pane_id));
    const UI_BOX* pane = ui_box_from_id(ui_id_from_label("##pane"));
    id_pop();
    Vector2 size = {{{320.0f, 260.0f}}};
    if (pane && pane->rect.w > 0.0f) size = (Vector2){{{ui_clamp(pane->rect.w, 220.0f, 480.0f), ui_clamp(pane->rect.h + 32.0f, 180.0f, 400.0f)}}};
    return size;
}

static void pane_float(const DOCK_RENDER* r, u32 pane_id, Vector2 position) {
    const Vector2 size = pane_size(r, pane_id);
    const UI_BOX* root = ui_box_root();
    if (root) {
        // All of it on the screen, or at least its title bar.
        const f32 right = root->size[UI_AXIS_X].value - size.x - 8.0f, bottom = root->size[UI_AXIS_Y].value - size.y - 8.0f;
        position.x = ui_clamp(position.x, 0.0f, right > 0.0f ? right : 0.0f);
        position.y = ui_clamp(position.y, 0.0f, bottom > 0.0f ? bottom : 0.0f);
    }
    ui_dock_float(r->dock, pane_id, position, size);
}

// False if that is where it already is.
static b8 target_is_new(const UI_DOCK_SPACE* dock, u32 pane_id, const DOCK_TARGET* target) {
    if (target->side != UI_DOCK_CENTER || ui_dock_find(dock, pane_id) != target->node) return true;
    const UI_DOCK_NODE* node = &dock->nodes[target->node];
    u32 at = 0;
    while (node->tab_ids[at] != pane_id) at++;
    return target->index != at && target->index != at + 1;
}

static void drop_remember(DOCK_RENDER* r, u32 pane, Vector2 point, const DOCK_TARGET* target) {
    r->drop_pane = pane;
    r->drop_has_target = target != 0;
    if (target) r->drop_target = *target;
    r->drop_is_main = r->window == 0;
    r->drop_point = point;
}

// Shows where a dragged tab would go in the window that is being built, whose key this is.
static void drag_show(DOCK_RENDER* r, u64 key) {
    UI_CONTEXT* context = ui_context_get_current();
    DOCK_TARGET target;
    const UI_HOST_DRAG* drag = system_drag_get(r);
    if (drag) {
        context->dock_drag = 0;
        if (drag->window != key || drag->state == UI_HOST_DRAG_CANCELLED) return;
        const u32 pane = r->main->dock_system_pane;
        const b8 found = target_find(r, pane, drag->position, &target);
        if (drag->state == UI_HOST_DRAG_DROPPED) drop_remember(r, pane, drag->position, found ? &target : 0);
        else if (found) drag_preview_build(&target, 0, drag->position);  // the system shows the title
        return;
    }
    if (context->dock_drag != r->dock) return;
    if (!r->is_dragging) {
        context->dock_drag = 0;  // cancelled
        return;
    }
    const u32 pane = context->dock_drag_pane;
    const Vector2 point = context->dock_drag_point;
    const b8 found = target_find(r, pane, point, &target);
    if (r->is_released) {
        drop_remember(r, pane, point, found ? &target : 0);
        context->dock_drag = 0;
    } else {
        drag_preview_build(found ? &target : 0, pane_title(r, pane), point);
    }
}

//START Windows of the system
static u32 first_pane(const UI_DOCK_SPACE* dock, u32 node) {
    while (dock->nodes[node].type == UI_DOCK_SPLIT_X || dock->nodes[node].type == UI_DOCK_SPLIT_Y) node = dock->nodes[node].left;
    const UI_DOCK_NODE* n = &dock->nodes[node];
    if (n->tab_count == 0) return UI_DOCK_NONE;
    return n->tab_ids[n->active_tab >= 0 && n->active_tab < (i32)n->tab_count ? n->active_tab : 0];
}

// True when it is to be closed.
static b8 title_bar_build(const DOCK_RENDER* r, const char* title) {
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* bar = ui_box_begin("##title_bar", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_DRAGGABLE);
    bar->layout.axis = UI_AXIS_X;
    bar->layout.cross_align = UI_ALIGN_CENTER;
    bar->layout.gap = 6.0f;
    bar->layout.padding = (UI_EDGES){14.0f, 4.0f, 14.0f, 4.0f};
    bar->layout.direction = r->is_rtl ? UI_DIRECTION_RTL : UI_DIRECTION_LTR;
    bar->size[UI_AXIS_X] = UI_GROW(1);
    bar->style.background = theme->window_title_bg;
    Vector2 point, moved;
    const u32 drag = ui_box_drag(bar, &point, &moved);
    if ((drag & UI_DRAG_HELD) && moved.x * moved.x + moved.y * moved.y > 4.0f) r->windows->move_begin(r->windows->user_data);
    ui_part_text(title, (u32)string_length(title), theme->text, theme->font_size * 0.9f);
    UI_BOX* space = ui_box_make("##space", UI_BOX_FLAG_PASS_THROUGH);
    space->size[UI_AXIS_X] = UI_GROW(1);
    const b8 is_closed = ui_icon_button("##close", UI_ICON_X, "x");
    ui_box_end();
    return is_closed;
}

static void resize_edges_build(const DOCK_RENDER* r, Vector2 size) {
    static const struct { const char* label; u32 edges; E_UI_CURSOR cursor; } places[8] = {
        {"##edge_left", UI_WINDOW_EDGE_LEFT, UI_CURSOR_RESIZE_HORIZONTAL}, {"##edge_right", UI_WINDOW_EDGE_RIGHT, UI_CURSOR_RESIZE_HORIZONTAL},
        {"##edge_top", UI_WINDOW_EDGE_TOP, UI_CURSOR_RESIZE_VERTICAL}, {"##edge_bottom", UI_WINDOW_EDGE_BOTTOM, UI_CURSOR_RESIZE_VERTICAL},
        // The corners are on top.
        {"##edge_top_left", UI_WINDOW_EDGE_TOP | UI_WINDOW_EDGE_LEFT, UI_CURSOR_RESIZE_NWSE},
        {"##edge_bottom_right", UI_WINDOW_EDGE_BOTTOM | UI_WINDOW_EDGE_RIGHT, UI_CURSOR_RESIZE_NWSE},
        {"##edge_top_right", UI_WINDOW_EDGE_TOP | UI_WINDOW_EDGE_RIGHT, UI_CURSOR_RESIZE_NESW},
        {"##edge_bottom_left", UI_WINDOW_EDGE_BOTTOM | UI_WINDOW_EDGE_LEFT, UI_CURSOR_RESIZE_NESW},
    };
    ui_root_scope_begin();
    for (u32 i = 0; i < 8; ++i) {
        const u32 edges = places[i].edges;
        const f32 thick = i < 4 ? DOCK_EDGE : DOCK_EDGE * 2.0f;
        const b8 has_x = (edges & (UI_WINDOW_EDGE_LEFT | UI_WINDOW_EDGE_RIGHT)) != 0, has_y = (edges & (UI_WINDOW_EDGE_TOP | UI_WINDOW_EDGE_BOTTOM)) != 0;
        UI_BOX* edge = ui_box_make(places[i].label, UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_DRAGGABLE | UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_TOPMOST);
        edge->layout.float_anchor = UI_FLOAT_WINDOW;
        edge->layout.float_offset = (Vector2){{{edges & UI_WINDOW_EDGE_RIGHT ? size.x - thick : 0.0f, edges & UI_WINDOW_EDGE_BOTTOM ? size.y - thick : 0.0f}}};
        edge->size[UI_AXIS_X] = UI_FIXED(has_x ? thick : size.x);
        edge->size[UI_AXIS_Y] = UI_FIXED(has_y ? thick : size.y);
        edge->style.cursor = places[i].cursor;
        if (ui_box_signal(edge).press_started) r->windows->resize_begin(r->windows->user_data, edges);
    }
    ui_root_scope_end();
}

static void system_window_build(DOCK_RENDER* r, UI_DOCK_FLOAT* window) {
    char title[128] = {0};
    const u32 pane = first_pane(r->dock, window->root);
    if (pane != UI_DOCK_NONE) {
        const char* label = pane_title(r, pane);
        const u32 length = ui_label_display_length(label);
        string_ncopy(title, label, length < sizeof(title) - 1 ? length : sizeof(title) - 1);
    }
    const UI_SYSTEM_WINDOW_CONFIG config = {.title = title, .size = window->size, .min_size = {{{220.0f, 140.0f}}}, .has_position = window->has_position,
                                            .position = window->position, .is_placed_again = window->must_place};
    const u64 key = (r->id * 0x9E3779B97F4A7C15ull) << 8 | (window->number + 1);
    UI_SYSTEM_WINDOW_INFO info;
    if (!r->windows->begin(r->windows->user_data, key, &config, &info)) {
        window->is_system = false;
        window->position = (Vector2){{{120.0f, 100.0f}}};
        return;
    }
    if (!window->must_place) {
        if (!info.is_maximized) window->size = info.size;
        if (info.position_known) window->position = info.position;
        window->has_position = info.position_known;
    }
    window->must_place = false;

    r->window = window;
    r->is_dragging = r->is_released = false;
    const UI_THEME* theme = ui_theme_get();
    UI_BOX* root = ui_box_begin("##system_window", 0);
    root->layout.axis = UI_AXIS_Y;
    root->size[UI_AXIS_X] = root->size[UI_AXIS_Y] = UI_GROW(1);
    root->style.background = theme->panel_background;
    b8 is_closed = info.close_requested;
    if (info.needs_title_bar) is_closed |= title_bar_build(r, title);
    node_build(r, window->root);
    drag_show(r, key);
    ui_box_end();
    if (info.needs_title_bar && !info.is_maximized) resize_edges_build(r, info.size);
    r->windows->end(r->windows->user_data);
    r->window = 0;
    if (is_closed) r->returned[r->returned_count++] = window->number;
}

static void system_windows_apply(DOCK_RENDER* r) {
    UI_DOCK_SPACE* dock = r->dock;
    if (r->return_pane != UI_DOCK_NONE) {
        const u32 node = ui_dock_find(dock, r->return_pane);
        for (u32 i = 0; i < dock->float_count; ++i) {
            // The last pane goes back to its place.
            if (dock->floats[i].root == node && dock->nodes[node].tab_count == 1) r->returned[r->returned_count++] = dock->floats[i].number;
        }
        if (r->returned_count == 0) pane_return(dock, r->return_pane, UI_DOCK_NONE, 0);
    }
    for (u32 n = 0; n < r->returned_count; ++n) {
        for (u32 i = 0; i < dock->float_count; ++i) {
            if (dock->floats[i].number != r->returned[n] || !dock->floats[i].is_system) continue;
            ui_dock_window_return(dock, i);
            break;
        }
    }
    const UI_HOST_DRAG* drag = system_drag_get(r);
    if (!drag || drag->state == UI_HOST_DRAG_ACTIVE) return;
    const u32 pane = r->main->dock_system_pane;
    if (drag->state == UI_HOST_DRAG_DROPPED && drag->window == UI_HOST_WINDOW_OUTSIDE && ui_dock_find(dock, pane) != UI_DOCK_NONE) {
        // The tab stays under the pointer.
        const Vector2 position = {{{drag->desktop_position.x - 40.0f, drag->desktop_position.y - 12.0f}}};
        ui_dock_float_system(dock, pane, drag->desktop_known ? &position : 0, r->main->dock_system_size);
    }
    r->main->dock_system_drag = 0;
}
//END Windows of the system

static void changes_apply(DOCK_RENDER* r) {
    UI_DOCK_SPACE* dock = r->dock;
    if (r->drop_pane != UI_DOCK_NONE && ui_dock_find(dock, r->drop_pane) != UI_DOCK_NONE) {
        const DOCK_TARGET* target = &r->drop_target;
        const b8 is_new = r->drop_has_target && target_is_new(dock, r->drop_pane, target);
        if (r->drop_has_target && ui_dock_place(dock, r->drop_pane, target->node, target->side, target->index) && is_new) ui_haptic(UI_HAPTIC_PRESS);
        if (!r->drop_has_target && r->drop_is_main) {
            const UI_BOX* root = ui_box_root();
            const UI_RECT screen = {0.0f, 0.0f, root ? root->size[UI_AXIS_X].value : 0.0f, root ? root->size[UI_AXIS_Y].value : 0.0f};
            // Outside, when the system didn't want to drag it.
            if (r->windows && root && !is_inside(screen, r->drop_point)) ui_dock_float_system(dock, r->drop_pane, 0, pane_size(r, r->drop_pane));
            else pane_float(r, r->drop_pane, (Vector2){{{r->drop_point.x - 40.0f, r->drop_point.y - 12.0f}}});
        }
    }
    if (r->float_pane != UI_DOCK_NONE && r->windows) {
        ui_dock_float_system(dock, r->float_pane, 0, r->float_size);
    } else if (r->float_pane != UI_DOCK_NONE) {
        f32 step = (f32)dock->float_count * 24.0f;
        pane_float(r, r->float_pane, (Vector2){{{120.0f + step, 100.0f + step}}});
    }
    if (r->close_pane != UI_DOCK_NONE && !(r->close_pane & 0x80000000u)) ui_dock_close(dock, r->close_pane);
    for (u32 i = 0; i < dock->float_count && r->close_pane != UI_DOCK_NONE && (r->close_pane & 0x80000000u); ++i) {
        if (dock->floats[i].number != (r->close_pane & 0x7FFFFFFFu)) continue;
        for (u64 inside = reachable_from(dock, dock->floats[i].root, 0); inside; inside &= inside - 1) node_free(dock, (u32)__builtin_ctzll(inside));
        float_remove(dock, i);
        break;
    }
    system_windows_apply(r);
}

void ui_dock_render_ex(UI_DOCK_SPACE* dock, const char* label, const UI_DOCK_CONFIG* config) {
    if (!dock || !config || dock->node_count == 0) return;
    UI_BOX* root = ui_box_begin(label, 0);
    if (!root) return;
    root->layout.axis = UI_AXIS_Y;
    root->size[UI_AXIS_X] = UI_GROW(1);
    root->size[UI_AXIS_Y] = UI_GROW(1);
    UI_CONTEXT* context = ui_context_get_current();
    DOCK_RENDER r = {.dock = dock, .config = config, .id = root->id, .is_rtl = ui_box_is_rtl(root), .main = context, .windows = context->config.windows,
                     .close_pane = UI_DOCK_NONE, .float_pane = UI_DOCK_NONE, .return_pane = UI_DOCK_NONE, .drop_pane = UI_DOCK_NONE};
    if (r.windows) {
        for (u32 i = 0; i < dock->float_count; ++i) {
            if (dock->floats[i].is_system) system_window_build(&r, &dock->floats[i]);
        }
        r.is_dragging = r.is_released = false;
    }
    node_build(&r, dock->root);
    for (u32 i = 0; i < dock->float_count; ++i) {
        if (!r.windows || !dock->floats[i].is_system) float_build(&r, &dock->floats[i]);
    }
    drag_show(&r, UI_HOST_WINDOW_MAIN);
    changes_apply(&r);
    ui_box_end();
}

void ui_dock_render(UI_DOCK_SPACE* dock, const char* label, const char* const* pane_titles,
                    PFN_ui_dock_draw_pane draw_pane, void* user_data) {
    ui_dock_render_ex(dock, label, &(UI_DOCK_CONFIG){.titles = pane_titles, .draw_pane = draw_pane, .user_data = user_data});
}
//END Drawing

//START Serialization
// Format: "<node_count> <root>", one line per node: "<type> <ratio> <active_tab> <left> <right> <tab_count> [tab_ids...]",
// and one per window: "window <number> <root> <x> <y> <width> <height>". One of the system is "system" with the same, then
// "<has_position> <home_pane> <home_side> <home_index> <home_levels> <home_ratio>".
u32 ui_dock_serialize(const UI_DOCK_SPACE* dock, char* out, u32 capacity) {
    if (!dock || !out || capacity == 0) return 0;
    u32 pos = 0;
    int n = snprintf(out + pos, capacity - pos, "%u %u\n", dock->node_count, dock->root);
    if (n < 0 || (u32)n >= capacity - pos) return pos;
    pos += (u32)n;
    for (u32 i = 0; i < dock->node_count; ++i) {
        const UI_DOCK_NODE* node = &dock->nodes[i];
        n = snprintf(out + pos, capacity - pos, "%u %.4f %d %u %u %u",
                     (u32)node->type, (double)node->ratio, node->active_tab,
                     node->left, node->right, node->tab_count);
        if (n < 0 || (u32)n >= capacity - pos) return pos;
        pos += (u32)n;
        for (u32 t = 0; t < node->tab_count; ++t) {
            n = snprintf(out + pos, capacity - pos, " %u", node->tab_ids[t]);
            if (n < 0 || (u32)n >= capacity - pos) return pos;
            pos += (u32)n;
        }
        if (pos + 1 < capacity) out[pos++] = '\n';
    }
    for (u32 i = 0; i < dock->float_count; ++i) {
        const UI_DOCK_FLOAT* window = &dock->floats[i];
        n = snprintf(out + pos, capacity - pos, "%s %u %u %.1f %.1f %.1f %.1f", window->is_system ? "system" : "window", window->number, window->root,
                     (double)window->position.x, (double)window->position.y, (double)window->size.x, (double)window->size.y);
        if (n < 0 || (u32)n >= capacity - pos) return pos;
        pos += (u32)n;
        if (window->is_system) {
            n = snprintf(out + pos, capacity - pos, " %u %u %u %u %u %.4f", (u32)window->has_position, window->home_pane, window->home_side,
                         window->home_index, window->home_levels, (double)window->home_ratio);
            if (n < 0 || (u32)n >= capacity - pos) return pos;
            pos += (u32)n;
        }
        n = snprintf(out + pos, capacity - pos, "\n");
        if (n < 0 || (u32)n >= capacity - pos) return pos;
        pos += (u32)n;
    }
    if (pos < capacity) out[pos] = 0;
    return pos;
}

// Every node is led to at most once, so there are no loops, and every split has two sides.
static b8 is_tree_valid(const UI_DOCK_SPACE* dock) {
    u64 led_to = 0;
    for (u32 i = 0; i < dock->node_count + 1 + dock->float_count; ++i) {
        u32 links[2] = {UI_DOCK_NONE, UI_DOCK_NONE};
        if (i < dock->node_count) {
            const UI_DOCK_NODE* node = &dock->nodes[i];
            if (node->type != UI_DOCK_SPLIT_X && node->type != UI_DOCK_SPLIT_Y) continue;
            links[0] = node->left, links[1] = node->right;
        } else {
            links[0] = links[1] = i == dock->node_count ? dock->root : dock->floats[i - dock->node_count - 1].root;
        }
        for (u32 l = 0; l < (i < dock->node_count ? 2u : 1u); ++l) {
            if (links[l] >= dock->node_count || (led_to & (1ull << links[l]))) return false;
            led_to |= 1ull << links[l];
        }
    }
    return true;
}

b8 ui_dock_deserialize(UI_DOCK_SPACE* dock, const char* text) {
    if (!dock || !text) return false;
    UI_DOCK_SPACE temp;
    yzero_memory(&temp, sizeof(temp));
    const char* p = text;
    int consumed = 0;
    if (sscanf(p, "%u %u%n", &temp.node_count, &temp.root, &consumed) != 2) return false;
    if (temp.node_count == 0 || temp.node_count > UI_DOCK_MAX_NODES || temp.root >= temp.node_count) return false;
    p += consumed;
    for (u32 i = 0; i < temp.node_count; ++i) {
        UI_DOCK_NODE* node = &temp.nodes[i];
        u32 type = 0;
        if (sscanf(p, "%u %f %d %u %u %u%n", &type, &node->ratio, &node->active_tab,
                   &node->left, &node->right, &node->tab_count, &consumed) != 6) return false;
        if (type > UI_DOCK_TABS || node->tab_count > UI_DOCK_MAX_TABS) return false;
        node->type = (E_UI_DOCK_NODE_TYPE)type;
        node->ratio = clamp_ratio(node->ratio);
        p += consumed;
        for (u32 t = 0; t < node->tab_count; ++t) {
            if (sscanf(p, "%u%n", &node->tab_ids[t], &consumed) != 1) return false;
            p += consumed;
        }
    }
    // Absent in layouts saved before there were windows.
    while (temp.float_count < UI_DOCK_MAX_FLOATS) {
        UI_DOCK_FLOAT window = {.home_pane = UI_DOCK_NONE};
        char kind[8] = {0};
        if (sscanf(p, " %7s %u %u %f %f %f %f%n", kind, &window.number, &window.root, &window.position.x, &window.position.y, &window.size.x, &window.size.y, &consumed) != 7) break;
        p += consumed;
        if (strings_equal(kind, "system")) {
            u32 has_position = 0;
            if (sscanf(p, "%u %u %u %u %u %f%n", &has_position, &window.home_pane, &window.home_side, &window.home_index, &window.home_levels, &window.home_ratio, &consumed) != 6) return false;
            if (window.home_side > UI_DOCK_BOTTOM || window.number > 0xFE) return false;
            p += consumed;
            window.is_system = window.must_place = true;
            window.has_position = has_position != 0;
        } else if (!strings_equal(kind, "window")) {
            break;
        }
        temp.floats[temp.float_count++] = window;
    }
    if (!is_tree_valid(&temp)) return false;
    *dock = temp;
    return true;
}
//END Serialization
