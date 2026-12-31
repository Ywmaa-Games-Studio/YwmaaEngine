#include "panel_inspector.h"

#ifdef YUI_YWMAA
#include "editor_theme.h"
#include "editor_graph_add_menu.h"

#include <assets/asset_registry.h>
#include <core/ymemory.h>
#include <core/ystring.h>
#include <input/input.h>
#include <math/ymath.h>
#include <scene/scene_file.h>
#include <scene/scene_inherit.h>
#include <scene/scene_undo.h>
#include <systems/resource_system.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

// What the functions of one pane share while it is built.
typedef struct PANE {
    EDIT_CONTEXT* context;
    PANEL_INSPECTOR_STATE* state;
    const PANEL_INSPECTOR_CONFIG* config;
} PANE;

typedef struct PROP_PATH {
    COMPONENT_ID comp_id;
    const YPROPERTY_DESC* top_prop;
    yname top_prop_name;
    u32 rel_offset;
    b8 is_readonly;
} PROP_PATH;

static const char* component_category_get(const SCENE_TREE* tree, COMPONENT_ID cid, u32* out_group) {
    if (cid == tree->transform || cid == tree->name) {
        *out_group = 0;
        return "Core";
    }
    if (cid == tree->mesh_instance || cid == tree->text || cid == tree->camera) {
        *out_group = 1;
        return "Rendering";
    }
    if (cid == tree->directional_light || cid == tree->point_light) {
        *out_group = 1;
        return "Lighting";
    }
    if (cid == tree->sky || cid == tree->surroundings || cid == tree->picture_effect) {
        *out_group = 1;
        return "Environment";
    }
    if (cid == tree->rigid_body || cid == tree->collider || cid == tree->trigger_area ||
        cid == tree->character_controller || cid == tree->area_switch) {
        *out_group = 2;
        return "Physics";
    }
    if (cid == tree->audio_source || cid == tree->audio_listener) {
        *out_group = 2;
        return "Audio";
    }
    if (cid == tree->animator || cid == tree->joint_attachment || cid == tree->timeline_player) {
        *out_group = 2;
        return "Animation";
    }
    if (cid == tree->script) {
        *out_group = 3;
        return "Scripting";
    }
    *out_group = 3;
    return "Game";
}

//START Euler <-> Quaternion (matches Matrice4_euler_xyz = Rx * Ry * Rz)
Quaternion editor_euler_deg_to_quat(Vector3 deg) {
    const f32 rx = deg_to_rad(deg.x);
    const f32 ry = deg_to_rad(deg.y);
    const f32 rz = deg_to_rad(deg.z);
    const Quaternion qx = Quaternion_from_axis_angle((Vector3){{{1.0f, 0.0f, 0.0f}}}, rx, false);
    const Quaternion qy = Quaternion_from_axis_angle((Vector3){{{0.0f, 1.0f, 0.0f}}}, ry, false);
    const Quaternion qz = Quaternion_from_axis_angle((Vector3){{{0.0f, 0.0f, 1.0f}}}, rz, false);
    // Quaternion_multiply(a, b) applies b first, then a.
    return Quaternion_normalize(Quaternion_multiply(qz, Quaternion_multiply(qy, qx)));
}

Vector3 editor_quat_to_euler_deg(Quaternion q) {
    const Matrice4 m = Quaternion_to_Matrice4(q);
    f32 sin_y = -m.data[2];
    if (sin_y > 1.0f) sin_y = 1.0f;
    if (sin_y < -1.0f) sin_y = -1.0f;
    const f32 ry = asinf(sin_y);
    f32 rx = 0.0f, rz = 0.0f;
    if (fabsf(sin_y) < 0.9999f) {
        rx = atan2f(m.data[6], m.data[10]);
        rz = atan2f(m.data[1], m.data[0]);
    } else {
        rx = atan2f(-m.data[9], m.data[5]);
        rz = 0.0f;
    }
    Vector3 out = {{{rad_to_deg(rx), rad_to_deg(ry), rad_to_deg(rz)}}};
    for (u32 i = 0; i < 3u; ++i) {
        if (fabsf(out.elements[i]) < 1e-4f) out.elements[i] = 0.0f;
    }
    return out;
}
//END Euler <-> Quaternion

//START Lifecycle & state helpers
void panel_inspector_init(PANEL_INSPECTOR_STATE* state) {
    yzero_memory(state, sizeof(*state));
    state->color_pos = (Vector2){{{420.0f, 160.0f}}};
}

static void text_forget(PANEL_INSPECTOR_STATE* state) {
    state->text_edit_id = 0;
    state->text_edit_active = false;
    state->text_edit_dirty = false;
}

static void state_reset(PANEL_INSPECTOR_STATE* state) {
    text_forget(state);
    state->text_edit_seen = false;
    state->euler_valid = false;
    state->color_open = false;
    state->color_was_dragging = false;
}

void panel_inspector_destroy(PANEL_INSPECTOR_STATE* state) {
    if (state->prop_scratch) yfree(state->prop_scratch);
    if (state->folds) yfree(state->folds);
    if (state->overrides) yfree(state->overrides);
    yzero_memory(state, sizeof(*state));
}

void panel_inspector_edit_finish(EDIT_CONTEXT* context, PANEL_INSPECTOR_STATE* state) {
    edit_drag_end(context);
    text_forget(state);
}

void panel_inspector_sync(const EDIT_CONTEXT* context, PANEL_INSPECTOR_STATE* state) {
    if (state->scene_revision != context->scene_revision) state_reset(state);
    if (state->undo_revision != context->undo_revision) {
        state->euler_valid = false;
        state->color_picker.initialized = false;
    }
    if (state->undo_revision != context->undo_revision || state->finish_revision != context->finish_revision) text_forget(state);
    state->scene_revision = context->scene_revision;
    state->undo_revision = context->undo_revision;
    state->finish_revision = context->finish_revision;
}

static u8* scratch_ensure(PANEL_INSPECTOR_STATE* state, u64 size) {
    if (size < 64u) size = 64u;
    if (state->prop_scratch_size >= size) return state->prop_scratch;
    u64 new_size = state->prop_scratch_size ? state->prop_scratch_size * 2u : 256u;
    while (new_size < size) new_size *= 2u;
    u8* block = yallocate_aligned(new_size, 64, MEMORY_TAG_GAME);
    if (!block) return 0;
    if (state->prop_scratch) yfree(state->prop_scratch);
    state->prop_scratch = block;
    state->prop_scratch_size = new_size;
    return block;
}

static b8* fold_open_ptr(PANEL_INSPECTOR_STATE* state, u64 key, b8 default_open) {
    for (u32 i = 0; i < state->fold_count; ++i) {
        if (state->folds[i].key == key) return &state->folds[i].open;
    }
    if (state->fold_count >= state->fold_capacity) {
        u32 new_cap = state->fold_capacity ? state->fold_capacity * 2u : 32u;
        INSPECTOR_FOLD_ENTRY* grown = yreallocate(state->folds, (u64)state->fold_capacity * sizeof(INSPECTOR_FOLD_ENTRY),
                                                  (u64)new_cap * sizeof(INSPECTOR_FOLD_ENTRY), MEMORY_TAG_GAME);
        if (!grown) {
            static b8 fallback = true;
            fallback = default_open;
            return &fallback;
        }
        state->folds = grown;
        state->fold_capacity = new_cap;
    }
    state->folds[state->fold_count] = (INSPECTOR_FOLD_ENTRY){.key = key, .open = default_open};
    return &state->folds[state->fold_count++].open;
}

static u64 hash_combine_u64(u64 seed, u64 val) {
    return seed ^ (val + 0x9e3779b97f4a7c15ULL + (seed << 6) + (seed >> 2));
}

static const char* prop_label(const YPROPERTY_DESC* prop) {
    return (prop->label && prop->label[0]) ? prop->label : prop->name;
}

static const char* enum_label(const YENUM_VALUE* val) {
    return (val->label && val->label[0]) ? val->label : val->name;
}

static b8 is_inspectable_component(const COMPONENT_DESC* desc) {
    if (!desc) return false;
    if (desc->flags & COMP_FLAG_SPARSE_TAG) return false;
    if (desc->size > 0 && !desc->properties) return false;
    return true;
}

static b8 prop_is_visible(const YPROPERTY_DESC* prop) {
    return (prop->flags & YPROP_INSPECT) != 0;
}

static f32 prop_step_f32(const YPROPERTY_DESC* prop, f32 fallback) {
    return prop->step > 0.0 ? (f32)prop->step : fallback;
}

static void prop_limits_f32(const YPROPERTY_DESC* prop, f32* out_min, f32* out_max) {
    if (prop->min == 0.0 && prop->max == 0.0) {
        *out_min = 0.0f;
        *out_max = 0.0f;  // ui_number_input treats max <= min as unbounded.
        return;
    }
    const f32 lo = isfinite(prop->min) ? (f32)prop->min : -1.0e30f;
    const f32 hi = isfinite(prop->max) ? (f32)prop->max : 1.0e30f;
    *out_min = lo;
    *out_max = hi;
}

static void prop_limits_i32(const YPROPERTY_DESC* prop, b8 is_unsigned, i32* out_min, i32* out_max) {
    if (prop->min == 0.0 && prop->max == 0.0) {
        *out_min = is_unsigned ? 0 : -2147483647;
        *out_max = 2147483647;
        return;
    }
    f64 lo = isfinite(prop->min) ? prop->min : (is_unsigned ? 0.0 : -2147483647.0);
    f64 hi = isfinite(prop->max) ? prop->max : 2147483647.0;
    if (is_unsigned && lo < 0.0) lo = 0.0;
    if (lo < -2147483647.0) lo = -2147483647.0;
    if (hi > 2147483647.0) hi = 2147483647.0;
    if (hi < lo) hi = lo;
    *out_min = (i32)lo;
    *out_max = (i32)hi;
}
//END Lifecycle & state helpers

//START Property read/write helpers
static const void* entity_subvalue(const YWORLD* world, ENTITY_HANDLE entity, const PROP_PATH* path) {
    const u8* comp = yworld_get(world, entity, path->comp_id);
    if (!comp) return 0;
    return comp + path->top_prop->offset + path->rel_offset;
}

//START Layouts
static b8 is_layout(const PANE* pane, E_INSPECTOR_LAYOUT layout) { return pane->config->layout == layout; }

static f32 names_width(const PANE* pane) {
    const f32 font = editor_sizes()->font_size;
    if (is_layout(pane, INSPECTOR_LAYOUT_BARS)) return YCLAMP(floorf(pane->state->width * 0.42f), font * 8.0f, font * 18.0f);
    return editor_sizes()->font_size * (is_layout(pane, INSPECTOR_LAYOUT_STACKED) ? 9.0f : 8.0f);
}

static UI_BOX* name_build(const PANE* pane, const char* name) {
    UI_BOX* box = editor_name_label(name);
    if (!box) return 0;
    box->size[UI_AXIS_X] = UI_FIXED(names_width(pane));
    if (is_layout(pane, INSPECTOR_LAYOUT_STACKED)) box->style.text_align = UI_TEXT_ALIGN_END;
    return box;
}

static f32 axis_name_width(void) { return ceilf(editor_sizes()->font_size * 0.8f); }

// Around the fields of a vector.
static void axes_begin(const PANE* pane, const char* key) {
    const UI_THEME *theme = ui_theme_get(), *sizes = editor_sizes();
    UI_BOX* box = ui_row_begin(key);
    box->size[UI_AXIS_X] = UI_GROW(1);
    box->layout.gap = sizes->gap_small;
    if (!is_layout(pane, INSPECTOR_LAYOUT_STACKED)) {
        box->layout.cross_align = UI_ALIGN_CENTER;
        return;
    }
    // One block with lines between the fields. The letters are to the left of it.
    box->layout.gap = sizes->gap;
    ui_box_make("##axis_names", 0)->size[UI_AXIS_X] = UI_FIXED(axis_name_width());
    UI_BOX* fields = ui_column_begin("##axis_fields");
    fields->size[UI_AXIS_X] = UI_GROW(1);
    fields->layout.gap = 0.0f;
    fields->style.background = theme->number.a > 0.0f ? theme->number : theme->input;
    fields->style.corner_radius = theme->corner_radius;
}

static void axes_end(const PANE* pane) {
    if (is_layout(pane, INSPECTOR_LAYOUT_STACKED)) ui_column_end();
    ui_row_end();
}

// Before the field of one axis, with what says which one it is.
static void axis_begin(const PANE* pane, u32 axis, b8 is_mixed) {
    static const char* const names[4] = {"X", "Y", "Z", "W"};
    static const Color colors[4] = {{{{0.85f, 0.22f, 0.20f, 1.0f}}}, {{{0.40f, 0.70f, 0.15f, 1.0f}}}, {{{0.20f, 0.45f, 0.95f, 1.0f}}}, {{{0.6f, 0.6f, 0.6f, 1.0f}}}};
    const UI_THEME* sizes = editor_sizes();
    const b8 is_table = is_layout(pane, INSPECTOR_LAYOUT_TABLE);
    if (is_layout(pane, INSPECTOR_LAYOUT_STACKED)) {
        if (axis) {
            UI_BOX* line = ui_box_make("##axis_line", 0);
            line->size[UI_AXIS_X] = UI_GROW(1);
            line->size[UI_AXIS_Y] = UI_FIXED(1.0f);
            line->style.background = editor_card_color();
        }
        UI_BOX* name = ui_box_begin("##axis_name", UI_BOX_FLAG_FLOATING | UI_BOX_FLAG_PASS_THROUGH);
        name->layout.float_offset = (Vector2){{{-axis_name_width() - sizes->gap, (sizes->control_height + 1.0f) * (f32)axis}}};
        name->size[UI_AXIS_X] = UI_FIXED(axis_name_width());
        name->size[UI_AXIS_Y] = UI_FIXED(sizes->control_height);
        name->layout.cross_align = UI_ALIGN_CENTER;
        name->layout.main_align = UI_ALIGN_END;
        ui_label(is_mixed ? "—" : names[axis]);
        ui_box_end();
        return;
    }
    if (is_mixed || !is_table || pane->config->has_axis_letters) {
        UI_BOX* name = ui_label(is_mixed ? "—" : names[axis]);
        name->style.text_color = ui_theme_get()->text_muted;
        static const Color light[4] = {{{{0.88f, 0.38f, 0.47f, 1.0f}}}, {{{0.76f, 0.93f, 0.40f, 1.0f}}}, {{{0.42f, 0.67f, 0.96f, 1.0f}}}, {{{0.79f, 0.79f, 0.79f, 1.0f}}}};
        if (!is_mixed && is_layout(pane, INSPECTOR_LAYOUT_BARS)) name->style.text_color = light[axis];
        if (is_table) name->size[UI_AXIS_X] = UI_FIXED(ceilf(sizes->font_size * 0.7f));  // all as wide, so that the fields are below each other
        // Nearer to the color of text, so that they can be read on dark and on light.
        if (is_table && !is_mixed) for (u32 i = 0; i < 3; ++i) name->style.text_color.elements[i] = colors[axis].elements[i] * 0.8f + ui_theme_get()->text.elements[i] * 0.2f;
        return;
    }
    UI_BOX* mark = ui_box_make("##axis_color", 0);
    mark->size[UI_AXIS_X] = UI_FIXED(3.0f);
    mark->size[UI_AXIS_Y] = UI_FIXED(sizes->control_height - 4.0f);
    mark->style.background = colors[axis];
    mark->style.corner_radius = 1.5f;
}

// Of the field, which has no frame in a block.
static void axis_end(const PANE* pane, UI_BOX* field) {
    if (!field || !is_layout(pane, INSPECTOR_LAYOUT_STACKED)) return;
    field->style.border_width = 0.0f;
    if (ui_focus_get() != field->id) field->style.background.a *= field->hot_t;
}

// One row of a component. In a table they have the pane's color, and the lines between them are what is behind.
static void table_row_begin(const PANE* pane, const char* key) {
    if (!is_layout(pane, INSPECTOR_LAYOUT_TABLE)) return;
    const f32 gap = editor_sizes()->gap_small;
    UI_BOX* row = ui_column_begin(key);
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->layout.gap = gap;
    row->layout.padding = (UI_EDGES){gap * 2.0f, 1.0f, gap, 1.0f};
    row->style.background = ui_theme_get()->panel_background;
}

static void table_row_end(const PANE* pane) {
    if (is_layout(pane, INSPECTOR_LAYOUT_TABLE)) ui_column_end();
}
//END Layouts

static b8 check_mixed(const PANE* pane, const PROP_PATH* path, const YPROPERTY_DESC* prop, const void* first_val) {
    if (pane->context->selection.count <= 1u) return false;
    YWORLD* world = pane->context->tree->world;
    for (u32 i = 1; i < pane->context->selection.count; ++i) {
        const void* other = entity_subvalue(world, pane->context->selection.entities[i], path);
        if (!other || !yproperty_equals(prop, first_val, other)) return true;
    }
    return false;
}

static b8 check_top_any_non_default(const PANE* pane, COMPONENT_ID comp_id, const YSTRUCT_DESC* struct_desc, const YPROPERTY_DESC* top_prop) {
    YWORLD* world = pane->context->tree->world;
    for (u32 i = 0; i < pane->context->selection.count; ++i) {
        const void* comp = yworld_get(world, pane->context->selection.entities[i], comp_id);
        if (comp && !yproperty_is_default(top_prop, struct_desc, comp)) return true;
    }
    return false;
}

static void apply_subvalue(const PANE* pane, const PROP_PATH* path, const YPROPERTY_DESC* sub_prop, const void* new_val, u32 sub_size, const char* label, b8 in_group) {
    if (!pane->context->tree || !pane->context->undo || !pane->context->journal || pane->context->selection.count == 0u) return;
    u8* scratch = scratch_ensure(pane->state, path->top_prop->size);
    if (!scratch) return;
    YWORLD* world = pane->context->tree->world;
    if (!in_group) yundo_group_begin(pane->context->journal, label);
    for (u32 i = 0; i < pane->context->selection.count; ++i) {
        ENTITY_HANDLE e = pane->context->selection.entities[i];
        const u8* comp = yworld_get(world, e, path->comp_id);
        if (!comp) continue;
        memcpy(scratch, comp + path->top_prop->offset, path->top_prop->size);
        if (sub_prop->type == YPROPERTY_TYPE_STRING) {
            YPROPERTY_DESC tmp = *sub_prop;
            tmp.offset = 0;
            yproperty_string_set(&tmp, scratch + path->rel_offset, (const char*)new_val);
        } else {
            memcpy(scratch + path->rel_offset, new_val, sub_size);
        }
        scene_undo_property_set(pane->context->undo, e, path->comp_id, path->top_prop_name, scratch);
    }
    if (!in_group) yundo_group_end(pane->context->journal);
}

static void apply_vec_axis(const PANE* pane, const PROP_PATH* path, u32 axis, f32 val, const char* label, b8 in_group) {
    u8* scratch = scratch_ensure(pane->state, path->top_prop->size);
    if (!scratch) return;
    YWORLD* world = pane->context->tree->world;
    if (!in_group) yundo_group_begin(pane->context->journal, label);
    for (u32 i = 0; i < pane->context->selection.count; ++i) {
        ENTITY_HANDLE e = pane->context->selection.entities[i];
        const u8* comp = yworld_get(world, e, path->comp_id);
        if (!comp) continue;
        memcpy(scratch, comp + path->top_prop->offset, path->top_prop->size);
        f32* floats = (f32*)(scratch + path->rel_offset);
        floats[axis] = val;
        scene_undo_property_set(pane->context->undo, e, path->comp_id, path->top_prop_name, scratch);
    }
    if (!in_group) yundo_group_end(pane->context->journal);
}

static void apply_flag_bit(const PANE* pane, const PROP_PATH* path, const YPROPERTY_DESC* prop, i64 bit, b8 set, const char* label) {
    u8* scratch = scratch_ensure(pane->state, path->top_prop->size);
    if (!scratch) return;
    YWORLD* world = pane->context->tree->world;
    yundo_group_begin(pane->context->journal, label);
    for (u32 i = 0; i < pane->context->selection.count; ++i) {
        ENTITY_HANDLE e = pane->context->selection.entities[i];
        const u8* comp = yworld_get(world, e, path->comp_id);
        if (!comp) continue;
        memcpy(scratch, comp + path->top_prop->offset, path->top_prop->size);
        i64 num = yproperty_number_get(prop, scratch + path->rel_offset);
        num = set ? (num | bit) : (num & ~bit);
        YPROPERTY_DESC tmp = *prop;
        tmp.offset = path->rel_offset;
        yproperty_number_set(&tmp, scratch, num);
        scene_undo_property_set(pane->context->undo, e, path->comp_id, path->top_prop_name, scratch);
    }
    yundo_group_end(pane->context->journal);
}

static void reset_top_property(const PANE* pane, COMPONENT_ID comp_id, yname prop_name, const char* label) {
    yundo_group_begin(pane->context->journal, label);
    for (u32 i = 0; i < pane->context->selection.count; ++i) {
        scene_undo_property_reset(pane->context->undo, pane->context->selection.entities[i], comp_id, prop_name);
    }
    yundo_group_end(pane->context->journal);
    pane->state->euler_valid = false;
}

static void revert_top_property(const PANE* pane, COMPONENT_ID comp_id, yname prop_name) {
    char label[96];
    const COMPONENT_DESC* desc = yworld_component_desc(pane->context->tree->world, comp_id);
    const YPROPERTY_DESC* prop = desc && desc->properties ? ystruct_property_find(desc->properties, prop_name) : 0;
    snprintf(label, sizeof(label), "Revert %s", prop ? prop_label(prop) : "Property");
    yundo_group_begin(pane->context->journal, label);
    for (u32 i = 0; i < pane->context->selection.count; ++i) {
        const ENTITY_HANDLE e = pane->context->selection.entities[i];
        if (scene_property_is_overridden(pane->context->tree, pane->context->root, e, comp_id, prop_name)) {
            scene_undo_property_revert(pane->context->undo, pane->context->root, e, comp_id, prop_name);
        }
    }
    yundo_group_end(pane->context->journal);
    pane->state->euler_valid = false;
}

static void revert_component(const PANE* pane, COMPONENT_ID comp_id) {
    char label[96];
    const COMPONENT_DESC* desc = yworld_component_desc(pane->context->tree->world, comp_id);
    snprintf(label, sizeof(label), "Revert %s", desc ? desc->name : "Component");
    yundo_group_begin(pane->context->journal, label);
    for (u32 i = 0; i < pane->context->selection.count; ++i) {
        const ENTITY_HANDLE e = pane->context->selection.entities[i];
        if (scene_component_override_get(pane->context->tree, pane->context->root, e, comp_id, 0) != SCENE_OVERRIDE_NONE) {
            scene_undo_component_revert(pane->context->undo, pane->context->root, e, comp_id);
        }
    }
    yundo_group_end(pane->context->journal);
    pane->state->euler_valid = false;
}

// Of all selected entities together. Fills state->overrides for the type's properties.
static E_SCENE_OVERRIDE overrides_find(const PANE* pane, COMPONENT_ID comp_id, const COMPONENT_DESC* desc) {
    PANEL_INSPECTOR_STATE* state = pane->state;
    const u32 count = desc->properties ? desc->properties->property_count : 0;
    if (count * 2u > state->override_capacity) {
        if (state->overrides) yfree(state->overrides);
        state->override_capacity = count * 4u;
        state->overrides = yallocate(sizeof(b8) * state->override_capacity, MEMORY_TAG_GAME);
    }
    if (count) memset(state->overrides, 0, count * sizeof(b8));
    if (!pane->context->is_document) return SCENE_OVERRIDE_NONE;
    E_SCENE_OVERRIDE found = SCENE_OVERRIDE_NONE;
    b8* one = state->overrides + count;
    for (u32 i = 0; i < pane->context->selection.count; ++i) {
        const E_SCENE_OVERRIDE is = scene_component_override_get(pane->context->tree, pane->context->root, pane->context->selection.entities[i], comp_id, count ? one : 0);
        if (is != SCENE_OVERRIDE_NONE) found = is;
        for (u32 k = 0; k < count && is == SCENE_OVERRIDE_CHANGED; ++k) state->overrides[k] |= one[k];
    }
    return found;
}

//END Property read/write helpers

//START Text field commit helper (STRING / YNAME / I64 / U64)
static void text_field_commit(const PANE* pane, const PROP_PATH* path, const YPROPERTY_DESC* prop) {
    PANEL_INSPECTOR_STATE* state = pane->state;
    const char* label = prop_label(prop);
    if (prop->type == YPROPERTY_TYPE_STRING) {
        apply_subvalue(pane, path, prop, state->text_edit_buf, prop->size, label, false);
    } else if (prop->type == YPROPERTY_TYPE_YNAME) {
        yname n = state->text_edit_buf[0] ? yname_create(state->text_edit_buf) : YNAME_NONE;
        apply_subvalue(pane, path, prop, &n, sizeof(yname), label, false);
    } else if (prop->type == YPROPERTY_TYPE_I64) {
        char* end = 0;
        i64 v = (i64)strtoll(state->text_edit_buf, &end, 10);
        if (end != state->text_edit_buf) {
            if (prop->min != 0.0 || prop->max != 0.0) {
                if (isfinite(prop->min) && (f64)v < prop->min) v = (i64)prop->min;
                if (isfinite(prop->max) && (f64)v > prop->max) v = (i64)prop->max;
            }
            apply_subvalue(pane, path, prop, &v, sizeof(i64), label, false);
        }
    } else if (prop->type == YPROPERTY_TYPE_U64) {
        char* end = 0;
        u64 v = (u64)strtoull(state->text_edit_buf, &end, 10);
        if (end != state->text_edit_buf) {
            if (prop->min != 0.0 || prop->max != 0.0) {
                if (isfinite(prop->min) && (f64)v < prop->min) v = (u64)(prop->min > 0.0 ? prop->min : 0.0);
                if (isfinite(prop->max) && (f64)v > prop->max) v = (u64)(prop->max > 0.0 ? prop->max : 0.0);
            }
            apply_subvalue(pane, path, prop, &v, sizeof(u64), label, false);
        }
    }
}

static void draw_buffered_text_prop(const PANE* pane, const PROP_PATH* path, const YPROPERTY_DESC* prop, const char* current_text, b8 is_mixed, b8 readonly) {
    PANEL_INSPECTOR_STATE* state = pane->state;
    const UI_ID id = ui_id_from_label("##text");
    const b8 editing_this = state->text_edit_active && state->text_edit_id == id;

    char display[512];
    if (editing_this) {
        state->text_edit_seen = true;
    } else {
        string_ncopy(display, is_mixed ? "" : (current_text ? current_text : ""), sizeof(display) - 1u);
        display[sizeof(display) - 1u] = 0;
    }

    char* buf = editing_this ? state->text_edit_buf : display;
    const u32 res = ui_text_input("##text", buf, sizeof(state->text_edit_buf));
    UI_BOX* box = ui_last_box();
    if (box) {
        box->size[UI_AXIS_X] = UI_GROW(1);
        if (readonly) box->flags |= UI_BOX_FLAG_DISABLED | UI_BOX_FLAG_READ_ONLY;
    }
    ui_accessible_name(prop_label(prop));
    if (is_mixed && !editing_this) ui_label("—")->style.text_color = ui_theme_get()->text_muted;

    if (readonly) return;

    const b8 has_focus = box && ui_focus_get() == box->id;
    if (!editing_this && has_focus) {
        state->text_edit_active = true;
        state->text_edit_seen = true;
        state->text_edit_id = id;
        state->text_edit_comp = path->comp_id;
        state->text_edit_top_prop = path->top_prop_name;
        state->text_edit_sub_offset = path->rel_offset;
        state->text_edit_sub_size = prop->size;
        state->text_edit_type = prop->type;
        state->text_edit_dirty = (res & UI_TEXT_INPUT_CHANGED) != 0;
        string_ncopy(state->text_edit_buf, buf, sizeof(state->text_edit_buf) - 1u);
        state->text_edit_buf[sizeof(state->text_edit_buf) - 1u] = 0;
        return;
    }

    if (editing_this) {
        if (res & UI_TEXT_INPUT_CHANGED) state->text_edit_dirty = true;
        b8 escaped = false;
        u32 kcount = 0;
        const UI_KEY_EVENT* keys = ui_key_events_get(&kcount);
        for (u32 k = 0; k < kcount; ++k) {
            if (keys[k].type == UI_KEY_EVENT_KEY && keys[k].key == UI_KEY_ESCAPE) escaped = true;
        }
        if (escaped) {
            state->text_edit_active = false;
            state->text_edit_dirty = false;
            state->text_edit_id = 0;
        } else if ((res & UI_TEXT_INPUT_SUBMITTED) || !has_focus) {
            if (state->text_edit_dirty) text_field_commit(pane, path, prop);
            state->text_edit_active = false;
            state->text_edit_dirty = false;
            state->text_edit_id = 0;
        }
    }
}
//END Text field commit helper

//START Type editors
typedef enum E_RESET {
    RESET_NONE = 0,
    RESET_DEFAULT,  // to the type's default
    RESET_REVERT,   // to what the scene has that the entity comes from
} E_RESET;

static void reset_button_build(const PANE* pane, const PROP_PATH* path, const char* display_name, E_RESET reset) {
    const b8 is_revert = reset == RESET_REVERT;
    char text[VFS_PATH_MAX + 32] = "Reset to default";
    if (is_revert) {
        const char* from = scene_instance_path(pane->context->tree, pane->context->root, pane->context->selection.entities[0]);
        snprintf(text, sizeof(text), "Revert to %s", from ? from : "the other scene");
    }
    const b8 resets = editor_icon_button("##reset", UI_ICON_ROTATE_CCW, text);
    if (is_layout(pane, INSPECTOR_LAYOUT_STACKED)) editor_quiet_style(ui_last_box());
    if (resets) {
        if (is_revert) revert_top_property(pane, path->comp_id, path->top_prop_name);
        else reset_top_property(pane, path->comp_id, path->top_prop_name, display_name);
    }
    if (is_revert) ui_last_box()->style.text_color = ui_theme_get()->accent;
}

static void draw_property_recursive(const PANE* pane, const PROP_PATH* path, const YPROPERTY_DESC* prop, const char* display_name, E_RESET reset);

// The clip of an Animator, out of those that the model has. False if they aren't known, and the name has to be typed.
static b8 clip_choice_build(const PANE* pane, const PROP_PATH* path, const YPROPERTY_DESC* prop, yname clip, b8 is_mixed) {
    const SCENE_TREE* tree = pane->context->tree;
    const MESH_INSTANCE_COMP* mesh = yworld_get(tree->world, pane->context->selection.entities[0], tree->mesh_instance);
    for (u32 i = 1; mesh && i < pane->context->selection.count; ++i) {
        const MESH_INSTANCE_COMP* other = yworld_get(tree->world, pane->context->selection.entities[i], tree->mesh_instance);
        if (!other || !asset_id_equal(other->mesh, mesh->mesh)) return false;
    }
    const char* const* clips;
    const u32 count = mesh ? edit_clips(pane->context, mesh->mesh, &clips) : 0;
    const char** names = count ? ui_frame_allocate(sizeof(const char*) * (count + 2)) : 0;
    if (!names) return false;
    names[0] = "(The Model's First)";
    i32 selected = clip == YNAME_NONE ? 0 : -1;
    for (u32 i = 0; i < count; ++i) {
        names[i + 1] = clips[i];
        if (yname_hash(clips[i]) == clip) selected = (i32)i + 1;
    }
    const b8 is_missing = selected < 0 && !is_mixed;
    char missing[160];
    if (is_missing) {
        snprintf(missing, sizeof(missing), "%.120s (missing)", yname_string(clip));
        names[count + 1] = missing;
        selected = (i32)count + 1;
    }
    if (is_mixed) selected = -1;
    if (ui_combo("##clip", &selected, names, count + 1 + is_missing) && selected >= 0 && selected <= (i32)count) {
        const yname chosen = selected ? yname_create(clips[selected - 1]) : YNAME_NONE;
        apply_subvalue(pane, path, prop, &chosen, sizeof(yname), prop_label(prop), false);
    }
    UI_BOX* box = ui_last_box();
    if (box) box->size[UI_AXIS_X] = UI_GROW(1);
    ui_accessible_name(prop_label(prop));
    if (is_missing) ui_tooltip("The model has no animation with this name");
    return true;
}

static void draw_scalar_value(const PANE* pane, const PROP_PATH* path, const YPROPERTY_DESC* prop, const void* first_val, b8 is_mixed, b8 readonly) {
    PANEL_INSPECTOR_STATE* state = pane->state;
    const UI_THEME* theme = ui_theme_get();
    const char* label = prop_label(prop);

    switch (prop->type) {
        case YPROPERTY_TYPE_BOOL: {
            b8 val = *(const b8*)first_val;
            UI_BOX* row = ui_row_begin("##bool_row");
            row->size[UI_AXIS_X] = UI_GROW(1);
            row->layout.cross_align = UI_ALIGN_CENTER;
            b8 changed = ui_checkbox(is_mixed ? "—##chk" : "##chk", &val);
            UI_BOX* box = ui_last_box();
            if (box && readonly) box->flags |= UI_BOX_FLAG_DISABLED;
            ui_accessible_name(label);
            if (!readonly && changed) apply_subvalue(pane, path, prop, &val, sizeof(b8), label, false);
            ui_row_end();
        } break;

        case YPROPERTY_TYPE_I32: {
            i32 val = *(const i32*)first_val;
            i32 lo = 0, hi = 0;
            prop_limits_i32(prop, false, &lo, &hi);
            b8 changed = ui_number_input_i32("##i32", &val, lo, hi);
            UI_BOX* box = ui_last_box();
            if (box && readonly) box->flags |= UI_BOX_FLAG_DISABLED;
            ui_accessible_name(label);
            if (is_mixed) ui_label("—")->style.text_color = theme->text_muted;
            if (!readonly && box) {
                b8 in_group = edit_drag_continue(pane->context, box, label);
                if (changed) apply_subvalue(pane, path, prop, &val, sizeof(i32), label, in_group);
                edit_drag_commit(pane->context, box);
            }
        } break;

        case YPROPERTY_TYPE_U32: {
            u32 raw = *(const u32*)first_val;
            i32 val = raw > 2147483647u ? 2147483647 : (i32)raw;
            i32 lo = 0, hi = 0;
            prop_limits_i32(prop, true, &lo, &hi);
            b8 changed = ui_number_input_i32("##u32", &val, lo, hi);
            UI_BOX* box = ui_last_box();
            if (box && readonly) box->flags |= UI_BOX_FLAG_DISABLED;
            ui_accessible_name(label);
            if (is_mixed) ui_label("—")->style.text_color = theme->text_muted;
            if (!readonly && box) {
                b8 in_group = edit_drag_continue(pane->context, box, label);
                if (changed) {
                    u32 out = val < 0 ? 0u : (u32)val;
                    apply_subvalue(pane, path, prop, &out, sizeof(u32), label, in_group);
                }
                edit_drag_commit(pane->context, box);
            }
        } break;

        case YPROPERTY_TYPE_I64: {
            char buf[48];
            string_format(buf, "%lld", (long long)*(const i64*)first_val);
            draw_buffered_text_prop(pane, path, prop, buf, is_mixed, readonly);
        } break;

        case YPROPERTY_TYPE_U64: {
            char buf[48];
            string_format(buf, "%llu", (unsigned long long)*(const u64*)first_val);
            draw_buffered_text_prop(pane, path, prop, buf, is_mixed, readonly);
        } break;

        case YPROPERTY_TYPE_F32: {
            f32 val = *(const f32*)first_val;
            f32 lo = 0.0f, hi = 0.0f;
            prop_limits_f32(prop, &lo, &hi);
            b8 changed = ui_number_input("##f32", &val, lo, hi, prop_step_f32(prop, 0.1f));
            UI_BOX* box = ui_last_box();
            if (box && readonly) box->flags |= UI_BOX_FLAG_DISABLED;
            ui_accessible_name(label);
            if (is_mixed) ui_label("—")->style.text_color = theme->text_muted;
            if (!readonly && box) {
                b8 in_group = edit_drag_continue(pane->context, box, label);
                if (changed) apply_subvalue(pane, path, prop, &val, sizeof(f32), label, in_group);
                edit_drag_commit(pane->context, box);
            }
        } break;

        case YPROPERTY_TYPE_F64: {
            f32 val = (f32)*(const f64*)first_val;
            f32 lo = 0.0f, hi = 0.0f;
            prop_limits_f32(prop, &lo, &hi);
            b8 changed = ui_number_input("##f64", &val, lo, hi, prop_step_f32(prop, 0.1f));
            UI_BOX* box = ui_last_box();
            if (box && readonly) box->flags |= UI_BOX_FLAG_DISABLED;
            ui_accessible_name(label);
            if (is_mixed) ui_label("—")->style.text_color = theme->text_muted;
            if (!readonly && box) {
                b8 in_group = edit_drag_continue(pane->context, box, label);
                if (changed) {
                    f64 out = (f64)val;
                    apply_subvalue(pane, path, prop, &out, sizeof(f64), label, in_group);
                }
                edit_drag_commit(pane->context, box);
            }
        } break;

        case YPROPERTY_TYPE_VEC2:
        case YPROPERTY_TYPE_VEC3:
        case YPROPERTY_TYPE_VEC4: {
            static const char* const axes[4] = {"X", "Y", "Z", "W"};
            const u32 count = prop->type == YPROPERTY_TYPE_VEC2 ? 2u : (prop->type == YPROPERTY_TYPE_VEC3 ? 3u : 4u);
            const f32* first_f = (const f32*)first_val;
            f32 lo = 0.0f, hi = 0.0f;
            prop_limits_f32(prop, &lo, &hi);
            const f32 step = prop_step_f32(prop, 0.1f);
            axes_begin(pane, "##vec");
            for (u32 a = 0; a < count; ++a) {
                b8 axis_mixed = false;
                for (u32 i = 1; i < pane->context->selection.count; ++i) {
                    const f32* other = entity_subvalue(pane->context->tree->world, pane->context->selection.entities[i], path);
                    if (!other || other[a] != first_f[a]) {
                        axis_mixed = true;
                        break;
                    }
                }
                ui_push_id_u64(a);
                axis_begin(pane, a, axis_mixed);
                f32 v = first_f[a];
                b8 changed = ui_number_input("##axis", &v, lo, hi, step);
                ui_accessible_name(axes[a]);
                UI_BOX* box = ui_last_box();
                if (box && readonly) box->flags |= UI_BOX_FLAG_DISABLED;
                if (!readonly && box) {
                    b8 in_group = edit_drag_continue(pane->context, box, label);
                    if (changed) apply_vec_axis(pane, path, a, v, label, in_group);
                    edit_drag_commit(pane->context, box);
                }
                axis_end(pane, box);
                ui_pop_id();
            }
            axes_end(pane);
        } break;

        case YPROPERTY_TYPE_QUAT: {
            static const char* const axes[3] = {"X", "Y", "Z"};
            const Quaternion q = *(const Quaternion*)first_val;
            const ENTITY_HANDLE primary = pane->context->selection.entities[0];
            if (!state->euler_valid || !entity_handle_equals(state->euler_entity, primary) || state->euler_comp != path->comp_id ||
                state->euler_prop != path->top_prop_name || state->euler_offset != path->rel_offset ||
                memcmp(&state->euler_quat, &q, sizeof(Quaternion)) != 0) {
                state->euler_valid = true;
                state->euler_entity = primary;
                state->euler_comp = path->comp_id;
                state->euler_prop = path->top_prop_name;
                state->euler_offset = path->rel_offset;
                state->euler_quat = q;
                state->euler_deg = editor_quat_to_euler_deg(q);
            }
            Vector3 deg = state->euler_deg;
            b8 any_changed = false;
            axes_begin(pane, "##quat");
            for (u32 a = 0; a < 3u; ++a) {
                ui_push_id_u64(a);
                axis_begin(pane, a, is_mixed);
                f32 v = deg.elements[a];
                b8 changed = ui_number_input("##deg", &v, -36000.0f, 36000.0f, prop_step_f32(prop, 1.0f));
                ui_accessible_name(axes[a]);
                UI_BOX* box = ui_last_box();
                if (box && readonly) box->flags |= UI_BOX_FLAG_DISABLED;
                if (!readonly && box) {
                    b8 in_group = edit_drag_continue(pane->context, box, label);
                    if (changed) {
                        deg.elements[a] = v;
                        state->euler_deg = deg;
                        const Quaternion out_q = editor_euler_deg_to_quat(deg);
                        state->euler_quat = out_q;
                        apply_subvalue(pane, path, prop, &out_q, sizeof(Quaternion), label, in_group);
                        any_changed = true;
                    }
                    edit_drag_commit(pane->context, box);
                }
                axis_end(pane, box);
                ui_pop_id();
            }
            axes_end(pane);
            (void)any_changed;
        } break;

        case YPROPERTY_TYPE_COLOR: {
            const Color col = *(const Color*)first_val;
            char hex[16];
            ui_color_to_hex(col, hex, sizeof(hex), true);
            UI_BOX* row = ui_row_begin("##color_row");
            row->size[UI_AXIS_X] = UI_GROW(1);
            row->layout.cross_align = UI_ALIGN_CENTER;
            if (editor_swatch("##swatch", label, col) && !readonly) {
                if (!state->color_open) editor_color_window_place(&state->color_pos);
                state->color_open = true;
                state->color_comp = path->comp_id;
                state->color_top_prop = path->top_prop_name;
                state->color_sub_offset = path->rel_offset;
                state->color_current = col;
                string_ncopy(state->color_title, label, sizeof(state->color_title) - 1u);
                state->color_title[sizeof(state->color_title) - 1u] = 0;
                ui_color_picker_init(&state->color_picker, col);
            }
            ui_label(is_mixed ? "—" : hex)->style.text_color = theme->text_muted;
            ui_row_end();
        } break;

        case YPROPERTY_TYPE_STRING: {
            draw_buffered_text_prop(pane, path, prop, (const char*)first_val, is_mixed, readonly);
        } break;

        case YPROPERTY_TYPE_YNAME: {
            const yname n = *(const yname*)first_val;
            if (path->comp_id == pane->context->tree->animator && path->top_prop_name == yname_hash("clip") && !readonly && clip_choice_build(pane, path, prop, n, is_mixed)) break;
            draw_buffered_text_prop(pane, path, prop, n != YNAME_NONE ? yname_string(n) : "", is_mixed, readonly);
        } break;

        case YPROPERTY_TYPE_ASSET_ID: {
            ASSET_ID id = *(const ASSET_ID*)first_val;
            const ASSET_SLOT slot = {
                .key = "##asset_slot", .label = label, .type = (E_ASSET_TYPE)prop->asset_type, .has_box = prop->asset_type == 0 || prop->asset_type == ASSET_TYPE_MODEL, .none = "(None)", .is_mixed = is_mixed, .is_readonly = readonly,
                .shown_on = path->comp_id == pane->context->tree->mesh_instance && pane->context->selection.count == 1 ? pane->context->selection.entities[0] : ENTITY_HANDLE_INVALID};
            if (edit_asset_field_build(pane->context, &slot, &id)) apply_subvalue(pane, path, prop, &id, sizeof(ASSET_ID), label, false);
        } break;

        case YPROPERTY_TYPE_ENTITY_HANDLE: {
            const ENTITY_HANDLE cur = *(const ENTITY_HANDLE*)first_val;
            YWORLD* world = pane->context->tree->world;
            YWORLD_STATS stats;
            yworld_stats(world, &stats);
            const u32 max_items = stats.entity_count + 1u;
            const char** names = ui_frame_allocate(sizeof(const char*) * max_items);
            ENTITY_HANDLE* handles = ui_frame_allocate(sizeof(ENTITY_HANDLE) * max_items);
            if (!names || !handles) break;
            u32 count = 0;
            names[count] = "(None)";
            handles[count++] = ENTITY_HANDLE_INVALID;
            YQUERY q = yquery_begin(world, &(YQUERY_DESC){0});
            while (yquery_next(&q)) {
                for (u32 i = 0; i < q.count && count < max_items; ++i) {
                    char* text = ui_frame_allocate(96);
                    if (!text) continue;
                    edit_entity_name(pane->context->tree, q.entities[i], text, 96);
                    names[count] = text;
                    handles[count++] = q.entities[i];
                }
            }
            i32 selected = 0;
            for (u32 i = 0; i < count; ++i) {
                if (entity_handle_equals(handles[i], cur)) {
                    selected = (i32)i;
                    break;
                }
            }
            if (is_mixed) selected = -1;
            const b8 changed = ui_combo("##entity", &selected, names, count);
            UI_BOX* box = ui_last_box();
            if (box) {
                if (readonly) box->flags |= UI_BOX_FLAG_DISABLED;
                if (!readonly && ui_drop_target_is_over(box, edit_drag_type(pane->context))) {
                    box->style.border_color = theme->accent;
                    box->style.border_width = 2.0f;
                }
                u64 dropped_id = 0;
                if (!readonly && ui_drop_target(box, edit_drag_type(pane->context), &dropped_id)) {
                    ENTITY_HANDLE dropped = edit_entity_unpack(dropped_id);
                    if (yworld_is_alive(world, dropped)) {
                        apply_subvalue(pane, path, prop, &dropped, sizeof(ENTITY_HANDLE), label, false);
                    }
                }
            }
            ui_accessible_name(label);
            if (!readonly && changed && selected >= 0 && (u32)selected < count) {
                apply_subvalue(pane, path, prop, &handles[selected], sizeof(ENTITY_HANDLE), label, false);
            }
        } break;

        case YPROPERTY_TYPE_ENUM: {
            if (!prop->value_count || !prop->values) break;
            const char** items = ui_frame_allocate(sizeof(const char*) * prop->value_count);
            if (!items) break;
            const i64 cur = yproperty_number_get(prop, first_val);
            i32 selected = 0;
            for (u32 i = 0; i < prop->value_count; ++i) {
                items[i] = enum_label(&prop->values[i]);
                if (prop->values[i].value == cur) selected = (i32)i;
            }
            const b8 changed = ui_dropdown("##enum", &selected, items, prop->value_count);
            UI_BOX* box = ui_last_box();
            if (box && readonly) box->flags |= UI_BOX_FLAG_DISABLED;
            ui_accessible_name(label);
            if (is_mixed) ui_label("—")->style.text_color = theme->text_muted;
            if (!readonly && changed && selected >= 0 && (u32)selected < prop->value_count) {
                u8 temp[8] = {0};
                YPROPERTY_DESC tmp = *prop;
                tmp.offset = 0;
                yproperty_number_set(&tmp, temp, prop->values[selected].value);
                apply_subvalue(pane, path, prop, temp, prop->size, label, false);
            }
        } break;

        case YPROPERTY_TYPE_FLAGS: {
            if (!prop->value_count || !prop->values) break;
            // Many, such as 32 layers, are small numbers in rows of 8, or of 4 where a finger needs more room.
            const UI_THEME* sizes = editor_sizes();
            const b8 is_grid = prop->value_count > 12;
            const u32 column_count = sizes->control_height > 32.0f ? 4 : 8;
            UI_SIZE columns[8];
            for (u32 i = 0; i < 8; ++i) columns[i] = UI_GROW(1);
            UI_BOX* wrap = is_grid ? ui_grid_begin("##flags", columns, column_count) : ui_row_begin("##flags");
            wrap->size[UI_AXIS_X] = UI_GROW(1);
            wrap->layout.wrap = !is_grid;
            wrap->layout.gap = is_grid ? sizes->gap_small * 0.5f : sizes->gap;
            for (u32 i = 0; i < prop->value_count; ++i) {
                const i64 bit = prop->values[i].value;
                const b8 first_set = (yproperty_number_get(prop, first_val) & bit) != 0;
                b8 bit_mixed = false;
                for (u32 e = 1; e < pane->context->selection.count; ++e) {
                    const void* other = entity_subvalue(pane->context->tree->world, pane->context->selection.entities[e], path);
                    if (!other || ((yproperty_number_get(prop, other) & bit) != 0) != first_set) {
                        bit_mixed = true;
                        break;
                    }
                }
                b8 val = first_set;
                ui_push_id_u64(i);
                const char* text = enum_label(&prop->values[i]);
                b8 changed = false;
                if (is_grid) {
                    changed = ui_button_key("##bit", bit_mixed ? "—" : text);
                    val = changed ? !first_set : first_set;
                    UI_BOX* cell = ui_last_box();
                    cell->size[UI_AXIS_X] = UI_GROW(1);
                    cell->size[UI_AXIS_Y] = UI_FIXED(sizes->control_height);
                    cell->layout.padding = (UI_EDGES){0};
                    cell->style.font_size = sizes->font_size_small;
                    if (first_set && !bit_mixed) {
                        cell->style.background = ui_selected_background();
                        cell->style.border_color = theme->accent;
                        cell->style.text_color = theme->button_text;
                    }
                    char name[128];
                    snprintf(name, sizeof(name), "%s %s: %s", label, text, bit_mixed ? "mixed" : first_set ? "on" : "off");
                    ui_accessible_name(name);
                } else {
                    changed = ui_checkbox_key("##bit", bit_mixed ? "—" : text, &val);
                }
                UI_BOX* box = ui_last_box();
                if (box && readonly) box->flags |= UI_BOX_FLAG_DISABLED;
                if (!readonly && changed) apply_flag_bit(pane, path, prop, bit, val, label);
                ui_pop_id();
            }
            if (is_grid) ui_grid_end(); else ui_row_end();
        } break;

        default: break;
    }
}

struct INSPECTOR_EDIT {
    const PANE* pane;
    const PROP_PATH* path;
};

b8 panel_inspector_field_set(const INSPECTOR_FIELD* field, const void* value) {
    const PANE* pane = field->edit->pane;
    EDIT_CONTEXT* context = pane->context;
    if (field->is_readonly || !context->undo) return false;
    const char* label = prop_label(field->property);
    // While something is dragged, all of it is one step.
    const UI_ID dragged = ui_context_get_current()->editing_id;
    if (dragged != UI_ID_NONE && context->drag_box != dragged) edit_drag_begin(context, dragged, label);
    const b8 in_group = dragged != UI_ID_NONE && yundo_is_in_group(context->journal);
    apply_subvalue(pane, field->edit->path, field->property, value, field->property->size, label, in_group);
    pane->state->euler_valid = false;
    return true;
}

static void material_below_build(const PANE* pane, u64 key, ASSET_ID material) {
    const EDIT_HOST* host = &pane->context->host;
    if (host->material_below_build && !pane->config->is_readonly && asset_id_is_valid(material)) host->material_below_build(pane->context, key, material, host->user);
}

static void draw_property_recursive(const PANE* pane, const PROP_PATH* path, const YPROPERTY_DESC* prop, const char* display_name, E_RESET reset) {
    const PANEL_INSPECTOR_CONFIG* config = pane->config;
    if (config->shows_property && !config->shows_property(pane->context, path->comp_id, prop, config->user)) return;
    PANEL_INSPECTOR_STATE* state = pane->state;
    YWORLD* world = pane->context->tree->world;
    const UI_THEME* theme = ui_theme_get();
    const b8 readonly = path->is_readonly || (prop->flags & YPROP_READONLY) != 0;
    const void* first_val = entity_subvalue(world, pane->context->selection.entities[0], path);
    if (!first_val) return;
    const b8 is_mixed = check_mixed(pane, path, prop, first_val);
    if (config->property_build) {
        const INSPECTOR_FIELD field = {.component = path->comp_id, .property = prop, .label = display_name, .value = first_val, .is_mixed = is_mixed, .is_readonly = readonly, .edit = &(INSPECTOR_EDIT){pane, path}};
        if (config->property_build(pane->context, &field, config->user)) return;
    }

    // A container with a button next to it, which is for all of it.
    const b8 is_container = (prop->type == YPROPERTY_TYPE_STRUCT && prop->structure) || ((prop->type == YPROPERTY_TYPE_ARRAY || prop->type == YPROPERTY_TYPE_LIST) && prop->element);
    if (is_container && prop == path->top_prop && reset != RESET_NONE && !readonly) {
        UI_BOX* whole = ui_row_begin("##container_row");
        whole->size[UI_AXIS_X] = UI_GROW(1);
        whole->layout.gap = editor_sizes()->gap;
        UI_BOX* content = ui_column_begin("##container");
        content->size[UI_AXIS_X] = UI_GROW(1);
        draw_property_recursive(pane, path, prop, display_name, RESET_NONE);
        ui_column_end();
        reset_button_build(pane, path, display_name, reset);
        ui_row_end();
        return;
    }

    // Container types: STRUCT, ARRAY, LIST
    if (prop->type == YPROPERTY_TYPE_STRUCT && prop->structure) {
        const u64 fold_key = hash_combine_u64((u64)path->comp_id, hash_combine_u64((u64)path->top_prop_name, path->rel_offset));
        b8* open = fold_open_ptr(state, fold_key, true);
        ui_push_id_u64(fold_key);
        if (ui_collapsible_begin_key("##struct", display_name, open)) {
            if (prop->tooltip) ui_tooltip(prop->tooltip);
            for (u32 i = 0; i < prop->structure->property_count; ++i) {
                const YPROPERTY_DESC* child = &prop->structure->properties[i];
                PROP_PATH child_path = *path;
                child_path.rel_offset += child->offset;
                child_path.is_readonly = readonly;
                ui_push_id_str(child->name);
                draw_property_recursive(pane, &child_path, child, prop_label(child), RESET_NONE);
                ui_pop_id();
            }
            ui_collapsible_end();
        }
        ui_pop_id();
        return;
    }

    if (prop->type == YPROPERTY_TYPE_ARRAY && prop->element) {
        const u32 cap = yproperty_item_capacity(prop);
        const u64 fold_key = hash_combine_u64((u64)path->comp_id, hash_combine_u64((u64)path->top_prop_name, path->rel_offset ^ 0xA11A0000ULL));
        b8* open = fold_open_ptr(state, fold_key, false);
        char header[96];
        string_format(header, "%s [%u]", display_name, cap);
        ui_push_id_u64(fold_key);
        if (ui_collapsible_begin_key("##array", header, open)) {
            for (u32 i = 0; i < cap; ++i) {
                PROP_PATH elem_path = *path;
                elem_path.rel_offset += (prop->element->offset - prop->offset) + i * prop->element->size;
                elem_path.is_readonly = readonly;
                char idx_label[24];
                string_format(idx_label, "[%u]", i);
                ui_push_id_u64(i);
                draw_property_recursive(pane, &elem_path, prop->element, idx_label, RESET_NONE);
                ui_pop_id();
            }
            ui_collapsible_end();
        }
        ui_pop_id();
        return;
    }

    if (prop->type == YPROPERTY_TYPE_LIST && prop->element) {
        const u32 cap = yproperty_item_capacity(prop);
        const u32 count = yproperty_item_count(prop, first_val);
        const u64 fold_key = hash_combine_u64((u64)path->comp_id, hash_combine_u64((u64)path->top_prop_name, path->rel_offset ^ 0x11570000ULL));
        b8* open = fold_open_ptr(state, fold_key, false);
        char header[96];
        string_format(header, is_mixed ? "%s [—]" : "%s [%u]", display_name, count);
        ui_push_id_u64(fold_key);
        if (ui_collapsible_begin_key("##list", header, open)) {
            i32 remove_idx = -1;
            const u32 items_start = prop->element->offset - prop->offset;
            for (u32 i = 0; i < count; ++i) {
                ui_push_id_u64(i);
                UI_BOX* item_row = ui_row_begin("##list_item");
                item_row->size[UI_AXIS_X] = UI_GROW(1);
                item_row->layout.cross_align = UI_ALIGN_CENTER;
                PROP_PATH elem_path = *path;
                elem_path.rel_offset += items_start + i * prop->element->size;
                elem_path.is_readonly = readonly;
                char idx_label[24];
                string_format(idx_label, "[%u]", i);
                UI_BOX* content = ui_column_begin("##item_body");
                content->size[UI_AXIS_X] = UI_GROW(1);
                draw_property_recursive(pane, &elem_path, prop->element, idx_label, RESET_NONE);
                ui_column_end();
                if (!readonly && editor_icon_button("##rm", UI_ICON_X, "Remove")) remove_idx = (i32)i;
                ui_row_end();
                ui_pop_id();
            }
            if (remove_idx >= 0) {
                u8* scratch = scratch_ensure(state, path->top_prop->size);
                if (scratch) {
                    yundo_group_begin(pane->context->journal, display_name);
                    for (u32 e = 0; e < pane->context->selection.count; ++e) {
                        ENTITY_HANDLE ent = pane->context->selection.entities[e];
                        const u8* comp = yworld_get(world, ent, path->comp_id);
                        if (!comp) continue;
                        memcpy(scratch, comp + path->top_prop->offset, path->top_prop->size);
                        u8* list_ptr = scratch + path->rel_offset;
                        u32* cnt_ptr = (u32*)(list_ptr + prop->count_offset);
                        u32 cnt = *cnt_ptr;
                        if (cnt > cap) cnt = cap;
                        if ((u32)remove_idx < cnt) {
                            u8* base = list_ptr + items_start;
                            const u32 idx = (u32)remove_idx;
                            if (idx + 1u < cnt) {
                                memmove(base + idx * prop->element->size, base + (idx + 1u) * prop->element->size, (cnt - idx - 1u) * prop->element->size);
                            }
                            memset(base + (cnt - 1u) * prop->element->size, 0, prop->element->size);
                            *cnt_ptr = cnt - 1u;
                            scene_undo_property_set(pane->context->undo, ent, path->comp_id, path->top_prop_name, scratch);
                        }
                    }
                    yundo_group_end(pane->context->journal);
                }
            }
            if (!readonly && count < cap && ui_button(UI_ICON_PLUS " Add##list_add")) {
                u8* scratch = scratch_ensure(state, path->top_prop->size);
                const COMPONENT_DESC* cdesc = yworld_component_desc(world, path->comp_id);
                if (scratch && cdesc && cdesc->properties) {
                    yundo_group_begin(pane->context->journal, display_name);
                    for (u32 e = 0; e < pane->context->selection.count; ++e) {
                        ENTITY_HANDLE ent = pane->context->selection.entities[e];
                        const u8* comp = yworld_get(world, ent, path->comp_id);
                        if (!comp) continue;
                        memcpy(scratch, comp + path->top_prop->offset, path->top_prop->size);
                        u8* list_ptr = scratch + path->rel_offset;
                        u32* cnt_ptr = (u32*)(list_ptr + prop->count_offset);
                        u32 cnt = *cnt_ptr;
                        if (cnt < cap) {
                            u8* base = list_ptr + items_start;
                            memset(base + cnt * prop->element->size, 0, prop->element->size);
                            *cnt_ptr = cnt + 1u;
                            scene_undo_property_set(pane->context->undo, ent, path->comp_id, path->top_prop_name, scratch);
                        }
                    }
                    yundo_group_end(pane->context->journal);
                }
            }
            ui_collapsible_end();
        }
        ui_pop_id();
        return;
    }

    // Standard property: label | editor | optional reset button. On a narrow pane the label is above.
    const b8 is_vector = prop->type == YPROPERTY_TYPE_VEC2 || prop->type == YPROPERTY_TYPE_VEC3 || prop->type == YPROPERTY_TYPE_VEC4 || prop->type == YPROPERTY_TYPE_QUAT;
    const b8 is_above = (state->is_narrow && prop->type != YPROPERTY_TYPE_BOOL) || (is_vector && is_layout(pane, INSPECTOR_LAYOUT_BARS));
    UI_BOX* row = is_above ? ui_column_begin("##prop_rows") : ui_row_begin("##prop_row");
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->layout.cross_align = is_above ? UI_ALIGN_START : UI_ALIGN_CENTER;
    row->layout.gap = is_above ? 0.0f : editor_sizes()->gap;

    UI_BOX* name_box = is_above ? editor_row_name(display_name, theme->text) : name_build(pane, display_name);
    if (name_box && !is_above && is_vector && is_layout(pane, INSPECTOR_LAYOUT_STACKED)) {
        // Beside the first of its fields, which start where all others do.
        name_box->size[UI_AXIS_X] = UI_FIXED(names_width(pane) - editor_sizes()->font_size - editor_sizes()->gap);
        row->layout.cross_align = UI_ALIGN_START;
        const f32 line = editor_sizes()->font_size * 1.36f;
        name_box->layout.padding.top = YMAX((editor_sizes()->control_height - line) * 0.5f, 0.0f);
    }
    if (name_box) {
        name_box->style.text_color = reset == RESET_REVERT ? theme->accent : readonly ? theme->text_muted : theme->text;
        if (prop->tooltip) ui_tooltip(prop->tooltip);
    }

    if (is_above) {
        UI_BOX* line = ui_row_begin("##prop_line");
        line->size[UI_AXIS_X] = UI_GROW(1);
        line->layout.cross_align = UI_ALIGN_CENTER;
        line->layout.gap = editor_sizes()->gap;
    }
    UI_BOX* editor_col = ui_column_begin("##prop_val");
    editor_col->size[UI_AXIS_X] = UI_GROW(1);
    draw_scalar_value(pane, path, prop, first_val, is_mixed, readonly);
    ui_column_end();

    if (reset != RESET_NONE && !readonly) {
        reset_button_build(pane, path, display_name, reset);
    } else if (prop == path->top_prop) {
        // Reserve reset-button width so X/Y/Z fields align vertically across rows.
        UI_BOX* sp = ui_box_make("##reset_sp", 0);
        if (sp) {
            sp->size[UI_AXIS_X] = UI_FIXED(editor_sizes()->icon_button_size);
            sp->size[UI_AXIS_Y] = UI_FIXED(1.0f);
        }
    }
    ui_row_end();
    if (is_above) ui_column_end();
    if (prop->type == YPROPERTY_TYPE_ASSET_ID && prop->asset_type == ASSET_TYPE_MATERIAL && !is_mixed) {
        material_below_build(pane, hash_combine_u64((u64)path->comp_id, hash_combine_u64((u64)path->top_prop_name, path->rel_offset)), *(const ASSET_ID*)first_val);
    }
}
//END Type editors

//START Inspector build
typedef struct UNKNOWN_NAMES {
    char text[256];
    u32 count;
} UNKNOWN_NAMES;

static void unknown_name_add(const char* component, const char* field, void* user) {
    UNKNOWN_NAMES* names = user;
    const u64 length = strlen(names->text);
    snprintf(names->text + length, sizeof(names->text) - length, "%s%s%s%s", names->count++ ? ", " : "", component, field ? "." : "", field ? field : "");
}

// Whether the Inspector shows a type with this one, and not by itself.
static b8 is_with_mesh(const PANE* pane, COMPONENT_ID component) {
    const SCENE_TREE* tree = pane->context->tree;
    if (component != tree->mesh_materials) return false;
    for (u32 i = 0; i < pane->context->selection.count; ++i) if (!yworld_has(tree->world, pane->context->selection.entities[i], tree->mesh_instance)) return false;
    return true;
}

static b8 component_is_shown(const PANE* pane, COMPONENT_ID component) {
    const PANEL_INSPECTOR_CONFIG* config = pane->config;
    if (!is_inspectable_component(yworld_component_desc(pane->context->tree->world, component))) return false;
    return !config->shows_component || config->shows_component(pane->context, component, config->user);
}

static void material_row_build(const PANE* pane, yname slot, const char* name, b8 is_missing) {
    const EDIT_SELECTION* selection = &pane->context->selection;
    ASSET_ID material = edit_materials_get(pane->context, selection->entities[0], slot);
    b8 is_mixed = false;
    for (u32 i = 1; i < selection->count; ++i) is_mixed = is_mixed || !asset_id_equal(edit_materials_get(pane->context, selection->entities[i], slot), material);
    ui_push_id_u64(slot);
    UI_BOX* row = ui_row_begin("##material_row");
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->layout.cross_align = UI_ALIGN_CENTER;
    row->layout.gap = editor_sizes()->gap;
    UI_BOX* label = name_build(pane, name);
    if (is_missing) editor_muted(label);
    ui_tooltip(is_missing ? "The model has no material with this name anymore" : name);
    const ASSET_SLOT field = {.key = "##material", .label = name, .type = ASSET_TYPE_MATERIAL, .none = "(As in the Model)", .is_mixed = is_mixed, .is_readonly = pane->config->is_readonly,
                              .shown_on = selection->count == 1 ? selection->entities[0] : ENTITY_HANDLE_INVALID, .shown_slot = slot};
    if (edit_asset_field_build(pane->context, &field, &material)) {
        yundo_group_begin(pane->context->journal, "Material");
        for (u32 i = 0; i < selection->count; ++i) edit_materials_set(pane->context, selection->entities[i], slot, material);
        yundo_group_end(pane->context->journal);
    }
    ui_row_end();
    if (!is_mixed) material_below_build(pane, slot, material);
    ui_pop_id();
}

// One for each material that the model has. True if all of them have to go back to those of the scene that the entity comes from.
static b8 materials_build(const PANE* pane) {
    SCENE_TREE* tree = pane->context->tree;
    const EDIT_SELECTION* selection = &pane->context->selection;
    const MESH_INSTANCE_COMP* mesh = yworld_get(tree->world, selection->entities[0], tree->mesh_instance);
    const EDIT_MATERIAL_SLOT* slots;
    const u32 count = edit_materials_slots(pane->context, mesh->mesh, &slots);
    b8 has_other = false, reverts = false;
    E_SCENE_OVERRIDE override = SCENE_OVERRIDE_NONE;
    for (u32 i = 0; i < selection->count; ++i) {
        const MESH_INSTANCE_COMP* other = yworld_get(tree->world, selection->entities[i], tree->mesh_instance);
        has_other = has_other || yworld_has(tree->world, selection->entities[i], tree->mesh_materials);
        if (!asset_id_equal(other->mesh, mesh->mesh)) return false;  // their parts are different ones
        if (!pane->context->is_document || override != SCENE_OVERRIDE_NONE) continue;
        override = scene_component_override_get(tree, pane->context->root, selection->entities[i], tree->mesh_materials, 0);
    }
    // With a single one, the field above is for it.
    if (count < 2 && !has_other) return false;
    b8* open = fold_open_ptr(pane->state, hash_combine_u64(0xC1000000ULL, tree->mesh_materials), count <= 8);
    char header[64];
    snprintf(header, sizeof(header), "Materials of its Parts [%u]", count);
    UI_BOX* whole = ui_row_begin("##materials");
    whole->size[UI_AXIS_X] = UI_GROW(1);
    UI_BOX* content = ui_column_begin("##materials_list");
    content->size[UI_AXIS_X] = UI_GROW(1);
    if (ui_collapsible_begin_key("##material_slots", header, open)) {
        const MESH_MATERIALS_COMP* materials = yworld_get(tree->world, selection->entities[0], tree->mesh_materials);
        MESH_MATERIALS_COMP before = {0};  // a field can change them
        if (materials) before = *materials;
        for (u32 i = 0; i < count; ++i) material_row_build(pane, slots[i].slot, slots[i].name, false);
        // Those of another version of the model.
        for (u32 i = 0; i < before.slots.count; ++i) {
            const yname slot = before.slots.items[i].slot;
            b8 is_there = slot == YNAME_NONE;
            for (u32 k = 0; k < count && !is_there; ++k) is_there = slots[k].slot == slot;
            const char* name = yname_string(slot);
            if (!is_there) material_row_build(pane, slot, strncmp(name, "mat:", 4) == 0 ? name + 4 : name, true);
        }
        ui_collapsible_end();
    }
    ui_column_end();
    if (override != SCENE_OVERRIDE_NONE && !pane->config->is_readonly) {
        reverts = editor_icon_button("##materials_revert", UI_ICON_ROTATE_CCW, "Revert the materials of its parts");
        ui_last_box()->style.text_color = ui_theme_get()->accent;
    }
    ui_row_end();
    return reverts;
}

static void inspector_build(const PANE* pane) {
    EDIT_CONTEXT* context = pane->context;
    PANEL_INSPECTOR_STATE* state = pane->state;
    const PANEL_INSPECTOR_CONFIG* config = pane->config;
    SCENE_TREE* tree = context->tree;
    if (!tree) {
        editor_muted(ui_label("No scene is open."));
        return;
    }
    panel_inspector_sync(context, state);
    edit_selection_prune(context);
    if (context->selection.count == 0u) {
        editor_muted(ui_label(config->empty_text ? config->empty_text : "Select an entity."));
        return;
    }
    const b8 is_readonly = config->is_readonly || !context->undo;

    // Cancel an active drag/color edit on Escape (text inputs handle their own Escape).
    const UI_BOX* focused = ui_box_from_id(ui_focus_get());
    const b8 is_typing = focused && focused->role == UI_ROLE_TEXT_INPUT;
    if (context->drag_box && !is_typing && input_is_key_just_pressed(KEY_ESCAPE)) {
        if (context->journal && yundo_is_in_group(context->journal)) {
            yundo_group_cancel(context->journal);
        }
        ui_pointer_cancel();
        ui_edit_commit((UI_ID)context->drag_box);
        context->drag_box = 0;
        state->euler_valid = false;
        state->color_picker.initialized = false;
    }

    state->text_edit_seen = false;
    YWORLD* world = tree->world;
    const UI_THEME* theme = ui_theme_get();
    const UI_THEME* sizes = editor_sizes();
    const f32 gap = sizes->gap_small;

    UI_BOX* scroll = ui_scroll_begin("inspector", 0.0f);
    scroll->size[UI_AXIS_X] = UI_GROW(1);
    // Whether a name, three numbers such as "-12.5" and the button behind them fit beside each other.
    const f32 number = sizes->font_size * 2.7f + (gap + sizes->control_padding.x) * 2.0f;
    const f32 numbers = is_layout(pane, INSPECTOR_LAYOUT_STACKED) || is_layout(pane, INSPECTOR_LAYOUT_BARS) ? number : 3.0f * number;
    state->width = scroll->rect.w;
    state->is_narrow = scroll->rect.w > 0.0f && scroll->rect.w < names_width(pane) + numbers + sizes->gap * 2.0f + sizes->icon_button_size + gap * 2.0f;

    // Selection header.
    char header[160];
    if (context->selection.count == 1u) {
        char name_buf[128];
        edit_entity_name(tree, context->selection.entities[0], name_buf, sizeof(name_buf));
        string_format(header, "%s  (#%u)", name_buf, context->selection.entities[0].index);
    } else {
        string_format(header, "%u entities selected", context->selection.count);
    }
    ui_heading(header);
    const b8 is_one = context->is_document && context->selection.count == 1u;
    const ENTITY_HANDLE instance_root = is_one ? scene_instance_root(tree, context->root, context->selection.entities[0]) : ENTITY_HANDLE_INVALID;
    const b8 is_instance = entity_handle_is_valid(instance_root);
    b8 pending_revert_all = false;
    if (is_instance) {
        const char* from = scene_instance_path(tree, context->root, context->selection.entities[0]);
        UI_BOX* origin = ui_row_begin("##origin");
        origin->size[UI_AXIS_X] = UI_GROW(1);
        origin->layout.cross_align = UI_ALIGN_CENTER;
        origin->layout.gap = gap;
        char text[VFS_PATH_MAX + 16];
        snprintf(text, sizeof(text), UI_ICON_PACKAGE " %s", strncmp(from, "res://", 6) == 0 ? from + 6 : from);
        UI_BOX* label = ui_label(text);
        label->size[UI_AXIS_X] = UI_GROW(1);
        label->style.text_max_lines = 1;
        label->style.text_color = theme->text_muted;
        ui_tooltip("The scene that this entity comes from. What is different here has another color.");
        const u64 length = strlen(from), ending = sizeof(EDIT_SCENE_ENDING) - 1;
        if (edit_host_can(context, EDIT_REQUEST_SCENE_OPEN) && length > ending && strcmp(from + length - ending, EDIT_SCENE_ENDING) == 0) {
            if (editor_icon_button("##origin_open", UI_ICON_FOLDER_OPEN, "Open its scene")) edit_host_request(context, (EDIT_REQUEST){.kind = EDIT_REQUEST_SCENE_OPEN, .path = from, .entity = context->selection.entities[0]});
        }
        if (!is_readonly && editor_icon_button("##origin_revert", UI_ICON_ROTATE_CCW, "Revert everything in it, also added and removed entities")) pending_revert_all = true;
        ui_row_end();
    }
    ui_separator(0);
    if (config->above_build) config->above_build(context, config->user);

    // Re-query component tables every frame (supports hot-reload).
    const u32 comp_count = yworld_component_count(world);
    COMPONENT_ID pending_remove = COMPONENT_ID_INVALID;
    COMPONENT_ID pending_add = COMPONENT_ID_INVALID;
    COMPONENT_ID pending_revert = COMPONENT_ID_INVALID;
    u32 missing_count = 0;

    for (COMPONENT_ID cid = 1; cid <= comp_count; ++cid) {
        const COMPONENT_DESC* desc = yworld_component_desc(world, cid);
        if (!component_is_shown(pane, cid) || is_with_mesh(pane, cid)) continue;

        b8 all_have = true;
        for (u32 i = 0; i < context->selection.count; ++i) {
            if (!yworld_has(world, context->selection.entities[i], cid)) {
                all_have = false;
                break;
            }
        }
        if (!all_have) {
            if (!yworld_component_is_detached(world, cid)) missing_count++;
            if (is_instance && scene_component_override_get(tree, context->root, context->selection.entities[0], cid, 0) == SCENE_OVERRIDE_REMOVED) {
                ui_push_id_u64(cid);
                UI_BOX* gone = ui_row_begin("##comp_removed");
                gone->size[UI_AXIS_X] = UI_GROW(1);
                gone->layout.cross_align = UI_ALIGN_CENTER;
                gone->layout.padding = (UI_EDGES){gap * 3.0f, 0.0f, gap, 0.0f};
                char text[128];
                snprintf(text, sizeof(text), "%.100s (removed here)", desc->name);
                UI_BOX* label = ui_label(text);
                label->size[UI_AXIS_X] = UI_GROW(1);
                label->style.text_color = theme->accent;
                if (!is_readonly) {
                    if (editor_icon_button("##comp_restore", UI_ICON_ROTATE_CCW, "Bring the component back")) pending_revert = cid;
                    ui_last_box()->style.text_color = theme->accent;
                }
                ui_row_end();
                ui_pop_id();
            }
            continue;
        }
        const E_SCENE_OVERRIDE override = overrides_find(pane, cid, desc);
        const b8 is_detached = yworld_component_is_detached(world, cid);

        ui_push_id_u64(cid);
        UI_BOX* card = ui_column_begin("##comp_card");
        card->size[UI_AXIS_X] = UI_GROW(1);
        card->layout.gap = gap;
        card->layout.padding = UI_EDGES_ALL(gap);
        card->style.background = editor_card_color();
        card->style.border_color = theme->panel_border;
        card->style.border_width = theme->border_width;
        card->style.corner_radius = theme->corner_radius;
        const b8 is_table = is_layout(pane, INSPECTOR_LAYOUT_TABLE), is_bars = is_layout(pane, INSPECTOR_LAYOUT_BARS);
        if (is_bars) {
            card->style.border_width = 0.0f;
            card->layout.padding = UI_EDGES_ALL(0.0f);
            card->style.background = (Color){{{0, 0, 0, 0}}};
        }
        if (is_table) {
            card->layout.gap = card->style.border_width = card->style.corner_radius = 0.0f;
            card->layout.padding = UI_EDGES_ALL(0.0f);
            card->style.background = theme->panel_border;
        }

        b8* open = fold_open_ptr(state, hash_combine_u64(0xC0000000ULL, cid), true);
        if (state->added == cid) {
            *open = true;
            ui_scroll_into_view(card->id);
            state->added = COMPONENT_ID_INVALID;
        }
        UI_BOX* hdr = ui_row_begin("##comp_hdr");
        hdr->size[UI_AXIS_X] = UI_GROW(1);
        hdr->layout.cross_align = UI_ALIGN_CENTER;
        hdr->layout.gap = gap;
        if (is_table) {
            hdr->layout.padding = (UI_EDGES){0.0f, 1.0f, gap, 1.0f};
            hdr->style.background = theme->tab_active;
        }
        if (is_bars) {
            hdr->style.background = editor_card_color();
            hdr->style.corner_radius = theme->corner_radius;
        }
        char fold_label[128];
        snprintf(fold_label, sizeof(fold_label), "%s %.80s%s", *open ? UI_ICON_CHEVRON_DOWN : UI_ICON_CHEVRON_RIGHT, desc->name, override == SCENE_OVERRIDE_ADDED ? " (added here)" : "");
        if (ui_button_key("##comp_toggle", fold_label)) *open = !*open;
        UI_BOX* toggle_btn = ui_last_box();
        if (toggle_btn) {
            toggle_btn->size[UI_AXIS_X] = UI_GROW(1);
            toggle_btn->style.text_align = is_bars ? UI_TEXT_ALIGN_CENTER : UI_TEXT_ALIGN_START;
            toggle_btn->style.text_max_lines = 1;
            toggle_btn->style.border_width = 0.0f;
            toggle_btn->style.background = (Color){{{0, 0, 0, 0}}};
            if (override != SCENE_OVERRIDE_NONE) toggle_btn->style.text_color = theme->accent;
        }
        if (desc->description) ui_tooltip(desc->description);
        if (!is_detached && !config->has_no_help && edit_host_can(context, EDIT_REQUEST_HELP)) {
            char what[128];
            snprintf(what, sizeof(what), "Help about %.100s", desc->name);
            if (editor_icon_button("##help_comp", UI_ICON_CIRCLE_HELP, what)) edit_host_request(context, (EDIT_REQUEST){.kind = EDIT_REQUEST_HELP, .component = cid});
            editor_quiet_style(ui_last_box());
        }
        if (override == SCENE_OVERRIDE_CHANGED && !is_readonly) {
            if (editor_icon_button("##revert_comp", UI_ICON_ROTATE_CCW, "Revert the whole component")) pending_revert = cid;
            ui_last_box()->style.text_color = theme->accent;
            editor_quiet_style(ui_last_box());
        }
        if (!is_readonly && !config->has_no_remove) {
            if (editor_icon_button("##rm_comp", UI_ICON_TRASH_2, "Remove component")) pending_remove = cid;
            editor_quiet_style(ui_last_box());
        }
        ui_row_end();

        if (*open) {
            UI_BOX* body = ui_column_begin("##comp_body");
            body->size[UI_AXIS_X] = UI_GROW(1);
            body->layout.gap = gap;
            if (is_bars) body->layout.padding.left = gap * 2.0f;
            if (is_table) {
                body->layout.gap = 1.0f;
                body->layout.padding = (UI_EDGES){0.0f, 1.0f, 0.0f, 0.0f};
            }
            if (is_detached) {
                table_row_begin(pane, "##detached_row");
                editor_muted(ui_paragraph("The game library doesn't have this type anymore. Its values stay until you remove it."));
                table_row_end(pane);
            }
            if (desc->size == 0) {
                table_row_begin(pane, "##tag_row");
                ui_label("(Tag)")->style.text_color = theme->text_muted;
                table_row_end(pane);
            } else {
                const YSTRUCT_DESC* st = desc->properties;
                for (u32 p = 0; p < st->property_count; ++p) {
                    const YPROPERTY_DESC* prop = &st->properties[p];
                    if (!prop_is_visible(prop)) continue;
                    const yname pname = yname_hash(prop->name);
                    PROP_PATH path = {
                        .comp_id = cid,
                        .top_prop = prop,
                        .top_prop_name = pname,
                        .rel_offset = 0,
                        .is_readonly = is_readonly || (prop->flags & YPROP_READONLY) != 0,
                    };
                    // What comes from another scene goes back to that, not to the default.
                    const b8 has_base = is_instance && override != SCENE_OVERRIDE_ADDED;
                    const E_RESET reset = state->overrides[p] ? RESET_REVERT : !has_base && check_top_any_non_default(pane, cid, st, prop) ? RESET_DEFAULT : RESET_NONE;
                    ui_push_id_str(prop->name);
                    table_row_begin(pane, "##table_row");
                    draw_property_recursive(pane, &path, prop, prop_label(prop), reset);
                    table_row_end(pane);
                    ui_pop_id();
                }
                if (cid == tree->mesh_instance && component_is_shown(pane, tree->mesh_materials)) {
                    table_row_begin(pane, "##table_materials");
                    if (materials_build(pane)) pending_revert = tree->mesh_materials;
                    table_row_end(pane);
                }
                if (config->component_below_build) config->component_below_build(context, cid, config->user);
            }
            ui_column_end();
        }
        ui_column_end();
        ui_pop_id();
    }

    // What the files say about it, and no library explains.
    if (is_one) {
        UNKNOWN_NAMES unknown = {0};
        scene_file_unknown_visit(tree, context->selection.entities[0], unknown_name_add, &unknown);
        if (unknown.count) {
            char text[sizeof(unknown.text) + 96];
            snprintf(text, sizeof(text), "Kept for a library that isn't loaded: %s", unknown.text);
            editor_muted(ui_paragraph(text));
        }
    }

    if (config->below_build) config->below_build(context, config->user);

        // "+ Add Component" button and popup.
    const b8 can_add = !is_readonly && !config->has_no_add;
    b8 add_just_opened = false;
    if (can_add) ui_separator(0);
    if (can_add && ui_button(UI_ICON_PLUS " Add Component")) {
        UI_BOX* btn = ui_last_box();
        if (btn) state->add_popup_anchor = (Vector2){{{btn->rect.x, btn->rect.y + btn->rect.h + 2.0f}}};
        ui_popup_open(ui_id_from_label("##add_comp_menu"));
        state->add_filter[0] = 0;
        add_just_opened = true;
    }
    if (can_add) {
        EDITOR_GRAPH_ADD_ITEM items[256];
        u32 item_count = 0;
        for (COMPONENT_ID cid = 1; cid <= comp_count && item_count < 256u; ++cid) {
            const COMPONENT_DESC* desc = yworld_component_desc(world, cid);
            if (!component_is_shown(pane, cid) || is_with_mesh(pane, cid)) continue;
            b8 all_have = true;
            for (u32 i = 0; i < context->selection.count; ++i) {
                if (!yworld_has(world, context->selection.entities[i], cid)) {
                    all_have = false;
                    break;
                }
            }
            if (all_have || yworld_component_is_detached(world, cid)) continue;
            u32 group = 0;
            const char* cat = component_category_get(tree, cid, &group);
            items[item_count++] = (EDITOR_GRAPH_ADD_ITEM){
                .category = cat,
                .label = desc->name,
                .keywords = 0,
                .tooltip = desc->description,
                .group = group,
                .user_index = cid,
            };
        }

        const EDITOR_GRAPH_ADD_MENU_DESC menu_desc = {
            .menu_key = "##add_comp_menu",
            .filter_key = "##add_filter",
            .title = "Add Component",
            .empty_label = missing_count == 0u ? "(All components present)" : "(No matching components)",
            .search_name = "Search components",
            .anchor = state->add_popup_anchor,
            .filter_buf = state->add_filter,
            .filter_cap = sizeof(state->add_filter),
            .just_opened = add_just_opened,
            .force_flat_results = false,
            .is_touch = sizes->control_height >= 44.0f,
            .items = items,
            .item_count = item_count,
        };
        b8 picked = false;
        u32 picked_cid = 0;
        if (editor_graph_add_menu_build(&menu_desc, &picked, &picked_cid) && picked) {
            pending_add = (COMPONENT_ID)picked_cid;
        }
    }

    ui_scroll_end();

    // Deferred component add / remove (after UI loop).
    if (pending_revert != COMPONENT_ID_INVALID) revert_component(pane, pending_revert);
    if (pending_revert_all) edit_instance_revert(context, instance_root);
    if (pending_remove != COMPONENT_ID_INVALID) {
        const COMPONENT_DESC* desc = yworld_component_desc(world, pending_remove);
        char label[96];
        string_format(label, "Remove %s", desc ? desc->name : "Component");
        yundo_group_begin(context->journal, label);
        for (u32 i = 0; i < context->selection.count; ++i) {
            const ENTITY_HANDLE entity = context->selection.entities[i];
            scene_undo_component_remove(context->undo, entity, pending_remove);
            if (pending_remove == tree->mesh_instance && yworld_has(world, entity, tree->mesh_materials)) scene_undo_component_remove(context->undo, entity, tree->mesh_materials);
        }
        yundo_group_end(context->journal);
        state->euler_valid = false;
    }
    if (pending_add != COMPONENT_ID_INVALID) {
        const COMPONENT_DESC* desc = yworld_component_desc(world, pending_add);
        char label[96];
        string_format(label, "Add %s", desc ? desc->name : "Component");
        yundo_group_begin(context->journal, label);
        for (u32 i = 0; i < context->selection.count; ++i) {
            ENTITY_HANDLE e = context->selection.entities[i];
            if (!yworld_has(world, e, pending_add)) {
                scene_undo_component_add(context->undo, e, pending_add, 0);
            }
        }
        state->added = pending_add;
        ui_redraw_after(0.0f);
        yundo_group_end(context->journal);
    }

    if (state->text_edit_active && !state->text_edit_seen) {
        text_forget(state);
    }
}

static const PANEL_INSPECTOR_CONFIG as_in_editor = {0};

void panel_inspector_build(EDIT_CONTEXT* context, PANEL_INSPECTOR_STATE* state, const PANEL_INSPECTOR_CONFIG* config) {
    if (!config) config = &as_in_editor;
    if (config->key) ui_push_id_str(config->key);
    inspector_build(&(PANE){context, state, config});
    if (config->key) ui_pop_id();
}

static void popups_build(const PANE* pane) {
    EDIT_CONTEXT* context = pane->context;
    PANEL_INSPECTOR_STATE* state = pane->state;
    // A question isn't covered by it.
    if (!state->color_open || ui_modal_is_active() || !context->tree || !context->undo || !context->journal || context->selection.count == 0u) {
        edit_drag_end_if_over(context);
        return;
    }

    YWORLD* world = context->tree->world;
    const COMPONENT_DESC* desc = yworld_component_desc(world, state->color_comp);
    const YPROPERTY_DESC* top_prop = desc && desc->properties ? ystruct_property_find(desc->properties, state->color_top_prop) : 0;
    if (!top_prop || !yworld_has(world, context->selection.entities[0], state->color_comp)) {
        state->color_open = false;
        if (context->drag_box == state->color_box) edit_drag_end(context);
        return;
    }

    // Sync color picker when not actively dragging.
    const UI_CONTEXT* ctx = ui_context_get_current();
    const b8 was_dragging = state->color_picker.dragging_sv || state->color_picker.dragging_hue || state->color_picker.dragging_alpha ||
                            (context->drag_box && context->drag_box == state->color_box);
    if (!was_dragging) {
        const u8* comp = yworld_get(world, context->selection.entities[0], state->color_comp);
        if (comp) {
            memcpy(&state->color_current, comp + top_prop->offset + state->color_sub_offset, sizeof(Color));
        }
    }

    const UI_ID edit_before = ctx ? ctx->editing_id : UI_ID_NONE;
    const b8 changed = ui_color_picker_window_key("inspector_color_picker", state->color_title, &state->color_pos, &state->color_open,
                                                  &state->color_current, &state->color_picker, true);
    const UI_ID edit_after = ctx ? ctx->editing_id : UI_ID_NONE;

    if (edit_after != UI_ID_NONE && edit_after != edit_before && !context->drag_box) {
        edit_drag_begin(context, edit_after, state->color_title);
        state->color_box = edit_after;
    }

    if (changed) {
        PROP_PATH path = {
            .comp_id = state->color_comp,
            .top_prop = top_prop,
            .top_prop_name = state->color_top_prop,
            .rel_offset = state->color_sub_offset,
            .is_readonly = false,
        };
        YPROPERTY_DESC dummy = {.type = YPROPERTY_TYPE_COLOR, .size = sizeof(Color)};
        const b8 in_group = context->drag_box && context->drag_box == state->color_box && yundo_is_in_group(context->journal);
        apply_subvalue(pane, &path, &dummy, &state->color_current, sizeof(Color), state->color_title, in_group);
    }

    edit_drag_end_if_over(context);
}

void panel_inspector_popups_build(EDIT_CONTEXT* context, PANEL_INSPECTOR_STATE* state, const PANEL_INSPECTOR_CONFIG* config) {
    if (!config) config = &as_in_editor;
    if (config->key) ui_push_id_str(config->key);
    panel_inspector_sync(context, state);
    popups_build(&(PANE){context, state, config});
    if (config->key) ui_pop_id();
}
//END Inspector build
#endif  // YUI_YWMAA
