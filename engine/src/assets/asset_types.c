#include "asset_types.h"

#include <string.h>

// Not here: .shadercfg and .fontcfg, which nothing refers to by ID (docs/assets-history.md), .lang,
// and files that belong to others, such as .mtl and .bin.
static const ASSET_FILE_TYPE file_types[] = {
    {".tga", ASSET_TYPE_TEXTURE, "image"},
    {".png", ASSET_TYPE_TEXTURE, "image"},
    {".jpg", ASSET_TYPE_TEXTURE, "image"},
    {".bmp", ASSET_TYPE_TEXTURE, "image"},
    {".glb", ASSET_TYPE_MODEL, "gltf"},
    {".gltf", ASSET_TYPE_MODEL, "gltf"},
    {".obj", ASSET_TYPE_MODEL, "obj"},
    {".ttf", ASSET_TYPE_FONT, "font"},
    {".ttc", ASSET_TYPE_FONT, "font"},
    {".wgsl", ASSET_TYPE_SHADER, "wgsl"},
    {".wav", ASSET_TYPE_AUDIO, "audio"},
    {".flac", ASSET_TYPE_AUDIO, "audio"},
    {".mp3", ASSET_TYPE_AUDIO, "audio"},
    {".ogg", ASSET_TYPE_AUDIO, "audio"},
    {".yscript", ASSET_TYPE_SCRIPT, "script"},
    {".wasm", ASSET_TYPE_SCRIPT, "wasm"},
    {".y_material", ASSET_TYPE_MATERIAL, 0},
    {".y_sky", ASSET_TYPE_SKY, 0},
    {".y_anim", ASSET_TYPE_ANIM_CLIP, 0},
    {".y_anim_graph", ASSET_TYPE_ANIM_GRAPH, 0},
    {".y_scene", ASSET_TYPE_SCENE, 0},
    {".y_prefab", ASSET_TYPE_PREFAB, 0},
};

static const struct {
    const char* prefix;
    E_ASSET_TYPE type;
} key_types[] = {
    {"scene:", ASSET_TYPE_SCENE},
    {"mesh:", ASSET_TYPE_MESH},
    {"mat:", ASSET_TYPE_MATERIAL},
    {"tex:", ASSET_TYPE_TEXTURE},
    {"skel:", ASSET_TYPE_SKELETON},
    {"anim:", ASSET_TYPE_ANIMATION},
};

const char* asset_type_name(E_ASSET_TYPE type) {
    static const char* const names[ASSET_TYPE_COUNT] = {"none", "texture", "model", "font", "shader", "material", "scene", "prefab", "sky", "mesh", "skeleton", "animation", "audio", "anim_graph", "anim_clip", "script"};
    return (u32)type < ASSET_TYPE_COUNT ? names[type] : names[0];
}

static char lower(char c) {
    return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}

static b8 ends_with(const char* path, const char* extension) {
    const u64 path_length = strlen(path), length = strlen(extension);
    if (path_length <= length) return false;
    for (u64 i = 0; i < length; ++i) {
        if (lower(path[path_length - length + i]) != extension[i]) return false;
    }
    return true;
}

const ASSET_FILE_TYPE* asset_file_type(const char* path) {
    for (u32 i = 0; i < sizeof(file_types) / sizeof(file_types[0]); ++i) {
        if (ends_with(path, file_types[i].extension)) return &file_types[i];
    }
    return 0;
}

E_ASSET_TYPE asset_key_type(const char* key) {
    for (u32 i = 0; i < sizeof(key_types) / sizeof(key_types[0]); ++i) {
        if (strncmp(key, key_types[i].prefix, strlen(key_types[i].prefix)) == 0) return key_types[i].type;
    }
    return ASSET_TYPE_NONE;
}
