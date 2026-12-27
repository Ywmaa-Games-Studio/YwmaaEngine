#pragma once
// How long the UI's fixed lists are. Most are part of UI_CONTEXT or UI_FONTS, so they are chosen when compiling.
// Bigger parts, such as the number of boxes, are set in UI_CONFIG, UI_FONTS_CONFIG and ui_draw_list_create.
//
// To change them, compile the library and the program with the same header. It defines what it changes, and a
// UI_CAPACITIES_NAME: a program with another name than its library doesn't link. ui_capacities_small.h is one for
// microcontrollers.
//     zig build ui-library -Dui-capacities=ui/ui_capacities_small.h
//     cc -DUI_CAPACITIES='"ui/ui_capacities_small.h"' ...

#ifdef UI_CAPACITIES
#include UI_CAPACITIES
#ifndef UI_CAPACITIES_NAME
#error "The header in UI_CAPACITIES has to define UI_CAPACITIES_NAME."
#endif
#endif

//START Building
#ifndef UI_MAX_DEPTH
#define UI_MAX_DEPTH 64  // boxes inside each other
#endif
#ifndef UI_MAX_ID_STACK
#define UI_MAX_ID_STACK 128
#endif
#ifndef UI_MAX_KEPT_SCROLLS
#define UI_MAX_KEPT_SCROLLS 64  // see ui_scroll_keep_begin
#endif
#ifndef UI_MAX_THEMES
#define UI_MAX_THEMES 16  // pushed inside each other
#endif
#ifndef UI_VLIST_MAX_DEPTH
#define UI_VLIST_MAX_DEPTH 16  // lists of ui_list_begin inside each other
#endif
#ifndef UI_GRID_MAX_COLUMNS
#define UI_GRID_MAX_COLUMNS 16  // that can be listed
#endif
#ifndef UI_GRID_MAX_REPEATED_COLUMNS
#define UI_GRID_MAX_REPEATED_COLUMNS 64  // that a repeated list can reach
#endif
#ifndef UI_TABLE_MAX_COLUMNS
#define UI_TABLE_MAX_COLUMNS 32
#endif
#ifndef UI_PAINT_TEXT_CAPACITY
#define UI_PAINT_TEXT_CAPACITY 1024  // bytes of frame memory for the texts of each UI_PAINT_LIST
#endif
//END Building

//START Windows and popups
#ifndef UI_MAX_POPUPS
#define UI_MAX_POPUPS 8  // open inside each other
#endif
#ifndef UI_MAX_WINDOWS
#define UI_MAX_WINDOWS 32
#endif
#ifndef UI_MAX_COMMON_WINDOWS
#define UI_MAX_COMMON_WINDOWS 32  // of gui_window_begin
#endif
#ifndef UI_MAX_MENU_LEVELS
#define UI_MAX_MENU_LEVELS 8
#endif
#ifndef UI_MAX_MENU_BAR
#define UI_MAX_MENU_BAR 24  // menus in a menu bar
#endif
#ifndef UI_MAX_TOASTS
#define UI_MAX_TOASTS 6
#endif
#ifndef UI_MAX_TOAST_TEXT
#define UI_MAX_TOAST_TEXT 256  // bytes
#endif
#ifndef UI_DOCK_MAX_NODES
#define UI_DOCK_MAX_NODES 64
#endif
#ifndef UI_DOCK_MAX_TABS
#define UI_DOCK_MAX_TABS 8
#endif
#ifndef UI_DOCK_MAX_FLOATS
#define UI_DOCK_MAX_FLOATS 8
#endif
#ifndef UI_INSPECTOR_MAX_CONTEXTS
#define UI_INSPECTOR_MAX_CONTEXTS 65  // the screen and the panels in the world that it shows
#endif
#ifndef UI_INSPECTOR_MAX_OPEN
#define UI_INSPECTOR_MAX_OPEN 256  // open boxes in its tree
#endif
//END Windows and popups

//START Input, of one frame
#ifndef UI_MAX_KEY_EVENTS
#define UI_MAX_KEY_EVENTS 1024  // twice this many are kept
#endif
#ifndef UI_MAX_NAV_ACTIONS
#define UI_MAX_NAV_ACTIONS 16
#endif
#ifndef UI_MAX_COMPOSITION
#define UI_MAX_COMPOSITION 512  // bytes
#endif
#ifndef UI_COMBO_FILTER
#define UI_COMBO_FILTER 64  // bytes
#endif
#ifndef UI_MAX_EXTERNAL_CLICKS
#define UI_MAX_EXTERNAL_CLICKS 16  // from HTML panels
#endif
#ifndef UI_MAX_EXTERNAL_VALUES
#define UI_MAX_EXTERNAL_VALUES 32  // from HTML panels
#endif
//END Input, of one frame

//START Fonts
#ifndef UI_FONT_MAX_FAMILIES
#define UI_FONT_MAX_FAMILIES 16
#endif
#ifndef UI_FONT_MAX_FALLBACKS
#define UI_FONT_MAX_FALLBACKS 8
#endif
#ifndef UI_FONT_MAX_SIZES
#define UI_FONT_MAX_SIZES 128  // of all families together
#endif
#ifndef UI_FONT_MAX_PAGES
#define UI_FONT_MAX_PAGES 8  // of the glyph atlas
#endif
#ifndef UI_FONT_MAX_SHELVES
#define UI_FONT_MAX_SHELVES 128  // rows of glyphs in a page
#endif
#ifndef UI_FONT_MAX_BITMAP_PAGES
#define UI_FONT_MAX_BITMAP_PAGES 8  // images of a bitmap font
#endif
#ifndef UI_FONT_GLYPHS_PER_CHUNK
#define UI_FONT_GLYPHS_PER_CHUNK 64  // glyphs are allocated this many at a time
#endif
//END Fonts
