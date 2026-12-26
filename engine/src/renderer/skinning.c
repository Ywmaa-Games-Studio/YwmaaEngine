#include "skinning.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "math/ymath.h"
#include "renderer/render_extract.h"
#include "renderer/renderer_frontend.h"

#if defined(RENDER_EXTRACT_NO_THREADS)
#define SKIN_LOAD_ACQUIRE(p) (*(p))
#define SKIN_STORE_RELEASE(p, v) (*(p) = (v))
#else
#include <stdatomic.h>
#define SKIN_LOAD_ACQUIRE(p) atomic_load_explicit((p), memory_order_acquire)
#define SKIN_STORE_RELEASE(p, v) atomic_store_explicit((p), (v), memory_order_release)
#endif

STATIC_ASSERT(sizeof(SKIN_SOURCE_VERTEX) == 52, "The skinning shader expects 13 numbers per source vertex.");
STATIC_ASSERT(sizeof(Vertex3D) == 60, "The skinning shader expects 15 floats per vertex.");
STATIC_ASSERT(sizeof(SKIN_JOINT_ROWS) == 48, "The skinning shader expects 3 rows per joint.");

// Buffers grow to twice their size. Multiples of 256 bytes, as ranges of storage buffers have to start at those.
#define SKINNING_MIN_JOINTS 1024u
#define SKINNING_MIN_CHUNKS 1024u
// What a dispatch may have at least on every device.
#define SKINNING_MAX_CHUNKS 65535u

/** @brief A mesh as it was bound. Shared by all geometries with the same content. */
typedef struct SKIN_SOURCE {
    u64 hash;
    u32 vertex_count;
    u32 reference_count;
    u64 offset;  // in source_buffer, in bytes
    u32 box_count;
    SKIN_JOINT_BOX* boxes;
    struct SKIN_SOURCE* next;
} SKIN_SOURCE;

typedef struct SKINNING_STATE {
    SKIN_SOURCE* sources;
    RENDER_BUFFER source_buffer;

    RHI_COMPUTE_PIPELINE pipeline;
    b8 pipeline_failed;
    RENDER_BUFFER joints_buffer;
    RENDER_BUFFER chunks_buffer;
    u32 slot_count;
    u32 joints_per_slot;
    u32 chunks_per_slot;

    // What has been pushed for the next dispatch.
    SKIN_JOINT_ROWS* joints;
    u32 joint_count;
    u32 joint_capacity;
    SKIN_CHUNK* chunks;
    u32 chunk_count;
    u32 chunk_capacity;
    u64 batch;
#if defined(RENDER_EXTRACT_NO_THREADS)
    u64 done_batch;
#else
    _Atomic u64 done_batch;
#endif
} SKINNING_STATE;

static SKINNING_STATE state;

//START Parts that need no renderer
void skinning_source_vertex_pack(const Vertex3D* vertex, const SKIN_VERTEX* skin, SKIN_SOURCE_VERTEX* out_vertex) {
    out_vertex->position = vertex->position;
    out_vertex->normal = vertex->normal;
    out_vertex->tangent = vertex->tangent;
    i32 rest = 65535;
    u32 largest = 0;
    for (u32 i = 0; i < SKIN_JOINTS_PER_VERTEX; ++i) {
        out_vertex->joints[i] = skin->joints[i];
        f32 weight = YCLAMP(skin->weights[i], 0.0f, 1.0f);
        out_vertex->weights[i] = (u16)(weight * 65535.0f + 0.5f);
        rest -= out_vertex->weights[i];
        if (out_vertex->weights[i] > out_vertex->weights[largest]) {
            largest = i;
        }
    }
    // Rounding: without this, a vertex would be pulled slightly towards the origin.
    rest += out_vertex->weights[largest];
    rest = YCLAMP(rest, 0, 65535);
    out_vertex->weights[largest] = (u16)rest;
}

void skinning_joint_rows(const Matrice4* matrix, SKIN_JOINT_ROWS* out_rows) {
    const f32* m = matrix->data;
    for (u32 i = 0; i < 3; ++i) {
        out_rows->rows[i] = (Vector4){{{m[i], m[4 + i], m[8 + i], m[12 + i]}}};
    }
}

u32 skinning_joint_boxes(u32 vertex_count, const Vertex3D* vertices, const SKIN_VERTEX* skin, SKIN_JOINT_BOX* out_boxes) {
    u32 joint_count = 0;
    for (u32 v = 0; v < vertex_count; ++v) {
        for (u32 i = 0; i < SKIN_JOINTS_PER_VERTEX; ++i) {
            if (skin[v].weights[i] > 0.0f && skin[v].joints[i] >= joint_count) {
                joint_count = skin[v].joints[i] + 1u;
            }
        }
    }
    if (joint_count == 0) {
        return 0;
    }

    Extents3D* extents = yallocate_aligned(sizeof(Extents3D) * joint_count, 4, MEMORY_TAG_ARRAY);
    b8* is_used = yallocate(sizeof(b8) * joint_count, MEMORY_TAG_ARRAY);
    for (u32 v = 0; v < vertex_count; ++v) {
        for (u32 i = 0; i < SKIN_JOINTS_PER_VERTEX; ++i) {
            if (skin[v].weights[i] <= 0.0f) {
                continue;
            }
            u32 joint = skin[v].joints[i];
            Vector3 p = vertices[v].position;
            if (!is_used[joint]) {
                is_used[joint] = true;
                extents[joint] = (Extents3D){.min = p, .max = p};
            }
            for (u32 axis = 0; axis < 3; ++axis) {
                extents[joint].min.elements[axis] = YMIN(extents[joint].min.elements[axis], p.elements[axis]);
                extents[joint].max.elements[axis] = YMAX(extents[joint].max.elements[axis], p.elements[axis]);
            }
        }
    }

    u32 box_count = 0;
    for (u32 joint = 0; joint < joint_count; ++joint) {
        if (!is_used[joint]) {
            continue;
        }
        if (out_boxes) {
            Vector3 size = Vector3_sub(extents[joint].max, extents[joint].min);
            out_boxes[box_count].joint = joint;
            out_boxes[box_count].half_extents = Vector3_multiply_scalar(size, 0.5f);
            out_boxes[box_count].center = Vector3_add(extents[joint].min, out_boxes[box_count].half_extents);
        }
        ++box_count;
    }
    yfree(extents);
    yfree(is_used);
    return box_count;
}

Extents3D skinning_posed_extents(u32 box_count, const SKIN_JOINT_BOX* boxes, const Matrice4* skin_matrices) {
    Extents3D result = {0};
    for (u32 i = 0; i < box_count; ++i) {
        const f32* m = skin_matrices[boxes[i].joint].data;
        Vector3 c = boxes[i].center;
        Vector3 h = boxes[i].half_extents;
        for (u32 axis = 0; axis < 3; ++axis) {
            f32 center = c.x * m[axis] + c.y * m[4 + axis] + c.z * m[8 + axis] + m[12 + axis];
            f32 half = h.x * yabs(m[axis]) + h.y * yabs(m[4 + axis]) + h.z * yabs(m[8 + axis]);
            if (i == 0 || center - half < result.min.elements[axis]) {
                result.min.elements[axis] = center - half;
            }
            if (i == 0 || center + half > result.max.elements[axis]) {
                result.max.elements[axis] = center + half;
            }
        }
    }
    return result;
}
//END Parts that need no renderer

//START Meshes as they were bound
static u64 hash_words(u64 hash, const void* data, u64 size) {
    const u32* words = data;
    for (u64 i = 0; i < size / sizeof(u32); ++i) {
        hash = (hash ^ words[i]) * 1099511628211ull;  // FNV-1a, a word at a time
        hash ^= hash >> 32;
    }
    return hash;
}

static SKIN_SOURCE* source_create(u64 hash, u32 vertex_count, const Vertex3D* vertices, const SKIN_VERTEX* skin) {
    if (!state.source_buffer.internal_data) {
        // A vertex buffer, because those are uploaded without waiting for the GPU.
        if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_VERTEX, (u64)SKINNING_MAX_SOURCE_VERTICES * sizeof(SKIN_SOURCE_VERTEX), true, &state.source_buffer) ||
            !renderer_renderbuffer_bind(&state.source_buffer, 0)) {
            PRINT_ERROR("Skinning: could not create the buffer for skinned meshes.");
            return 0;
        }
    }
    u64 size = (u64)vertex_count * sizeof(SKIN_SOURCE_VERTEX);
    u64 offset = 0;
    if (!renderer_renderbuffer_allocate(&state.source_buffer, size, &offset)) {
        PRINT_ERROR("Skinning: no room for a mesh with %u vertices, all different skinned meshes together can have %u.", vertex_count, SKINNING_MAX_SOURCE_VERTICES);
        return 0;
    }

    SKIN_SOURCE_VERTEX* packed = yallocate_aligned(size, 4, MEMORY_TAG_ARRAY);
    for (u32 i = 0; i < vertex_count; ++i) {
        skinning_source_vertex_pack(&vertices[i], &skin[i], &packed[i]);
    }
    b8 uploaded = renderer_renderbuffer_load_range(&state.source_buffer, offset, size, packed);
    yfree(packed);
    if (!uploaded) {
        renderer_renderbuffer_free(&state.source_buffer, size, offset);
        return 0;
    }

    SKIN_SOURCE* source = yallocate_aligned(sizeof(SKIN_SOURCE), 8, MEMORY_TAG_RENDERER);
    source->hash = hash;
    source->vertex_count = vertex_count;
    source->offset = offset;
    source->box_count = skinning_joint_boxes(vertex_count, vertices, skin, 0);
    if (source->box_count) {
        source->boxes = yallocate_aligned(sizeof(SKIN_JOINT_BOX) * source->box_count, 4, MEMORY_TAG_RENDERER);
        skinning_joint_boxes(vertex_count, vertices, skin, source->boxes);
    }
    source->next = state.sources;
    state.sources = source;
    return source;
}

b8 skinning_geometry_add(GEOMETRY* geometry, u32 vertex_count, const Vertex3D* vertices, const SKIN_VERTEX* skin) {
    if (!geometry || !vertex_count || !vertices || !skin) {
        return false;
    }
    if (!render_extract_is_render_thread()) {
        renderer_render_thread_flush();
    }
    u32 index_count, first_index;
    i32 vertex_offset;
    if (!renderer_geometry_mdi_info_get(geometry, &index_count, &first_index, &vertex_offset)) {
        PRINT_ERROR("Skinning: only indexed 3D geometry can be posed.");
        return false;
    }

    u64 hash = hash_words(14695981039346656037ull, vertices, (u64)vertex_count * sizeof(Vertex3D));
    hash = hash_words(hash, skin, (u64)vertex_count * sizeof(SKIN_VERTEX));
    SKIN_SOURCE* source = state.sources;
    while (source && (source->hash != hash || source->vertex_count != vertex_count)) {
        source = source->next;
    }
    if (!source) {
        source = source_create(hash, vertex_count, vertices, skin);
    }
    if (!source) {
        return false;
    }
    source->reference_count++;
    geometry->skin = source;
    return true;
}

void skinning_geometry_remove(GEOMETRY* geometry) {
    if (!geometry || !geometry->skin) {
        return;
    }
    if (!render_extract_is_render_thread()) {
        renderer_render_thread_flush();
    }
    SKIN_SOURCE* source = geometry->skin;
    geometry->skin = 0;
    // Its vertices may belong to something else by the next dispatch.
    u32 index_count, first_index;
    i32 vertex_offset;
    if (state.chunk_count && renderer_geometry_mdi_info_get(geometry, &index_count, &first_index, &vertex_offset)) {
        u32 kept = 0;
        for (u32 i = 0; i < state.chunk_count; ++i) {
            u32 first = state.chunks[i].vertex_first;
            if (first < (u32)vertex_offset || first >= (u32)vertex_offset + source->vertex_count) {
                state.chunks[kept++] = state.chunks[i];
            }
        }
        state.chunk_count = kept;
    }
    if (--source->reference_count > 0) {
        return;
    }
    renderer_renderbuffer_free(&state.source_buffer, (u64)source->vertex_count * sizeof(SKIN_SOURCE_VERTEX), source->offset);
    SKIN_SOURCE** link = &state.sources;
    while (*link != source) {
        link = &(*link)->next;
    }
    *link = source->next;
    if (source->boxes) {
        yfree(source->boxes);
    }
    yfree(source);
}
//END Meshes as they were bound

//START Poses
// Makes room for more elements. Returns the array, which may have moved.
static void* array_reserve(void* array, u32 count, u32 needed, u32 minimum, u64 stride, u32* capacity) {
    if (needed <= *capacity) {
        return array;
    }
    u32 new_capacity = *capacity ? *capacity : minimum;
    while (new_capacity < needed) {
        new_capacity *= 2;
    }
    void* grown = yallocate_aligned(stride * new_capacity, 16, MEMORY_TAG_RENDERER);
    if (array) {
        ycopy_memory(grown, array, stride * count);
        yfree(array);
    }
    *capacity = new_capacity;
    return grown;
}

void skinning_begin(void) {
    state.joint_count = 0;
    state.chunk_count = 0;
    state.batch++;
}

u32 skinning_joints_push(const Matrice4* skin_matrices, u32 count) {
    u32 first = state.joint_count;
    state.joints = array_reserve(state.joints, first, first + count, SKINNING_MIN_JOINTS, sizeof(SKIN_JOINT_ROWS), &state.joint_capacity);
    for (u32 i = 0; i < count; ++i) {
        skinning_joint_rows(&skin_matrices[i], &state.joints[first + i]);
    }
    state.joint_count += count;
    return first;
}

void skinning_geometry_push(GEOMETRY* geometry, u32 joint_first, const Matrice4* skin_matrices) {
    const SKIN_SOURCE* source = geometry ? geometry->skin : 0;
    u32 index_count, first_index;
    i32 vertex_offset;
    if (!source || state.pipeline_failed || !renderer_geometry_mdi_info_get(geometry, &index_count, &first_index, &vertex_offset)) {
        return;
    }
    u32 needed = (source->vertex_count + SKINNING_CHUNK_VERTICES - 1u) / SKINNING_CHUNK_VERTICES;
    if (state.chunk_count + needed > SKINNING_MAX_CHUNKS) {
        static b8 has_warned = false;
        if (!has_warned) {
            PRINT_WARNING("Skinning: too many vertices to pose in one frame, some meshes stay as they were.");
            has_warned = true;
        }
        return;
    }
    state.chunks = array_reserve(state.chunks, state.chunk_count, state.chunk_count + needed, SKINNING_MIN_CHUNKS, sizeof(SKIN_CHUNK), &state.chunk_capacity);
    u32 source_first = (u32)(source->offset / sizeof(SKIN_SOURCE_VERTEX));
    for (u32 done = 0; done < source->vertex_count; done += SKINNING_CHUNK_VERTICES) {
        state.chunks[state.chunk_count++] = (SKIN_CHUNK){
            .source_first = source_first + done,
            .vertex_first = (u32)vertex_offset + done,
            .vertex_count = YMIN(source->vertex_count - done, SKINNING_CHUNK_VERTICES),
            .joint_first = joint_first};
    }
    geometry->extents = skinning_posed_extents(source->box_count, source->boxes, skin_matrices);
}

u64 skinning_batch_get(void) {
    return state.batch;
}

b8 skinning_is_done(u64 batch) {
    return batch <= SKIN_LOAD_ACQUIRE(&state.done_batch);
}

b8 skinning_extract_snapshot(RENDER_EXTRACT_SKINNING* dst) {
    if (!dst) {
        return false;
    }
    return render_extract_copy_skinning(dst, state.joints, state.joint_count, state.chunks, state.chunk_count, state.batch);
}
//END Poses

//START GPU
static void buffer_destroy(RENDER_BUFFER* buffer) {
    if (buffer->internal_data) {
        renderer_renderbuffer_unbind(buffer);
        renderer_renderbuffer_destroy(buffer);
    }
}

static b8 pipeline_ensure(void) {
    if (RHI_HANDLE_IS_VALID(state.pipeline)) {
        return true;
    }
    if (state.pipeline_failed) {
        return false;
    }
    RHI_COMPUTE_PIPELINE_DESC desc = {0};
    desc.name = "skinning";
    desc.shader_path_base = "shaders/builtin.skinning.compute";
    desc.entry_point = "main";
    desc.binding_count = 4;
    for (u32 i = 0; i < desc.binding_count; ++i) {
        desc.bindings[i].binding = i;
        desc.bindings[i].type = i == 3 ? RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ_WRITE : RHI_COMPUTE_BINDING_STORAGE_BUFFER_READ;
    }
    state.pipeline = renderer_compute_pipeline_create(&desc);
    if (!RHI_HANDLE_IS_VALID(state.pipeline)) {
        PRINT_ERROR("Skinning: could not create the compute pipeline, skinned meshes are drawn as they were bound.");
        state.pipeline_failed = true;
        return false;
    }
    return true;
}

static b8 pose_buffers_ensure(u32 slot_count, u32 needed_joints, u32 needed_chunks) {
    if (state.slot_count == slot_count && state.joints_per_slot >= needed_joints && state.chunks_per_slot >= needed_chunks) {
        return true;
    }
    if (state.slot_count) {
        renderer_device_wait_idle();
        buffer_destroy(&state.joints_buffer);
        buffer_destroy(&state.chunks_buffer);
    }
    state.slot_count = 0;
    u32 joints = state.joints_per_slot ? state.joints_per_slot : SKINNING_MIN_JOINTS;
    while (joints < needed_joints) {
        joints *= 2;
    }
    u32 chunks = state.chunks_per_slot ? state.chunks_per_slot : SKINNING_MIN_CHUNKS;
    while (chunks < needed_chunks) {
        chunks *= 2;
    }
    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_STORAGE, (u64)joints * slot_count * sizeof(SKIN_JOINT_ROWS), false, &state.joints_buffer) ||
        !renderer_renderbuffer_bind(&state.joints_buffer, 0) ||
        !renderer_renderbuffer_create(RENDERBUFFER_TYPE_STORAGE, (u64)chunks * slot_count * sizeof(SKIN_CHUNK), false, &state.chunks_buffer) ||
        !renderer_renderbuffer_bind(&state.chunks_buffer, 0)) {
        PRINT_ERROR("Skinning: could not create buffers for %u joints.", joints);
        buffer_destroy(&state.joints_buffer);
        buffer_destroy(&state.chunks_buffer);
        return false;
    }
    state.joints_per_slot = joints;
    state.chunks_per_slot = chunks;
    state.slot_count = slot_count;
    return true;
}

b8 skinning_dispatch(u32 slot, u32 slot_count) {
    const RENDER_EXTRACT_FRAME* active = render_extract_active_get();
    const b8 use_extract = active && active->skinning.has_data;
    const SKIN_JOINT_ROWS* joints = use_extract ? active->skinning.joints : state.joints;
    const u32 joint_count = use_extract ? active->skinning.joint_count : state.joint_count;
    const SKIN_CHUNK* chunks = use_extract ? active->skinning.chunks : state.chunks;
    const u32 chunk_count = use_extract ? active->skinning.chunk_count : state.chunk_count;
    const u64 batch = use_extract ? active->skinning.batch : state.batch;

    if (batch == SKIN_LOAD_ACQUIRE(&state.done_batch)) {
        return true;
    }
    if (chunk_count == 0) {
        SKIN_STORE_RELEASE(&state.done_batch, batch);
        return true;
    }
    if (slot >= slot_count || !pipeline_ensure() || !pose_buffers_ensure(slot_count, joint_count, chunk_count)) {
        return false;
    }

    u64 joints_offset = (u64)slot * state.joints_per_slot * sizeof(SKIN_JOINT_ROWS);
    u64 joints_size = (u64)joint_count * sizeof(SKIN_JOINT_ROWS);
    u64 chunks_offset = (u64)slot * state.chunks_per_slot * sizeof(SKIN_CHUNK);
    u64 chunks_size = (u64)chunk_count * sizeof(SKIN_CHUNK);
    if (!renderer_renderbuffer_load_range(&state.joints_buffer, joints_offset, joints_size, joints) ||
        !renderer_renderbuffer_load_range(&state.chunks_buffer, chunks_offset, chunks_size, chunks)) {
        return false;
    }
    RHI_COMPUTE_BINDING bindings[4] = {
        {0, &state.chunks_buffer, chunks_offset, chunks_size, 0},
        {1, &state.source_buffer, 0, 0, 0},
        {2, &state.joints_buffer, joints_offset, joints_size, 0},
        {3, renderer_geometry_vertex_buffer_get(), 0, 0, 0},
    };
    if (!renderer_compute_dispatch(state.pipeline, bindings, 4, chunk_count, 1, 1)) {
        return false;
    }
    SKIN_STORE_RELEASE(&state.done_batch, batch);
    return true;
}

void skinning_shutdown(void) {
    if (state.sources) {
        PRINT_WARNING("Skinning: shut down while skinned geometry still exists.");
    }
    if (RHI_HANDLE_IS_VALID(state.pipeline)) {
        renderer_compute_pipeline_destroy(state.pipeline);
    }
    buffer_destroy(&state.source_buffer);
    buffer_destroy(&state.joints_buffer);
    buffer_destroy(&state.chunks_buffer);
    if (state.joints) {
        yfree(state.joints);
    }
    if (state.chunks) {
        yfree(state.chunks);
    }
    // The batches keep counting: a scene may still hold a number from before.
    u64 batch = state.batch;
    SKIN_SOURCE* sources = state.sources;
    yzero_memory(&state, sizeof(state));
    state.batch = batch;
    SKIN_STORE_RELEASE(&state.done_batch, batch);
    state.sources = sources;
}
//END GPU
