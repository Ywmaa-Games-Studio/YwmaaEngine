#pragma once
// What a screen reader is told about the boxes (UISystem.md, section 6): their names, for both backends, and for
// what the engine draws also the list of nodes the host gives to the system (UI_HOST_API.accessibility_set).

#include "ui_core.h"

typedef struct UI_ACCESS_NAME {
    const char* text;  // 0: none, or the box's own text says it
    u32 length;        // bytes
} UI_ACCESS_NAME;

// What a widget is called if its own text doesn't say it: its aria_label, the text right before it, or its label.
// previous: the box before it in the same parent, or 0. May contain icon characters.
UI_ACCESS_NAME ui_access_name_get(const UI_CONTEXT* context, u32 index, u32 previous);

// The nodes of the current context's last frame, after ui_end_frame. Boxes that only do layout are left out: what is
// in them belongs to the next one up. Texts are frame memory. capacity: context->box_capacity is always enough.
YAPI u32 ui_access_nodes_build(f32 scale, UI_ACCESS_NODE* out_nodes, u32 capacity);
// Does what a screen reader asked for, in the next frame. Unknown boxes are ignored.
YAPI void ui_access_action(E_UI_ACCESS_ACTION action, UI_ID id, f32 value);
