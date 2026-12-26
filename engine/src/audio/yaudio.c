#include "yaudio.h"

#include "audio_backend.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "yaudio_ring.h"

#include <math.h>
#include <stdatomic.h>
#include <string.h>

#define AUDIO_PI 3.14159265358979323846

typedef enum E_COMMAND {
    COMMAND_VOICE_PLAY,
    COMMAND_VOICE_STOP,
    COMMAND_VOICE_GAIN,
    COMMAND_VOICE_PAN,
    COMMAND_VOICE_FREQUENCY,
    COMMAND_MASTER_GAIN,
} E_COMMAND;

typedef struct COMMAND {
    E_COMMAND type;
    YAUDIO_VOICE_HANDLE voice;
    f32 value;
    YAUDIO_VOICE_DESC desc;  // only for COMMAND_VOICE_PLAY
} COMMAND;

typedef struct EVENT {
    YAUDIO_VOICE_HANDLE ended_voice;
} EVENT;

// A value that moves to its target in a straight line.
typedef struct RAMP {
    f32 value, target, step;
    u32 frames_left;
} RAMP;

typedef enum E_VOICE_STATE {
    VOICE_FREE = 0,
    VOICE_PLAYING,
    VOICE_FADING_OUT,
    VOICE_ENDED,  // the event ring was full, it is told later
} E_VOICE_STATE;

// Only touched by the audio thread.
typedef struct VOICE {
    E_VOICE_STATE state;
    u32 generation;
    f64 phase;       // 0 to 1
    f64 phase_step;  // per frame
    f32 gain, pan;
    RAMP channels[2];
    u32 fade_frames;
    b8 has_end;
    u64 frames_left;
} VOICE;

// Only touched by the thread that owns the context.
typedef struct SLOT {
    u32 generation;
    u32 next_free;
    b8 is_used;
} SLOT;

struct YAUDIO_CONTEXT {
    YAUDIO_RING commands;  // owner -> audio thread
    YAUDIO_RING events;    // audio thread -> owner

    u32 sample_rate, channel_count, max_voices;

    // The owner's side.
    SLOT* slots;
    u32 first_free, voices_used, commands_dropped;
    AUDIO_BACKEND* backend;

    // The audio thread's side.
    _Alignas(64) VOICE* voices;
    RAMP master;
    _Atomic u64 frames_rendered;
};

// ---- The audio thread's side ----

static void ramp_to(RAMP* ramp, f32 target, u32 frames) {
    ramp->target = target;
    ramp->frames_left = frames;
    if (frames) {
        ramp->step = (target - ramp->value) / (f32)frames;
    } else {
        ramp->value = target;
    }
}

static inline f32 ramp_next(RAMP* ramp) {
    if (ramp->frames_left) {
        // The last step lands exactly on the target.
        ramp->value = --ramp->frames_left ? ramp->value + ramp->step : ramp->target;
    }
    return ramp->value;
}

static void voice_ramp_to_volume(const YAUDIO_CONTEXT* context, VOICE* voice, u32 frames) {
    if (context->channel_count == 1) {
        ramp_to(&voice->channels[0], voice->gain, frames);
        return;
    }
    // Equal power: as loud in the middle as at the sides.
    const f32 angle = (voice->pan + 1.0f) * (f32)(AUDIO_PI / 4.0);
    ramp_to(&voice->channels[0], voice->gain * cosf(angle), frames);
    ramp_to(&voice->channels[1], voice->gain * sinf(angle), frames);
}

static void voice_fade_out(VOICE* voice) {
    voice->state = VOICE_FADING_OUT;
    voice->has_end = true;
    voice->frames_left = voice->fade_frames;
    ramp_to(&voice->channels[0], 0.0f, voice->fade_frames);
    ramp_to(&voice->channels[1], 0.0f, voice->fade_frames);
}

static void command_run(YAUDIO_CONTEXT* context, const COMMAND* command) {
    if (command->type == COMMAND_MASTER_GAIN) {
        ramp_to(&context->master, command->value, YAUDIO_RAMP_FRAMES);
        return;
    }
    VOICE* voice = &context->voices[command->voice.index];
    if (command->type == COMMAND_VOICE_PLAY) {
        const YAUDIO_VOICE_DESC* desc = &command->desc;
        memset(voice, 0, sizeof(*voice));
        voice->state = VOICE_PLAYING;
        voice->generation = command->voice.generation;
        voice->phase_step = (f64)desc->frequency / context->sample_rate;
        voice->gain = desc->gain;
        voice->pan = desc->pan;
        voice->fade_frames = YAUDIO_RAMP_FRAMES;
        voice->has_end = desc->duration_frames != 0;
        voice->frames_left = desc->duration_frames;
        // A short one still gets louder and quieter within its time.
        if (voice->has_end && desc->duration_frames / 2 < voice->fade_frames) voice->fade_frames = (u32)(desc->duration_frames / 2);
        voice_ramp_to_volume(context, voice, voice->fade_frames);
        return;
    }
    // It may have ended by itself, or be on its way out.
    if (voice->state != VOICE_PLAYING || voice->generation != command->voice.generation) return;
    switch (command->type) {
        case COMMAND_VOICE_STOP:
            voice_fade_out(voice);
            break;
        case COMMAND_VOICE_GAIN:
            voice->gain = command->value;
            voice_ramp_to_volume(context, voice, YAUDIO_RAMP_FRAMES);
            break;
        case COMMAND_VOICE_PAN:
            voice->pan = command->value;
            voice_ramp_to_volume(context, voice, YAUDIO_RAMP_FRAMES);
            break;
        case COMMAND_VOICE_FREQUENCY:
            voice->phase_step = (f64)command->value / context->sample_rate;
            break;
        default:
            break;
    }
}

static void voice_mix(YAUDIO_CONTEXT* context, VOICE* voice, f32* out, u32 frame_count) {
    const u32 channel_count = context->channel_count;
    for (u32 i = 0; i < frame_count; ++i) {
        if (voice->has_end) {
            if (voice->state == VOICE_PLAYING && voice->frames_left <= voice->fade_frames) voice_fade_out(voice);
            if (!voice->frames_left) {
                voice->state = VOICE_ENDED;
                return;
            }
            voice->frames_left--;
        }
        const f32 sample = (f32)sin(voice->phase * (2.0 * AUDIO_PI));
        voice->phase += voice->phase_step;
        if (voice->phase >= 1.0) voice->phase -= 1.0;
        for (u32 c = 0; c < channel_count; ++c) out[i * channel_count + c] += sample * ramp_next(&voice->channels[c]);
    }
}

static void block_mix(YAUDIO_CONTEXT* context, f32* out, u32 frame_count) {
    COMMAND command;
    // At most one ring full, even if the other thread keeps writing.
    for (u32 i = 0; i <= context->commands.mask && yaudio_ring_pop(&context->commands, &command); ++i) command_run(context, &command);

    const u32 channel_count = context->channel_count;
    memset(out, 0, (size_t)frame_count * channel_count * sizeof(f32));
    for (u32 i = 0; i < context->max_voices; ++i) {
        VOICE* voice = &context->voices[i];
        if (voice->state == VOICE_PLAYING || voice->state == VOICE_FADING_OUT) voice_mix(context, voice, out, frame_count);
        if (voice->state == VOICE_ENDED) {
            const EVENT event = {{i, voice->generation}};
            if (yaudio_ring_push(&context->events, &event)) voice->state = VOICE_FREE;
        }
    }
    for (u32 i = 0; i < frame_count; ++i) {
        const f32 gain = ramp_next(&context->master);
        for (u32 c = 0; c < channel_count; ++c) {
            f32* sample = &out[i * channel_count + c];
            const f32 value = *sample * gain;
            *sample = value > 1.0f ? 1.0f : value < -1.0f ? -1.0f : value;
        }
    }
}

void yaudio_mix(YAUDIO_CONTEXT* context, f32* out_samples, u32 frame_count) {
    for (u32 done = 0; done < frame_count;) {
        const u32 left = frame_count - done;
        const u32 count = left < YAUDIO_BLOCK_FRAMES ? left : YAUDIO_BLOCK_FRAMES;
        block_mix(context, out_samples + (size_t)done * context->channel_count, count);
        done += count;
    }
    atomic_fetch_add_explicit(&context->frames_rendered, frame_count, memory_order_relaxed);
}

// ---- The owner's side ----

YAUDIO_CONTEXT* yaudio_create(const YAUDIO_CONFIG* config) {
    YAUDIO_CONFIG c = config ? *config : (YAUDIO_CONFIG){0};
    if (!c.sample_rate) c.sample_rate = YAUDIO_DEFAULT_SAMPLE_RATE;
    if (!c.channel_count) c.channel_count = 2;
    if (!c.max_voices) c.max_voices = YAUDIO_DEFAULT_MAX_VOICES;
    if (!c.command_capacity) c.command_capacity = YAUDIO_DEFAULT_COMMAND_CAPACITY;
    if (!c.event_capacity) c.event_capacity = YAUDIO_DEFAULT_EVENT_CAPACITY;
    if (c.sample_rate < 8000 || c.sample_rate > 384000 || c.channel_count > 2 || c.max_voices > 4096 || c.command_capacity > 65536 || c.event_capacity > 65536) {
        PRINT_ERROR("yaudio_create: the config is out of range.");
        return 0;
    }
    const u32 command_capacity = yaudio_ring_capacity(c.command_capacity);
    const u32 event_capacity = yaudio_ring_capacity(c.event_capacity);

    // All in one block. Each part begins on a cache line.
    const u64 voices_at = get_aligned(sizeof(YAUDIO_CONTEXT), 64);
    const u64 slots_at = voices_at + get_aligned(sizeof(VOICE) * c.max_voices, 64);
    const u64 commands_at = slots_at + get_aligned(sizeof(SLOT) * c.max_voices, 64);
    const u64 events_at = commands_at + get_aligned(sizeof(COMMAND) * command_capacity, 64);
    u8* memory = yallocate_aligned(events_at + sizeof(EVENT) * event_capacity, 64, MEMORY_TAG_AUDIO);
    if (!memory) return 0;

    YAUDIO_CONTEXT* context = (YAUDIO_CONTEXT*)memory;
    context->sample_rate = c.sample_rate;
    context->channel_count = c.channel_count;
    context->max_voices = c.max_voices;
    context->voices = (VOICE*)(memory + voices_at);
    context->slots = (SLOT*)(memory + slots_at);
    yaudio_ring_init(&context->commands, memory + commands_at, sizeof(COMMAND), command_capacity);
    yaudio_ring_init(&context->events, memory + events_at, sizeof(EVENT), event_capacity);
    context->master.value = context->master.target = 1.0f;
    atomic_init(&context->frames_rendered, 0);
    for (u32 i = 0; i < c.max_voices; ++i) context->slots[i] = (SLOT){.generation = 1, .next_free = i + 1};
    return context;
}

void yaudio_destroy(YAUDIO_CONTEXT* context) {
    if (!context) return;
    yaudio_device_stop(context);
    yfree(context);
}

static void slot_free(YAUDIO_CONTEXT* context, u32 index) {
    SLOT* slot = &context->slots[index];
    slot->is_used = false;
    if (!++slot->generation) slot->generation = 1;
    slot->next_free = context->first_free;
    context->first_free = index;
    context->voices_used--;
}

void yaudio_update(YAUDIO_CONTEXT* context) {
    if (!context) return;
    EVENT event;
    while (yaudio_ring_pop(&context->events, &event)) {
        if (yaudio_voice_is_active(context, event.ended_voice)) slot_free(context, event.ended_voice.index);
    }
}

b8 yaudio_device_start(YAUDIO_CONTEXT* context) {
    if (!context) return false;
    if (!context->backend) context->backend = audio_backend_start(context, context->sample_rate, context->channel_count);
    return context->backend != 0;
}

void yaudio_device_stop(YAUDIO_CONTEXT* context) {
    if (!context || !context->backend) return;
    audio_backend_stop(context->backend);
    context->backend = 0;
}

b8 yaudio_device_is_running(const YAUDIO_CONTEXT* context) {
    return context && context->backend;
}

const char* yaudio_device_backend_name(const YAUDIO_CONTEXT* context) {
    return audio_backend_name(context ? context->backend : 0);
}

b8 yaudio_render_frames(YAUDIO_CONTEXT* context, f32* out_samples, u32 frame_count) {
    if (!context || context->backend || (!out_samples && frame_count)) return false;
    yaudio_mix(context, out_samples, frame_count);
    return true;
}

static b8 command_push(YAUDIO_CONTEXT* context, const COMMAND* command) {
    if (yaudio_ring_push(&context->commands, command)) return true;
    context->commands_dropped++;
    return false;
}

static b8 gain_is_valid(f32 gain) {
    return isfinite(gain) && gain >= 0.0f;
}

static b8 pan_is_valid(f32 pan) {
    return pan >= -1.0f && pan <= 1.0f;  // not NaN either
}

static b8 frequency_is_valid(const YAUDIO_CONTEXT* context, f32 frequency) {
    return frequency > 0.0f && frequency <= (f32)context->sample_rate * 0.5f;
}

b8 yaudio_voice_play(YAUDIO_CONTEXT* context, const YAUDIO_VOICE_DESC* desc, YAUDIO_VOICE_HANDLE* out_voice) {
    if (out_voice) *out_voice = YAUDIO_INVALID_VOICE;
    if (!context || !desc || (u32)desc->source >= YAUDIO_SOURCE_MAX) return false;
    if (!frequency_is_valid(context, desc->frequency) || !gain_is_valid(desc->gain) || !pan_is_valid(desc->pan)) return false;
    const u32 index = context->first_free;
    if (index >= context->max_voices) return false;
    SLOT* slot = &context->slots[index];
    const COMMAND command = {.type = COMMAND_VOICE_PLAY, .voice = {index, slot->generation}, .desc = *desc};
    if (!command_push(context, &command)) return false;
    context->first_free = slot->next_free;
    slot->is_used = true;
    context->voices_used++;
    if (out_voice) *out_voice = command.voice;
    return true;
}

static b8 voice_command(YAUDIO_CONTEXT* context, E_COMMAND type, YAUDIO_VOICE_HANDLE voice, f32 value) {
    if (!yaudio_voice_is_active(context, voice)) return false;
    const COMMAND command = {.type = type, .voice = voice, .value = value};
    return command_push(context, &command);
}

b8 yaudio_voice_stop(YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice) {
    return voice_command(context, COMMAND_VOICE_STOP, voice, 0.0f);
}

b8 yaudio_voice_gain_set(YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice, f32 gain) {
    return gain_is_valid(gain) && voice_command(context, COMMAND_VOICE_GAIN, voice, gain);
}

b8 yaudio_voice_pan_set(YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice, f32 pan) {
    return pan_is_valid(pan) && voice_command(context, COMMAND_VOICE_PAN, voice, pan);
}

b8 yaudio_voice_frequency_set(YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice, f32 frequency) {
    return context && frequency_is_valid(context, frequency) && voice_command(context, COMMAND_VOICE_FREQUENCY, voice, frequency);
}

b8 yaudio_voice_is_active(const YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice) {
    if (!context || !voice.generation || voice.index >= context->max_voices) return false;
    const SLOT* slot = &context->slots[voice.index];
    return slot->is_used && slot->generation == voice.generation;
}

b8 yaudio_master_gain_set(YAUDIO_CONTEXT* context, f32 gain) {
    if (!context || !gain_is_valid(gain)) return false;
    const COMMAND command = {.type = COMMAND_MASTER_GAIN, .value = gain};
    return command_push(context, &command);
}

u32 yaudio_sample_rate(const YAUDIO_CONTEXT* context) {
    return context ? context->sample_rate : 0;
}

u32 yaudio_channel_count(const YAUDIO_CONTEXT* context) {
    return context ? context->channel_count : 0;
}

void yaudio_stats(const YAUDIO_CONTEXT* context, YAUDIO_STATS* out_stats) {
    if (!out_stats) return;
    *out_stats = (YAUDIO_STATS){0};
    if (!context) return;
    out_stats->frames_rendered = atomic_load_explicit(&context->frames_rendered, memory_order_relaxed);
    out_stats->voices_used = context->voices_used;
    out_stats->commands_dropped = context->commands_dropped;
}
