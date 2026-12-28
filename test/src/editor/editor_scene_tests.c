#ifdef YUI_YWMAA
#include "editor_scene_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <core/yname.h>
#include <core/yreflect.h>
#include <core/yundo.h>
#include <editor_internal.h>
#include <math/ymath.h>
#include <panel_inspector.h>
#include <panel_scene_tree.h>
#include <scene/scene_tree.h>
#include <scene/scene_undo.h>
#include <ui/ui_core.h>
#include <ui/ui_widgets.h>

#include <math.h>
#include <string.h>

// Custom reflected component covering every YPROPERTY_DESC type for Inspector tests.
typedef enum TEST_MODE {
    TEST_MODE_IDLE = 0,
    TEST_MODE_RUN = 1,
    TEST_MODE_JUMP = 2,
} TEST_MODE;

typedef enum TEST_BITS {
    TEST_BIT_A = 1,
    TEST_BIT_B = 2,
    TEST_BIT_C = 4,
} TEST_BITS;

typedef struct TEST_INNER {
    f32 weight;
    b8 enabled;
} TEST_INNER;

#define TEST_INNER_DEFAULT ((TEST_INNER){.weight = 1.5f, .enabled = true})

YPROPERTY_STRUCT(TEST_INNER, TEST_INNER_DEFAULT,
    YPROPERTY_F32(TEST_INNER, weight, YPROP_ALL, .min = 0.0, .max = 10.0),
    YPROPERTY_BOOL(TEST_INNER, enabled, YPROP_ALL));

typedef struct TEST_MEGA {
    b8 flag;
    i32 count_i32;
    u32 count_u32;
    i64 count_i64;
    u64 count_u64;
    f32 ratio;
    f64 precise;
    Vector2 v2;
    Vector3 v3;
    Vector4 v4;
    Quaternion rot;
    Color tint;
    char label[32];
    yname tag;
    ASSET_ID asset;
    ENTITY_HANDLE target;
    TEST_MODE mode;
    u32 bits;
    TEST_INNER inner;
    f32 arr[3];
    YLIST(f32, 4) list;
    f32 readonly_val;
} TEST_MEGA;

#define TEST_MEGA_DEFAULT ((TEST_MEGA){ \
    .flag = true, \
    .count_i32 = 42, \
    .count_u32 = 7, \
    .count_i64 = -123456789012LL, \
    .count_u64 = 987654321098ULL, \
    .ratio = 0.5f, \
    .precise = 2.25, \
    .v2 = {{{1.0f, 2.0f}}}, \
    .v3 = {{{3.0f, 4.0f, 5.0f}}}, \
    .v4 = {{{1.0f, 2.0f, 3.0f, 4.0f}}}, \
    .rot = {{{0.0f, 0.0f, 0.0f, 1.0f}}}, \
    .tint = {{{0.2f, 0.4f, 0.8f, 1.0f}}}, \
    .label = "hello", \
    .mode = TEST_MODE_IDLE, \
    .bits = TEST_BIT_A, \
    .inner = TEST_INNER_DEFAULT, \
    .arr = {1.0f, 2.0f, 3.0f}, \
    .list = {.count = 2, .items = {10.0f, 20.0f}}, \
    .readonly_val = 99.0f, \
})

static const YENUM_VALUE g_test_mode_values[] = {
    YENUM("idle", TEST_MODE_IDLE, .label = "Idle"),
    YENUM("run", TEST_MODE_RUN, .label = "Run"),
    YENUM("jump", TEST_MODE_JUMP, .label = "Jump"),
};

static const YENUM_VALUE g_test_bit_values[] = {
    YENUM("a", TEST_BIT_A, .label = "Alpha"),
    YENUM("b", TEST_BIT_B, .label = "Beta"),
    YENUM("c", TEST_BIT_C, .label = "Gamma"),
};

YPROPERTY_STRUCT(TEST_MEGA, TEST_MEGA_DEFAULT,
    YPROPERTY_BOOL(TEST_MEGA, flag, YPROP_ALL),
    YPROPERTY_I32(TEST_MEGA, count_i32, YPROP_ALL, .min = -100.0, .max = 100.0),
    YPROPERTY_U32(TEST_MEGA, count_u32, YPROP_ALL, .min = 0.0, .max = 50.0),
    YPROPERTY_I64(TEST_MEGA, count_i64, YPROP_ALL),
    YPROPERTY_U64(TEST_MEGA, count_u64, YPROP_ALL),
    YPROPERTY_F32(TEST_MEGA, ratio, YPROP_ALL, .min = 0.0, .max = 1.0, .step = 0.05),
    YPROPERTY_F64(TEST_MEGA, precise, YPROP_ALL, .min = -10.0, .max = 10.0),
    YPROPERTY_VEC2(TEST_MEGA, v2, YPROP_ALL),
    YPROPERTY_VEC3(TEST_MEGA, v3, YPROP_ALL),
    YPROPERTY_VEC4(TEST_MEGA, v4, YPROP_ALL),
    YPROPERTY_QUAT(TEST_MEGA, rot, YPROP_ALL),
    YPROPERTY_COLOR(TEST_MEGA, tint, YPROP_ALL),
    YPROPERTY_STRING(TEST_MEGA, label, YPROP_ALL),
    YPROPERTY_YNAME(TEST_MEGA, tag, YPROP_ALL),
    YPROPERTY_ASSET_ID(TEST_MEGA, asset, YPROP_ALL),
    YPROPERTY_ENTITY_HANDLE(TEST_MEGA, target, YPROP_ALL),
    YPROPERTY_ENUM(TEST_MEGA, mode, g_test_mode_values, YPROP_ALL),
    YPROPERTY_FLAGS(TEST_MEGA, bits, g_test_bit_values, YPROP_ALL),
    YPROPERTY_NESTED(TEST_MEGA, inner, TEST_INNER, YPROP_ALL),
    YPROPERTY_ARRAY(TEST_MEGA, arr, YPROPERTY_F32(TEST_MEGA, arr[0], YPROP_ALL), YPROP_ALL),
    YPROPERTY_LIST(TEST_MEGA, list, YPROPERTY_F32(TEST_MEGA, list.items[0], YPROP_ALL), YPROP_ALL),
    YPROPERTY_F32(TEST_MEGA, readonly_val, YPROP_ALL | YPROP_READONLY));

static Vector2 measure_text(void* user_data, const UI_TEXT_DESC* desc, f32 max_width) {
    (void)user_data;
    (void)max_width;
    return (Vector2){{{(f32)desc->length * 8.0f, 18.0f}}};
}

typedef struct TEST_HOST {
    EDITOR editor;
    SCENE_TREE* tree;
    YUNDO* journal;
    SCENE_UNDO* undo;
    ENTITY_HANDLE root;
    UI_CONTEXT ui;
} TEST_HOST;

static b8 host_begin(TEST_HOST* host) {
    memset(host, 0, sizeof(*host));
    if (!yname_system_init()) return false;
    host->tree = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = 0});
    if (!host->tree) return false;
    host->journal = yundo_create(0);
    if (!host->journal) {
        scene_tree_destroy(host->tree);
        return false;
    }
    host->undo = scene_undo_create(host->tree, host->journal);
    if (!host->undo) {
        yundo_destroy(host->journal);
        scene_tree_destroy(host->tree);
        return false;
    }
    TRANSFORM_COMP place = TRANSFORM_COMP_DEFAULT;
    NAME_COMP name = {yname_create("Root")};
    host->root = yworld_spawn(host->tree->world, (COMPONENT_VALUE[]){
        {host->tree->name, &name},
        {host->tree->transform, &place},
        {host->tree->world_transform, 0},
    }, 3);
    scene_tree_update(host->tree);
    yundo_saved_set(host->journal);

    host->editor.edit.tree = host->tree;
    host->editor.edit.root = host->root;
    host->editor.edit.journal = host->journal;
    host->editor.edit.undo = host->undo;
    host->editor.is_open = true;
    editor_context_init(&host->editor);
    panel_scene_tree_init(&host->editor.scene_tree_panel);
    panel_inspector_init(&host->editor.inspector_panel);
    editor_assets_init(&host->editor);
    panel_asset_browser_init(&host->editor.asset_browser);
    panel_asset_inspector_init(&host->editor.asset_inspector);

    ui_context_create(&(UI_CONFIG){.measure_text = measure_text, .default_backend = UI_BACKEND_RENDERED}, &host->ui);
    ui_context_set_current(&host->ui);
    return true;
}

static void host_end(TEST_HOST* host) {
    ui_context_destroy(&host->ui);
    edit_context_destroy(&host->editor.edit);
    scene_tree_destroy(host->tree);
    panel_scene_tree_destroy(&host->editor.scene_tree_panel);
    panel_inspector_destroy(&host->editor.inspector_panel);
    panel_asset_inspector_destroy(&host->editor.asset_inspector);
    panel_asset_browser_destroy(&host->editor.asset_browser);
    editor_assets_destroy(&host->editor);
}

static void host_frame(TEST_HOST* host, f32 pointer_x, f32 pointer_y, b8 pointer_down) {
    UI_INPUT input = {.delta_time = 0.016f};
    input.pointer_count = 1;
    input.pointers[0].id = 1;
    input.pointers[0].position = (Vector2){{{pointer_x, pointer_y}}};
    input.pointers[0].buttons = pointer_down ? UI_POINTER_BUTTON_LEFT : 0;
    ui_input_set(&input);
    ui_begin_frame(1280.0f, 720.0f);
    UI_BOX* row = ui_row_begin("host");
    row->size[UI_AXIS_X] = row->size[UI_AXIS_Y] = UI_GROW(1);
    UI_BOX* left = ui_column_begin("left");
    left->size[UI_AXIS_X] = UI_FIXED(360.0f);
    left->size[UI_AXIS_Y] = UI_GROW(1);
    editor_scene_tree_pane_build(&host->editor);
    ui_column_end();
    UI_BOX* right = ui_column_begin("right");
    right->size[UI_AXIS_X] = UI_FIXED(420.0f);
    right->size[UI_AXIS_Y] = UI_GROW(1);
    editor_inspector_pane_build(&host->editor);
    ui_column_end();
    ui_row_end();
    editor_inspector_popups_build(&host->editor);
    ui_end_frame();
}

static u8 editor_scene_presets_and_undo(void) {
    TEST_HOST host;
    expect_to_be_true(host_begin(&host));
    YWORLD* w = host.tree->world;

    ENTITY_HANDLE empty = edit_create(&host.editor.edit, EDIT_PRESET_EMPTY, host.root);
    ENTITY_HANDLE mesh = edit_create(&host.editor.edit, EDIT_PRESET_MESH, host.root);
    ENTITY_HANDLE sun = edit_create(&host.editor.edit, EDIT_PRESET_DIR_LIGHT, host.root);
    ENTITY_HANDLE lamp = edit_create(&host.editor.edit, EDIT_PRESET_POINT_LIGHT, host.root);
    ENTITY_HANDLE cam = edit_create(&host.editor.edit, EDIT_PRESET_CAMERA, host.root);

    expect_to_be_true(yworld_is_alive(w, empty) && yworld_has(w, empty, host.tree->transform));
    expect_to_be_true(yworld_has(w, mesh, host.tree->mesh_instance));
    expect_to_be_true(yworld_has(w, sun, host.tree->directional_light));
    expect_to_be_true(yworld_has(w, lamp, host.tree->point_light));
    expect_to_be_true(yworld_has(w, cam, host.tree->camera));

    const HIERARCHY_COMP* h = yworld_get(w, cam, host.tree->hierarchy);
    expect_to_be_true(h && entity_handle_equals(h->parent, host.root));

    // Undo all 5 preset spawns.
    for (u32 i = 0; i < 5; ++i) expect_to_be_true(editor_undo(&host.editor));
    expect_to_be_false(yworld_is_alive(w, empty));
    expect_to_be_false(yworld_is_alive(w, cam));
    expect_to_be_true(yundo_is_saved(host.journal));

    // Redo all 5 preset spawns and confirm scene_undo_entity_now remaps handles.
    for (u32 i = 0; i < 5; ++i) expect_to_be_true(editor_redo(&host.editor));
    ENTITY_HANDLE cam_now = scene_undo_entity_now(host.undo, cam);
    expect_to_be_true(yworld_is_alive(w, cam_now) && yworld_has(w, cam_now, host.tree->camera));

    // Selection remap keeps an entity selected across property undo/redo.
    edit_selection_set(&host.editor.edit, cam_now);
    f32 fov = 70.0f;
    yundo_group_begin(host.journal, "Field of view");
    scene_undo_property_set(host.undo, cam_now, host.tree->camera, yname_hash("fov_degrees"), &fov);
    yundo_group_end(host.journal);
    expect_to_be_true(editor_undo(&host.editor));
    expect_to_be_true(host.editor.edit.selection.count == 1u);
    expect_to_be_true(entity_handle_equals(host.editor.edit.selection.entities[0], cam_now));

    host_end(&host);
    return true;
}

static b8 children_are(const SCENE_TREE* tree, ENTITY_HANDLE parent, const ENTITY_HANDLE* wanted, u32 count) {
    ENTITY_HANDLE child = ((const HIERARCHY_COMP*)yworld_get(tree->world, parent, tree->hierarchy))->first_child;
    for (u32 i = 0; i < count; ++i) {
        if (!entity_handle_equals(child, wanted[i])) return false;
        child = ((const HIERARCHY_COMP*)yworld_get(tree->world, child, tree->hierarchy))->next_sibling;
    }
    return !entity_handle_is_valid(child);
}

// The place of the row with this number in the Scene Tree.
static UI_RECT tree_row(const TEST_HOST* host, u32 index) {
    f32 top = -1.0f;
    UI_RECT found = {0};
    for (u32 k = 0; k <= index; ++k) {
        f32 next = 1.0e9f;
        for (u32 i = 1; i < host->ui.box_capacity; ++i) {
            const UI_BOX* box = &host->ui.boxes[i];
            if (box->aria != UI_ARIA_TREE_ITEM || box->last_frame_touched != host->ui.frame_index || box->rect.y <= top || box->rect.y >= next) continue;
            next = box->rect.y;
            found = box->rect;
        }
        top = next;
    }
    return found;
}

// Drags one row onto a part of another: 0 its upper edge, 1 its lower one.
static void tree_drag_at(TEST_HOST* host, u32 from, u32 to, f32 part, f32 offset) {
    const UI_RECT a = tree_row(host, from), b = tree_row(host, to);
    const f32 x = a.x + offset, y = a.y + a.h * 0.5f, end = b.y + b.h * part;
    host_frame(host, x, y, false);
    host_frame(host, x, y, true);
    for (u32 i = 1; i <= 4; ++i) host_frame(host, x, y + (end - y) * (f32)i / 4.0f, true);
    host_frame(host, x, end, true);
    host_frame(host, x, end, false);
    for (u32 i = 0; i < 3; ++i) host_frame(host, 700.0f, 700.0f, false);
}

static void tree_drag(TEST_HOST* host, u32 from, u32 to, f32 part) { tree_drag_at(host, from, to, part, 90.0f); }

static u8 editor_scene_rows_are_dropped(void) {
    TEST_HOST host;
    expect_to_be_true(host_begin(&host));
    SCENE_TREE* tree = host.tree;
    ENTITY_HANDLE e[3];
    for (u32 i = 0; i < 3; ++i) e[i] = edit_create(&host.editor.edit, EDIT_PRESET_MESH, host.root);
    edit_selection_clear(&host.editor.edit);
    for (u32 i = 0; i < 4; ++i) host_frame(&host, 700.0f, 700.0f, false);
    // Rows: 0 the root, 1 to 3 the entities.
    tree_drag(&host, 3, 1, 0.1f);  // above the first
    expect_to_be_true(children_are(tree, host.root, (ENTITY_HANDLE[]){e[2], e[0], e[1]}, 3));
    tree_drag(&host, 1, 2, 0.9f);  // below the second
    expect_to_be_true(children_are(tree, host.root, (ENTITY_HANDLE[]){e[0], e[2], e[1]}, 3));
    tree_drag(&host, 3, 0, 0.9f);  // below an open one: its first child
    expect_to_be_true(children_are(tree, host.root, (ENTITY_HANDLE[]){e[1], e[0], e[2]}, 3));
    tree_drag(&host, 1, 3, 1.8f);  // below all of them
    expect_to_be_true(children_are(tree, host.root, (ENTITY_HANDLE[]){e[0], e[2], e[1]}, 3));
    tree_drag(&host, 1, 2, 0.5f);  // into one
    expect_to_be_true(children_are(tree, host.root, (ENTITY_HANDLE[]){e[2], e[1]}, 2));
    expect_to_be_true(children_are(tree, e[2], e, 1));
    // Where it is already: no step for undo.
    tree_drag(&host, 3, 1, 0.1f);
    expect_to_be_true(children_are(tree, host.root, (ENTITY_HANDLE[]){e[1], e[2]}, 2));
    tree_drag(&host, 1, 2, 0.1f);
    expect_to_be_true(children_are(tree, host.root, (ENTITY_HANDLE[]){e[1], e[2]}, 2));
    // Left of the name of one that is further in: below what that one is in.
    tree_drag_at(&host, 1, 3, 0.2f, 4.0f);
    expect_to_be_true(children_are(tree, host.root, (ENTITY_HANDLE[]){e[2], e[1]}, 2));
    expect_to_be_true(children_are(tree, e[2], e, 1));
    for (u32 i = 0; i < 7; ++i) expect_to_be_true(editor_undo(&host.editor));
    expect_to_be_true(children_are(tree, host.root, e, 3));
    host_end(&host);
    return true;
}

static u8 editor_scene_click_on_nothing(void) {
    TEST_HOST host;
    expect_to_be_true(host_begin(&host));
    EDIT_CONTEXT* edit = &host.editor.edit;
    ENTITY_HANDLE e[3];
    for (u32 i = 0; i < 3; ++i) e[i] = edit_create(edit, EDIT_PRESET_MESH, host.root);
    edit_selection_set(edit, e[0]);
    edit_selection_add(edit, e[1]);
    for (u32 i = 0; i < 4; ++i) host_frame(&host, 700.0f, 700.0f, false);
    const UI_RECT last = tree_row(&host, 3);
    const f32 x = last.x + 90.0f, y = last.y + last.h * 2.5f;
    // Pressed there and let go on a row isn't a click on nothing.
    host_frame(&host, x, y, false);
    host_frame(&host, x, y, true);
    host_frame(&host, x, last.y + last.h * 0.5f, true);
    host_frame(&host, x, last.y + last.h * 0.5f, false);
    host_frame(&host, x, y, false);
    expect_to_be_true(edit->selection.count > 1);
    host_frame(&host, x, y, true);
    host_frame(&host, x, y, false);
    host_frame(&host, x, y, false);
    expect_should_be(0, edit->selection.count);
    // A row still selects.
    host_frame(&host, x, last.y + last.h * 0.5f, false);
    host_frame(&host, x, last.y + last.h * 0.5f, true);
    host_frame(&host, x, last.y + last.h * 0.5f, false);
    host_frame(&host, x, last.y + last.h * 0.5f, false);
    expect_should_be(1, edit->selection.count);
    host_end(&host);
    return true;
}

static ENTITY_HANDLE tree_key(TEST_HOST* host, E_UI_KEY key, u8 modifiers) {
    ui_event_key(key, modifiers);
    for (u32 i = 0; i < 2; ++i) host_frame(host, 100.0f, 300.0f, false);
    return host->editor.edit.selection.count ? host->editor.edit.selection.primary : ENTITY_HANDLE_INVALID;
}

static u8 editor_scene_arrow_keys(void) {
    TEST_HOST host;
    expect_to_be_true(host_begin(&host));
    EDIT_CONTEXT* edit = &host.editor.edit;
    ENTITY_HANDLE e[3];
    for (u32 i = 0; i < 3; ++i) e[i] = edit_create(edit, EDIT_PRESET_MESH, i == 1 ? e[0] : host.root);
    edit_selection_clear(edit);
    // The rows: root, 0 with 1 in it, 2. The pointer is over the list, nothing was clicked.
    for (u32 i = 0; i < 4; ++i) host_frame(&host, 100.0f, 300.0f, false);
    expect_to_be_true(entity_handle_equals(tree_key(&host, UI_KEY_DOWN, 0), host.root));
    expect_to_be_true(entity_handle_equals(tree_key(&host, UI_KEY_DOWN, 0), e[0]));
    expect_to_be_true(entity_handle_equals(tree_key(&host, UI_KEY_RIGHT, 0), e[1]));
    expect_to_be_true(entity_handle_equals(tree_key(&host, UI_KEY_LEFT, 0), e[0]));
    expect_to_be_true(entity_handle_equals(tree_key(&host, UI_KEY_LEFT, 0), e[0]));  // folded
    expect_should_be(3, host.editor.scene_tree_panel.row_count);
    expect_to_be_true(entity_handle_equals(tree_key(&host, UI_KEY_DOWN, 0), e[2]));
    expect_to_be_true(entity_handle_equals(tree_key(&host, UI_KEY_HOME, 0), host.root));
    expect_to_be_true(entity_handle_equals(tree_key(&host, UI_KEY_END, 0), e[2]));
    // With Shift it grows, and gets smaller on the way back.
    tree_key(&host, UI_KEY_UP, UI_MODIFIER_SHIFT);
    expect_to_be_true(entity_handle_equals(tree_key(&host, UI_KEY_UP, UI_MODIFIER_SHIFT), host.root));
    expect_should_be(3, edit->selection.count);
    expect_to_be_true(entity_handle_equals(tree_key(&host, UI_KEY_DOWN, UI_MODIFIER_SHIFT), e[0]));
    expect_should_be(2, edit->selection.count);
    // Enter edits the name, and Enter again gives the arrows back.
    tree_key(&host, UI_KEY_ENTER, 0);
    expect_to_be_true(host.editor.scene_tree_panel.rename_active);
    tree_key(&host, UI_KEY_ENTER, 0);
    expect_to_be_false(host.editor.scene_tree_panel.rename_active);
    expect_to_be_true(entity_handle_equals(tree_key(&host, UI_KEY_DOWN, 0), e[2]));
    host_end(&host);
    // In a grid.
    expect_should_be(4, ui_list_step(UI_KEY_DOWN, 1, 5, 3, 2));
    expect_should_be(4, ui_list_step(UI_KEY_DOWN, 2, 5, 3, 2));
    expect_should_be(4, ui_list_step(UI_KEY_DOWN, 4, 5, 3, 2));
    expect_should_be(1, ui_list_step(UI_KEY_UP, 4, 5, 3, 2));
    expect_should_be(3, ui_list_step(UI_KEY_RIGHT, 2, 5, 3, 2));
    expect_should_be(4, ui_list_step(UI_KEY_UP, 5, 5, 3, 2));
    return true;
}

static u8 editor_scene_order_and_hiding(void) {
    TEST_HOST host;
    expect_to_be_true(host_begin(&host));
    SCENE_TREE* tree = host.tree;
    EDIT_CONTEXT* edit = &host.editor.edit;
    const ENTITY_HANDLE top = edit_create(edit, EDIT_PRESET_EMPTY, host.root);
    ENTITY_HANDLE e[4];
    for (u32 i = 0; i < 4; ++i) e[i] = edit_create(edit, EDIT_PRESET_MESH, top);
    edit_selection_clear(edit);
    // The first one to the end, and back to the front.
    expect_to_be_true(edit_reparent(edit, e[0], top, ENTITY_HANDLE_INVALID));
    expect_to_be_true(children_are(tree, top, (ENTITY_HANDLE[]){e[1], e[2], e[3], e[0]}, 4));
    expect_to_be_true(edit_reparent(edit, e[0], top, e[1]));
    expect_to_be_true(children_are(tree, top, e, 4));
    // Several, before one that is among them: where the first one after them is.
    edit_selection_set(edit, e[0]);
    edit_selection_add(edit, e[1]);
    expect_to_be_true(edit_reparent(edit, e[0], top, e[1]));
    expect_to_be_true(children_are(tree, top, e, 4));
    expect_to_be_true(edit_reparent(edit, e[1], top, e[3]));
    expect_to_be_true(children_are(tree, top, (ENTITY_HANDLE[]){e[2], e[0], e[1], e[3]}, 4));
    // Not into itself.
    edit_selection_clear(edit);
    expect_to_be_false(edit_can_reparent(edit, top, top) || edit_can_reparent(edit, top, e[2]) || edit_can_reparent(edit, host.root, top));
    expect_to_be_true(edit_can_reparent(edit, e[2], e[3]) && edit_can_reparent(edit, e[2], top));

    // Several are hidden with one step for undo. One that is hidden already isn't shown by it.
    expect_to_be_true(edit_visibility_set(edit, e[1], true) && !edit_visibility_set(edit, e[1], true));
    edit_drag_begin(edit, 77, "Hide");
    for (u32 i = 0; i < 3; ++i) edit_visibility_set(edit, e[i], true);
    edit_drag_end(edit);
    for (u32 i = 0; i < 4; ++i) expect_should_be(i < 3, ((const MESH_INSTANCE_COMP*)yworld_get(tree->world, e[i], tree->mesh_instance))->is_hidden);
    expect_to_be_true(edit_undo(edit));
    for (u32 i = 0; i < 4; ++i) expect_should_be(i == 1, ((const MESH_INSTANCE_COMP*)yworld_get(tree->world, e[i], tree->mesh_instance))->is_hidden);
    host_end(&host);
    return true;
}

static u8 editor_scene_reparent_rename_visibility_delete(void) {
    TEST_HOST host;
    expect_to_be_true(host_begin(&host));
    SCENE_TREE* tree = host.tree;
    YWORLD* w = tree->world;

    ENTITY_HANDLE a = edit_create(&host.editor.edit, EDIT_PRESET_EMPTY, host.root);
    ENTITY_HANDLE b = edit_create(&host.editor.edit, EDIT_PRESET_MESH, host.root);
    ENTITY_HANDLE c = edit_create(&host.editor.edit, EDIT_PRESET_POINT_LIGHT, host.root);

    // Reparent b under a, verify cycle rejection (a under b must fail).
    expect_to_be_true(edit_reparent(&host.editor.edit, b, a, ENTITY_HANDLE_INVALID));
    expect_to_be_true(entity_handle_equals(((const HIERARCHY_COMP*)yworld_get(w, b, tree->hierarchy))->parent, a));
    expect_to_be_false(edit_reparent(&host.editor.edit, a, b, ENTITY_HANDLE_INVALID));

    // Reparent c under a before b.
    expect_to_be_true(edit_reparent(&host.editor.edit, c, a, b));
    expect_to_be_true(entity_handle_equals(((const HIERARCHY_COMP*)yworld_get(w, a, tree->hierarchy))->first_child, c));

    // Rename c -> "Beacon".
    expect_to_be_true(edit_rename(&host.editor.edit, c, "Beacon"));
    const NAME_COMP* nc = yworld_get(w, c, tree->name);
    expect_to_be_true(nc && strcmp(yname_string(nc->name), "Beacon") == 0);

    // Search reveals matching child and its ancestors.
    strcpy(host.editor.scene_tree_panel.search, "beac");
    panel_scene_tree_refresh(&host.editor.edit, &host.editor.scene_tree_panel, &(PANEL_SCENE_TREE_CONFIG){0});
    expect_to_be_true(host.editor.scene_tree_panel.row_count == 3u);  // Root -> a -> Beacon
    host.editor.scene_tree_panel.search[0] = 0;

    // Toggle visibility on folder 'a' hides descendant mesh 'b'.
    expect_to_be_true(edit_visibility_toggle(&host.editor.edit, a));
    expect_to_be_true(((const MESH_INSTANCE_COMP*)yworld_get(w, b, tree->mesh_instance))->is_hidden);

    // Undo visibility -> visible again.
    expect_to_be_true(editor_undo(&host.editor));
    expect_to_be_false(((const MESH_INSTANCE_COMP*)yworld_get(w, b, tree->mesh_instance))->is_hidden);

    // Undo rename -> original name.
    expect_to_be_true(editor_undo(&host.editor));
    nc = yworld_get(w, c, tree->name);
    expect_to_be_true(nc && strcmp(yname_string(nc->name), "Point Light") == 0);

    // Multi-select parent 'a' and child 'b' and delete in one undo group.
    edit_selection_set(&host.editor.edit, a);
    edit_selection_add(&host.editor.edit, b);
    edit_selection_delete(&host.editor.edit);
    expect_to_be_false(yworld_is_alive(w, a));
    expect_to_be_false(yworld_is_alive(w, b));
    expect_to_be_false(yworld_is_alive(w, c));
    expect_to_be_true(host.editor.edit.selection.count == 0u);

    // Undo delete brings all three back.
    expect_to_be_true(editor_undo(&host.editor));
    expect_to_be_true(yworld_is_alive(w, scene_undo_entity_now(host.undo, a)));
    expect_to_be_true(yworld_is_alive(w, scene_undo_entity_now(host.undo, b)));
    expect_to_be_true(yworld_is_alive(w, scene_undo_entity_now(host.undo, c)));

    host_end(&host);
    return true;
}

static u8 editor_inspector_all_property_types(void) {
    TEST_HOST host;
    expect_to_be_true(host_begin(&host));
    YWORLD* w = host.tree->world;

    // Verify Euler <-> Quaternion round-trip matches Matrice4_euler_xyz.
    const Vector3 test_deg = {{{25.0f, -40.0f, 15.0f}}};
    const Quaternion q = editor_euler_deg_to_quat(test_deg);
    const Matrice4 m_quat = Quaternion_to_Matrice4(q);
    const Matrice4 m_euler = Matrice4_euler_xyz(deg_to_rad(test_deg.x), deg_to_rad(test_deg.y), deg_to_rad(test_deg.z));
    for (u32 i = 0; i < 16; ++i) {
        expect_to_be_true(fabsf(m_quat.data[i] - m_euler.data[i]) < 1e-4f);
    }
    const Vector3 back = editor_quat_to_euler_deg(q);
    expect_to_be_true(fabsf(back.x - test_deg.x) < 1e-2f);
    expect_to_be_true(fabsf(back.y - test_deg.y) < 1e-2f);
    expect_to_be_true(fabsf(back.z - test_deg.z) < 1e-2f);

    // Register TEST_MEGA with all property types and build Inspector frames over it.
    COMPONENT_ID mega = yworld_component_register(w, &COMPONENT_DESC_OF(TEST_MEGA, .properties = YSTRUCT_OF(TEST_MEGA)));
    expect_to_be_true(mega != COMPONENT_ID_INVALID);
    ENTITY_HANDLE e = edit_create(&host.editor.edit, EDIT_PRESET_EMPTY, host.root);
    expect_to_be_true(scene_undo_component_add(host.undo, e, mega, 0));
    edit_selection_set(&host.editor.edit, e);

    // Build several frames so every property widget renders cleanly without error.
    for (u32 f = 0; f < 3; ++f) host_frame(&host, 10.0f, 10.0f, false);

    // Modify nested field & reset to default through scene_undo.
    TEST_MEGA modified = TEST_MEGA_DEFAULT;
    modified.inner.weight = 7.5f;
    modified.list.count = 3;
    modified.list.items[2] = 30.0f;
    expect_to_be_true(scene_undo_property_set(host.undo, e, mega, yname_hash("inner"), &modified.inner));
    expect_to_be_true(scene_undo_property_set(host.undo, e, mega, yname_hash("list"), &modified.list));
    expect_to_be_true(((const TEST_MEGA*)yworld_get(w, e, mega))->inner.weight == 7.5f);
    expect_to_be_true(((const TEST_MEGA*)yworld_get(w, e, mega))->list.count == 3u);

    expect_to_be_true(scene_undo_property_reset(host.undo, e, mega, yname_hash("inner")));
    expect_to_be_true(((const TEST_MEGA*)yworld_get(w, e, mega))->inner.weight == TEST_INNER_DEFAULT.weight);

    // Remove component and undo back.
    expect_to_be_true(scene_undo_component_remove(host.undo, e, mega));
    expect_to_be_false(yworld_has(w, e, mega));
    expect_to_be_true(editor_undo(&host.editor));
    expect_to_be_true(yworld_has(w, e, mega));

    host_end(&host);
    return true;
}

static u8 editor_inspector_multiselect_and_drag_cancel(void) {
    TEST_HOST host;
    expect_to_be_true(host_begin(&host));
    SCENE_TREE* tree = host.tree;
    YWORLD* w = tree->world;

    ENTITY_HANDLE e1 = edit_create(&host.editor.edit, EDIT_PRESET_POINT_LIGHT, host.root);
    ENTITY_HANDLE e2 = edit_create(&host.editor.edit, EDIT_PRESET_POINT_LIGHT, host.root);

    Vector3 p1 = {{{1.0f, 10.0f, 0.0f}}};
    Vector3 p2 = {{{2.0f, 20.0f, 0.0f}}};
    scene_undo_property_set(host.undo, e1, tree->transform, yname_hash("position"), &p1);
    scene_undo_property_set(host.undo, e2, tree->transform, yname_hash("position"), &p2);

    edit_selection_set(&host.editor.edit, e1);
    edit_selection_add(&host.editor.edit, e2);
    host_frame(&host, 10.0f, 10.0f, false);

    // Multi-select grouped edit into ONE undo step.
    f32 range = 12.0f;
    yundo_group_begin(host.journal, "Range");
    scene_undo_property_set(host.undo, e1, tree->point_light, yname_hash("range"), &range);
    scene_undo_property_set(host.undo, e2, tree->point_light, yname_hash("range"), &range);
    range = 25.0f;
    scene_undo_property_set(host.undo, e1, tree->point_light, yname_hash("range"), &range);
    scene_undo_property_set(host.undo, e2, tree->point_light, yname_hash("range"), &range);
    yundo_group_end(host.journal);

    expect_to_be_true(((const POINT_LIGHT_COMP*)yworld_get(w, e1, tree->point_light))->range == 25.0f);
    expect_to_be_true(((const POINT_LIGHT_COMP*)yworld_get(w, e2, tree->point_light))->range == 25.0f);

    // One undo reverts both entities back to 0.0f.
    expect_to_be_true(editor_undo(&host.editor));
    expect_to_be_true(((const POINT_LIGHT_COMP*)yworld_get(w, e1, tree->point_light))->range == 0.0f);
    expect_to_be_true(((const POINT_LIGHT_COMP*)yworld_get(w, e2, tree->point_light))->range == 0.0f);

    // Simulate continuous drag cancelled by Escape (yundo_group_cancel).
    yundo_group_begin(host.journal, "Range");
    range = 42.0f;
    scene_undo_property_set(host.undo, e1, tree->point_light, yname_hash("range"), &range);
    expect_to_be_true(((const POINT_LIGHT_COMP*)yworld_get(w, e1, tree->point_light))->range == 42.0f);
    expect_to_be_true(yundo_group_cancel(host.journal));
    expect_to_be_true(((const POINT_LIGHT_COMP*)yworld_get(w, e1, tree->point_light))->range == 0.0f);
    expect_to_be_false(yundo_is_in_group(host.journal));

    host_end(&host);
    return true;
}

static u8 editor_panels_zero_steady_state_allocs(void) {
    TEST_HOST host;
    expect_to_be_true(host_begin(&host));

    for (u32 i = 0; i < 12; ++i) {
        edit_create(&host.editor.edit, (E_EDIT_PRESET)(i % EDIT_PRESET_COUNT), host.root);
    }
    scene_tree_update(host.tree);

    // Warm up UI buffers and persistent panel scratch memory.
    for (u32 f = 0; f < 4; ++f) host_frame(&host, 10.0f, 10.0f, false);

    MEMORY_HEAP_STATS before = {0}, after = {0};
    YMEMORY_CHECKPOINT cp = ymemory_checkpoint_begin();
    ymemory_heap_stats(&before);
    memory_system_lock(true);

    for (u32 f = 0; f < 20; ++f) host_frame(&host, 10.0f, 10.0f, false);

    memory_system_lock(false);
    ymemory_heap_stats(&after);
    expect_to_be_true(after.total_allocations == before.total_allocations);
    expect_to_be_true(ymemory_checkpoint_end(&cp, "editor_panels_steady_state"));

    host_end(&host);
    return true;
}

void editor_scene_register_tests(void) {
    test_manager_register_test(editor_scene_presets_and_undo, "Editor Scene Tree spawns presets and undoes/redoes them");
    test_manager_register_test(editor_scene_rows_are_dropped, "Editor: rows of the Scene Tree are dropped above, below and into others");
    test_manager_register_test(editor_scene_click_on_nothing, "Scene Tree: a click beside the rows selects nothing");
    test_manager_register_test(editor_scene_arrow_keys, "Editor: the arrow keys go through the Scene Tree");
    test_manager_register_test(editor_scene_order_and_hiding, "Editor: entities go between others, and several are hidden in one step");
    test_manager_register_test(editor_scene_reparent_rename_visibility_delete, "Editor Scene Tree reparents, renames, searches, hides, and deletes");
    test_manager_register_test(editor_inspector_all_property_types, "Editor Inspector handles all YPROPERTY_DESC types and Euler/Quat");
    test_manager_register_test(editor_inspector_multiselect_and_drag_cancel, "Editor Inspector groups multi-select edits and cancels drags");
    test_manager_register_test(editor_panels_zero_steady_state_allocs, "Editor Scene Tree and Inspector allocate nothing when idle");
}
#endif  // YUI_YWMAA
