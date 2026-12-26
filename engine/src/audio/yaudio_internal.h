#pragma once
// What the files of the mixer share. Not for others.

#include "audio_backend.h"
#include "systems/job_system.h"
#include "yaudio_clip.h"
#include "yaudio_ring.h"
#include "yaudio_stream.h"

typedef struct CLIP {
    // The owner's.
    u32 generation;
    u32 voice_count;
    b8 is_used;
    b8 is_unloading;
    b8 is_from_outside;       // yaudio_clip_set gives it its samples, not a job
    struct CLIP* new_version;  // This is the old one, which voices still play to their end. No handle leads here.
    char* path;
    E_YAUDIO_CLIP_MODE mode;
    u32 wanted_rate;
    // Written by the job, and only read by others after `state` says it is done.
    i16* samples;  // 0 if it is streamed
    u64 frame_count;
    u32 channel_count, sample_rate;
    u64 file_bytes;
    _Atomic u32 state;  // E_YAUDIO_CLIP_STATE
} CLIP;

// Only touched by the thread that owns the context.
typedef struct SLOT {
    u32 generation;
    u32 next_free;
    b8 is_used;
    b8 is_waiting;  // for its clip. The audio thread doesn't know it yet
    YAUDIO_VOICE_DESC desc;
    CLIP* clip;
    YAUDIO_STREAM* stream;
} SLOT;

typedef struct VOICE VOICE;
typedef struct START START;

// A value that moves to its target in a straight line.
typedef struct RAMP {
    f32 value, target, step;
    u32 frames_left;
} RAMP;

struct YAUDIO_CONTEXT {
    YAUDIO_RING commands;  // owner -> audio thread
    YAUDIO_RING events;    // audio thread -> owner

    u32 sample_rate, channel_count, max_voices, max_clips, max_streams;

    // The owner's side.
    SLOT* slots;
    START* starts;  // of each voice, for the audio thread
    CLIP* clips;
    YAUDIO_STREAM* streams;
    u32 first_free, voices_used, voices_waiting, commands_dropped;
    AUDIO_BACKEND* backend;
    YJOB_COUNTER jobs;

    // The audio thread's side.
    _Alignas(64) VOICE* voices;
    RAMP master;
    _Atomic u64* positions;  // of each voice, in frames of its clip
    _Atomic u64 frames_rendered;
    _Atomic u32 stream_gaps;
};

/** @brief 0 if the handle isn't valid anymore. */
CLIP* yaudio_clip_get(const YAUDIO_CONTEXT* context, YAUDIO_CLIP_HANDLE handle);
/** @brief Frees unloaded clips that nothing uses anymore. */
void yaudio_clips_update(YAUDIO_CONTEXT* context);
/** @brief Frees all. No job may be running. */
void yaudio_clips_destroy(YAUDIO_CONTEXT* context);
