#pragma once
// The program's audio context. The output is only opened when something asks for it with yaudio_device_start.
//
// Console: `audio_tone <Hz> <seconds>` plays a tone to hear if audio works.

#include "yaudio.h"

struct FRAME_DATA;

b8 audio_system_init(u64* memory_requirement, void* memory, void* config);
void audio_system_shutdown(void* state);
b8 audio_system_update(void* state, const struct FRAME_DATA* p_frame_data);

/** @brief 0 before the engine has started, or if there wasn't enough memory. */
YAPI YAUDIO_CONTEXT* audio_system_context(void);
