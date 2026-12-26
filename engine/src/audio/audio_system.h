#pragma once
// The program's audio context. The output is only opened when something asks for it with yaudio_device_start.
//
// Console:
//     audio_tone <Hz> <seconds>   plays a tone, to hear if audio works
//     audio_play <file>           plays a file in a loop, instead of the one before
//     audio_stop                  ends it

#include "yaudio.h"

b8 audio_system_init(u64* memory_requirement, void* memory, void* config);
void audio_system_shutdown(void* state);
/**
 * @brief Called each time the main loop comes round, also if no frame is due.
 * @param is_suspended The program can't be seen. On Android it is in the background then, and gives the output back meanwhile.
 */
void audio_system_update(b8 is_suspended);

/** @brief 0 before the engine has started, or if there wasn't enough memory. */
YAPI YAUDIO_CONTEXT* audio_system_context(void);
