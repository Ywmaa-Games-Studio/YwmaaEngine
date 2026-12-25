// The engine's heap against malloc: zig build memory-benchmark. Everything is cleared, as yallocate does, so malloc is
// calloc here. The numbers are in docs/roadmap-memory.md; run it several times, and with nothing else running.
#include "platform.h"

#include "core/ymemory.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef __linux__
#include <unistd.h>
#endif

typedef struct HEAP {
    const char* name;
    void* (*allocate)(u64 size);
    void (*free)(void* block);
} HEAP;

static void* engine_allocate(u64 size) {
    return yallocate(size, MEMORY_TAG_ENGINE);
}

static void* c_allocate(u64 size) {
    return calloc(1, (size_t)size);
}

static const HEAP heaps[] = {{"engine", engine_allocate, yfree}, {"calloc", c_allocate, free}};

static u64 now_ns(void) {
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (u64)time.tv_sec * 1000000000ULL + (u64)time.tv_nsec;
}

static u32 next_random(u32* seed) {
    *seed ^= *seed << 13;
    *seed ^= *seed >> 17;
    *seed ^= *seed << 5;
    return *seed;
}

static f64 resident_mib(void) {
#ifdef __linux__
    long total = 0, resident = 0;
    FILE* file = fopen("/proc/self/statm", "r");
    if (!file) return 0;
    if (fscanf(file, "%ld %ld", &total, &resident) != 2) resident = 0;
    fclose(file);
    return (f64)resident * (f64)sysconf(_SC_PAGESIZE) / (1024.0 * 1024.0);
#else
    return 0;
#endif
}

static int compare(const void* a, const void* b) {
    u32 x = *(const u32*)a, y = *(const u32*)b;
    return (x > y) - (x < y);
}

#define MAX_LIVE 100000
#define STEPS 1000000
static void* blocks[MAX_LIVE];
static u32 times[STEPS];

// `live` blocks, of which a random one is freed and allocated again with another size.
static void replace(const HEAP* heap, u32 live, u32 max_size) {
    u32 seed = 1;
    for (u32 i = 0; i < live; ++i) blocks[i] = heap->allocate(1 + next_random(&seed) % max_size);
    u64 start = now_ns();
    for (u32 i = 0; i < STEPS; ++i) {
        u32 k = next_random(&seed) % live;
        heap->free(blocks[k]);
        blocks[k] = heap->allocate(1 + next_random(&seed) % max_size);
    }
    f64 average = (f64)(now_ns() - start) / STEPS;
    for (u32 i = 0; i < STEPS; ++i) {
        u32 k = next_random(&seed) % live;
        u64 before = now_ns();
        heap->free(blocks[k]);
        blocks[k] = heap->allocate(1 + next_random(&seed) % max_size);
        times[i] = (u32)(now_ns() - before);
    }
    qsort(times, STEPS, sizeof(times[0]), compare);
    printf("  %-7s %6u live, up to %6u bytes: %7.1f ns, 99.9%% below %6u ns, worst %8u ns\n", heap->name, live, max_size, average, times[STEPS / 1000 * 999], times[STEPS - 1]);
    for (u32 i = 0; i < live; ++i) heap->free(blocks[i]);
}

typedef struct WORKER {
    const HEAP* heap;
    u32 seed;
} WORKER;

static void* worker_main(void* argument) {
    WORKER worker = *(WORKER*)argument;
    void* own[256] = {0};
    for (u32 i = 0; i < STEPS; ++i) {
        u32 k = next_random(&worker.seed) % 256;
        worker.heap->free(own[k]);
        own[k] = worker.heap->allocate(1 + next_random(&worker.seed) % 256);
    }
    for (u32 k = 0; k < 256; ++k) worker.heap->free(own[k]);
    return 0;
}

static void threads(const HEAP* heap, u32 count) {
    pthread_t ids[16];
    WORKER workers[16];
    u64 start = now_ns();
    for (u32 i = 0; i < count; ++i) {
        workers[i] = (WORKER){.heap = heap, .seed = i + 1};
        pthread_create(&ids[i], 0, worker_main, &workers[i]);
    }
    for (u32 i = 0; i < count; ++i) pthread_join(ids[i], 0);
    printf("  %-7s %2u threads: %7.1f ns per step of one thread\n", heap->name, count, (f64)(now_ns() - start) / STEPS);
}

// How much of the heap can't be used, after sizes changed for a while and then every other block went.
static void fragmentation(void) {
    u32 seed = 7;
    u64 asked = 0;
    static u32 sizes[MAX_LIVE];
    for (u32 i = 0; i < 40000; ++i) {
        sizes[i] = 1 + next_random(&seed) % (1U << (4 + next_random(&seed) % 12));
        blocks[i] = yallocate(sizes[i], MEMORY_TAG_ENGINE);
        asked += sizes[i];
    }
    for (u32 i = 0; i < 3000000; ++i) {
        u32 k = next_random(&seed) % 40000;
        yfree(blocks[k]);
        asked -= sizes[k];
        sizes[k] = 1 + next_random(&seed) % (1U << (4 + next_random(&seed) % 12));
        blocks[k] = yallocate(sizes[k], MEMORY_TAG_ENGINE);
        asked += sizes[k];
    }
    MEMORY_HEAP_STATS stats;
    ymemory_heap_stats(&stats);
    printf("  asked for %.1f MiB, blocks have %.1f, at the peak %.1f, reserved %.1f in %u regions\n", (f64)asked / 1048576.0, (f64)stats.used / 1048576.0,
           (f64)stats.used_peak / 1048576.0, (f64)stats.reserved / 1048576.0, stats.region_count);
    for (u32 i = 0; i < 40000; ++i) yfree(blocks[i]);
}

int main(void) {
    f64 before = resident_mib();
    u64 start = now_ns();
    memory_system_init((MEMORY_SYSTEM_CONFIG){.initial_size = GIBIBYTES(1)});
    printf("Start with 1 GiB: %.3f ms, %.1f MiB of real memory\n", (f64)(now_ns() - start) / 1e6, resident_mib() - before);
    memory_system_shutdown(0);

    memory_system_init((MEMORY_SYSTEM_CONFIG){0});
    printf("Free one block and allocate one:\n");
    u32 cases[][2] = {{1000, 1024}, {5000, 1024}, {20000, 1024}, {100000, 1024}, {20000, 64}, {1000, 65536}};
    for (u32 c = 0; c < sizeof(cases) / sizeof(cases[0]); ++c) {
        for (u32 h = 0; h < 2; ++h) replace(&heaps[h], cases[c][0], cases[c][1]);
    }
    printf("The same on several threads, 256 live each, up to 256 bytes:\n");
    for (u32 count = 1; count <= 8; count *= 2) {
        for (u32 h = 0; h < 2; ++h) threads(&heaps[h], count);
    }
    memory_system_shutdown(0);

    memory_system_init((MEMORY_SYSTEM_CONFIG){.initial_size = MEBIBYTES(8), .growth_size = MEBIBYTES(1)});
    printf("Growing from 8 MiB, sizes up to 32 KiB:\n");
    fragmentation();
    memory_system_shutdown(0);
    return 0;
}
