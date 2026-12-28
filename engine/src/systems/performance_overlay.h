#pragma once
// How fast the program runs, in a corner of its window: hidden, only the frame rate, or everything. The engine builds it by
// itself with whichever UI runs, so every program has it. F3 goes to the next one.

#include "defines.h"
#include "input/input.h"
#include "ui/ui_plugin.h"

typedef enum E_PERFORMANCE_OVERLAY {
    PERFORMANCE_OVERLAY_HIDDEN = 0,
    PERFORMANCE_OVERLAY_FPS,
    PERFORMANCE_OVERLAY_DETAILED,
    PERFORMANCE_OVERLAY_COUNT
} E_PERFORMANCE_OVERLAY;

/** @brief While it is shown, every frame is drawn, also with idle rendering: otherwise there would be nothing to measure. */
YAPI void performance_overlay_set(E_PERFORMANCE_OVERLAY mode);
YAPI E_PERFORMANCE_OVERLAY performance_overlay_get(void);
/** @brief Hidden, frame rate, detailed, and hidden again. */
YAPI void performance_overlay_next(void);
/** @brief "hidden", "fps" or "detailed", as for --performance=. False: it is none of them, and nothing changes. */
YAPI b8 performance_overlay_set_by_name(const char* name);
YAPI const char* performance_overlay_name(E_PERFORMANCE_OVERLAY mode);
/** @brief The key for the next one, F3 if not called. 0: none, such as for a game that needs the key itself. */
YAPI void performance_overlay_key_set(E_KEYS key);
/** @brief At the top right if not called. */
YAPI void performance_overlay_corner_set(E_UI_COMMON_CORNER corner);
/**
 * @brief Builds it into the box or window that is being built, in place of the whole window. Call it every frame; in a frame
 * without it, it is in the window again.
 */
YAPI void performance_overlay_build(void);

/** @brief From the time between pictures, with all waiting. All 0 until something was measured. */
typedef struct PERFORMANCE_TIMES {
    f32 fps;         // of the last quarter of a second
    f32 frame_ms;    // the same as a time
    f32 low_fps;     // the slowest hundredth of the frames that are remembered
    f32 slowest_ms;  // of those
} PERFORMANCE_TIMES;
/** @brief Only measured while the overlay is shown. */
YAPI PERFORMANCE_TIMES performance_overlay_times_get(void);

//START For the engine's loop
/** @brief Before the program's update. seconds: since the last frame. draws_main: the main window gets a picture. */
YAPI void performance_overlay_frame_begin(f64 seconds, b8 draws_main);
/** @brief After the program's update, in the UI's frame. */
void performance_overlay_frame_build(void);
/** @brief How long everything took until the frame went to the renderer. */
void performance_overlay_game_time_add(f64 seconds);
//END For the engine's loop
