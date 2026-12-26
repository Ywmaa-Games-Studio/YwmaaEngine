#pragma once
// Reads WAV, FLAC, MP3 and OGG Vorbis files as 16-bit samples with the wanted rate. Not for the audio thread: it allocates
// and reads files. One thread at a time.

#include "defines.h"

typedef struct YAUDIO_DECODER YAUDIO_DECODER;

/** @brief 0, with an error in the log, if there is no such file or it is none of these. More than 2 channels become 2. */
YAUDIO_DECODER* yaudio_decoder_open(const char* path, u32 sample_rate);
void yaudio_decoder_close(YAUDIO_DECODER* decoder);

u32 yaudio_decoder_channel_count(const YAUDIO_DECODER* decoder);
/** @brief In frames of the wanted rate. 0 if the file doesn't say. Some MP3 files are read through for it. */
u64 yaudio_decoder_length(YAUDIO_DECODER* decoder);
/** @brief What it keeps in memory of the file: all of an OGG file, nothing of others. */
u64 yaudio_decoder_file_bytes(const YAUDIO_DECODER* decoder);
/** @brief Fewer than asked for only at the end. */
u32 yaudio_decoder_read(YAUDIO_DECODER* decoder, i16* out_samples, u32 frame_count);
b8 yaudio_decoder_seek(YAUDIO_DECODER* decoder, u64 frame);
