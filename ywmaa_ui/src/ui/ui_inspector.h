#pragma once
// The UI inspector, a tool for developers: a window that shows the tree of boxes, and the bounds, ID, key, size rules and
// style of one of them. It only shows, and changes nothing. It is built from the UI's own widgets.
//
// It looks into every UI instance that calls ui_inspector_update, so panels in the world need no window of their own.
// Between frames it uses nothing of an instance but its tool_* fields, and without a call it isn't even in the program.
//
//     UI_INSPECTOR* inspector = ui_inspector_create(0);  // open
//     ...
//     // Every frame, for each instance: the last thing before ui_end_frame.
//     ui_inspector_update(inspector, "Screen");
//     if (!ui_inspector_window(inspector)) {             // only for the one that shows the window, and that one last
//         ui_inspector_destroy(inspector);               // the user closed it
//         inspector = 0;
//     }
//
// Programs with the ywmaa_ui plugin only call ui_system_inspector_set (ywmaa_ui_plugin_main.h).

#include "ui_core.h"

typedef struct UI_INSPECTOR UI_INSPECTOR;

// Opens it, picking a box. About 6 KB, or 1 KB with ui_capacities_small.h. 0 if there is no room.
YAPI UI_INSPECTOR* ui_inspector_create(UI_MEMORY* memory);
// Closes it: the instances work as before. It may be 0.
YAPI void ui_inspector_destroy(UI_INSPECTOR* inspector);
// Finds the box under the current instance's pointer and outlines it there. name has to stay, such as a literal.
YAPI void ui_inspector_update(UI_INSPECTOR* inspector, const char* name);
// Builds the window in the current instance, after ui_inspector_update. False: the user closed it.
YAPI b8 ui_inspector_window(UI_INSPECTOR* inspector);
// Before an instance is destroyed. The inspector may be 0.
YAPI void ui_inspector_context_forget(UI_INSPECTOR* inspector, const UI_CONTEXT* context);
// While it picks, presses choose a box and don't reach the UI.
YAPI b8 ui_inspector_is_picking(const UI_INSPECTOR* inspector);
YAPI void ui_inspector_pick(UI_INSPECTOR* inspector, b8 is_picking);
// It picks, or the pointer is on its window: popups should stay open.
YAPI b8 ui_inspector_is_used(const UI_INSPECTOR* inspector);
// The box that is outlined in this instance, or UI_ID_NONE. For UI_HTML_STATE.inspect_id.
YAPI UI_ID ui_inspector_outlined(const UI_INSPECTOR* inspector, const UI_CONTEXT* context);
// The box that it shows, or UI_ID_NONE. out_context and out_is_held may be 0; held: hovering doesn't change it.
YAPI UI_ID ui_inspector_shown(const UI_INSPECTOR* inspector, const UI_CONTEXT** out_context, b8* out_is_held);
