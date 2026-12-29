#pragma once

#include "defines.h"

// Handles are given out by the thread that owns the context (the main thread). Generation 0 is never a valid one.

typedef struct YAUDIO_VOICE_HANDLE {
    u32 index;
    u32 generation;
} YAUDIO_VOICE_HANDLE;

#define YAUDIO_INVALID_VOICE ((YAUDIO_VOICE_HANDLE){0, 0})

typedef struct YAUDIO_CLIP_HANDLE {
    u32 index;
    u32 generation;
} YAUDIO_CLIP_HANDLE;

#define YAUDIO_INVALID_CLIP ((YAUDIO_CLIP_HANDLE){0, 0})

typedef struct YAUDIO_BUS_HANDLE {
    u32 index;
    u32 generation;
} YAUDIO_BUS_HANDLE;

#define YAUDIO_INVALID_BUS ((YAUDIO_BUS_HANDLE){0, 0})

typedef struct YAUDIO_GRAPH_HANDLE {
    u32 index;
    u32 generation;
} YAUDIO_GRAPH_HANDLE;

#define YAUDIO_INVALID_GRAPH ((YAUDIO_GRAPH_HANDLE){0, 0})

#define YAUDIO_MAX_BUSES 32U
#define YAUDIO_BUS_NAME_MAX 64U
#define YAUDIO_MAX_NODE_TYPES 64U
#define YAUDIO_GRAPH_MAX_NODES 256U
#define YAUDIO_GRAPH_MAX_EDGES 512U
#define YAUDIO_GRAPH_MAX_PORTS 8U
#define YAUDIO_GRAPH_MAX_PARAMS 16U
#define YAUDIO_GRAPH_CROSSFADE_FRAMES 128U

/** @brief Per-bus peak/RMS level telemetry and clipping counter, updated lock-free by the audio thread. */
typedef struct YAUDIO_BUS_METER {
    f32 peak[2];
    f32 rms[2];
    u32 clip_count;
} YAUDIO_BUS_METER;

/** @brief All zero is fine: every 0 is replaced by its default. */
typedef struct YAUDIO_CONFIG {
    /** @brief Frames per second. 0: 48000. A device with another rate gets it converted. */
    u32 sample_rate;
    /** @brief 1 or 2. 0: 2. */
    u32 channel_count;
    /** @brief How many voices can play at once. 0: 64. */
    u32 max_voices;
    /** @brief Commands that fit between two audio blocks, rounded up to a power of two. 0: 1024. */
    u32 command_capacity;
    /** @brief Events that fit between two calls of yaudio_update, rounded up to a power of two. 0: 256. */
    u32 event_capacity;
    /** @brief How many clips can be loaded at once. 0: 256. */
    u32 max_clips;
    /** @brief How many voices can play streamed clips at once. Each takes 256 KiB from its first use on. 0: 8. */
    u32 max_streams;
} YAUDIO_CONFIG;

#define YAUDIO_DEFAULT_SAMPLE_RATE 48000U
#define YAUDIO_DEFAULT_MAX_VOICES 64U
#define YAUDIO_DEFAULT_COMMAND_CAPACITY 1024U
#define YAUDIO_DEFAULT_EVENT_CAPACITY 256U
#define YAUDIO_DEFAULT_MAX_CLIPS 256U
#define YAUDIO_DEFAULT_MAX_STREAMS 8U

/** @brief Commands take effect at the beginning of a block of this many frames. */
#define YAUDIO_BLOCK_FRAMES 128U
/** @brief Changes of volume are spread over this many frames (about 5 ms), so they don't click. */
#define YAUDIO_RAMP_FRAMES 256U
#define YAUDIO_PITCH_MIN 0.0625f
#define YAUDIO_PITCH_MAX 8.0f

typedef enum E_YAUDIO_SOURCE {
    YAUDIO_SOURCE_SINE = 0,
    YAUDIO_SOURCE_CLIP,
    YAUDIO_SOURCE_MAX
} E_YAUDIO_SOURCE;

typedef struct YAUDIO_VOICE_DESC {
    E_YAUDIO_SOURCE source;
    /** @brief For YAUDIO_SOURCE_CLIP, see yaudio_clip.h. */
    YAUDIO_CLIP_HANDLE clip;
    /** @brief Clips: how fast and high. 2 is an octave higher, in half the time. 0 is the same as 1. */
    f32 pitch;
    /** @brief Clips: where to begin, in frames of the clip. */
    u64 start_frame;
    /** @brief Clips: from the beginning again after the end. */
    b8 is_looping;
    /** @brief Sines: Hz. Has to be over 0 and at most half of the sample rate. */
    f32 frequency;
    /** @brief 1 is full volume. 0 is silent. */
    f32 gain;
    /** @brief -1 is left, 0 the middle, 1 right. Stereo clips get quieter on the other side. Ignored with one channel. */
    f32 pan;
    /** @brief Clips: a stereo one is mixed to one channel first, so that `pan` moves all of it, such as for a thing in the world. */
    b8 is_mono;
    /** @brief The voice ends by itself after this many frames, faded out. 0: it plays until it is stopped. */
    u64 duration_frames;
    /** @brief Target mixer bus handle. {0, 0}: use bus_name if set, otherwise "Master". */
    YAUDIO_BUS_HANDLE bus;
    /** @brief Optional mixer bus name resolved on the owner thread when `bus` is invalid. 0: "Master". */
    const char* bus_name;
} YAUDIO_VOICE_DESC;

typedef struct YAUDIO_STATS {
    u64 frames_rendered;
    /** @brief Voices that weren't given back yet, the ones that are fading out too. */
    u32 voices_used;
    /** @brief Commands that found the ring full, so far. */
    u32 commands_dropped;
    /** @brief How often a streamed voice had to wait for its file, so far. */
    u32 stream_gaps;
    /** @brief YAUDIO_CONFIG.max_voices. */
    u32 voices_max;
    /** @brief Voices that play streamed clips, and how many there can be. */
    u32 streams_used;
    u32 streams_max;
} YAUDIO_STATS;
