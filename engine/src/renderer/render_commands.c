#include "render_commands.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "renderer/render_extract.h"

#include <string.h>

// A picture can be in the making, one on the Render Thread, and up to three on the GPU.
#define PICTURES_UNTIL_UNUSED 6u

typedef struct COMMAND {
    PFN_RENDER_COMMAND function;
    u64 picture;  // of retired ones: runs when this many were drawn
    _Alignas(16) u8 data[RENDER_COMMAND_MAX_SIZE];
} COMMAND;

typedef struct COMMAND_LIST {
    COMMAND* items;
    u32 count, capacity;
} COMMAND_LIST;

#if defined(RENDER_EXTRACT_NO_THREADS)
static u64 pictures_drawn;
static void spin_lock(u32* lock) { (void)lock; }
static void spin_unlock(u32* lock) { (void)lock; }
static u32 commands_lock, resources_lock;
#define LOAD(value) (value)
#define ADD_ONE(value) (++(value))
#else
#include <stdatomic.h>
static _Atomic u64 pictures_drawn;
static _Atomic u32 commands_lock, resources_lock;
static void spin_lock(_Atomic u32* lock) {
    while (atomic_exchange_explicit(lock, 1u, memory_order_acquire) != 0u) {
        while (atomic_load_explicit(lock, memory_order_relaxed) != 0u) {
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
            __asm__ volatile("pause" ::: "memory");
#elif defined(__aarch64__) || defined(__arm__)
            __asm__ volatile("yield" ::: "memory");
#endif
        }
    }
}
static void spin_unlock(_Atomic u32* lock) {
    atomic_store_explicit(lock, 0u, memory_order_release);
}
#define LOAD(value) atomic_load_explicit(&(value), memory_order_acquire)
#define ADD_ONE(value) atomic_fetch_add_explicit(&(value), 1u, memory_order_acq_rel)
#endif

// The first one is filled while the second one runs. They keep their memory.
static COMMAND_LIST commands, running;
static b8 is_running;
static COMMAND_LIST retired;

static void list_add(COMMAND_LIST* list, PFN_RENDER_COMMAND function, u64 picture, const void* data, u32 size) {
    if (list->count == list->capacity) {
        const u32 capacity = list->capacity ? list->capacity * 2 : 64;
        list->items = yreallocate_aligned(list->items, sizeof(COMMAND) * list->capacity, sizeof(COMMAND) * capacity, 16, MEMORY_TAG_RENDERER);
        list->capacity = capacity;
    }
    COMMAND* added = &list->items[list->count++];
    added->function = function;
    added->picture = picture;
    memcpy(added->data, data, size);
}

static b8 size_check(u32 size) {
    if (size <= RENDER_COMMAND_MAX_SIZE) return true;
    PRINT_ERROR("A render command has %u bytes, more than %u.", size, RENDER_COMMAND_MAX_SIZE);
    return false;
}

void render_command_add(PFN_RENDER_COMMAND function, const void* data, u32 size) {
    if (!size_check(size)) return;
    spin_lock(&commands_lock);
    list_add(&commands, function, 0, data, size);
    spin_unlock(&commands_lock);
}

b8 render_commands_are_waiting(void) {
    spin_lock(&commands_lock);
    const b8 result = commands.count > 0;
    spin_unlock(&commands_lock);
    return result;
}

void render_commands_run(void) {
    // One of them uses something that waits for all of them.
    if (is_running) return;
    is_running = true;
    for (;;) {
        spin_lock(&commands_lock);
        const COMMAND_LIST next = commands;
        commands = running;
        spin_unlock(&commands_lock);
        running = next;
        if (!running.count) break;
        for (u32 i = 0; i < running.count; ++i) running.items[i].function(running.items[i].data);
        running.count = 0;
    }
    is_running = false;
}

void render_commands_picture_drawn(void) {
    ADD_ONE(pictures_drawn);
}

void render_retire_add(PFN_RENDER_COMMAND function, const void* data, u32 size) {
    if (size_check(size)) list_add(&retired, function, LOAD(pictures_drawn) + PICTURES_UNTIL_UNUSED, data, size);
}

b8 render_retired_update(void) {
    if (!retired.count) return false;
    const u64 drawn = LOAD(pictures_drawn);
    u32 done = 0;
    // They are in order. Running one can add others at the end, which moves the list.
    while (done < retired.count && retired.items[done].picture <= drawn) {
        const COMMAND command = retired.items[done++];
        command.function(command.data);
    }
    retired.count -= done;
    if (done && retired.count) memmove(retired.items, retired.items + done, sizeof(COMMAND) * retired.count);
    return retired.count > 0;
}

void render_retired_run_all(void) {
    render_commands_run();
    for (u32 i = 0; i < retired.count; ++i) {
        const COMMAND command = retired.items[i];
        command.function(command.data);
    }
    retired.count = 0;
    render_commands_run();
}

void render_commands_shutdown(void) {
    COMMAND_LIST* const lists[] = {&commands, &running, &retired};
    for (u32 i = 0; i < 3; ++i) {
        if (lists[i]->count) PRINT_WARNING("%u render commands were never run.", lists[i]->count);
        if (lists[i]->items) yfree(lists[i]->items);
        *lists[i] = (COMMAND_LIST){0};
    }
}

void render_resources_lock(void) {
    spin_lock(&resources_lock);
}

void render_resources_unlock(void) {
    spin_unlock(&resources_lock);
}
