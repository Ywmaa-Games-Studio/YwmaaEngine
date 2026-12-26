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

/** @brief What a file has in it, for yaudio_clip_set(). */
typedef struct YAUDIO_CLIP_DATA {
    /** @brief 0 if it is streamed. */
    i16* samples;
    u64 frame_count;
    u32 channel_count, sample_rate;
    /** @brief What each voice keeps in memory of the file, if it is streamed. */
    u64 file_bytes;
} YAUDIO_CLIP_DATA;

/** @brief Reads and decodes a file here, on any thread but the audio one. @param sample_rate The context's. */
YAPI b8 yaudio_clip_data_load(const char* path, E_YAUDIO_CLIP_MODE mode, u32 sample_rate, YAUDIO_CLIP_DATA* out_data);
YAPI void yaudio_clip_data_free(YAUDIO_CLIP_DATA* data);

/** @brief Makes a clip that is loading until yaudio_clip_set(). Voices can be started already. */
YAPI b8 yaudio_clip_add(YAUDIO_CONTEXT* context, YAUDIO_CLIP_HANDLE* out_clip);
/**
 * @brief Gives a clip of yaudio_clip_add() its samples, and later on others in their place: the handle stays the same. Voices that
 * play it go on with the old samples to the end, those that start afterwards have the new ones.
 * @param data Is taken, and empty afterwards. 0 if loading failed: a clip that is ready stays as it is then.
 * @returns False if the clip isn't there, or has no room for another version while the old one is played.
 */
YAPI b8 yaudio_clip_set(YAUDIO_CONTEXT* context, YAUDIO_CLIP_HANDLE clip, const char* path, YAUDIO_CLIP_DATA* data);

/** @brief Makes a clip of samples (one frame after the other), which are copied. It is ready at once. */
YAPI b8 yaudio_clip_create(YAUDIO_CONTEXT* context, const i16* samples, u32 frame_count, u32 channel_count, u32 sample_rate, YAUDIO_CLIP_HANDLE* out_clip);

/** @brief Fades out the voices that play it. Its memory is freed by yaudio_update once they have ended. */
YAPI void yaudio_clip_unload(YAUDIO_CONTEXT* context, YAUDIO_CLIP_HANDLE clip);

YAPI E_YAUDIO_CLIP_STATE yaudio_clip_state(const YAUDIO_CONTEXT* context, YAUDIO_CLIP_HANDLE clip);
/** @brief False unless it is ready. */
YAPI b8 yaudio_clip_info(const YAUDIO_CONTEXT* context, YAUDIO_CLIP_HANDLE clip, YAUDIO_CLIP_INFO* out_info);
