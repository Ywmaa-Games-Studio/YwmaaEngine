#pragma once

#include "core/ytext.h"
#include "defines.h"

struct cgltf_data;
struct cgltf_image;
struct cgltf_material;

/**
 * What is in a model file, as keys that stay the same when it is exported again: "mesh:Body", "mat:Bark", "tex:Bark",
 * "skel:Armature", "anim:Run", "scene:Level". A part without a name has its number, "tex:#0", and so changes when parts
 * before it are added or removed. The second one with the same name is "mesh:Body#2".
 * An .obj file has one scene, "scene:#0", which is all of it.
 * Textures that are files of their own aren't parts of the model.
 */

#define ASSET_KEY_MAX 320

/**
 * @brief Lists the parts of a .glb, .gltf or .obj file. Reads no geometry of glTF files.
 * @param text Where the keys are kept.
 * @param out_keys Gets the keys, with `true` as their values.
 */
YAPI b8 asset_model_keys(const char* path, YTEXT* text, YTEXT_TABLE* out_keys);

/** @brief The key of an image that is inside a glTF file. False if it is a file of its own. */
YAPI b8 asset_gltf_image_key(const struct cgltf_data* data, const struct cgltf_image* image, char out_key[ASSET_KEY_MAX]);

YAPI void asset_gltf_material_key(const struct cgltf_data* data, const struct cgltf_material* material, char out_key[ASSET_KEY_MAX]);

/**
 * @brief The file that the mesh loader makes of a part of a model, without the extension for textures: they keep that of
 * the image. Step 3 of docs/roadmap-assets.md moves these files to cache://.
 * @param out_path At least VFS_PATH_MAX bytes.
 */
YAPI b8 asset_model_output_path(const char* model_path, const char* key, char* out_path);
