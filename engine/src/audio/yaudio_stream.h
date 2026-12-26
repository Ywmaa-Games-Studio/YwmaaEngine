#pragma once
// A file that is decoded piece by piece while it plays. A background job writes the samples, the audio thread reads them, and
// the owner's thread starts the jobs and says where to go.
//
// Going to another place has a number (serial), so no thread has to wait for another: the owner asks for number n, the job
// moves the decoder, notes from where in the ring the samples belong to n, and the audio thread skips to there.

#include "defines.h"
#include "io/vfs.h"
#include "yaudio_decoder.h"

#include <stdatomic.h>

/** @brief How much is decoded ahead: 1.4 seconds at 48,000 Hz. A power of two. */
#define YAUDIO_STREAM_FRAMES 65536U

typedef struct YAUDIO_STREAM {
    // The owner's.
    b8 is_used;
    b8 is_closing;
    const char* path;        // the clip's
    u32* clip_voice_count;   // keeps the clip until the stream is closed
    u32 sample_rate, channel_count;
    i16* samples;  // YAUDIO_STREAM_FRAMES * 2, kept for the next voice

    // Owner -> job.
    _Atomic u64 wanted_frame;
    _Atomic u32 wanted_serial;
    _Atomic b8 is_looping;
    _Atomic b8 is_queued;  // a job was started and hasn't finished

    // Only for who has is_busy: the job, or the owner's thread if the job is late.
    _Atomic b8 is_busy;
    YAUDIO_DECODER* decoder;
    _Atomic b8 is_open;
    b8 has_failed;
    u32 handled_serial;

    // Job -> audio thread. Frames are counted on past the size of the ring.
    _Alignas(64) _Atomic u32 write_count;
    _Atomic u32 skip_to;     // where the samples of ready_serial begin
    _Atomic u64 skip_frame;  // which frame of the file that is
    _Atomic u32 ready_serial;
    _Atomic u32 ended_serial;  // everything of this one is written
    // Audio thread -> job.
    _Alignas(64) _Atomic u32 read_count;
} YAUDIO_STREAM;

/** @brief Allocates the ring if this is its first use. */
b8 yaudio_stream_begin(YAUDIO_STREAM* stream, const char* path, u32 sample_rate, u32 channel_count, u64 start_frame, b8 is_looping);
/** @brief Only when nothing uses it anymore: no voice and no job. */
void yaudio_stream_end(YAUDIO_STREAM* stream);
void yaudio_stream_seek(YAUDIO_STREAM* stream, u64 frame);
/** @brief Whether a job has something to do. */
b8 yaudio_stream_needs_work(const YAUDIO_STREAM* stream);
/** @brief Decodes up to that many frames. Does nothing if another thread is at it. */
void yaudio_stream_fill(YAUDIO_STREAM* stream, u32 max_frames);
