#pragma once
// The program's audio context. The output is only opened when something asks for it with yaudio_device_start.
//
// Console:
//     audio_tone <Hz> <seconds>   plays a tone, to hear if audio works
//     audio_play <name>           plays a sound in a loop, instead of the one before: "door", or a path
//     audio_stop                  ends it

#include "assets/asset_handle.h"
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

/**
 * @brief Sounds: assets (systems/asset_system.h). They are loaded once however many use them, and again when their file changes:
 * voices that play one go on with the old samples to the end, and the next voice has the new ones.
 * @param name "door" for res://sounds/door.wav (or .flac, .ogg, .mp3), a path, or "asset://<ID>".
 */
YAPI SOUND_HANDLE sound_acquire(const char* name);
/** @brief The last one to do this ends the voices that play it. */
YAPI void sound_release(SOUND_HANDLE handle);
/** @brief What to give to yaudio_voice_play(), also while it is still loading: the voice waits then. */
YAPI YAUDIO_CLIP_HANDLE sound_clip_get(SOUND_HANDLE handle);
