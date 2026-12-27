# Systems

Code that says what it reads and writes, and runs on several cores.

```c
#include "core/plugin_schedule.h"
```

Systems that run on several cores, as in Bevy. Each one is added to a stage of the frame, and says which components it reads and writes. Two systems of a stage run at the same time if neither writes what the other one uses. Otherwise they run one after the other, always in the same order.

- `reads` and `writes`: components.
- `resource_reads` and `resource_writes`: anything else that systems share, by a name ([`yname_hash`](names.md#yname_hash)).
- `before` and `after`: other systems by their names, where the order matters.
- `PLUGIN_SCHEDULE_FLAG_MAIN_THREAD_ONLY`: for what only the main thread can do. `PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD`: alone.
- `owner_tag`: to remove everything that belongs together at once.

Entities that systems add or remove, and tags with `COMP_FLAG_SPARSE_TAG` that they change, are there from the next stage on. Running the systems allocates no memory once the first frames are over.

### PLUGIN_SCHEDULE_MAX_ACCESS

```c
#define PLUGIN_SCHEDULE_MAX_ACCESS 16U
```

Maximum component or resource access entries per direction (reads / writes) on one system.

### PLUGIN_SCHEDULE_MAX_ORDER_TAGS

```c
#define PLUGIN_SCHEDULE_MAX_ORDER_TAGS 8U
```

Maximum explicit before / after ordering tags per direction on one system.

### E_PLUGIN_SCHEDULE_STAGE

```c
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
```

Declarative engine frame schedule stages executed in order.

### E_PLUGIN_SCHEDULE_FLAGS

```c
typedef enum E_PLUGIN_SCHEDULE_FLAGS {
    PLUGIN_SCHEDULE_FLAG_NONE = 0U,
    // Must execute on the caller (main) thread (e.g., OS windowing, input polling).
    PLUGIN_SCHEDULE_FLAG_MAIN_THREAD_ONLY = 0x1U,
    // Requires exclusive access to the entire YWORLD (conflicts with every other system in the stage).
    PLUGIN_SCHEDULE_FLAG_EXCLUSIVE_WORLD = 0x2U,
} E_PLUGIN_SCHEDULE_FLAGS;
```

Behavioral flags for a scheduled system.

### PLUGIN_SCHEDULE_HANDLE

```c
typedef struct PLUGIN_SCHEDULE_HANDLE {
    u32 index;
    u32 generation;  // 0: invalid handle
} PLUGIN_SCHEDULE_HANDLE;
```

Generational handle referencing a registered system inside a `PLUGIN_SCHEDULE`.

### plugin_schedule_handle_is_valid

```c
b8 plugin_schedule_handle_is_valid(PLUGIN_SCHEDULE_HANDLE handle);
```

### PLUGIN_SCHEDULE_CONTEXT

```c
typedef struct PLUGIN_SCHEDULE_CONTEXT {
    YWORLD* world;
    f64 delta_time;
    u64 frame_index;
    u32 worker_index;
    E_PLUGIN_SCHEDULE_STAGE stage;
    void* frame_user_data;
} PLUGIN_SCHEDULE_CONTEXT;
```

Execution context passed to each scheduled system callback.

### PFN_PLUGIN_SCHEDULE_SYSTEM

```c
typedef void (*PFN_PLUGIN_SCHEDULE_SYSTEM)(const PLUGIN_SCHEDULE_CONTEXT* ctx, void* user_data);
```

Entry point for a scheduled system.

### PLUGIN_SCHEDULE_SYSTEM_DESC

```c
typedef struct PLUGIN_SCHEDULE_SYSTEM_DESC {
    const char* name;
    E_PLUGIN_SCHEDULE_STAGE stage;
    PFN_PLUGIN_SCHEDULE_SYSTEM fn;
    void* user_data;

    // Read-only YWORLD component accesses (0-terminated or full array).
    COMPONENT_ID reads[PLUGIN_SCHEDULE_MAX_ACCESS];
    // Mutable YWORLD component accesses (must not duplicate or overlap reads[]).
    COMPONENT_ID writes[PLUGIN_SCHEDULE_MAX_ACCESS];

    // Read-only named resource/service tokens (yname_hash).
    yname resource_reads[PLUGIN_SCHEDULE_MAX_ACCESS];
    // Mutable named resource/service tokens (must not duplicate or overlap resource_reads[]).
    yname resource_writes[PLUGIN_SCHEDULE_MAX_ACCESS];

    // Optional system names this system must execute before (unresolved targets ignored).
    const char* before[PLUGIN_SCHEDULE_MAX_ORDER_TAGS];
    // Optional system names this system must execute after (unresolved targets ignored).
    const char* after[PLUGIN_SCHEDULE_MAX_ORDER_TAGS];
    // Optional hashed system names this system must execute before.
    yname before_names[PLUGIN_SCHEDULE_MAX_ORDER_TAGS];
    // Optional hashed system names this system must execute after.
    yname after_names[PLUGIN_SCHEDULE_MAX_ORDER_TAGS];

    // Bitmask of E_PLUGIN_SCHEDULE_FLAGS.
    u32 flags;
    // Optional owner tag (matching job_system owner_tag) for bulk removal on plugin unload/reload.
    u32 owner_tag;
} PLUGIN_SCHEDULE_SYSTEM_DESC;
```

Declarative descriptor used to register a system into a stage.

### PLUGIN_SCHEDULE_STAGE_STATS

```c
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
```

Diagnostic snapshot of one stage's compiled parallel DAG.

### E_PLUGIN_SCHEDULE_VIOLATION_KIND

```c
typedef enum E_PLUGIN_SCHEDULE_VIOLATION_KIND {
    PSCHED_VIOLATION_COMPONENT = 0,
    PSCHED_VIOLATION_RESOURCE = 1,
} E_PLUGIN_SCHEDULE_VIOLATION_KIND;
```

### PLUGIN_SCHEDULE_VIOLATION

```c
typedef struct PLUGIN_SCHEDULE_VIOLATION {
    E_PLUGIN_SCHEDULE_VIOLATION_KIND kind;
    E_PLUGIN_SCHEDULE_STAGE stage;
    const char* system_name;
    COMPONENT_ID component;
    yname resource;
    b8 is_write;
} PLUGIN_SCHEDULE_VIOLATION;
```

### PFN_PLUGIN_SCHEDULE_VIOLATION

```c
typedef void (*PFN_PLUGIN_SCHEDULE_VIOLATION)(const PLUGIN_SCHEDULE_VIOLATION* violation, void* user_data);
```

Optional Debug callback invoked instead of asserting when an undeclared access is detected.

### plugin_schedule_stage_name

```c
const char* plugin_schedule_stage_name(E_PLUGIN_SCHEDULE_STAGE stage);
```

Returns a human-readable static string for a schedule stage.

### plugin_schedule_add

```c
PLUGIN_SCHEDULE_HANDLE plugin_schedule_add(PLUGIN_SCHEDULE* schedule, const PLUGIN_SCHEDULE_SYSTEM_DESC* desc);
```

Registers a system into its declared stage, marking only that stage dirty.

### plugin_schedule_remove

```c
b8 plugin_schedule_remove(PLUGIN_SCHEDULE* schedule, PLUGIN_SCHEDULE_HANDLE handle);
```

Removes a single registered system by handle. Marks only its stage dirty.

### plugin_schedule_remove_by_owner

```c
u32 plugin_schedule_remove_by_owner(PLUGIN_SCHEDULE* schedule, u32 owner_tag);
```

Removes all systems matching `owner_tag` (0 is ignored). Marks only affected stages dirty.

### plugin_schedule_stage_stats

```c
b8 plugin_schedule_stage_stats(const PLUGIN_SCHEDULE* schedule, E_PLUGIN_SCHEDULE_STAGE stage, PLUGIN_SCHEDULE_STAGE_STATS* out_stats);
```

Copies diagnostic stats for one stage. Returns false on invalid arguments.

### plugin_schedule_system_count

```c
u32 plugin_schedule_system_count(const PLUGIN_SCHEDULE* schedule);
```

Returns the total number of active registered systems across all stages.

### plugin_schedule_set_violation_handler

```c
void plugin_schedule_set_violation_handler(PLUGIN_SCHEDULE* schedule, PFN_PLUGIN_SCHEDULE_VIOLATION handler, void* user_data);
```

Installs or clears (NULL) a Debug access-violation handler (used by tests/diagnostics).

### plugin_schedule_check_component_read

```c
void plugin_schedule_check_component_read(COMPONENT_ID component);
```

Debug check that the currently executing scheduled system declared read access to `component`.

### plugin_schedule_check_component_write

```c
void plugin_schedule_check_component_write(COMPONENT_ID component);
```

Debug check that the currently executing scheduled system declared write access to `component`.

### plugin_schedule_check_resource_read

```c
void plugin_schedule_check_resource_read(yname resource);
```

Debug check that the currently executing scheduled system declared read access to `resource`.

### plugin_schedule_check_resource_write

```c
void plugin_schedule_check_resource_write(yname resource);
```

Debug check that the currently executing scheduled system declared write access to `resource`.
