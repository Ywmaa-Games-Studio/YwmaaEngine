// The panes for the scene in the editor: the same ones that any program can use, with what only the editor has.
#include "edit_context.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#include <stdio.h>

//START What the panes can ask for
static void on_request(EDIT_CONTEXT* context, const EDIT_REQUEST* request, void* user) {
    (void)context;
    EDITOR* editor = user;
    if (request->kind == EDIT_REQUEST_SCENE_OPEN) editor_request(editor, EDITOR_REQUEST_SCENE_OPEN, request->path);
    else if (request->kind == EDIT_REQUEST_ASSET_SHOW) panel_asset_browser_show(editor, request->path);
    else if (request->kind == EDIT_REQUEST_HELP) panel_help_component_open(editor, request->component);
    else if (request->kind == EDIT_REQUEST_SCENE_MAKE) {
        if (!editor->dialog) editor->dialog_entity = request->entity;
        editor_dialog_open(editor, EDITOR_DIALOG_BRANCH_SAVE);
    }
}

static void on_event(EDIT_CONTEXT* context, E_EDIT_EVENT event, const char* text, void* user) {
    (void)context;
    EDITOR* editor = user;
    switch (event) {
        case EDIT_EVENT_CHOSEN: editor->assets.is_active = false; break;  // the Inspector shows what was chosen last
        case EDIT_EVENT_FINISH: editor_gizmo_finish(editor); break;
        case EDIT_EVENT_PASTE_BEGINS: editor_error_begin(editor); break;
        case EDIT_EVENT_PASTED: editor_scene_files_update(editor); break;
        case EDIT_EVENT_PASTE_FAILED: editor_error_end(editor, text); break;
    }
}

static b8 can_paste(EDIT_CONTEXT* context, void* user) {
    (void)context;
    return editor_scene_can_be_saved(user);
}

static b8 asset_drop(EDIT_CONTEXT* context, UI_BOX* box, const ASSET_SLOT* slot, ASSET_ID* id, void* user) {
    (void)context;
    EDITOR* editor = user;
    if (slot->is_readonly) return false;
    ASSET_INFO info;
    if (ui_drop_target_is_over(box, EDITOR_DRAG_ASSET) && editor_assets_dragged_find(editor, slot->type, &info)) {
        box->style.border_color = ui_theme_get()->accent;
        box->style.border_width = 2.0f;
        if (entity_handle_is_valid(slot->shown_on)) editor_preview_material(editor, slot->shown_on, slot->shown_slot, info.id);
    }
    u64 dropped;
    if (!ui_drop_target(box, EDITOR_DRAG_ASSET, &dropped)) return false;
    if (!editor_assets_dragged_find(editor, slot->type, &info)) {
        char text[96];
        snprintf(text, sizeof(text), "This is for an asset of another kind: %s.", asset_type_name(slot->type));
        ui_toast(UI_TOAST_INFO, text, 0.0f);
        return false;
    }
    *id = info.id;
    return true;
}

static void material_below_build(EDIT_CONTEXT* context, u64 key, ASSET_ID material, void* user) {
    (void)context;
    editor_material_below_field_build(user, key, material);
}

void editor_context_init(EDITOR* editor) {
    editor->edit.host = (EDIT_HOST){
        .requests = EDIT_REQUEST_SCENE_OPEN | EDIT_REQUEST_SCENE_MAKE | EDIT_REQUEST_ASSET_SHOW | EDIT_REQUEST_HELP,
        .request = on_request,
        .event = on_event,
        .can_paste = can_paste,
        .asset_drop = asset_drop,
        .material_below_build = material_below_build,
        .user = editor,
    };
}
//END What the panes can ask for

//START Scene Tree
static void create_menu_build(EDIT_CONTEXT* context, ENTITY_HANDLE parent, void* user) {
    (void)context;
    EDITOR* editor = user;
    if (!editor->has_project || !ui_submenu_begin("Scene or Model")) return;
    if (!editor->dialog) editor->dialog_entity = parent;
    const char* path = editor_scene_items_build(editor, EDITOR_DIALOG_SCENE_ADD);
    ui_submenu_end();
    if (path) editor_scene_add(editor, path, parent);
}

// Scenes and models from the Asset Browser go below an entity or before it, a material on it.
static b8 drop_build(EDIT_CONTEXT* context, SCENE_TREE_DROP* drop, void* user) {
    (void)context;
    EDITOR* editor = user;
    const b8 is_over = ui_drop_target_is_over(drop->box, EDITOR_DRAG_ASSET);
    ASSET_INFO material;
    const b8 has_material = entity_handle_is_valid(drop->entity) && editor_assets_dragged_find(editor, ASSET_TYPE_MATERIAL, &material);
    if (has_material) {
        drop->at = SCENE_TREE_DROP_ON;  // it isn't an entity of its own
        drop->parent = drop->entity;
        drop->before = ENTITY_HANDLE_INVALID;
    }
    if (is_over && has_material) editor_preview_material(editor, drop->entity, YNAME_NONE, material.id);
    u64 dropped = 0;
    if (ui_drop_target(drop->box, EDITOR_DRAG_ASSET, &dropped)) {
        editor_assets_drop(editor, drop->parent, drop->before, 0, (Vector3){0});
    }
    return is_over && editor_assets_dragged_fits_scene(editor);
}

static void scene_tree_keys_update(EDITOR* editor) {
    EDIT_CONTEXT* edit = &editor->edit;
    const E_PANE_KEY key = editor_pane_key_get(editor, ui_box_parent(), 0);
    if (key == PANE_KEY_NONE || !edit->tree) return;
    if (key == PANE_KEY_FOCUS) panel_scene_tree_selection_show(&editor->scene_tree_panel);
    else if (key == PANE_KEY_SELECT_ALL) panel_viewport_select_all(editor);
    else if (key == PANE_KEY_SELECT_NONE) edit_selection_set(edit, ENTITY_HANDLE_INVALID);
    else if (key == PANE_KEY_ADD) panel_scene_tree_add_open(&editor->scene_tree_panel);
    else if (key == PANE_KEY_HIDE) panel_viewport_hide_selected(editor);
    else if (key == PANE_KEY_SHOW_ALL) panel_viewport_show_all(editor);
    else if (key == PANE_KEY_DELETE && edit->selection.count) edit_selection_delete(edit);
    else if (key == PANE_KEY_DUPLICATE) {
        editor->assets.is_active = false;
        if (editor_can_duplicate(editor)) editor_duplicate(editor);
    }
}

void editor_scene_tree_pane_build(EDITOR* editor) {
    scene_tree_keys_update(editor);
    panel_scene_tree_build(&editor->edit, &editor->scene_tree_panel, &(PANEL_SCENE_TREE_CONFIG){.create_menu_build = create_menu_build, .drop_build = drop_build, .keys_by_pointer = !editor->is_embedded, .ignores_keys = editor->key_alt || editor->key_control, .user = editor});
}
//END Scene Tree

//START Inspector
static void component_below_build(EDIT_CONTEXT* context, COMPONENT_ID component, void* user) {
    if (component == context->tree->animator) editor_animation_build(user);
    else if (component == context->tree->script) editor_scripts_inspector_build(user);
}

static PANEL_INSPECTOR_CONFIG inspector_config(EDITOR* editor) {
    const EDITOR_ARRANGEMENT* arrangement = editor_theme_arrangement_get(editor->settings.theme);
    return (PANEL_INSPECTOR_CONFIG){.layout = arrangement->inspector, .has_axis_letters = arrangement->has_axis_letters, .empty_text = "Select an entity or an asset.", .component_below_build = component_below_build, .user = editor};
}

void editor_inspector_pane_build(EDITOR* editor) {
    if (editor->assets.is_active) {
        panel_asset_inspector_build(editor);
        return;
    }
    const PANEL_INSPECTOR_CONFIG config = inspector_config(editor);
    panel_inspector_build(&editor->edit, &editor->inspector_panel, &config);
}

void editor_inspector_popups_build(EDITOR* editor) {
    const PANEL_INSPECTOR_CONFIG config = inspector_config(editor);
    panel_inspector_popups_build(&editor->edit, &editor->inspector_panel, &config);
    if (editor->inspector_panel.color_open) editor->materials.is_color_open = false;  // one color window is enough
    editor_material_popups_build(editor);
}
//END Inspector
#endif  // YUI_YWMAA
