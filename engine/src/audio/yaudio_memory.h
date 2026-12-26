#pragma once
// miniaudio's memory from the engine's heap. Only for files built with YAUDIO_MINIAUDIO.

#include "vendor/miniaudio_config.h"

ma_allocation_callbacks yaudio_miniaudio_memory(void);
// For stb_vorbis, which has names for its functions only.
void* yaudio_vendor_allocate(size_t size);
void yaudio_vendor_free(void* block);
