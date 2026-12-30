#include "editor_scripts.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <assets/asset_import.h>
#include <assets/asset_registry.h>
#include <core/engine.h>
#include <core/logger.h>
#include <core/ystring.h>
#include <io/filesystem.h>
#include <math/ymath.h>
#include <systems/resource_system.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

//START Helpers
static b8 ends_with_ci(const char* path, const char* ending) {
    const u64 length = strlen(path), ending_length = strlen(ending);
    if (length < ending_length) return false;
    for (u64 i = 0; i < ending_length; ++i) {
        char c = path[length - ending_length + i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (c != ending[i]) return false;
    }
    return true;
}

static const char* prop_display_label(const YPROPERTY_DESC* prop) {
    return (prop && prop->label && prop->label[0]) ? prop->label : (prop && prop->name ? prop->name : "");
}

static void prop_limits_f32(const YPROPERTY_DESC* prop, f32* out_min, f32* out_max) {
    if (prop->min == 0.0 && prop->max == 0.0) {
        *out_min = -1e9f;
        *out_max = 1e9f;
        return;
    }
    *out_min = isfinite(prop->min) ? (f32)prop->min : -1e9f;
    *out_max = isfinite(prop->max) ? (f32)prop->max : 1e9f;
    if (*out_max < *out_min) *out_max = *out_min;
}

static void prop_limits_i32(const YPROPERTY_DESC* prop, b8 is_unsigned, i32* out_min, i32* out_max) {
    const i32 default_min = is_unsigned ? 0 : -2147483647;
    const i32 default_max = 2147483647;
    if (prop->min == 0.0 && prop->max == 0.0) {
        *out_min = default_min;
        *out_max = default_max;
        return;
    }
    *out_min = isfinite(prop->min) ? (i32)prop->min : default_min;
    *out_max = isfinite(prop->max) ? (i32)prop->max : default_max;
    if (is_unsigned && *out_min < 0) *out_min = 0;
    if (*out_max < *out_min) *out_max = *out_min;
}

static f32 prop_step_f32(const YPROPERTY_DESC* prop, f32 fallback) {
    return prop->step > 0.0 ? (f32)prop->step : fallback;
}

static b8 unpack_override(const SCRIPT_PROPERTY_OVERRIDE* ov, const YPROPERTY_DESC* prop, void* out_buf, u32 buf_size) {
    switch (prop->type) {
        case YPROPERTY_TYPE_BOOL:
            if (buf_size < sizeof(b8)) return false;
            *(b8*)out_buf = ov->i64_val != 0;
            return true;
        case YPROPERTY_TYPE_I32:
            if (buf_size < sizeof(i32)) return false;
            *(i32*)out_buf = (i32)ov->i64_val;
            return true;
        case YPROPERTY_TYPE_U32:
            if (buf_size < sizeof(u32)) return false;
            *(u32*)out_buf = (u32)ov->i64_val;
            return true;
        case YPROPERTY_TYPE_I64:
            if (buf_size < sizeof(i64)) return false;
            *(i64*)out_buf = ov->i64_val;
            return true;
        case YPROPERTY_TYPE_U64:
            if (buf_size < sizeof(u64)) return false;
            *(u64*)out_buf = (u64)ov->i64_val;
            return true;
        case YPROPERTY_TYPE_ENUM:
        case YPROPERTY_TYPE_FLAGS:
            if (buf_size < prop->size) return false;
            if (prop->size == 1) *(i8*)out_buf = (i8)ov->i64_val;
            else if (prop->size == 2) *(i16*)out_buf = (i16)ov->i64_val;
            else if (prop->size == 4) *(i32*)out_buf = (i32)ov->i64_val;
            else if (prop->size == 8) *(i64*)out_buf = ov->i64_val;
            else return false;
            return true;
        case YPROPERTY_TYPE_F32:
            if (buf_size < sizeof(f32)) return false;
            *(f32*)out_buf = (f32)ov->f64_val;
            return true;
        case YPROPERTY_TYPE_F64:
            if (buf_size < sizeof(f64)) return false;
            *(f64*)out_buf = ov->f64_val;
            return true;
        case YPROPERTY_TYPE_VEC2:
            if (buf_size < sizeof(Vector2)) return false;
            *(Vector2*)out_buf = (Vector2){{{ov->vec4_val.x, ov->vec4_val.y}}};
            return true;
        case YPROPERTY_TYPE_VEC3:
            if (buf_size < sizeof(Vector3)) return false;
            *(Vector3*)out_buf = (Vector3){{{ov->vec4_val.x, ov->vec4_val.y, ov->vec4_val.z}}};
            return true;
        case YPROPERTY_TYPE_VEC4:
        case YPROPERTY_TYPE_QUAT:
        case YPROPERTY_TYPE_COLOR:
            if (buf_size < sizeof(Vector4)) return false;
            *(Vector4*)out_buf = ov->vec4_val;
            return true;
        case YPROPERTY_TYPE_STRING: {
            if (buf_size == 0) return false;
            u64 len = strlen(ov->str_val);
            if (len >= buf_size) len = buf_size - 1U;
            memset(out_buf, 0, buf_size);
            if (len > 0) memcpy(out_buf, ov->str_val, (size_t)len);
            return true;
        }
        case YPROPERTY_TYPE_YNAME:
            if (buf_size < sizeof(yname)) return false;
            *(yname*)out_buf = ov->name_val;
            return true;
        case YPROPERTY_TYPE_ASSET_ID:
            if (buf_size < sizeof(ASSET_ID)) return false;
            *(ASSET_ID*)out_buf = ov->asset_val;
            return true;
        case YPROPERTY_TYPE_ENTITY_HANDLE:
            if (buf_size < sizeof(ENTITY_HANDLE)) return false;
            *(ENTITY_HANDLE*)out_buf = ov->entity_val;
            return true;
        default:
            return false;
    }
}

static void text_forget(EDITOR_SCRIPTS* scripts) {
    scripts->text_active = false;
    scripts->text_dirty = false;
    scripts->text_id = 0;
    scripts->text_prop = YNAME_NONE;
}
//END Helpers

//START Lifecycle
void editor_scripts_open(EDITOR* editor) {
    if (!editor) return;
    editor_scripts_close(editor);
    ASSET_REGISTRY* registry = resource_system_registry();
    editor->scripts.host = script_host_create(&(SCRIPT_HOST_CONFIG){.watches_files = !editor->is_embedded});
    editor->scripts.registry_revision = registry ? asset_registry_revision_get(registry) : 0;
    editor->scripts.generation = editor->scripts.host ? script_host_generation(editor->scripts.host) : 0;
}

void editor_scripts_close(EDITOR* editor) {
    if (!editor) return;
    script_host_destroy(editor->scripts.host);
    editor->scripts = (EDITOR_SCRIPTS){0};
}

void editor_scripts_file_changed(EDITOR* editor, u32 watch) {
    if (!editor || !editor->scripts.host || !watch) return;
    if (script_host_file_changed(editor->scripts.host, watch)) {
        editor->scripts.generation = script_host_generation(editor->scripts.host);
        engine_request_redraw();
    }
}

void editor_scripts_update(EDITOR* editor) {
    if (!editor || !editor->scripts.host) return;
    ASSET_REGISTRY* registry = resource_system_registry();
    const u64 rev = registry ? asset_registry_revision_get(registry) : 0;
    if (rev == editor->scripts.registry_revision) return;
    editor->scripts.registry_revision = rev;
    script_host_refresh_paths(editor->scripts.host);
    const u32 gen = script_host_generation(editor->scripts.host);
    if (gen != editor->scripts.generation) {
        editor->scripts.generation = gen;
        engine_request_redraw();
    }
}

const YSTRUCT_DESC* editor_scripts_schema(EDITOR* editor, ASSET_ID script) {
    if (!editor || !asset_id_is_valid(script)) return 0;
    if (!editor->scripts.host) editor_scripts_open(editor);
    return editor->scripts.host ? script_host_schema(editor->scripts.host, script) : 0;
}
//END Lifecycle

//START Override read/write (undoable)
b8 editor_scripts_value_get(const EDITOR* editor, ENTITY_HANDLE entity, const YSTRUCT_DESC* schema, const YPROPERTY_DESC* prop, void* out_buf, u32 buf_size, b8* out_is_overridden) {
    if (out_is_overridden) *out_is_overridden = false;
    if (!editor || !editor->edit.tree || !schema || !prop || !out_buf || buf_size < prop->size) return false;
    memset(out_buf, 0, prop->size);
    const SCRIPT_COMP* sc = yworld_get(editor->edit.tree->world, entity, editor->edit.tree->script);
    if (sc && prop->name) {
        const SCRIPT_PROPERTY_OVERRIDE* ov = script_override_find(sc, yname_hash(prop->name));
        if (ov && ov->type == (i32)prop->type && unpack_override(ov, prop, out_buf, buf_size)) {
            if (out_is_overridden) *out_is_overridden = true;
            return true;
        }
    }
    if (schema->default_value) {
        const void* def = yproperty_get(prop, schema->default_value);
        if (def) memcpy(out_buf, def, prop->size);
    }
    return true;
}

b8 editor_scripts_override_set(EDITOR* editor, yname prop_name, E_YPROPERTY_TYPE type, const void* value, u32 value_size, const char* label, b8 in_group) {
    if (!editor || !editor->edit.tree || !editor->edit.undo || !editor->edit.journal) return false;
    EDIT_CONTEXT* context = &editor->edit;
    if (context->selection.count == 0u || prop_name == YNAME_NONE || !value) return false;
    if (!in_group) yundo_group_begin(context->journal, label && label[0] ? label : "Edit Script Property");
    b8 any_ok = false;
    const yname overrides_prop = yname_hash("overrides");
    for (u32 i = 0; i < context->selection.count; ++i) {
        const ENTITY_HANDLE e = context->selection.entities[i];
        const SCRIPT_COMP* cur = yworld_get(context->tree->world, e, context->tree->script);
        if (!cur) continue;
        SCRIPT_COMP copy = *cur;
        if (!script_override_set(&copy, prop_name, type, value, value_size)) continue;
        scene_undo_property_set(context->undo, e, context->tree->script, overrides_prop, &copy.overrides);
        any_ok = true;
    }
    if (!in_group) yundo_group_end(context->journal);
    return any_ok;
}

b8 editor_scripts_override_reset(EDITOR* editor, yname prop_name, const char* label) {
    if (!editor || !editor->edit.tree || !editor->edit.undo || !editor->edit.journal) return false;
    EDIT_CONTEXT* context = &editor->edit;
    if (context->selection.count == 0u || prop_name == YNAME_NONE) return false;
    char group_label[128];
    snprintf(group_label, sizeof(group_label), "Reset %.110s", (label && label[0]) ? label : "Script Property");
    yundo_group_begin(context->journal, group_label);
    b8 any_ok = false;
    const yname overrides_prop = yname_hash("overrides");
    for (u32 i = 0; i < context->selection.count; ++i) {
        const ENTITY_HANDLE e = context->selection.entities[i];
        const SCRIPT_COMP* cur = yworld_get(context->tree->world, e, context->tree->script);
        if (!cur) continue;
        SCRIPT_COMP copy = *cur;
        if (!script_override_remove(&copy, prop_name)) continue;
        scene_undo_property_set(context->undo, e, context->tree->script, overrides_prop, &copy.overrides);
        any_ok = true;
    }
    yundo_group_end(context->journal);
    return any_ok;
}
//END Override read/write (undoable)

//START Inspector UI
static void draw_text_override(EDITOR* editor, const YPROPERTY_DESC* prop, yname prop_name, const char* current_text, b8 is_mixed, b8 readonly) {
    EDITOR_SCRIPTS* scripts = &editor->scripts;
    const UI_THEME* theme = ui_theme_get();
    const UI_ID id = ui_id_from_label("##text");
    const b8 editing_this = scripts->text_active && scripts->text_id == id && scripts->text_prop == prop_name;

    char display[SCRIPT_PROPERTY_STR_MAX];
    if (editing_this) {
        scripts->text_seen = true;
    } else {
        string_ncopy(display, is_mixed ? "" : (current_text ? current_text : ""), sizeof(display) - 1u);
        display[sizeof(display) - 1u] = 0;
    }

    char* buf = editing_this ? scripts->text_buf : display;
    const u32 res = ui_text_input("##text", buf, sizeof(scripts->text_buf));
    UI_BOX* box = ui_last_box();
    if (box) {
        box->size[UI_AXIS_X] = UI_GROW(1);
        if (readonly) box->flags |= UI_BOX_FLAG_DISABLED | UI_BOX_FLAG_READ_ONLY;
    }
    ui_accessible_name(prop_display_label(prop));
    if (is_mixed && !editing_this) ui_label("—")->style.text_color = theme->text_muted;
    if (readonly) return;

    const b8 has_focus = box && ui_focus_get() == box->id;
    if (!editing_this && has_focus) {
        scripts->text_active = true;
        scripts->text_seen = true;
        scripts->text_id = id;
        scripts->text_prop = prop_name;
        scripts->text_dirty = (res & UI_TEXT_INPUT_CHANGED) != 0;
        string_ncopy(scripts->text_buf, buf, sizeof(scripts->text_buf) - 1u);
        scripts->text_buf[sizeof(scripts->text_buf) - 1u] = 0;
        return;
    }
    if (!editing_this) return;

    if (res & UI_TEXT_INPUT_CHANGED) scripts->text_dirty = true;
    b8 escaped = false;
    u32 kcount = 0;
    const UI_KEY_EVENT* keys = ui_key_events_get(&kcount);
    for (u32 k = 0; k < kcount; ++k) {
        if (keys[k].type == UI_KEY_EVENT_KEY && keys[k].key == UI_KEY_ESCAPE) escaped = true;
    }
    if (escaped) {
        text_forget(scripts);
    } else if ((res & UI_TEXT_INPUT_SUBMITTED) || !has_focus) {
        if (scripts->text_dirty) {
            const char* label = prop_display_label(prop);
            if (prop->type == YPROPERTY_TYPE_STRING) {
                const u32 len = (u32)strlen(scripts->text_buf);
                (void)editor_scripts_override_set(editor, prop_name, YPROPERTY_TYPE_STRING, scripts->text_buf, len + 1u, label, false);
            } else if (prop->type == YPROPERTY_TYPE_YNAME) {
                const yname name = scripts->text_buf[0] ? yname_create(scripts->text_buf) : YNAME_NONE;
                (void)editor_scripts_override_set(editor, prop_name, YPROPERTY_TYPE_YNAME, &name, sizeof(yname), label, false);
            } else if (prop->type == YPROPERTY_TYPE_I64) {
                char* end = 0;
                const i64 val = (i64)strtoll(scripts->text_buf, &end, 10);
                if (end && end != scripts->text_buf) (void)editor_scripts_override_set(editor, prop_name, YPROPERTY_TYPE_I64, &val, sizeof(i64), label, false);
            } else if (prop->type == YPROPERTY_TYPE_U64) {
                char* end = 0;
                const u64 val = (u64)strtoull(scripts->text_buf, &end, 10);
                if (end && end != scripts->text_buf) (void)editor_scripts_override_set(editor, prop_name, YPROPERTY_TYPE_U64, &val, sizeof(u64), label, false);
            }
        }
        text_forget(scripts);
    }
}

static void draw_script_property_field(EDITOR* editor, const YPROPERTY_DESC* prop, yname prop_name, const void* first_val, b8 is_mixed, b8 readonly) {
    EDIT_CONTEXT* context = &editor->edit;
    const UI_THEME* theme = ui_theme_get();
    const char* label = prop_display_label(prop);

    switch (prop->type) {
        case YPROPERTY_TYPE_BOOL: {
            b8 val = *(const b8*)first_val;
            const b8 changed = ui_checkbox(is_mixed ? "—##chk" : "##chk", &val);
            UI_BOX* box = ui_last_box();
            if (box && readonly) box->flags |= UI_BOX_FLAG_DISABLED;
            ui_accessible_name(label);
            if (!readonly && changed) (void)editor_scripts_override_set(editor, prop_name, YPROPERTY_TYPE_BOOL, &val, sizeof(b8), label, false);
        } break;

        case YPROPERTY_TYPE_I32: {
            i32 val = *(const i32*)first_val;
            i32 lo = 0, hi = 0;
            prop_limits_i32(prop, false, &lo, &hi);
            const b8 changed = ui_number_input_i32("##i32", &val, lo, hi);
            UI_BOX* box = ui_last_box();
            if (box && readonly) box->flags |= UI_BOX_FLAG_DISABLED;
            ui_accessible_name(label);
            if (is_mixed) ui_label("—")->style.text_color = theme->text_muted;
            if (!readonly && box) {
                const b8 in_group = edit_drag_continue(context, box, label);
                if (changed) (void)editor_scripts_override_set(editor, prop_name, YPROPERTY_TYPE_I32, &val, sizeof(i32), label, in_group);
                edit_drag_commit(context, box);
            }
        } break;

        case YPROPERTY_TYPE_U32: {
            const u32 raw = *(const u32*)first_val;
            i32 val = raw > 2147483647u ? 2147483647 : (i32)raw;
            i32 lo = 0, hi = 0;
            prop_limits_i32(prop, true, &lo, &hi);
            const b8 changed = ui_number_input_i32("##u32", &val, lo, hi);
            UI_BOX* box = ui_last_box();
            if (box && readonly) box->flags |= UI_BOX_FLAG_DISABLED;
            ui_accessible_name(label);
            if (is_mixed) ui_label("—")->style.text_color = theme->text_muted;
            if (!readonly && box) {
                const b8 in_group = edit_drag_continue(context, box, label);
                if (changed) {
                    const u32 out = val < 0 ? 0u : (u32)val;
                    (void)editor_scripts_override_set(editor, prop_name, YPROPERTY_TYPE_U32, &out, sizeof(u32), label, in_group);
                }
                edit_drag_commit(context, box);
            }
        } break;

        case YPROPERTY_TYPE_I64: {
            char buf[48];
            snprintf(buf, sizeof(buf), "%lld", (long long)*(const i64*)first_val);
            draw_text_override(editor, prop, prop_name, buf, is_mixed, readonly);
        } break;

        case YPROPERTY_TYPE_U64: {
            char buf[48];
            snprintf(buf, sizeof(buf), "%llu", (unsigned long long)*(const u64*)first_val);
            draw_text_override(editor, prop, prop_name, buf, is_mixed, readonly);
        } break;

        case YPROPERTY_TYPE_F32: {
            f32 val = *(const f32*)first_val;
            f32 lo = 0.0f, hi = 0.0f;
            prop_limits_f32(prop, &lo, &hi);
            const b8 changed = ui_number_input("##f32", &val, lo, hi, prop_step_f32(prop, 0.1f));
            UI_BOX* box = ui_last_box();
            if (box && readonly) box->flags |= UI_BOX_FLAG_DISABLED;
            ui_accessible_name(label);
            if (is_mixed) ui_label("—")->style.text_color = theme->text_muted;
            if (!readonly && box) {
                const b8 in_group = edit_drag_continue(context, box, label);
                if (changed) (void)editor_scripts_override_set(editor, prop_name, YPROPERTY_TYPE_F32, &val, sizeof(f32), label, in_group);
                edit_drag_commit(context, box);
            }
        } break;

        case YPROPERTY_TYPE_F64: {
            f32 val = (f32)*(const f64*)first_val;
            f32 lo = 0.0f, hi = 0.0f;
            prop_limits_f32(prop, &lo, &hi);
            const b8 changed = ui_number_input("##f64", &val, lo, hi, prop_step_f32(prop, 0.1f));
            UI_BOX* box = ui_last_box();
            if (box && readonly) box->flags |= UI_BOX_FLAG_DISABLED;
            ui_accessible_name(label);
            if (is_mixed) ui_label("—")->style.text_color = theme->text_muted;
            if (!readonly && box) {
                const b8 in_group = edit_drag_continue(context, box, label);
                if (changed) {
                    const f64 out = (f64)val;
                    (void)editor_scripts_override_set(editor, prop_name, YPROPERTY_TYPE_F64, &out, sizeof(f64), label, in_group);
                }
                edit_drag_commit(context, box);
            }
        } break;

        case YPROPERTY_TYPE_VEC2:
        case YPROPERTY_TYPE_VEC3:
        case YPROPERTY_TYPE_VEC4: {
            const u32 count = prop->type == YPROPERTY_TYPE_VEC2 ? 2u : (prop->type == YPROPERTY_TYPE_VEC3 ? 3u : 4u);
            f32 vals[4] = {0};
            memcpy(vals, first_val, (size_t)count * sizeof(f32));
            f32 lo = 0.0f, hi = 0.0f;
            prop_limits_f32(prop, &lo, &hi);
            const f32 step = prop_step_f32(prop, 0.1f);
            UI_BOX* row = ui_row_begin("##vec");
            row->size[UI_AXIS_X] = UI_GROW(1);
            row->layout.gap = editor_sizes()->gap_small;
            for (u32 a = 0; a < count; ++a) {
                ui_push_id_u64(a);
                const b8 changed = ui_number_input("##axis", &vals[a], lo, hi, step);
                UI_BOX* box = ui_last_box();
                if (box) {
                    box->size[UI_AXIS_X] = UI_GROW(1);
                    if (readonly) box->flags |= UI_BOX_FLAG_DISABLED;
                    if (!readonly) {
                        const b8 in_group = edit_drag_continue(context, box, label);
                        if (changed) (void)editor_scripts_override_set(editor, prop_name, prop->type, vals, count * (u32)sizeof(f32), label, in_group);
                        edit_drag_commit(context, box);
                    }
                }
                ui_pop_id();
            }
            ui_row_end();
        } break;

        case YPROPERTY_TYPE_QUAT: {
            Vector3 deg = editor_quat_to_euler_deg(*(const Quaternion*)first_val);
            const f32 step = prop_step_f32(prop, 1.0f);
            UI_BOX* row = ui_row_begin("##quat");
            row->size[UI_AXIS_X] = UI_GROW(1);
            row->layout.gap = editor_sizes()->gap_small;
            for (u32 a = 0; a < 3u; ++a) {
                ui_push_id_u64(a);
                const b8 changed = ui_number_input("##deg", &deg.elements[a], -36000.0f, 36000.0f, step);
                UI_BOX* box = ui_last_box();
                if (box) {
                    box->size[UI_AXIS_X] = UI_GROW(1);
                    if (readonly) box->flags |= UI_BOX_FLAG_DISABLED;
                    if (!readonly) {
                        const b8 in_group = edit_drag_continue(context, box, label);
                        if (changed) {
                            const Quaternion out_q = editor_euler_deg_to_quat(deg);
                            (void)editor_scripts_override_set(editor, prop_name, YPROPERTY_TYPE_QUAT, &out_q, sizeof(Quaternion), label, in_group);
                        }
                        edit_drag_commit(context, box);
                    }
                }
                ui_pop_id();
            }
            ui_row_end();
        } break;

        case YPROPERTY_TYPE_COLOR: {
            f32 rgba[4] = {0};
            memcpy(rgba, first_val, sizeof(rgba));
            const Color col = *(const Color*)rgba;
            UI_BOX* row = ui_row_begin("##color");
            row->size[UI_AXIS_X] = UI_GROW(1);
            row->layout.gap = editor_sizes()->gap_small;
            row->layout.cross_align = UI_ALIGN_CENTER;
            (void)editor_swatch("##swatch", label, col);
            for (u32 a = 0; a < 4u; ++a) {
                ui_push_id_u64(a);
                const b8 changed = ui_number_input("##c", &rgba[a], 0.0f, 1.0f, 0.01f);
                UI_BOX* box = ui_last_box();
                if (box) {
                    box->size[UI_AXIS_X] = UI_GROW(1);
                    if (readonly) box->flags |= UI_BOX_FLAG_DISABLED;
                    if (!readonly) {
                        const b8 in_group = edit_drag_continue(context, box, label);
                        if (changed) (void)editor_scripts_override_set(editor, prop_name, YPROPERTY_TYPE_COLOR, rgba, sizeof(rgba), label, in_group);
                        edit_drag_commit(context, box);
                    }
                }
                ui_pop_id();
            }
            ui_row_end();
        } break;

        case YPROPERTY_TYPE_STRING:
            draw_text_override(editor, prop, prop_name, (const char*)first_val, is_mixed, readonly);
            break;

        case YPROPERTY_TYPE_YNAME: {
            const yname n = *(const yname*)first_val;
            draw_text_override(editor, prop, prop_name, n != YNAME_NONE ? yname_string(n) : "", is_mixed, readonly);
        } break;

        case YPROPERTY_TYPE_ASSET_ID: {
            ASSET_ID id = *(const ASSET_ID*)first_val;
            const ASSET_SLOT slot = {.key = "##asset", .label = label, .type = (E_ASSET_TYPE)prop->asset_type, .none = "(None)", .is_mixed = is_mixed, .is_readonly = readonly};
            if (edit_asset_field_build(context, &slot, &id)) {
                (void)editor_scripts_override_set(editor, prop_name, YPROPERTY_TYPE_ASSET_ID, &id, sizeof(ASSET_ID), label, false);
            }
        } break;

        case YPROPERTY_TYPE_ENTITY_HANDLE: {
            const ENTITY_HANDLE cur = *(const ENTITY_HANDLE*)first_val;
            YWORLD* world = context->tree->world;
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
                    edit_entity_name(context->tree, q.entities[i], text, 96);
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
            if (box && readonly) box->flags |= UI_BOX_FLAG_DISABLED;
            ui_accessible_name(label);
            if (!readonly && changed && selected >= 0 && (u32)selected < count) {
                (void)editor_scripts_override_set(editor, prop_name, YPROPERTY_TYPE_ENTITY_HANDLE, &handles[selected], sizeof(ENTITY_HANDLE), label, false);
            }
        } break;

        case YPROPERTY_TYPE_ENUM: {
            if (!prop->value_count || !prop->values) break;
            const char** items = ui_frame_allocate(sizeof(const char*) * prop->value_count);
            if (!items) break;
            const i64 cur = yproperty_number_get(prop, first_val);
            i32 selected = 0;
            for (u32 i = 0; i < prop->value_count; ++i) {
                items[i] = (prop->values[i].label && prop->values[i].label[0]) ? prop->values[i].label : prop->values[i].name;
                if (prop->values[i].value == cur) selected = (i32)i;
            }
            if (is_mixed) selected = -1;
            const b8 changed = ui_combo("##enum", &selected, items, prop->value_count);
            UI_BOX* box = ui_last_box();
            if (box && readonly) box->flags |= UI_BOX_FLAG_DISABLED;
            ui_accessible_name(label);
            if (!readonly && changed && selected >= 0 && (u32)selected < prop->value_count) {
                const i64 v = prop->values[selected].value;
                u8 raw[8] = {0};
                if (prop->size == 1) *(i8*)raw = (i8)v;
                else if (prop->size == 2) *(i16*)raw = (i16)v;
                else if (prop->size == 4) *(i32*)raw = (i32)v;
                else if (prop->size == 8) *(i64*)raw = v;
                (void)editor_scripts_override_set(editor, prop_name, YPROPERTY_TYPE_ENUM, raw, prop->size, label, false);
            }
        } break;

        case YPROPERTY_TYPE_FLAGS: {
            if (!prop->value_count || !prop->values) break;
            const i64 cur = yproperty_number_get(prop, first_val);
            UI_BOX* col = ui_column_begin("##flags");
            col->size[UI_AXIS_X] = UI_GROW(1);
            col->layout.gap = editor_sizes()->gap_small * 0.5f;
            for (u32 i = 0; i < prop->value_count; ++i) {
                const i64 bit = prop->values[i].value;
                b8 set = (cur & bit) != 0;
                const char* flabel = (prop->values[i].label && prop->values[i].label[0]) ? prop->values[i].label : prop->values[i].name;
                ui_push_id_u64(i);
                const b8 changed = ui_checkbox(flabel, &set);
                UI_BOX* box = ui_last_box();
                if (box && readonly) box->flags |= UI_BOX_FLAG_DISABLED;
                if (!readonly && changed) {
                    const i64 next = set ? (cur | bit) : (cur & ~bit);
                    u8 raw[8] = {0};
                    if (prop->size == 1) *(i8*)raw = (i8)next;
                    else if (prop->size == 2) *(i16*)raw = (i16)next;
                    else if (prop->size == 4) *(i32*)raw = (i32)next;
                    else if (prop->size == 8) *(i64*)raw = next;
                    (void)editor_scripts_override_set(editor, prop_name, YPROPERTY_TYPE_FLAGS, raw, prop->size, label, false);
                }
                ui_pop_id();
            }
            ui_column_end();
        } break;

        default:
            editor_muted(ui_label("(Unsupported type)"));
            break;
    }
}

void editor_scripts_inspector_build(EDITOR* editor) {
    if (!editor || !editor->edit.tree || editor->edit.selection.count == 0u) return;
    EDIT_CONTEXT* context = &editor->edit;
    EDITOR_SCRIPTS* scripts = &editor->scripts;
    scripts->text_seen = false;

    const SCRIPT_COMP* first = yworld_get(context->tree->world, context->selection.entities[0], context->tree->script);
    if (!first) {
        text_forget(scripts);
        return;
    }
    const ASSET_ID script_asset = first->script_asset;
    for (u32 i = 1; i < context->selection.count; ++i) {
        const SCRIPT_COMP* other = yworld_get(context->tree->world, context->selection.entities[i], context->tree->script);
        if (!other || !asset_id_equal(other->script_asset, script_asset)) {
            editor_muted(ui_label("Multiple scripts selected."));
            text_forget(scripts);
            return;
        }
    }

    if (!asset_id_is_valid(script_asset)) {
        editor_muted(ui_label("Attach a .yscript or .wasm asset to edit its properties."));
        text_forget(scripts);
        return;
    }

    ASSET_REGISTRY* registry = resource_system_registry();
    ASSET_INFO info = {0};
    const b8 has_info = registry && asset_registry_get(registry, script_asset, &info) && info.path && info.path[0];
    if (has_info && ends_with_ci(info.path, ".yscript")) {
        const b8 has_text = editor_text_editor_is_supported();
        const b8 has_graph = yscript_graph_is_available();
        if (has_text || has_graph) {
            UI_BOX* btn_row = ui_row_begin("##script_btns");
            btn_row->size[UI_AXIS_X] = UI_GROW(1);
            btn_row->layout.gap = editor_sizes()->gap_small;
            if (has_text && ui_button_key("edit_script", UI_ICON_EXTERNAL_LINK " Edit Script")) editor_text_open(editor, info.path, 0);
            if (has_graph && ui_button_key("open_script_graph", UI_ICON_GIT_BRANCH " Open Graph")) panel_script_graph_open_path(editor, info.path);
            ui_row_end();
        }
    }

    const YSTRUCT_DESC* schema = editor_scripts_schema(editor, script_asset);
    const char* err = scripts->host ? script_host_error(scripts->host, script_asset) : "";
    if (!schema) {
        UI_BOX* msg = ui_paragraph((err && err[0]) ? err : "Script could not be loaded.");
        msg->style.text_color = ui_theme_get()->accent;
        text_forget(scripts);
        return;
    }
    if (err && err[0]) {
        UI_BOX* warn = ui_paragraph("Reload failed — showing previous schema. See Console.");
        warn->style.text_color = ui_theme_get()->accent;
    }
    if (schema->property_count == 0u) {
        editor_muted(ui_label("No reflected properties."));
        text_forget(scripts);
        return;
    }

    ui_separator("Script Properties");
    editor_form_begin("##script_props");
    const b8 is_pane_readonly = !context->undo;
    for (u32 i = 0; i < schema->property_count; ++i) {
        const YPROPERTY_DESC* prop = &schema->properties[i];
        if (!prop->name || !(prop->flags & YPROP_INSPECT) || prop->size == 0) continue;

        u8* first_buf = ui_frame_allocate(prop->size);
        u8* other_buf = ui_frame_allocate(prop->size);
        if (!first_buf || !other_buf) continue;

        b8 any_overridden = false;
        b8 is_mixed = false;
        (void)editor_scripts_value_get(editor, context->selection.entities[0], schema, prop, first_buf, prop->size, &any_overridden);
        for (u32 s = 1; s < context->selection.count; ++s) {
            b8 ov = false;
            (void)editor_scripts_value_get(editor, context->selection.entities[s], schema, prop, other_buf, prop->size, &ov);
            if (ov) any_overridden = true;
            if (prop->type == YPROPERTY_TYPE_STRING) {
                if (strncmp((const char*)first_buf, (const char*)other_buf, prop->size) != 0) is_mixed = true;
            } else if (memcmp(first_buf, other_buf, prop->size) != 0) {
                is_mixed = true;
            }
        }

        const yname prop_name = yname_create(prop->name);
        const char* label = prop_display_label(prop);
        const b8 readonly = is_pane_readonly || (prop->flags & YPROP_READONLY) != 0;

        ui_push_id_str(prop->name);
        UI_BOX* name_box = ui_label(label);
        name_box->size[UI_AXIS_X] = UI_GROW(1);
        name_box->style.text_max_lines = 1;
        editor_property_name_style(name_box);
        if (any_overridden) name_box->style.text_color = ui_theme_get()->accent;
        if (prop->tooltip && prop->tooltip[0]) ui_tooltip(prop->tooltip);

        draw_script_property_field(editor, prop, prop_name, first_buf, is_mixed, readonly);

        if (editor_default_button(any_overridden && !readonly, "##reset")) {
            (void)editor_scripts_override_reset(editor, prop_name, label);
        }
        ui_pop_id();
    }
    ui_grid_end();

    if (scripts->text_active && !scripts->text_seen) text_forget(scripts);
}
//END Inspector UI

//START Creating .yscript files
b8 editor_scripts_file_new(EDITOR* editor, const char* folder, char out_path[VFS_PATH_MAX]) {
    if (!editor || !folder || !out_path) return false;
    static const char starter[] =
        "var speed: float = 1.0;\n"
        "\n"
        "func on_update(dt: float) {\n"
        "    yhost_translate(self, Vector3(speed * dt, 0.0, 0.0));\n"
        "}\n";
    for (u32 number = 1; number < 1000; ++number) {
        char name[48];
        snprintf(name, sizeof(name), number == 1 ? "new_script.yscript" : "new_script_%u.yscript", number);
        if (!editor_assets_path_join(folder, name, out_path)) return false;
        if (!filesystem_exists(out_path)) break;
    }
    if (filesystem_exists(out_path) || !filesystem_write_file(out_path, starter, sizeof(starter) - 1u)) {
        ui_toast(UI_TOAST_ERROR, "The script can't be written there. The console may say why.", 8.0f);
        return false;
    }
    (void)asset_id_ensure(out_path, 0);
    if (resource_system_registry()) asset_registry_scan(resource_system_registry(), false, 0);
    return true;
}
//END Creating .yscript files
#endif  // YUI_YWMAA
