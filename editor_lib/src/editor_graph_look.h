#pragma once
// Colors and icons of the nodes in the Script Graph and the Animation Graph, as the program that the theme is like has them.

#ifdef YUI_YWMAA
#include <ui/ui_types.h>

typedef enum E_EDITOR_GRAPH_NODE {
    EDITOR_GRAPH_NODE_EVENT = 0,
    EDITOR_GRAPH_NODE_BRANCH,
    EDITOR_GRAPH_NODE_LOOP,
    EDITOR_GRAPH_NODE_RETURN,
    EDITOR_GRAPH_NODE_CALL,       // does something
    EDITOR_GRAPH_NODE_PURE_CALL,  // only tells something
    EDITOR_GRAPH_NODE_SET_VARIABLE,
    EDITOR_GRAPH_NODE_GET_VARIABLE,
    EDITOR_GRAPH_NODE_CONSTANT,
    EDITOR_GRAPH_NODE_MATH,
    EDITOR_GRAPH_NODE_VECTOR,
    EDITOR_GRAPH_NODE_CODE,
    EDITOR_GRAPH_NODE_CLIP,
    EDITOR_GRAPH_NODE_BLEND_1D,
    EDITOR_GRAPH_NODE_BLEND_2D,
    EDITOR_GRAPH_NODE_LAYERED,
    EDITOR_GRAPH_NODE_ADDITIVE,
    EDITOR_GRAPH_NODE_SLOT,
    EDITOR_GRAPH_NODE_STATE_MACHINE,
    EDITOR_GRAPH_NODE_OUTPUT,
    EDITOR_GRAPH_NODE_STATE,
    EDITOR_GRAPH_NODE_ANY_STATE,
    EDITOR_GRAPH_NODE_COUNT
} E_EDITOR_GRAPH_NODE;

typedef enum E_EDITOR_GRAPH_PIN {
    EDITOR_GRAPH_PIN_FLOW = 0,
    EDITOR_GRAPH_PIN_BOOL,
    EDITOR_GRAPH_PIN_INT,
    EDITOR_GRAPH_PIN_FLOAT,
    EDITOR_GRAPH_PIN_VECTOR,
    EDITOR_GRAPH_PIN_COLOR,
    EDITOR_GRAPH_PIN_STRING,
    EDITOR_GRAPH_PIN_ENTITY,
    EDITOR_GRAPH_PIN_NAME,
    EDITOR_GRAPH_PIN_ANY,
    EDITOR_GRAPH_PIN_POSE,
    EDITOR_GRAPH_PIN_COUNT
} E_EDITOR_GRAPH_PIN;

/** @brief Of its header. Alpha 0: the theme's color for headers, as Godot has it for everything in its AnimationTree. */
Color editor_graph_node_color(E_EDITOR_GRAPH_NODE kind);
/** @brief Of sockets and wires. */
Color editor_graph_pin_color(E_EDITOR_GRAPH_PIN kind);
/** @brief Of ui_icons.h: for headers and for the menu that adds nodes. */
const char* editor_graph_node_icon(E_EDITOR_GRAPH_NODE kind);
/** @brief Around the state that a state machine starts with, and around the one that plays. */
Color editor_graph_entry_color(void);
Color editor_graph_playing_color(void);
/** @brief Whether the menu that adds nodes has icons. Blender's has none. */
b8 editor_graph_menu_has_icons(void);
/** @brief Makes the last box a field in a node: in the size of the zoom, and as the theme's program has them. */
void editor_graph_field_style(f32 zoom, b8 is_touch);
/**
 * @brief Asks before all nodes of a graph are arranged, as that loses the places that the user gave them. Call it while *is_asking.
 * @return Whether to arrange them now.
 */
b8 editor_graph_arrange_ask(b8* is_asking, b8 has_reroutes);
/** @brief Gives the last box, a text or a button in a node, the size of the zoom. */
void editor_graph_text_style(f32 zoom, b8 is_touch);
/**
 * @brief Whether to show all nodes in this frame, as *is_wanted asks for. It stays wanted until the graph has kept its size for a frame:
 * panes that open at the same time change it.
 * @param size The one of the last call, {0} at first.
 */
b8 editor_graph_show_all_poll(const UI_BOX* graph, b8* is_wanted, Vector2* size);

#endif
