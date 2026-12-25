#pragma once
// This engine's own UI as a plugin named "ywmaa_ui" (UISystem.md, sections 3 and 9): it owns the UI
// context, feeds it the host's input, and turns the frame's boxes into draw data, or into DOM elements
// on web. The UI host (systems/ui_host_system.h) runs it.
//
// Between the host's frame_begin and frame_end, the game builds its UI with ui_widgets.h and ui_core.h,
// from its update or a layer.
//
// It can run several times: once on the screen, and in panels in the world (ui/ui_world_panel.h). The functions build
// into the current one. All share their fonts and images: the font settings of the first one to start count.

#include "defines.h"
#include "ui/ui_font.h"
#include "ui/ui_memory.h"
#include "ui/ui_plugin.h"
#include "ui/ui_widgets.h"

struct UI_DRAW_LIST;

// The config for UI_PLUGIN_CONFIG.config.
typedef struct UI_SYSTEM_CONFIG {
    // The font for UI text: a font resource of the program (assets/fonts), such as "NotoSansArabic".
    const char* font;
    // The same with more options, such as a bitmap font; used instead of font if it has a name.
    UI_FONT_CONFIG default_font;
    // For characters the other fonts don't have, in order, up to the first without a name. Loaded only when a
    // text needs one, so a big font such as "NotoSansCJK" costs nothing until then.
    UI_FONT_CONFIG fallback_fonts[UI_FONT_MAX_FALLBACKS];
    // The font of ui_icons.h: {.name = "Lucide"}. Without it, widgets show letters for arrows and the like.
    UI_FONT_CONFIG icon_font;
    u32 max_boxes;  // 0: 4096, in a panel 512
    u32 max_quads;  // 0: 16384, in a panel 4096
    // Framebuffer pixels per UI unit. 0: the platform's (devicePixelRatio on web, 1 elsewhere).
    // UI sizes, font sizes and positions are in UI units; on web they match CSS pixels.
    f32 scale;
    b8 no_haptics;  // no vibration for fingers, see ui_system_haptics_enable
    //START Memory; 0: the values of a desktop, or of a panel. See UI_CONFIG
    u64 frame_memory_size;
    u32 paste_capacity;  // UI_CAPACITY_NONE: nothing can be pasted
    u32 undo_capacity;   // UI_CAPACITY_NONE: no undo
    u32 undo_changes;
    // The rest is shared by all instances: those of the first one to start count.
    u64 text_scratch_size;  // for laying out one text: about 85 bytes per character. 0: 1 MiB, which grows
    UI_FONTS_CONFIG fonts;  // its memory isn't used
    // Where the memory of all instances comes from: 0 is the engine, otherwise a block or functions of the program.
    // Still from the engine: UI_CONTEXT itself, what a screen reader gets, and everything for HTML.
    UI_MEMORY_CONFIG memory;
    //END Memory
} UI_SYSTEM_CONFIG;

// The plugin's entry point; out_interface is a UI_PLUGIN.
YAPI b8 ywmaa_ui_create(void* out_interface);

// Loads another font. The result goes in UI_STYLE.font or UI_TEXT_RUN.font; INVALID_ID if it can't be
// loaded. Fonts stay loaded as long as the UI.
YAPI u32 ui_system_font_add(const UI_FONT_CONFIG* config);
YAPI const struct UI_FONTS* ui_system_fonts_get(void);
// An image of the program (assets/textures) for ui_image, such as "icon.png", loaded the first time it is asked for
// and then kept. Ask every frame: the texture changes when the renderer is rebuilt. 0 if it can't be loaded.
// max_size is the most UI units it is shown at: a bigger file is made smaller, so it doesn't flicker. 0: as it is.
YAPI UI_TEXTURE ui_system_image_get(const char* name, f32 max_size);
// Whether long presses and drops vibrate for a finger, for all instances. For a program's settings.
YAPI void ui_system_haptics_enable(b8 enable);
YAPI b8 ui_system_haptics_enabled(void);
// The program's theme becomes one of these, as the user chose for the whole system, now and whenever that changes. If the user
// wants less motion, ui_motion_reduce_set follows, too. Where the system can't tell, the theme stays as it is. On Linux the
// answer takes some milliseconds: until then, too, so a program can start with the theme it had last time.
// EVENT_CODE_APPEARANCE is for programs that change more than that. Call it again to follow with other themes.
YAPI void ui_theme_follow_system(const UI_THEME* light, const UI_THEME* dark);
// The theme stays as it is, and motion is no longer reduced.
YAPI void ui_theme_follow_stop(void);
YAPI b8 ui_theme_follows_system(void);
// Framebuffer pixels per UI unit.
YAPI f32 ui_system_scale_get(void);
// The UI inspector (ui/ui_inspector.h): a window on the screen that shows the boxes of the screen and of all panels in the
// world, for developers. Closed, it costs nothing. It can also be closed with its own button.
YAPI void ui_system_inspector_set(b8 is_open);
YAPI b8 ui_system_inspector_is_open(void);
// How much memory is used, and for ui_memory_lock. 0 when it comes from the engine.
YAPI UI_MEMORY* ui_system_memory_get(void);
// The draw list of the last frame, for statistics, or 0.
YAPI const struct UI_DRAW_LIST* ui_system_draw_list_get(void);
