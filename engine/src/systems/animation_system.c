#include "animation_system.h"

#include "core/ymemory.h"
#include "math/ymath.h"
#include "memory/scratch_arena.h"
#include "systems/animation_clip.h"
#include "systems/job_system.h"

#include <math.h>  // fmodf

#define ANIMATION_STACK_MAX_JOINTS 128U

void skeleton_destroy(SKELETON* skeleton) {
    if (!skeleton) {
        return;
    }
    for (u32 c = 0; c < skeleton->clip_count; ++c) {
        animation_clip_free(&skeleton->clips[c]);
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
        // One made in code may be for another skeleton.
        if (channel->joint >= skeleton->joint_count || !channel->key_count) continue;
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
        // Scale, then rotate, then move.
        Matrice4 local = Matrice4_multiply(Matrice4_scale(pose[i].scale), Quaternion_to_Matrice4(pose[i].rotation));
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

#define ROUNDS_MAX 1000.0f

// From low to high, or the other way round. Each side counts or doesn't.
static void events_tell(const ANIMATION_CLIP* clip, f32 low, b8 with_low, f32 high, b8 with_high, b8 is_backwards, PFN_ANIMATION_EVENT on_event, void* user_data) {
    for (u32 i = 0; i < clip->event_count; ++i) {
        const ANIMATION_EVENT* event = &clip->events[is_backwards ? clip->event_count - 1 - i : i];
        const b8 is_above = with_low ? event->time >= low : event->time > low;
        const b8 is_below = with_high ? event->time <= high : event->time < high;
        if (is_above && is_below) on_event(event, user_data);
    }
}

b8 animation_layer_advance(ANIMATION_LAYER* layer, const ANIMATION_CLIP* clip, f32 delta_seconds, PFN_ANIMATION_EVENT on_event, void* user_data) {
    const f32 duration = clip->duration, from = layer->time;
    const b8 is_backwards = delta_seconds < 0.0f;
    if (!clip->event_count) on_event = 0;
    if (duration <= 0.0f) {
        layer->time = 0.0f;
        return !layer->loop;
    }
    if (!layer->loop) {
        layer->time = YCLAMP(from + delta_seconds, 0.0f, duration);
        if (delta_seconds == 0.0f) return false;
        const b8 is_over = is_backwards ? layer->time <= 0.0f : layer->time >= duration;
        if (!on_event || (is_backwards ? from <= 0.0f : from >= duration)) return is_over;
        if (is_backwards) events_tell(clip, layer->time, is_over, from, true, true, on_event, user_data);
        else events_tell(clip, from, true, layer->time, is_over, false, on_event, user_data);
        return is_over;
    }

    const f32 goal = from + delta_seconds;
    layer->time = fmodf(goal, duration);
    if (layer->time < 0.0f) {
        layer->time += duration;
    }
    if (!on_event || delta_seconds == 0.0f) return false;
    // Where the clip begins again, both of its ends are passed.
    const f32 way = is_backwards ? layer->time - goal : goal - layer->time;
    const u32 rounds = (u32)YMIN(way / duration + 0.5f, ROUNDS_MAX);
    if (is_backwards) {
        for (u32 i = 0; i < rounds; ++i) events_tell(clip, 0.0f, true, i ? duration : from, true, true, on_event, user_data);
        events_tell(clip, layer->time, false, rounds ? duration : from, true, true, on_event, user_data);
    } else {
        for (u32 i = 0; i < rounds; ++i) events_tell(clip, i ? 0.0f : from, true, duration, true, false, on_event, user_data);
        events_tell(clip, rounds ? 0.0f : from, true, layer->time, false, false, on_event, user_data);
    }
    return false;
}

b8 animation_player_update_events(ANIMATION_PLAYER* player, const SKELETON* skeleton, f32 delta_seconds, PFN_ANIMATION_EVENT on_event, void* user_data) {
    const f32 delta = delta_seconds * player->speed;
    const b8 is_over = player->current.clip >= 0 && animation_layer_advance(&player->current, &skeleton->clips[player->current.clip], delta, on_event, user_data);
    if (player->fade_time < player->fade_duration) {
        if (player->previous.clip >= 0) animation_layer_advance(&player->previous, &skeleton->clips[player->previous.clip], delta, 0, 0);
        player->fade_time += delta_seconds;
    }
    return is_over;
}

void animation_player_update(ANIMATION_PLAYER* player, const SKELETON* skeleton, f32 delta_seconds) {
    animation_player_update_events(player, skeleton, delta_seconds, 0, 0);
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

typedef struct ANIMATION_BATCH_CTX {
    ANIMATION_BATCH_ITEM* items;
    f32 delta_seconds;
} ANIMATION_BATCH_CTX;

static void animation_item_evaluate(
    ANIMATION_BATCH_ITEM* item,
    f32 delta_seconds,
    JOINT_POSE* stack_pose,
    JOINT_POSE* stack_scratch,
    Matrice4* stack_joints) {
    const SKELETON* skeleton = item->skeleton;
    ANIMATION_PLAYER* player = item->player;
    if (!skeleton || !player || skeleton->joint_count == 0) {
        item->evaluated = false;
        return;
    }

    b8 is_moving = delta_seconds != 0.0f &&
                   ((player->current.clip >= 0 && player->speed != 0.0f) || player->fade_time < player->fade_duration);
    if (is_moving) {
        f32 time_before = player->current.time;
        b8 is_fading = player->fade_time < player->fade_duration;
        animation_player_update(player, skeleton, delta_seconds);
        // An animation that doesn't loop stands still at its end.
        is_moving = is_fading || player->current.time != time_before;
    }
    if (!is_moving && !item->force_evaluate) {
        item->evaluated = false;
        return;
    }

    u32 joint_count = skeleton->joint_count;
    b8 need_pose_buf = (item->out_pose == 0);
    const b8 fades_from_pose = item->fade_from && player->fade_time < player->fade_duration;
    b8 need_scratch_buf = (player->fade_time < player->fade_duration);
    b8 need_matrices = (item->out_joint_matrices != 0 || item->out_skin_matrices != 0);
    b8 need_joint_mat_buf = (need_matrices && item->out_joint_matrices == 0);

    JOINT_POSE* pose = item->out_pose;
    JOINT_POSE* scratch = 0;
    Matrice4* joint_matrices = item->out_joint_matrices;
    SCRATCH_SCOPE scope = {0};

    if (need_pose_buf || need_scratch_buf || need_joint_mat_buf) {
        if (joint_count <= ANIMATION_STACK_MAX_JOINTS) {
            if (need_pose_buf) {
                pose = stack_pose;
            }
            if (need_scratch_buf) {
                scratch = stack_scratch;
            }
            if (need_joint_mat_buf) {
                joint_matrices = stack_joints;
            }
        } else {
            scope = scratch_arena_begin(0);
            if (!scope.arena) {
                item->evaluated = false;
                return;
            }
            if (need_pose_buf) {
                pose = scratch_allocate_aligned(&scope, (u64)sizeof(JOINT_POSE) * joint_count, 16);
                if (!pose) {
                    scratch_arena_end(scope);
                    item->evaluated = false;
                    return;
                }
            }
            if (need_scratch_buf) {
                scratch = scratch_allocate_aligned(&scope, (u64)sizeof(JOINT_POSE) * joint_count, 16);
                if (!scratch) {
                    scratch_arena_end(scope);
                    item->evaluated = false;
                    return;
                }
            }
            if (need_joint_mat_buf) {
                joint_matrices = scratch_allocate_aligned(&scope, (u64)sizeof(Matrice4) * joint_count, 16);
                if (!joint_matrices) {
                    scratch_arena_end(scope);
                    item->evaluated = false;
                    return;
                }
            }
        }
    }

    if (fades_from_pose) {
        layer_pose(&player->current, skeleton, scratch);
        animation_pose_blend(joint_count, item->fade_from, scratch, player->fade_time / player->fade_duration, pose);
    } else {
        animation_player_pose(player, skeleton, scratch, pose);
    }
    if (need_matrices) {
        animation_pose_matrices(skeleton, pose, joint_matrices, item->out_skin_matrices);
    }

    if (scope.arena) {
        scratch_arena_end(scope);
    }
    item->evaluated = true;
}

static void animation_batch_range(u32 start, u32 end, void* ctx_ptr, u32 worker_index) {
    (void)worker_index;
    ANIMATION_BATCH_CTX* ctx = (ANIMATION_BATCH_CTX*)ctx_ptr;
    JOINT_POSE stack_pose[ANIMATION_STACK_MAX_JOINTS];
    JOINT_POSE stack_scratch[ANIMATION_STACK_MAX_JOINTS];
    Matrice4 stack_joints[ANIMATION_STACK_MAX_JOINTS];

    for (u32 i = start; i < end; ++i) {
        animation_item_evaluate(&ctx->items[i], ctx->delta_seconds, stack_pose, stack_scratch, stack_joints);
    }
}

void animation_batch_evaluate(
    ANIMATION_BATCH_ITEM* items,
    u32 count,
    f32 delta_seconds,
    u32 grain,
    u32 owner_tag) {
    if (!items || count == 0) {
        return;
    }
    u32 g = grain ? grain : ANIMATION_BATCH_DEFAULT_GRAIN;
    u32 tag = owner_tag ? owner_tag : ANIMATION_JOB_OWNER_TAG;
    ANIMATION_BATCH_CTX ctx = {
        .items = items,
        .delta_seconds = delta_seconds,
    };
    job_parallel_for(count, g, animation_batch_range, &ctx, tag);
}
