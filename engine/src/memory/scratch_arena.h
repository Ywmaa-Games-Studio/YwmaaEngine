#pragma once
// Per-thread scratch arenas backed by growable LINEAR_ALLOCATORs.
// Each thread holds two arenas so a function that already holds one scratch scope can safely
// acquire a second non-conflicting scope (conflict avoidance).
//
// In YMEMORY_NO_THREADS / YPLATFORM_NONE builds, uses a single static slot with zero mutexes,
// atomics, pthread keys, or platform allocations.

#include "defines.h"
#include "memory/allocator.h"
#include "memory/linear_allocator.h"

#ifndef SCRATCH_DEFAULT_CHUNK_SIZE
#define SCRATCH_DEFAULT_CHUNK_SIZE KIBIBYTES(64)
#endif

typedef struct SCRATCH_SCOPE {
    LINEAR_ALLOCATOR* arena;
    LINEAR_ALLOCATOR_MARKER marker;
} SCRATCH_SCOPE;

// Optional: override the chunk size used when lazily creating scratch arenas.
YAPI void scratch_arena_set_default_size(u64 chunk_size);

// Begins a scratch scope on the calling thread. If `conflict` points to one of this thread's
// scratch arenas, the other arena is selected so rewinding one cannot clobber the other.
YAPI SCRATCH_SCOPE scratch_arena_begin(const LINEAR_ALLOCATOR* conflict);

// Rewinds the scratch arena back to the marker captured by scratch_arena_begin.
YAPI void scratch_arena_end(SCRATCH_SCOPE scope);

// Convenience allocation helpers on an active scratch scope.
YAPI void* scratch_allocate(SCRATCH_SCOPE* scope, u64 size);
YAPI void* scratch_allocate_aligned(SCRATCH_SCOPE* scope, u64 size, u64 alignment);
YAPI ALLOCATOR scratch_allocator(SCRATCH_SCOPE* scope);

// Destroys all thread-local scratch arenas (call before memory_system_shutdown).
// Safe to reuse afterwards.
YAPI void scratch_arena_shutdown(void);
