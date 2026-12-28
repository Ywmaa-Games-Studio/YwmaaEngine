#pragma once
// The property tables of the components in builtin_components.h that have one. Only for scene_tree.c: programs get them
// from yworld_component_desc.

#include "core/yreflect.h"

typedef struct BUILTIN_PROPERTIES {
    const YSTRUCT_DESC* transform;
    const YSTRUCT_DESC* name;
    const YSTRUCT_DESC* mesh_instance;
    const YSTRUCT_DESC* directional_light;
    const YSTRUCT_DESC* point_light;
    const YSTRUCT_DESC* camera;
    const YSTRUCT_DESC* sky;
    const YSTRUCT_DESC* surroundings;
    const YSTRUCT_DESC* picture_effect;
    const YSTRUCT_DESC* mesh_materials;
    const YSTRUCT_DESC* rigid_body;
    const YSTRUCT_DESC* collider;
    const YSTRUCT_DESC* trigger_area;
    const YSTRUCT_DESC* character_controller;
    const YSTRUCT_DESC* audio_source;
    const YSTRUCT_DESC* audio_listener;
    const YSTRUCT_DESC* animator;
    const YSTRUCT_DESC* joint_attachment;
    const YSTRUCT_DESC* timeline_player;
    const YSTRUCT_DESC* text;
    const YSTRUCT_DESC* area_switch;
} BUILTIN_PROPERTIES;

extern const BUILTIN_PROPERTIES builtin_properties;
