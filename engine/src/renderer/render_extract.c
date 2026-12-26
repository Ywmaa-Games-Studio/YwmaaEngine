#include "render_extract.h"

#include "core/logger.h"
#include "core/thread_profiler.h"
#include "core/ymemory.h"
#include "platform/cpu_topology.h"

#if defined(RENDER_EXTRACT_NO_THREADS)
static const RENDER_EXTRACT_FRAME* tls_active_extract = 0;
static b8 tls_is_render_thread = false;
#define EXTRACT_LOAD_ACQUIRE(ptr) (*(ptr))
#define EXTRACT_STORE_RELEASE(ptr, val) (*(ptr) = (val))
#else
static _Thread_local const RENDER_EXTRACT_FRAME* tls_active_extract = 0;
static _Thread_local b8 tls_is_render_thread = false;
#define EXTRACT_LOAD_ACQUIRE(ptr) atomic_load_explicit((ptr), memory_order_acquire)
#define EXTRACT_STORE_RELEASE(ptr, val) atomic_store_explicit((ptr), (val), memory_order_release)
#endif

static void slot_destroy(RENDER_EXTRACT_FRAME* slot) {
    if (slot->world_objects.objects) {
        yfree(slot->world_objects.objects);
        slot->world_objects.objects = 0;
    }
    if (slot->world_objects.transparent_indices) {
        yfree(slot->world_objects.transparent_indices);
        slot->world_objects.transparent_indices = 0;
    }
    slot->world_objects.capacity = 0;
    slot->world_objects.count = 0;
    slot->world_objects.transparent_count = 0;
    slot->world_objects.source_id = 0;
    slot->world_objects.revision = 0;

    if (slot->skinning.joints) {
        yfree(slot->skinning.joints);
        slot->skinning.joints = 0;
    }
    if (slot->skinning.chunks) {
        yfree(slot->skinning.chunks);
        slot->skinning.chunks = 0;
    }
    slot->skinning.joint_capacity = 0;
    slot->skinning.chunk_capacity = 0;
    slot->skinning.joint_count = 0;
    slot->skinning.chunk_count = 0;
    slot->skinning.has_data = false;

    if (slot->materials.buffer) {
        yfree(slot->materials.buffer);
        slot->materials.buffer = 0;
    }
    slot->materials.synced_revision = 0;
    slot->materials.shadow_revision = 0;
    slot->materials.valid = false;

    linear_allocator_destroy(&slot->arena);
    yzero_memory(slot, sizeof(*slot));
}

static b8 slot_init(RENDER_EXTRACT_FRAME* slot) {
    yzero_memory(slot, sizeof(*slot));
    linear_allocator_create_growable(RENDER_EXTRACT_ARENA_DEFAULT_SIZE, RENDER_EXTRACT_ARENA_DEFAULT_SIZE, &slot->arena);
    slot->materials.buffer = yallocate_aligned(sizeof(RENDER_MATERIAL_BUFFER), 16, MEMORY_TAG_ENGINE);
    if (!slot->materials.buffer) {
        linear_allocator_destroy(&slot->arena);
        return false;
    }
    yzero_memory(slot->materials.buffer, sizeof(RENDER_MATERIAL_BUFFER));
    return true;
}

E_RENDER_EXTRACT_MODE render_extract_resolve_mode_for_topology(
    E_RENDER_THREAD_MODE requested,
    b8 is_xr,
    b8 is_web,
    const CPU_TOPOLOGY* topology) {
#if defined(RENDER_EXTRACT_NO_THREADS)
    (void)requested;
    (void)is_xr;
    (void)is_web;
    (void)topology;
    return RENDER_EXTRACT_MODE_ZERO_LAG;
#else
    if (is_xr || is_web) {
        return RENDER_EXTRACT_MODE_ZERO_LAG;
    }
    if (requested == RENDER_THREAD_MODE_OFF) {
        return RENDER_EXTRACT_MODE_ZERO_LAG;
    }
    if (requested == RENDER_THREAD_MODE_ON) {
        return RENDER_EXTRACT_MODE_OVERLAPPED;
    }
    if (!topology || topology->total_core_count <= 1U) {
        return RENDER_EXTRACT_MODE_ZERO_LAG;
    }
    if (topology->is_heterogeneous) {
        return topology->p_core_count >= 3U ? RENDER_EXTRACT_MODE_OVERLAPPED : RENDER_EXTRACT_MODE_ZERO_LAG;
    }
    return RENDER_EXTRACT_MODE_OVERLAPPED;
#endif
}

E_RENDER_EXTRACT_MODE render_extract_resolve_mode(
    E_RENDER_THREAD_MODE requested,
    b8 is_xr,
    b8 is_web,
    i32 processor_count) {
#if defined(RENDER_EXTRACT_NO_THREADS)
    (void)requested;
    (void)is_xr;
    (void)is_web;
    (void)processor_count;
    return RENDER_EXTRACT_MODE_ZERO_LAG;
#else
    if (is_xr || is_web) {
        return RENDER_EXTRACT_MODE_ZERO_LAG;
    }
    if (requested == RENDER_THREAD_MODE_OFF) {
        return RENDER_EXTRACT_MODE_ZERO_LAG;
    }
    if (requested == RENDER_THREAD_MODE_ON) {
        return RENDER_EXTRACT_MODE_OVERLAPPED;
    }
    return processor_count > 1 ? RENDER_EXTRACT_MODE_OVERLAPPED : RENDER_EXTRACT_MODE_ZERO_LAG;
#endif
}

const RENDER_EXTRACT_FRAME* render_extract_active_get(void) {
    return tls_active_extract;
}

b8 render_extract_is_render_thread(void) {
    return tls_is_render_thread;
}

u64 render_extract_pipeline_submitted_seq(const RENDER_EXTRACT_PIPELINE* pipeline) {
    return pipeline ? EXTRACT_LOAD_ACQUIRE(&pipeline->submitted_seq) : 0;
}

u64 render_extract_pipeline_completed_seq(const RENDER_EXTRACT_PIPELINE* pipeline) {
    return pipeline ? EXTRACT_LOAD_ACQUIRE(&pipeline->completed_seq) : 0;
}

u64 render_extract_pipeline_thread_id(const RENDER_EXTRACT_PIPELINE* pipeline) {
    return pipeline ? pipeline->render_thread_id : 0;
}

b8 render_extract_pipeline_is_render_thread(const RENDER_EXTRACT_PIPELINE* pipeline) {
#if defined(RENDER_EXTRACT_NO_THREADS)
    (void)pipeline;
    return false;
#else
    if (!pipeline || !EXTRACT_LOAD_ACQUIRE(&pipeline->thread_running)) {
        return false;
    }
    return tls_is_render_thread && platform_current_thread_id() == pipeline->render_thread_id;
#endif
}

b8 render_extract_pipeline_last_ok(const RENDER_EXTRACT_PIPELINE* pipeline) {
    return pipeline ? EXTRACT_LOAD_ACQUIRE(&pipeline->last_frame_ok) : false;
}

b8 render_extract_pipeline_take_main_sync(RENDER_EXTRACT_PIPELINE* pipeline) {
    if (!pipeline) {
        return false;
    }
#if defined(RENDER_EXTRACT_NO_THREADS)
    b8 flag = pipeline->needs_main_thread_sync;
    pipeline->needs_main_thread_sync = false;
    return flag;
#else
    return atomic_exchange_explicit(&pipeline->needs_main_thread_sync, false, memory_order_acq_rel);
#endif
}

void render_extract_pipeline_request_main_sync(RENDER_EXTRACT_PIPELINE* pipeline) {
    if (pipeline) {
        EXTRACT_STORE_RELEASE(&pipeline->needs_main_thread_sync, true);
    }
}

u32 render_retire_drain(RENDER_RETIRE_QUEUE* queue, u64 completed_frame, b8 force_all) {
    if (!queue) {
        return 0;
    }
    u32 drained = 0;
    while (queue->count > 0) {
        RENDER_RETIRE_ENTRY* entry = &queue->entries[queue->head];
        if (!force_all && entry->retire_after_frame > completed_frame) {
            break;
        }
        RENDER_RETIRE_ENTRY copy = *entry;
        queue->head = (queue->head + 1u) % RENDER_RETIRE_MAX_ENTRIES;
        queue->count--;
        if (copy.fn) {
            copy.fn(copy.payload, copy.payload_size);
        }
        drained++;
    }
    return drained;
}

b8 render_retire_enqueue(
    RENDER_EXTRACT_PIPELINE* pipeline,
    u64 retire_after_frame,
    PFN_render_retire_fn fn,
    const void* payload,
    u32 payload_size) {
    if (!pipeline || !fn || payload_size > RENDER_RETIRE_PAYLOAD_SIZE) {
        return false;
    }
    u64 completed = EXTRACT_LOAD_ACQUIRE(&pipeline->completed_seq);
    if (retire_after_frame <= completed) {
        fn(payload, payload_size);
        return true;
    }
    RENDER_RETIRE_QUEUE* q = &pipeline->retire_queue;
    if (q->count == RENDER_RETIRE_MAX_ENTRIES) {
        if (!render_extract_pipeline_is_render_thread(pipeline)) {
            render_extract_pipeline_flush(pipeline);
        }
        render_retire_drain(q, EXTRACT_LOAD_ACQUIRE(&pipeline->completed_seq), true);
        if (q->count == RENDER_RETIRE_MAX_ENTRIES) {
            fn(payload, payload_size);
            return true;
        }
    }
    RENDER_RETIRE_ENTRY* entry = &q->entries[q->tail];
    entry->retire_after_frame = retire_after_frame;
    entry->fn = fn;
    entry->payload_size = payload_size;
    if (payload && payload_size > 0) {
        ycopy_memory(entry->payload, payload, payload_size);
    }
    q->tail = (q->tail + 1u) % RENDER_RETIRE_MAX_ENTRIES;
    q->count++;
    return true;
}

#if !defined(RENDER_EXTRACT_NO_THREADS)
static u32 render_thread_proc(void* params) {
    RENDER_EXTRACT_PIPELINE* p = (RENDER_EXTRACT_PIPELINE*)params;
    p->render_thread_id = platform_current_thread_id();
    tls_is_render_thread = true;

    const CPU_TOPOLOGY* topo = cpu_topology_get();
    if (topo && topo->is_heterogeneous && topo->p_core_count >= 2U && !cpu_affinity_mask_is_empty(&topo->p_core_mask)) {
        cpu_topology_set_current_thread_affinity(&topo->p_core_mask);
    }
    cpu_topology_set_current_thread_qos(CPU_CORE_CLASS_PERFORMANCE);

    EXTRACT_STORE_RELEASE(&p->thread_running, true);
    ythread_park_wake_all(&p->done_park);

    while (true) {
        u32 epoch = ythread_park_load(&p->work_park);
        u64 completed = EXTRACT_LOAD_ACQUIRE(&p->completed_seq);
        u64 submitted = EXTRACT_LOAD_ACQUIRE(&p->submitted_seq);
        if (completed >= submitted) {
            if (EXTRACT_LOAD_ACQUIRE(&p->stop_requested)) {
                break;
            }
            thread_profiler_park_begin(THREAD_TRACK_RENDER);
            ythread_park_wait(&p->work_park, epoch);
            thread_profiler_park_end(THREAD_TRACK_RENDER);
            continue;
        }

        u64 seq = completed + 1u;
        u32 s = (u32)((seq - 1u) % RENDER_EXTRACT_SLOT_COUNT);
        EXTRACT_STORE_RELEASE(&p->slot_state[s], RENDER_EXTRACT_SLOT_EXECUTING);

        RENDER_EXTRACT_FRAME* frame = &p->slots[s];
        tls_active_extract = frame;
        thread_profiler_work_begin(THREAD_TRACK_RENDER);
        b8 ok = p->execute_cb ? p->execute_cb(frame, p->execute_ctx) : true;
        thread_profiler_work_end(THREAD_TRACK_RENDER, 1ULL, 0ULL);
        tls_active_extract = 0;

        EXTRACT_STORE_RELEASE(&p->last_frame_ok, ok);
        // Critical completion ordering: release slot & advance completed_seq BEFORE waking waiters.
        EXTRACT_STORE_RELEASE(&p->slot_state[s], RENDER_EXTRACT_SLOT_FREE);
        EXTRACT_STORE_RELEASE(&p->completed_seq, seq);
        ythread_park_wake_all(&p->done_park);
    }

    tls_active_extract = 0;
    tls_is_render_thread = false;
    EXTRACT_STORE_RELEASE(&p->thread_running, false);
    ythread_park_wake_all(&p->done_park);
    return 0;
}
#endif

b8 render_extract_pipeline_init(
    RENDER_EXTRACT_PIPELINE* pipeline,
    E_RENDER_EXTRACT_MODE mode,
    PFN_render_extract_execute execute_cb,
    void* execute_ctx) {
    if (!pipeline) {
        return false;
    }
    yzero_memory(pipeline, sizeof(*pipeline));
#if defined(RENDER_EXTRACT_NO_THREADS)
    mode = RENDER_EXTRACT_MODE_ZERO_LAG;
#endif
    pipeline->mode = mode;
    pipeline->execute_cb = execute_cb;
    pipeline->execute_ctx = execute_ctx;
    EXTRACT_STORE_RELEASE(&pipeline->last_frame_ok, true);

    for (u32 i = 0; i < RENDER_EXTRACT_SLOT_COUNT; ++i) {
        if (!slot_init(&pipeline->slots[i])) {
            for (u32 j = 0; j < i; ++j) {
                slot_destroy(&pipeline->slots[j]);
            }
            yzero_memory(pipeline, sizeof(*pipeline));
            return false;
        }
        EXTRACT_STORE_RELEASE(&pipeline->slot_state[i], RENDER_EXTRACT_SLOT_FREE);
    }

    if (!ythread_park_init(&pipeline->work_park, 0) || !ythread_park_init(&pipeline->done_park, 0)) {
        ythread_park_destroy(&pipeline->work_park);
        ythread_park_destroy(&pipeline->done_park);
        for (u32 i = 0; i < RENDER_EXTRACT_SLOT_COUNT; ++i) {
            slot_destroy(&pipeline->slots[i]);
        }
        yzero_memory(pipeline, sizeof(*pipeline));
        return false;
    }

#if !defined(RENDER_EXTRACT_NO_THREADS)
    if (mode == RENDER_EXTRACT_MODE_OVERLAPPED) {
        if (!ythread_create(render_thread_proc, pipeline, false, &pipeline->thread)) {
            PRINT_WARNING("render_extract: failed to spawn Render Thread; falling back to 0-lag mode.");
            pipeline->mode = RENDER_EXTRACT_MODE_ZERO_LAG;
        } else {
            while (!EXTRACT_LOAD_ACQUIRE(&pipeline->thread_running)) {
                u32 epoch = ythread_park_load(&pipeline->done_park);
                if (EXTRACT_LOAD_ACQUIRE(&pipeline->thread_running)) {
                    break;
                }
                ythread_park_wait_timeout(&pipeline->done_park, epoch, 1000u);
            }
        }
    }
#endif

    const CPU_TOPOLOGY* topo = cpu_topology_get();
    E_CPU_CORE_CLASS render_core_class = (topo && topo->is_heterogeneous) ? CPU_CORE_CLASS_PERFORMANCE : CPU_CORE_CLASS_UNKNOWN;
    thread_profiler_track_register(
        THREAD_TRACK_RENDER,
        THREAD_TRACK_KIND_RENDER,
        render_core_class,
        pipeline->mode == RENDER_EXTRACT_MODE_ZERO_LAG,
        pipeline->mode == RENDER_EXTRACT_MODE_OVERLAPPED ? "Render" : "Render (0-lag)");

    pipeline->initialized = true;
    return true;
}

void render_extract_pipeline_flush(RENDER_EXTRACT_PIPELINE* pipeline) {
    if (!pipeline || !pipeline->initialized) {
        return;
    }
#if !defined(RENDER_EXTRACT_NO_THREADS)
    if (EXTRACT_LOAD_ACQUIRE(&pipeline->thread_running) && !render_extract_pipeline_is_render_thread(pipeline)) {
        u64 target = EXTRACT_LOAD_ACQUIRE(&pipeline->submitted_seq);
        while (EXTRACT_LOAD_ACQUIRE(&pipeline->completed_seq) < target) {
            u32 epoch = ythread_park_load(&pipeline->done_park);
            if (EXTRACT_LOAD_ACQUIRE(&pipeline->completed_seq) >= target) {
                break;
            }
            if (!EXTRACT_LOAD_ACQUIRE(&pipeline->thread_running)) {
                break;
            }
            ythread_park_wait(&pipeline->done_park, epoch);
        }
    }
#endif
    render_retire_drain(&pipeline->retire_queue, EXTRACT_LOAD_ACQUIRE(&pipeline->completed_seq), false);
}

void render_extract_pipeline_shutdown(RENDER_EXTRACT_PIPELINE* pipeline) {
    if (!pipeline || !pipeline->initialized) {
        return;
    }
    render_extract_pipeline_flush(pipeline);

#if !defined(RENDER_EXTRACT_NO_THREADS)
    if (pipeline->mode == RENDER_EXTRACT_MODE_OVERLAPPED) {
        EXTRACT_STORE_RELEASE(&pipeline->stop_requested, true);
        ythread_park_wake_all(&pipeline->work_park);
        ythread_join(&pipeline->thread);
    }
#endif
    thread_profiler_track_unregister(THREAD_TRACK_RENDER);

    render_retire_drain(&pipeline->retire_queue, EXTRACT_LOAD_ACQUIRE(&pipeline->completed_seq), true);
    ythread_park_destroy(&pipeline->work_park);
    ythread_park_destroy(&pipeline->done_park);

    for (u32 i = 0; i < RENDER_EXTRACT_SLOT_COUNT; ++i) {
        slot_destroy(&pipeline->slots[i]);
    }
    yzero_memory(pipeline, sizeof(*pipeline));
}

RENDER_EXTRACT_FRAME* render_extract_pipeline_begin_slot(RENDER_EXTRACT_PIPELINE* pipeline) {
    if (!pipeline || !pipeline->initialized) {
        return 0;
    }
    u64 next_seq = EXTRACT_LOAD_ACQUIRE(&pipeline->submitted_seq) + 1u;
    u32 s = (u32)((next_seq - 1u) % RENDER_EXTRACT_SLOT_COUNT);

#if !defined(RENDER_EXTRACT_NO_THREADS)
    while (EXTRACT_LOAD_ACQUIRE(&pipeline->slot_state[s]) != RENDER_EXTRACT_SLOT_FREE) {
        u32 epoch = ythread_park_load(&pipeline->done_park);
        if (EXTRACT_LOAD_ACQUIRE(&pipeline->slot_state[s]) == RENDER_EXTRACT_SLOT_FREE) {
            break;
        }
        if (!EXTRACT_LOAD_ACQUIRE(&pipeline->thread_running)) {
            break;
        }
        ythread_park_wait(&pipeline->done_park, epoch);
    }
#endif

    // Drain any deferred retirements satisfied by frames that completed since the last submit.
    render_retire_drain(&pipeline->retire_queue, EXTRACT_LOAD_ACQUIRE(&pipeline->completed_seq), false);

    RENDER_EXTRACT_FRAME* frame = &pipeline->slots[s];
    frame->frame_seq = next_seq;
    frame->sync_after = false;
    frame->has_world_camera = false;
    yzero_memory(&frame->packet, sizeof(frame->packet));
    yzero_memory(&frame->debug_lines, sizeof(frame->debug_lines));
    yzero_memory(&frame->ui_layers, sizeof(frame->ui_layers));
    frame->skinning.has_data = false;
    frame->skinning.joint_count = 0;
    frame->skinning.chunk_count = 0;
    frame->materials.valid = false;
    linear_allocator_free_all(&frame->arena);
    frame->frame_data.frame_allocator = &frame->arena;
    return frame;
}

static void* extract_array_grow(void* old, u64 old_bytes, u64 new_bytes, u64 align) {
    void* grown = yallocate_aligned(new_bytes, align, MEMORY_TAG_ENGINE);
    if (!grown) {
        return 0;
    }
    if (old && old_bytes > 0) {
        ycopy_memory(grown, old, old_bytes);
    }
    if (old) {
        yfree(old);
    }
    return grown;
}

b8 render_extract_copy_object_list(RENDER_OBJECT_LIST* dst, const RENDER_OBJECT_LIST* src) {
    if (!dst || !src) {
        return false;
    }
    if (src->count > dst->capacity) {
        u32 new_cap = dst->capacity ? dst->capacity : 256u;
        while (new_cap < src->count) {
            new_cap *= 2u;
        }
        RENDER_OBJECT* new_objs = extract_array_grow(
            dst->objects,
            (u64)dst->count * sizeof(RENDER_OBJECT),
            (u64)new_cap * sizeof(RENDER_OBJECT),
            16);
        u32* new_trans = extract_array_grow(
            dst->transparent_indices,
            (u64)dst->transparent_count * sizeof(u32),
            (u64)new_cap * sizeof(u32),
            8);
        if (!new_objs || !new_trans) {
            if (new_objs && new_objs != dst->objects) dst->objects = new_objs;
            if (new_trans && new_trans != dst->transparent_indices) dst->transparent_indices = new_trans;
            return false;
        }
        dst->objects = new_objs;
        dst->transparent_indices = new_trans;
        dst->capacity = new_cap;
    }

    b8 same_source = dst->source_id != 0 && dst->source_id == src->source_id;
    if (!same_source || dst->revision != src->revision || dst->count != src->count || dst->transparent_count != src->transparent_count) {
        if (same_source && dst->count == src->count && dst->revision < src->revision) {
            for (u32 i = 0; i < src->count; ++i) {
                if (src->objects[i].revision > dst->revision) {
                    dst->objects[i] = src->objects[i];
                }
            }
        } else if (src->count > 0 && src->objects) {
            ycopy_memory(dst->objects, src->objects, (u64)src->count * sizeof(RENDER_OBJECT));
        }

        if (src->transparent_count > 0 && src->transparent_indices) {
            ycopy_memory(dst->transparent_indices, src->transparent_indices, (u64)src->transparent_count * sizeof(u32));
        }

        dst->source_id = src->source_id;
        dst->revision = src->revision;
        dst->count = src->count;
        dst->transparent_count = src->transparent_count;
        dst->max_unique_id = src->max_unique_id;
    }
    return true;
}

b8 render_extract_copy_ui_layers(RENDER_EXTRACT_FRAME* frame, const UI_DRAW_LAYERS* src_layers) {
    if (!frame) {
        return false;
    }
    yzero_memory(&frame->ui_layers, sizeof(frame->ui_layers));
    if (!src_layers || src_layers->count == 0) {
        return true;
    }
    u32 count = YMIN(src_layers->count, UI_HOST_MAX_PLUGINS);
    frame->ui_layers.layers.count = count;
    for (u32 i = 0; i < count; ++i) {
        const UI_DRAW_DATA* src = src_layers->layers[i];
        UI_DRAW_DATA* dst = &frame->ui_layers.layer_data[i];
        if (!src) {
            frame->ui_layers.layers.layers[i] = 0;
            continue;
        }
        *dst = *src;
        if (src->vertex_count > 0 && src->vertices) {
            u64 stride = src->format == UI_VERTEX_FORMAT_BOX ? sizeof(UI_VERTEX) : sizeof(UI_MESH_VERTEX);
            u64 bytes = (u64)src->vertex_count * stride;
            void* copy = linear_allocator_allocate_aligned(&frame->arena, bytes, 16);
            if (!copy) return false;
            ycopy_memory(copy, src->vertices, bytes);
            dst->vertices = copy;
        } else {
            dst->vertices = 0;
            dst->vertex_count = 0;
        }
        if (src->index_count > 0 && src->indices) {
            u64 bytes = (u64)src->index_count * sizeof(u32);
            u32* copy = linear_allocator_allocate_aligned(&frame->arena, bytes, 16);
            if (!copy) return false;
            ycopy_memory(copy, src->indices, bytes);
            dst->indices = copy;
        } else {
            dst->indices = 0;
            dst->index_count = 0;
        }
        if (src->command_count > 0 && src->commands) {
            u64 bytes = (u64)src->command_count * sizeof(UI_DRAW_COMMAND);
            UI_DRAW_COMMAND* copy = linear_allocator_allocate_aligned(&frame->arena, bytes, 16);
            if (!copy) return false;
            ycopy_memory(copy, src->commands, bytes);
            dst->commands = copy;
        } else {
            dst->commands = 0;
            dst->command_count = 0;
        }
        frame->ui_layers.layers.layers[i] = dst;
    }
    return true;
}

b8 render_extract_copy_debug_lines(RENDER_EXTRACT_FRAME* frame, u32 line_count, b8 needs_depth, const DEBUG_LINE_VERTEX* vertices) {
    if (!frame) {
        return false;
    }
    frame->debug_lines.line_count = line_count;
    frame->debug_lines.needs_depth = needs_depth;
    frame->debug_lines.vertices = 0;
    if (line_count > 0 && vertices) {
        u64 bytes = (u64)line_count * 4u * sizeof(DEBUG_LINE_VERTEX);
        DEBUG_LINE_VERTEX* copy = linear_allocator_allocate_aligned(&frame->arena, bytes, 16);
        if (!copy) {
            frame->debug_lines.line_count = 0;
            return false;
        }
        ycopy_memory(copy, vertices, bytes);
        frame->debug_lines.vertices = copy;
    }
    return true;
}

b8 render_extract_copy_skinning(
    RENDER_EXTRACT_SKINNING* dst,
    const SKIN_JOINT_ROWS* joints,
    u32 joint_count,
    const SKIN_CHUNK* chunks,
    u32 chunk_count,
    u64 batch) {
    if (!dst) {
        return false;
    }
    if (joint_count > dst->joint_capacity) {
        u32 new_cap = dst->joint_capacity ? dst->joint_capacity : 1024u;
        while (new_cap < joint_count) {
            new_cap *= 2u;
        }
        SKIN_JOINT_ROWS* grown = extract_array_grow(
            dst->joints,
            0,
            (u64)new_cap * sizeof(SKIN_JOINT_ROWS),
            16);
        if (!grown) return false;
        dst->joints = grown;
        dst->joint_capacity = new_cap;
    }
    if (chunk_count > dst->chunk_capacity) {
        u32 new_cap = dst->chunk_capacity ? dst->chunk_capacity : 1024u;
        while (new_cap < chunk_count) {
            new_cap *= 2u;
        }
        SKIN_CHUNK* grown = extract_array_grow(
            dst->chunks,
            0,
            (u64)new_cap * sizeof(SKIN_CHUNK),
            16);
        if (!grown) return false;
        dst->chunks = grown;
        dst->chunk_capacity = new_cap;
    }
    if (joint_count > 0 && joints) {
        ycopy_memory(dst->joints, joints, (u64)joint_count * sizeof(SKIN_JOINT_ROWS));
    }
    if (chunk_count > 0 && chunks) {
        ycopy_memory(dst->chunks, chunks, (u64)chunk_count * sizeof(SKIN_CHUNK));
    }
    dst->joint_count = joint_count;
    dst->chunk_count = chunk_count;
    dst->batch = batch;
    dst->has_data = true;
    return true;
}

b8 render_extract_copy_materials(RENDER_EXTRACT_MATERIAL_SNAPSHOT* dst, const RENDER_MATERIAL_BUFFER* src, u64 shadow_revision) {
    if (!dst || !dst->buffer || !src) {
        return false;
    }
    if (dst->synced_revision != src->revision) {
        u64 offset = 0;
        u64 size = 0;
        while (material_buffer_next_change(src, dst->synced_revision, &offset, &size)) {
            ycopy_memory(dst->buffer->bytes + offset, src->bytes + offset, size);
            u64 first_unit = offset / MATERIAL_BUFFER_UNIT;
            u64 end_unit = (offset + size) / MATERIAL_BUFFER_UNIT;
            for (u64 u = first_unit; u < end_unit; ++u) {
                dst->buffer->revisions[u] = src->revisions[u];
            }
        }
        dst->buffer->revision = src->revision;
        dst->buffer->end = src->end;
        dst->synced_revision = src->revision;
    }
    dst->shadow_revision = shadow_revision;
    dst->valid = true;
    return true;
}

// All views show the same scene, or have no objects.
typedef struct COPIED_PARTS {
    b8 objects, ui_layers;
} COPIED_PARTS;

static RENDER_VIEW_PACKET* views_copy(RENDER_EXTRACT_FRAME* frame, const RENDER_VIEW_PACKET* src_views, u32 count, COPIED_PARTS* copied) {
    RENDER_VIEW_PACKET* views = linear_allocator_allocate_aligned(&frame->arena, (u64)count * sizeof(RENDER_VIEW_PACKET), 16);
    if (!views) {
        return 0;
    }
    for (u32 i = 0; i < count; ++i) {
        const RENDER_VIEW_PACKET* src_v = &src_views[i];
        RENDER_VIEW_PACKET* dst_v = &views[i];
        *dst_v = *src_v;

        if (!src_v->view) {
            continue;
        }

        if (src_v->objects) {
            if (!copied->objects) {
                if (!render_extract_copy_object_list(&frame->world_objects, src_v->objects)) {
                    return 0;
                }
                copied->objects = true;
            }
            dst_v->objects = &frame->world_objects;
        }

        if (src_v->opaque_indices) {
            // Preserve full source capacity because XR re-runs render_view_world_packet_cull after pose acquisition.
            u32 cap = src_v->objects ? YMAX(src_v->objects->count, src_v->opaque_count) : src_v->opaque_count;
            u32* copy = linear_allocator_allocate_aligned(&frame->arena, (u64)YMAX(cap, 1u) * sizeof(u32), 8);
            if (!copy) return 0;
            if (src_v->opaque_count > 0) {
                ycopy_memory(copy, src_v->opaque_indices, (u64)src_v->opaque_count * sizeof(u32));
            }
            dst_v->opaque_indices = copy;
        } else {
            dst_v->opaque_indices = 0;
        }

        if (src_v->transparent_indices) {
            u32 cap = src_v->objects ? YMAX(src_v->objects->transparent_count, src_v->transparent_count) : src_v->transparent_count;
            u32* copy = linear_allocator_allocate_aligned(&frame->arena, (u64)YMAX(cap, 1u) * sizeof(u32), 8);
            if (!copy) return 0;
            if (src_v->transparent_count > 0) {
                ycopy_memory(copy, src_v->transparent_indices, (u64)src_v->transparent_count * sizeof(u32));
            }
            dst_v->transparent_indices = copy;
        } else {
            dst_v->transparent_indices = 0;
        }

        if (src_v->geometries && src_v->geometry_count > 0) {
            u64 bytes = (u64)src_v->geometry_count * sizeof(GEOMETRY_RENDER_DATA);
            GEOMETRY_RENDER_DATA* copy = linear_allocator_allocate_aligned(&frame->arena, bytes, 16);
            if (!copy) return 0;
            ycopy_memory(copy, src_v->geometries, bytes);
            dst_v->geometries = copy;
        } else {
            dst_v->geometries = 0;
        }

        if (src_v->extended_data) {
            switch (src_v->view->type) {
                case RENDERER_VIEW_KNOWN_TYPE_SKYBOX: {
                    SKYBOX_PACKET_DATA* copy = linear_allocator_allocate_aligned(&frame->arena, sizeof(SKYBOX_PACKET_DATA), 16);
                    if (!copy) return 0;
                    ycopy_memory(copy, src_v->extended_data, sizeof(SKYBOX_PACKET_DATA));
                    dst_v->extended_data = copy;
                } break;
                case RENDERER_VIEW_KNOWN_TYPE_UI: {
                    const UI_PACKET_DATA* src_ui = (const UI_PACKET_DATA*)src_v->extended_data;
                    UI_PACKET_DATA* dst_ui = linear_allocator_allocate_aligned(&frame->arena, sizeof(UI_PACKET_DATA), 16);
                    if (!dst_ui) return 0;
                    *dst_ui = *src_ui;
                    if (src_ui->ui_layers) {
                        if (!copied->ui_layers) {
                            if (!render_extract_copy_ui_layers(frame, src_ui->ui_layers)) {
                                return 0;
                            }
                            copied->ui_layers = true;
                        }
                        dst_ui->ui_layers = &frame->ui_layers.layers;
                    }
                    dst_v->extended_data = dst_ui;
                } break;
                case RENDERER_VIEW_KNOWN_TYPE_PICK: {
                    const PICK_PACKET_DATA* src_pick = (const PICK_PACKET_DATA*)src_v->extended_data;
                    PICK_PACKET_DATA* dst_pick = linear_allocator_allocate_aligned(&frame->arena, sizeof(PICK_PACKET_DATA), 16);
                    if (!dst_pick) return 0;
                    *dst_pick = *src_pick;
                    if (src_pick->objects) {
                        if (!copied->objects) {
                            if (!render_extract_copy_object_list(&frame->world_objects, src_pick->objects)) {
                                return 0;
                            }
                            copied->objects = true;
                        }
                        dst_pick->objects = &frame->world_objects;
                    }
                    dst_v->extended_data = dst_pick;
                } break;
                default:
                    break;
            }
        }
    }

    return views;
}

b8 render_extract_frame_copy_packet(RENDER_EXTRACT_FRAME* frame, const RENDER_PACKET* src_packet) {
    if (!frame || !src_packet) {
        return false;
    }
    RENDER_PACKET* dst = &frame->packet;
    yzero_memory(dst, sizeof(*dst));
    dst->view_count = src_packet->view_count;
    dst->window_count = src_packet->window_count;
    dst->windows = src_packet->windows;  // Secondary windows always execute synchronously on Main Thread.
    dst->skips_main_window = src_packet->skips_main_window;

    dst->has_no_world = src_packet->has_no_world;
    dst->camera = src_packet->camera;

    COPIED_PARTS copied = {0};
    if (src_packet->camera.texture) {
        dst->camera.views = views_copy(frame, src_packet->camera.views, src_packet->camera.view_count, &copied);
        if (!dst->camera.views) return false;
    }
    if (src_packet->view_count == 0 || !src_packet->views) {
        return true;
    }
    dst->views = views_copy(frame, src_packet->views, src_packet->view_count, &copied);
    return dst->views != 0;
}

b8 render_extract_pipeline_submit(RENDER_EXTRACT_PIPELINE* pipeline, RENDER_EXTRACT_FRAME* frame, b8 run_inline) {
    if (!pipeline || !pipeline->initialized || !frame) {
        return false;
    }

    b8 do_inline = run_inline || pipeline->mode == RENDER_EXTRACT_MODE_ZERO_LAG;
#if !defined(RENDER_EXTRACT_NO_THREADS)
    if (!do_inline && !EXTRACT_LOAD_ACQUIRE(&pipeline->thread_running)) {
        do_inline = true;
    }
#else
    do_inline = true;
#endif

    if (do_inline) {
        render_extract_pipeline_flush(pipeline);
        u64 seq = frame->frame_seq;
        u32 s = (u32)((seq - 1u) % RENDER_EXTRACT_SLOT_COUNT);
        EXTRACT_STORE_RELEASE(&pipeline->slot_state[s], RENDER_EXTRACT_SLOT_EXECUTING);
        tls_active_extract = frame;
        thread_profiler_work_begin(THREAD_TRACK_RENDER);
        b8 ok = pipeline->execute_cb ? pipeline->execute_cb(frame, pipeline->execute_ctx) : true;
        thread_profiler_work_end(THREAD_TRACK_RENDER, 1ULL, 0ULL);
        tls_active_extract = 0;
        EXTRACT_STORE_RELEASE(&pipeline->last_frame_ok, ok);
        EXTRACT_STORE_RELEASE(&pipeline->slot_state[s], RENDER_EXTRACT_SLOT_FREE);
        EXTRACT_STORE_RELEASE(&pipeline->submitted_seq, seq);
        EXTRACT_STORE_RELEASE(&pipeline->completed_seq, seq);
        render_retire_drain(&pipeline->retire_queue, seq, false);
        return ok;
    }

#if !defined(RENDER_EXTRACT_NO_THREADS)
    u64 seq = frame->frame_seq;
    u32 s = (u32)((seq - 1u) % RENDER_EXTRACT_SLOT_COUNT);
    EXTRACT_STORE_RELEASE(&pipeline->slot_state[s], RENDER_EXTRACT_SLOT_QUEUED);
    EXTRACT_STORE_RELEASE(&pipeline->submitted_seq, seq);
    ythread_park_wake_one(&pipeline->work_park);

    if (frame->sync_after) {
        render_extract_pipeline_flush(pipeline);
    }
    return EXTRACT_LOAD_ACQUIRE(&pipeline->last_frame_ok);
#else
    return true;
#endif
}
