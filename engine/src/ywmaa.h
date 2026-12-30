#pragma once
// Single umbrella header for native C (and Zig @import("engine")) gameplay code.
//
// Includes the core gameplay APIs, ECS, reflection, math, input, scripting backend helpers,
// and (in full engine builds) scene files, physics, audio, animation, and debug lines.
// Also provides lightweight static inline helpers that automatically mark tree->dirty when
// modifying entity transforms, while keeping raw YQUERY and game->schedule directly accessible.

#include "defines.h"
#include "core/game_lib.h"
#include "core/version.h"
#include "core/logger.h"
#include "core/plugin_schedule.h"
#include "core/yname.h"
#include "core/yreflect.h"
#include "input/input.h"
#include "input/input_action.h"
#include "math/math_types.h"
#include "math/ymath.h"
#include "scene/builtin_components.h"
#include "scene/scene_tree.h"
#include "scene/yworld.h"
#include "scene/yworld_jobs.h"
#include "scripting/script_components.h"
#include "scripting/script_native.h"
#include "scripting/script_wasm.h"
#include "scripting/script_yscript.h"
#include "scripting/yhost_api.h"
#include "scripting/ymod_loader.h"
#include "scripting/yscript_backend.h"

#ifndef YSCRIPT_STANDALONE
#include "renderer/debug_lines.h"
#include "scene/scene_animation.h"
#include "scene/scene_audio.h"
#include "scene/scene_file.h"
#include "scene/scene_physics.h"
#endif

// ---- Transform value helpers ----

static inline void ytransform_move(TRANSFORM_COMP* transform, Vector3 delta) {
    transform->position = Vector3_add(transform->position, delta);
}

static inline void ytransform_rotate_axis(TRANSFORM_COMP* transform, Vector3 axis, f32 angle_radians) {
    const Quaternion turn = Quaternion_from_axis_angle(axis, angle_radians, true);
    transform->rotation = Quaternion_multiply(turn, transform->rotation);
}

static inline void ytransform_rotate_y(TRANSFORM_COMP* transform, f32 degrees) {
    ytransform_rotate_axis(transform, Vector3_up(), deg_to_rad(degrees));
}

// ---- Query auto-dirty helper ----

/** @brief Returns the mutable Transform column for the current query chunk and marks tree->dirty. */
static inline TRANSFORM_COMP* yquery_transforms_mut(YQUERY* query, const SCENE_TREE* tree) {
    yquery_tag_add(query, tree->dirty);
    return (TRANSFORM_COMP*)yquery_column(query, tree->transform);
}

// ---- Single-entity auto-dirty helpers ----

static inline void yentity_mark_dirty(SCENE_TREE* tree, ENTITY_HANDLE entity) {
    if (tree && tree->dirty != COMPONENT_ID_INVALID && entity_handle_is_valid(entity)) {
        (void)yworld_add(tree->world, entity, tree->dirty, 0);
    }
}

static inline const TRANSFORM_COMP* yentity_transform_get(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    if (!tree || !yworld_is_alive(tree->world, entity)) return 0;
    return (const TRANSFORM_COMP*)yworld_get(tree->world, entity, tree->transform);
}

static inline TRANSFORM_COMP* yentity_transform_mut(SCENE_TREE* tree, ENTITY_HANDLE entity) {
    if (!tree || !yworld_is_alive(tree->world, entity)) return 0;
    TRANSFORM_COMP* tr = (TRANSFORM_COMP*)yworld_get(tree->world, entity, tree->transform);
    if (tr) yentity_mark_dirty(tree, entity);
    return tr;
}

static inline Vector3 yentity_position_get(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    const TRANSFORM_COMP* tr = yentity_transform_get(tree, entity);
    return tr ? tr->position : (Vector3){0};
}

static inline b8 yentity_position_set(SCENE_TREE* tree, ENTITY_HANDLE entity, Vector3 position) {
    TRANSFORM_COMP* tr = yentity_transform_mut(tree, entity);
    if (!tr) return false;
    tr->position = position;
    return true;
}

static inline b8 yentity_move(SCENE_TREE* tree, ENTITY_HANDLE entity, Vector3 delta) {
    TRANSFORM_COMP* tr = yentity_transform_mut(tree, entity);
    if (!tr) return false;
    ytransform_move(tr, delta);
    return true;
}

static inline Quaternion yentity_rotation_get(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    const TRANSFORM_COMP* tr = yentity_transform_get(tree, entity);
    return tr ? tr->rotation : Quaternion_identity();
}

static inline b8 yentity_rotation_set(SCENE_TREE* tree, ENTITY_HANDLE entity, Quaternion rotation) {
    TRANSFORM_COMP* tr = yentity_transform_mut(tree, entity);
    if (!tr) return false;
    tr->rotation = rotation;
    return true;
}

static inline b8 yentity_rotate_axis(SCENE_TREE* tree, ENTITY_HANDLE entity, Vector3 axis, f32 angle_radians) {
    TRANSFORM_COMP* tr = yentity_transform_mut(tree, entity);
    if (!tr) return false;
    ytransform_rotate_axis(tr, axis, angle_radians);
    return true;
}

static inline b8 yentity_rotate_y(SCENE_TREE* tree, ENTITY_HANDLE entity, f32 degrees) {
    return yentity_rotate_axis(tree, entity, Vector3_up(), deg_to_rad(degrees));
}

static inline Vector3 yentity_scale_get(const SCENE_TREE* tree, ENTITY_HANDLE entity) {
    const TRANSFORM_COMP* tr = yentity_transform_get(tree, entity);
    return tr ? tr->scale : (Vector3){{{1.0f, 1.0f, 1.0f}}};
}

static inline b8 yentity_scale_set(SCENE_TREE* tree, ENTITY_HANDLE entity, Vector3 scale) {
    TRANSFORM_COMP* tr = yentity_transform_mut(tree, entity);
    if (!tr) return false;
    tr->scale = scale;
    return true;
}

/** @brief Finds the first entity named `name` below `root` (or anywhere in `tree` if root is invalid). */
static inline ENTITY_HANDLE yentity_find(const SCENE_TREE* tree, ENTITY_HANDLE root, const char* name) {
    if (!tree || !name || !name[0]) return ENTITY_HANDLE_INVALID;
    const yname wanted = yname_hash(name);
    if (entity_handle_is_valid(root)) {
        for (ENTITY_HANDLE entity = root; entity_handle_is_valid(entity); entity = scene_tree_next(tree, root, entity)) {
            const NAME_COMP* comp = (const NAME_COMP*)yworld_get(tree->world, entity, tree->name);
            if (comp && comp->name == wanted) return entity;
        }
        return ENTITY_HANDLE_INVALID;
    }
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->name}});
    while (yquery_next(&query)) {
        const NAME_COMP* names = (const NAME_COMP*)yquery_column(&query, tree->name);
        for (u32 i = 0; i < query.count; ++i) {
            if (names[i].name == wanted) {
                const ENTITY_HANDLE found = query.entities[i];
                yquery_end(&query);
                return found;
            }
        }
    }
    return ENTITY_HANDLE_INVALID;
}
