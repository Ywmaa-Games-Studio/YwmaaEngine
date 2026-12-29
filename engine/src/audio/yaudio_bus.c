#include "yaudio_bus.h"

#include "yaudio_internal.h"

#include <math.h>
#include <stdatomic.h>
#include <string.h>

static inline u32 f32_to_bits(f32 v) {
    u32 bits = 0;
    memcpy(&bits, &v, sizeof(bits));
    return bits;
}

static inline f32 bits_to_f32(u32 bits) {
    f32 v = 0.0f;
    memcpy(&v, &bits, sizeof(v));
    return v;
}

static b8 bus_gain_is_valid(f32 gain) {
    return isfinite(gain) && gain >= 0.0f;
}

void yaudio_buses_init(YAUDIO_CONTEXT* context) {
    static const char* const builtin_names[5] = {
        YAUDIO_BUS_MASTER,
        YAUDIO_BUS_MUSIC,
        YAUDIO_BUS_SFX,
        YAUDIO_BUS_VOICE,
        YAUDIO_BUS_UI,
    };
    memset(context->buses, 0, sizeof(context->buses));
    memset(context->buses_rt, 0, sizeof(context->buses_rt));
    for (u32 i = 0; i < YAUDIO_MAX_BUSES; ++i) {
        context->buses[i].generation = 1;
        atomic_init(&context->bus_meters[i].peak_bits[0], 0);
        atomic_init(&context->bus_meters[i].peak_bits[1], 0);
        atomic_init(&context->bus_meters[i].rms_bits[0], 0);
        atomic_init(&context->bus_meters[i].rms_bits[1], 0);
        atomic_init(&context->bus_meters[i].clip_count, 0);
    }
    for (u32 i = 0; i < 5; ++i) {
        BUS_SLOT* slot = &context->buses[i];
        slot->is_used = true;
        slot->is_builtin = true;
        slot->parent_index = 0;
        slot->gain = 1.0f;
        strncpy(slot->name, builtin_names[i], YAUDIO_BUS_NAME_MAX - 1);

        BUS_RT* rt = &context->buses_rt[i];
        rt->gain = 1.0f;
        rt->is_active = true;
        rt->parent_index = 0;
        rt->gain_ramp.value = rt->gain_ramp.target = 1.0f;
        rt->voice_gate.value = rt->voice_gate.target = 1.0f;
    }
    context->using_default_graph = true;
}

u32 yaudio_bus_index_get(const YAUDIO_CONTEXT* context, YAUDIO_BUS_HANDLE bus) {
    if (!context || !bus.generation || bus.index >= YAUDIO_MAX_BUSES) return YAUDIO_MAX_BUSES;
    const BUS_SLOT* slot = &context->buses[bus.index];
    return (slot->is_used && slot->generation == bus.generation) ? bus.index : YAUDIO_MAX_BUSES;
}

YAUDIO_BUS_HANDLE yaudio_bus_master(const YAUDIO_CONTEXT* context) {
    if (!context || !context->buses[0].is_used) return YAUDIO_INVALID_BUS;
    return (YAUDIO_BUS_HANDLE){0, context->buses[0].generation};
}

YAUDIO_BUS_HANDLE yaudio_bus_find(const YAUDIO_CONTEXT* context, const char* name) {
    if (!context || !name || !name[0]) return YAUDIO_INVALID_BUS;
    for (u32 i = 0; i < YAUDIO_MAX_BUSES; ++i) {
        const BUS_SLOT* slot = &context->buses[i];
        if (slot->is_used && strcmp(slot->name, name) == 0) {
            return (YAUDIO_BUS_HANDLE){i, slot->generation};
        }
    }
    return YAUDIO_INVALID_BUS;
}

b8 yaudio_bus_is_valid(const YAUDIO_CONTEXT* context, YAUDIO_BUS_HANDLE bus) {
    return yaudio_bus_index_get(context, bus) < YAUDIO_MAX_BUSES;
}

const char* yaudio_bus_name(const YAUDIO_CONTEXT* context, YAUDIO_BUS_HANDLE bus) {
    const u32 index = yaudio_bus_index_get(context, bus);
    return index < YAUDIO_MAX_BUSES ? context->buses[index].name : "";
}

u32 yaudio_bus_count(const YAUDIO_CONTEXT* context) {
    if (!context) return 0;
    u32 count = 0;
    for (u32 i = 0; i < YAUDIO_MAX_BUSES; ++i) {
        if (context->buses[i].is_used) ++count;
    }
    return count;
}

YAUDIO_BUS_HANDLE yaudio_bus_at(const YAUDIO_CONTEXT* context, u32 slot_index) {
    if (!context || slot_index >= YAUDIO_MAX_BUSES || !context->buses[slot_index].is_used) {
        return YAUDIO_INVALID_BUS;
    }
    return (YAUDIO_BUS_HANDLE){slot_index, context->buses[slot_index].generation};
}

b8 yaudio_bus_create(YAUDIO_CONTEXT* context, const char* name, YAUDIO_BUS_HANDLE parent, YAUDIO_BUS_HANDLE* out_bus) {
    if (out_bus) *out_bus = YAUDIO_INVALID_BUS;
    if (!context || !name || !name[0]) return false;
    const size_t len = strlen(name);
    if (len >= YAUDIO_BUS_NAME_MAX) return false;
    if (yaudio_bus_is_valid(context, yaudio_bus_find(context, name))) return false;

    u32 parent_index = 0;
    if (parent.generation != 0) {
        parent_index = yaudio_bus_index_get(context, parent);
        if (parent_index >= YAUDIO_MAX_BUSES) return false;
    }

    u32 free_index = YAUDIO_MAX_BUSES;
    for (u32 i = 0; i < YAUDIO_MAX_BUSES; ++i) {
        if (!context->buses[i].is_used) {
            free_index = i;
            break;
        }
    }
    if (free_index >= YAUDIO_MAX_BUSES) return false;

    const COMMAND cmd = {
        .type = COMMAND_BUS_CONFIG,
        .value = 1.0f,
        .bus = {.index = free_index, .parent_index = parent_index, .flag = true},
    };
    if (!yaudio_command_push(context, &cmd)) return false;

    BUS_SLOT* slot = &context->buses[free_index];
    slot->is_used = true;
    slot->is_builtin = false;
    slot->muted = false;
    slot->solo = false;
    slot->parent_index = parent_index;
    slot->gain = 1.0f;
    memcpy(slot->name, name, len + 1);

    atomic_store_explicit(&context->bus_meters[free_index].peak_bits[0], 0, memory_order_relaxed);
    atomic_store_explicit(&context->bus_meters[free_index].peak_bits[1], 0, memory_order_relaxed);
    atomic_store_explicit(&context->bus_meters[free_index].rms_bits[0], 0, memory_order_relaxed);
    atomic_store_explicit(&context->bus_meters[free_index].rms_bits[1], 0, memory_order_relaxed);
    atomic_store_explicit(&context->bus_meters[free_index].clip_count, 0, memory_order_relaxed);

    if (out_bus) *out_bus = (YAUDIO_BUS_HANDLE){free_index, slot->generation};
    if (context->using_default_graph) {
        yaudio_graph_reset_default(context);
    }
    return true;
}

b8 yaudio_bus_destroy(YAUDIO_CONTEXT* context, YAUDIO_BUS_HANDLE bus) {
    const u32 index = yaudio_bus_index_get(context, bus);
    if (index >= YAUDIO_MAX_BUSES || context->buses[index].is_builtin) return false;

    const u32 new_parent = context->buses[index].parent_index < YAUDIO_MAX_BUSES ? context->buses[index].parent_index : 0;
    const COMMAND cmd = {
        .type = COMMAND_BUS_CONFIG,
        .bus = {.index = index, .parent_index = new_parent, .flag = false},
    };
    if (!yaudio_command_push(context, &cmd)) return false;

    // Reparent any child buses so the hierarchy stays intact.
    for (u32 i = 1; i < YAUDIO_MAX_BUSES; ++i) {
        if (context->buses[i].is_used && context->buses[i].parent_index == index) {
            context->buses[i].parent_index = new_parent;
        }
    }

    BUS_SLOT* slot = &context->buses[index];
    slot->is_used = false;
    slot->muted = false;
    slot->solo = false;
    slot->name[0] = '\0';
    if (!++slot->generation) slot->generation = 1;

    if (context->using_default_graph) {
        yaudio_graph_reset_default(context);
    }
    return true;
}

b8 yaudio_bus_gain_set(YAUDIO_CONTEXT* context, YAUDIO_BUS_HANDLE bus, f32 gain) {
    const u32 index = yaudio_bus_index_get(context, bus);
    if (index >= YAUDIO_MAX_BUSES || !bus_gain_is_valid(gain)) return false;
    const COMMAND cmd = {
        .type = COMMAND_BUS_GAIN,
        .value = gain,
        .bus = {.index = index},
    };
    if (!yaudio_command_push(context, &cmd)) return false;
    context->buses[index].gain = gain;
    return true;
}

f32 yaudio_bus_gain_get(const YAUDIO_CONTEXT* context, YAUDIO_BUS_HANDLE bus) {
    const u32 index = yaudio_bus_index_get(context, bus);
    return index < YAUDIO_MAX_BUSES ? context->buses[index].gain : 0.0f;
}

b8 yaudio_bus_mute_set(YAUDIO_CONTEXT* context, YAUDIO_BUS_HANDLE bus, b8 muted) {
    const u32 index = yaudio_bus_index_get(context, bus);
    if (index >= YAUDIO_MAX_BUSES) return false;
    const COMMAND cmd = {
        .type = COMMAND_BUS_MUTE,
        .bus = {.index = index, .flag = muted ? true : false},
    };
    if (!yaudio_command_push(context, &cmd)) return false;
    context->buses[index].muted = muted ? true : false;
    return true;
}

b8 yaudio_bus_mute_get(const YAUDIO_CONTEXT* context, YAUDIO_BUS_HANDLE bus) {
    const u32 index = yaudio_bus_index_get(context, bus);
    return index < YAUDIO_MAX_BUSES ? context->buses[index].muted : false;
}

b8 yaudio_bus_solo_set(YAUDIO_CONTEXT* context, YAUDIO_BUS_HANDLE bus, b8 solo) {
    const u32 index = yaudio_bus_index_get(context, bus);
    if (index >= YAUDIO_MAX_BUSES) return false;
    const COMMAND cmd = {
        .type = COMMAND_BUS_SOLO,
        .bus = {.index = index, .flag = solo ? true : false},
    };
    if (!yaudio_command_push(context, &cmd)) return false;
    context->buses[index].solo = solo ? true : false;
    return true;
}

b8 yaudio_bus_solo_get(const YAUDIO_CONTEXT* context, YAUDIO_BUS_HANDLE bus) {
    const u32 index = yaudio_bus_index_get(context, bus);
    return index < YAUDIO_MAX_BUSES ? context->buses[index].solo : false;
}

b8 yaudio_bus_meter(const YAUDIO_CONTEXT* context, YAUDIO_BUS_HANDLE bus, YAUDIO_BUS_METER* out_meter) {
    if (out_meter) *out_meter = (YAUDIO_BUS_METER){0};
    const u32 index = yaudio_bus_index_get(context, bus);
    if (index >= YAUDIO_MAX_BUSES || !out_meter) return false;
    const BUS_METER_ATOMICS* m = &context->bus_meters[index];
    out_meter->peak[0] = bits_to_f32(atomic_load_explicit(&m->peak_bits[0], memory_order_relaxed));
    out_meter->peak[1] = bits_to_f32(atomic_load_explicit(&m->peak_bits[1], memory_order_relaxed));
    out_meter->rms[0] = bits_to_f32(atomic_load_explicit(&m->rms_bits[0], memory_order_relaxed));
    out_meter->rms[1] = bits_to_f32(atomic_load_explicit(&m->rms_bits[1], memory_order_relaxed));
    out_meter->clip_count = atomic_load_explicit(&m->clip_count, memory_order_relaxed);
    return true;
}

// ---- Audio-thread helpers ----

static b8 bus_is_ancestor_rt(const YAUDIO_CONTEXT* context, u32 ancestor, u32 bus) {
    if (bus == ancestor) return false;
    u32 cur = bus;
    for (u32 depth = 0; depth < YAUDIO_MAX_BUSES; ++depth) {
        if (cur >= YAUDIO_MAX_BUSES || !context->buses_rt[cur].is_active) return false;
        const u32 parent = context->buses_rt[cur].parent_index;
        if (parent >= YAUDIO_MAX_BUSES || parent == cur) return false;
        if (parent == ancestor) return true;
        cur = parent;
    }
    return false;
}

void yaudio_buses_rt_recompute_ramps(YAUDIO_CONTEXT* context) {
    b8 any_solo = false;
    for (u32 i = 0; i < YAUDIO_MAX_BUSES; ++i) {
        if (context->buses_rt[i].is_active && context->buses_rt[i].solo) {
            any_solo = true;
            break;
        }
    }

    for (u32 b = 0; b < YAUDIO_MAX_BUSES; ++b) {
        BUS_RT* rt = &context->buses_rt[b];
        if (!rt->is_active) {
            yaudio_ramp_to(&rt->gain_ramp, 0.0f, YAUDIO_RAMP_FRAMES);
            yaudio_ramp_to(&rt->voice_gate, 0.0f, YAUDIO_RAMP_FRAMES);
            continue;
        }

        b8 has_solo_non_master_ancestor = false;
        u32 cur = b;
        for (u32 depth = 0; depth < YAUDIO_MAX_BUSES && cur != 0; ++depth) {
            const u32 parent = context->buses_rt[cur].parent_index;
            if (parent == 0 || parent >= YAUDIO_MAX_BUSES || parent == cur) break;
            if (context->buses_rt[parent].is_active && context->buses_rt[parent].solo) {
                has_solo_non_master_ancestor = true;
                break;
            }
            cur = parent;
        }

        b8 has_solo_descendant = false;
        if (any_solo) {
            for (u32 d = 0; d < YAUDIO_MAX_BUSES; ++d) {
                if (context->buses_rt[d].is_active && context->buses_rt[d].solo && bus_is_ancestor_rt(context, b, d)) {
                    has_solo_descendant = true;
                    break;
                }
            }
        }

        f32 voice_target = 1.0f;
        f32 bus_target = rt->gain;
        if (rt->muted) {
            voice_target = 0.0f;
            bus_target = 0.0f;
        } else if (any_solo) {
            voice_target = (rt->solo || has_solo_non_master_ancestor) ? 1.0f : 0.0f;
            bus_target = (b == 0 || rt->solo || has_solo_non_master_ancestor || has_solo_descendant) ? rt->gain : 0.0f;
        }

        if (bus_target != rt->gain_ramp.target) {
            yaudio_ramp_to(&rt->gain_ramp, bus_target, YAUDIO_RAMP_FRAMES);
        }
        if (voice_target != rt->voice_gate.target) {
            yaudio_ramp_to(&rt->voice_gate, voice_target, YAUDIO_RAMP_FRAMES);
        }
    }
}

void yaudio_buses_rt_meter_begin(YAUDIO_CONTEXT* context) {
    for (u32 i = 0; i < YAUDIO_MAX_BUSES; ++i) {
        context->buses_rt[i].published_in_mix = false;
    }
}

static void meter_publish_bus(YAUDIO_CONTEXT* context, u32 bus_index, const BUS_RT* rt) {
    BUS_METER_ATOMICS* m = &context->bus_meters[bus_index];
    const f64 inv = rt->acc_frames ? 1.0 / (f64)rt->acc_frames : 0.0;
    const f32 rms0 = (f32)sqrt(rt->acc_sum_sq[0] * inv);
    const f32 rms1 = context->channel_count == 2 ? (f32)sqrt(rt->acc_sum_sq[1] * inv) : rms0;
    const f32 peak1 = context->channel_count == 2 ? rt->acc_peak[1] : rt->acc_peak[0];
    atomic_store_explicit(&m->peak_bits[0], f32_to_bits(rt->acc_peak[0]), memory_order_relaxed);
    atomic_store_explicit(&m->peak_bits[1], f32_to_bits(peak1), memory_order_relaxed);
    atomic_store_explicit(&m->rms_bits[0], f32_to_bits(rms0), memory_order_relaxed);
    atomic_store_explicit(&m->rms_bits[1], f32_to_bits(rms1), memory_order_relaxed);
}

void yaudio_bus_rt_meter_record(YAUDIO_CONTEXT* context, u32 bus_index, const f32* buf, u32 frame_count) {
    if (bus_index >= YAUDIO_MAX_BUSES || !frame_count) return;
    BUS_RT* rt = &context->buses_rt[bus_index];
    const u32 ch = context->channel_count;
    u32 clip_delta = 0;
    for (u32 i = 0; i < frame_count; ++i) {
        for (u32 c = 0; c < ch; ++c) {
            const f32 raw = buf[i * ch + c];
            const f32 s = isfinite(raw) ? raw : 0.0f;
            const f32 a = fabsf(s);
            if (a > rt->acc_peak[c]) rt->acc_peak[c] = a;
            rt->acc_sum_sq[c] += (f64)s * (f64)s;
            if (a > 1.0f) ++clip_delta;
        }
    }
    if (clip_delta) {
        atomic_fetch_add_explicit(&context->bus_meters[bus_index].clip_count, clip_delta, memory_order_relaxed);
    }
    rt->acc_frames += frame_count;
    if (rt->acc_frames >= YAUDIO_BLOCK_FRAMES) {
        meter_publish_bus(context, bus_index, rt);
        rt->published_in_mix = true;
        rt->acc_peak[0] = rt->acc_peak[1] = 0.0f;
        rt->acc_sum_sq[0] = rt->acc_sum_sq[1] = 0.0;
        rt->acc_frames = 0;
    }
}

void yaudio_buses_rt_meter_flush(YAUDIO_CONTEXT* context) {
    for (u32 i = 0; i < YAUDIO_MAX_BUSES; ++i) {
        const BUS_RT* rt = &context->buses_rt[i];
        if (rt->is_active && !rt->published_in_mix && rt->acc_frames > 0) {
            meter_publish_bus(context, i, rt);
        }
    }
}
