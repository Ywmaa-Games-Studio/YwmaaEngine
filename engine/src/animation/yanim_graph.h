#pragma once

// Composable, flat-compiled, zero-allocation skeletal animation graph (YANIM_GRAPH).
//
// Features:
// - Composable Pose DAG (Clip, Blend1D, Blend2D Gradient-Band, StateMachine, Layered, Additive, Slot)
//   compiled via Kahn topological sort into a flat post-order evaluation array with pose register reuse.
// - Dead Blending (inertialization) by default on transitions + optional classic crossfade per transition.
// - Sync Groups reusing clip events (ANIMATION_EVENT.name) as sync markers with normalized-phase fallback.
// - Feathered bone masks compiled to active-joint bitsets that skip zero-weight joints.
// - Local-space and mesh-space additive blending (aim offsets).
// - Named One-Shot / Montage slots.
// - Skeleton-independent assets with dynamic clip override sets (YANIM_BINDING).
// - Flat, zero-pointer, relocatable YANIM_INSTANCE suitable for memcpy snapshots & rollback.

#include "animation/yanim_blend.h"
#include "animation/yanim_root_motion.h"
#include "core/uuid.h"
#include "core/yname.h"
#include "defines.h"
#include "systems/animation_system.h"

#define YANIM_MAX_PARAMS 64U
#define YANIM_MAX_NODES 128U
#define YANIM_MAX_STATES 64U
#define YANIM_MAX_TRANSITIONS_PER_TICK 4U
#define YANIM_PARAM_INVALID 0xFFFFU
#define YANIM_NODE_NONE 0xFFFFU
#define YANIM_STATE_ANY 0xFFFFU
#define YANIM_STATE_NONE 0xFFFFU
#define YANIM_SLOT_NONE 0xFFFFU
#define YANIM_BATCH_EVENTS_MAX 8U

typedef u16 YANIM_PARAM_ID;

typedef enum E_YANIM_PARAM_TYPE {
    YANIM_PARAM_FLOAT = 0,
    YANIM_PARAM_BOOL = 1,
    YANIM_PARAM_INT = 2,
    YANIM_PARAM_TRIGGER = 3,
} E_YANIM_PARAM_TYPE;

typedef enum E_YANIM_NODE_TYPE {
    YANIM_NODE_CLIP = 0,
    YANIM_NODE_BLEND_1D = 1,
    YANIM_NODE_BLEND_2D = 2,
    YANIM_NODE_STATE_MACHINE = 3,
    YANIM_NODE_LAYERED = 4,
    YANIM_NODE_ADDITIVE = 5,
    YANIM_NODE_SLOT = 6,
} E_YANIM_NODE_TYPE;

typedef enum E_YANIM_TRANSITION_BLEND {
    YANIM_TRANSITION_DEAD_BLEND = 0,
    YANIM_TRANSITION_CROSSFADE = 1,
} E_YANIM_TRANSITION_BLEND;

typedef enum E_YANIM_COMPARE_OP {
    YANIM_CMP_EQ = 0,
    YANIM_CMP_NEQ = 1,
    YANIM_CMP_GT = 2,
    YANIM_CMP_GTE = 3,
    YANIM_CMP_LT = 4,
    YANIM_CMP_LTE = 5,
    YANIM_CMP_IS_TRUE = 6,
    YANIM_CMP_IS_FALSE = 7,
    YANIM_CMP_TRIGGERED = 8,
} E_YANIM_COMPARE_OP;

typedef enum E_YANIM_EVENT_POLICY {
    YANIM_EVENT_LEADER = 0,
    YANIM_EVENT_ALL = 1,
} E_YANIM_EVENT_POLICY;

typedef enum E_YANIM_REF_POSE {
    YANIM_REF_REST = 0,
    YANIM_REF_CLIP_START = 1,
} E_YANIM_REF_POSE;

typedef union YANIM_PARAM_VALUE {
    f32 f;
    i32 i;
    b8 b;
} YANIM_PARAM_VALUE;

typedef struct YANIM_PARAM_DESC {
    yname name;
    E_YANIM_PARAM_TYPE type;
    YANIM_PARAM_VALUE default_value;
    f32 min;
    f32 max;
} YANIM_PARAM_DESC;

typedef struct YANIM_CONDITION {
    u16 param;
    E_YANIM_COMPARE_OP op;
    YANIM_PARAM_VALUE value;
} YANIM_CONDITION;

typedef struct YANIM_BLEND1D_SAMPLE {
    f32 x;
    yname clip;
    u16 child_node;  // YANIM_NODE_NONE if using clip
    f32 speed;       // 0 defaults to 1.0f
    u16 clip_slot;   // index into graph clip_names[] (filled by compile)
} YANIM_BLEND1D_SAMPLE;

typedef struct YANIM_BLEND2D_SAMPLE {
    Vector2 pos;
    yname clip;
    u16 child_node;  // YANIM_NODE_NONE if using clip
    f32 speed;       // 0 defaults to 1.0f
    u16 clip_slot;   // index into graph clip_names[] (filled by compile)
} YANIM_BLEND2D_SAMPLE;

typedef struct YANIM_SM_STATE {
    yname name;
    u16 node;        // YANIM_NODE_NONE if direct clip
    yname clip;
    f32 speed;       // 0 defaults to 1.0f
    b8 loop;
    yname sync_group;
    u16 clip_slot;   // index into graph clip_names[] (filled by compile)
    E_YANIM_DISTANCE_MATCH_MODE distance_mode;
    u16 distance_param;  // YANIM_PARAM_INVALID if none
    f32 min_rate;        // 0 = unclamped
    f32 max_rate;        // 0 = unclamped
} YANIM_SM_STATE;

typedef struct YANIM_SM_TRANSITION {
    u16 from_state;  // or YANIM_STATE_ANY
    u16 to_state;
    f32 duration;
    E_YANIM_TRANSITION_BLEND blend_mode;
    i16 priority;
    b8 has_exit_time;
    f32 exit_time;   // normalized [0, 1] of active state
    b8 sync_phase;
    b8 can_transition_to_self;
    u32 cond_offset;
    u32 cond_count;
} YANIM_SM_TRANSITION;

typedef struct YANIM_NODE {
    yname name;
    E_YANIM_NODE_TYPE type;
    u16 pose_reg;         // assigned by compile
    u16 runtime_index;    // index into SM/slot/clip state array (assigned by compile)
    u16 clip_slot;        // direct clip slot (assigned by compile)
    u8 event_policy;      // E_YANIM_EVENT_POLICY
    yname sync_group;
    u32 marker_offset;
    u32 marker_count;
    union {
        struct {
            yname clip;
            f32 speed;
            u16 speed_param;
            b8 loop;
            E_YANIM_DISTANCE_MATCH_MODE distance_mode;
            u16 distance_param;
            f32 min_rate;
            f32 max_rate;
        } clip;
        struct {
            u16 param;
            u32 sample_offset;
            u32 sample_count;
        } blend1d;
        struct {
            u16 param_x;
            u16 param_y;
            E_YANIM_BLEND2D_MODE mode;
            u32 sample_offset;
            u32 sample_count;
        } blend2d;
        struct {
            u32 state_offset;
            u32 state_count;
            u32 trans_offset;
            u32 trans_count;
            u16 entry_state;
        } sm;
        struct {
            u16 base_node;
            u16 overlay_node;
            u16 mask_index;
            f32 weight;
            u16 weight_param;
            E_YANIM_ADDITIVE_SPACE additive_space;
            E_YANIM_REF_POSE ref_pose;
        } layered;
        struct {
            u16 base_node;
            u16 additive_node;
            yname ref_clip;
            E_YANIM_ADDITIVE_SPACE space;
            f32 weight;
            u16 weight_param;
            u16 mask_index;
            u16 ref_clip_slot;
        } additive;
        struct {
            yname slot_name;
            u16 source_node;
            u16 mask_index;
            f32 default_blend_in;
            f32 default_blend_out;
            E_YANIM_ADDITIVE_SPACE additive_space;
            E_YANIM_REF_POSE ref_pose;
        } slot;
    };
} YANIM_NODE;

/** @brief Compiled read-only animation graph asset. */
typedef struct YANIM_GRAPH {
    ASSET_ID id;
    u64 revision;
    u16 output_node;
    b8 is_compiled;

    E_YANIM_ROOT_MOTION_MODE root_motion_mode;
    yname root_joint;

    YANIM_PARAM_DESC* params;
    u32 param_count;

    YANIM_MASK_DEF* masks;
    u32 mask_count;
    YANIM_MASK_RULE* mask_rules;
    u32 mask_rule_count;

    YANIM_NODE* nodes;
    u32 node_count;
    u16* eval_order;
    u32 eval_count;
    u16 max_pose_regs;

    YANIM_BLEND1D_SAMPLE* blend1d_samples;
    u32 blend1d_sample_count;
    YANIM_BLEND2D_SAMPLE* blend2d_samples;
    u32 blend2d_sample_count;

    YANIM_SM_STATE* states;
    u32 state_count;
    YANIM_SM_TRANSITION* transitions;
    u32 transition_count;
    YANIM_CONDITION* conditions;
    u32 condition_count;

    yname* markers;
    u32 marker_count;

    // Deduplicated clip names referenced by the graph (including ref_clips).
    yname* clip_names;
    u32 clip_count;

    // Runtime instance layout counts.
    u32 sm_count;
    u32 slot_count;
} YANIM_GRAPH;

/** @brief Dynamic clip remap entry: replaces every occurrence of `clip` with `replacement`. */
typedef struct YANIM_CLIP_OVERRIDE {
    yname clip;
    yname replacement;
} YANIM_CLIP_OVERRIDE;

/** @brief Skeleton-specific binding of a YANIM_GRAPH (clip indices + compiled active-joint bone masks). */
typedef struct YANIM_BINDING {
    u64 graph_revision;
    u32 joint_count;
    u32 clip_count;
    i32* clip_indices;        // graph->clip_count resolved skeleton clip indices (-1 if missing)
    u32 mask_count;
    YANIM_BONE_MASK* masks;   // graph->mask_count compiled masks
    f32* mask_weights;        // flat storage: mask_count * joint_count
    u64* mask_bits;           // flat storage: mask_count * yanim_mask_word_count(joint_count)
    u32 root_joint;
    E_YANIM_ROOT_MOTION_MODE root_motion_mode;
    YANIM_ROOT_TRAJECTORY* trajectories;  // graph->clip_count precomputed root trajectories (NULL if unused)
    void* traj_storage;                   // single flat block backing all trajectory arrays
} YANIM_BINDING;

/** @brief Flat, zero-pointer, relocatable runtime state of one animated character. */
typedef struct YANIM_INSTANCE {
    u32 total_bytes;
    u32 joint_count;
    u32 param_count;
    u32 node_count;
    u32 sm_count;
    u32 slot_count;
    u32 sample_cursor_count;
    u32 params_offset;
    u32 node_times_offset;
    u32 sample_times_offset;
    u32 sm_states_offset;
    u32 slot_states_offset;
    u32 dead_blend_offset;     // sm_count * joint_count * sizeof(YANIM_DEAD_BLEND_JOINT)
    u32 sm_last_pose_offset;   // sm_count * joint_count * sizeof(JOINT_POSE)
    u32 sm_prev_pose_offset;   // sm_count * joint_count * sizeof(JOINT_POSE)
    u32 slot_dead_offset;      // slot_count * joint_count * sizeof(YANIM_DEAD_BLEND_JOINT)
    u64 graph_revision;
    u32 pad;
} YANIM_INSTANCE;

/** @brief Builder used to construct a YANIM_GRAPH procedurally or from .y_anim_graph. */
typedef struct YANIM_GRAPH_BUILDER YANIM_GRAPH_BUILDER;

YAPI YANIM_GRAPH_BUILDER* yanim_graph_builder_create(ASSET_ID id);
YAPI void yanim_graph_builder_destroy(YANIM_GRAPH_BUILDER* builder);

YAPI YANIM_PARAM_ID yanim_graph_builder_param_add(YANIM_GRAPH_BUILDER* builder, const char* name, E_YANIM_PARAM_TYPE type, YANIM_PARAM_VALUE default_value, f32 min, f32 max);
YAPI u16 yanim_graph_builder_mask_add(YANIM_GRAPH_BUILDER* builder, const char* name, const YANIM_MASK_RULE* rules, u32 rule_count);

YAPI u16 yanim_graph_builder_node_clip(YANIM_GRAPH_BUILDER* builder, const char* name, const char* clip, b8 loop, f32 speed, const char* speed_param, const char* sync_group, E_YANIM_EVENT_POLICY events);
YAPI u16 yanim_graph_builder_node_blend1d(YANIM_GRAPH_BUILDER* builder, const char* name, const char* param, const YANIM_BLEND1D_SAMPLE* samples, u32 sample_count, const char* sync_group, const yname* markers, u32 marker_count, E_YANIM_EVENT_POLICY events);
YAPI u16 yanim_graph_builder_node_blend2d(YANIM_GRAPH_BUILDER* builder, const char* name, const char* param_x, const char* param_y, E_YANIM_BLEND2D_MODE mode, const YANIM_BLEND2D_SAMPLE* samples, u32 sample_count, const char* sync_group, const yname* markers, u32 marker_count, E_YANIM_EVENT_POLICY events);
YAPI u16 yanim_graph_builder_node_state_machine(YANIM_GRAPH_BUILDER* builder, const char* name, const char* entry_state);
YAPI u16 yanim_graph_builder_sm_state_add(YANIM_GRAPH_BUILDER* builder, u16 sm_node, const char* state_name, u16 child_node, const char* clip, b8 loop, f32 speed, const char* sync_group);
YAPI b8 yanim_graph_builder_sm_transition_add(YANIM_GRAPH_BUILDER* builder, u16 sm_node, const char* from_state, const char* to_state, f32 duration, E_YANIM_TRANSITION_BLEND blend_mode, i16 priority, b8 has_exit_time, f32 exit_time, b8 sync_phase, b8 can_transition_to_self, const YANIM_CONDITION* conditions, u32 condition_count);
YAPI u16 yanim_graph_builder_node_layered(YANIM_GRAPH_BUILDER* builder, const char* name, u16 base_node, u16 overlay_node, const char* mask_name, f32 weight, const char* weight_param, E_YANIM_ADDITIVE_SPACE additive_space, E_YANIM_REF_POSE ref_pose);
YAPI u16 yanim_graph_builder_node_additive(YANIM_GRAPH_BUILDER* builder, const char* name, u16 base_node, u16 additive_node, const char* ref_clip, E_YANIM_ADDITIVE_SPACE space, f32 weight, const char* weight_param, const char* mask_name);
YAPI u16 yanim_graph_builder_node_slot(YANIM_GRAPH_BUILDER* builder, const char* name, const char* slot_name, u16 source_node, const char* mask_name, f32 default_blend_in, f32 default_blend_out, E_YANIM_ADDITIVE_SPACE additive_space, E_YANIM_REF_POSE ref_pose);

YAPI void yanim_graph_builder_output_set(YANIM_GRAPH_BUILDER* builder, u16 output_node);
YAPI void yanim_graph_builder_root_motion_set(YANIM_GRAPH_BUILDER* builder, E_YANIM_ROOT_MOTION_MODE mode, const char* root_joint);
YAPI b8 yanim_graph_builder_clip_distance_match_set(YANIM_GRAPH_BUILDER* builder, u16 clip_node, E_YANIM_DISTANCE_MATCH_MODE mode, const char* param, f32 min_rate, f32 max_rate);
YAPI b8 yanim_graph_builder_sm_state_distance_match_set(YANIM_GRAPH_BUILDER* builder, u16 sm_node, const char* state_name, E_YANIM_DISTANCE_MATCH_MODE mode, const char* param, f32 min_rate, f32 max_rate);
YAPI YANIM_GRAPH* yanim_graph_compile(YANIM_GRAPH_BUILDER* builder);
YAPI void yanim_graph_destroy(YANIM_GRAPH* graph);

// Canonical ytext (.y_anim_graph) codec.
YAPI YANIM_GRAPH* yanim_graph_parse(const char* text, u64 length, const char* source_name);
YAPI YANIM_GRAPH* yanim_graph_load(const char* path);
YAPI char* yanim_graph_write(const YANIM_GRAPH* graph, u64* out_length);

// Queries.
YAPI YANIM_PARAM_ID yanim_graph_param_find(const YANIM_GRAPH* graph, yname name);
YAPI u16 yanim_graph_node_find(const YANIM_GRAPH* graph, yname name);
YAPI u16 yanim_graph_mask_find(const YANIM_GRAPH* graph, yname name);
YAPI u16 yanim_graph_slot_find(const YANIM_GRAPH* graph, yname slot_name);

// Skeleton binding & dynamic clip overrides.
YAPI YANIM_BINDING* yanim_binding_create(const YANIM_GRAPH* graph, const SKELETON* skeleton, const YANIM_CLIP_OVERRIDE* overrides, u32 override_count);
YAPI YANIM_BINDING* yanim_binding_create_ex(const YANIM_GRAPH* graph, const SKELETON* skeleton, const YANIM_CLIP_OVERRIDE* overrides, u32 override_count, E_YANIM_ROOT_MOTION_MODE root_motion_mode, yname root_joint);
YAPI void yanim_binding_rebind(YANIM_BINDING* binding, const YANIM_GRAPH* graph, const SKELETON* skeleton, const YANIM_CLIP_OVERRIDE* overrides, u32 override_count);
YAPI void yanim_binding_rebind_ex(YANIM_BINDING* binding, const YANIM_GRAPH* graph, const SKELETON* skeleton, const YANIM_CLIP_OVERRIDE* overrides, u32 override_count, E_YANIM_ROOT_MOTION_MODE root_motion_mode, yname root_joint);
YAPI void yanim_binding_destroy(YANIM_BINDING* binding);

// Flat relocatable instance lifecycle.
YAPI u32 yanim_instance_size_get(const YANIM_GRAPH* graph, u32 joint_count);
YAPI void yanim_instance_init(YANIM_INSTANCE* out_instance, const YANIM_GRAPH* graph, u32 joint_count);
YAPI YANIM_INSTANCE* yanim_instance_create(const YANIM_GRAPH* graph, u32 joint_count);
YAPI void yanim_instance_destroy(YANIM_INSTANCE* instance);
YAPI void yanim_instance_copy_params_by_name(YANIM_INSTANCE* dst, const YANIM_GRAPH* dst_graph, const YANIM_INSTANCE* src, const YANIM_GRAPH* src_graph);
YAPI void yanim_instance_snapshot_copy(void* dst, const YANIM_INSTANCE* src);
YAPI u64 yanim_instance_hash(const YANIM_INSTANCE* instance);

// Parameter setters/getters.
YAPI b8 yanim_instance_float_set_id(YANIM_INSTANCE* inst, const YANIM_GRAPH* graph, YANIM_PARAM_ID id, f32 value);
YAPI b8 yanim_instance_bool_set_id(YANIM_INSTANCE* inst, const YANIM_GRAPH* graph, YANIM_PARAM_ID id, b8 value);
YAPI b8 yanim_instance_int_set_id(YANIM_INSTANCE* inst, const YANIM_GRAPH* graph, YANIM_PARAM_ID id, i32 value);
YAPI b8 yanim_instance_trigger_set_id(YANIM_INSTANCE* inst, const YANIM_GRAPH* graph, YANIM_PARAM_ID id);
YAPI b8 yanim_instance_trigger_reset_id(YANIM_INSTANCE* inst, const YANIM_GRAPH* graph, YANIM_PARAM_ID id);

YAPI f32 yanim_instance_float_get_id(const YANIM_INSTANCE* inst, const YANIM_GRAPH* graph, YANIM_PARAM_ID id);
YAPI b8 yanim_instance_bool_get_id(const YANIM_INSTANCE* inst, const YANIM_GRAPH* graph, YANIM_PARAM_ID id);
YAPI i32 yanim_instance_int_get_id(const YANIM_INSTANCE* inst, const YANIM_GRAPH* graph, YANIM_PARAM_ID id);

YAPI b8 yanim_instance_float_set(YANIM_INSTANCE* inst, const YANIM_GRAPH* graph, yname name, f32 value);
YAPI b8 yanim_instance_bool_set(YANIM_INSTANCE* inst, const YANIM_GRAPH* graph, yname name, b8 value);
YAPI b8 yanim_instance_int_set(YANIM_INSTANCE* inst, const YANIM_GRAPH* graph, yname name, i32 value);
YAPI b8 yanim_instance_trigger_set(YANIM_INSTANCE* inst, const YANIM_GRAPH* graph, yname name);

// Named one-shot / montage slots.
YAPI b8 yanim_instance_slot_play(YANIM_INSTANCE* inst, const YANIM_GRAPH* graph, const SKELETON* skeleton, yname slot_name, const char* clip_name, f32 blend_in, f32 blend_out, f32 speed);
YAPI b8 yanim_instance_slot_stop(YANIM_INSTANCE* inst, const YANIM_GRAPH* graph, yname slot_name, f32 blend_out);
YAPI b8 yanim_instance_slot_is_playing(const YANIM_INSTANCE* inst, const YANIM_GRAPH* graph, yname slot_name);

// Active state query (YNAME_NONE if machine not found).
YAPI yname yanim_instance_sm_state_get(const YANIM_INSTANCE* inst, const YANIM_GRAPH* graph, yname machine_name);

// Evaluation (zero steady-state heap allocations).
YAPI void yanim_graph_evaluate(
    const YANIM_GRAPH* graph,
    const YANIM_BINDING* binding,
    const SKELETON* skeleton,
    YANIM_INSTANCE* instance,
    f32 delta_seconds,
    JOINT_POSE* out_pose,
    Matrice4* out_joint_matrices,
    Matrice4* out_skin_matrices,
    PFN_ANIMATION_EVENT on_event,
    void* event_user_data);

YAPI void yanim_graph_evaluate_ex(
    const YANIM_GRAPH* graph,
    const YANIM_BINDING* binding,
    const SKELETON* skeleton,
    YANIM_INSTANCE* instance,
    f32 delta_seconds,
    JOINT_POSE* out_pose,
    Matrice4* out_joint_matrices,
    Matrice4* out_skin_matrices,
    YANIM_ROOT_DELTA* out_root_delta,
    PFN_ANIMATION_EVENT on_event,
    void* event_user_data);

/** @brief Off-screen CullPose tick: advances state machines, slots, clip timers, events, and root motion with zero bone sampling or matrix compute. */
YAPI void yanim_graph_advance_no_pose(
    const YANIM_GRAPH* graph,
    const YANIM_BINDING* binding,
    const SKELETON* skeleton,
    YANIM_INSTANCE* instance,
    f32 delta_seconds,
    YANIM_ROOT_DELTA* out_root_delta,
    PFN_ANIMATION_EVENT on_event,
    void* event_user_data);

typedef struct YANIM_GRAPH_BATCH_ITEM {
    const YANIM_GRAPH* graph;
    const YANIM_BINDING* binding;
    const SKELETON* skeleton;
    YANIM_INSTANCE* instance;
    f32 dt;                // Per-item delta time when use_item_dt is true; otherwise uses batch delta_seconds.
    b8 use_item_dt;
    b8 skip_pose;          // True: CullPose mode (advance SM/slots/events/root motion without bone sampling).
    JOINT_POSE* out_pose;
    Matrice4* out_joint_matrices;
    Matrice4* out_skin_matrices;
    YANIM_ROOT_DELTA out_root_delta;
    ANIMATION_EVENT events[YANIM_BATCH_EVENTS_MAX];
    u32 event_count;
    b8 evaluated;
} YANIM_GRAPH_BATCH_ITEM;

/** @brief Evaluates a batch of graph-driven characters in parallel on job_system v2's Frame-Compute pool. */
YAPI void yanim_graph_batch_evaluate(
    YANIM_GRAPH_BATCH_ITEM* items,
    u32 count,
    f32 delta_seconds,
    u32 grain,
    u32 owner_tag);
