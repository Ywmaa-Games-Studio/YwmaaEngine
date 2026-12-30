#include "plugin_schedule.h"

#include "core/asserts.h"
#include "core/logger.h"
#include "scene/yworld_internal.h"
#include "systems/job_system.h"

#include <stdio.h>
#include <string.h>

#if defined(YMEMORY_NO_THREADS) || defined(YPLATFORM_NONE)
#define PSCHED_ATOMIC_U32 u32
#define PSCHED_ATOMIC_U64 u64
#define PSCHED_TLS static
#define psched_atomic_init_u32(p, v) (*(p) = (v))
#define psched_atomic_load_u32(p) (*(p))
#define psched_atomic_store_u32(p, v) (*(p) = (v))
#define psched_atomic_fetch_add_u32(p, v) ((*(p) += (v)) - (v))
#define psched_atomic_fetch_sub_u32(p, v) ((*(p) -= (v)) + (v))
#define psched_atomic_init_u64(p, v) (*(p) = (v))
#define psched_atomic_load_u64(p) (*(p))
#define psched_atomic_store_u64(p, v) (*(p) = (v))
static inline u64 psched_atomic_fetch_or_u64(u64* p, u64 v) {
    const u64 old = *p;
    *p = old | v;
    return old;
}
static inline u64 psched_atomic_fetch_and_u64(u64* p, u64 v) {
    const u64 old = *p;
    *p = old & v;
    return old;
}
#else
#include <stdatomic.h>
#define PSCHED_ATOMIC_U32 _Atomic u32
#define PSCHED_ATOMIC_U64 _Atomic u64
#define PSCHED_TLS static _Thread_local
#define psched_atomic_init_u32(p, v) atomic_init((p), (v))
#define psched_atomic_load_u32(p) atomic_load_explicit((p), memory_order_acquire)
#define psched_atomic_store_u32(p, v) atomic_store_explicit((p), (v), memory_order_release)
#define psched_atomic_fetch_add_u32(p, v) atomic_fetch_add_explicit((p), (v), memory_order_acq_rel)
#define psched_atomic_fetch_sub_u32(p, v) atomic_fetch_sub_explicit((p), (v), memory_order_acq_rel)
#define psched_atomic_init_u64(p, v) atomic_init((p), (v))
#define psched_atomic_load_u64(p) atomic_load_explicit((p), memory_order_acquire)
#define psched_atomic_store_u64(p, v) atomic_store_explicit((p), (v), memory_order_release)
#define psched_atomic_fetch_or_u64(p, v) atomic_fetch_or_explicit((p), (v), memory_order_release)
#define psched_atomic_fetch_and_u64(p, v) atomic_fetch_and_explicit((p), (v), memory_order_acq_rel)
#endif

#define PSCHED_MAX_COMBINED_TAGS (PLUGIN_SCHEDULE_MAX_ORDER_TAGS * 2U)
#define PSCHED_VALID_FLAGS (PLUGIN_SCHEDULE_FLAG_MAIN_THREAD_ONLY | PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD)
#define PSCHED_COMP_WORDS ((YWORLD_MAX_COMPONENTS + 1U) / 64U)

typedef struct PSCHED_ENTRY {
    char name[PLUGIN_SCHEDULE_NAME_MAX];
    yname name_hash;
    E_PLUGIN_SCHEDULE_STAGE stage;
    PFN_PLUGIN_SCHEDULE_SYSTEM fn;
    void* user_data;

    COMPONENT_SET comp_reads;
    COMPONENT_SET comp_writes;

    yname res_reads[PLUGIN_SCHEDULE_MAX_ACCESS];
    u32 res_read_count;
    yname res_writes[PLUGIN_SCHEDULE_MAX_ACCESS];
    u32 res_write_count;

    yname before_hashes[PSCHED_MAX_COMBINED_TAGS];
    u32 before_count;
    yname after_hashes[PSCHED_MAX_COMBINED_TAGS];
    u32 after_count;

    u32 flags;
    u32 owner_tag;
    u32 generation;
    u64 reg_order;
    b8 active;
} PSCHED_ENTRY;

typedef struct PSCHED_COMPILED_NODE {
    char name[PLUGIN_SCHEDULE_NAME_MAX];
    PFN_PLUGIN_SCHEDULE_SYSTEM fn;
    void* user_data;
    COMPONENT_SET comp_reads;
    COMPONENT_SET comp_writes;
    yname res_reads[PLUGIN_SCHEDULE_MAX_ACCESS];
    u32 res_read_count;
    yname res_writes[PLUGIN_SCHEDULE_MAX_ACCESS];
    u32 res_write_count;
    u32 flags;
    u32 owner_tag;
    u32 pred_count;
    u32 succ_offset;
    u32 succ_count;
} PSCHED_COMPILED_NODE;

typedef struct PSCHED_STAGE {
    PSCHED_COMPILED_NODE* nodes;
    u32 node_count;
    u32 node_capacity;

    u32* succ_indices;
    u32 succ_count;
    u32 succ_capacity;

    PSCHED_ATOMIC_U32* runtime_remaining;
    u32 remaining_capacity;

    PSCHED_ATOMIC_U64* main_ready_words;
    u32 main_ready_capacity;

    u32 edge_count;
    u32 wave_count;
    u32 max_parallelism;
    u32 main_thread_only_count;
    u32 build_generation;
    b8 has_worker_parallelism;
    b8 dirty;
    b8 built;
} PSCHED_STAGE;

struct PLUGIN_SCHEDULE {
    ALLOCATOR allocator;
    b8 single_threaded;

    PSCHED_ENTRY* entries;
    u32 entry_capacity;
    u32 active_count;
    u64 next_reg_order;

    PSCHED_STAGE stages[STAGE_COUNT];

    PFN_PLUGIN_SCHEDULE_VIOLATION violation_handler;
    void* violation_user_data;
};

typedef struct PSCHED_STAGE_EXEC {
    PLUGIN_SCHEDULE* schedule;
    PSCHED_STAGE* stage;
    E_PLUGIN_SCHEDULE_STAGE stage_id;
    const PLUGIN_SCHEDULE_RUN_PARAMS* params;
    YJOB_COUNTER* counter;
    b8 use_world_staging;
    PSCHED_ATOMIC_U32 completed;
} PSCHED_STAGE_EXEC;

typedef struct PSCHED_JOB_PAYLOAD {
    PSCHED_STAGE_EXEC* exec;
    u32 node_index;
} PSCHED_JOB_PAYLOAD;

STATIC_ASSERT(sizeof(PSCHED_JOB_PAYLOAD) <= YJOB_INLINE_MAX_BYTES, "PSCHED_JOB_PAYLOAD must fit inline in YJOB_DESC.");

typedef struct PSCHED_ACTIVE_TLS {
    PLUGIN_SCHEDULE* schedule;
    const PSCHED_COMPILED_NODE* node;
    E_PLUGIN_SCHEDULE_STAGE stage;
    b8 active;
} PSCHED_ACTIVE_TLS;

PSCHED_TLS PSCHED_ACTIVE_TLS tls_psched_active = {0};

static const char* const s_stage_names[STAGE_COUNT] = {
    "STAGE_INPUT",
    "STAGE_PRE_PHYSICS",
    "STAGE_PHYSICS",
    "STAGE_POST_PHYSICS",
    "STAGE_TRANSFORM",
    "STAGE_PRE_RENDER",
    "STAGE_RENDER_EXTRACT",
};

const char* plugin_schedule_stage_name(E_PLUGIN_SCHEDULE_STAGE stage) {
    if ((u32)stage >= (u32)STAGE_COUNT) return "STAGE_UNKNOWN";
    return s_stage_names[(u32)stage];
}

// ---- Small helpers ----

static b8 comp_set_has(const COMPONENT_SET* set, COMPONENT_ID id) {
    return (set->bits[id / 64U] >> (id % 64U)) & 1ULL;
}

static void comp_set_add(COMPONENT_SET* set, COMPONENT_ID id) {
    set->bits[id / 64U] |= 1ULL << (id % 64U);
}

static b8 comp_sets_overlap(const COMPONENT_SET* a, const COMPONENT_SET* b) {
    for (u32 i = 0; i < PSCHED_COMP_WORDS; ++i) {
        if (a->bits[i] & b->bits[i]) return true;
    }
    return false;
}

static b8 yname_list_has(const yname* list, u32 count, yname token) {
    for (u32 i = 0; i < count; ++i) {
        if (list[i] == token) return true;
    }
    return false;
}

static b8 yname_lists_overlap(const yname* a, u32 a_count, const yname* b, u32 b_count) {
    for (u32 i = 0; i < a_count; ++i) {
        if (yname_list_has(b, b_count, a[i])) return true;
    }
    return false;
}

static b8 bitset_get(const u64* row, u32 bit) {
    return (row[bit >> 6] >> (bit & 63U)) & 1ULL;
}

static void bitset_set(u64* row, u32 bit) {
    row[bit >> 6] |= 1ULL << (bit & 63U);
}

static b8 nodes_conflict(const PSCHED_ENTRY* a, const PSCHED_ENTRY* b) {
    if ((a->flags & PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD) || (b->flags & PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD)) {
        return true;
    }
    if (comp_sets_overlap(&a->comp_writes, &b->comp_reads) ||
        comp_sets_overlap(&a->comp_writes, &b->comp_writes) ||
        comp_sets_overlap(&b->comp_writes, &a->comp_reads)) {
        return true;
    }
    if (yname_lists_overlap(a->res_writes, a->res_write_count, b->res_reads, b->res_read_count) ||
        yname_lists_overlap(a->res_writes, a->res_write_count, b->res_writes, b->res_write_count) ||
        yname_lists_overlap(b->res_writes, b->res_write_count, a->res_reads, a->res_read_count)) {
        return true;
    }
    return false;
}

static void tag_push_unique(yname* out, u32* out_count, yname hash) {
    if (hash == YNAME_NONE) return;
    if (*out_count >= PSCHED_MAX_COMBINED_TAGS) return;
    if (yname_list_has(out, *out_count, hash)) return;
    out[(*out_count)++] = hash;
}

// ---- Debug violation reporting ----

static void report_violation(PLUGIN_SCHEDULE* schedule, E_PLUGIN_SCHEDULE_STAGE stage, const PSCHED_COMPILED_NODE* node,
                             E_PLUGIN_SCHEDULE_VIOLATION_KIND kind, COMPONENT_ID component, yname resource, b8 is_write) {
#if YPSCHED_DEBUG_CHECKS
    if (schedule && schedule->violation_handler) {
        const PLUGIN_SCHEDULE_VIOLATION v = {
            .kind = kind,
            .stage = stage,
            .system_name = node ? node->name : "<unknown>",
            .component = component,
            .resource = resource,
            .is_write = is_write,
        };
        schedule->violation_handler(&v, schedule->violation_user_data);
        return;
    }
    if (kind == PSCHED_VIOLATION_COMPONENT) {
        PRINT_ERROR("plugin_schedule: undeclared component %s (id=%u) by system '%s' in %s.",
                    is_write ? "WRITE" : "READ", component, node ? node->name : "<unknown>",
                    plugin_schedule_stage_name(stage));
    } else {
        PRINT_ERROR("plugin_schedule: undeclared resource %s (name='%s', hash=0x%llx) by system '%s' in %s.",
                    is_write ? "WRITE" : "READ", yname_string(resource), (unsigned long long)resource,
                    node ? node->name : "<unknown>", plugin_schedule_stage_name(stage));
    }
    YASSERT_DEBUG(false);
#else
    (void)schedule;
    (void)stage;
    (void)node;
    (void)kind;
    (void)component;
    (void)resource;
    (void)is_write;
#endif
}

static void psched_world_violation_cb(const YWORLD* world, COMPONENT_ID component, b8 is_write, void* user_data) {
    (void)world;
    (void)user_data;
    if (!tls_psched_active.active) return;
    report_violation(tls_psched_active.schedule, tls_psched_active.stage, tls_psched_active.node,
                     PSCHED_VIOLATION_COMPONENT, component, YNAME_NONE, is_write);
}

void plugin_schedule_set_violation_handler(PLUGIN_SCHEDULE* schedule, PFN_PLUGIN_SCHEDULE_VIOLATION handler, void* user_data) {
    if (!schedule) return;
    schedule->violation_handler = handler;
    schedule->violation_user_data = user_data;
}

void plugin_schedule_check_component_read(COMPONENT_ID component) {
#if YPSCHED_DEBUG_CHECKS
    if (!tls_psched_active.active || !tls_psched_active.node) return;
    const PSCHED_COMPILED_NODE* node = tls_psched_active.node;
    if (node->flags & PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD) return;
    if (component == COMPONENT_ID_INVALID || component > YWORLD_MAX_COMPONENTS) return;
    if (!comp_set_has(&node->comp_reads, component) && !comp_set_has(&node->comp_writes, component)) {
        report_violation(tls_psched_active.schedule, tls_psched_active.stage, node,
                         PSCHED_VIOLATION_COMPONENT, component, YNAME_NONE, false);
    }
#else
    (void)component;
#endif
}

void plugin_schedule_check_component_write(COMPONENT_ID component) {
#if YPSCHED_DEBUG_CHECKS
    if (!tls_psched_active.active || !tls_psched_active.node) return;
    const PSCHED_COMPILED_NODE* node = tls_psched_active.node;
    if (node->flags & PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD) return;
    if (component == COMPONENT_ID_INVALID || component > YWORLD_MAX_COMPONENTS) return;
    if (!comp_set_has(&node->comp_writes, component)) {
        report_violation(tls_psched_active.schedule, tls_psched_active.stage, node,
                         PSCHED_VIOLATION_COMPONENT, component, YNAME_NONE, true);
    }
#else
    (void)component;
#endif
}

void plugin_schedule_check_resource_read(yname resource) {
#if YPSCHED_DEBUG_CHECKS
    if (!tls_psched_active.active || !tls_psched_active.node || resource == YNAME_NONE) return;
    const PSCHED_COMPILED_NODE* node = tls_psched_active.node;
    if (node->flags & PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD) return;
    if (!yname_list_has(node->res_reads, node->res_read_count, resource) &&
        !yname_list_has(node->res_writes, node->res_write_count, resource)) {
        report_violation(tls_psched_active.schedule, tls_psched_active.stage, node,
                         PSCHED_VIOLATION_RESOURCE, COMPONENT_ID_INVALID, resource, false);
    }
#else
    (void)resource;
#endif
}

void plugin_schedule_check_resource_write(yname resource) {
#if YPSCHED_DEBUG_CHECKS
    if (!tls_psched_active.active || !tls_psched_active.node || resource == YNAME_NONE) return;
    const PSCHED_COMPILED_NODE* node = tls_psched_active.node;
    if (node->flags & PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD) return;
    if (!yname_list_has(node->res_writes, node->res_write_count, resource)) {
        report_violation(tls_psched_active.schedule, tls_psched_active.stage, node,
                         PSCHED_VIOLATION_RESOURCE, COMPONENT_ID_INVALID, resource, true);
    }
#else
    (void)resource;
#endif
}

// ---- Lifecycle ----

PLUGIN_SCHEDULE* plugin_schedule_create(const PLUGIN_SCHEDULE_CONFIG* config) {
    const ALLOCATOR alloc = config ? config->allocator : (ALLOCATOR){0};
    PLUGIN_SCHEDULE* schedule = allocator_allocate(&alloc, sizeof(*schedule), _Alignof(PLUGIN_SCHEDULE), MEMORY_TAG_ENGINE);
    if (!schedule) {
        PRINT_ERROR("plugin_schedule_create: out of memory.");
        return 0;
    }
    schedule->allocator = alloc;
    schedule->single_threaded = config ? config->single_threaded : false;
    schedule->next_reg_order = 1ULL;
    for (u32 s = 0; s < (u32)STAGE_COUNT; ++s) {
        schedule->stages[s].dirty = true;
    }
    return schedule;
}

static void stage_destroy_buffers(const ALLOCATOR* alloc, PSCHED_STAGE* stage) {
    allocator_free(alloc, stage->nodes, (u64)stage->node_capacity * sizeof(PSCHED_COMPILED_NODE));
    allocator_free(alloc, stage->succ_indices, (u64)stage->succ_capacity * sizeof(u32));
    allocator_free(alloc, stage->runtime_remaining, (u64)stage->remaining_capacity * sizeof(PSCHED_ATOMIC_U32));
    allocator_free(alloc, stage->main_ready_words, (u64)stage->main_ready_capacity * sizeof(PSCHED_ATOMIC_U64));
    *stage = (PSCHED_STAGE){0};
}

void plugin_schedule_destroy(PLUGIN_SCHEDULE* schedule) {
    if (!schedule) return;
    const ALLOCATOR alloc = schedule->allocator;
    for (u32 s = 0; s < (u32)STAGE_COUNT; ++s) {
        stage_destroy_buffers(&alloc, &schedule->stages[s]);
    }
    allocator_free(&alloc, schedule->entries, (u64)schedule->entry_capacity * sizeof(PSCHED_ENTRY));
    allocator_free(&alloc, schedule, sizeof(*schedule));
}

// ---- Registration ----

static b8 validate_and_fill_entry(const PLUGIN_SCHEDULE* schedule, const PLUGIN_SCHEDULE_SYSTEM_DESC* desc, PSCHED_ENTRY* out) {
    if (!desc || !desc->name || !desc->name[0]) {
        PRINT_ERROR("plugin_schedule_add: system name is required.");
        return false;
    }
    const u64 name_len = strlen(desc->name);
    if (name_len >= PLUGIN_SCHEDULE_NAME_MAX) {
        PRINT_ERROR("plugin_schedule_add: system name '%s' exceeds %u bytes.", desc->name, PLUGIN_SCHEDULE_NAME_MAX - 1U);
        return false;
    }
    if ((u32)desc->stage >= (u32)STAGE_COUNT) {
        PRINT_ERROR("plugin_schedule_add: invalid stage %u for system '%s'.", (u32)desc->stage, desc->name);
        return false;
    }
    if (!desc->fn) {
        PRINT_ERROR("plugin_schedule_add: system '%s' has NULL callback.", desc->name);
        return false;
    }
    if (desc->flags & ~PSCHED_VALID_FLAGS) {
        PRINT_ERROR("plugin_schedule_add: system '%s' has unknown flags 0x%x.", desc->name, desc->flags);
        return false;
    }

    const yname name_hash = yname_hash(desc->name);
    for (u32 i = 0; i < schedule->entry_capacity; ++i) {
        const PSCHED_ENTRY* e = &schedule->entries[i];
        if (e->active && e->stage == desc->stage && e->name_hash == name_hash) {
            PRINT_ERROR("plugin_schedule_add: duplicate system '%s' in %s.", desc->name, plugin_schedule_stage_name(desc->stage));
            return false;
        }
    }

    PSCHED_ENTRY entry = {0};
    memcpy(entry.name, desc->name, name_len + 1U);
    entry.name_hash = name_hash;
    entry.stage = desc->stage;
    entry.fn = desc->fn;
    entry.user_data = desc->user_data;
    entry.flags = desc->flags;
    entry.owner_tag = desc->owner_tag;

    for (u32 i = 0; i < PLUGIN_SCHEDULE_MAX_ACCESS; ++i) {
        const COMPONENT_ID id = desc->reads[i];
        if (id == COMPONENT_ID_INVALID) continue;
        if (id > YWORLD_MAX_COMPONENTS) {
            PRINT_ERROR("plugin_schedule_add: system '%s' has invalid read component ID %u.", desc->name, id);
            return false;
        }
        comp_set_add(&entry.comp_reads, id);
    }
    for (u32 i = 0; i < PLUGIN_SCHEDULE_MAX_ACCESS; ++i) {
        const COMPONENT_ID id = desc->writes[i];
        if (id == COMPONENT_ID_INVALID) continue;
        if (id > YWORLD_MAX_COMPONENTS) {
            PRINT_ERROR("plugin_schedule_add: system '%s' has invalid write component ID %u.", desc->name, id);
            return false;
        }
        if (comp_set_has(&entry.comp_writes, id)) {
            PRINT_ERROR("plugin_schedule_add: system '%s' lists component ID %u twice in writes[].", desc->name, id);
            return false;
        }
        if (comp_set_has(&entry.comp_reads, id)) {
            PRINT_ERROR("plugin_schedule_add: system '%s' lists component ID %u in both reads[] and writes[].", desc->name, id);
            return false;
        }
        comp_set_add(&entry.comp_writes, id);
    }

    for (u32 i = 0; i < PLUGIN_SCHEDULE_MAX_ACCESS; ++i) {
        const yname token = desc->resource_reads[i];
        if (token == YNAME_NONE) continue;
        if (!yname_list_has(entry.res_reads, entry.res_read_count, token)) {
            entry.res_reads[entry.res_read_count++] = token;
        }
    }
    for (u32 i = 0; i < PLUGIN_SCHEDULE_MAX_ACCESS; ++i) {
        const yname token = desc->resource_writes[i];
        if (token == YNAME_NONE) continue;
        if (yname_list_has(entry.res_writes, entry.res_write_count, token)) {
            PRINT_ERROR("plugin_schedule_add: system '%s' lists resource 0x%llx twice in resource_writes[].",
                        desc->name, (unsigned long long)token);
            return false;
        }
        if (yname_list_has(entry.res_reads, entry.res_read_count, token)) {
            PRINT_ERROR("plugin_schedule_add: system '%s' lists resource 0x%llx in both resource_reads[] and resource_writes[].",
                        desc->name, (unsigned long long)token);
            return false;
        }
        entry.res_writes[entry.res_write_count++] = token;
    }

    for (u32 i = 0; i < PLUGIN_SCHEDULE_MAX_ORDER_TAGS; ++i) {
        if (desc->before[i] && desc->before[i][0]) tag_push_unique(entry.before_hashes, &entry.before_count, yname_hash(desc->before[i]));
        if (desc->before_names[i] != YNAME_NONE) tag_push_unique(entry.before_hashes, &entry.before_count, desc->before_names[i]);
        if (desc->after[i] && desc->after[i][0]) tag_push_unique(entry.after_hashes, &entry.after_count, yname_hash(desc->after[i]));
        if (desc->after_names[i] != YNAME_NONE) tag_push_unique(entry.after_hashes, &entry.after_count, desc->after_names[i]);
    }

    *out = entry;
    return true;
}

PLUGIN_SCHEDULE_HANDLE plugin_schedule_add(PLUGIN_SCHEDULE* schedule, const PLUGIN_SCHEDULE_SYSTEM_DESC* desc) {
    if (!schedule) return PLUGIN_SCHEDULE_HANDLE_INVALID;
    PSCHED_ENTRY entry;
    if (!validate_and_fill_entry(schedule, desc, &entry)) return PLUGIN_SCHEDULE_HANDLE_INVALID;

    u32 slot = schedule->entry_capacity;
    for (u32 i = 0; i < schedule->entry_capacity; ++i) {
        if (!schedule->entries[i].active) {
            slot = i;
            break;
        }
    }
    if (slot == schedule->entry_capacity) {
        const u32 new_cap = schedule->entry_capacity ? schedule->entry_capacity * 2U : 32U;
        PSCHED_ENTRY* grown = allocator_reallocate(&schedule->allocator, schedule->entries,
                                                   (u64)schedule->entry_capacity * sizeof(PSCHED_ENTRY),
                                                   (u64)new_cap * sizeof(PSCHED_ENTRY),
                                                   _Alignof(PSCHED_ENTRY), MEMORY_TAG_ENGINE);
        if (!grown) {
            PRINT_ERROR("plugin_schedule_add: out of memory growing entry pool.");
            return PLUGIN_SCHEDULE_HANDLE_INVALID;
        }
        schedule->entries = grown;
        schedule->entry_capacity = new_cap;
    }

    u32 gen = schedule->entries[slot].generation + 1U;
    if (gen == 0U) gen = 1U;
    entry.generation = gen;
    entry.reg_order = schedule->next_reg_order++;
    entry.active = true;
    schedule->entries[slot] = entry;
    ++schedule->active_count;
    schedule->stages[(u32)entry.stage].dirty = true;
    return (PLUGIN_SCHEDULE_HANDLE){.index = slot, .generation = gen};
}

b8 plugin_schedule_remove(PLUGIN_SCHEDULE* schedule, PLUGIN_SCHEDULE_HANDLE handle) {
    if (!schedule || !plugin_schedule_handle_is_valid(handle) || handle.index >= schedule->entry_capacity) {
        return false;
    }
    PSCHED_ENTRY* entry = &schedule->entries[handle.index];
    if (!entry->active || entry->generation != handle.generation) {
        return false;
    }
    entry->active = false;
    ++entry->generation;
    if (entry->generation == 0U) entry->generation = 1U;
    --schedule->active_count;
    schedule->stages[(u32)entry->stage].dirty = true;
    return true;
}

u32 plugin_schedule_remove_by_owner(PLUGIN_SCHEDULE* schedule, u32 owner_tag) {
    if (!schedule || owner_tag == YJOB_OWNER_NONE) return 0U;
    u32 removed = 0U;
    for (u32 i = 0; i < schedule->entry_capacity; ++i) {
        PSCHED_ENTRY* entry = &schedule->entries[i];
        if (!entry->active || entry->owner_tag != owner_tag) continue;
        entry->active = false;
        ++entry->generation;
        if (entry->generation == 0U) entry->generation = 1U;
        --schedule->active_count;
        schedule->stages[(u32)entry->stage].dirty = true;
        ++removed;
    }
    return removed;
}

// ---- Per-stage DAG builder ----

static i32 find_entry_by_hash(const PSCHED_ENTRY* const* list, u32 count, yname hash) {
    for (u32 i = 0; i < count; ++i) {
        if (list[i]->name_hash == hash) return (i32)i;
    }
    return -1;
}

static b8 stage_ensure_runtime_buffers(const ALLOCATOR* alloc, PSCHED_STAGE* stage, u32 node_count, u32 succ_count) {
    if (node_count > stage->node_capacity) {
        u32 cap = stage->node_capacity ? stage->node_capacity : 16U;
        while (cap < node_count) cap *= 2U;
        PSCHED_COMPILED_NODE* grown = allocator_reallocate(alloc, stage->nodes,
                                                           (u64)stage->node_capacity * sizeof(PSCHED_COMPILED_NODE),
                                                           (u64)cap * sizeof(PSCHED_COMPILED_NODE),
                                                           _Alignof(PSCHED_COMPILED_NODE), MEMORY_TAG_ENGINE);
        if (!grown) return false;
        stage->nodes = grown;
        stage->node_capacity = cap;
    }
    if (node_count > stage->remaining_capacity) {
        u32 cap = stage->remaining_capacity ? stage->remaining_capacity : 16U;
        while (cap < node_count) cap *= 2U;
        PSCHED_ATOMIC_U32* grown = allocator_reallocate(alloc, stage->runtime_remaining,
                                                        (u64)stage->remaining_capacity * sizeof(PSCHED_ATOMIC_U32),
                                                        (u64)cap * sizeof(PSCHED_ATOMIC_U32),
                                                        _Alignof(PSCHED_ATOMIC_U32), MEMORY_TAG_ENGINE);
        if (!grown) return false;
        stage->runtime_remaining = grown;
        stage->remaining_capacity = cap;
    }
    const u32 word_count = (node_count + 63U) / 64U;
    if (word_count > stage->main_ready_capacity) {
        u32 cap = stage->main_ready_capacity ? stage->main_ready_capacity : 4U;
        while (cap < word_count) cap *= 2U;
        PSCHED_ATOMIC_U64* grown = allocator_reallocate(alloc, stage->main_ready_words,
                                                        (u64)stage->main_ready_capacity * sizeof(PSCHED_ATOMIC_U64),
                                                        (u64)cap * sizeof(PSCHED_ATOMIC_U64),
                                                        _Alignof(PSCHED_ATOMIC_U64), MEMORY_TAG_ENGINE);
        if (!grown) return false;
        stage->main_ready_words = grown;
        stage->main_ready_capacity = cap;
    }
    if (succ_count > stage->succ_capacity) {
        u32 cap = stage->succ_capacity ? stage->succ_capacity : 32U;
        while (cap < succ_count) cap *= 2U;
        u32* grown = allocator_reallocate(alloc, stage->succ_indices,
                                          (u64)stage->succ_capacity * sizeof(u32),
                                          (u64)cap * sizeof(u32),
                                          _Alignof(u32), MEMORY_TAG_ENGINE);
        if (!grown) return false;
        stage->succ_indices = grown;
        stage->succ_capacity = cap;
    }
    return true;
}

typedef struct PSCHED_BUILD_SCRATCH {
    const PSCHED_ENTRY** active;
    const PSCHED_ENTRY** ordered;
    u64* explicit_adj;
    u64* adj;
    u64* reach;
    u64* reduced;
    u32* indegree;
    b8* emitted;
    u32* topo_order;
    u32* rank_of;
    u32* levels;
    u32* wave_counts;
    u32 n;
    u32 row_words;
    u64 mat_bytes;
} PSCHED_BUILD_SCRATCH;

static void build_scratch_free(const ALLOCATOR* alloc, PSCHED_BUILD_SCRATCH* s) {
    allocator_free(alloc, s->active, (u64)s->n * sizeof(const PSCHED_ENTRY*));
    allocator_free(alloc, s->ordered, (u64)s->n * sizeof(const PSCHED_ENTRY*));
    allocator_free(alloc, s->explicit_adj, s->mat_bytes);
    allocator_free(alloc, s->adj, s->mat_bytes);
    allocator_free(alloc, s->reach, s->mat_bytes);
    allocator_free(alloc, s->reduced, s->mat_bytes);
    allocator_free(alloc, s->indegree, (u64)s->n * sizeof(u32));
    allocator_free(alloc, s->emitted, (u64)s->n * sizeof(b8));
    allocator_free(alloc, s->topo_order, (u64)s->n * sizeof(u32));
    allocator_free(alloc, s->rank_of, (u64)s->n * sizeof(u32));
    allocator_free(alloc, s->levels, (u64)s->n * sizeof(u32));
    allocator_free(alloc, s->wave_counts, (u64)s->n * sizeof(u32));
}

b8 plugin_schedule_stage_build(PLUGIN_SCHEDULE* schedule, E_PLUGIN_SCHEDULE_STAGE stage_id) {
    if (!schedule || (u32)stage_id >= (u32)STAGE_COUNT) return false;
    PSCHED_STAGE* stage = &schedule->stages[(u32)stage_id];
    if (!stage->dirty && stage->built) return true;

    u32 n = 0U;
    for (u32 i = 0; i < schedule->entry_capacity; ++i) {
        if (schedule->entries[i].active && schedule->entries[i].stage == stage_id) ++n;
    }

    if (n == 0U) {
        stage->node_count = 0U;
        stage->succ_count = 0U;
        stage->edge_count = 0U;
        stage->wave_count = 0U;
        stage->max_parallelism = 0U;
        stage->main_thread_only_count = 0U;
        stage->has_worker_parallelism = false;
        stage->dirty = false;
        stage->built = true;
        ++stage->build_generation;
        return true;
    }

    const ALLOCATOR* alloc = &schedule->allocator;
    const u32 row_words = (n + 63U) / 64U;
    const u64 mat_bytes = (u64)n * (u64)row_words * sizeof(u64);
    PSCHED_BUILD_SCRATCH sc = {.n = n, .row_words = row_words, .mat_bytes = mat_bytes};

    sc.active = allocator_allocate(alloc, (u64)n * sizeof(const PSCHED_ENTRY*), _Alignof(const PSCHED_ENTRY*), MEMORY_TAG_ENGINE);
    sc.ordered = allocator_allocate(alloc, (u64)n * sizeof(const PSCHED_ENTRY*), _Alignof(const PSCHED_ENTRY*), MEMORY_TAG_ENGINE);
    sc.explicit_adj = allocator_allocate(alloc, mat_bytes, _Alignof(u64), MEMORY_TAG_ENGINE);
    sc.adj = allocator_allocate(alloc, mat_bytes, _Alignof(u64), MEMORY_TAG_ENGINE);
    sc.reach = allocator_allocate(alloc, mat_bytes, _Alignof(u64), MEMORY_TAG_ENGINE);
    sc.reduced = allocator_allocate(alloc, mat_bytes, _Alignof(u64), MEMORY_TAG_ENGINE);
    sc.indegree = allocator_allocate(alloc, (u64)n * sizeof(u32), _Alignof(u32), MEMORY_TAG_ENGINE);
    sc.emitted = allocator_allocate(alloc, (u64)n * sizeof(b8), _Alignof(b8), MEMORY_TAG_ENGINE);
    sc.topo_order = allocator_allocate(alloc, (u64)n * sizeof(u32), _Alignof(u32), MEMORY_TAG_ENGINE);
    sc.rank_of = allocator_allocate(alloc, (u64)n * sizeof(u32), _Alignof(u32), MEMORY_TAG_ENGINE);
    sc.levels = allocator_allocate(alloc, (u64)n * sizeof(u32), _Alignof(u32), MEMORY_TAG_ENGINE);
    sc.wave_counts = allocator_allocate(alloc, (u64)n * sizeof(u32), _Alignof(u32), MEMORY_TAG_ENGINE);

    if (!sc.active || !sc.ordered || !sc.explicit_adj || !sc.adj || !sc.reach || !sc.reduced ||
        !sc.indegree || !sc.emitted || !sc.topo_order || !sc.rank_of || !sc.levels || !sc.wave_counts) {
        PRINT_ERROR("plugin_schedule_stage_build: out of memory building %s.", plugin_schedule_stage_name(stage_id));
        build_scratch_free(alloc, &sc);
        stage->built = false;
        return false;
    }

    // Step 1: Collect active entries sorted by monotonic registration order.
    u32 idx = 0U;
    for (u32 i = 0; i < schedule->entry_capacity; ++i) {
        if (schedule->entries[i].active && schedule->entries[i].stage == stage_id) {
            sc.active[idx++] = &schedule->entries[i];
        }
    }
    for (u32 i = 1U; i < n; ++i) {
        const PSCHED_ENTRY* key = sc.active[i];
        u32 j = i;
        while (j > 0U && sc.active[j - 1U]->reg_order > key->reg_order) {
            sc.active[j] = sc.active[j - 1U];
            --j;
        }
        sc.active[j] = key;
    }

    // Step 2: Populate explicit before/after adjacency matrix.
    for (u32 a = 0; a < n; ++a) {
        const PSCHED_ENTRY* ea = sc.active[a];
        for (u32 k = 0; k < ea->before_count; ++k) {
            const i32 b = find_entry_by_hash(sc.active, n, ea->before_hashes[k]);
            if (b < 0) continue;
            if ((u32)b == a) {
                PRINT_ERROR("plugin_schedule: self-dependency cycle on system '%s' (before) in %s.",
                            ea->name, plugin_schedule_stage_name(stage_id));
                build_scratch_free(alloc, &sc);
                stage->built = false;
                return false;
            }
            u64* row = sc.explicit_adj + (u64)a * row_words;
            if (!bitset_get(row, (u32)b)) {
                bitset_set(row, (u32)b);
                ++sc.indegree[(u32)b];
            }
        }
        for (u32 k = 0; k < ea->after_count; ++k) {
            const i32 b = find_entry_by_hash(sc.active, n, ea->after_hashes[k]);
            if (b < 0) continue;
            if ((u32)b == a) {
                PRINT_ERROR("plugin_schedule: self-dependency cycle on system '%s' (after) in %s.",
                            ea->name, plugin_schedule_stage_name(stage_id));
                build_scratch_free(alloc, &sc);
                stage->built = false;
                return false;
            }
            u64* row = sc.explicit_adj + (u64)b * row_words;
            if (!bitset_get(row, a)) {
                bitset_set(row, a);
                ++sc.indegree[a];
            }
        }
    }

    // Step 3: Deterministic Kahn's topological sort (tie-broken by smallest reg_order).
    u32 emitted_count = 0U;
    while (emitted_count < n) {
        u32 pick = n;
        for (u32 i = 0; i < n; ++i) {
            if (!sc.emitted[i] && sc.indegree[i] == 0U) {
                pick = i;
                break;
            }
        }
        if (pick == n) {
            char cycle_names[512];
            u32 pos = 0U;
            cycle_names[0] = '\0';
            for (u32 i = 0; i < n; ++i) {
                if (sc.emitted[i]) continue;
                const int written = snprintf(cycle_names + pos, sizeof(cycle_names) - pos,
                                             "%s%s", pos ? ", " : "", sc.active[i]->name);
                if (written <= 0 || (u32)written >= sizeof(cycle_names) - pos) break;
                pos += (u32)written;
            }
            PRINT_ERROR("plugin_schedule: cycle detected in %s involving: %s.",
                        plugin_schedule_stage_name(stage_id), cycle_names);
            build_scratch_free(alloc, &sc);
            stage->built = false;
            return false;
        }
        sc.emitted[pick] = true;
        sc.topo_order[emitted_count] = pick;
        sc.rank_of[pick] = emitted_count;
        sc.ordered[emitted_count] = sc.active[pick];
        ++emitted_count;

        const u64* row = sc.explicit_adj + (u64)pick * row_words;
        for (u32 v = 0; v < n; ++v) {
            if (bitset_get(row, v)) --sc.indegree[v];
        }
    }

    // Step 4: Build full acyclic DAG (explicit edges + read/write conflict edges) in topo_rank order.
    for (u32 a = 0; a < n; ++a) {
        const u32 u = sc.rank_of[a];
        const u64* erow = sc.explicit_adj + (u64)a * row_words;
        u64* row = sc.adj + (u64)u * row_words;
        for (u32 b = 0; b < n; ++b) {
            if (bitset_get(erow, b)) {
                const u32 v = sc.rank_of[b];
                YASSERT_DEBUG(u < v);
                bitset_set(row, v);
            }
        }
    }
    for (u32 u = 0; u < n; ++u) {
        u64* row = sc.adj + (u64)u * row_words;
        for (u32 v = u + 1U; v < n; ++v) {
            if (nodes_conflict(sc.ordered[u], sc.ordered[v])) {
                bitset_set(row, v);
            }
        }
    }

    // Step 5: Bottom-up reachability closure.
    for (u32 rev = n; rev > 0U; --rev) {
        const u32 u = rev - 1U;
        const u64* arow = sc.adj + (u64)u * row_words;
        u64* rrow = sc.reach + (u64)u * row_words;
        for (u32 v = u + 1U; v < n; ++v) {
            if (!bitset_get(arow, v)) continue;
            bitset_set(rrow, v);
            const u64* vreach = sc.reach + (u64)v * row_words;
            for (u32 w = 0; w < row_words; ++w) rrow[w] |= vreach[w];
        }
    }

#if YPSCHED_DEBUG_CHECKS
    for (u32 u = 0; u < n; ++u) {
        const u64* rrow = sc.reach + (u64)u * row_words;
        for (u32 v = u + 1U; v < n; ++v) {
            if (nodes_conflict(sc.ordered[u], sc.ordered[v])) {
                YASSERT_MSG(bitset_get(rrow, v), "DAG invariant violated: conflicting systems lack reachability edge.");
            }
        }
    }
#endif

    // Step 6: Transitive reduction.
    u32 total_edges = 0U;
    for (u32 u = 0; u < n; ++u) {
        const u64* arow = sc.adj + (u64)u * row_words;
        u64* out_row = sc.reduced + (u64)u * row_words;
        for (u32 v = u + 1U; v < n; ++v) {
            if (!bitset_get(arow, v)) continue;
            b8 redundant = false;
            for (u32 w = u + 1U; w < v; ++w) {
                if (bitset_get(arow, w) && bitset_get(sc.reach + (u64)w * row_words, v)) {
                    redundant = true;
                    break;
                }
            }
            if (!redundant) {
                bitset_set(out_row, v);
                ++total_edges;
            }
        }
    }

    // Step 7: Compute wave stats & worker parallelism flag.
    b8 has_worker_parallelism = false;
    u32 main_only_count = 0U;
    for (u32 u = 0; u < n; ++u) {
        const b8 u_main = (sc.ordered[u]->flags & PLUGIN_SCHEDULE_FLAG_MAIN_THREAD_ONLY) != 0U;
        if (u_main) ++main_only_count;
        const u64* rrow = sc.reach + (u64)u * row_words;
        for (u32 v = u + 1U; v < n; ++v) {
            if (bitset_get(rrow, v)) continue;
            const b8 v_main = (sc.ordered[v]->flags & PLUGIN_SCHEDULE_FLAG_MAIN_THREAD_ONLY) != 0U;
            if (!u_main || !v_main) {
                has_worker_parallelism = true;
            }
        }
    }

    u32 max_level = 0U;
    for (u32 u = 0; u < n; ++u) {
        const u64* out_row = sc.reduced + (u64)u * row_words;
        for (u32 v = u + 1U; v < n; ++v) {
            if (bitset_get(out_row, v)) {
                const u32 cand = sc.levels[u] + 1U;
                if (cand > sc.levels[v]) sc.levels[v] = cand;
            }
        }
        if (sc.levels[u] > max_level) max_level = sc.levels[u];
    }
    u32 max_parallelism = 0U;
    for (u32 u = 0; u < n; ++u) {
        const u32 c = ++sc.wave_counts[sc.levels[u]];
        if (c > max_parallelism) max_parallelism = c;
    }

    // Step 8: Commit into persistent zero-alloc runtime buffers.
    if (!stage_ensure_runtime_buffers(alloc, stage, n, total_edges)) {
        PRINT_ERROR("plugin_schedule_stage_build: out of memory allocating runtime buffers for %s.",
                    plugin_schedule_stage_name(stage_id));
        build_scratch_free(alloc, &sc);
        stage->built = false;
        return false;
    }

    memset(stage->nodes, 0, (u64)n * sizeof(PSCHED_COMPILED_NODE));
    u32 succ_cursor = 0U;
    for (u32 u = 0; u < n; ++u) {
        const PSCHED_ENTRY* e = sc.ordered[u];
        PSCHED_COMPILED_NODE* node = &stage->nodes[u];
        memcpy(node->name, e->name, sizeof(node->name));
        node->fn = e->fn;
        node->user_data = e->user_data;
        node->comp_reads = e->comp_reads;
        node->comp_writes = e->comp_writes;
        node->res_read_count = e->res_read_count;
        memcpy(node->res_reads, e->res_reads, (u64)e->res_read_count * sizeof(yname));
        node->res_write_count = e->res_write_count;
        memcpy(node->res_writes, e->res_writes, (u64)e->res_write_count * sizeof(yname));
        node->flags = e->flags;
        node->owner_tag = e->owner_tag;
        node->succ_offset = succ_cursor;

        const u64* out_row = sc.reduced + (u64)u * row_words;
        for (u32 v = u + 1U; v < n; ++v) {
            if (bitset_get(out_row, v)) {
                stage->succ_indices[succ_cursor++] = v;
                ++node->succ_count;
            }
        }
    }
    for (u32 u = 0; u < n; ++u) {
        const PSCHED_COMPILED_NODE* node = &stage->nodes[u];
        for (u32 k = 0; k < node->succ_count; ++k) {
            ++stage->nodes[stage->succ_indices[node->succ_offset + k]].pred_count;
        }
    }

    stage->node_count = n;
    stage->succ_count = total_edges;
    stage->edge_count = total_edges;
    stage->wave_count = max_level + 1U;
    stage->max_parallelism = max_parallelism;
    stage->main_thread_only_count = main_only_count;
    stage->has_worker_parallelism = has_worker_parallelism;
    stage->dirty = false;
    stage->built = true;
    ++stage->build_generation;

    build_scratch_free(alloc, &sc);
    return true;
}

b8 plugin_schedule_build(PLUGIN_SCHEDULE* schedule) {
    if (!schedule) return false;
    b8 ok = true;
    for (u32 s = 0; s < (u32)STAGE_COUNT; ++s) {
        if (!plugin_schedule_stage_build(schedule, (E_PLUGIN_SCHEDULE_STAGE)s)) ok = false;
    }
    return ok;
}

// ---- Execution ----

static void run_compiled_node(PSCHED_STAGE_EXEC* exec, u32 node_index, u32 worker_index) {
    const PSCHED_COMPILED_NODE* node = &exec->stage->nodes[node_index];
    YWORLD* world = exec->params->world;
    const b8 exclusive = (node->flags & PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD) != 0U;

    const PSCHED_ACTIVE_TLS prev_psched = tls_psched_active;
    tls_psched_active = (PSCHED_ACTIVE_TLS){
        .schedule = exec->schedule,
        .node = node,
        .stage = exec->stage_id,
        .active = true,
    };

    YWORLD_SCHEDULE_SYSTEM_TOKEN world_token;
    const YWORLD_ACCESS_GUARD guard = {
        .reads = &node->comp_reads,
        .writes = &node->comp_writes,
        .on_violation = psched_world_violation_cb,
        .violation_user_data = 0,
    };
    const b8 enter_world = (world != 0) && (exec->use_world_staging || (YPSCHED_DEBUG_CHECKS && !exclusive));
    if (enter_world) {
        yworld_schedule_system_enter(world, node_index, exec->use_world_staging,
                                     (YPSCHED_DEBUG_CHECKS && !exclusive) ? &guard : 0,
                                     &world_token);
    }

    const PLUGIN_SCHEDULE_CONTEXT ctx = {
        .world = world,
        .delta_time = exec->params->delta_time,
        .frame_index = exec->params->frame_index,
        .worker_index = worker_index,
        .stage = exec->stage_id,
        .frame_user_data = exec->params->frame_user_data,
    };
    node->fn(&ctx, node->user_data);

    if (enter_world) {
        yworld_schedule_system_leave(world, &world_token);
    }
    tls_psched_active = prev_psched;
}

static void dag_worker_job(void* inline_ctx, u32 worker_index);

static void execute_dag_node(PSCHED_STAGE_EXEC* exec, u32 node_index, u32 worker_index) {
    PSCHED_STAGE* stage = exec->stage;
    run_compiled_node(exec, node_index, worker_index);

    const PSCHED_COMPILED_NODE* node = &stage->nodes[node_index];
    for (u32 k = 0; k < node->succ_count; ++k) {
        const u32 v = stage->succ_indices[node->succ_offset + k];
        if (psched_atomic_fetch_sub_u32(&stage->runtime_remaining[v], 1U) == 1U) {
            const PSCHED_COMPILED_NODE* succ = &stage->nodes[v];
            if (succ->flags & PLUGIN_SCHEDULE_FLAG_MAIN_THREAD_ONLY) {
                psched_atomic_fetch_or_u64(&stage->main_ready_words[v >> 6], 1ULL << (v & 63U));
            } else {
                const PSCHED_JOB_PAYLOAD payload = {.exec = exec, .node_index = v};
                job_dispatch_inline(dag_worker_job, &payload, sizeof(payload), exec->counter, succ->owner_tag);
            }
        }
    }
    psched_atomic_fetch_add_u32(&exec->completed, 1U);
}

static void dag_worker_job(void* inline_ctx, u32 worker_index) {
    const PSCHED_JOB_PAYLOAD* payload = inline_ctx;
    execute_dag_node(payload->exec, payload->node_index, worker_index);
}

b8 plugin_schedule_run_stage(PLUGIN_SCHEDULE* schedule, E_PLUGIN_SCHEDULE_STAGE stage_id, const PLUGIN_SCHEDULE_RUN_PARAMS* params) {
    if (!schedule || (u32)stage_id >= (u32)STAGE_COUNT) return false;
    PSCHED_STAGE* stage = &schedule->stages[(u32)stage_id];
    if (stage->dirty || !stage->built) {
        if (!plugin_schedule_stage_build(schedule, stage_id)) return false;
    }

    const u32 n = stage->node_count;
    if (n == 0U) return true;

    const PLUGIN_SCHEDULE_RUN_PARAMS default_params = {0};
    const PLUGIN_SCHEDULE_RUN_PARAMS* run_params = params ? params : &default_params;
    YWORLD* world = run_params->world;

    // Staging depends only on DAG shape (not worker count) so 1-thread and N-thread match bit-for-bit.
    const b8 use_world_staging = (world != 0) && stage->has_worker_parallelism;
    const b8 use_parallel_dispatch = !schedule->single_threaded &&
                                     !job_system_is_single_threaded() &&
                                     job_system_worker_count() > 0U &&
                                     stage->has_worker_parallelism;

    if (use_world_staging) {
        COMPONENT_SET stage_writes = {0};
        b8 has_unconstrained = false;
        b8 any_write = false;
        for (u32 i = 0; i < n; ++i) {
            const PSCHED_COMPILED_NODE* node = &stage->nodes[i];
            if (node->flags & PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD) {
                has_unconstrained = true;
                break;
            }
            b8 node_has_decl = false;
            for (u32 w = 0; w < PSCHED_COMP_WORDS; ++w) {
                if (node->comp_reads.bits[w] | node->comp_writes.bits[w]) node_has_decl = true;
                if (node->comp_writes.bits[w]) {
                    stage_writes.bits[w] |= node->comp_writes.bits[w];
                    any_write = true;
                }
            }
            if (!node_has_decl && node->res_read_count == 0U && node->res_write_count == 0U) {
                has_unconstrained = true;
                break;
            }
        }
        if (!yworld_schedule_begin_writes(world, n, has_unconstrained ? 0 : &stage_writes)) {
            return false;
        }
        (void)any_write;
    }

    PSCHED_STAGE_EXEC exec = {
        .schedule = schedule,
        .stage = stage,
        .stage_id = stage_id,
        .params = run_params,
        .counter = 0,
        .use_world_staging = use_world_staging,
    };
    psched_atomic_init_u32(&exec.completed, 0U);

    if (!use_parallel_dispatch) {
        for (u32 i = 0; i < n; ++i) {
            run_compiled_node(&exec, i, 0U);
        }
    } else {
        const u32 word_count = (n + 63U) / 64U;
        for (u32 w = 0; w < word_count; ++w) {
            psched_atomic_store_u64(&stage->main_ready_words[w], 0ULL);
        }
        for (u32 i = 0; i < n; ++i) {
            psched_atomic_store_u32(&stage->runtime_remaining[i], stage->nodes[i].pred_count);
        }

        YJOB_COUNTER stage_counter;
        job_counter_init(&stage_counter);
        exec.counter = &stage_counter;

        for (u32 i = 0; i < n; ++i) {
            if (stage->nodes[i].pred_count != 0U) continue;
            if (stage->nodes[i].flags & PLUGIN_SCHEDULE_FLAG_MAIN_THREAD_ONLY) {
                psched_atomic_fetch_or_u64(&stage->main_ready_words[i >> 6], 1ULL << (i & 63U));
            } else {
                const PSCHED_JOB_PAYLOAD payload = {.exec = &exec, .node_index = i};
                job_dispatch_inline(dag_worker_job, &payload, sizeof(payload), &stage_counter, stage->nodes[i].owner_tag);
            }
        }

        while (psched_atomic_load_u32(&exec.completed) < n) {
            b8 ran_main = false;
            for (u32 w = 0; w < word_count; ++w) {
                u64 bits = psched_atomic_load_u64(&stage->main_ready_words[w]);
                while (bits != 0ULL) {
                    const u32 bit = (u32)__builtin_ctzll(bits);
                    const u64 mask = 1ULL << bit;
                    const u64 prev = psched_atomic_fetch_and_u64(&stage->main_ready_words[w], ~mask);
                    if (prev & mask) {
                        execute_dag_node(&exec, (w << 6) + bit, 0U);
                        ran_main = true;
                    }
                    bits &= ~mask;
                }
            }
            if (!ran_main && psched_atomic_load_u32(&exec.completed) < n && job_counter_value(&stage_counter) > 0U) {
                job_counter_wait(&stage_counter);
            }
        }
        job_counter_wait(&stage_counter);
    }

    b8 ok = true;
    if (use_world_staging) {
        if (!yworld_schedule_end(world, n)) ok = false;
    }
    if (world != 0) {
        if (!yworld_flush(world)) ok = false;
    }
    return ok;
}

b8 plugin_schedule_run_frame(PLUGIN_SCHEDULE* schedule, const PLUGIN_SCHEDULE_RUN_PARAMS* params) {
    if (!schedule) return false;
    for (u32 s = 0; s < (u32)STAGE_COUNT; ++s) {
        if (!plugin_schedule_run_stage(schedule, (E_PLUGIN_SCHEDULE_STAGE)s, params)) {
            return false;
        }
    }
    return true;
}

// ---- Introspection ----

b8 plugin_schedule_stage_stats(const PLUGIN_SCHEDULE* schedule, E_PLUGIN_SCHEDULE_STAGE stage_id, PLUGIN_SCHEDULE_STAGE_STATS* out_stats) {
    if (!schedule || !out_stats || (u32)stage_id >= (u32)STAGE_COUNT) return false;
    const PSCHED_STAGE* stage = &schedule->stages[(u32)stage_id];
    *out_stats = (PLUGIN_SCHEDULE_STAGE_STATS){
        .system_count = stage->node_count,
        .edge_count = stage->edge_count,
        .wave_count = stage->wave_count,
        .max_parallelism = stage->max_parallelism,
        .main_thread_only_count = stage->main_thread_only_count,
        .build_generation = stage->build_generation,
        .has_worker_parallelism = stage->has_worker_parallelism,
        .is_dirty = stage->dirty,
        .is_built = stage->built,
    };
    return true;
}

u32 plugin_schedule_system_count(const PLUGIN_SCHEDULE* schedule) {
    return schedule ? schedule->active_count : 0U;
}
