#include "vulkan_device.h"
#include "vulkan_xr.h"
#include "core/engine.h"
#include "platform/xr/platform_xr.h"
#include "core/logger.h"
#include "math/ymath.h"
#include "core/ystring.h"
#include "core/ymemory.h"
#include "data_structures/darray.h"

typedef struct VULKAN_PHYSICAL_DEVICE_REQUIREMENTS {
    b8 graphics;
    b8 present;
    b8 compute;
    b8 transfer;
    // darray
    const char** device_extension_names;
    b8 sampler_anisotropy;
    b8 discrete_gpu;
} VULKAN_PHYSICAL_DEVICE_REQUIREMENTS;

typedef struct VULKAN_PHYSICAL_DEVICE_QUEUE_FAMILY_INFO {
    i32 graphics_family_index;
    i32 present_family_index;
    i32 compute_family_index;
    i32 transfer_family_index;
} VULKAN_PHYSICAL_DEVICE_QUEUE_FAMILY_INFO;

void create_logical_device(VULKAN_CONTEXT* context);
void destroy_logical_device(VULKAN_CONTEXT* context);
static b8 select_physical_device(VULKAN_CONTEXT* context);
static b8 physical_device_meets_requirements(
    VkPhysicalDevice device,
    VkSurfaceKHR surface,
    const VkPhysicalDeviceProperties* properties,
    const VkPhysicalDeviceFeatures* features,
    const VULKAN_PHYSICAL_DEVICE_REQUIREMENTS* requirements,
    VULKAN_PHYSICAL_DEVICE_QUEUE_FAMILY_INFO* out_queue_family_info,
    VULKAN_SWAPCHAIN_SUPPORT_INFO* out_swapchain_support);

static void free_swapchain_support(VULKAN_SWAPCHAIN_SUPPORT_INFO* info) {
    if (!info) {
        return;
    }
    if (info->formats) {
        yfree(info->formats);
        info->formats = 0;
    }
    if (info->present_modes) {
        yfree(info->present_modes);
        info->present_modes = 0;
    }
    info->format_count = 0;
    info->present_mode_count = 0;
}

static u32 score_physical_device(VkPhysicalDeviceType type, E_RHI_GPU_PREFERENCE pref) {
    if (pref == RHI_GPU_PREFERENCE_LOW_POWER) {
        switch (type) {
            case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 1000u;
            case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:   return 500u;
            case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:    return 200u;
            case VK_PHYSICAL_DEVICE_TYPE_OTHER:          return 100u;
            case VK_PHYSICAL_DEVICE_TYPE_CPU:            return 10u;
            default:                                     return 0u;
        }
    }
    switch (type) {
        case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:   return 1000u;
        case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 500u;
        case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:    return 200u;
        case VK_PHYSICAL_DEVICE_TYPE_OTHER:          return 100u;
        case VK_PHYSICAL_DEVICE_TYPE_CPU:            return 10u;
        default:                                     return 0u;
    }
}

// With XR, the runtime decides the GPU (the one the headset is connected to), and there is no window surface.
static b8 select_xr_physical_device(VULKAN_CONTEXT* context) {
    VkPhysicalDevice physical_device = 0;
    if (!vulkan_xr_physical_device_get(context, &physical_device)) {
        return false;
    }

    VULKAN_DEVICE* device = &context->device;
    device->physical_device = physical_device;
    vkGetPhysicalDeviceProperties(physical_device, &device->properties);
    vkGetPhysicalDeviceFeatures(physical_device, &device->features);
    vkGetPhysicalDeviceMemoryProperties(physical_device, &device->memory);
    PRINT_INFO("Selected device for XR: '%s'.", device->properties.deviceName);

    device->supports_device_local_host_visible = false;
    for (u32 i = 0; i < device->memory.memoryTypeCount; ++i) {
        VkMemoryPropertyFlags flags = device->memory.memoryTypes[i].propertyFlags;
        if ((flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) && (flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
            device->supports_device_local_host_visible = true;
            break;
        }
    }

    // One graphics queue does everything; the XR compositor presents.
    u32 queue_family_count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physical_device, &queue_family_count, 0);
    VkQueueFamilyProperties queue_families[32];
    queue_family_count = YMIN(queue_family_count, 32u);
    vkGetPhysicalDeviceQueueFamilyProperties(physical_device, &queue_family_count, queue_families);
    device->graphics_queue_index = -1;
    for (u32 i = 0; i < queue_family_count; ++i) {
        if (queue_families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
            device->graphics_queue_index = i;
            break;
        }
    }
    if (device->graphics_queue_index == -1) {
        PRINT_ERROR("The XR device has no graphics queue.");
        return false;
    }
    device->present_queue_index = device->graphics_queue_index;
    device->transfer_queue_index = device->graphics_queue_index;
    device->supports_timestamps =
        (device->properties.limits.timestampPeriod > 0.0f &&
         queue_families[device->graphics_queue_index].timestampValidBits > 0);

    if (!device->features.samplerAnisotropy) {
        PRINT_ERROR("The XR device does not support samplerAnisotropy.");
        return false;
    }
    device->hardware_gpu_count = 1;
    return true;
}

b8 vulkan_device_create(VULKAN_CONTEXT* context) {
    if (vulkan_xr_enabled()) {
        if (!select_xr_physical_device(context)) {
            return false;
        }
    } else if (!select_physical_device(context)) {
        return false;
    }

    create_logical_device(context);

    return true;
}

void vulkan_device_destroy(VULKAN_CONTEXT* context) {
    destroy_logical_device(context);
}

void vulkan_device_query_swapchain_support(
    VkPhysicalDevice physical_device,
    VkSurfaceKHR surface,
    VULKAN_SWAPCHAIN_SUPPORT_INFO* out_support_info) {
    // Surface capabilities
    VK_CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(
        physical_device,
        surface,
        &out_support_info->capabilities));

    // Surface formats
    VK_CHECK(vkGetPhysicalDeviceSurfaceFormatsKHR(
        physical_device,
        surface,
        &out_support_info->format_count,
        0));

    if (out_support_info->format_count != 0) {
        if (!out_support_info->formats) {
            out_support_info->formats = yallocate(sizeof(VkSurfaceFormatKHR) * out_support_info->format_count, MEMORY_TAG_RENDERER);
        }
        VK_CHECK(vkGetPhysicalDeviceSurfaceFormatsKHR(
            physical_device,
            surface,
            &out_support_info->format_count,
            out_support_info->formats));
    }

    // Present modes
    VK_CHECK(vkGetPhysicalDeviceSurfacePresentModesKHR(
        physical_device,
        surface,
        &out_support_info->present_mode_count,
        0));
    if (out_support_info->present_mode_count != 0) {
        if (!out_support_info->present_modes) {
            out_support_info->present_modes = yallocate(sizeof(VkPresentModeKHR) * out_support_info->present_mode_count, MEMORY_TAG_RENDERER);
        }
        VK_CHECK(vkGetPhysicalDeviceSurfacePresentModesKHR(
            physical_device,
            surface,
            &out_support_info->present_mode_count,
            out_support_info->present_modes));
    }
}

b8 vulkan_device_detect_depth_format(VULKAN_DEVICE* device) {
    // Format candidates
    const u64 candidate_count = 3;
    VkFormat candidates[3] = {
        VK_FORMAT_D32_SFLOAT,
        VK_FORMAT_D32_SFLOAT_S8_UINT,
        VK_FORMAT_D24_UNORM_S8_UINT};

    u8 sizes[3] = {
        4,
        4,
        3};

    u32 flags = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT;
    for (u64 i = 0; i < candidate_count; ++i) {
        VkFormatProperties properties;
        vkGetPhysicalDeviceFormatProperties(device->physical_device, candidates[i], &properties);

        if ((properties.linearTilingFeatures & flags) == flags) {
            device->depth_format = candidates[i];
            device->depth_channel_count = sizes[i];
            return true;
        } else if ((properties.optimalTilingFeatures & flags) == flags) {
            device->depth_format = candidates[i];
            device->depth_channel_count = sizes[i];
            return true;
        }
    }

    return false;
}

static b8 select_physical_device(VULKAN_CONTEXT* context) {
    u32 physical_device_count = 0;
    VK_CHECK(vkEnumeratePhysicalDevices(context->instance, &physical_device_count, 0));
    if (physical_device_count == 0) {
        PRINT_ERROR("No devices which support Vulkan were found.");
        return false;
    }

    // Setup requirements
    VULKAN_PHYSICAL_DEVICE_REQUIREMENTS requirements = {0};
    requirements.graphics = true;
    requirements.present = true;
    requirements.transfer = true;
    requirements.sampler_anisotropy = true;
    // Scoring handles discrete vs integrated preference with graceful fallback when only one GPU exists.
    requirements.discrete_gpu = false;
    requirements.device_extension_names = darray_create(const char*);
    darray_push(requirements.device_extension_names, &VK_KHR_SWAPCHAIN_EXTENSION_NAME);

    E_RHI_GPU_PREFERENCE gpu_pref = engine_gpu_preference_get();
    PRINT_INFO("Selecting Vulkan physical device (preference: %s)...",
               gpu_pref == RHI_GPU_PREFERENCE_LOW_POWER ? "Low Power" : "High Performance");

    // Iterate physical devices to score eligible candidates.
    if (physical_device_count > 32) {
        physical_device_count = 32;
    }
    VkPhysicalDevice physical_devices[32];
    VK_CHECK(vkEnumeratePhysicalDevices(context->instance, &physical_device_count, physical_devices));

    b8 has_best = false;
    u32 best_score = 0;
    u32 hardware_gpu_count = 0;
    VkPhysicalDevice best_device = 0;
    VULKAN_PHYSICAL_DEVICE_QUEUE_FAMILY_INFO best_queue_info = {0};
    VULKAN_SWAPCHAIN_SUPPORT_INFO best_swapchain = {0};
    VkPhysicalDeviceProperties best_properties = {0};
    VkPhysicalDeviceFeatures best_features = {0};
    VkPhysicalDeviceMemoryProperties best_memory = {0};
    b8 best_supports_device_local_host_visible = false;

    for (u32 i = 0; i < physical_device_count; ++i) {
        VkPhysicalDeviceProperties properties;
        vkGetPhysicalDeviceProperties(physical_devices[i], &properties);

        VkPhysicalDeviceFeatures features;
        vkGetPhysicalDeviceFeatures(physical_devices[i], &features);

        VkPhysicalDeviceMemoryProperties memory;
        vkGetPhysicalDeviceMemoryProperties(physical_devices[i], &memory);

        PRINT_INFO("Evaluating device: '%s', index %u.", properties.deviceName, i);

        // Check if device supports local/host visible combo
        b8 supports_device_local_host_visible = false;
        for (u32 m = 0; m < memory.memoryTypeCount; ++m) {
            // Check each memory type to see if its bit is set to 1.
            if (
                ((memory.memoryTypes[m].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0) &&
                ((memory.memoryTypes[m].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) != 0)) {
                supports_device_local_host_visible = true;
                break;
            }
        }

        VULKAN_PHYSICAL_DEVICE_QUEUE_FAMILY_INFO queue_info = {0};
        VULKAN_SWAPCHAIN_SUPPORT_INFO candidate_swapchain = {0};
        b8 result = physical_device_meets_requirements(
            physical_devices[i],
            context->surface,
            &properties,
            &features,
            &requirements,
            &queue_info,
            &candidate_swapchain);

        if (result) {
            if (properties.deviceType != VK_PHYSICAL_DEVICE_TYPE_CPU) {
                hardware_gpu_count++;
            }
            u32 score = score_physical_device(properties.deviceType, gpu_pref);
            PRINT_INFO("Candidate device '%s' score=%u.", properties.deviceName, score);
            if (!has_best || score > best_score) {
                if (has_best) {
                    free_swapchain_support(&best_swapchain);
                }
                has_best = true;
                best_score = score;
                best_device = physical_devices[i];
                best_queue_info = queue_info;
                best_swapchain = candidate_swapchain;
                best_properties = properties;
                best_features = features;
                best_memory = memory;
                best_supports_device_local_host_visible = supports_device_local_host_visible;
            } else {
                free_swapchain_support(&candidate_swapchain);
            }
        } else {
            free_swapchain_support(&candidate_swapchain);
        }
    }

    if (has_best) {
        PRINT_INFO("Selected device: '%s' (preference: %s, score=%u, hw_gpus=%u).",
                   best_properties.deviceName,
                   gpu_pref == RHI_GPU_PREFERENCE_LOW_POWER ? "Low Power" : "High Performance",
                   best_score,
                   hardware_gpu_count);
        // GPU type, etc.
        switch (best_properties.deviceType) {
            default:
            case VK_PHYSICAL_DEVICE_TYPE_OTHER:
                PRINT_INFO("GPU type is Unknown.");
                break;
            case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
                PRINT_INFO("GPU type is Integrated.");
                break;
            case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
                PRINT_INFO("GPU type is Discrete.");
                break;
            case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
                PRINT_INFO("GPU type is Virtual.");
                break;
            case VK_PHYSICAL_DEVICE_TYPE_CPU:
                PRINT_INFO("GPU type is CPU.");
                break;
        }

        PRINT_INFO(
            "GPU Driver version: %d.%d.%d",
            VK_VERSION_MAJOR(best_properties.driverVersion),
            VK_VERSION_MINOR(best_properties.driverVersion),
            VK_VERSION_PATCH(best_properties.driverVersion));

        // Vulkan API version.
        PRINT_INFO(
            "Vulkan API version: %d.%d.%d",
            VK_VERSION_MAJOR(best_properties.apiVersion),
            VK_VERSION_MINOR(best_properties.apiVersion),
            VK_VERSION_PATCH(best_properties.apiVersion));

        // Memory information
        for (u32 j = 0; j < best_memory.memoryHeapCount; ++j) {
            f32 memory_size_gib = (((f32)best_memory.memoryHeaps[j].size) / 1024.0f / 1024.0f / 1024.0f);
            if (best_memory.memoryHeaps[j].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
                PRINT_INFO("Local GPU memory: %.2f GiB", memory_size_gib);
            } else {
                PRINT_INFO("Shared System memory: %.2f GiB", memory_size_gib);
            }
        }

        context->device.physical_device = best_device;
        context->device.graphics_queue_index = best_queue_info.graphics_family_index;
        context->device.present_queue_index = best_queue_info.present_family_index;
        context->device.transfer_queue_index = best_queue_info.transfer_family_index;
        // NOTE: set compute index here if needed.

        // Keep a copy of properties, features and memory info for later use.
        context->device.swapchain_support = best_swapchain;
        context->device.properties = best_properties;
        context->device.features = best_features;
        context->device.memory = best_memory;
        context->device.supports_device_local_host_visible = best_supports_device_local_host_visible;
        context->device.hardware_gpu_count = hardware_gpu_count;

        u32 best_qf_count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(best_device, &best_qf_count, 0);
        VkQueueFamilyProperties best_qf[32];
        best_qf_count = YMIN(best_qf_count, 32u);
        vkGetPhysicalDeviceQueueFamilyProperties(best_device, &best_qf_count, best_qf);
        context->device.supports_timestamps =
            (best_properties.limits.timestampPeriod > 0.0f &&
             best_queue_info.graphics_family_index >= 0 &&
             (u32)best_queue_info.graphics_family_index < best_qf_count &&
             best_qf[best_queue_info.graphics_family_index].timestampValidBits > 0);
    }

    // Clean up requirements.
    darray_destroy(requirements.device_extension_names);

    // Ensure a device was selected
    if (!context->device.physical_device) {
        PRINT_ERROR("No physical devices were found which meet the requirements.");
        return false;
    }

    PRINT_INFO("Physical device selected.");
    return true;
}

static b8 physical_device_meets_requirements(
    VkPhysicalDevice device,
    VkSurfaceKHR surface,
    const VkPhysicalDeviceProperties* properties,
    const VkPhysicalDeviceFeatures* features,
    const VULKAN_PHYSICAL_DEVICE_REQUIREMENTS* requirements,
    VULKAN_PHYSICAL_DEVICE_QUEUE_FAMILY_INFO* out_queue_info,
    VULKAN_SWAPCHAIN_SUPPORT_INFO* out_swapchain_support) {
    // Evaluate device properties to determine if it meets the needs of our applcation.
    out_queue_info->graphics_family_index = -1;
    out_queue_info->present_family_index = -1;
    out_queue_info->compute_family_index = -1;
    out_queue_info->transfer_family_index = -1;

    // Discrete GPU?
    if (requirements->discrete_gpu) {
        if (properties->deviceType != VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
            PRINT_INFO("Device is not a discrete GPU, and one is required. Skipping.");
            return false;
        }
    }

    u32 queue_family_count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(device, &queue_family_count, 0);
    VkQueueFamilyProperties queue_families[32];
    vkGetPhysicalDeviceQueueFamilyProperties(device, &queue_family_count, queue_families);

    // Look at each queue and see what queues it supports
    PRINT_INFO("Graphics | Present | Compute | Transfer | Name");
    u8 min_transfer_score = 255;
    for (u32 i = 0; i < queue_family_count; ++i) {
        u8 current_transfer_score = 0;

        // Graphics queue?
        if (out_queue_info->graphics_family_index == -1 && queue_families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
            out_queue_info->graphics_family_index = i;
            ++current_transfer_score;

            // If also a present queue, this prioritizes grouping of the 2.
            VkBool32 supports_present = VK_FALSE;
            VK_CHECK(vkGetPhysicalDeviceSurfaceSupportKHR(device, i, surface, &supports_present));
            if (supports_present) {
                out_queue_info->present_family_index = i;
                ++current_transfer_score;
            }
        }

        // Compute queue?
        if (queue_families[i].queueFlags & VK_QUEUE_COMPUTE_BIT) {
            out_queue_info->compute_family_index = i;
            ++current_transfer_score;
        }

        // Transfer queue?
        if (queue_families[i].queueFlags & VK_QUEUE_TRANSFER_BIT) {
            // Take the index if it is the current lowest. This increases the
            // liklihood that it is a dedicated transfer queue.
            if (current_transfer_score <= min_transfer_score) {
                min_transfer_score = current_transfer_score;
                out_queue_info->transfer_family_index = i;
            }
        }

        // If a present queue hasn't been found, iterate again and take the first one.
        // This should only happen if there is a queue that supports graphics but NOT
        // present.
        if (out_queue_info->present_family_index == -1) {
            for (u32 i = 0; i < queue_family_count; ++i) {
                VkBool32 supports_present = VK_FALSE;
                VK_CHECK(vkGetPhysicalDeviceSurfaceSupportKHR(device, i, surface, &supports_present));
                if (supports_present) {
                    out_queue_info->present_family_index = i;

                    // If they differ, bleat about it and move on. This is just here for troubleshooting
                    // purposes.
                    if (out_queue_info->present_family_index != out_queue_info->graphics_family_index) {
                        PRINT_WARNING("Warning: Different queue index used for present vs graphics: %u.", i);
                    }
                    break;
                }
            }
        }
    }

    // Print out some info about the device
    PRINT_INFO("       %d |       %d |       %d |        %d | %s",
          out_queue_info->graphics_family_index != -1,
          out_queue_info->present_family_index != -1,
          out_queue_info->compute_family_index != -1,
          out_queue_info->transfer_family_index != -1,
          properties->deviceName);

    if (
        (!requirements->graphics || (requirements->graphics && out_queue_info->graphics_family_index != -1)) &&
        (!requirements->present || (requirements->present && out_queue_info->present_family_index != -1)) &&
        (!requirements->compute || (requirements->compute && out_queue_info->compute_family_index != -1)) &&
        (!requirements->transfer || (requirements->transfer && out_queue_info->transfer_family_index != -1))) {
        PRINT_INFO("Device meets queue requirements.");
        PRINT_INFO("Graphics Family Index: %i", out_queue_info->graphics_family_index);
        PRINT_INFO("Present Family Index:  %i", out_queue_info->present_family_index);
        PRINT_INFO("Transfer Family Index: %i", out_queue_info->transfer_family_index);
        PRINT_INFO("Compute Family Index:  %i", out_queue_info->compute_family_index);

        // Query swapchain support.
        vulkan_device_query_swapchain_support(
            device,
            surface,
            out_swapchain_support);

        if (out_swapchain_support->format_count < 1 || out_swapchain_support->present_mode_count < 1) {
            free_swapchain_support(out_swapchain_support);
            PRINT_INFO("Required swapchain support not present, skipping device.");
            return false;
        }

        // Device extensions.
        if (requirements->device_extension_names) {
            u32 available_extension_count = 0;
            VkExtensionProperties* available_extensions = 0;
            VK_CHECK(vkEnumerateDeviceExtensionProperties(
                device,
                0,
                &available_extension_count,
                0));
            if (available_extension_count != 0) {
                available_extensions = yallocate(sizeof(VkExtensionProperties) * available_extension_count, MEMORY_TAG_RENDERER);
                VK_CHECK(vkEnumerateDeviceExtensionProperties(
                    device,
                    0,
                    &available_extension_count,
                    available_extensions));

                u32 required_extension_count = darray_length(requirements->device_extension_names);
                for (u32 i = 0; i < required_extension_count; ++i) {
                    b8 found = false;
                    for (u32 j = 0; j < available_extension_count; ++j) {
                        if (strings_equal(requirements->device_extension_names[i], available_extensions[j].extensionName)) {
                            found = true;
                            break;
                        }
                    }

                    if (!found) {
                        PRINT_INFO("Required extension not found: '%s', skipping device.", requirements->device_extension_names[i]);
                        yfree(available_extensions);
                        free_swapchain_support(out_swapchain_support);
                        return false;
                    }
                }
            }
            yfree(available_extensions);
        }

        // Sampler anisotropy
        if (requirements->sampler_anisotropy && !features->samplerAnisotropy) {
            PRINT_INFO("Device does not support samplerAnisotropy, skipping.");
            free_swapchain_support(out_swapchain_support);
            return false;
        }

        // Device meets all requirements.
        return true;
    }

    return false;
}

void create_logical_device(VULKAN_CONTEXT* context){
    PRINT_INFO("Creating logical device...");
    // NOTE: Do not create additional queues for shared indices.
    b8 present_shares_graphics_queue = context->device.graphics_queue_index == context->device.present_queue_index;
    b8 transfer_shares_graphics_queue = context->device.graphics_queue_index == context->device.transfer_queue_index;
    u32 index_count = 1;
    if (!present_shares_graphics_queue) {
        index_count++;
    }
    if (!transfer_shares_graphics_queue) {
        index_count++;
    }
    u32 indices[32];
    u8 index = 0;
    indices[index++] = context->device.graphics_queue_index;
    if (!present_shares_graphics_queue) {
        indices[index++] = context->device.present_queue_index;
    }
    if (!transfer_shares_graphics_queue) {
        indices[index++] = context->device.transfer_queue_index;
    }

    VkDeviceQueueCreateInfo queue_create_infos[32];
    f32 queue_priority = 1.0f;
    for (u32 i = 0; i < index_count; ++i) {
        queue_create_infos[i].sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queue_create_infos[i].queueFamilyIndex = indices[i];
        queue_create_infos[i].queueCount = 1;
        // TODO: Enable this for a future enhancement.
        // if (indices[i] == context->device.graphics_queue_index) {
        //     queue_create_infos[i].queueCount = 2;
        // }
        queue_create_infos[i].flags = 0;
        queue_create_infos[i].pNext = 0;
        queue_create_infos[i].pQueuePriorities = &queue_priority;
    }

    // Request device features.
    // TODO: should be config driven
    b8 force_legacy = engine_vulkan_legacy_get();
    VkPhysicalDeviceFeatures device_features = {0};
    device_features.samplerAnisotropy = VK_TRUE;  // Request anistrophy
    // Indirect draws store the object index in firstInstance.
    device_features.drawIndirectFirstInstance = context->device.features.drawIndirectFirstInstance;
    device_features.multiDrawIndirect =
        (!force_legacy && context->device.features.multiDrawIndirect && device_features.drawIndirectFirstInstance) ? VK_TRUE : VK_FALSE;
    context->device.supports_multi_draw_indirect = (device_features.multiDrawIndirect == VK_TRUE);
    // Compressed textures.
    device_features.textureCompressionBC = context->device.features.textureCompressionBC;
    device_features.textureCompressionASTC_LDR = context->device.features.textureCompressionASTC_LDR;

    b8 portability_required = false;
    b8 has_dynamic_rendering_ext = false;
    b8 has_sync2_ext = false;
    b8 has_descriptor_indexing_ext = false;
    b8 has_draw_indirect_count_ext = false;
    b8 has_memory_budget_ext = false;
    b8 has_density_map_ext = false;
    u32 available_extension_count = 0;
    VkExtensionProperties* available_extensions = 0;
    VK_CHECK(vkEnumerateDeviceExtensionProperties(context->device.physical_device, 0, &available_extension_count, 0));
    if (available_extension_count != 0) {
        available_extensions = yallocate(sizeof(VkExtensionProperties) * available_extension_count, MEMORY_TAG_RENDERER);
        VK_CHECK(vkEnumerateDeviceExtensionProperties(context->device.physical_device, 0, &available_extension_count, available_extensions));
        for (u32 i = 0; i < available_extension_count; ++i) {
            if (strings_equal(available_extensions[i].extensionName, "VK_KHR_portability_subset")) {
                PRINT_INFO("Adding required extension 'VK_KHR_portability_subset'.");
                portability_required = true;
            } else if (strings_equal(available_extensions[i].extensionName, VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME)) {
                has_dynamic_rendering_ext = true;
            } else if (strings_equal(available_extensions[i].extensionName, VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME)) {
                has_sync2_ext = true;
            } else if (strings_equal(available_extensions[i].extensionName, VK_EXT_DESCRIPTOR_INDEXING_EXTENSION_NAME)) {
                has_descriptor_indexing_ext = true;
            } else if (strings_equal(available_extensions[i].extensionName, VK_KHR_DRAW_INDIRECT_COUNT_EXTENSION_NAME)) {
                has_draw_indirect_count_ext = true;
            } else if (strings_equal(available_extensions[i].extensionName, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME)) {
                has_memory_budget_ext = true;
            } else if (strings_equal(available_extensions[i].extensionName, VK_EXT_FRAGMENT_DENSITY_MAP_EXTENSION_NAME)) {
                has_density_map_ext = true;
            }
        }
    }
    yfree(available_extensions);

    const char* extension_names[16];
    u32 extension_count = 0;
    extension_names[extension_count++] = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    if (portability_required) {
        extension_names[extension_count++] = "VK_KHR_portability_subset";
    }
    context->device.supports_memory_budget = false;
    if (has_memory_budget_ext && vkGetPhysicalDeviceMemoryProperties2) {
        extension_names[extension_count++] = VK_EXT_MEMORY_BUDGET_EXTENSION_NAME;
        context->device.supports_memory_budget = true;
    }

    // Keep feature structs at function scope so pointers chained into pNext stay valid for vkCreateDevice.
    context->device.supports_dynamic_rendering = false;
    context->device.supports_sync2 = false;
    context->device.supports_draw_indirect_count = false;
    context->device.supports_bindless = false;
    VkPhysicalDeviceVulkan12Features enabled_12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceVulkan13Features enabled_13 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceDescriptorIndexingFeaturesEXT enabled_di_ext = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES_EXT};
    VkPhysicalDeviceDynamicRenderingFeaturesKHR enabled_dyn_khr = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR};
    VkPhysicalDeviceSynchronization2FeaturesKHR enabled_sync2_khr = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES_KHR};
    void* pnext_head = 0;

    u32 effective_minor = YMIN(context->api_version_minor, VK_API_VERSION_MINOR(context->device.properties.apiVersion));
    if (!force_legacy) {
        if (effective_minor >= 2) {
            VkPhysicalDeviceVulkan12Features supported_12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
            VkPhysicalDeviceFeatures2 features2_12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
            features2_12.pNext = &supported_12;
            vkGetPhysicalDeviceFeatures2(context->device.physical_device, &features2_12);

            b8 any_12 = false;
            if (supported_12.runtimeDescriptorArray &&
                supported_12.descriptorBindingPartiallyBound &&
                supported_12.descriptorBindingSampledImageUpdateAfterBind &&
                supported_12.shaderSampledImageArrayNonUniformIndexing) {
                enabled_12.runtimeDescriptorArray = VK_TRUE;
                enabled_12.descriptorBindingPartiallyBound = VK_TRUE;
                enabled_12.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
                enabled_12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
                context->device.supports_bindless = true;
                any_12 = true;
            }
            if (supported_12.drawIndirectCount) {
                enabled_12.drawIndirectCount = VK_TRUE;
                context->device.supports_draw_indirect_count = true;
                any_12 = true;
            }
            if (any_12) {
                enabled_12.pNext = pnext_head;
                pnext_head = &enabled_12;
            }
        } else if (effective_minor == 1) {
            if (has_descriptor_indexing_ext && vkGetPhysicalDeviceFeatures2) {
                VkPhysicalDeviceDescriptorIndexingFeaturesEXT supported_di = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES_EXT};
                VkPhysicalDeviceFeatures2 features2_di = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
                features2_di.pNext = &supported_di;
                vkGetPhysicalDeviceFeatures2(context->device.physical_device, &features2_di);
                if (supported_di.runtimeDescriptorArray &&
                    supported_di.descriptorBindingPartiallyBound &&
                    supported_di.descriptorBindingSampledImageUpdateAfterBind &&
                    supported_di.shaderSampledImageArrayNonUniformIndexing) {
                    extension_names[extension_count++] = VK_EXT_DESCRIPTOR_INDEXING_EXTENSION_NAME;
                    enabled_di_ext.runtimeDescriptorArray = VK_TRUE;
                    enabled_di_ext.descriptorBindingPartiallyBound = VK_TRUE;
                    enabled_di_ext.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
                    enabled_di_ext.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
                    enabled_di_ext.pNext = pnext_head;
                    pnext_head = &enabled_di_ext;
                    context->device.supports_bindless = true;
                }
            }
            if (has_draw_indirect_count_ext) {
                extension_names[extension_count++] = VK_KHR_DRAW_INDIRECT_COUNT_EXTENSION_NAME;
                context->device.supports_draw_indirect_count = true;
            }
        }

        if (effective_minor >= 3) {
            VkPhysicalDeviceVulkan13Features supported_13 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
            VkPhysicalDeviceFeatures2 features2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
            features2.pNext = &supported_13;
            vkGetPhysicalDeviceFeatures2(context->device.physical_device, &features2);

            if (supported_13.dynamicRendering) {
                enabled_13.dynamicRendering = VK_TRUE;
                context->device.supports_dynamic_rendering = true;
            }
            if (supported_13.synchronization2) {
                enabled_13.synchronization2 = VK_TRUE;
                context->device.supports_sync2 = true;
            }
            if (context->device.supports_dynamic_rendering || context->device.supports_sync2) {
                enabled_13.pNext = pnext_head;
                pnext_head = &enabled_13;
            }
        } else {
            if (has_dynamic_rendering_ext && vkGetPhysicalDeviceFeatures2) {
                VkPhysicalDeviceDynamicRenderingFeaturesKHR supported_dyn = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES_KHR};
                VkPhysicalDeviceFeatures2 features2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
                features2.pNext = &supported_dyn;
                vkGetPhysicalDeviceFeatures2(context->device.physical_device, &features2);
                if (supported_dyn.dynamicRendering) {
                    extension_names[extension_count++] = VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME;
                    enabled_dyn_khr.dynamicRendering = VK_TRUE;
                    enabled_dyn_khr.pNext = pnext_head;
                    pnext_head = &enabled_dyn_khr;
                    context->device.supports_dynamic_rendering = true;
                }
            }
            if (has_sync2_ext && vkGetPhysicalDeviceFeatures2) {
                VkPhysicalDeviceSynchronization2FeaturesKHR supported_sync2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES_KHR};
                VkPhysicalDeviceFeatures2 features2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
                features2.pNext = &supported_sync2;
                vkGetPhysicalDeviceFeatures2(context->device.physical_device, &features2);
                if (supported_sync2.synchronization2) {
                    extension_names[extension_count++] = VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME;
                    enabled_sync2_khr.synchronization2 = VK_TRUE;
                    enabled_sync2_khr.pNext = pnext_head;
                    pnext_head = &enabled_sync2_khr;
                    context->device.supports_sync2 = true;
                }
            }
        }
    } else {
        PRINT_INFO("Vulkan legacy fallback forced via --vulkan-legacy.");
    }

    // Both eyes are drawn at once. Every device with Vulkan 1.1 can do that.
    VkPhysicalDeviceMultiviewFeatures enabled_multiview = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES};
    if (vulkan_xr_enabled()) {
        enabled_multiview.multiview = VK_TRUE;
        enabled_multiview.pNext = pnext_head;
        pnext_head = &enabled_multiview;
    }

    // The world is drawn into our own image, not the headset's, and read by shaders like any other. So the map has to work with
    // normal images, not only with those that are stored in a smaller, "subsampled" way.
    context->device.supports_density_map = false;
    VkPhysicalDeviceFragmentDensityMapFeaturesEXT enabled_density_map = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_FEATURES_EXT};
    if (vulkan_xr_enabled() && platform_xr_has_foveation() && has_density_map_ext && context->device.supports_dynamic_rendering) {
        VkPhysicalDeviceFragmentDensityMapFeaturesEXT supported = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_FEATURES_EXT};
        VkPhysicalDeviceFeatures2 features2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        features2.pNext = &supported;
        vkGetPhysicalDeviceFeatures2(context->device.physical_device, &features2);
        PRINT_INFO("Density map: supported=%u, changes on the GPU=%u, normal images=%u.", supported.fragmentDensityMap, supported.fragmentDensityMapDynamic, supported.fragmentDensityMapNonSubsampledImages);
        if (supported.fragmentDensityMap && supported.fragmentDensityMapNonSubsampledImages) {
            extension_names[extension_count++] = VK_EXT_FRAGMENT_DENSITY_MAP_EXTENSION_NAME;
            enabled_density_map.fragmentDensityMap = VK_TRUE;
            enabled_density_map.fragmentDensityMapNonSubsampledImages = VK_TRUE;
            enabled_density_map.pNext = pnext_head;
            pnext_head = &enabled_density_map;
            context->device.supports_density_map = true;
        }
    }

    VkDeviceCreateInfo device_create_info = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    device_create_info.pNext = pnext_head;
    device_create_info.queueCreateInfoCount = index_count;
    device_create_info.pQueueCreateInfos = queue_create_infos;
    device_create_info.pEnabledFeatures = &device_features;
    device_create_info.enabledExtensionCount = extension_count;
    device_create_info.ppEnabledExtensionNames = extension_names;

    // Deprecated and ignored, so pass nothing.
    device_create_info.enabledLayerCount = 0;
    device_create_info.ppEnabledLayerNames = 0;

    // Create the device.
    if (vulkan_xr_enabled()) {
        b8 created = vulkan_xr_device_create(context, &device_create_info, &context->device.logical_device);
        YASSERT_MSG(created, "Failed to create the Vulkan device through OpenXR.");
    } else {
        VK_CHECK(vkCreateDevice(
            context->device.physical_device,
            &device_create_info,
            context->allocator,
            &context->device.logical_device));
    }

    volkLoadDevice(context->device.logical_device);
    PRINT_INFO(
        "Vulkan 1.%u logical device created (dynamic_rendering=%u, sync2=%u, bindless=%u, mdi=%u, indirect_count=%u).",
        effective_minor,
        (u32)context->device.supports_dynamic_rendering,
        (u32)context->device.supports_sync2,
        (u32)context->device.supports_bindless,
        (u32)context->device.supports_multi_draw_indirect,
        (u32)context->device.supports_draw_indirect_count);

    // Get queues.
    vkGetDeviceQueue(
        context->device.logical_device,
        context->device.graphics_queue_index,
        0,
        &context->device.graphics_queue);

    vkGetDeviceQueue(
        context->device.logical_device,
        context->device.present_queue_index,
        0,
        &context->device.present_queue);

    vkGetDeviceQueue(
        context->device.logical_device,
        context->device.transfer_queue_index,
        0,
        &context->device.transfer_queue);
    PRINT_INFO("Queues obtained.");

    // Create command pool for graphics queue.
    VkCommandPoolCreateInfo pool_create_info = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool_create_info.queueFamilyIndex = context->device.graphics_queue_index;
    pool_create_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VK_CHECK(vkCreateCommandPool(
        context->device.logical_device,
        &pool_create_info,
        context->allocator,
        &context->device.graphics_command_pool));
    PRINT_INFO("Graphics command pool created.");
}

void destroy_logical_device(VULKAN_CONTEXT* context){
    // Unset queues
    context->device.graphics_queue = 0;
    context->device.present_queue = 0;
    context->device.transfer_queue = 0;

    PRINT_INFO("Destroying command pools...");
    vkDestroyCommandPool(
        context->device.logical_device,
        context->device.graphics_command_pool,
        context->allocator);

    // Destroy logical device
    PRINT_INFO("Destroying logical device...");
    if (context->device.logical_device) {
        vkDestroyDevice(context->device.logical_device, context->allocator);
        context->device.logical_device = 0;
    }

    // Physical devices are not destroyed.
    PRINT_INFO("Releasing physical device resources...");
    context->device.physical_device = 0;

    if (context->device.swapchain_support.formats) {
        yfree(
            context->device.swapchain_support.formats);
        context->device.swapchain_support.formats = 0;
        context->device.swapchain_support.format_count = 0;
    }

    if (context->device.swapchain_support.present_modes) {
        yfree(
            context->device.swapchain_support.present_modes);
        context->device.swapchain_support.present_modes = 0;
        context->device.swapchain_support.present_mode_count = 0;
    }

    yzero_memory(
        &context->device.swapchain_support.capabilities,
        sizeof(context->device.swapchain_support.capabilities));

    context->device.graphics_queue_index = -1;
    context->device.present_queue_index = -1;
    context->device.transfer_queue_index = -1;
}
