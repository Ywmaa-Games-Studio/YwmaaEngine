#include "vulkan_timing.h"

#include "vulkan_command_buffer.h"

#include <core/logger.h>
#include <core/ymemory.h>

static u32 slot_get(const VULKAN_CONTEXT* context) {
    return context->current_frame % VULKAN_MAX_FRAMES_IN_FLIGHT;
}

// Of an eye's pass, within the timestamps of a frame. The whole frame is timed once, as the first eye's.
static u32 pair_get(u32 eye, E_RHI_GPU_TIMING_SCOPE scope) {
    return eye * RHI_GPU_TIMING_SCOPE_COUNT + (u32)scope;
}

b8 vulkan_timing_create(VULKAN_CONTEXT* context) {
    context->timestamp_query_pool = 0;
    vulkan_timing_reset(context);
    yzero_memory(&context->last_gpu_timings, sizeof(context->last_gpu_timings));
    if (!context->device.supports_timestamps) {
        return false;
    }
    VkQueryPoolCreateInfo info = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    info.queryCount = VULKAN_MAX_FRAMES_IN_FLIGHT * VULKAN_TIMESTAMP_QUERIES_PER_FRAME;
    if (vkCreateQueryPool(context->device.logical_device, &info, context->allocator, &context->timestamp_query_pool) != VK_SUCCESS) {
        PRINT_WARNING("Failed to create Vulkan timestamp query pool; GPU timing disabled.");
        context->timestamp_query_pool = 0;
        return false;
    }
    return true;
}

void vulkan_timing_destroy(VULKAN_CONTEXT* context) {
    if (context->timestamp_query_pool) {
        vkDestroyQueryPool(context->device.logical_device, context->timestamp_query_pool, context->allocator);
        context->timestamp_query_pool = 0;
    }
}

void vulkan_timing_reset(VULKAN_CONTEXT* context) {
    yzero_memory(context->timestamp_started_mask, sizeof(context->timestamp_started_mask));
    yzero_memory(context->timestamp_written_mask, sizeof(context->timestamp_written_mask));
    context->timestamp_eye = 0;
}

void vulkan_timing_harvest(VULKAN_CONTEXT* context) {
    const u32 slot = slot_get(context);
    const u32 written = context->timestamp_written_mask[slot];
    context->timestamp_started_mask[slot] = 0;
    context->timestamp_written_mask[slot] = 0;
    if (!context->timestamp_query_pool || !written) {
        return;
    }

    // For each timestamp its value, and whether there is one.
    u64 results[VULKAN_TIMESTAMP_QUERIES_PER_FRAME * 2] = {0};
    VkResult result = vkGetQueryPoolResults(
        context->device.logical_device,
        context->timestamp_query_pool,
        slot * VULKAN_TIMESTAMP_QUERIES_PER_FRAME,
        VULKAN_TIMESTAMP_QUERIES_PER_FRAME,
        sizeof(results),
        results,
        sizeof(u64) * 2,
        VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
    if (result != VK_SUCCESS && result != VK_NOT_READY) {
        return;
    }

    const f64 ns_to_ms = (f64)context->device.properties.limits.timestampPeriod * 1e-6;
    f64 scope_ms[RHI_GPU_TIMING_SCOPE_COUNT] = {0};
    b8 has_frame = false;
    for (u32 pair = 0; pair < VULKAN_TIMESTAMP_QUERIES_PER_FRAME / 2; ++pair) {
        const u64* begin = &results[pair * 4];
        const u64* end = begin + 2;
        if ((written & (1u << pair)) && begin[1] && end[1] && end[0] >= begin[0]) {
            scope_ms[pair % RHI_GPU_TIMING_SCOPE_COUNT] += (f64)(end[0] - begin[0]) * ns_to_ms;
            has_frame |= pair == pair_get(0, RHI_GPU_TIMING_SCOPE_FRAME);
        }
    }
    if (has_frame) {
        context->last_gpu_timings = (RHI_GPU_FRAME_TIMINGS){
            .frame_ms = scope_ms[RHI_GPU_TIMING_SCOPE_FRAME],
            .shadow_ms = scope_ms[RHI_GPU_TIMING_SCOPE_SHADOW],
            .world_ms = scope_ms[RHI_GPU_TIMING_SCOPE_WORLD],
            .post_ms = scope_ms[RHI_GPU_TIMING_SCOPE_POST],
            .ui_ms = scope_ms[RHI_GPU_TIMING_SCOPE_UI],
            .valid = true};
    }
}

static VkCommandBuffer recording_commands_get(VULKAN_CONTEXT* context) {
    if (!context->timestamp_query_pool) {
        return 0;
    }
    const VULKAN_COMMAND_BUFFER* commands = vulkan_command_buffer_current(context);
    return commands && commands->state == COMMAND_BUFFER_STATE_RECORDING ? commands->handle : 0;
}

static void pair_begin(VULKAN_CONTEXT* context, VkCommandBuffer commands, u32 pair) {
    const u32 slot = slot_get(context);
    vkCmdWriteTimestamp(commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, context->timestamp_query_pool, slot * VULKAN_TIMESTAMP_QUERIES_PER_FRAME + pair * 2);
    context->timestamp_started_mask[slot] |= 1u << pair;
}

static void pair_end(VULKAN_CONTEXT* context, VkCommandBuffer commands, u32 pair) {
    const u32 slot = slot_get(context);
    if (!(context->timestamp_started_mask[slot] & (1u << pair))) {
        return;
    }
    vkCmdWriteTimestamp(commands, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, context->timestamp_query_pool, slot * VULKAN_TIMESTAMP_QUERIES_PER_FRAME + pair * 2 + 1);
    context->timestamp_written_mask[slot] |= 1u << pair;
}

void vulkan_timing_frame_begin(VULKAN_CONTEXT* context) {
    context->timestamp_eye = 0;
    VkCommandBuffer commands = recording_commands_get(context);
    if (commands) {
        vkCmdResetQueryPool(commands, context->timestamp_query_pool, slot_get(context) * VULKAN_TIMESTAMP_QUERIES_PER_FRAME, VULKAN_TIMESTAMP_QUERIES_PER_FRAME);
        pair_begin(context, commands, pair_get(0, RHI_GPU_TIMING_SCOPE_FRAME));
    }
}

void vulkan_timing_frame_end(VULKAN_CONTEXT* context) {
    VkCommandBuffer commands = recording_commands_get(context);
    if (commands) {
        pair_end(context, commands, pair_get(0, RHI_GPU_TIMING_SCOPE_FRAME));
    }
}

void vulkan_timing_eye_set(VULKAN_CONTEXT* context, u32 eye) {
    context->timestamp_eye = eye < VULKAN_TIMESTAMP_MAX_EYES ? eye : 0;
}

void vulkan_timing_scope_begin(VULKAN_CONTEXT* context, E_RHI_GPU_TIMING_SCOPE scope) {
    VkCommandBuffer commands = recording_commands_get(context);
    if (commands && scope > RHI_GPU_TIMING_SCOPE_FRAME && scope < RHI_GPU_TIMING_SCOPE_COUNT) {
        pair_begin(context, commands, pair_get(context->timestamp_eye, scope));
    }
}

void vulkan_timing_scope_end(VULKAN_CONTEXT* context, E_RHI_GPU_TIMING_SCOPE scope) {
    VkCommandBuffer commands = recording_commands_get(context);
    if (commands && scope > RHI_GPU_TIMING_SCOPE_FRAME && scope < RHI_GPU_TIMING_SCOPE_COUNT) {
        pair_end(context, commands, pair_get(context->timestamp_eye, scope));
    }
}
