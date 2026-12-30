#include "yworld_jobs.h"

#include "core/logger.h"
#include "systems/job_system.h"
#include "yworld_internal.h"

#include <math.h>

// Threshold below which sparse-tag bitset scan is faster than parallel chunk filtering.
#define SPARSE_TAG_SCAN_LIMIT 2048U

typedef struct YPARALLEL_ACCESS {
    COMPONENT_SET reads;
    COMPONENT_SET writes;
    b8 has_reads;
    b8 has_writes;
    b8 is_nested_readonly;
} YPARALLEL_ACCESS;

typedef struct YPARALLEL_DISPATCH {
    YWORLD* world;
    void* token;
    const YWORLD_WORK_ITEM* items;
    u32 item_count;
    COMPONENT_ID tags_with[YQUERY_MAX_TERMS];
    COMPONENT_ID tags_without[YQUERY_MAX_TERMS];
    u32 tags_with_count;
    u32 tags_without_count;
    b8 filter_tags_in_worker;
    YPARALLEL_ACCESS access;
    PFN_YQUERY_CHUNK callback;
    void* user_data;
} YPARALLEL_DISPATCH;

static b8 set_overlaps(const COMPONENT_SET* a, const COMPONENT_SET* b) {
    for (u32 i = 0; i < sizeof(a->bits) / sizeof(a->bits[0]); ++i) {
        if (a->bits[i] & b->bits[i]) return true;
    }
    return false;
}

static b8 parse_access_terms(const YWORLD* world, const COMPONENT_ID* terms, COMPONENT_SET* out_set, b8* out_has_any, b8 reject_duplicates) {
    *out_set = (COMPONENT_SET){0};
    *out_has_any = false;
    if (!terms) return true;
    for (u32 i = 0; i < YQUERY_MAX_TERMS; ++i) {
        const COMPONENT_ID id = terms[i];
        if (id == COMPONENT_ID_INVALID) continue;
        if (!yworld_component_is_valid(world, id)) return false;
        if (reject_duplicates && component_set_has(out_set, id)) {
            PRINT_ERROR("yworld_query_parallel: component %u listed more than once in writes[].", id);
            return false;
        }
        component_set_add(out_set, id);
        *out_has_any = true;
    }
    return true;
}

static b8 archetype_matches(const COMPONENT_SET* with, const COMPONENT_SET* without, const ECS_ARCHETYPE* archetype) {
    u64 wrong = 0;
    for (u32 i = 0; i < sizeof(with->bits) / sizeof(with->bits[0]); ++i) {
        const u64 has = archetype->components.bits[i];
        wrong |= (with->bits[i] & ~has) | (without->bits[i] & has);
    }
    return wrong == 0;
}

static u64 tag_word_combined(const ECS_STORAGE* storage, const COMPONENT_ID* tags_with, u32 tags_with_count,
                             const COMPONENT_ID* tags_without, u32 tags_without_count, u32 word) {
    u64 bits = ~0ULL;
    for (u32 i = 0; i < tags_with_count; ++i) bits &= storage->tags[tags_with[i]].bits[word];
    for (u32 i = 0; i < tags_without_count; ++i) bits &= ~storage->tags[tags_without[i]].bits[word];
    return bits;
}

static b8 entity_passes_tags(const ECS_STORAGE* storage, const COMPONENT_ID* tags_with, u32 tags_with_count,
                             const COMPONENT_ID* tags_without, u32 tags_without_count, u32 entity_index) {
    for (u32 i = 0; i < tags_with_count; ++i) {
        if (!ecs_tag_has(storage, tags_with[i], entity_index)) return false;
    }
    for (u32 i = 0; i < tags_without_count; ++i) {
        if (ecs_tag_has(storage, tags_without[i], entity_index)) return false;
    }
    return true;
}

static u64 tag_popcount(const ECS_STORAGE* storage, const COMPONENT_ID* tags_with, u32 tags_with_count,
                        const COMPONENT_ID* tags_without, u32 tags_without_count) {
    if (!storage->slot_count) return 0;
    const u32 word_count = (storage->slot_count + 63U) / 64U;
    const u32 tail_bits = storage->slot_count & 63U;
    const u64 tail_mask = tail_bits ? ((1ULL << tail_bits) - 1ULL) : ~0ULL;
    u64 total = 0;
    for (u32 w = 0; w < word_count; ++w) {
        u64 bits = tag_word_combined(storage, tags_with, tags_with_count, tags_without, tags_without_count, w);
        if (w + 1U == word_count) bits &= tail_mask;
        total += (u64)__builtin_popcountll(bits);
    }
    return total;
}

static b8 collect_archetype_chunks(YWORLD* world, const COMPONENT_SET* with, const COMPONENT_SET* without,
                                   YWORLD_WORK_ITEM** out_items, u32* out_count) {
    const ECS_STORAGE* storage = yworld_storage(world);
    u32 total = 0;
    for (u32 a = 0; a < storage->archetype_count; ++a) {
        const ECS_ARCHETYPE* arch = storage->archetypes[a];
        if (arch->chunk_count && archetype_matches(with, without, arch)) total += arch->chunk_count;
    }
    *out_count = total;
    if (!total) {
        *out_items = 0;
        return true;
    }
    YWORLD_WORK_ITEM* items = yworld_parallel_items_reserve(world, total);
    if (!items) return false;
    u32 idx = 0;
    for (u32 a = 0; a < storage->archetype_count; ++a) {
        const ECS_ARCHETYPE* arch = storage->archetypes[a];
        if (!arch->chunk_count || !archetype_matches(with, without, arch)) continue;
        for (u32 c = 0; c < arch->chunk_count; ++c) {
            const u32 before = c * arch->chunk_capacity;
            const u32 count = YMIN(arch->chunk_capacity, arch->entity_count - before);
            items[idx++] = (YWORLD_WORK_ITEM){.archetype = a, .chunk = c, .row = 0U, .count = count};
        }
    }
    *out_items = items;
    return true;
}

static b8 collect_tagged_groups(YWORLD* world, const COMPONENT_SET* with, const COMPONENT_SET* without,
                                const COMPONENT_ID* tags_with, u32 tags_with_count,
                                const COMPONENT_ID* tags_without, u32 tags_without_count,
                                YWORLD_WORK_ITEM** out_items, u32* out_count) {
    const ECS_STORAGE* storage = yworld_storage(world);
    u32 capacity = 64U;
    u32 count = 0U;
    YWORLD_WORK_ITEM* items = yworld_parallel_items_reserve(world, capacity);
    if (!items) return false;

    u64 index = 0;
    while (index < storage->slot_count) {
        const u64 bits = tag_word_combined(storage, tags_with, tags_with_count, tags_without, tags_without_count, (u32)(index / 64U)) & (~0ULL << (index % 64U));
        if (!bits) {
            index = (index / 64U + 1U) * 64U;
            continue;
        }
        index = (index / 64U) * 64U + (u32)__builtin_ctzll(bits);
        if (index >= storage->slot_count) break;
        const ECS_SLOT* slot = ecs_slot_at(storage, (u32)index);
        ++index;
        if (slot->state != ECS_SLOT_ALIVE) continue;
        const ECS_ARCHETYPE* arch = storage->archetypes[slot->archetype];
        if (!archetype_matches(with, without, arch)) continue;

        const u32 row = slot->row % arch->chunk_capacity;
        u32 run = 1U;
        u64 word = bits;
        for (; row + run < arch->chunk_capacity && index < storage->slot_count; ++run, ++index) {
            if ((index & 63U) == 0U) {
                word = tag_word_combined(storage, tags_with, tags_with_count, tags_without, tags_without_count, (u32)(index / 64U));
            }
            if (!((word >> (index & 63U)) & 1ULL)) break;
            const ECS_SLOT* next = ecs_slot_at(storage, (u32)index);
            if (next->state != ECS_SLOT_ALIVE || next->archetype != slot->archetype || next->row != slot->row + run) break;
        }

        if (count == capacity) {
            capacity *= 2U;
            items = yworld_parallel_items_reserve(world, capacity);
            if (!items) return false;
        }
        items[count++] = (YWORLD_WORK_ITEM){
            .archetype = slot->archetype,
            .chunk = slot->row / arch->chunk_capacity,
            .row = row,
            .count = run,
        };
    }
    *out_items = items;
    *out_count = count;
    return true;
}

static void dispatch_item_slice(const YPARALLEL_DISPATCH* d, u32 chunk_index, u32 worker_slot, const YWORLD_WORK_ITEM* item) {
    const ECS_STORAGE* storage = yworld_storage(d->world);
    const ECS_ARCHETYPE* arch = storage->archetypes[item->archetype];
    const ENTITY_HANDLE* base_entities = (const ENTITY_HANDLE*)arch->chunks[item->chunk];

    if (!d->filter_tags_in_worker && d->tags_without_count == 0U) {
        YQUERY_CHUNK chunk = {
            .world = d->world,
            .count = item->count,
            .entities = base_entities + item->row,
            .chunk_index = chunk_index,
            .worker_index = worker_slot,
            .archetype_index = item->archetype,
            .chunk_in_archetype = item->chunk,
            .row_offset = item->row,
            .internal_access = &d->access,
        };
        d->callback(&chunk, d->user_data);
        return;
    }

    const u32 with_count = d->filter_tags_in_worker ? d->tags_with_count : 0U;
    u32 first = item->row;
    const u32 limit = item->row + item->count;
    while (first < limit) {
        while (first < limit && !entity_passes_tags(storage, d->tags_with, with_count, d->tags_without, d->tags_without_count, base_entities[first].index)) {
            ++first;
        }
        u32 end = first;
        while (end < limit && entity_passes_tags(storage, d->tags_with, with_count, d->tags_without, d->tags_without_count, base_entities[end].index)) {
            ++end;
        }
        if (end > first) {
            YQUERY_CHUNK chunk = {
                .world = d->world,
                .count = end - first,
                .entities = base_entities + first,
                .chunk_index = chunk_index,
                .worker_index = worker_slot,
                .archetype_index = item->archetype,
                .chunk_in_archetype = item->chunk,
                .row_offset = first,
                .internal_access = &d->access,
            };
            d->callback(&chunk, d->user_data);
        }
        first = end;
    }
}

static void pquery_range_fn(u32 start, u32 end, void* ctx, u32 job_worker_index) {
    const YPARALLEL_DISPATCH* d = ctx;
    u32 worker_slot = 0U;
    yworld_parallel_worker_enter(d->world, d->token, job_worker_index, &worker_slot);
    for (u32 c = start; c < end; ++c) {
        yworld_parallel_chunk_begin(d->world, worker_slot, c);
        dispatch_item_slice(d, c, worker_slot, &d->items[c]);
        yworld_parallel_chunk_end(d->world, worker_slot, c);
    }
    yworld_parallel_worker_leave(d->world, d->token, worker_slot);
}

// Nested same-world yworld_query_parallel fallback: inline without touching outer dispatch state.
// Inside an outer parallel query it is read-only; inside a parallel schedule stage it allows declared writes
// and stages commands/sparse tags into the system's dedicated schedule slot.
static b8 run_nested_inline(YWORLD* world, const COMPONENT_SET* with, const COMPONENT_SET* without,
                            const COMPONENT_ID* tags_with, u32 tags_with_count,
                            const COMPONENT_ID* tags_without, u32 tags_without_count,
                            YPARALLEL_ACCESS access, b8 is_readonly, u32 worker_slot,
                            PFN_YQUERY_CHUNK callback, void* user_data) {
    access.is_nested_readonly = is_readonly;
    YPARALLEL_DISPATCH d = {
        .world = world,
        .tags_with_count = tags_with_count,
        .tags_without_count = tags_without_count,
        .filter_tags_in_worker = tags_with_count > 0U,
        .access = access,
        .callback = callback,
        .user_data = user_data,
    };
    for (u32 i = 0; i < tags_with_count; ++i) d.tags_with[i] = tags_with[i];
    for (u32 i = 0; i < tags_without_count; ++i) d.tags_without[i] = tags_without[i];

    const ECS_STORAGE* storage = yworld_storage(world);
    u32 chunk_index = 0U;
    for (u32 a = 0; a < storage->archetype_count; ++a) {
        const ECS_ARCHETYPE* arch = storage->archetypes[a];
        if (!arch->chunk_count || !archetype_matches(with, without, arch)) continue;
        for (u32 c = 0; c < arch->chunk_count; ++c) {
            const u32 before = c * arch->chunk_capacity;
            const u32 count = YMIN(arch->chunk_capacity, arch->entity_count - before);
            const YWORLD_WORK_ITEM item = {.archetype = a, .chunk = c, .row = 0U, .count = count};
            dispatch_item_slice(&d, chunk_index++, worker_slot, &item);
        }
    }
    return true;
}

b8 yworld_query_parallel(YWORLD* world, const YQUERY_PARALLEL_DESC* desc, PFN_YQUERY_CHUNK callback, void* user_data) {
    if (!world || !desc || !callback) {
        PRINT_ERROR("yworld_query_parallel: invalid arguments.");
        return false;
    }

    COMPONENT_SET with, without;
    COMPONENT_ID tags_with[YQUERY_MAX_TERMS], tags_without[YQUERY_MAX_TERMS];
    u32 tags_with_count = 0U, tags_without_count = 0U;
    if (!yworld_query_terms_parse(world, &desc->query, &with, &without, tags_with, &tags_with_count, tags_without, &tags_without_count)) {
        return false;
    }

    YPARALLEL_ACCESS access = {0};
    if (!parse_access_terms(world, desc->reads, &access.reads, &access.has_reads, false) ||
        !parse_access_terms(world, desc->writes, &access.writes, &access.has_writes, true)) {
        return false;
    }
    if (set_overlaps(&access.reads, &access.writes)) {
        PRINT_ERROR("yworld_query_parallel: a component cannot appear in both reads[] and writes[].");
        return false;
    }

    for (u32 i = 0; i < YQUERY_MAX_TERMS; ++i) {
        if (desc->reads[i] != COMPONENT_ID_INVALID) yworld_debug_check_component_access(world, desc->reads[i], false);
        if (desc->writes[i] != COMPONENT_ID_INVALID) yworld_debug_check_component_access(world, desc->writes[i], true);
    }

    if (yworld_parallel_depth(world) > 0U) {
        return run_nested_inline(world, &with, &without, tags_with, tags_with_count, tags_without, tags_without_count, access, true, 0U, callback, user_data);
    }
    if (yworld_schedule_depth(world) > 0U) {
        return run_nested_inline(world, &with, &without, tags_with, tags_with_count, tags_without, tags_without_count, access, false, yworld_current_parallel_slot(world), callback, user_data);
    }

    const ECS_STORAGE* storage = yworld_storage(world);
    YWORLD_WORK_ITEM* items = 0;
    u32 item_count = 0U;
    b8 filter_tags_in_worker = false;

    if (tags_with_count > 0U) {
        const u64 pop = tag_popcount(storage, tags_with, tags_with_count, tags_without, tags_without_count);
        if (pop == 0U) return true;
        u64 matching_entities = 0;
        for (u32 a = 0; a < storage->archetype_count; ++a) {
            const ECS_ARCHETYPE* arch = storage->archetypes[a];
            if (arch->entity_count && archetype_matches(&with, &without, arch)) matching_entities += arch->entity_count;
        }
        if (matching_entities == 0U) return true;
        if (pop < SPARSE_TAG_SCAN_LIMIT || pop < matching_entities / 8ULL) {
            if (!collect_tagged_groups(world, &with, &without, tags_with, tags_with_count, tags_without, tags_without_count, &items, &item_count)) {
                return false;
            }
        } else {
            filter_tags_in_worker = true;
            if (!collect_archetype_chunks(world, &with, &without, &items, &item_count)) return false;
        }
    } else {
        if (!collect_archetype_chunks(world, &with, &without, &items, &item_count)) return false;
    }

    if (!item_count) return true;

    // Pre-detach shared snapshot chunks and mark dirty on the launcher thread before parallel workers run (TSan-clean).
    if (access.has_writes || !access.has_reads) {
        ECS_STORAGE* mut_storage = yworld_storage(world);
        for (u32 i = 0U; i < item_count; ++i) {
            ECS_ARCHETYPE* arch = mut_storage->archetypes[items[i].archetype];
            if (!ecs_chunk_prepare_write(mut_storage, arch, items[i].chunk)) {
                PRINT_ERROR("yworld_query_parallel: no memory to detach shared snapshot chunk.");
                return false;
            }
        }
    }

    void* token = 0;
    if (!yworld_parallel_begin(world, item_count, &token)) return false;

    YPARALLEL_DISPATCH dispatch = {
        .world = world,
        .token = token,
        .items = items,
        .item_count = item_count,
        .tags_with_count = tags_with_count,
        .tags_without_count = tags_without_count,
        .filter_tags_in_worker = filter_tags_in_worker,
        .access = access,
        .callback = callback,
        .user_data = user_data,
    };
    for (u32 i = 0; i < tags_with_count; ++i) dispatch.tags_with[i] = tags_with[i];
    for (u32 i = 0; i < tags_without_count; ++i) dispatch.tags_without[i] = tags_without[i];

    const u32 workers = job_system_worker_count();
    const u32 grain = desc->grain ? desc->grain : (workers ? YMAX(1U, item_count / (workers * 4U)) : item_count);
    if (job_system_is_single_threaded() || workers == 0U || item_count <= grain) {
        pquery_range_fn(0U, item_count, &dispatch, 0U);
    } else {
        job_parallel_for(item_count, grain, pquery_range_fn, &dispatch, desc->owner_tag);
    }

    return yworld_parallel_end(world, token, item_count);
}

static void* chunk_column_raw(const YQUERY_CHUNK* chunk, COMPONENT_ID component, b8 for_write) {
    if (!chunk || !chunk->count || !chunk->world || !yworld_component_is_valid(chunk->world, component)) return 0;
    yworld_debug_check_component_access(chunk->world, component, for_write);
    const YPARALLEL_ACCESS* access = chunk->internal_access;
    if (access) {
        if (for_write && access->is_nested_readonly) {
            PRINT_ERROR("yquery_chunk_column_write: nested same-world yworld_query_parallel is read-only.");
            return 0;
        }
        if (access->has_reads || access->has_writes) {
            if (for_write) {
                if (!component_set_has(&access->writes, component)) {
                    PRINT_ERROR("yquery_chunk_column_write: component %u was not declared in writes[].", component);
                    return 0;
                }
            } else {
                if (!component_set_has(&access->reads, component) && !component_set_has(&access->writes, component)) {
                    PRINT_ERROR("yquery_chunk_column_read: component %u was not declared in reads[] or writes[].", component);
                    return 0;
                }
            }
        }
    }
    const ECS_STORAGE* storage = yworld_storage(chunk->world);
    const ECS_ARCHETYPE* arch = storage->archetypes[chunk->archetype_index];
    const ECS_COLUMN* column = ecs_column(arch, component);
    if (!column || !column->size) return 0;
    return arch->chunks[chunk->chunk_in_archetype] + column->offset + (size_t)chunk->row_offset * column->size;
}

const void* yquery_chunk_column_read(const YQUERY_CHUNK* chunk, COMPONENT_ID component) {
    return chunk_column_raw(chunk, component, false);
}

void* yquery_chunk_column_write(YQUERY_CHUNK* chunk, COMPONENT_ID component) {
    return chunk_column_raw(chunk, component, true);
}

void* yquery_chunk_column(YQUERY_CHUNK* chunk, COMPONENT_ID component) {
    return chunk_column_raw(chunk, component, true);
}

void yquery_chunk_tag_add(YQUERY_CHUNK* chunk, COMPONENT_ID tag) {
    if (!chunk || !chunk->count || !chunk->world || !yworld_component_is_valid(chunk->world, tag)) return;
    yworld_debug_check_component_access(chunk->world, tag, true);
    if (!yworld_component_is_sparse(chunk->world, tag)) {
        PRINT_ERROR("yquery_chunk_tag_add: component %u isn't a sparse tag.", tag);
        return;
    }
    const YPARALLEL_ACCESS* access = chunk->internal_access;
    if (access && access->is_nested_readonly) {
        PRINT_ERROR("yquery_chunk_tag_add: nested same-world yworld_query_parallel is read-only.");
        return;
    }
    yworld_parallel_tag_stage_range(chunk->world, chunk->worker_index, chunk->archetype_index, chunk->chunk_in_archetype, chunk->row_offset, chunk->count, tag, true);
}

void yquery_chunk_tag_remove(YQUERY_CHUNK* chunk, COMPONENT_ID tag) {
    if (!chunk || !chunk->count || !chunk->world || !yworld_component_is_valid(chunk->world, tag)) return;
    yworld_debug_check_component_access(chunk->world, tag, true);
    if (!yworld_component_is_sparse(chunk->world, tag)) {
        PRINT_ERROR("yquery_chunk_tag_remove: component %u isn't a sparse tag.", tag);
        return;
    }
    const YPARALLEL_ACCESS* access = chunk->internal_access;
    if (access && access->is_nested_readonly) {
        PRINT_ERROR("yquery_chunk_tag_remove: nested same-world yworld_query_parallel is read-only.");
        return;
    }
    yworld_parallel_tag_stage_range(chunk->world, chunk->worker_index, chunk->archetype_index, chunk->chunk_in_archetype, chunk->row_offset, chunk->count, tag, false);
}

// ---- Deterministic fixed-timestep & multi-world batch runners ----

void yfixed_stepper_init(YFIXED_STEPPER* stepper, f64 fixed_dt, u32 max_substeps) {
    if (!stepper) return;
    stepper->fixed_dt = (fixed_dt > 0.0 && isfinite(fixed_dt)) ? fixed_dt : (1.0 / 60.0);
    stepper->accumulator = 0.0;
    stepper->tick = 0ULL;
    stepper->max_substeps = max_substeps ? max_substeps : 8U;
}

u32 yfixed_stepper_advance(YFIXED_STEPPER* stepper, f64 frame_dt, PFN_YWORLD_TICK tick_fn, YWORLD* world, void* user_data) {
    if (!stepper || !tick_fn || !world) return 0U;
    if (frame_dt > 0.0 && isfinite(frame_dt)) {
        stepper->accumulator += frame_dt;
    }
    u32 steps = 0U;
    while (stepper->accumulator + 1e-12 >= stepper->fixed_dt && steps < stepper->max_substeps) {
        stepper->accumulator -= stepper->fixed_dt;
        if (stepper->accumulator < 0.0) stepper->accumulator = 0.0;
        ysim_tick_guard_begin();
        tick_fn(world, stepper->fixed_dt, stepper->tick++, user_data);
        ysim_tick_guard_end();
        yworld_flush(world);
        ++steps;
    }
    if (steps == stepper->max_substeps && stepper->accumulator >= stepper->fixed_dt) {
        stepper->accumulator = fmod(stepper->accumulator, stepper->fixed_dt);
    }
    return steps;
}

f64 yfixed_stepper_alpha(const YFIXED_STEPPER* stepper) {
    if (!stepper || stepper->fixed_dt <= 0.0) return 0.0;
    const f64 alpha = stepper->accumulator / stepper->fixed_dt;
    if (alpha < 0.0) return 0.0;
    return alpha >= 1.0 ? 0.999999999 : alpha;
}

typedef struct YWORLD_BATCH_CTX {
    const YWORLD_BATCH_ENTRY* worlds;
    f64 fixed_dt;
    u64 start_tick;
    u32 step_count;
    PFN_YWORLD_TICK tick_fn;
} YWORLD_BATCH_CTX;

static void batch_range_fn(u32 start, u32 end, void* ctx, u32 worker_index) {
    (void)worker_index;
    const YWORLD_BATCH_CTX* b = ctx;
    for (u32 i = start; i < end; ++i) {
        YWORLD* world = b->worlds[i].world;
        if (!world) continue;
        for (u32 s = 0; s < b->step_count; ++s) {
            b->tick_fn(world, b->fixed_dt, b->start_tick + s, b->worlds[i].user_data);
            yworld_flush(world);
        }
    }
}

void yworld_step_batch(const YWORLD_BATCH_ENTRY* worlds, u32 world_count, f64 fixed_dt, u64 start_tick, u32 step_count, PFN_YWORLD_TICK tick_fn, u32 owner_tag) {
    if (!worlds || !world_count || !step_count || !tick_fn) return;
    YWORLD_BATCH_CTX ctx = {
        .worlds = worlds,
        .fixed_dt = fixed_dt,
        .start_tick = start_tick,
        .step_count = step_count,
        .tick_fn = tick_fn,
    };
    if (job_system_is_single_threaded() || job_system_worker_count() == 0U || world_count <= 1U) {
        batch_range_fn(0U, world_count, &ctx, 0U);
    } else {
        job_parallel_for(world_count, 1U, batch_range_fn, &ctx, owner_tag);
    }
}
