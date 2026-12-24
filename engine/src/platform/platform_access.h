#pragma once
// Screen readers on desktop, through AccessKit (thirdparty/accesskit): the UI's nodes go to the system, and what
// a screen reader asks for comes back as actions. Linux and Windows; elsewhere, and with -Daccessibility=false,
// these do nothing. On web, HTML panels go through the page instead.
//
// Nothing is built or sent until a screen reader asks for it. Call these from the main thread.

#include "defines.h"
#include "ui/ui_plugin.h"

typedef struct PLATFORM_ACCESS_ACTION {
    E_UI_ACCESS_ACTION action;
    u64 id;
    f32 value;  // UI_ACCESS_ACTION_SET_VALUE
} PLATFORM_ACCESS_ACTION;

// window: the HWND on Windows, otherwise 0.
void platform_access_startup(void* window);
void platform_access_shutdown(void);

// A screen reader is listening, so the frame's nodes are wanted.
b8 platform_access_is_active(void);
// It just started listening, or asked for something: don't skip the next frame.
b8 platform_access_needs_frame(void);
// The next thing a screen reader asked for. False: nothing is left.
b8 platform_access_action_next(PLATFORM_ACCESS_ACTION* out_action);

// Between begin and end, the nodes of one frame. They are read in end. What is the same as before isn't sent again.
// id_salt is mixed into the IDs, so that two UIs can use the same ones.
void platform_access_begin(const char* title, f32 width, f32 height, b8 window_has_focus);
void platform_access_add(const UI_ACCESS_NODE* nodes, u32 count, u64 id_salt);
void platform_access_end(void);

#ifdef YPLATFORM_WINDOWS
// WM_GETOBJECT. True: return *out_result from the window procedure.
b8 platform_access_wm_getobject(u64 w_param, i64 l_param, i64* out_result);
#endif
