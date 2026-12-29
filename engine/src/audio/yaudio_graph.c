#include "yaudio_graph.h"

#include "core/ymemory.h"
#include "yaudio_internal.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define BUF_FLOATS (YAUDIO_BLOCK_FRAMES * 2U)
#define BUF_BYTES (BUF_FLOATS * sizeof(f32))
#define UNASSIGNED_BUF 0xFFFFU
#define INVALID_IDX 0xFFFFFFFFU

typedef enum E_NODE_KIND {
    NODE_KIND_NORMAL = 0,
    NODE_KIND_BUS,
    NODE_KIND_CUSTOM,
} E_NODE_KIND;

// ---- Built-in "gain" and "mix" nodes ----

typedef struct GAIN_STATE {
    RAMP gain;
} GAIN_STATE;

static void gain_node_init(void* state, u32 sample_rate, u32 channel_count, const f32* initial_params, u32 param_count, void* user_data) {
    (void)sample_rate;
    (void)channel_count;
    (void)user_data;
    GAIN_STATE* s = state;
    const f32 g = (param_count > 0 && isfinite(initial_params[0]) && initial_params[0] >= 0.0f) ? initial_params[0] : 1.0f;
    s->gain.value = s->gain.target = g;
    s->gain.step = 0.0f;
    s->gain.frames_left = 0;
}

static void gain_node_process(const YAUDIO_NODE_PROCESS_CTX* ctx) {
    GAIN_STATE* s = ctx->state;
    const f32 raw_target = ctx->param_count > 0 ? ctx->params[0] : 1.0f;
    const f32 target = (isfinite(raw_target) && raw_target >= 0.0f) ? raw_target : s->gain.target;
    if (target != s->gain.target) yaudio_ramp_to(&s->gain, target, YAUDIO_RAMP_FRAMES);
    const f32* in = ctx->inputs[0];
    f32* out = ctx->outputs[0];
    const u32 ch = ctx->channel_count;
    for (u32 i = 0; i < ctx->frame_count; ++i) {
        const f32 g = yaudio_ramp_next(&s->gain);
        for (u32 c = 0; c < ch; ++c) out[i * ch + c] = in[i * ch + c] * g;
    }
}

static void gain_node_reset(void* state, void* user_data) {
    (void)user_data;
    GAIN_STATE* s = state;
    s->gain.value = s->gain.target;
    s->gain.frames_left = 0;
}

typedef struct MIX_STATE {
    RAMP gain_a;
    RAMP gain_b;
} MIX_STATE;

static void mix_node_init(void* state, u32 sample_rate, u32 channel_count, const f32* initial_params, u32 param_count, void* user_data) {
    (void)sample_rate;
    (void)channel_count;
    (void)user_data;
    MIX_STATE* s = state;
    const f32 a = (param_count > 0 && isfinite(initial_params[0]) && initial_params[0] >= 0.0f) ? initial_params[0] : 1.0f;
    const f32 b = (param_count > 1 && isfinite(initial_params[1]) && initial_params[1] >= 0.0f) ? initial_params[1] : 1.0f;
    s->gain_a.value = s->gain_a.target = a;
    s->gain_a.step = 0.0f;
    s->gain_a.frames_left = 0;
    s->gain_b.value = s->gain_b.target = b;
    s->gain_b.step = 0.0f;
    s->gain_b.frames_left = 0;
}

static void mix_node_process(const YAUDIO_NODE_PROCESS_CTX* ctx) {
    MIX_STATE* s = ctx->state;
    const f32 raw_a = ctx->param_count > 0 ? ctx->params[0] : 1.0f;
    const f32 raw_b = ctx->param_count > 1 ? ctx->params[1] : 1.0f;
    const f32 ta = (isfinite(raw_a) && raw_a >= 0.0f) ? raw_a : s->gain_a.target;
    const f32 tb = (isfinite(raw_b) && raw_b >= 0.0f) ? raw_b : s->gain_b.target;
    if (ta != s->gain_a.target) yaudio_ramp_to(&s->gain_a, ta, YAUDIO_RAMP_FRAMES);
    if (tb != s->gain_b.target) yaudio_ramp_to(&s->gain_b, tb, YAUDIO_RAMP_FRAMES);
    const f32* in0 = ctx->inputs[0];
    const f32* in1 = ctx->inputs[1];
    f32* out = ctx->outputs[0];
    const u32 ch = ctx->channel_count;
    for (u32 i = 0; i < ctx->frame_count; ++i) {
        const f32 ga = yaudio_ramp_next(&s->gain_a);
        const f32 gb = yaudio_ramp_next(&s->gain_b);
        for (u32 c = 0; c < ch; ++c) out[i * ch + c] = in0[i * ch + c] * ga + in1[i * ch + c] * gb;
    }
}

static void mix_node_reset(void* state, void* user_data) {
    (void)user_data;
    MIX_STATE* s = state;
    s->gain_a.value = s->gain_a.target;
    s->gain_a.frames_left = 0;
    s->gain_b.value = s->gain_b.target;
    s->gain_b.frames_left = 0;
}

static void bus_noop_process(const YAUDIO_NODE_PROCESS_CTX* ctx) {
    (void)ctx;
}

static void custom_noop_process(const YAUDIO_NODE_PROCESS_CTX* ctx) {
    if (ctx->output_count && ctx->outputs[0]) {
        memset(ctx->outputs[0], 0, (size_t)ctx->frame_count * ctx->channel_count * sizeof(f32));
    }
}

static const YAUDIO_NODE_TYPE_ENTRY* node_type_find(const YAUDIO_CONTEXT* context, const char* name) {
    if (!context || !name || !name[0]) return 0;
    for (u32 i = 0; i < context->node_type_count; ++i) {
        if (strcmp(context->node_types[i].name, name) == 0) return &context->node_types[i];
    }
    return 0;
}

static b8 node_type_add_internal(YAUDIO_CONTEXT* context, const YAUDIO_NODE_TYPE_DESC* desc) {
    if (!context || !desc || !desc->name || !desc->name[0] || !desc->process) return false;
    const size_t len = strlen(desc->name);
    if (len >= YAUDIO_NODE_TYPE_NAME_MAX) return false;
    if (desc->input_count > YAUDIO_GRAPH_MAX_PORTS || desc->output_count > YAUDIO_GRAPH_MAX_PORTS || desc->param_count > YAUDIO_GRAPH_MAX_PARAMS) return false;
    if (desc->state_align && (desc->state_align & (desc->state_align - 1)) != 0) return false;
    if (node_type_find(context, desc->name)) return false;
    if (context->node_type_count >= YAUDIO_MAX_NODE_TYPES) return false;

    YAUDIO_NODE_TYPE_ENTRY* entry = &context->node_types[context->node_type_count++];
    memset(entry, 0, sizeof(*entry));
    memcpy(entry->name, desc->name, len + 1);
    entry->desc = *desc;
    entry->desc.name = entry->name;
    if (entry->desc.state_align < 16) entry->desc.state_align = 16;
    return true;
}

void yaudio_graph_init_builtins(YAUDIO_CONTEXT* context) {
    context->node_type_count = 0;

    const YAUDIO_NODE_TYPE_DESC bus_desc = {
        .name = "bus",
        .input_count = 1,
        .output_count = 1,
        .param_count = 0,
        .process = bus_noop_process,
    };
    const YAUDIO_NODE_TYPE_DESC gain_desc = {
        .name = "gain",
        .input_count = 1,
        .output_count = 1,
        .param_count = 1,
        .default_params = {1.0f},
        .state_size = sizeof(GAIN_STATE),
        .state_align = 16,
        .init = gain_node_init,
        .process = gain_node_process,
        .reset = gain_node_reset,
    };
    const YAUDIO_NODE_TYPE_DESC mix_desc = {
        .name = "mix",
        .input_count = 2,
        .output_count = 1,
        .param_count = 2,
        .default_params = {1.0f, 1.0f},
        .state_size = sizeof(MIX_STATE),
        .state_align = 16,
        .init = mix_node_init,
        .process = mix_node_process,
        .reset = mix_node_reset,
    };
    const YAUDIO_NODE_TYPE_DESC custom_desc = {
        .name = "custom",
        .input_count = 1,
        .output_count = 1,
        .param_count = 0,
        .process = custom_noop_process,
    };

    node_type_add_internal(context, &bus_desc);
    node_type_add_internal(context, &gain_desc);
    node_type_add_internal(context, &mix_desc);
    node_type_add_internal(context, &custom_desc);
}

b8 yaudio_graph_node_type_register(YAUDIO_CONTEXT* context, const YAUDIO_NODE_TYPE_DESC* desc) {
    return node_type_add_internal(context, desc);
}

b8 yaudio_graph_node_type_exists(const YAUDIO_CONTEXT* context, const char* name) {
    return node_type_find(context, name) != 0;
}

// ---- Graph builder ----

typedef struct BUILDER_NODE {
    char type_name[YAUDIO_NODE_TYPE_NAME_MAX];
    char label[64];
    E_NODE_KIND kind;
    u32 bus_index;
    u32 input_count;
    u32 output_count;
    u32 param_count;
    f32 params[YAUDIO_GRAPH_MAX_PARAMS];
    u32 state_size;
    u32 state_align;
    YAUDIO_NODE_INIT_FN init;
    YAUDIO_NODE_PROCESS_FN process;
    YAUDIO_NODE_RESET_FN reset;
    YAUDIO_NODE_DESTROY_FN destroy;
    void* user_data;
} BUILDER_NODE;

typedef struct BUILDER_EDGE {
    u32 src_node;  // 0-based internal index
    u32 src_port;
    u32 dst_node;  // 0-based internal index
    u32 dst_port;
} BUILDER_EDGE;

struct YAUDIO_GRAPH_BUILDER {
    YAUDIO_CONTEXT* context;
    BUILDER_NODE* nodes;
    BUILDER_EDGE* edges;
    u32 node_count;
    u32 edge_count;
    u32 output_node;  // 1-based; 0 = unset
    u32 output_port;
};

YAUDIO_GRAPH_BUILDER* yaudio_graph_builder_create(YAUDIO_CONTEXT* context) {
    if (!context) return 0;
    const u64 nodes_at = get_aligned(sizeof(YAUDIO_GRAPH_BUILDER), 16);
    const u64 edges_at = nodes_at + get_aligned(sizeof(BUILDER_NODE) * YAUDIO_GRAPH_MAX_NODES, 16);
    u8* mem = yallocate_aligned(edges_at + sizeof(BUILDER_EDGE) * YAUDIO_GRAPH_MAX_EDGES, 16, MEMORY_TAG_AUDIO);
    if (!mem) return 0;
    YAUDIO_GRAPH_BUILDER* b = (YAUDIO_GRAPH_BUILDER*)mem;
    b->context = context;
    b->nodes = (BUILDER_NODE*)(mem + nodes_at);
    b->edges = (BUILDER_EDGE*)(mem + edges_at);
    b->node_count = 0;
    b->edge_count = 0;
    b->output_node = 0;
    b->output_port = 0;
    return b;
}

void yaudio_graph_builder_destroy(YAUDIO_GRAPH_BUILDER* builder) {
    yfree(builder);
}

u32 yaudio_graph_builder_add_node(YAUDIO_GRAPH_BUILDER* builder, const char* type_name, const char* label) {
    if (!builder || !type_name || builder->node_count >= YAUDIO_GRAPH_MAX_NODES) return 0;
    const YAUDIO_NODE_TYPE_ENTRY* entry = node_type_find(builder->context, type_name);
    if (!entry) return 0;
    const u32 idx = builder->node_count++;
    BUILDER_NODE* n = &builder->nodes[idx];
    memset(n, 0, sizeof(*n));
    strncpy(n->type_name, entry->name, YAUDIO_NODE_TYPE_NAME_MAX - 1);
    if (label) strncpy(n->label, label, sizeof(n->label) - 1);
    n->kind = strcmp(entry->name, "bus") == 0 ? NODE_KIND_BUS : NODE_KIND_NORMAL;
    n->bus_index = YAUDIO_MAX_BUSES;
    n->input_count = entry->desc.input_count;
    n->output_count = entry->desc.output_count;
    n->param_count = entry->desc.param_count;
    memcpy(n->params, entry->desc.default_params, sizeof(n->params));
    n->state_size = entry->desc.state_size;
    n->state_align = entry->desc.state_align;
    n->init = entry->desc.init;
    n->process = entry->desc.process;
    n->reset = entry->desc.reset;
    n->destroy = entry->desc.destroy;
    return idx + 1;
}

u32 yaudio_graph_builder_add_bus(YAUDIO_GRAPH_BUILDER* builder, YAUDIO_BUS_HANDLE bus) {
    if (!builder) return 0;
    const u32 bus_index = yaudio_bus_index_get(builder->context, bus);
    if (bus_index >= YAUDIO_MAX_BUSES) return 0;
    const u32 node_id = yaudio_graph_builder_add_node(builder, "bus", builder->context->buses[bus_index].name);
    if (!node_id) return 0;
    builder->nodes[node_id - 1].bus_index = bus_index;
    builder->nodes[node_id - 1].kind = NODE_KIND_BUS;
    return node_id;
}

u32 yaudio_graph_builder_add_custom(YAUDIO_GRAPH_BUILDER* builder, const char* label, YAUDIO_NODE_PROCESS_FN process, void* user_data, u32 input_count, u32 output_count) {
    if (!builder || !process || builder->node_count >= YAUDIO_GRAPH_MAX_NODES) return 0;
    if (input_count > YAUDIO_GRAPH_MAX_PORTS || output_count > YAUDIO_GRAPH_MAX_PORTS) return 0;
    const u32 idx = builder->node_count++;
    BUILDER_NODE* n = &builder->nodes[idx];
    memset(n, 0, sizeof(*n));
    strncpy(n->type_name, "custom", YAUDIO_NODE_TYPE_NAME_MAX - 1);
    if (label) strncpy(n->label, label, sizeof(n->label) - 1);
    n->kind = NODE_KIND_CUSTOM;
    n->bus_index = YAUDIO_MAX_BUSES;
    n->input_count = input_count;
    n->output_count = output_count;
    n->param_count = YAUDIO_GRAPH_MAX_PARAMS;
    n->state_align = 16;
    n->process = process;
    n->user_data = user_data;
    return idx + 1;
}

b8 yaudio_graph_builder_set_custom_hooks(YAUDIO_GRAPH_BUILDER* builder, u32 node_id, YAUDIO_NODE_INIT_FN init, YAUDIO_NODE_RESET_FN reset, YAUDIO_NODE_DESTROY_FN destroy, u32 state_size) {
    if (!builder || node_id == 0 || node_id > builder->node_count) return false;
    BUILDER_NODE* n = &builder->nodes[node_id - 1];
    if (n->kind != NODE_KIND_CUSTOM) return false;
    n->init = init;
    n->reset = reset;
    n->destroy = destroy;
    n->state_size = state_size;
    n->state_align = 16;
    return true;
}

b8 yaudio_graph_builder_set_param(YAUDIO_GRAPH_BUILDER* builder, u32 node_id, u32 param_index, f32 value) {
    if (!builder || node_id == 0 || node_id > builder->node_count) return false;
    BUILDER_NODE* n = &builder->nodes[node_id - 1];
    if (param_index >= n->param_count || !isfinite(value)) return false;
    n->params[param_index] = value;
    return true;
}

b8 yaudio_graph_builder_connect(YAUDIO_GRAPH_BUILDER* builder, u32 src_node, u32 src_port, u32 dst_node, u32 dst_port) {
    if (!builder || builder->edge_count >= YAUDIO_GRAPH_MAX_EDGES) return false;
    if (src_node == 0 || src_node > builder->node_count || dst_node == 0 || dst_node > builder->node_count) return false;
    const BUILDER_NODE* src = &builder->nodes[src_node - 1];
    const BUILDER_NODE* dst = &builder->nodes[dst_node - 1];
    if (src_port >= src->output_count || dst_port >= dst->input_count) return false;
    builder->edges[builder->edge_count++] = (BUILDER_EDGE){
        .src_node = src_node - 1,
        .src_port = src_port,
        .dst_node = dst_node - 1,
        .dst_port = dst_port,
    };
    return true;
}

b8 yaudio_graph_builder_set_output(YAUDIO_GRAPH_BUILDER* builder, u32 node_id, u32 output_port) {
    if (!builder || node_id == 0 || node_id > builder->node_count) return false;
    if (output_port >= builder->nodes[node_id - 1].output_count) return false;
    builder->output_node = node_id;
    builder->output_port = output_port;
    return true;
}

// ---- Compiled immutable graph ----

typedef struct COMPILED_NODE {
    E_NODE_KIND kind;
    u32 node_id;  // 1-based original ID
    u32 bus_index;
    u32 input_count;
    u32 output_count;
    u32 param_count;
    u32 input_connected_mask;
    u16 in_edge_start[YAUDIO_GRAPH_MAX_PORTS];
    u16 in_edge_count[YAUDIO_GRAPH_MAX_PORTS];
    u16 out_buf[YAUDIO_GRAPH_MAX_PORTS];
    f32 params[YAUDIO_GRAPH_MAX_PARAMS];
    YAUDIO_NODE_PROCESS_FN process;
    YAUDIO_NODE_RESET_FN reset;
    YAUDIO_NODE_DESTROY_FN destroy;
    void* state;
    void* user_data;
} COMPILED_NODE;

struct YAUDIO_GRAPH {
    YAUDIO_GRAPH* retire_next;  // intrusive audio-thread overflow link
    u32 node_count;
    u32 buffer_count;           // pool buffers (excluding fan-in scratch)
    u32 fanin_buf_count;
    u32 total_edge_refs;
    u32 output_topo_idx;
    u32 output_port;
    u32 bus_present_mask;
    u32 bus_parents[YAUDIO_MAX_BUSES];
    COMPILED_NODE* nodes;
    u32* node_id_to_topo;       // indexed by 1-based node_id (length node_count + 1)
    u16* in_edge_bufs;          // flat array of source pool buffer indices
    f32* buffer_pool;           // 64-byte aligned pool: (buffer_count + fanin_buf_count) * BUF_FLOATS
};

static void diag_set(YAUDIO_GRAPH_DIAG* diag, E_YAUDIO_GRAPH_ERROR err, u32 node_a, u32 node_b, const char* fmt, ...) {
    if (!diag) return;
    diag->error = err;
    diag->node_a = node_a;
    diag->node_b = node_b;
    va_list args;
    va_start(args, fmt);
    vsnprintf(diag->message, sizeof(diag->message), fmt, args);
    va_end(args);
}

YAUDIO_GRAPH* yaudio_graph_compile(YAUDIO_CONTEXT* context, const YAUDIO_GRAPH_BUILDER* builder, YAUDIO_GRAPH_DIAG* out_diag) {
    if (out_diag) memset(out_diag, 0, sizeof(*out_diag));
    if (!context || !builder) {
        diag_set(out_diag, YAUDIO_GRAPH_ERR_INVALID_ARG, 0, 0, "Null context or builder.");
        return 0;
    }
    if (builder->node_count == 0) {
        diag_set(out_diag, YAUDIO_GRAPH_ERR_EMPTY, 0, 0, "Graph has no nodes.");
        return 0;
    }
    if (builder->node_count > YAUDIO_GRAPH_MAX_NODES) {
        diag_set(out_diag, YAUDIO_GRAPH_ERR_TOO_MANY_NODES, 0, 0, "Graph exceeds %u nodes.", YAUDIO_GRAPH_MAX_NODES);
        return 0;
    }
    if (builder->edge_count > YAUDIO_GRAPH_MAX_EDGES) {
        diag_set(out_diag, YAUDIO_GRAPH_ERR_TOO_MANY_EDGES, 0, 0, "Graph exceeds %u edges.", YAUDIO_GRAPH_MAX_EDGES);
        return 0;
    }
    if (builder->output_node == 0 || builder->output_node > builder->node_count ||
        builder->output_port >= builder->nodes[builder->output_node - 1].output_count) {
        diag_set(out_diag, YAUDIO_GRAPH_ERR_NO_OUTPUT, builder->output_node, 0, "Graph has no valid output node/port.");
        return 0;
    }

    const u32 N = builder->node_count;
    const u32 E = builder->edge_count;

    // Validate bus uniqueness and node callbacks.
    u32 bus_seen_mask = 0;
    u32 bus_to_node[YAUDIO_MAX_BUSES];
    for (u32 b = 0; b < YAUDIO_MAX_BUSES; ++b) bus_to_node[b] = INVALID_IDX;
    for (u32 i = 0; i < N; ++i) {
        const BUILDER_NODE* bn = &builder->nodes[i];
        if (!bn->process) {
            diag_set(out_diag, YAUDIO_GRAPH_ERR_UNKNOWN_TYPE, i + 1, 0, "Node %u has no process callback.", i + 1);
            return 0;
        }
        if (bn->kind == NODE_KIND_BUS) {
            if (bn->bus_index >= YAUDIO_MAX_BUSES) {
                diag_set(out_diag, YAUDIO_GRAPH_ERR_INVALID_ARG, i + 1, 0, "Bus node %u has invalid bus index.", i + 1);
                return 0;
            }
            const u32 bit = 1u << bn->bus_index;
            if (bus_seen_mask & bit) {
                diag_set(out_diag, YAUDIO_GRAPH_ERR_DUPLICATE_BUS, bus_to_node[bn->bus_index] + 1, i + 1,
                         "Duplicate bus node for bus index %u.", bn->bus_index);
                return 0;
            }
            bus_seen_mask |= bit;
            bus_to_node[bn->bus_index] = i;
        }
    }

    // Validate edges and check self-loops.
    u32 in_degree[YAUDIO_GRAPH_MAX_NODES] = {0};
    for (u32 e = 0; e < E; ++e) {
        const BUILDER_EDGE* edge = &builder->edges[e];
        if (edge->src_node >= N || edge->dst_node >= N ||
            edge->src_port >= builder->nodes[edge->src_node].output_count ||
            edge->dst_port >= builder->nodes[edge->dst_node].input_count) {
            diag_set(out_diag, YAUDIO_GRAPH_ERR_BAD_EDGE, edge->src_node + 1, edge->dst_node + 1,
                     "Invalid edge %u->%u.", edge->src_node + 1, edge->dst_node + 1);
            return 0;
        }
        if (edge->src_node == edge->dst_node) {
            diag_set(out_diag, YAUDIO_GRAPH_ERR_CYCLE, edge->src_node + 1, edge->dst_node + 1,
                     "Self-loop detected on node %u.", edge->src_node + 1);
            return 0;
        }
        in_degree[edge->dst_node]++;
    }

    // Deterministic Kahn topological sort (FIFO ordered by node index).
    u32 queue[YAUDIO_GRAPH_MAX_NODES];
    u32 q_head = 0, q_tail = 0;
    for (u32 i = 0; i < N; ++i) {
        if (in_degree[i] == 0) queue[q_tail++] = i;
    }

    u32 topo_order[YAUDIO_GRAPH_MAX_NODES];
    u32 node_to_topo[YAUDIO_GRAPH_MAX_NODES];
    for (u32 i = 0; i < N; ++i) node_to_topo[i] = INVALID_IDX;
    u32 topo_count = 0;

    while (q_head < q_tail) {
        const u32 u = queue[q_head++];
        node_to_topo[u] = topo_count;
        topo_order[topo_count++] = u;
        for (u32 e = 0; e < E; ++e) {
            if (builder->edges[e].src_node != u) continue;
            const u32 v = builder->edges[e].dst_node;
            if (--in_degree[v] == 0) queue[q_tail++] = v;
        }
    }

    if (topo_count < N) {
        u32 cyc_a = 0, cyc_b = 0;
        for (u32 e = 0; e < E; ++e) {
            const u32 u = builder->edges[e].src_node;
            const u32 v = builder->edges[e].dst_node;
            if (in_degree[u] > 0 && in_degree[v] > 0) {
                cyc_a = u + 1;
                cyc_b = v + 1;
                break;
            }
        }
        diag_set(out_diag, YAUDIO_GRAPH_ERR_CYCLE, cyc_a, cyc_b,
                 "Cycle detected involving nodes %u and %u.", cyc_a, cyc_b);
        return 0;
    }

    // Compute last-use topological step for each output port (for greedy buffer reuse).
    u32 last_use[YAUDIO_GRAPH_MAX_NODES][YAUDIO_GRAPH_MAX_PORTS];
    for (u32 t = 0; t < N; ++t) {
        for (u32 p = 0; p < YAUDIO_GRAPH_MAX_PORTS; ++p) last_use[t][p] = INVALID_IDX;
    }
    for (u32 e = 0; e < E; ++e) {
        const u32 st = node_to_topo[builder->edges[e].src_node];
        const u32 dt = node_to_topo[builder->edges[e].dst_node];
        const u32 sp = builder->edges[e].src_port;
        if (last_use[st][sp] == INVALID_IDX || dt > last_use[st][sp]) {
            last_use[st][sp] = dt;
        }
    }
    const u32 out_topo = node_to_topo[builder->output_node - 1];
    last_use[out_topo][builder->output_port] = N;  // live through end of graph

    // Greedy pool buffer assignment.
    u16 assigned_out[YAUDIO_GRAPH_MAX_NODES][YAUDIO_GRAPH_MAX_PORTS];
    u32 buf_free_at[YAUDIO_GRAPH_MAX_NODES * YAUDIO_GRAPH_MAX_PORTS];
    u32 pool_count = 0;
    for (u32 t = 0; t < N; ++t) {
        const BUILDER_NODE* bn = &builder->nodes[topo_order[t]];
        for (u32 p = 0; p < bn->output_count; ++p) {
            u32 chosen = INVALID_IDX;
            for (u32 b = 0; b < pool_count; ++b) {
                if (buf_free_at[b] < t) {
                    chosen = b;
                    break;
                }
            }
            if (chosen == INVALID_IDX) {
                chosen = pool_count++;
            }
            assigned_out[t][p] = (u16)chosen;
            buf_free_at[chosen] = (last_use[t][p] == INVALID_IDX) ? t : last_use[t][p];
        }
    }

    // Determine how many fan-in scratch buffers are needed (only for ports with >= 2 incoming edges).
    u32 fanin_buf_count = 0;
    for (u32 t = 0; t < N; ++t) {
        const u32 orig = topo_order[t];
        const BUILDER_NODE* bn = &builder->nodes[orig];
        u32 port_counts[YAUDIO_GRAPH_MAX_PORTS] = {0};
        for (u32 e = 0; e < E; ++e) {
            if (builder->edges[e].dst_node == orig) port_counts[builder->edges[e].dst_port]++;
        }
        u32 fanin_here = 0;
        for (u32 p = 0; p < bn->input_count; ++p) {
            if (port_counts[p] >= 2) fanin_here++;
        }
        if (fanin_here > fanin_buf_count) fanin_buf_count = fanin_here;
    }

    // Compute bus parent topology through optional intermediate DSP nodes.
    u32 bus_parents[YAUDIO_MAX_BUSES];
    for (u32 b = 0; b < YAUDIO_MAX_BUSES; ++b) bus_parents[b] = YAUDIO_MAX_BUSES;
    for (u32 b = 0; b < YAUDIO_MAX_BUSES; ++b) {
        if (!(bus_seen_mask & (1u << b))) continue;
        if (b == 0) {
            bus_parents[0] = 0;
            continue;
        }
        u8 visited[YAUDIO_GRAPH_MAX_NODES] = {0};
        u32 bfs[YAUDIO_GRAPH_MAX_NODES];
        u32 bh = 0, bt = 0;
        const u32 start = bus_to_node[b];
        visited[start] = 1;
        bfs[bt++] = start;
        u32 found_parent = YAUDIO_MAX_BUSES;
        while (bh < bt && found_parent == YAUDIO_MAX_BUSES) {
            const u32 cur = bfs[bh++];
            for (u32 e = 0; e < E; ++e) {
                if (builder->edges[e].src_node != cur) continue;
                const u32 nxt = builder->edges[e].dst_node;
                if (visited[nxt]) continue;
                visited[nxt] = 1;
                if (builder->nodes[nxt].kind == NODE_KIND_BUS) {
                    found_parent = builder->nodes[nxt].bus_index;
                    break;
                }
                bfs[bt++] = nxt;
            }
        }
        bus_parents[b] = found_parent;
    }

    // Compute single flat 64-byte-aligned allocation layout.
    u64 nodes_at = get_aligned(sizeof(YAUDIO_GRAPH), 16);
    u64 map_at = nodes_at + get_aligned(sizeof(COMPILED_NODE) * N, 16);
    u64 edge_bufs_at = map_at + get_aligned(sizeof(u32) * (N + 1), 16);
    u64 state_cursor = edge_bufs_at + get_aligned(sizeof(u16) * (E ? E : 1), 16);
    u64 state_offsets[YAUDIO_GRAPH_MAX_NODES] = {0};
    for (u32 t = 0; t < N; ++t) {
        const BUILDER_NODE* bn = &builder->nodes[topo_order[t]];
        if (bn->state_size > 0) {
            const u64 align = bn->state_align >= 16 ? bn->state_align : 16;
            state_cursor = get_aligned(state_cursor, align);
            state_offsets[t] = state_cursor;
            state_cursor += bn->state_size;
        }
    }
    const u64 pool_at = get_aligned(state_cursor, 64);
    const u64 total_bufs = (u64)pool_count + (u64)fanin_buf_count;
    const u64 total_size = pool_at + total_bufs * BUF_BYTES;

    u8* mem = yallocate_aligned(total_size, 64, MEMORY_TAG_AUDIO);
    if (!mem) {
        diag_set(out_diag, YAUDIO_GRAPH_ERR_OOM, 0, 0, "Out of memory compiling audio graph (%llu bytes).", (unsigned long long)total_size);
        return 0;
    }
    memset(mem, 0, total_size);

    YAUDIO_GRAPH* g = (YAUDIO_GRAPH*)mem;
    g->node_count = N;
    g->buffer_count = pool_count;
    g->fanin_buf_count = fanin_buf_count;
    g->total_edge_refs = E;
    g->output_topo_idx = out_topo;
    g->output_port = builder->output_port;
    g->bus_present_mask = bus_seen_mask;
    memcpy(g->bus_parents, bus_parents, sizeof(bus_parents));
    g->nodes = (COMPILED_NODE*)(mem + nodes_at);
    g->node_id_to_topo = (u32*)(mem + map_at);
    g->in_edge_bufs = (u16*)(mem + edge_bufs_at);
    g->buffer_pool = (f32*)(mem + pool_at);

    for (u32 i = 0; i <= N; ++i) g->node_id_to_topo[i] = INVALID_IDX;

    u32 edge_cursor = 0;
    for (u32 t = 0; t < N; ++t) {
        const u32 orig = topo_order[t];
        const BUILDER_NODE* bn = &builder->nodes[orig];
        COMPILED_NODE* cn = &g->nodes[t];
        cn->kind = bn->kind;
        cn->node_id = orig + 1;
        cn->bus_index = bn->bus_index;
        cn->input_count = bn->input_count;
        cn->output_count = bn->output_count;
        cn->param_count = bn->param_count;
        memcpy(cn->params, bn->params, sizeof(cn->params));
        cn->process = bn->process;
        cn->reset = bn->reset;
        cn->destroy = bn->destroy;
        cn->user_data = bn->user_data;
        cn->state = bn->state_size ? (mem + state_offsets[t]) : 0;
        g->node_id_to_topo[orig + 1] = t;

        for (u32 p = 0; p < bn->output_count; ++p) cn->out_buf[p] = assigned_out[t][p];
        for (u32 p = bn->output_count; p < YAUDIO_GRAPH_MAX_PORTS; ++p) cn->out_buf[p] = UNASSIGNED_BUF;

        for (u32 p = 0; p < bn->input_count; ++p) {
            cn->in_edge_start[p] = (u16)edge_cursor;
            u16 count = 0;
            for (u32 e = 0; e < E; ++e) {
                if (builder->edges[e].dst_node == orig && builder->edges[e].dst_port == p) {
                    const u32 st = node_to_topo[builder->edges[e].src_node];
                    g->in_edge_bufs[edge_cursor++] = assigned_out[st][builder->edges[e].src_port];
                    ++count;
                }
            }
            cn->in_edge_count[p] = count;
            if (count > 0) cn->input_connected_mask |= (1u << p);
        }

        if (bn->init) {
            bn->init(cn->state, context->sample_rate, context->channel_count, cn->params, cn->param_count, cn->user_data);
        }
    }

    return g;
}

void yaudio_graph_destroy(YAUDIO_GRAPH* graph) {
    if (!graph) return;
    for (u32 i = 0; i < graph->node_count; ++i) {
        COMPILED_NODE* cn = &graph->nodes[i];
        if (cn->destroy) cn->destroy(cn->state, cn->user_data);
    }
    yfree(graph);
}

u32 yaudio_graph_node_count(const YAUDIO_GRAPH* graph) {
    return graph ? graph->node_count : 0;
}

u32 yaudio_graph_buffer_count(const YAUDIO_GRAPH* graph) {
    return graph ? graph->buffer_count : 0;
}

YAUDIO_GRAPH* yaudio_graph_build_default(YAUDIO_CONTEXT* context) {
    if (!context) return 0;
    YAUDIO_GRAPH_BUILDER* b = yaudio_graph_builder_create(context);
    if (!b) return 0;

    u32 node_ids[YAUDIO_MAX_BUSES] = {0};
    for (u32 i = 0; i < YAUDIO_MAX_BUSES; ++i) {
        if (!context->buses[i].is_used) continue;
        node_ids[i] = yaudio_graph_builder_add_bus(b, (YAUDIO_BUS_HANDLE){i, context->buses[i].generation});
    }
    for (u32 i = 1; i < YAUDIO_MAX_BUSES; ++i) {
        if (!context->buses[i].is_used || !node_ids[i]) continue;
        u32 parent = context->buses[i].parent_index;
        if (parent >= YAUDIO_MAX_BUSES || !node_ids[parent]) parent = 0;
        yaudio_graph_builder_connect(b, node_ids[i], 0, node_ids[parent], 0);
    }
    yaudio_graph_builder_set_output(b, node_ids[0], 0);
    YAUDIO_GRAPH* g = yaudio_graph_compile(context, b, 0);
    yaudio_graph_builder_destroy(b);
    return g;
}

b8 yaudio_graph_swap(YAUDIO_CONTEXT* context, YAUDIO_GRAPH* graph) {
    if (!context || !graph) return false;
    const COMMAND cmd = {
        .type = COMMAND_GRAPH_SWAP,
        .graph_swap = {.graph = graph},
    };
    if (!yaudio_command_push(context, &cmd)) return false;
    context->using_default_graph = false;
    return true;
}

b8 yaudio_graph_reset_default(YAUDIO_CONTEXT* context) {
    if (!context) return false;
    YAUDIO_GRAPH* g = yaudio_graph_build_default(context);
    if (!g) return false;
    const COMMAND cmd = {
        .type = COMMAND_GRAPH_SWAP,
        .graph_swap = {.graph = g},
    };
    if (!yaudio_command_push(context, &cmd)) {
        yaudio_graph_destroy(g);
        return false;
    }
    context->using_default_graph = true;
    return true;
}

b8 yaudio_graph_param_set(YAUDIO_CONTEXT* context, u32 node_id, u32 param_index, f32 value) {
    if (!context || node_id == 0 || param_index >= YAUDIO_GRAPH_MAX_PARAMS || !isfinite(value)) return false;
    const COMMAND cmd = {
        .type = COMMAND_GRAPH_PARAM,
        .value = value,
        .graph_param = {.node_id = node_id, .param_index = param_index},
    };
    return yaudio_command_push(context, &cmd);
}

// ---- Audio-thread helpers ----

static inline f32* pool_buf(YAUDIO_GRAPH* g, u32 slot) {
    return g->buffer_pool + (size_t)slot * BUF_FLOATS;
}

static void execute_bus_node_rt(YAUDIO_CONTEXT* context, u32 bus_index, const f32* in_buf, b8 has_in, f32* out_buf, u32 frame_count, u32 bus_dirty_mask, b8 is_fade_out) {
    const u32 ch = context->channel_count;
    const u32 sample_count = frame_count * ch;
    if (has_in) {
        memcpy(out_buf, in_buf, (size_t)sample_count * sizeof(f32));
    } else {
        memset(out_buf, 0, (size_t)sample_count * sizeof(f32));
    }

    if (bus_index >= YAUDIO_MAX_BUSES) return;
    BUS_RT* rt = &context->buses_rt[bus_index];
    const b8 has_voices = (bus_dirty_mask & (1u << bus_index)) != 0;
    const f32* vbuf = context->voice_bus_bufs + (size_t)bus_index * BUF_FLOATS;

    for (u32 i = 0; i < frame_count; ++i) {
        const f32 vg = is_fade_out ? rt->voice_gate.value : yaudio_ramp_next(&rt->voice_gate);
        const f32 bg = is_fade_out ? rt->gain_ramp.value : yaudio_ramp_next(&rt->gain_ramp);
        if (has_voices) {
            for (u32 c = 0; c < ch; ++c) {
                const u32 k = i * ch + c;
                out_buf[k] = (out_buf[k] + vbuf[k] * vg) * bg;
            }
        } else {
            for (u32 c = 0; c < ch; ++c) {
                out_buf[i * ch + c] *= bg;
            }
        }
    }

    if (!is_fade_out) {
        yaudio_bus_rt_meter_record(context, bus_index, out_buf, frame_count);
    }
}

void yaudio_graph_execute_rt(YAUDIO_CONTEXT* context, YAUDIO_GRAPH* graph, f32* dest_out, u32 frame_count, u32 bus_dirty_mask, b8 is_fade_out) {
    const u32 ch = context->channel_count;
    const u32 sample_count = frame_count * ch;
    if (!graph) {
        memset(dest_out, 0, (size_t)sample_count * sizeof(f32));
        return;
    }

    const f32* in_ptrs[YAUDIO_GRAPH_MAX_PORTS];
    f32* out_ptrs[YAUDIO_GRAPH_MAX_PORTS];

    for (u32 t = 0; t < graph->node_count; ++t) {
        const COMPILED_NODE* cn = &graph->nodes[t];
        u32 fanin_used = 0;

        for (u32 p = 0; p < cn->input_count; ++p) {
            const u16 cnt = cn->in_edge_count[p];
            if (cnt == 0) {
                in_ptrs[p] = context->zero_buf;
            } else if (cnt == 1) {
                in_ptrs[p] = pool_buf(graph, graph->in_edge_bufs[cn->in_edge_start[p]]);
            } else {
                f32* sum_buf = pool_buf(graph, graph->buffer_count + fanin_used++);
                const u16 start = cn->in_edge_start[p];
                memcpy(sum_buf, pool_buf(graph, graph->in_edge_bufs[start]), (size_t)sample_count * sizeof(f32));
                for (u16 k = 1; k < cnt; ++k) {
                    const f32* src = pool_buf(graph, graph->in_edge_bufs[start + k]);
                    for (u32 s = 0; s < sample_count; ++s) sum_buf[s] += src[s];
                }
                in_ptrs[p] = sum_buf;
            }
        }

        for (u32 p = 0; p < cn->output_count; ++p) {
            out_ptrs[p] = pool_buf(graph, cn->out_buf[p]);
        }

        if (cn->kind == NODE_KIND_BUS) {
            execute_bus_node_rt(context, cn->bus_index, in_ptrs[0], (cn->input_connected_mask & 1u) != 0,
                                out_ptrs[0], frame_count, bus_dirty_mask, is_fade_out);
        } else {
            const YAUDIO_NODE_PROCESS_CTX pctx = {
                .sample_rate = context->sample_rate,
                .channel_count = ch,
                .frame_count = frame_count,
                .inputs = in_ptrs,
                .input_count = cn->input_count,
                .input_connected_mask = cn->input_connected_mask,
                .outputs = out_ptrs,
                .output_count = cn->output_count,
                .params = cn->params,
                .param_count = cn->param_count,
                .state = cn->state,
                .user_data = cn->user_data,
            };
            cn->process(&pctx);
        }
    }

    const COMPILED_NODE* out_node = &graph->nodes[graph->output_topo_idx];
    const f32* src_out = pool_buf(graph, out_node->out_buf[graph->output_port]);
    memcpy(dest_out, src_out, (size_t)sample_count * sizeof(f32));
}

void yaudio_graph_apply_bus_parents_rt(YAUDIO_CONTEXT* context, const YAUDIO_GRAPH* graph) {
    if (!graph) return;
    for (u32 b = 0; b < YAUDIO_MAX_BUSES; ++b) {
        if (graph->bus_present_mask & (1u << b)) {
            context->buses_rt[b].parent_index = graph->bus_parents[b];
        }
    }
}

void yaudio_graph_param_set_rt(YAUDIO_GRAPH* graph, u32 node_id, u32 param_index, f32 value) {
    if (!graph || node_id == 0 || node_id > graph->node_count) return;
    const u32 topo = graph->node_id_to_topo[node_id];
    if (topo >= graph->node_count) return;
    COMPILED_NODE* cn = &graph->nodes[topo];
    if (param_index >= cn->param_count || !isfinite(value)) return;
    cn->params[param_index] = value;
}

YAUDIO_GRAPH* yaudio_graph_retire_next_get(YAUDIO_GRAPH* graph) {
    return graph ? graph->retire_next : 0;
}

void yaudio_graph_retire_next_set(YAUDIO_GRAPH* graph, YAUDIO_GRAPH* next) {
    if (graph) graph->retire_next = next;
}
