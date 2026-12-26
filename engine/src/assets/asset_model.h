#pragma once

#include "core/ytext.h"
#include "defines.h"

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

/**
 * @brief The key of one part.
 * @param prefix With the colon, "mesh:".
 * @param name Its name in the file, 0 or "" without one.
 * @param index Its number in the file, for those without a name.
 * @param same_before How many parts of this kind before it have the same name.
 */
YAPI void asset_key_make(char out_key[ASSET_KEY_MAX], const char* prefix, const char* name, u32 index, u32 same_before);
