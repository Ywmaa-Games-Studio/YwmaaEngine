#include "vulkan_upload.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "vulkan_command_buffer.h"
#include "vulkan_utils.h"

#define UPLOAD_MIN_CAPACITY (1024ull * 1024ull)
// Larger uploads only happen while loading. They use a temporary buffer, so their memory is not kept.
#define UPLOAD_MAX_BATCHED_SIZE (8ull * 1024ull * 1024ull)

static void staging_destroy(VULKAN_CONTEXT* context, VULKAN_UPLOAD_BATCH* batch) {
    if (batch->mapped) {
        vkUnmapMemory(context->device.logical_device, batch->memory);
        batch->mapped = 0;
    }
    if (batch->buffer) {
        vkDestroyBuffer(context->device.logical_device, batch->buffer, context->allocator);
        batch->buffer = 0;
    }
    if (batch->memory) {
        vkFreeMemory(context->device.logical_device, batch->memory, context->allocator);
        yfree_report(batch->memory_size, MEMORY_TAG_VULKAN);
        batch->memory = 0;
        batch->memory_size = 0;
    }
    batch->capacity = 0;
}

static b8 staging_create(VULKAN_CONTEXT* context, VULKAN_UPLOAD_BATCH* batch, u64 capacity) {
    VkDevice device = context->device.logical_device;
    VkBufferCreateInfo buffer_info = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer_info.size = capacity;
    buffer_info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(device, &buffer_info, context->allocator, &batch->buffer) != VK_SUCCESS) {
        batch->buffer = 0;
        return false;
    }

    VkMemoryRequirements requirements;
    vkGetBufferMemoryRequirements(device, batch->buffer, &requirements);
    i32 memory_index = context->find_memory_index(
        context, requirements.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkMemoryAllocateInfo allocate_info = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocate_info.allocationSize = requirements.size;
    allocate_info.memoryTypeIndex = (u32)memory_index;
    if (memory_index == -1 || vkAllocateMemory(device, &allocate_info, context->allocator, &batch->memory) != VK_SUCCESS) {
        batch->memory = 0;
        staging_destroy(context, batch);
        return false;
    }
    batch->memory_size = requirements.size;
    yallocate_report(batch->memory_size, MEMORY_TAG_VULKAN);

    void* mapped = 0;
    if (vkBindBufferMemory(device, batch->buffer, batch->memory, 0) != VK_SUCCESS ||
        vkMapMemory(device, batch->memory, 0, VK_WHOLE_SIZE, 0, &mapped) != VK_SUCCESS) {
        staging_destroy(context, batch);
        return false;
    }
    batch->mapped = mapped;
    batch->capacity = capacity;
    return true;
}

static void barrier_add(VULKAN_UPLOAD_BATCH* batch, VkPipelineStageFlags src_stage, VkAccessFlags src_access, VkPipelineStageFlags dst_stage, VkAccessFlags dst_access) {
    VkMemoryBarrier barrier = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    barrier.srcAccessMask = src_access;
    barrier.dstAccessMask = dst_access;
    vkCmdPipelineBarrier(batch->command_buffer.handle, src_stage, dst_stage, 0, 1, &barrier, 0, 0, 0, 0);
}

// Gets the current batch ready to take `size` more bytes.
static VULKAN_UPLOAD_BATCH* batch_begin(VULKAN_CONTEXT* context, u64 size) {
    VkDevice device = context->device.logical_device;
    VULKAN_UPLOAD_BATCH* batch = &context->uploads.batches[context->uploads.current];
    if (batch->recording) {
        if (batch->used + size <= batch->capacity) {
            return batch;
        }
        vulkan_uploads_submit(context);
        batch = &context->uploads.batches[context->uploads.current];
    }

    if (!batch->fence) {
        VkFenceCreateInfo fence_info = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (vkCreateFence(device, &fence_info, context->allocator, &batch->fence) != VK_SUCCESS) {
            batch->fence = 0;
            return 0;
        }
        vulkan_command_buffer_allocate(context, context->device.graphics_command_pool, true, &batch->command_buffer);
    }
    if (batch->submitted) {
        VK_CHECK(vkWaitForFences(device, 1, &batch->fence, true, UINT64_MAX));
        VK_CHECK(vkResetFences(device, 1, &batch->fence));
        batch->submitted = false;
    }
    if (batch->capacity < size) {
        u64 capacity = UPLOAD_MIN_CAPACITY;
        while (capacity < size) {
            capacity *= 2;
        }
        staging_destroy(context, batch);
        if (!staging_create(context, batch, capacity)) {
            PRINT_WARNING("Failed to create a Vulkan staging buffer for uploads.");
            return 0;
        }
    }

    batch->used = 0;
    batch->region_count = 0;
    batch->recording = true;
    vulkan_command_buffer_begin(&batch->command_buffer, true, false, false);
    // Draws of earlier frames may still read the old content, and skinning may still write it.
    barrier_add(batch, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    return batch;
}

// Copies in one batch can run in any order, so ones that write the same bytes need a barrier between them.
static void region_add(VULKAN_UPLOAD_BATCH* batch, VkBuffer dest, u64 start, u64 end) {
    b8 conflict = batch->region_count == VULKAN_UPLOAD_MAX_REGIONS;
    for (u32 i = 0; i < batch->region_count && !conflict; ++i) {
        const VULKAN_UPLOAD_REGION* region = &batch->regions[i];
        conflict = region->buffer == dest && start < region->end && region->start < end;
    }
    if (conflict) {
        barrier_add(batch, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        batch->region_count = 0;
    }
    batch->regions[batch->region_count++] = (VULKAN_UPLOAD_REGION){dest, start, end};
}

b8 vulkan_uploads_push(VULKAN_CONTEXT* context, VkBuffer dest, u64 dest_offset, u64 size, const void* data) {
    if (size > UPLOAD_MAX_BATCHED_SIZE) {
        return false;
    }
    VULKAN_UPLOAD_BATCH* batch = batch_begin(context, size);
    if (!batch) {
        return false;
    }

    ycopy_memory(batch->mapped + batch->used, data, size);
    region_add(batch, dest, dest_offset, dest_offset + size);
    VkBufferCopy region = {batch->used, dest_offset, size};
    vkCmdCopyBuffer(batch->command_buffer.handle, batch->buffer, dest, 1, &region);
    batch->used += (size + 15ull) & ~15ull;
    return true;
}

void vulkan_uploads_submit(VULKAN_CONTEXT* context) {
    VULKAN_UPLOAD_BATCH* batch = &context->uploads.batches[context->uploads.current];
    if (!batch->recording) {
        return;
    }
    barrier_add(
        batch,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_ACCESS_TRANSFER_WRITE_BIT,
        VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDEX_READ_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
    vulkan_command_buffer_end(&batch->command_buffer);

    VkSubmitInfo submit_info = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit_info.commandBufferCount = 1;
    submit_info.pCommandBuffers = &batch->command_buffer.handle;
    VkResult result = vkQueueSubmit(context->device.graphics_queue, 1, &submit_info, batch->fence);
    batch->recording = false;
    batch->submitted = result == VK_SUCCESS;
    if (result != VK_SUCCESS) {
        PRINT_ERROR("Submitting uploads failed with result: %s", vulkan_result_string(result, true));
    }
    context->uploads.current = (context->uploads.current + 1) % VULKAN_UPLOAD_BATCH_COUNT;
}

void vulkan_uploads_shutdown(VULKAN_CONTEXT* context) {
    for (u32 i = 0; i < VULKAN_UPLOAD_BATCH_COUNT; ++i) {
        VULKAN_UPLOAD_BATCH* batch = &context->uploads.batches[i];
        staging_destroy(context, batch);
        if (batch->fence) {
            vkDestroyFence(context->device.logical_device, batch->fence, context->allocator);
            vulkan_command_buffer_free(context, context->device.graphics_command_pool, &batch->command_buffer);
        }
    }
    yzero_memory(&context->uploads, sizeof(context->uploads));
}
