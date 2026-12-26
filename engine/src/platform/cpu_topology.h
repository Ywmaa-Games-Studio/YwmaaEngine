#pragma once

#include "defines.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Maximum logical CPUs tracked in CPU_TOPOLOGY (0..127). */
#define CPU_TOPOLOGY_MAX_CORES 128U

/** @brief Architectural core class for hybrid / big.LITTLE scheduling. */
typedef enum E_CPU_CORE_CLASS {
    CPU_CORE_CLASS_UNKNOWN = 0,
    CPU_CORE_CLASS_PERFORMANCE = 1,  // P-core (Prime / Big / Gold / Desktop)
    CPU_CORE_CLASS_EFFICIENCY = 2,   // E-core (Little / Silver / LP-E / Compact)
} E_CPU_CORE_CLASS;

/** @brief Fixed 128-bit logical CPU affinity bitmask (zero heap allocations). */
typedef struct CPU_AFFINITY_MASK {
    u64 bits[2];
} CPU_AFFINITY_MASK;

typedef struct CPU_CORE_INFO {
    u16 cpu_id;
    u16 cluster_id;
    u32 max_freq_khz;
    u32 capacity;           // ARM/Android kernel cpu_capacity (0..1024), 0 if unavailable
    u32 cppc_highest_perf;  // Linux ACPI CPPC highest_perf (AMD Zen 4c/5c & Intel), 0 if unavailable
    u8 efficiency_class;    // Windows RelationProcessorCore EfficiencyClass, 0 if unavailable
    E_CPU_CORE_CLASS core_class;
    b8 online;
} CPU_CORE_INFO;

/** @brief Detected hardware CPU topology across PC hybrid and Android/Quest big.LITTLE CPUs. */
typedef struct CPU_TOPOLOGY {
    u32 total_core_count;
    u32 p_core_count;
    u32 e_core_count;
    u32 cluster_count;
    b8 is_heterogeneous;
    b8 detected_from_hw;
    CPU_AFFINITY_MASK all_core_mask;
    CPU_AFFINITY_MASK p_core_mask;
    CPU_AFFINITY_MASK e_core_mask;
    CPU_CORE_INFO cores[CPU_TOPOLOGY_MAX_CORES];
} CPU_TOPOLOGY;

/** @brief Resolved job_system & Render Thread worker counts and cluster affinity masks. */
typedef struct CPU_WORKER_BUDGET {
    u8 frame_worker_count;
    u8 io_worker_count;
    b8 single_threaded;
    b8 pin_frame_workers;
    b8 pin_io_workers;
    b8 pin_render_thread;
    CPU_AFFINITY_MASK frame_affinity;
    CPU_AFFINITY_MASK io_affinity;
    CPU_AFFINITY_MASK render_affinity;
} CPU_WORKER_BUDGET;

static inline void cpu_affinity_mask_clear(CPU_AFFINITY_MASK* mask) {
    if (mask) {
        mask->bits[0] = 0ULL;
        mask->bits[1] = 0ULL;
    }
}

static inline void cpu_affinity_mask_set(CPU_AFFINITY_MASK* mask, u32 cpu_id) {
    if (mask && cpu_id < CPU_TOPOLOGY_MAX_CORES) {
        mask->bits[cpu_id >> 6] |= (1ULL << (cpu_id & 63U));
    }
}

static inline b8 cpu_affinity_mask_test(const CPU_AFFINITY_MASK* mask, u32 cpu_id) {
    if (!mask || cpu_id >= CPU_TOPOLOGY_MAX_CORES) {
        return false;
    }
    return (mask->bits[cpu_id >> 6] & (1ULL << (cpu_id & 63U))) != 0ULL;
}

static inline b8 cpu_affinity_mask_is_empty(const CPU_AFFINITY_MASK* mask) {
    return !mask || (mask->bits[0] == 0ULL && mask->bits[1] == 0ULL);
}

static inline u32 cpu_affinity_mask_count(const CPU_AFFINITY_MASK* mask) {
    if (!mask) {
        return 0U;
    }
    u32 count = 0U;
    for (u32 w = 0; w < 2U; ++w) {
        u64 v = mask->bits[w];
        while (v != 0ULL) {
            v &= (v - 1ULL);
            count++;
        }
    }
    return count;
}

/** @brief Performs a fresh hardware topology probe (zero heap allocations). */
YAPI void cpu_topology_detect(CPU_TOPOLOGY* out_topology);

/** @brief Returns the cached process-wide CPU topology (probed once, zero heap allocations). */
YAPI const CPU_TOPOLOGY* cpu_topology_get(void);

/**
 * @brief Deterministically classifies raw core entries into P-cores vs E-cores.
 * Supports explicit core_class, Windows EfficiencyClass, ARM cpu_capacity,
 * ACPI CPPC highest_perf, and max frequency fallbacks.
 */
YAPI void cpu_topology_classify_from_table(
    const CPU_CORE_INFO* raw_cores,
    u32 raw_count,
    CPU_TOPOLOGY* out_topology);

/**
 * @brief Computes Frame-Compute & Background/I/O worker counts and cluster affinity masks.
 * @param thread_override <0 for automatic topology-aware sizing, 0 for inline single-threaded, >0 for explicit budget.
 */
YAPI void cpu_topology_compute_budget(
    const CPU_TOPOLOGY* topology,
    i32 thread_override,
    b8 is_xr,
    b8 overlapped_render_thread,
    CPU_WORKER_BUDGET* out_budget);

/**
 * @brief Pins the calling thread to the given CPU affinity mask where supported (Linux/Android/Windows).
 * Safe no-op returning false on macOS, Web, YPLATFORM_NONE, or -DYMEMORY_NO_THREADS.
 */
YAPI b8 cpu_topology_set_current_thread_affinity(const CPU_AFFINITY_MASK* mask);

/**
 * @brief Applies OS scheduling QoS/priority hint matching the target core class (e.g., macOS Apple Silicon QoS).
 */
YAPI void cpu_topology_set_current_thread_qos(E_CPU_CORE_CLASS target_class);

#ifdef __cplusplus
}
#endif
