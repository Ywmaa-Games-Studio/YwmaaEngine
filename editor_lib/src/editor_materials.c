#include "editor_materials.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <data_structures/darray.h>
#include <systems/resource_system.h>
#include <ui/ui_widgets.h>

#include <stdlib.h>
#include <string.h>

#define KEY_START "mat:"

void editor_materials_destroy(EDITOR_MATERIALS* materials) {
    if (materials->slots) darray_destroy(materials->slots);
    *materials = (EDITOR_MATERIALS){0};
}

static i32 slots_compare(const void* a, const void* b) {
    return strcmp(((const EDITOR_MATERIAL_SLOT*)a)->name, ((const EDITOR_MATERIAL_SLOT*)b)->name);
}

u32 editor_materials_slots(EDITOR* editor, ASSET_ID mesh, const EDITOR_MATERIAL_SLOT** out_slots) {
    EDITOR_MATERIALS* materials = &editor->materials;
    ASSET_REGISTRY* registry = resource_system_registry();
    if (!materials->slots) materials->slots = darray_create(EDITOR_MATERIAL_SLOT);
    const u64 revision = registry ? asset_registry_revision_get(registry) : 0;
    if (!asset_id_equal(mesh, materials->mesh) || revision != materials->revision) {
        materials->mesh = mesh;
        materials->revision = revision;
        darray_clear(materials->slots);
        ASSET_INFO model;
        // A mesh of a model shows all of it.
        const b8 is_model = registry && asset_registry_get(registry, mesh, &model);
        const ASSET_ID file = is_model && model.key[0] ? model.file_id : mesh;
        const u32 count = is_model ? asset_registry_count(registry) : 0;
        for (u32 i = 0; i < count; ++i) {
            ASSET_INFO part;
            if (!asset_registry_at(registry, i, &part) || !asset_id_equal(part.file_id, file) || strncmp(part.key, KEY_START, sizeof(KEY_START) - 1) != 0) continue;
            const EDITOR_MATERIAL_SLOT slot = {yname_create(part.key), part.key + sizeof(KEY_START) - 1};
            darray_push(materials->slots, slot);
        }
        if (darray_length(materials->slots) > 1) qsort(materials->slots, darray_length(materials->slots), sizeof(EDITOR_MATERIAL_SLOT), slots_compare);
    }
    *out_slots = materials->slots;
    return (u32)darray_length(materials->slots);
}

static u32 slot_find(const MESH_MATERIALS_COMP* materials, yname slot) {
    u32 i = 0;
    while (materials && i < materials->slots.count && materials->slots.items[i].slot != slot) ++i;
    return i;
}

ASSET_ID editor_materials_get(const EDITOR* editor, ENTITY_HANDLE entity, yname slot) {
    const MESH_MATERIALS_COMP* materials = yworld_get(editor->scene_tree->world, entity, editor->scene_tree->mesh_materials);
    const u32 i = slot_find(materials, slot);
    return materials && i < materials->slots.count ? materials->slots.items[i].material : ASSET_ID_NONE;
}

static b8 whole_set(EDITOR* editor, ENTITY_HANDLE entity, ASSET_ID material) {
    const SCENE_TREE* tree = editor->scene_tree;
    b8 ok = scene_undo_property_set(editor->scene_undo, entity, tree->mesh_instance, yname_hash("material_override"), &material);
    // Otherwise the parts would still show theirs.
    if (ok && yworld_has(tree->world, entity, tree->mesh_materials)) ok = scene_undo_component_remove(editor->scene_undo, entity, tree->mesh_materials);
    return ok;
}

static b8 part_set(EDITOR* editor, ENTITY_HANDLE entity, yname slot, ASSET_ID material) {
    const SCENE_TREE* tree = editor->scene_tree;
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
    if (!materials) return scene_undo_component_add(editor->scene_undo, entity, tree->mesh_materials, &now);
    if (!now.slots.count) return scene_undo_component_remove(editor->scene_undo, entity, tree->mesh_materials);
    return scene_undo_property_set(editor->scene_undo, entity, tree->mesh_materials, yname_hash("slots"), &now.slots);
}

b8 editor_materials_set(EDITOR* editor, ENTITY_HANDLE entity, yname slot, ASSET_ID material) {
    const SCENE_TREE* tree = editor->scene_tree;
    if (!yworld_is_alive(tree->world, entity) || !yworld_has(tree->world, entity, tree->mesh_instance)) {
        ui_toast(UI_TOAST_INFO, "A material can be dropped on an entity with a mesh.", 0.0f);
        return false;
    }
    yundo_group_begin(editor->undo_journal, "Material");
    const b8 ok = slot == YNAME_NONE ? whole_set(editor, entity, material) : part_set(editor, entity, slot, material);
    yundo_group_end(editor->undo_journal);
    return ok;
}

yname editor_materials_slot_at(EDITOR* editor, const EDITOR_PLACE* place) {
    const MESH_INSTANCE_COMP* mesh = yworld_get(editor->scene_tree->world, place->entity, editor->scene_tree->mesh_instance);
    const EDITOR_MATERIAL_SLOT* slots;
    return mesh && editor_materials_slots(editor, mesh->mesh, &slots) > 1 ? place->slot : YNAME_NONE;
}
#endif  // YUI_YWMAA
