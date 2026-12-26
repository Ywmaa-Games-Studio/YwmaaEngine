#include "yaudio_clip.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "yaudio_internal.h"

#include <string.h>

// ---- The file ----

static b8 decode(YAUDIO_CLIP_DATA* data, YAUDIO_DECODER* decoder, u64 length) {
    const u64 frame_size = sizeof(i16) * data->channel_count;
    u64 capacity = length ? length + 1 : 65536;  // one more, to see the end without growing
    u64 count = 0;
    i16* samples = yallocate(capacity * frame_size, MEMORY_TAG_AUDIO);
    while (samples) {
        const u64 wanted = capacity - count < 65536 ? capacity - count : 65536;
        const u32 read = yaudio_decoder_read(decoder, samples + count * data->channel_count, (u32)wanted);
        count += read;
        if (read < wanted) break;
        if (count < capacity) continue;
        i16* larger = yreallocate(samples, capacity * frame_size, capacity * 2 * frame_size, MEMORY_TAG_AUDIO);
        if (!larger) {
            yfree(samples);
            return false;
        }
        samples = larger;
        capacity *= 2;
    }
    if (!samples) return false;
    if (!count) {
        yfree(samples);
        return false;
    }
    // Give back what is left over. If that fails, the larger block is as good.
    i16* fitting = yreallocate(samples, capacity * frame_size, count * frame_size, MEMORY_TAG_AUDIO);
    data->samples = fitting ? fitting : samples;
    data->frame_count = count;
    return true;
}

b8 yaudio_clip_data_load(const char* path, E_YAUDIO_CLIP_MODE mode, u32 sample_rate, YAUDIO_CLIP_DATA* out_data) {
    *out_data = (YAUDIO_CLIP_DATA){.sample_rate = sample_rate};
    YAUDIO_DECODER* decoder = yaudio_decoder_open(path, sample_rate);
    if (!decoder) return false;
    out_data->channel_count = yaudio_decoder_channel_count(decoder);
    const u64 length = yaudio_decoder_length(decoder);
    b8 is_streamed = mode == YAUDIO_CLIP_STREAM;
    // One that doesn't say how long it is may be endless.
    if (mode == YAUDIO_CLIP_AUTO) is_streamed = !length || length * out_data->channel_count * sizeof(i16) > YAUDIO_CLIP_MEMORY_LIMIT;
    b8 result = true;
    if (is_streamed) {
        out_data->frame_count = length;
        out_data->file_bytes = yaudio_decoder_file_bytes(decoder);
    } else if (!decode(out_data, decoder, length)) {
        PRINT_ERROR("Audio: '%s' is empty, or there isn't enough memory for it.", path);
        result = false;
    }
    yaudio_decoder_close(decoder);
    return result;
}

void yaudio_clip_data_free(YAUDIO_CLIP_DATA* data) {
    yfree(data->samples);
    *data = (YAUDIO_CLIP_DATA){0};
}

static void data_take(CLIP* clip, YAUDIO_CLIP_DATA* data) {
    clip->samples = data->samples;
    clip->frame_count = data->frame_count;
    clip->channel_count = data->channel_count;
    clip->sample_rate = data->sample_rate;
    clip->file_bytes = data->file_bytes;
    *data = (YAUDIO_CLIP_DATA){0};
}

static void clip_load_job(void* data, u32 worker_index) {
    (void)worker_index;
    CLIP* clip = data;
    YAUDIO_CLIP_DATA loaded;
    const b8 is_loaded = yaudio_clip_data_load(clip->path, clip->mode, clip->wanted_rate, &loaded);
    if (is_loaded) data_take(clip, &loaded);
    atomic_store_explicit(&clip->state, is_loaded ? YAUDIO_CLIP_READY : YAUDIO_CLIP_FAILED, memory_order_release);
}

// ---- The owner's side ----

CLIP* yaudio_clip_get(const YAUDIO_CONTEXT* context, YAUDIO_CLIP_HANDLE handle) {
    if (!context || !handle.generation || handle.index >= context->max_clips) return 0;
    CLIP* clip = &context->clips[handle.index];
    return clip->is_used && !clip->is_unloading && !clip->new_version && clip->generation == handle.generation ? clip : 0;
}

static CLIP* clip_take(YAUDIO_CONTEXT* context, YAUDIO_CLIP_HANDLE* out_clip) {
    for (u32 i = 0; i < context->max_clips; ++i) {
        CLIP* clip = &context->clips[i];
        if (clip->is_used) continue;
        u32 generation = clip->generation + 1;
        if (!generation) generation = 1;
        yzero_memory(clip, sizeof(*clip));
        clip->generation = generation;
        clip->is_used = true;
        *out_clip = (YAUDIO_CLIP_HANDLE){i, generation};
        return clip;
    }
    PRINT_ERROR("Audio: all %u clips are in use.", context->max_clips);
    return 0;
}

static void clip_free(CLIP* clip) {
    yfree(clip->samples);
    yfree(clip->path);
    clip->samples = 0;
    clip->path = 0;
    clip->is_used = false;
}

static b8 path_set(CLIP* clip, const char* path) {
    const u64 size = strlen(path) + 1;
    clip->path = yallocate(size, MEMORY_TAG_AUDIO);
    if (clip->path) memcpy(clip->path, path, size);
    return clip->path != 0;
}

b8 yaudio_clip_load(YAUDIO_CONTEXT* context, const char* path, E_YAUDIO_CLIP_MODE mode, YAUDIO_CLIP_HANDLE* out_clip) {
    if (!out_clip) return false;
    *out_clip = YAUDIO_INVALID_CLIP;
    if (!context || !path || !path[0] || (u32)mode > YAUDIO_CLIP_STREAM) return false;
    CLIP* clip = clip_take(context, out_clip);
    if (!clip) return false;
    if (!path_set(clip, path)) {
        clip_free(clip);
        *out_clip = YAUDIO_INVALID_CLIP;
        return false;
    }
    clip->mode = mode;
    clip->wanted_rate = context->sample_rate;
    atomic_store(&clip->state, YAUDIO_CLIP_LOADING);
    job_dispatch_io(clip_load_job, clip, &context->jobs, YJOB_OWNER_NONE);
    return true;
}

b8 yaudio_clip_add(YAUDIO_CONTEXT* context, YAUDIO_CLIP_HANDLE* out_clip) {
    if (!out_clip) return false;
    *out_clip = YAUDIO_INVALID_CLIP;
    CLIP* clip = context ? clip_take(context, out_clip) : 0;
    if (!clip) return false;
    clip->is_from_outside = true;
    atomic_store(&clip->state, YAUDIO_CLIP_LOADING);
    return true;
}

// Moves what a clip has to another place, with the voices that play it.
static b8 old_version_keep(YAUDIO_CONTEXT* context, CLIP* clip) {
    YAUDIO_CLIP_HANDLE handle;
    CLIP* old = clip_take(context, &handle);
    if (!old) return false;
    old->new_version = clip;
    old->path = clip->path;
    old->samples = clip->samples;
    old->frame_count = clip->frame_count;
    old->channel_count = clip->channel_count;
    old->sample_rate = clip->sample_rate;
    old->file_bytes = clip->file_bytes;
    atomic_store(&old->state, YAUDIO_CLIP_READY);
    for (u32 i = 0; i < context->max_voices; ++i) {
        SLOT* slot = &context->slots[i];
        if (!slot->is_used || slot->clip != clip || slot->is_waiting) continue;
        slot->clip = old;
        clip->voice_count--;
        old->voice_count++;
    }
    for (u32 i = 0; i < context->max_streams; ++i) {
        YAUDIO_STREAM* stream = &context->streams[i];
        if (!stream->is_used || stream->clip_voice_count != &clip->voice_count) continue;
        stream->clip_voice_count = &old->voice_count;
        clip->voice_count--;
        old->voice_count++;
    }
    return true;
}

b8 yaudio_clip_set(YAUDIO_CONTEXT* context, YAUDIO_CLIP_HANDLE handle, const char* path, YAUDIO_CLIP_DATA* data) {
    CLIP* clip = yaudio_clip_get(context, handle);
    const b8 is_ready = clip && atomic_load_explicit(&clip->state, memory_order_acquire) == YAUDIO_CLIP_READY;
    if (!clip || !clip->is_from_outside || !data) {
        if (clip && clip->is_from_outside && !is_ready) atomic_store(&clip->state, YAUDIO_CLIP_FAILED);
        if (data) yaudio_clip_data_free(data);
        return false;
    }
    char* const old_path = clip->path;
    if (!path_set(clip, path)) {
        clip->path = old_path;
        yaudio_clip_data_free(data);
        return false;
    }
    char* const new_path = clip->path;
    clip->path = old_path;
    if (is_ready && clip->voice_count) {
        if (!old_version_keep(context, clip)) {
            yfree(new_path);
            yaudio_clip_data_free(data);
            return false;
        }
    } else {
        yfree(clip->samples);
        yfree(old_path);
    }
    clip->path = new_path;
    data_take(clip, data);
    atomic_store_explicit(&clip->state, YAUDIO_CLIP_READY, memory_order_release);
    return true;
}

b8 yaudio_clip_create(YAUDIO_CONTEXT* context, const i16* samples, u32 frame_count, u32 channel_count, u32 sample_rate, YAUDIO_CLIP_HANDLE* out_clip) {
    if (!out_clip) return false;
    *out_clip = YAUDIO_INVALID_CLIP;
    if (!context || !samples || !frame_count || !channel_count || channel_count > 2 || sample_rate < 1000 || sample_rate > 384000) return false;
    CLIP* clip = clip_take(context, out_clip);
    if (!clip) return false;
    const u64 size = sizeof(i16) * channel_count * frame_count;
    clip->samples = yallocate(size, MEMORY_TAG_AUDIO);
    if (!clip->samples) {
        clip_free(clip);
        *out_clip = YAUDIO_INVALID_CLIP;
        return false;
    }
    memcpy(clip->samples, samples, size);
    clip->frame_count = frame_count;
    clip->channel_count = channel_count;
    clip->sample_rate = sample_rate;
    atomic_store(&clip->state, YAUDIO_CLIP_READY);
    return true;
}

void yaudio_clip_unload(YAUDIO_CONTEXT* context, YAUDIO_CLIP_HANDLE handle) {
    CLIP* clip = yaudio_clip_get(context, handle);
    if (!clip) return;
    clip->is_unloading = true;
    // Nobody will call yaudio_clip_set anymore.
    if (clip->is_from_outside && atomic_load(&clip->state) == YAUDIO_CLIP_LOADING) atomic_store(&clip->state, YAUDIO_CLIP_FAILED);
    for (u32 i = 0; i < context->max_clips; ++i) {
        CLIP* old = &context->clips[i];
        if (old->is_used && old->new_version == clip) old->is_unloading = true;
    }
    yaudio_clips_update(context);
}

void yaudio_clips_update(YAUDIO_CONTEXT* context) {
    for (u32 i = 0; i < context->max_clips; ++i) {
        CLIP* clip = &context->clips[i];
        if (!clip->is_used || (!clip->is_unloading && !clip->new_version)) continue;
        if (clip->is_unloading && clip->voice_count) {
            // Again each time: the ring for commands may have been full.
            for (u32 v = 0; v < context->max_voices; ++v) {
                SLOT* slot = &context->slots[v];
                if (slot->is_used && slot->clip == clip) yaudio_voice_stop(context, (YAUDIO_VOICE_HANDLE){v, slot->generation});
            }
        }
        if (!clip->voice_count && atomic_load_explicit(&clip->state, memory_order_acquire) != YAUDIO_CLIP_LOADING) clip_free(clip);
    }
}

void yaudio_clips_destroy(YAUDIO_CONTEXT* context) {
    for (u32 i = 0; i < context->max_clips; ++i) {
        if (context->clips[i].is_used) clip_free(&context->clips[i]);
    }
}

E_YAUDIO_CLIP_STATE yaudio_clip_state(const YAUDIO_CONTEXT* context, YAUDIO_CLIP_HANDLE handle) {
    const CLIP* clip = yaudio_clip_get(context, handle);
    return clip ? (E_YAUDIO_CLIP_STATE)atomic_load_explicit(&clip->state, memory_order_acquire) : YAUDIO_CLIP_NONE;
}

b8 yaudio_clip_info(const YAUDIO_CONTEXT* context, YAUDIO_CLIP_HANDLE handle, YAUDIO_CLIP_INFO* out_info) {
    if (!out_info || yaudio_clip_state(context, handle) != YAUDIO_CLIP_READY) return false;
    const CLIP* clip = yaudio_clip_get(context, handle);
    *out_info = (YAUDIO_CLIP_INFO){
        .frame_count = clip->frame_count,
        .sample_rate = clip->sample_rate,
        .channel_count = clip->channel_count,
        .is_streamed = clip->samples == 0,
    };
    if (clip->samples) {
        out_info->memory_bytes = clip->frame_count * clip->channel_count * sizeof(i16);
    } else {
        out_info->memory_bytes_per_voice = sizeof(i16) * 2 * YAUDIO_STREAM_FRAMES + clip->file_bytes;
    }
    return true;
}
