#pragma once
// What the files of the mixer share. Not for others.

#include "audio_backend.h"
#include "systems/job_system.h"
#include "yaudio_bus.h"
#include "yaudio_clip.h"
#include "yaudio_graph.h"
#include "yaudio_ring.h"
#include "yaudio_stream.h"

#define YAUDIO_NODE_TYPE_NAME_MAX 48U
#define YAUDIO_RETIRED_GRAPHS_CAPACITY 64U

typedef struct CLIP {
    // The owner's.
    u32 generation;
    u32 voice_count;
    b8 is_used;
    b8 is_unloading;
    b8 is_from_outside;       // yaudio_clip_set gives it its samples, not a job
    struct CLIP* new_version;  // This is the old one, which voices still play to their end. No handle leads here.
    char* path;
    E_YAUDIO_CLIP_MODE mode;
    u32 wanted_rate;
    // Written by the job, and only read by others after `state` says it is done.
    i16* samples;  // 0 if it is streamed
    u64 frame_count;
    u32 channel_count, sample_rate;
    u64 file_bytes;
    _Atomic u32 state;  // E_YAUDIO_CLIP_STATE
} CLIP;

// Only touched by the thread that owns the context.
typedef struct SLOT {
    u32 generation;
    u32 next_free;
    b8 is_used;
    b8 is_waiting;  // for its clip. The audio thread doesn't know it yet
    u32 bus_index;
    YAUDIO_VOICE_DESC desc;
    CLIP* clip;
    YAUDIO_STREAM* stream;
} SLOT;

// A value that moves to its target in a straight line.
typedef struct RAMP {
    f32 value, target, step;
    u32 frames_left;
} RAMP;

static inline void yaudio_ramp_to(RAMP* ramp, f32 target, u32 frames) {
    ramp->target = target;
    ramp->frames_left = frames;
    if (frames) {
        ramp->step = (target - ramp->value) / (f32)frames;
    } else {
        ramp->value = target;
    }
}

static inline f32 yaudio_ramp_next(RAMP* ramp) {
    if (ramp->frames_left) {
        // The last step lands exactly on the target.
        ramp->value = --ramp->frames_left ? ramp->value + ramp->step : ramp->target;
    }
    return ramp->value;
}

typedef enum E_COMMAND {
    COMMAND_VOICE_PLAY,
    COMMAND_VOICE_STOP,
    COMMAND_VOICE_GAIN,
    COMMAND_VOICE_PAN,
    COMMAND_VOICE_PLACE,
    COMMAND_VOICE_FREQUENCY,
    COMMAND_VOICE_PITCH,
    COMMAND_VOICE_LOOPING,
    COMMAND_VOICE_SEEK,
    COMMAND_VOICE_BUS,
    COMMAND_MASTER_GAIN,
    COMMAND_BUS_GAIN,
    COMMAND_BUS_MUTE,
    COMMAND_BUS_SOLO,
    COMMAND_BUS_CONFIG,
    COMMAND_GRAPH_SWAP,
    COMMAND_GRAPH_PARAM,
} E_COMMAND;

typedef struct COMMAND {
    E_COMMAND type;
    YAUDIO_VOICE_HANDLE voice;
    f32 value;
    union {
        u64 frame;
        struct {
            f32 pan;
            u32 ramp_frames;
        } place;
        struct {
            u32 index;
            u32 parent_index;
            b8 flag;
        } bus;
        struct {
            YAUDIO_GRAPH* graph;
        } graph_swap;
        struct {
            u32 node_id;
            u32 param_index;
        } graph_param;
    };
} COMMAND;

// Owner-side bus metadata.
typedef struct BUS_SLOT {
    u32 generation;
    b8 is_used;
    b8 is_builtin;
    b8 muted;
    b8 solo;
    u32 parent_index;
    f32 gain;
    char name[YAUDIO_BUS_NAME_MAX];
} BUS_SLOT;

// Shared lock-free meter atomics (written by audio thread, read by owner thread).
typedef struct BUS_METER_ATOMICS {
    _Atomic u32 peak_bits[2];
    _Atomic u32 rms_bits[2];
    _Atomic u32 clip_count;
} BUS_METER_ATOMICS;

// Audio-thread-only bus runtime state.
typedef struct BUS_RT {
    f32 gain;
    b8 muted;
    b8 solo;
    b8 is_active;
    b8 published_in_mix;
    u32 parent_index;
    RAMP gain_ramp;
    RAMP voice_gate;
    f32 acc_peak[2];
    f64 acc_sum_sq[2];
    u32 acc_frames;
} BUS_RT;

typedef struct YAUDIO_NODE_TYPE_ENTRY {
    char name[YAUDIO_NODE_TYPE_NAME_MAX];
    YAUDIO_NODE_TYPE_DESC desc;
} YAUDIO_NODE_TYPE_ENTRY;

typedef struct VOICE VOICE;
typedef struct START START;

struct YAUDIO_CONTEXT {
    YAUDIO_RING commands;        // owner -> audio thread
    YAUDIO_RING events;          // audio thread -> owner
    YAUDIO_RING retired_graphs;  // audio thread -> owner (separate from events)

    u32 sample_rate, channel_count, max_voices, max_clips, max_streams;

    // The owner's side.
    SLOT* slots;
    START* starts;  // of each voice, for the audio thread
    CLIP* clips;
    YAUDIO_STREAM* streams;
    u32 first_free, voices_used, voices_waiting, commands_dropped;
    AUDIO_BACKEND* backend;
    YJOB_COUNTER jobs;

    BUS_SLOT buses[YAUDIO_MAX_BUSES];
    b8 using_default_graph;
    YAUDIO_NODE_TYPE_ENTRY node_types[YAUDIO_MAX_NODE_TYPES];
    u32 node_type_count;

    // Shared lock-free atomics.
    BUS_METER_ATOMICS bus_meters[YAUDIO_MAX_BUSES];
    _Atomic u64* positions;  // of each voice, in frames of its clip
    _Atomic u64 frames_rendered;
    _Atomic u32 stream_gaps;

    // The audio thread's side.
    _Alignas(64) VOICE* voices;
    BUS_RT buses_rt[YAUDIO_MAX_BUSES];
    f32* voice_bus_bufs;   // YAUDIO_MAX_BUSES * YAUDIO_BLOCK_FRAMES * 2 floats, 64-byte aligned
    f32* active_out_buf;   // YAUDIO_BLOCK_FRAMES * 2 floats, 64-byte aligned
    f32* fade_out_buf;     // YAUDIO_BLOCK_FRAMES * 2 floats, 64-byte aligned
    f32* zero_buf;         // YAUDIO_BLOCK_FRAMES * 2 floats, 64-byte aligned (always 0)
    YAUDIO_GRAPH* active_graph;
    YAUDIO_GRAPH* fade_out_graph;
    YAUDIO_GRAPH* retire_overflow_head;
    u32 crossfade_left;
    u32 crossfade_total;
    b8 active_graph_heard;
};

/** @brief Pushes a command to the audio thread ring; increments commands_dropped if full. */
b8 yaudio_command_push(YAUDIO_CONTEXT* context, const COMMAND* command);

// ---- Bus internals (yaudio_bus.c) ----
void yaudio_buses_init(YAUDIO_CONTEXT* context);
u32 yaudio_bus_index_get(const YAUDIO_CONTEXT* context, YAUDIO_BUS_HANDLE bus);
void yaudio_buses_rt_recompute_ramps(YAUDIO_CONTEXT* context);
void yaudio_bus_rt_meter_record(YAUDIO_CONTEXT* context, u32 bus_index, const f32* buf, u32 frame_count);
void yaudio_buses_rt_meter_begin(YAUDIO_CONTEXT* context);
void yaudio_buses_rt_meter_flush(YAUDIO_CONTEXT* context);

// ---- Graph internals (yaudio_graph.c) ----
void yaudio_graph_init_builtins(YAUDIO_CONTEXT* context);
YAUDIO_GRAPH* yaudio_graph_build_default(YAUDIO_CONTEXT* context);
void yaudio_graph_execute_rt(YAUDIO_CONTEXT* context, YAUDIO_GRAPH* graph, f32* dest_out, u32 frame_count, u32 bus_dirty_mask, b8 is_fade_out);
void yaudio_graph_apply_bus_parents_rt(YAUDIO_CONTEXT* context, const YAUDIO_GRAPH* graph);
void yaudio_graph_param_set_rt(YAUDIO_GRAPH* graph, u32 node_id, u32 param_index, f32 value);
YAUDIO_GRAPH* yaudio_graph_retire_next_get(YAUDIO_GRAPH* graph);
void yaudio_graph_retire_next_set(YAUDIO_GRAPH* graph, YAUDIO_GRAPH* next);

// ---- Clip internals (yaudio_clip.c) ----
/** @brief 0 if the handle isn't valid anymore. */
CLIP* yaudio_clip_get(const YAUDIO_CONTEXT* context, YAUDIO_CLIP_HANDLE handle);
/** @brief Frees unloaded clips that nothing uses anymore. */
void yaudio_clips_update(YAUDIO_CONTEXT* context);
/** @brief Frees all. No job may be running. */
void yaudio_clips_destroy(YAUDIO_CONTEXT* context);
