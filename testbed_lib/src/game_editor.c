#include "game_editor.h"

#ifdef YEDITOR
#include "game_state.h"

#include <core/engine.h>
#include <editor.h>
#include <input/input.h>
#include <ui/ui_core.h>

// The game's keys do nothing while the editor is open: a keymap without keys that covers the others.
static void keys_block(TESTBED_GAME_STATE* state) {
    state->editor_keymap = keymap_create();
    state->editor_keymap.overrides_all = true;
    input_keymap_push(&state->editor_keymap);
}

static void editor_toggle(TESTBED_GAME_STATE* state) {
    state->editor_open = !state->editor_open;
    if (!state->editor_open) {
        if (state->editor) {
            // Once more, without focus: text that is being typed is taken when its field is left.
            ui_focus_set(UI_ID_NONE);
            editor_scene_set(state->editor, state->world.tree);
            editor_build(state->editor);
            editor_active_set(state->editor, false);
        }
        input_keymap_pop();
        keymap_clear(&state->editor_keymap);
        return;
    }
    // Only one of them can have the scene's undo.
    state->level_builder.open = false;
    game_level_builder_scene_detach(&state->level_builder);
    // It has a keymap of its own, which has to go before this one. The editor shows the same lines.
    if (debug_console_visible(&state->debug_console)) {
        debug_console_visible_set(&state->debug_console, false);
        input_keymap_pop();
    }
    keys_block(state);
    // Made when it is opened first: until then it costs nothing.
    if (!state->editor) state->editor = editor_create(&(EDITOR_CONFIG){.project = engine_project_get(), .is_embedded = true, .render_scene = state->scene, .camera = state->world_camera});
    editor_active_set(state->editor, true);
}

void game_editor_build(TESTBED_GAME_STATE* state) {
    if (input_is_key_just_pressed(KEY_F7)) editor_toggle(state);
    if (state->editor_open) {
        editor_scene_set(state->editor, state->world.tree);
        editor_build(state->editor);
    }
}

void game_editor_scene_detach(TESTBED_GAME_STATE* state) {
    if (state->editor) editor_scene_set(state->editor, 0);
}

void game_editor_close(TESTBED_GAME_STATE* state) {
    if (state->editor_open) editor_toggle(state);
    game_editor_scene_detach(state);
}

void game_editor_destroy(TESTBED_GAME_STATE* state) {
    editor_destroy(state->editor);
    state->editor = 0;
}

// game_remove_keymaps takes away all keymaps, and game_setup_keymaps doesn't know this one.
void game_editor_code_unload(TESTBED_GAME_STATE* state) {
    if (state->editor_open) keymap_clear(&state->editor_keymap);
    editor_code_unload(state->editor);
}

void game_editor_code_load(TESTBED_GAME_STATE* state) {
    editor_code_load(state->editor);
    if (state->editor_open) keys_block(state);
}
#else
void game_editor_build(struct TESTBED_GAME_STATE* state) { (void)state; }
void game_editor_destroy(struct TESTBED_GAME_STATE* state) { (void)state; }
void game_editor_scene_detach(struct TESTBED_GAME_STATE* state) { (void)state; }
void game_editor_close(struct TESTBED_GAME_STATE* state) { (void)state; }
void game_editor_code_unload(struct TESTBED_GAME_STATE* state) { (void)state; }
void game_editor_code_load(struct TESTBED_GAME_STATE* state) { (void)state; }
#endif
