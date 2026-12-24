#include "ui_dock.h"
#include "ui_core.h"
#include "ui_widgets.h"
#include "core/ymemory.h"
#include "core/ystring.h"

#include <stdio.h>

static f32 clamp_ratio(f32 r) {
    if (r < 0.1f) return 0.1f;
    if (r > 0.9f) return 0.9f;
    return r;
}

static u32 node_alloc(UI_DOCK_SPACE* dock) {
    if (!dock || dock->node_count >= UI_DOCK_MAX_NODES) return UI_DOCK_NONE;
    u32 idx = dock->node_count++;
    yzero_memory(&dock->nodes[idx], sizeof(UI_DOCK_NODE));
    dock->nodes[idx].left = UI_DOCK_NONE;
    dock->nodes[idx].right = UI_DOCK_NONE;
    dock->nodes[idx].ratio = 0.5f;
    return idx;
}

void ui_dock_init(UI_DOCK_SPACE* dock) {
    if (!dock) return;
    yzero_memory(dock, sizeof(UI_DOCK_SPACE));
    dock->root = node_alloc(dock);
    dock->nodes[dock->root].type = UI_DOCK_TABS;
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

static void dock_render_node(UI_DOCK_SPACE* dock, u32 node_idx, const char* const* pane_titles,
                             PFN_ui_dock_draw_pane draw_pane, void* user_data) {
    if (!dock || node_idx >= dock->node_count) return;
    UI_DOCK_NODE* node = &dock->nodes[node_idx];
    const UI_THEME* theme = ui_theme_get();
    UI_CONTEXT* context = ui_context_get_current();
    ui_push_id_u64(node_idx);

    if (node->type == UI_DOCK_SPLIT_X || node->type == UI_DOCK_SPLIT_Y) {
        E_UI_AXIS axis = node->type == UI_DOCK_SPLIT_X ? UI_AXIS_X : UI_AXIS_Y;
        UI_BOX* split = ui_box_begin("##split", UI_BOX_FLAG_CLIP);
        if (split) {
            split->layout.axis = axis;
            split->size[UI_AXIS_X] = UI_GROW(1);
            split->size[UI_AXIS_Y] = UI_GROW(1);

            UI_BOX* first = ui_box_begin("##first", UI_BOX_FLAG_CLIP);
            if (first) {
                first->layout.axis = UI_AXIS_Y;
                first->size[axis] = UI_GROW(clamp_ratio(node->ratio));
                first->size[axis == UI_AXIS_X ? UI_AXIS_Y : UI_AXIS_X] = UI_GROW(1);
                dock_render_node(dock, node->left, pane_titles, draw_pane, user_data);
                ui_box_end();
            }

            // Draggable 6px splitter bar
            UI_BOX* bar = ui_box_make("##splitter", UI_BOX_FLAG_CLICKABLE | UI_BOX_FLAG_DRAGGABLE);
            bar->style.cursor = axis == UI_AXIS_X ? UI_CURSOR_RESIZE_HORIZONTAL : UI_CURSOR_RESIZE_VERTICAL;
            if (bar) {
                UI_SIGNAL sig = ui_box_signal(bar);
                bar->size[axis] = UI_FIXED(6.0f);
                bar->size[axis == UI_AXIS_X ? UI_AXIS_Y : UI_AXIS_X] = UI_GROW(1);
                bar->style.background = sig.hovered || sig.pressed ? theme->accent : theme->panel_border;
                f32 extent = axis == UI_AXIS_X ? split->rect.w : split->rect.h;
                if (extent <= 10.0f) extent = 600.0f;
                f32 dx = 0.0f, dy = 0.0f;
                if (ui_box_external_drag(bar, &dx, &dy)) {
                    f32 delta = axis == UI_AXIS_X ? dx : dy;
                    node->ratio = clamp_ratio(node->ratio + delta / extent);
                } else if (context) {
                    if (sig.press_started) {
                        ui_capture_set(bar->id);
                    }
                    if (sig.pressed || (ui_capture_get() == bar->id && context->input.pointer_down)) {
                        f32 origin = axis == UI_AXIS_X ? split->rect.x : split->rect.y;
                        f32 ptr = axis == UI_AXIS_X ? context->input.pointer.x : context->input.pointer.y;
                        node->ratio = clamp_ratio((ptr - origin) / extent);
                    } else if (!context->input.pointer_down && ui_capture_get() == bar->id) {
                        ui_capture_set(UI_ID_NONE);
                    }
                }
            }

            UI_BOX* second = ui_box_begin("##second", UI_BOX_FLAG_CLIP);
            if (second) {
                second->layout.axis = UI_AXIS_Y;
                second->size[axis] = UI_GROW(1.0f - clamp_ratio(node->ratio));
                second->size[axis == UI_AXIS_X ? UI_AXIS_Y : UI_AXIS_X] = UI_GROW(1);
                dock_render_node(dock, node->right, pane_titles, draw_pane, user_data);
                ui_box_end();
            }

            ui_box_end();
        }
    } else if (node->type == UI_DOCK_TABS) {
        UI_BOX* pane = ui_box_begin("##pane", UI_BOX_FLAG_CLIP);
        if (pane) {
            pane->layout.axis = UI_AXIS_Y;
            pane->layout.gap = 4.0f;
            pane->layout.padding = UI_EDGES_ALL(6.0f);
            pane->size[UI_AXIS_X] = UI_GROW(1);
            pane->size[UI_AXIS_Y] = UI_GROW(1);
            pane->style.background = theme->panel_background;
            pane->style.border_color = theme->panel_border;
            pane->style.border_width = theme->border_width;
            pane->style.corner_radius = theme->corner_radius;

            if (node->tab_count > 0) {
                const char* labels[UI_DOCK_MAX_TABS];
                for (u32 i = 0; i < node->tab_count; ++i) {
                    u32 pid = node->tab_ids[i];
                    labels[i] = pane_titles ? pane_titles[pid] : "Pane";
                }
                if (node->tab_count > 1) {
                    ui_tabs("##dock_tabs", &node->active_tab, labels, node->tab_count);
                } else {
                    UI_BOX* title = ui_label(labels[0]);
                    if (title) title->style.text_color = theme->text_muted;
                }
                if (node->active_tab < 0) node->active_tab = 0;
                if ((u32)node->active_tab >= node->tab_count) node->active_tab = (i32)node->tab_count - 1;
                if (draw_pane) {
                    draw_pane(node->tab_ids[node->active_tab], user_data);
                }
            }
            ui_box_end();
        }
    }

    ui_pop_id();
}

void ui_dock_render(UI_DOCK_SPACE* dock, const char* label, const char* const* pane_titles,
                    PFN_ui_dock_draw_pane draw_pane, void* user_data) {
    if (!dock || dock->node_count == 0) return;
    UI_BOX* root = ui_box_begin(label, 0);
    if (!root) return;
    root->layout.axis = UI_AXIS_Y;
    root->size[UI_AXIS_X] = UI_GROW(1);
    root->size[UI_AXIS_Y] = UI_GROW(1);
    dock_render_node(dock, dock->root, pane_titles, draw_pane, user_data);
    ui_box_end();
}

//START Serialization
// Format: one line per node: "<type> <ratio> <active_tab> <left> <right> <tab_count> [tab_ids...]"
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
    if (pos < capacity) out[pos] = 0;
    return pos;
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
    *dock = temp;
    return true;
}
//END Serialization
