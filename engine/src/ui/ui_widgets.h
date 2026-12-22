#pragma once
// Widgets built from boxes. Each works on both backends (UISystem.md, section 3).
//
//     ui_panel_begin("settings");
//         ui_label("Volume");
//         ui_paragraph("A long text that wraps to the panel's width.");
//         if (ui_button("Apply")) {
//             settings_apply();
//         }
//     ui_panel_end();
//
// Labels and paragraphs are anonymous: their ID is their position among their siblings. Buttons
// are keyed by their label; "Delete##row" shows "Delete".

#include "ui_core.h"

typedef struct UI_THEME {
    Color panel_background;
    Color panel_border;
    Color text;
    Color button;
    Color button_hot;
    Color button_active;
    Color button_text;
    Color button_border;
    f32 font_size;
    f32 padding;
    f32 gap;
    f32 corner_radius;
    f32 border_width;
} UI_THEME;

YAPI const UI_THEME* ui_theme_get(void);
YAPI void ui_theme_set(const UI_THEME* theme);

//START Containers
// A column with the panel background, padding and gap. Fits its content unless sized.
YAPI UI_BOX* ui_panel_begin(const char* label);
YAPI void ui_panel_end(void);
// Plain containers with the theme's gap.
YAPI UI_BOX* ui_column_begin(const char* label);
YAPI void ui_column_end(void);
YAPI UI_BOX* ui_row_begin(const char* label);
YAPI void ui_row_end(void);
//END Containers

//START Content
// One line of text at its natural width; in a column it wraps if the column is narrower.
YAPI UI_BOX* ui_label(const char* text);
// Text that takes the whole width of its parent and wraps.
YAPI UI_BOX* ui_paragraph(const char* text);
// Returns true on the frame it is clicked.
YAPI b8 ui_button(const char* label);
//END Content
