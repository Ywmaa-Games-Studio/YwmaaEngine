#include "vulkan_shader_cache.h"

#include "core/engine.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "platform/platform.h"
#include "vulkan_utils.h"

// Many pipelines are made one after the other. They are kept together.
#define SAVE_AFTER_SECONDS 2.0

static b8 pipelines_create(VULKAN_CONTEXT* context, const void* bytes, u64 size) {
    const VkPipelineCacheCreateInfo info = {.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO, .initialDataSize = (size_t)size, .pInitialData = bytes};
    return vulkan_result_is_success(vkCreatePipelineCache(context->device.logical_device, &info, context->allocator, &context->shader_cache.pipelines));
}

void vulkan_shader_cache_create(VULKAN_CONTEXT* context) {
    VULKAN_SHADER_CACHE* cache = &context->shader_cache;
    yzero_memory(cache, sizeof(*cache));
    job_counter_init(&cache->saving);
    const VkPhysicalDeviceProperties* properties = &context->device.properties;
    cache->device = (SHADER_CACHE_DEVICE){.vendor = properties->vendorID, .device = properties->deviceID, .driver_version = properties->driverVersion};
    STATIC_ASSERT(sizeof(cache->device.cache_id) == VK_UUID_SIZE, "The ID of a pipeline cache has another size.");
    ycopy_memory(cache->device.cache_id, properties->pipelineCacheUUID, VK_UUID_SIZE);

    if (engine_shader_cache_clear_get()) shader_cache_clear();
    char path[SHADER_CACHE_PATH_MAX];
    shader_cache_device_path(&cache->device, path);
    u64 size = 0;
    void* bytes = shader_cache_read(path, shader_cache_device_key(&cache->device), &size);
    if (bytes && shader_cache_pipelines_fit(bytes, size, &cache->device) && pipelines_create(context, bytes, size)) {
        cache->loaded_size = size;
        cache->kept = content_hash_add(content_hash_start(), bytes, size);
    } else if (!pipelines_create(context, 0, 0)) {
        // Pipelines are made without it.
        cache->pipelines = VK_NULL_HANDLE;
    }
    yfree(bytes);
}

static void save(VULKAN_CONTEXT* context) {
    VULKAN_SHADER_CACHE* cache = &context->shader_cache;
    size_t size = 0;
    if (!cache->pipelines || vkGetPipelineCacheData(context->device.logical_device, cache->pipelines, &size, 0) != VK_SUCCESS || !size) return;
    void* bytes = yallocate(size, MEMORY_TAG_RENDERER);
    // More may have come meanwhile. Then this isn't all, and a later one has the rest.
    if (vkGetPipelineCacheData(context->device.logical_device, cache->pipelines, &size, bytes) == VK_SUCCESS) {
        const CONTENT_HASH now = content_hash_add(content_hash_start(), bytes, size);
        if (!content_hash_same(now, cache->kept)) {
            char path[SHADER_CACHE_PATH_MAX];
            shader_cache_device_path(&cache->device, path);
            if (shader_cache_write(path, shader_cache_device_key(&cache->device), bytes, size)) cache->kept = now;
        }
    }
    yfree(bytes);
}

typedef struct SAVE_JOB {
    VULKAN_CONTEXT* context;
    b8 has_new_spirv;
} SAVE_JOB;

static void save_job(void* user, u32 worker_index) {
    (void)worker_index;
    const SAVE_JOB* job = user;
    save(job->context);
    if (job->has_new_spirv) shader_cache_trim(SHADER_CACHE_FILES_MAX);
}

void vulkan_shader_cache_update(VULKAN_CONTEXT* context) {
    VULKAN_SHADER_CACHE* cache = &context->shader_cache;
    if (!cache->has_changed || platform_get_absolute_time() - cache->last_change < SAVE_AFTER_SECONDS || job_counter_value(&cache->saving) != 0) return;
    const SAVE_JOB job = {.context = context, .has_new_spirv = cache->has_new_spirv};
    cache->has_changed = false;
    cache->has_new_spirv = false;
    // All since the start of the program.
    PRINT_INFO("[PERF] shaders spirv(made=%u loaded=%u ms=%.1f) pipelines(made=%u ms=%.1f loaded_kib=%.1f)", cache->spirv_made, cache->spirv_loaded,
               cache->spirv_seconds * 1000.0, cache->pipelines_made, cache->pipeline_seconds * 1000.0, (f64)cache->loaded_size / 1024.0);
    job_dispatch_io_inline(save_job, &job, sizeof(job), &cache->saving, YJOB_OWNER_NONE);
}

void vulkan_shader_cache_pipeline_made(VULKAN_CONTEXT* context, f64 seconds) {
    VULKAN_SHADER_CACHE* cache = &context->shader_cache;
    cache->pipelines_made++;
    cache->pipeline_seconds += seconds;
    cache->last_change = platform_get_absolute_time();
    cache->has_changed = true;
}

void vulkan_shader_cache_destroy(VULKAN_CONTEXT* context) {
    VULKAN_SHADER_CACHE* cache = &context->shader_cache;
    job_counter_wait(&cache->saving);
    if (cache->has_changed) save(context);
    if (cache->pipelines) vkDestroyPipelineCache(context->device.logical_device, cache->pipelines, context->allocator);
    yzero_memory(cache, sizeof(*cache));
}
