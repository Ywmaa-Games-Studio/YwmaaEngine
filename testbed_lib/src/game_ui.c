#include "game_ui.h"
#include "game_state.h"

#include <core/ystring.h>
#include <systems/ui_system.h>
#include <ui/ui_draw.h>
#include <ui/ui_widgets.h>

// 1,000 solid boxes in one floating panel: they should draw in a handful of batches.
static void stress_test_build(void) {
    // Always engine-drawn, also on web, next to the HTML settings panel.
    UI_BOX* panel = ui_panel_begin("stress_test", &(UI_PANEL_CONFIG){.backend = UI_BACKEND_RENDERED});
    panel->flags |= UI_BOX_FLAG_FLOATING;
    panel->layout.float_offset = (Vector2){{{480.0f, 24.0f}}};
    panel->layout.gap = 2.0f;
    for (u32 row = 0; row < 25; ++row) {
        UI_BOX* line = ui_box_begin(0, 0);
        line->layout.axis = UI_AXIS_X;
        line->layout.gap = 2.0f;
        for (u32 column = 0; column < 40; ++column) {
            UI_BOX* cell = ui_box_make(0, 0);
            cell->size[UI_AXIS_X] = UI_FIXED(8);
            cell->size[UI_AXIS_Y] = UI_FIXED(8);
            cell->style.corner_radius = 2.0f;
            cell->style.background = (Color){{{(f32)column / 40.0f, (f32)row / 25.0f, 0.8f, 1.0f}}};
        }
        ui_box_end();
    }
    ui_panel_end();
}

void game_ui_build(TESTBED_GAME_STATE* state) {
    UI_BOX* panel = ui_panel_begin("settings", 0);
    panel->flags |= UI_BOX_FLAG_FLOATING;
    panel->layout.float_offset = (Vector2){{{24.0f, 24.0f}}};
    panel->size[UI_AXIS_X] = UI_FIXED(420);

    UI_BOX* title = ui_label("Settings");
    title->style.font_size = 26.0f;

    ui_paragraph("This panel is laid out by the engine's UI system: boxes, rows and columns, "
                 "with text that wraps to the panel's width.");
    ui_paragraph("\xD9\x87\xD8\xB0\xD8\xA7 \xD9\x86\xD8\xB5 \xD8\xB9\xD8\xB1\xD8\xA8\xD9\x8A \xD9\x8A\xD9\x84\xD8\xAA\xD9\x81 "
                 "\xD8\xAD\xD8\xB3\xD8\xA8 \xD8\xB9\xD8\xB1\xD8\xB6 \xD8\xA7\xD9\x84\xD9\x84\xD9\x88\xD8\xAD\xD8\xA9 "
                 "\xD9\x88\xD9\x8A\xD8\xA8\xD8\xAF\xD8\xA3 \xD9\x85\xD9\x86 \xD8\xA7\xD9\x84\xD9\x8A\xD9\x85\xD9\x8A\xD9\x86.");
    ui_paragraph("Mixed: the UI \xD9\x8A\xD8\xAF\xD8\xB9\xD9\x85 \xD8\xA7\xD9\x84\xD8\xB9\xD8\xB1\xD8\xA8\xD9\x8A\xD8\xA9 "
                 "and English \xD9\x81\xD9\x8A \xD9\x86\xD9\x81\xD8\xB3 \xD8\xA7\xD9\x84\xD8\xB3\xD8\xB7\xD8\xB1 2026.");

    ui_label("Name");
    if (ui_text_input("name", state->ui_name, sizeof(state->ui_name)) & UI_TEXT_INPUT_SUBMITTED) {
        state->ui_name_submits++;
    }
    if (state->ui_name[0]) {
        char greeting[128];
        string_format(greeting, "Hello, %s! (Enter pressed %u times)", state->ui_name, state->ui_name_submits);
        ui_paragraph(greeting);
    }

    ui_row_begin("buttons");
    if (ui_button("Apply")) {
        state->ui_apply_count++;
    }
    if (ui_button(state->ui_stress_test ? "Hide stress test##stress" : "Stress test##stress")) {
        state->ui_stress_test = !state->ui_stress_test;
    }
    ui_row_end();

    char status[128];
    const UI_DRAW_LIST* list = ui_system_draw_list_get();
    string_format(status, "Applied %u times. Last frame: %u quads in %u draws.", state->ui_apply_count, list ? list->quad_count : 0, list ? list->batch_count : 0);
    ui_paragraph(status);
    ui_panel_end();

    if (state->ui_stress_test) {
        stress_test_build();
    }
}
