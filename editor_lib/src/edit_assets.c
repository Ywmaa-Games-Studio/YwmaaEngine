#include "edit_assets.h"

#ifdef YUI_YWMAA
#include "edit_context.h"
#include "editor_theme.h"

#include <core/yname.h>
#include <core/ystring.h>
#include <data_structures/darray.h>
#include <systems/resource_system.h>
#include <ui/ui_core.h>
#include <ui/ui_icons.h>
#include <ui/ui_widgets.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MATERIAL_KEY "mat:"
#define CLIP_KEY "anim:"

static void choices_clear(ASSET_CHOICES* choices) {
    for (u32 i = 0; i < darray_length(choices->names); ++i) {
        string_free(choices->names[i]);
        string_free(choices->folders[i]);
    }
    darray_clear(choices->names);
    darray_clear(choices->folders);
    darray_clear(choices->paths);
    darray_clear(choices->ids);
}

void edit_assets_destroy(EDIT_ASSETS* assets) {
    for (u32 i = 0; assets->choices && i < darray_length(assets->choices); ++i) {
        choices_clear(&assets->choices[i]);
        darray_destroy(assets->choices[i].names);
        darray_destroy(assets->choices[i].folders);
        darray_destroy(assets->choices[i].paths);
        darray_destroy(assets->choices[i].ids);
    }
    if (assets->choices) darray_destroy(assets->choices);
    if (assets->materials) darray_destroy(assets->materials);
    if (assets->clips) darray_destroy(assets->clips);
    *assets = (EDIT_ASSETS){0};
}

void edit_asset_name(const char* path, char out_name[VFS_PATH_MAX], char out_folder[VFS_PATH_MAX]) {
    const char* start = strstr(path, "://");
    start = start ? start + 3 : path;
    const char* name = strrchr(start, '/');
    name = name ? name + 1 : start;
    snprintf(out_name, VFS_PATH_MAX, "%s", name);
    // What the engine's own kinds are, the field says already. "fox.glb" and "fox.obj" are two models.
    char* ending = strstr(out_name, ".y_");
    if (ending && ending != out_name) *ending = 0;
    const i32 length = name > start ? (i32)(name - start - 1) : 0;
    const b8 is_engine = strncmp(path, "engine://", 9) == 0;
    snprintf(out_folder, VFS_PATH_MAX, "%s%s%.*s", is_engine ? "Engine" : "", is_engine && length ? "/" : "", length, start);
}

//START Field
static void choice_add(ASSET_CHOICES* choices, const char* name, const char* folder, const char* path, ASSET_ID id) {
    char* kept_name = string_duplicate(name);
    char* kept_folder = string_duplicate(folder);
    darray_push(choices->names, kept_name);
    darray_push(choices->folders, kept_folder);
    darray_push(choices->paths, path);
    darray_push(choices->ids, id);
}

static const ASSET_CHOICES* choices_get(EDIT_ASSETS* assets, const ASSET_SLOT* slot) {
    ASSET_REGISTRY* registry = resource_system_registry();
    const u64 revision = registry ? asset_registry_revision_get(registry) : 0;
    if (!assets->choices) assets->choices = darray_create(ASSET_CHOICES);
    ASSET_CHOICES* found = 0;
    for (u32 i = 0; i < darray_length(assets->choices); ++i) {
        ASSET_CHOICES* choices = &assets->choices[i];
        if (choices->type == slot->type && choices->has_box == slot->has_box && strcmp(choices->none, slot->none) == 0) found = choices;
    }
    if (found && found->revision == revision) return found;
    if (!found) {
        ASSET_CHOICES choices = {.type = slot->type, .has_box = slot->has_box, .none = slot->none, .names = darray_create(char*), .folders = darray_create(char*), .paths = darray_create(const char*), .ids = darray_create(ASSET_ID)};
        darray_push(assets->choices, choices);
        found = &assets->choices[darray_length(assets->choices) - 1];
    }
    // The registry's texts stay as long as its revision does.
    found->revision = revision;
    choices_clear(found);
    choice_add(found, slot->none, "", 0, ASSET_ID_NONE);
    if (slot->has_box) choice_add(found, "(Builtin Box)", "", 0, SCENE_BOX_MESH);
    const u32 count = registry ? asset_registry_count(registry) : 0;
    for (u32 i = 0; i < count; ++i) {
        ASSET_INFO info;
        // Files, not what is in them.
        if (!asset_registry_at(registry, i, &info) || info.key[0] || (slot->type != ASSET_TYPE_NONE && info.type != slot->type)) continue;
        char name[VFS_PATH_MAX], folder[VFS_PATH_MAX];
        edit_asset_name(info.path, name, folder);
        choice_add(found, name, folder, info.path, info.id);
    }
    return found;
}

b8 edit_asset_field_build(EDIT_CONTEXT* context, const ASSET_SLOT* slot, ASSET_ID* id) {
    const ASSET_CHOICES* choices = choices_get(&context->assets, slot);
    const UI_THEME* theme = ui_theme_get();
    const u32 count = (u32)darray_length(choices->names);
    i32 selected = -1;
    for (u32 i = 0; !slot->is_mixed && i < count && selected < 0; ++i) if (asset_id_equal(choices->ids[i], *id)) selected = (i32)i;
    const b8 is_missing = selected < 0 && !slot->is_mixed;
    b8 is_changed = false;
    UI_BOX* row = ui_row_begin(slot->key);
    row->size[UI_AXIS_X] = UI_GROW(1);
    row->layout.gap = editor_sizes()->gap_small;
    row->layout.cross_align = UI_ALIGN_CENTER;
    if (ui_combo_details("##asset", &selected, (const char* const*)choices->names, (const char* const*)choices->folders, count) && selected >= 0 && selected < (i32)count) {
        *id = choices->ids[selected];
        is_changed = true;
    }
    UI_BOX* box = ui_last_box();
    if (box) {
        box->size[UI_AXIS_X] = UI_GROW(1);
        box->size[UI_AXIS_X].min = editor_sizes()->font_size * 5.0f;
        if (slot->is_readonly) box->flags |= UI_BOX_FLAG_DISABLED;
        ui_accessible_name(slot->label);
        if (is_missing) {
            box->style.border_color = theme->accent;
            box->style.border_width = 1.5f;
            ui_tooltip("The asset that was here is missing.");
        } else if (selected >= 0 && choices->paths[selected]) {
            ui_tooltip(choices->paths[selected]);
        }
        if (context->host.asset_drop && context->host.asset_drop(context, box, slot, id, context->host.user)) is_changed = !slot->is_readonly;
    }
    if (edit_host_can(context, EDIT_REQUEST_ASSET_SHOW) && selected >= 0 && asset_id_is_valid(choices->ids[selected]) && !asset_id_equal(choices->ids[selected], SCENE_BOX_MESH)) {
        if (editor_icon_button("##slot_show", UI_ICON_SEARCH, "Show it in the Asset Browser")) edit_host_request(context, (EDIT_REQUEST){.kind = EDIT_REQUEST_ASSET_SHOW, .path = choices->paths[selected]});
    }
    ui_row_end();
    return is_changed && !slot->is_readonly;
}
//END Field

//START Materials
static i32 slots_compare(const void* a, const void* b) {
    return strcmp(((const EDIT_MATERIAL_SLOT*)a)->name, ((const EDIT_MATERIAL_SLOT*)b)->name);
}

u32 edit_materials_slots(EDIT_CONTEXT* context, ASSET_ID mesh, const EDIT_MATERIAL_SLOT** out_slots) {
    EDIT_ASSETS* assets = &context->assets;
    ASSET_REGISTRY* registry = resource_system_registry();
    if (!assets->materials) assets->materials = darray_create(EDIT_MATERIAL_SLOT);
    const u64 revision = registry ? asset_registry_revision_get(registry) : 0;
    if (!asset_id_equal(mesh, assets->materials_mesh) || revision != assets->materials_revision) {
        assets->materials_mesh = mesh;
        assets->materials_revision = revision;
        darray_clear(assets->materials);
        ASSET_INFO model;
        // A mesh of a model shows all of it.
        const b8 is_model = registry && asset_registry_get(registry, mesh, &model);
        const ASSET_ID file = is_model && model.key[0] ? model.file_id : mesh;
        const u32 count = is_model ? asset_registry_count(registry) : 0;
        for (u32 i = 0; i < count; ++i) {
            ASSET_INFO part;
            if (!asset_registry_at(registry, i, &part) || !asset_id_equal(part.file_id, file) || strncmp(part.key, MATERIAL_KEY, sizeof(MATERIAL_KEY) - 1) != 0) continue;
            const EDIT_MATERIAL_SLOT slot = {yname_create(part.key), part.key + sizeof(MATERIAL_KEY) - 1};
            darray_push(assets->materials, slot);
        }
        if (darray_length(assets->materials) > 1) qsort(assets->materials, darray_length(assets->materials), sizeof(EDIT_MATERIAL_SLOT), slots_compare);
    }
    *out_slots = assets->materials;
    return (u32)darray_length(assets->materials);
}

static u32 slot_find(const MESH_MATERIALS_COMP* materials, yname slot) {
    u32 i = 0;
    while (materials && i < materials->slots.count && materials->slots.items[i].slot != slot) ++i;
    return i;
}

ASSET_ID edit_materials_get(const EDIT_CONTEXT* context, ENTITY_HANDLE entity, yname slot) {
    const MESH_MATERIALS_COMP* materials = yworld_get(context->tree->world, entity, context->tree->mesh_materials);
    const u32 i = slot_find(materials, slot);
    return materials && i < materials->slots.count ? materials->slots.items[i].material : ASSET_ID_NONE;
}

static b8 whole_set(EDIT_CONTEXT* context, ENTITY_HANDLE entity, ASSET_ID material) {
    const SCENE_TREE* tree = context->tree;
    b8 ok = scene_undo_property_set(context->undo, entity, tree->mesh_instance, yname_hash("material_override"), &material);
    // Otherwise the parts would still show theirs.
    if (ok && yworld_has(tree->world, entity, tree->mesh_materials)) ok = scene_undo_component_remove(context->undo, entity, tree->mesh_materials);
    return ok;
}

static b8 part_set(EDIT_CONTEXT* context, ENTITY_HANDLE entity, yname slot, ASSET_ID material) {
    const SCENE_TREE* tree = context->tree;
    const MESH_MATERIALS_COMP* materials = yworld_get(tree->world, entity, tree->mesh_materials);
    MESH_MATERIALS_COMP now = {0};
    if (materials) now = *materials;
    const u32 i = slot_find(&now, slot);
    if (asset_id_is_valid(material)) {
        if (i == MESH_MATERIALS_MAX) {
            ui_toast(UI_TOAST_INFO, "An entity can have other materials for at most 32 parts.", 0.0f);
            return false;
        }
        now.slots.items[i] = (MESH_MATERIAL_SLOT){slot, material};
        if (i == now.slots.count) ++now.slots.count;
    } else {
        if (i == now.slots.count) return true;
        --now.slots.count;
        memmove(&now.slots.items[i], &now.slots.items[i + 1], sizeof(MESH_MATERIAL_SLOT) * (now.slots.count - i));
        now.slots.items[now.slots.count] = (MESH_MATERIAL_SLOT){0};
    }
    if (!materials) return scene_undo_component_add(context->undo, entity, tree->mesh_materials, &now);
    if (!now.slots.count) return scene_undo_component_remove(context->undo, entity, tree->mesh_materials);
    return scene_undo_property_set(context->undo, entity, tree->mesh_materials, yname_hash("slots"), &now.slots);
}

b8 edit_materials_set(EDIT_CONTEXT* context, ENTITY_HANDLE entity, yname slot, ASSET_ID material) {
    const SCENE_TREE* tree = context->tree;
    if (!yworld_is_alive(tree->world, entity) || !yworld_has(tree->world, entity, tree->mesh_instance)) {
        ui_toast(UI_TOAST_INFO, "A material can be dropped on an entity with a mesh.", 0.0f);
        return false;
    }
    yundo_group_begin(context->journal, "Material");
    const b8 ok = slot == YNAME_NONE ? whole_set(context, entity, material) : part_set(context, entity, slot, material);
    yundo_group_end(context->journal);
    return ok;
}
//END Materials

//START Animations
static i32 names_compare(const void* a, const void* b) {
    return strcmp(*(const char* const*)a, *(const char* const*)b);
}

u32 edit_clips(EDIT_CONTEXT* context, ASSET_ID mesh, const char* const** out_names) {
    EDIT_ASSETS* assets = &context->assets;
    ASSET_REGISTRY* registry = resource_system_registry();
    if (!assets->clips) assets->clips = darray_create(const char*);
    const u64 revision = registry ? asset_registry_revision_get(registry) : 0;
    if (!asset_id_equal(mesh, assets->clips_mesh) || revision != assets->clips_revision) {
        assets->clips_mesh = mesh;
        assets->clips_revision = revision;
        darray_clear(assets->clips);
        ASSET_INFO model;
        const b8 is_model = registry && asset_registry_get(registry, mesh, &model);
        const ASSET_ID file = is_model && model.key[0] ? model.file_id : mesh;
        const u32 count = is_model ? asset_registry_count(registry) : 0;
        for (u32 i = 0; i < count; ++i) {
            ASSET_INFO part;
            if (!asset_registry_at(registry, i, &part) || !asset_id_equal(part.file_id, file) || strncmp(part.key, CLIP_KEY, sizeof(CLIP_KEY) - 1) != 0) continue;
            const char* name = part.key + sizeof(CLIP_KEY) - 1;
            char numbered[64];
            // One without a name (asset_cooked_model.c).
            if (name[0] == '#') {
                snprintf(numbered, sizeof(numbered), "animation_%.32s", name + 1);
                name = numbered;
            }
            const char* kept = yname_string(yname_create(name));
            darray_push(assets->clips, kept);
        }
        if (darray_length(assets->clips) > 1) qsort(assets->clips, darray_length(assets->clips), sizeof(const char*), names_compare);
    }
    *out_names = assets->clips;
    return (u32)darray_length(assets->clips);
}
//END Animations
#endif  // YUI_YWMAA
