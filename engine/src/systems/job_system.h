#pragma once

#include "defines.h"
#include "platform/cpu_topology.h"

#if defined(__cplusplus)
#include <atomic>
#define YJOB_ATOMIC_U32 std::atomic<u32>
#elif defined(YMEMORY_NO_THREADS) || defined(YPLATFORM_NONE)
#define YJOB_ATOMIC_U32 u32
#else
#include <stdatomic.h>
#define YJOB_ATOMIC_U32 _Atomic u32
#endif

#ifdef __cplusplus
extern "C" {
#endif

// ============================================================================
// Job System v2 — Zero-Alloc Work-Stealing (Frame-Compute + Background/I/O)
// ============================================================================

/** @brief Owner tag indicating no specific subsystem/plugin owner. */
#define YJOB_OWNER_NONE 0U

/** @brief Maximum inline payload bytes stored directly inside a 64-byte YJOB_DESC. */
#define YJOB_INLINE_MAX_BYTES 32U

/** @brief Entry point for a v2 work-stealing or Background/I/O job. */
typedef void (*PFN_JOB_FUNC)(void* ctx, u32 worker_index);

/** @brief Range callback for job_parallel_for: processes [start, end). */
typedef void (*PFN_JOB_RANGE)(u32 start, u32 end, void* ctx, u32 worker_index);

/**
 * @brief Lightweight 4-byte atomic job counter supporting wait-while-helping.
 * Can safely live on the caller's stack; no destroy() call is required.
 */
typedef struct YJOB_COUNTER {
    YJOB_ATOMIC_U32 value;
} YJOB_COUNTER;

/** @brief Initializes a job counter to zero. */
YAPI void job_counter_init(YJOB_COUNTER* counter);

/** @brief Returns the current pending job count on a counter. */
YAPI u32 job_counter_value(const YJOB_COUNTER* counter);

/**
 * @brief Waits until counter reaches zero.
 * While waiting, the calling thread helps execute/steal Frame-Compute jobs
 * so nested fan-outs never deadlock (even with 1 worker thread).
 */
YAPI void job_counter_wait(YJOB_COUNTER* counter);

/**
 * @brief Dispatches a zero-allocation job to the Frame-Compute pool.
 * @param fn Entry point callback.
 * @param ctx User context pointer passed to fn.
 * @param counter Optional atomic counter incremented before enqueue and decremented on completion.
 * @param owner_tag Optional subsystem/plugin tag for job_system_quiesce(owner_tag).
 */
YAPI void job_dispatch(PFN_JOB_FUNC fn, void* ctx, YJOB_COUNTER* counter, u32 owner_tag);

/**
 * @brief Dispatches a job with up to YJOB_INLINE_MAX_BYTES copied inline into the 64-byte descriptor.
 * Zero heap allocations. fn receives a pointer to the inline copy inside the worker's stack frame.
 */
YAPI void job_dispatch_inline(PFN_JOB_FUNC fn, const void* inline_data, u16 inline_size, YJOB_COUNTER* counter, u32 owner_tag);

/**
 * @brief Dispatches a blocking/long-running job to the isolated Background/I/O pool
 * so slow disk/import/compression work never starves Frame-Compute workers.
 */
YAPI void job_dispatch_io(PFN_JOB_FUNC fn, void* ctx, YJOB_COUNTER* counter, u32 owner_tag);

/**
 * @brief Dispatches a Background/I/O job with up to YJOB_INLINE_MAX_BYTES copied inline.
 */
YAPI void job_dispatch_io_inline(PFN_JOB_FUNC fn, const void* inline_data, u16 inline_size, YJOB_COUNTER* counter, u32 owner_tag);

/**
 * @brief Splits [0, count) into chunks of at least `grain` across the Frame-Compute pool
 * and waits (while helping) until all chunks complete. Runs inline when count <= grain or single-threaded.
 */
YAPI void job_parallel_for(u32 count, u32 grain, PFN_JOB_RANGE fn, void* ctx, u32 owner_tag);

/**
 * @brief Drains only the jobs (Frame-Compute, Background/I/O, and legacy callbacks) tagged with `owner_tag`.
 * Passing YJOB_OWNER_NONE (0) delegates to job_system_drain().
 */
YAPI void job_system_quiesce(u32 owner_tag);

/** @brief Number of active Frame-Compute worker threads (0 in single-threaded mode). */
YAPI u32 job_system_worker_count(void);

/** @brief Number of active Background/I/O worker threads (0 in single-threaded mode). */
YAPI u32 job_system_io_worker_count(void);

/**
 * @brief Returns the calling thread's worker index (0 for main/external thread,
 * 1..frame_worker_count for Frame-Compute workers).
 */
YAPI u32 job_system_worker_index(void);

/** @brief True when job_system is running in inline single-threaded mode. */
YAPI b8 job_system_is_single_threaded(void);

/**
 * @brief Temporarily forces job_parallel_for / job_dispatch / worker_count to behave single-threaded
 * without destroying worker threads (for double-tick determinism checking).
 * @returns The previous forced value.
 */
YAPI b8 job_system_set_force_single_threaded(b8 force_single_threaded);

// ============================================================================
// Legacy Job API (routed to the isolated Background/I/O pool)
// ============================================================================

/** @brief A function pointer definition for legacy jobs. */
typedef b8 (*PFN_JOB_START)(void*, void*);

/** @brief A function pointer definition for completion of a legacy job. */
typedef void (*PFN_JOB_ON_COMPLETE)(void*);

struct FRAME_DATA;

/** @brief Describes a type of legacy job */
typedef enum E_JOB_TYPE {
    /**
     * @brief A general job that does not have any specific thread requirements.
     * This means it matters little which job thread this job runs on.
     */
    JOB_TYPE_GENERAL = 0x02,

    /**
     * @brief A resource loading job. Routed to the isolated Background/I/O pool.
     */
    JOB_TYPE_RESOURCE_LOAD = 0x04,

    /**
     * @brief Jobs using GPU resources. Routed to the isolated Background/I/O pool
     * until GPU transfers move to dedicated staging.
     */
    JOB_TYPE_GPU_RESOURCE = 0x08,
} E_JOB_TYPE;

/**
 * @brief Determines which legacy job queue a job uses. The high-priority queue is always
 * exhausted first before processing the normal-priority queue, which must also
 * be exhausted before processing the low-priority queue.
 */
typedef enum JOB_PRIORITY {
    /** @brief The lowest-priority job, used for things that can wait to be done if need be, such as log flushing. */
    JOB_PRIORITY_LOW,
    /** @brief A normal-priority job. Should be used for medium-priority tasks such as loading assets. */
    JOB_PRIORITY_NORMAL,
    /** @brief The highest-priority job. Should be used sparingly, and only for time-critical operations. */
    JOB_PRIORITY_HIGH
} JOB_PRIORITY;

/**
 * @brief Describes a legacy job to be run.
 */
typedef struct JOB_INFO {
    /** @brief The type of job. Used to determine which queue executes it. */
    E_JOB_TYPE type;

    /** @brief The priority of this job. Higher priority jobs run sooner. */
    JOB_PRIORITY priority;

    /** @brief A function pointer to be invoked when the job starts. Required. */
    PFN_JOB_START entry_point;

    /** @brief A function pointer to be invoked when the job successfully completes. Optional. */
    PFN_JOB_ON_COMPLETE on_success;

    /** @brief A function pointer to be invoked when the job fails. Optional. */
    PFN_JOB_ON_COMPLETE on_fail;

    /** @brief Data to be passed to the entry point upon execution. */
    void* param_data;

    /** @brief The size of the data passed to the job. */
    u32 param_data_size;

    /** @brief Data to be passed to the success/fail function upon execution, if exists. */
    void* result_data;

    /** @brief The size of the data passed to the success/fail function. */
    u32 result_data_size;

    /** @brief Optional subsystem/plugin tag for job_system_quiesce(owner_tag). */
    u32 owner_tag;
} JOB_INFO;

typedef struct JOB_SYSTEM_CONFIG {
    /**
     * @brief Total worker budget if frame_worker_count / io_worker_count are 0.
     * Should be no more than logical core count minus one for the main thread.
     */
    u8 max_job_thread_count;
    /** @brief Legacy type masks array (kept for ABI/caller compatibility; may be 0). */
    u32* type_masks;
    /** @brief Optional explicit Frame-Compute worker count (0 = automatic from max_job_thread_count). */
    u8 frame_worker_count;
    /** @brief Optional explicit Background/I/O worker count (0 = automatic from max_job_thread_count). */
    u8 io_worker_count;
    /** @brief Force inline single-threaded execution even on multi-core hosts. */
    b8 single_threaded;
    /** @brief Optional: pin Frame-Compute workers to frame_affinity (Linux/Android/Windows). */
    b8 pin_frame_workers;
    /** @brief Optional: pin Background/I/O workers to io_affinity (Linux/Android/Windows). */
    b8 pin_io_workers;
    /** @brief Optional: CPU affinity mask for Frame-Compute workers when pin_frame_workers is true. */
    CPU_AFFINITY_MASK frame_affinity;
    /** @brief Optional: CPU affinity mask for Background/I/O workers when pin_io_workers is true. */
    CPU_AFFINITY_MASK io_affinity;
} JOB_SYSTEM_CONFIG;

/**
 * @brief Initializes the job system. Call once to retrieve job_system_memory_requirement, passing 0 to state.
 * Then call a second time with the allocated state memory block.
 */
b8 job_system_init(u64* job_system_memory_requirement, void* state, void* config);

/** @brief Shuts the job system down, joining all worker threads cleanly. */
void job_system_shutdown(void* state);

/** @brief Updates the job system (drains pending legacy main-thread callbacks). */
b8 job_system_update(void* state, const struct FRAME_DATA* p_frame_data);

/**
 * @brief Blocks (helping Frame-Compute work) until all queued jobs, running workers,
 * and pending main-thread completion callbacks have finished.
 */
YAPI void job_system_drain(void);

/** @brief True when nothing is queued, running, or waiting for its main-thread callback. */
YAPI b8 job_system_is_idle(void);

/**
 * @brief Prepares for shutdown: drops unstarted legacy jobs, waits for running jobs,
 * and delivers their results. Jobs submitted after this run inline (v2) or are dropped (legacy).
 */
YAPI void job_system_stop(void);

/** @brief Submits a legacy job to the isolated Background/I/O pool. */
YAPI void job_system_submit(JOB_INFO info);

/** @brief Creates a legacy job with default type (General) and priority (Normal). */
YAPI JOB_INFO job_create(PFN_JOB_START entry_point, PFN_JOB_ON_COMPLETE on_success, PFN_JOB_ON_COMPLETE on_fail, void* param_data, u32 param_data_size, u32 result_data_size);

/** @brief Creates a legacy job with default priority (Normal). */
YAPI JOB_INFO job_create_type(PFN_JOB_START entry_point, PFN_JOB_ON_COMPLETE on_success, PFN_JOB_ON_COMPLETE on_fail, void* param_data, u32 param_data_size, u32 result_data_size, E_JOB_TYPE type);

/** @brief Creates a legacy job with the provided type and priority. */
YAPI JOB_INFO job_create_priority(PFN_JOB_START entry_point, PFN_JOB_ON_COMPLETE on_success, PFN_JOB_ON_COMPLETE on_fail, void* param_data, u32 param_data_size, u32 result_data_size, E_JOB_TYPE type, JOB_PRIORITY priority);

/** @brief Creates a legacy job with explicit type, priority, and owner_tag. */
YAPI JOB_INFO job_create_tagged(PFN_JOB_START entry_point, PFN_JOB_ON_COMPLETE on_success, PFN_JOB_ON_COMPLETE on_fail, void* param_data, u32 param_data_size, u32 result_data_size, E_JOB_TYPE type, JOB_PRIORITY priority, u32 owner_tag);

#ifdef __cplusplus
}
#endif
