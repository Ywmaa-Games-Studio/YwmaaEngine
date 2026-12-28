#include "game_level_builder.h"

#ifdef YUI_YWMAA
#include <core/yname.h>
#include <editor_theme.h>
#include <input/input.h>
#include <math/ymath.h>
#include <renderer/camera.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#include <stdio.h>
#include <string.h>

//START Lights
static b8 is_light(EDIT_CONTEXT* edit, ENTITY_HANDLE entity, void* user) {
    (void)user;
    const SCENE_TREE* tree = edit->tree;
    return yworld_has(tree->world, entity, tree->point_light) || yworld_has(tree->world, entity, tree->directional_light);
}

// A button at the end of each row: the camera goes where the light is.
static b8 row_build(EDIT_CONTEXT* edit, ENTITY_HANDLE entity, void* user) {
    LEVEL_BUILDER_STATE* state = user;
    const SCENE_TREE* tree = edit->tree;
    const WORLD_TRANSFORM_COMP* place = yworld_get(tree->world, entity, tree->world_transform);
    if (!state->camera || !place || !yworld_has(tree->world, entity, tree->point_light)) return false;
    const b8 is_pressed = editor_row_button("##go", UI_ICON_LOCATE, edit_selection_contains(edit, entity) ? ui_theme_get()->button_text : ui_theme_get()->text_muted);
    ui_tooltip("Go there");
    ui_accessible_name("Go there");
    if (is_pressed) camera_position_set(state->camera, (Vector3){{{place->matrix.data[12], place->matrix.data[13] + 0.5f, place->matrix.data[14] + 3.0f}}});
    return is_pressed;
}
//END Lights

//START Values
// The name is changed in the list.
static b8 shows_component(EDIT_CONTEXT* edit, COMPONENT_ID component, void* user) {
    (void)user;
    const SCENE_TREE* tree = edit->tree;
    return component == tree->transform || component == tree->point_light || component == tree->directional_light;
}

// A lamp has no size and no direction, and how it fades is for experts. Undo still changes what isn't shown.
static b8 shows_property(EDIT_CONTEXT* edit, COMPONENT_ID component, const YPROPERTY_DESC* property, void* user) {
    (void)user;
    const SCENE_TREE* tree = edit->tree;
    if (component == tree->point_light) return strncmp(property->name, "falloff_", 8) != 0;
    if (component != tree->transform) return true;
    if (strcmp(property->name, "rotation") == 0) return !yworld_has(tree->world, edit->selection.primary, tree->point_light);
    return strcmp(property->name, "scale") != 0;
}

// The range has a slider in place of a number.
static b8 property_build(EDIT_CONTEXT* edit, const INSPECTOR_FIELD* field, void* user) {
    (void)user;
    if (field->component != edit->tree->point_light || strcmp(field->property->name, "range") != 0) return false;
    f32 range = *(const f32*)field->value;
    UI_BOX* row = ui_row_begin("##range");
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->layout.cross_align = UI_ALIGN_CENTER;
    editor_name_label(field->label);
    const b8 is_changed = ui_slider("##range_slider", &range, 0.0f, 50.0f);
    ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
    ui_accessible_name(field->label);
    char text[32];
    snprintf(text, sizeof(text), field->is_mixed ? "several" : range > 0.0f ? "%.1f m" : "none", (f64)range);
    editor_muted(ui_label(text))->size[UI_AXIS_X] = UI_FIXED(editor_sizes()->font_size * 5.0f);
    ui_row_end();
    if (is_changed) panel_inspector_field_set(field, &range);
    return true;
}

static void random_color_build(EDIT_CONTEXT* edit, void* user) {
    (void)user;
    if (!ui_button(UI_ICON_DICES " Random Color")) return;
    const SCENE_TREE* tree = edit->tree;
    edit_finish(edit);
    yundo_group_begin(edit->journal, "Random Color");
    for (u32 i = 0; i < edit->selection.count; ++i) {
        const ENTITY_HANDLE entity = edit->selection.entities[i];
        const COMPONENT_ID light = yworld_has(tree->world, entity, tree->point_light) ? tree->point_light : tree->directional_light;
        const Color color = {{{fyrandom_in_range(0.2f, 1.0f), fyrandom_in_range(0.2f, 1.0f), fyrandom_in_range(0.2f, 1.0f), 1.0f}}};
        if (yworld_has(tree->world, entity, light)) scene_undo_property_set(edit->undo, entity, light, yname_hash("color"), &color);
    }
    yundo_group_end(edit->journal);
}
//END Values

//START Window
// step: what it is called, or 0 if there is none.
static b8 step_button(const char* key, const char* icon, const char* name, const char* step) {
    char text[96];
    snprintf(text, sizeof(text), step ? "%s %.80s" : "%s", name, step);
    const b8 is_pressed = editor_icon_button(key, icon, text);
    if (step) return is_pressed;
    editor_muted(ui_last_box())->flags |= UI_BOX_FLAG_DISABLED;
    return false;
}

static void keys_update(EDIT_CONTEXT* edit) {
    const UI_BOX* focused = ui_box_from_id(ui_focus_get());
    if (focused && focused->role == UI_ROLE_TEXT_INPUT) return;  // It has an undo of its own.
    const b8 has_control = input_is_key_pressed(KEY_LCONTROL) || input_is_key_pressed(KEY_RCONTROL);
    const b8 has_shift = input_is_key_pressed(KEY_LSHIFT) || input_is_key_pressed(KEY_RSHIFT);
    if (has_control && input_is_key_just_pressed(KEY_Z)) {
        if (has_shift) edit_redo(edit);
        else edit_undo(edit);
    }
    if (edit->selection.count && input_is_key_just_pressed(KEY_DELETE)) edit_selection_delete(edit);
}

static void bar_build(EDIT_CONTEXT* edit) {
    UI_BOX* bar = ui_row_begin("bar");
    bar->size[UI_AXIS_X] = UI_GROW(1);
    bar->layout.cross_align = UI_ALIGN_CENTER;
    bar->layout.gap = editor_sizes()->gap_small;
    const char *undo = yundo_undo_label(edit->journal), *redo = yundo_redo_label(edit->journal);
    const b8 wants_undo = step_button("undo", UI_ICON_UNDO_2, "Undo", undo);
    const b8 wants_redo = step_button("redo", UI_ICON_REDO_2, "Redo", redo);
    editor_muted(ui_label("The lights of the scene, without the editor"));
    ui_row_end();

    if (wants_undo) edit_undo(edit);
    if (wants_redo) edit_redo(edit);
    keys_update(edit);
}

static UI_BOX* pane_begin(const char* key, f32 share) {
    UI_BOX* pane = ui_column_begin(key);
    pane->size[UI_AXIS_X] = UI_GROW(share);
    pane->size[UI_AXIS_Y] = UI_GROW(1);
    return pane;
}

void game_level_builder_build(LEVEL_BUILDER_STATE* state, SCENE_TREE* tree, struct Camera* camera) {
    if (!state->initialized) {
        state->position = (Vector2){{{80.0f, 60.0f}}};
        state->size = (Vector2){{{820.0f, 520.0f}}};
        panel_scene_tree_init(&state->lights);
        panel_inspector_init(&state->inspector);
        state->initialized = true;
    }
    if (!state->open) {
        game_level_builder_scene_detach(state);
        return;
    }
    state->camera = camera;
    if (state->edit.tree != tree) edit_context_open(&state->edit, tree, ENTITY_HANDLE_INVALID, false);

    const PANEL_SCENE_TREE_CONFIG lights = {
        .shows_entity = is_light,
        .presets = EDIT_PRESET_BIT(EDIT_PRESET_POINT_LIGHT) | EDIT_PRESET_BIT(EDIT_PRESET_DIR_LIGHT),
        .row_build = row_build,
        .user = state,
    };
    const PANEL_INSPECTOR_CONFIG values = {
        .empty_text = "Select a light.",
        .shows_component = shows_component,
        .shows_property = shows_property,
        .property_build = property_build,
        .above_build = random_color_build,
        .has_no_add = true,
        .has_no_remove = true,
    };
    UI_WINDOW_CONFIG window = {.position = &state->position, .size = &state->size, .open = &state->open, .is_resizable = true, .min_size = {{{420.0f, 260.0f}}}};
    if (ui_window_begin_ex("Level Builder", &window)) {
        if (state->edit.tree) {
            bar_build(&state->edit);
            UI_BOX* panes = ui_row_begin("panes");
            panes->size[UI_AXIS_X] = panes->size[UI_AXIS_Y] = UI_GROW(1);
            pane_begin("lights", 2.0f);
            panel_scene_tree_build(&state->edit, &state->lights, &lights);
            ui_column_end();
            pane_begin("values", 3.0f);
            panel_inspector_build(&state->edit, &state->inspector, &values);
            ui_column_end();
            ui_row_end();
        } else {
            editor_muted(ui_label("No scene is loaded."));
        }
        ui_window_end();
    }
    panel_inspector_popups_build(&state->edit, &state->inspector, &values);
}

void game_level_builder_scene_detach(LEVEL_BUILDER_STATE* state) {
    if (state->edit.tree) edit_context_close(&state->edit);
}

void game_level_builder_destroy(LEVEL_BUILDER_STATE* state) {
    edit_context_destroy(&state->edit);
    panel_scene_tree_destroy(&state->lights);
    panel_inspector_destroy(&state->inspector);
}
//END Window
#endif  // YUI_YWMAA
