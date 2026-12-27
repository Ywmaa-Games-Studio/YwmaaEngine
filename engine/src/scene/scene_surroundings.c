#include "scene_surroundings.h"

#include "assets/asset_registry.h"
#include "core/logger.h"
#include "scene_file.h"
#include "systems/resource_system.h"

static b8 has_any(const SCENE_TREE* tree, COMPONENT_ID component) {
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {component}});
    const b8 result = yquery_next(&query);
    if (result) yquery_end(&query);
    return result;
}

static void component_remove(SCENE_TREE* tree, COMPONENT_ID component) {
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {component}});
    while (yquery_next(&query)) {
        for (u32 i = 0; i < query.count; ++i) yworld_remove(tree->world, query.entities[i], component);
    }
}

static void load(SCENE_SURROUNDINGS* surroundings, struct RENDER_SCENE* render_scene) {
    ASSET_INFO info;
    if (!resource_system_registry() || !asset_registry_get(resource_system_registry(), surroundings->shown, &info) || info.type != ASSET_TYPE_SCENE) {
        PRINT_ERROR("The Surroundings of a scene aren't there, or aren't a scene.");
        return;
    }
    SCENE_TREE* tree = scene_tree_create(&(SCENE_TREE_CONFIG){.render_scene = render_scene});
    if (!tree) return;
    if (!entity_handle_is_valid(scene_file_load(tree, info.path, ENTITY_HANDLE_INVALID))) {
        scene_tree_destroy(tree);
        return;
    }
    if (surroundings->has_sun) component_remove(tree, tree->directional_light);
    if (surroundings->has_sky) component_remove(tree, tree->sky);
    component_remove(tree, tree->picture_effect);  // a render scene has those of one tree
    surroundings->tree = tree;
}

void scene_surroundings_update(SCENE_SURROUNDINGS* surroundings, const SCENE_TREE* scene, ENTITY_HANDLE root, struct RENDER_SCENE* render_scene) {
    const SURROUNDINGS_COMP* wanted = scene ? yworld_get(scene->world, root, scene->surroundings) : 0;
    const ASSET_ID id = wanted && render_scene ? wanted->scene : ASSET_ID_NONE;
    if (!asset_id_is_valid(id)) {
        scene_surroundings_destroy(surroundings);
        return;
    }
    const b8 has_sun = has_any(scene, scene->directional_light), has_sky = has_any(scene, scene->sky);
    if (!asset_id_equal(id, surroundings->shown) || has_sun != surroundings->has_sun || has_sky != surroundings->has_sky) {
        scene_surroundings_destroy(surroundings);
        *surroundings = (SCENE_SURROUNDINGS){.shown = id, .has_sun = has_sun, .has_sky = has_sky};
        load(surroundings, render_scene);
    }
    if (surroundings->tree) scene_tree_update(surroundings->tree);
}

void scene_surroundings_destroy(SCENE_SURROUNDINGS* surroundings) {
    if (surroundings->tree) scene_tree_destroy(surroundings->tree);
    *surroundings = (SCENE_SURROUNDINGS){0};
}
