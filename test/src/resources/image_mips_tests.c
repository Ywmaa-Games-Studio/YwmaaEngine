#include "image_mips_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <defines.h>
#include <resources/image_mips.h>

static u8 test_image_mip_sizes(void) {
    expect_should_be(1, image_mip_count(1, 1));
    expect_should_be(11, image_mip_count(1024, 1024));
    expect_should_be(4, image_mip_count(3, 8));
    expect_should_be(1, image_mip_dimension(3, 2));
    // 3x8, 1x4, 1x2, 1x1
    expect_should_be((24 + 4 + 2 + 1) * 4, image_mip_chain_size(3, 8, 4, 4));
    expect_should_be(24 * 4, image_mip_chain_size(3, 8, 4, 1));
    return true;
}

static u8 test_image_mips_average(void) {
    // 4x2, then 2x1 and 1x1, and a guard behind them.
    u8 p[(8 + 2 + 1 + 1) * 4] = {
        0, 10, 20, 255,  100, 10, 20, 255,  200, 0, 0, 255,  77, 77, 77, 0,
        0, 10, 20, 255,  100, 10, 20, 255,  200, 0, 0, 255,  77, 77, 77, 0};
    p[11 * 4] = 123;
    image_mips_generate(p, 4, 2, 3);
    const u8 expected[12] = {
        50, 10, 20, 255,
        200, 0, 0, 128,  // the transparent pixels' color doesn't count
        100, 7, 13, 192};
    for (u32 i = 0; i < 12; ++i) {
        expect_should_be(expected[i], p[8 * 4 + i]);
    }
    expect_should_be(123, p[11 * 4]);
    return true;
}

static u8 test_image_mips_odd_size(void) {
    // 3x1: the last column is left out.
    u8 p[(3 + 1) * 4] = {10, 0, 0, 255, 30, 0, 0, 255, 250, 0, 0, 255};
    image_mips_generate(p, 3, 1, 2);
    expect_should_be(20, p[12]);
    expect_should_be(255, p[15]);
    return true;
}

void image_mips_register_tests(void) {
    test_manager_register_test(test_image_mip_sizes, "Mipmaps: level count and sizes");
    test_manager_register_test(test_image_mips_average, "Mipmaps: colors are averaged by how visible they are");
    test_manager_register_test(test_image_mips_odd_size, "Mipmaps: odd sizes stay inside the image");
}
