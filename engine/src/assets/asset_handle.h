#pragma once
// What code keeps of a loaded asset, in place of a pointer. The numbers stay the same when the asset is loaded again because its
// file changed. When it is gone, the generation no longer fits, and whoever asks gets a placeholder. See systems/asset_system.h.

#include "defines.h"

typedef struct ASSET_HANDLE {
    u32 index;
    u32 generation;  // Never 0 for an asset, so a zeroed handle is none.
} ASSET_HANDLE;

// One for each kind, so that the compiler notices when they are mixed up.
typedef struct TEXTURE_HANDLE {
    ASSET_HANDLE asset;
} TEXTURE_HANDLE;

typedef struct MATERIAL_HANDLE {
    ASSET_HANDLE asset;
} MATERIAL_HANDLE;

typedef struct MODEL_HANDLE {
    ASSET_HANDLE asset;
} MODEL_HANDLE;

typedef struct SKY_HANDLE {
    ASSET_HANDLE asset;
} SKY_HANDLE;

typedef struct SOUND_HANDLE {
    ASSET_HANDLE asset;
} SOUND_HANDLE;

typedef struct ANIM_GRAPH_HANDLE {
    ASSET_HANDLE asset;
} ANIM_GRAPH_HANDLE;

typedef struct ANIM_CLIP_HANDLE {
    ASSET_HANDLE asset;
} ANIM_CLIP_HANDLE;

/** @brief Whether it was ever one. It may be gone by now. */
YINLINE b8 asset_handle_is_set(ASSET_HANDLE handle) {
    return handle.generation != 0;
}

YINLINE b8 asset_handle_equal(ASSET_HANDLE a, ASSET_HANDLE b) {
    return a.index == b.index && a.generation == b.generation;
}
