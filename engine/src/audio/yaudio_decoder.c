#include "yaudio_decoder.h"

#include "core/logger.h"

#ifdef YAUDIO_MINIAUDIO

#include "core/ymemory.h"
#include "io/filesystem.h"
#include "yaudio_memory.h"

#include <stdio.h>
#include <string.h>

struct YAUDIO_DECODER {
    ma_decoder decoder;
    FILE_HANDLE file;
    void* bytes;  // the whole file, only for OGG: its decoder can't seek otherwise
    u64 byte_count;
    u32 channel_count;
};

static ma_result file_read(ma_decoder* decoder, void* out, size_t size, size_t* out_read) {
    YAUDIO_DECODER* d = decoder->pUserData;
    u64 got = 0;
    const b8 ok = filesystem_read_some(&d->file, (u64)size, out, &got);
    *out_read = (size_t)got;
    return !ok ? MA_IO_ERROR : got == size ? MA_SUCCESS : got ? MA_SUCCESS : MA_AT_END;
}

static ma_result file_seek(ma_decoder* decoder, ma_int64 offset, ma_seek_origin origin) {
    YAUDIO_DECODER* d = decoder->pUserData;
    const E_FILE_SEEK whence = origin == ma_seek_origin_start ? FILE_SEEK_SET : origin == ma_seek_origin_current ? FILE_SEEK_CUR : FILE_SEEK_END;
    return filesystem_seek(&d->file, (i64)offset, whence) ? MA_SUCCESS : MA_BAD_SEEK;
}

static ma_result decoder_init(YAUDIO_DECODER* d, u32 channel_count, u32 sample_rate) {
    ma_decoder_config config = ma_decoder_config_init(ma_format_s16, channel_count, sample_rate);
    config.allocationCallbacks = yaudio_miniaudio_memory();
    if (d->bytes) {
        config.encodingFormat = ma_encoding_format_vorbis;
        return ma_decoder_init_memory(d->bytes, (size_t)d->byte_count, &config, &d->decoder);
    }
    filesystem_seek(&d->file, 0, FILE_SEEK_SET);
    return ma_decoder_init(file_read, file_seek, d, &config, &d->decoder);
}

static void decoder_free(YAUDIO_DECODER* d) {
    if (d->file.is_valid) filesystem_close(&d->file);
    yfree(d->bytes);
    yfree(d);
}

YAUDIO_DECODER* yaudio_decoder_open(const char* path, u32 sample_rate) {
    YAUDIO_DECODER* d = yallocate(sizeof(YAUDIO_DECODER), MEMORY_TAG_AUDIO);
    if (!d) return 0;
    if (!filesystem_open(path, FILE_MODE_READ, true, &d->file)) {
        yfree(d);
        return 0;
    }
    char magic[4] = {0};
    u64 magic_read = 0;
    if (filesystem_read_some(&d->file, 4, magic, &magic_read) && magic_read == 4 && memcmp(magic, "OggS", 4) == 0) {
        filesystem_seek(&d->file, 0, FILE_SEEK_SET);
        u64 read = 0;
        if (filesystem_size(&d->file, &d->byte_count) && (d->bytes = yallocate(d->byte_count, MEMORY_TAG_AUDIO))) {
            filesystem_read_some(&d->file, d->byte_count, d->bytes, &read);
        }
        filesystem_close(&d->file);
        if (!d->bytes || read != d->byte_count) {
            PRINT_ERROR("Audio: can't read '%s'.", path);
            decoder_free(d);
            return 0;
        }
    }
    ma_result result = decoder_init(d, 0, sample_rate);
    if (result == MA_SUCCESS) {
        ma_uint32 channel_count = 0;
        result = ma_decoder_get_data_format(&d->decoder, 0, &channel_count, 0, 0, 0);
        if (result != MA_SUCCESS || channel_count > 2) {
            ma_decoder_uninit(&d->decoder);
            if (result == MA_SUCCESS) result = decoder_init(d, channel_count = 2, sample_rate);
        }
        d->channel_count = channel_count;
    }
    if (result != MA_SUCCESS) {
        PRINT_ERROR("Audio: '%s' isn't a sound that can be played (%s).", path, ma_result_description(result));
        decoder_free(d);
        return 0;
    }
    return d;
}

void yaudio_decoder_close(YAUDIO_DECODER* decoder) {
    if (!decoder) return;
    ma_decoder_uninit(&decoder->decoder);
    decoder_free(decoder);
}

u32 yaudio_decoder_channel_count(const YAUDIO_DECODER* decoder) {
    return decoder->channel_count;
}

u64 yaudio_decoder_length(YAUDIO_DECODER* decoder) {
    ma_uint64 length = 0;
    return ma_decoder_get_length_in_pcm_frames(&decoder->decoder, &length) == MA_SUCCESS ? length : 0;
}

u64 yaudio_decoder_file_bytes(const YAUDIO_DECODER* decoder) {
    return decoder->byte_count;
}

u32 yaudio_decoder_read(YAUDIO_DECODER* decoder, i16* out_samples, u32 frame_count) {
    u32 done = 0;
    while (done < frame_count) {
        ma_uint64 read = 0;
        const ma_result result = ma_decoder_read_pcm_frames(&decoder->decoder, out_samples + (size_t)done * decoder->channel_count, frame_count - done, &read);
        done += (u32)read;
        if (result != MA_SUCCESS || !read) break;
    }
    return done;
}

b8 yaudio_decoder_seek(YAUDIO_DECODER* decoder, u64 frame) {
    return ma_decoder_seek_to_pcm_frame(&decoder->decoder, frame) == MA_SUCCESS;
}

#else

// Built with -Daudio=none.

YAUDIO_DECODER* yaudio_decoder_open(const char* path, u32 sample_rate) {
    (void)sample_rate;
    PRINT_WARNING("Audio: '%s' isn't read, this program is built without audio.", path);
    return 0;
}

void yaudio_decoder_close(YAUDIO_DECODER* decoder) { (void)decoder; }
u32 yaudio_decoder_channel_count(const YAUDIO_DECODER* decoder) { (void)decoder; return 0; }
u64 yaudio_decoder_length(YAUDIO_DECODER* decoder) { (void)decoder; return 0; }
u64 yaudio_decoder_file_bytes(const YAUDIO_DECODER* decoder) { (void)decoder; return 0; }
u32 yaudio_decoder_read(YAUDIO_DECODER* decoder, i16* out_samples, u32 frame_count) { (void)decoder; (void)out_samples; (void)frame_count; return 0; }
b8 yaudio_decoder_seek(YAUDIO_DECODER* decoder, u64 frame) { (void)decoder; (void)frame; return false; }

#endif
