#ifdef YAUDIO_MINIAUDIO

#include "yaudio_memory.h"

#include "core/ymemory.h"

static void* memory_allocate(size_t size, void* user_data) {
    (void)user_data;
    return yallocate(size, MEMORY_TAG_AUDIO);
}

static void* memory_reallocate(void* block, size_t size, void* user_data) {
    (void)user_data;
    if (!block) return yallocate(size, MEMORY_TAG_AUDIO);
    u64 old_size = 0;
    u8 tag = 0;
    if (!ymemory_get_size(block, &old_size, &tag)) return 0;
    return yreallocate(block, old_size, size, MEMORY_TAG_AUDIO);
}

static void memory_free(void* block, void* user_data) {
    (void)user_data;
    yfree(block);
}

ma_allocation_callbacks yaudio_miniaudio_memory(void) {
    return (ma_allocation_callbacks){.onMalloc = memory_allocate, .onRealloc = memory_reallocate, .onFree = memory_free};
}

void* yaudio_vendor_allocate(size_t size) {
    return yallocate(size, MEMORY_TAG_AUDIO);
}

void yaudio_vendor_free(void* block) {
    yfree(block);
}

#else
typedef int yaudio_memory_is_empty;  // C doesn't allow an empty file
#endif
