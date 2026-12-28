#include "animation_clip.h"

#include "core/ymemory.h"
#include "math/ymath.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define SAME_TIME 0.00001f

u32 animation_joint_find(const SKELETON* skeleton, const char* name) {
    for (u32 i = 0; skeleton && name && i < skeleton->joint_count; ++i) if (strcmp(skeleton->joints[i].name, name) == 0) return i;
    return INVALID_ID;
}

i32 animation_clip_find(const SKELETON* skeleton, const char* name) {
    for (u32 i = 0; skeleton && name && i < skeleton->clip_count; ++i) if (strcmp(skeleton->clips[i].name, name) == 0) return (i32)i;
    return -1;
}

void animation_clip_init(ANIMATION_CLIP* out_clip, const char* name) {
    *out_clip = (ANIMATION_CLIP){0};
    snprintf(out_clip->name, sizeof(out_clip->name), "%s", name);
}

static void channel_free(ANIMATION_CHANNEL* channel) {
    if (channel->times) yfree(channel->times);
    if (channel->values) yfree(channel->values);
}

void animation_clip_free(ANIMATION_CLIP* clip) {
    for (u32 i = 0; i < clip->channel_count; ++i) channel_free(&clip->channels[i]);
    if (clip->channels) yfree(clip->channels);
    if (clip->events) yfree(clip->events);
    *clip = (ANIMATION_CLIP){0};
}

// The numbers of one key.
static u32 key_size(const ANIMATION_CHANNEL* channel) {
    return (channel->path == ANIMATION_PATH_ROTATION ? 4U : 3U) * (channel->interpolation == ANIMATION_INTERPOLATION_CUBIC ? 3U : 1U);
}

// A copy of a list with `added` more items before `place`. 0 without memory.
static void* list_make(const void* items, u32 count, u64 size, u32 place, u32 added) {
    u8* made = yallocate_aligned((count + added) * size, 8, MEMORY_TAG_ARRAY);
    if (!made) return 0;
    if (place) memcpy(made, items, place * size);
    if (added) memset(made + place * size, 0, added * size);
    if (count > place) memcpy(made + (place + added) * size, (const u8*)items + place * size, (count - place) * size);
    return made;
}

b8 animation_clip_copy(const ANIMATION_CLIP* clip, ANIMATION_CLIP* out_clip) {
    *out_clip = (ANIMATION_CLIP){.duration = clip->duration};
    memcpy(out_clip->name, clip->name, sizeof(clip->name));
    if (clip->event_count) {
        out_clip->events = list_make(clip->events, clip->event_count, sizeof(ANIMATION_EVENT), 0, 0);
        if (!out_clip->events) return false;
        out_clip->event_count = clip->event_count;
    }
    if (!clip->channel_count) return true;
    out_clip->channels = yallocate_aligned(sizeof(ANIMATION_CHANNEL) * clip->channel_count, 8, MEMORY_TAG_ARRAY);
    for (u32 i = 0; out_clip->channels && i < clip->channel_count; ++i) {
        ANIMATION_CHANNEL channel = clip->channels[i];
        channel.times = list_make(channel.times, channel.key_count, sizeof(f32), 0, 0);
        channel.values = list_make(channel.values, channel.key_count, sizeof(f32) * key_size(&channel), 0, 0);
        out_clip->channels[out_clip->channel_count++] = channel;
        if (!channel.times || !channel.values) break;
        if (i + 1 == clip->channel_count) return true;
    }
    animation_clip_free(out_clip);
    return false;
}

u32 animation_clip_channel_find(const ANIMATION_CLIP* clip, u32 joint, E_ANIMATION_PATH path) {
    for (u32 i = 0; i < clip->channel_count; ++i) if (clip->channels[i].joint == joint && clip->channels[i].path == (u32)path) return i;
    return INVALID_ID;
}

b8 animation_clip_key_set(ANIMATION_CLIP* clip, u32 joint, E_ANIMATION_PATH path, f32 time, const f32* value) {
    const u32 components = path == ANIMATION_PATH_ROTATION ? 4U : 3U;
    if (joint == INVALID_ID || !(time >= 0.0f) || !isfinite(time)) return false;
    for (u32 i = 0; i < components; ++i) if (!isfinite(value[i])) return false;

    u32 number = animation_clip_channel_find(clip, joint, path);
    ANIMATION_CHANNEL made = {.joint = joint, .path = (u32)path, .interpolation = ANIMATION_INTERPOLATION_LINEAR};
    if (number != INVALID_ID) made = clip->channels[number];
    const u32 size = key_size(&made), before = made.interpolation == ANIMATION_INTERPOLATION_CUBIC ? components : 0U;
    u32 key = 0;
    while (key < made.key_count && made.times[key] < time - SAME_TIME) ++key;
    if (key < made.key_count && made.times[key] <= time + SAME_TIME) {
        memcpy(made.values + (u64)key * size + before, value, sizeof(f32) * components);
        return true;
    }

    f32* times = list_make(made.times, made.key_count, sizeof(f32), key, 1);
    f32* values = list_make(made.values, made.key_count, sizeof(f32) * size, key, 1);
    ANIMATION_CHANNEL* channels = number == INVALID_ID ? list_make(clip->channels, clip->channel_count, sizeof(ANIMATION_CHANNEL), clip->channel_count, 1) : clip->channels;
    if (!times || !values || !channels) {
        if (times) yfree(times);
        if (values) yfree(values);
        if (channels && channels != clip->channels) yfree(channels);
        return false;
    }
    if (channels != clip->channels) {
        if (clip->channels) yfree(clip->channels);
        clip->channels = channels;
        number = clip->channel_count++;
    }
    channel_free(&made);
    times[key] = time;
    memcpy(values + (u64)key * size + before, value, sizeof(f32) * components);
    made.times = times;
    made.values = values;
    ++made.key_count;
    clip->channels[number] = made;
    clip->duration = YMAX(clip->duration, time);
    return true;
}

b8 animation_clip_key_remove(ANIMATION_CLIP* clip, u32 channel, u32 key) {
    if (channel >= clip->channel_count || key >= clip->channels[channel].key_count) return false;
    ANIMATION_CHANNEL* changed = &clip->channels[channel];
    if (changed->key_count == 1) {
        channel_free(changed);
        --clip->channel_count;
        memmove(changed, changed + 1, sizeof(ANIMATION_CHANNEL) * (clip->channel_count - channel));
        return true;
    }
    // In place: the lists are larger than they need to be until the next key is set.
    const u32 size = key_size(changed), after = --changed->key_count - key;
    memmove(changed->times + key, changed->times + key + 1, sizeof(f32) * after);
    memmove(changed->values + (u64)key * size, changed->values + (u64)(key + 1) * size, sizeof(f32) * size * after);
    return true;
}

b8 animation_clip_event_add(ANIMATION_CLIP* clip, const ANIMATION_EVENT* event) {
    if (!(event->time >= 0.0f) || !isfinite(event->time)) return false;
    u32 place = clip->event_count;
    while (place && clip->events[place - 1].time > event->time) --place;
    ANIMATION_EVENT* events = list_make(clip->events, clip->event_count, sizeof(ANIMATION_EVENT), place, 1);
    if (!events) return false;
    events[place] = *event;
    events[place].name[SKELETON_NAME_MAX_LENGTH - 1] = 0;
    if (clip->events) yfree(clip->events);
    clip->events = events;
    ++clip->event_count;
    clip->duration = YMAX(clip->duration, event->time);
    return true;
}

b8 animation_clip_event_remove(ANIMATION_CLIP* clip, u32 event) {
    if (event >= clip->event_count) return false;
    memmove(clip->events + event, clip->events + event + 1, sizeof(ANIMATION_EVENT) * (--clip->event_count - event));
    return true;
}

u32 animation_socket_find(const SKELETON* skeleton, const char* name) {
    for (u32 i = 0; skeleton && name && i < skeleton->socket_count; ++i) {
        if (strcmp(skeleton->sockets[i].name, name) == 0) return i;
    }
    return INVALID_ID;
}

Matrice4 animation_socket_local_matrix(const SKELETON_SOCKET* socket) {
    if (!socket) return Matrice4_identity();
    const Matrice4 sr = Matrice4_multiply(Matrice4_scale(socket->scale), Quaternion_to_Matrice4(Quaternion_normalize(socket->rotation)));
    return Matrice4_multiply(sr, Matrice4_translation(socket->position));
}

b8 animation_socket_add(SKELETON* skeleton, const SKELETON_SOCKET* socket) {
    if (!skeleton || !socket || !socket->name[0] || socket->joint >= skeleton->joint_count) return false;
    const u32 existing = animation_socket_find(skeleton, socket->name);
    if (existing != INVALID_ID) {
        skeleton->sockets[existing] = *socket;
        skeleton->sockets[existing].name[SKELETON_NAME_MAX_LENGTH - 1] = 0;
        return true;
    }
    SKELETON_SOCKET* list = list_make(skeleton->sockets, skeleton->socket_count, sizeof(SKELETON_SOCKET), skeleton->socket_count, 1);
    if (!list) return false;
    list[skeleton->socket_count] = *socket;
    list[skeleton->socket_count].name[SKELETON_NAME_MAX_LENGTH - 1] = 0;
    if (skeleton->sockets) yfree(skeleton->sockets);
    skeleton->sockets = list;
    ++skeleton->socket_count;
    return true;
}
