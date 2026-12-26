#pragma once

#include "defines.h"

// Handles are given out by the thread that owns the context (the main thread). Generation 0 is never a valid one.

typedef struct YAUDIO_VOICE_HANDLE {
    u32 index;
    u32 generation;
} YAUDIO_VOICE_HANDLE;

#define YAUDIO_INVALID_VOICE ((YAUDIO_VOICE_HANDLE){0, 0})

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
} YAUDIO_CONFIG;

#define YAUDIO_DEFAULT_SAMPLE_RATE 48000U
#define YAUDIO_DEFAULT_MAX_VOICES 64U
#define YAUDIO_DEFAULT_COMMAND_CAPACITY 1024U
#define YAUDIO_DEFAULT_EVENT_CAPACITY 256U

/** @brief Commands take effect at the beginning of a block of this many frames. */
#define YAUDIO_BLOCK_FRAMES 128U
/** @brief Changes of volume are spread over this many frames (about 5 ms), so they don't click. */
#define YAUDIO_RAMP_FRAMES 256U

typedef enum E_YAUDIO_SOURCE {
    YAUDIO_SOURCE_SINE = 0,
    YAUDIO_SOURCE_MAX
} E_YAUDIO_SOURCE;

typedef struct YAUDIO_VOICE_DESC {
    E_YAUDIO_SOURCE source;
    /** @brief Hz. Has to be over 0 and at most half of the sample rate. */
    f32 frequency;
    /** @brief 1 is full volume. 0 is silent. */
    f32 gain;
    /** @brief -1 is left, 0 the middle, 1 right. Ignored with one channel. */
    f32 pan;
    /** @brief The voice ends by itself after this many frames, faded out. 0: it plays until it is stopped. */
    u64 duration_frames;
} YAUDIO_VOICE_DESC;

typedef struct YAUDIO_STATS {
    u64 frames_rendered;
    /** @brief Voices that weren't given back yet, the ones that are fading out too. */
    u32 voices_used;
    /** @brief Commands that found the ring full, so far. */
    u32 commands_dropped;
} YAUDIO_STATS;
