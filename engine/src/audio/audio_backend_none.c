#include "audio_backend.h"

#ifndef YAUDIO_MINIAUDIO

// Built with -Daudio=none: mixing into memory still works, but nothing is played.

AUDIO_BACKEND* audio_backend_start(YAUDIO_CONTEXT* context, u32 sample_rate, u32 channel_count) {
    (void)context;
    (void)sample_rate;
    (void)channel_count;
    return 0;
}

void audio_backend_stop(AUDIO_BACKEND* backend) {
    (void)backend;
}

const char* audio_backend_name(const AUDIO_BACKEND* backend) {
    (void)backend;
    return "none";
}

#endif
