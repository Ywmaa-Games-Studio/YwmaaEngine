#include "game_commands.h"
#include "game_state.h"

#include <application_types.h>
#include <core/console.h>
#include <core/event.h>
#include <core/logger.h>
#include <core/ymemory.h>
#include <core/ystring.h>
#include <math/ymath.h>
#include <renderer/camera.h>
#include <renderer/renderer_frontend.h>

#include <stdint.h>
#include <stdlib.h>

static TESTBED_GAME_STATE* g_cmd_game_state;

void game_command_exit(CONSOLE_COMMAND_CONTEXT context) {
    (void)context;
    PRINT_DEBUG("game exit called!");
    event_fire(EVENT_CODE_APPLICATION_QUIT, 0, (EVENT_CONTEXT){0});
}

void game_command_perf(CONSOLE_COMMAND_CONTEXT context) {
    (void)context;
    renderer_frame_stats_log();
}

static void game_command_mem_check(CONSOLE_COMMAND_CONTEXT context) {
    (void)context;
    if (ymemory_check()) {
        PRINT_INFO("[MEMORY] Heap check: OK.");
    } else {
        PRINT_ERROR("[MEMORY] Heap check: CORRUPTION DETECTED (see above).");
    }
}

static void game_command_mem_leaks(CONSOLE_COMMAND_CONTEXT context) {
    (void)context;
    YMEMORY_LEAK_SUMMARY summary;
    YMEMORY_LEAK_ENTRY entries[32];
    u32 count = ymemory_collect_leaks(&summary, entries, 32);
    PRINT_INFO("[MEMORY] Live allocations: %llu (%llu bytes).",
               (unsigned long long)summary.leak_count, (unsigned long long)summary.leak_bytes);
    for (u32 i = 0; i < MEMORY_TAG_MAX_TAGS; ++i) {
        if (!summary.tag_bytes[i] && !summary.tag_counts[i]) continue;
        PRINT_INFO("[MEMORY]   tag %-11s: %u alloc(s), %llu bytes",
                   ymemory_tag_name((E_MEMORY_TAG)i), summary.tag_counts[i],
                   (unsigned long long)summary.tag_bytes[i]);
    }
    for (u32 i = 0; i < count; ++i) {
        PRINT_INFO("[MEMORY]   #%u: %p (%llu bytes, %s) at %s:%u",
                   i + 1U, entries[i].block, (unsigned long long)entries[i].size,
                   ymemory_tag_name((E_MEMORY_TAG)entries[i].tag),
                   entries[i].file ? entries[i].file : "<unknown>", entries[i].line);
    }
    if (summary.leak_count > count && count > 0) {
        PRINT_INFO("[MEMORY]   ... and %llu more live allocation(s) omitted.",
                   (unsigned long long)(summary.leak_count - count));
    }
}

static b8 parse_memory_tag(const char* text, E_MEMORY_TAG* out_tag) {
    if (!text || !text[0]) return false;
    for (u32 i = 0; i < MEMORY_TAG_MAX_TAGS; ++i) {
        if (strings_equali(text, ymemory_tag_name((E_MEMORY_TAG)i))) {
            *out_tag = (E_MEMORY_TAG)i;
            return true;
        }
    }
    char* end = 0;
    unsigned long idx = strtoul(text, &end, 10);
    if (end != text && *end == 0 && idx < MEMORY_TAG_MAX_TAGS) {
        *out_tag = (E_MEMORY_TAG)idx;
        return true;
    }
    return false;
}

static b8 parse_byte_size(const char* text, u64* out_bytes) {
    if (!text || !text[0]) return false;
    char* end = 0;
    unsigned long long val = strtoull(text, &end, 10);
    if (end == text) return false;
    u64 mult = 1ULL;
    if (*end == 'k' || *end == 'K') mult = KIBIBYTES(1);
    else if (*end == 'm' || *end == 'M') mult = MEBIBYTES(1);
    else if (*end == 'g' || *end == 'G') mult = GIBIBYTES(1);
    else if (*end == 'b' || *end == 'B' || *end == 0) mult = 1ULL;
    else return false;
    if (val > UINT64_MAX / mult) return false;
    *out_bytes = (u64)val * mult;
    return true;
}

static void game_command_mem_budget(CONSOLE_COMMAND_CONTEXT context) {
    E_MEMORY_TAG tag = MEMORY_TAG_UNKNOWN;
    u64 bytes = 0;
    if (!parse_memory_tag(context.arguments[0].value, &tag)) {
        PRINT_ERROR("[MEMORY] Unknown tag '%s'.", context.arguments[0].value);
        return;
    }
    if (!parse_byte_size(context.arguments[1].value, &bytes)) {
        PRINT_ERROR("[MEMORY] Invalid byte size '%s' (use e.g. 0, 512K, 16M, 1G).", context.arguments[1].value);
        return;
    }
    ymemory_set_tag_budget(tag, bytes);
    if (bytes == 0) {
        PRINT_INFO("[MEMORY] Budget for %s cleared (unlimited).", ymemory_tag_name(tag));
    } else {
        PRINT_INFO("[MEMORY] Budget for %s set to %llu bytes.", ymemory_tag_name(tag), (unsigned long long)bytes);
    }
}

static void game_command_mem_overlay(CONSOLE_COMMAND_CONTEXT context) {
    (void)context;
    if (!g_cmd_game_state) return;
    g_cmd_game_state->memory_overlay.open = !g_cmd_game_state->memory_overlay.open;
}

static void game_command_profiler(CONSOLE_COMMAND_CONTEXT context) {
    (void)context;
    if (!g_cmd_game_state) return;
    g_cmd_game_state->profiler_overlay.open = !g_cmd_game_state->profiler_overlay.open;
}

static void game_command_physics_demo(CONSOLE_COMMAND_CONTEXT context) {
    (void)context;
    if (!g_cmd_game_state) return;
    PHYSICS_DEMO* demo = &g_cmd_game_state->physics_demo;
    if (physics_demo_is_running(demo)) {
        physics_demo_stop(demo);
        return;
    }
    // In front of the camera, a little below.
    Camera* camera = g_cmd_game_state->world_camera;
    Vector3 center = Vector3_add(camera_position_get(camera), Vector3_multiply_scalar(camera_forward(camera), 55.0f));
    center.y -= 10.0f;
    if (!physics_demo_start(demo, center, true)) PRINT_ERROR("The physics demo needs a build with physics.");
}

void game_setup_commands(APPLICATION* game_instance) {
    g_cmd_game_state = game_instance ? (TESTBED_GAME_STATE*)game_instance->state : 0;
    console_command_register("exit", 0, game_command_exit);
    console_command_register("quit", 0, game_command_exit);
    console_command_register("perf", 0, game_command_perf);
    console_command_register("mem_check", 0, game_command_mem_check);
    console_command_register("mem_leaks", 0, game_command_mem_leaks);
    console_command_register("mem_budget", 2, game_command_mem_budget);
    console_command_register("mem_overlay", 0, game_command_mem_overlay);
    console_command_register("profiler", 0, game_command_profiler);
    console_command_register("physics_demo", 0, game_command_physics_demo);
}

void game_remove_commands(APPLICATION* game_instance) {
    (void)game_instance;
    g_cmd_game_state = 0;
    console_command_unregister("exit");
    console_command_unregister("quit");
    console_command_unregister("perf");
    console_command_unregister("mem_check");
    console_command_unregister("mem_leaks");
    console_command_unregister("mem_budget");
    console_command_unregister("mem_overlay");
    console_command_unregister("profiler");
    console_command_unregister("physics_demo");
}
