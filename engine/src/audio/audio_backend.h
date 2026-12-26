#pragma once
// What plays the mixed frames. One of the audio_backend_*.c files is built, see -Daudio in build.zig.

#include "yaudio.h"

typedef struct AUDIO_BACKEND AUDIO_BACKEND;

/** @brief Opens the default output, which calls yaudio_mix from its own thread. 0 if that isn't possible. */
AUDIO_BACKEND* audio_backend_start(YAUDIO_CONTEXT* context, u32 sample_rate, u32 channel_count);
/** @brief Returns when yaudio_mix isn't running anymore and won't be called again. */
void audio_backend_stop(AUDIO_BACKEND* backend);
const char* audio_backend_name(const AUDIO_BACKEND* backend);

/** @brief The mixer. Runs on the audio thread: no allocations, locks, logging or files. */
void yaudio_mix(YAUDIO_CONTEXT* context, f32* out_samples, u32 frame_count);
