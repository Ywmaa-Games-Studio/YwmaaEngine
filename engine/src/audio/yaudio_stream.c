#include "yaudio_stream.h"

#include "core/ymemory.h"

#include <stddef.h>

#define RING_MASK (YAUDIO_STREAM_FRAMES - 1)

b8 yaudio_stream_begin(YAUDIO_STREAM* stream, const char* path, u32 sample_rate, u32 channel_count, u64 start_frame, b8 is_looping) {
    if (!stream->samples) stream->samples = yallocate_aligned(sizeof(i16) * 2 * YAUDIO_STREAM_FRAMES, 64, MEMORY_TAG_AUDIO);
    if (!stream->samples) return false;
    stream->is_used = true;
    stream->is_closing = false;
    stream->path = path;
    stream->sample_rate = sample_rate;
    stream->channel_count = channel_count;
    stream->decoder = 0;
    stream->has_failed = false;
    stream->handled_serial = 0;
    atomic_store(&stream->is_open, false);
    atomic_store(&stream->is_looping, is_looping);
    atomic_store(&stream->write_count, 0);
    atomic_store(&stream->read_count, 0);
    atomic_store(&stream->ready_serial, 0);
    atomic_store(&stream->ended_serial, 0);
    atomic_store(&stream->wanted_frame, start_frame);
    atomic_store(&stream->wanted_serial, 1);
    return true;
}

void yaudio_stream_end(YAUDIO_STREAM* stream) {
    yaudio_decoder_close(stream->decoder);
    stream->decoder = 0;
    stream->is_used = false;
}

void yaudio_stream_seek(YAUDIO_STREAM* stream, u64 frame) {
    atomic_store_explicit(&stream->wanted_frame, frame, memory_order_relaxed);
    u32 serial = atomic_load_explicit(&stream->wanted_serial, memory_order_relaxed) + 1;
    if (!serial) serial = 1;
    atomic_store_explicit(&stream->wanted_serial, serial, memory_order_release);
}

b8 yaudio_stream_needs_work(const YAUDIO_STREAM* stream) {
    const u32 wanted = atomic_load(&stream->wanted_serial);
    const u32 ready = atomic_load(&stream->ready_serial);
    if (wanted != ready) return true;
    if (atomic_load(&stream->ended_serial) == ready) return false;
    return atomic_load(&stream->write_count) - atomic_load(&stream->read_count) <= YAUDIO_STREAM_FRAMES - YAUDIO_STREAM_FRAMES / 4;
}

static void stream_move(YAUDIO_STREAM* stream, u32 serial) {
    u64 frame = atomic_load_explicit(&stream->wanted_frame, memory_order_relaxed);
    if (!stream->decoder && !stream->has_failed) {
        stream->decoder = yaudio_decoder_open(stream->path, stream->sample_rate);
        // The file may be another one than when the clip was loaded.
        if (!stream->decoder || yaudio_decoder_channel_count(stream->decoder) != stream->channel_count) stream->has_failed = true;
        atomic_store(&stream->is_open, true);
        if (!stream->has_failed && frame && !yaudio_decoder_seek(stream->decoder, frame)) stream->has_failed = true;
    } else if (!stream->has_failed && !yaudio_decoder_seek(stream->decoder, frame)) {
        stream->has_failed = true;
    }
    stream->handled_serial = serial;
    atomic_store_explicit(&stream->skip_to, atomic_load_explicit(&stream->write_count, memory_order_relaxed), memory_order_relaxed);
    atomic_store_explicit(&stream->skip_frame, frame, memory_order_relaxed);
    if (stream->has_failed) atomic_store_explicit(&stream->ended_serial, serial, memory_order_relaxed);
    atomic_store_explicit(&stream->ready_serial, serial, memory_order_release);
}

static void stream_write(YAUDIO_STREAM* stream, u32 max_frames) {
    b8 has_just_rewound = false;
    while (max_frames) {
        const u32 serial = atomic_load_explicit(&stream->wanted_serial, memory_order_acquire);
        if (serial != stream->handled_serial) stream_move(stream, serial);
        if (atomic_load_explicit(&stream->ended_serial, memory_order_relaxed) == stream->handled_serial) return;

        const u32 write = atomic_load_explicit(&stream->write_count, memory_order_relaxed);
        const u32 space = YAUDIO_STREAM_FRAMES - (write - atomic_load_explicit(&stream->read_count, memory_order_acquire));
        u32 count = YAUDIO_STREAM_FRAMES - (write & RING_MASK);  // up to the end of the array
        if (count > space) count = space;
        if (count > max_frames) count = max_frames;
        if (count > 4096) count = 4096;  // and then look again for a new place to go to
        if (!count) return;
        const u32 read = yaudio_decoder_read(stream->decoder, stream->samples + (size_t)(write & RING_MASK) * stream->channel_count, count);
        atomic_store_explicit(&stream->write_count, write + read, memory_order_release);
        max_frames -= read;
        if (read) has_just_rewound = false;
        if (read == count) continue;
        // The end. An empty file doesn't go round forever.
        if (atomic_load(&stream->is_looping) && !has_just_rewound && yaudio_decoder_seek(stream->decoder, 0)) {
            has_just_rewound = true;
            continue;
        }
        atomic_store_explicit(&stream->ended_serial, stream->handled_serial, memory_order_release);
        return;
    }
}

void yaudio_stream_fill(YAUDIO_STREAM* stream, u32 max_frames) {
    if (atomic_exchange_explicit(&stream->is_busy, true, memory_order_acquire)) return;
    stream_write(stream, max_frames);
    atomic_store_explicit(&stream->is_busy, false, memory_order_release);
}
