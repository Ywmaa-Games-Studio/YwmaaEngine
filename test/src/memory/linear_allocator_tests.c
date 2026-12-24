#include "linear_allocator_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <defines.h>

#include <memory/linear_allocator.h>

u8 linear_allocator_should_create_and_destroy() {
    LINEAR_ALLOCATOR alloc;
    linear_allocator_create(sizeof(u64), 0, &alloc);

    expect_should_not_be(0, alloc.memory);
    expect_should_be(sizeof(u64), alloc.total_size);
    expect_should_be(0, alloc.allocated);

    linear_allocator_destroy(&alloc);

    expect_should_be(0, alloc.memory);
    expect_should_be(0, alloc.total_size);
    expect_should_be(0, alloc.allocated);

    return true;
}

u8 linear_allocator_single_allocation_all_space() {
    LINEAR_ALLOCATOR alloc;
    linear_allocator_create(sizeof(u64), 0, &alloc);

    // Single allocation.
    void* block = linear_allocator_allocate(&alloc, sizeof(u64));

    // Validate it
    expect_should_not_be(0, block);
    expect_should_be(sizeof(u64), alloc.allocated);

    linear_allocator_destroy(&alloc);

    return true;
}

u8 linear_allocator_multi_allocation_all_space() {
    u64 max_allocs = 1024;
    LINEAR_ALLOCATOR alloc;
    linear_allocator_create(sizeof(u64) * max_allocs, 0, &alloc);

    // Multiple allocations - full.
    void* block;
    for (u64 i = 0; i < max_allocs; ++i) {
        block = linear_allocator_allocate(&alloc, sizeof(u64));
        // Validate it
        expect_should_not_be(0, block);
        expect_should_be(sizeof(u64) * (i + 1), alloc.allocated);
    }

    linear_allocator_destroy(&alloc);

    return true;
}

u8 linear_allocator_multi_allocation_over_allocate() {
    u64 max_allocs = 3;
    LINEAR_ALLOCATOR alloc;
    linear_allocator_create(sizeof(u64) * max_allocs, 0, &alloc);

    // Multiple allocations - full.
    void* block;
    for (u64 i = 0; i < max_allocs; ++i) {
        block = linear_allocator_allocate(&alloc, sizeof(u64));
        // Validate it
        expect_should_not_be(0, block);
        expect_should_be(sizeof(u64) * (i + 1), alloc.allocated);
    }

    PRINT_DEBUG("Note: The following error is intentionally caused by this test.");

    // Ask for one more allocation. Should error and return 0.
    block = linear_allocator_allocate(&alloc, sizeof(u64));
    // Validate it - allocated should be unchanged.
    expect_should_be(0, block);
    expect_should_be(sizeof(u64) * (max_allocs), alloc.allocated);

    linear_allocator_destroy(&alloc);

    return true;
}

u8 linear_allocator_multi_allocation_all_space_then_free() {
    u64 max_allocs = 1024;
    LINEAR_ALLOCATOR alloc;
    linear_allocator_create(sizeof(u64) * max_allocs, 0, &alloc);

    // Multiple allocations - full.
    void* block;
    for (u64 i = 0; i < max_allocs; ++i) {
        block = linear_allocator_allocate(&alloc, sizeof(u64));
        // Validate it
        expect_should_not_be(0, block);
        expect_should_be(sizeof(u64) * (i + 1), alloc.allocated);
    }

    // Validate that pointer is reset.
    linear_allocator_free_all(&alloc);
    expect_should_be(0, alloc.allocated);

    linear_allocator_destroy(&alloc);

    return true;
}

u8 linear_allocator_blocks_are_aligned() {
    LINEAR_ALLOCATOR alloc;
    linear_allocator_create(64, 0, &alloc);

    // An odd number of u32 used to leave the next block at a multiple of 4 only.
    const u64 sizes[] = {sizeof(u32) * 3, 1, sizeof(u64), 7};
    for (u64 i = 0; i < 4; ++i) {
        u8* block = linear_allocator_allocate(&alloc, sizes[i]);
        expect_should_not_be(0, block);
        expect_should_be(0, ((u64)block) % 8);
    }
    expect_should_be(39, alloc.allocated);

    // The padding counts: 25 bytes are left, 24 of them after it.
    PRINT_DEBUG("Note: The following error is intentionally caused by this test.");
    expect_should_be(0, linear_allocator_allocate(&alloc, 25));
    expect_should_be(39, alloc.allocated);
    expect_should_not_be(0, linear_allocator_allocate(&alloc, 24));
    expect_should_be(64, alloc.allocated);

    linear_allocator_destroy(&alloc);

    return true;
}

void linear_allocator_register_tests() {
    test_manager_register_test(linear_allocator_should_create_and_destroy, "Linear allocator should create and destroy");
    test_manager_register_test(linear_allocator_single_allocation_all_space, "Linear allocator single alloc for all space");
    test_manager_register_test(linear_allocator_multi_allocation_all_space, "Linear allocator multi alloc for all space");
    test_manager_register_test(linear_allocator_multi_allocation_over_allocate, "Linear allocator try over allocate");
    test_manager_register_test(linear_allocator_multi_allocation_all_space_then_free, "Linear allocator allocated should be 0 after free_all");
    test_manager_register_test(linear_allocator_blocks_are_aligned, "Linear allocator blocks are aligned after odd sizes");
}