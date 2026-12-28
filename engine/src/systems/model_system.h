#pragma once

#include "assets/asset_handle.h"
#include "math/math_types.h"
#include "resources/resource_types.h"
#include "systems/geometry_system.h"

/**
 * Models: assets (systems/asset_system.h) that are there once, however many instances in a scene show them. What each instance has
 * of its own, such as the vertices that its skeleton has moved, is in renderer/render_scene.c.
 *
 * Without a renderer a model still loads, with everything but its geometries on the GPU and its materials.
 */

/** @brief The name of a box with sides of length 1, which needs no file. */
#define MODEL_BOX_NAME "builtin.box"

typedef struct MODEL_PART {
    /** @brief 0 for a part that a skeleton moves, of which each instance makes its own with the config, and without a renderer. */
    GEOMETRY* geometry;
    /** @brief The vertices and indices are only there for parts that a skeleton moves. */
    GEOMETRY_CONFIG config;
    MATERIAL_HANDLE material;
    /** @brief What the model calls the material, "mat:Fur" as in the .import file. Several parts can have the same. YNAME_NONE: it has no name. */
    yname material_slot;
    /** @brief Skeleton joint index for rigid unskinned parts hanging on a joint, or -1 if static/skinned. */
    i32 attached_joint;
} MODEL_PART;

typedef struct MODEL {
    /** @brief Never the same for two models, also not for two versions of one. */
    u64 number;
    MODEL_PART* parts;
    u32 part_count;
    /** @brief Around all of it, before anything moves it. */
    Extents3D box;
    /** @brief Its joints and animations, or 0. */
    SKELETON* skeleton;
} MODEL;

/** @brief Call it once the asset system runs. */
YAPI void model_system_init(void);

/** @brief Takes part in a model. @param name "fox" for res://models/fox.glb, a path, "asset://<ID>" or MODEL_BOX_NAME. */
YAPI MODEL_HANDLE model_acquire(const char* name);
YAPI void model_release(MODEL_HANDLE handle);
/** @brief The model, or 0 as long as it isn't loaded. Ask again each time: it is another one after its file changed. */
YAPI const MODEL* model_get(MODEL_HANDLE handle);
/** @brief The box around it, which is known a bit before the rest. False until then. */
YAPI b8 model_box_get(MODEL_HANDLE handle, Extents3D* out_box);
