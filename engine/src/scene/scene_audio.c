#include "scene_audio.h"

#include "assets/asset_types.h"
#include "audio/audio_system.h"
#include "audio/yaudio_bus.h"
#include "audio/yaudio_clip.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "input/input.h"
#include "math/ymath.h"
#include "renderer/camera.h"
#include "scene_sync.h"
#include "yworld_internal.h"

#include <math.h>
#include <stdlib.h>

#define SILENT 0.0005f     // Nobody hears what is quieter.
#define PAN_MAX 0.9f       // A bit is always on the other side: with headphones, nothing at all there is unpleasant.
#define KEEP_FACTOR 1.25f  // Two that are about as loud don't take each other's voice in every frame.

// Sounds stay loaded until the end, so that nothing has to wait for them twice. Long ones are streamed, and take little.
typedef struct SOUND_KEPT {
    ASSET_ID id;
    SOUND_HANDLE handle;
    b8 is_usable;
} SOUND_KEPT;

typedef struct PLAYING {
    ENTITY_HANDLE entity;  // ENTITY_HANDLE_INVALID: it belongs to none
    AUDIO_SOURCE_COMP source;
    Vector3 position;
    b8 has_position;
    u32 sound;
    u64 serial;  // Rises with each that is started.
    b8 is_new;
    b8 is_paused;
    b8 wants_voice;
    b8 is_streamed;
    YAUDIO_VOICE_HANDLE voice;
    f64 frame;  // Where it is in the clip, while it has no voice.
    f32 gain, pan;
    // What the voice has.
    f32 voice_gain, voice_pan, voice_pitch;
    yname voice_bus;
    b8 voice_loops;
} PLAYING;

// One that wants a voice, for giving them out by loudness.
typedef struct RANKED {
    f32 rank;
    u32 index;
    u64 serial;
} RANKED;

struct SCENE_AUDIO {
    SCENE_TREE* tree;
    struct Camera* camera;
    YAUDIO_CONTEXT* context;  // The program's, as sounds from files belong to it. 0 without the audio system.
    b8 leaves_output_closed;
    b8 has_tried_output;

    ENTITY_HANDLE listener;
    Vector3 ear_position;
    Vector3 ear_right;

    SOUND_KEPT* sounds;
    u32 sound_count, sound_capacity;
    PLAYING* playing;
    RANKED* order;  // As much room as `playing`.
    u32 playing_count, playing_capacity;
    u64 next_serial;
};

//START Creating and destroying

SCENE_AUDIO* scene_audio_create(const SCENE_AUDIO_CONFIG* config) {
    SCENE_AUDIO* audio = yallocate(sizeof(SCENE_AUDIO), MEMORY_TAG_AUDIO);
    if (!audio) return 0;
    *audio = (SCENE_AUDIO){.tree = config->tree, .camera = config->camera, .context = audio_system_context(), .leaves_output_closed = config->leaves_output_closed,
                           .listener = ENTITY_HANDLE_INVALID, .ear_right = {{{1, 0, 0}}}};
    return audio;
}

static void voice_end(SCENE_AUDIO* audio, PLAYING* playing) {
    if (playing->voice.generation) yaudio_voice_stop(audio->context, playing->voice);
    playing->voice = YAUDIO_INVALID_VOICE;
}

void scene_audio_destroy(SCENE_AUDIO* audio) {
    if (!audio) return;
    for (u32 i = 0; i < audio->playing_count; ++i) voice_end(audio, &audio->playing[i]);
    for (u32 i = 0; i < audio->sound_count; ++i) if (audio->sounds[i].is_usable) sound_release(audio->sounds[i].handle);
    yworld_tag_clear(audio->tree->world, audio->tree->audio_seen);  // Somebody else can start from the beginning.
    yfree(audio->sounds);
    yfree(audio->playing);
    yfree(audio->order);
    yfree(audio);
}

//END Creating and destroying

//START Starting and stopping

// Twice as large, or false with everything as it was.
static b8 grow(void** items, u32 count, u32 capacity, u64 item_size) {
    void* more = yallocate(capacity * item_size, MEMORY_TAG_AUDIO);
    if (!more) return false;
    if (count) ycopy_memory(more, *items, count * item_size);
    yfree(*items);
    *items = more;
    return true;
}

// False if it can't be used, which the log has told once.
static b8 sound_find(SCENE_AUDIO* audio, ASSET_ID id, u32* out_sound) {
    for (u32 i = 0; i < audio->sound_count; ++i) {
        if (!asset_id_equal(audio->sounds[i].id, id)) continue;
        *out_sound = i;
        return audio->sounds[i].is_usable;
    }
    if (audio->sound_count == audio->sound_capacity) {
        const u32 capacity = audio->sound_capacity ? audio->sound_capacity * 2 : 16;
        if (!grow((void**)&audio->sounds, audio->sound_count, capacity, sizeof(SOUND_KEPT))) return false;
        audio->sound_capacity = capacity;
    }
    SOUND_KEPT* sound = &audio->sounds[audio->sound_count];
    *sound = (SOUND_KEPT){.id = id};
    char name[256];
    if (scene_sync_asset_name_get(id, ASSET_TYPE_AUDIO, "AudioSource", "sound", "sounds", name)) {
        sound->handle = sound_acquire(name);
        sound->is_usable = true;
    }
    *out_sound = audio->sound_count++;
    return sound->is_usable;
}

static b8 playing_add(SCENE_AUDIO* audio, ENTITY_HANDLE entity, const AUDIO_SOURCE_COMP* source, Vector3 position, b8 has_position) {
    u32 sound;
    if (!audio->context || !asset_id_is_valid(source->sound) || !sound_find(audio, source->sound, &sound)) return false;
    if (audio->playing_count == audio->playing_capacity) {
        const u32 capacity = audio->playing_capacity ? audio->playing_capacity * 2 : 64;
        if (!grow((void**)&audio->order, 0, capacity, sizeof(RANKED)) || !grow((void**)&audio->playing, audio->playing_count, capacity, sizeof(PLAYING))) return false;
        audio->playing_capacity = capacity;
    }
    audio->playing[audio->playing_count++] = (PLAYING){.entity = entity, .source = *source, .position = position, .has_position = has_position, .sound = sound, .serial = ++audio->next_serial, .is_new = true};
    return true;
}

static void playing_remove(SCENE_AUDIO* audio, u32 index) {
    voice_end(audio, &audio->playing[index]);
    audio->playing[index] = audio->playing[--audio->playing_count];
}

static b8 is_of(const PLAYING* playing, ENTITY_HANDLE entity) {
    return entity_handle_is_valid(playing->entity) && entity_handle_equals(playing->entity, entity);
}

b8 scene_audio_play(SCENE_AUDIO* audio, ENTITY_HANDLE entity) {
    if (!audio) return false;
    const AUDIO_SOURCE_COMP* source = yworld_get(audio->tree->world, entity, audio->tree->audio_source);
    if (!source || !playing_add(audio, entity, source, Vector3_zero(), false)) return false;
    // Not the new one, which is the last.
    const u32 others_max = source->max_voices > 1 ? source->max_voices - 1 : 0;
    for (;;) {
        u32 count = 0, oldest = 0;
        for (u32 i = 0; i + 1 < audio->playing_count; ++i) {
            if (!is_of(&audio->playing[i], entity)) continue;
            if (!count++ || audio->playing[i].serial < audio->playing[oldest].serial) oldest = i;
        }
        if (count <= others_max) return true;
        // The new one stays the last.
        voice_end(audio, &audio->playing[oldest]);
        for (u32 i = oldest; i + 1 < audio->playing_count; ++i) audio->playing[i] = audio->playing[i + 1];
        --audio->playing_count;
    }
}

b8 scene_audio_play_once(SCENE_AUDIO* audio, const AUDIO_SOURCE_COMP* source, Vector3 position) {
    if (!audio || !source) return false;
    AUDIO_SOURCE_COMP once = *source;
    once.is_looping = false;
    return playing_add(audio, ENTITY_HANDLE_INVALID, &once, position, true);
}

b8 scene_audio_stop(SCENE_AUDIO* audio, ENTITY_HANDLE entity) {
    b8 has_any = false;
    for (u32 i = audio ? audio->playing_count : 0; i--;) {
        if (!is_of(&audio->playing[i], entity)) continue;
        playing_remove(audio, i);
        has_any = true;
    }
    return has_any;
}

void scene_audio_pause(SCENE_AUDIO* audio, ENTITY_HANDLE entity, b8 is_paused) {
    for (u32 i = 0; audio && i < audio->playing_count; ++i) {
        if (!entity_handle_is_valid(entity) || is_of(&audio->playing[i], entity)) audio->playing[i].is_paused = is_paused;
    }
}

b8 scene_audio_is_playing(const SCENE_AUDIO* audio, ENTITY_HANDLE entity) {
    for (u32 i = 0; audio && i < audio->playing_count; ++i) if (is_of(&audio->playing[i], entity)) return true;
    return false;
}

SCENE_AUDIO_STATS scene_audio_stats(const SCENE_AUDIO* audio) {
    SCENE_AUDIO_STATS stats = {0};
    if (!audio) return stats;
    stats.playing = audio->playing_count;
    for (u32 i = 0; i < audio->playing_count; ++i) stats.heard += audio->playing[i].voice.generation != 0;
    return stats;
}

//END Starting and stopping

//START Every frame

static Vector3 axis_get(const Matrice4* matrix, u32 axis) {
    return (Vector3){{{matrix->data[axis * 4], matrix->data[axis * 4 + 1], matrix->data[axis * 4 + 2]}}};
}

static void ear_set(SCENE_AUDIO* audio, Vector3 position, Vector3 right) {
    audio->ear_position = position;
    // A scale of 0 has no direction. The one before stays.
    if (Vector3_length_squared(right) > 0.0000001f) audio->ear_right = Vector3_normalized(right);
}

static b8 listener_use(SCENE_AUDIO* audio, ENTITY_HANDLE entity) {
    const SCENE_TREE* tree = audio->tree;
    const AUDIO_LISTENER_COMP* listener = yworld_get(tree->world, entity, tree->audio_listener);
    const WORLD_TRANSFORM_COMP* place = yworld_get(tree->world, entity, tree->world_transform);
    if (!listener || !listener->is_active || !place) return false;
    audio->listener = entity;
    ear_set(audio, axis_get(&place->matrix, 3), axis_get(&place->matrix, 0));
    return true;
}

static void ear_update(SCENE_AUDIO* audio) {
    const SCENE_TREE* tree = audio->tree;
    // The one that was used, until it isn't active anymore. Then any other.
    if (entity_handle_is_valid(audio->listener) && listener_use(audio, audio->listener)) return;
    audio->listener = ENTITY_HANDLE_INVALID;
    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->audio_listener, tree->world_transform}});
    while (yquery_next(&query)) {
        for (u32 i = 0; i < query.count; ++i) {
            if (!listener_use(audio, query.entities[i])) continue;
            yquery_end(&query);
            return;
        }
    }
    if (!audio->camera) return;
    const Matrice4 place = Matrice4_inverse(camera_view_get(audio->camera));
    Vector3 position = axis_get(&place, 3), right = axis_get(&place, 0);
    Vector3 head;
    Quaternion turn;
    if (input_xr_active() && input_get_xr_head(&head, &turn)) {
        // As the eyes are placed: in the camera's space.
        const Vector3 up = axis_get(&place, 1), back = axis_get(&place, 2);
        const Vector3 across = {{{1.0f - 2.0f * (turn.y * turn.y + turn.z * turn.z), 2.0f * (turn.x * turn.y + turn.w * turn.z), 2.0f * (turn.x * turn.z - turn.w * turn.y)}}};
        const Vector3 parts[2] = {head, across};
        Vector3 moved[2];
        for (u32 i = 0; i < 2; ++i) moved[i] = Vector3_add(Vector3_multiply_scalar(right, parts[i].x), Vector3_add(Vector3_multiply_scalar(up, parts[i].y), Vector3_multiply_scalar(back, parts[i].z)));
        position = Vector3_add(position, moved[0]);
        right = moved[1];
    }
    ear_set(audio, position, right);
}

f32 scene_audio_falloff(const AUDIO_SOURCE_COMP* source, f32 distance) {
    const f32 nearest = source->min_distance > 0.01f ? source->min_distance : 0.01f;
    const f32 farthest = source->max_distance;
    if (distance <= nearest) return 1.0f;
    const b8 has_end = farthest > 0.0f;
    if (has_end && distance >= farthest) return 0.0f;
    const f32 way = has_end ? (distance - nearest) / (farthest - nearest) : 0.0f;
    if (source->falloff == AUDIO_FALLOFF_LINEAR && has_end) return 1.0f - way;
    // Half as loud at twice the distance, and to nothing towards the end.
    return nearest / distance * (1.0f - way * way * way * way);
}

static void place_update(const SCENE_AUDIO* audio, PLAYING* playing) {
    const AUDIO_SOURCE_COMP* source = &playing->source;
    playing->gain = isfinite(source->volume) && source->volume > 0.0f ? source->volume : 0.0f;
    playing->pan = 0.0f;
    if (!source->is_3d || !playing->has_position) return;
    const Vector3 way = Vector3_sub(playing->position, audio->ear_position);
    const f32 distance = Vector3_length(way);
    if (!isfinite(distance)) {
        playing->gain = 0.0f;
        return;
    }
    playing->gain *= scene_audio_falloff(source, distance);
    // Close to the ear it is around it, and doesn't jump from one side to the other.
    const f32 side = Vector3_dot(way, audio->ear_right) / YMAX(distance, YMAX(source->min_distance, 0.01f));
    playing->pan = YMIN(YMAX(side, -1.0f), 1.0f) * PAN_MAX;
}

static f32 pitch_get(const PLAYING* playing) {
    const f32 pitch = playing->source.pitch;
    return pitch > YAUDIO_PITCH_MIN ? YMIN(pitch, YAUDIO_PITCH_MAX) : YAUDIO_PITCH_MIN;
}

// New sources get their sounds loaded, and those that want it start.
static void new_sources_update(SCENE_AUDIO* audio) {
    SCENE_TREE* tree = audio->tree;
    YQUERY gone = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->audio_seen}, .without = {tree->audio_source}});
    while (yquery_next(&gone)) for (u32 i = 0; i < gone.count; ++i) yworld_remove(tree->world, gone.entities[i], tree->audio_seen);

    YQUERY query = yquery_begin(tree->world, &(YQUERY_DESC){.with = {tree->audio_source}, .without = {tree->audio_seen}});
    while (yquery_next(&query)) {
        const AUDIO_SOURCE_COMP* sources = yquery_column(&query, tree->audio_source);
        for (u32 i = 0; i < query.count; ++i) {
            const ENTITY_HANDLE entity = query.entities[i];
            u32 sound;
            if (asset_id_is_valid(sources[i].sound)) sound_find(audio, sources[i].sound, &sound);
            if (sources[i].plays_at_start && !scene_audio_is_playing(audio, entity)) scene_audio_play(audio, entity);
            yworld_add(tree->world, entity, tree->audio_seen, 0);
        }
    }
}

// False if it is over.
static b8 playing_update(SCENE_AUDIO* audio, PLAYING* playing, f32 delta_time) {
    const SCENE_TREE* tree = audio->tree;
    if (entity_handle_is_valid(playing->entity)) {
        const AUDIO_SOURCE_COMP* source = yworld_get(tree->world, playing->entity, tree->audio_source);
        if (!source) return false;
        playing->source = *source;
        const WORLD_TRANSFORM_COMP* place = yworld_get(tree->world, playing->entity, tree->world_transform);
        playing->has_position = place != 0;
        if (place) playing->position = axis_get(&place->matrix, 3);
    }
    place_update(audio, playing);

    const YAUDIO_CLIP_HANDLE clip = sound_clip_get(audio->sounds[playing->sound].handle);
    const E_YAUDIO_CLIP_STATE state = yaudio_clip_state(audio->context, clip);
    playing->wants_voice = false;
    if (state == YAUDIO_CLIP_LOADING) return true;  // Its time begins when it is there.
    YAUDIO_CLIP_INFO info;
    if (state != YAUDIO_CLIP_READY || !yaudio_clip_info(audio->context, clip, &info)) return false;
    playing->is_streamed = info.is_streamed;
    if (playing->voice.generation) {
        if (!yaudio_voice_is_active(audio->context, playing->voice)) {
            playing->voice = YAUDIO_INVALID_VOICE;
            return false;
        }
    } else if (!playing->is_paused && !playing->is_new) {
        playing->frame += (f64)delta_time * info.sample_rate * (f64)pitch_get(playing);
        if (info.frame_count && playing->frame >= (f64)info.frame_count) {
            if (!playing->source.is_looping) return false;
            playing->frame = fmod(playing->frame, (f64)info.frame_count);
        }
    }
    playing->is_new = false;
    playing->wants_voice = !playing->is_paused && playing->gain > SILENT;
    return true;
}

static f32 rank_get(const PLAYING* playing) {
    const f32 rank = playing->gain * (playing->voice.generation ? KEEP_FACTOR : 1.0f);
    // Music and what belongs to the player's screen.
    return playing->source.is_3d && playing->has_position ? rank : rank + 1000.0f;
}

static int ranks_compare(const void* a, const void* b) {
    const RANKED *first = a, *second = b;
    if (first->rank != second->rank) return first->rank > second->rank ? -1 : 1;
    return first->serial < second->serial ? -1 : first->serial > second->serial;
}

// The mixer has only so many voices, and others use them too.
static void voices_share(SCENE_AUDIO* audio) {
    YAUDIO_STATS stats;
    yaudio_stats(audio->context, &stats);
    u32 wanted = 0, streams_wanted = 0, own = 0, own_streams = 0;
    for (u32 i = 0; i < audio->playing_count; ++i) {
        const PLAYING* playing = &audio->playing[i];
        if (playing->voice.generation) {
            ++own;
            own_streams += playing->is_streamed;
        }
        if (!playing->wants_voice) continue;
        audio->order[wanted++] = (RANKED){rank_get(playing), i, playing->serial};
        streams_wanted += playing->is_streamed;
    }
    // Also those that are still fading out count as others'.
    const u32 others = stats.voices_used - YMIN(own, stats.voices_used), other_streams = stats.streams_used - YMIN(own_streams, stats.streams_used);
    u32 left = stats.voices_max - YMIN(others, stats.voices_max), streams_left = stats.streams_max - YMIN(other_streams, stats.streams_max);
    if (wanted <= left && streams_wanted <= streams_left) return;
    qsort(audio->order, wanted, sizeof(RANKED), ranks_compare);
    for (u32 i = 0; i < wanted; ++i) {
        PLAYING* playing = &audio->playing[audio->order[i].index];
        if (!left || (playing->is_streamed && !streams_left)) {
            playing->wants_voice = false;
            continue;
        }
        --left;
        streams_left -= playing->is_streamed;
    }
}

static YAUDIO_BUS_HANDLE bus_resolve(const YAUDIO_CONTEXT* context, yname bus_name) {
    if (!context || bus_name == YNAME_NONE) return YAUDIO_INVALID_BUS;
    return yaudio_bus_find(context, yname_string(bus_name));
}

static void voice_start(SCENE_AUDIO* audio, PLAYING* playing) {
    const YAUDIO_VOICE_DESC desc = {
        .source = YAUDIO_SOURCE_CLIP,
        .clip = sound_clip_get(audio->sounds[playing->sound].handle),
        .pitch = pitch_get(playing),
        .start_frame = (u64)playing->frame,
        .is_looping = playing->source.is_looping,
        .gain = playing->gain,
        .pan = playing->pan,
        .is_mono = playing->source.is_3d && playing->has_position,
        .bus = bus_resolve(audio->context, playing->source.bus),
    };
    // If there is no room at the moment, the next frame tries again.
    if (!yaudio_voice_play(audio->context, &desc, &playing->voice)) return;
    playing->voice_gain = desc.gain;
    playing->voice_pan = desc.pan;
    playing->voice_pitch = desc.pitch;
    playing->voice_bus = playing->source.bus;
    playing->voice_loops = desc.is_looping;
}

// What doesn't fit into the mixer's ring is sent in the next frame.
static void voice_update(SCENE_AUDIO* audio, PLAYING* playing, f32 delta_time) {
    if ((playing->gain != playing->voice_gain || playing->pan != playing->voice_pan) && yaudio_voice_place_set(audio->context, playing->voice, playing->gain, playing->pan, YMAX(delta_time, 0.0f))) {
        playing->voice_gain = playing->gain;
        playing->voice_pan = playing->pan;
    }
    const f32 pitch = pitch_get(playing);
    if (pitch != playing->voice_pitch && yaudio_voice_pitch_set(audio->context, playing->voice, pitch)) playing->voice_pitch = pitch;
    if (playing->source.bus != playing->voice_bus) {
        YAUDIO_BUS_HANDLE target = bus_resolve(audio->context, playing->source.bus);
        if (!target.generation) target = yaudio_bus_master(audio->context);
        if (yaudio_voice_bus_set(audio->context, playing->voice, target)) playing->voice_bus = playing->source.bus;
    }
    const b8 loops = playing->source.is_looping;
    if (loops != playing->voice_loops && yaudio_voice_looping_set(audio->context, playing->voice, loops)) playing->voice_loops = loops;
}

static b8 output_is_open(SCENE_AUDIO* audio) {
    if (audio->leaves_output_closed || yaudio_device_is_running(audio->context)) return true;
    // Only once: without a device, each try takes a while.
    if (audio->has_tried_output) return false;
    audio->has_tried_output = true;
    return yaudio_device_start(audio->context);
}

void scene_audio_update(SCENE_AUDIO* audio, f32 delta_time) {
    if (!audio || !audio->context) return;
    if (yworld_is_busy(audio->tree->world)) {
        PRINT_ERROR("scene_audio_update was called while a query runs, or in a component's init or drop.");
        return;
    }
    new_sources_update(audio);
    if (!audio->playing_count) return;
    ear_update(audio);
    b8 has_wanted = false;
    for (u32 i = audio->playing_count; i--;) {
        if (!playing_update(audio, &audio->playing[i], delta_time)) {
            playing_remove(audio, i);
            continue;
        }
        has_wanted |= audio->playing[i].wants_voice;
    }
    if (has_wanted && !output_is_open(audio)) {
        // Nothing would take the voices' commands. The time goes on without them.
        for (u32 i = 0; i < audio->playing_count; ++i) audio->playing[i].wants_voice = false;
    }
    voices_share(audio);
    for (u32 i = 0; i < audio->playing_count; ++i) {
        PLAYING* playing = &audio->playing[i];
        if (playing->voice.generation && playing->wants_voice) {
            voice_update(audio, playing, delta_time);
        } else if (playing->voice.generation) {
            playing->frame = (f64)yaudio_voice_position(audio->context, playing->voice);
            voice_end(audio, playing);
        } else if (playing->wants_voice) {
            voice_start(audio, playing);
        }
    }
}

//END Every frame
