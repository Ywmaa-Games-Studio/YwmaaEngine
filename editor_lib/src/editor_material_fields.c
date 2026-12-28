// What the Inspector shows of a material: its values, the ball, and the color window (editor_materials.h).
#include "editor_materials.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <assets/asset_files.h>
#include <core/engine.h>
#include <core/ystring.h>
#include <data_structures/darray.h>
#include <io/filesystem.h>
#include <math/transform.h>
#include <math/ymath.h>
#include <renderer/camera_texture.h>
#include <renderer/render_scene.h>
#include <systems/resource_system.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>
#include <ywmaa_ui_plugin_main.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

#define BALL_MODEL "engine://models/ball.obj"
#define BALL_SKY "engine://skies/skybox.y_sky"
#define ANY_NUMBER 1000000.0f

//START Fields
typedef struct FIELDS {
    EDITOR* editor;
    ASSET_ID id;
    b8 is_readonly;
    b8 has_form;
    const EDITOR_MATERIAL* material;
} FIELDS;

static const YTEXT_TABLE* values_of(const FIELDS* fields) {
    return ytext_root(fields->material->values);
}

// All groups have the same columns, so that the fields are below each other.
static void form_begin(const char* key) {
    const f32 font_size = editor_sizes()->font_size;
    static UI_SIZE columns[3];
    columns[0] = UI_FIXED(font_size * 8.5f);
    columns[1] = UI_GROW(1);
    columns[1].min = font_size * 7.0f;
    columns[2] = UI_FIXED(editor_sizes()->icon_button_size);
    UI_BOX* form = ui_grid_begin(key, columns, 3);
    form->size[UI_AXIS_X] = UI_GROW(1);
    form->layout.cross_align = UI_ALIGN_CENTER;
}

static void group_begin(FIELDS* fields, const char* title) {
    if (fields->has_form) ui_grid_end();
    ui_separator(title);
    form_begin(title);
    fields->has_form = true;
}

static void field_begin(const char* key, const char* label, const char* tip) {
    ui_push_id_str(key);
    UI_BOX* name = ui_label(label);
    name->size[UI_AXIS_X] = UI_GROW(1);
    name->style.text_max_lines = 1;
    editor_property_name_style(name);
    ui_tooltip(tip ? tip : label);
}

static void field_end(const FIELDS* fields, const char* key, const char* label) {
    if (editor_default_button(!fields->is_readonly && ytext_get(values_of(fields), key), "##default")) editor_material_value_remove(fields->editor, fields->id, key, label);
    ui_pop_id();
}

// Of the last box, which is the field.
static UI_BOX* field_finish(const FIELDS* fields, const char* label) {
    UI_BOX* box = ui_last_box();
    if (box && fields->is_readonly) box->flags |= UI_BOX_FLAG_DISABLED;
    ui_accessible_name(label);
    return box;
}

static void numbers_get(const FIELDS* fields, const char* key, f32* numbers, u32 count) {
    if (count == 1) numbers[0] = (f32)ytext_get_f64(values_of(fields), key, numbers[0]);
    else ytext_get_f32s(values_of(fields), key, numbers, count);
}

// One or more numbers beside each other. `numbers` has the defaults.
static void numbers_field(const FIELDS* fields, const char* key, const char* label, const char* tip, f32* numbers, u32 count, f32 min, f32 max, f32 step) {
    EDIT_CONTEXT* context = &fields->editor->edit;
    field_begin(key, label, tip);
    numbers_get(fields, key, numbers, count);
    UI_BOX* row = ui_row_begin("##numbers");
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->layout.gap = editor_sizes()->gap_small;
    for (u32 i = 0; i < count; ++i) {
        ui_push_id_u64(i);
        const b8 is_changed = ui_number_input("##number", &numbers[i], min, max, step);
        UI_BOX* box = field_finish(fields, label);
        if (!fields->is_readonly) {
            edit_drag_continue(context, box, label);
            if (is_changed) editor_material_numbers_set(fields->editor, fields->id, key, numbers, count, label);
            edit_drag_commit(context, box);
        }
        ui_pop_id();
    }
    ui_row_end();
    field_end(fields, key, label);
}

static void number_field(const FIELDS* fields, const char* key, const char* label, const char* tip, f32 number, f32 min, f32 max, f32 step) {
    numbers_field(fields, key, label, tip, &number, 1, min, max, step);
}

static void color_field(const FIELDS* fields, const char* key, const char* label, const char* tip, Color color, u32 count) {
    EDITOR_MATERIALS* materials = &fields->editor->materials;
    field_begin(key, label, tip);
    const Color standard = color;
    if (ytext_get(values_of(fields), key) && !ytext_get_f32s(values_of(fields), key, color.elements, count)) ytext_get_f32s(values_of(fields), key, color.elements, 4);
    if (count == 3) color.a = 1.0f;
    char text[16];
    ui_color_to_hex(color, text, sizeof(text), count == 4);
    UI_BOX* row = ui_row_begin("##color");
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->layout.cross_align = UI_ALIGN_CENTER;
    const b8 is_pressed = editor_swatch("##swatch", label, color);
    if (is_pressed && !materials->is_color_open) editor_color_window_place(&materials->color_position);
    field_finish(fields, label);
    if (is_pressed && !fields->is_readonly) {
        materials->is_color_open = true;
        materials->color_id = fields->id;
        snprintf(materials->color_key, sizeof(materials->color_key), "%s", key);
        snprintf(materials->color_title, sizeof(materials->color_title), "%s", label);
        materials->color_count = count;
        materials->color_default = standard;
        materials->color_now = color;
        materials->color_box = 0;
        ui_color_picker_init(&materials->color_picker, color);
        fields->editor->inspector_panel.color_open = false;
    }
    editor_muted(ui_label(text));
    ui_row_end();
    field_end(fields, key, label);
}

// A choice whose first one is the default, for which nothing is written.
static u32 choice_field(const FIELDS* fields, const char* key, const char* label, const char* tip, const char* const* names, const char* const* words, u32 count) {
    field_begin(key, label, tip);
    const char* now = ytext_get_string(values_of(fields), key, words[0]);
    i32 selected = 0;
    for (u32 i = 0; i < count; ++i) if (strcmp(words[i], now) == 0) selected = (i32)i;
    const b8 is_changed = ui_dropdown("##choice", &selected, names, count);
    UI_BOX* box = field_finish(fields, label);
    if (box) box->size[UI_AXIS_X] = UI_GROW(1);
    if (is_changed && !fields->is_readonly) {
        if (selected == 0) editor_material_value_remove(fields->editor, fields->id, key, label);
        else editor_material_text_set(fields->editor, fields->id, key, words[selected], label);
    }
    field_end(fields, key, label);
    return (u32)selected;
}

static void switch_field(const FIELDS* fields, const char* key, const char* label, const char* tip) {
    field_begin(key, label, tip);
    b8 is_on = ytext_get_b8(values_of(fields), key, false);
    const b8 is_changed = ui_checkbox("##switch", &is_on);
    field_finish(fields, label);
    if (is_changed && !fields->is_readonly) {
        if (is_on) editor_material_switch_set(fields->editor, fields->id, key, true, label);
        else editor_material_value_remove(fields->editor, fields->id, key, label);
    }
    field_end(fields, key, label);
}

// True if there is one.
static b8 asset_field(const FIELDS* fields, const char* key, const char* label, const char* tip, E_ASSET_TYPE type, const char* none) {
    field_begin(key, label, tip);
    const b8 is_there = ytext_get(values_of(fields), key) != 0;
    ASSET_ID asset = editor_material_asset_get(fields->material, key);
    const ASSET_SLOT slot = {.key = "##asset", .label = label, .type = type, .none = none, .is_readonly = fields->is_readonly, .is_mixed = is_there && !asset_id_is_valid(asset)};
    if (edit_asset_field_build(&fields->editor->edit, &slot, &asset)) editor_material_asset_set(fields->editor, fields->id, key, asset, label);
    field_end(fields, key, label);
    return is_there;
}
//END Fields

//START Values of a material
static void surface_build(FIELDS* fields) {
    const Color white = {{{1.0f, 1.0f, 1.0f, 1.0f}}}, black = {{{0.0f, 0.0f, 0.0f, 1.0f}}};
    group_begin(fields, "Surface");
    color_field(fields, "albedo", "Color", "Times the texture, if there is one. Its alpha is for see-through materials and for holes", white, 4);
    asset_field(fields, "albedo_map", "Color Texture", 0, ASSET_TYPE_TEXTURE, "(None)");
    const b8 has_map = ytext_get(values_of(fields), "metallic_roughness_map") != 0;
    number_field(fields, "metallic", "Metallic", "0 for wood, stone and plastic, 1 for metal. Times the texture, if there is one", has_map ? 1.0f : 0.0f, 0.0f, 1.0f, 0.01f);
    number_field(fields, "roughness", "Roughness", "0 is a mirror, 1 is chalk. Times the texture, if there is one", 1.0f, 0.0f, 1.0f, 0.01f);
    asset_field(fields, "metallic_roughness_map", "Metal Texture", "Roughness in green and metallic in blue, as in glTF", ASSET_TYPE_TEXTURE, "(None)");
    if (has_map) numbers_field(fields, "roughness_range", "Rough Range", "The roughness that black and white in the texture stand for. 1 and 0.25 read a specular map", (f32[2]){0.0f, 1.0f}, 2, 0.0f, 1.0f, 0.01f);
    if (asset_field(fields, "normal_map", "Normal Texture", "Small bumps", ASSET_TYPE_TEXTURE, "(None)")) number_field(fields, "normal_scale", "Bumps", "How strong the normal texture is", 1.0f, -10.0f, 10.0f, 0.05f);
    if (asset_field(fields, "occlusion_map", "Occlusion Texture", "Where little light gets in, in red", ASSET_TYPE_TEXTURE, "(None)")) number_field(fields, "occlusion", "Occlusion", "How strong the occlusion texture is", 1.0f, 0.0f, 1.0f, 0.01f);

    group_begin(fields, "Glow");
    color_field(fields, "emissive", "Glow Color", "Light of its own. Black: none", ytext_get(values_of(fields), "emissive_map") ? white : black, 3);
    asset_field(fields, "emissive_map", "Glow Texture", 0, ASSET_TYPE_TEXTURE, "(None)");
    number_field(fields, "emissive_strength", "Strength", "Above 1 it can shine over its edges, with Bloom", 1.0f, 0.0f, 1000.0f, 0.1f);
}

// "wave_speed" is "Wave Speed".
static void name_make(const char* key, char* out_name, u32 size) {
    b8 is_start = true;
    u32 i = 0;
    for (; key[i] && i + 1 < size; ++i) {
        const char c = key[i] == '_' ? ' ' : key[i];
        out_name[i] = is_start && c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
        is_start = c == ' ';
    }
    out_name[i] = 0;
}

static void own_value_build(const FIELDS* fields, const MATERIAL_SHADER_VALUE* value) {
    char label[MATERIAL_VALUE_NAME_MAX_LENGTH];
    name_make(value->name, label, sizeof(label));
    f32 numbers[4];
    for (u32 i = 0; i < 4; ++i) numbers[i] = (f32)value->defaults[i];
    const u32 count = value->numbers_per_element;
    const f32 min = value->has_range ? (f32)value->range[0] : value->type == MATERIAL_NUMBER_U32 ? 0.0f : -ANY_NUMBER, max = value->has_range ? (f32)value->range[1] : ANY_NUMBER;
    if (value->element_count > 1 || value->is_matrix || value->is_array || (value->type != MATERIAL_NUMBER_F32 && count > 1)) {
        field_begin(value->name, label, value->name);
        editor_muted(ui_label("In the file"));
        ui_tooltip("A list or matrix can only be changed in the file");
        field_end(fields, value->name, label);
    } else if (value->is_color && count >= 3) {
        color_field(fields, value->name, label, value->name, (Color){{{numbers[0], numbers[1], numbers[2], count == 4 ? numbers[3] : 1.0f}}}, count);
    } else if (value->type != MATERIAL_NUMBER_F32) {
        field_begin(value->name, label, value->name);
        i32 number = (i32)ytext_get_f64(values_of(fields), value->name, value->defaults[0]);
        const b8 is_changed = ui_number_input_i32("##whole", &number, (i32)min, (i32)max);
        UI_BOX* box = field_finish(fields, label);
        if (!fields->is_readonly) {
            edit_drag_continue(&fields->editor->edit, box, label);
            if (is_changed) editor_material_whole_number_set(fields->editor, fields->id, value->name, number, label);
            edit_drag_commit(&fields->editor->edit, box);
        }
        field_end(fields, value->name, label);
    } else {
        const f32 step = value->has_range && max - min <= 2.0f ? 0.01f : 0.05f;
        numbers_field(fields, value->name, label, value->name, numbers, count, min, max, step);
    }
}

static void own_values_build(FIELDS* fields) {
    const EDITOR_MATERIAL* material = fields->material;
    if (!material->shader_info) {
        char text[VFS_PATH_MAX + MATERIAL_SHADER_ERROR_MAX + 64];
        snprintf(text, sizeof(text), UI_ICON_TRIANGLE_ALERT " The values of '%s' aren't known: %s", editor_assets_name(material->shader), material->shader_error);
        if (fields->has_form) ui_grid_end();
        fields->has_form = false;
        ui_paragraph(text);
        return;
    }
    const MATERIAL_SHADER_INFO info = *material->shader_info;  // a field can choose another shader
    if (!info.value_count && !info.texture_count) return;
    group_begin(fields, "Values of the Shader");
    for (u32 i = 0; i < info.value_count; ++i) own_value_build(fields, &info.values[i]);
    for (u32 i = 0; i < info.texture_count; ++i) {
        char label[MATERIAL_VALUE_NAME_MAX_LENGTH];
        name_make(info.textures[i].name, label, sizeof(label));
        asset_field(fields, info.textures[i].name, label, info.textures[i].name, ASSET_TYPE_TEXTURE, "(None)");
    }
}

static void general_build(FIELDS* fields) {
    static const char* const alpha_names[] = {"Solid", "With Holes", "See-through"};
    static const char* const alpha_words[] = {"opaque", "cutout", "blend"};
    group_begin(fields, "Transparency");
    const u32 alpha = choice_field(fields, "alpha", "Kind", "With holes: what is less than the limit isn't there, for leaves and fences. See-through: as glass", alpha_names, alpha_words, 3);
    if (alpha == 1) number_field(fields, "alpha_cutoff", "Limit", "The alpha below which there is a hole", 0.5f, 0.0f, 1.0f, 0.01f);
    switch_field(fields, "double_sided", "Both Sides", "Also its back is seen, for leaves, flags and paper");
    if (alpha == 2) return;  // the engine draws none for them
    group_begin(fields, "Outline");
    number_field(fields, "outline", "Width", fields->material->shader[0] ? "In meters. Without a number here, what its shader says" : "In meters. 0: none", 0.0f, 0.0f, 10.0f, 0.005f);
    color_field(fields, "outline_color", "Outline Color", 0, (Color){{{0.0f, 0.0f, 0.0f, 1.0f}}}, 3);
}

static void values_build(FIELDS* fields) {
    static const char* const looks[] = {"Realistic", "Toon", "Blinn-Phong", "Unlit"};
    static const char* const look_words[] = {"pbr", "toon", "blinn_phong", "unlit"};
    static const char* const own_looks[] = {"As in the Shader", "Realistic", "Toon", "Blinn-Phong", "Unlit"};
    static const char* const own_words[] = {"", "pbr", "toon", "blinn_phong", "unlit"};
    const MATERIAL_SHADER_INFO* info = fields->material->shader_info;
    const b8 is_own = fields->material->shader[0] != 0, is_picture = info && info->is_picture;
    form_begin("material");
    fields->has_form = true;
    if (!is_picture && is_own) choice_field(fields, "light", "Look", "How light falls on it", own_looks, own_words, 5);
    else if (!is_picture) choice_field(fields, "light", "Look", "How light falls on it. Unlit: always as bright as its color", looks, look_words, 4);
    asset_field(fields, "shader", "Shader", "A .y_shader.wgsl file of your own, with its own values", ASSET_TYPE_SHADER, "(The Engine's)");
    if (is_own) own_values_build(fields);
    else surface_build(fields);
    if (!is_picture) general_build(fields);
    if (fields->has_form) ui_grid_end();
}

static void copy_to_project(EDITOR* editor, const EDITOR_MATERIAL* material) {
    char reason[ASSET_FILES_REASON_MAX] = {0};
    static const char folder[] = "res://materials";
    if (!filesystem_exists(folder) && !asset_files_folder_create(resource_system_registry(), folder, reason)) {
        ui_toast(UI_TOAST_ERROR, reason[0] ? reason : "The folder for materials can't be made.", 8.0f);
        return;
    }
    editor_file_copy_to(editor, material->path, folder);
}

// The last box: a button for what isn't in the file yet.
static void change_button_style(b8 is_unsaved, b8 is_main) {
    UI_BOX* button = ui_last_box();
    if (!is_unsaved) {
        button->flags |= UI_BOX_FLAG_DISABLED;
        button->style.text_color = ui_theme_get()->text_muted;
    } else if (is_main) {
        button->style.background = ui_selected_background();
        button->style.border_color = ui_theme_get()->accent;
    }
}

void editor_material_build(EDITOR* editor, ASSET_ID id) {
    const EDITOR_MATERIAL* material = editor_material_get(editor, id);
    if (!material) {
        editor_muted(ui_paragraph("The material can't be read. The console may say why."));
        return;
    }
    const b8 is_own = strncmp(material->path, "res://", 6) == 0;
    FIELDS fields = {.editor = editor, .id = id, .is_readonly = !editor_material_can_change(editor, material), .material = material};
    if (!is_own) {
        editor_muted(ui_paragraph("It belongs to the engine and can't be changed here. A copy in the project can."));
        if (ui_button_key("copy", UI_ICON_COPY " Copy to the Project")) copy_to_project(editor, material);
        if (!editor->assets.can_change) ui_last_box()->flags |= UI_BOX_FLAG_DISABLED;
    }
    const b8 is_unsaved = editor_material_is_unsaved(material);
    // Always there, so that the fields don't move at the first change.
    if (is_own && fields.is_readonly) editor_muted(ui_paragraph("Read only, as all assets in this program."));
    else if (is_own) {
        if (is_unsaved && material->is_changed_outside) ui_paragraph(UI_ICON_TRIANGLE_ALERT " Another program changed the file. Save writes what is here over it, Revert takes what is in the file.");
        UI_BOX* row = ui_row_begin("unsaved");
        row->size[UI_AXIS_X] = UI_GROW(1);
        row->layout.wrap = 1;
        const b8 saves = ui_button_key("save", UI_ICON_SAVE " Save");
        change_button_style(is_unsaved, true);
        ui_tooltip(editor->is_embedded ? "Writes the material's file" : "Writes the material's file. Ctrl+S also saves it, together with the scene");
        const b8 reverts = ui_button_key("revert", UI_ICON_UNDO_2 " Revert");
        change_button_style(is_unsaved, false);
        ui_tooltip("Everything as in the file");
        ui_row_end();
        if (saves) editor_material_save(editor, id);
        if (reverts) editor_material_revert(editor, id);
    }
    values_build(&fields);
}

void editor_material_below_field_build(EDITOR* editor, u64 key, ASSET_ID id) {
    EDITOR_MATERIALS* materials = &editor->materials;
    ASSET_INFO info;
    if (!materials->unfolded || !asset_registry_get(resource_system_registry(), id, &info) || info.key[0]) return;
    i32 index = -1;
    for (u32 i = 0; i < darray_length(materials->unfolded); ++i) if (materials->unfolded[i] == key) index = (i32)i;
    b8 is_open = index >= 0;
    char name[VFS_PATH_MAX], folder[VFS_PATH_MAX], title[VFS_PATH_MAX + 8];
    edit_asset_name(info.path, name, folder);
    snprintf(title, sizeof(title), "Edit %s", name);
    ui_push_id_u64(key);
    const b8 is_built = ui_collapsible_begin_key("##material_values", title, &is_open);
    if (is_built) {
        editor_muted(ui_paragraph("Everything with this material changes."));
        editor_material_build(editor, id);
        ui_collapsible_end();
    }
    ui_pop_id();
    if (is_open == (index >= 0)) return;
    u64 removed;
    if (is_open) {
        darray_push(materials->unfolded, key);
    } else darray_pop_at(materials->unfolded, index, &removed);
}
//END Values of a material

//START The ball
void editor_material_ball_destroy(EDITOR* editor) {
    EDITOR_MATERIAL_BALL* ball = &editor->materials.ball;
    if (ball->texture) camera_texture_destroy(ball->texture);
    if (ball->scene) render_scene_destroy(ball->scene);
    *ball = (EDITOR_MATERIAL_BALL){0};
}

static b8 ball_create(EDITOR_MATERIAL_BALL* ball) {
    ball->scene = render_scene_create(true);
    if (!ball->scene) return false;
    render_scene_instance_add(ball->scene, "ball", BALL_MODEL, 0, transform_create());
    if (filesystem_exists(BALL_SKY)) render_scene_skybox_set(ball->scene, "sky", BALL_SKY);
    render_scene_world_loaded_set(ball->scene);
    ball->camera = camera_create();
    camera_lens_set(&ball->camera, deg_to_rad(30.0f), 0.05f, 100.0f);
    camera_position_set(&ball->camera, (Vector3){{{0.0f, 0.0f, 2.3f}}});
    // From behind the left shoulder, as a photographer would.
    ball->texture = camera_texture_create(&(CAMERA_TEXTURE_CONFIG){.scene = ball->scene, .camera = &ball->camera, .has_own_light = true,
                                                                  .light_color = {{{1.0f, 0.96f, 0.9f, 1.0f}}}, .light_direction = {{{0.55f, -0.6f, -0.6f, 0.0f}}}});
    return ball->texture != 0;
}

void editor_material_ball_build(EDITOR* editor, ASSET_ID id) {
    EDITOR_MATERIAL_BALL* ball = &editor->materials.ball;
    const EDITOR_MATERIAL* material = editor_material_get(editor, id);
    // A window that shows a game draws no other world.
    if (!material || editor->is_embedded || !render_scene_has_gpu(editor->viewport.render_scene)) return;
    if (material->shader_info && material->shader_info->is_picture) {
        editor_muted(ui_paragraph("This material changes the whole picture. It is for the component PictureEffect."));
        return;
    }
    if (!ball->texture && (ball->scene || !ball_create(ball))) return;
    if (!asset_id_equal(ball->shown, id)) {
        char name[8 + UUID_TEXT_SIZE] = "asset://";
        asset_id_to_string(id, name + 8);
        render_scene_instance_material_override_set(ball->scene, render_scene_instance_find(ball->scene, "ball"), name);
        ball->shown = id;
    }
    render_scene_update(ball->scene, 0.0f);
    const f32 scale = ui_system_scale_get(), height = editor_sizes()->font_size * 11.0f;
    const UI_RECT rect = ui_viewport("ball", camera_texture_ui_get(ball->texture), 0.0f, height);
    UI_BOX* box = ui_last_box();
    if (box) box->aria_label = "A ball with this material";
    const u32 width = (u32)(rect.w * scale + 0.5f), rows = (u32)(rect.h * scale + 0.5f);
    if (width && rows) camera_texture_size_set(ball->texture, width, rows);
}
//END The ball

//START The color window
void editor_material_popups_build(EDITOR* editor) {
    EDITOR_MATERIALS* materials = &editor->materials;
    EDIT_CONTEXT* context = &editor->edit;
    if (!materials->is_color_open || ui_modal_is_active()) return;  // a question isn't covered by it
    const EDITOR_MATERIAL* material = editor_material_get(editor, materials->color_id);
    if (!material || !editor_material_can_change(editor, material)) {
        materials->is_color_open = false;
        return;
    }
    const b8 is_dragging = context->drag_box && context->drag_box == materials->color_box;
    if (!is_dragging && !materials->color_picker.dragging_sv && !materials->color_picker.dragging_hue && !materials->color_picker.dragging_alpha) {
        materials->color_now = materials->color_default;
        const YTEXT_TABLE* values = ytext_root(material->values);
        if (!ytext_get_f32s(values, materials->color_key, materials->color_now.elements, materials->color_count)) ytext_get_f32s(values, materials->color_key, materials->color_now.elements, 4);
        if (materials->color_count == 3) materials->color_now.a = 1.0f;
    }
    const UI_CONTEXT* ui = ui_context_get_current();
    const UI_ID before = ui ? ui->editing_id : UI_ID_NONE;
    const b8 is_changed = ui_color_picker_window_key("material_color", materials->color_title, &materials->color_position, &materials->is_color_open, &materials->color_now, &materials->color_picker, materials->color_count == 4);
    const UI_ID after = ui ? ui->editing_id : UI_ID_NONE;
    if (after != UI_ID_NONE && after != before && !context->drag_box) {
        edit_drag_begin(context, after, materials->color_title);
        materials->color_box = after;
    }
    if (is_changed) editor_material_numbers_set(editor, materials->color_id, materials->color_key, materials->color_now.elements, materials->color_count, materials->color_title);
    edit_drag_end_if_over(context);
}
//END The color window
#endif  // YUI_YWMAA
