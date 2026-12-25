#include "material_buffer_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <string.h>

#include <defines.h>
#include <renderer/material_buffer.h>

static RENDER_MATERIAL_BUFFER buffer;
// What a backend has on the GPU, filled with rubbish at first.
static u8 copies[2][MATERIAL_BUFFER_SIZE];
static u64 copy_revisions[2];

static void buffer_reset(void) {
    memset(&buffer, 0, sizeof(buffer));
    memset(copies, 0xcd, sizeof(copies));
    memset(copy_revisions, 0, sizeof(copy_revisions));
}

// Uploads as a backend does. Returns how many bytes that took.
static u64 copy_update(u32 copy) {
    u64 offset = 0, size = 0, total = 0;
    while (material_buffer_next_change(&buffer, copy_revisions[copy], &offset, &size)) {
        memcpy(copies[copy] + offset, buffer.bytes + offset, size);
        total += size;
    }
    copy_revisions[copy] = buffer.revision;
    return total;
}

static b8 copy_is_current(u32 copy, u32 place, u32 size) {
    return memcmp(copies[copy] + (u64)place * MATERIAL_BUFFER_UNIT, material_buffer_read(&buffer, place), size) == 0;
}

static u8 test_material_buffer_places(void) {
    buffer_reset();
    u32 a, b, c, d;
    expect_to_be_true(material_buffer_acquire(&buffer, 32, &a));
    expect_to_be_true(material_buffer_acquire(&buffer, 20, &b));  // Rounded up to 2 units.
    expect_to_be_true(material_buffer_acquire(&buffer, 16, &c));
    expect_should_be(0, a);
    expect_should_be(2, b);
    expect_should_be(4, c);

    // A freed place is used again if the new one fits, and starts with zeros.
    const u32 number = 7;
    material_buffer_write(&buffer, b, 16, &number, sizeof(number));
    material_buffer_release(&buffer, b, 20);
    expect_to_be_true(material_buffer_acquire(&buffer, 48, &d));
    expect_should_be(5, d);
    expect_to_be_true(material_buffer_acquire(&buffer, 32, &b));
    expect_should_be(2, b);
    expect_should_be(0, ((const u32*)material_buffer_read(&buffer, b))[4]);
    return true;
}

static u8 test_material_buffer_full(void) {
    buffer_reset();
    u32 all, more;
    expect_to_be_true(material_buffer_acquire(&buffer, MATERIAL_BUFFER_SIZE, &all));
    expect_to_be_false(material_buffer_acquire(&buffer, 16, &more));
    material_buffer_release(&buffer, all, MATERIAL_BUFFER_SIZE);
    expect_to_be_true(material_buffer_acquire(&buffer, 16, &more));
    expect_to_be_false(material_buffer_acquire(&buffer, MATERIAL_BUFFER_SIZE, &all));
    return true;
}

static u8 test_material_buffer_changes(void) {
    buffer_reset();
    u32 a, b, c;
    material_buffer_acquire(&buffer, 32, &a);
    material_buffer_acquire(&buffer, 32, &b);
    material_buffer_acquire(&buffer, 32, &c);
    // New places are uploaded even though they are zero.
    expect_should_be(96, copy_update(0));
    expect_to_be_true(copy_is_current(0, a, 96));
    expect_should_be(0, copy_update(0));

    // One number costs one unit, and the same number again nothing.
    const f32 shininess = 8.0f;
    material_buffer_write(&buffer, b, 16, &shininess, sizeof(shininess));
    expect_should_be(16, copy_update(0));
    material_buffer_write(&buffer, b, 16, &shininess, sizeof(shininess));
    expect_should_be(0, copy_update(0));

    // Across the border of two units, and two separate parts at once.
    const f32 numbers[2] = {1.0f, 2.0f};
    material_buffer_write(&buffer, a, 12, numbers, sizeof(numbers));
    material_buffer_write(&buffer, c, 0, numbers, sizeof(numbers));
    expect_should_be(48, copy_update(0));
    expect_to_be_true(copy_is_current(0, a, 96));
    return true;
}

static u8 test_material_buffer_copies(void) {
    buffer_reset();
    u32 a, b;
    material_buffer_acquire(&buffer, 32, &a);
    material_buffer_acquire(&buffer, 32, &b);
    copy_update(0);
    copy_update(1);

    // Each copy gets every change, however late it is its turn.
    f32 number = 1.0f;
    material_buffer_write(&buffer, a, 0, &number, sizeof(number));
    expect_should_be(16, copy_update(0));
    number = 2.0f;
    material_buffer_write(&buffer, b, 0, &number, sizeof(number));
    expect_should_be(16, copy_update(0));
    expect_should_be(32, copy_update(1));
    expect_to_be_true(copy_is_current(0, a, 64));
    expect_to_be_true(copy_is_current(1, a, 64));
    return true;
}

void material_buffer_register_tests(void) {
    test_manager_register_test(test_material_buffer_places, "Material buffer: places are used again and start with zeros");
    test_manager_register_test(test_material_buffer_full, "Material buffer: no room left");
    test_manager_register_test(test_material_buffer_changes, "Material buffer: only what changed is uploaded");
    test_manager_register_test(test_material_buffer_copies, "Material buffer: a copy for every frame gets all changes");
}
