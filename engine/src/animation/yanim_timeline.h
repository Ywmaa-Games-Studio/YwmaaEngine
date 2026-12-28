#pragma once

// Zero-allocation timeline evaluator binding YANIM_CLIP_ASSET reflected YPROPERTY_DESC tracks
// onto SCENE_TREE entities and firing clip events across forward/reverse/loop wraps.

#include "animation/yanim_clip.h"
#include "scene/scene_tree.h"
#include "systems/animation_system.h"

typedef struct YANIM_TIMELINE_BOUND_TRACK {
    ENTITY_HANDLE target;
    COMPONENT_ID component;
    yname property;
    E_YPROPERTY_TYPE value_type;
    u32 prop_size;
    b8 is_valid;
} YANIM_TIMELINE_BOUND_TRACK;

typedef struct YANIM_TIMELINE_BINDING {
    u64 clip_revision;
    u32 track_count;
    YANIM_TIMELINE_BOUND_TRACK* tracks;
} YANIM_TIMELINE_BINDING;

typedef struct YANIM_TIMELINE_STATE {
    f32 time;
    f32 speed;
    b8 is_looping;
    b8 is_paused;
    b8 has_ended;
    u32 hint_count;
    u32* key_hints;
} YANIM_TIMELINE_STATE;

YAPI YANIM_TIMELINE_BINDING* yanim_timeline_binding_create(const YANIM_CLIP_ASSET* clip, const SCENE_TREE* tree, ENTITY_HANDLE root);
YAPI void yanim_timeline_binding_destroy(YANIM_TIMELINE_BINDING* binding);

YAPI b8 yanim_timeline_state_init(YANIM_TIMELINE_STATE* state, const YANIM_CLIP_ASSET* clip, f32 speed, b8 is_looping);
YAPI void yanim_timeline_state_free(YANIM_TIMELINE_STATE* state);

/**
 * @brief Advances the timeline by dt seconds, dispatches crossed events, and evaluates all bound
 * reflected property tracks with zero steady-state heap allocations.
 * @returns True if non-looping clip reached its end during this advance.
 */
YAPI b8 yanim_timeline_advance(
    const YANIM_CLIP_ASSET* clip,
    const YANIM_TIMELINE_BINDING* binding,
    SCENE_TREE* tree,
    YANIM_TIMELINE_STATE* state,
    f32 dt,
    PFN_ANIMATION_EVENT on_event,
    void* event_user);
