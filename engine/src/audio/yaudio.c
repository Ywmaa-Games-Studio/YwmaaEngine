#include "yaudio.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "yaudio_internal.h"

#include <math.h>
#include <stdatomic.h>
#include <string.h>

#define AUDIO_PI 3.14159265358979323846
// Fades around a jump or a gap in a clip.
#define CUT_FRAMES 128U
// A stream begins, also after a gap, when this much is there.
#define STREAM_START_FRAMES 4096U
#define PITCH_MAX_WITH_RATE 8.0

// How a voice begins. The owner writes it before COMMAND_VOICE_PLAY and leaves it alone until the voice has ended, so commands
// stay small. What it points to stays as long.
struct START {
    YAUDIO_VOICE_DESC desc;
    u32 bus_index;
    const i16* samples;
    u64 sample_frames;
    u32 clip_channels;
    f64 clip_rate;  // of the clip, compared with the mixer's
    YAUDIO_STREAM* stream;
};

typedef struct EVENT {
    YAUDIO_VOICE_HANDLE ended_voice;
} EVENT;

typedef enum E_CUT {
    CUT_NONE = 0,
    CUT_JUMP,  // fades out to go on elsewhere
    CUT_GAP,   // fades out because the file is late
} E_CUT;

typedef enum E_VOICE_STATE {
    VOICE_FREE = 0,
    VOICE_PLAYING,
    VOICE_FADING_OUT,
    VOICE_ENDED,  // the event ring was full, it is told later
} E_VOICE_STATE;

// Only touched by the audio thread.
struct VOICE {
    E_VOICE_STATE state;
    u32 generation;
    E_YAUDIO_SOURCE source;
    f64 phase;       // sines: 0 to 1
    f64 phase_step;  // per frame
    // Clips.
    const i16* samples;  // 0 if it is a stream
    u64 sample_frames;
    u32 clip_channels;
    f64 clip_rate, step;  // frames of the clip per frame
    u64 frame;            // where it is: in the clip, or since the stream's last jump
    f64 fraction;
    b8 is_looping;
    b8 is_mono;
    YAUDIO_STREAM* stream;
    u32 stream_serial;
    u64 stream_base;     // where in the file `frame` 0 is
    f32 before[2];       // the frame before the one it is at, for the curve through the samples
    b8 is_waiting;       // silent until the stream has enough
    b8 has_started;
    E_CUT cut;
    u64 jump_frame;
    RAMP cut_gain;

    f32 gain, pan;
    u32 bus_index;
    RAMP channels[2];
    u32 fade_frames;
    b8 has_end;
    u64 frames_left;
};

// ---- The audio thread's side ----

static void retire_graph_rt(YAUDIO_CONTEXT* context, YAUDIO_GRAPH* graph) {
    if (!graph) return;
    yaudio_graph_retire_next_set(graph, 0);
    if (!yaudio_ring_push(&context->retired_graphs, &graph)) {
        yaudio_graph_retire_next_set(graph, context->retire_overflow_head);
        context->retire_overflow_head = graph;
    }
}

static void retire_overflow_drain_rt(YAUDIO_CONTEXT* context) {
    while (context->retire_overflow_head) {
        YAUDIO_GRAPH* g = context->retire_overflow_head;
        YAUDIO_GRAPH* next = yaudio_graph_retire_next_get(g);
        if (!yaudio_ring_push(&context->retired_graphs, &g)) break;
        yaudio_graph_retire_next_set(g, 0);
        context->retire_overflow_head = next;
    }
}

static void voice_ramp_to_volume(const YAUDIO_CONTEXT* context, VOICE* voice, u32 frames) {
    if (context->channel_count == 1) {
        yaudio_ramp_to(&voice->channels[0], voice->gain, frames);
        return;
    }
    if (voice->clip_channels == 2 && !voice->is_mono) {
        // It has its own middle. The side it moves away from gets quieter.
        yaudio_ramp_to(&voice->channels[0], voice->gain * (voice->pan > 0.0f ? 1.0f - voice->pan : 1.0f), frames);
        yaudio_ramp_to(&voice->channels[1], voice->gain * (voice->pan < 0.0f ? 1.0f + voice->pan : 1.0f), frames);
        return;
    }
    // Equal power: as loud in the middle as at the sides.
    const f32 angle = (voice->pan + 1.0f) * (f32)(AUDIO_PI / 4.0);
    yaudio_ramp_to(&voice->channels[0], voice->gain * cosf(angle), frames);
    yaudio_ramp_to(&voice->channels[1], voice->gain * sinf(angle), frames);
}

static void voice_fade_out(VOICE* voice) {
    voice->state = VOICE_FADING_OUT;
    voice->has_end = true;
    voice->frames_left = voice->fade_frames;
    yaudio_ramp_to(&voice->channels[0], 0.0f, voice->fade_frames);
    yaudio_ramp_to(&voice->channels[1], 0.0f, voice->fade_frames);
}

static void voice_step_set(VOICE* voice, f32 pitch) {
    const f64 step = voice->clip_rate * (f64)pitch;
    voice->step = step < PITCH_MAX_WITH_RATE ? step : PITCH_MAX_WITH_RATE;
}

static void command_run(YAUDIO_CONTEXT* context, const COMMAND* command) {
    switch (command->type) {
        case COMMAND_MASTER_GAIN:
            context->buses_rt[0].gain = command->value;
            yaudio_buses_rt_recompute_ramps(context);
            return;
        case COMMAND_BUS_GAIN:
            if (command->bus.index < YAUDIO_MAX_BUSES && context->buses_rt[command->bus.index].is_active) {
                context->buses_rt[command->bus.index].gain = command->value;
                yaudio_buses_rt_recompute_ramps(context);
            }
            return;
        case COMMAND_BUS_MUTE:
            if (command->bus.index < YAUDIO_MAX_BUSES && context->buses_rt[command->bus.index].is_active) {
                context->buses_rt[command->bus.index].muted = command->bus.flag;
                yaudio_buses_rt_recompute_ramps(context);
            }
            return;
        case COMMAND_BUS_SOLO:
            if (command->bus.index < YAUDIO_MAX_BUSES && context->buses_rt[command->bus.index].is_active) {
                context->buses_rt[command->bus.index].solo = command->bus.flag;
                yaudio_buses_rt_recompute_ramps(context);
            }
            return;
        case COMMAND_BUS_CONFIG:
            if (command->bus.index < YAUDIO_MAX_BUSES) {
                BUS_RT* rt = &context->buses_rt[command->bus.index];
                if (command->bus.flag) {
                    rt->is_active = true;
                    rt->gain = command->value;
                    rt->muted = false;
                    rt->solo = false;
                    rt->parent_index = command->bus.parent_index < YAUDIO_MAX_BUSES ? command->bus.parent_index : 0;
                    rt->gain_ramp.value = rt->gain_ramp.target = command->value;
                    rt->gain_ramp.frames_left = 0;
                    rt->voice_gate.value = rt->voice_gate.target = 1.0f;
                    rt->voice_gate.frames_left = 0;
                    rt->acc_peak[0] = rt->acc_peak[1] = 0.0f;
                    rt->acc_sum_sq[0] = rt->acc_sum_sq[1] = 0.0;
                    rt->acc_frames = 0;
                } else {
                    const u32 idx = command->bus.index;
                    const u32 new_parent = command->bus.parent_index < YAUDIO_MAX_BUSES ? command->bus.parent_index : 0;
                    for (u32 i = 1; i < YAUDIO_MAX_BUSES; ++i) {
                        if (context->buses_rt[i].is_active && context->buses_rt[i].parent_index == idx) {
                            context->buses_rt[i].parent_index = new_parent;
                        }
                    }
                    rt->is_active = false;
                    rt->muted = false;
                    rt->solo = false;
                }
                yaudio_buses_rt_recompute_ramps(context);
            }
            return;
        case COMMAND_GRAPH_SWAP: {
            YAUDIO_GRAPH* next = command->graph_swap.graph;
            if (!context->active_graph) {
                context->active_graph = next;
                context->fade_out_graph = 0;
                context->crossfade_left = 0;
                context->crossfade_total = 0;
                context->active_graph_heard = false;
            } else if (!context->active_graph_heard && context->fade_out_graph) {
                // Rapid back-to-back swap before the previous new graph rendered any frames.
                retire_graph_rt(context, context->active_graph);
                context->active_graph = next;
            } else {
                if (context->fade_out_graph) retire_graph_rt(context, context->fade_out_graph);
                context->fade_out_graph = context->active_graph;
                context->active_graph = next;
                context->crossfade_total = YAUDIO_GRAPH_CROSSFADE_FRAMES;
                context->crossfade_left = YAUDIO_GRAPH_CROSSFADE_FRAMES;
                context->active_graph_heard = false;
            }
            yaudio_graph_apply_bus_parents_rt(context, context->active_graph);
            yaudio_buses_rt_recompute_ramps(context);
            return;
        }
        case COMMAND_GRAPH_PARAM:
            yaudio_graph_param_set_rt(context->active_graph, command->graph_param.node_id, command->graph_param.param_index, command->value);
            return;
        default:
            break;
    }

    VOICE* voice = &context->voices[command->voice.index];
    if (command->type == COMMAND_VOICE_PLAY) {
        const START* start = &context->starts[command->voice.index];
        const YAUDIO_VOICE_DESC* desc = &start->desc;
        memset(voice, 0, sizeof(*voice));
        voice->state = VOICE_PLAYING;
        voice->generation = command->voice.generation;
        voice->source = desc->source;
        voice->phase_step = (f64)desc->frequency / context->sample_rate;
        voice->samples = start->samples;
        voice->sample_frames = start->sample_frames;
        voice->clip_channels = start->clip_channels;
        voice->clip_rate = start->clip_rate;
        voice->stream = start->stream;
        voice->is_waiting = voice->stream != 0;
        voice->is_looping = desc->is_looping;
        voice->is_mono = desc->is_mono;
        voice->cut_gain.value = voice->cut_gain.target = 1.0f;
        voice->frame = desc->start_frame;
        if (voice->samples && voice->is_looping) voice->frame %= voice->sample_frames;
        voice_step_set(voice, desc->pitch);
        voice->gain = desc->gain;
        voice->pan = desc->pan;
        voice->bus_index = start->bus_index < YAUDIO_MAX_BUSES ? start->bus_index : 0;
        voice->fade_frames = YAUDIO_RAMP_FRAMES;
        voice->has_end = desc->duration_frames != 0;
        voice->frames_left = desc->duration_frames;
        // A short one still gets louder and quieter within its time.
        if (voice->has_end && desc->duration_frames / 2 < voice->fade_frames) voice->fade_frames = (u32)(desc->duration_frames / 2);
        // A recording has a beginning of its own, which would lose its attack.
        const b8 is_from_start = voice->source == YAUDIO_SOURCE_CLIP && !desc->start_frame;
        voice_ramp_to_volume(context, voice, is_from_start ? 0 : voice->fade_frames);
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
        case COMMAND_VOICE_PLACE:
            voice->gain = command->value;
            voice->pan = command->place.pan;
            voice_ramp_to_volume(context, voice, command->place.ramp_frames);
            break;
        case COMMAND_VOICE_FREQUENCY:
            voice->phase_step = (f64)command->value / context->sample_rate;
            break;
        case COMMAND_VOICE_PITCH:
            voice_step_set(voice, command->value);
            break;
        case COMMAND_VOICE_LOOPING:
            voice->is_looping = command->value != 0.0f;
            break;
        case COMMAND_VOICE_SEEK:
            // Streams hear of it from their job.
            voice->jump_frame = command->frame;
            if (voice->cut == CUT_NONE) yaudio_ramp_to(&voice->cut_gain, 0.0f, CUT_FRAMES);
            voice->cut = CUT_JUMP;
            break;
        case COMMAND_VOICE_BUS:
            voice->bus_index = command->bus.index < YAUDIO_MAX_BUSES ? command->bus.index : 0;
            break;
        default:
            break;
    }
}

// Writes `frame_count` frames of the clip, beginning with the one before where the voice is. Outside of
// it is silence.
static void memory_read(const VOICE* voice, f32 (*out)[2], u32 frame_count) {
    for (u32 i = 0; i < frame_count; ++i) {
        // Unsigned: the frame before the first one is far behind the end.
        u64 frame = voice->frame + i - 1;
        if (voice->is_looping) {
            frame = voice->frame + i ? frame % voice->sample_frames : voice->sample_frames - 1;
        } else if (frame >= voice->sample_frames) {
            out[i][0] = out[i][1] = 0.0f;
            continue;
        }
        const i16* s = &voice->samples[frame * voice->clip_channels];
        out[i][0] = (f32)s[0] * (1.0f / 32768.0f);
        out[i][1] = (f32)s[voice->clip_channels - 1] * (1.0f / 32768.0f);
    }
}

static void stream_read(const VOICE* voice, f32 (*out)[2], u32 frame_count, u32 read, u32 available) {
    out[0][0] = voice->before[0];
    out[0][1] = voice->before[1];
    for (u32 i = 1; i < frame_count; ++i) {
        if (i - 1 >= available) {
            out[i][0] = out[i][1] = 0.0f;
            continue;
        }
        const i16* s = &voice->stream->samples[(size_t)((read + i - 1) & (YAUDIO_STREAM_FRAMES - 1)) * voice->clip_channels];
        out[i][0] = (f32)s[0] * (1.0f / 32768.0f);
        out[i][1] = (f32)s[voice->clip_channels - 1] * (1.0f / 32768.0f);
    }
}

// A smooth curve through four samples (Catmull-Rom), at `t` between b and c.
static inline f32 curve(f32 a, f32 b, f32 c, f32 d, f32 t) {
    return b + 0.5f * t * (c - a + t * (2.0f * a - 5.0f * b + 4.0f * c - d + t * (3.0f * (b - c) + d - a)));
}

typedef enum E_CLIP_RESULT {
    CLIP_PLAYS,
    CLIP_WAITS,  // silent, and time stands still for it
    CLIP_IS_OVER,
} E_CLIP_RESULT;

static E_CLIP_RESULT clip_mix(YAUDIO_CONTEXT* context, VOICE* voice, f32 (*out)[2], u32 frame_count) {
    YAUDIO_STREAM* stream = voice->stream;
    u32 read = 0, available = 0;
    b8 is_all_there = true;
    if (stream) {
        const u32 ready = atomic_load_explicit(&stream->ready_serial, memory_order_acquire);
        if (ready != voice->stream_serial && voice->cut != CUT_JUMP) {
            if (!voice->is_waiting && voice->cut == CUT_NONE) yaudio_ramp_to(&voice->cut_gain, 0.0f, CUT_FRAMES);
            voice->cut = CUT_JUMP;
        }
    }
    const b8 is_silent = voice->is_waiting || !voice->cut_gain.frames_left;
    if (voice->cut == CUT_JUMP && is_silent) {
        voice->cut = CUT_NONE;
        voice->fraction = 0.0;
        voice->before[0] = voice->before[1] = 0.0f;
        if (stream) {
            const u32 ready = atomic_load_explicit(&stream->ready_serial, memory_order_acquire);
            const u32 skip_to = atomic_load_explicit(&stream->skip_to, memory_order_relaxed);
            // Never backwards, if the job was faster than this.
            if ((i32)(skip_to - atomic_load_explicit(&stream->read_count, memory_order_relaxed)) > 0) atomic_store_explicit(&stream->read_count, skip_to, memory_order_release);
            voice->stream_base = atomic_load_explicit(&stream->skip_frame, memory_order_relaxed);
            voice->stream_serial = ready;
            voice->frame = 0;
            voice->is_waiting = true;
        } else {
            voice->frame = voice->is_looping ? voice->jump_frame % voice->sample_frames : voice->jump_frame;
            yaudio_ramp_to(&voice->cut_gain, 1.0f, CUT_FRAMES);
        }
    } else if (voice->cut == CUT_GAP && is_silent) {
        voice->cut = CUT_NONE;
        voice->is_waiting = true;
    }

    // Up to where the next block begins, and two more for the curve.
    const u32 needed = (u32)(voice->fraction + (f64)frame_count * voice->step) + 3;
    if (stream) {
        // The end first: once it is known, all frames before it are, too.
        is_all_there = atomic_load_explicit(&stream->ended_serial, memory_order_acquire) == voice->stream_serial;
        read = atomic_load_explicit(&stream->read_count, memory_order_relaxed);
        available = atomic_load_explicit(&stream->write_count, memory_order_acquire) - read;
        // On its way to another place, so this isn't the end.
        const b8 is_moving = atomic_load_explicit(&stream->wanted_serial, memory_order_relaxed) != voice->stream_serial;
        if (voice->is_waiting) {
            if (is_moving || (!is_all_there && available < STREAM_START_FRAMES)) return CLIP_WAITS;
            voice->is_waiting = false;
            // From the very beginning, at full volume from the first sample.
            const b8 is_from_start = !voice->has_started && !voice->stream_base;
            voice->cut_gain.value = is_from_start ? 1.0f : 0.0f;
            yaudio_ramp_to(&voice->cut_gain, 1.0f, is_from_start ? 0 : CUT_FRAMES);
            voice->has_started = true;
        }
        if (is_moving) is_all_there = false;
        if (!is_all_there && voice->cut == CUT_NONE && available < needed + (u32)((f64)(CUT_FRAMES + YAUDIO_BLOCK_FRAMES) * voice->step) + 1) {
            voice->cut = CUT_GAP;
            yaudio_ramp_to(&voice->cut_gain, 0.0f, CUT_FRAMES);
            atomic_fetch_add_explicit(&context->stream_gaps, 1, memory_order_relaxed);
        }
    }

    f32 frames[YAUDIO_BLOCK_FRAMES * (u32)PITCH_MAX_WITH_RATE + 8][2];
    if (stream) {
        stream_read(voice, frames, needed + 1, read, available);
    } else {
        memory_read(voice, frames, needed + 1);
    }
    for (u32 i = 0; i < frame_count; ++i) {
        const f64 at = voice->fraction + (f64)i * voice->step;
        const u32 whole = (u32)at;
        const f32 t = (f32)(at - whole);
        const f32 cut = yaudio_ramp_next(&voice->cut_gain);
        const f32(*f)[2] = (const f32(*)[2]) & frames[whole];
        out[i][0] = cut * curve(f[0][0], f[1][0], f[2][0], f[3][0], t);
        out[i][1] = cut * curve(f[0][1], f[1][1], f[2][1], f[3][1], t);
    }

    const f64 end = voice->fraction + (f64)frame_count * voice->step;
    u32 advance = (u32)end;
    voice->fraction = end - advance;
    if (stream) {
        const b8 is_over = is_all_there && advance >= available;
        if (advance > available) advance = available;
        if (advance) {
            voice->before[0] = frames[advance][0];
            voice->before[1] = frames[advance][1];
        }
        voice->frame += advance;
        atomic_store_explicit(&stream->read_count, read + advance, memory_order_release);
        return is_over ? CLIP_IS_OVER : CLIP_PLAYS;
    }
    voice->frame += advance;
    if (voice->is_looping) voice->frame %= voice->sample_frames;
    // Not while it fades out for a jump back.
    return voice->frame >= voice->sample_frames && voice->cut != CUT_JUMP ? CLIP_IS_OVER : CLIP_PLAYS;
}

static void voice_mix(YAUDIO_CONTEXT* context, VOICE* voice, f32* out, u32 frame_count) {
    const u32 channel_count = context->channel_count;
    f32 frames[YAUDIO_BLOCK_FRAMES][2];
    E_CLIP_RESULT result = CLIP_PLAYS;
    if (voice->source == YAUDIO_SOURCE_CLIP) {
        result = clip_mix(context, voice, frames, frame_count);
        if (result == CLIP_WAITS) {
            // Silent already, so there is nothing to fade out.
            if (voice->state == VOICE_FADING_OUT) voice->state = VOICE_ENDED;
            return;
        }
        if (voice->is_mono && voice->clip_channels == 2) {
            for (u32 i = 0; i < frame_count; ++i) frames[i][0] = frames[i][1] = 0.5f * (frames[i][0] + frames[i][1]);
        }
    } else {
        for (u32 i = 0; i < frame_count; ++i) {
            frames[i][0] = frames[i][1] = (f32)sin(voice->phase * (2.0 * AUDIO_PI));
            voice->phase += voice->phase_step;
            if (voice->phase >= 1.0) voice->phase -= 1.0;
        }
    }
    for (u32 i = 0; i < frame_count; ++i) {
        if (voice->has_end) {
            if (voice->state == VOICE_PLAYING && voice->frames_left <= voice->fade_frames) voice_fade_out(voice);
            if (!voice->frames_left) {
                voice->state = VOICE_ENDED;
                return;
            }
            voice->frames_left--;
        }
        if (channel_count == 1) {
            out[i] += 0.5f * (frames[i][0] + frames[i][1]) * yaudio_ramp_next(&voice->channels[0]);
        } else {
            out[i * 2] += frames[i][0] * yaudio_ramp_next(&voice->channels[0]);
            out[i * 2 + 1] += frames[i][1] * yaudio_ramp_next(&voice->channels[1]);
        }
    }
    if (result == CLIP_IS_OVER) voice->state = VOICE_ENDED;
}

static void block_mix(YAUDIO_CONTEXT* context, f32* out, u32 frame_count) {
    retire_overflow_drain_rt(context);

    COMMAND command;
    // At most one ring full, even if the other thread keeps writing.
    for (u32 i = 0; i <= context->commands.mask && yaudio_ring_pop(&context->commands, &command); ++i) command_run(context, &command);

    const u32 channel_count = context->channel_count;
    const u32 sample_count = frame_count * channel_count;
    const u32 buf_stride = YAUDIO_BLOCK_FRAMES * 2U;
    u32 bus_dirty_mask = 0;

    for (u32 i = 0; i < context->max_voices; ++i) {
        VOICE* voice = &context->voices[i];
        if (voice->state == VOICE_PLAYING || voice->state == VOICE_FADING_OUT) {
            u32 bus_idx = voice->bus_index;
            if (bus_idx >= YAUDIO_MAX_BUSES || !context->buses_rt[bus_idx].is_active) bus_idx = 0;
            f32* bus_buf = context->voice_bus_bufs + (size_t)bus_idx * buf_stride;
            if (!(bus_dirty_mask & (1u << bus_idx))) {
                memset(bus_buf, 0, (size_t)sample_count * sizeof(f32));
                bus_dirty_mask |= (1u << bus_idx);
            }
            voice_mix(context, voice, bus_buf, frame_count);
            if (voice->source == YAUDIO_SOURCE_CLIP) atomic_store_explicit(&context->positions[i], voice->stream_base + voice->frame, memory_order_relaxed);
        }
        if (voice->state == VOICE_ENDED) {
            const EVENT event = {{i, voice->generation}};
            if (yaudio_ring_push(&context->events, &event)) voice->state = VOICE_FREE;
        }
    }

    yaudio_graph_execute_rt(context, context->active_graph, context->active_out_buf, frame_count, bus_dirty_mask, false);
    context->active_graph_heard = true;

    if (context->fade_out_graph) {
        yaudio_graph_execute_rt(context, context->fade_out_graph, context->fade_out_buf, frame_count, bus_dirty_mask, true);
        const f32 inv_total = context->crossfade_total ? 1.0f / (f32)context->crossfade_total : 1.0f;
        for (u32 i = 0; i < frame_count; ++i) {
            f32 t = 1.0f;
            if (context->crossfade_left) {
                t = 1.0f - (f32)context->crossfade_left * inv_total;
                context->crossfade_left--;
            }
            const f32 w_old = 1.0f - t;
            for (u32 c = 0; c < channel_count; ++c) {
                const u32 k = i * channel_count + c;
                const f32 v_old = isfinite(context->fade_out_buf[k]) ? context->fade_out_buf[k] : 0.0f;
                const f32 v_new = isfinite(context->active_out_buf[k]) ? context->active_out_buf[k] : 0.0f;
                const f32 value = v_old * w_old + v_new * t;
                out[k] = value > 1.0f ? 1.0f : value < -1.0f ? -1.0f : value;
            }
        }
        if (!context->crossfade_left) {
            retire_graph_rt(context, context->fade_out_graph);
            context->fade_out_graph = 0;
        }
    } else {
        for (u32 s = 0; s < sample_count; ++s) {
            const f32 raw = context->active_out_buf[s];
            const f32 value = isfinite(raw) ? raw : 0.0f;
            out[s] = value > 1.0f ? 1.0f : value < -1.0f ? -1.0f : value;
        }
    }
}

void yaudio_mix(YAUDIO_CONTEXT* context, f32* out_samples, u32 frame_count) {
    yaudio_buses_rt_meter_begin(context);
    for (u32 done = 0; done < frame_count;) {
        const u32 left = frame_count - done;
        const u32 count = left < YAUDIO_BLOCK_FRAMES ? left : YAUDIO_BLOCK_FRAMES;
        block_mix(context, out_samples + (size_t)done * context->channel_count, count);
        done += count;
    }
    yaudio_buses_rt_meter_flush(context);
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
    if (!c.max_clips) c.max_clips = YAUDIO_DEFAULT_MAX_CLIPS;
    if (!c.max_streams) c.max_streams = YAUDIO_DEFAULT_MAX_STREAMS;
    if (c.sample_rate < 8000 || c.sample_rate > 384000 || c.channel_count > 2 || c.max_voices > 4096 || c.command_capacity > 65536 || c.event_capacity > 65536 || c.max_clips > 65536 || c.max_streams > 256) {
        PRINT_ERROR("yaudio_create: the config is out of range.");
        return 0;
    }
    const u32 command_capacity = yaudio_ring_capacity(c.command_capacity);
    const u32 event_capacity = yaudio_ring_capacity(c.event_capacity);
    const u32 retired_capacity = yaudio_ring_capacity(YAUDIO_RETIRED_GRAPHS_CAPACITY);
    const u64 single_buf_bytes = (u64)YAUDIO_BLOCK_FRAMES * 2U * sizeof(f32);

    // All in one block. Each part begins on a cache line.
    const u64 voices_at = get_aligned(sizeof(YAUDIO_CONTEXT), 64);
    const u64 starts_at = voices_at + get_aligned(sizeof(VOICE) * c.max_voices, 64);
    const u64 slots_at = starts_at + get_aligned(sizeof(START) * c.max_voices, 64);
    const u64 commands_at = slots_at + get_aligned(sizeof(SLOT) * c.max_voices, 64);
    const u64 events_at = commands_at + get_aligned(sizeof(COMMAND) * command_capacity, 64);
    const u64 retired_at = events_at + get_aligned(sizeof(EVENT) * event_capacity, 64);
    const u64 positions_at = retired_at + get_aligned(sizeof(YAUDIO_GRAPH*) * retired_capacity, 64);
    const u64 clips_at = positions_at + get_aligned(sizeof(u64) * c.max_voices, 64);
    const u64 streams_at = clips_at + get_aligned(sizeof(CLIP) * c.max_clips, 64);
    const u64 voice_bufs_at = streams_at + get_aligned(sizeof(YAUDIO_STREAM) * c.max_streams, 64);
    const u64 active_out_at = voice_bufs_at + get_aligned(single_buf_bytes * YAUDIO_MAX_BUSES, 64);
    const u64 fade_out_at = active_out_at + get_aligned(single_buf_bytes, 64);
    const u64 zero_buf_at = fade_out_at + get_aligned(single_buf_bytes, 64);
    u8* memory = yallocate_aligned(zero_buf_at + single_buf_bytes, 64, MEMORY_TAG_AUDIO);
    if (!memory) return 0;

    YAUDIO_CONTEXT* context = (YAUDIO_CONTEXT*)memory;
    context->sample_rate = c.sample_rate;
    context->channel_count = c.channel_count;
    context->max_voices = c.max_voices;
    context->max_clips = c.max_clips;
    context->max_streams = c.max_streams;
    context->positions = (_Atomic u64*)(memory + positions_at);
    context->clips = (CLIP*)(memory + clips_at);
    context->streams = (YAUDIO_STREAM*)(memory + streams_at);
    context->voice_bus_bufs = (f32*)(memory + voice_bufs_at);
    context->active_out_buf = (f32*)(memory + active_out_at);
    context->fade_out_buf = (f32*)(memory + fade_out_at);
    context->zero_buf = (f32*)(memory + zero_buf_at);
    job_counter_init(&context->jobs);
    context->voices = (VOICE*)(memory + voices_at);
    context->slots = (SLOT*)(memory + slots_at);
    context->starts = (START*)(memory + starts_at);
    yaudio_ring_init(&context->commands, memory + commands_at, sizeof(COMMAND), command_capacity);
    yaudio_ring_init(&context->events, memory + events_at, sizeof(EVENT), event_capacity);
    yaudio_ring_init(&context->retired_graphs, memory + retired_at, sizeof(YAUDIO_GRAPH*), retired_capacity);
    atomic_init(&context->frames_rendered, 0);
    for (u32 i = 0; i < c.max_voices; ++i) context->slots[i] = (SLOT){.generation = 1, .next_free = i + 1};

    yaudio_buses_init(context);
    yaudio_graph_init_builtins(context);
    context->active_graph = yaudio_graph_build_default(context);
    if (!context->active_graph) {
        yfree(context);
        return 0;
    }
    return context;
}

void yaudio_destroy(YAUDIO_CONTEXT* context) {
    if (!context) return;
    yaudio_device_stop(context);
    job_counter_wait(&context->jobs);
    YAUDIO_GRAPH* retired = 0;
    while (yaudio_ring_pop(&context->retired_graphs, &retired)) yaudio_graph_destroy(retired);
    while (context->retire_overflow_head) {
        YAUDIO_GRAPH* g = context->retire_overflow_head;
        context->retire_overflow_head = yaudio_graph_retire_next_get(g);
        yaudio_graph_destroy(g);
    }
    yaudio_graph_destroy(context->fade_out_graph);
    yaudio_graph_destroy(context->active_graph);
    context->fade_out_graph = 0;
    context->active_graph = 0;
    COMMAND pending;
    while (yaudio_ring_pop(&context->commands, &pending)) {
        if (pending.type == COMMAND_GRAPH_SWAP) yaudio_graph_destroy(pending.graph_swap.graph);
    }
    for (u32 i = 0; i < context->max_streams; ++i) {
        if (context->streams[i].is_used) yaudio_stream_end(&context->streams[i]);
        yfree(context->streams[i].samples);
    }
    yaudio_clips_destroy(context);
    yfree(context);
}

static void slot_free(YAUDIO_CONTEXT* context, u32 index) {
    SLOT* slot = &context->slots[index];
    if (slot->clip) slot->clip->voice_count--;
    if (slot->stream) slot->stream->is_closing = true;
    if (slot->is_waiting) context->voices_waiting--;
    slot->clip = 0;
    slot->stream = 0;
    slot->is_waiting = false;
    slot->is_used = false;
    if (!++slot->generation) slot->generation = 1;
    slot->next_free = context->first_free;
    context->first_free = index;
    context->voices_used--;
}

b8 yaudio_command_push(YAUDIO_CONTEXT* context, const COMMAND* command) {
    if (yaudio_ring_push(&context->commands, command)) return true;
    context->commands_dropped++;
    return false;
}

static inline b8 command_push(YAUDIO_CONTEXT* context, const COMMAND* command) {
    return yaudio_command_push(context, command);
}

static void stream_job(void* data, u32 worker_index) {
    (void)worker_index;
    YAUDIO_STREAM* stream = data;
    yaudio_stream_fill(stream, YAUDIO_STREAM_FRAMES);
    atomic_store_explicit(&stream->is_queued, false, memory_order_release);
}

static void stream_job_start(YAUDIO_CONTEXT* context, YAUDIO_STREAM* stream) {
    if (atomic_load_explicit(&stream->is_queued, memory_order_acquire)) return;
    atomic_store_explicit(&stream->is_queued, true, memory_order_relaxed);
    job_dispatch_io(stream_job, stream, &context->jobs, YJOB_OWNER_NONE);
}

static void streams_update(YAUDIO_CONTEXT* context) {
    for (u32 i = 0; i < context->max_streams; ++i) {
        YAUDIO_STREAM* stream = &context->streams[i];
        if (!stream->is_used) continue;
        const b8 is_queued = atomic_load_explicit(&stream->is_queued, memory_order_acquire);
        if (stream->is_closing) {
            // The clip has to stay until the job doesn't read its path anymore.
            if (!is_queued) {
                yaudio_stream_end(stream);
                stream->clip_voice_count[0]--;
            }
            continue;
        }
        if (!yaudio_stream_needs_work(stream)) continue;
        stream_job_start(context, stream);
        // Other jobs, such as imports, may keep the workers busy for seconds. A little is decoded here then, which is quick.
        const u32 ahead = atomic_load(&stream->write_count) - atomic_load(&stream->read_count);
        if (is_queued && atomic_load(&stream->is_open) && ahead < YAUDIO_STREAM_FRAMES / 4) yaudio_stream_fill(stream, 4096);
    }
}

// Tells the audio thread of a voice whose clip is there. False if that isn't possible now.
static b8 voice_start(YAUDIO_CONTEXT* context, u32 index) {
    SLOT* slot = &context->slots[index];
    const COMMAND command = {.type = COMMAND_VOICE_PLAY, .voice = {index, slot->generation}};
    START* start = &context->starts[index];
    *start = (START){.desc = slot->desc, .bus_index = slot->bus_index};
    CLIP* clip = slot->clip;
    if (clip) {
        start->clip_channels = clip->channel_count;
        start->clip_rate = (f64)clip->sample_rate / context->sample_rate;
        start->samples = clip->samples;
        start->sample_frames = clip->frame_count;
        if (!clip->samples) {
            for (u32 i = 0; i < context->max_streams && !start->stream; ++i) {
                if (!context->streams[i].is_used) start->stream = &context->streams[i];
            }
            if (!start->stream) {
                PRINT_WARNING("Audio: all %u streams are in use.", context->max_streams);
                return false;
            }
            const u64 start_frame = slot->desc.is_looping && clip->frame_count ? slot->desc.start_frame % clip->frame_count : slot->desc.start_frame;
            if (!yaudio_stream_begin(start->stream, clip->path, context->sample_rate, clip->channel_count, start_frame, slot->desc.is_looping)) return false;
            start->stream->clip_voice_count = &clip->voice_count;
            clip->voice_count++;  // the stream's own, until its last job is done
        }
        atomic_store_explicit(&context->positions[index], slot->desc.start_frame, memory_order_relaxed);
    }
    if (!command_push(context, &command)) {
        if (start->stream) start->stream->is_closing = true;
        return false;
    }
    slot->stream = start->stream;
    if (slot->stream) stream_job_start(context, slot->stream);
    return true;
}

void yaudio_update(YAUDIO_CONTEXT* context) {
    if (!context) return;
    YAUDIO_GRAPH* retired = 0;
    while (yaudio_ring_pop(&context->retired_graphs, &retired)) {
        yaudio_graph_destroy(retired);
    }
    EVENT event;
    while (yaudio_ring_pop(&context->events, &event)) {
        if (yaudio_voice_is_active(context, event.ended_voice)) slot_free(context, event.ended_voice.index);
    }
    for (u32 i = 0; i < context->max_voices && context->voices_waiting; ++i) {
        SLOT* slot = &context->slots[i];
        if (!slot->is_waiting) continue;
        const u32 state = atomic_load_explicit(&slot->clip->state, memory_order_acquire);
        if (state == YAUDIO_CLIP_LOADING) continue;
        if (state == YAUDIO_CLIP_READY && voice_start(context, i)) {
            slot->is_waiting = false;
            context->voices_waiting--;
        } else {
            slot_free(context, i);
        }
    }
    streams_update(context);
    yaudio_clips_update(context);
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

static b8 gain_is_valid(f32 gain) {
    return isfinite(gain) && gain >= 0.0f;
}

static b8 pan_is_valid(f32 pan) {
    return pan >= -1.0f && pan <= 1.0f;  // not NaN either
}

static b8 frequency_is_valid(const YAUDIO_CONTEXT* context, f32 frequency) {
    return frequency > 0.0f && frequency <= (f32)context->sample_rate * 0.5f;
}

static b8 pitch_is_valid(f32 pitch) {
    return pitch >= YAUDIO_PITCH_MIN && pitch <= YAUDIO_PITCH_MAX;
}

b8 yaudio_voice_play(YAUDIO_CONTEXT* context, const YAUDIO_VOICE_DESC* desc, YAUDIO_VOICE_HANDLE* out_voice) {
    if (out_voice) *out_voice = YAUDIO_INVALID_VOICE;
    if (!context || !desc || (u32)desc->source >= YAUDIO_SOURCE_MAX) return false;
    if (!gain_is_valid(desc->gain) || !pan_is_valid(desc->pan)) return false;
    u32 bus_index = 0;
    if (desc->bus.generation != 0) {
        bus_index = yaudio_bus_index_get(context, desc->bus);
        if (bus_index >= YAUDIO_MAX_BUSES) return false;
    } else if (desc->bus_name && desc->bus_name[0]) {
        const YAUDIO_BUS_HANDLE found = yaudio_bus_find(context, desc->bus_name);
        bus_index = yaudio_bus_index_get(context, found);
        if (bus_index >= YAUDIO_MAX_BUSES) return false;
    }
    CLIP* clip = 0;
    if (desc->source == YAUDIO_SOURCE_CLIP) {
        clip = yaudio_clip_get(context, desc->clip);
        if (!clip || atomic_load_explicit(&clip->state, memory_order_acquire) == YAUDIO_CLIP_FAILED) return false;
        if (desc->pitch != 0.0f && !pitch_is_valid(desc->pitch)) return false;
    } else if (!frequency_is_valid(context, desc->frequency)) {
        return false;
    }
    const u32 index = context->first_free;
    if (index >= context->max_voices) return false;
    SLOT* slot = &context->slots[index];
    context->first_free = slot->next_free;
    context->voices_used++;
    slot->is_used = true;
    slot->bus_index = bus_index;
    slot->desc = *desc;
    if (slot->desc.pitch == 0.0f) slot->desc.pitch = 1.0f;
    slot->clip = clip;
    const YAUDIO_VOICE_HANDLE voice = {index, slot->generation};
    if (clip) clip->voice_count++;
    if (clip && atomic_load_explicit(&clip->state, memory_order_acquire) == YAUDIO_CLIP_LOADING) {
        slot->is_waiting = true;
        context->voices_waiting++;
        atomic_store_explicit(&context->positions[index], 0, memory_order_relaxed);
    } else if (!voice_start(context, index)) {
        slot_free(context, index);
        return false;
    }
    if (out_voice) *out_voice = voice;
    return true;
}

// The voice's description if it is still waiting for its clip: changes go there then.
static YAUDIO_VOICE_DESC* waiting_desc(YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice) {
    return yaudio_voice_is_active(context, voice) && context->slots[voice.index].is_waiting ? &context->slots[voice.index].desc : 0;
}

static b8 voice_command(YAUDIO_CONTEXT* context, E_COMMAND type, YAUDIO_VOICE_HANDLE voice, f32 value) {
    if (!yaudio_voice_is_active(context, voice)) return false;
    const COMMAND command = {.type = type, .voice = voice, .value = value};
    return command_push(context, &command);
}

static b8 voice_is_clip(const YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice) {
    return yaudio_voice_is_active(context, voice) && context->slots[voice.index].clip;
}

b8 yaudio_voice_stop(YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice) {
    if (waiting_desc(context, voice)) {
        slot_free(context, voice.index);
        return true;
    }
    return voice_command(context, COMMAND_VOICE_STOP, voice, 0.0f);
}

b8 yaudio_voice_gain_set(YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice, f32 gain) {
    if (!gain_is_valid(gain)) return false;
    YAUDIO_VOICE_DESC* desc = waiting_desc(context, voice);
    if (desc) desc->gain = gain;
    return desc || voice_command(context, COMMAND_VOICE_GAIN, voice, gain);
}

b8 yaudio_voice_pan_set(YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice, f32 pan) {
    if (!pan_is_valid(pan)) return false;
    YAUDIO_VOICE_DESC* desc = waiting_desc(context, voice);
    if (desc) desc->pan = pan;
    return desc || voice_command(context, COMMAND_VOICE_PAN, voice, pan);
}

b8 yaudio_voice_place_set(YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice, f32 gain, f32 pan, f32 seconds) {
    if (!gain_is_valid(gain) || !pan_is_valid(pan) || !(seconds >= 0.0f) || !yaudio_voice_is_active(context, voice)) return false;
    YAUDIO_VOICE_DESC* desc = waiting_desc(context, voice);
    if (desc) {
        desc->gain = gain;
        desc->pan = pan;
        return true;
    }
    // Never so fast that it clicks, and a long frame doesn't make it lag behind for long.
    const f32 frames = (seconds < 0.25f ? seconds : 0.25f) * (f32)context->sample_rate;
    const COMMAND command = {.type = COMMAND_VOICE_PLACE, .voice = voice, .value = gain, .place = {pan, frames > (f32)YAUDIO_RAMP_FRAMES ? (u32)frames : YAUDIO_RAMP_FRAMES}};
    return command_push(context, &command);
}

b8 yaudio_voice_frequency_set(YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice, f32 frequency) {
    return context && frequency_is_valid(context, frequency) && !voice_is_clip(context, voice) && voice_command(context, COMMAND_VOICE_FREQUENCY, voice, frequency);
}

b8 yaudio_voice_pitch_set(YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice, f32 pitch) {
    if (!pitch_is_valid(pitch) || !voice_is_clip(context, voice)) return false;
    YAUDIO_VOICE_DESC* desc = waiting_desc(context, voice);
    if (desc) desc->pitch = pitch;
    return desc || voice_command(context, COMMAND_VOICE_PITCH, voice, pitch);
}

b8 yaudio_voice_looping_set(YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice, b8 is_looping) {
    if (!voice_is_clip(context, voice)) return false;
    YAUDIO_VOICE_DESC* desc = waiting_desc(context, voice);
    YAUDIO_STREAM* stream = context->slots[voice.index].stream;
    if (desc) desc->is_looping = is_looping;
    if (stream) atomic_store(&stream->is_looping, is_looping);
    return desc || stream || voice_command(context, COMMAND_VOICE_LOOPING, voice, is_looping ? 1.0f : 0.0f);
}

b8 yaudio_voice_seek(YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice, u64 frame) {
    if (!voice_is_clip(context, voice)) return false;
    YAUDIO_VOICE_DESC* desc = waiting_desc(context, voice);
    SLOT* slot = &context->slots[voice.index];
    if (desc) {
        desc->start_frame = frame;
        return true;
    }
    if (slot->stream) {
        if (atomic_load(&slot->stream->is_looping) && slot->clip->frame_count) frame %= slot->clip->frame_count;
        yaudio_stream_seek(slot->stream, frame);
        stream_job_start(context, slot->stream);
        return true;
    }
    const COMMAND command = {.type = COMMAND_VOICE_SEEK, .voice = voice, .frame = frame};
    return command_push(context, &command);
}

u64 yaudio_voice_position(const YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice) {
    if (!voice_is_clip(context, voice)) return 0;
    const u64 frame = atomic_load_explicit(&context->positions[voice.index], memory_order_relaxed);
    // Streams count on when they go round.
    const u64 frame_count = context->slots[voice.index].clip->frame_count;
    return frame_count && frame >= frame_count ? (context->slots[voice.index].stream ? frame % frame_count : frame_count) : frame;
}

b8 yaudio_voice_is_active(const YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice) {
    if (!context || !voice.generation || voice.index >= context->max_voices) return false;
    const SLOT* slot = &context->slots[voice.index];
    return slot->is_used && slot->generation == voice.generation;
}

b8 yaudio_voice_bus_set(YAUDIO_CONTEXT* context, YAUDIO_VOICE_HANDLE voice, YAUDIO_BUS_HANDLE bus) {
    if (!yaudio_voice_is_active(context, voice)) return false;
    const u32 bus_index = yaudio_bus_index_get(context, bus);
    if (bus_index >= YAUDIO_MAX_BUSES) return false;
    SLOT* slot = &context->slots[voice.index];
    if (slot->is_waiting) {
        slot->bus_index = bus_index;
        return true;
    }
    const COMMAND command = {.type = COMMAND_VOICE_BUS, .voice = voice, .bus = {.index = bus_index}};
    if (!command_push(context, &command)) return false;
    slot->bus_index = bus_index;
    return true;
}

b8 yaudio_master_gain_set(YAUDIO_CONTEXT* context, f32 gain) {
    return yaudio_bus_gain_set(context, yaudio_bus_master(context), gain);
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
    out_stats->voices_max = context->max_voices;
    out_stats->streams_max = context->max_streams;
    for (u32 i = 0; i < context->max_streams; ++i) out_stats->streams_used += context->streams[i].is_used;
    out_stats->commands_dropped = context->commands_dropped;
    out_stats->stream_gaps = atomic_load_explicit(&context->stream_gaps, memory_order_relaxed);
}
