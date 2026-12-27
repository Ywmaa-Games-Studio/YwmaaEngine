#include "panel_asset_inspector.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <assets/asset_files.h>
#include <assets/asset_import.h>
#include <core/ymemory.h>
#include <core/ystring.h>
#include <data_structures/darray.h>
#include <io/filesystem.h>
#include <systems/resource_system.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

#define PARTS_MAX 200  // built at once
#define NO_CHOICE (-1.0)

//START State
static void paths_free(char** paths) {
    for (u32 i = 0; paths && i < darray_length(paths); ++i) string_free(paths[i]);
    if (paths) darray_destroy(paths);
}

static void shown_free(PANEL_ASSET_INSPECTOR_STATE* state) {
    if (state->import) ytext_destroy(state->import);
    for (u32 i = 0; state->parts && i < darray_length(state->parts); ++i) string_free(state->parts[i].key);
    if (state->parts) darray_destroy(state->parts);
    paths_free(state->users);
    paths_free(state->uses);
    state->import = 0;
    state->parts = 0;
    state->users = state->uses = 0;
    state->is_known = state->has_pc = state->has_quest = false;
    state->path[0] = 0;
}

static void edit_remove(PANEL_ASSET_INSPECTOR_STATE* state, u32 index) {
    ASSET_EDIT edit;
    darray_pop_at(state->edits, index, &edit);
    string_free(edit.key);
    if (edit.events) darray_destroy(edit.events);
}

void panel_asset_inspector_init(PANEL_ASSET_INSPECTOR_STATE* state) {
    *state = (PANEL_ASSET_INSPECTOR_STATE){.edits = darray_create(ASSET_EDIT), .choices = darray_create(ASSET_CHOICES), .shows_parts = false, .shows_users = true, .shows_animations = true};
}

void panel_asset_inspector_reset(PANEL_ASSET_INSPECTOR_STATE* state) {
    shown_free(state);
    while (darray_length(state->edits)) edit_remove(state, (u32)darray_length(state->edits) - 1);
    state->waits_for = ASSET_ID_NONE;
}

void panel_asset_inspector_destroy(PANEL_ASSET_INSPECTOR_STATE* state) {
    if (!state->edits) return;
    panel_asset_inspector_reset(state);
    darray_destroy(state->edits);
    for (u32 i = 0; i < darray_length(state->choices); ++i) {
        darray_destroy(state->choices[i].names);
        darray_destroy(state->choices[i].ids);
    }
    darray_destroy(state->choices);
    *state = (PANEL_ASSET_INSPECTOR_STATE){0};
}

static void user_add(const char* user_path, const char* path, void* user) {
    (void)path;
    PANEL_ASSET_INSPECTOR_STATE* state = user;
    for (u32 i = 0; i < darray_length(state->users); ++i) if (strcmp(state->users[i], user_path) == 0) return;
    char* copy = string_duplicate(user_path);
    darray_push(state->users, copy);
}

static void footprints_read(PANEL_ASSET_INSPECTOR_STATE* state) {
    ASSET_REGISTRY* registry = resource_system_registry();
    state->has_pc = asset_registry_footprint_for(registry, state->id, ASSET_TARGET_PC, &state->pc);
    state->has_quest = asset_registry_footprint_for(registry, state->id, ASSET_TARGET_QUEST, &state->quest);
}

void panel_asset_inspector_refresh(EDITOR* editor) {
    PANEL_ASSET_INSPECTOR_STATE* state = &editor->asset_inspector;
    ASSET_REGISTRY* registry = resource_system_registry();
    const char* path = editor_assets_shown_get(editor);
    if (!registry || !path) {
        if (state->path[0]) shown_free(state);
        return;
    }
    const u64 revision = asset_registry_revision_get(registry);
    const E_ASSET_IMPORT import_state = state->is_known ? asset_system_import_state(state->id) : ASSET_IMPORT_NONE;
    if (strcmp(path, state->path) == 0 && state->revision == revision && state->import_state == (u32)import_state) return;
    shown_free(state);
    snprintf(state->path, sizeof(state->path), "%s", path);
    state->revision = revision;
    state->type = editor_assets_type(path);
    state->parts = darray_create(ASSET_PART);
    state->users = darray_create(char*);
    state->uses = darray_create(char*);
    i64 modified;
    if (!filesystem_file_info(path, &state->file_size, &modified)) state->file_size = 0;
    ASSET_INFO info;
    if (!asset_registry_find(registry, path, "", &info)) return;
    state->is_known = true;
    state->id = info.id;
    state->import_state = (u32)asset_system_import_state(info.id);
    for (u32 i = 0; i < info.dependency_count; ++i) {
        ASSET_INFO used;
        const b8 is_there = asset_registry_get(registry, info.dependencies[i], &used);
        char* copy = string_duplicate(is_there ? used.path : "");
        darray_push(state->uses, copy);
    }
    asset_files_users(registry, (const char* const*)&path, 1, user_add, state);
    char import_path[VFS_PATH_MAX];
    if (asset_file_type(path)->importer && asset_import_path(path, import_path) && filesystem_exists(import_path)) state->import = ytext_load(import_path, false);
    const u32 count = state->type == ASSET_TYPE_MODEL ? asset_registry_count(registry) : 0;
    for (u32 i = 0; i < count; ++i) {
        ASSET_INFO part;
        if (!asset_registry_at(registry, i, &part) || !part.key[0] || !asset_id_equal(part.file_id, state->id)) continue;
        ASSET_PART copy = {.key = string_duplicate(part.key), .id = part.id, .type = part.type};
        darray_push(state->parts, copy);
    }
    footprints_read(state);
    // A new file isn't cooked before something loads it, but its size should be known when somebody asks for it.
    const b8 is_cooked = state->type == ASSET_TYPE_MODEL || state->type == ASSET_TYPE_TEXTURE;
    if (is_cooked && !state->has_pc && editor->assets.can_import && state->import_state == ASSET_IMPORT_NONE && asset_system_import(state->id, false)) {
        state->import_state = (u32)asset_system_import_state(state->id);
    }
}
//END State

//START Edits
static i32 edit_find(const PANEL_ASSET_INSPECTOR_STATE* state, const char* key, E_ASSET_EDIT kind) {
    for (u32 i = 0; i < darray_length(state->edits); ++i) {
        const ASSET_EDIT* edit = &state->edits[i];
        if (edit->kind == kind && asset_id_equal(edit->asset, state->id) && strcmp(edit->key, key) == 0) return (i32)i;
    }
    return -1;
}

static const ASSET_SETTING* setting_find(const PANEL_ASSET_INSPECTOR_STATE* state, const char* key) {
    u32 count;
    const ASSET_SETTING* settings = asset_import_settings(state->type, &count);
    for (u32 i = 0; i < count; ++i) if (strcmp(settings[i].key, key) == 0) return &settings[i];
    return 0;
}

// What the file says. A choice without a line is made by the importer, which can know more than the default.
static f64 setting_read(PANEL_ASSET_INSPECTOR_STATE* state, const ASSET_SETTING* setting, b8* out_is_there) {
    const YTEXT_SECTION* section = state->import ? ytext_section(state->import, "settings") : 0;
    const YTEXT_TABLE* table = section ? &section->values : 0;
    *out_is_there = table && ytext_get(table, setting->key);
    if (setting->type == ASSET_SETTING_BOOL) return ytext_get_b8(table, setting->key, setting->default_value != 0.0);
    if (setting->type == ASSET_SETTING_NUMBER) return ytext_get_f64(table, setting->key, setting->default_value);
    const char* chosen = ytext_get_string(table, setting->key, "");
    for (u32 i = 0; setting->choices[i]; ++i) if (strcmp(setting->choices[i], chosen) == 0) return i;
    return NO_CHOICE;
}

static f64 setting_default(const ASSET_SETTING* setting) {
    return setting->type == ASSET_SETTING_CHOICE ? NO_CHOICE : setting->default_value;
}

f64 panel_asset_inspector_setting_get(PANEL_ASSET_INSPECTOR_STATE* state, const char* key) {
    const ASSET_SETTING* setting = setting_find(state, key);
    if (!setting) return 0.0;
    const i32 index = edit_find(state, key, ASSET_EDIT_SETTING);
    if (index >= 0) return state->edits[index].is_default ? setting_default(setting) : state->edits[index].number;
    b8 is_there;
    return setting_read(state, setting, &is_there);
}

static ASSET_EDIT* edit_begin(PANEL_ASSET_INSPECTOR_STATE* state, const char* key, E_ASSET_EDIT kind) {
    const i32 index = edit_find(state, key, kind);
    if (index >= 0) return &state->edits[index];
    ASSET_EDIT edit = {.asset = state->id, .key = string_duplicate(key), .kind = kind};
    darray_push(state->edits, edit);
    return &state->edits[darray_length(state->edits) - 1];
}

void panel_asset_inspector_setting_set(PANEL_ASSET_INSPECTOR_STATE* state, const char* key, f64 number) {
    const ASSET_SETTING* setting = setting_find(state, key);
    if (!setting) return;
    b8 is_there;
    if (setting_read(state, setting, &is_there) == number) {
        // As it was: nothing is left to write.
        const i32 index = edit_find(state, key, ASSET_EDIT_SETTING);
        if (index >= 0) edit_remove(state, (u32)index);
        return;
    }
    ASSET_EDIT* edit = edit_begin(state, key, ASSET_EDIT_SETTING);
    edit->number = number;
    edit->is_default = number == setting_default(setting);
}

// What the file says, also if only a path is written there.
static ASSET_ID material_read(PANEL_ASSET_INSPECTOR_STATE* state, const char* part, b8* out_is_there) {
    YTEXT_ASSET asset;
    *out_is_there = state->import && asset_import_material_get(state->import, part, &asset);
    if (!*out_is_there) return ASSET_ID_NONE;
    ASSET_INFO info;
    if (asset_id_is_valid(asset.id) || !asset_registry_find(resource_system_registry(), asset.path, "", &info)) return asset.id;
    return info.id;
}

static ASSET_ID material_get(PANEL_ASSET_INSPECTOR_STATE* state, const char* part) {
    const i32 index = edit_find(state, part, ASSET_EDIT_MATERIAL);
    b8 is_there;
    return index >= 0 ? state->edits[index].material : material_read(state, part, &is_there);
}

void panel_asset_inspector_material_set(PANEL_ASSET_INSPECTOR_STATE* state, const char* part, ASSET_ID material) {
    b8 is_there;
    const ASSET_ID now = material_read(state, part, &is_there);
    if (is_there == asset_id_is_valid(material) && asset_id_equal(now, material)) {
        const i32 index = edit_find(state, part, ASSET_EDIT_MATERIAL);
        if (index >= 0) edit_remove(state, (u32)index);
        return;
    }
    ASSET_EDIT* edit = edit_begin(state, part, ASSET_EDIT_MATERIAL);
    edit->material = material;
    edit->is_default = !asset_id_is_valid(material);
}

u32 panel_asset_inspector_events_get(PANEL_ASSET_INSPECTOR_STATE* state, const char* part, ANIMATION_EVENT out_events[ASSET_EVENTS_MAX]) {
    const i32 index = edit_find(state, part, ASSET_EDIT_EVENTS);
    if (index < 0) return asset_import_events_get(state->import, part, out_events);
    const u32 count = (u32)darray_length(state->edits[index].events);
    memcpy(out_events, state->edits[index].events, sizeof(ANIMATION_EVENT) * count);
    return count;
}

static b8 events_same(const ANIMATION_EVENT* a, const ANIMATION_EVENT* b, u32 count) {
    for (u32 i = 0; i < count; ++i) if (a[i].time != b[i].time || a[i].volume != b[i].volume || !asset_id_equal(a[i].sound, b[i].sound) || strcmp(a[i].name, b[i].name) != 0) return false;
    return true;
}

void panel_asset_inspector_events_set(PANEL_ASSET_INSPECTOR_STATE* state, const char* part, const ANIMATION_EVENT* events, u32 count) {
    ANIMATION_EVENT now[ASSET_EVENTS_MAX];
    if (count > ASSET_EVENTS_MAX) return;
    if (asset_import_events_get(state->import, part, now) == count && events_same(now, events, count)) {
        const i32 index = edit_find(state, part, ASSET_EDIT_EVENTS);
        if (index >= 0) edit_remove(state, (u32)index);
        return;
    }
    ASSET_EDIT* edit = edit_begin(state, part, ASSET_EDIT_EVENTS);
    if (!edit->events) edit->events = darray_create(ANIMATION_EVENT);
    darray_clear(edit->events);
    for (u32 i = 0; i < count; ++i) darray_push(edit->events, events[i]);
}

b8 panel_asset_inspector_is_changed(const PANEL_ASSET_INSPECTOR_STATE* state) {
    for (u32 i = 0; i < darray_length(state->edits); ++i) if (asset_id_equal(state->edits[i].asset, state->id)) return true;
    return false;
}

void panel_asset_inspector_revert(PANEL_ASSET_INSPECTOR_STATE* state) {
    for (u32 i = (u32)darray_length(state->edits); i-- > 0;) if (asset_id_equal(state->edits[i].asset, state->id)) edit_remove(state, i);
}

static const char* asset_path_get(ASSET_ID id, void* user) {
    (void)user;
    ASSET_INFO info;
    return asset_registry_get(resource_system_registry(), id, &info) ? info.path : "";
}

static b8 edit_write(YTEXT* text, const PANEL_ASSET_INSPECTOR_STATE* state, const ASSET_EDIT* edit) {
    if (edit->kind == ASSET_EDIT_EVENTS) return asset_import_events_set(text, edit->key, edit->events, (u32)darray_length(edit->events), asset_path_get, 0);
    YTEXT_SECTION* section = ytext_section_ensure(text, edit->kind == ASSET_EDIT_MATERIAL ? "sub_asset_overrides" : "settings");
    char key[512];
    if (snprintf(key, sizeof(key), "%s%s", edit->key, edit->kind == ASSET_EDIT_MATERIAL ? ASSET_OVERRIDE_MATERIAL : "") >= (int)sizeof(key)) return false;
    if (edit->is_default) {
        ytext_remove(&section->values, key);
        if (!section->values.count) ytext_section_remove(text, section);
        return true;
    }
    if (edit->kind == ASSET_EDIT_MATERIAL) {
        ASSET_INFO info;
        if (!asset_registry_get(resource_system_registry(), edit->material, &info)) return false;
        ytext_set_asset(text, &section->values, key, edit->material, info.path);
        return true;
    }
    const ASSET_SETTING* setting = setting_find(state, edit->key);
    if (!setting) return false;
    if (setting->type == ASSET_SETTING_BOOL) ytext_set_b8(text, &section->values, key, edit->number != 0.0);
    else if (setting->type == ASSET_SETTING_NUMBER) ytext_set_f32(text, &section->values, key, (f32)edit->number);
    else ytext_set_string(text, &section->values, key, setting->choices[(u32)edit->number]);
    return true;
}

b8 panel_asset_inspector_import(EDITOR* editor) {
    PANEL_ASSET_INSPECTOR_STATE* state = &editor->asset_inspector;
    if (!state->is_known) return false;
    if (panel_asset_inspector_is_changed(state)) {
        // On top of what is in the file now: a new version of a model can have got more parts since it was shown.
        char path[VFS_PATH_MAX];
        YTEXT* text = asset_import_path(state->path, path) ? ytext_load(path, false) : 0;
        b8 ok = text != 0, is_changed = false;
        for (u32 i = 0; ok && i < darray_length(state->edits); ++i) if (asset_id_equal(state->edits[i].asset, state->id)) ok = edit_write(text, state, &state->edits[i]);
        ok = ok && ytext_save(text, path, &is_changed);
        if (text) ytext_destroy(text);
        if (!ok) {
            ui_toast(UI_TOAST_ERROR, "The .import file can't be written. It is as it was, and the console may say why.", 10.0f);
            return false;
        }
        panel_asset_inspector_revert(state);
        asset_system_look(editor->assets.can_change);
        state->revision = 0;  // shows the file as it is now
    }
    if (!asset_system_import(state->id, true)) return false;
    state->waits_for = state->id;
    return true;
}
//END Edits

//START Slots
static const ASSET_CHOICES* choices_get(PANEL_ASSET_INSPECTOR_STATE* state, const ASSET_SLOT* slot) {
    ASSET_REGISTRY* registry = resource_system_registry();
    const u64 revision = registry ? asset_registry_revision_get(registry) : 0;
    ASSET_CHOICES* found = 0;
    for (u32 i = 0; i < darray_length(state->choices); ++i) {
        ASSET_CHOICES* choices = &state->choices[i];
        if (choices->type == slot->type && choices->has_box == slot->has_box && strcmp(choices->none, slot->none) == 0) found = choices;
    }
    if (found && found->revision == revision) return found;
    if (!found) {
        ASSET_CHOICES choices = {.type = slot->type, .has_box = slot->has_box, .none = slot->none, .names = darray_create(const char*), .ids = darray_create(ASSET_ID)};
        darray_push(state->choices, choices);
        found = &state->choices[darray_length(state->choices) - 1];
    }
    // The registry's texts stay as long as its revision does.
    found->revision = revision;
    darray_clear(found->names);
    darray_clear(found->ids);
    ASSET_ID id = ASSET_ID_NONE;
    darray_push(found->names, slot->none);
    darray_push(found->ids, id);
    if (slot->has_box) {
        const char* name = "(Builtin Box)";
        id = SCENE_BOX_MESH;
        darray_push(found->names, name);
        darray_push(found->ids, id);
    }
    const u32 count = registry ? asset_registry_count(registry) : 0;
    for (u32 i = 0; i < count; ++i) {
        ASSET_INFO info;
        // Files, not what is in them.
        if (!asset_registry_at(registry, i, &info) || info.key[0] || (slot->type != ASSET_TYPE_NONE && info.type != slot->type)) continue;
        darray_push(found->names, info.path);
        darray_push(found->ids, info.id);
    }
    return found;
}

b8 editor_asset_slot_build(EDITOR* editor, const ASSET_SLOT* slot, ASSET_ID* id) {
    const ASSET_CHOICES* choices = choices_get(&editor->asset_inspector, slot);
    const UI_THEME* theme = ui_theme_get();
    const u32 count = (u32)darray_length(choices->names);
    i32 selected = -1;
    for (u32 i = 0; !slot->is_mixed && i < count && selected < 0; ++i) if (asset_id_equal(choices->ids[i], *id)) selected = (i32)i;
    const b8 is_missing = selected < 0 && !slot->is_mixed;
    b8 is_changed = false;
    UI_BOX* row = ui_row_begin(slot->key);
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->layout.gap = 4.0f;
    row->layout.cross_align = UI_ALIGN_CENTER;
    if (ui_combo("##asset", &selected, choices->names, count) && selected >= 0 && selected < (i32)count) {
        *id = choices->ids[selected];
        is_changed = true;
    }
    UI_BOX* box = ui_last_box();
    if (box) {
        box->size[UI_AXIS_X] = UI_GROW(1);
        box->size[UI_AXIS_X].min = 60.0f;
        if (slot->is_readonly) box->flags |= UI_BOX_FLAG_DISABLED;
        ui_accessible_name(slot->label);
        if (is_missing) {
            box->style.border_color = theme->accent;
            box->style.border_width = 1.5f;
            ui_tooltip("The asset that was here is missing.");
        }
        ASSET_INFO info;
        if (!slot->is_readonly && ui_drop_target_is_over(box, EDITOR_DRAG_ASSET) && editor_assets_dragged_find(editor, slot->type, &info)) {
            box->style.border_color = theme->accent;
            box->style.border_width = 2.0f;
            if (entity_handle_is_valid(slot->shown_on)) editor_preview_material(editor, slot->shown_on, slot->shown_slot, info.id);
        }
        u64 dropped;
        if (!slot->is_readonly && ui_drop_target(box, EDITOR_DRAG_ASSET, &dropped)) {
            if (editor_assets_dragged_find(editor, slot->type, &info)) {
                *id = info.id;
                is_changed = true;
            } else {
                char text[96];
                snprintf(text, sizeof(text), "This is for an asset of another kind: %s.", asset_type_name(slot->type));
                ui_toast(UI_TOAST_INFO, text, 0.0f);
            }
        }
    }
    if (selected >= 0 && asset_id_is_valid(choices->ids[selected]) && !asset_id_equal(choices->ids[selected], SCENE_BOX_MESH)) {
        if (ui_button(UI_ICON_SEARCH "##slot_show")) panel_asset_browser_show(editor, choices->names[selected]);
        ui_tooltip("Show it in the Asset Browser");
        ui_accessible_name("Show it in the Asset Browser");
    }
    ui_row_end();
    return is_changed && !slot->is_readonly;
}
//END Slots

//START Building
static void muted(UI_BOX* box) {
    if (!box) return;
    box->style.text_color = ui_theme_get()->text_muted;
    box->style.font_size = 13.0f;
}

static void form_begin(const char* label) {
    static UI_SIZE columns[3];
    columns[0] = UI_FIT();
    columns[1] = UI_GROW(1);
    columns[1].min = 90.0f;
    columns[2] = UI_FIT();
    UI_BOX* form = ui_grid_begin(label, columns, 3);
    form->size[UI_AXIS_X] = UI_GROW(1);
    form->layout.cross_align = UI_ALIGN_CENTER;
}

static b8 default_button(b8 is_shown, const char* key) {
    if (!is_shown) {
        ui_box_make(key, 0);
        return false;
    }
    const b8 is_clicked = ui_button_key(key, UI_ICON_ROTATE_CCW);
    ui_tooltip("Back to the default");
    ui_accessible_name("Back to the default");
    return is_clicked;
}

static void settings_build(EDITOR* editor, b8 is_readonly) {
    PANEL_ASSET_INSPECTOR_STATE* state = &editor->asset_inspector;
    u32 count;
    const ASSET_SETTING* settings = asset_import_settings(state->type, &count);
    if (!count) return;
    ui_separator("Import Settings");
    form_begin("settings");
    for (u32 i = 0; i < count; ++i) {
        const ASSET_SETTING* setting = &settings[i];
        ui_push_id_str(setting->key);
        const f64 now = panel_asset_inspector_setting_get(state, setting->key);
        const b8 is_pending = edit_find(state, setting->key, ASSET_EDIT_SETTING) >= 0;
        UI_BOX* name = ui_label(setting->label);
        name->style.text_color = is_pending ? ui_theme_get()->accent : ui_theme_get()->text;
        ui_tooltip(setting->tooltip);
        f64 wanted = now;
        if (setting->type == ASSET_SETTING_BOOL) {
            b8 is_on = now != 0.0;
            ui_checkbox("##value", &is_on);
            wanted = is_on;
        } else if (setting->type == ASSET_SETTING_NUMBER) {
            f32 number = (f32)now;
            if (ui_number_input("##value", &number, 0.0001f, 100000.0f, 0.01f)) wanted = number;
        } else {
            const char* names[8] = {"Automatic"};
            char texts[7][32];
            u32 choice = 0;
            for (; setting->choices[choice] && choice < 7; ++choice) {
                snprintf(texts[choice], sizeof(texts[choice]), "%s", setting->choices[choice]);
                if (texts[choice][0] >= 'a' && texts[choice][0] <= 'z') texts[choice][0] = (char)(texts[choice][0] - 32);
                names[choice + 1] = texts[choice];
            }
            i32 selected = (i32)now + 1;
            if (ui_dropdown("##value", &selected, names, choice + 1)) wanted = selected - 1;
        }
        if (is_readonly && ui_last_box()) ui_last_box()->flags |= UI_BOX_FLAG_DISABLED;
        ui_accessible_name(setting->label);
        if (default_button(!is_readonly && now != setting_default(setting), "##default")) wanted = setting_default(setting);
        if (!is_readonly && wanted != now) panel_asset_inspector_setting_set(state, setting->key, wanted);
        ui_pop_id();
    }
    ui_grid_end();
}

static void materials_build(EDITOR* editor, b8 is_readonly) {
    PANEL_ASSET_INSPECTOR_STATE* state = &editor->asset_inspector;
    b8 has_any = false;
    for (u32 i = 0; i < darray_length(state->parts); ++i) {
        const ASSET_PART* part = &state->parts[i];
        if (part->type != ASSET_TYPE_MATERIAL) continue;
        if (!has_any) {
            ui_separator("Materials");
            form_begin("materials");
        }
        has_any = true;
        ui_push_id_str(part->key);
        UI_BOX* name = ui_label(part->key + 4);  // after "mat:"
        name->size[UI_AXIS_X] = UI_FIT();
        name->size[UI_AXIS_X].max = 130.0f;
        name->style.text_max_lines = 1;
        name->style.text_color = edit_find(state, part->key, ASSET_EDIT_MATERIAL) >= 0 ? ui_theme_get()->accent : ui_theme_get()->text;
        ui_tooltip(part->key + 4);
        ASSET_ID id = material_get(state, part->key);
        const b8 is_own = !asset_id_is_valid(id);
        b8 is_new = editor_asset_slot_build(editor, &(ASSET_SLOT){.key = "##slot", .label = part->key + 4, .type = ASSET_TYPE_MATERIAL, .none = "(From the Model)", .is_readonly = is_readonly}, &id);
        if (default_button(!is_readonly && !is_own, "##default")) {
            id = ASSET_ID_NONE;
            is_new = true;
        }
        if (is_new) panel_asset_inspector_material_set(state, part->key, id);
        ui_pop_id();
    }
    if (has_any) ui_grid_end();
}

// One event, in two lines: when and what, and its sound. True if it was changed.
static b8 event_build(EDITOR* editor, ANIMATION_EVENT* event, b8 is_readonly, b8* out_is_removed) {
    b8 is_changed = false;
    UI_BOX* row = ui_row_begin("##when");
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->layout.gap = 4.0f;
    row->layout.cross_align = UI_ALIGN_CENTER;
    is_changed |= ui_number_input("##time", &event->time, 0.0f, 10000.0f, 0.01f);
    if (is_readonly) ui_last_box()->flags |= UI_BOX_FLAG_DISABLED;
    ui_last_box()->size[UI_AXIS_X] = UI_FIXED(72.0f);
    ui_tooltip("When, in seconds from the beginning. The preview of an Animator shows the time");
    ui_accessible_name("Time in seconds");
    is_changed |= (ui_text_input("##name", event->name, sizeof(event->name)) & UI_TEXT_INPUT_CHANGED) != 0;
    if (is_readonly) ui_last_box()->flags |= UI_BOX_FLAG_DISABLED;
    ui_last_box()->size[UI_AXIS_X] = UI_GROW(1);
    ui_last_box()->size[UI_AXIS_X].min = 60.0f;
    ui_tooltip("What code asks for: scene_animation_event_count(animation, entity, \"step\")");
    ui_accessible_name("Name");
    if (!is_readonly) {
        *out_is_removed = ui_button_key("##remove", UI_ICON_TRASH_2);
        ui_tooltip("Remove the event");
        ui_accessible_name("Remove the event");
    }
    ui_row_end();
    row = ui_row_begin("##what");
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->layout.gap = 4.0f;
    row->layout.cross_align = UI_ALIGN_CENTER;
    is_changed |= editor_asset_slot_build(editor, &(ASSET_SLOT){.key = "##sound", .label = "Sound", .type = ASSET_TYPE_AUDIO, .none = "(No Sound)", .is_readonly = is_readonly}, &event->sound);
    if (asset_id_is_valid(event->sound)) {
        is_changed |= ui_number_input("##volume", &event->volume, 0.0f, 100.0f, 0.01f);
        if (is_readonly) ui_last_box()->flags |= UI_BOX_FLAG_DISABLED;
        ui_last_box()->size[UI_AXIS_X] = UI_FIXED(64.0f);
        ui_tooltip("Volume. 1 is as in the file");
        ui_accessible_name("Volume");
    }
    ui_row_end();
    return is_changed;
}

static void events_build(EDITOR* editor, const char* key, ANIMATION_EVENT* events, u32 count, b8 is_readonly) {
    b8 is_changed = false;
    for (u32 i = 0; i < count; ++i) {
        ui_push_id_u64(i);
        b8 is_removed = false;
        is_changed |= event_build(editor, &events[i], is_readonly, &is_removed);
        ui_pop_id();
        if (!is_removed) continue;
        memmove(&events[i], &events[i + 1], sizeof(ANIMATION_EVENT) * (count - i - 1));
        --count;
        is_changed = true;
        break;
    }
    if (!is_readonly && count < ASSET_EVENTS_MAX) {
        if (ui_button_key("##add", UI_ICON_PLUS " Event")) {
            // Most often the same again, such as the other foot.
            events[count] = count ? events[count - 1] : (ANIMATION_EVENT){.volume = 1.0f, .name = "step"};
            if (count) events[count].time += 0.1f;
            ++count;
            is_changed = true;
        }
        ui_tooltip("Something that happens at a time in the animation: a sound, or a name that code looks for");
    }
    if (is_changed) panel_asset_inspector_events_set(&editor->asset_inspector, key, events, count);
}

static void animations_build(EDITOR* editor, b8 is_readonly) {
    PANEL_ASSET_INSPECTOR_STATE* state = &editor->asset_inspector;
    u32 count = 0;
    for (u32 i = 0; i < darray_length(state->parts); ++i) count += state->parts[i].type == ASSET_TYPE_ANIMATION;
    if (!count) return;
    char label[128];
    ui_separator("Animations");
    snprintf(label, sizeof(label), "Events of %u animation%s", count, count == 1 ? "" : "s");
    if (!ui_collapsible_begin_key("animations", label, &state->shows_animations)) return;
    ANIMATION_EVENT events[ASSET_EVENTS_MAX];
    for (u32 i = 0; i < darray_length(state->parts); ++i) {
        const ASSET_PART* part = &state->parts[i];
        if (part->type != ASSET_TYPE_ANIMATION) continue;
        const u32 event_count = panel_asset_inspector_events_get(state, part->key, events);
        const u64 hash = yname_hash(part->key);
        b8 is_open = state->open_animation == hash;
        const b8 was_open = is_open;
        ui_push_id_str(part->key);
        if (event_count) snprintf(label, sizeof(label), "%.90s (%u)%s", part->key + 5, event_count, edit_find(state, part->key, ASSET_EDIT_EVENTS) >= 0 ? " *" : "");
        else snprintf(label, sizeof(label), "%.90s%s", part->key + 5, edit_find(state, part->key, ASSET_EDIT_EVENTS) >= 0 ? " *" : "");
        if (ui_collapsible_begin_key("##clip", label, &is_open)) {
            events_build(editor, part->key, events, event_count, is_readonly);
            ui_collapsible_end();
        }
        ui_pop_id();
        if (is_open != was_open) state->open_animation = is_open ? hash : 0;
    }
    ui_collapsible_end();
}

static const char* size_text(u64 bytes) {
    char* text = ui_frame_allocate(32);
    if (!text) return "";
    if (!bytes) snprintf(text, 32, "0");
    else if (bytes < 1024) snprintf(text, 32, "%u B", (u32)bytes);
    else if (bytes < 1024 * 1024) snprintf(text, 32, "%.1f KiB", (f64)bytes / 1024.0);
    else snprintf(text, 32, "%.1f MiB", (f64)bytes / (1024.0 * 1024.0));
    return text;
}

static void memory_row(const char* name, const char* help, const PANEL_ASSET_INSPECTOR_STATE* state, u64 pc, u64 quest, b8 is_strong) {
    UI_BOX* label = ui_label(name);
    label->style.text_color = is_strong ? ui_theme_get()->text : ui_theme_get()->text_muted;
    if (help) ui_tooltip(help);
    UI_BOX* a = ui_label(state->has_pc ? size_text(pc) : "-");
    a->size[UI_AXIS_X] = UI_GROW(1);
    a->style.text_align = UI_TEXT_ALIGN_END;
    UI_BOX* b = ui_label(state->has_quest ? size_text(quest) : "-");
    b->size[UI_AXIS_X] = UI_GROW(1);
    b->style.text_align = UI_TEXT_ALIGN_END;
}

static u64 gpu_bytes(const ASSET_MEMORY_FOOTPRINT* f) {
    return f->gpu_vertex_bytes + f->gpu_index_bytes + f->gpu_skinning_bytes + f->gpu_texture_bytes;
}

static void memory_build(EDITOR* editor) {
    const PANEL_ASSET_INSPECTOR_STATE* state = &editor->asset_inspector;
    if (state->type != ASSET_TYPE_MODEL && state->type != ASSET_TYPE_TEXTURE) return;
    ui_separator("Memory");
    if (!state->has_pc && !state->has_quest) {
        if (state->import_state == ASSET_IMPORT_RUNNING) {
            ui_row_begin("measuring");
            ui_spinner("##measuring", 0.0f);
            muted(ui_label("Is being imported"));
            ui_row_end();
        } else {
            muted(ui_paragraph(state->import_state == ASSET_IMPORT_FAILED ? "Not known: it couldn't be imported. The console says why." : "Not known: it wasn't imported yet."));
        }
        return;
    }
    static UI_SIZE columns[3];
    columns[0] = UI_FIT();
    columns[1] = columns[2] = UI_GROW(1);
    UI_BOX* table = ui_grid_begin("memory", columns, 3);
    table->size[UI_AXIS_X] = UI_GROW(1);
    table->layout.line_gap = 2.0f;
    ui_label(" ");
    for (u32 i = 0; i < 2; ++i) {
        UI_BOX* head = ui_label(i ? "Quest (ASTC)" : "PC (BC7)");
        head->size[UI_AXIS_X] = UI_GROW(1);
        head->style.text_align = UI_TEXT_ALIGN_END;
        muted(head);
        ui_tooltip(i ? "As it is on a Quest, with textures in ASTC" : "As it is on this kind of computer, with textures in BC7");
    }
    const ASSET_MEMORY_FOOTPRINT *a = &state->pc, *b = &state->quest;
    memory_row("CPU", "Skeletons and animations", state, a->cpu_persistent_bytes, b->cpu_persistent_bytes, false);
    if (state->type == ASSET_TYPE_MODEL) {
        memory_row("GPU: meshes", "Vertices and indices, also those that skeletons move", state, a->gpu_vertex_bytes + a->gpu_index_bytes + a->gpu_skinning_bytes,
                   b->gpu_vertex_bytes + b->gpu_index_bytes + b->gpu_skinning_bytes, false);
    }
    memory_row("GPU: textures", "With all mipmaps. Only those that are in this file", state, a->gpu_texture_bytes, b->gpu_texture_bytes, false);
    memory_row("Together", 0, state, a->cpu_persistent_bytes + gpu_bytes(a), b->cpu_persistent_bytes + gpu_bytes(b), true);
    memory_row("While loading", "At most, and on top of that. It is free again afterwards", state, a->cpu_load_scratch_bytes, b->cpu_load_scratch_bytes, false);
    ui_grid_end();
}

static void paths_build(EDITOR* editor, const char* key, const char* title, char** paths, const char* none, b8* is_open) {
    const u32 count = (u32)darray_length(paths);
    char label[96];
    snprintf(label, sizeof(label), "%s (%u)", title, count);
    if (!ui_collapsible_begin_key(key, label, is_open)) return;
    if (!count) muted(ui_paragraph(none));
    for (u32 i = 0; i < count && i < PARTS_MAX; ++i) {
        ui_push_id_u64(i);
        char text[VFS_PATH_MAX + 16];
        const char* path = paths[i];
        const b8 is_there = path[0] != 0;
        const char* own = strncmp(path, "res://", 6) == 0 ? path + 6 : path;
        snprintf(text, sizeof(text), "%s %s", is_there ? editor_assets_icon(editor_assets_type(path)) : UI_ICON_ALERT_TRIANGLE, is_there ? own : "A file that is missing");
        if (ui_button_key("##path", text) && is_there) panel_asset_browser_show(editor, path);
        UI_BOX* box = ui_last_box();
        box->size[UI_AXIS_X] = UI_GROW(1);
        box->style.text_align = UI_TEXT_ALIGN_START;
        box->style.text_max_lines = 1;
        box->style.font_size = 13.0f;
        box->style.border_width = 0.0f;
        box->style.background = (Color){{{0, 0, 0, 0}}};
        if (is_there) ui_tooltip(path);
        ui_pop_id();
    }
    ui_collapsible_end();
}

static void parts_build(PANEL_ASSET_INSPECTOR_STATE* state) {
    const u32 count = (u32)darray_length(state->parts);
    if (!count) return;
    char label[64];
    snprintf(label, sizeof(label), "Parts (%u)", count);
    if (!ui_collapsible_begin_key("parts", label, &state->shows_parts)) return;
    for (u32 i = 0; i < count && i < PARTS_MAX; ++i) {
        const ASSET_PART* part = &state->parts[i];
        const char* name = strchr(part->key, ':');
        char text[256];
        snprintf(text, sizeof(text), "%s %.200s", editor_assets_icon(part->type), name ? name + 1 : part->key);
        ui_push_id_u64(i);
        UI_BOX* box = ui_label(text);
        box->style.text_max_lines = 1;
        box->style.font_size = 13.0f;
        ui_tooltip(asset_type_name(part->type));
        ui_pop_id();
    }
    if (count > PARTS_MAX) {
        snprintf(label, sizeof(label), "and %u more", count - PARTS_MAX);
        muted(ui_label(label));
    }
    ui_collapsible_end();
}

// Who has it loaded, in this program.
static u32 loaded_users(const PANEL_ASSET_INSPECTOR_STATE* state) {
    u32 users = 0;
    const u32 count = asset_system_place_count();
    for (u32 i = 0; i < count; ++i) {
        ASSET_USE use;
        if (asset_system_place_get(i, &use) && asset_id_equal(use.id, state->id)) users += use.reference_count;
    }
    return users;
}

static void import_report(EDITOR* editor) {
    PANEL_ASSET_INSPECTOR_STATE* state = &editor->asset_inspector;
    if (!asset_id_is_valid(state->waits_for)) return;
    const E_ASSET_IMPORT now = asset_system_import_state(state->waits_for);
    if (now == ASSET_IMPORT_RUNNING) return;
    ASSET_INFO info;
    char text[VFS_PATH_MAX + 96];
    const b8 is_there = asset_registry_get(resource_system_registry(), state->waits_for, &info);
    state->waits_for = ASSET_ID_NONE;
    if (!is_there) return;
    if (now == ASSET_IMPORT_DONE) snprintf(text, sizeof(text), "'%s' was imported again.", editor_assets_name(info.path));
    else snprintf(text, sizeof(text), "'%s' couldn't be imported, and what was there before stays. The console says why.", editor_assets_name(info.path));
    ui_toast(now == ASSET_IMPORT_DONE ? UI_TOAST_SUCCESS : UI_TOAST_ERROR, text, now == ASSET_IMPORT_DONE ? 0.0f : 10.0f);
}

static void buttons_build(EDITOR* editor, b8 is_readonly) {
    PANEL_ASSET_INSPECTOR_STATE* state = &editor->asset_inspector;
    const b8 is_running = state->import_state == ASSET_IMPORT_RUNNING, is_changed = panel_asset_inspector_is_changed(state);
    UI_BOX* row = ui_row_begin("actions");
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->layout.wrap = 1;
    const b8 has_importer = asset_file_type(state->path)->importer != 0;
    const b8 imports = ui_button_key("reimport", is_running ? UI_ICON_LOADER " Importing" : has_importer ? UI_ICON_REFRESH_CW " Reimport" : UI_ICON_REFRESH_CW " Reload");
    UI_BOX* button = ui_last_box();
    if (is_running || !editor->assets.can_import) button->flags |= UI_BOX_FLAG_DISABLED;
    if (is_changed) {
        button->style.background = ui_selected_background();
        button->style.border_color = ui_theme_get()->accent;
    }
    ui_tooltip(!editor->assets.can_import ? "This program was built without the importers" : is_changed ? "Writes the changes to the .import file, and imports it with them" : "Reads the file again, everywhere it is used");
    if (is_changed && ui_button_key("revert", UI_ICON_UNDO_2 " Revert")) panel_asset_inspector_revert(state);
    if (state->type == ASSET_TYPE_SCENE && !editor->is_embedded && ui_button_key("open", UI_ICON_FOLDER_OPEN " Open")) editor_request(editor, EDITOR_REQUEST_SCENE_OPEN, state->path);
    ui_row_end();
    if (is_changed && !is_readonly) muted(ui_paragraph("The changes are not imported yet."));
    if (imports && !is_running && editor->assets.can_import) panel_asset_inspector_import(editor);
}

void panel_asset_inspector_build(EDITOR* editor) {
    PANEL_ASSET_INSPECTOR_STATE* state = &editor->asset_inspector;
    panel_asset_inspector_refresh(editor);
    import_report(editor);
    if (!state->path[0]) {
        // A folder, or several things.
        const u32 count = editor_assets_selected_count(editor);
        char text[96];
        snprintf(text, sizeof(text), count > 1 ? "%u selected in the Asset Browser." : "Select an asset to see its settings.", count);
        muted(ui_paragraph(text));
        return;
    }
    const b8 is_own = strncmp(state->path, "res://", 6) == 0;
    const b8 is_readonly = !editor->assets.can_change || !editor->assets.can_import || !state->import || !is_own;
    UI_BOX* scroll = ui_scroll_begin("asset_inspector", 0.0f);
    scroll->size[UI_AXIS_X] = UI_GROW(1);
    char text[VFS_PATH_MAX + 64];
    snprintf(text, sizeof(text), "%s %s", editor_assets_icon(state->type), editor_assets_name(state->path));
    UI_BOX* title = ui_paragraph(text);
    title->style.font_size = 15.0f;
    char kind[32];
    snprintf(kind, sizeof(kind), "%s", asset_type_name(state->type));
    kind[0] = (char)(kind[0] - 32);
    const u32 users = loaded_users(state);
    char loaded[48] = "";
    if (users) snprintf(loaded, sizeof(loaded), ", loaded, used %u time%s", users, users == 1 ? "" : "s");
    snprintf(text, sizeof(text), "%s, file of %s%s", kind, size_text(state->file_size), loaded);
    muted(ui_paragraph(text));
    UI_BOX* where = ui_text_selectable(ui_paragraph(state->path));
    muted(where);
    if (!state->is_known) {
        muted(ui_paragraph(editor->assets.can_change ? "It has no ID of its own. If another file has the same one, the Asset Browser can fix it." : "It has no ID, so nothing can refer to it."));
        ui_scroll_end();
        return;
    }
    buttons_build(editor, is_readonly);
    settings_build(editor, is_readonly);
    materials_build(editor, is_readonly);
    animations_build(editor, is_readonly);
    memory_build(editor);
    ui_separator(0);
    parts_build(state);
    paths_build(editor, "users", "Used by", state->users, "No other asset names it. Code that loads it by its name isn't known here.", &state->shows_users);
    paths_build(editor, "uses", "Uses", state->uses, "No other assets.", &state->shows_uses);
    ui_scroll_end();
}
//END Building
#endif  // YUI_YWMAA
