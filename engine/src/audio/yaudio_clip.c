#include "yaudio_clip.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "yaudio_internal.h"

#include <string.h>

// ---- The job ----

static b8 clip_decode(CLIP* clip, YAUDIO_DECODER* decoder, u64 length) {
    const u64 frame_size = sizeof(i16) * clip->channel_count;
    u64 capacity = length ? length + 1 : 65536;  // one more, to see the end without growing
    u64 count = 0;
    i16* samples = yallocate(capacity * frame_size, MEMORY_TAG_AUDIO);
    while (samples) {
        const u64 wanted = capacity - count < 65536 ? capacity - count : 65536;
        const u32 read = yaudio_decoder_read(decoder, samples + count * clip->channel_count, (u32)wanted);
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
    clip->samples = fitting ? fitting : samples;
    clip->frame_count = count;
    return true;
}

static void clip_load_job(void* data, u32 worker_index) {
    (void)worker_index;
    CLIP* clip = data;
    E_YAUDIO_CLIP_STATE result = YAUDIO_CLIP_FAILED;
    YAUDIO_DECODER* decoder = yaudio_decoder_open(clip->path, clip->wanted_rate);
    if (decoder) {
        clip->channel_count = yaudio_decoder_channel_count(decoder);
        clip->sample_rate = clip->wanted_rate;
        const u64 length = yaudio_decoder_length(decoder);
        b8 is_streamed = clip->mode == YAUDIO_CLIP_STREAM;
        // One that doesn't say how long it is may be endless.
        if (clip->mode == YAUDIO_CLIP_AUTO) is_streamed = !length || length * clip->channel_count * sizeof(i16) > YAUDIO_CLIP_MEMORY_LIMIT;
        if (is_streamed) {
            clip->frame_count = length;
            clip->file_bytes = yaudio_decoder_file_bytes(decoder);
            result = YAUDIO_CLIP_READY;
        } else if (clip_decode(clip, decoder, length)) {
            result = YAUDIO_CLIP_READY;
        } else {
            PRINT_ERROR("Audio: '%s' is empty, or there isn't enough memory for it.", clip->path);
        }
        yaudio_decoder_close(decoder);
    }
    atomic_store_explicit(&clip->state, result, memory_order_release);
}

// ---- The owner's side ----

CLIP* yaudio_clip_get(const YAUDIO_CONTEXT* context, YAUDIO_CLIP_HANDLE handle) {
    if (!context || !handle.generation || handle.index >= context->max_clips) return 0;
    CLIP* clip = &context->clips[handle.index];
    return clip->is_used && !clip->is_unloading && clip->generation == handle.generation ? clip : 0;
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

b8 yaudio_clip_load(YAUDIO_CONTEXT* context, const char* path, E_YAUDIO_CLIP_MODE mode, YAUDIO_CLIP_HANDLE* out_clip) {
    if (!out_clip) return false;
    *out_clip = YAUDIO_INVALID_CLIP;
    if (!context || !path || !path[0] || (u32)mode > YAUDIO_CLIP_STREAM) return false;
    CLIP* clip = clip_take(context, out_clip);
    if (!clip) return false;
    const u64 size = strlen(path) + 1;
    clip->path = yallocate(size, MEMORY_TAG_AUDIO);
    if (!clip->path) {
        clip_free(clip);
        *out_clip = YAUDIO_INVALID_CLIP;
        return false;
    }
    memcpy(clip->path, path, size);
    clip->mode = mode;
    clip->wanted_rate = context->sample_rate;
    atomic_store(&clip->state, YAUDIO_CLIP_LOADING);
    job_dispatch_io(clip_load_job, clip, &context->jobs, YJOB_OWNER_NONE);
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
    yaudio_clips_update(context);
}

void yaudio_clips_update(YAUDIO_CONTEXT* context) {
    for (u32 i = 0; i < context->max_clips; ++i) {
        CLIP* clip = &context->clips[i];
        if (!clip->is_used || !clip->is_unloading) continue;
        if (clip->voice_count) {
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
