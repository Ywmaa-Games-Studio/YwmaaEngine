#pragma once
// Editable in-memory document model for .y_anim_graph files used by panel_anim_graph.
// Serializes to/from canonical ytext matching yanim_graph_parse/yanim_graph_write, with
// optional editor_pos/output_pos layout hints (ignored by the runtime parser) and
// reference-safe mutation helpers.

#include <defines.h>
#include <animation/yanim_graph.h>
#include <core/uuid.h>
#include <math/math_types.h>

#define ANIM_DOC_NAME_MAX 64U
#define ANIM_DOC_MAX_PARAMS YANIM_MAX_PARAMS
#define ANIM_DOC_MAX_MASKS 32U
#define ANIM_DOC_MAX_MASK_RULES 32U
#define ANIM_DOC_MAX_NODES YANIM_MAX_NODES
#define ANIM_DOC_MAX_SAMPLES 32U
#define ANIM_DOC_MAX_MARKERS 16U
#define ANIM_DOC_MAX_STATES YANIM_MAX_STATES
#define ANIM_DOC_MAX_TRANSITIONS 128U
#define ANIM_DOC_MAX_CONDS 8U

typedef struct ANIM_DOC_PARAM {
    char name[ANIM_DOC_NAME_MAX];
    E_YANIM_PARAM_TYPE type;
    YANIM_PARAM_VALUE default_value;
    f32 min;
    f32 max;
} ANIM_DOC_PARAM;

typedef struct ANIM_DOC_MASK_RULE {
    char joint[ANIM_DOC_NAME_MAX];
    f32 weight;
    u8 fade_depth;
    b8 include_children;
} ANIM_DOC_MASK_RULE;

typedef struct ANIM_DOC_MASK {
    char name[ANIM_DOC_NAME_MAX];
    ANIM_DOC_MASK_RULE rules[ANIM_DOC_MAX_MASK_RULES];
    u32 rule_count;
} ANIM_DOC_MASK;

typedef struct ANIM_DOC_BLEND1D_SAMPLE {
    f32 x;
    char clip[ANIM_DOC_NAME_MAX];
    char node[ANIM_DOC_NAME_MAX];
    f32 speed;
} ANIM_DOC_BLEND1D_SAMPLE;

typedef struct ANIM_DOC_BLEND2D_SAMPLE {
    f32 x;
    f32 y;
    char clip[ANIM_DOC_NAME_MAX];
    char node[ANIM_DOC_NAME_MAX];
    f32 speed;
} ANIM_DOC_BLEND2D_SAMPLE;

typedef struct ANIM_DOC_STATE {
    char name[ANIM_DOC_NAME_MAX];
    char node[ANIM_DOC_NAME_MAX];
    char clip[ANIM_DOC_NAME_MAX];
    b8 loop;
    f32 speed;
    char sync_group[ANIM_DOC_NAME_MAX];
    E_YANIM_DISTANCE_MATCH_MODE distance_mode;
    char distance_param[ANIM_DOC_NAME_MAX];
    f32 min_rate;
    f32 max_rate;
    Vector2 pos;
    b8 has_pos;
    b8 selected;
} ANIM_DOC_STATE;

typedef struct ANIM_DOC_COND {
    char param[ANIM_DOC_NAME_MAX];
    E_YANIM_COMPARE_OP op;
    YANIM_PARAM_VALUE value;
} ANIM_DOC_COND;

typedef struct ANIM_DOC_TRANSITION {
    char from_state[ANIM_DOC_NAME_MAX];  // "*" for Any State
    char to_state[ANIM_DOC_NAME_MAX];
    f32 duration;
    E_YANIM_TRANSITION_BLEND blend_mode;
    i16 priority;
    b8 has_exit_time;
    f32 exit_time;
    b8 sync_phase;
    b8 can_transition_to_self;
    ANIM_DOC_COND conds[ANIM_DOC_MAX_CONDS];
    u32 cond_count;
} ANIM_DOC_TRANSITION;

typedef struct ANIM_DOC_NODE {
    char name[ANIM_DOC_NAME_MAX];
    E_YANIM_NODE_TYPE type;
    E_YANIM_EVENT_POLICY event_policy;
    char sync_group[ANIM_DOC_NAME_MAX];
    char markers[ANIM_DOC_MAX_MARKERS][ANIM_DOC_NAME_MAX];
    u32 marker_count;

    Vector2 pos;
    b8 has_pos;
    b8 collapsed;
    b8 selected;

    union {
        struct {
            char clip[ANIM_DOC_NAME_MAX];
            f32 speed;
            char speed_param[ANIM_DOC_NAME_MAX];
            b8 loop;
            E_YANIM_DISTANCE_MATCH_MODE distance_mode;
            char distance_param[ANIM_DOC_NAME_MAX];
            f32 min_rate;
            f32 max_rate;
        } clip;
        struct {
            char param[ANIM_DOC_NAME_MAX];
            ANIM_DOC_BLEND1D_SAMPLE samples[ANIM_DOC_MAX_SAMPLES];
            u32 sample_count;
        } blend1d;
        struct {
            char param_x[ANIM_DOC_NAME_MAX];
            char param_y[ANIM_DOC_NAME_MAX];
            E_YANIM_BLEND2D_MODE mode;
            ANIM_DOC_BLEND2D_SAMPLE samples[ANIM_DOC_MAX_SAMPLES];
            u32 sample_count;
        } blend2d;
        struct {
            char entry_state[ANIM_DOC_NAME_MAX];
            ANIM_DOC_STATE* states;            // heap array (ANIM_DOC_MAX_STATES) when allocated
            u32 state_count;
            ANIM_DOC_TRANSITION* transitions;  // heap array (ANIM_DOC_MAX_TRANSITIONS) when allocated
            u32 transition_count;
            Vector2 any_state_pos;
            b8 has_any_pos;
        } sm;
        struct {
            char base_node[ANIM_DOC_NAME_MAX];
            char overlay_node[ANIM_DOC_NAME_MAX];
            char mask[ANIM_DOC_NAME_MAX];
            f32 weight;
            char weight_param[ANIM_DOC_NAME_MAX];
            E_YANIM_ADDITIVE_SPACE additive_space;
            E_YANIM_REF_POSE ref_pose;
        } layered;
        struct {
            char base_node[ANIM_DOC_NAME_MAX];
            char additive_node[ANIM_DOC_NAME_MAX];
            char ref_clip[ANIM_DOC_NAME_MAX];
            E_YANIM_ADDITIVE_SPACE space;
            f32 weight;
            char weight_param[ANIM_DOC_NAME_MAX];
            char mask[ANIM_DOC_NAME_MAX];
        } additive;
        struct {
            char slot_name[ANIM_DOC_NAME_MAX];
            char source_node[ANIM_DOC_NAME_MAX];
            char mask[ANIM_DOC_NAME_MAX];
            f32 blend_in;
            f32 blend_out;
            E_YANIM_ADDITIVE_SPACE additive_space;
            E_YANIM_REF_POSE ref_pose;
        } slot;
    };
} ANIM_DOC_NODE;

#define ANIM_DOC_MAX_REROUTES 128

// A point that a wire goes through, only to keep the graph tidy. Those of one wire are in order.
typedef struct ANIM_DOC_REROUTE {
    char from[ANIM_DOC_NAME_MAX];
    char to[ANIM_DOC_NAME_MAX];  // empty: the output
    u32 to_socket;
    Vector2 pos;
    b8 selected;
} ANIM_DOC_REROUTE;

typedef struct ANIM_GRAPH_DOC {
    ASSET_ID id;
    char output_node[ANIM_DOC_NAME_MAX];
    E_YANIM_ROOT_MOTION_MODE root_motion_mode;
    char root_joint[ANIM_DOC_NAME_MAX];
    Vector2 output_pos;
    b8 has_output_pos;
    b8 output_selected;

    ANIM_DOC_PARAM params[ANIM_DOC_MAX_PARAMS];
    u32 param_count;

    ANIM_DOC_MASK masks[ANIM_DOC_MAX_MASKS];
    u32 mask_count;

    ANIM_DOC_NODE nodes[ANIM_DOC_MAX_NODES];
    u32 node_count;

    ANIM_DOC_REROUTE reroutes[ANIM_DOC_MAX_REROUTES];
    u32 reroute_count;
} ANIM_GRAPH_DOC;

// Virtual Pose DAG sink node ID passed to ui_graph.
#define ANIM_DOC_OUTPUT_NODE_ID 0xFFFEU
// Virtual State Machine "* Any State" node ID passed to ui_graph.
#define ANIM_DOC_ANY_STATE_ID 0xFFFDU

// Lifecycle & codec.
ANIM_GRAPH_DOC* anim_graph_doc_create(void);
void anim_graph_doc_destroy(ANIM_GRAPH_DOC* doc);
ANIM_GRAPH_DOC* anim_graph_doc_create_default(ASSET_ID id);
ANIM_GRAPH_DOC* anim_graph_doc_parse(const char* text, u64 length, const char* source_name);
char* anim_graph_doc_write(const ANIM_GRAPH_DOC* doc, b8 include_layout, u64* out_length);

// Layout & validation.
void anim_graph_doc_auto_layout(ANIM_GRAPH_DOC* doc);
void anim_graph_doc_sm_auto_layout(ANIM_DOC_NODE* sm_node);
b8 anim_graph_doc_validate(const ANIM_GRAPH_DOC* doc, char* out_msg, u32 cap);

// Lookup helpers (-1 if not found).
i32 anim_graph_doc_node_find(const ANIM_GRAPH_DOC* doc, const char* name);
i32 anim_graph_doc_param_find(const ANIM_GRAPH_DOC* doc, const char* name);
i32 anim_graph_doc_mask_find(const ANIM_GRAPH_DOC* doc, const char* name);
i32 anim_graph_doc_sm_state_find(const ANIM_DOC_NODE* sm_node, const char* name);

// Inputs of a node in the order of its sockets, and the name of what is connected there ("" for nothing).
u32 anim_graph_doc_input_count(const ANIM_DOC_NODE* n);
const char* anim_graph_doc_input_target(const ANIM_DOC_NODE* n, u32 sock);

// Reroutes of wires of the pose graph. Update removes those whose wire is gone. Only the selected ones, or all, are removed.
void anim_graph_doc_reroutes_update(ANIM_GRAPH_DOC* doc);
b8 anim_graph_doc_reroute_insert(ANIM_GRAPH_DOC* doc, const ANIM_DOC_REROUTE* reroute, u32 index);
b8 anim_graph_doc_reroutes_remove(ANIM_GRAPH_DOC* doc, b8 only_selected);

// Reference-safe mutations.
i32 anim_graph_doc_node_add(ANIM_GRAPH_DOC* doc, E_YANIM_NODE_TYPE type, const char* preferred_name, Vector2 pos);
i32 anim_graph_doc_node_duplicate(ANIM_GRAPH_DOC* doc, u32 index);
b8 anim_graph_doc_node_delete(ANIM_GRAPH_DOC* doc, u32 index);
b8 anim_graph_doc_node_rename(ANIM_GRAPH_DOC* doc, u32 index, const char* new_name);

i32 anim_graph_doc_param_add(ANIM_GRAPH_DOC* doc, E_YANIM_PARAM_TYPE type, const char* preferred_name);
b8 anim_graph_doc_param_delete(ANIM_GRAPH_DOC* doc, u32 index);
b8 anim_graph_doc_param_rename(ANIM_GRAPH_DOC* doc, u32 index, const char* new_name);

i32 anim_graph_doc_mask_add(ANIM_GRAPH_DOC* doc, const char* preferred_name);
b8 anim_graph_doc_mask_delete(ANIM_GRAPH_DOC* doc, u32 index);
b8 anim_graph_doc_mask_rename(ANIM_GRAPH_DOC* doc, u32 index, const char* new_name);

i32 anim_graph_doc_sm_state_add(ANIM_DOC_NODE* sm_node, const char* preferred_name, Vector2 pos);
b8 anim_graph_doc_sm_state_delete(ANIM_DOC_NODE* sm_node, u32 state_index);
b8 anim_graph_doc_sm_state_rename(ANIM_DOC_NODE* sm_node, u32 state_index, const char* new_name);

i32 anim_graph_doc_sm_transition_add(ANIM_DOC_NODE* sm_node, const char* from_state, const char* to_state);
b8 anim_graph_doc_sm_transition_delete(ANIM_DOC_NODE* sm_node, u32 trans_index);

// Pose DAG wire editing (socket indices match panel_anim_graph).
b8 anim_graph_doc_wire_connect(ANIM_GRAPH_DOC* doc, u32 from_node, u32 to_node, u32 to_socket);
b8 anim_graph_doc_wire_disconnect(ANIM_GRAPH_DOC* doc, u32 to_node, u32 to_socket);
const char* anim_graph_doc_node_type_label(E_YANIM_NODE_TYPE type);
