#pragma once

#include "defines.h"
#include "core/frame_data.h"
#include "core/ythread.h"
#include "core/ythread_park.h"
#include "memory/linear_allocator.h"
#include "platform/cpu_topology.h"
#include "renderer/debug_lines.h"
#include "renderer/material_buffer.h"
#include "renderer/render_objects.h"
#include "renderer/renderer_frontend.h"
#include "renderer/renderer_types.inl"
#include "renderer/skinning.h"
#include "systems/light_system.h"
#include "ui/ui_host.h"

#if defined(YPLATFORM_NONE) && !defined(YMEMORY_NO_THREADS)
#define YMEMORY_NO_THREADS 1
#endif

#if defined(YMEMORY_NO_THREADS) || defined(YPLATFORM_NONE) || (defined(YPLATFORM_WEB) && !defined(YJOB_WEB_THREADS))
#define RENDER_EXTRACT_NO_THREADS 1
#else
#include <stdatomic.h>
#endif

/** @brief Requested Render Thread policy (--render-thread=auto|on|off). */
typedef enum E_RENDER_THREAD_MODE {
    RENDER_THREAD_MODE_AUTO = 0,
    RENDER_THREAD_MODE_ON = 1,
    RENDER_THREAD_MODE_OFF = 2
} E_RENDER_THREAD_MODE;

/** @brief Resolved execution mode for STAGE_RENDER_EXTRACT. */
typedef enum E_RENDER_EXTRACT_MODE {
    RENDER_EXTRACT_MODE_ZERO_LAG = 0,
    RENDER_EXTRACT_MODE_OVERLAPPED = 1
} E_RENDER_EXTRACT_MODE;

/** @brief State machine for each double-buffered snapshot slot. */
typedef enum E_RENDER_EXTRACT_SLOT_STATE {
    RENDER_EXTRACT_SLOT_FREE = 0,
    RENDER_EXTRACT_SLOT_QUEUED = 1,
    RENDER_EXTRACT_SLOT_EXECUTING = 2
} E_RENDER_EXTRACT_SLOT_STATE;

#define RENDER_EXTRACT_SLOT_COUNT 2u
#define RENDER_EXTRACT_ARENA_DEFAULT_SIZE KIBIBYTES(256)
#define RENDER_RETIRE_MAX_ENTRIES 256u
#define RENDER_RETIRE_PAYLOAD_SIZE 64u

typedef void (*PFN_render_retire_fn)(const void* payload, u32 payload_size);

typedef struct RENDER_RETIRE_ENTRY {
    u64 retire_after_frame;
    PFN_render_retire_fn fn;
    u32 payload_size;
    u8 payload[RENDER_RETIRE_PAYLOAD_SIZE];
} RENDER_RETIRE_ENTRY;

/** @brief Fixed zero-alloc frame-fenced deferred GPU resource retirement ring. */
typedef struct RENDER_RETIRE_QUEUE {
    RENDER_RETIRE_ENTRY entries[RENDER_RETIRE_MAX_ENTRIES];
    u32 head;
    u32 tail;
    u32 count;
} RENDER_RETIRE_QUEUE;

typedef struct RENDER_EXTRACT_LIGHT_SNAPSHOT {
    b8 has_dir_light;
    DIRECTIONAL_LIGHT_DATA dir_light;
    u32 point_light_count;
    POINT_LIGHT_DATA point_lights[MAX_POINT_LIGHTS];
} RENDER_EXTRACT_LIGHT_SNAPSHOT;

typedef struct RENDER_EXTRACT_DEBUG_LINES {
    u32 line_count;
    b8 needs_depth;
    DEBUG_LINE_VERTEX* vertices;
} RENDER_EXTRACT_DEBUG_LINES;

typedef struct RENDER_EXTRACT_SKINNING {
    SKIN_JOINT_ROWS* joints;
    u32 joint_count;
    u32 joint_capacity;
    SKIN_CHUNK* chunks;
    u32 chunk_count;
    u32 chunk_capacity;
    u64 batch;
    b8 has_data;
} RENDER_EXTRACT_SKINNING;

typedef struct RENDER_EXTRACT_MATERIAL_SNAPSHOT {
    RENDER_MATERIAL_BUFFER* buffer;
    u64 synced_revision;
    u64 shadow_revision;
    /** @brief Of material_system_revision_get(). */
    u64 revision;
    /** @brief For the shaders of materials. */
    f32 time;
    /** @brief Of material_system_has_animated_shadows(). */
    b8 has_animated_shadows;
    b8 valid;
} RENDER_EXTRACT_MATERIAL_SNAPSHOT;

typedef struct RENDER_EXTRACT_UI_LAYERS {
    UI_DRAW_LAYERS layers;
    UI_DRAW_DATA layer_data[UI_HOST_MAX_PLUGINS];
} RENDER_EXTRACT_UI_LAYERS;

/** @brief Double-buffered per-frame snapshot consumed by renderer_draw_frame. */
typedef struct RENDER_EXTRACT_FRAME {
    u64 frame_seq;
    FRAME_DATA frame_data;
    LINEAR_ALLOCATOR arena;
    RENDER_PACKET packet;
    RENDER_OBJECT_LIST world_objects;
    RENDERER_GRAPHICS_SETTINGS graphics_settings;
    RENDER_EXTRACT_LIGHT_SNAPSHOT lights;
    RENDER_EXTRACT_DEBUG_LINES debug_lines;
    RENDER_EXTRACT_SKINNING skinning;
    RENDER_EXTRACT_MATERIAL_SNAPSHOT materials;
    RENDER_EXTRACT_UI_LAYERS ui_layers;
    b8 has_world_camera;
    Matrice4 camera_view;
    Matrice4 camera_projection;
    b8 sync_after;
} RENDER_EXTRACT_FRAME;

typedef b8 (*PFN_render_extract_execute)(RENDER_EXTRACT_FRAME* frame, void* ctx);

typedef struct RENDER_EXTRACT_PIPELINE {
    b8 initialized;
    E_RENDER_EXTRACT_MODE mode;
    RENDER_EXTRACT_FRAME slots[RENDER_EXTRACT_SLOT_COUNT];
#if defined(RENDER_EXTRACT_NO_THREADS)
    u32 slot_state[RENDER_EXTRACT_SLOT_COUNT];
    u64 submitted_seq;
    u64 completed_seq;
    b8 stop_requested;
    b8 thread_running;
    b8 last_frame_ok;
    b8 needs_main_thread_sync;
#else
    _Atomic u32 slot_state[RENDER_EXTRACT_SLOT_COUNT];
    _Atomic u64 submitted_seq;
    _Atomic u64 completed_seq;
    _Atomic b8 stop_requested;
    _Atomic b8 thread_running;
    _Atomic b8 last_frame_ok;
    _Atomic b8 needs_main_thread_sync;
#endif
    u64 render_thread_id;
    YTHREAD thread;
    YTHREAD_PARK work_park;
    YTHREAD_PARK done_park;
    PFN_render_extract_execute execute_cb;
    void* execute_ctx;
    RENDER_RETIRE_QUEUE retire_queue;
} RENDER_EXTRACT_PIPELINE;

/** @brief Resolves requested mode against platform/build/XR/core constraints. */
YAPI E_RENDER_EXTRACT_MODE render_extract_resolve_mode(
    E_RENDER_THREAD_MODE requested,
    b8 is_xr,
    b8 is_web,
    i32 processor_count);

/**
 * @brief Resolves requested Render Thread mode using detected hybrid/big.LITTLE topology.
 * On heterogeneous CPUs, AUTO enables 1-frame overlap when p_core_count >= 3 (avoiding
 * contention on 2P+6E mobile SoCs like Mali-G610).
 */
YAPI E_RENDER_EXTRACT_MODE render_extract_resolve_mode_for_topology(
    E_RENDER_THREAD_MODE requested,
    b8 is_xr,
    b8 is_web,
    const CPU_TOPOLOGY* topology);

/** @brief Initializes double-buffered snapshot slots and spawns the Render Thread in OVERLAPPED mode. */
YAPI b8 render_extract_pipeline_init(
    RENDER_EXTRACT_PIPELINE* pipeline,
    E_RENDER_EXTRACT_MODE mode,
    PFN_render_extract_execute execute_cb,
    void* execute_ctx);

/** @brief Flushes pending work, joins the Render Thread, drains retire queue, and frees slot buffers. */
YAPI void render_extract_pipeline_shutdown(RENDER_EXTRACT_PIPELINE* pipeline);

/** @brief Acquires the next free snapshot slot (waits on done_park if both slots are busy) and resets its arena. */
YAPI RENDER_EXTRACT_FRAME* render_extract_pipeline_begin_slot(RENDER_EXTRACT_PIPELINE* pipeline);

/** @brief Deep-copies a RENDER_PACKET (and optional UI layers / object list) into frame's slot buffers. */
YAPI b8 render_extract_frame_copy_packet(RENDER_EXTRACT_FRAME* frame, const RENDER_PACKET* src_packet);

/** @brief Deep-copies a RENDER_OBJECT_LIST incrementally into dst using MEMORY_TAG_ENGINE storage. */
YAPI b8 render_extract_copy_object_list(RENDER_OBJECT_LIST* dst, const RENDER_OBJECT_LIST* src);

/** @brief Copies UI draw layers into frame->ui_layers using frame->arena. */
YAPI b8 render_extract_copy_ui_layers(RENDER_EXTRACT_FRAME* frame, const UI_DRAW_LAYERS* src_layers);

/** @brief Copies debug line vertices into frame->debug_lines using frame->arena. */
YAPI b8 render_extract_copy_debug_lines(RENDER_EXTRACT_FRAME* frame, u32 line_count, b8 needs_depth, const DEBUG_LINE_VERTEX* vertices);

/** @brief Copies skinning arrays into dst using reusable MEMORY_TAG_ENGINE storage. */
YAPI b8 render_extract_copy_skinning(
    RENDER_EXTRACT_SKINNING* dst,
    const SKIN_JOINT_ROWS* joints,
    u32 joint_count,
    const SKIN_CHUNK* chunks,
    u32 chunk_count,
    u64 batch);

/** @brief Incrementally copies dirty 16-byte units from src into dst->buffer (0 bytes in steady state). */
YAPI b8 render_extract_copy_materials(RENDER_EXTRACT_MATERIAL_SNAPSHOT* dst, const RENDER_MATERIAL_BUFFER* src, u64 shadow_revision);

/** @brief Submits the frame populated by begin_slot() to the Render Thread (or inline in ZERO_LAG mode). */
YAPI b8 render_extract_pipeline_submit(RENDER_EXTRACT_PIPELINE* pipeline, RENDER_EXTRACT_FRAME* frame, b8 run_inline);

/** @brief Blocks until all submitted frames finish on the Render Thread, then drains ready retired entries. */
YAPI void render_extract_pipeline_flush(RENDER_EXTRACT_PIPELINE* pipeline);

/** @brief Returns true if the calling thread is the Render Thread for this pipeline. */
YAPI b8 render_extract_pipeline_is_render_thread(const RENDER_EXTRACT_PIPELINE* pipeline);

/** @brief Returns true if the last RT frame returned ok. */
YAPI b8 render_extract_pipeline_last_ok(const RENDER_EXTRACT_PIPELINE* pipeline);

/** @brief Returns true and clears the flag if the Render Thread requested a synchronous Main-Thread frame. */
YAPI b8 render_extract_pipeline_take_main_sync(RENDER_EXTRACT_PIPELINE* pipeline);

/** @brief Marks that the next frame must execute synchronously on the Main Thread (e.g. swapchain recreate). */
YAPI void render_extract_pipeline_request_main_sync(RENDER_EXTRACT_PIPELINE* pipeline);

/** @brief Enqueues a frame-fenced deferred GPU resource retirement callback (auto-flushes if full). */
YAPI b8 render_retire_enqueue(
    RENDER_EXTRACT_PIPELINE* pipeline,
    u64 retire_after_frame,
    PFN_render_retire_fn fn,
    const void* payload,
    u32 payload_size);

/** @brief Executes deferred retirement callbacks whose retire_after_frame <= completed_frame (or all if force_all). */
YAPI u32 render_retire_drain(RENDER_RETIRE_QUEUE* queue, u64 completed_frame, b8 force_all);

/** @brief Returns the snapshot currently executing on the calling thread, or 0 outside draw execution. */
YAPI const RENDER_EXTRACT_FRAME* render_extract_active_get(void);

/** @brief Returns true if the calling thread is currently executing inside the Render Thread worker. */
YAPI b8 render_extract_is_render_thread(void);

/** @brief Returns the currently active pipeline's submitted_seq (0 if uninitialized). */
YAPI u64 render_extract_pipeline_submitted_seq(const RENDER_EXTRACT_PIPELINE* pipeline);

/** @brief Returns the currently active pipeline's completed_seq (0 if uninitialized). */
YAPI u64 render_extract_pipeline_completed_seq(const RENDER_EXTRACT_PIPELINE* pipeline);

/** @brief Returns the OS thread id of the active Render Thread (0 if not running). */
YAPI u64 render_extract_pipeline_thread_id(const RENDER_EXTRACT_PIPELINE* pipeline);
