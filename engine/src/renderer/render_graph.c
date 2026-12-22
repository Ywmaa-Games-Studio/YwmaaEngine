#include "render_graph.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "renderer/renderer_frontend.h"

static b8 rg_access_is_write(E_RG_ACCESS_MODE mode) {
    return mode == RG_ACCESS_WRITE || mode == RG_ACCESS_READ_WRITE;
}

static b8 rg_format_is_depth(E_RHI_FORMAT format) {
    return format == RHI_FORMAT_D32_FLOAT ||
           format == RHI_FORMAT_D24_UNORM_S8_UINT ||
           format == RHI_FORMAT_D32_FLOAT_S8_UINT;
}

static b8 rg_desc_equals(const RHI_TEXTURE_DESC* a, const RHI_TEXTURE_DESC* b) {
    return a->type == b->type &&
           a->format == b->format &&
           a->width == b->width &&
           a->height == b->height &&
           a->mip_levels == b->mip_levels &&
           a->usage == b->usage;
}

static b8 rg_default_transient_create(const RHI_TEXTURE_DESC* desc, TEXTURE* out_texture, void* user_data) {
    (void)user_data;
    if (!desc || !out_texture) {
        return false;
    }
    yzero_memory(out_texture, sizeof(TEXTURE));
    out_texture->type = desc->type;
    out_texture->width = desc->width;
    out_texture->height = desc->height;
    out_texture->channel_count = 4;
    out_texture->generation = 0;
    out_texture->flags = TEXTURE_FLAG_IS_WRITEABLE;
    if (rg_format_is_depth(desc->format) || (desc->usage & RHI_TEXTURE_USAGE_DEPTH_STENCIL_BIT)) {
        out_texture->flags |= TEXTURE_FLAG_DEPTH;
    }
    renderer_texture_create_writeable(out_texture);
    return out_texture->internal_data != 0;
}

static void rg_default_transient_destroy(TEXTURE* texture, void* user_data) {
    (void)user_data;
    if (texture) {
        renderer_texture_destroy(texture);
    }
}

static b8 rg_pass_add_access(RENDER_GRAPH* graph, u32 pass_index, RG_RESOURCE_HANDLE resource, E_RG_ACCESS_MODE mode, E_RHI_RESOURCE_STATE required_state) {
    if (!graph || pass_index >= graph->pass_count) {
        PRINT_ERROR("rg_pass_add_access: invalid graph or pass index %u.", pass_index);
        return false;
    }
    if (!RG_HANDLE_IS_VALID(resource) || resource.id > graph->resource_count) {
        PRINT_ERROR("rg_pass_add_access: invalid resource handle %u.", resource.id);
        return false;
    }
    RG_PASS* pass = &graph->passes[pass_index];
    if (pass->access_count >= RENDER_GRAPH_MAX_PASS_ACCESSES) {
        PRINT_ERROR("rg_pass_add_access: pass '%s' exceeded max accesses (%u).", pass->name ? pass->name : "unnamed", RENDER_GRAPH_MAX_PASS_ACCESSES);
        return false;
    }

    RG_RESOURCE_ACCESS* access = &pass->accesses[pass->access_count++];
    access->resource = resource;
    access->mode = mode;
    access->required_state = required_state;
    graph->compiled = false;
    return true;
}

static void rg_emit_barrier(RENDER_GRAPH* graph, const RG_BARRIER* barrier) {
    if (!RG_HANDLE_IS_VALID(barrier->resource) || barrier->resource.id > graph->resource_count) {
        return;
    }
    RG_RESOURCE* res = &graph->resources[barrier->resource.id - 1];
    if (graph->transition_callback) {
        graph->transition_callback(res->texture, barrier->old_state, barrier->new_state, graph->transition_user_data);
    } else if (res->texture) {
        renderer_texture_transition(res->texture, barrier->old_state, barrier->new_state);
    }
}

void render_graph_init(RENDER_GRAPH* graph) {
    if (!graph) {
        return;
    }
    yzero_memory(graph, sizeof(RENDER_GRAPH));
}

void render_graph_reset(RENDER_GRAPH* graph) {
    if (!graph) {
        return;
    }
    yzero_memory(graph->resources, sizeof(graph->resources));
    graph->resource_count = 0;
    yzero_memory(graph->passes, sizeof(graph->passes));
    graph->pass_count = 0;
    yzero_memory(graph->execution_order, sizeof(graph->execution_order));
    graph->execution_count = 0;
    yzero_memory(graph->barriers, sizeof(graph->barriers));
    graph->barrier_count = 0;
    yzero_memory(graph->epilogue_barriers, sizeof(graph->epilogue_barriers));
    graph->epilogue_barrier_count = 0;
    graph->compiled = false;
}

void render_graph_pool_clear(RENDER_GRAPH* graph) {
    if (!graph) {
        return;
    }
    PFN_rg_transient_destroy destroy_cb = graph->transient_destroy_callback
        ? graph->transient_destroy_callback
        : rg_default_transient_destroy;
    for (u32 i = 0; i < RENDER_GRAPH_MAX_POOLED_TEXTURES; ++i) {
        RG_POOLED_TEXTURE* slot = &graph->transient_pool[i];
        if (slot->occupied) {
            destroy_cb(&slot->texture, graph->transient_user_data);
            yzero_memory(slot, sizeof(RG_POOLED_TEXTURE));
        }
    }
}

void render_graph_shutdown(RENDER_GRAPH* graph) {
    if (!graph) {
        return;
    }
    render_graph_pool_clear(graph);
    yzero_memory(graph, sizeof(RENDER_GRAPH));
}

void render_graph_set_transition_callback(RENDER_GRAPH* graph, PFN_rg_transition_callback callback, void* user_data) {
    if (!graph) {
        return;
    }
    graph->transition_callback = callback;
    graph->transition_user_data = user_data;
}

void render_graph_set_transient_callbacks(RENDER_GRAPH* graph, PFN_rg_transient_create create_cb, PFN_rg_transient_destroy destroy_cb, void* user_data) {
    if (!graph) {
        return;
    }
    graph->transient_create_callback = create_cb;
    graph->transient_destroy_callback = destroy_cb;
    graph->transient_user_data = user_data;
}

RG_RESOURCE_HANDLE render_graph_import_texture(
    RENDER_GRAPH* graph,
    const char* name,
    TEXTURE* texture,
    E_RHI_RESOURCE_STATE initial_state,
    E_RHI_RESOURCE_STATE final_state) {
    RG_RESOURCE_HANDLE invalid = {RG_HANDLE_INVALID_ID};
    if (!graph || graph->resource_count >= RENDER_GRAPH_MAX_RESOURCES) {
        PRINT_ERROR("render_graph_import_texture: graph is null or resource pool exhausted (%u).", RENDER_GRAPH_MAX_RESOURCES);
        return invalid;
    }

    u32 index = graph->resource_count++;
    RG_RESOURCE* res = &graph->resources[index];
    yzero_memory(res, sizeof(RG_RESOURCE));
    res->name = name;
    res->kind = RG_RESOURCE_KIND_IMPORTED;
    res->texture = texture;
    res->initial_state = initial_state;
    res->final_state = final_state;
    res->current_state = initial_state;
    res->pool_slot = INVALID_ID;
    graph->compiled = false;
    return (RG_RESOURCE_HANDLE){index + 1};
}

RG_RESOURCE_HANDLE render_graph_create_transient(
    RENDER_GRAPH* graph,
    const char* name,
    const RHI_TEXTURE_DESC* desc) {
    RG_RESOURCE_HANDLE invalid = {RG_HANDLE_INVALID_ID};
    if (!graph || !desc || graph->resource_count >= RENDER_GRAPH_MAX_RESOURCES) {
        PRINT_ERROR("render_graph_create_transient: invalid args or resource pool exhausted (%u).", RENDER_GRAPH_MAX_RESOURCES);
        return invalid;
    }

    u32 index = graph->resource_count++;
    RG_RESOURCE* res = &graph->resources[index];
    yzero_memory(res, sizeof(RG_RESOURCE));
    res->name = name;
    res->kind = RG_RESOURCE_KIND_TRANSIENT;
    res->desc = *desc;
    res->initial_state = RHI_RESOURCE_STATE_UNDEFINED;
    res->final_state = RHI_RESOURCE_STATE_UNDEFINED;
    res->current_state = RHI_RESOURCE_STATE_UNDEFINED;
    res->pool_slot = INVALID_ID;
    graph->compiled = false;
    return (RG_RESOURCE_HANDLE){index + 1};
}

u32 render_graph_add_pass(
    RENDER_GRAPH* graph,
    const char* name,
    PFN_rg_pass_execute execute,
    void* user_data,
    b8 has_side_effects) {
    if (!graph || graph->pass_count >= RENDER_GRAPH_MAX_PASSES) {
        PRINT_ERROR("render_graph_add_pass: graph is null or pass pool exhausted (%u).", RENDER_GRAPH_MAX_PASSES);
        return INVALID_ID;
    }

    u32 index = graph->pass_count++;
    RG_PASS* pass = &graph->passes[index];
    yzero_memory(pass, sizeof(RG_PASS));
    pass->name = name;
    pass->execute = execute;
    pass->user_data = user_data;
    pass->has_side_effects = has_side_effects;
    graph->compiled = false;
    return index;
}

b8 render_graph_pass_read(RENDER_GRAPH* graph, u32 pass_index, RG_RESOURCE_HANDLE resource, E_RHI_RESOURCE_STATE required_state) {
    return rg_pass_add_access(graph, pass_index, resource, RG_ACCESS_READ, required_state);
}

b8 render_graph_pass_write(RENDER_GRAPH* graph, u32 pass_index, RG_RESOURCE_HANDLE resource, E_RHI_RESOURCE_STATE required_state) {
    return rg_pass_add_access(graph, pass_index, resource, RG_ACCESS_WRITE, required_state);
}

b8 render_graph_pass_read_write(RENDER_GRAPH* graph, u32 pass_index, RG_RESOURCE_HANDLE resource, E_RHI_RESOURCE_STATE required_state) {
    return rg_pass_add_access(graph, pass_index, resource, RG_ACCESS_READ_WRITE, required_state);
}

b8 render_graph_compile(RENDER_GRAPH* graph) {
    if (!graph) {
        return false;
    }

    graph->compiled = false;
    graph->execution_count = 0;
    graph->barrier_count = 0;
    graph->epilogue_barrier_count = 0;

    u32 pass_count = graph->pass_count;
    if (pass_count == 0) {
        graph->compiled = true;
        return true;
    }

    //START Build pass dependency adjacency matrix (RAW, WAW, WAR).
    b8 adj[RENDER_GRAPH_MAX_PASSES][RENDER_GRAPH_MAX_PASSES];
    yzero_memory(adj, sizeof(adj));

    for (u32 r = 0; r < graph->resource_count; ++r) {
        u32 handle_id = r + 1;
        u32 writers[RENDER_GRAPH_MAX_PASSES];
        u32 writer_count = 0;
        u32 readers[RENDER_GRAPH_MAX_PASSES];
        u32 reader_count = 0;

        for (u32 p = 0; p < pass_count; ++p) {
            const RG_PASS* pass = &graph->passes[p];
            b8 reads = false;
            b8 writes = false;
            for (u32 a = 0; a < pass->access_count; ++a) {
                if (pass->accesses[a].resource.id == handle_id) {
                    if (rg_access_is_write(pass->accesses[a].mode)) {
                        writes = true;
                    } else {
                        reads = true;
                    }
                }
            }
            if (writes) {
                writers[writer_count++] = p;
            } else if (reads) {
                readers[reader_count++] = p;
            }
        }

        // Consecutive writers: WAW ordering in declaration order.
        for (u32 i = 1; i < writer_count; ++i) {
            adj[writers[i - 1]][writers[i]] = true;
        }

        // Pure readers: RAW from latest preceding writer (or first writer if declared out of order),
        // and WAR to subsequent writers that the reader does not depend on.
        for (u32 ri = 0; ri < reader_count; ++ri) {
            u32 rd = readers[ri];
            u32 producer = INVALID_ID;
            for (u32 wi = 0; wi < writer_count; ++wi) {
                if (writers[wi] < rd) {
                    producer = writers[wi];
                }
            }
            if (producer == INVALID_ID && writer_count > 0) {
                producer = writers[0];
            }
            if (producer != INVALID_ID && producer != rd) {
                adj[producer][rd] = true;
            }

            for (u32 wi = 0; wi < writer_count; ++wi) {
                u32 wr = writers[wi];
                if (wr > rd && wr != producer) {
                    adj[rd][wr] = true;
                }
            }
        }
    }
    //END Build pass dependency adjacency matrix.

    //START Deterministic topological sort (Kahn's algorithm, lowest pass index first).
    u32 in_degree[RENDER_GRAPH_MAX_PASSES];
    yzero_memory(in_degree, sizeof(in_degree));
    for (u32 src = 0; src < pass_count; ++src) {
        for (u32 dst = 0; dst < pass_count; ++dst) {
            if (adj[src][dst]) {
                in_degree[dst]++;
            }
        }
    }

    b8 visited[RENDER_GRAPH_MAX_PASSES];
    yzero_memory(visited, sizeof(visited));
    u32 sorted[RENDER_GRAPH_MAX_PASSES];
    u32 sorted_count = 0;

    while (sorted_count < pass_count) {
        u32 next = INVALID_ID;
        for (u32 p = 0; p < pass_count; ++p) {
            if (!visited[p] && in_degree[p] == 0) {
                next = p;
                break;
            }
        }
        if (next == INVALID_ID) {
            PRINT_ERROR("render_graph_compile: cycle detected among passes.");
            return false;
        }
        visited[next] = true;
        sorted[sorted_count++] = next;
        for (u32 dst = 0; dst < pass_count; ++dst) {
            if (adj[next][dst] && in_degree[dst] > 0) {
                in_degree[dst]--;
            }
        }
    }
    //END Deterministic topological sort.

    //START Dead-pass culling (backward reachability from side effects and imported writes).
    b8 alive[RENDER_GRAPH_MAX_PASSES];
    yzero_memory(alive, sizeof(alive));

    for (u32 p = 0; p < pass_count; ++p) {
        const RG_PASS* pass = &graph->passes[p];
        if (pass->has_side_effects) {
            alive[p] = true;
            continue;
        }
        for (u32 a = 0; a < pass->access_count; ++a) {
            const RG_RESOURCE_ACCESS* access = &pass->accesses[a];
            if (rg_access_is_write(access->mode)) {
                const RG_RESOURCE* res = &graph->resources[access->resource.id - 1];
                if (res->kind == RG_RESOURCE_KIND_IMPORTED) {
                    alive[p] = true;
                    break;
                }
            }
        }
    }

    b8 changed = true;
    while (changed) {
        changed = false;
        for (u32 dst = 0; dst < pass_count; ++dst) {
            if (!alive[dst]) {
                continue;
            }
            for (u32 src = 0; src < pass_count; ++src) {
                if (adj[src][dst] && !alive[src]) {
                    alive[src] = true;
                    changed = true;
                }
            }
        }
    }

    for (u32 i = 0; i < sorted_count; ++i) {
        u32 p = sorted[i];
        graph->passes[p].culled = !alive[p];
        graph->passes[p].pre_barrier_offset = 0;
        graph->passes[p].pre_barrier_count = 0;
        if (alive[p]) {
            graph->execution_order[graph->execution_count++] = p;
        }
    }
    //END Dead-pass culling.

    //START Transient texture pooling with frame-lifetime aliasing and TTL eviction.
    graph->frame_index++;
    for (u32 i = 0; i < RENDER_GRAPH_MAX_POOLED_TEXTURES; ++i) {
        graph->transient_pool[i].frame_pass_mask = 0;
    }

    PFN_rg_transient_create create_cb = graph->transient_create_callback
        ? graph->transient_create_callback
        : rg_default_transient_create;
    PFN_rg_transient_destroy destroy_cb = graph->transient_destroy_callback
        ? graph->transient_destroy_callback
        : rg_default_transient_destroy;

    for (u32 r = 0; r < graph->resource_count; ++r) {
        RG_RESOURCE* res = &graph->resources[r];
        if (res->kind != RG_RESOURCE_KIND_TRANSIENT) {
            continue;
        }
        u32 handle_id = r + 1;
        u32 first_exec = INVALID_ID;
        u32 last_exec = 0;
        for (u32 i = 0; i < graph->execution_count; ++i) {
            const RG_PASS* pass = &graph->passes[graph->execution_order[i]];
            for (u32 a = 0; a < pass->access_count; ++a) {
                if (pass->accesses[a].resource.id == handle_id) {
                    if (first_exec == INVALID_ID) {
                        first_exec = i;
                    }
                    last_exec = i;
                    break;
                }
            }
        }

        if (first_exec == INVALID_ID) {
            res->texture = 0;
            res->pool_slot = INVALID_ID;
            continue;
        }

        u32 span = last_exec - first_exec + 1;
        u32 range_mask = (span >= 32) ? 0xFFFFFFFFu : (((1u << span) - 1u) << first_exec);

        u32 chosen_slot = INVALID_ID;
        for (u32 s = 0; s < RENDER_GRAPH_MAX_POOLED_TEXTURES; ++s) {
            RG_POOLED_TEXTURE* slot = &graph->transient_pool[s];
            if (slot->occupied &&
                rg_desc_equals(&slot->desc, &res->desc) &&
                (slot->frame_pass_mask & range_mask) == 0) {
                chosen_slot = s;
                break;
            }
        }

        if (chosen_slot == INVALID_ID) {
            for (u32 s = 0; s < RENDER_GRAPH_MAX_POOLED_TEXTURES; ++s) {
                if (!graph->transient_pool[s].occupied) {
                    chosen_slot = s;
                    break;
                }
            }
            if (chosen_slot == INVALID_ID) {
                PRINT_ERROR("render_graph_compile: transient texture pool exhausted (%u).", RENDER_GRAPH_MAX_POOLED_TEXTURES);
                return false;
            }
            RG_POOLED_TEXTURE* slot = &graph->transient_pool[chosen_slot];
            yzero_memory(slot, sizeof(RG_POOLED_TEXTURE));
            if (!create_cb(&res->desc, &slot->texture, graph->transient_user_data)) {
                PRINT_ERROR("render_graph_compile: failed to allocate transient texture '%s'.", res->name ? res->name : "unnamed");
                return false;
            }
            slot->occupied = true;
            slot->desc = res->desc;
        }

        RG_POOLED_TEXTURE* slot = &graph->transient_pool[chosen_slot];
        slot->frame_pass_mask |= range_mask;
        slot->last_used_frame = graph->frame_index;
        res->texture = &slot->texture;
        res->pool_slot = chosen_slot;
    }

    for (u32 s = 0; s < RENDER_GRAPH_MAX_POOLED_TEXTURES; ++s) {
        RG_POOLED_TEXTURE* slot = &graph->transient_pool[s];
        if (slot->occupied &&
            slot->frame_pass_mask == 0 &&
            (graph->frame_index - slot->last_used_frame) >= RENDER_GRAPH_TRANSIENT_IDLE_TTL) {
            destroy_cb(&slot->texture, graph->transient_user_data);
            yzero_memory(slot, sizeof(RG_POOLED_TEXTURE));
        }
    }
    //END Transient texture pooling.

    //START Barrier planning.
    for (u32 r = 0; r < graph->resource_count; ++r) {
        graph->resources[r].current_state = graph->resources[r].initial_state;
        graph->resources[r].written_in_graph = false;
    }

    for (u32 i = 0; i < graph->execution_count; ++i) {
        u32 p = graph->execution_order[i];
        RG_PASS* pass = &graph->passes[p];
        pass->pre_barrier_offset = graph->barrier_count;

        for (u32 a = 0; a < pass->access_count; ++a) {
            const RG_RESOURCE_ACCESS* access = &pass->accesses[a];
            RG_RESOURCE* res = &graph->resources[access->resource.id - 1];
            b8 is_write = rg_access_is_write(access->mode);

            if (res->current_state != access->required_state || (res->written_in_graph && is_write)) {
                if (graph->barrier_count >= RENDER_GRAPH_MAX_BARRIERS) {
                    PRINT_ERROR("render_graph_compile: barrier pool exhausted (%u).", RENDER_GRAPH_MAX_BARRIERS);
                    return false;
                }
                RG_BARRIER* barrier = &graph->barriers[graph->barrier_count++];
                barrier->resource = access->resource;
                barrier->old_state = res->current_state;
                barrier->new_state = access->required_state;
            }

            res->current_state = access->required_state;
            if (is_write) {
                res->written_in_graph = true;
            }
        }

        pass->pre_barrier_count = graph->barrier_count - pass->pre_barrier_offset;
    }

    // Epilogue barriers for imported resources needing a specific final state.
    for (u32 r = 0; r < graph->resource_count; ++r) {
        RG_RESOURCE* res = &graph->resources[r];
        if (res->kind == RG_RESOURCE_KIND_IMPORTED &&
            res->final_state != RHI_RESOURCE_STATE_UNDEFINED &&
            res->current_state != res->final_state) {
            RG_BARRIER* barrier = &graph->epilogue_barriers[graph->epilogue_barrier_count++];
            barrier->resource = (RG_RESOURCE_HANDLE){r + 1};
            barrier->old_state = res->current_state;
            barrier->new_state = res->final_state;
            res->current_state = res->final_state;
        }
    }
    //END Barrier planning.

    graph->compiled = true;
    return true;
}

b8 render_graph_execute(RENDER_GRAPH* graph) {
    if (!graph || !graph->compiled) {
        PRINT_ERROR("render_graph_execute: graph is null or not compiled.");
        return false;
    }

    for (u32 i = 0; i < graph->execution_count; ++i) {
        u32 p = graph->execution_order[i];
        const RG_PASS* pass = &graph->passes[p];

        for (u32 b = 0; b < pass->pre_barrier_count; ++b) {
            rg_emit_barrier(graph, &graph->barriers[pass->pre_barrier_offset + b]);
        }

        if (pass->execute) {
            if (!pass->execute(graph, p, pass->user_data)) {
                PRINT_ERROR("render_graph_execute: pass '%s' failed.", pass->name ? pass->name : "unnamed");
                return false;
            }
        }
    }

    for (u32 b = 0; b < graph->epilogue_barrier_count; ++b) {
        rg_emit_barrier(graph, &graph->epilogue_barriers[b]);
    }

    return true;
}

TEXTURE* render_graph_resource_texture_get(const RENDER_GRAPH* graph, RG_RESOURCE_HANDLE handle) {
    if (!graph || !RG_HANDLE_IS_VALID(handle) || handle.id > graph->resource_count) {
        return 0;
    }
    return graph->resources[handle.id - 1].texture;
}
