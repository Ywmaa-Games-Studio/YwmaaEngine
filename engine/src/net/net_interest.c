#include "net/net_interest.h"

#ifdef YNET_DISABLED

b8 net_interest_is_available(void) {
    return false;
}

NET_INTEREST_CONTEXT* net_interest_create(const NET_INTEREST_CONFIG* config) {
    (void)config;
    return 0;
}

void net_interest_destroy(NET_INTEREST_CONTEXT* ctx) {
    (void)ctx;
}

b8 net_interest_set_client_observer(
    NET_INTEREST_CONTEXT* ctx,
    YNET_PEER_HANDLE client_peer,
    Vector3 position,
    f32 radius_scale) {
    (void)ctx;
    (void)client_peer;
    (void)position;
    (void)radius_scale;
    return false;
}

void net_interest_clear_client_observer(NET_INTEREST_CONTEXT* ctx, YNET_PEER_HANDLE client_peer) {
    (void)ctx;
    (void)client_peer;
}

b8 net_interest_set_entity_position(NET_INTEREST_CONTEXT* ctx, NET_ID net_id, Vector3 position) {
    (void)ctx;
    (void)net_id;
    (void)position;
    return false;
}

b8 net_interest_set_entity_override(
    NET_INTEREST_CONTEXT* ctx,
    NET_ID net_id,
    const NET_INTEREST_ENTITY_OVERRIDE* ov) {
    (void)ctx;
    (void)net_id;
    (void)ov;
    return false;
}

void net_interest_clear_entity_override(NET_INTEREST_CONTEXT* ctx, NET_ID net_id) {
    (void)ctx;
    (void)net_id;
}

void net_interest_evaluate(NET_INTEREST_CONTEXT* ctx, f64 now_s) {
    (void)ctx;
    (void)now_s;
}

b8 net_interest_is_visible(const NET_INTEREST_CONTEXT* ctx, YNET_PEER_HANDLE client_peer, NET_ID net_id) {
    (void)ctx;
    (void)client_peer;
    (void)net_id;
    return false;
}

b8 net_interest_is_visible_slot(const NET_INTEREST_CONTEXT* ctx, u32 client_slot, u32 entity_slot) {
    (void)ctx;
    (void)client_slot;
    (void)entity_slot;
    return false;
}

f32 net_interest_get_priority(const NET_INTEREST_CONTEXT* ctx, u32 client_slot, u32 entity_slot) {
    (void)ctx;
    (void)client_slot;
    (void)entity_slot;
    return 0.0f;
}

f32 net_interest_send_threshold(const NET_INTEREST_CONTEXT* ctx) {
    (void)ctx;
    return 0.0f;
}

void net_interest_on_entity_sent(NET_INTEREST_CONTEXT* ctx, u32 client_slot, u32 entity_slot) {
    (void)ctx;
    (void)client_slot;
    (void)entity_slot;
}

void net_interest_note_throttled(NET_INTEREST_CONTEXT* ctx) {
    (void)ctx;
}

void net_interest_on_peer_disconnected(NET_INTEREST_CONTEXT* ctx, YNET_PEER_HANDLE client_peer) {
    (void)ctx;
    (void)client_peer;
}

u32 net_interest_query_radius(
    const NET_INTEREST_CONTEXT* ctx,
    Vector3 center,
    f32 radius,
    NET_ID* out_ids,
    u32 max_ids) {
    (void)ctx;
    (void)center;
    (void)radius;
    (void)out_ids;
    (void)max_ids;
    return 0U;
}

void net_interest_stats(const NET_INTEREST_CONTEXT* ctx, NET_INTEREST_STATS* out_stats) {
    (void)ctx;
    if (out_stats) *out_stats = (NET_INTEREST_STATS){0};
}

#else  // !YNET_DISABLED

#include "core/ymemory.h"

#include <math.h>
#include <string.h>

#define NI_DEFAULT_ENTER_RADIUS 50.0f
#define NI_DEFAULT_EXIT_FACTOR 1.2f
#define NI_DEFAULT_NEAR_FACTOR 0.25f
#define NI_DEFAULT_MIN_DIST_PRIO 0.15f
#define NI_DEFAULT_MOVING_BOOST 2.0f
#define NI_DEFAULT_MOVING_THRESHOLD 0.05f
#define NI_DEFAULT_OWNER_BOOST 2.0f
#define NI_DEFAULT_SEND_THRESHOLD 1.0f
#define NI_MAX_ACCUM_PRIO 1000.0f
#define NI_GRID_MAX_SPAN 4

static inline u32 ni_next_pow2(u32 v) {
    if (v <= 1U) return 1U;
    v--;
    v |= v >> 1;
    v |= v >> 2;
    v |= v >> 4;
    v |= v >> 8;
    v |= v >> 16;
    return v + 1U;
}

static inline b8 ni_vec3_finite(Vector3 v) {
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

static inline u32 ni_cell_hash(i32 x, i32 y, i32 z) {
    u32 h = (u32)x * 73856093U;
    h ^= (u32)y * 19349663U;
    h ^= (u32)z * 83492791U;
    return h;
}

static inline i32 ni_cell_coord(f32 v, f32 inv_cell_size) {
    return (i32)floorf(v * inv_cell_size);
}

static inline f32 ni_distance(Vector3 a, Vector3 b, b8 use_2d_xz) {
    f32 dx = a.x - b.x;
    f32 dz = a.z - b.z;
    if (use_2d_xz) {
        return sqrtf(dx * dx + dz * dz);
    }
    f32 dy = a.y - b.y;
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

static void* ni_alloc(const ALLOCATOR* alloc, u64 size, u32 align) {
    if (size == 0) return 0;
    return allocator_allocate(alloc, size, align ? align : 8U, MEMORY_TAG_NET);
}

static void ni_free(const ALLOCATOR* alloc, void* ptr, u64 old_size) {
    if (ptr) allocator_free(alloc, ptr, old_size);
}

struct NET_INTEREST_CONTEXT {
    ALLOCATOR allocator;
    NET_REPL_CONTEXT* repl;
    u32 max_entities;
    u32 max_clients;

    f32 default_enter_radius;
    f32 default_exit_radius;
    f32 cell_size;
    f32 inv_cell_size;
    f32 near_radius;
    f32 min_distance_priority;
    f32 moving_priority_boost;
    f32 moving_speed_threshold;
    f32 owner_priority_boost;
    f32 priority_send_threshold;
    b8 use_2d_xz;
    b8 allow_owner_cull;

    PFN_NET_INTEREST_GET_POSITION get_position;
    PFN_NET_INTEREST_FILTER custom_filter;
    void* user_data;

    // Per-entity state [max_entities]
    u32* ent_gen;
    Vector3* ent_pos;
    Vector3* ent_prev_pos;
    b8* ent_has_pos;
    b8* ent_has_prev_pos;
    b8* ent_moving;
    NET_INTEREST_ENTITY_OVERRIDE* ent_ov;
    i32* ent_cell_x;
    i32* ent_cell_y;
    i32* ent_cell_z;
    i32* grid_next;
    u32* global_list;
    u32 global_count;
    u32* spatial_list;
    u32 spatial_count;
    f32 max_active_enter_radius;

    // Spatial hash grid [grid_bucket_count]
    i32* grid_heads;
    u32 grid_bucket_count;
    u32 grid_mask;

    // Per-client state [max_clients]
    YNET_PEER_HANDLE* client_peers;
    Vector3* client_obs_pos;
    f32* client_radius_scale;
    b8* client_has_obs;
    YNET_PEER_HANDLE* active_peers_scratch;

    // Per-pair visibility and priority [max_clients * max_entities]
    u32* vis_gen;
    f32* priority_accum;

    // Candidate deduplication scratch [max_entities]
    u32* cand_mark;
    u32* cand_list;
    u32 mark_epoch;

    NET_INTEREST_STATS stats;
};

static void ni_clear_entity_pair_column(NET_INTEREST_CONTEXT* ctx, u32 e) {
    for (u32 c = 0; c < ctx->max_clients; ++c) {
        u64 pidx = (u64)c * ctx->max_entities + e;
        ctx->vis_gen[pidx] = 0U;
        ctx->priority_accum[pidx] = 0.0f;
    }
}

static void ni_clear_client_row(NET_INTEREST_CONTEXT* ctx, u32 c) {
    u64 base = (u64)c * ctx->max_entities;
    memset(&ctx->vis_gen[base], 0, sizeof(u32) * ctx->max_entities);
    memset(&ctx->priority_accum[base], 0, sizeof(f32) * ctx->max_entities);
    ctx->client_has_obs[c] = false;
    ctx->client_obs_pos[c] = (Vector3){0.0f, 0.0f, 0.0f};
    ctx->client_radius_scale[c] = 1.0f;
}

static void ni_reset_entity_override(NET_INTEREST_ENTITY_OVERRIDE* ov) {
    memset(ov, 0, sizeof(*ov));
}

static void ni_mark_candidate(NET_INTEREST_CONTEXT* ctx, u32 e, u32* io_count) {
    if (ctx->cand_mark[e] == ctx->mark_epoch) return;
    ctx->cand_mark[e] = ctx->mark_epoch;
    ctx->cand_list[(*io_count)++] = e;
}

b8 net_interest_is_available(void) {
    return true;
}

NET_INTEREST_CONTEXT* net_interest_create(const NET_INTEREST_CONFIG* config) {
    if (!config || !config->repl || !net_repl_is_server(config->repl)) return 0;

    ALLOCATOR alloc = config->allocator;
    if (!alloc.vtable && alloc.default_tag == 0) {
        alloc = allocator_heap(MEMORY_TAG_NET);
    }

    u32 max_entities = net_repl_max_entities(config->repl);
    u32 max_clients = net_repl_max_clients(config->repl);
    if (max_entities == 0U || max_clients == 0U) return 0;

    NET_INTEREST_CONTEXT* ctx = (NET_INTEREST_CONTEXT*)ni_alloc(&alloc, sizeof(NET_INTEREST_CONTEXT), 16U);
    if (!ctx) return 0;

    ctx->allocator = alloc;
    ctx->repl = config->repl;
    ctx->max_entities = max_entities;
    ctx->max_clients = max_clients;

    f32 enter_r = (config->default_enter_radius > 0.0f && isfinite(config->default_enter_radius))
                      ? config->default_enter_radius
                      : NI_DEFAULT_ENTER_RADIUS;
    f32 exit_r = (config->default_exit_radius > 0.0f && isfinite(config->default_exit_radius))
                     ? config->default_exit_radius
                     : enter_r * NI_DEFAULT_EXIT_FACTOR;
    if (exit_r < enter_r) exit_r = enter_r;

    f32 cell_sz = (config->cell_size > 0.0f && isfinite(config->cell_size)) ? config->cell_size : enter_r;
    f32 near_r = (config->near_radius > 0.0f && isfinite(config->near_radius))
                     ? config->near_radius
                     : enter_r * NI_DEFAULT_NEAR_FACTOR;
    if (near_r > exit_r) near_r = exit_r;

    f32 min_prio = (config->min_distance_priority > 0.0f && isfinite(config->min_distance_priority))
                       ? config->min_distance_priority
                       : NI_DEFAULT_MIN_DIST_PRIO;
    if (min_prio > 1.0f) min_prio = 1.0f;

    ctx->default_enter_radius = enter_r;
    ctx->default_exit_radius = exit_r;
    ctx->cell_size = cell_sz;
    ctx->inv_cell_size = 1.0f / cell_sz;
    ctx->near_radius = near_r;
    ctx->min_distance_priority = min_prio;
    ctx->moving_priority_boost = (config->moving_priority_boost > 0.0f && isfinite(config->moving_priority_boost))
                                     ? config->moving_priority_boost
                                     : NI_DEFAULT_MOVING_BOOST;
    ctx->moving_speed_threshold = (config->moving_speed_threshold > 0.0f && isfinite(config->moving_speed_threshold))
                                      ? config->moving_speed_threshold
                                      : NI_DEFAULT_MOVING_THRESHOLD;
    ctx->owner_priority_boost = (config->owner_priority_boost > 0.0f && isfinite(config->owner_priority_boost))
                                    ? config->owner_priority_boost
                                    : NI_DEFAULT_OWNER_BOOST;
    ctx->priority_send_threshold = (config->priority_send_threshold > 0.0f && isfinite(config->priority_send_threshold))
                                       ? config->priority_send_threshold
                                       : NI_DEFAULT_SEND_THRESHOLD;
    ctx->use_2d_xz = config->use_2d_xz;
    ctx->allow_owner_cull = config->allow_owner_cull;
    ctx->get_position = config->get_position;
    ctx->custom_filter = config->custom_filter;
    ctx->user_data = config->user_data;

    u32 bucket_count = ni_next_pow2(max_entities * 2U);
    if (bucket_count < 64U) bucket_count = 64U;
    ctx->grid_bucket_count = bucket_count;
    ctx->grid_mask = bucket_count - 1U;

    u64 pair_count = (u64)max_clients * (u64)max_entities;

    ctx->ent_gen = (u32*)ni_alloc(&alloc, sizeof(u32) * max_entities, 8U);
    ctx->ent_pos = (Vector3*)ni_alloc(&alloc, sizeof(Vector3) * max_entities, 8U);
    ctx->ent_prev_pos = (Vector3*)ni_alloc(&alloc, sizeof(Vector3) * max_entities, 8U);
    ctx->ent_has_pos = (b8*)ni_alloc(&alloc, sizeof(b8) * max_entities, 8U);
    ctx->ent_has_prev_pos = (b8*)ni_alloc(&alloc, sizeof(b8) * max_entities, 8U);
    ctx->ent_moving = (b8*)ni_alloc(&alloc, sizeof(b8) * max_entities, 8U);
    ctx->ent_ov = (NET_INTEREST_ENTITY_OVERRIDE*)ni_alloc(&alloc, sizeof(NET_INTEREST_ENTITY_OVERRIDE) * max_entities, 8U);
    ctx->ent_cell_x = (i32*)ni_alloc(&alloc, sizeof(i32) * max_entities, 8U);
    ctx->ent_cell_y = (i32*)ni_alloc(&alloc, sizeof(i32) * max_entities, 8U);
    ctx->ent_cell_z = (i32*)ni_alloc(&alloc, sizeof(i32) * max_entities, 8U);
    ctx->grid_next = (i32*)ni_alloc(&alloc, sizeof(i32) * max_entities, 8U);
    ctx->global_list = (u32*)ni_alloc(&alloc, sizeof(u32) * max_entities, 8U);
    ctx->spatial_list = (u32*)ni_alloc(&alloc, sizeof(u32) * max_entities, 8U);
    ctx->grid_heads = (i32*)ni_alloc(&alloc, sizeof(i32) * bucket_count, 8U);

    ctx->client_peers = (YNET_PEER_HANDLE*)ni_alloc(&alloc, sizeof(YNET_PEER_HANDLE) * max_clients, 8U);
    ctx->client_obs_pos = (Vector3*)ni_alloc(&alloc, sizeof(Vector3) * max_clients, 8U);
    ctx->client_radius_scale = (f32*)ni_alloc(&alloc, sizeof(f32) * max_clients, 8U);
    ctx->client_has_obs = (b8*)ni_alloc(&alloc, sizeof(b8) * max_clients, 8U);
    ctx->active_peers_scratch = (YNET_PEER_HANDLE*)ni_alloc(&alloc, sizeof(YNET_PEER_HANDLE) * max_clients, 8U);

    ctx->vis_gen = (u32*)ni_alloc(&alloc, sizeof(u32) * pair_count, 8U);
    ctx->priority_accum = (f32*)ni_alloc(&alloc, sizeof(f32) * pair_count, 8U);

    ctx->cand_mark = (u32*)ni_alloc(&alloc, sizeof(u32) * max_entities, 8U);
    ctx->cand_list = (u32*)ni_alloc(&alloc, sizeof(u32) * max_entities, 8U);

    if (!ctx->ent_gen || !ctx->ent_pos || !ctx->ent_prev_pos || !ctx->ent_has_pos ||
        !ctx->ent_has_prev_pos || !ctx->ent_moving || !ctx->ent_ov ||
        !ctx->ent_cell_x || !ctx->ent_cell_y || !ctx->ent_cell_z || !ctx->grid_next ||
        !ctx->global_list || !ctx->spatial_list || !ctx->grid_heads ||
        !ctx->client_peers || !ctx->client_obs_pos || !ctx->client_radius_scale ||
        !ctx->client_has_obs || !ctx->active_peers_scratch ||
        !ctx->vis_gen || !ctx->priority_accum || !ctx->cand_mark || !ctx->cand_list) {
        net_interest_destroy(ctx);
        return 0;
    }

    for (u32 c = 0; c < max_clients; ++c) {
        ctx->client_radius_scale[c] = 1.0f;
    }
    memset(ctx->grid_heads, 0xFF, sizeof(i32) * bucket_count);
    memset(ctx->grid_next, 0xFF, sizeof(i32) * max_entities);

    return ctx;
}

void net_interest_destroy(NET_INTEREST_CONTEXT* ctx) {
    if (!ctx) return;
    ALLOCATOR alloc = ctx->allocator;
    u32 max_entities = ctx->max_entities;
    u32 max_clients = ctx->max_clients;
    u32 bucket_count = ctx->grid_bucket_count;
    u64 pair_count = (u64)max_clients * (u64)max_entities;

    ni_free(&alloc, ctx->cand_list, sizeof(u32) * max_entities);
    ni_free(&alloc, ctx->cand_mark, sizeof(u32) * max_entities);
    ni_free(&alloc, ctx->priority_accum, sizeof(f32) * pair_count);
    ni_free(&alloc, ctx->vis_gen, sizeof(u32) * pair_count);
    ni_free(&alloc, ctx->active_peers_scratch, sizeof(YNET_PEER_HANDLE) * max_clients);
    ni_free(&alloc, ctx->client_has_obs, sizeof(b8) * max_clients);
    ni_free(&alloc, ctx->client_radius_scale, sizeof(f32) * max_clients);
    ni_free(&alloc, ctx->client_obs_pos, sizeof(Vector3) * max_clients);
    ni_free(&alloc, ctx->client_peers, sizeof(YNET_PEER_HANDLE) * max_clients);
    ni_free(&alloc, ctx->grid_heads, sizeof(i32) * bucket_count);
    ni_free(&alloc, ctx->spatial_list, sizeof(u32) * max_entities);
    ni_free(&alloc, ctx->global_list, sizeof(u32) * max_entities);
    ni_free(&alloc, ctx->grid_next, sizeof(i32) * max_entities);
    ni_free(&alloc, ctx->ent_cell_z, sizeof(i32) * max_entities);
    ni_free(&alloc, ctx->ent_cell_y, sizeof(i32) * max_entities);
    ni_free(&alloc, ctx->ent_cell_x, sizeof(i32) * max_entities);
    ni_free(&alloc, ctx->ent_ov, sizeof(NET_INTEREST_ENTITY_OVERRIDE) * max_entities);
    ni_free(&alloc, ctx->ent_moving, sizeof(b8) * max_entities);
    ni_free(&alloc, ctx->ent_has_prev_pos, sizeof(b8) * max_entities);
    ni_free(&alloc, ctx->ent_has_pos, sizeof(b8) * max_entities);
    ni_free(&alloc, ctx->ent_prev_pos, sizeof(Vector3) * max_entities);
    ni_free(&alloc, ctx->ent_pos, sizeof(Vector3) * max_entities);
    ni_free(&alloc, ctx->ent_gen, sizeof(u32) * max_entities);
    ni_free(&alloc, ctx, sizeof(NET_INTEREST_CONTEXT));
}

b8 net_interest_set_client_observer(
    NET_INTEREST_CONTEXT* ctx,
    YNET_PEER_HANDLE client_peer,
    Vector3 position,
    f32 radius_scale) {
    if (!ctx || !ni_vec3_finite(position)) return false;
    u32 slot = 0;
    if (!net_repl_client_slot(ctx->repl, client_peer, &slot) || slot >= ctx->max_clients) return false;
    if (!ynet_peer_handle_equals(ctx->client_peers[slot], client_peer)) {
        ni_clear_client_row(ctx, slot);
        ctx->client_peers[slot] = client_peer;
    }
    ctx->client_obs_pos[slot] = position;
    ctx->client_radius_scale[slot] = (radius_scale > 0.0f && isfinite(radius_scale)) ? radius_scale : 1.0f;
    ctx->client_has_obs[slot] = true;
    return true;
}

void net_interest_clear_client_observer(NET_INTEREST_CONTEXT* ctx, YNET_PEER_HANDLE client_peer) {
    if (!ctx) return;
    u32 slot = 0;
    if (!net_repl_client_slot(ctx->repl, client_peer, &slot) || slot >= ctx->max_clients) return;
    ctx->client_has_obs[slot] = false;
    ctx->client_obs_pos[slot] = (Vector3){0.0f, 0.0f, 0.0f};
    ctx->client_radius_scale[slot] = 1.0f;
}

static b8 ni_sync_entity_slot(NET_INTEREST_CONTEXT* ctx, NET_ID net_id) {
    if (!net_id_is_valid(net_id) || net_id.index >= ctx->max_entities) return false;
    NET_ID live = net_repl_slot_net_id(ctx->repl, net_id.index);
    if (!net_id_equals(live, net_id)) return false;
    if (ctx->ent_gen[net_id.index] != net_id.generation) {
        ni_reset_entity_override(&ctx->ent_ov[net_id.index]);
        ctx->ent_has_pos[net_id.index] = false;
        ctx->ent_has_prev_pos[net_id.index] = false;
        ctx->ent_moving[net_id.index] = false;
        ni_clear_entity_pair_column(ctx, net_id.index);
        ctx->ent_gen[net_id.index] = net_id.generation;
    }
    return true;
}

b8 net_interest_set_entity_position(NET_INTEREST_CONTEXT* ctx, NET_ID net_id, Vector3 position) {
    if (!ctx || !ni_vec3_finite(position)) return false;
    if (!ni_sync_entity_slot(ctx, net_id)) return false;
    ctx->ent_pos[net_id.index] = position;
    ctx->ent_has_pos[net_id.index] = true;
    return true;
}

b8 net_interest_set_entity_override(
    NET_INTEREST_CONTEXT* ctx,
    NET_ID net_id,
    const NET_INTEREST_ENTITY_OVERRIDE* ov) {
    if (!ctx || !ov) return false;
    if (!ni_sync_entity_slot(ctx, net_id)) return false;
    NET_INTEREST_ENTITY_OVERRIDE clean = *ov;
    if (clean.enter_radius < 0.0f || !isfinite(clean.enter_radius)) clean.enter_radius = 0.0f;
    if (clean.exit_radius < 0.0f || !isfinite(clean.exit_radius)) clean.exit_radius = 0.0f;
    if (clean.enter_radius > 0.0f && clean.exit_radius > 0.0f && clean.exit_radius < clean.enter_radius) {
        clean.exit_radius = clean.enter_radius;
    }
    if (clean.base_priority < 0.0f || !isfinite(clean.base_priority)) clean.base_priority = 0.0f;
    ctx->ent_ov[net_id.index] = clean;
    return true;
}

void net_interest_clear_entity_override(NET_INTEREST_CONTEXT* ctx, NET_ID net_id) {
    if (!ctx || !net_id_is_valid(net_id) || net_id.index >= ctx->max_entities) return;
    if (ctx->ent_gen[net_id.index] == net_id.generation) {
        ni_reset_entity_override(&ctx->ent_ov[net_id.index]);
    }
}

void net_interest_on_peer_disconnected(NET_INTEREST_CONTEXT* ctx, YNET_PEER_HANDLE client_peer) {
    if (!ctx || !ynet_peer_handle_is_valid(client_peer)) return;
    for (u32 c = 0; c < ctx->max_clients; ++c) {
        if (ynet_peer_handle_equals(ctx->client_peers[c], client_peer)) {
            ni_clear_client_row(ctx, c);
            ctx->client_peers[c] = YNET_PEER_HANDLE_INVALID;
        }
    }
}

static void ni_entity_radii(
    const NET_INTEREST_CONTEXT* ctx,
    u32 e,
    f32* out_enter,
    f32* out_exit,
    f32* out_base_prio) {
    const NET_INTEREST_ENTITY_OVERRIDE* ov = &ctx->ent_ov[e];
    f32 enter_r = ov->enter_radius > 0.0f ? ov->enter_radius : ctx->default_enter_radius;
    f32 exit_r = ov->exit_radius > 0.0f ? ov->exit_radius
                                        : (ov->enter_radius > 0.0f ? enter_r * NI_DEFAULT_EXIT_FACTOR : ctx->default_exit_radius);
    if (exit_r < enter_r) exit_r = enter_r;
    if (out_enter) *out_enter = enter_r;
    if (out_exit) *out_exit = exit_r;
    if (out_base_prio) *out_base_prio = ov->base_priority > 0.0f ? ov->base_priority : 1.0f;
}

void net_interest_evaluate(NET_INTEREST_CONTEXT* ctx, f64 now_s) {
    (void)now_s;
    if (!ctx) return;

    const YWORLD* world = net_repl_world(ctx->repl);
    memset(ctx->grid_heads, 0xFF, sizeof(i32) * ctx->grid_bucket_count);
    ctx->global_count = 0U;
    ctx->spatial_count = 0U;
    ctx->max_active_enter_radius = ctx->default_enter_radius;

    // 1. Update entity positions, motion flags, and rebuild spatial hash grid.
    for (u32 e = 0; e < ctx->max_entities; ++e) {
        NET_ID nid = net_repl_slot_net_id(ctx->repl, e);
        if (!net_id_is_valid(nid)) {
            if (ctx->ent_gen[e] != 0U) {
                ctx->ent_gen[e] = 0U;
                ctx->ent_has_pos[e] = false;
                ctx->ent_has_prev_pos[e] = false;
                ctx->ent_moving[e] = false;
                ni_reset_entity_override(&ctx->ent_ov[e]);
                ni_clear_entity_pair_column(ctx, e);
            }
            ctx->grid_next[e] = -1;
            continue;
        }

        if (ctx->ent_gen[e] != nid.generation) {
            ctx->ent_gen[e] = nid.generation;
            ctx->ent_has_pos[e] = false;
            ctx->ent_has_prev_pos[e] = false;
            ctx->ent_moving[e] = false;
            ni_reset_entity_override(&ctx->ent_ov[e]);
            ni_clear_entity_pair_column(ctx, e);
        }

        if (ctx->get_position) {
            ENTITY_HANDLE eh = net_repl_resolve(ctx->repl, nid);
            Vector3 pos = {0};
            if (entity_handle_is_valid(eh) && ctx->get_position(world, nid, eh, &pos, ctx->user_data) && ni_vec3_finite(pos)) {
                ctx->ent_pos[e] = pos;
                ctx->ent_has_pos[e] = true;
            }
        }

        if (ctx->ent_has_pos[e]) {
            if (ctx->ent_has_prev_pos[e]) {
                f32 step_dist = ni_distance(ctx->ent_pos[e], ctx->ent_prev_pos[e], ctx->use_2d_xz);
                ctx->ent_moving[e] = (step_dist > ctx->moving_speed_threshold);
            } else {
                ctx->ent_moving[e] = false;
            }
            ctx->ent_prev_pos[e] = ctx->ent_pos[e];
            ctx->ent_has_prev_pos[e] = true;
        } else {
            ctx->ent_moving[e] = false;
            ctx->ent_has_prev_pos[e] = false;
        }

        NET_INTEREST_POLICY policy = ctx->ent_ov[e].policy;
        YNET_PEER_HANDLE owner = net_repl_get_owner(ctx->repl, nid);
        b8 is_global = (policy == NET_INTEREST_POLICY_ALWAYS) ||
                       (policy == NET_INTEREST_POLICY_OWNER_ONLY) ||
                       (!ctx->allow_owner_cull && ynet_peer_handle_is_valid(owner)) ||
                       (ctx->custom_filter != 0);

        if (is_global) {
            ctx->global_list[ctx->global_count++] = e;
        }

        if (policy == NET_INTEREST_POLICY_SPATIAL && ctx->ent_has_pos[e]) {
            f32 enter_r = 0.0f;
            ni_entity_radii(ctx, e, &enter_r, 0, 0);
            if (enter_r > ctx->max_active_enter_radius) {
                ctx->max_active_enter_radius = enter_r;
            }
            i32 cx = ni_cell_coord(ctx->ent_pos[e].x, ctx->inv_cell_size);
            i32 cy = ctx->use_2d_xz ? 0 : ni_cell_coord(ctx->ent_pos[e].y, ctx->inv_cell_size);
            i32 cz = ni_cell_coord(ctx->ent_pos[e].z, ctx->inv_cell_size);
            u32 bucket = ni_cell_hash(cx, cy, cz) & ctx->grid_mask;
            ctx->ent_cell_x[e] = cx;
            ctx->ent_cell_y[e] = cy;
            ctx->ent_cell_z[e] = cz;
            ctx->grid_next[e] = ctx->grid_heads[bucket];
            ctx->grid_heads[bucket] = (i32)e;
            ctx->spatial_list[ctx->spatial_count++] = e;
            ctx->stats.grid_insertions++;
        } else {
            ctx->grid_next[e] = -1;
        }
    }

    // 2. Evaluate visibility & accumulate priorities per connected client.
    u32 visible_pairs = 0U;
    u32 peer_count = net_repl_connected_clients(ctx->repl, ctx->active_peers_scratch, ctx->max_clients);

    for (u32 pi = 0; pi < peer_count; ++pi) {
        YNET_PEER_HANDLE peer = ctx->active_peers_scratch[pi];
        u32 c = 0;
        if (!net_repl_client_slot(ctx->repl, peer, &c) || c >= ctx->max_clients) continue;

        if (!ynet_peer_handle_equals(ctx->client_peers[c], peer)) {
            ni_clear_client_row(ctx, c);
            ctx->client_peers[c] = peer;
        }

        ctx->mark_epoch++;
        if (ctx->mark_epoch == 0U) {
            memset(ctx->cand_mark, 0, sizeof(u32) * ctx->max_entities);
            ctx->mark_epoch = 1U;
        }
        u32 cand_count = 0U;
        u64 row_base = (u64)c * ctx->max_entities;

        // Always evaluate currently visible entities so exits happen immediately even after teleports.
        for (u32 e = 0; e < ctx->max_entities; ++e) {
            if (ctx->ent_gen[e] != 0U && ctx->vis_gen[row_base + e] == ctx->ent_gen[e]) {
                ni_mark_candidate(ctx, e, &cand_count);
            }
        }

        // Always evaluate non-spatial/global/owner/custom-filter entities.
        for (u32 g = 0; g < ctx->global_count; ++g) {
            ni_mark_candidate(ctx, ctx->global_list[g], &cand_count);
        }

        // Query spatial grid around the client's observer position.
        f32 scale = ctx->client_radius_scale[c] > 0.0f ? ctx->client_radius_scale[c] : 1.0f;
        if (ctx->client_has_obs[c]) {
            f32 max_r = ctx->max_active_enter_radius * scale;
            i32 span = (i32)ceilf(max_r * ctx->inv_cell_size);
            if (span < 0) span = 0;
            if (span > NI_GRID_MAX_SPAN) {
                for (u32 s = 0; s < ctx->spatial_count; ++s) {
                    ni_mark_candidate(ctx, ctx->spatial_list[s], &cand_count);
                }
            } else {
                i32 ox = ni_cell_coord(ctx->client_obs_pos[c].x, ctx->inv_cell_size);
                i32 oy = ctx->use_2d_xz ? 0 : ni_cell_coord(ctx->client_obs_pos[c].y, ctx->inv_cell_size);
                i32 oz = ni_cell_coord(ctx->client_obs_pos[c].z, ctx->inv_cell_size);
                i32 y_min = ctx->use_2d_xz ? 0 : (oy - span);
                i32 y_max = ctx->use_2d_xz ? 0 : (oy + span);

                for (i32 dz = -span; dz <= span; ++dz) {
                    i32 cz = oz + dz;
                    for (i32 cy = y_min; cy <= y_max; ++cy) {
                        for (i32 dx = -span; dx <= span; ++dx) {
                            i32 cx = ox + dx;
                            u32 bucket = ni_cell_hash(cx, cy, cz) & ctx->grid_mask;
                            for (i32 cur = ctx->grid_heads[bucket]; cur >= 0; cur = ctx->grid_next[cur]) {
                                if (ctx->ent_cell_x[cur] == cx &&
                                    ctx->ent_cell_y[cur] == cy &&
                                    ctx->ent_cell_z[cur] == cz) {
                                    ni_mark_candidate(ctx, (u32)cur, &cand_count);
                                }
                            }
                        }
                    }
                }
            }
        }

        // Evaluate relevance and priority accumulation for each candidate.
        for (u32 ci = 0; ci < cand_count; ++ci) {
            u32 e = ctx->cand_list[ci];
            u32 gen = ctx->ent_gen[e];
            if (gen == 0U) continue;

            NET_ID nid = {e, gen};
            ENTITY_HANDLE eh = net_repl_resolve(ctx->repl, nid);
            if (!entity_handle_is_valid(eh)) continue;

            b8 was_visible = (ctx->vis_gen[row_base + e] == gen);
            b8 is_owner = net_repl_is_owned_by(ctx->repl, nid, peer);
            f32 enter_r = 0.0f, exit_r = 0.0f, base_prio = 1.0f;
            ni_entity_radii(ctx, e, &enter_r, &exit_r, &base_prio);

            f32 eff_enter_r = enter_r * scale;
            f32 eff_exit_r = exit_r * scale;
            f32 dist = 0.0f;
            b8 have_dist = false;
            if (ctx->client_has_obs[c] && ctx->ent_has_pos[e]) {
                dist = ni_distance(ctx->client_obs_pos[c], ctx->ent_pos[e], ctx->use_2d_xz);
                have_dist = true;
            }

            b8 relevant = false;
            switch (ctx->ent_ov[e].policy) {
                case NET_INTEREST_POLICY_NEVER:
                    relevant = false;
                    break;
                case NET_INTEREST_POLICY_ALWAYS:
                    relevant = true;
                    break;
                case NET_INTEREST_POLICY_OWNER_ONLY:
                    relevant = is_owner;
                    break;
                case NET_INTEREST_POLICY_SPATIAL:
                default:
                    if (is_owner && !ctx->allow_owner_cull) {
                        relevant = true;
                    } else if (have_dist) {
                        f32 limit = was_visible ? eff_exit_r : eff_enter_r;
                        relevant = (dist <= limit);
                    } else {
                        relevant = false;
                    }
                    break;
            }

            f32 filter_mult = 1.0f;
            if (ctx->custom_filter) {
                ctx->stats.custom_filter_calls++;
                NET_INTEREST_DECISION dec = ctx->custom_filter(ctx, peer, nid, eh, &filter_mult, ctx->user_data);
                if (dec == NET_INTEREST_FORCE_RELEVANT) {
                    relevant = true;
                } else if (dec == NET_INTEREST_FORCE_IRRELEVANT) {
                    relevant = false;
                }
                if (!isfinite(filter_mult) || filter_mult < 0.0f) {
                    filter_mult = 0.0f;
                }
            }

            if (relevant) {
                visible_pairs++;
                if (!was_visible) {
                    ctx->vis_gen[row_base + e] = gen;
                    ctx->priority_accum[row_base + e] = ctx->priority_send_threshold;
                    ctx->stats.visibility_entries++;
                } else {
                    f32 dist_factor = 1.0f;
                    if (have_dist && ctx->ent_ov[e].policy == NET_INTEREST_POLICY_SPATIAL) {
                        f32 near_r = ctx->near_radius * scale;
                        if (dist <= near_r) {
                            dist_factor = 1.0f;
                        } else if (dist >= eff_exit_r || eff_exit_r <= near_r) {
                            dist_factor = ctx->min_distance_priority;
                        } else {
                            f32 t = (dist - near_r) / (eff_exit_r - near_r);
                            dist_factor = 1.0f + (ctx->min_distance_priority - 1.0f) * t;
                        }
                    }
                    f32 p = base_prio * dist_factor;
                    if (ctx->ent_moving[e]) p *= ctx->moving_priority_boost;
                    if (is_owner) p *= ctx->owner_priority_boost;
                    p *= filter_mult;
                    if (p < 0.0f || !isfinite(p)) p = 0.0f;
                    f32 accum = ctx->priority_accum[row_base + e] + p;
                    if (accum > NI_MAX_ACCUM_PRIO) accum = NI_MAX_ACCUM_PRIO;
                    ctx->priority_accum[row_base + e] = accum;
                }
            } else if (was_visible) {
                ctx->vis_gen[row_base + e] = 0U;
                ctx->priority_accum[row_base + e] = 0.0f;
                ctx->stats.visibility_exits++;
            }
        }
    }

    ctx->stats.visible_pair_count = visible_pairs;
    ctx->stats.evaluations++;
}

b8 net_interest_is_visible(const NET_INTEREST_CONTEXT* ctx, YNET_PEER_HANDLE client_peer, NET_ID net_id) {
    if (!ctx || !net_id_is_valid(net_id) || net_id.index >= ctx->max_entities) return false;
    u32 c = 0;
    if (!net_repl_client_slot(ctx->repl, client_peer, &c) || c >= ctx->max_clients) return false;
    return ctx->vis_gen[(u64)c * ctx->max_entities + net_id.index] == net_id.generation;
}

b8 net_interest_is_visible_slot(const NET_INTEREST_CONTEXT* ctx, u32 client_slot, u32 entity_slot) {
    if (!ctx || client_slot >= ctx->max_clients || entity_slot >= ctx->max_entities) return false;
    u32 gen = ctx->ent_gen[entity_slot];
    return gen != 0U && ctx->vis_gen[(u64)client_slot * ctx->max_entities + entity_slot] == gen;
}

f32 net_interest_get_priority(const NET_INTEREST_CONTEXT* ctx, u32 client_slot, u32 entity_slot) {
    if (!ctx || client_slot >= ctx->max_clients || entity_slot >= ctx->max_entities) return 0.0f;
    return ctx->priority_accum[(u64)client_slot * ctx->max_entities + entity_slot];
}

f32 net_interest_send_threshold(const NET_INTEREST_CONTEXT* ctx) {
    return ctx ? ctx->priority_send_threshold : 0.0f;
}

void net_interest_on_entity_sent(NET_INTEREST_CONTEXT* ctx, u32 client_slot, u32 entity_slot) {
    if (!ctx || client_slot >= ctx->max_clients || entity_slot >= ctx->max_entities) return;
    ctx->priority_accum[(u64)client_slot * ctx->max_entities + entity_slot] = 0.0f;
}

void net_interest_note_throttled(NET_INTEREST_CONTEXT* ctx) {
    if (ctx) ctx->stats.frequency_throttled_skips++;
}

u32 net_interest_query_radius(
    const NET_INTEREST_CONTEXT* ctx,
    Vector3 center,
    f32 radius,
    NET_ID* out_ids,
    u32 max_ids) {
    if (!ctx || !ni_vec3_finite(center) || !isfinite(radius) || radius < 0.0f) return 0U;
    u32 found = 0U;
    i32 span = (i32)ceilf(radius * ctx->inv_cell_size);
    if (span < 0) span = 0;

    if (span > NI_GRID_MAX_SPAN) {
        for (u32 s = 0; s < ctx->spatial_count; ++s) {
            u32 e = ctx->spatial_list[s];
            if (ctx->ent_gen[e] == 0U || !ctx->ent_has_pos[e]) continue;
            if (ni_distance(center, ctx->ent_pos[e], ctx->use_2d_xz) <= radius) {
                if (out_ids && found < max_ids) {
                    out_ids[found] = (NET_ID){e, ctx->ent_gen[e]};
                }
                found++;
            }
        }
        return found;
    }

    i32 ox = ni_cell_coord(center.x, ctx->inv_cell_size);
    i32 oy = ctx->use_2d_xz ? 0 : ni_cell_coord(center.y, ctx->inv_cell_size);
    i32 oz = ni_cell_coord(center.z, ctx->inv_cell_size);
    i32 y_min = ctx->use_2d_xz ? 0 : (oy - span);
    i32 y_max = ctx->use_2d_xz ? 0 : (oy + span);

    for (i32 dz = -span; dz <= span; ++dz) {
        i32 cz = oz + dz;
        for (i32 cy = y_min; cy <= y_max; ++cy) {
            for (i32 dx = -span; dx <= span; ++dx) {
                i32 cx = ox + dx;
                u32 bucket = ni_cell_hash(cx, cy, cz) & ctx->grid_mask;
                for (i32 cur = ctx->grid_heads[bucket]; cur >= 0; cur = ctx->grid_next[cur]) {
                    u32 e = (u32)cur;
                    if (ctx->ent_cell_x[e] != cx || ctx->ent_cell_y[e] != cy || ctx->ent_cell_z[e] != cz) {
                        continue;
                    }
                    if (ctx->ent_gen[e] == 0U) continue;
                    if (ni_distance(center, ctx->ent_pos[e], ctx->use_2d_xz) <= radius) {
                        if (out_ids && found < max_ids) {
                            out_ids[found] = (NET_ID){e, ctx->ent_gen[e]};
                        }
                        found++;
                    }
                }
            }
        }
    }
    return found;
}

void net_interest_stats(const NET_INTEREST_CONTEXT* ctx, NET_INTEREST_STATS* out_stats) {
    if (!out_stats) return;
    if (!ctx) {
        *out_stats = (NET_INTEREST_STATS){0};
        return;
    }
    *out_stats = ctx->stats;
}

#endif  // !YNET_DISABLED
