// miniaudio and stb_vorbis, built with flags of their own, see build.zig.
#ifdef YAUDIO_MINIAUDIO

#include <stddef.h>

// miniaudio decodes OGG with stb_vorbis if it finds it. Its declarations have to come before, its code after.
#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"
#undef STB_VORBIS_HEADER_ONLY

#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio_config.h"

#include <stdlib.h>
#if defined(_WIN32)
#include <malloc.h>
#endif
void* yaudio_vendor_allocate(size_t size);
void yaudio_vendor_free(void* block);
#define malloc(size) yaudio_vendor_allocate(size)
#define free(block) yaudio_vendor_free(block)
#include "stb_vorbis.c"

#endif
