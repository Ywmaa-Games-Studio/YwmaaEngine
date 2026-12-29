#pragma once
// Audio: voices that are mixed on the audio thread, or without a device by yaudio_render_frames.
//
// Everything here is for one thread, the one that made the context. It talks to the audio thread only through two rings
// without locks. The audio thread never allocates, locks, logs or touches files.

#include "yaudio_types.h"

typedef struct YAUDIO_CONTEXT YAUDIO_CONTEXT;

/** @brief Allocates everything the context will ever need. 0 if the config is wrong or there is no memory. No device is opened. */
YAPI YAUDIO_CONTEXT* yaudio_create(const YAUDIO_CONFIG* config);
/** @brief Stops the device first. 0 is allowed. */
YAPI void yaudio_destroy(YAUDIO_CONTEXT* context);

/**
 * @brief Gives voices that ended back, starts the ones whose clip is loaded now, and has streamed files decoded further. Call it
 * once per frame. If it isn't called for more than a second, streamed voices have to wait.
 */
YAPI void yaudio_update(YAUDIO_CONTEXT* context);

/** @brief Opens the system's default output and plays into it. False without one, or if built with -Daudio=none. */
YAPI b8 yaudio_device_start(YAUDIO_CONTEXT* context);
/** @brief Closes the output. Voices stay where they are, and go on when it is started again. */
YAPI void yaudio_device_stop(YAUDIO_CONTEXT* context);
YAPI b8 yaudio_device_is_running(const YAUDIO_CONTEXT* context);
/** @brief What the device plays through, such as "PulseAudio" or "WASAPI". "none" if it isn't running. */
YAPI const char* yaudio_device_backend_name(const YAUDIO_CONTEXT* context);

/**
 * @brief Mixes the next frames into memory, for tests and for writing files. False while the device is running.
 * @param out_samples frame_count * channel_count samples, one frame after the other, from -1 to 1.
 */
YAPI b8 yaudio_render_frames(YAUDIO_CONTEXT* context, f32* out_samples, u32 frame_count);

/** @brief Starts a voice. False if the description is wrong, or all voices or the command ring are in use. */
YAPI b8 yaudio_voice_play(YAUDIO_CONTEXT* context, const YAUDIO_VOICE_DESC* desc, YAUDIO_VOICE_HANDLE* out_voice);
/** @brief Fades the voice out and ends it. */
YAPI b8 yaudio_voice_stop(YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice);
YAPI b8 yaudio_voice_gain_set(YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice, f32 gain);
YAPI b8 yaudio_voice_pan_set(YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice, f32 pan);
/**
 * @brief Volume and pan together, which are there after `seconds`, in a straight line. For what moves: with the time until the next
 * call, it is heard without steps.
 */
YAPI b8 yaudio_voice_place_set(YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice, f32 gain, f32 pan, f32 seconds);
YAPI b8 yaudio_voice_frequency_set(YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice, f32 frequency);
/** @brief Only for clips, from YAUDIO_PITCH_MIN to YAUDIO_PITCH_MAX. */
YAPI b8 yaudio_voice_pitch_set(YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice, f32 pitch);
/** @brief Only for clips. A streamed one that is in its last second may already be past the point where this helps. */
YAPI b8 yaudio_voice_looping_set(YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice, b8 is_looping);
/** @brief Only for clips. Goes to another place, in frames of the clip, without a click. */
YAPI b8 yaudio_voice_seek(YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice, u64 frame);
/** @brief Routes an active voice to another valid mixer bus. */
YAPI b8 yaudio_voice_bus_set(YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice, YAUDIO_BUS_HANDLE bus);
/** @brief Where a clip is, in its frames. 0 before it has started, and for sines. */
YAPI u64 yaudio_voice_position(const YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice);
/** @brief False once yaudio_update has seen its end. */
YAPI b8 yaudio_voice_is_active(const YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice);

YAPI b8 yaudio_master_gain_set(YAUDIO_CONTEXT* context, f32 gain);

YAPI u32 yaudio_sample_rate(const YAUDIO_CONTEXT* context);
YAPI u32 yaudio_channel_count(const YAUDIO_CONTEXT* context);
YAPI void yaudio_stats(const YAUDIO_CONTEXT* context, YAUDIO_STATS* out_stats);
