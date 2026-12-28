#include "yanim_graph.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ytext.h"
#include "io/filesystem.h"
#include "math/ymath.h"
#include "memory/scratch_arena.h"
#include "systems/animation_clip.h"
#include "systems/job_system.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(YMEMORY_NO_THREADS) && !defined(YPLATFORM_NONE)
#include <stdatomic.h>
static _Atomic u64 g_graph_revision_seq = 1ULL;
static u64 next_revision(void) {
    return atomic_fetch_add_explicit(&g_graph_revision_seq, 1ULL, memory_order_relaxed);
}
#else
static u64 g_graph_revision_seq = 1ULL;
static u64 next_revision(void) {
    return g_graph_revision_seq++;
}
#endif

#define YANIM_STACK_JOINTS 128U
#define YANIM_STACK_REGS 8U
#define YANIM_ALIGN16(n) (((u64)(n) + 15ULL) & ~15ULL)

//START Runtime POD structs (stored flat inside YANIM_INSTANCE, zero pointers)
typedef struct YANIM_SM_STATE_RT {
    u16 active_state;
    u16 prev_state;
    f32 state_time;
    f32 prev_time;
    f32 trans_elapsed;
    f32 trans_duration;
    f32 last_dt;
    u8 trans_blend;       // E_YANIM_TRANSITION_BLEND
    b8 in_transition;
    b8 has_last_pose;
    b8 has_prev_pose;
    Vector3 dead_root_vel;
    Vector3 dead_root_ang_vel;
    YANIM_ROOT_DELTA last_root_delta;
} YANIM_SM_STATE_RT;

typedef struct YANIM_SLOT_RT {
    i32 clip_index;       // -1 when inactive
    f32 time;
    f32 duration;
    f32 speed;
    f32 blend_in;
    f32 blend_out;
    f32 weight;
    b8 is_active;
    b8 stopping;
    u8 pad[2];
} YANIM_SLOT_RT;
//END Runtime POD structs

//START Helpers
static f32 clamp_f32(f32 x, f32 lo, f32 hi) {
    return x < lo ? lo : (x > hi ? hi : x);
}

static b8 grow_buf(void** ptr, u32 count, u32* capacity, u64 elem_size, u32 need) {
    if (count + need <= *capacity) return true;
    u32 new_cap = *capacity ? *capacity * 2U : 16U;
    while (new_cap < count + need) new_cap *= 2U;
    void* mem = yallocate_aligned((u64)new_cap * elem_size, 16, MEMORY_TAG_RESOURCE);
    if (!mem) return false;
    if (count && *ptr) memcpy(mem, *ptr, (u64)count * elem_size);
    if (*ptr) yfree(*ptr);
    *ptr = mem;
    *capacity = new_cap;
    return true;
}

static void* dup_array(const void* src, u32 count, u64 elem_size) {
    if (!count || !src) return 0;
    const u64 bytes = (u64)count * elem_size;
    void* dst = yallocate_aligned(bytes, 16, MEMORY_TAG_RESOURCE);
    if (dst) memcpy(dst, src, bytes);
    return dst;
}

static yname name_or_none(const char* s) {
    return (s && s[0]) ? yname_create(s) : YNAME_NONE;
}

static u64 fnv1a_u64(u64 h, const void* data, u64 len) {
    const u8* p = (const u8*)data;
    for (u64 i = 0; i < len; ++i) {
        h ^= (u64)p[i];
        h *= 1099511628211ULL;
    }
    return h;
}
//END Helpers

//START Builder
struct YANIM_GRAPH_BUILDER {
    ASSET_ID id;
    u16 output_node;
    E_YANIM_ROOT_MOTION_MODE root_motion_mode;
    yname root_joint;
    b8 failed;

    YANIM_PARAM_DESC* params;
    u32 param_count, param_cap;

    YANIM_MASK_DEF* masks;
    u32 mask_count, mask_cap;
    YANIM_MASK_RULE* mask_rules;
    u32 mask_rule_count, mask_rule_cap;

    YANIM_NODE* nodes;
    u32 node_count, node_cap;

    YANIM_BLEND1D_SAMPLE* blend1d_samples;
    u32 blend1d_count, blend1d_cap;
    YANIM_BLEND2D_SAMPLE* blend2d_samples;
    u32 blend2d_count, blend2d_cap;

    YANIM_SM_STATE* states;
    u32 state_count, state_cap;
    YANIM_SM_TRANSITION* transitions;
    u32 trans_count, trans_cap;
    YANIM_CONDITION* conditions;
    u32 cond_count, cond_cap;

    yname* markers;
    u32 marker_count, marker_cap;

    // Pending entry state names (resolved at compile so states may be added after node creation).
    yname sm_entry_names[YANIM_MAX_NODES];
    // Per-SM temporary dynamic lists converted into contiguous spans during compile.
    u32 sm_state_owners[YANIM_MAX_STATES * 4U];
    u32 sm_trans_owners[YANIM_MAX_STATES * 8U];
    yname trans_from_names[YANIM_MAX_STATES * 8U];
    yname trans_to_names[YANIM_MAX_STATES * 8U];
};

YANIM_GRAPH_BUILDER* yanim_graph_builder_create(ASSET_ID id) {
    YANIM_GRAPH_BUILDER* b = yallocate_aligned(sizeof(YANIM_GRAPH_BUILDER), 16, MEMORY_TAG_RESOURCE);
    if (!b) return 0;
    yzero_memory(b, sizeof(*b));
    b->id = id;
    b->output_node = YANIM_NODE_NONE;
    for (u32 i = 0; i < YANIM_MAX_NODES; ++i) b->sm_entry_names[i] = YNAME_NONE;
    return b;
}

void yanim_graph_builder_destroy(YANIM_GRAPH_BUILDER* b) {
    if (!b) return;
    if (b->params) yfree(b->params);
    if (b->masks) yfree(b->masks);
    if (b->mask_rules) yfree(b->mask_rules);
    if (b->nodes) yfree(b->nodes);
    if (b->blend1d_samples) yfree(b->blend1d_samples);
    if (b->blend2d_samples) yfree(b->blend2d_samples);
    if (b->states) yfree(b->states);
    if (b->transitions) yfree(b->transitions);
    if (b->conditions) yfree(b->conditions);
    if (b->markers) yfree(b->markers);
    yfree(b);
}

static YANIM_PARAM_ID builder_param_find(const YANIM_GRAPH_BUILDER* b, yname name) {
    if (name == YNAME_NONE) return YANIM_PARAM_INVALID;
    for (u32 i = 0; i < b->param_count; ++i) {
        if (b->params[i].name == name) return (YANIM_PARAM_ID)i;
    }
    return YANIM_PARAM_INVALID;
}

static u16 builder_mask_find(const YANIM_GRAPH_BUILDER* b, yname name) {
    if (name == YNAME_NONE) return YANIM_MASK_NONE;
    for (u32 i = 0; i < b->mask_count; ++i) {
        if (b->masks[i].name == name) return (u16)i;
    }
    return YANIM_MASK_NONE;
}

static u32 builder_markers_add(YANIM_GRAPH_BUILDER* b, const yname* markers, u32 count) {
    if (!markers || !count) return 0U;
    if (!grow_buf((void**)&b->markers, b->marker_count, &b->marker_cap, sizeof(yname), count)) {
        b->failed = true;
        return 0U;
    }
    const u32 off = b->marker_count;
    memcpy(b->markers + off, markers, sizeof(yname) * count);
    b->marker_count += count;
    return off;
}

YANIM_PARAM_ID yanim_graph_builder_param_add(YANIM_GRAPH_BUILDER* b, const char* name, E_YANIM_PARAM_TYPE type, YANIM_PARAM_VALUE default_value, f32 min, f32 max) {
    if (!b || !name || !name[0] || b->param_count >= YANIM_MAX_PARAMS) return YANIM_PARAM_INVALID;
    const yname yn = yname_create(name);
    const YANIM_PARAM_ID existing = builder_param_find(b, yn);
    if (existing != YANIM_PARAM_INVALID) return existing;
    if (!grow_buf((void**)&b->params, b->param_count, &b->param_cap, sizeof(YANIM_PARAM_DESC), 1U)) {
        b->failed = true;
        return YANIM_PARAM_INVALID;
    }
    const YANIM_PARAM_ID id = (YANIM_PARAM_ID)b->param_count++;
    b->params[id] = (YANIM_PARAM_DESC){.name = yn, .type = type, .default_value = default_value, .min = min, .max = max};
    return id;
}

u16 yanim_graph_builder_mask_add(YANIM_GRAPH_BUILDER* b, const char* name, const YANIM_MASK_RULE* rules, u32 rule_count) {
    if (!b || !name || !name[0]) return YANIM_MASK_NONE;
    if (!grow_buf((void**)&b->masks, b->mask_count, &b->mask_cap, sizeof(YANIM_MASK_DEF), 1U)) {
        b->failed = true;
        return YANIM_MASK_NONE;
    }
    u32 rule_off = b->mask_rule_count;
    if (rule_count && rules) {
        if (!grow_buf((void**)&b->mask_rules, b->mask_rule_count, &b->mask_rule_cap, sizeof(YANIM_MASK_RULE), rule_count)) {
            b->failed = true;
            return YANIM_MASK_NONE;
        }
        memcpy(b->mask_rules + rule_off, rules, sizeof(YANIM_MASK_RULE) * rule_count);
        b->mask_rule_count += rule_count;
    }
    const u16 idx = (u16)b->mask_count++;
    b->masks[idx] = (YANIM_MASK_DEF){.name = yname_create(name), .rule_offset = rule_off, .rule_count = rule_count};
    return idx;
}

static u16 builder_node_add(YANIM_GRAPH_BUILDER* b, const char* name, E_YANIM_NODE_TYPE type) {
    if (!b || !name || !name[0] || b->node_count >= YANIM_MAX_NODES) return YANIM_NODE_NONE;
    if (!grow_buf((void**)&b->nodes, b->node_count, &b->node_cap, sizeof(YANIM_NODE), 1U)) {
        b->failed = true;
        return YANIM_NODE_NONE;
    }
    const u16 idx = (u16)b->node_count++;
    YANIM_NODE* n = &b->nodes[idx];
    yzero_memory(n, sizeof(*n));
    n->name = yname_create(name);
    n->type = type;
    n->pose_reg = YANIM_NODE_NONE;
    n->runtime_index = YANIM_NODE_NONE;
    n->clip_slot = YANIM_NODE_NONE;
    return idx;
}

u16 yanim_graph_builder_node_clip(YANIM_GRAPH_BUILDER* b, const char* name, const char* clip, b8 loop, f32 speed, const char* speed_param, const char* sync_group, E_YANIM_EVENT_POLICY events) {
    const u16 idx = builder_node_add(b, name, YANIM_NODE_CLIP);
    if (idx == YANIM_NODE_NONE) return idx;
    YANIM_NODE* n = &b->nodes[idx];
    n->event_policy = (u8)events;
    n->sync_group = name_or_none(sync_group);
    n->clip.clip = name_or_none(clip);
    n->clip.loop = loop;
    n->clip.speed = speed == 0.0f ? 1.0f : speed;
    n->clip.speed_param = builder_param_find(b, name_or_none(speed_param));
    return idx;
}

static int compare_blend1d_sample(const void* a, const void* b) {
    const f32 xa = ((const YANIM_BLEND1D_SAMPLE*)a)->x;
    const f32 xb = ((const YANIM_BLEND1D_SAMPLE*)b)->x;
    return xa < xb ? -1 : (xa > xb ? 1 : 0);
}

u16 yanim_graph_builder_node_blend1d(YANIM_GRAPH_BUILDER* b, const char* name, const char* param, const YANIM_BLEND1D_SAMPLE* samples, u32 sample_count, const char* sync_group, const yname* markers, u32 marker_count, E_YANIM_EVENT_POLICY events) {
    const u16 idx = builder_node_add(b, name, YANIM_NODE_BLEND_1D);
    if (idx == YANIM_NODE_NONE) return idx;
    u32 off = b->blend1d_count;
    if (sample_count && samples) {
        if (!grow_buf((void**)&b->blend1d_samples, b->blend1d_count, &b->blend1d_cap, sizeof(YANIM_BLEND1D_SAMPLE), sample_count)) {
            b->failed = true;
            return YANIM_NODE_NONE;
        }
        for (u32 i = 0; i < sample_count; ++i) {
            YANIM_BLEND1D_SAMPLE s = samples[i];
            if (s.speed == 0.0f) s.speed = 1.0f;
            if (s.child_node != YANIM_NODE_NONE) s.clip = YNAME_NONE;
            s.clip_slot = YANIM_NODE_NONE;
            b->blend1d_samples[off + i] = s;
        }
        qsort(b->blend1d_samples + off, sample_count, sizeof(YANIM_BLEND1D_SAMPLE), compare_blend1d_sample);
        b->blend1d_count += sample_count;
    }
    const u32 moff = builder_markers_add(b, markers, marker_count);
    YANIM_NODE* n = &b->nodes[idx];
    n->event_policy = (u8)events;
    n->sync_group = name_or_none(sync_group);
    n->marker_offset = moff;
    n->marker_count = marker_count;
    n->blend1d.param = builder_param_find(b, name_or_none(param));
    n->blend1d.sample_offset = off;
    n->blend1d.sample_count = sample_count;
    return idx;
}

u16 yanim_graph_builder_node_blend2d(YANIM_GRAPH_BUILDER* b, const char* name, const char* param_x, const char* param_y, E_YANIM_BLEND2D_MODE mode, const YANIM_BLEND2D_SAMPLE* samples, u32 sample_count, const char* sync_group, const yname* markers, u32 marker_count, E_YANIM_EVENT_POLICY events) {
    const u16 idx = builder_node_add(b, name, YANIM_NODE_BLEND_2D);
    if (idx == YANIM_NODE_NONE) return idx;
    u32 off = b->blend2d_count;
    if (sample_count && samples) {
        if (!grow_buf((void**)&b->blend2d_samples, b->blend2d_count, &b->blend2d_cap, sizeof(YANIM_BLEND2D_SAMPLE), sample_count)) {
            b->failed = true;
            return YANIM_NODE_NONE;
        }
        for (u32 i = 0; i < sample_count; ++i) {
            YANIM_BLEND2D_SAMPLE s = samples[i];
            if (s.speed == 0.0f) s.speed = 1.0f;
            if (s.child_node != YANIM_NODE_NONE) s.clip = YNAME_NONE;
            s.clip_slot = YANIM_NODE_NONE;
            b->blend2d_samples[off + i] = s;
        }
        b->blend2d_count += sample_count;
    }
    const u32 moff = builder_markers_add(b, markers, marker_count);
    YANIM_NODE* n = &b->nodes[idx];
    n->event_policy = (u8)events;
    n->sync_group = name_or_none(sync_group);
    n->marker_offset = moff;
    n->marker_count = marker_count;
    n->blend2d.param_x = builder_param_find(b, name_or_none(param_x));
    n->blend2d.param_y = builder_param_find(b, name_or_none(param_y));
    n->blend2d.mode = mode;
    n->blend2d.sample_offset = off;
    n->blend2d.sample_count = sample_count;
    return idx;
}

u16 yanim_graph_builder_node_state_machine(YANIM_GRAPH_BUILDER* b, const char* name, const char* entry_state) {
    const u16 idx = builder_node_add(b, name, YANIM_NODE_STATE_MACHINE);
    if (idx == YANIM_NODE_NONE) return idx;
    b->sm_entry_names[idx] = name_or_none(entry_state);
    b->nodes[idx].sm.entry_state = YANIM_STATE_NONE;
    return idx;
}

u16 yanim_graph_builder_sm_state_add(YANIM_GRAPH_BUILDER* b, u16 sm_node, const char* state_name, u16 child_node, const char* clip, b8 loop, f32 speed, const char* sync_group) {
    if (!b || sm_node >= b->node_count || b->nodes[sm_node].type != YANIM_NODE_STATE_MACHINE || !state_name || !state_name[0]) return YANIM_STATE_NONE;
    if (b->state_count >= YANIM_MAX_STATES * 4U) return YANIM_STATE_NONE;
    if (!grow_buf((void**)&b->states, b->state_count, &b->state_cap, sizeof(YANIM_SM_STATE), 1U)) {
        b->failed = true;
        return YANIM_STATE_NONE;
    }
    const u32 idx = b->state_count++;
    b->sm_state_owners[idx] = sm_node;
    b->states[idx] = (YANIM_SM_STATE){
        .name = yname_create(state_name),
        .node = child_node,
        .clip = child_node == YANIM_NODE_NONE ? name_or_none(clip) : YNAME_NONE,
        .speed = speed == 0.0f ? 1.0f : speed,
        .loop = loop,
        .sync_group = name_or_none(sync_group),
        .clip_slot = YANIM_NODE_NONE,
    };
    return (u16)idx;
}

b8 yanim_graph_builder_sm_transition_add(YANIM_GRAPH_BUILDER* b, u16 sm_node, const char* from_state, const char* to_state, f32 duration, E_YANIM_TRANSITION_BLEND blend_mode, i16 priority, b8 has_exit_time, f32 exit_time, b8 sync_phase, b8 can_transition_to_self, const YANIM_CONDITION* conditions, u32 condition_count) {
    if (!b || sm_node >= b->node_count || b->nodes[sm_node].type != YANIM_NODE_STATE_MACHINE || !to_state || !to_state[0]) return false;
    if (b->trans_count >= YANIM_MAX_STATES * 8U) return false;
    if (!grow_buf((void**)&b->transitions, b->trans_count, &b->trans_cap, sizeof(YANIM_SM_TRANSITION), 1U)) {
        b->failed = true;
        return false;
    }
    u32 cond_off = b->cond_count;
    if (condition_count && conditions) {
        if (!grow_buf((void**)&b->conditions, b->cond_count, &b->cond_cap, sizeof(YANIM_CONDITION), condition_count)) {
            b->failed = true;
            return false;
        }
        memcpy(b->conditions + cond_off, conditions, sizeof(YANIM_CONDITION) * condition_count);
        b->cond_count += condition_count;
    }
    const u32 idx = b->trans_count++;
    b->sm_trans_owners[idx] = sm_node;
    b->trans_from_names[idx] = (from_state && strcmp(from_state, "*") == 0) ? YNAME_NONE : name_or_none(from_state);
    b->trans_to_names[idx] = yname_create(to_state);
    b->transitions[idx] = (YANIM_SM_TRANSITION){
        .from_state = YANIM_STATE_ANY,
        .to_state = YANIM_STATE_NONE,
        .duration = duration > 0.0f ? duration : 0.0f,
        .blend_mode = blend_mode,
        .priority = priority,
        .has_exit_time = has_exit_time,
        .exit_time = clamp_f32(exit_time, 0.0f, 1.0f),
        .sync_phase = sync_phase,
        .can_transition_to_self = can_transition_to_self,
        .cond_offset = cond_off,
        .cond_count = condition_count,
    };
    return true;
}

u16 yanim_graph_builder_node_layered(YANIM_GRAPH_BUILDER* b, const char* name, u16 base_node, u16 overlay_node, const char* mask_name, f32 weight, const char* weight_param, E_YANIM_ADDITIVE_SPACE additive_space, E_YANIM_REF_POSE ref_pose) {
    const u16 idx = builder_node_add(b, name, YANIM_NODE_LAYERED);
    if (idx == YANIM_NODE_NONE) return idx;
    YANIM_NODE* n = &b->nodes[idx];
    n->layered.base_node = base_node;
    n->layered.overlay_node = overlay_node;
    n->layered.mask_index = builder_mask_find(b, name_or_none(mask_name));
    n->layered.weight = clamp_f32(weight, 0.0f, 1.0f);
    n->layered.weight_param = builder_param_find(b, name_or_none(weight_param));
    n->layered.additive_space = additive_space;
    n->layered.ref_pose = ref_pose;
    return idx;
}

u16 yanim_graph_builder_node_additive(YANIM_GRAPH_BUILDER* b, const char* name, u16 base_node, u16 additive_node, const char* ref_clip, E_YANIM_ADDITIVE_SPACE space, f32 weight, const char* weight_param, const char* mask_name) {
    const u16 idx = builder_node_add(b, name, YANIM_NODE_ADDITIVE);
    if (idx == YANIM_NODE_NONE) return idx;
    YANIM_NODE* n = &b->nodes[idx];
    n->additive.base_node = base_node;
    n->additive.additive_node = additive_node;
    n->additive.ref_clip = name_or_none(ref_clip);
    n->additive.space = space == YANIM_ADDITIVE_NONE ? YANIM_ADDITIVE_LOCAL : space;
    n->additive.weight = clamp_f32(weight, 0.0f, 1.0f);
    n->additive.weight_param = builder_param_find(b, name_or_none(weight_param));
    n->additive.mask_index = builder_mask_find(b, name_or_none(mask_name));
    n->additive.ref_clip_slot = YANIM_NODE_NONE;
    return idx;
}

u16 yanim_graph_builder_node_slot(YANIM_GRAPH_BUILDER* b, const char* name, const char* slot_name, u16 source_node, const char* mask_name, f32 default_blend_in, f32 default_blend_out, E_YANIM_ADDITIVE_SPACE additive_space, E_YANIM_REF_POSE ref_pose) {
    const u16 idx = builder_node_add(b, name, YANIM_NODE_SLOT);
    if (idx == YANIM_NODE_NONE) return idx;
    YANIM_NODE* n = &b->nodes[idx];
    n->slot.slot_name = (slot_name && slot_name[0]) ? yname_create(slot_name) : n->name;
    n->slot.source_node = source_node;
    n->slot.mask_index = builder_mask_find(b, name_or_none(mask_name));
    n->slot.default_blend_in = default_blend_in > 0.0f ? default_blend_in : 0.0f;
    n->slot.default_blend_out = default_blend_out > 0.0f ? default_blend_out : 0.0f;
    n->slot.additive_space = additive_space;
    n->slot.ref_pose = ref_pose;
    return idx;
}

void yanim_graph_builder_output_set(YANIM_GRAPH_BUILDER* b, u16 output_node) {
    if (b) b->output_node = output_node;
}

void yanim_graph_builder_root_motion_set(YANIM_GRAPH_BUILDER* b, E_YANIM_ROOT_MOTION_MODE mode, const char* root_joint) {
    if (!b) return;
    b->root_motion_mode = mode;
    b->root_joint = name_or_none(root_joint);
}

b8 yanim_graph_builder_clip_distance_match_set(YANIM_GRAPH_BUILDER* b, u16 clip_node, E_YANIM_DISTANCE_MATCH_MODE mode, const char* param, f32 min_rate, f32 max_rate) {
    if (!b || clip_node >= b->node_count || b->nodes[clip_node].type != YANIM_NODE_CLIP) return false;
    YANIM_NODE* n = &b->nodes[clip_node];
    n->clip.distance_mode = mode;
    n->clip.distance_param = builder_param_find(b, name_or_none(param));
    n->clip.min_rate = min_rate > 0.0f ? min_rate : 0.0f;
    n->clip.max_rate = max_rate > 0.0f ? max_rate : 0.0f;
    return true;
}

b8 yanim_graph_builder_sm_state_distance_match_set(YANIM_GRAPH_BUILDER* b, u16 sm_node, const char* state_name, E_YANIM_DISTANCE_MATCH_MODE mode, const char* param, f32 min_rate, f32 max_rate) {
    if (!b || sm_node >= b->node_count || !state_name || !state_name[0]) return false;
    const yname sn = yname_create(state_name);
    for (u32 s = 0; s < b->state_count; ++s) {
        if (b->sm_state_owners[s] == sm_node && b->states[s].name == sn) {
            b->states[s].distance_mode = mode;
            b->states[s].distance_param = builder_param_find(b, name_or_none(param));
            b->states[s].min_rate = min_rate > 0.0f ? min_rate : 0.0f;
            b->states[s].max_rate = max_rate > 0.0f ? max_rate : 0.0f;
            return true;
        }
    }
    return false;
}
//END Builder

//START Compiler
static u16 clip_slot_intern(yname** list, u32* count, u32* cap, yname clip) {
    if (clip == YNAME_NONE) return YANIM_NODE_NONE;
    for (u32 i = 0; i < *count; ++i) {
        if ((*list)[i] == clip) return (u16)i;
    }
    if (!grow_buf((void**)list, *count, cap, sizeof(yname), 1U)) return YANIM_NODE_NONE;
    const u16 idx = (u16)(*count)++;
    (*list)[idx] = clip;
    return idx;
}

static void add_dep_edge(u8 adj[YANIM_MAX_NODES][YANIM_MAX_NODES], u16 indeg[YANIM_MAX_NODES], u16 child, u16 parent, u32 node_count) {
    if (child == YANIM_NODE_NONE || child >= node_count) return;
    if (!adj[child][parent]) {
        adj[child][parent] = 1;
        ++indeg[parent];
    }
}

static b8 node_uses_child(const YANIM_GRAPH* g, u16 parent_idx, u16 child_idx) {
    const YANIM_NODE* n = &g->nodes[parent_idx];
    switch (n->type) {
        case YANIM_NODE_CLIP:
            return false;
        case YANIM_NODE_BLEND_1D:
            for (u32 i = 0; i < n->blend1d.sample_count; ++i) {
                if (g->blend1d_samples[n->blend1d.sample_offset + i].child_node == child_idx) return true;
            }
            return false;
        case YANIM_NODE_BLEND_2D:
            for (u32 i = 0; i < n->blend2d.sample_count; ++i) {
                if (g->blend2d_samples[n->blend2d.sample_offset + i].child_node == child_idx) return true;
            }
            return false;
        case YANIM_NODE_STATE_MACHINE:
            for (u32 i = 0; i < n->sm.state_count; ++i) {
                if (g->states[n->sm.state_offset + i].node == child_idx) return true;
            }
            return false;
        case YANIM_NODE_LAYERED:
            return n->layered.base_node == child_idx || n->layered.overlay_node == child_idx;
        case YANIM_NODE_ADDITIVE:
            return n->additive.base_node == child_idx || n->additive.additive_node == child_idx;
        case YANIM_NODE_SLOT:
            return n->slot.source_node == child_idx;
    }
    return false;
}

static int compare_transition_priority(const void* a, const void* b) {
    const YANIM_SM_TRANSITION* ta = (const YANIM_SM_TRANSITION*)a;
    const YANIM_SM_TRANSITION* tb = (const YANIM_SM_TRANSITION*)b;
    if (ta->priority != tb->priority) return ta->priority > tb->priority ? -1 : 1;
    return 0;
}

YANIM_GRAPH* yanim_graph_compile(YANIM_GRAPH_BUILDER* b) {
    if (!b || b->failed || !b->node_count) {
        PRINT_ERROR("yanim_graph_compile: empty or failed builder.");
        return 0;
    }
    if (b->output_node == YANIM_NODE_NONE || b->output_node >= b->node_count) {
        PRINT_ERROR("yanim_graph_compile: invalid output node.");
        return 0;
    }

    YANIM_GRAPH* g = yallocate_aligned(sizeof(YANIM_GRAPH), 16, MEMORY_TAG_RESOURCE);
    if (!g) return 0;
    yzero_memory(g, sizeof(*g));
    g->id = b->id;
    g->revision = next_revision();
    g->output_node = b->output_node;
    g->root_motion_mode = b->root_motion_mode;
    g->root_joint = b->root_joint;
    g->param_count = b->param_count;
    g->params = dup_array(b->params, b->param_count, sizeof(YANIM_PARAM_DESC));
    g->mask_count = b->mask_count;
    g->masks = dup_array(b->masks, b->mask_count, sizeof(YANIM_MASK_DEF));
    g->mask_rule_count = b->mask_rule_count;
    g->mask_rules = dup_array(b->mask_rules, b->mask_rule_count, sizeof(YANIM_MASK_RULE));
    g->node_count = b->node_count;
    g->nodes = dup_array(b->nodes, b->node_count, sizeof(YANIM_NODE));
    g->blend1d_sample_count = b->blend1d_count;
    g->blend1d_samples = dup_array(b->blend1d_samples, b->blend1d_count, sizeof(YANIM_BLEND1D_SAMPLE));
    g->blend2d_sample_count = b->blend2d_count;
    g->blend2d_samples = dup_array(b->blend2d_samples, b->blend2d_count, sizeof(YANIM_BLEND2D_SAMPLE));
    g->marker_count = b->marker_count;
    g->markers = dup_array(b->markers, b->marker_count, sizeof(yname));
    g->condition_count = b->cond_count;
    g->conditions = dup_array(b->conditions, b->cond_count, sizeof(YANIM_CONDITION));

    // Pack states and transitions contiguously per state machine.
    if (b->state_count) {
        g->states = yallocate_aligned(sizeof(YANIM_SM_STATE) * b->state_count, 16, MEMORY_TAG_RESOURCE);
        g->state_count = b->state_count;
    }
    if (b->trans_count) {
        g->transitions = yallocate_aligned(sizeof(YANIM_SM_TRANSITION) * b->trans_count, 16, MEMORY_TAG_RESOURCE);
        g->transition_count = b->trans_count;
    }

    u32 st_cursor = 0U;
    u32 tr_cursor = 0U;
    u32 sm_count = 0U;
    u32 slot_count = 0U;
    u32 clip_cap = 0U;

    for (u32 ni = 0; ni < g->node_count; ++ni) {
        YANIM_NODE* n = &g->nodes[ni];
        if (n->type == YANIM_NODE_CLIP) {
            n->clip_slot = clip_slot_intern(&g->clip_names, &g->clip_count, &clip_cap, n->clip.clip);
        } else if (n->type == YANIM_NODE_BLEND_1D) {
            for (u32 i = 0; i < n->blend1d.sample_count; ++i) {
                YANIM_BLEND1D_SAMPLE* s = &g->blend1d_samples[n->blend1d.sample_offset + i];
                if (s->child_node == YANIM_NODE_NONE) {
                    s->clip_slot = clip_slot_intern(&g->clip_names, &g->clip_count, &clip_cap, s->clip);
                }
            }
        } else if (n->type == YANIM_NODE_BLEND_2D) {
            for (u32 i = 0; i < n->blend2d.sample_count; ++i) {
                YANIM_BLEND2D_SAMPLE* s = &g->blend2d_samples[n->blend2d.sample_offset + i];
                if (s->child_node == YANIM_NODE_NONE) {
                    s->clip_slot = clip_slot_intern(&g->clip_names, &g->clip_count, &clip_cap, s->clip);
                }
            }
        } else if (n->type == YANIM_NODE_ADDITIVE) {
            n->additive.ref_clip_slot = clip_slot_intern(&g->clip_names, &g->clip_count, &clip_cap, n->additive.ref_clip);
        } else if (n->type == YANIM_NODE_SLOT) {
            n->runtime_index = (u16)slot_count++;
        } else if (n->type == YANIM_NODE_STATE_MACHINE) {
            n->runtime_index = (u16)sm_count++;
            const u32 st_off = st_cursor;
            for (u32 s = 0; s < b->state_count; ++s) {
                if (b->sm_state_owners[s] != ni) continue;
                YANIM_SM_STATE st = b->states[s];
                if (st.node == YANIM_NODE_NONE) {
                    st.clip_slot = clip_slot_intern(&g->clip_names, &g->clip_count, &clip_cap, st.clip);
                }
                g->states[st_cursor++] = st;
            }
            const u32 st_cnt = st_cursor - st_off;
            if (!st_cnt || st_cnt > YANIM_MAX_STATES) {
                PRINT_ERROR("yanim_graph_compile: state machine '%s' has %u states (allowed 1..%u).", yname_string(n->name), st_cnt, YANIM_MAX_STATES);
                yanim_graph_destroy(g);
                return 0;
            }
            n->sm.state_offset = st_off;
            n->sm.state_count = st_cnt;

            // Resolve entry state.
            n->sm.entry_state = 0U;
            const yname entry = b->sm_entry_names[ni];
            if (entry != YNAME_NONE) {
                b8 found = false;
                for (u32 k = 0; k < st_cnt; ++k) {
                    if (g->states[st_off + k].name == entry) {
                        n->sm.entry_state = (u16)k;
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    PRINT_ERROR("yanim_graph_compile: state machine '%s' entry state '%s' not found.", yname_string(n->name), yname_string(entry));
                    yanim_graph_destroy(g);
                    return 0;
                }
            }

            // Pack transitions and resolve state names (local indices 0..st_cnt-1 or YANIM_STATE_ANY).
            const u32 tr_off = tr_cursor;
            for (u32 t = 0; t < b->trans_count; ++t) {
                if (b->sm_trans_owners[t] != ni) continue;
                YANIM_SM_TRANSITION tr = b->transitions[t];
                const yname fn = b->trans_from_names[t];
                const yname tn = b->trans_to_names[t];
                if (fn == YNAME_NONE) {
                    tr.from_state = YANIM_STATE_ANY;
                } else {
                    u16 found_from = YANIM_STATE_NONE;
                    for (u32 k = 0; k < st_cnt; ++k) {
                        if (g->states[st_off + k].name == fn) {
                            found_from = (u16)k;
                            break;
                        }
                    }
                    if (found_from == YANIM_STATE_NONE) {
                        PRINT_ERROR("yanim_graph_compile: transition from unknown state '%s' in '%s'.", yname_string(fn), yname_string(n->name));
                        yanim_graph_destroy(g);
                        return 0;
                    }
                    tr.from_state = found_from;
                }
                u16 found_to = YANIM_STATE_NONE;
                for (u32 k = 0; k < st_cnt; ++k) {
                    if (g->states[st_off + k].name == tn) {
                        found_to = (u16)k;
                        break;
                    }
                }
                if (found_to == YANIM_STATE_NONE) {
                    PRINT_ERROR("yanim_graph_compile: transition to unknown state '%s' in '%s'.", yname_string(tn), yname_string(n->name));
                    yanim_graph_destroy(g);
                    return 0;
                }
                tr.to_state = found_to;
                g->transitions[tr_cursor++] = tr;
            }
            const u32 tr_cnt = tr_cursor - tr_off;
            // Stable-sort by descending priority using simple insertion sort so ties keep authoring order.
            for (u32 i = 1; i < tr_cnt; ++i) {
                YANIM_SM_TRANSITION key = g->transitions[tr_off + i];
                u32 j = i;
                while (j > 0U && compare_transition_priority(&key, &g->transitions[tr_off + j - 1U]) < 0) {
                    g->transitions[tr_off + j] = g->transitions[tr_off + j - 1U];
                    --j;
                }
                g->transitions[tr_off + j] = key;
            }
            n->sm.trans_offset = tr_off;
            n->sm.trans_count = tr_cnt;
        }
    }
    g->sm_count = sm_count;
    g->slot_count = slot_count;

    // Validate child indices and build Kahn topological sort (leaves -> output).
    u8 (*adj)[YANIM_MAX_NODES] = yallocate_aligned(sizeof(u8) * YANIM_MAX_NODES * YANIM_MAX_NODES, 16, MEMORY_TAG_RESOURCE);
    if (!adj) {
        yanim_graph_destroy(g);
        return 0;
    }
    yzero_memory(adj, sizeof(u8) * YANIM_MAX_NODES * YANIM_MAX_NODES);
    u16 indeg[YANIM_MAX_NODES] = {0};

    for (u32 ni = 0; ni < g->node_count; ++ni) {
        const YANIM_NODE* n = &g->nodes[ni];
        switch (n->type) {
            case YANIM_NODE_CLIP:
                break;
            case YANIM_NODE_BLEND_1D:
                for (u32 i = 0; i < n->blend1d.sample_count; ++i) {
                    const u16 c = g->blend1d_samples[n->blend1d.sample_offset + i].child_node;
                    if (c != YANIM_NODE_NONE && c >= g->node_count) {
                        PRINT_ERROR("yanim_graph_compile: blend_1d '%s' has invalid child node.", yname_string(n->name));
                        yfree(adj);
                        yanim_graph_destroy(g);
                        return 0;
                    }
                    add_dep_edge(adj, indeg, c, (u16)ni, g->node_count);
                }
                break;
            case YANIM_NODE_BLEND_2D:
                for (u32 i = 0; i < n->blend2d.sample_count; ++i) {
                    const u16 c = g->blend2d_samples[n->blend2d.sample_offset + i].child_node;
                    if (c != YANIM_NODE_NONE && c >= g->node_count) {
                        PRINT_ERROR("yanim_graph_compile: blend_2d '%s' has invalid child node.", yname_string(n->name));
                        yfree(adj);
                        yanim_graph_destroy(g);
                        return 0;
                    }
                    add_dep_edge(adj, indeg, c, (u16)ni, g->node_count);
                }
                break;
            case YANIM_NODE_STATE_MACHINE:
                for (u32 i = 0; i < n->sm.state_count; ++i) {
                    const u16 c = g->states[n->sm.state_offset + i].node;
                    if (c != YANIM_NODE_NONE && c >= g->node_count) {
                        PRINT_ERROR("yanim_graph_compile: state machine '%s' has invalid child node.", yname_string(n->name));
                        yfree(adj);
                        yanim_graph_destroy(g);
                        return 0;
                    }
                    add_dep_edge(adj, indeg, c, (u16)ni, g->node_count);
                }
                break;
            case YANIM_NODE_LAYERED:
                add_dep_edge(adj, indeg, n->layered.base_node, (u16)ni, g->node_count);
                add_dep_edge(adj, indeg, n->layered.overlay_node, (u16)ni, g->node_count);
                break;
            case YANIM_NODE_ADDITIVE:
                add_dep_edge(adj, indeg, n->additive.base_node, (u16)ni, g->node_count);
                add_dep_edge(adj, indeg, n->additive.additive_node, (u16)ni, g->node_count);
                break;
            case YANIM_NODE_SLOT:
                add_dep_edge(adj, indeg, n->slot.source_node, (u16)ni, g->node_count);
                break;
        }
    }

    g->eval_order = yallocate_aligned(sizeof(u16) * g->node_count, 16, MEMORY_TAG_RESOURCE);
    u16 queue[YANIM_MAX_NODES];
    u32 q_head = 0U, q_tail = 0U;
    for (u32 i = 0; i < g->node_count; ++i) {
        if (indeg[i] == 0U) queue[q_tail++] = (u16)i;
    }
    while (q_head < q_tail) {
        const u16 u = queue[q_head++];
        g->eval_order[g->eval_count++] = u;
        for (u32 v = 0; v < g->node_count; ++v) {
            if (adj[u][v] && --indeg[v] == 0U) queue[q_tail++] = (u16)v;
        }
    }
    yfree(adj);

    if (g->eval_count != g->node_count) {
        PRINT_ERROR("yanim_graph_compile: cycle detected in animation graph (%u/%u nodes sorted).", g->eval_count, g->node_count);
        yanim_graph_destroy(g);
        return 0;
    }

    // Greedy register allocation over eval_order[] so shared nodes act as cached poses.
    i32 last_use[YANIM_MAX_NODES];
    for (u32 i = 0; i < g->node_count; ++i) last_use[i] = -1;
    for (u32 pos = 0; pos < g->eval_count; ++pos) {
        const u16 parent = g->eval_order[pos];
        for (u32 c = 0; c < g->node_count; ++c) {
            if (node_uses_child(g, parent, (u16)c) && (i32)pos > last_use[c]) last_use[c] = (i32)pos;
        }
    }
    last_use[g->output_node] = (i32)g->eval_count;

    u8 reg_busy[YANIM_MAX_NODES] = {0};
    u16 max_regs = 0U;
    for (u32 pos = 0; pos < g->eval_count; ++pos) {
        const u16 u = g->eval_order[pos];
        // Pick lowest free register.
        u16 r = 0U;
        while (r < YANIM_MAX_NODES && reg_busy[r]) ++r;
        g->nodes[u].pose_reg = r;
        reg_busy[r] = 1;
        if (r + 1U > max_regs) max_regs = r + 1U;
        // Free child registers whose last consumer is this node.
        for (u32 prev = 0; prev < pos; ++prev) {
            const u16 c = g->eval_order[prev];
            if (last_use[c] == (i32)pos) {
                reg_busy[g->nodes[c].pose_reg] = 0;
            }
        }
    }
    g->max_pose_regs = max_regs ? max_regs : 1U;
    g->is_compiled = true;
    return g;
}

void yanim_graph_destroy(YANIM_GRAPH* g) {
    if (!g) return;
    if (g->params) yfree(g->params);
    if (g->masks) yfree(g->masks);
    if (g->mask_rules) yfree(g->mask_rules);
    if (g->nodes) yfree(g->nodes);
    if (g->eval_order) yfree(g->eval_order);
    if (g->blend1d_samples) yfree(g->blend1d_samples);
    if (g->blend2d_samples) yfree(g->blend2d_samples);
    if (g->states) yfree(g->states);
    if (g->transitions) yfree(g->transitions);
    if (g->conditions) yfree(g->conditions);
    if (g->markers) yfree(g->markers);
    if (g->clip_names) yfree(g->clip_names);
    yfree(g);
}
//END Compiler

//START Queries
YANIM_PARAM_ID yanim_graph_param_find(const YANIM_GRAPH* g, yname name) {
    if (!g || name == YNAME_NONE) return YANIM_PARAM_INVALID;
    for (u32 i = 0; i < g->param_count; ++i) {
        if (g->params[i].name == name) return (YANIM_PARAM_ID)i;
    }
    return YANIM_PARAM_INVALID;
}

u16 yanim_graph_node_find(const YANIM_GRAPH* g, yname name) {
    if (!g || name == YNAME_NONE) return YANIM_NODE_NONE;
    for (u32 i = 0; i < g->node_count; ++i) {
        if (g->nodes[i].name == name) return (u16)i;
    }
    return YANIM_NODE_NONE;
}

u16 yanim_graph_mask_find(const YANIM_GRAPH* g, yname name) {
    if (!g || name == YNAME_NONE) return YANIM_MASK_NONE;
    for (u32 i = 0; i < g->mask_count; ++i) {
        if (g->masks[i].name == name) return (u16)i;
    }
    return YANIM_MASK_NONE;
}

u16 yanim_graph_slot_find(const YANIM_GRAPH* g, yname slot_name) {
    if (!g || slot_name == YNAME_NONE) return YANIM_SLOT_NONE;
    for (u32 i = 0; i < g->node_count; ++i) {
        if (g->nodes[i].type == YANIM_NODE_SLOT && g->nodes[i].slot.slot_name == slot_name) {
            return g->nodes[i].runtime_index;
        }
    }
    return YANIM_SLOT_NONE;
}
//END Queries

//START .y_anim_graph ytext codec
static const char* param_type_name(E_YANIM_PARAM_TYPE t) {
    switch (t) {
        case YANIM_PARAM_FLOAT: return "float";
        case YANIM_PARAM_BOOL: return "bool";
        case YANIM_PARAM_INT: return "int";
        case YANIM_PARAM_TRIGGER: return "trigger";
    }
    return "float";
}

static E_YANIM_PARAM_TYPE param_type_parse(const char* s) {
    if (!s) return YANIM_PARAM_FLOAT;
    if (strcmp(s, "bool") == 0) return YANIM_PARAM_BOOL;
    if (strcmp(s, "int") == 0) return YANIM_PARAM_INT;
    if (strcmp(s, "trigger") == 0) return YANIM_PARAM_TRIGGER;
    return YANIM_PARAM_FLOAT;
}

static const char* node_type_name(E_YANIM_NODE_TYPE t) {
    switch (t) {
        case YANIM_NODE_CLIP: return "clip";
        case YANIM_NODE_BLEND_1D: return "blend_1d";
        case YANIM_NODE_BLEND_2D: return "blend_2d";
        case YANIM_NODE_STATE_MACHINE: return "state_machine";
        case YANIM_NODE_LAYERED: return "layered";
        case YANIM_NODE_ADDITIVE: return "additive";
        case YANIM_NODE_SLOT: return "slot";
    }
    return "clip";
}

static const char* additive_name(E_YANIM_ADDITIVE_SPACE s) {
    switch (s) {
        case YANIM_ADDITIVE_LOCAL: return "local";
        case YANIM_ADDITIVE_MESH: return "mesh";
        default: return "none";
    }
}

static E_YANIM_ADDITIVE_SPACE additive_parse(const char* s) {
    if (!s) return YANIM_ADDITIVE_NONE;
    if (strcmp(s, "local") == 0) return YANIM_ADDITIVE_LOCAL;
    if (strcmp(s, "mesh") == 0) return YANIM_ADDITIVE_MESH;
    return YANIM_ADDITIVE_NONE;
}

static const char* cmp_op_name(E_YANIM_COMPARE_OP op) {
    switch (op) {
        case YANIM_CMP_EQ: return "eq";
        case YANIM_CMP_NEQ: return "neq";
        case YANIM_CMP_GT: return "gt";
        case YANIM_CMP_GTE: return "gte";
        case YANIM_CMP_LT: return "lt";
        case YANIM_CMP_LTE: return "lte";
        case YANIM_CMP_IS_TRUE: return "is_true";
        case YANIM_CMP_IS_FALSE: return "is_false";
        case YANIM_CMP_TRIGGERED: return "triggered";
    }
    return "eq";
}

static E_YANIM_COMPARE_OP cmp_op_parse(const char* s) {
    if (!s) return YANIM_CMP_EQ;
    if (strcmp(s, "neq") == 0) return YANIM_CMP_NEQ;
    if (strcmp(s, "gt") == 0) return YANIM_CMP_GT;
    if (strcmp(s, "gte") == 0) return YANIM_CMP_GTE;
    if (strcmp(s, "lt") == 0) return YANIM_CMP_LT;
    if (strcmp(s, "lte") == 0) return YANIM_CMP_LTE;
    if (strcmp(s, "is_true") == 0) return YANIM_CMP_IS_TRUE;
    if (strcmp(s, "is_false") == 0) return YANIM_CMP_IS_FALSE;
    if (strcmp(s, "triggered") == 0) return YANIM_CMP_TRIGGERED;
    return YANIM_CMP_EQ;
}

static u16 find_node_index_in_names(const char* const* names, u32 count, const char* target) {
    if (!target || !target[0]) return YANIM_NODE_NONE;
    for (u32 i = 0; i < count; ++i) {
        if (strcmp(names[i], target) == 0) return (u16)i;
    }
    return YANIM_NODE_NONE;
}

YANIM_GRAPH* yanim_graph_parse(const char* text, u64 length, const char* source_name) {
    YTEXT* doc = ytext_parse(text, length, source_name ? source_name : "anim_graph", false);
    if (!doc) return 0;

    const YTEXT_TABLE* root = ytext_root(doc);
    YANIM_GRAPH_BUILDER* b = yanim_graph_builder_create(ytext_get_id(root, "id"));
    if (!b) {
        ytext_destroy(doc);
        return 0;
    }

    // Pass 1: params, masks, and node names (so edges can forward-reference).
    const char* node_names[YANIM_MAX_NODES] = {0};
    const YTEXT_SECTION* node_secs[YANIM_MAX_NODES] = {0};
    u32 node_count = 0U;

    for (YTEXT_SECTION* sec = ytext_sections(doc); sec; sec = sec->next) {
        if (strcmp(sec->name, "param") == 0) {
            const char* name = ytext_get_string(&sec->attributes, "name", "");
            const E_YANIM_PARAM_TYPE type = param_type_parse(ytext_get_string(&sec->values, "type", "float"));
            YANIM_PARAM_VALUE def = {0};
            if (type == YANIM_PARAM_FLOAT) def.f = (f32)ytext_get_f64(&sec->values, "default", 0.0);
            else if (type == YANIM_PARAM_BOOL) def.b = ytext_get_b8(&sec->values, "default", false);
            else if (type == YANIM_PARAM_INT) def.i = (i32)ytext_get_i64(&sec->values, "default", 0);
            const f32 mn = (f32)ytext_get_f64(&sec->values, "min", 0.0);
            const f32 mx = (f32)ytext_get_f64(&sec->values, "max", 0.0);
            yanim_graph_builder_param_add(b, name, type, def, mn, mx);
        } else if (strcmp(sec->name, "mask") == 0) {
            const char* name = ytext_get_string(&sec->attributes, "name", "");
            const YTEXT_VALUE* arr = ytext_get(&sec->values, "rules");
            YANIM_MASK_RULE rules[64];
            u32 rc = 0U;
            if (arr && arr->type == YTEXT_TYPE_ARRAY) {
                for (u32 i = 0; i < arr->count && rc < 64U; ++i) {
                    if (arr->items[i].type != YTEXT_TYPE_TABLE) continue;
                    const YTEXT_TABLE* rt = arr->items[i].table;
                    rules[rc++] = (YANIM_MASK_RULE){
                        .joint = name_or_none(ytext_get_string(rt, "joint", "")),
                        .weight = (f32)ytext_get_f64(rt, "weight", 1.0),
                        .fade_depth = (u8)ytext_get_u64(rt, "fade_depth", 0),
                        .include_children = ytext_get_b8(rt, "include_children", true),
                    };
                }
            }
            yanim_graph_builder_mask_add(b, name, rules, rc);
        } else if (strcmp(sec->name, "node") == 0 && node_count < YANIM_MAX_NODES) {
            const char* name = ytext_get_string(&sec->attributes, "name", "");
            const char* type_str = ytext_get_string(&sec->attributes, "type", "clip");
            E_YANIM_NODE_TYPE nt = YANIM_NODE_CLIP;
            if (strcmp(type_str, "blend_1d") == 0) nt = YANIM_NODE_BLEND_1D;
            else if (strcmp(type_str, "blend_2d") == 0) nt = YANIM_NODE_BLEND_2D;
            else if (strcmp(type_str, "state_machine") == 0) nt = YANIM_NODE_STATE_MACHINE;
            else if (strcmp(type_str, "layered") == 0) nt = YANIM_NODE_LAYERED;
            else if (strcmp(type_str, "additive") == 0) nt = YANIM_NODE_ADDITIVE;
            else if (strcmp(type_str, "slot") == 0) nt = YANIM_NODE_SLOT;
            const u16 idx = builder_node_add(b, name, nt);
            if (idx != YANIM_NODE_NONE) {
                node_names[node_count] = name;
                node_secs[node_count] = sec;
                ++node_count;
            }
        }
    }

    // Pass 2: populate node bodies.
    for (u32 i = 0; i < node_count; ++i) {
        YANIM_NODE* n = &b->nodes[i];
        const YTEXT_TABLE* v = &node_secs[i]->values;
        const char* ev_str = ytext_get_string(v, "events", "leader");
        n->event_policy = (u8)(strcmp(ev_str, "all") == 0 ? YANIM_EVENT_ALL : YANIM_EVENT_LEADER);
        n->sync_group = name_or_none(ytext_get_string(v, "sync_group", ""));

        const YTEXT_VALUE* m_arr = ytext_get(v, "sync_markers");
        if (m_arr && m_arr->type == YTEXT_TYPE_ARRAY && m_arr->count) {
            yname tmp[32];
            u32 mc = 0U;
            for (u32 k = 0; k < m_arr->count && mc < 32U; ++k) {
                if (m_arr->items[k].type == YTEXT_TYPE_STRING && m_arr->items[k].string[0]) {
                    tmp[mc++] = yname_create(m_arr->items[k].string);
                }
            }
            n->marker_offset = builder_markers_add(b, tmp, mc);
            n->marker_count = mc;
        }

        switch (n->type) {
            case YANIM_NODE_CLIP:
                n->clip.clip = name_or_none(ytext_get_string(v, "clip", ""));
                n->clip.loop = ytext_get_b8(v, "loop", true);
                n->clip.speed = (f32)ytext_get_f64(v, "speed", 1.0);
                n->clip.speed_param = builder_param_find(b, name_or_none(ytext_get_string(v, "speed_param", "")));
                n->clip.distance_mode = yanim_distance_match_mode_parse(ytext_get_string(v, "distance_mode", "none"));
                n->clip.distance_param = builder_param_find(b, name_or_none(ytext_get_string(v, "distance_param", "")));
                n->clip.min_rate = (f32)ytext_get_f64(v, "min_rate", 0.0);
                n->clip.max_rate = (f32)ytext_get_f64(v, "max_rate", 0.0);
                break;
            case YANIM_NODE_BLEND_1D: {
                n->blend1d.param = builder_param_find(b, name_or_none(ytext_get_string(v, "param", "")));
                const YTEXT_VALUE* arr = ytext_get(v, "samples");
                if (arr && arr->type == YTEXT_TYPE_ARRAY && arr->count) {
                    const u32 off = b->blend1d_count;
                    if (grow_buf((void**)&b->blend1d_samples, b->blend1d_count, &b->blend1d_cap, sizeof(YANIM_BLEND1D_SAMPLE), arr->count)) {
                        u32 sc = 0U;
                        for (u32 k = 0; k < arr->count; ++k) {
                            if (arr->items[k].type != YTEXT_TYPE_TABLE) continue;
                            const YTEXT_TABLE* st = arr->items[k].table;
                            const u16 child = find_node_index_in_names(node_names, node_count, ytext_get_string(st, "node", ""));
                            const f32 spd = (f32)ytext_get_f64(st, "speed", 1.0);
                            b->blend1d_samples[off + sc++] = (YANIM_BLEND1D_SAMPLE){
                                .x = (f32)ytext_get_f64(st, "x", 0.0),
                                .clip = child == YANIM_NODE_NONE ? name_or_none(ytext_get_string(st, "clip", "")) : YNAME_NONE,
                                .child_node = child,
                                .speed = spd == 0.0f ? 1.0f : spd,
                                .clip_slot = YANIM_NODE_NONE,
                            };
                        }
                        qsort(b->blend1d_samples + off, sc, sizeof(YANIM_BLEND1D_SAMPLE), compare_blend1d_sample);
                        b->blend1d_count += sc;
                        n->blend1d.sample_offset = off;
                        n->blend1d.sample_count = sc;
                    }
                }
                break;
            }
            case YANIM_NODE_BLEND_2D: {
                n->blend2d.param_x = builder_param_find(b, name_or_none(ytext_get_string(v, "param_x", "")));
                n->blend2d.param_y = builder_param_find(b, name_or_none(ytext_get_string(v, "param_y", "")));
                const char* mode_s = ytext_get_string(v, "mode", "directional");
                n->blend2d.mode = strcmp(mode_s, "cartesian") == 0 ? YANIM_BLEND2D_CARTESIAN : YANIM_BLEND2D_DIRECTIONAL;
                const YTEXT_VALUE* arr = ytext_get(v, "samples");
                if (arr && arr->type == YTEXT_TYPE_ARRAY && arr->count) {
                    const u32 off = b->blend2d_count;
                    if (grow_buf((void**)&b->blend2d_samples, b->blend2d_count, &b->blend2d_cap, sizeof(YANIM_BLEND2D_SAMPLE), arr->count)) {
                        u32 sc = 0U;
                        for (u32 k = 0; k < arr->count; ++k) {
                            if (arr->items[k].type != YTEXT_TYPE_TABLE) continue;
                            const YTEXT_TABLE* st = arr->items[k].table;
                            const u16 child = find_node_index_in_names(node_names, node_count, ytext_get_string(st, "node", ""));
                            const f32 spd = (f32)ytext_get_f64(st, "speed", 1.0);
                            b->blend2d_samples[off + sc++] = (YANIM_BLEND2D_SAMPLE){
                                .pos = {{{(f32)ytext_get_f64(st, "x", 0.0), (f32)ytext_get_f64(st, "y", 0.0)}}},
                                .clip = child == YANIM_NODE_NONE ? name_or_none(ytext_get_string(st, "clip", "")) : YNAME_NONE,
                                .child_node = child,
                                .speed = spd == 0.0f ? 1.0f : spd,
                                .clip_slot = YANIM_NODE_NONE,
                            };
                        }
                        b->blend2d_count += sc;
                        n->blend2d.sample_offset = off;
                        n->blend2d.sample_count = sc;
                    }
                }
                break;
            }
            case YANIM_NODE_STATE_MACHINE:
                b->sm_entry_names[i] = name_or_none(ytext_get_string(v, "entry", ""));
                break;
            case YANIM_NODE_LAYERED:
                n->layered.base_node = find_node_index_in_names(node_names, node_count, ytext_get_string(v, "base", ""));
                n->layered.overlay_node = find_node_index_in_names(node_names, node_count, ytext_get_string(v, "overlay", ""));
                n->layered.mask_index = builder_mask_find(b, name_or_none(ytext_get_string(v, "mask", "")));
                n->layered.weight = clamp_f32((f32)ytext_get_f64(v, "weight", 1.0), 0.0f, 1.0f);
                n->layered.weight_param = builder_param_find(b, name_or_none(ytext_get_string(v, "weight_param", "")));
                n->layered.additive_space = additive_parse(ytext_get_string(v, "additive", "none"));
                n->layered.ref_pose = strcmp(ytext_get_string(v, "ref_pose", "rest"), "clip_start") == 0 ? YANIM_REF_CLIP_START : YANIM_REF_REST;
                break;
            case YANIM_NODE_ADDITIVE:
                n->additive.base_node = find_node_index_in_names(node_names, node_count, ytext_get_string(v, "base", ""));
                n->additive.additive_node = find_node_index_in_names(node_names, node_count, ytext_get_string(v, "additive", ""));
                n->additive.ref_clip = name_or_none(ytext_get_string(v, "ref_clip", ""));
                n->additive.space = additive_parse(ytext_get_string(v, "space", "local"));
                if (n->additive.space == YANIM_ADDITIVE_NONE) n->additive.space = YANIM_ADDITIVE_LOCAL;
                n->additive.weight = clamp_f32((f32)ytext_get_f64(v, "weight", 1.0), 0.0f, 1.0f);
                n->additive.weight_param = builder_param_find(b, name_or_none(ytext_get_string(v, "weight_param", "")));
                n->additive.mask_index = builder_mask_find(b, name_or_none(ytext_get_string(v, "mask", "")));
                n->additive.ref_clip_slot = YANIM_NODE_NONE;
                break;
            case YANIM_NODE_SLOT: {
                const char* slot_s = ytext_get_string(v, "slot", "");
                n->slot.slot_name = slot_s[0] ? yname_create(slot_s) : n->name;
                n->slot.source_node = find_node_index_in_names(node_names, node_count, ytext_get_string(v, "source", ""));
                n->slot.mask_index = builder_mask_find(b, name_or_none(ytext_get_string(v, "mask", "")));
                n->slot.default_blend_in = (f32)ytext_get_f64(v, "blend_in", 0.1);
                n->slot.default_blend_out = (f32)ytext_get_f64(v, "blend_out", 0.15);
                n->slot.additive_space = additive_parse(ytext_get_string(v, "additive", "none"));
                n->slot.ref_pose = strcmp(ytext_get_string(v, "ref_pose", "rest"), "clip_start") == 0 ? YANIM_REF_CLIP_START : YANIM_REF_REST;
                break;
            }
        }
    }

    // Pass 3: states and transitions.
    for (YTEXT_SECTION* sec = ytext_sections(doc); sec; sec = sec->next) {
        if (strcmp(sec->name, "state") == 0) {
            const u16 sm = find_node_index_in_names(node_names, node_count, ytext_get_string(&sec->attributes, "machine", ""));
            const char* sname = ytext_get_string(&sec->attributes, "name", "");
            const u16 child = find_node_index_in_names(node_names, node_count, ytext_get_string(&sec->values, "node", ""));
            yanim_graph_builder_sm_state_add(
                b, sm, sname, child, ytext_get_string(&sec->values, "clip", ""),
                ytext_get_b8(&sec->values, "loop", true), (f32)ytext_get_f64(&sec->values, "speed", 1.0),
                ytext_get_string(&sec->values, "sync_group", ""));
            const E_YANIM_DISTANCE_MATCH_MODE dm = yanim_distance_match_mode_parse(ytext_get_string(&sec->values, "distance_mode", "none"));
            if (dm != YANIM_DIST_MATCH_NONE) {
                yanim_graph_builder_sm_state_distance_match_set(
                    b, sm, sname, dm, ytext_get_string(&sec->values, "distance_param", ""),
                    (f32)ytext_get_f64(&sec->values, "min_rate", 0.0), (f32)ytext_get_f64(&sec->values, "max_rate", 0.0));
            }
        } else if (strcmp(sec->name, "transition") == 0) {
            const u16 sm = find_node_index_in_names(node_names, node_count, ytext_get_string(&sec->attributes, "machine", ""));
            const char* from = ytext_get_string(&sec->attributes, "from", "*");
            const char* to = ytext_get_string(&sec->attributes, "to", "");
            const f32 dur = (f32)ytext_get_f64(&sec->values, "duration", 0.15);
            const char* blend_s = ytext_get_string(&sec->values, "blend", "dead_blend");
            const E_YANIM_TRANSITION_BLEND blend = strcmp(blend_s, "crossfade") == 0 ? YANIM_TRANSITION_CROSSFADE : YANIM_TRANSITION_DEAD_BLEND;
            const i16 prio = (i16)ytext_get_i64(&sec->values, "priority", 0);
            const YTEXT_VALUE* exit_v = ytext_get(&sec->values, "exit_time");
            const b8 has_exit = exit_v != 0;
            const f32 exit_t = has_exit ? (f32)ytext_get_f64(&sec->values, "exit_time", 1.0) : 0.0f;
            const b8 sync_p = ytext_get_b8(&sec->values, "sync_phase", false);
            const b8 to_self = ytext_get_b8(&sec->values, "to_self", false);

            YANIM_CONDITION conds[16];
            u32 cc = 0U;
            const YTEXT_VALUE* carr = ytext_get(&sec->values, "conditions");
            if (carr && carr->type == YTEXT_TYPE_ARRAY) {
                for (u32 k = 0; k < carr->count && cc < 16U; ++k) {
                    if (carr->items[k].type != YTEXT_TYPE_TABLE) continue;
                    const YTEXT_TABLE* ct = carr->items[k].table;
                    const YANIM_PARAM_ID pid = builder_param_find(b, name_or_none(ytext_get_string(ct, "param", "")));
                    if (pid == YANIM_PARAM_INVALID) continue;
                    const E_YANIM_COMPARE_OP op = cmp_op_parse(ytext_get_string(ct, "op", "eq"));
                    YANIM_PARAM_VALUE val = {0};
                    if (b->params[pid].type == YANIM_PARAM_FLOAT) val.f = (f32)ytext_get_f64(ct, "value", 0.0);
                    else if (b->params[pid].type == YANIM_PARAM_INT) val.i = (i32)ytext_get_i64(ct, "value", 0);
                    else if (b->params[pid].type == YANIM_PARAM_BOOL) val.b = ytext_get_b8(ct, "value", false);
                    conds[cc++] = (YANIM_CONDITION){.param = pid, .op = op, .value = val};
                }
            }
            yanim_graph_builder_sm_transition_add(b, sm, from, to, dur, blend, prio, has_exit, exit_t, sync_p, to_self, conds, cc);
        }
    }

    const u16 out_idx = find_node_index_in_names(node_names, node_count, ytext_get_string(root, "output", ""));
    yanim_graph_builder_output_set(b, out_idx);
    yanim_graph_builder_root_motion_set(b, yanim_root_motion_mode_parse(ytext_get_string(root, "root_motion", "off")), ytext_get_string(root, "root_joint", ""));
    YANIM_GRAPH* g = yanim_graph_compile(b);
    yanim_graph_builder_destroy(b);
    ytext_destroy(doc);
    return g;
}

YANIM_GRAPH* yanim_graph_load(const char* path) {
    if (!path) return 0;
    u64 size = 0;
    char* text = 0;
    FILE_HANDLE f;
    if (!filesystem_open(path, FILE_MODE_READ, false, &f)) return 0;
    if (!filesystem_size(&f, &size) || !size) {
        filesystem_close(&f);
        return 0;
    }
    text = yallocate(size + 1, MEMORY_TAG_RESOURCE);
    u64 read = 0;
    const b8 ok = text && filesystem_read(&f, size, text, &read);
    filesystem_close(&f);
    if (!ok) {
        if (text) yfree(text);
        return 0;
    }
    text[read] = 0;
    YANIM_GRAPH* g = yanim_graph_parse(text, read, path);
    yfree(text);
    return g;
}

char* yanim_graph_write(const YANIM_GRAPH* g, u64* out_length) {
    if (!g) return 0;
    char* buf = 0;
    u32 cap = 0U, len = 0U;
    #define APPEND(...) do { \
        char _tmp[512]; \
        const int _n = snprintf(_tmp, sizeof(_tmp), __VA_ARGS__); \
        if (_n > 0) { \
            if (len + (u32)_n + 1U > cap) { \
                u32 _nc = cap ? cap * 2U : 2048U; \
                while (_nc < len + (u32)_n + 1U) _nc *= 2U; \
                char* _nb = yallocate(_nc, MEMORY_TAG_STRING); \
                if (!_nb) { if (buf) yfree(buf); return 0; } \
                if (len && buf) memcpy(_nb, buf, len); \
                if (buf) yfree(buf); \
                buf = _nb; cap = _nc; \
            } \
            memcpy(buf + len, _tmp, (u32)_n); \
            len += (u32)_n; buf[len] = 0; \
        } \
    } while (0)

    APPEND("!version = 1\n");
    if (asset_id_is_valid(g->id)) {
        char id_str[UUID_TEXT_SIZE];
        asset_id_to_string(g->id, id_str);
        APPEND("id = \"%s\"\n", id_str);
    }
    if (g->output_node < g->node_count) APPEND("output = \"%s\"\n", yname_string(g->nodes[g->output_node].name));
    if (g->root_joint != YNAME_NONE) APPEND("root_joint = \"%s\"\n", yname_string(g->root_joint));
    if (g->root_motion_mode != YANIM_ROOT_MOTION_OFF) APPEND("root_motion = \"%s\"\n", yanim_root_motion_mode_name(g->root_motion_mode));

    for (u32 i = 0; i < g->param_count; ++i) {
        const YANIM_PARAM_DESC* p = &g->params[i];
        APPEND("\n[param name=\"%s\"]\n", yname_string(p->name));
        APPEND("type = \"%s\"\n", param_type_name(p->type));
        if (p->type == YANIM_PARAM_FLOAT && p->default_value.f != 0.0f) APPEND("default = %.6g\n", (f64)p->default_value.f);
        if (p->type == YANIM_PARAM_BOOL && p->default_value.b) APPEND("default = true\n");
        if (p->type == YANIM_PARAM_INT && p->default_value.i != 0) APPEND("default = %d\n", p->default_value.i);
        if (p->min != 0.0f || p->max != 0.0f) APPEND("min = %.6g\nmax = %.6g\n", (f64)p->min, (f64)p->max);
    }
    for (u32 i = 0; i < g->mask_count; ++i) {
        const YANIM_MASK_DEF* m = &g->masks[i];
        APPEND("\n[mask name=\"%s\"]\nrules = [", yname_string(m->name));
        for (u32 k = 0; k < m->rule_count; ++k) {
            const YANIM_MASK_RULE* r = &g->mask_rules[m->rule_offset + k];
            APPEND("%s{ fade_depth = %u, include_children = %s, joint = \"%s\", weight = %.6g }",
                   k ? ", " : "", (u32)r->fade_depth, r->include_children ? "true" : "false", yname_string(r->joint), (f64)r->weight);
        }
        APPEND("]\n");
    }
    for (u32 i = 0; i < g->node_count; ++i) {
        const YANIM_NODE* n = &g->nodes[i];
        APPEND("\n[node name=\"%s\" type=\"%s\"]\n", yname_string(n->name), node_type_name(n->type));
        if (n->event_policy == YANIM_EVENT_ALL) APPEND("events = \"all\"\n");
        if (n->sync_group != YNAME_NONE) APPEND("sync_group = \"%s\"\n", yname_string(n->sync_group));
        if (n->marker_count) {
            APPEND("sync_markers = [");
            for (u32 k = 0; k < n->marker_count; ++k) APPEND("%s\"%s\"", k ? ", " : "", yname_string(g->markers[n->marker_offset + k]));
            APPEND("]\n");
        }
        switch (n->type) {
            case YANIM_NODE_CLIP:
                if (n->clip.clip != YNAME_NONE) APPEND("clip = \"%s\"\n", yname_string(n->clip.clip));
                if (n->clip.distance_mode != YANIM_DIST_MATCH_NONE) APPEND("distance_mode = \"%s\"\n", yanim_distance_match_mode_name(n->clip.distance_mode));
                if (n->clip.distance_param != YANIM_PARAM_INVALID) APPEND("distance_param = \"%s\"\n", yname_string(g->params[n->clip.distance_param].name));
                if (!n->clip.loop) APPEND("loop = false\n");
                if (n->clip.max_rate > 0.0f) APPEND("max_rate = %.6g\n", (f64)n->clip.max_rate);
                if (n->clip.min_rate > 0.0f) APPEND("min_rate = %.6g\n", (f64)n->clip.min_rate);
                if (n->clip.speed != 1.0f) APPEND("speed = %.6g\n", (f64)n->clip.speed);
                if (n->clip.speed_param != YANIM_PARAM_INVALID) APPEND("speed_param = \"%s\"\n", yname_string(g->params[n->clip.speed_param].name));
                break;
            case YANIM_NODE_BLEND_1D:
                if (n->blend1d.param != YANIM_PARAM_INVALID) APPEND("param = \"%s\"\n", yname_string(g->params[n->blend1d.param].name));
                APPEND("samples = [");
                for (u32 k = 0; k < n->blend1d.sample_count; ++k) {
                    const YANIM_BLEND1D_SAMPLE* s = &g->blend1d_samples[n->blend1d.sample_offset + k];
                    APPEND("%s{ ", k ? ", " : "");
                    if (s->child_node != YANIM_NODE_NONE) APPEND("node = \"%s\", ", yname_string(g->nodes[s->child_node].name));
                    else if (s->clip != YNAME_NONE) APPEND("clip = \"%s\", ", yname_string(s->clip));
                    if (s->speed != 1.0f) APPEND("speed = %.6g, ", (f64)s->speed);
                    APPEND("x = %.6g }", (f64)s->x);
                }
                APPEND("]\n");
                break;
            case YANIM_NODE_BLEND_2D:
                APPEND("mode = \"%s\"\n", n->blend2d.mode == YANIM_BLEND2D_CARTESIAN ? "cartesian" : "directional");
                if (n->blend2d.param_x != YANIM_PARAM_INVALID) APPEND("param_x = \"%s\"\n", yname_string(g->params[n->blend2d.param_x].name));
                if (n->blend2d.param_y != YANIM_PARAM_INVALID) APPEND("param_y = \"%s\"\n", yname_string(g->params[n->blend2d.param_y].name));
                APPEND("samples = [");
                for (u32 k = 0; k < n->blend2d.sample_count; ++k) {
                    const YANIM_BLEND2D_SAMPLE* s = &g->blend2d_samples[n->blend2d.sample_offset + k];
                    APPEND("%s{ ", k ? ", " : "");
                    if (s->child_node != YANIM_NODE_NONE) APPEND("node = \"%s\", ", yname_string(g->nodes[s->child_node].name));
                    else if (s->clip != YNAME_NONE) APPEND("clip = \"%s\", ", yname_string(s->clip));
                    if (s->speed != 1.0f) APPEND("speed = %.6g, ", (f64)s->speed);
                    APPEND("x = %.6g, y = %.6g }", (f64)s->pos.x, (f64)s->pos.y);
                }
                APPEND("]\n");
                break;
            case YANIM_NODE_STATE_MACHINE:
                if (n->sm.entry_state < n->sm.state_count) APPEND("entry = \"%s\"\n", yname_string(g->states[n->sm.state_offset + n->sm.entry_state].name));
                break;
            case YANIM_NODE_LAYERED:
                if (n->layered.additive_space != YANIM_ADDITIVE_NONE) APPEND("additive = \"%s\"\n", additive_name(n->layered.additive_space));
                if (n->layered.base_node < g->node_count) APPEND("base = \"%s\"\n", yname_string(g->nodes[n->layered.base_node].name));
                if (n->layered.mask_index < g->mask_count) APPEND("mask = \"%s\"\n", yname_string(g->masks[n->layered.mask_index].name));
                if (n->layered.overlay_node < g->node_count) APPEND("overlay = \"%s\"\n", yname_string(g->nodes[n->layered.overlay_node].name));
                if (n->layered.ref_pose == YANIM_REF_CLIP_START) APPEND("ref_pose = \"clip_start\"\n");
                if (n->layered.weight != 1.0f) APPEND("weight = %.6g\n", (f64)n->layered.weight);
                if (n->layered.weight_param != YANIM_PARAM_INVALID) APPEND("weight_param = \"%s\"\n", yname_string(g->params[n->layered.weight_param].name));
                break;
            case YANIM_NODE_ADDITIVE:
                if (n->additive.additive_node < g->node_count) APPEND("additive = \"%s\"\n", yname_string(g->nodes[n->additive.additive_node].name));
                if (n->additive.base_node < g->node_count) APPEND("base = \"%s\"\n", yname_string(g->nodes[n->additive.base_node].name));
                if (n->additive.mask_index < g->mask_count) APPEND("mask = \"%s\"\n", yname_string(g->masks[n->additive.mask_index].name));
                if (n->additive.ref_clip != YNAME_NONE) APPEND("ref_clip = \"%s\"\n", yname_string(n->additive.ref_clip));
                APPEND("space = \"%s\"\n", additive_name(n->additive.space));
                if (n->additive.weight != 1.0f) APPEND("weight = %.6g\n", (f64)n->additive.weight);
                if (n->additive.weight_param != YANIM_PARAM_INVALID) APPEND("weight_param = \"%s\"\n", yname_string(g->params[n->additive.weight_param].name));
                break;
            case YANIM_NODE_SLOT:
                if (n->slot.additive_space != YANIM_ADDITIVE_NONE) APPEND("additive = \"%s\"\n", additive_name(n->slot.additive_space));
                APPEND("blend_in = %.6g\nblend_out = %.6g\n", (f64)n->slot.default_blend_in, (f64)n->slot.default_blend_out);
                if (n->slot.mask_index < g->mask_count) APPEND("mask = \"%s\"\n", yname_string(g->masks[n->slot.mask_index].name));
                if (n->slot.ref_pose == YANIM_REF_CLIP_START) APPEND("ref_pose = \"clip_start\"\n");
                APPEND("slot = \"%s\"\n", yname_string(n->slot.slot_name));
                if (n->slot.source_node < g->node_count) APPEND("source = \"%s\"\n", yname_string(g->nodes[n->slot.source_node].name));
                break;
        }
    }
    for (u32 ni = 0; ni < g->node_count; ++ni) {
        const YANIM_NODE* n = &g->nodes[ni];
        if (n->type != YANIM_NODE_STATE_MACHINE) continue;
        for (u32 s = 0; s < n->sm.state_count; ++s) {
            const YANIM_SM_STATE* st = &g->states[n->sm.state_offset + s];
            APPEND("\n[state machine=\"%s\" name=\"%s\"]\n", yname_string(n->name), yname_string(st->name));
            if (st->node < g->node_count) APPEND("node = \"%s\"\n", yname_string(g->nodes[st->node].name));
            else if (st->clip != YNAME_NONE) APPEND("clip = \"%s\"\n", yname_string(st->clip));
            if (st->distance_mode != YANIM_DIST_MATCH_NONE) APPEND("distance_mode = \"%s\"\n", yanim_distance_match_mode_name(st->distance_mode));
            if (st->distance_param != YANIM_PARAM_INVALID) APPEND("distance_param = \"%s\"\n", yname_string(g->params[st->distance_param].name));
            if (!st->loop) APPEND("loop = false\n");
            if (st->max_rate > 0.0f) APPEND("max_rate = %.6g\n", (f64)st->max_rate);
            if (st->min_rate > 0.0f) APPEND("min_rate = %.6g\n", (f64)st->min_rate);
            if (st->speed != 1.0f) APPEND("speed = %.6g\n", (f64)st->speed);
            if (st->sync_group != YNAME_NONE) APPEND("sync_group = \"%s\"\n", yname_string(st->sync_group));
        }
        for (u32 t = 0; t < n->sm.trans_count; ++t) {
            const YANIM_SM_TRANSITION* tr = &g->transitions[n->sm.trans_offset + t];
            const char* from_s = tr->from_state == YANIM_STATE_ANY ? "*" : yname_string(g->states[n->sm.state_offset + tr->from_state].name);
            const char* to_s = yname_string(g->states[n->sm.state_offset + tr->to_state].name);
            APPEND("\n[transition machine=\"%s\" from=\"%s\" to=\"%s\"]\n", yname_string(n->name), from_s, to_s);
            if (tr->blend_mode == YANIM_TRANSITION_CROSSFADE) APPEND("blend = \"crossfade\"\n");
            if (tr->cond_count) {
                APPEND("conditions = [");
                for (u32 k = 0; k < tr->cond_count; ++k) {
                    const YANIM_CONDITION* c = &g->conditions[tr->cond_offset + k];
                    const YANIM_PARAM_DESC* pd = &g->params[c->param];
                    APPEND("%s{ op = \"%s\", param = \"%s\"", k ? ", " : "", cmp_op_name(c->op), yname_string(pd->name));
                    if (c->op != YANIM_CMP_TRIGGERED && c->op != YANIM_CMP_IS_TRUE && c->op != YANIM_CMP_IS_FALSE) {
                        if (pd->type == YANIM_PARAM_FLOAT) APPEND(", value = %.6g", (f64)c->value.f);
                        else if (pd->type == YANIM_PARAM_INT) APPEND(", value = %d", c->value.i);
                        else if (pd->type == YANIM_PARAM_BOOL) APPEND(", value = %s", c->value.b ? "true" : "false");
                    }
                    APPEND(" }");
                }
                APPEND("]\n");
            }
            APPEND("duration = %.6g\n", (f64)tr->duration);
            if (tr->has_exit_time) APPEND("exit_time = %.6g\n", (f64)tr->exit_time);
            if (tr->priority) APPEND("priority = %d\n", (i32)tr->priority);
            if (tr->sync_phase) APPEND("sync_phase = true\n");
            if (tr->can_transition_to_self) APPEND("to_self = true\n");
        }
    }
    #undef APPEND

    // Round-trip through ytext so formatting is 100% canonical.
    YTEXT* canonical = ytext_parse(buf, len, "anim_graph", false);
    yfree(buf);
    if (!canonical) return 0;
    char* out = ytext_write(canonical, out_length);
    ytext_destroy(canonical);
    return out;
}
//END .y_anim_graph ytext codec

//START Binding
static b8 graph_uses_distance_matching(const YANIM_GRAPH* g) {
    for (u32 i = 0; i < g->node_count; ++i) {
        if (g->nodes[i].type == YANIM_NODE_CLIP && g->nodes[i].clip.distance_mode != YANIM_DIST_MATCH_NONE) return true;
    }
    for (u32 i = 0; i < g->state_count; ++i) {
        if (g->states[i].distance_mode != YANIM_DIST_MATCH_NONE) return true;
    }
    return false;
}

static void binding_trajectories_free(YANIM_BINDING* b) {
    if (b->trajectories) yfree(b->trajectories);
    if (b->traj_storage) yfree(b->traj_storage);
    b->trajectories = 0;
    b->traj_storage = 0;
}

static void binding_trajectories_build(YANIM_BINDING* b, const YANIM_GRAPH* g, const SKELETON* skeleton) {
    binding_trajectories_free(b);
    if (!b->clip_count || !skeleton->joint_count || b->root_joint == INVALID_ID) return;
    if (b->root_motion_mode == YANIM_ROOT_MOTION_OFF && !graph_uses_distance_matching(g)) return;

    b->trajectories = yallocate_aligned(sizeof(YANIM_ROOT_TRAJECTORY) * b->clip_count, 16, MEMORY_TAG_RESOURCE);
    if (!b->trajectories) return;
    yzero_memory(b->trajectories, sizeof(YANIM_ROOT_TRAJECTORY) * b->clip_count);

    u64 total_samples = 0ULL;
    for (u32 i = 0; i < b->clip_count; ++i) {
        const i32 ci = b->clip_indices[i];
        if (ci >= 0 && (u32)ci < skeleton->clip_count) {
            total_samples += yanim_root_trajectory_sample_count(skeleton->clips[ci].duration);
        }
    }
    if (!total_samples) return;

    const u64 per_pos = YANIM_ALIGN16(total_samples * sizeof(Vector3));
    const u64 per_rot = YANIM_ALIGN16(total_samples * sizeof(Quaternion));
    const u64 per_f32 = YANIM_ALIGN16(total_samples * sizeof(f32));
    u8* block = yallocate_aligned(per_pos + per_rot + per_f32 * 3ULL, 16, MEMORY_TAG_RESOURCE);
    if (!block) {
        yfree(b->trajectories);
        b->trajectories = 0;
        return;
    }
    b->traj_storage = block;
    Vector3* pos_cur = (Vector3*)block;
    Quaternion* rot_cur = (Quaternion*)(block + per_pos);
    f32* xz_cur = (f32*)(block + per_pos + per_rot);
    f32* d3_cur = (f32*)(block + per_pos + per_rot + per_f32);
    f32* h_cur = (f32*)(block + per_pos + per_rot + per_f32 * 2ULL);

    for (u32 i = 0; i < b->clip_count; ++i) {
        const i32 ci = b->clip_indices[i];
        if (ci < 0 || (u32)ci >= skeleton->clip_count) continue;
        const ANIMATION_CLIP* clip = &skeleton->clips[ci];
        yanim_root_trajectory_build(
            skeleton, clip, b->root_joint, b->root_motion_mode,
            pos_cur, rot_cur, xz_cur, d3_cur, h_cur, &b->trajectories[i]);
        const u32 n = b->trajectories[i].sample_count;
        pos_cur += n;
        rot_cur += n;
        xz_cur += n;
        d3_cur += n;
        h_cur += n;
    }
}

void yanim_binding_rebind_ex(
    YANIM_BINDING* binding,
    const YANIM_GRAPH* g,
    const SKELETON* skeleton,
    const YANIM_CLIP_OVERRIDE* overrides,
    u32 override_count,
    E_YANIM_ROOT_MOTION_MODE root_motion_mode,
    yname root_joint) {
    if (!binding || !g || !skeleton) return;
    binding->graph_revision = g->revision;
    binding->root_motion_mode = root_motion_mode != YANIM_ROOT_MOTION_OFF ? root_motion_mode : g->root_motion_mode;
    const yname rj = root_joint != YNAME_NONE ? root_joint : g->root_joint;
    binding->root_joint = yanim_root_joint_resolve(skeleton, rj);
    for (u32 i = 0; i < g->clip_count && i < binding->clip_count; ++i) {
        yname resolved = g->clip_names[i];
        if (overrides && override_count) {
            for (u32 o = 0; o < override_count; ++o) {
                if (overrides[o].clip == resolved && overrides[o].replacement != YNAME_NONE) {
                    resolved = overrides[o].replacement;
                    break;
                }
            }
        }
        binding->clip_indices[i] = resolved != YNAME_NONE ? animation_clip_find(skeleton, yname_string(resolved)) : -1;
    }
    const u32 wc = yanim_mask_word_count(binding->joint_count);
    for (u32 m = 0; m < g->mask_count && m < binding->mask_count; ++m) {
        yanim_bone_mask_build(
            skeleton,
            g->mask_rules + g->masks[m].rule_offset,
            g->masks[m].rule_count,
            binding->mask_weights + (u64)m * binding->joint_count,
            binding->mask_bits + (u64)m * wc,
            &binding->masks[m]);
    }
    binding_trajectories_build(binding, g, skeleton);
}

void yanim_binding_rebind(YANIM_BINDING* binding, const YANIM_GRAPH* g, const SKELETON* skeleton, const YANIM_CLIP_OVERRIDE* overrides, u32 override_count) {
    yanim_binding_rebind_ex(binding, g, skeleton, overrides, override_count, g ? g->root_motion_mode : YANIM_ROOT_MOTION_OFF, g ? g->root_joint : YNAME_NONE);
}

YANIM_BINDING* yanim_binding_create_ex(
    const YANIM_GRAPH* g,
    const SKELETON* skeleton,
    const YANIM_CLIP_OVERRIDE* overrides,
    u32 override_count,
    E_YANIM_ROOT_MOTION_MODE root_motion_mode,
    yname root_joint) {
    if (!g || !skeleton) return 0;
    YANIM_BINDING* b = yallocate_aligned(sizeof(YANIM_BINDING), 16, MEMORY_TAG_RESOURCE);
    if (!b) return 0;
    yzero_memory(b, sizeof(*b));
    b->joint_count = skeleton->joint_count;
    b->clip_count = g->clip_count;
    b->mask_count = g->mask_count;
    if (b->clip_count) b->clip_indices = yallocate_aligned(sizeof(i32) * b->clip_count, 16, MEMORY_TAG_RESOURCE);
    if (b->mask_count) {
        const u32 wc = yanim_mask_word_count(b->joint_count);
        b->masks = yallocate_aligned(sizeof(YANIM_BONE_MASK) * b->mask_count, 16, MEMORY_TAG_RESOURCE);
        if (b->joint_count) {
            b->mask_weights = yallocate_aligned(sizeof(f32) * b->joint_count * b->mask_count, 16, MEMORY_TAG_RESOURCE);
            b->mask_bits = yallocate_aligned(sizeof(u64) * wc * b->mask_count, 16, MEMORY_TAG_RESOURCE);
        }
    }
    yanim_binding_rebind_ex(b, g, skeleton, overrides, override_count, root_motion_mode, root_joint);
    return b;
}

YANIM_BINDING* yanim_binding_create(const YANIM_GRAPH* g, const SKELETON* skeleton, const YANIM_CLIP_OVERRIDE* overrides, u32 override_count) {
    return yanim_binding_create_ex(g, skeleton, overrides, override_count, g ? g->root_motion_mode : YANIM_ROOT_MOTION_OFF, g ? g->root_joint : YNAME_NONE);
}

void yanim_binding_destroy(YANIM_BINDING* b) {
    if (!b) return;
    binding_trajectories_free(b);
    if (b->clip_indices) yfree(b->clip_indices);
    if (b->masks) yfree(b->masks);
    if (b->mask_weights) yfree(b->mask_weights);
    if (b->mask_bits) yfree(b->mask_bits);
    yfree(b);
}
//END Binding

//START Flat Relocatable Instance
static YANIM_PARAM_VALUE* inst_params(YANIM_INSTANCE* inst) {
    return (YANIM_PARAM_VALUE*)((u8*)inst + inst->params_offset);
}
static const YANIM_PARAM_VALUE* inst_params_c(const YANIM_INSTANCE* inst) {
    return (const YANIM_PARAM_VALUE*)((const u8*)inst + inst->params_offset);
}
static f32* inst_node_times(YANIM_INSTANCE* inst) {
    return (f32*)((u8*)inst + inst->node_times_offset);
}
static f32* inst_sample_times(YANIM_INSTANCE* inst) {
    return (f32*)((u8*)inst + inst->sample_times_offset);
}
static YANIM_SM_STATE_RT* inst_sm_states(YANIM_INSTANCE* inst) {
    return (YANIM_SM_STATE_RT*)((u8*)inst + inst->sm_states_offset);
}
static const YANIM_SM_STATE_RT* inst_sm_states_c(const YANIM_INSTANCE* inst) {
    return (const YANIM_SM_STATE_RT*)((const u8*)inst + inst->sm_states_offset);
}
static YANIM_SLOT_RT* inst_slot_states(YANIM_INSTANCE* inst) {
    return (YANIM_SLOT_RT*)((u8*)inst + inst->slot_states_offset);
}
static const YANIM_SLOT_RT* inst_slot_states_c(const YANIM_INSTANCE* inst) {
    return (const YANIM_SLOT_RT*)((const u8*)inst + inst->slot_states_offset);
}
static YANIM_DEAD_BLEND_JOINT* inst_sm_dead(YANIM_INSTANCE* inst, u32 sm_idx) {
    return (YANIM_DEAD_BLEND_JOINT*)((u8*)inst + inst->dead_blend_offset) + (u64)sm_idx * inst->joint_count;
}
static JOINT_POSE* inst_sm_last(YANIM_INSTANCE* inst, u32 sm_idx) {
    return (JOINT_POSE*)((u8*)inst + inst->sm_last_pose_offset) + (u64)sm_idx * inst->joint_count;
}
static JOINT_POSE* inst_sm_prev(YANIM_INSTANCE* inst, u32 sm_idx) {
    return (JOINT_POSE*)((u8*)inst + inst->sm_prev_pose_offset) + (u64)sm_idx * inst->joint_count;
}

u32 yanim_instance_size_get(const YANIM_GRAPH* g, u32 joint_count) {
    if (!g) return 0U;
    const u32 sample_cursors = g->blend1d_sample_count + g->blend2d_sample_count + g->state_count;
    u64 off = YANIM_ALIGN16(sizeof(YANIM_INSTANCE));
    off += YANIM_ALIGN16(sizeof(YANIM_PARAM_VALUE) * g->param_count);
    off += YANIM_ALIGN16(sizeof(f32) * g->node_count);
    off += YANIM_ALIGN16(sizeof(f32) * sample_cursors);
    off += YANIM_ALIGN16(sizeof(YANIM_SM_STATE_RT) * g->sm_count);
    off += YANIM_ALIGN16(sizeof(YANIM_SLOT_RT) * g->slot_count);
    off += YANIM_ALIGN16(sizeof(YANIM_DEAD_BLEND_JOINT) * (u64)g->sm_count * joint_count);
    off += YANIM_ALIGN16(sizeof(JOINT_POSE) * (u64)g->sm_count * joint_count);
    off += YANIM_ALIGN16(sizeof(JOINT_POSE) * (u64)g->sm_count * joint_count);
    return (u32)off;
}

void yanim_instance_init(YANIM_INSTANCE* inst, const YANIM_GRAPH* g, u32 joint_count) {
    const u32 total = yanim_instance_size_get(g, joint_count);
    yzero_memory(inst, total);
    const u32 sample_cursors = g->blend1d_sample_count + g->blend2d_sample_count + g->state_count;
    u64 off = YANIM_ALIGN16(sizeof(YANIM_INSTANCE));
    inst->total_bytes = total;
    inst->joint_count = joint_count;
    inst->param_count = g->param_count;
    inst->node_count = g->node_count;
    inst->sm_count = g->sm_count;
    inst->slot_count = g->slot_count;
    inst->sample_cursor_count = sample_cursors;
    inst->graph_revision = g->revision;

    inst->params_offset = (u32)off; off += YANIM_ALIGN16(sizeof(YANIM_PARAM_VALUE) * g->param_count);
    inst->node_times_offset = (u32)off; off += YANIM_ALIGN16(sizeof(f32) * g->node_count);
    inst->sample_times_offset = (u32)off; off += YANIM_ALIGN16(sizeof(f32) * sample_cursors);
    inst->sm_states_offset = (u32)off; off += YANIM_ALIGN16(sizeof(YANIM_SM_STATE_RT) * g->sm_count);
    inst->slot_states_offset = (u32)off; off += YANIM_ALIGN16(sizeof(YANIM_SLOT_RT) * g->slot_count);
    inst->dead_blend_offset = (u32)off; off += YANIM_ALIGN16(sizeof(YANIM_DEAD_BLEND_JOINT) * (u64)g->sm_count * joint_count);
    inst->sm_last_pose_offset = (u32)off; off += YANIM_ALIGN16(sizeof(JOINT_POSE) * (u64)g->sm_count * joint_count);
    inst->sm_prev_pose_offset = (u32)off;

    YANIM_PARAM_VALUE* p = inst_params(inst);
    for (u32 i = 0; i < g->param_count; ++i) p[i] = g->params[i].default_value;

    YANIM_SM_STATE_RT* sms = inst_sm_states(inst);
    for (u32 i = 0; i < g->node_count; ++i) {
        if (g->nodes[i].type == YANIM_NODE_STATE_MACHINE) {
            sms[g->nodes[i].runtime_index].active_state = g->nodes[i].sm.entry_state;
            sms[g->nodes[i].runtime_index].prev_state = YANIM_STATE_NONE;
        }
    }
    YANIM_SLOT_RT* slots = inst_slot_states(inst);
    for (u32 i = 0; i < g->slot_count; ++i) {
        slots[i].clip_index = -1;
        slots[i].speed = 1.0f;
    }
}

YANIM_INSTANCE* yanim_instance_create(const YANIM_GRAPH* g, u32 joint_count) {
    if (!g) return 0;
    const u32 total = yanim_instance_size_get(g, joint_count);
    YANIM_INSTANCE* inst = yallocate_aligned(total, 16, MEMORY_TAG_SCENE);
    if (!inst) return 0;
    yanim_instance_init(inst, g, joint_count);
    return inst;
}

void yanim_instance_destroy(YANIM_INSTANCE* inst) {
    if (inst) yfree(inst);
}

void yanim_instance_copy_params_by_name(YANIM_INSTANCE* dst, const YANIM_GRAPH* dst_g, const YANIM_INSTANCE* src, const YANIM_GRAPH* src_g) {
    if (!dst || !dst_g || !src || !src_g) return;
    YANIM_PARAM_VALUE* dp = inst_params(dst);
    const YANIM_PARAM_VALUE* sp = inst_params_c(src);
    for (u32 i = 0; i < src_g->param_count; ++i) {
        const YANIM_PARAM_ID id = yanim_graph_param_find(dst_g, src_g->params[i].name);
        if (id != YANIM_PARAM_INVALID && dst_g->params[id].type == src_g->params[i].type) {
            dp[id] = sp[i];
        }
    }
}

void yanim_instance_snapshot_copy(void* dst, const YANIM_INSTANCE* src) {
    if (dst && src) memcpy(dst, src, src->total_bytes);
}

u64 yanim_instance_hash(const YANIM_INSTANCE* inst) {
    if (!inst) return 0ULL;
    return fnv1a_u64(14695981039346656037ULL, inst, inst->total_bytes);
}
//END Flat Relocatable Instance

//START Parameters & Slots
b8 yanim_instance_float_set_id(YANIM_INSTANCE* inst, const YANIM_GRAPH* g, YANIM_PARAM_ID id, f32 value) {
    if (!inst || !g || id >= g->param_count || g->params[id].type != YANIM_PARAM_FLOAT) return false;
    inst_params(inst)[id].f = value;
    return true;
}
b8 yanim_instance_bool_set_id(YANIM_INSTANCE* inst, const YANIM_GRAPH* g, YANIM_PARAM_ID id, b8 value) {
    if (!inst || !g || id >= g->param_count || g->params[id].type != YANIM_PARAM_BOOL) return false;
    inst_params(inst)[id].b = value;
    return true;
}
b8 yanim_instance_int_set_id(YANIM_INSTANCE* inst, const YANIM_GRAPH* g, YANIM_PARAM_ID id, i32 value) {
    if (!inst || !g || id >= g->param_count || g->params[id].type != YANIM_PARAM_INT) return false;
    inst_params(inst)[id].i = value;
    return true;
}
b8 yanim_instance_trigger_set_id(YANIM_INSTANCE* inst, const YANIM_GRAPH* g, YANIM_PARAM_ID id) {
    if (!inst || !g || id >= g->param_count || g->params[id].type != YANIM_PARAM_TRIGGER) return false;
    inst_params(inst)[id].b = true;
    return true;
}
b8 yanim_instance_trigger_reset_id(YANIM_INSTANCE* inst, const YANIM_GRAPH* g, YANIM_PARAM_ID id) {
    if (!inst || !g || id >= g->param_count || g->params[id].type != YANIM_PARAM_TRIGGER) return false;
    inst_params(inst)[id].b = false;
    return true;
}

f32 yanim_instance_float_get_id(const YANIM_INSTANCE* inst, const YANIM_GRAPH* g, YANIM_PARAM_ID id) {
    if (!inst || !g || id >= g->param_count || g->params[id].type != YANIM_PARAM_FLOAT) return 0.0f;
    return inst_params_c(inst)[id].f;
}
b8 yanim_instance_bool_get_id(const YANIM_INSTANCE* inst, const YANIM_GRAPH* g, YANIM_PARAM_ID id) {
    if (!inst || !g || id >= g->param_count || (g->params[id].type != YANIM_PARAM_BOOL && g->params[id].type != YANIM_PARAM_TRIGGER)) return false;
    return inst_params_c(inst)[id].b;
}
i32 yanim_instance_int_get_id(const YANIM_INSTANCE* inst, const YANIM_GRAPH* g, YANIM_PARAM_ID id) {
    if (!inst || !g || id >= g->param_count || g->params[id].type != YANIM_PARAM_INT) return 0;
    return inst_params_c(inst)[id].i;
}

b8 yanim_instance_float_set(YANIM_INSTANCE* inst, const YANIM_GRAPH* g, yname name, f32 value) {
    return yanim_instance_float_set_id(inst, g, yanim_graph_param_find(g, name), value);
}
b8 yanim_instance_bool_set(YANIM_INSTANCE* inst, const YANIM_GRAPH* g, yname name, b8 value) {
    return yanim_instance_bool_set_id(inst, g, yanim_graph_param_find(g, name), value);
}
b8 yanim_instance_int_set(YANIM_INSTANCE* inst, const YANIM_GRAPH* g, yname name, i32 value) {
    return yanim_instance_int_set_id(inst, g, yanim_graph_param_find(g, name), value);
}
b8 yanim_instance_trigger_set(YANIM_INSTANCE* inst, const YANIM_GRAPH* g, yname name) {
    return yanim_instance_trigger_set_id(inst, g, yanim_graph_param_find(g, name));
}

static const YANIM_NODE* slot_node_find(const YANIM_GRAPH* g, yname slot_name) {
    const u16 idx = yanim_graph_slot_find(g, slot_name);
    if (idx == YANIM_SLOT_NONE) return 0;
    for (u32 i = 0; i < g->node_count; ++i) {
        if (g->nodes[i].type == YANIM_NODE_SLOT && g->nodes[i].runtime_index == idx) return &g->nodes[i];
    }
    return 0;
}

b8 yanim_instance_slot_play(YANIM_INSTANCE* inst, const YANIM_GRAPH* g, const SKELETON* skeleton, yname slot_name, const char* clip_name, f32 blend_in, f32 blend_out, f32 speed) {
    if (!inst || !g || !skeleton || !clip_name || !clip_name[0]) return false;
    const YANIM_NODE* sn = slot_node_find(g, slot_name);
    if (!sn) return false;
    const i32 clip_idx = animation_clip_find(skeleton, clip_name);
    if (clip_idx < 0) return false;
    YANIM_SLOT_RT* rt = &inst_slot_states(inst)[sn->runtime_index];
    rt->clip_index = clip_idx;
    rt->time = 0.0f;
    rt->duration = skeleton->clips[clip_idx].duration;
    rt->speed = speed == 0.0f ? 1.0f : speed;
    rt->blend_in = blend_in >= 0.0f ? blend_in : sn->slot.default_blend_in;
    rt->blend_out = blend_out >= 0.0f ? blend_out : sn->slot.default_blend_out;
    rt->weight = rt->blend_in <= 1e-5f ? 1.0f : 0.0f;
    rt->is_active = true;
    rt->stopping = false;
    return true;
}

b8 yanim_instance_slot_stop(YANIM_INSTANCE* inst, const YANIM_GRAPH* g, yname slot_name, f32 blend_out) {
    if (!inst || !g) return false;
    const u16 idx = yanim_graph_slot_find(g, slot_name);
    if (idx == YANIM_SLOT_NONE) return false;
    YANIM_SLOT_RT* rt = &inst_slot_states(inst)[idx];
    if (!rt->is_active) return false;
    if (blend_out >= 0.0f) rt->blend_out = blend_out;
    if (rt->blend_out <= 1e-5f) {
        rt->is_active = false;
        rt->weight = 0.0f;
        rt->clip_index = -1;
    } else {
        rt->stopping = true;
    }
    return true;
}

b8 yanim_instance_slot_is_playing(const YANIM_INSTANCE* inst, const YANIM_GRAPH* g, yname slot_name) {
    if (!inst || !g) return false;
    const u16 idx = yanim_graph_slot_find(g, slot_name);
    if (idx == YANIM_SLOT_NONE) return false;
    return inst_slot_states_c(inst)[idx].is_active;
}

yname yanim_instance_sm_state_get(const YANIM_INSTANCE* inst, const YANIM_GRAPH* g, yname machine_name) {
    if (!inst || !g) return YNAME_NONE;
    const u16 ni = yanim_graph_node_find(g, machine_name);
    if (ni == YANIM_NODE_NONE || g->nodes[ni].type != YANIM_NODE_STATE_MACHINE) return YNAME_NONE;
    const YANIM_NODE* n = &g->nodes[ni];
    const YANIM_SM_STATE_RT* rt = &inst_sm_states_c(inst)[n->runtime_index];
    if (rt->active_state >= n->sm.state_count) return YNAME_NONE;
    return g->states[n->sm.state_offset + rt->active_state].name;
}
//END Parameters & Slots

//START Evaluation
static const ANIMATION_CLIP* bound_clip_get(const YANIM_BINDING* b, const SKELETON* skel, u16 clip_slot) {
    if (!b || !skel || clip_slot == YANIM_NODE_NONE || clip_slot >= b->clip_count) return 0;
    const i32 idx = b->clip_indices[clip_slot];
    return (idx >= 0 && (u32)idx < skel->clip_count) ? &skel->clips[idx] : 0;
}

static const YANIM_BONE_MASK* bound_mask_get(const YANIM_BINDING* b, u16 mask_index) {
    if (!b || mask_index == YANIM_MASK_NONE || mask_index >= b->mask_count) return 0;
    return &b->masks[mask_index];
}

static const YANIM_ROOT_TRAJECTORY* bound_traj_get(const YANIM_BINDING* b, u16 clip_slot) {
    if (!b || !b->trajectories || clip_slot == YANIM_NODE_NONE || clip_slot >= b->clip_count) return 0;
    const YANIM_ROOT_TRAJECTORY* tr = &b->trajectories[clip_slot];
    return tr->sample_count >= 2U ? tr : 0;
}

static f32 mask_root_weight(const YANIM_BONE_MASK* mask, u32 root_joint) {
    if (!mask) return 1.0f;
    if (root_joint >= mask->joint_count) return 0.0f;
    return mask->weights[root_joint];
}

static void root_quat_to_rotvec(Quaternion q, Vector3* out) {
    q = yanim_quat_shortest(q);
    const f32 sin_half = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z);
    if (sin_half <= 1e-6f) {
        *out = Vector3_zero();
        return;
    }
    const f32 angle = 2.0f * atan2f(sin_half, q.w);
    const f32 scale = angle / sin_half;
    *out = Vector3_create(q.x * scale, q.y * scale, q.z * scale);
}

static Quaternion rotvec_to_quat(Vector3 rv) {
    const f32 angle = sqrtf(rv.x * rv.x + rv.y * rv.y + rv.z * rv.z);
    if (angle <= 1e-6f) return Quaternion_identity();
    const f32 half = angle * 0.5f;
    const f32 s = sinf(half) / angle;
    return Quaternion_normalize((Quaternion){{{rv.x * s, rv.y * s, rv.z * s, cosf(half)}}});
}

static void advance_clip_cursor_dm(
    const YANIM_GRAPH* g,
    const YANIM_BINDING* b,
    const SKELETON* skel,
    const YANIM_INSTANCE* inst,
    u16 clip_slot,
    b8 loop,
    f32 speed,
    f32 dt,
    E_YANIM_DISTANCE_MATCH_MODE dm_mode,
    u16 dm_param,
    f32 min_rate,
    f32 max_rate,
    f32* io_time,
    YANIM_ROOT_DELTA* out_delta,
    PFN_ANIMATION_EVENT on_event,
    void* event_user_data) {
    const ANIMATION_CLIP* clip = bound_clip_get(b, skel, clip_slot);
    if (!clip) {
        *out_delta = yanim_root_delta_identity();
        return;
    }
    const f32 t_from = *io_time;
    f32 dt_signed = dt * speed;
    const YANIM_ROOT_TRAJECTORY* traj = bound_traj_get(b, clip_slot);
    const b8 use_3d = (b->root_motion_mode == YANIM_ROOT_MOTION_FULL_3D);

    if (dm_mode != YANIM_DIST_MATCH_NONE && dm_param < g->param_count && g->params[dm_param].type == YANIM_PARAM_FLOAT && traj) {
        const f32 param_val = inst_params_c(inst)[dm_param].f;
        f32 target_time = t_from;
        if (dm_mode == YANIM_DIST_MATCH_ADVANCE) {
            target_time = yanim_root_trajectory_advance_by_distance(traj, t_from, param_val * dt, dt, min_rate, max_rate, loop);
            dt_signed = target_time - t_from;
            if (loop) {
                if (dt_signed < -clip->duration * 0.5f) dt_signed += clip->duration;
                else if (dt_signed > clip->duration * 0.5f) dt_signed -= clip->duration;
            }
            if (on_event && fabsf(dt_signed) > 1e-6f) {
                ANIMATION_LAYER layer = {.clip = 0, .time = t_from, .loop = loop};
                animation_layer_advance(&layer, clip, dt_signed, on_event, event_user_data);
                *io_time = layer.time;
            } else {
                *io_time = target_time;
            }
        } else {
            if (dm_mode == YANIM_DIST_MATCH_FROM_START) {
                target_time = yanim_root_trajectory_time_for_distance(traj, param_val, use_3d);
            } else if (dm_mode == YANIM_DIST_MATCH_TO_END) {
                target_time = yanim_root_trajectory_time_for_remaining_distance(traj, param_val, use_3d);
            } else if (dm_mode == YANIM_DIST_MATCH_HEIGHT) {
                target_time = yanim_root_trajectory_time_for_height(traj, param_val, t_from);
            }
            dt_signed = target_time - t_from;
            if (on_event && dt_signed > 1e-6f) {
                ANIMATION_LAYER layer = {.clip = 0, .time = t_from, .loop = false};
                animation_layer_advance(&layer, clip, dt_signed, on_event, event_user_data);
            }
            *io_time = target_time;
        }
    } else if (dt > 0.0f) {
        ANIMATION_LAYER layer = {.clip = 0, .time = t_from, .loop = loop};
        animation_layer_advance(&layer, clip, dt_signed, on_event, event_user_data);
        *io_time = layer.time;
    }

    if (b->root_motion_mode != YANIM_ROOT_MOTION_OFF) {
        yanim_clip_root_delta(skel, clip, b->root_joint, b->root_motion_mode, t_from, *io_time, dt_signed, loop, out_delta);
    } else {
        *out_delta = yanim_root_delta_identity();
    }
}

static f32 node_weight_eval(const YANIM_GRAPH* g, const YANIM_INSTANCE* inst, f32 base_w, u16 param) {
    if (param != YANIM_PARAM_INVALID && param < g->param_count && g->params[param].type == YANIM_PARAM_FLOAT) {
        return clamp_f32(inst_params_c(inst)[param].f, 0.0f, 1.0f);
    }
    return clamp_f32(base_w, 0.0f, 1.0f);
}

static b8 eval_condition(const YANIM_GRAPH* g, const YANIM_PARAM_VALUE* params, const YANIM_CONDITION* c) {
    if (c->param >= g->param_count) return false;
    const E_YANIM_PARAM_TYPE t = g->params[c->param].type;
    const YANIM_PARAM_VALUE v = params[c->param];
    switch (c->op) {
        case YANIM_CMP_TRIGGERED: return t == YANIM_PARAM_TRIGGER && v.b;
        case YANIM_CMP_IS_TRUE: return (t == YANIM_PARAM_BOOL || t == YANIM_PARAM_TRIGGER) && v.b;
        case YANIM_CMP_IS_FALSE: return (t == YANIM_PARAM_BOOL || t == YANIM_PARAM_TRIGGER) && !v.b;
        case YANIM_CMP_EQ:
            return t == YANIM_PARAM_FLOAT ? fabsf(v.f - c->value.f) <= 1e-5f : (t == YANIM_PARAM_INT ? v.i == c->value.i : v.b == c->value.b);
        case YANIM_CMP_NEQ:
            return t == YANIM_PARAM_FLOAT ? fabsf(v.f - c->value.f) > 1e-5f : (t == YANIM_PARAM_INT ? v.i != c->value.i : v.b != c->value.b);
        case YANIM_CMP_GT: return t == YANIM_PARAM_FLOAT ? v.f > c->value.f : v.i > c->value.i;
        case YANIM_CMP_GTE: return t == YANIM_PARAM_FLOAT ? v.f >= c->value.f : v.i >= c->value.i;
        case YANIM_CMP_LT: return t == YANIM_PARAM_FLOAT ? v.f < c->value.f : v.i < c->value.i;
        case YANIM_CMP_LTE: return t == YANIM_PARAM_FLOAT ? v.f <= c->value.f : v.i <= c->value.i;
    }
    return false;
}

static f32 state_duration_get(const YANIM_GRAPH* g, const YANIM_BINDING* b, const SKELETON* skel, const YANIM_SM_STATE* st) {
    if (st->node == YANIM_NODE_NONE) {
        const ANIMATION_CLIP* clip = bound_clip_get(b, skel, st->clip_slot);
        return clip ? clip->duration : 0.0f;
    }
    const YANIM_NODE* child = &g->nodes[st->node];
    if (child->type == YANIM_NODE_CLIP) {
        const ANIMATION_CLIP* clip = bound_clip_get(b, skel, child->clip_slot);
        return clip ? clip->duration : 0.0f;
    }
    return 0.0f;
}

static void sm_advance(
    const YANIM_GRAPH* g,
    const YANIM_BINDING* b,
    const SKELETON* skel,
    YANIM_INSTANCE* inst,
    const YANIM_NODE* n,
    f32 dt,
    YANIM_ROOT_DELTA* out_cur_root,
    YANIM_ROOT_DELTA* out_prev_root,
    PFN_ANIMATION_EVENT on_event,
    void* event_user_data) {
    YANIM_SM_STATE_RT* sm = &inst_sm_states(inst)[n->runtime_index];
    YANIM_PARAM_VALUE* params = inst_params(inst);
    f32* sample_times = inst_sample_times(inst);
    const u32 st_base = g->blend1d_sample_count + g->blend2d_sample_count + n->sm.state_offset;
    *out_cur_root = yanim_root_delta_identity();
    *out_prev_root = yanim_root_delta_identity();

    if (sm->active_state >= n->sm.state_count) sm->active_state = 0U;

    // Advance active state clock (and direct clip events + distance matching + root delta).
    const YANIM_SM_STATE* cur_st = &g->states[n->sm.state_offset + sm->active_state];
    const f32 spd = cur_st->speed == 0.0f ? 1.0f : cur_st->speed;
    if (dt > 0.0f) {
        if (cur_st->node == YANIM_NODE_NONE) {
            advance_clip_cursor_dm(
                g, b, skel, inst, cur_st->clip_slot, cur_st->loop, spd, dt,
                cur_st->distance_mode, cur_st->distance_param, cur_st->min_rate, cur_st->max_rate,
                &sm->state_time, out_cur_root, on_event, event_user_data);
            sample_times[st_base + sm->active_state] = sm->state_time;
        } else {
            sm->state_time += dt * spd;
        }
        if (sm->in_transition) {
            sm->trans_elapsed += dt;
            if (sm->trans_blend == YANIM_TRANSITION_CROSSFADE && sm->prev_state < n->sm.state_count) {
                const YANIM_SM_STATE* prev_st = &g->states[n->sm.state_offset + sm->prev_state];
                if (prev_st->node == YANIM_NODE_NONE) {
                    const f32 pspd = prev_st->speed == 0.0f ? 1.0f : prev_st->speed;
                    advance_clip_cursor_dm(
                        g, b, skel, inst, prev_st->clip_slot, prev_st->loop, pspd, dt,
                        prev_st->distance_mode, prev_st->distance_param, prev_st->min_rate, prev_st->max_rate,
                        &sm->prev_time, out_prev_root, 0, 0);
                    sample_times[st_base + sm->prev_state] = sm->prev_time;
                }
            }
            if (sm->trans_elapsed >= sm->trans_duration) {
                sm->in_transition = false;
                sm->prev_state = YANIM_STATE_NONE;
            }
        }
    }

    // Check transitions (guarded against infinite instant chains).
    for (u32 step = 0; step < YANIM_MAX_TRANSITIONS_PER_TICK; ++step) {
        const YANIM_SM_TRANSITION* chosen = 0;
        const f32 cur_dur = state_duration_get(g, b, skel, &g->states[n->sm.state_offset + sm->active_state]);
        const f32 norm_time = cur_dur > 1e-5f ? (sm->state_time / cur_dur) : 0.0f;

        for (u32 t = 0; t < n->sm.trans_count; ++t) {
            const YANIM_SM_TRANSITION* tr = &g->transitions[n->sm.trans_offset + t];
            if (tr->from_state != YANIM_STATE_ANY && tr->from_state != sm->active_state) continue;
            if (!tr->can_transition_to_self && tr->to_state == sm->active_state) continue;
            if (tr->has_exit_time && norm_time < tr->exit_time) continue;
            b8 ok = true;
            for (u32 k = 0; k < tr->cond_count; ++k) {
                if (!eval_condition(g, params, &g->conditions[tr->cond_offset + k])) {
                    ok = false;
                    break;
                }
            }
            if (ok) {
                chosen = tr;
                break;  // transitions are pre-sorted by descending priority
            }
        }
        if (!chosen) break;

        // Consume trigger conditions on the chosen transition.
        for (u32 k = 0; k < chosen->cond_count; ++k) {
            const YANIM_CONDITION* c = &g->conditions[chosen->cond_offset + k];
            if (c->op == YANIM_CMP_TRIGGERED && c->param < g->param_count) params[c->param].b = false;
        }

        const u16 old_state = sm->active_state;
        const f32 old_time = sm->state_time;
        const f32 old_dur = cur_dur;

        if (chosen->duration > 1e-5f) {
            if (chosen->blend_mode == YANIM_TRANSITION_DEAD_BLEND && sm->has_last_pose) {
                yanim_dead_blend_capture(
                    skel->joint_count,
                    sm->has_prev_pose ? inst_sm_prev(inst, n->runtime_index) : 0,
                    inst_sm_last(inst, n->runtime_index),
                    sm->last_dt,
                    chosen->duration,
                    inst_sm_dead(inst, n->runtime_index));
                if (sm->last_dt > 1e-5f) {
                    const f32 inv_dt = 1.0f / sm->last_dt;
                    sm->dead_root_vel = Vector3_multiply_scalar(sm->last_root_delta.translation, inv_dt);
                    Vector3 rv;
                    root_quat_to_rotvec(sm->last_root_delta.rotation, &rv);
                    sm->dead_root_ang_vel = Vector3_multiply_scalar(rv, inv_dt);
                } else {
                    sm->dead_root_vel = Vector3_zero();
                    sm->dead_root_ang_vel = Vector3_zero();
                }
                sm->in_transition = true;
                sm->trans_blend = YANIM_TRANSITION_DEAD_BLEND;
                sm->prev_state = YANIM_STATE_NONE;
            } else {
                sm->in_transition = true;
                sm->trans_blend = YANIM_TRANSITION_CROSSFADE;
                sm->prev_state = old_state;
                sm->prev_time = old_time;
            }
            sm->trans_elapsed = 0.0f;
            sm->trans_duration = chosen->duration;
        } else {
            sm->in_transition = false;
            sm->prev_state = YANIM_STATE_NONE;
        }

        sm->active_state = chosen->to_state;
        f32 next_time = 0.0f;
        if (chosen->sync_phase && old_dur > 1e-5f) {
            const f32 new_dur = state_duration_get(g, b, skel, &g->states[n->sm.state_offset + sm->active_state]);
            next_time = (old_time / old_dur) * new_dur;
        }
        sm->state_time = next_time;
        sample_times[st_base + sm->active_state] = next_time;
        if (chosen->duration > 1e-5f) break;
    }
}

static void mark_needed(
    const YANIM_GRAPH* g,
    const YANIM_BINDING* b,
    const YANIM_INSTANCE* inst,
    u16 node_idx,
    u64 needed[2]) {
    if (node_idx == YANIM_NODE_NONE || node_idx >= g->node_count) return;
    const u64 bit = 1ULL << (node_idx & 63U);
    if (needed[node_idx >> 6] & bit) return;
    needed[node_idx >> 6] |= bit;

    const YANIM_NODE* n = &g->nodes[node_idx];
    switch (n->type) {
        case YANIM_NODE_CLIP:
            break;
        case YANIM_NODE_BLEND_1D: {
            if (!n->blend1d.sample_count) break;
            f32 pts[64];
            const u32 sc = n->blend1d.sample_count > 64U ? 64U : n->blend1d.sample_count;
            for (u32 i = 0; i < sc; ++i) pts[i] = g->blend1d_samples[n->blend1d.sample_offset + i].x;
            const f32 x = (n->blend1d.param < g->param_count) ? inst_params_c(inst)[n->blend1d.param].f : 0.0f;
            YANIM_BLEND_WEIGHT ws[2];
            u32 wc = 0U;
            yanim_blend1d_weights(pts, sc, x, ws, &wc);
            for (u32 i = 0; i < wc; ++i) {
                mark_needed(g, b, inst, g->blend1d_samples[n->blend1d.sample_offset + ws[i].index].child_node, needed);
            }
            break;
        }
        case YANIM_NODE_BLEND_2D: {
            if (!n->blend2d.sample_count) break;
            Vector2 pts[64];
            const u32 sc = n->blend2d.sample_count > 64U ? 64U : n->blend2d.sample_count;
            for (u32 i = 0; i < sc; ++i) pts[i] = g->blend2d_samples[n->blend2d.sample_offset + i].pos;
            const Vector2 p = {{{
                (n->blend2d.param_x < g->param_count) ? inst_params_c(inst)[n->blend2d.param_x].f : 0.0f,
                (n->blend2d.param_y < g->param_count) ? inst_params_c(inst)[n->blend2d.param_y].f : 0.0f,
            }}};
            YANIM_BLEND_WEIGHT ws[YANIM_BLEND2D_MAX_ACTIVE];
            u32 wc = 0U;
            yanim_blend2d_weights(pts, sc, p, n->blend2d.mode, ws, &wc);
            for (u32 i = 0; i < wc; ++i) {
                mark_needed(g, b, inst, g->blend2d_samples[n->blend2d.sample_offset + ws[i].index].child_node, needed);
            }
            break;
        }
        case YANIM_NODE_STATE_MACHINE: {
            const YANIM_SM_STATE_RT* sm = &inst_sm_states_c(inst)[n->runtime_index];
            if (sm->active_state < n->sm.state_count) {
                mark_needed(g, b, inst, g->states[n->sm.state_offset + sm->active_state].node, needed);
            }
            if (sm->in_transition && sm->trans_blend == YANIM_TRANSITION_CROSSFADE && sm->prev_state < n->sm.state_count) {
                mark_needed(g, b, inst, g->states[n->sm.state_offset + sm->prev_state].node, needed);
            }
            break;
        }
        case YANIM_NODE_LAYERED: {
            mark_needed(g, b, inst, n->layered.base_node, needed);
            const f32 w = node_weight_eval(g, inst, n->layered.weight, n->layered.weight_param);
            const YANIM_BONE_MASK* mask = bound_mask_get(b, n->layered.mask_index);
            if (w > 1e-5f && (!mask || mask->active_count > 0U)) {
                mark_needed(g, b, inst, n->layered.overlay_node, needed);
            }
            break;
        }
        case YANIM_NODE_ADDITIVE: {
            mark_needed(g, b, inst, n->additive.base_node, needed);
            const f32 w = node_weight_eval(g, inst, n->additive.weight, n->additive.weight_param);
            const YANIM_BONE_MASK* mask = bound_mask_get(b, n->additive.mask_index);
            if (w > 1e-5f && (!mask || mask->active_count > 0U)) {
                mark_needed(g, b, inst, n->additive.additive_node, needed);
            }
            break;
        }
        case YANIM_NODE_SLOT: {
            const YANIM_SLOT_RT* rt = &inst_slot_states_c(inst)[n->runtime_index];
            const YANIM_BONE_MASK* mask = bound_mask_get(b, n->slot.mask_index);
            const b8 opaque_override = rt->is_active && rt->weight >= 1.0f - 1e-5f && !mask && n->slot.additive_space == YANIM_ADDITIVE_NONE;
            if (!opaque_override) mark_needed(g, b, inst, n->slot.source_node, needed);
            break;
        }
    }
}

static void eval_node_sm_state(
    const YANIM_GRAPH* g,
    const YANIM_BINDING* b,
    const SKELETON* skel,
    const YANIM_SM_STATE* st,
    f32 time,
    JOINT_POSE* const* regs,
    JOINT_POSE* out) {
    if (st->node < g->node_count) {
        memcpy(out, regs[g->nodes[st->node].pose_reg], sizeof(JOINT_POSE) * skel->joint_count);
    } else {
        const ANIMATION_CLIP* clip = bound_clip_get(b, skel, st->clip_slot);
        if (clip) animation_clip_sample(skel, clip, time, out);
        else animation_pose_rest(skel, out);
    }
}

static void graph_eval_internal(
    const YANIM_GRAPH* g,
    const YANIM_BINDING* b,
    const SKELETON* skel,
    YANIM_INSTANCE* inst,
    f32 dt,
    b8 skip_pose,
    JOINT_POSE* out_pose,
    Matrice4* out_joint_matrices,
    Matrice4* out_skin_matrices,
    YANIM_ROOT_DELTA* out_root_delta,
    PFN_ANIMATION_EVENT on_event,
    void* event_user_data) {
    if (out_root_delta) *out_root_delta = yanim_root_delta_identity();
    if (!g || !g->is_compiled || !b || !skel || !inst || !skel->joint_count) return;
    if (!isfinite(dt) || dt < 0.0f) dt = 0.0f;

    const u32 jc = skel->joint_count;
    const u32 reg_count = g->max_pose_regs ? g->max_pose_regs : 1U;
    const b8 has_rm = (b->root_motion_mode != YANIM_ROOT_MOTION_OFF);

    // Allocate pose registers + 2 temp poses (skipped in CullPose LOD mode).
    JOINT_POSE stack_buf[(YANIM_STACK_REGS + 2U) * YANIM_STACK_JOINTS];
    JOINT_POSE* reg_ptrs_stack[YANIM_MAX_NODES];
    Matrice4 stack_joints[YANIM_STACK_JOINTS];
    JOINT_POSE* pool = stack_buf;
    JOINT_POSE* tmp0 = 0;
    JOINT_POSE* tmp1 = 0;
    Matrice4* joint_mats = out_joint_matrices ? out_joint_matrices : stack_joints;
    SCRATCH_SCOPE scope = {0};

    if (!skip_pose) {
        const b8 need_temp_mats = (out_skin_matrices != 0 && out_joint_matrices == 0);
        if (jc > YANIM_STACK_JOINTS || reg_count > YANIM_STACK_REGS) {
            scope = scratch_arena_begin(0);
            if (!scope.arena) return;
            pool = scratch_allocate_aligned(&scope, sizeof(JOINT_POSE) * (u64)(reg_count + 2U) * jc, 16);
            if (need_temp_mats) joint_mats = scratch_allocate_aligned(&scope, sizeof(Matrice4) * jc, 16);
            if (!pool || (need_temp_mats && !joint_mats)) {
                scratch_arena_end(scope);
                return;
            }
        }
        for (u32 r = 0; r < reg_count; ++r) reg_ptrs_stack[r] = pool + (u64)r * jc;
        tmp0 = pool + (u64)reg_count * jc;
        tmp1 = tmp0 + jc;
    }

    // Parallel root delta registers (stack-only, zero heap allocations).
    YANIM_ROOT_DELTA root_regs[YANIM_MAX_NODES];
    YANIM_ROOT_DELTA sm_cur_roots[YANIM_MAX_NODES];
    YANIM_ROOT_DELTA sm_prev_roots[YANIM_MAX_NODES];
    YANIM_ROOT_DELTA slot_roots[YANIM_MAX_NODES];

    // 1. Advance state machines and slots first (before marking needed nodes).
    for (u32 i = 0; i < g->node_count; ++i) {
        const YANIM_NODE* n = &g->nodes[i];
        if (n->type == YANIM_NODE_STATE_MACHINE) {
            sm_advance(g, b, skel, inst, n, dt, &sm_cur_roots[n->runtime_index], &sm_prev_roots[n->runtime_index], on_event, event_user_data);
        } else if (n->type == YANIM_NODE_SLOT) {
            YANIM_SLOT_RT* rt = &inst_slot_states(inst)[n->runtime_index];
            slot_roots[n->runtime_index] = yanim_root_delta_identity();
            if (rt->is_active && rt->clip_index >= 0 && (u32)rt->clip_index < skel->clip_count && dt > 0.0f) {
                const ANIMATION_CLIP* clip = &skel->clips[rt->clip_index];
                const f32 t_from = rt->time;
                const f32 dt_signed = dt * rt->speed;
                ANIMATION_LAYER layer = {.clip = rt->clip_index, .time = rt->time, .loop = false};
                const b8 over = animation_layer_advance(&layer, clip, dt_signed, on_event, event_user_data);
                rt->time = layer.time;
                if (has_rm) {
                    yanim_clip_root_delta(skel, clip, b->root_joint, b->root_motion_mode, t_from, rt->time, dt_signed, false, &slot_roots[n->runtime_index]);
                }
                if (over || (rt->blend_out > 1e-5f && rt->time >= rt->duration - rt->blend_out)) rt->stopping = true;
                if (rt->stopping) {
                    rt->weight = rt->blend_out > 1e-5f ? clamp_f32(rt->weight - dt / rt->blend_out, 0.0f, 1.0f) : 0.0f;
                    if (rt->weight <= 0.0f || over) {
                        rt->is_active = false;
                        rt->clip_index = -1;
                        rt->weight = 0.0f;
                    }
                } else {
                    rt->weight = rt->blend_in > 1e-5f ? clamp_f32(rt->weight + dt / rt->blend_in, 0.0f, 1.0f) : 1.0f;
                }
            }
        }
    }

    // 2. Mark only reachable/active nodes from output_node.
    u64 needed[2] = {0ULL, 0ULL};
    mark_needed(g, b, inst, g->output_node, needed);

    f32* node_times = inst_node_times(inst);
    f32* sample_times = inst_sample_times(inst);

    // 3. Linear post-order evaluation (zero recursion).
    for (u32 pos = 0; pos < g->eval_count; ++pos) {
        const u16 ni = g->eval_order[pos];
        if ((needed[ni >> 6] & (1ULL << (ni & 63U))) == 0ULL) continue;
        const YANIM_NODE* n = &g->nodes[ni];
        JOINT_POSE* dst = skip_pose ? 0 : reg_ptrs_stack[n->pose_reg];
        YANIM_ROOT_DELTA* dst_r = &root_regs[n->pose_reg];
        *dst_r = yanim_root_delta_identity();

        switch (n->type) {
            case YANIM_NODE_CLIP: {
                const ANIMATION_CLIP* clip = bound_clip_get(b, skel, n->clip_slot);
                if (!clip) {
                    if (!skip_pose) animation_pose_rest(skel, dst);
                    break;
                }
                f32 spd = n->clip.speed;
                if (n->clip.speed_param != YANIM_PARAM_INVALID && n->clip.speed_param < g->param_count && g->params[n->clip.speed_param].type == YANIM_PARAM_FLOAT) {
                    spd *= inst_params_c(inst)[n->clip.speed_param].f;
                }
                advance_clip_cursor_dm(
                    g, b, skel, inst, n->clip_slot, n->clip.loop, spd, dt,
                    n->clip.distance_mode, n->clip.distance_param, n->clip.min_rate, n->clip.max_rate,
                    &node_times[ni], dst_r, on_event, event_user_data);
                if (!skip_pose) {
                    animation_clip_sample(skel, clip, node_times[ni], dst);
                    if (has_rm) yanim_pose_strip_root(skel, b->root_joint, b->root_motion_mode, dst);
                }
                break;
            }
            case YANIM_NODE_BLEND_1D: {
                const u32 sc = n->blend1d.sample_count > 64U ? 64U : n->blend1d.sample_count;
                if (!sc) {
                    if (!skip_pose) animation_pose_rest(skel, dst);
                    break;
                }
                f32 pts[64];
                for (u32 i = 0; i < sc; ++i) pts[i] = g->blend1d_samples[n->blend1d.sample_offset + i].x;
                const f32 x = (n->blend1d.param < g->param_count) ? inst_params_c(inst)[n->blend1d.param].f : 0.0f;
                YANIM_BLEND_WEIGHT ws[2];
                u32 wc = 0U;
                yanim_blend1d_weights(pts, sc, x, ws, &wc);

                u32 leader_wi = 0U;
                for (u32 i = 1; i < wc; ++i) if (ws[i].weight > ws[leader_wi].weight) leader_wi = i;
                const YANIM_BLEND1D_SAMPLE* ls = &g->blend1d_samples[n->blend1d.sample_offset + ws[leader_wi].index];
                const ANIMATION_CLIP* lclip = ls->child_node == YANIM_NODE_NONE ? bound_clip_get(b, skel, ls->clip_slot) : 0;
                const u32 cur_base = n->blend1d.sample_offset;
                YANIM_ROOT_DELTA leader_r = yanim_root_delta_identity();
                if (lclip && dt > 0.0f) {
                    const f32 t_from = sample_times[cur_base + ws[leader_wi].index];
                    const f32 dt_s = dt * ls->speed;
                    ANIMATION_LAYER layer = {.clip = 0, .time = t_from, .loop = true};
                    animation_layer_advance(&layer, lclip, dt_s, on_event, event_user_data);
                    sample_times[cur_base + ws[leader_wi].index] = layer.time;
                    if (has_rm) yanim_clip_root_delta(skel, lclip, b->root_joint, b->root_motion_mode, t_from, layer.time, dt_s, true, &leader_r);
                }
                const f32 leader_time = sample_times[cur_base + ws[leader_wi].index];
                const yname* markers = n->marker_count ? (g->markers + n->marker_offset) : 0;

                b8 first = true;
                f32 acc_w = 0.0f;
                for (u32 i = 0; i < wc; ++i) {
                    const u32 si = ws[i].index;
                    const f32 wi = ws[i].weight;
                    const YANIM_BLEND1D_SAMPLE* s = &g->blend1d_samples[n->blend1d.sample_offset + si];
                    YANIM_ROOT_DELTA sr = yanim_root_delta_identity();
                    JOINT_POSE* sp = skip_pose ? 0 : (first ? dst : tmp0);
                    if (s->child_node < g->node_count) {
                        const u16 cr = g->nodes[s->child_node].pose_reg;
                        sr = root_regs[cr];
                        if (!skip_pose) memcpy(sp, reg_ptrs_stack[cr], sizeof(JOINT_POSE) * jc);
                    } else {
                        const ANIMATION_CLIP* c = bound_clip_get(b, skel, s->clip_slot);
                        if (c) {
                            if (i == leader_wi) {
                                sr = leader_r;
                            } else if (lclip) {
                                const f32 t_from = sample_times[cur_base + si];
                                const f32 synced = yanim_sync_time_from_leader(lclip, leader_time, c, markers, n->marker_count);
                                f32 adv = synced - t_from;
                                if (adv < 0.0f && c->duration > 0.0f) adv += c->duration;
                                if (n->event_policy == YANIM_EVENT_ALL && dt > 0.0f) {
                                    ANIMATION_LAYER layer = {.clip = 0, .time = t_from, .loop = true};
                                    animation_layer_advance(&layer, c, adv, on_event, event_user_data);
                                }
                                sample_times[cur_base + si] = synced;
                                if (has_rm) yanim_clip_root_delta(skel, c, b->root_joint, b->root_motion_mode, t_from, synced, adv, true, &sr);
                            } else if (dt > 0.0f) {
                                const f32 t_from = sample_times[cur_base + si];
                                const f32 dt_s = dt * s->speed;
                                ANIMATION_LAYER layer = {.clip = 0, .time = t_from, .loop = true};
                                animation_layer_advance(&layer, c, dt_s, n->event_policy == YANIM_EVENT_ALL ? on_event : 0, event_user_data);
                                sample_times[cur_base + si] = layer.time;
                                if (has_rm) yanim_clip_root_delta(skel, c, b->root_joint, b->root_motion_mode, t_from, layer.time, dt_s, true, &sr);
                            }
                            if (!skip_pose) {
                                animation_clip_sample(skel, c, sample_times[cur_base + si], sp);
                                if (has_rm) yanim_pose_strip_root(skel, b->root_joint, b->root_motion_mode, sp);
                            }
                        } else if (!skip_pose) {
                            animation_pose_rest(skel, sp);
                        }
                    }
                    if (first) {
                        *dst_r = sr;
                        acc_w = wi;
                        first = false;
                    } else {
                        acc_w += wi;
                        const f32 bw = wi / acc_w;
                        *dst_r = yanim_root_delta_blend(dst_r, &sr, bw);
                        if (!skip_pose) yanim_pose_blend_masked(jc, dst, sp, bw, 0, dst);
                    }
                }
                break;
            }
            case YANIM_NODE_BLEND_2D: {
                const u32 sc = n->blend2d.sample_count > 64U ? 64U : n->blend2d.sample_count;
                if (!sc) {
                    if (!skip_pose) animation_pose_rest(skel, dst);
                    break;
                }
                Vector2 pts[64];
                for (u32 i = 0; i < sc; ++i) pts[i] = g->blend2d_samples[n->blend2d.sample_offset + i].pos;
                const Vector2 p = {{{
                    (n->blend2d.param_x < g->param_count) ? inst_params_c(inst)[n->blend2d.param_x].f : 0.0f,
                    (n->blend2d.param_y < g->param_count) ? inst_params_c(inst)[n->blend2d.param_y].f : 0.0f,
                }}};
                YANIM_BLEND_WEIGHT ws[YANIM_BLEND2D_MAX_ACTIVE];
                u32 wc = 0U;
                yanim_blend2d_weights(pts, sc, p, n->blend2d.mode, ws, &wc);

                const u32 cur_base = g->blend1d_sample_count + n->blend2d.sample_offset;
                const YANIM_BLEND2D_SAMPLE* ls = &g->blend2d_samples[n->blend2d.sample_offset + ws[0].index];
                const ANIMATION_CLIP* lclip = ls->child_node == YANIM_NODE_NONE ? bound_clip_get(b, skel, ls->clip_slot) : 0;
                YANIM_ROOT_DELTA leader_r = yanim_root_delta_identity();
                if (lclip && dt > 0.0f) {
                    const f32 t_from = sample_times[cur_base + ws[0].index];
                    const f32 dt_s = dt * ls->speed;
                    ANIMATION_LAYER layer = {.clip = 0, .time = t_from, .loop = true};
                    animation_layer_advance(&layer, lclip, dt_s, on_event, event_user_data);
                    sample_times[cur_base + ws[0].index] = layer.time;
                    if (has_rm) yanim_clip_root_delta(skel, lclip, b->root_joint, b->root_motion_mode, t_from, layer.time, dt_s, true, &leader_r);
                }
                const f32 leader_time = sample_times[cur_base + ws[0].index];
                const yname* markers = n->marker_count ? (g->markers + n->marker_offset) : 0;

                b8 first = true;
                f32 acc_w = 0.0f;
                for (u32 i = 0; i < wc; ++i) {
                    const u32 si = ws[i].index;
                    const f32 wi = ws[i].weight;
                    const YANIM_BLEND2D_SAMPLE* s = &g->blend2d_samples[n->blend2d.sample_offset + si];
                    YANIM_ROOT_DELTA sr = yanim_root_delta_identity();
                    JOINT_POSE* sp = skip_pose ? 0 : (first ? dst : tmp0);
                    if (s->child_node < g->node_count) {
                        const u16 cr = g->nodes[s->child_node].pose_reg;
                        sr = root_regs[cr];
                        if (!skip_pose) memcpy(sp, reg_ptrs_stack[cr], sizeof(JOINT_POSE) * jc);
                    } else {
                        const ANIMATION_CLIP* c = bound_clip_get(b, skel, s->clip_slot);
                        if (c) {
                            if (i == 0U) {
                                sr = leader_r;
                            } else if (lclip) {
                                const f32 t_from = sample_times[cur_base + si];
                                const f32 synced = yanim_sync_time_from_leader(lclip, leader_time, c, markers, n->marker_count);
                                f32 adv = synced - t_from;
                                if (adv < 0.0f && c->duration > 0.0f) adv += c->duration;
                                sample_times[cur_base + si] = synced;
                                if (has_rm) yanim_clip_root_delta(skel, c, b->root_joint, b->root_motion_mode, t_from, synced, adv, true, &sr);
                            } else if (dt > 0.0f) {
                                const f32 t_from = sample_times[cur_base + si];
                                const f32 dt_s = dt * s->speed;
                                ANIMATION_LAYER layer = {.clip = 0, .time = t_from, .loop = true};
                                animation_layer_advance(&layer, c, dt_s, n->event_policy == YANIM_EVENT_ALL ? on_event : 0, event_user_data);
                                sample_times[cur_base + si] = layer.time;
                                if (has_rm) yanim_clip_root_delta(skel, c, b->root_joint, b->root_motion_mode, t_from, layer.time, dt_s, true, &sr);
                            }
                            if (!skip_pose) {
                                animation_clip_sample(skel, c, sample_times[cur_base + si], sp);
                                if (has_rm) yanim_pose_strip_root(skel, b->root_joint, b->root_motion_mode, sp);
                            }
                        } else if (!skip_pose) {
                            animation_pose_rest(skel, sp);
                        }
                    }
                    if (first) {
                        *dst_r = sr;
                        acc_w = wi;
                        first = false;
                    } else {
                        acc_w += wi;
                        const f32 bw = wi / acc_w;
                        *dst_r = yanim_root_delta_blend(dst_r, &sr, bw);
                        if (!skip_pose) yanim_pose_blend_masked(jc, dst, sp, bw, 0, dst);
                    }
                }
                break;
            }
            case YANIM_NODE_STATE_MACHINE: {
                YANIM_SM_STATE_RT* sm = &inst_sm_states(inst)[n->runtime_index];
                const YANIM_SM_STATE* cur_st = &g->states[n->sm.state_offset + sm->active_state];
                if (cur_st->node < g->node_count) {
                    const u16 cr = g->nodes[cur_st->node].pose_reg;
                    *dst_r = root_regs[cr];
                } else {
                    *dst_r = sm_cur_roots[n->runtime_index];
                }
                if (!skip_pose) {
                    eval_node_sm_state(g, b, skel, cur_st, sm->state_time, reg_ptrs_stack, dst);
                    if (has_rm && cur_st->node == YANIM_NODE_NONE) yanim_pose_strip_root(skel, b->root_joint, b->root_motion_mode, dst);
                }

                if (sm->in_transition && sm->trans_duration > 1e-5f) {
                    const f32 u = clamp_f32(sm->trans_elapsed / sm->trans_duration, 0.0f, 1.0f);
                    if (sm->trans_blend == YANIM_TRANSITION_DEAD_BLEND) {
                        if (has_rm && dt > 0.0f) {
                            const f32 decay = expf(-4.6f * u);
                            const YANIM_ROOT_DELTA prev_extrap = {
                                .translation = Vector3_multiply_scalar(sm->dead_root_vel, dt * decay),
                                .rotation = rotvec_to_quat(Vector3_multiply_scalar(sm->dead_root_ang_vel, dt * decay)),
                                .weight = 1.0f,
                            };
                            *dst_r = yanim_root_delta_blend(&prev_extrap, dst_r, u);
                        }
                        if (!skip_pose) yanim_dead_blend_apply(jc, inst_sm_dead(inst, n->runtime_index), sm->trans_elapsed, sm->trans_duration, dst, dst);
                    } else if (sm->prev_state < n->sm.state_count) {
                        const YANIM_SM_STATE* prev_st = &g->states[n->sm.state_offset + sm->prev_state];
                        const YANIM_ROOT_DELTA prev_r = (prev_st->node < g->node_count) ? root_regs[g->nodes[prev_st->node].pose_reg] : sm_prev_roots[n->runtime_index];
                        *dst_r = yanim_root_delta_blend(&prev_r, dst_r, u);
                        if (!skip_pose) {
                            eval_node_sm_state(g, b, skel, prev_st, sm->prev_time, reg_ptrs_stack, tmp0);
                            if (has_rm && prev_st->node == YANIM_NODE_NONE) yanim_pose_strip_root(skel, b->root_joint, b->root_motion_mode, tmp0);
                            yanim_pose_blend_masked(jc, tmp0, dst, u, 0, dst);
                        }
                    }
                }
                if (dt > 0.0f || !sm->has_last_pose) {
                    sm->last_root_delta = *dst_r;
                    sm->last_dt = dt;
                    if (!skip_pose) {
                        if (sm->has_last_pose) {
                            memcpy(inst_sm_prev(inst, n->runtime_index), inst_sm_last(inst, n->runtime_index), sizeof(JOINT_POSE) * jc);
                            sm->has_prev_pose = true;
                        }
                        memcpy(inst_sm_last(inst, n->runtime_index), dst, sizeof(JOINT_POSE) * jc);
                        sm->has_last_pose = true;
                    }
                }
                break;
            }
            case YANIM_NODE_LAYERED: {
                const u16 br = n->layered.base_node < g->node_count ? g->nodes[n->layered.base_node].pose_reg : YANIM_NODE_NONE;
                if (br != YANIM_NODE_NONE) *dst_r = root_regs[br];
                if (!skip_pose) {
                    const JOINT_POSE* base = br != YANIM_NODE_NONE ? reg_ptrs_stack[br] : 0;
                    if (base) {
                        if (dst != base) memcpy(dst, base, sizeof(JOINT_POSE) * jc);
                    } else {
                        animation_pose_rest(skel, dst);
                    }
                }
                const f32 w = node_weight_eval(g, inst, n->layered.weight, n->layered.weight_param);
                const YANIM_BONE_MASK* mask = bound_mask_get(b, n->layered.mask_index);
                if (w > 1e-5f && n->layered.overlay_node < g->node_count && (!mask || mask->active_count > 0U)) {
                    const u16 ovr = g->nodes[n->layered.overlay_node].pose_reg;
                    if (has_rm && n->layered.additive_space == YANIM_ADDITIVE_NONE) {
                        const f32 rw = w * mask_root_weight(mask, b->root_joint);
                        if (rw > 1e-5f) *dst_r = yanim_root_delta_blend(dst_r, &root_regs[ovr], rw);
                    }
                    if (!skip_pose) {
                        const JOINT_POSE* overlay = reg_ptrs_stack[ovr];
                        if (n->layered.additive_space != YANIM_ADDITIVE_NONE) {
                            animation_pose_rest(skel, tmp0);
                            yanim_pose_apply_additive(skel, dst, overlay, tmp0, w, n->layered.additive_space, mask, dst);
                        } else {
                            yanim_pose_blend_masked(jc, dst, overlay, w, mask, dst);
                        }
                    }
                }
                break;
            }
            case YANIM_NODE_ADDITIVE: {
                const u16 br = n->additive.base_node < g->node_count ? g->nodes[n->additive.base_node].pose_reg : YANIM_NODE_NONE;
                if (br != YANIM_NODE_NONE) *dst_r = root_regs[br];
                if (!skip_pose) {
                    const JOINT_POSE* base = br != YANIM_NODE_NONE ? reg_ptrs_stack[br] : 0;
                    if (base) {
                        if (dst != base) memcpy(dst, base, sizeof(JOINT_POSE) * jc);
                    } else {
                        animation_pose_rest(skel, dst);
                    }
                    const f32 w = node_weight_eval(g, inst, n->additive.weight, n->additive.weight_param);
                    const YANIM_BONE_MASK* mask = bound_mask_get(b, n->additive.mask_index);
                    if (w > 1e-5f && n->additive.additive_node < g->node_count && (!mask || mask->active_count > 0U)) {
                        const JOINT_POSE* add_p = reg_ptrs_stack[g->nodes[n->additive.additive_node].pose_reg];
                        const ANIMATION_CLIP* ref_clip = bound_clip_get(b, skel, n->additive.ref_clip_slot);
                        if (ref_clip) animation_clip_sample(skel, ref_clip, 0.0f, tmp0);
                        else animation_pose_rest(skel, tmp0);
                        yanim_pose_apply_additive(skel, dst, add_p, tmp0, w, n->additive.space, mask, dst);
                    }
                }
                break;
            }
            case YANIM_NODE_SLOT: {
                const YANIM_SLOT_RT* rt = &inst_slot_states_c(inst)[n->runtime_index];
                const YANIM_BONE_MASK* mask = bound_mask_get(b, n->slot.mask_index);
                const b8 opaque = rt->is_active && rt->weight >= 1.0f - 1e-5f && !mask && n->slot.additive_space == YANIM_ADDITIVE_NONE;
                if (!opaque) {
                    const u16 sr = n->slot.source_node < g->node_count ? g->nodes[n->slot.source_node].pose_reg : YANIM_NODE_NONE;
                    if (sr != YANIM_NODE_NONE) *dst_r = root_regs[sr];
                    if (!skip_pose) {
                        const JOINT_POSE* src = sr != YANIM_NODE_NONE ? reg_ptrs_stack[sr] : 0;
                        if (src) {
                            if (dst != src) memcpy(dst, src, sizeof(JOINT_POSE) * jc);
                        } else {
                            animation_pose_rest(skel, dst);
                        }
                    }
                }
                if (rt->is_active && rt->weight > 1e-5f && rt->clip_index >= 0 && (u32)rt->clip_index < skel->clip_count) {
                    if (has_rm && n->slot.additive_space == YANIM_ADDITIVE_NONE) {
                        const f32 rw = opaque ? 1.0f : (rt->weight * mask_root_weight(mask, b->root_joint));
                        if (rw > 1e-5f) *dst_r = yanim_root_delta_blend(dst_r, &slot_roots[n->runtime_index], rw);
                    }
                    if (!skip_pose) {
                        const ANIMATION_CLIP* clip = &skel->clips[rt->clip_index];
                        yanim_clip_sample_masked(skel, clip, rt->time, n->slot.additive_space == YANIM_ADDITIVE_MESH ? 0 : mask, tmp0);
                        if (has_rm) yanim_pose_strip_root(skel, b->root_joint, b->root_motion_mode, tmp0);
                        if (n->slot.additive_space != YANIM_ADDITIVE_NONE) {
                            if (n->slot.ref_pose == YANIM_REF_CLIP_START) animation_clip_sample(skel, clip, 0.0f, tmp1);
                            else animation_pose_rest(skel, tmp1);
                            yanim_pose_apply_additive(skel, dst, tmp0, tmp1, rt->weight, n->slot.additive_space, mask, dst);
                        } else {
                            yanim_pose_blend_masked(jc, dst, tmp0, rt->weight, mask, dst);
                        }
                    }
                }
                break;
            }
        }
    }

    const u16 out_reg = g->nodes[g->output_node].pose_reg;
    if (out_root_delta) *out_root_delta = root_regs[out_reg];

    if (!skip_pose) {
        JOINT_POSE* final_pose = reg_ptrs_stack[out_reg];
        if (out_pose && out_pose != final_pose) memcpy(out_pose, final_pose, sizeof(JOINT_POSE) * jc);
        if (out_joint_matrices || out_skin_matrices) {
            animation_pose_matrices(skel, final_pose, joint_mats, out_skin_matrices);
        }
        if (scope.arena) scratch_arena_end(scope);
    }
}

void yanim_graph_evaluate_ex(
    const YANIM_GRAPH* g,
    const YANIM_BINDING* b,
    const SKELETON* skel,
    YANIM_INSTANCE* inst,
    f32 dt,
    JOINT_POSE* out_pose,
    Matrice4* out_joint_matrices,
    Matrice4* out_skin_matrices,
    YANIM_ROOT_DELTA* out_root_delta,
    PFN_ANIMATION_EVENT on_event,
    void* event_user_data) {
    graph_eval_internal(g, b, skel, inst, dt, false, out_pose, out_joint_matrices, out_skin_matrices, out_root_delta, on_event, event_user_data);
}

void yanim_graph_evaluate(
    const YANIM_GRAPH* g,
    const YANIM_BINDING* b,
    const SKELETON* skel,
    YANIM_INSTANCE* inst,
    f32 dt,
    JOINT_POSE* out_pose,
    Matrice4* out_joint_matrices,
    Matrice4* out_skin_matrices,
    PFN_ANIMATION_EVENT on_event,
    void* event_user_data) {
    graph_eval_internal(g, b, skel, inst, dt, false, out_pose, out_joint_matrices, out_skin_matrices, 0, on_event, event_user_data);
}

void yanim_graph_advance_no_pose(
    const YANIM_GRAPH* g,
    const YANIM_BINDING* b,
    const SKELETON* skel,
    YANIM_INSTANCE* inst,
    f32 dt,
    YANIM_ROOT_DELTA* out_root_delta,
    PFN_ANIMATION_EVENT on_event,
    void* event_user_data) {
    graph_eval_internal(g, b, skel, inst, dt, true, 0, 0, 0, out_root_delta, on_event, event_user_data);
}

static void batch_event_capture(const ANIMATION_EVENT* ev, void* user_data) {
    YANIM_GRAPH_BATCH_ITEM* item = (YANIM_GRAPH_BATCH_ITEM*)user_data;
    if (item->event_count < YANIM_BATCH_EVENTS_MAX) {
        item->events[item->event_count++] = *ev;
    }
}

typedef struct YANIM_GRAPH_BATCH_CTX {
    YANIM_GRAPH_BATCH_ITEM* items;
    f32 dt;
} YANIM_GRAPH_BATCH_CTX;

static void batch_range(u32 start, u32 end, void* ctx_ptr, u32 worker_index) {
    (void)worker_index;
    YANIM_GRAPH_BATCH_CTX* ctx = (YANIM_GRAPH_BATCH_CTX*)ctx_ptr;
    for (u32 i = start; i < end; ++i) {
        YANIM_GRAPH_BATCH_ITEM* item = &ctx->items[i];
        item->event_count = 0U;
        item->out_root_delta = yanim_root_delta_identity();
        if (!item->graph || !item->binding || !item->skeleton || !item->instance) {
            item->evaluated = false;
            continue;
        }
        const f32 item_dt = item->use_item_dt ? item->dt : ctx->dt;
        graph_eval_internal(
            item->graph, item->binding, item->skeleton, item->instance,
            item_dt, item->skip_pose, item->out_pose, item->out_joint_matrices, item->out_skin_matrices,
            &item->out_root_delta, batch_event_capture, item);
        item->evaluated = true;
    }
}

void yanim_graph_batch_evaluate(YANIM_GRAPH_BATCH_ITEM* items, u32 count, f32 dt, u32 grain, u32 owner_tag) {
    if (!items || !count) return;
    YANIM_GRAPH_BATCH_CTX ctx = {.items = items, .dt = dt};
    job_parallel_for(count, grain ? grain : ANIMATION_BATCH_DEFAULT_GRAIN, batch_range, &ctx, owner_tag ? owner_tag : ANIMATION_JOB_OWNER_TAG);
}
//END Evaluation
