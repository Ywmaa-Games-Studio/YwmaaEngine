#include "audio_system.h"

#include "core/console.h"
#include "core/logger.h"
#include "yaudio_clip.h"

#include <stdlib.h>

typedef struct AUDIO_SYSTEM_STATE {
    YAUDIO_CONTEXT* context;
    YAUDIO_CLIP_HANDLE command_clip;  // of audio_play
    b8 is_paused;                     // the output was closed because the program is in the background
} AUDIO_SYSTEM_STATE;

static AUDIO_SYSTEM_STATE* state_ptr;

static void command_tone(CONSOLE_COMMAND_CONTEXT context) {
    if (context.argument_count != 2 || !state_ptr) return;
    const f32 frequency = strtof(context.arguments[0].value, 0);
    const f32 seconds = strtof(context.arguments[1].value, 0);
    if (!(seconds > 0.0f && seconds <= 60.0f)) {
        PRINT_ERROR("audio_tone: from 0 to 60 seconds.");
        return;
    }
    if (!yaudio_device_start(state_ptr->context)) {
        PRINT_ERROR("audio_tone: there is no audio output.");
        return;
    }
    const YAUDIO_VOICE_DESC desc = {
        .source = YAUDIO_SOURCE_SINE,
        .frequency = frequency,
        .gain = 0.25f,
        .duration_frames = (u64)((f64)seconds * yaudio_sample_rate(state_ptr->context)),
    };
    if (!yaudio_voice_play(state_ptr->context, &desc, 0)) PRINT_ERROR("audio_tone: can't play %.1f Hz.", (f64)frequency);
}

static void command_stop(CONSOLE_COMMAND_CONTEXT context) {
    (void)context;
    if (!state_ptr) return;
    yaudio_clip_unload(state_ptr->context, state_ptr->command_clip);
    state_ptr->command_clip = YAUDIO_INVALID_CLIP;
}

static void command_play(CONSOLE_COMMAND_CONTEXT context) {
    if (context.argument_count != 1 || !state_ptr) return;
    command_stop(context);
    if (!yaudio_device_start(state_ptr->context)) {
        PRINT_ERROR("audio_play: there is no audio output.");
        return;
    }
    if (!yaudio_clip_load(state_ptr->context, context.arguments[0].value, YAUDIO_CLIP_AUTO, &state_ptr->command_clip)) return;
    const YAUDIO_VOICE_DESC desc = {.source = YAUDIO_SOURCE_CLIP, .clip = state_ptr->command_clip, .gain = 1.0f, .is_looping = true};
    yaudio_voice_play(state_ptr->context, &desc, 0);
}

b8 audio_system_init(u64* memory_requirement, void* memory, void* config) {
    *memory_requirement = sizeof(AUDIO_SYSTEM_STATE);
    if (!memory) return true;
    state_ptr = memory;
    // Without it the program still runs, silently: every function takes a context that is 0.
    state_ptr->context = yaudio_create(config);
    if (!state_ptr->context) PRINT_ERROR("Audio isn't available.");
    console_command_register("audio_tone", 2, command_tone);
    console_command_register("audio_play", 1, command_play);
    console_command_register("audio_stop", 0, command_stop);
    return true;
}

void audio_system_shutdown(void* state) {
    AUDIO_SYSTEM_STATE* audio = state;
    if (!audio) return;
    console_command_unregister("audio_tone");
    console_command_unregister("audio_play");
    console_command_unregister("audio_stop");
    yaudio_destroy(audio->context);
    audio->context = 0;
    state_ptr = 0;
}

void audio_system_update(b8 is_suspended) {
    if (!state_ptr || !state_ptr->context) return;
#ifdef YPLATFORM_ANDROID
    if (is_suspended && yaudio_device_is_running(state_ptr->context)) {
        yaudio_device_stop(state_ptr->context);
        state_ptr->is_paused = true;
    } else if (!is_suspended && state_ptr->is_paused) {
        state_ptr->is_paused = false;
        yaudio_device_start(state_ptr->context);
    }
#else
    (void)is_suspended;
#endif
    yaudio_update(state_ptr->context);
}

YAUDIO_CONTEXT* audio_system_context(void) {
    return state_ptr ? state_ptr->context : 0;
}
