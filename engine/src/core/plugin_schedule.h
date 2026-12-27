#pragma once
// Systems that run on several cores, as in Bevy. Each one is added to a stage of the frame, and says which components it
// reads and writes. Two systems of a stage run at the same time if neither writes what the other one uses. Otherwise they
// run one after the other, always in the same order.
//
// - `reads` and `writes`: components.
// - `resource_reads` and `resource_writes`: anything else that systems share, by a name (yname_hash).
// - `before` and `after`: other systems by their names, where the order matters.
// - PLUGIN_SCHEDULE_FLAG_MAIN_THREAD_ONLY: for what only the main thread can do. PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD: alone.
// - `owner_tag`: to remove everything that belongs together at once.
//
// Entities that systems add or remove, and tags with COMP_FLAG_SPARSE_TAG that they change, are there from the next stage
// on. Running the systems allocates no memory once the first frames are over.

#include "defines.h"
#include "core/yname.h"
#include "memory/allocator.h"
#include "scene/yworld.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Maximum component or resource access entries per direction (reads / writes) on one system. */
#define PLUGIN_SCHEDULE_MAX_ACCESS 16U

/** @brief Maximum explicit before / after ordering tags per direction on one system. */
#define PLUGIN_SCHEDULE_MAX_ORDER_TAGS 8U

/** @brief Maximum system name buffer length (including null terminator). */
#define PLUGIN_SCHEDULE_NAME_MAX 64U

#if defined(_DEBUG) || YMEMORY_DEBUG
#define YPSCHED_DEBUG_CHECKS 1
#else
#define YPSCHED_DEBUG_CHECKS 0
#endif

/** @brief Declarative engine frame schedule stages executed in order. */
typedef enum E_PLUGIN_SCHEDULE_STAGE {
    STAGE_INPUT = 0,
    STAGE_PRE_PHYSICS,
    STAGE_PHYSICS,
    STAGE_POST_PHYSICS,
    STAGE_TRANSFORM,
    STAGE_PRE_RENDER,
    STAGE_RENDER_EXTRACT,
    STAGE_COUNT
} E_PLUGIN_SCHEDULE_STAGE;

/** @brief Behavioral flags for a scheduled system. */
typedef enum E_PLUGIN_SCHEDULE_FLAGS {
    PLUGIN_SCHEDULE_FLAG_NONE = 0U,
    /** @brief Must execute on the caller (main) thread (e.g., OS windowing, input polling). */
    PLUGIN_SCHEDULE_FLAG_MAIN_THREAD_ONLY = 0x1U,
    /** @brief Requires exclusive access to the entire YWORLD (conflicts with every other system in the stage). */
    PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD = 0x2U,
} E_PLUGIN_SCHEDULE_FLAGS;

typedef struct PLUGIN_SCHEDULE PLUGIN_SCHEDULE;

/** @brief Generational handle referencing a registered system inside a PLUGIN_SCHEDULE. */
typedef struct PLUGIN_SCHEDULE_HANDLE {
    u32 index;
    u32 generation;  // 0: invalid handle
} PLUGIN_SCHEDULE_HANDLE;

#define PLUGIN_SCHEDULE_HANDLE_INVALID ((PLUGIN_SCHEDULE_HANDLE){0U, 0U})

static inline b8 plugin_schedule_handle_is_valid(PLUGIN_SCHEDULE_HANDLE handle) {
    return handle.generation != 0U;
}

/** @brief Schedule creation options. Zero-initialized is valid (default heap, multithreaded if available). */
typedef struct PLUGIN_SCHEDULE_CONFIG {
    ALLOCATOR allocator;
    b8 single_threaded;
} PLUGIN_SCHEDULE_CONFIG;

/** @brief Execution context passed to each scheduled system callback. */
typedef struct PLUGIN_SCHEDULE_CONTEXT {
    YWORLD* world;
    f64 delta_time;
    u64 frame_index;
    u32 worker_index;
    E_PLUGIN_SCHEDULE_STAGE stage;
    void* frame_user_data;
} PLUGIN_SCHEDULE_CONTEXT;

/** @brief Entry point for a scheduled system. */
typedef void (*PFN_PLUGIN_SCHEDULE_SYSTEM)(const PLUGIN_SCHEDULE_CONTEXT* ctx, void* user_data);

/** @brief Declarative descriptor used to register a system into a stage. */
typedef struct PLUGIN_SCHEDULE_SYSTEM_DESC {
    const char* name;
    E_PLUGIN_SCHEDULE_STAGE stage;
    PFN_PLUGIN_SCHEDULE_SYSTEM fn;
    void* user_data;

    /** @brief Read-only YWORLD component accesses (0-terminated or full array). */
    COMPONENT_ID reads[PLUGIN_SCHEDULE_MAX_ACCESS];
    /** @brief Mutable YWORLD component accesses (must not duplicate or overlap reads[]). */
    COMPONENT_ID writes[PLUGIN_SCHEDULE_MAX_ACCESS];

    /** @brief Read-only named resource/service tokens (yname_hash). */
    yname resource_reads[PLUGIN_SCHEDULE_MAX_ACCESS];
    /** @brief Mutable named resource/service tokens (must not duplicate or overlap resource_reads[]). */
    yname resource_writes[PLUGIN_SCHEDULE_MAX_ACCESS];

    /** @brief Optional system names this system must execute before (unresolved targets ignored). */
    const char* before[PLUGIN_SCHEDULE_MAX_ORDER_TAGS];
    /** @brief Optional system names this system must execute after (unresolved targets ignored). */
    const char* after[PLUGIN_SCHEDULE_MAX_ORDER_TAGS];
    /** @brief Optional hashed system names this system must execute before. */
    yname before_names[PLUGIN_SCHEDULE_MAX_ORDER_TAGS];
    /** @brief Optional hashed system names this system must execute after. */
    yname after_names[PLUGIN_SCHEDULE_MAX_ORDER_TAGS];

    /** @brief Bitmask of E_PLUGIN_SCHEDULE_FLAGS. */
    u32 flags;
    /** @brief Optional owner tag (matching job_system owner_tag) for bulk removal on plugin unload/reload. */
    u32 owner_tag;
} PLUGIN_SCHEDULE_SYSTEM_DESC;

/** @brief Per-stage / per-frame runtime invocation parameters. */
typedef struct PLUGIN_SCHEDULE_RUN_PARAMS {
    YWORLD* world;
    f64 delta_time;
    u64 frame_index;
    void* frame_user_data;
} PLUGIN_SCHEDULE_RUN_PARAMS;

/** @brief Diagnostic snapshot of one stage's compiled parallel DAG. */
typedef struct PLUGIN_SCHEDULE_STAGE_STATS {
    u32 system_count;
    u32 edge_count;
    u32 wave_count;
    u32 max_parallelism;
    u32 main_thread_only_count;
    u32 build_generation;
    b8 has_worker_parallelism;
    b8 is_dirty;
    b8 is_built;
} PLUGIN_SCHEDULE_STAGE_STATS;

typedef enum E_PLUGIN_SCHEDULE_VIOLATION_KIND {
    PSCHED_VIOLATION_COMPONENT = 0,
    PSCHED_VIOLATION_RESOURCE = 1,
} E_PLUGIN_SCHEDULE_VIOLATION_KIND;

typedef struct PLUGIN_SCHEDULE_VIOLATION {
    E_PLUGIN_SCHEDULE_VIOLATION_KIND kind;
    E_PLUGIN_SCHEDULE_STAGE stage;
    const char* system_name;
    COMPONENT_ID component;
    yname resource;
    b8 is_write;
} PLUGIN_SCHEDULE_VIOLATION;

/** @brief Optional Debug callback invoked instead of asserting when an undeclared access is detected. */
typedef void (*PFN_PLUGIN_SCHEDULE_VIOLATION)(const PLUGIN_SCHEDULE_VIOLATION* violation, void* user_data);

/** @brief Returns a human-readable static string for a schedule stage. */
YAPI const char* plugin_schedule_stage_name(E_PLUGIN_SCHEDULE_STAGE stage);

/** @brief Creates a new standalone parallel frame schedule. Returns 0 on failure. */
YAPI PLUGIN_SCHEDULE* plugin_schedule_create(const PLUGIN_SCHEDULE_CONFIG* config);

/** @brief Destroys a schedule and releases all owned memory. Safe with NULL. */
YAPI void plugin_schedule_destroy(PLUGIN_SCHEDULE* schedule);

/** @brief Registers a system into its declared stage, marking only that stage dirty. */
YAPI PLUGIN_SCHEDULE_HANDLE plugin_schedule_add(PLUGIN_SCHEDULE* schedule, const PLUGIN_SCHEDULE_SYSTEM_DESC* desc);

/** @brief Removes a single registered system by handle. Marks only its stage dirty. */
YAPI b8 plugin_schedule_remove(PLUGIN_SCHEDULE* schedule, PLUGIN_SCHEDULE_HANDLE handle);

/** @brief Removes all systems matching `owner_tag` (0 is ignored). Marks only affected stages dirty. */
YAPI u32 plugin_schedule_remove_by_owner(PLUGIN_SCHEDULE* schedule, u32 owner_tag);

/** @brief Rebuilds all dirty stages into conflict-free parallel DAGs. Returns false if any stage fails (e.g., cycle). */
YAPI b8 plugin_schedule_build(PLUGIN_SCHEDULE* schedule);

/** @brief Rebuilds a single stage if dirty (no-op if clean). Returns false on cycle or invalid ordering. */
YAPI b8 plugin_schedule_stage_build(PLUGIN_SCHEDULE* schedule, E_PLUGIN_SCHEDULE_STAGE stage);

/** @brief Executes one stage (auto-building if dirty) and deterministically merges/flushes YWORLD commands at the barrier. */
YAPI b8 plugin_schedule_run_stage(PLUGIN_SCHEDULE* schedule, E_PLUGIN_SCHEDULE_STAGE stage, const PLUGIN_SCHEDULE_RUN_PARAMS* params);

/** @brief Executes all stages from STAGE_INPUT through STAGE_RENDER_EXTRACT in order. */
YAPI b8 plugin_schedule_run_frame(PLUGIN_SCHEDULE* schedule, const PLUGIN_SCHEDULE_RUN_PARAMS* params);

/** @brief Copies diagnostic stats for one stage. Returns false on invalid arguments. */
YAPI b8 plugin_schedule_stage_stats(const PLUGIN_SCHEDULE* schedule, E_PLUGIN_SCHEDULE_STAGE stage, PLUGIN_SCHEDULE_STAGE_STATS* out_stats);

/** @brief Returns the total number of active registered systems across all stages. */
YAPI u32 plugin_schedule_system_count(const PLUGIN_SCHEDULE* schedule);

/** @brief Installs or clears (NULL) a Debug access-violation handler (used by tests/diagnostics). */
YAPI void plugin_schedule_set_violation_handler(PLUGIN_SCHEDULE* schedule, PFN_PLUGIN_SCHEDULE_VIOLATION handler, void* user_data);

/** @brief Debug check that the currently executing scheduled system declared read access to `component`. */
YAPI void plugin_schedule_check_component_read(COMPONENT_ID component);
/** @brief Debug check that the currently executing scheduled system declared write access to `component`. */
YAPI void plugin_schedule_check_component_write(COMPONENT_ID component);
/** @brief Debug check that the currently executing scheduled system declared read access to `resource`. */
YAPI void plugin_schedule_check_resource_read(yname resource);
/** @brief Debug check that the currently executing scheduled system declared write access to `resource`. */
YAPI void plugin_schedule_check_resource_write(yname resource);

#ifdef __cplusplus
}
#endif
