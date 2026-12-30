#pragma once

#include "defines.h"

typedef enum E_ASSET_TYPE {
    ASSET_TYPE_NONE,
    // Files.
    ASSET_TYPE_TEXTURE,
    ASSET_TYPE_MODEL,
    ASSET_TYPE_FONT,
    ASSET_TYPE_SHADER,
    ASSET_TYPE_MATERIAL,  // Also in models.
    ASSET_TYPE_SCENE,     // Also in models.
    ASSET_TYPE_PREFAB,
    ASSET_TYPE_SKY,
    // Only in models.
    ASSET_TYPE_MESH,
    ASSET_TYPE_SKELETON,
    ASSET_TYPE_ANIMATION,
    // Files again. At the end, so the numbers in older lists stay right.
    ASSET_TYPE_AUDIO,
    ASSET_TYPE_ANIM_GRAPH,
    ASSET_TYPE_ANIM_CLIP,
    ASSET_TYPE_SCRIPT,  // .yscript and .wasm, for the Script component
    ASSET_TYPE_COUNT
} E_ASSET_TYPE;

/** @brief What a file is, by the end of its name. */
typedef struct ASSET_FILE_TYPE {
    const char* extension;
    E_ASSET_TYPE type;
    /** @brief What reads it, as named in its .import file. 0 for the engine's own text files, which have their ID inside. */
    const char* importer;
} ASSET_FILE_TYPE;

/** @brief "texture", "mesh". "none" for unknown ones. */
YAPI const char* asset_type_name(E_ASSET_TYPE type);

/** @brief 0 for files that aren't assets. Upper and lower case are the same here. */
YAPI const ASSET_FILE_TYPE* asset_file_type(const char* path);

/** @brief The type of a part of a model by the beginning of its key: ASSET_TYPE_MESH for "mesh:Body". */
YAPI E_ASSET_TYPE asset_key_type(const char* key);
