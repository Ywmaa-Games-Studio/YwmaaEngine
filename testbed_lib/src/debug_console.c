#include "debug_console.h"

#include <core/console.h>
#include <core/ymemory.h>
#include <core/ystring.h>
#include <data_structures/darray.h>
#include <input/input.h>
#ifdef YUI_YWMAA
#include <ui/ui_core.h>
#include <ui/ui_widgets.h>
#endif
#include <ui/ui_host.h>

#ifdef YUI_YWMAA
static b8 line_matches_filter(E_LOG_LEVEL level, i32 filter_level) {
    if (filter_level == 1) return level <= LOG_LEVEL_WARNING;
    if (filter_level == 2) return level <= LOG_LEVEL_ERROR;
    return true;
}

static Color line_color(E_LOG_LEVEL level, const UI_THEME* theme) {
    switch (level) {
        case LOG_LEVEL_ERROR:
            return (Color){{{0.98f, 0.42f, 0.42f, 1.0f}}};
        case LOG_LEVEL_WARNING:
            return (Color){{{0.96f, 0.78f, 0.34f, 1.0f}}};
        case LOG_LEVEL_DEBUG:
        case LOG_LEVEL_TRACE:
            return theme->text_muted;
        default:
            return theme->text;
    }
}
#endif

b8 debug_console_consumer_write(void* inst, E_LOG_LEVEL level, const char* message) {
    DEBUG_CONSOLE_STATE* state = (DEBUG_CONSOLE_STATE*)inst;
    if (!state || !state->lines || !message) return true;

    char** split_message = darray_create(char*);
    u32 count = string_split(message, '\n', &split_message, true, false);
    for (u32 i = 0; i < count; ++i) {
        DEBUG_CONSOLE_LINE line;
        line.text = split_message[i];
        line.level = level;
        darray_push(state->lines, line);
    }
    darray_destroy(split_message);
    state->dirty = true;
    state->scroll_to_bottom = true;
    return true;
}

static void console_clear_lines(DEBUG_CONSOLE_STATE* state) {
    if (!state || !state->lines) return;
    u32 count = darray_length(state->lines);
    for (u32 i = 0; i < count; ++i) {
        if (state->lines[i].text) string_free(state->lines[i].text);
    }
    darray_clear(state->lines);
    state->dirty = true;
    state->scroll_to_bottom = true;
}

#ifdef YUI_YWMAA
static void console_execute_input(DEBUG_CONSOLE_STATE* state) {
    if (!state || state->input_buffer[0] == 0) return;

    COMMAND_HISTORY_ENTRY entry;
    entry.command = string_duplicate(state->input_buffer);
    darray_push(state->history, entry);
    state->history_offset = -1;

    console_command_execute(state->input_buffer);
    state->input_buffer[0] = 0;
    state->scroll_to_bottom = true;
    state->request_focus = true;
}
#endif

void debug_console_create(DEBUG_CONSOLE_STATE* out_console_state) {
    if (!out_console_state) return;
    yzero_memory(out_console_state, sizeof(DEBUG_CONSOLE_STATE));
    out_console_state->lines = darray_create(DEBUG_CONSOLE_LINE);
    out_console_state->history = darray_create(COMMAND_HISTORY_ENTRY);
    out_console_state->history_offset = -1;
    out_console_state->visible = false;
    out_console_state->scroll_to_bottom = true;

    console_consumer_register(out_console_state, debug_console_consumer_write, &out_console_state->console_consumer_id);
}

b8 debug_console_load(DEBUG_CONSOLE_STATE* state) {
    if (!state) {
        PRINT_ERROR("debug_console_load() called before console was initialized!");
        return false;
    }
    return true;
}

void debug_console_unload(DEBUG_CONSOLE_STATE* state) {
    if (!state) return;
    console_clear_lines(state);
    if (state->lines) {
        darray_destroy(state->lines);
        state->lines = 0;
    }
    if (state->history) {
        u32 hcount = darray_length(state->history);
        for (u32 i = 0; i < hcount; ++i) {
            if (state->history[i].command) string_free((char*)state->history[i].command);
        }
        darray_destroy(state->history);
        state->history = 0;
    }
}

void debug_console_update(DEBUG_CONSOLE_STATE* state) {
    if (state) state->dirty = false;
}

// The console is made with this engine's own UI.
static b8 console_ui_runs(void) {
    return ui_host_plugin_get("ywmaa_ui") != 0;
}

#ifdef YUI_YWMAA
void debug_console_build_ui(DEBUG_CONSOLE_STATE* state) {
    if (!state || !state->visible || !console_ui_runs()) return;

    const UI_THEME* theme = ui_theme_get();
    UI_BOX* root = ui_box_root();
    f32 panel_w = root && root->rect.w > 40.0f && root->rect.w < 768.0f ? root->rect.w - 48.0f : 720.0f;

    UI_BOX* panel = ui_panel_begin("debug_console", 0);
    if (!panel) return;
    panel->flags |= UI_BOX_FLAG_FLOATING;
    panel->layout.float_offset = (Vector2){{{24.0f, 24.0f}}};
    panel->size[UI_AXIS_X] = UI_FIXED(panel_w);

    // Header row
    ui_row_begin("console_header");
    UI_BOX* title = ui_label("Debug Console");
    if (title) {
        title->style.font_size = 20.0f;
        title->size[UI_AXIS_X] = UI_GROW(1);
    }
    const char* filters[3] = {"All", "Warn", "Error"};
    if (ui_tabs("##console_filter", &state->filter_level, filters, 3)) {
        state->scroll_to_bottom = true;
    }
    if (ui_button("Clear##console_clear")) {
        console_clear_lines(state);
    }
    if (ui_button("Close##console_close")) {
        state->visible = false;
        ui_focus_set(UI_ID_NONE);
    }
    ui_row_end();

    // Build filtered index list in a small scratch array if lines exist.
    u32 total = state->lines ? darray_length(state->lines) : 0;
    u32 filtered_count = 0;
    u32* filtered_indices = darray_create(u32);
    for (u32 i = 0; i < total; ++i) {
        if (line_matches_filter(state->lines[i].level, state->filter_level)) {
            darray_push(filtered_indices, i);
            filtered_count++;
        }
    }

    // Virtualised scrollable log list.
    UI_ID list_id = ui_id_from_label("console_lines");
    UI_VLIST_RANGE range = ui_vlist_begin("console_lines", filtered_count, 22.0f, 260.0f);
    UI_BOX* list_box = ui_box_from_id(list_id);
    for (u32 i = range.first; i < range.last; ++i) {
        const DEBUG_CONSOLE_LINE* line = &state->lines[filtered_indices[i]];
        ui_push_id_u64(i);
        UI_BOX* label = ui_label(line->text ? line->text : "");
        if (label) {
            label->size[UI_AXIS_X] = UI_GROW(1);
            label->size[UI_AXIS_Y] = UI_FIXED(22.0f);
            label->style.font_size = 14.0f;
            label->style.text_color = line_color(line->level, theme);
        }
        ui_pop_id();
    }
    if (state->scroll_to_bottom && list_box) {
        ui_scroll_to_bottom(list_box);
        state->scroll_to_bottom = false;
    }
    ui_vlist_end();
    darray_destroy(filtered_indices);

    // Input row
    ui_row_begin("console_entry");
    u32 input_result = ui_text_input("##console_input", state->input_buffer, sizeof(state->input_buffer));
    ui_accessible_name("Command");
    UI_BOX* input_box = ui_last_box();
    if (state->request_focus && input_box) {
        ui_focus_set(input_box->id);
        state->request_focus = false;
    }
    if (input_box && ui_focus_get() == input_box->id) {
        u32 key_count = 0;
        const UI_KEY_EVENT* events = ui_key_events_get(&key_count);
        for (u32 k = 0; k < key_count; ++k) {
            if (events[k].type != UI_KEY_EVENT_KEY) continue;
            if (events[k].key == UI_KEY_UP) debug_console_history_back(state);
            else if (events[k].key == UI_KEY_DOWN) debug_console_history_forward(state);
        }
    }
    b8 run_clicked = ui_button("Run##console_run");
    ui_row_end();

    if ((input_result & UI_TEXT_INPUT_SUBMITTED) || run_clicked) {
        console_execute_input(state);
    }

    ui_panel_end();
}
#else
void debug_console_build_ui(DEBUG_CONSOLE_STATE* state) {
    (void)state;
}
#endif

void debug_console_on_lib_load(DEBUG_CONSOLE_STATE* state, b8 update_consumer) {
    if (update_consumer && state) {
        console_consumer_update(state->console_consumer_id, state, debug_console_consumer_write);
    }
}

void debug_console_on_lib_unload(DEBUG_CONSOLE_STATE* state) {
    if (state) console_consumer_update(state->console_consumer_id, 0, 0);
}

b8 debug_console_visible(DEBUG_CONSOLE_STATE* state) {
    return state ? state->visible : false;
}

void debug_console_visible_set(DEBUG_CONSOLE_STATE* state, b8 visible) {
    if (!state || !console_ui_runs()) return;
    if (state->visible != visible) {
        state->visible = visible;
        if (visible) {
            state->scroll_to_bottom = true;
            state->request_focus = true;
#ifdef YUI_YWMAA
        } else {
            ui_focus_set(UI_ID_NONE);
#endif
        }
    }
}

void debug_console_move_up(DEBUG_CONSOLE_STATE* state) {
    if (state) state->scroll_to_bottom = false;
}

void debug_console_move_down(DEBUG_CONSOLE_STATE* state) {
    (void)state;
}

void debug_console_move_to_top(DEBUG_CONSOLE_STATE* state) {
    if (state) state->scroll_to_bottom = false;
}

void debug_console_move_to_bottom(DEBUG_CONSOLE_STATE* state) {
    if (state) state->scroll_to_bottom = true;
}

void debug_console_history_back(DEBUG_CONSOLE_STATE* state) {
    if (!state || !state->history) return;
    i32 length = (i32)darray_length(state->history);
    if (length == 0) return;
    if (state->history_offset < length - 1) state->history_offset++;
    string_ncopy(state->input_buffer, state->history[length - state->history_offset - 1].command, sizeof(state->input_buffer) - 1);
    state->input_buffer[sizeof(state->input_buffer) - 1] = 0;
}

void debug_console_history_forward(DEBUG_CONSOLE_STATE* state) {
    if (!state || !state->history) return;
    i32 length = (i32)darray_length(state->history);
    if (length == 0) return;
    if (state->history_offset > 0) {
        state->history_offset--;
        string_ncopy(state->input_buffer, state->history[length - state->history_offset - 1].command, sizeof(state->input_buffer) - 1);
        state->input_buffer[sizeof(state->input_buffer) - 1] = 0;
    } else {
        state->history_offset = -1;
        state->input_buffer[0] = 0;
    }
}
