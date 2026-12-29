#include "net/net_replication.h"

#ifdef YNET_DISABLED

b8 net_repl_is_available(void) {
    return false;
}

NET_REPL_CONTEXT* net_repl_create(const NET_REPL_CONFIG* config) {
    (void)config;
    return 0;
}

void net_repl_destroy(NET_REPL_CONTEXT* ctx) {
    (void)ctx;
}

b8 net_repl_register_component(NET_REPL_CONTEXT* ctx, COMPONENT_ID comp_id) {
    (void)ctx;
    (void)comp_id;
    return false;
}

u32 net_repl_register_all_components(NET_REPL_CONTEXT* ctx) {
    (void)ctx;
    return 0;
}

b8 net_repl_set_field_quantization(
    NET_REPL_CONTEXT* ctx,
    COMPONENT_ID comp_id,
    const char* property_name,
    const NET_PROP_QUANT* quant) {
    (void)ctx;
    (void)comp_id;
    (void)property_name;
    (void)quant;
    return false;
}

NET_ID net_repl_spawn(NET_REPL_CONTEXT* ctx, ENTITY_HANDLE entity, ASSET_ID recipe_id, YNET_PEER_HANDLE owner_peer) {
    (void)ctx;
    (void)entity;
    (void)recipe_id;
    (void)owner_peer;
    return NET_ID_INVALID;
}

b8 net_repl_despawn(NET_REPL_CONTEXT* ctx, NET_ID net_id) {
    (void)ctx;
    (void)net_id;
    return false;
}

b8 net_repl_set_owner(NET_REPL_CONTEXT* ctx, NET_ID net_id, YNET_PEER_HANDLE owner_peer) {
    (void)ctx;
    (void)net_id;
    (void)owner_peer;
    return false;
}

ENTITY_HANDLE net_repl_resolve(const NET_REPL_CONTEXT* ctx, NET_ID net_id) {
    (void)ctx;
    (void)net_id;
    return ENTITY_HANDLE_INVALID;
}

NET_ID net_repl_find_net_id(const NET_REPL_CONTEXT* ctx, ENTITY_HANDLE entity) {
    (void)ctx;
    (void)entity;
    return NET_ID_INVALID;
}

YNET_PEER_HANDLE net_repl_get_owner(const NET_REPL_CONTEXT* ctx, NET_ID net_id) {
    (void)ctx;
    (void)net_id;
    return YNET_PEER_HANDLE_INVALID;
}

b8 net_repl_is_owned_by(const NET_REPL_CONTEXT* ctx, NET_ID net_id, YNET_PEER_HANDLE peer) {
    (void)ctx;
    (void)net_id;
    (void)peer;
    return false;
}

ASSET_ID net_repl_get_recipe(const NET_REPL_CONTEXT* ctx, NET_ID net_id) {
    (void)ctx;
    (void)net_id;
    return ASSET_ID_NONE;
}

b8 net_repl_is_server(const NET_REPL_CONTEXT* ctx) {
    (void)ctx;
    return false;
}

YWORLD* net_repl_world(const NET_REPL_CONTEXT* ctx) {
    (void)ctx;
    return 0;
}

YNET_ENDPOINT* net_repl_endpoint(const NET_REPL_CONTEXT* ctx) {
    (void)ctx;
    return 0;
}

u32 net_repl_connected_clients(const NET_REPL_CONTEXT* ctx, YNET_PEER_HANDLE* out_peers, u32 max_peers) {
    (void)ctx;
    (void)out_peers;
    (void)max_peers;
    return 0;
}

b8 net_repl_client_slot(const NET_REPL_CONTEXT* ctx, YNET_PEER_HANDLE peer, u32* out_slot) {
    (void)ctx;
    (void)peer;
    (void)out_slot;
    return false;
}

u32 net_repl_max_clients(const NET_REPL_CONTEXT* ctx) {
    (void)ctx;
    return 0;
}

u32 net_repl_max_entities(const NET_REPL_CONTEXT* ctx) {
    (void)ctx;
    return 0;
}

NET_ID net_repl_slot_net_id(const NET_REPL_CONTEXT* ctx, u32 slot_index) {
    (void)ctx;
    (void)slot_index;
    return NET_ID_INVALID;
}

u32 net_repl_current_tick(const NET_REPL_CONTEXT* ctx) {
    (void)ctx;
    return 0;
}

u32 net_repl_slot_last_dirty_tick(const NET_REPL_CONTEXT* ctx, u32 slot_index) {
    (void)ctx;
    (void)slot_index;
    return 0;
}

void net_repl_set_interest(NET_REPL_CONTEXT* ctx, struct NET_INTEREST_CONTEXT* interest) {
    (void)ctx;
    (void)interest;
}

struct NET_INTEREST_CONTEXT* net_repl_get_interest(const NET_REPL_CONTEXT* ctx) {
    (void)ctx;
    return 0;
}

b8 net_repl_on_peer_connected(NET_REPL_CONTEXT* ctx, YNET_PEER_HANDLE peer, f64 now_s) {
    (void)ctx;
    (void)peer;
    (void)now_s;
    return false;
}

void net_repl_on_peer_disconnected(NET_REPL_CONTEXT* ctx, YNET_PEER_HANDLE peer) {
    (void)ctx;
    (void)peer;
}

b8 net_repl_handle_message(
    NET_REPL_CONTEXT* ctx,
    YNET_PEER_HANDLE peer,
    u8 channel_id,
    const u8* data,
    u32 size,
    f64 now_s) {
    (void)ctx;
    (void)peer;
    (void)channel_id;
    (void)data;
    (void)size;
    (void)now_s;
    return false;
}

void net_repl_server_tick(NET_REPL_CONTEXT* ctx, f64 now_s) {
    (void)ctx;
    (void)now_s;
}

void net_repl_client_tick(NET_REPL_CONTEXT* ctx, f64 now_s) {
    (void)ctx;
    (void)now_s;
}

void net_repl_stats(const NET_REPL_CONTEXT* ctx, NET_REPL_STATS* out_stats) {
    (void)ctx;
    if (out_stats) *out_stats = (NET_REPL_STATS){0};
}

b8 net_reflect_write_property(
    YBITSTREAM* bs,
    const YPROPERTY_DESC* prop,
    const void* value,
    const NET_PROP_QUANT* quant,
    const NET_REPL_CONTEXT* entity_map) {
    (void)bs;
    (void)prop;
    (void)value;
    (void)quant;
    (void)entity_map;
    return false;
}

b8 net_reflect_read_property(
    YBITSTREAM* bs,
    const YPROPERTY_DESC* prop,
    void* out_value,
    const NET_PROP_QUANT* quant,
    const NET_REPL_CONTEXT* entity_map) {
    (void)bs;
    (void)prop;
    (void)out_value;
    (void)quant;
    (void)entity_map;
    return false;
}

b8 net_reflect_write_struct(
    YBITSTREAM* bs,
    const YSTRUCT_DESC* desc,
    const void* data,
    b8 network_only,
    const NET_REPL_CONTEXT* entity_map) {
    (void)bs;
    (void)desc;
    (void)data;
    (void)network_only;
    (void)entity_map;
    return false;
}

b8 net_reflect_read_struct(
    YBITSTREAM* bs,
    const YSTRUCT_DESC* desc,
    void* out_data,
    b8 network_only,
    const NET_REPL_CONTEXT* entity_map) {
    (void)bs;
    (void)desc;
    (void)out_data;
    (void)network_only;
    (void)entity_map;
    return false;
}

#else  // !YNET_DISABLED

#include "core/logger.h"
#include "core/ymemory.h"
#include "net/net_interest.h"

#include <string.h>

#define NET_REPL_MAX_REFLECT_DEPTH 8U
#define NET_REPL_DEFAULT_MAX_ENTITIES 256U
#define NET_REPL_DEFAULT_MAX_CLIENTS 16U
#define NET_REPL_DEFAULT_HISTORY_LEN 32U
#define NET_REPL_DEFAULT_PENDING_HISTORY 32U
#define NET_REPL_DEFAULT_MAX_ENTITIES_PER_SNAPSHOT 64U
#define NET_REPL_DEFAULT_MAX_ENTITY_STATE_BYTES 512U
#define NET_REPL_DEFAULT_MAX_SNAPSHOT_BYTES 1100U
#define NET_REPL_DEFAULT_MAX_RELIABLE_BYTES 4096U
#define NET_REPL_DEFAULT_QUAT_BITS 10U
#define NET_REPL_DEFAULT_RELIABLE_CHANNEL 2U
#define NET_REPL_DEFAULT_SNAPSHOT_CHANNEL 1U
#define NET_REPL_PROBE_INTERVAL_S 0.050
#define NET_REPL_SNAPSHOT_HEADER_BYTES 11U  // tag(u8) + seq(u32) + tick(u32) + entity_count(u16)
#define NET_REPL_ACK_BYTES 13U              // tag(u8) + ack_seq(u32) + ack_bits(u32) + last_spawn_seq(u32)
#define NET_REPL_MAX_GEN 0xFFFFFFFFU

static inline u32 nr_align_up(u32 v, u32 align) {
    if (align <= 1U) return v;
    return (v + (align - 1U)) & ~(align - 1U);
}

static inline u32 nr_next_pow2(u32 v) {
    if (v <= 1U) return 1U;
    v--;
    v |= v >> 1;
    v |= v >> 2;
    v |= v >> 4;
    v |= v >> 8;
    v |= v >> 16;
    return v + 1U;
}

static inline u32 nr_le32_read(const u8* p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static inline u16 nr_le16_read(const u8* p) {
    return (u16)((u16)p[0] | ((u16)p[1] << 8));
}

static inline void nr_le32_write(u8* p, u32 v) {
    p[0] = (u8)(v & 0xFFU);
    p[1] = (u8)((v >> 8) & 0xFFU);
    p[2] = (u8)((v >> 16) & 0xFFU);
    p[3] = (u8)((v >> 24) & 0xFFU);
}

static inline void nr_le16_write(u8* p, u16 v) {
    p[0] = (u8)(v & 0xFFU);
    p[1] = (u8)((v >> 8) & 0xFFU);
}

static inline b8 nr_seq_newer(u32 a, u32 b) {
    return (i32)(a - b) > 0;
}

static void* nr_alloc(const ALLOCATOR* alloc, u64 size, u32 align) {
    if (size == 0) return 0;
    return allocator_allocate(alloc, size, align ? align : 8U, MEMORY_TAG_NET);
}

static void nr_free(const ALLOCATOR* alloc, void* ptr, u64 old_size) {
    if (ptr) allocator_free(alloc, ptr, old_size);
}

typedef struct NET_REPL_COMP_INFO {
    COMPONENT_ID comp_id;
    yname name_hash;
    u32 size;
    u32 alignment;
    u32 state_offset;
    u32 net_prop_count;
    u32 net_prop_indices[NET_REPL_MAX_FIELDS_PER_COMP];
    NET_PROP_QUANT quants[NET_REPL_MAX_FIELDS_PER_COMP];
    b8 has_explicit_quant[NET_REPL_MAX_FIELDS_PER_COMP];
} NET_REPL_COMP_INFO;

typedef struct NET_REPL_SLOT {
    ENTITY_HANDLE entity;
    ASSET_ID recipe_id;
    YNET_PEER_HANDLE owner;
    u32 generation;       // 0 if never used (initializes to 1); stays bumped after despawn
    u32 last_dirty_tick;  // Last tick where captured state differed from previous tick
    b8 active;
    b8 retired;           // true when generation hit 0xFFFFFFFF and slot must never be reused
} NET_REPL_SLOT;

typedef struct NET_REPL_REV_ENTRY {
    ENTITY_HANDLE entity;
    u32 slot_index;
    b8 occupied;
} NET_REPL_REV_ENTRY;

typedef struct NET_REPL_CLIENT_ENTITY {
    u32 spawned_gen;  // Generation reliably spawned to this client (0 = not spawned)
    u32 spawn_seq;    // Per-client monotonic spawn sequence
    u32 acked_gen;    // Generation whose baseline tick is known on client
    u32 acked_tick;   // Tick of baseline state known on client
} NET_REPL_CLIENT_ENTITY;

typedef struct NET_REPL_PENDING_PKT {
    u32 seq;
    u32 server_tick;
    u16 entity_count;
    b8 valid;
} NET_REPL_PENDING_PKT;

typedef struct NET_REPL_CLIENT {
    YNET_PEER_HANDLE peer;
    b8 connected;
    b8 schema_sent;
    u32 next_spawn_seq;
    u32 acked_spawn_seq;
    u32 next_snapshot_seq;
    u32 last_sent_snapshot_seq;
    u32 last_acked_snapshot_seq;
    u32 rr_cursor;
    f64 last_tx_s;
} NET_REPL_CLIENT;

struct NET_REPL_CONTEXT {
    ALLOCATOR allocator;
    YWORLD* world;
    YNET_ENDPOINT* endpoint;
    b8 is_server;
    u8 reliable_channel;
    u8 snapshot_channel;
    u8 default_quat_bits;
    b8 exact_quaternions;

    u32 max_entities;
    u32 max_clients;
    u32 history_len;
    u32 pending_history;
    u32 max_entities_per_snapshot;
    u32 max_entity_state_bytes;
    u32 max_snapshot_bytes;
    u32 max_reliable_msg_bytes;

    PFN_NET_REPL_RECIPE_SPAWN on_recipe_spawn;
    PFN_NET_REPL_RECIPE_DESPAWN on_recipe_despawn;
    void* user_data;
    NET_INTEREST_CONTEXT* interest;

    // Component registry (local to this world/context).
    NET_REPL_COMP_INFO comps[NET_REPL_MAX_COMPONENTS];
    u32 comp_count;
    u32 state_bytes_used;

    // Client-side schema mapping: wire_comp_idx -> local comp_idx (-1 = unmapped).
    i32 wire_to_local[NET_REPL_MAX_COMPONENTS];
    u32 schema_comp_count;
    b8 has_schema;

    // Generational NET_ID <-> ENTITY_HANDLE tables.
    NET_REPL_SLOT* slots;
    u32* free_slots;
    u32 free_top;
    u32 active_entities;

    NET_REPL_REV_ENTRY* rev_map;
    u32 rev_mask;

    // Server-only replication state.
    u32 current_tick;
    NET_REPL_CLIENT* clients;
    u32 connected_client_count;
    NET_REPL_CLIENT_ENTITY* client_entities;  // [max_clients * max_entities]
    NET_REPL_PENDING_PKT* pending_pkts;       // [max_clients * pending_history]
    u32* pending_ent_indices;                 // [max_clients * pending_history * max_entities_per_snapshot]
    u32* pending_ent_gens;                    // [max_clients * pending_history * max_entities_per_snapshot]

    u32* ring_ticks;     // [history_len]
    u32* ring_gen;       // [history_len * max_entities]
    u64* ring_present;   // [history_len * max_entities]
    u8* ring_data;       // [history_len * max_entities * max_entity_state_bytes]

    // Client-side tracking.
    YNET_PEER_HANDLE server_peer;
    b8 has_server_peer;
    u32 last_applied_tick;
    u32 last_spawn_seq;
    u32 last_recv_snapshot_seq;
    u32 recv_ack_bits;
    b8 has_recv_snapshot;
    b8 dirty_ack;
    f64 last_ack_tx_s;

    // Pre-allocated scratch buffers (zero steady-state allocs).
    u8* tx_buf;
    u8* entity_tmp_buf;
    u8* comp_scratch;   // [max_entity_state_bytes], 64-byte aligned
    u64* decode_field_masks;  // [NET_REPL_MAX_COMPONENTS]
    u8* decode_comp_present;  // [NET_REPL_MAX_COMPONENTS]
    u32* cand_indices;        // [max_entities], server-only priority sort scratch
    f32* cand_priorities;     // [max_entities], server-only priority sort scratch

    NET_REPL_STATS stats;
};

// ---------------------------------------------------------------------------
// Reverse hash map: ENTITY_HANDLE -> slot_index (backward-shift deletion)
// ---------------------------------------------------------------------------

static inline u32 nr_entity_hash(ENTITY_HANDLE h) {
    u64 key = ((u64)h.generation << 32) | (u64)h.index;
    key ^= key >> 33;
    key *= 0xff51afd7ed558ccdULL;
    key ^= key >> 33;
    key *= 0xc4ceb9fe1a85ec53ULL;
    key ^= key >> 33;
    return (u32)key;
}

static void nr_rev_insert(NET_REPL_CONTEXT* ctx, ENTITY_HANDLE entity, u32 slot_index) {
    u32 idx = nr_entity_hash(entity) & ctx->rev_mask;
    for (;;) {
        NET_REPL_REV_ENTRY* e = &ctx->rev_map[idx];
        if (!e->occupied || entity_handle_equals(e->entity, entity)) {
            e->entity = entity;
            e->slot_index = slot_index;
            e->occupied = true;
            return;
        }
        idx = (idx + 1U) & ctx->rev_mask;
    }
}

static b8 nr_rev_find(const NET_REPL_CONTEXT* ctx, ENTITY_HANDLE entity, u32* out_slot) {
    if (!entity_handle_is_valid(entity) || !ctx->rev_map) return false;
    u32 idx = nr_entity_hash(entity) & ctx->rev_mask;
    u32 cap = ctx->rev_mask + 1U;
    for (u32 probes = 0; probes < cap; ++probes) {
        const NET_REPL_REV_ENTRY* e = &ctx->rev_map[idx];
        if (!e->occupied) return false;
        if (entity_handle_equals(e->entity, entity)) {
            if (out_slot) *out_slot = e->slot_index;
            return true;
        }
        idx = (idx + 1U) & ctx->rev_mask;
    }
    return false;
}

static void nr_rev_remove(NET_REPL_CONTEXT* ctx, ENTITY_HANDLE entity) {
    if (!entity_handle_is_valid(entity) || !ctx->rev_map) return;
    u32 idx = nr_entity_hash(entity) & ctx->rev_mask;
    u32 cap = ctx->rev_mask + 1U;
    for (u32 probes = 0; probes < cap; ++probes) {
        if (!ctx->rev_map[idx].occupied) return;
        if (entity_handle_equals(ctx->rev_map[idx].entity, entity)) break;
        idx = (idx + 1U) & ctx->rev_mask;
        if (probes + 1U == cap) return;
    }
    // Backward-shift deletion avoids tombstones forever.
    u32 hole = idx;
    u32 next = (hole + 1U) & ctx->rev_mask;
    while (ctx->rev_map[next].occupied) {
        u32 ideal = nr_entity_hash(ctx->rev_map[next].entity) & ctx->rev_mask;
        u32 dist_next = (next - ideal) & ctx->rev_mask;
        u32 dist_hole = (next - hole) & ctx->rev_mask;
        if (dist_next >= dist_hole) {
            ctx->rev_map[hole] = ctx->rev_map[next];
            hole = next;
        }
        next = (next + 1U) & ctx->rev_mask;
    }
    ctx->rev_map[hole].occupied = false;
    ctx->rev_map[hole].entity = ENTITY_HANDLE_INVALID;
    ctx->rev_map[hole].slot_index = 0;
}

// ---------------------------------------------------------------------------
// Reflection <-> YBITSTREAM codec
// ---------------------------------------------------------------------------

static b8 nr_quant_is_valid_for_type(const YPROPERTY_DESC* prop, const NET_PROP_QUANT* quant) {
    if (!quant || quant->mode == NET_QUANT_NONE) return true;
    switch (quant->mode) {
        case NET_QUANT_FLOAT:
            return prop->type == YPROPERTY_TYPE_F32 && quant->bits >= 1U && quant->bits <= 32U && quant->max_v.x > quant->min_v.x;
        case NET_QUANT_VEC3:
            return prop->type == YPROPERTY_TYPE_VEC3 && quant->bits >= 1U && quant->bits <= 32U &&
                   quant->max_v.x > quant->min_v.x && quant->max_v.y > quant->min_v.y && quant->max_v.z > quant->min_v.z;
        case NET_QUANT_QUAT_SMALLEST_THREE:
            return prop->type == YPROPERTY_TYPE_QUAT && quant->bits >= 7U && quant->bits <= 16U;
        case NET_QUANT_UNIT_VEC3_OCT:
            return prop->type == YPROPERTY_TYPE_VEC3 && quant->bits >= 4U && quant->bits <= 16U;
        default:
            return false;
    }
}

static b8 nr_struct_has_network_fields(const YSTRUCT_DESC* desc) {
    if (!desc) return false;
    for (u32 i = 0; i < desc->property_count; ++i) {
        if ((desc->properties[i].flags & YPROP_NETWORK) != 0) return true;
    }
    return false;
}

static b8 nr_write_prop_internal(
    YBITSTREAM* bs,
    const YPROPERTY_DESC* prop,
    const void* value,
    const NET_PROP_QUANT* quant,
    const NET_REPL_CONTEXT* entity_map,
    u32 depth);

static b8 nr_read_prop_internal(
    YBITSTREAM* bs,
    const YPROPERTY_DESC* prop,
    void* out_value,
    const NET_PROP_QUANT* quant,
    const NET_REPL_CONTEXT* entity_map,
    u32 depth);

static b8 nr_write_struct_internal(
    YBITSTREAM* bs,
    const YSTRUCT_DESC* desc,
    const void* data,
    b8 network_only,
    const NET_REPL_CONTEXT* entity_map,
    u32 depth) {
    if (!bs || !desc || !data || depth >= NET_REPL_MAX_REFLECT_DEPTH) return false;
    b8 filter = network_only && nr_struct_has_network_fields(desc);
    for (u32 i = 0; i < desc->property_count; ++i) {
        const YPROPERTY_DESC* p = &desc->properties[i];
        if (filter && (p->flags & YPROP_NETWORK) == 0) continue;
        if (!nr_write_prop_internal(bs, p, yproperty_get(p, data), 0, entity_map, depth + 1U)) return false;
    }
    return !ybitstream_has_error(bs);
}

static b8 nr_read_struct_internal(
    YBITSTREAM* bs,
    const YSTRUCT_DESC* desc,
    void* out_data,
    b8 network_only,
    const NET_REPL_CONTEXT* entity_map,
    u32 depth) {
    if (!bs || !desc || !out_data || depth >= NET_REPL_MAX_REFLECT_DEPTH) return false;
    b8 filter = network_only && nr_struct_has_network_fields(desc);
    for (u32 i = 0; i < desc->property_count; ++i) {
        const YPROPERTY_DESC* p = &desc->properties[i];
        if (filter && (p->flags & YPROP_NETWORK) == 0) continue;
        void* dst = (u8*)out_data + p->offset;
        if (!nr_read_prop_internal(bs, p, dst, 0, entity_map, depth + 1U)) return false;
    }
    return !ybitstream_has_error(bs);
}

static b8 nr_write_prop_internal(
    YBITSTREAM* bs,
    const YPROPERTY_DESC* prop,
    const void* value,
    const NET_PROP_QUANT* quant,
    const NET_REPL_CONTEXT* entity_map,
    u32 depth) {
    if (!bs || !prop || !value || depth > NET_REPL_MAX_REFLECT_DEPTH) return false;
    NET_QUANT_MODE qm = quant ? quant->mode : NET_QUANT_NONE;

    switch (prop->type) {
        case YPROPERTY_TYPE_BOOL:
            return ybitstream_write_bool(bs, *(const u8*)value != 0);
        case YPROPERTY_TYPE_I32: {
            i32 v;
            memcpy(&v, value, sizeof(v));
            return ybitstream_write_varint32(bs, v);
        }
        case YPROPERTY_TYPE_U32: {
            u32 v;
            memcpy(&v, value, sizeof(v));
            return ybitstream_write_varuint32(bs, v);
        }
        case YPROPERTY_TYPE_I64: {
            i64 v;
            memcpy(&v, value, sizeof(v));
            return ybitstream_write_varint64(bs, v);
        }
        case YPROPERTY_TYPE_U64: {
            u64 v;
            memcpy(&v, value, sizeof(v));
            return ybitstream_write_varuint64(bs, v);
        }
        case YPROPERTY_TYPE_F32: {
            f32 v;
            memcpy(&v, value, sizeof(v));
            if (qm == NET_QUANT_FLOAT && nr_quant_is_valid_for_type(prop, quant)) {
                return ybitstream_write_float_quantized(bs, v, quant->min_v.x, quant->max_v.x, quant->bits);
            }
            return ybitstream_write_f32(bs, v);
        }
        case YPROPERTY_TYPE_F64: {
            f64 v;
            memcpy(&v, value, sizeof(v));
            return ybitstream_write_f64(bs, v);
        }
        case YPROPERTY_TYPE_VEC2: {
            Vector2 v;
            memcpy(&v, value, sizeof(v));
            return ybitstream_write_f32(bs, v.x) && ybitstream_write_f32(bs, v.y);
        }
        case YPROPERTY_TYPE_VEC3: {
            Vector3 v;
            memcpy(&v, value, sizeof(v));
            if (qm == NET_QUANT_VEC3 && nr_quant_is_valid_for_type(prop, quant)) {
                return ybitstream_write_vec3_quantized(bs, v, quant->min_v, quant->max_v, quant->bits);
            }
            if (qm == NET_QUANT_UNIT_VEC3_OCT && nr_quant_is_valid_for_type(prop, quant)) {
                return ybitstream_write_unit_vec3_oct(bs, v, quant->bits);
            }
            return ybitstream_write_f32(bs, v.x) && ybitstream_write_f32(bs, v.y) && ybitstream_write_f32(bs, v.z);
        }
        case YPROPERTY_TYPE_VEC4:
        case YPROPERTY_TYPE_COLOR: {
            f32 v[4];
            memcpy(v, value, sizeof(v));
            return ybitstream_write_f32(bs, v[0]) && ybitstream_write_f32(bs, v[1]) &&
                   ybitstream_write_f32(bs, v[2]) && ybitstream_write_f32(bs, v[3]);
        }
        case YPROPERTY_TYPE_QUAT: {
            Quaternion q;
            memcpy(&q, value, sizeof(q));
            if (qm == NET_QUANT_QUAT_SMALLEST_THREE && nr_quant_is_valid_for_type(prop, quant)) {
                return ybitstream_write_quat_smallest_three(bs, q, quant->bits);
            }
            return ybitstream_write_f32(bs, q.x) && ybitstream_write_f32(bs, q.y) &&
                   ybitstream_write_f32(bs, q.z) && ybitstream_write_f32(bs, q.w);
        }
        case YPROPERTY_TYPE_STRING: {
            const char* s = (const char*)value;
            const char* nul = memchr(s, 0, prop->size);
            u32 len = nul ? (u32)(nul - s) : (prop->size > 0 ? prop->size - 1U : 0U);
            return ybitstream_write_varuint32(bs, len) && (len == 0 || ybitstream_write_bytes(bs, s, len));
        }
        case YPROPERTY_TYPE_YNAME: {
            yname v;
            memcpy(&v, value, sizeof(v));
            return ybitstream_write_u64(bs, v);
        }
        case YPROPERTY_TYPE_ASSET_ID: {
            ASSET_ID id;
            memcpy(&id, value, sizeof(id));
            return ybitstream_write_u64(bs, id.hi) && ybitstream_write_u64(bs, id.lo);
        }
        case YPROPERTY_TYPE_ENTITY_HANDLE: {
            ENTITY_HANDLE h;
            memcpy(&h, value, sizeof(h));
            NET_ID nid = (entity_map && entity_handle_is_valid(h)) ? net_repl_find_net_id(entity_map, h) : NET_ID_INVALID;
            b8 valid = net_id_is_valid(nid);
            if (!ybitstream_write_bool(bs, valid)) return false;
            if (!valid) return true;
            return ybitstream_write_varuint32(bs, nid.index) && ybitstream_write_varuint32(bs, nid.generation);
        }
        case YPROPERTY_TYPE_ENUM:
        case YPROPERTY_TYPE_FLAGS: {
            i64 num = yproperty_number_get(prop, value);
            return ybitstream_write_varint64(bs, num);
        }
        case YPROPERTY_TYPE_STRUCT:
            return nr_write_struct_internal(bs, prop->structure, value, true, entity_map, depth + 1U);
        case YPROPERTY_TYPE_ARRAY: {
            u32 cap = yproperty_item_capacity(prop);
            for (u32 i = 0; i < cap; ++i) {
                if (!nr_write_prop_internal(bs, prop->element, yproperty_item(prop, value, i), 0, entity_map, depth + 1U)) {
                    return false;
                }
            }
            return true;
        }
        case YPROPERTY_TYPE_LIST: {
            u32 count = yproperty_item_count(prop, value);
            if (!ybitstream_write_varuint32(bs, count)) return false;
            for (u32 i = 0; i < count; ++i) {
                if (!nr_write_prop_internal(bs, prop->element, yproperty_item(prop, value, i), 0, entity_map, depth + 1U)) {
                    return false;
                }
            }
            return true;
        }
        default:
            return false;
    }
}

static b8 nr_read_prop_internal(
    YBITSTREAM* bs,
    const YPROPERTY_DESC* prop,
    void* out_value,
    const NET_PROP_QUANT* quant,
    const NET_REPL_CONTEXT* entity_map,
    u32 depth) {
    if (!bs || !prop || !out_value || depth > NET_REPL_MAX_REFLECT_DEPTH) return false;
    NET_QUANT_MODE qm = quant ? quant->mode : NET_QUANT_NONE;

    switch (prop->type) {
        case YPROPERTY_TYPE_BOOL: {
            b8 v = false;
            if (!ybitstream_read_bool(bs, &v)) return false;
            *(u8*)out_value = v ? 1U : 0U;
            return true;
        }
        case YPROPERTY_TYPE_I32: {
            i32 v = 0;
            if (!ybitstream_read_varint32(bs, &v)) return false;
            memcpy(out_value, &v, sizeof(v));
            return true;
        }
        case YPROPERTY_TYPE_U32: {
            u32 v = 0;
            if (!ybitstream_read_varuint32(bs, &v)) return false;
            memcpy(out_value, &v, sizeof(v));
            return true;
        }
        case YPROPERTY_TYPE_I64: {
            i64 v = 0;
            if (!ybitstream_read_varint64(bs, &v)) return false;
            memcpy(out_value, &v, sizeof(v));
            return true;
        }
        case YPROPERTY_TYPE_U64: {
            u64 v = 0;
            if (!ybitstream_read_varuint64(bs, &v)) return false;
            memcpy(out_value, &v, sizeof(v));
            return true;
        }
        case YPROPERTY_TYPE_F32: {
            f32 v = 0.0f;
            if (qm == NET_QUANT_FLOAT && nr_quant_is_valid_for_type(prop, quant)) {
                if (!ybitstream_read_float_quantized(bs, quant->min_v.x, quant->max_v.x, quant->bits, &v)) return false;
            } else {
                if (!ybitstream_read_f32(bs, &v)) return false;
            }
            memcpy(out_value, &v, sizeof(v));
            return true;
        }
        case YPROPERTY_TYPE_F64: {
            f64 v = 0.0;
            if (!ybitstream_read_f64(bs, &v)) return false;
            memcpy(out_value, &v, sizeof(v));
            return true;
        }
        case YPROPERTY_TYPE_VEC2: {
            Vector2 v = {0};
            if (!ybitstream_read_f32(bs, &v.x) || !ybitstream_read_f32(bs, &v.y)) return false;
            memcpy(out_value, &v, sizeof(v));
            return true;
        }
        case YPROPERTY_TYPE_VEC3: {
            Vector3 v = {0};
            if (qm == NET_QUANT_VEC3 && nr_quant_is_valid_for_type(prop, quant)) {
                if (!ybitstream_read_vec3_quantized(bs, quant->min_v, quant->max_v, quant->bits, &v)) return false;
            } else if (qm == NET_QUANT_UNIT_VEC3_OCT && nr_quant_is_valid_for_type(prop, quant)) {
                if (!ybitstream_read_unit_vec3_oct(bs, quant->bits, &v)) return false;
            } else {
                if (!ybitstream_read_f32(bs, &v.x) || !ybitstream_read_f32(bs, &v.y) || !ybitstream_read_f32(bs, &v.z)) {
                    return false;
                }
            }
            memcpy(out_value, &v, sizeof(v));
            return true;
        }
        case YPROPERTY_TYPE_VEC4:
        case YPROPERTY_TYPE_COLOR: {
            f32 v[4] = {0};
            if (!ybitstream_read_f32(bs, &v[0]) || !ybitstream_read_f32(bs, &v[1]) ||
                !ybitstream_read_f32(bs, &v[2]) || !ybitstream_read_f32(bs, &v[3])) {
                return false;
            }
            memcpy(out_value, v, sizeof(v));
            return true;
        }
        case YPROPERTY_TYPE_QUAT: {
            Quaternion q = {0};
            if (qm == NET_QUANT_QUAT_SMALLEST_THREE && nr_quant_is_valid_for_type(prop, quant)) {
                if (!ybitstream_read_quat_smallest_three(bs, quant->bits, &q)) return false;
            } else {
                if (!ybitstream_read_f32(bs, &q.x) || !ybitstream_read_f32(bs, &q.y) ||
                    !ybitstream_read_f32(bs, &q.z) || !ybitstream_read_f32(bs, &q.w)) {
                    return false;
                }
            }
            memcpy(out_value, &q, sizeof(q));
            return true;
        }
        case YPROPERTY_TYPE_STRING: {
            u32 len = 0;
            if (!ybitstream_read_varuint32(bs, &len)) return false;
            if (prop->size == 0 || len >= prop->size) {
                bs->error = true;
                return false;
            }
            char* dst = (char*)out_value;
            if (len > 0 && !ybitstream_read_bytes(bs, dst, len)) return false;
            memset(dst + len, 0, prop->size - len);
            return true;
        }
        case YPROPERTY_TYPE_YNAME: {
            yname v = YNAME_NONE;
            if (!ybitstream_read_u64(bs, &v)) return false;
            memcpy(out_value, &v, sizeof(v));
            return true;
        }
        case YPROPERTY_TYPE_ASSET_ID: {
            ASSET_ID id = ASSET_ID_NONE;
            if (!ybitstream_read_u64(bs, &id.hi) || !ybitstream_read_u64(bs, &id.lo)) return false;
            memcpy(out_value, &id, sizeof(id));
            return true;
        }
        case YPROPERTY_TYPE_ENTITY_HANDLE: {
            b8 valid = false;
            if (!ybitstream_read_bool(bs, &valid)) return false;
            ENTITY_HANDLE h = ENTITY_HANDLE_INVALID;
            if (valid) {
                NET_ID nid = NET_ID_INVALID;
                if (!ybitstream_read_varuint32(bs, &nid.index) || !ybitstream_read_varuint32(bs, &nid.generation)) {
                    return false;
                }
                if (entity_map) h = net_repl_resolve(entity_map, nid);
            }
            memcpy(out_value, &h, sizeof(h));
            return true;
        }
        case YPROPERTY_TYPE_ENUM:
        case YPROPERTY_TYPE_FLAGS: {
            i64 num = 0;
            if (!ybitstream_read_varint64(bs, &num)) return false;
            // Write directly at out_value using a temporary offset-0 property descriptor.
            YPROPERTY_DESC tmp = *prop;
            tmp.offset = 0;
            yproperty_number_set(&tmp, out_value, num);
            return true;
        }
        case YPROPERTY_TYPE_STRUCT:
            return nr_read_struct_internal(bs, prop->structure, out_value, true, entity_map, depth + 1U);
        case YPROPERTY_TYPE_ARRAY: {
            u32 cap = yproperty_item_capacity(prop);
            for (u32 i = 0; i < cap; ++i) {
                if (!nr_read_prop_internal(bs, prop->element, (void*)yproperty_item(prop, out_value, i), 0, entity_map, depth + 1U)) {
                    return false;
                }
            }
            return true;
        }
        case YPROPERTY_TYPE_LIST: {
            u32 cap = yproperty_item_capacity(prop);
            u32 count = 0;
            if (!ybitstream_read_varuint32(bs, &count)) return false;
            if (count > cap) {
                bs->error = true;
                return false;
            }
            memcpy((u8*)out_value + prop->count_offset, &count, sizeof(count));
            for (u32 i = 0; i < count; ++i) {
                if (!nr_read_prop_internal(bs, prop->element, (void*)yproperty_item(prop, out_value, i), 0, entity_map, depth + 1U)) {
                    return false;
                }
            }
            if (count < cap) {
                memset((void*)yproperty_item(prop, out_value, count), 0, (size_t)(cap - count) * prop->element->size);
            }
            return true;
        }
        default:
            bs->error = true;
            return false;
    }
}

b8 net_reflect_write_property(
    YBITSTREAM* bs,
    const YPROPERTY_DESC* prop,
    const void* value,
    const NET_PROP_QUANT* quant,
    const NET_REPL_CONTEXT* entity_map) {
    return nr_write_prop_internal(bs, prop, value, quant, entity_map, 0U);
}

b8 net_reflect_read_property(
    YBITSTREAM* bs,
    const YPROPERTY_DESC* prop,
    void* out_value,
    const NET_PROP_QUANT* quant,
    const NET_REPL_CONTEXT* entity_map) {
    return nr_read_prop_internal(bs, prop, out_value, quant, entity_map, 0U);
}

b8 net_reflect_write_struct(
    YBITSTREAM* bs,
    const YSTRUCT_DESC* desc,
    const void* data,
    b8 network_only,
    const NET_REPL_CONTEXT* entity_map) {
    return nr_write_struct_internal(bs, desc, data, network_only, entity_map, 0U);
}

b8 net_reflect_read_struct(
    YBITSTREAM* bs,
    const YSTRUCT_DESC* desc,
    void* out_data,
    b8 network_only,
    const NET_REPL_CONTEXT* entity_map) {
    return nr_read_struct_internal(bs, desc, out_data, network_only, entity_map, 0U);
}

// Round-trip quantized fields through ybitstream so the server baseline matches exact decoded client bits.
static void nr_canonicalize_component(const NET_REPL_COMP_INFO* ci, const YSTRUCT_DESC* desc, u8* comp_bytes) {
    u8 qbuf[32];
    for (u32 f = 0; f < ci->net_prop_count; ++f) {
        const NET_PROP_QUANT* q = &ci->quants[f];
        if (q->mode == NET_QUANT_NONE) continue;
        const YPROPERTY_DESC* prop = &desc->properties[ci->net_prop_indices[f]];
        YBITSTREAM ws, rs;
        if (!ybitstream_writer_init(&ws, qbuf, sizeof(qbuf))) continue;
        if (!nr_write_prop_internal(&ws, prop, comp_bytes + prop->offset, q, 0, 0U)) continue;
        if (!ybitstream_reader_init_bits(&rs, qbuf, ybitstream_bits_used(&ws))) continue;
        nr_read_prop_internal(&rs, prop, comp_bytes + prop->offset, q, 0, 0U);
    }
}

// ---------------------------------------------------------------------------
// Lifecycle & configuration
// ---------------------------------------------------------------------------

b8 net_repl_is_available(void) {
    return true;
}

NET_REPL_CONTEXT* net_repl_create(const NET_REPL_CONFIG* config) {
    if (!config || !config->world || !config->endpoint) return 0;

    ALLOCATOR alloc = config->allocator;
    if (!alloc.vtable && alloc.default_tag == 0) {
        alloc = allocator_heap(MEMORY_TAG_NET);
    }

    u32 max_entities = config->max_entities ? config->max_entities : NET_REPL_DEFAULT_MAX_ENTITIES;
    u32 max_clients = config->is_server ? (config->max_clients ? config->max_clients : NET_REPL_DEFAULT_MAX_CLIENTS) : 0U;
    u32 history_len = config->is_server ? (config->snapshot_history_len ? config->snapshot_history_len : NET_REPL_DEFAULT_HISTORY_LEN) : 0U;
    u32 pending_history = config->is_server ? (config->pending_snapshot_history ? config->pending_snapshot_history : NET_REPL_DEFAULT_PENDING_HISTORY) : 0U;
    u32 max_per_snap = config->max_entities_per_snapshot ? config->max_entities_per_snapshot : NET_REPL_DEFAULT_MAX_ENTITIES_PER_SNAPSHOT;
    u32 max_state_bytes = config->max_entity_state_bytes ? config->max_entity_state_bytes : NET_REPL_DEFAULT_MAX_ENTITY_STATE_BYTES;
    u32 ep_max = ynet_max_single_payload(config->endpoint);
    u32 default_snap_bytes = ep_max > 0 ? (ep_max < NET_REPL_DEFAULT_MAX_SNAPSHOT_BYTES ? ep_max : NET_REPL_DEFAULT_MAX_SNAPSHOT_BYTES) : NET_REPL_DEFAULT_MAX_SNAPSHOT_BYTES;
    u32 max_snap_bytes = config->max_snapshot_bytes ? config->max_snapshot_bytes : default_snap_bytes;
    u32 max_rel_bytes = config->max_reliable_msg_bytes ? config->max_reliable_msg_bytes : NET_REPL_DEFAULT_MAX_RELIABLE_BYTES;
    u8 default_quat_bits = config->default_quat_bits ? config->default_quat_bits : NET_REPL_DEFAULT_QUAT_BITS;

    if (max_snap_bytes < 64U) max_snap_bytes = 64U;
    if (ep_max > 0 && max_snap_bytes > ep_max) max_snap_bytes = ep_max;
    if (max_rel_bytes < 128U) max_rel_bytes = 128U;
    if (default_quat_bits < 7U || default_quat_bits > 16U) default_quat_bits = NET_REPL_DEFAULT_QUAT_BITS;
    if (pending_history > 64U) pending_history = 64U;
    if (config->is_server && history_len < 2U) history_len = 2U;

    NET_REPL_CONTEXT* ctx = (NET_REPL_CONTEXT*)nr_alloc(&alloc, sizeof(NET_REPL_CONTEXT), 16U);
    if (!ctx) return 0;

    ctx->allocator = alloc;
    ctx->world = config->world;
    ctx->endpoint = config->endpoint;
    ctx->is_server = config->is_server;
    if (config->reliable_channel == 0 && config->snapshot_channel == 0) {
        ctx->reliable_channel = NET_REPL_DEFAULT_RELIABLE_CHANNEL;
        ctx->snapshot_channel = NET_REPL_DEFAULT_SNAPSHOT_CHANNEL;
    } else {
        ctx->reliable_channel = config->reliable_channel;
        ctx->snapshot_channel = config->snapshot_channel;
    }
    ctx->default_quat_bits = default_quat_bits;
    ctx->exact_quaternions = config->exact_quaternions;

    ctx->max_entities = max_entities;
    ctx->max_clients = max_clients;
    ctx->history_len = history_len;
    ctx->pending_history = pending_history;
    ctx->max_entities_per_snapshot = max_per_snap;
    ctx->max_entity_state_bytes = max_state_bytes;
    ctx->max_snapshot_bytes = max_snap_bytes;
    ctx->max_reliable_msg_bytes = max_rel_bytes;
    ctx->on_recipe_spawn = config->on_recipe_spawn;
    ctx->on_recipe_despawn = config->on_recipe_despawn;
    ctx->user_data = config->user_data;

    for (u32 i = 0; i < NET_REPL_MAX_COMPONENTS; ++i) {
        ctx->wire_to_local[i] = -1;
    }

    ctx->slots = (NET_REPL_SLOT*)nr_alloc(&alloc, sizeof(NET_REPL_SLOT) * max_entities, 8U);
    ctx->free_slots = (u32*)nr_alloc(&alloc, sizeof(u32) * max_entities, 8U);
    u32 rev_cap = nr_next_pow2(max_entities * 2U);
    ctx->rev_map = (NET_REPL_REV_ENTRY*)nr_alloc(&alloc, sizeof(NET_REPL_REV_ENTRY) * rev_cap, 8U);
    ctx->rev_mask = rev_cap - 1U;

    u32 tx_cap = max_snap_bytes > max_rel_bytes ? max_snap_bytes : max_rel_bytes;
    ctx->tx_buf = (u8*)nr_alloc(&alloc, tx_cap, 16U);
    ctx->entity_tmp_buf = (u8*)nr_alloc(&alloc, max_snap_bytes, 16U);
    ctx->comp_scratch = (u8*)nr_alloc(&alloc, max_state_bytes, 64U);
    ctx->decode_field_masks = (u64*)nr_alloc(&alloc, sizeof(u64) * NET_REPL_MAX_COMPONENTS, 8U);
    ctx->decode_comp_present = (u8*)nr_alloc(&alloc, NET_REPL_MAX_COMPONENTS, 8U);

    if (!ctx->slots || !ctx->free_slots || !ctx->rev_map || !ctx->tx_buf ||
        !ctx->entity_tmp_buf || !ctx->comp_scratch || !ctx->decode_field_masks || !ctx->decode_comp_present) {
        net_repl_destroy(ctx);
        return 0;
    }

    // Initialize free list so slot 0 is popped first with generation 1.
    ctx->free_top = max_entities;
    for (u32 i = 0; i < max_entities; ++i) {
        ctx->slots[i].generation = 1U;
        ctx->free_slots[i] = (max_entities - 1U) - i;
    }

    if (ctx->is_server) {
        u64 ce_count = (u64)max_clients * (u64)max_entities;
        u64 pkt_count = (u64)max_clients * (u64)pending_history;
        u64 pent_count = pkt_count * (u64)max_per_snap;
        u64 ring_slots = (u64)history_len * (u64)max_entities;
        u64 ring_bytes = ring_slots * (u64)max_state_bytes;

        ctx->clients = (NET_REPL_CLIENT*)nr_alloc(&alloc, sizeof(NET_REPL_CLIENT) * max_clients, 8U);
        ctx->client_entities = (NET_REPL_CLIENT_ENTITY*)nr_alloc(&alloc, sizeof(NET_REPL_CLIENT_ENTITY) * ce_count, 8U);
        ctx->pending_pkts = (NET_REPL_PENDING_PKT*)nr_alloc(&alloc, sizeof(NET_REPL_PENDING_PKT) * pkt_count, 8U);
        ctx->pending_ent_indices = (u32*)nr_alloc(&alloc, sizeof(u32) * pent_count, 8U);
        ctx->pending_ent_gens = (u32*)nr_alloc(&alloc, sizeof(u32) * pent_count, 8U);
        ctx->ring_ticks = (u32*)nr_alloc(&alloc, sizeof(u32) * history_len, 8U);
        ctx->ring_gen = (u32*)nr_alloc(&alloc, sizeof(u32) * ring_slots, 8U);
        ctx->ring_present = (u64*)nr_alloc(&alloc, sizeof(u64) * ring_slots, 8U);
        ctx->ring_data = (u8*)nr_alloc(&alloc, ring_bytes, 16U);
        ctx->cand_indices = (u32*)nr_alloc(&alloc, sizeof(u32) * max_entities, 8U);
        ctx->cand_priorities = (f32*)nr_alloc(&alloc, sizeof(f32) * max_entities, 8U);

        if (!ctx->clients || !ctx->client_entities || !ctx->pending_pkts ||
            !ctx->pending_ent_indices || !ctx->pending_ent_gens ||
            !ctx->ring_ticks || !ctx->ring_gen || !ctx->ring_present || !ctx->ring_data ||
            !ctx->cand_indices || !ctx->cand_priorities) {
            net_repl_destroy(ctx);
            return 0;
        }
    }

    return ctx;
}

void net_repl_destroy(NET_REPL_CONTEXT* ctx) {
    if (!ctx) return;
    ALLOCATOR alloc = ctx->allocator;
    u32 max_entities = ctx->max_entities;
    u32 max_clients = ctx->max_clients;
    u32 history_len = ctx->history_len;
    u32 pending_history = ctx->pending_history;
    u32 max_per_snap = ctx->max_entities_per_snapshot;
    u32 max_state_bytes = ctx->max_entity_state_bytes;
    u32 max_snap_bytes = ctx->max_snapshot_bytes;
    u32 tx_cap = max_snap_bytes > ctx->max_reliable_msg_bytes ? max_snap_bytes : ctx->max_reliable_msg_bytes;
    u32 rev_cap = ctx->rev_mask + 1U;
    u64 ce_count = (u64)max_clients * (u64)max_entities;
    u64 pkt_count = (u64)max_clients * (u64)pending_history;
    u64 pent_count = pkt_count * (u64)max_per_snap;
    u64 ring_slots = (u64)history_len * (u64)max_entities;
    u64 ring_bytes = ring_slots * (u64)max_state_bytes;

    nr_free(&alloc, ctx->cand_priorities, sizeof(f32) * max_entities);
    nr_free(&alloc, ctx->cand_indices, sizeof(u32) * max_entities);
    nr_free(&alloc, ctx->ring_data, ring_bytes);
    nr_free(&alloc, ctx->ring_present, sizeof(u64) * ring_slots);
    nr_free(&alloc, ctx->ring_gen, sizeof(u32) * ring_slots);
    nr_free(&alloc, ctx->ring_ticks, sizeof(u32) * history_len);
    nr_free(&alloc, ctx->pending_ent_gens, sizeof(u32) * pent_count);
    nr_free(&alloc, ctx->pending_ent_indices, sizeof(u32) * pent_count);
    nr_free(&alloc, ctx->pending_pkts, sizeof(NET_REPL_PENDING_PKT) * pkt_count);
    nr_free(&alloc, ctx->client_entities, sizeof(NET_REPL_CLIENT_ENTITY) * ce_count);
    nr_free(&alloc, ctx->clients, sizeof(NET_REPL_CLIENT) * max_clients);
    nr_free(&alloc, ctx->decode_comp_present, NET_REPL_MAX_COMPONENTS);
    nr_free(&alloc, ctx->decode_field_masks, sizeof(u64) * NET_REPL_MAX_COMPONENTS);
    nr_free(&alloc, ctx->comp_scratch, max_state_bytes);
    nr_free(&alloc, ctx->entity_tmp_buf, max_snap_bytes);
    nr_free(&alloc, ctx->tx_buf, tx_cap);
    nr_free(&alloc, ctx->rev_map, sizeof(NET_REPL_REV_ENTRY) * rev_cap);
    nr_free(&alloc, ctx->free_slots, sizeof(u32) * max_entities);
    nr_free(&alloc, ctx->slots, sizeof(NET_REPL_SLOT) * max_entities);
    nr_free(&alloc, ctx, sizeof(NET_REPL_CONTEXT));
}

// ---------------------------------------------------------------------------
// Component registration & quantization
// ---------------------------------------------------------------------------

static i32 nr_find_comp_index(const NET_REPL_CONTEXT* ctx, COMPONENT_ID comp_id) {
    for (u32 i = 0; i < ctx->comp_count; ++i) {
        if (ctx->comps[i].comp_id == comp_id) return (i32)i;
    }
    return -1;
}

static i32 nr_find_comp_by_hash(const NET_REPL_CONTEXT* ctx, yname name_hash) {
    for (u32 i = 0; i < ctx->comp_count; ++i) {
        if (ctx->comps[i].name_hash == name_hash) return (i32)i;
    }
    return -1;
}

b8 net_repl_register_component(NET_REPL_CONTEXT* ctx, COMPONENT_ID comp_id) {
    if (!ctx || comp_id == COMPONENT_ID_INVALID) return false;
    if (nr_find_comp_index(ctx, comp_id) >= 0) return true;
    if (ctx->comp_count >= NET_REPL_MAX_COMPONENTS) {
        PRINT_ERROR("net_repl: component table full (%u).", NET_REPL_MAX_COMPONENTS);
        return false;
    }

    const COMPONENT_DESC* desc = yworld_component_desc(ctx->world, comp_id);
    if (!desc || !desc->properties || desc->size == 0 || !desc->name || !desc->name[0]) {
        return false;
    }

    u32 align = desc->alignment ? desc->alignment : 8U;
    if (align > 64U) align = 64U;
    u32 offset = nr_align_up(ctx->state_bytes_used, align);
    if (offset + desc->size > ctx->max_entity_state_bytes) {
        PRINT_ERROR("net_repl: component '%s' exceeds max_entity_state_bytes (%u > %u).",
                    desc->name, offset + desc->size, ctx->max_entity_state_bytes);
        return false;
    }

    NET_REPL_COMP_INFO ci = {0};
    ci.comp_id = comp_id;
    ci.name_hash = yname_hash(desc->name);
    ci.size = desc->size;
    ci.alignment = align;
    ci.state_offset = offset;

    const YSTRUCT_DESC* sdesc = desc->properties;
    for (u32 i = 0; i < sdesc->property_count; ++i) {
        const YPROPERTY_DESC* p = &sdesc->properties[i];
        if ((p->flags & YPROP_NETWORK) == 0) continue;
        if (ci.net_prop_count >= NET_REPL_MAX_FIELDS_PER_COMP) {
            PRINT_ERROR("net_repl: component '%s' has more than %u YPROP_NETWORK fields.",
                        desc->name, NET_REPL_MAX_FIELDS_PER_COMP);
            return false;
        }
        u32 f = ci.net_prop_count++;
        ci.net_prop_indices[f] = i;
        if (!ctx->exact_quaternions && p->type == YPROPERTY_TYPE_QUAT) {
            ci.quants[f].mode = NET_QUANT_QUAT_SMALLEST_THREE;
            ci.quants[f].bits = ctx->default_quat_bits;
        }
    }

    if (ci.net_prop_count == 0) return false;

    ctx->comps[ctx->comp_count++] = ci;
    ctx->state_bytes_used = offset + desc->size;
    return true;
}

u32 net_repl_register_all_components(NET_REPL_CONTEXT* ctx) {
    if (!ctx) return 0;
    u32 before = ctx->comp_count;
    u32 total = yworld_component_count(ctx->world);
    for (COMPONENT_ID id = 1U; id <= total; ++id) {
        net_repl_register_component(ctx, id);
    }
    return ctx->comp_count - before;
}

b8 net_repl_set_field_quantization(
    NET_REPL_CONTEXT* ctx,
    COMPONENT_ID comp_id,
    const char* property_name,
    const NET_PROP_QUANT* quant) {
    if (!ctx || !property_name || !property_name[0] || !quant) return false;
    i32 cidx = nr_find_comp_index(ctx, comp_id);
    if (cidx < 0) return false;
    NET_REPL_COMP_INFO* ci = &ctx->comps[cidx];
    const COMPONENT_DESC* desc = yworld_component_desc(ctx->world, comp_id);
    if (!desc || !desc->properties) return false;

    const YSTRUCT_DESC* sdesc = desc->properties;
    yname prop_hash = yname_hash(property_name);
    for (u32 f = 0; f < ci->net_prop_count; ++f) {
        const YPROPERTY_DESC* p = &sdesc->properties[ci->net_prop_indices[f]];
        if (yname_hash(p->name) == prop_hash) {
            if (!nr_quant_is_valid_for_type(p, quant)) return false;
            ci->quants[f] = *quant;
            ci->has_explicit_quant[f] = true;
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// Entity mapping & server spawn/despawn
// ---------------------------------------------------------------------------

NET_ID net_repl_spawn(NET_REPL_CONTEXT* ctx, ENTITY_HANDLE entity, ASSET_ID recipe_id, YNET_PEER_HANDLE owner_peer) {
    if (!ctx || !ctx->is_server || !yworld_is_alive(ctx->world, entity)) return NET_ID_INVALID;
    u32 existing_slot = 0;
    if (nr_rev_find(ctx, entity, &existing_slot)) {
        NET_REPL_SLOT* s = &ctx->slots[existing_slot];
        return (NET_ID){existing_slot, s->generation};
    }
    if (ctx->free_top == 0) return NET_ID_INVALID;

    u32 idx = ctx->free_slots[--ctx->free_top];
    NET_REPL_SLOT* s = &ctx->slots[idx];
    if (s->generation == 0) s->generation = 1U;
    s->entity = entity;
    s->recipe_id = recipe_id;
    s->owner = owner_peer;
    s->last_dirty_tick = 0U;
    s->active = true;

    nr_rev_insert(ctx, entity, idx);
    ctx->active_entities++;
    ctx->stats.active_entities = ctx->active_entities;
    return (NET_ID){idx, s->generation};
}

static void nr_release_slot(NET_REPL_CONTEXT* ctx, u32 idx) {
    NET_REPL_SLOT* s = &ctx->slots[idx];
    if (!s->active) return;
    nr_rev_remove(ctx, s->entity);
    s->active = false;
    s->entity = ENTITY_HANDLE_INVALID;
    s->recipe_id = ASSET_ID_NONE;
    s->owner = YNET_PEER_HANDLE_INVALID;
    s->last_dirty_tick = 0U;
    if (ctx->active_entities > 0) ctx->active_entities--;
    ctx->stats.active_entities = ctx->active_entities;

    if (s->generation == NET_REPL_MAX_GEN) {
        s->retired = true;
    } else {
        s->generation++;
        if (s->generation == 0) s->generation = 1U;
        if (ctx->free_top < ctx->max_entities) {
            ctx->free_slots[ctx->free_top++] = idx;
        }
    }
}

b8 net_repl_despawn(NET_REPL_CONTEXT* ctx, NET_ID net_id) {
    if (!ctx || !ctx->is_server || !net_id_is_valid(net_id) || net_id.index >= ctx->max_entities) return false;
    NET_REPL_SLOT* s = &ctx->slots[net_id.index];
    if (!s->active || s->generation != net_id.generation) return false;
    nr_release_slot(ctx, net_id.index);
    return true;
}

b8 net_repl_set_owner(NET_REPL_CONTEXT* ctx, NET_ID net_id, YNET_PEER_HANDLE owner_peer) {
    if (!ctx || !ctx->is_server || !net_id_is_valid(net_id) || net_id.index >= ctx->max_entities) return false;
    NET_REPL_SLOT* s = &ctx->slots[net_id.index];
    if (!s->active || s->generation != net_id.generation) return false;
    s->owner = owner_peer;
    return true;
}

ENTITY_HANDLE net_repl_resolve(const NET_REPL_CONTEXT* ctx, NET_ID net_id) {
    if (!ctx || !net_id_is_valid(net_id) || net_id.index >= ctx->max_entities) return ENTITY_HANDLE_INVALID;
    const NET_REPL_SLOT* s = &ctx->slots[net_id.index];
    if (!s->active || s->generation != net_id.generation) return ENTITY_HANDLE_INVALID;
    if (!yworld_is_alive(ctx->world, s->entity)) return ENTITY_HANDLE_INVALID;
    return s->entity;
}

NET_ID net_repl_find_net_id(const NET_REPL_CONTEXT* ctx, ENTITY_HANDLE entity) {
    if (!ctx) return NET_ID_INVALID;
    u32 idx = 0;
    if (!nr_rev_find(ctx, entity, &idx)) return NET_ID_INVALID;
    const NET_REPL_SLOT* s = &ctx->slots[idx];
    if (!s->active) return NET_ID_INVALID;
    return (NET_ID){idx, s->generation};
}

YNET_PEER_HANDLE net_repl_get_owner(const NET_REPL_CONTEXT* ctx, NET_ID net_id) {
    if (!ctx || !net_id_is_valid(net_id) || net_id.index >= ctx->max_entities) return YNET_PEER_HANDLE_INVALID;
    const NET_REPL_SLOT* s = &ctx->slots[net_id.index];
    if (!s->active || s->generation != net_id.generation) return YNET_PEER_HANDLE_INVALID;
    return s->owner;
}

b8 net_repl_is_owned_by(const NET_REPL_CONTEXT* ctx, NET_ID net_id, YNET_PEER_HANDLE peer) {
    if (!ynet_peer_handle_is_valid(peer)) return false;
    YNET_PEER_HANDLE owner = net_repl_get_owner(ctx, net_id);
    return ynet_peer_handle_is_valid(owner) && ynet_peer_handle_equals(owner, peer);
}

ASSET_ID net_repl_get_recipe(const NET_REPL_CONTEXT* ctx, NET_ID net_id) {
    if (!ctx || !net_id_is_valid(net_id) || net_id.index >= ctx->max_entities) return ASSET_ID_NONE;
    const NET_REPL_SLOT* s = &ctx->slots[net_id.index];
    if (!s->active || s->generation != net_id.generation) return ASSET_ID_NONE;
    return s->recipe_id;
}

b8 net_repl_is_server(const NET_REPL_CONTEXT* ctx) {
    return ctx ? ctx->is_server : false;
}

YWORLD* net_repl_world(const NET_REPL_CONTEXT* ctx) {
    return ctx ? ctx->world : 0;
}

YNET_ENDPOINT* net_repl_endpoint(const NET_REPL_CONTEXT* ctx) {
    return ctx ? ctx->endpoint : 0;
}

u32 net_repl_connected_clients(const NET_REPL_CONTEXT* ctx, YNET_PEER_HANDLE* out_peers, u32 max_peers) {
    if (!ctx || !ctx->is_server) return 0;
    u32 count = 0;
    for (u32 i = 0; i < ctx->max_clients; ++i) {
        if (!ctx->clients[i].connected) continue;
        if (out_peers && count < max_peers) out_peers[count] = ctx->clients[i].peer;
        count++;
    }
    return count;
}

b8 net_repl_client_slot(const NET_REPL_CONTEXT* ctx, YNET_PEER_HANDLE peer, u32* out_slot) {
    if (!ctx || !ctx->is_server || !ynet_peer_handle_is_valid(peer)) return false;
    for (u32 i = 0; i < ctx->max_clients; ++i) {
        if (ctx->clients[i].connected && ynet_peer_handle_equals(ctx->clients[i].peer, peer)) {
            if (out_slot) *out_slot = i;
            return true;
        }
    }
    return false;
}

u32 net_repl_max_clients(const NET_REPL_CONTEXT* ctx) {
    return ctx ? ctx->max_clients : 0;
}

u32 net_repl_max_entities(const NET_REPL_CONTEXT* ctx) {
    return ctx ? ctx->max_entities : 0;
}

NET_ID net_repl_slot_net_id(const NET_REPL_CONTEXT* ctx, u32 slot_index) {
    if (!ctx || slot_index >= ctx->max_entities) return NET_ID_INVALID;
    const NET_REPL_SLOT* s = &ctx->slots[slot_index];
    if (!s->active) return NET_ID_INVALID;
    return (NET_ID){slot_index, s->generation};
}

u32 net_repl_current_tick(const NET_REPL_CONTEXT* ctx) {
    return ctx ? ctx->current_tick : 0U;
}

u32 net_repl_slot_last_dirty_tick(const NET_REPL_CONTEXT* ctx, u32 slot_index) {
    if (!ctx || slot_index >= ctx->max_entities) return 0U;
    const NET_REPL_SLOT* s = &ctx->slots[slot_index];
    return s->active ? s->last_dirty_tick : 0U;
}

void net_repl_set_interest(NET_REPL_CONTEXT* ctx, NET_INTEREST_CONTEXT* interest) {
    if (!ctx || !ctx->is_server) return;
    ctx->interest = interest;
}

NET_INTEREST_CONTEXT* net_repl_get_interest(const NET_REPL_CONTEXT* ctx) {
    return ctx ? ctx->interest : 0;
}

// ---------------------------------------------------------------------------
// Connection lifecycle
// ---------------------------------------------------------------------------

b8 net_repl_on_peer_connected(NET_REPL_CONTEXT* ctx, YNET_PEER_HANDLE peer, f64 now_s) {
    if (!ctx || !ynet_peer_handle_is_valid(peer)) return false;
    if (!ctx->is_server) {
        ctx->server_peer = peer;
        ctx->has_server_peer = true;
        ctx->has_schema = false;
        ctx->schema_comp_count = 0;
        ctx->last_applied_tick = 0;
        ctx->last_spawn_seq = 0;
        ctx->last_recv_snapshot_seq = 0;
        ctx->recv_ack_bits = 0;
        ctx->has_recv_snapshot = false;
        ctx->dirty_ack = false;
        ctx->last_ack_tx_s = now_s;
        return true;
    }

    u32 existing = 0;
    if (net_repl_client_slot(ctx, peer, &existing)) return true;

    for (u32 i = 0; i < ctx->max_clients; ++i) {
        if (!ctx->clients[i].connected) {
            NET_REPL_CLIENT* c = &ctx->clients[i];
            memset(c, 0, sizeof(*c));
            c->peer = peer;
            c->connected = true;
            c->last_tx_s = now_s;
            memset(&ctx->client_entities[(u64)i * ctx->max_entities], 0,
                   sizeof(NET_REPL_CLIENT_ENTITY) * ctx->max_entities);
            memset(&ctx->pending_pkts[(u64)i * ctx->pending_history], 0,
                   sizeof(NET_REPL_PENDING_PKT) * ctx->pending_history);
            ctx->connected_client_count++;
            ctx->stats.connected_clients = ctx->connected_client_count;
            return true;
        }
    }
    return false;
}

void net_repl_on_peer_disconnected(NET_REPL_CONTEXT* ctx, YNET_PEER_HANDLE peer) {
    if (!ctx || !ynet_peer_handle_is_valid(peer)) return;
    if (!ctx->is_server) {
        if (ctx->has_server_peer && ynet_peer_handle_equals(ctx->server_peer, peer)) {
            ctx->server_peer = YNET_PEER_HANDLE_INVALID;
            ctx->has_server_peer = false;
        }
        return;
    }
    u32 slot = 0;
    if (!net_repl_client_slot(ctx, peer, &slot)) return;
    if (ctx->interest) {
        net_interest_on_peer_disconnected(ctx->interest, peer);
    }
    ctx->clients[slot].connected = false;
    ctx->clients[slot].peer = YNET_PEER_HANDLE_INVALID;
    memset(&ctx->client_entities[(u64)slot * ctx->max_entities], 0,
           sizeof(NET_REPL_CLIENT_ENTITY) * ctx->max_entities);
    memset(&ctx->pending_pkts[(u64)slot * ctx->pending_history], 0,
           sizeof(NET_REPL_PENDING_PKT) * ctx->pending_history);
    if (ctx->connected_client_count > 0) ctx->connected_client_count--;
    ctx->stats.connected_clients = ctx->connected_client_count;
}

// ---------------------------------------------------------------------------
// Server-side encoding & ticking
// ---------------------------------------------------------------------------

static inline u8* nr_ring_entity_ptr(NET_REPL_CONTEXT* ctx, u32 ring_slot, u32 ent_idx) {
    return ctx->ring_data + (((u64)ring_slot * ctx->max_entities + ent_idx) * ctx->max_entity_state_bytes);
}

static inline const u8* nr_ring_entity_cptr(const NET_REPL_CONTEXT* ctx, u32 ring_slot, u32 ent_idx) {
    return ctx->ring_data + (((u64)ring_slot * ctx->max_entities + ent_idx) * ctx->max_entity_state_bytes);
}

static b8 nr_send_schema(NET_REPL_CONTEXT* ctx, NET_REPL_CLIENT* client, f64 now_s) {
    YBITSTREAM bs;
    if (!ybitstream_writer_init(&bs, ctx->tx_buf, ctx->max_reliable_msg_bytes)) return false;
    if (!ybitstream_write_u8(&bs, NET_REPL_MSG_SCHEMA)) return false;
    if (!ybitstream_write_u8(&bs, (u8)ctx->comp_count)) return false;
    for (u32 i = 0; i < ctx->comp_count; ++i) {
        if (!ybitstream_write_u64(&bs, ctx->comps[i].name_hash)) return false;
    }
    u32 sz = ybitstream_bytes_used(&bs);
    return ynet_send(ctx->endpoint, client->peer, ctx->reliable_channel, ctx->tx_buf, sz, now_s) == YNET_OK;
}

static u64 nr_compute_field_dirty_mask(
    const NET_REPL_CONTEXT* ctx,
    u32 comp_idx,
    const u8* cur_comp,
    const u8* base_comp) {
    const NET_REPL_COMP_INFO* ci = &ctx->comps[comp_idx];
    const COMPONENT_DESC* desc = yworld_component_desc(ctx->world, ci->comp_id);
    if (!desc || !desc->properties) return 0ULL;
    const YSTRUCT_DESC* sdesc = desc->properties;
    u64 mask = 0ULL;
    for (u32 f = 0; f < ci->net_prop_count; ++f) {
        const YPROPERTY_DESC* p = &sdesc->properties[ci->net_prop_indices[f]];
        const void* a = cur_comp + p->offset;
        const void* b = base_comp + p->offset;
        if (!yproperty_equals(p, a, b)) {
            mask |= (1ULL << f);
        }
    }
    return mask;
}

static b8 nr_write_component_delta(
    const NET_REPL_CONTEXT* ctx,
    YBITSTREAM* bs,
    u32 comp_idx,
    const u8* cur_comp,
    u64 field_mask) {
    const NET_REPL_COMP_INFO* ci = &ctx->comps[comp_idx];
    const COMPONENT_DESC* desc = yworld_component_desc(ctx->world, ci->comp_id);
    if (!desc || !desc->properties) return false;
    const YSTRUCT_DESC* sdesc = desc->properties;
    if (!ybitstream_write_dirty_mask(bs, field_mask, ci->net_prop_count)) return false;
    for (u32 f = 0; f < ci->net_prop_count; ++f) {
        if ((field_mask & (1ULL << f)) == 0) continue;
        const YPROPERTY_DESC* p = &sdesc->properties[ci->net_prop_indices[f]];
        if (!nr_write_prop_internal(bs, p, cur_comp + p->offset, &ci->quants[f], ctx, 0U)) return false;
    }
    return true;
}

static b8 nr_send_spawn(NET_REPL_CONTEXT* ctx, u32 client_idx, u32 ent_idx, u32 cur_ring_slot, f64 now_s) {
    NET_REPL_CLIENT* client = &ctx->clients[client_idx];
    const NET_REPL_SLOT* s = &ctx->slots[ent_idx];
    u64 cur_present = ctx->ring_present[(u64)cur_ring_slot * ctx->max_entities + ent_idx];
    const u8* cur_data = nr_ring_entity_cptr(ctx, cur_ring_slot, ent_idx);
    u32 next_seq = client->next_spawn_seq + 1U;
    if (next_seq == 0) next_seq = 1U;

    YBITSTREAM bs;
    if (!ybitstream_writer_init(&bs, ctx->tx_buf, ctx->max_reliable_msg_bytes)) return false;
    if (!ybitstream_write_u8(&bs, NET_REPL_MSG_SPAWN)) return false;
    if (!ybitstream_write_varuint32(&bs, next_seq)) return false;
    if (!ybitstream_write_varuint32(&bs, ctx->current_tick)) return false;
    if (!ybitstream_write_varuint32(&bs, ent_idx)) return false;
    if (!ybitstream_write_varuint32(&bs, s->generation)) return false;
    if (!ybitstream_write_u64(&bs, s->recipe_id.hi)) return false;
    if (!ybitstream_write_u64(&bs, s->recipe_id.lo)) return false;
    b8 locally_owned = ynet_peer_handle_is_valid(s->owner) && ynet_peer_handle_equals(s->owner, client->peer);
    if (!ybitstream_write_bool(&bs, locally_owned)) return false;
    if (ctx->comp_count > 0 && !ybitstream_write_dirty_mask(&bs, cur_present, ctx->comp_count)) return false;

    for (u32 c = 0; c < ctx->comp_count; ++c) {
        if ((cur_present & (1ULL << c)) == 0) continue;
        const NET_REPL_COMP_INFO* ci = &ctx->comps[c];
        const COMPONENT_DESC* desc = yworld_component_desc(ctx->world, ci->comp_id);
        if (!desc || !desc->properties || !desc->properties->default_value) return false;
        const u8* cur_comp = cur_data + ci->state_offset;
        const u8* def_comp = (const u8*)desc->properties->default_value;
        u64 fmask = nr_compute_field_dirty_mask(ctx, c, cur_comp, def_comp);
        if (!nr_write_component_delta(ctx, &bs, c, cur_comp, fmask)) return false;
    }

    u32 sz = ybitstream_bytes_used(&bs);
    if (ynet_send(ctx->endpoint, client->peer, ctx->reliable_channel, ctx->tx_buf, sz, now_s) != YNET_OK) {
        return false;
    }
    client->next_spawn_seq = next_seq;
    NET_REPL_CLIENT_ENTITY* ce = &ctx->client_entities[(u64)client_idx * ctx->max_entities + ent_idx];
    ce->spawned_gen = s->generation;
    ce->spawn_seq = next_seq;
    ce->acked_gen = s->generation;
    ce->acked_tick = ctx->current_tick;
    client->last_tx_s = now_s;
    ctx->stats.spawns_sent++;
    return true;
}

static b8 nr_send_despawn(NET_REPL_CONTEXT* ctx, u32 client_idx, u32 ent_idx, u32 gen, f64 now_s) {
    NET_REPL_CLIENT* client = &ctx->clients[client_idx];
    YBITSTREAM bs;
    if (!ybitstream_writer_init(&bs, ctx->tx_buf, ctx->max_reliable_msg_bytes)) return false;
    if (!ybitstream_write_u8(&bs, NET_REPL_MSG_DESPAWN)) return false;
    if (!ybitstream_write_varuint32(&bs, ent_idx)) return false;
    if (!ybitstream_write_varuint32(&bs, gen)) return false;
    u32 sz = ybitstream_bytes_used(&bs);
    if (ynet_send(ctx->endpoint, client->peer, ctx->reliable_channel, ctx->tx_buf, sz, now_s) != YNET_OK) {
        return false;
    }
    NET_REPL_CLIENT_ENTITY* ce = &ctx->client_entities[(u64)client_idx * ctx->max_entities + ent_idx];
    ce->spawned_gen = 0U;
    ce->spawn_seq = 0U;
    ce->acked_gen = 0U;
    ce->acked_tick = 0U;
    client->last_tx_s = now_s;
    ctx->stats.despawns_sent++;
    return true;
}

static void nr_capture_world_snapshot(NET_REPL_CONTEXT* ctx, u32 cur_ring_slot, u32 prev_ring_slot, b8 has_prev) {
    ctx->ring_ticks[cur_ring_slot] = ctx->current_tick;
    for (u32 e = 0; e < ctx->max_entities; ++e) {
        NET_REPL_SLOT* s = &ctx->slots[e];
        u64 ridx = (u64)cur_ring_slot * ctx->max_entities + e;
        if (!s->active) {
            ctx->ring_gen[ridx] = 0U;
            ctx->ring_present[ridx] = 0ULL;
            continue;
        }
        ctx->ring_gen[ridx] = s->generation;
        u64 present = 0ULL;
        u8* dst = nr_ring_entity_ptr(ctx, cur_ring_slot, e);
        for (u32 c = 0; c < ctx->comp_count; ++c) {
            const NET_REPL_COMP_INFO* ci = &ctx->comps[c];
            const void* src = yworld_get(ctx->world, s->entity, ci->comp_id);
            if (!src) continue;
            present |= (1ULL << c);
            u8* cdst = dst + ci->state_offset;
            memcpy(cdst, src, ci->size);
            const COMPONENT_DESC* desc = yworld_component_desc(ctx->world, ci->comp_id);
            if (desc && desc->properties) {
                nr_canonicalize_component(ci, desc->properties, cdst);
            }
        }
        ctx->ring_present[ridx] = present;

        b8 changed = (s->last_dirty_tick == 0U);
        if (!changed && has_prev) {
            u64 pidx = (u64)prev_ring_slot * ctx->max_entities + e;
            if (ctx->ring_gen[pidx] != s->generation || ctx->ring_present[pidx] != present) {
                changed = true;
            } else {
                const u8* prev_data = nr_ring_entity_cptr(ctx, prev_ring_slot, e);
                for (u32 c = 0; c < ctx->comp_count; ++c) {
                    if ((present & (1ULL << c)) == 0) continue;
                    const NET_REPL_COMP_INFO* ci = &ctx->comps[c];
                    if (nr_compute_field_dirty_mask(ctx, c, dst + ci->state_offset, prev_data + ci->state_offset) != 0ULL) {
                        changed = true;
                        break;
                    }
                }
            }
        } else if (!has_prev) {
            changed = true;
        }
        if (changed) {
            s->last_dirty_tick = ctx->current_tick;
        }
    }
}

static b8 nr_cand_greater(const u32* indices, const f32* prios, u32 a, u32 b) {
    if (prios[a] != prios[b]) return prios[a] > prios[b];
    return indices[a] < indices[b];  // Deterministic tie-break by slot index.
}

static void nr_sort_candidates(u32* indices, f32* prios, u32 count) {
    // In-place shellsort: zero heap allocations, deterministic order, fast for game snapshot counts.
    for (u32 gap = count / 2U; gap > 0U; gap /= 2U) {
        for (u32 i = gap; i < count; ++i) {
            u32 ti = indices[i];
            f32 tp = prios[i];
            u32 j = i;
            while (j >= gap) {
                u32 pi = indices[j - gap];
                f32 pp = prios[j - gap];
                if (pp > tp || (pp == tp && pi < ti)) break;
                indices[j] = pi;
                prios[j] = pp;
                j -= gap;
            }
            indices[j] = ti;
            prios[j] = tp;
        }
    }
    (void)nr_cand_greater;
}

static b8 nr_pack_entity_delta(
    NET_REPL_CONTEXT* ctx,
    u32 client_idx,
    u32 cur_ring_slot,
    u32 e,
    u32 avail,
    u32* io_tx_len,
    u16* io_packed_count,
    u32* pent_idx,
    u32* pent_gen,
    b8* out_did_not_fit) {
    const NET_REPL_SLOT* s = &ctx->slots[e];
    NET_REPL_CLIENT_ENTITY* ce = &ctx->client_entities[(u64)client_idx * ctx->max_entities + e];
    if (out_did_not_fit) *out_did_not_fit = false;

    u64 cur_ridx = (u64)cur_ring_slot * ctx->max_entities + e;
    u64 cur_present = ctx->ring_present[cur_ridx];
    const u8* cur_data = nr_ring_entity_cptr(ctx, cur_ring_slot, e);

    u32 base_tick = ce->acked_tick;
    u32 base_slot = base_tick % ctx->history_len;
    u64 base_ridx = (u64)base_slot * ctx->max_entities + e;
    b8 has_valid_base = (ce->acked_gen == s->generation) &&
                        (base_tick != 0U) &&
                        ((ctx->current_tick - base_tick) < ctx->history_len) &&
                        (ctx->ring_ticks[base_slot] == base_tick) &&
                        (ctx->ring_gen[base_ridx] == s->generation);

    u64 base_present = has_valid_base ? ctx->ring_present[base_ridx] : 0ULL;
    const u8* base_data = has_valid_base ? nr_ring_entity_cptr(ctx, base_slot, e) : 0;

    b8 comp_mask_changed = (!has_valid_base) || (cur_present != base_present);
    u64 dirty_comp_mask = 0ULL;
    u64 field_masks[NET_REPL_MAX_COMPONENTS] = {0};

    for (u32 c = 0; c < ctx->comp_count; ++c) {
        if ((cur_present & (1ULL << c)) == 0) continue;
        const NET_REPL_COMP_INFO* ci = &ctx->comps[c];
        const u8* cur_comp = cur_data + ci->state_offset;
        const u8* cmp_base = 0;
        if (has_valid_base && (base_present & (1ULL << c)) != 0) {
            cmp_base = base_data + ci->state_offset;
        } else {
            const COMPONENT_DESC* desc = yworld_component_desc(ctx->world, ci->comp_id);
            if (!desc || !desc->properties || !desc->properties->default_value) continue;
            cmp_base = (const u8*)desc->properties->default_value;
        }
        u64 fmask = nr_compute_field_dirty_mask(ctx, c, cur_comp, cmp_base);
        // When a component is newly added or baseline expired, include it so client stays synced.
        if (fmask != 0ULL || !has_valid_base || (base_present & (1ULL << c)) == 0) {
            dirty_comp_mask |= (1ULL << c);
            field_masks[c] = fmask;
        }
    }

    if (!comp_mask_changed && dirty_comp_mask == 0ULL) return false;

    // Encode this entity into entity_tmp_buf to guarantee strict MTU budgeting with zero partial writes.
    YBITSTREAM ebs;
    if (avail == 0 || !ybitstream_writer_init(&ebs, ctx->entity_tmp_buf, ctx->max_snapshot_bytes)) {
        if (out_did_not_fit) *out_did_not_fit = true;
        return false;
    }
    b8 enc_ok = ybitstream_write_varuint32(&ebs, e) &&
                ybitstream_write_varuint32(&ebs, s->generation) &&
                ybitstream_write_bool(&ebs, comp_mask_changed);
    if (enc_ok && comp_mask_changed && ctx->comp_count > 0) {
        enc_ok = ybitstream_write_dirty_mask(&ebs, cur_present, ctx->comp_count);
    }
    if (enc_ok && ctx->comp_count > 0) {
        enc_ok = ybitstream_write_dirty_mask(&ebs, dirty_comp_mask, ctx->comp_count);
    }
    if (enc_ok) {
        for (u32 c = 0; c < ctx->comp_count; ++c) {
            if ((dirty_comp_mask & (1ULL << c)) == 0) continue;
            const NET_REPL_COMP_INFO* ci = &ctx->comps[c];
            if (!nr_write_component_delta(ctx, &ebs, c, cur_data + ci->state_offset, field_masks[c])) {
                enc_ok = false;
                break;
            }
        }
    }
    if (!enc_ok || ybitstream_has_error(&ebs)) return false;

    u32 ent_bytes = ybitstream_bytes_used(&ebs);
    if (ent_bytes > avail) {
        if (out_did_not_fit) *out_did_not_fit = true;
        return false;
    }

    memcpy(ctx->tx_buf + *io_tx_len, ctx->entity_tmp_buf, ent_bytes);
    *io_tx_len += ent_bytes;
    pent_idx[*io_packed_count] = e;
    pent_gen[*io_packed_count] = s->generation;
    (*io_packed_count)++;
    return true;
}

static void nr_send_client_snapshot(NET_REPL_CONTEXT* ctx, u32 client_idx, u32 cur_ring_slot, f64 now_s) {
    NET_REPL_CLIENT* client = &ctx->clients[client_idx];
    u32 max_bytes = ctx->max_snapshot_bytes;
    if (max_bytes <= NET_REPL_SNAPSHOT_HEADER_BYTES) return;

    u32 tx_len = NET_REPL_SNAPSHOT_HEADER_BYTES;
    u16 packed_count = 0U;
    u32 next_seq = client->next_snapshot_seq + 1U;
    if (next_seq == 0) next_seq = 1U;

    u32 pslot = next_seq % ctx->pending_history;
    NET_REPL_PENDING_PKT* pkt = &ctx->pending_pkts[(u64)client_idx * ctx->pending_history + pslot];
    u64 pent_base = ((u64)client_idx * ctx->pending_history + pslot) * ctx->max_entities_per_snapshot;
    u32* pent_idx = &ctx->pending_ent_indices[pent_base];
    u32* pent_gen = &ctx->pending_ent_gens[pent_base];

    NET_INTEREST_CONTEXT* interest = ctx->interest;
    f32 prio_threshold = interest ? net_interest_send_threshold(interest) : 0.0f;

    if (!interest) {
        u32 start = client->rr_cursor % ctx->max_entities;
        u32 next_cursor = start;
        b8 deferred = false;

        for (u32 step = 0; step < ctx->max_entities; ++step) {
            u32 e = (start + step) % ctx->max_entities;
            if (packed_count >= ctx->max_entities_per_snapshot) {
                next_cursor = e;
                deferred = true;
                break;
            }
            const NET_REPL_SLOT* s = &ctx->slots[e];
            NET_REPL_CLIENT_ENTITY* ce = &ctx->client_entities[(u64)client_idx * ctx->max_entities + e];
            if (!s->active || ce->spawned_gen != s->generation) continue;
            // Wait until the client has ACKed this entity's reliable SPAWN before sending deltas.
            if (nr_seq_newer(ce->spawn_seq, client->acked_spawn_seq)) continue;
            // Idle fast-path: client already has the latest dirty tick for this exact generation.
            if (ce->acked_gen == s->generation && ce->acked_tick >= s->last_dirty_tick && ce->acked_tick != 0U) continue;

            b8 did_not_fit = false;
            nr_pack_entity_delta(
                ctx, client_idx, cur_ring_slot, e, max_bytes - tx_len,
                &tx_len, &packed_count, pent_idx, pent_gen, &did_not_fit);
            if (did_not_fit && packed_count > 0) {
                next_cursor = e;
                deferred = true;
                ctx->stats.budget_deferred_entities++;
                break;
            }
        }
        client->rr_cursor = deferred ? next_cursor : 0U;
    } else {
        // Interest-managed path: filter by visibility & threshold, sort by descending accumulated priority.
        u32 cand_count = 0U;
        for (u32 e = 0; e < ctx->max_entities; ++e) {
            const NET_REPL_SLOT* s = &ctx->slots[e];
            NET_REPL_CLIENT_ENTITY* ce = &ctx->client_entities[(u64)client_idx * ctx->max_entities + e];
            if (!s->active || ce->spawned_gen != s->generation) continue;
            if (!net_interest_is_visible_slot(interest, client_idx, e)) continue;
            if (nr_seq_newer(ce->spawn_seq, client->acked_spawn_seq)) continue;
            if (ce->acked_gen == s->generation && ce->acked_tick >= s->last_dirty_tick && ce->acked_tick != 0U) continue;

            f32 prio = net_interest_get_priority(interest, client_idx, e);
            if (prio < prio_threshold) {
                net_interest_note_throttled(interest);
                continue;
            }
            ctx->cand_indices[cand_count] = e;
            ctx->cand_priorities[cand_count] = prio;
            cand_count++;
        }

        if (cand_count > 1U) {
            nr_sort_candidates(ctx->cand_indices, ctx->cand_priorities, cand_count);
        }

        for (u32 i = 0; i < cand_count; ++i) {
            u32 e = ctx->cand_indices[i];
            if (packed_count >= ctx->max_entities_per_snapshot) {
                ctx->stats.budget_deferred_entities += (cand_count - i);
                break;
            }
            b8 did_not_fit = false;
            nr_pack_entity_delta(
                ctx, client_idx, cur_ring_slot, e, max_bytes - tx_len,
                &tx_len, &packed_count, pent_idx, pent_gen, &did_not_fit);
            if (did_not_fit) {
                ctx->stats.budget_deferred_entities++;
                // Continue so smaller high-priority entities can still fill remaining MTU space.
            }
        }
    }

    b8 has_unacked_entity = false;
    for (u32 e = 0; e < ctx->max_entities; ++e) {
        const NET_REPL_SLOT* s = &ctx->slots[e];
        const NET_REPL_CLIENT_ENTITY* ce = &ctx->client_entities[(u64)client_idx * ctx->max_entities + e];
        if (!s->active || ce->spawned_gen != s->generation) continue;
        if (interest && (!net_interest_is_visible_slot(interest, client_idx, e) ||
                         net_interest_get_priority(interest, client_idx, e) < prio_threshold)) {
            continue;
        }
        if (ce->acked_gen != s->generation || ce->acked_tick < s->last_dirty_tick || ce->acked_tick == 0U) {
            has_unacked_entity = true;
            break;
        }
    }
    b8 need_probe = (packed_count == 0U) &&
                    (nr_seq_newer(client->next_spawn_seq, client->acked_spawn_seq) || has_unacked_entity) &&
                    ((now_s - client->last_tx_s) >= NET_REPL_PROBE_INTERVAL_S);

    if (packed_count == 0U && !need_probe) return;

    ctx->tx_buf[0] = NET_REPL_MSG_SNAPSHOT;
    nr_le32_write(ctx->tx_buf + 1U, next_seq);
    nr_le32_write(ctx->tx_buf + 5U, ctx->current_tick);
    nr_le16_write(ctx->tx_buf + 9U, packed_count);

    if (ynet_send(ctx->endpoint, client->peer, ctx->snapshot_channel, ctx->tx_buf, tx_len, now_s) == YNET_OK) {
        client->next_snapshot_seq = next_seq;
        client->last_sent_snapshot_seq = next_seq;
        client->last_tx_s = now_s;
        pkt->seq = next_seq;
        pkt->server_tick = ctx->current_tick;
        pkt->entity_count = packed_count;
        pkt->valid = true;
        if (interest) {
            for (u16 i = 0; i < packed_count; ++i) {
                net_interest_on_entity_sent(interest, client_idx, pent_idx[i]);
            }
        }
        ctx->stats.snapshots_sent++;
        ctx->stats.snapshot_bytes_sent += tx_len;
        ctx->stats.entity_deltas_sent += packed_count;
    }
}

void net_repl_server_tick(NET_REPL_CONTEXT* ctx, f64 now_s) {
    if (!ctx || !ctx->is_server) return;

    // 1. Reconcile any replicated entities destroyed directly in YWORLD.
    for (u32 e = 0; e < ctx->max_entities; ++e) {
        if (ctx->slots[e].active && !yworld_is_alive(ctx->world, ctx->slots[e].entity)) {
            nr_release_slot(ctx, e);
        }
    }

    // 2. Advance tick and capture canonical snapshot into shared ring.
    u32 prev_tick = ctx->current_tick;
    ctx->current_tick++;
    if (ctx->current_tick == 0U) ctx->current_tick = 1U;
    ctx->stats.current_tick = ctx->current_tick;
    u32 cur_slot = ctx->current_tick % ctx->history_len;
    u32 prev_slot = prev_tick % ctx->history_len;
    nr_capture_world_snapshot(ctx, cur_slot, prev_slot, prev_tick != 0U);

    // 2b. Evaluate spatial/relevance interest sets if attached.
    if (ctx->interest) {
        net_interest_evaluate(ctx->interest, now_s);
    }

    // 3. Drive schema, despawn, spawn, and delta snapshots per connected client.
    for (u32 c = 0; c < ctx->max_clients; ++c) {
        NET_REPL_CLIENT* client = &ctx->clients[c];
        if (!client->connected) continue;
        if (!client->schema_sent) {
            if (!nr_send_schema(ctx, client, now_s)) continue;
            client->schema_sent = true;
        }
        // Despawns before spawns so slot reuse (or visibility exit/re-entry) never collides on the client.
        for (u32 e = 0; e < ctx->max_entities; ++e) {
            NET_REPL_CLIENT_ENTITY* ce = &ctx->client_entities[(u64)c * ctx->max_entities + e];
            if (ce->spawned_gen != 0U &&
                (!ctx->slots[e].active ||
                 ctx->slots[e].generation != ce->spawned_gen ||
                 (ctx->interest && !net_interest_is_visible_slot(ctx->interest, c, e)))) {
                nr_send_despawn(ctx, c, e, ce->spawned_gen, now_s);
            }
        }
        for (u32 e = 0; e < ctx->max_entities; ++e) {
            const NET_REPL_SLOT* s = &ctx->slots[e];
            NET_REPL_CLIENT_ENTITY* ce = &ctx->client_entities[(u64)c * ctx->max_entities + e];
            if (s->active && ce->spawned_gen != s->generation &&
                (!ctx->interest || net_interest_is_visible_slot(ctx->interest, c, e))) {
                nr_send_spawn(ctx, c, e, cur_slot, now_s);
            }
        }
        nr_send_client_snapshot(ctx, c, cur_slot, now_s);
    }
}

// ---------------------------------------------------------------------------
// Server-side ACK handling
// ---------------------------------------------------------------------------

static void nr_ack_pending_packet(NET_REPL_CONTEXT* ctx, u32 client_idx, u32 seq) {
    u32 pslot = seq % ctx->pending_history;
    NET_REPL_PENDING_PKT* pkt = &ctx->pending_pkts[(u64)client_idx * ctx->pending_history + pslot];
    if (!pkt->valid || pkt->seq != seq) return;

    u64 pent_base = ((u64)client_idx * ctx->pending_history + pslot) * ctx->max_entities_per_snapshot;
    const u32* pent_idx = &ctx->pending_ent_indices[pent_base];
    const u32* pent_gen = &ctx->pending_ent_gens[pent_base];
    for (u16 i = 0; i < pkt->entity_count; ++i) {
        u32 e = pent_idx[i];
        u32 gen = pent_gen[i];
        if (e >= ctx->max_entities) continue;
        NET_REPL_CLIENT_ENTITY* ce = &ctx->client_entities[(u64)client_idx * ctx->max_entities + e];
        if (ce->spawned_gen == gen) {
            if (ce->acked_gen != gen || nr_seq_newer(pkt->server_tick, ce->acked_tick)) {
                ce->acked_gen = gen;
                ce->acked_tick = pkt->server_tick;
            }
        }
    }
    pkt->valid = false;
}

static void nr_handle_snapshot_ack(NET_REPL_CONTEXT* ctx, YNET_PEER_HANDLE peer, const u8* data, u32 size) {
    if (!ctx->is_server) return;
    if (size != NET_REPL_ACK_BYTES) {
        ctx->stats.malformed_packets_rejected++;
        return;
    }
    u32 client_idx = 0;
    if (!net_repl_client_slot(ctx, peer, &client_idx)) return;

    u32 ack_seq = nr_le32_read(data + 1U);
    u32 ack_bits = nr_le32_read(data + 5U);
    u32 last_spawn_seq = nr_le32_read(data + 9U);

    NET_REPL_CLIENT* client = &ctx->clients[client_idx];
    ctx->stats.acks_received++;

    if (last_spawn_seq != 0U && nr_seq_newer(last_spawn_seq, client->acked_spawn_seq) &&
        !nr_seq_newer(last_spawn_seq, client->next_spawn_seq)) {
        client->acked_spawn_seq = last_spawn_seq;
    }

    if (ack_seq != 0U) {
        if (client->last_acked_snapshot_seq == 0U || nr_seq_newer(ack_seq, client->last_acked_snapshot_seq)) {
            if (!nr_seq_newer(ack_seq, client->last_sent_snapshot_seq)) {
                client->last_acked_snapshot_seq = ack_seq;
            }
        }
        nr_ack_pending_packet(ctx, client_idx, ack_seq);
        for (u32 bit = 0; bit < 32U; ++bit) {
            if ((ack_bits & (1U << bit)) != 0U) {
                u32 older = ack_seq - (bit + 1U);
                if (older != 0U) nr_ack_pending_packet(ctx, client_idx, older);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Client-side message handling & ACK sending
// ---------------------------------------------------------------------------

static void nr_client_send_ack(NET_REPL_CONTEXT* ctx, f64 now_s) {
    if (ctx->is_server || !ctx->has_server_peer) return;
    u8 buf[NET_REPL_ACK_BYTES];
    buf[0] = NET_REPL_MSG_SNAPSHOT_ACK;
    nr_le32_write(buf + 1U, ctx->last_recv_snapshot_seq);
    nr_le32_write(buf + 5U, ctx->recv_ack_bits);
    nr_le32_write(buf + 9U, ctx->last_spawn_seq);
    if (ynet_send(ctx->endpoint, ctx->server_peer, ctx->snapshot_channel, buf, sizeof(buf), now_s) == YNET_OK) {
        ctx->dirty_ack = false;
        ctx->last_ack_tx_s = now_s;
        ctx->stats.acks_sent++;
    }
}

static void nr_client_record_snapshot_seq(NET_REPL_CONTEXT* ctx, u32 seq) {
    if (seq == 0U) return;
    if (!ctx->has_recv_snapshot) {
        ctx->has_recv_snapshot = true;
        ctx->last_recv_snapshot_seq = seq;
        ctx->recv_ack_bits = 0U;
        ctx->dirty_ack = true;
        return;
    }
    if (seq == ctx->last_recv_snapshot_seq) {
        ctx->dirty_ack = true;
        return;
    }
    if (nr_seq_newer(seq, ctx->last_recv_snapshot_seq)) {
        u32 diff = seq - ctx->last_recv_snapshot_seq;
        if (diff >= 32U) {
            ctx->recv_ack_bits = 0U;
        } else {
            ctx->recv_ack_bits = (ctx->recv_ack_bits << diff) | (1U << (diff - 1U));
        }
        ctx->last_recv_snapshot_seq = seq;
    } else {
        u32 diff = ctx->last_recv_snapshot_seq - seq;
        if (diff > 0U && diff <= 32U) {
            ctx->recv_ack_bits |= (1U << (diff - 1U));
        }
    }
    ctx->dirty_ack = true;
}

static void nr_handle_schema(NET_REPL_CONTEXT* ctx, const u8* data, u32 size) {
    if (ctx->is_server) return;
    YBITSTREAM bs;
    if (!ybitstream_reader_init(&bs, data + 1U, size - 1U)) {
        ctx->stats.malformed_packets_rejected++;
        return;
    }
    u8 count = 0;
    if (!ybitstream_read_u8(&bs, &count) || count > NET_REPL_MAX_COMPONENTS) {
        ctx->stats.malformed_packets_rejected++;
        return;
    }
    if (ybitstream_bits_remaining(&bs) != (u32)count * 64U) {
        ctx->stats.malformed_packets_rejected++;
        return;
    }

    for (u32 i = 0; i < NET_REPL_MAX_COMPONENTS; ++i) ctx->wire_to_local[i] = -1;
    for (u32 i = 0; i < count; ++i) {
        u64 hash = 0;
        if (!ybitstream_read_u64(&bs, &hash)) {
            ctx->stats.malformed_packets_rejected++;
            return;
        }
        i32 local_idx = nr_find_comp_by_hash(ctx, (yname)hash);
        if (local_idx < 0) {
            COMPONENT_ID cid = yworld_component_find(ctx->world, (yname)hash);
            if (cid != COMPONENT_ID_INVALID && net_repl_register_component(ctx, cid)) {
                local_idx = nr_find_comp_index(ctx, cid);
            }
        }
        ctx->wire_to_local[i] = local_idx;
    }
    ctx->schema_comp_count = count;
    ctx->has_schema = true;
}

static b8 nr_decode_component_delta(
    NET_REPL_CONTEXT* ctx,
    YBITSTREAM* bs,
    i32 local_comp_idx,
    u8* dst_comp,
    u64* out_field_mask) {
    if (local_comp_idx < 0 || (u32)local_comp_idx >= ctx->comp_count) {
        bs->error = true;
        return false;
    }
    const NET_REPL_COMP_INFO* ci = &ctx->comps[local_comp_idx];
    const COMPONENT_DESC* desc = yworld_component_desc(ctx->world, ci->comp_id);
    if (!desc || !desc->properties) {
        bs->error = true;
        return false;
    }
    u64 fmask = 0ULL;
    if (!ybitstream_read_dirty_mask(bs, ci->net_prop_count, &fmask)) return false;
    if (out_field_mask) *out_field_mask = fmask;

    const YSTRUCT_DESC* sdesc = desc->properties;
    for (u32 f = 0; f < ci->net_prop_count; ++f) {
        if ((fmask & (1ULL << f)) == 0) continue;
        const YPROPERTY_DESC* p = &sdesc->properties[ci->net_prop_indices[f]];
        if (!nr_read_prop_internal(bs, p, dst_comp + p->offset, &ci->quants[f], ctx, 0U)) return false;
    }
    return true;
}

static void nr_client_despawn_slot(NET_REPL_CONTEXT* ctx, u32 ent_idx, u32 gen) {
    NET_REPL_SLOT* s = &ctx->slots[ent_idx];
    if (!s->active || s->generation != gen) return;
    ENTITY_HANDLE entity = s->entity;
    ASSET_ID recipe = s->recipe_id;
    NET_ID nid = {ent_idx, gen};
    if (ctx->on_recipe_despawn) {
        ctx->on_recipe_despawn(ctx->world, nid, entity, recipe, ctx->user_data);
    } else if (yworld_is_alive(ctx->world, entity)) {
        yworld_despawn(ctx->world, entity);
    }
    nr_rev_remove(ctx, entity);
    s->active = false;
    s->entity = ENTITY_HANDLE_INVALID;
    s->recipe_id = ASSET_ID_NONE;
    s->owner = YNET_PEER_HANDLE_INVALID;
    s->generation = gen;
    if (ctx->active_entities > 0) ctx->active_entities--;
    ctx->stats.active_entities = ctx->active_entities;
}

static void nr_handle_spawn(NET_REPL_CONTEXT* ctx, const u8* data, u32 size, f64 now_s) {
    if (ctx->is_server || !ctx->has_schema) {
        ctx->stats.malformed_packets_rejected++;
        return;
    }
    YBITSTREAM bs;
    if (!ybitstream_reader_init(&bs, data + 1U, size - 1U)) {
        ctx->stats.malformed_packets_rejected++;
        return;
    }
    u32 spawn_seq = 0, server_tick = 0, ent_idx = 0, net_gen = 0;
    ASSET_ID recipe_id = ASSET_ID_NONE;
    b8 locally_owned = false;
    u64 present_mask = 0ULL;

    if (!ybitstream_read_varuint32(&bs, &spawn_seq) ||
        !ybitstream_read_varuint32(&bs, &server_tick) ||
        !ybitstream_read_varuint32(&bs, &ent_idx) ||
        !ybitstream_read_varuint32(&bs, &net_gen) ||
        !ybitstream_read_u64(&bs, &recipe_id.hi) ||
        !ybitstream_read_u64(&bs, &recipe_id.lo) ||
        !ybitstream_read_bool(&bs, &locally_owned)) {
        ctx->stats.malformed_packets_rejected++;
        return;
    }
    if (ctx->schema_comp_count > 0 && !ybitstream_read_dirty_mask(&bs, ctx->schema_comp_count, &present_mask)) {
        ctx->stats.malformed_packets_rejected++;
        return;
    }
    if (ent_idx >= ctx->max_entities || net_gen == 0U) {
        ctx->stats.malformed_packets_rejected++;
        return;
    }

    // Decode all component payloads into scratch before mutating YWORLD (atomic validation).
    memset(ctx->comp_scratch, 0, ctx->max_entity_state_bytes);
    memset(ctx->decode_comp_present, 0, ctx->comp_count);
    for (u32 w = 0; w < ctx->schema_comp_count; ++w) {
        if ((present_mask & (1ULL << w)) == 0) continue;
        i32 lidx = ctx->wire_to_local[w];
        if (lidx < 0) {
            ctx->stats.malformed_packets_rejected++;
            return;
        }
        const NET_REPL_COMP_INFO* ci = &ctx->comps[lidx];
        const COMPONENT_DESC* desc = yworld_component_desc(ctx->world, ci->comp_id);
        if (!desc || !desc->properties || !desc->properties->default_value) {
            ctx->stats.malformed_packets_rejected++;
            return;
        }
        u8* dst = ctx->comp_scratch + ci->state_offset;
        memcpy(dst, desc->properties->default_value, ci->size);
        if (!nr_decode_component_delta(ctx, &bs, lidx, dst, 0)) {
            ctx->stats.malformed_packets_rejected++;
            return;
        }
        ctx->decode_comp_present[lidx] = 1U;
    }
    if (ybitstream_has_error(&bs) || ybitstream_bits_remaining(&bs) >= 8U) {
        ctx->stats.malformed_packets_rejected++;
        return;
    }

    // Track spawn sequence even if duplicate/stale so server advances cleanly.
    if (spawn_seq != 0U && nr_seq_newer(spawn_seq, ctx->last_spawn_seq)) {
        ctx->last_spawn_seq = spawn_seq;
    }

    NET_REPL_SLOT* s = &ctx->slots[ent_idx];
    if (s->active && s->generation == net_gen) {
        nr_client_send_ack(ctx, now_s);
        return;
    }
    if (s->generation > net_gen) {
        ctx->stats.stale_updates_rejected++;
        nr_client_send_ack(ctx, now_s);
        return;
    }
    if (s->active) {
        nr_client_despawn_slot(ctx, ent_idx, s->generation);
    }

    NET_ID nid = {ent_idx, net_gen};
    ENTITY_HANDLE entity = ENTITY_HANDLE_INVALID;
    if (ctx->on_recipe_spawn) {
        entity = ctx->on_recipe_spawn(ctx->world, nid, recipe_id, locally_owned, ctx->user_data);
    }
    if (!entity_handle_is_valid(entity) || !yworld_is_alive(ctx->world, entity)) {
        entity = yworld_spawn(ctx->world, 0, 0);
    }
    if (!entity_handle_is_valid(entity)) return;

    for (u32 c = 0; c < ctx->comp_count; ++c) {
        if (!ctx->decode_comp_present[c]) continue;
        const NET_REPL_COMP_INFO* ci = &ctx->comps[c];
        const u8* src = ctx->comp_scratch + ci->state_offset;
        if (yworld_has(ctx->world, entity, ci->comp_id)) {
            void* dst = yworld_get(ctx->world, entity, ci->comp_id);
            const COMPONENT_DESC* desc = yworld_component_desc(ctx->world, ci->comp_id);
            if (dst && desc && desc->properties) {
                for (u32 f = 0; f < ci->net_prop_count; ++f) {
                    const YPROPERTY_DESC* p = &desc->properties->properties[ci->net_prop_indices[f]];
                    yproperty_set(p, dst, src + p->offset);
                }
            }
        } else {
            yworld_add(ctx->world, entity, ci->comp_id, src);
        }
    }

    s->entity = entity;
    s->recipe_id = recipe_id;
    s->owner = locally_owned ? ctx->server_peer : YNET_PEER_HANDLE_INVALID;
    s->generation = net_gen;
    s->active = true;
    nr_rev_insert(ctx, entity, ent_idx);
    ctx->active_entities++;
    ctx->stats.active_entities = ctx->active_entities;
    ctx->stats.spawns_received++;
    (void)server_tick;
    nr_client_send_ack(ctx, now_s);
}

static void nr_handle_despawn(NET_REPL_CONTEXT* ctx, const u8* data, u32 size) {
    if (ctx->is_server) {
        ctx->stats.malformed_packets_rejected++;
        return;
    }
    YBITSTREAM bs;
    if (!ybitstream_reader_init(&bs, data + 1U, size - 1U)) {
        ctx->stats.malformed_packets_rejected++;
        return;
    }
    u32 ent_idx = 0, net_gen = 0;
    if (!ybitstream_read_varuint32(&bs, &ent_idx) || !ybitstream_read_varuint32(&bs, &net_gen)) {
        ctx->stats.malformed_packets_rejected++;
        return;
    }
    if (ent_idx >= ctx->max_entities || net_gen == 0U || ybitstream_bits_remaining(&bs) >= 8U) {
        ctx->stats.malformed_packets_rejected++;
        return;
    }
    NET_REPL_SLOT* s = &ctx->slots[ent_idx];
    if (!s->active || s->generation != net_gen) {
        ctx->stats.stale_updates_rejected++;
        return;
    }
    nr_client_despawn_slot(ctx, ent_idx, net_gen);
    ctx->stats.despawns_received++;
}

static void nr_handle_snapshot(NET_REPL_CONTEXT* ctx, const u8* data, u32 size, f64 now_s) {
    if (ctx->is_server) {
        ctx->stats.malformed_packets_rejected++;
        return;
    }
    if (size < NET_REPL_SNAPSHOT_HEADER_BYTES) {
        ctx->stats.malformed_packets_rejected++;
        return;
    }
    u32 snapshot_seq = nr_le32_read(data + 1U);
    u32 server_tick = nr_le32_read(data + 5U);
    u16 entity_count = nr_le16_read(data + 9U);

    ctx->stats.snapshots_received++;
    ctx->stats.snapshot_bytes_received += size;

    if (entity_count == 0U) {
        if (size != NET_REPL_SNAPSHOT_HEADER_BYTES) {
            ctx->stats.malformed_packets_rejected++;
            return;
        }
        nr_client_record_snapshot_seq(ctx, snapshot_seq);
        if (server_tick > ctx->last_applied_tick) ctx->last_applied_tick = server_tick;
        nr_client_send_ack(ctx, now_s);
        return;
    }

    if (!ctx->has_schema) {
        ctx->stats.malformed_packets_rejected++;
        return;
    }

    // Reject out-of-order / older snapshots, still recording seq cleanly.
    if (ctx->last_applied_tick != 0U && !nr_seq_newer(server_tick, ctx->last_applied_tick)) {
        ctx->stats.stale_updates_rejected++;
        nr_client_record_snapshot_seq(ctx, snapshot_seq);
        nr_client_send_ack(ctx, now_s);
        return;
    }

    u32 pos = NET_REPL_SNAPSHOT_HEADER_BYTES;
    u32 applied_this_pkt = 0U;

    for (u16 i = 0; i < entity_count; ++i) {
        if (pos >= size) {
            ctx->stats.malformed_packets_rejected++;
            return;
        }
        YBITSTREAM ebs;
        if (!ybitstream_reader_init(&ebs, data + pos, size - pos)) {
            ctx->stats.malformed_packets_rejected++;
            return;
        }

        u32 ent_idx = 0, net_gen = 0;
        b8 comp_mask_changed = false;
        u64 present_mask = 0ULL;
        u64 dirty_mask = 0ULL;

        if (!ybitstream_read_varuint32(&ebs, &ent_idx) ||
            !ybitstream_read_varuint32(&ebs, &net_gen) ||
            !ybitstream_read_bool(&ebs, &comp_mask_changed)) {
            ctx->stats.malformed_packets_rejected++;
            return;
        }
        if (comp_mask_changed && ctx->schema_comp_count > 0 &&
            !ybitstream_read_dirty_mask(&ebs, ctx->schema_comp_count, &present_mask)) {
            ctx->stats.malformed_packets_rejected++;
            return;
        }
        if (ctx->schema_comp_count > 0 &&
            !ybitstream_read_dirty_mask(&ebs, ctx->schema_comp_count, &dirty_mask)) {
            ctx->stats.malformed_packets_rejected++;
            return;
        }

        // Decode ALL component bytes into scratch before touching YWORLD (atomic + keeps stream synced on stale IDs).
        b8 entity_live = (ent_idx < ctx->max_entities) && (net_gen != 0U) &&
                         ctx->slots[ent_idx].active && (ctx->slots[ent_idx].generation == net_gen) &&
                         yworld_is_alive(ctx->world, ctx->slots[ent_idx].entity);

        memset(ctx->decode_comp_present, 0, ctx->comp_count);
        for (u32 w = 0; w < ctx->schema_comp_count; ++w) {
            if ((dirty_mask & (1ULL << w)) == 0) continue;
            i32 lidx = ctx->wire_to_local[w];
            if (lidx < 0) {
                ctx->stats.malformed_packets_rejected++;
                return;
            }
            const NET_REPL_COMP_INFO* ci = &ctx->comps[lidx];
            const COMPONENT_DESC* desc = yworld_component_desc(ctx->world, ci->comp_id);
            if (!desc || !desc->properties || !desc->properties->default_value) {
                ctx->stats.malformed_packets_rejected++;
                return;
            }
            u8* dst = ctx->comp_scratch + ci->state_offset;
            if (entity_live) {
                const void* cur = yworld_get(ctx->world, ctx->slots[ent_idx].entity, ci->comp_id);
                memcpy(dst, cur ? cur : desc->properties->default_value, ci->size);
            } else {
                memcpy(dst, desc->properties->default_value, ci->size);
            }
            if (!nr_decode_component_delta(ctx, &ebs, lidx, dst, &ctx->decode_field_masks[lidx])) {
                ctx->stats.malformed_packets_rejected++;
                return;
            }
            ctx->decode_comp_present[lidx] = 1U;
        }

        if (ybitstream_has_error(&ebs)) {
            ctx->stats.malformed_packets_rejected++;
            return;
        }

        pos += ybitstream_bytes_used(&ebs);

        if (!entity_live) {
            ctx->stats.stale_updates_rejected++;
            continue;
        }

        ENTITY_HANDLE entity = ctx->slots[ent_idx].entity;
        if (comp_mask_changed) {
            for (u32 w = 0; w < ctx->schema_comp_count; ++w) {
                i32 lidx = ctx->wire_to_local[w];
                if (lidx < 0) continue;
                if ((present_mask & (1ULL << w)) == 0 && yworld_has(ctx->world, entity, ctx->comps[lidx].comp_id)) {
                    yworld_remove(ctx->world, entity, ctx->comps[lidx].comp_id);
                }
            }
        }
        for (u32 c = 0; c < ctx->comp_count; ++c) {
            if (!ctx->decode_comp_present[c]) continue;
            const NET_REPL_COMP_INFO* ci = &ctx->comps[c];
            u8* src = ctx->comp_scratch + ci->state_offset;
            if (yworld_has(ctx->world, entity, ci->comp_id)) {
                void* dst = yworld_get(ctx->world, entity, ci->comp_id);
                const COMPONENT_DESC* desc = yworld_component_desc(ctx->world, ci->comp_id);
                if (dst && desc && desc->properties) {
                    u64 fmask = ctx->decode_field_masks[c];
                    for (u32 f = 0; f < ci->net_prop_count; ++f) {
                        if ((fmask & (1ULL << f)) == 0) continue;
                        const YPROPERTY_DESC* p = &desc->properties->properties[ci->net_prop_indices[f]];
                        yproperty_set(p, dst, src + p->offset);
                    }
                }
            } else {
                yworld_add(ctx->world, entity, ci->comp_id, src);
            }
        }
        applied_this_pkt++;
    }

    if (pos != size) {
        ctx->stats.malformed_packets_rejected++;
        return;
    }

    ctx->last_applied_tick = server_tick;
    ctx->stats.current_tick = server_tick;
    ctx->stats.entity_deltas_applied += applied_this_pkt;
    nr_client_record_snapshot_seq(ctx, snapshot_seq);
    nr_client_send_ack(ctx, now_s);
}

b8 net_repl_handle_message(
    NET_REPL_CONTEXT* ctx,
    YNET_PEER_HANDLE peer,
    u8 channel_id,
    const u8* data,
    u32 size,
    f64 now_s) {
    (void)channel_id;
    if (!ctx || !data || size == 0U) return false;
    u8 tag = data[0];
    if (tag < NET_REPL_MSG_SCHEMA || tag > NET_REPL_MSG_SNAPSHOT_ACK) return false;

    switch (tag) {
        case NET_REPL_MSG_SCHEMA:
            nr_handle_schema(ctx, data, size);
            break;
        case NET_REPL_MSG_SPAWN:
            nr_handle_spawn(ctx, data, size, now_s);
            break;
        case NET_REPL_MSG_DESPAWN:
            nr_handle_despawn(ctx, data, size);
            break;
        case NET_REPL_MSG_SNAPSHOT:
            nr_handle_snapshot(ctx, data, size, now_s);
            break;
        case NET_REPL_MSG_SNAPSHOT_ACK:
            nr_handle_snapshot_ack(ctx, peer, data, size);
            break;
        default:
            return false;
    }
    return true;
}

void net_repl_client_tick(NET_REPL_CONTEXT* ctx, f64 now_s) {
    if (!ctx || ctx->is_server || !ctx->has_server_peer) return;
    if (ctx->dirty_ack && (now_s - ctx->last_ack_tx_s) >= NET_REPL_PROBE_INTERVAL_S) {
        nr_client_send_ack(ctx, now_s);
    }
}

void net_repl_stats(const NET_REPL_CONTEXT* ctx, NET_REPL_STATS* out_stats) {
    if (!out_stats) return;
    if (!ctx) {
        *out_stats = (NET_REPL_STATS){0};
        return;
    }
    *out_stats = ctx->stats;
}

#endif  // !YNET_DISABLED
