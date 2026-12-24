#pragma once
// This engine's own UI as a plugin named "ywmaa_ui" (UISystem.md, sections 3 and 9): it owns the UI
// context, feeds it the host's input, and turns the frame's boxes into draw data, or into DOM elements
// on web. The UI host (systems/ui_host_system.h) runs it.
//
// Between the host's frame_begin and frame_end, the game builds its UI with ui_widgets.h and ui_core.h,
// from its update or a layer.

#include "defines.h"
#include "resources/resource_types.h"

struct UI_DRAW_LIST;

// The config for UI_PLUGIN_CONFIG.config.
typedef struct UI_SYSTEM_CONFIG {
    // The font for UI text: a loaded system font (any size) or bitmap font (its own size).
    const char* font_name;
    E_FONT_TYPE font_type;
    u32 max_boxes;  // 0: 4096
    u32 max_quads;  // 0: 16384
    // Framebuffer pixels per UI unit. 0: the platform's (devicePixelRatio on web, 1 elsewhere).
    // UI sizes, font sizes and positions are in UI units; on web they match CSS pixels.
    f32 scale;
} UI_SYSTEM_CONFIG;

// The plugin's entry point; out_interface is a UI_PLUGIN.
YAPI b8 ywmaa_ui_create(void* out_interface);

// Framebuffer pixels per UI unit.
YAPI f32 ui_system_scale_get(void);
// The draw list of the last frame, for statistics, or 0.
YAPI const struct UI_DRAW_LIST* ui_system_draw_list_get(void);
// The font used for text of the given size.
YAPI FONT_DATA* ui_system_font_get(f32 font_size);
