#pragma once
// Making and changing clips in code, such as in a program that edits animations, or for movement that a game works out itself. Clips
// of models are read only, so copy one first:
//
//     ANIMATION_CLIP wave;
//     animation_clip_init(&wave, "Wave");
//     const Quaternion up = Quaternion_from_axis_angle(Vector3_create(0, 0, 1), 1.0f, true);
//     animation_clip_key_set(&wave, animation_joint_find(skeleton, "Hand"), ANIMATION_PATH_ROTATION, 0.5f, up.elements);
//     animation_clip_event_add(&wave, &(ANIMATION_EVENT){.time = 0.5f, .volume = 1.0f, .name = "hello"});
//     ...
//     animation_clip_free(&wave);
//
// What shows them: systems/animation_system.h without anything else, or scene/scene_animation.h for entities.

#include "resources/resource_types.h"

/** @brief The number of a joint, or INVALID_ID. */
YAPI u32 animation_joint_find(const SKELETON* skeleton, const char* name);
/** @brief The number of a clip, or -1. */
YAPI i32 animation_clip_find(const SKELETON* skeleton, const char* name);

/** @brief An empty clip. */
YAPI void animation_clip_init(ANIMATION_CLIP* out_clip, const char* name);
/** @brief Gives back what the clip has, but not the clip. */
YAPI void animation_clip_free(ANIMATION_CLIP* clip);
/** @brief Another one with the same keys and events. False if there is no memory, and nothing to give back. */
YAPI b8 animation_clip_copy(const ANIMATION_CLIP* clip, ANIMATION_CLIP* out_clip);

/**
 * @brief Puts a key at a time, or changes the one that is there. The clip gets longer if it has to.
 * @param value 3 numbers, or 4 for a rotation. In a cubic channel, a new key has flat tangents.
 * @returns False if the time or a number can't be used, or there is no memory.
 */
YAPI b8 animation_clip_key_set(ANIMATION_CLIP* clip, u32 joint, E_ANIMATION_PATH path, f32 time, const f32* value);
/** @brief Removes a key of a channel, and the channel with its last one. The clip stays as long as it is. */
YAPI b8 animation_clip_key_remove(ANIMATION_CLIP* clip, u32 channel, u32 key);
/** @brief The number of the channel, or INVALID_ID. */
YAPI u32 animation_clip_channel_find(const ANIMATION_CLIP* clip, u32 joint, E_ANIMATION_PATH path);

/** @brief Adds an event where its time puts it. The clip gets longer if it has to. */
YAPI b8 animation_clip_event_add(ANIMATION_CLIP* clip, const ANIMATION_EVENT* event);
YAPI b8 animation_clip_event_remove(ANIMATION_CLIP* clip, u32 event);

/** @brief The number of a socket on a skeleton, or INVALID_ID. */
YAPI u32 animation_socket_find(const SKELETON* skeleton, const char* name);
/** @brief Local transform matrix of a socket relative to its joint (row-vector convention). */
YAPI Matrice4 animation_socket_local_matrix(const SKELETON_SOCKET* socket);
/** @brief Adds a socket to a skeleton (replacing any socket with the same name). */
YAPI b8 animation_socket_add(SKELETON* skeleton, const SKELETON_SOCKET* socket);
