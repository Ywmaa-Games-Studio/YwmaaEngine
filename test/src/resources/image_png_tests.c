#include "image_png_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <defines.h>
#include <core/ymemory.h>
#include <resources/image_png.h>
#include <stdio.h>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include <vendor/stb_image.h>
#pragma clang diagnostic pop

static const char* path = "image_png_test.png";

static u8 test_image_png_round_trip(void) {
    // Larger than one block of uncompressed data (65,535 bytes).
    const u32 width = 201, height = 150;
    u8* pixels = yallocate_aligned(width * height * 4, 8, MEMORY_TAG_ARRAY);
    for (u32 i = 0; i < width * height * 4; ++i) {
        pixels[i] = (u8)(i * 7 + i / 251);
    }

    for (u32 with_alpha = 0; with_alpha < 2; ++with_alpha) {
        expect_to_be_true(image_png_write(path, width, height, pixels, (b8)with_alpha));
        i32 read_width = 0, read_height = 0, channels = 0;
        u8* read = stbi_load(path, &read_width, &read_height, &channels, 4);
        remove(path);
        expect_to_be_true(read != 0);
        expect_should_be((i32)width, read_width);
        expect_should_be((i32)height, read_height);
        expect_should_be(with_alpha ? 4 : 3, channels);
        u32 wrong = 0;
        for (u32 i = 0; i < width * height * 4; ++i) {
            u8 expected = i % 4 == 3 && !with_alpha ? 255 : pixels[i];
            wrong += read[i] != expected;
        }
        stbi_image_free(read);
        expect_should_be(0, wrong);
    }
    yfree(pixels);
    return true;
}

static u8 test_image_png_rejects_empty(void) {
    u8 pixel[4] = {0};
    expect_to_be_false(image_png_write(path, 0, 1, pixel, true));
    expect_to_be_false(image_png_write(path, 1, 1, 0, true));
    return true;
}

void image_png_register_tests(void) {
    test_manager_register_test(test_image_png_round_trip, "PNG: a written picture reads back the same");
    test_manager_register_test(test_image_png_rejects_empty, "PNG: pictures without pixels are refused");
}
