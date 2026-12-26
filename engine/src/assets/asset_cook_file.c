#include "asset_cook_file.h"

#include "core/ymemory.h"
#include "core/ythread.h"
#include "data_structures/darray.h"
#include "io/filesystem.h"
#include "platform/platform.h"

#include <stdatomic.h>
#include <string.h>

// Large pictures need up to 200 MB each while they are compressed.
#define THREAD_MAX 16

// A computer without a screen has no GPU to put it on.
static void footprint_for_target(ASSET_MEMORY_FOOTPRINT* footprint, u32 target) {
    if (target == ASSET_TARGET_HEADLESS) footprint->gpu_vertex_bytes = footprint->gpu_index_bytes = footprint->gpu_skinning_bytes = footprint->gpu_texture_bytes = 0;
}

//START Files
char* asset_cook_texts_create(void) {
    char* texts = darray_reserve(char, 1024);
    const char end = 0;
    darray_push(texts, end);
    return texts;
}

u32 asset_cook_text_add(char** texts, const char* text) {
    if (!text[0]) return 0;
    const u32 place = (u32)darray_length(*texts);
    do {
        const char c = *text;
        darray_push(*texts, c);
    } while (*text++);
    return place;
}

b8 asset_cook_file_write(ASSET_COOK_FILE* file, const char* path) {
    COOKED_HEADER* header = &file->header;
    const u64 sources_size = sizeof(COOKED_SOURCE) * (u64)header->source_count, chunks_size = sizeof(COOKED_CHUNK) * (u64)header->chunk_count;
    const u64 outputs_size = sizeof(u32) * (u64)header->output_count;
    COOKED_SOURCE* sources = yallocate_aligned(sources_size + 8, 8, MEMORY_TAG_RESOURCE);
    COOKED_CHUNK* chunks = yallocate_aligned(chunks_size + 8, 8, MEMORY_TAG_RESOURCE);
    u32* outputs = yallocate_aligned(outputs_size + 8, 8, MEMORY_TAG_RESOURCE);
    for (u32 i = 0; i < header->source_count; ++i) {
        sources[i] = file->sources[i];
        sources[i].path = asset_cook_text_add(file->texts, file->source_texts + sources[i].path);
    }
    for (u32 i = 0; i < header->output_count; ++i) outputs[i] = asset_cook_text_add(file->texts, file->outputs[i]);
    for (u32 i = 0; i < header->chunk_count; ++i) {
        chunks[i] = file->parts[i].chunk;
        chunks[i].name = asset_cook_text_add(file->texts, file->parts[i].name);
        chunks[i].size = file->parts[i].size;
        footprint_for_target(&chunks[i].footprint, header->target);
    }
    header->text_size = (u32)darray_length(*file->texts);
    u64 size = sizeof(*header) + sources_size + chunks_size + outputs_size + header->text_size;
    for (u32 i = 0; i < header->chunk_count; ++i) {
        size = (size + 15) & ~15ULL;
        chunks[i].offset = size;
        size += chunks[i].size;
    }
    header->resource.magic_number = RESOURCE_MAGIC;
    header->resource.version = ASSET_COOKED_VERSION;
    header->file_size = size;
    header->footprint.cpu_load_scratch_bytes += size;
    footprint_for_target(&header->footprint, header->target);

    u8* bytes = yallocate_aligned(size, 16, MEMORY_TAG_RESOURCE);
    yzero_memory(bytes, size);
    u8* next = bytes;
#define PUT(source, put_size) memcpy(next, source, put_size), next += (put_size)
    PUT(header, sizeof(*header));
    PUT(sources, sources_size);
    PUT(chunks, chunks_size);
    PUT(outputs, outputs_size);
    PUT(*file->texts, header->text_size);
#undef PUT
    for (u32 i = 0; i < header->chunk_count; ++i) {
        if (chunks[i].size) memcpy(bytes + chunks[i].offset, file->parts[i].bytes, chunks[i].size);
    }
    const b8 result = filesystem_write_file(path, bytes, size);
    yfree(bytes);
    yfree(sources);
    yfree(chunks);
    yfree(outputs);
    return result;
}
//END Files

//START Threads
typedef struct PARALLEL {
    void (*run)(void* user, u32 index);
    void* user;
    u32 count;
    _Atomic u32 next;
} PARALLEL;

static u32 parallel_thread(void* user) {
    PARALLEL* parallel = user;
    for (u32 i = atomic_fetch_add(&parallel->next, 1); i < parallel->count; i = atomic_fetch_add(&parallel->next, 1)) parallel->run(parallel->user, i);
    return 0;
}

// Threads of its own: `ywmaa cook` and asset_tool have no job system, and in the engine a job that waits for others would
// take a worker from them.
void asset_cook_parallel(u32 count, void (*run)(void* user, u32 index), void* user) {
    PARALLEL parallel = {.run = run, .user = user, .count = count};
    YTHREAD threads[THREAD_MAX];
    u32 thread_count = 0;
    const i32 processor_count = count > 1 ? platform_get_processor_count() : 1;
    const u32 wanted = YMIN(YMIN(count, THREAD_MAX), (u32)YMAX(processor_count, 1));
    // This thread is one of them.
    while (thread_count + 1 < wanted && ythread_create(parallel_thread, &parallel, false, &threads[thread_count])) ++thread_count;
    parallel_thread(&parallel);
    for (u32 i = 0; i < thread_count; ++i) ythread_join(&threads[i]);
}
//END Threads
