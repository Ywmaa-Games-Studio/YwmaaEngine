#include "webgpu_device.h"
#include "core/engine.h"
#include "core/logger.h"
#include "core/asserts.h"
#include "core/ymemory.h"
#include "core/ystring.h"

#ifdef YPLATFORM_WEB
#include "webgpu_backend.h"
#include "core/engine.h"
#endif
WGPUAdapter request_adapter_sync(WGPUInstance instance, WGPURequestAdapterOptions const * options, WEBGPU_CONTEXT* context);
void on_adapter_request_ended(WGPURequestAdapterStatus status, WGPUAdapter adapter, WGPUStringView message, WGPU_NULLABLE void* userdata1, WGPU_NULLABLE void* userdata2);

WGPUDevice request_device_sync(WGPUAdapter adapter, WGPUDeviceDescriptor const * descriptor, WEBGPU_CONTEXT* context);
void on_device_request_ended(WGPURequestDeviceStatus status, WGPUDevice device, WGPUStringView message, WGPU_NULLABLE void* userdata1, WGPU_NULLABLE void* userdata2);
void on_device_lost(WGPUDevice const * device, WGPUDeviceLostReason reason, WGPUStringView message, WGPU_NULLABLE void* userdata1, WGPU_NULLABLE void* userdata2);
void on_device_error(WGPUDevice const * device, WGPUErrorType type, WGPUStringView message, WGPU_NULLABLE void* userdata1, WGPU_NULLABLE void* userdata2);
b8 post_adapter_request(WEBGPU_CONTEXT* context);
b8 post_device_request(WEBGPU_CONTEXT* context);

#ifndef YPLATFORM_WEB
void on_queue_work_done(WGPUQueueWorkDoneStatus status, WGPU_NULLABLE void* userdata1, WGPU_NULLABLE void* userdata2);
#else
void on_queue_work_done(WGPUQueueWorkDoneStatus status, struct WGPUStringView message, WGPU_NULLABLE void* userdata1, WGPU_NULLABLE void* userdata2);
#endif
#ifndef YPLATFORM_WEB
WGPUNativeLimits get_required_limits(WEBGPU_CONTEXT* context);
#endif

// const backend strings for debug

static const char* backend_type_to_string(WGPUBackendType backend_type) {
    switch (backend_type) {
        case WGPUBackendType_Null: return "Null";
        case WGPUBackendType_WebGPU: return "WebGPU";
        case WGPUBackendType_D3D11: return "D3D11";
        case WGPUBackendType_D3D12: return "D3D12";
        case WGPUBackendType_Metal: return "Metal";
        case WGPUBackendType_Vulkan: return "Vulkan";
        case WGPUBackendType_OpenGL: return "OpenGL";
        case WGPUBackendType_OpenGLES: return "OpenGLES";
        default: return "Unknown";
    }
}

// const adapter type strings for debug
static const char* adapter_type_to_string(WGPUAdapterType adapter_type) {
    switch (adapter_type) {
        case WGPUAdapterType_DiscreteGPU: return "Discrete GPU";
        case WGPUAdapterType_IntegratedGPU: return "Integrated GPU";
        case WGPUAdapterType_CPU: return "CPU";
        case WGPUAdapterType_Unknown: return "Unknown";
        default: return "Unknown";
    }
}


static b8 copy_wgpu_string_view(WGPUStringView view, char* dst, u64 dst_size) {
    if (!dst || dst_size == 0) {
        return false;
    }
    dst[0] = '\0';
    if (!view.data) {
        return false;
    }
    u64 len = (view.length == WGPU_STRLEN) ? string_length(view.data) : (u64)view.length;
    if (len == 0) {
        return false;
    }
    if (len >= dst_size) {
        len = dst_size - 1;
    }
    ycopy_memory(dst, view.data, len);
    dst[len] = '\0';
    return true;
}

b8 webgpu_device_create(WEBGPU_CONTEXT* context){

    //START Device creation
    //Adapter
    context->tried_fallback_adapter = false;
    context->adapter_name[0] = '\0';
    context->adapter_type = RHI_GPU_TYPE_UNKNOWN;

    WGPURequestAdapterOptions adapter_opts = {0};
    //adapter_opts.backendType = WGPUBackendType_OpenGL;
    adapter_opts.forceFallbackAdapter = false;
    adapter_opts.powerPreference = (context->flags & RENDERER_CONFIG_FLAG_POWER_SAVING_BIT) != 0 ? WGPUPowerPreference_LowPower : WGPUPowerPreference_HighPerformance;
    PRINT_INFO("Requesting WebGPU adapter (powerPreference=%s)...",
               adapter_opts.powerPreference == WGPUPowerPreference_LowPower ? "LowPower" : "HighPerformance");
    adapter_opts.featureLevel = WGPUFeatureLevel_Core;
    adapter_opts.nextInChain = NULL;
    adapter_opts.compatibleSurface = context->surface;
    context->adapter = request_adapter_sync(context->instance, &adapter_opts, context);
#ifdef YPLATFORM_WEB // return early because webgpu will handle the rest when adapter is ready
    return true;
#endif
    if (!post_adapter_request(context)) {
        return false;
    }

    return post_device_request(context);
}

b8 post_adapter_request(WEBGPU_CONTEXT* context){
    if (context->adapter == NULL) {
        PRINT_ERROR("Couldn't get adapter");
        return false;
    }

    PRINT_INFO("Got adapter: %i", context->adapter);

    WGPUAdapterInfo properties = {0};
    properties.nextInChain = NULL;
    wgpuAdapterGetInfo(context->adapter, &properties);
    PRINT_INFO("Adapter properties:");
#ifdef _DEBUG
    PRINT_INFO(" - Vendor ID: %i", properties.vendorID);
#endif
    if (properties.vendor.data) {
        PRINT_INFO(" - Vendor Name: %.*s", WGPU_SV_ARGS(properties.vendor));
    }
    if (properties.architecture.data) {
        PRINT_INFO(" - Architecture: %.*s", WGPU_SV_ARGS(properties.architecture));
    }
#ifdef _DEBUG
    PRINT_INFO(" - Device ID: %i", properties.deviceID);
#endif
    if (properties.device.data) {
        PRINT_INFO(" - Name: %.*s", WGPU_SV_ARGS(properties.device));
    }
    if (properties.description.data) {
        PRINT_INFO(" - Driver Description: %.*s", WGPU_SV_ARGS(properties.description));
    }
    PRINT_INFO(" - Adapter Type: %s", adapter_type_to_string(properties.adapterType) );
    PRINT_INFO(" - Backend Type: %s",  backend_type_to_string(properties.backendType) );
    if (!copy_wgpu_string_view(properties.device, context->adapter_name, sizeof(context->adapter_name)) &&
        !copy_wgpu_string_view(properties.description, context->adapter_name, sizeof(context->adapter_name)) &&
        !copy_wgpu_string_view(properties.architecture, context->adapter_name, sizeof(context->adapter_name)) &&
        !copy_wgpu_string_view(properties.vendor, context->adapter_name, sizeof(context->adapter_name))) {
        string_ncopy(context->adapter_name, "WebGPU Adapter", sizeof(context->adapter_name) - 1);
        context->adapter_name[sizeof(context->adapter_name) - 1] = '\0';
    }
    switch (properties.adapterType) {
        case WGPUAdapterType_DiscreteGPU:
            context->adapter_type = RHI_GPU_TYPE_DISCRETE;
            break;
        case WGPUAdapterType_IntegratedGPU:
            context->adapter_type = RHI_GPU_TYPE_INTEGRATED;
            break;
        case WGPUAdapterType_CPU:
            context->adapter_type = RHI_GPU_TYPE_CPU;
            break;
        default:
            context->adapter_type = RHI_GPU_TYPE_UNKNOWN;
            break;
    }
    if (context->tried_fallback_adapter || properties.adapterType == WGPUAdapterType_CPU) {
        PRINT_WARNING("WebGPU is using a CPU/fallback adapter; rendering performance will be severely degraded.");
    }
    wgpuAdapterInfoFreeMembers(properties);

/*     WGPUNativeLimits required_limits_extras = get_required_limits(context);
    required_limits_extras.chain.sType = WGPUSType_NativeLimits; */
#if !defined(YPLATFORM_WEB) && defined(YWEBGPU_USE_PUSH_CONSTANTS)
    WGPUNativeLimits required_limits_extras = {
      .maxPushConstantSize = 128,
    };
    required_limits_extras.chain.next = NULL;
    required_limits_extras.chain.sType = (WGPUSType)WGPUSType_NativeLimits;
#endif
    WGPUFeatureName required_features[8];
    u32 required_feature_count = 0;
#if !defined(YPLATFORM_WEB) && defined(YWEBGPU_USE_PUSH_CONSTANTS)
    required_features[required_feature_count++] = (WGPUFeatureName)WGPUNativeFeature_PushConstants;
#endif
    if (wgpuAdapterHasFeature(context->adapter, WGPUFeatureName_TimestampQuery)) {
        required_features[required_feature_count++] = WGPUFeatureName_TimestampQuery;
    }
    if (wgpuAdapterHasFeature(context->adapter, WGPUFeatureName_TextureCompressionBC)) {
        required_features[required_feature_count++] = WGPUFeatureName_TextureCompressionBC;
    }
    if (wgpuAdapterHasFeature(context->adapter, WGPUFeatureName_TextureCompressionASTC)) {
        required_features[required_feature_count++] = WGPUFeatureName_TextureCompressionASTC;
    }
    WGPULimits required_limits = {0};
    wgpuAdapterGetLimits(context->adapter, &required_limits);
#if !defined(YPLATFORM_WEB) && defined(YWEBGPU_USE_PUSH_CONSTANTS)
    required_limits.nextInChain = &required_limits_extras.chain;
#else
    required_limits.nextInChain = NULL;
#endif
    // Device
    PRINT_DEBUG("Requesting device...");
    WGPUDeviceDescriptor device_desc = {0};
    const char* device_name = "WebGPU Device";
    device_desc.label = (WGPUStringView){device_name, string_length(device_name)};
    device_desc.requiredFeatureCount = required_feature_count;
    device_desc.requiredFeatures = required_feature_count > 0 ? required_features : NULL;
    device_desc.requiredLimits = &required_limits;
    device_desc.defaultQueue.nextInChain = NULL;
    device_desc.defaultQueue.label = (WGPUStringView){"The default queue", sizeof("The default queue")-1};
    device_desc.deviceLostCallbackInfo = (WGPUDeviceLostCallbackInfo){NULL, WGPUCallbackMode_AllowSpontaneous, on_device_lost, context, NULL};
    device_desc.uncapturedErrorCallbackInfo = (WGPUUncapturedErrorCallbackInfo){NULL, on_device_error, context, NULL};
    // [...] Build device descriptor
    context->device = request_device_sync(context->adapter, &device_desc, context);

    return true;
}
b8 post_device_request(WEBGPU_CONTEXT* context){
    wgpuDeviceGetLimits(context->device, &context->device_supported_limits);
    context->supports_timestamp_queries = wgpuDeviceHasFeature(context->device, WGPUFeatureName_TimestampQuery) ? true : false;
    PRINT_INFO("Got device: %i (timestamp_query=%u)", context->device, (u32)context->supports_timestamp_queries);
#ifdef _DEBUG
    PRINT_TRACE("device.maxVertexAttributes: %i", context->device_supported_limits.maxVertexAttributes);
    PRINT_TRACE("device.minUniformBufferOffsetAlignment: %i", context->device_supported_limits.minUniformBufferOffsetAlignment);
    PRINT_TRACE("device.maxBindGroups: %i", context->device_supported_limits.maxBindGroups);
    PRINT_TRACE("device.maxVertexBufferArrayStride: %i", context->device_supported_limits.maxVertexBufferArrayStride);
    PRINT_TRACE("device.maxUniformBuffersPerShaderStage: %i", context->device_supported_limits.maxUniformBuffersPerShaderStage);
    PRINT_TRACE("device.maxUniformBufferBindingSize: %i", context->device_supported_limits.maxUniformBufferBindingSize);
    PRINT_TRACE("device.maxSamplersPerShaderStage: %i", context->device_supported_limits.maxSamplersPerShaderStage);
    PRINT_TRACE("device.maxSampledTexturesPerShaderStage: %i", context->device_supported_limits.maxSampledTexturesPerShaderStage);
#endif
    //START Surface capabilities query
    WGPUSurfaceCapabilities capabilities = {0};
    wgpuSurfaceGetCapabilities(context->surface, context->adapter, &capabilities);
    context->can_copy_pictures = engine_pictures_get() && (capabilities.usages & WGPUTextureUsage_CopySrc);

    // Choose the first supported non-sRGB 8-bit format to match the engine's current linear/unorm pipeline.
    context->swapchain_format = capabilities.formatCount > 0 ? capabilities.formats[0] : WGPUTextureFormat_RGBA8Unorm;
    for (size_t i = 0; i < capabilities.formatCount; ++i) {
        if (capabilities.formats[i] == WGPUTextureFormat_BGRA8Unorm ||
            capabilities.formats[i] == WGPUTextureFormat_RGBA8Unorm) {
            context->swapchain_format = capabilities.formats[i];
            break;
        }
    }

    context->supports_present_immediate = false;
    context->supports_present_mailbox = false;
    for (size_t i = 0; i < capabilities.presentModeCount; ++i) {
        if (capabilities.presentModes[i] == WGPUPresentMode_Immediate) {
            context->supports_present_immediate = true;
        } else if (capabilities.presentModes[i] == WGPUPresentMode_Mailbox) {
            context->supports_present_mailbox = true;
        }
    }
    PRINT_INFO("Surface capabilities: chosen format=%i, immediate=%i, mailbox=%i (formats=%zu, present_modes=%zu)",
               (int)context->swapchain_format,
               (int)context->supports_present_immediate,
               (int)context->supports_present_mailbox,
               capabilities.formatCount,
               capabilities.presentModeCount);
    wgpuSurfaceCapabilitiesFreeMembers(capabilities);
    //END Surface capabilities query
    //END Device creation
    PRINT_DEBUG("device get queue")

    context->queue = wgpuDeviceGetQueue(context->device);

    PRINT_INFO("Queues obtained.");
    wgpuQueueOnSubmittedWorkDone(context->queue, (WGPUQueueWorkDoneCallbackInfo) {NULL, WGPUCallbackMode_AllowSpontaneous, on_queue_work_done});
    return context->device != NULL;
}

void webgpu_device_destroy(WEBGPU_CONTEXT* context){
    if (!context) {
        PRINT_ERROR("webgpu_device_destroy called with NULL context");
        return;
    }
    if (context->queue) {
        PRINT_DEBUG("Destroying WebGPU Queue...");
        wgpuQueueRelease(context->queue);
    }
    if (context->device) {
        PRINT_DEBUG("Destroying WebGPU Device...");
        wgpuDeviceRelease(context->device);
    }
    // Kept until now for the surfaces of other windows.
    if (context->adapter) {
        PRINT_DEBUG("Destroying WebGPU Adapter...");
        wgpuAdapterRelease(context->adapter);
    }
}
b8 webgpu_device_detect_depth_format(WEBGPU_CONTEXT* context, b8 need_stencil) {
/*     const u64 candidate_count = 3;
    WGPUTextureFormat candidates[candidate_count] = {
        WGPUTextureFormat_Depth32Float,
        WGPUTextureFormat_Depth32FloatStencil8,
        WGPUTextureFormat_Depth24Plus};
    u8 sizes[candidate_count] = {
        4,
        4,
        3}; */

    if (need_stencil) {
        // Check if the device actually HAS the optional feature enabled.
        // (Remember: you must have requested it at device-creation time.)
        b8 hasD32S8 = wgpuDeviceHasFeature(
            context->device, WGPUFeatureName_Depth32FloatStencil8
        );

        if (hasD32S8) {
            context->depth_format = WGPUTextureFormat_Depth32FloatStencil8;
            context->depth_channel_count = 4; // 32-bit depth + 8-bit stencil
            return true;
        } else {
            // Guaranteed portable fallback.
            context->depth_format = WGPUTextureFormat_Depth24PlusStencil8;
            context->depth_channel_count = 3; // 24-bit depth + 8-bit stencil
            return true;
        }
    } else {
        // Both of these are widely supported; Depth24Plus is the most portable.
        // Prefer 32-bit depth if you want the extra precision.
        context->depth_format = WGPUTextureFormat_Depth32Float; // try this first
        context->depth_channel_count = 4; // 32-bit depth
        // If you *really* want the most portable path, uncomment:
        // *outFormat = WGPUTextureFormat_Depth24Plus;
        // *out_channel_count = 3; // 24-bit depth
        return true;
    }

    return false; // No suitable depth format found
}

/**
 * Utility function to get a WebGPU adapter, so that
 *     WGPUAdapter adapter = requestAdapterSync(options);
 * is roughly equivalent to
 *     const adapter = await navigator.gpu.requestAdapter(options);
 */
// A simple structure holding the local information shared with the
// onAdapterRequestEnded callback.
WGPUAdapter request_adapter_sync(WGPUInstance instance, WGPURequestAdapterOptions const * options, WEBGPU_CONTEXT* context) {
    WEBGPU_ADAPTER_REQUEST_DATA* adapter_data = &context->adapter_request;
    adapter_data->adapter = NULL;
    adapter_data->request_ended = false;
    // Call to the WebGPU request adapter procedure
    wgpuInstanceRequestAdapter(
        instance /* equivalent of navigator.gpu */,
        options,
        (WGPURequestAdapterCallbackInfo){NULL, WGPUCallbackMode_AllowSpontaneous, on_adapter_request_ended, adapter_data, context}
    );

    PRINT_INFO("Adapter Request Ended");
    // We wait until userData.request_ended gets true
    // [...] Wait for request to end
#ifndef YPLATFORM_WEB
    YASSERT(adapter_data->request_ended);
#endif
    return adapter_data->adapter;
}

// Callback called by wgpuInstanceRequestAdapter when the request returns
// This is a C++ lambda function, but could be any function defined in the
// global scope. It must be non-capturing (the brackets [] are empty) so
// that it behaves like a regular C function pointer, which is what
// wgpuInstanceRequestAdapter expects (WebGPU being a C API). The workaround
// is to convey what we want to capture through the pUserData pointer,
// provided as the last argument of wgpuInstanceRequestAdapter and received
// by the callback as its last argument.
void on_adapter_request_ended(WGPURequestAdapterStatus status, WGPUAdapter adapter, WGPUStringView message, void* userdata1, void* userdata2 ) {
    WEBGPU_ADAPTER_REQUEST_DATA* adapter_data = (WEBGPU_ADAPTER_REQUEST_DATA*)userdata1;
    WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)userdata2;
    if (status == WGPURequestAdapterStatus_Success && adapter != NULL) {
        adapter_data->adapter = adapter;
#ifdef YPLATFORM_WEB
        context->adapter = adapter;
        post_adapter_request(context);
#endif
    } else if (!context->tried_fallback_adapter) {
        PRINT_WARNING("No hardware WebGPU adapter available (%.*s, status %i); retrying with fallback adapter.", WGPU_SV_ARGS(message), status);
        context->tried_fallback_adapter = true;
        WGPURequestAdapterOptions fallback_opts = {0};
        fallback_opts.nextInChain = NULL;
        fallback_opts.compatibleSurface = context->surface;
        fallback_opts.forceFallbackAdapter = true;
        fallback_opts.powerPreference = (context->flags & RENDERER_CONFIG_FLAG_POWER_SAVING_BIT) != 0 ? WGPUPowerPreference_LowPower : WGPUPowerPreference_HighPerformance;
        fallback_opts.featureLevel = WGPUFeatureLevel_Core;
        wgpuInstanceRequestAdapter(
            context->instance,
            &fallback_opts,
            (WGPURequestAdapterCallbackInfo){NULL, WGPUCallbackMode_AllowSpontaneous, on_adapter_request_ended, adapter_data, context}
        );
        return;
    } else {
        PRINT_ERROR("Could not get WebGPU adapter: %.*s, error %i ", WGPU_SV_ARGS(message), status);
    }
    adapter_data->request_ended = true;
}




/**
 * Utility function to get a WebGPU device, so that
 *     WGPUAdapter device = requestDeviceSync(adapter, options);
 * is roughly equivalent to
 *     const device = await adapter.requestDevice(descriptor);
 * It is very similar to requestAdapter
 */
WGPUDevice request_device_sync(WGPUAdapter adapter, WGPUDeviceDescriptor const * descriptor, WEBGPU_CONTEXT* context) {
    WEBGPU_DEVICE_REQUEST_DATA* device_data = &context->device_request;
    device_data->device = NULL;
    device_data->request_ended = false;
    device_data->success = false;

    wgpuAdapterRequestDevice(
        adapter,
        descriptor,
        (WGPURequestDeviceCallbackInfo) {NULL, WGPUCallbackMode_AllowSpontaneous, on_device_request_ended, device_data, context}
    );

#ifndef YPLATFORM_WEB
    YASSERT_MSG(device_data->success, "Failed to get WGPU Device");
#endif

    return device_data->device;
}
#ifdef YPLATFORM_WEB
#include "core/engine.h"
#endif
void on_device_request_ended(WGPURequestDeviceStatus status, WGPUDevice device, WGPUStringView message, WGPU_NULLABLE void* userdata1, WGPU_NULLABLE void* userdata2) {
    WEBGPU_DEVICE_REQUEST_DATA* device_data = (WEBGPU_DEVICE_REQUEST_DATA*)userdata1;
    if (status == WGPURequestDeviceStatus_Success) {
        device_data->device = device;
        device_data->success = true;
#ifdef YPLATFORM_WEB
        WEBGPU_CONTEXT* context = (WEBGPU_CONTEXT*)userdata2;
        context->device = device;
        post_device_request(context);

        webgpu_renderer_backend_post_device_init(context);

        engine_post_boot();

        // Begin the engine loop.
        if(!engine_run(get_application_instance())) {
            PRINT_INFO("Application did not shutdown gracefully.");
        }
#endif
    } else {
        PRINT_ERROR("Could not get WebGPU device: %.*s", WGPU_SV_ARGS(message));
        device_data->success = false;
    }
    device_data->request_ended = true;
}



void on_device_lost(WGPUDevice const * device, WGPUDeviceLostReason reason, WGPUStringView message, WGPU_NULLABLE void* userdata1, WGPU_NULLABLE void* userdata2) {
    PRINT_ERROR("Device lost: reason %i", (int)reason);
    if (message.data) PRINT_ERROR("message: %.*s", WGPU_SV_ARGS(message));
}

void on_device_error(WGPUDevice const * device, WGPUErrorType type, WGPUStringView message, WGPU_NULLABLE void* userdata1, WGPU_NULLABLE void* userdata2) {
    PRINT_ERROR("Uncaptured WebGPU device error (type %i): %.*s", (int)type, WGPU_SV_ARGS(message));
}


#ifndef YPLATFORM_WEB
void on_queue_work_done(WGPUQueueWorkDoneStatus status, WGPU_NULLABLE void* userdata1, WGPU_NULLABLE void* userdata2) {
    PRINT_DEBUG("Queued work finished with status: %i", (int)status);
}
#else
void on_queue_work_done(WGPUQueueWorkDoneStatus status, struct WGPUStringView message, WGPU_NULLABLE void* userdata1, WGPU_NULLABLE void* userdata2) {
    PRINT_DEBUG("Queued work finished with status: %i", (int)status);
}
#endif
void webgpu_set_default(WGPULimits limits) {
    limits.maxTextureDimension1D = WGPU_LIMIT_U32_UNDEFINED;
    limits.maxTextureDimension2D = WGPU_LIMIT_U32_UNDEFINED;
    limits.maxTextureDimension3D = WGPU_LIMIT_U32_UNDEFINED;
    // [...] Set everything to WGPU_LIMIT_U32_UNDEFINED or WGPU_LIMIT_U64_UNDEFINED to mean no limit
}
#ifndef YPLATFORM_WEB
WGPUNativeLimits get_required_limits(WEBGPU_CONTEXT* context) {
    // Get adapter supported limits, in case we need them
	WGPULimits adapter_supported_limits;
	wgpuAdapterGetLimits(context->adapter, &adapter_supported_limits);
    PRINT_INFO("adapter.maxVertexAttributes: %i", adapter_supported_limits.maxVertexAttributes);

    WGPUNativeLimits requiredLimits;

    // We use at most 1 vertex attribute for now
    //requiredLimits.maxNonSamplerBindings = 5;
    requiredLimits.maxPushConstantSize = 0;

    // [...] Other device limits

    return requiredLimits;
}
#endif
