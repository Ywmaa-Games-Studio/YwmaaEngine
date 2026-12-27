#include "editor_preview.h"

#ifdef YUI_YWMAA
#include "editor_internal.h"

#include <core/engine.h>
#include <data_structures/darray.h>
#include <math/ymath.h>
#include <scene/scene_file.h>
#include <systems/resource_system.h>

// The scene's own model has to be there before this one goes, or it would be loaded a second time.
#define FRAMES_AFTER_DRAG 2

//START Materials
void editor_preview_material(EDITOR* editor, ENTITY_HANDLE entity, yname slot, ASSET_ID material) {
    editor->preview.wanted = (PREVIEW_MATERIAL){entity, slot, material};
}

static void material_update(EDITOR* editor) {
    EDITOR_PREVIEW* preview = &editor->preview;
    SCENE_TREE* tree = editor->scene_tree;
    PREVIEW_MATERIAL *wanted = &preview->wanted, *shown = &preview->shown;
    if (!entity_handle_is_valid(wanted->entity) || !yworld_has(tree->world, wanted->entity, tree->mesh_instance)) *wanted = (PREVIEW_MATERIAL){.entity = ENTITY_HANDLE_INVALID};
    if (entity_handle_equals(wanted->entity, shown->entity) && wanted->slot == shown->slot && asset_id_equal(wanted->material, shown->material)) return;
    if (yworld_is_alive(tree->world, shown->entity)) scene_tree_material_preview(tree, shown->entity, YNAME_NONE, ASSET_ID_NONE);
    if (entity_handle_is_valid(wanted->entity)) scene_tree_material_preview(tree, wanted->entity, wanted->slot, wanted->material);
    *shown = *wanted;
    engine_request_redraw();
}
//END Materials

//START Scenes and models
static void component_remove(SCENE_TREE* tree, COMPONENT_ID component) {
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {component}});
    while (yquery_next(&query)) {
        for (u32 i = 0; i < query.count; ++i) yworld_remove(tree->world, query.entities[i], component);
    }
}

static void tree_load(EDITOR* editor) {
    EDITOR_PREVIEW* preview = &editor->preview;
    SCENE_TREE* tree = preview->tree = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = editor->viewport.render_scene});
    if (!tree) return;
    editor_game_lib_types_register(editor, tree);
    preview->roots = darray_create(ENTITY_HANDLE);
    preview->meshes = darray_create(ENTITY_HANDLE);
    preview->lamps = darray_create(PREVIEW_LAMP);
    preview->is_hidden = false;
    // As turned and as large as in the scene that they go into.
    TRANSFORM_COMP place = TRANSFORM_COMP_DEFAULT;
    const TRANSFORM_COMP* scene_place = yworld_get(editor->scene_tree->world, editor->scene_root, editor->scene_tree->transform);
    if (scene_place) place = *scene_place;
    preview->above = yworld_spawn(tree->world, (COMPONENT_VALUE[]){{tree->transform, &place}, {tree->world_transform, 0}}, 2);
    ASSET_REGISTRY* registry = resource_system_registry();
    for (u32 i = 0; i < darray_length(editor->assets.dragged); ++i) {
        ASSET_INFO info;
        ENTITY_HANDLE root = ENTITY_HANDLE_INVALID;
        if (registry && asset_registry_find(registry, editor->assets.dragged[i], "", &info) && editor_assets_is_placed(info.type)) root = scene_file_load(tree, info.path, preview->above);
        darray_push(preview->roots, root);
    }
    // The scene has its own.
    component_remove(tree, tree->directional_light);
    component_remove(tree, tree->sky);
    component_remove(tree, tree->picture_effect);
    component_remove(tree, tree->camera);
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->mesh_instance}});
    while (yquery_next(&query)) {
        const MESH_INSTANCE_COMP* meshes = yquery_column(&query, tree->mesh_instance);
        for (u32 i = 0; i < query.count; ++i) if (!meshes[i].is_hidden) darray_push(preview->meshes, query.entities[i]);
    }
    query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->point_light}});
    while (yquery_next(&query)) {
        const POINT_LIGHT_COMP* lights = yquery_column(&query, tree->point_light);
        for (u32 i = 0; i < query.count; ++i) {
            const PREVIEW_LAMP lamp = {query.entities[i], lights[i]};
            darray_push(preview->lamps, lamp);
        }
    }
}

static void tree_free(EDITOR_PREVIEW* preview) {
    if (!preview->tree) return;
    scene_tree_destroy(preview->tree);
    darray_destroy(preview->roots);
    darray_destroy(preview->meshes);
    darray_destroy(preview->lamps);
    preview->tree = 0;
    preview->roots = preview->meshes = 0;
    preview->lamps = 0;
}

// Stays loaded, so that it is there again at once when the pointer comes back.
static void hidden_set(EDITOR_PREVIEW* preview, b8 is_hidden) {
    if (preview->is_hidden == is_hidden) return;
    preview->is_hidden = is_hidden;
    const SCENE_TREE* tree = preview->tree;
    for (u32 i = 0; i < darray_length(preview->meshes); ++i) {
        MESH_INSTANCE_COMP* mesh = yworld_get(tree->world, preview->meshes[i], tree->mesh_instance);
        if (!mesh) continue;
        mesh->is_hidden = is_hidden;
        yworld_add(tree->world, preview->meshes[i], tree->dirty, 0);
    }
    for (u32 i = 0; i < darray_length(preview->lamps); ++i) {
        POINT_LIGHT_COMP* light = yworld_get(tree->world, preview->lamps[i].entity, tree->point_light);
        if (!light) continue;
        *light = preview->lamps[i].light;
        if (is_hidden) light->color = (Color){0};
        yworld_add(tree->world, preview->lamps[i].entity, tree->dirty, 0);
    }
}

static void places_set(EDITOR* editor) {
    EDITOR_PREVIEW* preview = &editor->preview;
    const SCENE_TREE* tree = preview->tree;
    const WORLD_TRANSFORM_COMP* above = yworld_get(editor->scene_tree->world, editor->scene_root, editor->scene_tree->world_transform);
    const Matrice4 to_above = above ? Matrice4_inverse(above->matrix) : Matrice4_identity();
    f32 way = 0.0f;
    for (u32 i = 0; i < darray_length(preview->roots); ++i) {
        ASSET_INFO info;
        TRANSFORM_COMP* transform = yworld_get(tree->world, preview->roots[i], tree->transform);
        if (!transform || !asset_registry_find(resource_system_registry(), editor->assets.dragged[i], "", &info)) continue;
        const Vector3 position = Vector3_transform(editor_assets_place_next(editor, &info, &editor->assets.place, editor->assets.sideways, &way), to_above);
        if (Vector3_compare(position, transform->position, 0.0f)) continue;
        transform->position = position;
        yworld_add(tree->world, preview->roots[i], tree->dirty, 0);
    }
}
//END Scenes and models

void editor_preview_update(EDITOR* editor) {
    EDITOR_PREVIEW* preview = &editor->preview;
    if (!editor->scene_tree) return;
    material_update(editor);
    if (editor->assets.has_place) {
        if (!preview->tree) tree_load(editor);
        if (!preview->tree) return;
        preview->frames_left = FRAMES_AFTER_DRAG;
        hidden_set(preview, false);
        places_set(editor);
    } else if (preview->tree) {
        hidden_set(preview, true);
        if (!editor->assets.is_dragging) {
            engine_request_redraw();
            if (!preview->frames_left--) {
                tree_free(preview);
                return;
            }
        }
    }
    if (preview->tree) scene_tree_update(preview->tree);
}

void editor_preview_close(EDITOR* editor) {
    EDITOR_PREVIEW* preview = &editor->preview;
    const SCENE_TREE* tree = editor->scene_tree;
    if (tree && yworld_is_alive(tree->world, preview->shown.entity)) scene_tree_material_preview(editor->scene_tree, preview->shown.entity, YNAME_NONE, ASSET_ID_NONE);
    preview->wanted = preview->shown = (PREVIEW_MATERIAL){.entity = ENTITY_HANDLE_INVALID};
    tree_free(preview);
}
#endif  // YUI_YWMAA
