#pragma once
// For microcontrollers: UI_CONTEXT takes about 5 KB instead of 50. See ui_capacities.h.
// For other sizes, copy this file and give it another name.

#define UI_CAPACITIES_NAME small

#define UI_MAX_DEPTH 16
#define UI_MAX_ID_STACK 24
#define UI_MAX_THEMES 4
#define UI_VLIST_MAX_DEPTH 2
#define UI_GRID_MAX_COLUMNS 8
#define UI_GRID_MAX_REPEATED_COLUMNS 16
#define UI_TABLE_MAX_COLUMNS 8
#define UI_PAINT_TEXT_CAPACITY 128

#define UI_MAX_POPUPS 4
#define UI_MAX_WINDOWS 4
#define UI_MAX_COMMON_WINDOWS 4
#define UI_MAX_MENU_LEVELS 4
#define UI_MAX_MENU_BAR 8
#define UI_MAX_TOASTS 1
#define UI_MAX_TOAST_TEXT 64
#define UI_DOCK_MAX_NODES 8
#define UI_DOCK_MAX_TABS 4
#define UI_DOCK_MAX_FLOATS 1
#define UI_INSPECTOR_MAX_CONTEXTS 1
#define UI_INSPECTOR_MAX_OPEN 32

#define UI_MAX_KEY_EVENTS 16
#define UI_MAX_NAV_ACTIONS 4
#define UI_MAX_COMPOSITION 64
#define UI_COMBO_FILTER 32
#define UI_MAX_EXTERNAL_CLICKS 1
#define UI_MAX_EXTERNAL_VALUES 1

#define UI_FONT_MAX_FAMILIES 2
#define UI_FONT_MAX_FALLBACKS 2
#define UI_FONT_MAX_SIZES 8
#define UI_FONT_MAX_PAGES 4
#define UI_FONT_MAX_SHELVES 16
#define UI_FONT_MAX_BITMAP_PAGES 1
#define UI_FONT_GLYPHS_PER_CHUNK 16
