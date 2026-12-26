#include "audio_system.h"

#include "core/console.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "io/vfs.h"
#include "resources/loaders/loader_utils.h"
#include "systems/asset_system.h"
#include "systems/resource_system.h"
#include "yaudio_clip.h"

#include <stdlib.h>

typedef struct AUDIO_SYSTEM_STATE {
    YAUDIO_CONTEXT* context;
    SOUND_HANDLE command_sound;  // of audio_play
    b8 is_paused;  // the output was closed because the program is in the background
} AUDIO_SYSTEM_STATE;

typedef struct SOUND {
    YAUDIO_CLIP_HANDLE clip;
} SOUND;

typedef struct SOUND_LOADED {
    char path[VFS_PATH_MAX];
    b8 is_loaded;
    YAUDIO_CLIP_DATA data;
} SOUND_LOADED;

static AUDIO_SYSTEM_STATE* state_ptr;
static u32 sound_kind = INVALID_ID;

//START Sounds
static const char* const sound_extensions[] = {".wav", ".flac", ".ogg", ".mp3", 0};

// Its clip is there from the start, so that a voice can wait for it.
static void* sound_create(const char* name) {
    (void)name;
    SOUND* sound = yallocate_aligned(sizeof(SOUND), 8, MEMORY_TAG_AUDIO);
    yaudio_clip_add(audio_system_context(), &sound->clip);
    return sound;
}

// Never fails: sound_finish has to tell the voices that wait.
static b8 sound_load(ASSET_LOAD* load) {
    SOUND_LOADED* loaded = load->data;
    const RESOURCE_LOADER folder = {.type_path = "sounds"};
    char cooked_path[VFS_PATH_MAX];
    if (resource_source_find(&folder, load->name, sound_extensions, 4, loaded->path, cooked_path)) {
        loaded->is_loaded = yaudio_clip_data_load(loaded->path, YAUDIO_CLIP_AUTO, state_ptr->context ? yaudio_sample_rate(state_ptr->context) : 48000, &loaded->data);
    } else {
        PRINT_ERROR("There is no sound called '%s'.", load->name);
    }
    if (loaded->path[0]) resource_sources_add(load, loaded->path, 0);
    return true;
}

static void* sound_finish(ASSET_LOAD* load, void* value) {
    SOUND_LOADED* loaded = load->data;
    SOUND* sound = value;
    const b8 is_set = yaudio_clip_set(audio_system_context(), sound->clip, loaded->path, loaded->is_loaded ? &loaded->data : 0);
    // Without audio it is as good as loaded.
    return is_set || (loaded->is_loaded && !audio_system_context()) ? sound : 0;
}

static void sound_discard(void* data) {
    yaudio_clip_data_free(&((SOUND_LOADED*)data)->data);
}

static void sound_destroy(void* value) {
    yaudio_clip_unload(audio_system_context(), ((SOUND*)value)->clip);
    yfree(value);
}

SOUND_HANDLE sound_acquire(const char* name) {
    return (SOUND_HANDLE){asset_system_acquire(sound_kind, name)};
}

void sound_release(SOUND_HANDLE handle) {
    asset_system_release(handle.asset);
}

YAUDIO_CLIP_HANDLE sound_clip_get(SOUND_HANDLE handle) {
    const SOUND* sound = asset_system_value_get(handle.asset, sound_kind);
    return sound ? sound->clip : YAUDIO_INVALID_CLIP;
}
//END Sounds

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
    sound_release(state_ptr->command_sound);
    state_ptr->command_sound = (SOUND_HANDLE){0};
}

static void command_play(CONSOLE_COMMAND_CONTEXT context) {
    if (context.argument_count != 1 || !state_ptr) return;
    command_stop(context);
    if (!yaudio_device_start(state_ptr->context)) {
        PRINT_ERROR("audio_play: there is no audio output.");
        return;
    }
    state_ptr->command_sound = sound_acquire(context.arguments[0].value);
    const YAUDIO_VOICE_DESC desc = {.source = YAUDIO_SOURCE_CLIP, .clip = sound_clip_get(state_ptr->command_sound), .gain = 1.0f, .is_looping = true};
    yaudio_voice_play(state_ptr->context, &desc, 0);
}

b8 audio_system_init(u64* memory_requirement, void* memory, void* config) {
    *memory_requirement = sizeof(AUDIO_SYSTEM_STATE);
    if (!memory) return true;
    state_ptr = memory;
    *state_ptr = (AUDIO_SYSTEM_STATE){0};
    // Without it the program still runs, silently: every function takes a context that is 0.
    state_ptr->context = yaudio_create(config);
    if (!state_ptr->context) PRINT_ERROR("Audio isn't available.");
    sound_kind = asset_system_kind_add(&(ASSET_KIND){
        .name = "sound",
        .folder = "sounds",
        .extensions = sound_extensions,
        .data_size = sizeof(SOUND_LOADED),
        .create = sound_create,
        .load = sound_load,
        .finish = sound_finish,
        .discard = sound_discard,
        .destroy = sound_destroy});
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
