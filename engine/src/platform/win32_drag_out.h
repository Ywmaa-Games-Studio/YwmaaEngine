/**
 * @file win32_drag_out.h
 * @brief What platform_drag_out.h keeps, dragged to other programs with OLE.
 */
#pragma once

#include "defines.h"

#if YPLATFORM_WINDOWS
typedef enum E_WIN32_DRAG_END {
    WIN32_DRAG_CANCELLED = 0,
    WIN32_DRAG_DROPPED_HERE,  // on one of the program's windows, which OLE isn't told about
    WIN32_DRAG_COPIED,
} E_WIN32_DRAG_END;

/**
 * @brief Returns when the user lets go. Until then it runs Windows' own loop, which goes on with the messages of the
 * program's windows. Call it on their thread, while the left mouse button is down.
 * @param follow Called whenever the pointer may have moved. Returns whether it is over one of the program's windows.
 * @param is_cancelled Asked at the same times: true ends the drag.
 */
E_WIN32_DRAG_END win32_drag_out_run(b8 (*follow)(void), b8 (*is_cancelled)(void));
#endif
