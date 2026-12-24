#pragma once
// UI system: owns the UI context, reads input, and turns the frame's boxes into a draw list
// for the UI render view (UISystem.md, section 3, Frame order).
//
// Frame order:
//   1. ui_system_update (systems manager, before the game's update): input, hit-testing,
//      ui_begin_frame.
//   2. The game builds its UI with ui_widgets.h / ui_core.h, from update or a layer.
//   3. ui_system_end_frame (engine render loop, after update): prune, layout, draw list.
//   4. The UI view draws ui_system_draw_list_get().

#include "defines.h"
#include "resources/resource_types.h"

struct FRAME_DATA;
struct UI_DRAW_LIST;

typedef struct UI_SYSTEM_CONFIG {
    // The font for UI text: a loaded system font (any size) or bitmap font (its own size).
    const char* font_name;
    E_FONT_TYPE font_type;
    u32 max_boxes;  // 0: 4096
    u32 max_quads;  // 0: 16384
    u16 start_width;
    u16 start_height;
    // Framebuffer pixels per UI unit. 0: the platform's (devicePixelRatio on web, 1 elsewhere).
    // UI sizes, font sizes and positions are in UI units; on web they match CSS pixels.
    f32 scale;
} UI_SYSTEM_CONFIG;

b8 ui_system_init(u64* memory_requirement, void* memory, void* config);
void ui_system_shutdown(void* state);
// Starts the UI frame. Registered as the system's update.
b8 ui_system_update(void* state, const struct FRAME_DATA* p_frame_data);

// Sets the layout size. The engine calls it after boot, since the first resize event fires
// before this system exists.
void ui_system_on_resized(u16 width, u16 height);

// Framebuffer pixels per UI unit.
YAPI f32 ui_system_scale_get(void);
// True if the UI is at this framebuffer pixel. Use it when a finger lands, to not also move the camera.
YAPI b8 ui_system_contains_pixel(f32 x, f32 y);

// Ends the UI frame: prunes, lays out and builds the draw list.
YAPI void ui_system_end_frame(void);
// True when the UI needs a frame with no new input: something animates, or the caret is due to blink.
// Idle rendering checks this before it skips a frame.
b8 ui_system_needs_frame(void);
// The draw list from the last ui_system_end_frame, or 0.
YAPI const struct UI_DRAW_LIST* ui_system_draw_list_get(void);
// The font used for text of the given size.
YAPI FONT_DATA* ui_system_font_get(f32 font_size);
