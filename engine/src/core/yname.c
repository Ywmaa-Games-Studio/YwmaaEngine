#include "yname.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ymutex.h"
#include "memory/linear_allocator.h"

#include <string.h>

#define FIRST_CAPACITY 1024  // A power of two, as all later ones.
#define TEXT_CHUNK_SIZE (16 * 1024)

typedef struct YNAME_ENTRY {
    yname name;
    const char* text;
} YNAME_ENTRY;

typedef struct YNAME_STATE {
    YMUTEX mutex;
    YNAME_ENTRY* entries;  // Open addressing. Empty ones have YNAME_NONE.
    u32 capacity;
    u32 count;
    LINEAR_ALLOCATOR texts;  // Grows in chunks, so the texts never move.
    b8 is_ready;
} YNAME_STATE;

static YNAME_STATE state;

static YNAME_ENTRY* entries_allocate(u32 capacity) {
    const u64 size = sizeof(YNAME_ENTRY) * capacity;
    YNAME_ENTRY* entries = yallocate_aligned(size, 8, MEMORY_TAG_STRING);
    if (entries) yzero_memory(entries, size);
    return entries;
}

// The entry with this name, or the empty one where it belongs.
static YNAME_ENTRY* entry_find(YNAME_ENTRY* entries, u32 capacity, yname name) {
    u32 i = (u32)(name ^ (name >> 32)) & (capacity - 1);
    while (entries[i].name != YNAME_NONE && entries[i].name != name) i = (i + 1) & (capacity - 1);
    return &entries[i];
}

b8 yname_system_init(void) {
    if (state.is_ready) return true;
    if (!ymutex_create(&state.mutex)) return false;
    state.entries = entries_allocate(FIRST_CAPACITY);
    if (!state.entries) {
        ymutex_destroy(&state.mutex);
        return false;
    }
    state.capacity = FIRST_CAPACITY;
    state.count = 0;
    linear_allocator_create_growable(TEXT_CHUNK_SIZE, TEXT_CHUNK_SIZE, &state.texts);
    state.is_ready = true;
    return true;
}

void yname_system_shutdown(void) {
    if (!state.is_ready) return;
    linear_allocator_destroy(&state.texts);
    yfree(state.entries);
    ymutex_destroy(&state.mutex);
    yzero_memory(&state, sizeof(state));
}

yname yname_hash(const char* text) {
    if (!text || !text[0]) return YNAME_NONE;
    // FNV-1a with 64 bits.
    u64 hash = 0xcbf29ce484222325ULL;
    for (const u8* c = (const u8*)text; *c; ++c) hash = (hash ^ *c) * 0x100000001b3ULL;
    return hash == YNAME_NONE ? 1 : hash;
}

// With the lock held.
static yname text_keep(yname name, const char* text) {
    YNAME_ENTRY* entry = entry_find(state.entries, state.capacity, name);
    if (entry->name == name) {
        if (strcmp(entry->text, text) == 0) return name;
        PRINT_ERROR("The names '%s' and '%s' have the same number. One of them has to change.", entry->text, text);
        return YNAME_NONE;
    }

    if ((state.count + 1) * 4 > state.capacity * 3) {
        const u32 capacity = state.capacity * 2;
        YNAME_ENTRY* entries = entries_allocate(capacity);
        if (!entries) return YNAME_NONE;
        for (u32 i = 0; i < state.capacity; ++i) {
            if (state.entries[i].name != YNAME_NONE) *entry_find(entries, capacity, state.entries[i].name) = state.entries[i];
        }
        yfree(state.entries);
        state.entries = entries;
        state.capacity = capacity;
        entry = entry_find(entries, capacity, name);
    }

    const u64 size = strlen(text) + 1;
    char* copy = linear_allocator_allocate(&state.texts, size);
    if (!copy) return YNAME_NONE;
    memcpy(copy, text, size);
    entry->name = name;
    entry->text = copy;
    ++state.count;
    return name;
}

yname yname_create(const char* text) {
    const yname name = yname_hash(text);
    if (name == YNAME_NONE) return YNAME_NONE;
    if (!state.is_ready) {
        PRINT_ERROR("yname_create('%s') was called before yname_system_init.", text);
        return YNAME_NONE;
    }
    ymutex_lock(&state.mutex);
    const yname kept = text_keep(name, text);
    ymutex_unlock(&state.mutex);
    return kept;
}

const char* yname_string(yname name) {
    if (name == YNAME_NONE || !state.is_ready) return "";
    ymutex_lock(&state.mutex);
    const YNAME_ENTRY* entry = entry_find(state.entries, state.capacity, name);
    const char* text = entry->name == name ? entry->text : "";
    ymutex_unlock(&state.mutex);
    return text;
}
