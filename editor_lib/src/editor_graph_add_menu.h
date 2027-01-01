#pragma once
#include <defines.h>
#include <math/math_types.h>

#ifdef YUI_YWMAA

typedef struct EDITOR_GRAPH_ADD_ITEM {
    const char* category;   // Category display name (e.g. "Flow", "Transform", "Blending")
    const char* label;      // Short item label (e.g. "Translate", "Blend 1D")
    const char* keywords;   // Optional extra searchable text (e.g. symbol name, legacy prefix)
    const char* tooltip;    // Optional hover tooltip shown on the menu item
    u32 group;              // Visual group id: a subtle divider is drawn between differing groups in browse mode
    const char* icon;       // Optional, of ui_icons.h. Not shown in themes whose program has none there
    b8 is_direct;      // all of its category are: they are in the menu itself, not in a submenu
    u32 user_index;         // Caller-defined index returned when picked
} EDITOR_GRAPH_ADD_ITEM;

typedef struct EDITOR_GRAPH_ADD_MENU_DESC {
    const char* menu_key;       // Popup label/key, e.g. "##sg_add_menu"
    const char* filter_key;     // Search input key, e.g. "##sg_add_filter"
    const char* title;          // Header label, defaults to "Add"
    const char* empty_label;    // Disabled fallback text when no items match, defaults to "(No matching nodes)"
    const char* search_name;    // Accessible name for search input, defaults to "Search nodes"
    Vector2 anchor;
    char* filter_buf;
    u32 filter_cap;
    b8 just_opened;
    b8 force_flat_results;      // True on wire-drop so compatible nodes appear immediately and Enter selects first match
    b8 is_touch;
    const EDITOR_GRAPH_ADD_ITEM* items;
    u32 item_count;
} EDITOR_GRAPH_ADD_MENU_DESC;

// Renders the Blender-style categorized, fixed-size scrollable Add popup.
// Returns true while the menu is open; false when closed.
// When the user picks an item (click or Enter in filtered/drop mode), sets *out_picked = true,
// *out_user_index = item->user_index, clears filter_buf, clears filter focus, and closes the popup.
b8 editor_graph_add_menu_build(const EDITOR_GRAPH_ADD_MENU_DESC* desc, b8* out_picked, u32* out_user_index);

#endif
