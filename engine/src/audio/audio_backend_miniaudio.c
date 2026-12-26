#include "audio_backend.h"

#ifdef YAUDIO_MINIAUDIO

#include "core/logger.h"
#include "core/ymemory.h"
#include "vendor/miniaudio_config.h"

struct AUDIO_BACKEND {
    ma_context context;
    ma_device device;
};

// miniaudio allocates when a device is opened, closed or replaced by another one, never while it asks for frames.

static void* backend_allocate(size_t size, void* user_data) {
    (void)user_data;
    return yallocate(size, MEMORY_TAG_AUDIO);
}

static void* backend_reallocate(void* block, size_t size, void* user_data) {
    (void)user_data;
    if (!block) return yallocate(size, MEMORY_TAG_AUDIO);
    u64 old_size = 0;
    u8 tag = 0;
    if (!ymemory_get_size(block, &old_size, &tag)) return 0;
    return yreallocate(block, old_size, size, MEMORY_TAG_AUDIO);
}

static void backend_free(void* block, void* user_data) {
    (void)user_data;
    yfree(block);
}

static void backend_data(ma_device* device, void* output, const void* input, ma_uint32 frame_count) {
    (void)input;
    yaudio_mix(device->pUserData, output, frame_count);
}

AUDIO_BACKEND* audio_backend_start(YAUDIO_CONTEXT* context, u32 sample_rate, u32 channel_count) {
    AUDIO_BACKEND* backend = yallocate(sizeof(AUDIO_BACKEND), MEMORY_TAG_AUDIO);
    if (!backend) return 0;

    ma_context_config context_config = ma_context_config_init();
    context_config.allocationCallbacks.onMalloc = backend_allocate;
    context_config.allocationCallbacks.onRealloc = backend_reallocate;
    context_config.allocationCallbacks.onFree = backend_free;
    ma_result result = ma_context_init(0, 0, &context_config, &backend->context);
    if (result != MA_SUCCESS) {
        PRINT_WARNING("Audio: this system has no way to play sound (%s).", ma_result_description(result));
        yfree(backend);
        return 0;
    }

    ma_device_config config = ma_device_config_init(ma_device_type_playback);
    config.playback.format = ma_format_f32;
    config.playback.channels = channel_count;
    config.sampleRate = sample_rate;
    config.dataCallback = backend_data;
    config.pUserData = context;
    config.noPreSilencedOutputBuffer = MA_TRUE;  // the mixer writes every sample
    config.noClip = MA_TRUE;                     // and keeps them between -1 and 1
    result = ma_device_init(&backend->context, &config, &backend->device);
    if (result != MA_SUCCESS) {
        PRINT_WARNING("Audio: can't open the default output (%s).", ma_result_description(result));
        ma_context_uninit(&backend->context);
        yfree(backend);
        return 0;
    }
    result = ma_device_start(&backend->device);
    if (result != MA_SUCCESS) {
        PRINT_WARNING("Audio: can't start the default output (%s).", ma_result_description(result));
        audio_backend_stop(backend);
        return 0;
    }
    PRINT_INFO("Audio: playing through %s, %u Hz.", audio_backend_name(backend), backend->device.playback.internalSampleRate);
    return backend;
}

void audio_backend_stop(AUDIO_BACKEND* backend) {
    if (!backend) return;
    ma_device_uninit(&backend->device);  // waits for the callback
    ma_context_uninit(&backend->context);
    yfree(backend);
}

const char* audio_backend_name(const AUDIO_BACKEND* backend) {
    return backend ? ma_get_backend_name(backend->context.backend) : "none";
}

#endif
