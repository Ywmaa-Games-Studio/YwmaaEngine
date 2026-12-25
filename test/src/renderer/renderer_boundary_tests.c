#include "renderer_boundary_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <defines.h>
#include <core/systems_manager.h>
#include <core/ymemory.h>
#include <renderer/renderer_frontend.h>

static u8 test_systems_manager_gpu_lifetime_classification(void) {
    // GPU/renderer-lifetime systems.
    expect_to_be_true(systems_manager_is_gpu_system(Y_SYSTEM_TYPE_SHADER));
    expect_to_be_true(systems_manager_is_gpu_system(Y_SYSTEM_TYPE_RENDERER));
    expect_to_be_true(systems_manager_is_gpu_system(Y_SYSTEM_TYPE_TEXTURE));
    expect_to_be_true(systems_manager_is_gpu_system(Y_SYSTEM_TYPE_RENDER_VIEW));
    expect_to_be_true(systems_manager_is_gpu_system(Y_SYSTEM_TYPE_MATERIAL));
    expect_to_be_true(systems_manager_is_gpu_system(Y_SYSTEM_TYPE_GEOMETRY));
    expect_to_be_true(systems_manager_is_gpu_system(Y_SYSTEM_TYPE_XR));

    // CPU-persistent engine systems.
    expect_to_be_false(systems_manager_is_gpu_system(Y_SYSTEM_TYPE_MEMORY));
    expect_to_be_false(systems_manager_is_gpu_system(Y_SYSTEM_TYPE_EVENT));
    expect_to_be_false(systems_manager_is_gpu_system(Y_SYSTEM_TYPE_INPUT));
    expect_to_be_false(systems_manager_is_gpu_system(Y_SYSTEM_TYPE_PLATFORM));
    expect_to_be_false(systems_manager_is_gpu_system(Y_SYSTEM_TYPE_RESOURCE));
    expect_to_be_false(systems_manager_is_gpu_system(Y_SYSTEM_TYPE_JOB));
    expect_to_be_false(systems_manager_is_gpu_system(Y_SYSTEM_TYPE_CAMERA));
    expect_to_be_false(systems_manager_is_gpu_system(Y_SYSTEM_TYPE_LIGHT));
    expect_to_be_false(systems_manager_is_gpu_system(Y_SYSTEM_TYPE_UI));
    expect_to_be_false(systems_manager_is_gpu_system(Y_SYSTEM_TYPE_LAYERS));
    return true;
}

static u8 test_ymemory_renderer_usage_accounting(void) {
    u64 before_renderer = ymemory_get_renderer_usage();
    u64 before_vk = ymemory_get_tag_usage(MEMORY_TAG_VULKAN);

    void* a = yallocate(1024, MEMORY_TAG_RENDERER);
    void* b = yallocate(512, MEMORY_TAG_VULKAN);
    void* c = yallocate(256, MEMORY_TAG_TEXTURE);

    // Blocks can be a little bigger than what was asked for, so usage must increase by at least the requested sizes.
    expect_to_be_true(ymemory_get_renderer_usage() >= before_renderer + 1792);
    expect_to_be_true(ymemory_get_tag_usage(MEMORY_TAG_VULKAN) >= before_vk + 512);

    yfree(c);
    yfree(b);
    yfree(a);

    expect_should_be(before_renderer, ymemory_get_renderer_usage());
    expect_should_be(before_vk, ymemory_get_tag_usage(MEMORY_TAG_VULKAN));
    return true;
}

static u8 test_buffer_grown_size(void) {
    expect_should_be(200, renderer_buffer_grown_size(100, 60, 1000));
    expect_should_be(600, renderer_buffer_grown_size(100, 500, 1000));  // More than twice as large.
    expect_should_be(1000, renderer_buffer_grown_size(800, 60, 1000));  // As large as possible.
    expect_should_be(1000, renderer_buffer_grown_size(800, 200, 1000));
    expect_should_be(0, renderer_buffer_grown_size(800, 201, 1000));
    // WebGPU can only copy a multiple of 4 bytes.
    expect_should_be(1000, renderer_buffer_grown_size(800, 60, 1003));
    expect_should_be(0, renderer_buffer_grown_size(800, 201, 1003));
    return true;
}

void renderer_boundary_register_tests(void) {
    test_manager_register_test(test_buffer_grown_size, "Renderer: how much a full buffer grows");
    test_manager_register_test(test_systems_manager_gpu_lifetime_classification, "Systems manager: classifies GPU vs CPU-persistent systems");
    test_manager_register_test(test_ymemory_renderer_usage_accounting, "Memory: tracks per-tag and aggregate renderer usage cleanly");
}
