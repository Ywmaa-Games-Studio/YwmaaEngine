/**
 * @file input_record.h
 * @brief Records the input of a state tick by tick, and plays it back exactly. A tick is one
 * input_update, so the same ticks see the same presses, taps, key repeats, text, mouse, touch,
 * pen and XR input. Works on the current input state (see input_state_set_current).
 *
 * The recording holds input only. For the game to repeat itself as well, it has to depend on
 * nothing but input and the frame's delta time, which is played back too.
 */
#pragma once

#include "defines.h"

/** @brief A finished recording. Plain bytes: can be saved, sent or kept in memory. */
typedef struct INPUT_RECORDING {
    u8* data;
    u64 size;
    /** @brief The number of ticks recorded. */
    u64 tick_count;
    /** @brief input_tick_get() at the first recorded tick. */
    u64 first_tick;
} INPUT_RECORDING;

/**
 * @brief Starts recording with the next tick. What is held at that point is recorded too.
 * @return False if a recording or a replay is already running.
 */
YAPI b8 input_record_start(void);
YAPI b8 input_record_active(void);
/**
 * @brief Stops recording. The tick in progress is not included.
 * @param out_recording Receives the recording; free it with input_recording_destroy. Pass 0 to discard it.
 * @return False if nothing was being recorded.
 */
YAPI b8 input_record_stop(INPUT_RECORDING* out_recording);
YAPI void input_recording_destroy(INPUT_RECORDING* recording);

/** @brief Little-endian files, readable on every platform the engine supports. */
YAPI b8 input_recording_save(const INPUT_RECORDING* recording, const char* path);
YAPI b8 input_recording_load(const char* path, INPUT_RECORDING* out_recording);

/**
 * @brief Plays a recording from the next input_frame_begin on. Until it ends, input from devices
 * and from input_process_* is ignored. When it ends, everything still held is released.
 * @param recording Must stay alive until the replay ends.
 * @return False if the recording is empty, or a recording or a replay is already running.
 */
YAPI b8 input_replay_start(const INPUT_RECORDING* recording);
YAPI b8 input_replay_active(void);
YAPI void input_replay_stop(void);
