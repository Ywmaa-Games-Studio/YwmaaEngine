#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "cpu_topology.h"

#include "core/ymemory.h"
#include "platform/platform.h"

#if defined(YPLATFORM_NONE) && !defined(YMEMORY_NO_THREADS)
#define YMEMORY_NO_THREADS 1
#endif

#if defined(YMEMORY_NO_THREADS) || defined(YPLATFORM_NONE) || (defined(YPLATFORM_WEB) && !defined(YJOB_WEB_THREADS))
#define CPU_TOPO_NO_THREADS 1
#endif

#if !defined(CPU_TOPO_NO_THREADS)
#include <stdatomic.h>
#endif

#if defined(YPLATFORM_LINUX) && !defined(YPLATFORM_NONE)
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#elif defined(YPLATFORM_WINDOWS)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(YPLATFORM_APPLE)
#include <pthread/qos.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#endif

#define CPU_TOPO_MAX_FRAME_AUTO 14U
#define CPU_TOPO_MAX_FRAME_XR 4U
#define CPU_TOPO_MAX_TOTAL_OVERRIDE 15U
#define CPU_TOPO_MAX_TOTAL_XR_HOMO 5U

// ============================================================================
// Pure Classification & Budgeting Logic (cross-platform, zero heap allocations)
// ============================================================================

static u32 count_clusters(const CPU_CORE_INFO* cores, u32 count, b8 use_cluster_id) {
    u32 seen_a[CPU_TOPOLOGY_MAX_CORES];
    u32 seen_b[CPU_TOPOLOGY_MAX_CORES];
    u32 unique = 0U;
    for (u32 i = 0; i < count; ++i) {
        u32 a = use_cluster_id ? (u32)cores[i].cluster_id : (u32)cores[i].core_class;
        u32 b = use_cluster_id ? (u32)cores[i].core_class : cores[i].max_freq_khz;
        b8 found = false;
        for (u32 j = 0; j < unique; ++j) {
            if (seen_a[j] == a && seen_b[j] == b) {
                found = true;
                break;
            }
        }
        if (!found && unique < CPU_TOPOLOGY_MAX_CORES) {
            seen_a[unique] = a;
            seen_b[unique] = b;
            unique++;
        }
    }
    return unique ? unique : (count ? 1U : 0U);
}

void cpu_topology_classify_from_table(
    const CPU_CORE_INFO* raw_cores,
    u32 raw_count,
    CPU_TOPOLOGY* out_topology) {
    if (!out_topology) {
        return;
    }
    yzero_memory(out_topology, sizeof(*out_topology));
    if (!raw_cores || raw_count == 0U) {
        return;
    }

    u32 count = 0U;
    b8 has_explicit_p = false;
    b8 has_explicit_e = false;
    b8 has_eff = false;
    u8 min_eff = 255U;
    u8 max_eff = 0U;
    u32 min_cap = 0xFFFFFFFFU;
    u32 max_cap = 0U;
    u32 min_cppc = 0xFFFFFFFFU;
    u32 max_cppc = 0U;
    u32 min_freq = 0xFFFFFFFFU;
    u32 max_freq = 0U;
    b8 has_cluster_ids = false;

    for (u32 i = 0; i < raw_count && count < CPU_TOPOLOGY_MAX_CORES; ++i) {
        if (!raw_cores[i].online || raw_cores[i].cpu_id >= CPU_TOPOLOGY_MAX_CORES) {
            continue;
        }
        CPU_CORE_INFO info = raw_cores[i];
        out_topology->cores[count++] = info;
        cpu_affinity_mask_set(&out_topology->all_core_mask, info.cpu_id);

        if (info.core_class == CPU_CORE_CLASS_PERFORMANCE) {
            has_explicit_p = true;
        } else if (info.core_class == CPU_CORE_CLASS_EFFICIENCY) {
            has_explicit_e = true;
        }
        if (info.efficiency_class > 0U) {
            has_eff = true;
        }
        if (info.efficiency_class < min_eff) min_eff = info.efficiency_class;
        if (info.efficiency_class > max_eff) max_eff = info.efficiency_class;
        if (info.capacity > 0U) {
            if (info.capacity < min_cap) min_cap = info.capacity;
            if (info.capacity > max_cap) max_cap = info.capacity;
        }
        if (info.cppc_highest_perf > 0U) {
            if (info.cppc_highest_perf < min_cppc) min_cppc = info.cppc_highest_perf;
            if (info.cppc_highest_perf > max_cppc) max_cppc = info.cppc_highest_perf;
        }
        if (info.max_freq_khz > 0U) {
            if (info.max_freq_khz < min_freq) min_freq = info.max_freq_khz;
            if (info.max_freq_khz > max_freq) max_freq = info.max_freq_khz;
        }
        if (info.cluster_id > 0U) {
            has_cluster_ids = true;
        }
    }

    out_topology->total_core_count = count;
    if (count == 0U) {
        return;
    }

    b8 classified = false;
    // 1. Explicit hardware PMU / OS perf-level classification (Intel cpu_core/cpu_atom, macOS perflevels).
    if (has_explicit_p && has_explicit_e) {
        for (u32 i = 0; i < count; ++i) {
            if (out_topology->cores[i].core_class == CPU_CORE_CLASS_UNKNOWN) {
                out_topology->cores[i].core_class = CPU_CORE_CLASS_EFFICIENCY;
            }
        }
        classified = true;
    }
    // 2. Windows RelationProcessorCore EfficiencyClass (higher = more performant).
    if (!classified && has_eff && max_eff > min_eff) {
        for (u32 i = 0; i < count; ++i) {
            out_topology->cores[i].core_class = (out_topology->cores[i].efficiency_class > min_eff)
                ? CPU_CORE_CLASS_PERFORMANCE
                : CPU_CORE_CLASS_EFFICIENCY;
        }
        classified = true;
    }
    // 3. ARM / Android kernel cpu_capacity (handles 2-tier 2P+6E and 3-tier 1+3+4 SoCs).
    if (!classified && max_cap > 0U && min_cap < 0xFFFFFFFFU && min_cap * 100ULL < (u64)max_cap * 80ULL) {
        for (u32 i = 0; i < count; ++i) {
            u32 cap = out_topology->cores[i].capacity;
            out_topology->cores[i].core_class = ((u64)cap * 100ULL >= (u64)max_cap * 60ULL)
                ? CPU_CORE_CLASS_PERFORMANCE
                : CPU_CORE_CLASS_EFFICIENCY;
        }
        classified = true;
    }
    // 4. Linux ACPI CPPC highest_perf (AMD Zen 4c/5c & modern x86 hybrid).
    if (!classified && max_cppc > 0U && min_cppc < 0xFFFFFFFFU && min_cppc * 100ULL < (u64)max_cppc * 85ULL) {
        for (u32 i = 0; i < count; ++i) {
            u32 perf = out_topology->cores[i].cppc_highest_perf;
            out_topology->cores[i].core_class = ((u64)perf * 100ULL >= (u64)max_cppc * 80ULL)
                ? CPU_CORE_CLASS_PERFORMANCE
                : CPU_CORE_CLASS_EFFICIENCY;
        }
        classified = true;
    }
    // 5. Fallback: cpufreq max frequency (handles SELinux-restricted Android devices).
    if (!classified && max_freq > 0U && min_freq < 0xFFFFFFFFU && min_freq * 100ULL < (u64)max_freq * 85ULL) {
        for (u32 i = 0; i < count; ++i) {
            u32 freq = out_topology->cores[i].max_freq_khz;
            out_topology->cores[i].core_class = ((u64)freq * 100ULL >= (u64)max_freq * 80ULL)
                ? CPU_CORE_CLASS_PERFORMANCE
                : CPU_CORE_CLASS_EFFICIENCY;
        }
        classified = true;
    }

    if (!classified) {
        for (u32 i = 0; i < count; ++i) {
            out_topology->cores[i].core_class = CPU_CORE_CLASS_PERFORMANCE;
        }
    }

    for (u32 i = 0; i < count; ++i) {
        const CPU_CORE_INFO* c = &out_topology->cores[i];
        if (c->core_class == CPU_CORE_CLASS_PERFORMANCE) {
            out_topology->p_core_count++;
            cpu_affinity_mask_set(&out_topology->p_core_mask, c->cpu_id);
        } else if (c->core_class == CPU_CORE_CLASS_EFFICIENCY) {
            out_topology->e_core_count++;
            cpu_affinity_mask_set(&out_topology->e_core_mask, c->cpu_id);
        }
    }

    out_topology->is_heterogeneous = (out_topology->p_core_count > 0U && out_topology->e_core_count > 0U);
    out_topology->cluster_count = count_clusters(out_topology->cores, count, has_cluster_ids);
}

void cpu_topology_compute_budget(
    const CPU_TOPOLOGY* topology,
    i32 thread_override,
    b8 is_xr,
    b8 overlapped_render_thread,
    CPU_WORKER_BUDGET* out_budget) {
    if (!out_budget) {
        return;
    }
    yzero_memory(out_budget, sizeof(*out_budget));

    if (!topology || topology->total_core_count <= 1U || thread_override == 0) {
        out_budget->single_threaded = true;
        return;
    }

    // Explicit --job-threads=<N> override keeps predictable user-requested pool counts.
    if (thread_override > 0) {
        u32 total = (u32)thread_override;
        if (total > CPU_TOPO_MAX_TOTAL_OVERRIDE) {
            total = CPU_TOPO_MAX_TOTAL_OVERRIDE;
        }
        u32 io = (total >= 4U) ? 2U : 1U;
        u32 frame = (total > io) ? (total - io) : 1U;
        out_budget->frame_worker_count = (u8)frame;
        out_budget->io_worker_count = (u8)io;
        out_budget->single_threaded = false;
        return;
    }

    // Automatic hybrid / big.LITTLE scheduling (PC hybrid & Android/Quest).
    if (topology->is_heterogeneous && topology->p_core_count > 0U && topology->e_core_count > 0U) {
        if (topology->p_core_count >= 2U) {
            u32 frame = topology->p_core_count - 1U;  // Main Thread takes 1 P-core and helps in parallel_for.
            if (is_xr && frame > CPU_TOPO_MAX_FRAME_XR) {
                frame = CPU_TOPO_MAX_FRAME_XR;
            }
            if (frame > CPU_TOPO_MAX_FRAME_AUTO) {
                frame = CPU_TOPO_MAX_FRAME_AUTO;
            }
            u32 io = is_xr ? 1U : (topology->e_core_count >= 2U ? 2U : 1U);
            out_budget->frame_worker_count = (u8)frame;
            out_budget->io_worker_count = (u8)io;
            out_budget->single_threaded = false;

            if (!cpu_affinity_mask_is_empty(&topology->p_core_mask)) {
                out_budget->pin_frame_workers = true;
                out_budget->frame_affinity = topology->p_core_mask;
                if (overlapped_render_thread) {
                    out_budget->pin_render_thread = true;
                    out_budget->render_affinity = topology->p_core_mask;
                }
            }
            if (!cpu_affinity_mask_is_empty(&topology->e_core_mask)) {
                out_budget->pin_io_workers = true;
                out_budget->io_affinity = topology->e_core_mask;
            }
        } else {
            // Rare 1P + NE SoC: allow up to 2 E-cores to help Frame-Compute, keep IO on E-cores.
            u32 frame = topology->e_core_count >= 2U ? 2U : 1U;
            if (is_xr) {
                frame = 1U;
            }
            out_budget->frame_worker_count = (u8)frame;
            out_budget->io_worker_count = 1U;
            out_budget->single_threaded = false;
            if (!cpu_affinity_mask_is_empty(&topology->e_core_mask)) {
                out_budget->pin_io_workers = true;
                out_budget->io_affinity = topology->e_core_mask;
            }
        }
        return;
    }

    // Homogeneous multi-core CPU: preserve established sizing.
    u32 total = topology->total_core_count - 1U;
    if (is_xr && total > CPU_TOPO_MAX_TOTAL_XR_HOMO) {
        total = CPU_TOPO_MAX_TOTAL_XR_HOMO;
    }
    if (total > CPU_TOPO_MAX_TOTAL_OVERRIDE) {
        total = CPU_TOPO_MAX_TOTAL_OVERRIDE;
    }
    u32 io = is_xr ? 1U : (total >= 4U ? 2U : 1U);
    u32 frame = (total > io) ? (total - io) : 1U;
    out_budget->frame_worker_count = (u8)frame;
    out_budget->io_worker_count = (u8)io;
    out_budget->single_threaded = false;
}

static void populate_uniform_fallback(u32 core_count, CPU_TOPOLOGY* out_topology) {
    if (core_count == 0U) {
        core_count = 1U;
    }
    if (core_count > CPU_TOPOLOGY_MAX_CORES) {
        core_count = CPU_TOPOLOGY_MAX_CORES;
    }
    CPU_CORE_INFO raw[CPU_TOPOLOGY_MAX_CORES];
    yzero_memory(raw, sizeof(CPU_CORE_INFO) * core_count);
    for (u32 i = 0; i < core_count; ++i) {
        raw[i].cpu_id = (u16)i;
        raw[i].online = true;
        raw[i].core_class = CPU_CORE_CLASS_PERFORMANCE;
    }
    cpu_topology_classify_from_table(raw, core_count, out_topology);
    out_topology->detected_from_hw = false;
}

// ============================================================================
// Platform-Specific Hardware Detection & Thread Affinity / QoS
// ============================================================================

#if defined(YPLATFORM_LINUX) && !defined(YPLATFORM_NONE)

static b8 sysfs_read_u32(const char* path, u32* out_value) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return false;
    }
    char buf[64];
    ssize_t n = read(fd, buf, sizeof(buf) - 1U);
    close(fd);
    if (n <= 0) {
        return false;
    }
    buf[n] = '\0';
    u64 val = 0ULL;
    b8 any = false;
    for (ssize_t i = 0; i < n; ++i) {
        char ch = buf[i];
        if (ch >= '0' && ch <= '9') {
            val = val * 10ULL + (u64)(ch - '0');
            if (val > 0xFFFFFFFFULL) {
                val = 0xFFFFFFFFULL;
            }
            any = true;
        } else if (any) {
            break;
        } else if (ch != ' ' && ch != '\t' && ch != '\n' && ch != '\r') {
            return false;
        }
    }
    if (!any) {
        return false;
    }
    *out_value = (u32)val;
    return true;
}

static b8 sysfs_read_cpulist(const char* path, CPU_AFFINITY_MASK* out_mask) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return false;
    }
    char buf[256];
    ssize_t n = read(fd, buf, sizeof(buf) - 1U);
    close(fd);
    if (n <= 0) {
        return false;
    }
    buf[n] = '\0';
    cpu_affinity_mask_clear(out_mask);
    b8 parsed_any = false;
    const char* p = buf;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == ',') {
            p++;
        }
        if (*p < '0' || *p > '9') {
            break;
        }
        u32 start = 0U;
        while (*p >= '0' && *p <= '9') {
            start = start * 10U + (u32)(*p - '0');
            p++;
        }
        u32 end = start;
        if (*p == '-') {
            p++;
            end = 0U;
            while (*p >= '0' && *p <= '9') {
                end = end * 10U + (u32)(*p - '0');
                p++;
            }
        }
        if (end < start) {
            end = start;
        }
        for (u32 cpu = start; cpu <= end && cpu < CPU_TOPOLOGY_MAX_CORES; ++cpu) {
            cpu_affinity_mask_set(out_mask, cpu);
            parsed_any = true;
        }
    }
    return parsed_any;
}

static void fmt_cpu_sysfs_path(char* out, u32 out_cap, u32 cpu_id, const char* suffix) {
    u32 pos = 0U;
    const char* prefix = "/sys/devices/system/cpu/cpu";
    while (prefix[pos] && pos + 1U < out_cap) {
        out[pos] = prefix[pos];
        pos++;
    }
    char num[16];
    u32 nlen = 0U;
    u32 v = cpu_id;
    do {
        num[nlen++] = (char)('0' + (v % 10U));
        v /= 10U;
    } while (v > 0U && nlen < sizeof(num));
    while (nlen > 0U && pos + 1U < out_cap) {
        out[pos++] = num[--nlen];
    }
    u32 si = 0U;
    while (suffix[si] && pos + 1U < out_cap) {
        out[pos++] = suffix[si++];
    }
    out[pos] = '\0';
}

void cpu_topology_detect(CPU_TOPOLOGY* out_topology) {
    if (!out_topology) {
        return;
    }
    yzero_memory(out_topology, sizeof(*out_topology));

    cpu_set_t allowed;
    CPU_ZERO(&allowed);
    b8 has_allowed = (sched_getaffinity(0, sizeof(cpu_set_t), &allowed) == 0);

    // Optional Intel x86 hybrid PMU masks.
    CPU_AFFINITY_MASK pmu_p_mask;
    CPU_AFFINITY_MASK pmu_e_mask;
    b8 has_pmu_p = sysfs_read_cpulist("/sys/devices/cpu_core/cpus", &pmu_p_mask);
    b8 has_pmu_e = sysfs_read_cpulist("/sys/devices/cpu_atom/cpus", &pmu_e_mask);
    b8 has_intel_pmu = has_pmu_p && has_pmu_e;

    long conf = sysconf(_SC_NPROCESSORS_CONF);
    u32 max_scan = (conf > 0) ? (u32)conf : 0U;
    if (max_scan > CPU_TOPOLOGY_MAX_CORES) {
        max_scan = CPU_TOPOLOGY_MAX_CORES;
    }

    CPU_CORE_INFO raw[CPU_TOPOLOGY_MAX_CORES];
    yzero_memory(raw, sizeof(raw));
    u32 raw_count = 0U;
    b8 saw_hw_attr = has_intel_pmu;
    char path[128];

    for (u32 cpu = 0U; cpu < max_scan; ++cpu) {
        if (has_allowed && !CPU_ISSET((int)cpu, &allowed)) {
            continue;
        }
        u32 online = 1U;
        fmt_cpu_sysfs_path(path, sizeof(path), cpu, "/online");
        if (sysfs_read_u32(path, &online) && online == 0U) {
            continue;
        }

        CPU_CORE_INFO* info = &raw[raw_count++];
        info->cpu_id = (u16)cpu;
        info->online = true;

        if (has_intel_pmu) {
            if (cpu_affinity_mask_test(&pmu_p_mask, cpu)) {
                info->core_class = CPU_CORE_CLASS_PERFORMANCE;
            } else if (cpu_affinity_mask_test(&pmu_e_mask, cpu)) {
                info->core_class = CPU_CORE_CLASS_EFFICIENCY;
            }
        }

        u32 cap = 0U;
        fmt_cpu_sysfs_path(path, sizeof(path), cpu, "/cpu_capacity");
        if (sysfs_read_u32(path, &cap)) {
            info->capacity = cap;
            saw_hw_attr = true;
        }

        u32 cppc = 0U;
        fmt_cpu_sysfs_path(path, sizeof(path), cpu, "/acpi_cppc/highest_perf");
        if (sysfs_read_u32(path, &cppc)) {
            info->cppc_highest_perf = cppc;
            saw_hw_attr = true;
        }

        u32 freq = 0U;
        fmt_cpu_sysfs_path(path, sizeof(path), cpu, "/cpufreq/cpuinfo_max_freq");
        if (!sysfs_read_u32(path, &freq)) {
            fmt_cpu_sysfs_path(path, sizeof(path), cpu, "/cpufreq/scaling_max_freq");
            sysfs_read_u32(path, &freq);
        }
        if (freq > 0U) {
            info->max_freq_khz = freq;
            saw_hw_attr = true;
        }

        u32 cluster = 0U;
        fmt_cpu_sysfs_path(path, sizeof(path), cpu, "/topology/cluster_id");
        if (!sysfs_read_u32(path, &cluster)) {
            fmt_cpu_sysfs_path(path, sizeof(path), cpu, "/topology/physical_package_id");
            sysfs_read_u32(path, &cluster);
        }
        info->cluster_id = (u16)(cluster & 0xFFFFU);
    }

    if (raw_count == 0U) {
        i32 n = platform_get_processor_count();
        populate_uniform_fallback(n > 0 ? (u32)n : 1U, out_topology);
        return;
    }

    cpu_topology_classify_from_table(raw, raw_count, out_topology);
    out_topology->detected_from_hw = saw_hw_attr;
}

b8 cpu_topology_set_current_thread_affinity(const CPU_AFFINITY_MASK* mask) {
#if defined(CPU_TOPO_NO_THREADS)
    (void)mask;
    return false;
#else
    if (!mask || cpu_affinity_mask_is_empty(mask)) {
        return false;
    }
    cpu_set_t set;
    CPU_ZERO(&set);
    b8 any = false;
    for (u32 cpu = 0U; cpu < CPU_TOPOLOGY_MAX_CORES && cpu < (u32)CPU_SETSIZE; ++cpu) {
        if (cpu_affinity_mask_test(mask, cpu)) {
            CPU_SET((int)cpu, &set);
            any = true;
        }
    }
    if (!any) {
        return false;
    }
    return sched_setaffinity(0, sizeof(cpu_set_t), &set) == 0;
#endif
}

void cpu_topology_set_current_thread_qos(E_CPU_CORE_CLASS target_class) {
#if defined(CPU_TOPO_NO_THREADS)
    (void)target_class;
#else
    if (target_class == CPU_CORE_CLASS_EFFICIENCY) {
        pid_t tid = (pid_t)syscall(SYS_gettid);
        setpriority(PRIO_PROCESS, (id_t)tid, 5);
    }
#endif
}

#elif defined(YPLATFORM_WINDOWS)

void cpu_topology_detect(CPU_TOPOLOGY* out_topology) {
    if (!out_topology) {
        return;
    }
    yzero_memory(out_topology, sizeof(*out_topology));

    u8 stack_buf[16384];
    DWORD len = (DWORD)sizeof(stack_buf);
    if (!GetLogicalProcessorInformationEx(RelationProcessorCore, (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)stack_buf, &len)) {
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        populate_uniform_fallback(si.dwNumberOfProcessors > 0 ? (u32)si.dwNumberOfProcessors : 1U, out_topology);
        return;
    }

    CPU_CORE_INFO raw[CPU_TOPOLOGY_MAX_CORES];
    yzero_memory(raw, sizeof(raw));
    u32 raw_count = 0U;
    u32 cluster_idx = 0U;

    DWORD offset = 0U;
    while (offset < len) {
        const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX* entry =
            (const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*)(stack_buf + offset);
        if (entry->Size == 0U || offset + entry->Size > len) {
            break;
        }
        if (entry->Relationship == RelationProcessorCore) {
            u8 eff = entry->Processor.EfficiencyClass;
            for (WORD g = 0; g < entry->Processor.GroupCount; ++g) {
                const GROUP_AFFINITY* gm = &entry->Processor.GroupMask[g];
                u32 base = (u32)gm->Group * 64U;
                u64 bits = (u64)gm->Mask;
                while (bits != 0ULL && raw_count < CPU_TOPOLOGY_MAX_CORES) {
                    u32 bit = 0U;
                    u64 tmp = bits;
                    while ((tmp & 1ULL) == 0ULL) {
                        tmp >>= 1;
                        bit++;
                    }
                    bits &= (bits - 1ULL);
                    u32 cpu_id = base + bit;
                    if (cpu_id >= CPU_TOPOLOGY_MAX_CORES) {
                        continue;
                    }
                    CPU_CORE_INFO* info = &raw[raw_count++];
                    info->cpu_id = (u16)cpu_id;
                    info->cluster_id = (u16)(cluster_idx & 0xFFFFU);
                    info->efficiency_class = eff;
                    info->online = true;
                }
            }
            cluster_idx++;
        }
        offset += entry->Size;
    }

    if (raw_count == 0U) {
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        populate_uniform_fallback(si.dwNumberOfProcessors > 0 ? (u32)si.dwNumberOfProcessors : 1U, out_topology);
        return;
    }

    cpu_topology_classify_from_table(raw, raw_count, out_topology);
    out_topology->detected_from_hw = true;
}

b8 cpu_topology_set_current_thread_affinity(const CPU_AFFINITY_MASK* mask) {
#if defined(CPU_TOPO_NO_THREADS)
    (void)mask;
    return false;
#else
    if (!mask || mask->bits[0] == 0ULL) {
        return false;
    }
    return SetThreadAffinityMask(GetCurrentThread(), (DWORD_PTR)mask->bits[0]) != 0;
#endif
}

void cpu_topology_set_current_thread_qos(E_CPU_CORE_CLASS target_class) {
#if defined(CPU_TOPO_NO_THREADS)
    (void)target_class;
#else
    if (target_class == CPU_CORE_CLASS_EFFICIENCY) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    }
#endif
}

#elif defined(YPLATFORM_APPLE)

void cpu_topology_detect(CPU_TOPOLOGY* out_topology) {
    if (!out_topology) {
        return;
    }
    yzero_memory(out_topology, sizeof(*out_topology));

    i32 nperf = 0;
    size_t sz = sizeof(nperf);
    if (sysctlbyname("hw.nperflevels", &nperf, &sz, 0, 0) == 0 && nperf >= 2) {
        i32 p_count = 0;
        i32 e_count = 0;
        sz = sizeof(p_count);
        int ok_p = sysctlbyname("hw.perflevel0.logicalcpu", &p_count, &sz, 0, 0);
        sz = sizeof(e_count);
        int ok_e = sysctlbyname("hw.perflevel1.logicalcpu", &e_count, &sz, 0, 0);
        if (ok_p == 0 && ok_e == 0 && p_count > 0 && e_count > 0) {
            CPU_CORE_INFO raw[CPU_TOPOLOGY_MAX_CORES];
            yzero_memory(raw, sizeof(raw));
            u32 idx = 0U;
            for (i32 i = 0; i < p_count && idx < CPU_TOPOLOGY_MAX_CORES; ++i, ++idx) {
                raw[idx].cpu_id = (u16)idx;
                raw[idx].cluster_id = 0U;
                raw[idx].core_class = CPU_CORE_CLASS_PERFORMANCE;
                raw[idx].online = true;
            }
            for (i32 i = 0; i < e_count && idx < CPU_TOPOLOGY_MAX_CORES; ++i, ++idx) {
                raw[idx].cpu_id = (u16)idx;
                raw[idx].cluster_id = 1U;
                raw[idx].core_class = CPU_CORE_CLASS_EFFICIENCY;
                raw[idx].online = true;
            }
            cpu_topology_classify_from_table(raw, idx, out_topology);
            // Darwin schedules P/E clusters via QoS classes, not bitmask affinity.
            cpu_affinity_mask_clear(&out_topology->p_core_mask);
            cpu_affinity_mask_clear(&out_topology->e_core_mask);
            out_topology->detected_from_hw = true;
            return;
        }
    }

    i32 n = platform_get_processor_count();
    populate_uniform_fallback(n > 0 ? (u32)n : 1U, out_topology);
}

b8 cpu_topology_set_current_thread_affinity(const CPU_AFFINITY_MASK* mask) {
    (void)mask;
    return false;
}

void cpu_topology_set_current_thread_qos(E_CPU_CORE_CLASS target_class) {
#if defined(CPU_TOPO_NO_THREADS)
    (void)target_class;
#else
    if (target_class == CPU_CORE_CLASS_PERFORMANCE) {
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0);
    } else if (target_class == CPU_CORE_CLASS_EFFICIENCY) {
        pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);
    }
#endif
}

#else

void cpu_topology_detect(CPU_TOPOLOGY* out_topology) {
    if (!out_topology) {
        return;
    }
#if defined(YPLATFORM_NONE)
    populate_uniform_fallback(1U, out_topology);
#else
    i32 n = platform_get_processor_count();
    populate_uniform_fallback(n > 0 ? (u32)n : 1U, out_topology);
#endif
}

b8 cpu_topology_set_current_thread_affinity(const CPU_AFFINITY_MASK* mask) {
    (void)mask;
    return false;
}

void cpu_topology_set_current_thread_qos(E_CPU_CORE_CLASS target_class) {
    (void)target_class;
}

#endif

// ============================================================================
// Process-Wide Cached Topology (zero heap allocations, race-free init)
// ============================================================================

static CPU_TOPOLOGY g_cpu_topology;
#if defined(CPU_TOPO_NO_THREADS)
static b8 g_cpu_topology_ready = false;
#else
static _Atomic u32 g_cpu_topology_state = 0U;  // 0 = uninit, 1 = initializing, 2 = ready
#endif

const CPU_TOPOLOGY* cpu_topology_get(void) {
#if defined(CPU_TOPO_NO_THREADS)
    if (!g_cpu_topology_ready) {
        cpu_topology_detect(&g_cpu_topology);
        g_cpu_topology_ready = true;
    }
    return &g_cpu_topology;
#else
    if (atomic_load_explicit(&g_cpu_topology_state, memory_order_acquire) == 2U) {
        return &g_cpu_topology;
    }
    u32 expected = 0U;
    if (atomic_compare_exchange_strong_explicit(
            &g_cpu_topology_state, &expected, 1U, memory_order_acq_rel, memory_order_acquire)) {
        cpu_topology_detect(&g_cpu_topology);
        atomic_store_explicit(&g_cpu_topology_state, 2U, memory_order_release);
        return &g_cpu_topology;
    }
    while (atomic_load_explicit(&g_cpu_topology_state, memory_order_acquire) != 2U) {
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
        __asm__ volatile("pause" ::: "memory");
#elif defined(__aarch64__) || defined(__arm__)
        __asm__ volatile("yield" ::: "memory");
#endif
    }
    return &g_cpu_topology;
#endif
}
