#pragma once

// Unified .y_anim clip asset (canonical ytext):
// - Skeletal tracks (joint name, TRS path, curve interpolation, optional per-key easing)
// - Morph target tracks (target name, scalar weight curve — consumed by Step 5 GPU morph targets)
// - Reflected YPROPERTY_DESC property tracks (component, property, optional child_path, curve)
// - Event / notify markers (sorted by time, shared ANIMATION_EVENT struct)
//
// Interoperates bidirectionally with code-created ANIMATION_CLIPs (systems/animation_clip.h).

#include "animation/yanim_curve.h"
#include "core/uuid.h"
#include "core/yname.h"
#include "core/yreflect.h"
#include "defines.h"
#include "resources/resource_types.h"

typedef struct YANIM_SKELETAL_TRACK {
    yname joint;
    E_ANIMATION_PATH path;
    E_YANIM_INTERP interp;
    u32 key_count;
    f32* times;
    f32* values;
    u8* easings;  // optional per-key E_YANIM_EASING; may be NULL
} YANIM_SKELETAL_TRACK;

typedef struct YANIM_MORPH_TRACK {
    yname target;
    E_YANIM_INTERP interp;
    u32 key_count;
    f32* times;
    f32* values;
    u8* easings;
} YANIM_MORPH_TRACK;

typedef struct YANIM_PROPERTY_TRACK {
    yname component;
    yname property;
    yname child_path;  // YNAME_NONE = self entity; otherwise descendant matching NAME_COMP
    E_YPROPERTY_TYPE value_type;
    E_YANIM_INTERP interp;
    u32 key_count;
    f32* times;
    f32* values;
    u8* easings;
} YANIM_PROPERTY_TRACK;

/** @brief Read-only loaded .y_anim clip asset. */
typedef struct YANIM_CLIP_ASSET {
    ASSET_ID id;
    u64 revision;
    char name[SKELETON_NAME_MAX_LENGTH];
    f32 duration;

    YANIM_SKELETAL_TRACK* skeletal_tracks;
    u32 skeletal_track_count;

    YANIM_MORPH_TRACK* morph_tracks;
    u32 morph_track_count;

    YANIM_PROPERTY_TRACK* property_tracks;
    u32 property_track_count;

    ANIMATION_EVENT* events;
    u32 event_count;
} YANIM_CLIP_ASSET;

/** @brief Number of float components for a reflected property type (0 if not animatable as floats). */
YAPI u32 yanim_property_component_count(E_YPROPERTY_TYPE type);

/** @brief Frees all memory owned by a YANIM_CLIP_ASSET. */
YAPI void yanim_clip_destroy(YANIM_CLIP_ASSET* clip);

/** @brief Parses a canonical ytext .y_anim document. Returns NULL on error. */
YAPI YANIM_CLIP_ASSET* yanim_clip_parse(const char* text, u64 length, const char* source_name);

/** @brief Loads and parses a .y_anim file from the VFS/filesystem. Returns NULL on error. */
YAPI YANIM_CLIP_ASSET* yanim_clip_load(const char* path);

/** @brief Serializes a YANIM_CLIP_ASSET to canonical ytext (sorted keys, omitted defaults, UTF-8/LF). Caller frees with yfree(). */
YAPI char* yanim_clip_write(const YANIM_CLIP_ASSET* clip, u64* out_length);

/** @brief Saves a YANIM_CLIP_ASSET as canonical ytext to `path`. */
YAPI b8 yanim_clip_save(const YANIM_CLIP_ASSET* clip, const char* path);

/** @brief Converts a runtime/code-created ANIMATION_CLIP into a saveable YANIM_CLIP_ASSET using skeleton joint names. */
YAPI YANIM_CLIP_ASSET* yanim_clip_from_skeleton_clip(const SKELETON* skeleton, const ANIMATION_CLIP* src, ASSET_ID id);

/** @brief Resolves a YANIM_CLIP_ASSET's skeletal tracks onto `skeleton` into a caller-owned ANIMATION_CLIP. */
YAPI b8 yanim_clip_to_skeleton_clip(const YANIM_CLIP_ASSET* src, const SKELETON* skeleton, ANIMATION_CLIP* out_clip);
