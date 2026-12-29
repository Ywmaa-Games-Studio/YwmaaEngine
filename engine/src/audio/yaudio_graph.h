#pragma once
// Lock-free fixed-block DSP node graph runtime: node type registration, builder, Kahn topological compiler
// with cycle rejection, flat 64-byte-aligned buffer pool, custom DSP callback nodes, and zero-click hot-swap.
//
// Graph building, compilation, destruction, and swapping happen on the owner thread. Execution on the audio
// thread performs zero allocations, zero locks, zero logging, and zero disk I/O.

#include "yaudio.h"

/** @brief Passed to every DSP node's process callback once per audio block (1..YAUDIO_BLOCK_FRAMES frames). */
typedef struct YAUDIO_NODE_PROCESS_CTX {
    u32 sample_rate;
    u32 channel_count;
    u32 frame_count;               // 1..YAUDIO_BLOCK_FRAMES
    const f32* const* inputs;      // 16-byte aligned buffers; unconnected ports point to shared zero buffer (never NULL)
    u32 input_count;
    u32 input_connected_mask;      // bit p = 1 if input port p has >= 1 incoming edge
    f32* const* outputs;           // 16-byte aligned buffers
    u32 output_count;
    const f32* params;
    u32 param_count;
    void* state;                   // per-node flat-allocated DSP state (at least 16-byte aligned)
    void* user_data;
} YAUDIO_NODE_PROCESS_CTX;

typedef void (*YAUDIO_NODE_INIT_FN)(void* state, u32 sample_rate, u32 channel_count, const f32* initial_params, u32 param_count, void* user_data);
typedef void (*YAUDIO_NODE_PROCESS_FN)(const YAUDIO_NODE_PROCESS_CTX* ctx);
typedef void (*YAUDIO_NODE_RESET_FN)(void* state, void* user_data);
/** @brief Called ONLY on the owner thread during graph retirement/destruction. */
typedef void (*YAUDIO_NODE_DESTROY_FN)(void* state, void* user_data);

typedef struct YAUDIO_NODE_TYPE_DESC {
    const char* name;
    u32 input_count;
    u32 output_count;
    u32 param_count;
    f32 default_params[YAUDIO_GRAPH_MAX_PARAMS];
    u32 state_size;
    u32 state_align;               // 0 -> 16 (minimum 16, must be power of two)
    YAUDIO_NODE_INIT_FN init;
    YAUDIO_NODE_PROCESS_FN process;
    YAUDIO_NODE_RESET_FN reset;
    YAUDIO_NODE_DESTROY_FN destroy;
} YAUDIO_NODE_TYPE_DESC;

typedef enum E_YAUDIO_GRAPH_ERROR {
    YAUDIO_GRAPH_OK = 0,
    YAUDIO_GRAPH_ERR_INVALID_ARG,
    YAUDIO_GRAPH_ERR_EMPTY,
    YAUDIO_GRAPH_ERR_NO_OUTPUT,
    YAUDIO_GRAPH_ERR_CYCLE,
    YAUDIO_GRAPH_ERR_BAD_EDGE,
    YAUDIO_GRAPH_ERR_UNKNOWN_TYPE,
    YAUDIO_GRAPH_ERR_DUPLICATE_BUS,
    YAUDIO_GRAPH_ERR_TOO_MANY_NODES,
    YAUDIO_GRAPH_ERR_TOO_MANY_EDGES,
    YAUDIO_GRAPH_ERR_OOM,
} E_YAUDIO_GRAPH_ERROR;

typedef struct YAUDIO_GRAPH_DIAG {
    E_YAUDIO_GRAPH_ERROR error;
    u32 node_a;
    u32 node_b;
    char message[192];
} YAUDIO_GRAPH_DIAG;

typedef struct YAUDIO_GRAPH YAUDIO_GRAPH;
typedef struct YAUDIO_GRAPH_BUILDER YAUDIO_GRAPH_BUILDER;

/** @brief Registers a reusable DSP node type. Built-ins "bus", "gain", "mix", "custom" are registered at yaudio_create. */
YAPI b8 yaudio_graph_node_type_register(YAUDIO_CONTEXT* context, const YAUDIO_NODE_TYPE_DESC* desc);
YAPI b8 yaudio_graph_node_type_exists(const YAUDIO_CONTEXT* context, const char* name);

/** @brief Allocates a reusable graph builder on the owner thread. */
YAPI YAUDIO_GRAPH_BUILDER* yaudio_graph_builder_create(YAUDIO_CONTEXT* context);
YAPI void yaudio_graph_builder_destroy(YAUDIO_GRAPH_BUILDER* builder);

/** @brief Adds a node of a registered type. Returns a 1-based node_id, or 0 on error. */
YAPI u32 yaudio_graph_builder_add_node(YAUDIO_GRAPH_BUILDER* builder, const char* type_name, const char* label);
/** @brief Adds a mixer bus node for a valid bus handle. Each bus may appear at most once per graph. */
YAPI u32 yaudio_graph_builder_add_bus(YAUDIO_GRAPH_BUILDER* builder, YAUDIO_BUS_HANDLE bus);
/** @brief Adds an ad-hoc custom DSP callback node. Returns a 1-based node_id, or 0 on error. */
YAPI u32 yaudio_graph_builder_add_custom(YAUDIO_GRAPH_BUILDER* builder, const char* label, YAUDIO_NODE_PROCESS_FN process, void* user_data, u32 input_count, u32 output_count);
/** @brief Sets optional lifecycle hooks and state size on a node added with yaudio_graph_builder_add_custom. */
YAPI b8 yaudio_graph_builder_set_custom_hooks(YAUDIO_GRAPH_BUILDER* builder, u32 node_id, YAUDIO_NODE_INIT_FN init, YAUDIO_NODE_RESET_FN reset, YAUDIO_NODE_DESTROY_FN destroy, u32 state_size);
/** @brief Sets an initial parameter value on a node. */
YAPI b8 yaudio_graph_builder_set_param(YAUDIO_GRAPH_BUILDER* builder, u32 node_id, u32 param_index, f32 value);
/** @brief Connects src_node:src_port -> dst_node:dst_port. Multiple edges into one input port are summed. */
YAPI b8 yaudio_graph_builder_connect(YAUDIO_GRAPH_BUILDER* builder, u32 src_node, u32 src_port, u32 dst_node, u32 dst_port);
/** @brief Designates the node and output port that feed the final mixer output. */
YAPI b8 yaudio_graph_builder_set_output(YAUDIO_GRAPH_BUILDER* builder, u32 node_id, u32 output_port);

/**
 * @brief Compiles the builder into an immutable flat YAUDIO_GRAPH with Kahn topological sort and cycle detection.
 * Returns NULL and fills out_diag (if non-NULL) on error.
 */
YAPI YAUDIO_GRAPH* yaudio_graph_compile(YAUDIO_CONTEXT* context, const YAUDIO_GRAPH_BUILDER* builder, YAUDIO_GRAPH_DIAG* out_diag);
/** @brief Calls node destroy hooks and frees a compiled graph. Only call on graphs not owned by a context. */
YAPI void yaudio_graph_destroy(YAUDIO_GRAPH* graph);

YAPI u32 yaudio_graph_node_count(const YAUDIO_GRAPH* graph);
YAPI u32 yaudio_graph_buffer_count(const YAUDIO_GRAPH* graph);

/**
 * @brief Queues an atomic zero-click hot-swap (128-frame crossfade) to `graph`.
 * On true, ownership transfers to `context` (retired back to owner thread on yaudio_update).
 * On false, caller retains ownership and must destroy `graph`.
 */
YAPI b8 yaudio_graph_swap(YAUDIO_CONTEXT* context, YAUDIO_GRAPH* graph);
/** @brief Rebuilds and hot-swaps the default bus-summing graph reflecting all current buses and parents. */
YAPI b8 yaudio_graph_reset_default(YAUDIO_CONTEXT* context);
/** @brief Updates a node parameter on the currently active graph (1-based node_id). */
YAPI b8 yaudio_graph_param_set(YAUDIO_CONTEXT* context, u32 node_id, u32 param_index, f32 value);
