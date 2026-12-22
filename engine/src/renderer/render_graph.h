#pragma once

#include "defines.h"
#include "renderer/render_device.h"
#include "resources/resource_types.h"

#define RENDER_GRAPH_MAX_RESOURCES 64
#define RENDER_GRAPH_MAX_PASSES 32
#define RENDER_GRAPH_MAX_PASS_ACCESSES 16
#define RENDER_GRAPH_MAX_BARRIERS 128
#define RENDER_GRAPH_MAX_POOLED_TEXTURES 32
#define RENDER_GRAPH_TRANSIENT_IDLE_TTL 8u

#define RG_HANDLE_INVALID_ID 0u
#define RG_HANDLE_IS_VALID(h) ((h).id != RG_HANDLE_INVALID_ID)

typedef struct RG_RESOURCE_HANDLE {
    u32 id;
} RG_RESOURCE_HANDLE;

typedef enum E_RG_RESOURCE_KIND {
    RG_RESOURCE_KIND_IMPORTED = 0,
    RG_RESOURCE_KIND_TRANSIENT,
} E_RG_RESOURCE_KIND;

typedef enum E_RG_ACCESS_MODE {
    RG_ACCESS_READ = 0,
    RG_ACCESS_WRITE,
    RG_ACCESS_READ_WRITE,
} E_RG_ACCESS_MODE;

typedef struct RG_RESOURCE_ACCESS {
    RG_RESOURCE_HANDLE resource;
    E_RG_ACCESS_MODE mode;
    E_RHI_RESOURCE_STATE required_state;
} RG_RESOURCE_ACCESS;

typedef struct RG_BARRIER {
    RG_RESOURCE_HANDLE resource;
    E_RHI_RESOURCE_STATE old_state;
    E_RHI_RESOURCE_STATE new_state;
} RG_BARRIER;

struct RENDER_GRAPH;

typedef b8 (*PFN_rg_pass_execute)(const struct RENDER_GRAPH* graph, u32 pass_index, void* user_data);
typedef void (*PFN_rg_transition_callback)(TEXTURE* texture, E_RHI_RESOURCE_STATE old_state, E_RHI_RESOURCE_STATE new_state, void* user_data);
typedef b8 (*PFN_rg_transient_create)(const RHI_TEXTURE_DESC* desc, TEXTURE* out_texture, void* user_data);
typedef void (*PFN_rg_transient_destroy)(TEXTURE* texture, void* user_data);

typedef struct RG_POOLED_TEXTURE {
    b8 occupied;
    RHI_TEXTURE_DESC desc;
    TEXTURE texture;
    u64 last_used_frame;
    u32 frame_pass_mask;
} RG_POOLED_TEXTURE;

typedef struct RG_RESOURCE {
    const char* name;
    E_RG_RESOURCE_KIND kind;
    TEXTURE* texture;
    RHI_TEXTURE_DESC desc;
    E_RHI_RESOURCE_STATE initial_state;
    E_RHI_RESOURCE_STATE final_state;
    E_RHI_RESOURCE_STATE current_state;
    b8 written_in_graph;
    u32 pool_slot;
} RG_RESOURCE;

typedef struct RG_PASS {
    const char* name;
    PFN_rg_pass_execute execute;
    void* user_data;
    RG_RESOURCE_ACCESS accesses[RENDER_GRAPH_MAX_PASS_ACCESSES];
    u32 access_count;
    b8 has_side_effects;
    b8 culled;
    u32 pre_barrier_offset;
    u32 pre_barrier_count;
} RG_PASS;

typedef struct RENDER_GRAPH {
    RG_RESOURCE resources[RENDER_GRAPH_MAX_RESOURCES];
    u32 resource_count;

    RG_PASS passes[RENDER_GRAPH_MAX_PASSES];
    u32 pass_count;

    u32 execution_order[RENDER_GRAPH_MAX_PASSES];
    u32 execution_count;

    RG_BARRIER barriers[RENDER_GRAPH_MAX_BARRIERS];
    u32 barrier_count;

    RG_BARRIER epilogue_barriers[RENDER_GRAPH_MAX_RESOURCES];
    u32 epilogue_barrier_count;

    b8 compiled;

    PFN_rg_transition_callback transition_callback;
    void* transition_user_data;

    RG_POOLED_TEXTURE transient_pool[RENDER_GRAPH_MAX_POOLED_TEXTURES];
    u64 frame_index;
    PFN_rg_transient_create transient_create_callback;
    PFN_rg_transient_destroy transient_destroy_callback;
    void* transient_user_data;
} RENDER_GRAPH;

//START Render graph lifecycle.
YAPI void render_graph_init(RENDER_GRAPH* graph);
YAPI void render_graph_reset(RENDER_GRAPH* graph);
YAPI void render_graph_shutdown(RENDER_GRAPH* graph);
YAPI void render_graph_pool_clear(RENDER_GRAPH* graph);
YAPI void render_graph_set_transition_callback(RENDER_GRAPH* graph, PFN_rg_transition_callback callback, void* user_data);
YAPI void render_graph_set_transient_callbacks(RENDER_GRAPH* graph, PFN_rg_transient_create create_cb, PFN_rg_transient_destroy destroy_cb, void* user_data);
//END Render graph lifecycle.

//START Resource and pass declaration.
YAPI RG_RESOURCE_HANDLE render_graph_import_texture(
    RENDER_GRAPH* graph,
    const char* name,
    TEXTURE* texture,
    E_RHI_RESOURCE_STATE initial_state,
    E_RHI_RESOURCE_STATE final_state);

YAPI RG_RESOURCE_HANDLE render_graph_create_transient(
    RENDER_GRAPH* graph,
    const char* name,
    const RHI_TEXTURE_DESC* desc);

YAPI u32 render_graph_add_pass(
    RENDER_GRAPH* graph,
    const char* name,
    PFN_rg_pass_execute execute,
    void* user_data,
    b8 has_side_effects);

YAPI b8 render_graph_pass_read(RENDER_GRAPH* graph, u32 pass_index, RG_RESOURCE_HANDLE resource, E_RHI_RESOURCE_STATE required_state);
YAPI b8 render_graph_pass_write(RENDER_GRAPH* graph, u32 pass_index, RG_RESOURCE_HANDLE resource, E_RHI_RESOURCE_STATE required_state);
YAPI b8 render_graph_pass_read_write(RENDER_GRAPH* graph, u32 pass_index, RG_RESOURCE_HANDLE resource, E_RHI_RESOURCE_STATE required_state);
//END Resource and pass declaration.

//START Compilation and execution.
YAPI b8 render_graph_compile(RENDER_GRAPH* graph);
YAPI b8 render_graph_execute(RENDER_GRAPH* graph);
YAPI TEXTURE* render_graph_resource_texture_get(const RENDER_GRAPH* graph, RG_RESOURCE_HANDLE handle);
//END Compilation and execution.
