#pragma once
// Sounds from files. Short ones are decoded into memory once, and any number of voices can play them. Long ones, such as
// music, are decoded while they play (YAUDIO_CONFIG.max_streams at once).
//
// For the thread that owns the context, like everything in yaudio.h. Files are read and decoded by background jobs.

#include "yaudio.h"

/** @brief YAUDIO_CLIP_AUTO streams what would take more than this in memory: about 5.5 seconds in stereo at 48,000 Hz. */
#define YAUDIO_CLIP_MEMORY_LIMIT MEBIBYTES(1)

typedef enum E_YAUDIO_CLIP_MODE {
    YAUDIO_CLIP_AUTO = 0,
    YAUDIO_CLIP_MEMORY,
    YAUDIO_CLIP_STREAM,
} E_YAUDIO_CLIP_MODE;

typedef enum E_YAUDIO_CLIP_STATE {
    /** @brief Not a clip, or one that was unloaded. */
    YAUDIO_CLIP_NONE = 0,
    YAUDIO_CLIP_LOADING,
    YAUDIO_CLIP_READY,
    /** @brief The log says why. It still has to be unloaded. */
    YAUDIO_CLIP_FAILED,
} E_YAUDIO_CLIP_STATE;

typedef struct YAUDIO_CLIP_INFO {
    /** @brief In frames of sample_rate. 0 if a streamed file doesn't say. */
    u64 frame_count;
    u32 sample_rate;
    u32 channel_count;
    b8 is_streamed;
    /** @brief What it takes while it is loaded, for memory budgets. */
    u64 memory_bytes;
    /** @brief And what each voice that plays it takes on top. Only for streamed ones. */
    u64 memory_bytes_per_voice;
} YAUDIO_CLIP_INFO;

/**
 * @brief Begins to load a WAV, FLAC, MP3 or OGG Vorbis file, and returns at once. A voice may be started right away: it is heard
 * once the clip is ready.
 * @param path Can have a mount: "res://sounds/door.wav".
 */
YAPI b8 yaudio_clip_load(YAUDIO_CONTEXT* context, const char* path, E_YAUDIO_CLIP_MODE mode, YAUDIO_CLIP_HANDLE* out_clip);

/** @brief Makes a clip of samples (one frame after the other), which are copied. It is ready at once. */
YAPI b8 yaudio_clip_create(YAUDIO_CONTEXT* context, const i16* samples, u32 frame_count, u32 channel_count, u32 sample_rate, YAUDIO_CLIP_HANDLE* out_clip);

/** @brief Fades out the voices that play it. Its memory is freed by yaudio_update once they have ended. */
YAPI void yaudio_clip_unload(YAUDIO_CONTEXT* context, YAUDIO_CLIP_HANDLE clip);

YAPI E_YAUDIO_CLIP_STATE yaudio_clip_state(const YAUDIO_CONTEXT* context, YAUDIO_CLIP_HANDLE clip);
/** @brief False unless it is ready. */
YAPI b8 yaudio_clip_info(const YAUDIO_CONTEXT* context, YAUDIO_CLIP_HANDLE clip, YAUDIO_CLIP_INFO* out_info);
