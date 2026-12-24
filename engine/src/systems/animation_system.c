#include "animation_system.h"

#include "core/ymemory.h"
#include "math/ymath.h"

#include <math.h>  // fmodf

void skeleton_destroy(SKELETON* skeleton) {
    if (!skeleton) {
        return;
    }
    for (u32 c = 0; c < skeleton->clip_count; ++c) {
        ANIMATION_CLIP* clip = &skeleton->clips[c];
        for (u32 i = 0; i < clip->channel_count; ++i) {
            if (clip->channels[i].times) {
                yfree(clip->channels[i].times);
            }
            if (clip->channels[i].values) {
                yfree(clip->channels[i].values);
            }
        }
        if (clip->channels) {
            yfree(clip->channels);
        }
    }
    if (skeleton->clips) {
        yfree(skeleton->clips);
    }
    if (skeleton->joints) {
        yfree(skeleton->joints);
    }
    yfree(skeleton);
}

void animation_pose_rest(const SKELETON* skeleton, JOINT_POSE* out_pose) {
    for (u32 i = 0; i < skeleton->joint_count; ++i) {
        out_pose[i].translation = skeleton->joints[i].translation;
        out_pose[i].rotation = skeleton->joints[i].rotation;
        out_pose[i].scale = skeleton->joints[i].scale;
    }
}

static void channel_sample(const ANIMATION_CHANNEL* channel, f32 time, f32* out_value) {
    u32 components = channel->path == ANIMATION_PATH_ROTATION ? 4 : 3;
    b8 cubic = channel->interpolation == ANIMATION_INTERPOLATION_CUBIC;
    u32 stride = cubic ? components * 3 : components;
    // A cubic key's value comes after its incoming tangent.
    const f32* values = channel->values + (cubic ? components : 0);

    // The last key at or before time.
    u32 first = 0;
    u32 last = channel->key_count - 1;
    while (first < last) {
        u32 middle = (first + last + 1) / 2;
        if (channel->times[middle] <= time) {
            first = middle;
        } else {
            last = middle - 1;
        }
    }

    const f32* v0 = values + (u64)first * stride;
    if (first + 1 >= channel->key_count || time <= channel->times[first] || channel->interpolation == ANIMATION_INTERPOLATION_STEP) {
        for (u32 i = 0; i < components; ++i) {
            out_value[i] = v0[i];
        }
        return;
    }

    const f32* v1 = v0 + stride;
    f32 span = channel->times[first + 1] - channel->times[first];
    f32 s = (time - channel->times[first]) / span;

    if (cubic) {
        // The cubic Hermite spline of the glTF specification.
        f32 s2 = s * s;
        f32 s3 = s2 * s;
        for (u32 i = 0; i < components; ++i) {
            f32 out_tangent = v0[components + i];
            f32 in_tangent = *(v1 + i - components);
            out_value[i] = (2.0f * s3 - 3.0f * s2 + 1.0f) * v0[i] + span * (s3 - 2.0f * s2 + s) * out_tangent +
                           (-2.0f * s3 + 3.0f * s2) * v1[i] + span * (s3 - s2) * in_tangent;
        }
    } else if (channel->path == ANIMATION_PATH_ROTATION) {
        Quaternion q = Quaternion_slerp((Quaternion){{{v0[0], v0[1], v0[2], v0[3]}}}, (Quaternion){{{v1[0], v1[1], v1[2], v1[3]}}}, s);
        for (u32 i = 0; i < components; ++i) {
            out_value[i] = q.elements[i];
        }
    } else {
        for (u32 i = 0; i < components; ++i) {
            out_value[i] = v0[i] + (v1[i] - v0[i]) * s;
        }
    }
}

void animation_clip_sample(const SKELETON* skeleton, const ANIMATION_CLIP* clip, f32 time, JOINT_POSE* out_pose) {
    animation_pose_rest(skeleton, out_pose);
    for (u32 i = 0; i < clip->channel_count; ++i) {
        const ANIMATION_CHANNEL* channel = &clip->channels[i];
        f32 value[4];
        channel_sample(channel, time, value);
        JOINT_POSE* joint = &out_pose[channel->joint];
        switch (channel->path) {
            case ANIMATION_PATH_TRANSLATION:
                joint->translation = Vector3_create(value[0], value[1], value[2]);
                break;
            case ANIMATION_PATH_ROTATION:
                joint->rotation = Quaternion_normalize((Quaternion){{{value[0], value[1], value[2], value[3]}}});
                break;
            case ANIMATION_PATH_SCALE:
                joint->scale = Vector3_create(value[0], value[1], value[2]);
                break;
        }
    }
}

static Vector3 vector3_lerp(Vector3 from, Vector3 to, f32 weight) {
    return Vector3_add(from, Vector3_multiply_scalar(Vector3_sub(to, from), weight));
}

void animation_pose_blend(u32 joint_count, const JOINT_POSE* from, const JOINT_POSE* to, f32 weight, JOINT_POSE* out_pose) {
    for (u32 i = 0; i < joint_count; ++i) {
        out_pose[i].translation = vector3_lerp(from[i].translation, to[i].translation, weight);
        out_pose[i].rotation = Quaternion_slerp(from[i].rotation, to[i].rotation, weight);
        out_pose[i].scale = vector3_lerp(from[i].scale, to[i].scale, weight);
    }
}

void animation_pose_matrices(const SKELETON* skeleton, const JOINT_POSE* pose, Matrice4* out_joint_matrices, Matrice4* out_skin_matrices) {
    for (u32 i = 0; i < skeleton->joint_count; ++i) {
        const SKELETON_JOINT* joint = &skeleton->joints[i];
        // Scale, then rotate, then move. Quaternion_to_Matrice4() turns the other way round than
        // glTF's rotations when used in this order, hence the conjugate.
        Matrice4 local = Matrice4_multiply(Matrice4_scale(pose[i].scale), Quaternion_to_Matrice4(Quaternion_conjugate(pose[i].rotation)));
        local = Matrice4_multiply(local, Matrice4_translation(pose[i].translation));
        local = Matrice4_multiply(local, joint->parent_offset);
        // Parents come first, so theirs is ready.
        out_joint_matrices[i] = joint->parent < 0 ? local : Matrice4_multiply(local, out_joint_matrices[joint->parent]);
        if (out_skin_matrices) {
            out_skin_matrices[i] = Matrice4_multiply(joint->inverse_bind, out_joint_matrices[i]);
        }
    }
}

void animation_player_init(ANIMATION_PLAYER* player) {
    yzero_memory(player, sizeof(ANIMATION_PLAYER));
    player->current.clip = -1;
    player->previous.clip = -1;
    player->speed = 1.0f;
}

b8 animation_player_play(ANIMATION_PLAYER* player, const SKELETON* skeleton, i32 clip, b8 loop, f32 fade_seconds) {
    if (clip < -1 || clip >= (i32)skeleton->clip_count) {
        return false;
    }
    player->previous = player->current;
    player->current.clip = clip;
    player->current.time = 0.0f;
    player->current.loop = loop;
    player->fade_time = 0.0f;
    player->fade_duration = fade_seconds > 0.0f ? fade_seconds : 0.0f;
    return true;
}

static void layer_advance(ANIMATION_LAYER* layer, const SKELETON* skeleton, f32 delta) {
    if (layer->clip < 0) {
        return;
    }
    f32 duration = skeleton->clips[layer->clip].duration;
    layer->time += delta;
    if (duration <= 0.0f) {
        layer->time = 0.0f;
    } else if (layer->loop) {
        layer->time = fmodf(layer->time, duration);
        if (layer->time < 0.0f) {
            layer->time += duration;
        }
    } else {
        layer->time = YCLAMP(layer->time, 0.0f, duration);
    }
}

void animation_player_update(ANIMATION_PLAYER* player, const SKELETON* skeleton, f32 delta_seconds) {
    layer_advance(&player->current, skeleton, delta_seconds * player->speed);
    if (player->fade_time < player->fade_duration) {
        layer_advance(&player->previous, skeleton, delta_seconds * player->speed);
        player->fade_time += delta_seconds;
    }
}

static void layer_pose(const ANIMATION_LAYER* layer, const SKELETON* skeleton, JOINT_POSE* out_pose) {
    if (layer->clip < 0) {
        animation_pose_rest(skeleton, out_pose);
    } else {
        animation_clip_sample(skeleton, &skeleton->clips[layer->clip], layer->time, out_pose);
    }
}

void animation_player_pose(const ANIMATION_PLAYER* player, const SKELETON* skeleton, JOINT_POSE* scratch, JOINT_POSE* out_pose) {
    layer_pose(&player->current, skeleton, out_pose);
    if (player->fade_time < player->fade_duration) {
        layer_pose(&player->previous, skeleton, scratch);
        animation_pose_blend(skeleton->joint_count, scratch, out_pose, player->fade_time / player->fade_duration, out_pose);
    }
}
