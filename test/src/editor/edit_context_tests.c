#ifdef YUI_YWMAA
// The Scene Tree and the Inspector in a program without the editor: only EDIT_CONTEXT and the panes (edit_context.h).
#include "edit_context_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <core/yname.h>
#include <edit_context.h>
#include <panel_inspector.h>
#include <panel_scene_tree.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#include <string.h>

static Vector2 measure_text(void* user_data, const UI_TEXT_DESC* desc, f32 max_width) {
    (void)user_data;
    (void)max_width;
    return (Vector2){{{(f32)desc->length * 8.0f, 18.0f}}};
}

//START A small program
typedef struct PROGRAM {
    SCENE_TREE* tree;
    EDIT_CONTEXT edit;
    PANEL_SCENE_TREE_STATE trees[2];
    PANEL_INSPECTOR_STATE inspectors[2];
    PANEL_SCENE_TREE_CONFIG tree_configs[2];
    PANEL_INSPECTOR_CONFIG inspector_configs[2];
    UI_CONTEXT ui;
    u32 above_count, property_count, removed_count;  // how often its functions were asked in the last frame
    Vector2 slider;                                  // the middle of its own
} PROGRAM;

static b8 program_begin(PROGRAM* program) {
    memset(program, 0, sizeof(*program));
    program->tree = yname_system_init() ? scene_tree_create(&(SCENE_TREE_CONFIG){0}) : 0;
    if (!program->tree || !edit_context_open(&program->edit, program->tree, ENTITY_HANDLE_INVALID, false)) return false;
    for (u32 i = 0; i < 2; ++i) {
        panel_scene_tree_init(&program->trees[i]);
        panel_inspector_init(&program->inspectors[i]);
        program->tree_configs[i] = (PANEL_SCENE_TREE_CONFIG){.key = i ? "b" : "a", .user = program};
        program->inspector_configs[i] = (PANEL_INSPECTOR_CONFIG){.key = i ? "b" : "a", .user = program};
    }
    ui_context_create(&(UI_CONFIG){.measure_text = measure_text, .default_backend = UI_BACKEND_RENDERED}, &program->ui);
    ui_context_set_current(&program->ui);
    return true;
}

static void program_end(PROGRAM* program) {
    ui_context_destroy(&program->ui);
    edit_context_destroy(&program->edit);
    scene_tree_destroy(program->tree);
    for (u32 i = 0; i < 2; ++i) {
        panel_scene_tree_destroy(&program->trees[i]);
        panel_inspector_destroy(&program->inspectors[i]);
    }
}

// All four in the same box.
static void program_frame(PROGRAM* program, Vector2 pointer, b8 is_down) {
    program->above_count = program->property_count = 0;
    UI_INPUT input = {.delta_time = 0.016f, .pointer_count = 1};
    input.pointers[0].id = 1;
    input.pointers[0].position = pointer;
    input.pointers[0].buttons = is_down ? UI_POINTER_BUTTON_LEFT : 0;
    ui_input_set(&input);
    ui_begin_frame(1600.0f, 900.0f);
    UI_BOX* row = ui_row_begin("program");
    row->size[UI_AXIS_X] = row->size[UI_AXIS_Y] = UI_GROW(1);
    for (u32 i = 0; i < 2; ++i) panel_scene_tree_build(&program->edit, &program->trees[i], &program->tree_configs[i]);
    for (u32 i = 0; i < 2; ++i) panel_inspector_build(&program->edit, &program->inspectors[i], &program->inspector_configs[i]);
    ui_row_end();
    for (u32 i = 0; i < 2; ++i) panel_inspector_popups_build(&program->edit, &program->inspectors[i], &program->inspector_configs[i]);
    ui_end_frame();
}

static const Vector2 nowhere = {{{1590.0f, 890.0f}}};
//END A small program

static f32 range_of(const PROGRAM* program, ENTITY_HANDLE entity) {
    const POINT_LIGHT_COMP* light = yworld_get(program->tree->world, entity, program->tree->point_light);
    return light ? light->range : -1.0f;
}

static b8 only_lights(EDIT_CONTEXT* edit, ENTITY_HANDLE entity, void* user) {
    (void)user;
    return yworld_has(edit->tree->world, entity, edit->tree->point_light);
}

static u8 edit_context_filter_keeps_the_scene(void) {
    PROGRAM program;
    expect_to_be_true(program_begin(&program));
    EDIT_CONTEXT* edit = &program.edit;
    const ENTITY_HANDLE house = edit_create(edit, EDIT_PRESET_EMPTY, ENTITY_HANDLE_INVALID);
    const ENTITY_HANDLE lamp = edit_create(edit, EDIT_PRESET_POINT_LIGHT, house);
    const ENTITY_HANDLE holder = edit_create(edit, EDIT_PRESET_EMPTY, lamp);
    const ENTITY_HANDLE small = edit_create(edit, EDIT_PRESET_POINT_LIGHT, holder);
    edit_create(edit, EDIT_PRESET_CAMERA, ENTITY_HANDLE_INVALID);
    program.tree_configs[0].shows_entity = only_lights;
    program_frame(&program, nowhere, false);

    // The lamp moves up, and the small one is right below it. Their parents in the scene are the same.
    const PANEL_SCENE_TREE_STATE* lights = &program.trees[0];
    expect_should_be(2u, lights->row_count);
    expect_to_be_true(entity_handle_equals(lights->rows[0].entity, lamp) && lights->rows[0].depth == 0 && lights->rows[0].has_children);
    expect_to_be_true(entity_handle_equals(lights->rows[0].parent, house));
    expect_to_be_true(entity_handle_equals(lights->rows[1].entity, small) && lights->rows[1].depth == 1);
    expect_to_be_true(entity_handle_equals(((const HIERARCHY_COMP*)yworld_get(program.tree->world, small, program.tree->hierarchy))->parent, holder));
    // The other pane has everything, and folds by itself.
    expect_should_be(5u, program.trees[1].row_count);
    panel_scene_tree_collapse(&program.trees[1], house);
    program_frame(&program, nowhere, false);
    expect_should_be(2u, program.trees[1].row_count);
    expect_should_be(2u, lights->row_count);

    program_end(&program);
    return true;
}

static void above_build(EDIT_CONTEXT* edit, void* user) {
    (void)edit;
    ++((PROGRAM*)user)->above_count;
}
static b8 no_falloff(EDIT_CONTEXT* edit, COMPONENT_ID component, const YPROPERTY_DESC* property, void* user) {
    (void)edit, (void)component, (void)user;
    return strncmp(property->name, "falloff_", 8) != 0;
}
static b8 only_point_light(EDIT_CONTEXT* edit, COMPONENT_ID component, void* user) {
    (void)user;
    return component == edit->tree->point_light;
}
static b8 range_slider(EDIT_CONTEXT* edit, const INSPECTOR_FIELD* field, void* user) {
    (void)edit;
    PROGRAM* program = user;
    ++program->property_count;
    if (strcmp(field->property->name, "range") != 0) return false;
    f32 range = *(const f32*)field->value;
    const b8 is_changed = ui_slider("##own_range", &range, 0.0f, 100.0f);
    const UI_BOX* box = ui_last_box();
    program->slider = (Vector2){{{box->rect.x + box->rect.w * 0.5f, box->rect.y + box->rect.h * 0.5f}}};
    if (is_changed) panel_inspector_field_set(field, &range);
    return true;
}

static u8 edit_context_own_fields_and_undo(void) {
    PROGRAM program;
    expect_to_be_true(program_begin(&program));
    EDIT_CONTEXT* edit = &program.edit;
    const ENTITY_HANDLE a = edit_create(edit, EDIT_PRESET_POINT_LIGHT, ENTITY_HANDLE_INVALID);
    const ENTITY_HANDLE b = edit_create(edit, EDIT_PRESET_POINT_LIGHT, ENTITY_HANDLE_INVALID);
    PANEL_INSPECTOR_CONFIG* config = &program.inspector_configs[0];
    config->above_build = above_build;
    config->property_build = range_slider;
    config->shows_component = only_point_light;
    config->shows_property = no_falloff;

    edit_selection_clear(edit);
    program_frame(&program, nowhere, false);
    expect_should_be(0u, program.above_count);
    edit_selection_set(edit, a);
    edit_selection_add(edit, b);
    for (u32 i = 0; i < 3; ++i) program_frame(&program, nowhere, false);
    expect_should_be(1u, program.above_count);
    expect_should_be(2u, program.property_count);  // color and range, and nothing of the others

    // Dragging its own slider: both lights, and one step.
    const f32 before = range_of(&program, a);
    Vector2 pointer = program.slider;
    program_frame(&program, pointer, false);
    for (u32 i = 0; i < 4; ++i) {
        program_frame(&program, pointer, true);
        pointer.x += 6.0f;
    }
    program_frame(&program, pointer, false);
    program_frame(&program, nowhere, false);
    expect_to_be_true(range_of(&program, a) > 40.0f);
    expect_float_to_be(range_of(&program, a), range_of(&program, b));
    expect_to_be_false(yundo_is_in_group(edit->journal));
    expect_to_be_true(edit_undo(edit));
    expect_float_to_be(before, range_of(&program, a));
    expect_float_to_be(before, range_of(&program, b));
    expect_to_be_true(yworld_is_alive(program.tree->world, b));  // not its making, which is the step before

    // What isn't shown is still changed by undo.
    const yname hidden = yname_hash("falloff_quadratic");
    f32 value = 0.75f;
    const f32 old = ((const POINT_LIGHT_COMP*)yworld_get(program.tree->world, a, program.tree->point_light))->falloff_quadratic;
    expect_to_be_true(scene_undo_property_set(edit->undo, a, program.tree->point_light, hidden, &value));
    program_frame(&program, nowhere, false);
    expect_to_be_true(edit_undo(edit));
    program_frame(&program, nowhere, false);
    expect_float_to_be(old, ((const POINT_LIGHT_COMP*)yworld_get(program.tree->world, a, program.tree->point_light))->falloff_quadratic);

    // Only looking.
    config->is_readonly = true;
    pointer = program.slider;
    program_frame(&program, pointer, false);
    program_frame(&program, pointer, true);
    program_frame(&program, pointer, false);
    expect_float_to_be(before, range_of(&program, a));

    program_end(&program);
    return true;
}

static u8 edit_context_one_per_tree(void) {
    PROGRAM program;
    expect_to_be_true(program_begin(&program));
    EDIT_CONTEXT other = {0};
    expect_to_be_false(edit_context_open(&other, program.tree, ENTITY_HANDLE_INVALID, false));
    expect_to_be_true(other.tree == 0);

    // Copied entities outlive the scene, and can be pasted in another one.
    edit_create(&program.edit, EDIT_PRESET_POINT_LIGHT, ENTITY_HANDLE_INVALID);
    expect_to_be_true(edit_copy(&program.edit));
    edit_context_close(&program.edit);
    program_frame(&program, nowhere, false);  // without a scene
    expect_to_be_true(edit_context_open(&other, program.tree, ENTITY_HANDLE_INVALID, false));
    edit_context_destroy(&other);

    SCENE_TREE* second = scene_tree_create(&(SCENE_TREE_CONFIG){0});
    expect_to_be_true(edit_context_open(&program.edit, second, ENTITY_HANDLE_INVALID, false));
    expect_to_be_true(edit_paste(&program.edit));
    program_frame(&program, nowhere, false);
    expect_should_be(1u, program.trees[0].row_count);
    expect_should_be(1u, program.edit.selection.count);
    expect_to_be_true(yworld_has(second->world, program.edit.selection.primary, second->point_light));
    expect_to_be_true(edit_undo(&program.edit));
    program_frame(&program, nowhere, false);
    expect_should_be(0u, program.trees[0].row_count);
    edit_context_close(&program.edit);
    scene_tree_destroy(second);

    program_end(&program);
    return true;
}

static u8 edit_context_two_of_each_allocate_nothing(void) {
    PROGRAM program;
    expect_to_be_true(program_begin(&program));
    for (u32 i = 0; i < 12; ++i) edit_create(&program.edit, (E_EDIT_PRESET)(i % EDIT_PRESET_COUNT), ENTITY_HANDLE_INVALID);
    program.tree_configs[1].shows_entity = only_lights;
    scene_tree_update(program.tree);
    for (u32 i = 0; i < 4; ++i) program_frame(&program, nowhere, false);
    MEMORY_HEAP_STATS before = {0}, after = {0};
    ymemory_heap_stats(&before);
    for (u32 i = 0; i < 20; ++i) program_frame(&program, nowhere, false);
    ymemory_heap_stats(&after);
    expect_should_be(before.total_allocations, after.total_allocations);
    program_end(&program);
    return true;
}

static const UI_BOX* ec_box_find(const UI_CONTEXT* ui, const char* name) {
    for (u32 i = 1; i < ui->box_capacity; ++i) {
        const UI_BOX* box = &ui->boxes[i];
        if (!box->id || box->last_frame_touched != ui->frame_index) continue;
        if ((box->label && strcmp(box->label, name) == 0) ||
            (box->text && box->text_length == strlen(name) && memcmp(box->text, name, box->text_length) == 0)) {
            return box;
        }
    }
    return 0;
}

static b8 ec_click(PROGRAM* program, const char* name) {
    const UI_BOX* box = ec_box_find(&program->ui, name);
    if (!box) return false;
    const Vector2 pt = {{{box->rect.x + box->rect.w * 0.5f, box->rect.y + box->rect.h * 0.5f}}};
    program_frame(program, pt, true);
    program_frame(program, pt, false);
    return true;
}

static u8 edit_context_add_component_grouped_menu(void) {
    PROGRAM program;
    expect_to_be_true(program_begin(&program));
    program.inspector_configs[1].has_no_add = true;  // Only test pane 0's Add Component button.
    const ENTITY_HANDLE e = edit_create(&program.edit, EDIT_PRESET_EMPTY, ENTITY_HANDLE_INVALID);
    edit_selection_set(&program.edit, e);
    program_frame(&program, nowhere, false);
    program_frame(&program, nowhere, false);

    // Click "+ Add Component" -> grouped, fixed-size scrollable menu opens.
    expect_to_be_true(ec_click(&program, UI_ICON_PLUS " Add Component"));
    program_frame(&program, nowhere, false);
    const UI_BOX* menu = ec_box_find(&program.ui, "##add_comp_menu");
    const UI_BOX* scroll = ec_box_find(&program.ui, "##add_scroll");
    expect_to_be_true(menu != 0 && menu->rect.w >= 240.0f && menu->rect.w <= 320.0f);
    expect_to_be_true(scroll != 0 && scroll->rect.h > 0.0f && scroll->rect.h <= 340.0f);
    expect_to_be_true(ec_box_find(&program.ui, "Rendering") != 0);
    expect_to_be_true(ec_box_find(&program.ui, "Lighting") != 0);
    expect_to_be_true(ec_box_find(&program.ui, "Physics") != 0);

    // Click "Lighting" category submenu -> click "PointLight" adds PointLight.
    expect_to_be_true(ec_click(&program, "Lighting"));
    program_frame(&program, nowhere, false);
    expect_to_be_true(ec_click(&program, "PointLight"));
    expect_to_be_true(yworld_has(program.tree->world, e, program.tree->point_light));

    // Re-open "+ Add Component", filter for "AudioSource", submit with Enter -> adds AudioSource.
    program_frame(&program, nowhere, false);
    expect_to_be_true(ec_click(&program, UI_ICON_PLUS " Add Component"));
    program_frame(&program, nowhere, false);
    strcpy(program.inspectors[0].add_filter, "AudioSource");
    program_frame(&program, nowhere, false);
    ui_event_key(UI_KEY_ENTER, 0);
    program_frame(&program, nowhere, false);
    expect_to_be_true(yworld_has(program.tree->world, e, program.tree->audio_source));

    program_end(&program);
    return true;
}

void edit_context_register_tests(void) {
    test_manager_register_test(edit_context_filter_keeps_the_scene, "Panes without the editor: a filtered Scene Tree beside a whole one, the scene stays as it is");
    test_manager_register_test(edit_context_own_fields_and_undo, "Panes without the editor: own fields and buttons in the Inspector, hidden properties, one undo step for a drag");
    test_manager_register_test(edit_context_one_per_tree, "Panes without the editor: one context for a tree, copies go to another scene");
    test_manager_register_test(edit_context_two_of_each_allocate_nothing, "Panes without the editor: two of each allocate nothing when idle");
    test_manager_register_test(edit_context_add_component_grouped_menu, "Inspector: grouped scrollable Add Component menu and search submit");
}
#else
#include "edit_context_tests.h"
void edit_context_register_tests(void) {}
#endif
