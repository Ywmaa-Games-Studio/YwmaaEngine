#include "texture_compress_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <defines.h>
#include <core/ymemory.h>
#include <io/filesystem.h>
#include <resources/resource_types.h>
#include <resources/texture_compress.h>
#include <resources/texture_file.h>

#include <stdio.h>
#include <stdlib.h>

static u8 test_texture_format_sizes(void) {
    expect_should_be(16 * 16 * 4, texture_format_level_size(TEXTURE_FORMAT_RGBA8, 16, 16));
    expect_should_be(16 * 16, texture_format_level_size(TEXTURE_FORMAT_BC7, 16, 16));
    // Whole blocks, also for the small levels: 8x4, 4x2, 2x1, 1x1
    expect_should_be((2 + 1 + 1 + 1) * 16, texture_format_chain_size(TEXTURE_FORMAT_ASTC_4X4, 8, 4, 4));
    return true;
}

// The bits of a block from the lowest one of its first byte on.
static u32 bits_get(const u8* block, u32 start, u32 count) {
    u32 value = 0;
    for (u32 i = 0; i < count; ++i) {
        value |= (u32)((block[(start + i) / 8] >> ((start + i) % 8)) & 1) << i;
    }
    return value;
}

// Decodes BC7's mode 6 only: 7 bits per channel and a shared lowest bit for two colors, and 4 bits for each pixel.
static b8 bc7_mode6_decode(const u8* block, u8 out_pixels[64]) {
    const u32 weights[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};
    if (bits_get(block, 0, 7) != 64) {
        return false;
    }
    u32 colors[2][4];
    for (u32 channel = 0; channel < 4; ++channel) {
        for (u32 end = 0; end < 2; ++end) {
            colors[end][channel] = bits_get(block, 7 + channel * 14 + end * 7, 7) << 1 | bits_get(block, 63 + end, 1);
        }
    }
    u32 position = 65;
    for (u32 i = 0; i < 16; ++i) {
        const u32 count = i == 0 ? 3 : 4;
        const u32 weight = weights[bits_get(block, position, count)];
        position += count;
        for (u32 channel = 0; channel < 4; ++channel) {
            out_pixels[i * 4 + channel] = (u8)((colors[0][channel] * (64 - weight) + colors[1][channel] * weight + 32) >> 6);
        }
    }
    return true;
}

static u8 test_texture_compress_bc7_gradient(void) {
    u8 pixels[64];
    for (u32 i = 0; i < 16; ++i) {
        pixels[i * 4 + 0] = (u8)(40 + i * 10);
        pixels[i * 4 + 1] = (u8)(200 - i * 5);
        pixels[i * 4 + 2] = (u8)(90 + i * 2);
        pixels[i * 4 + 3] = 255;
    }
    u8 block[TEXTURE_BLOCK_SIZE];
    u8 decoded[64];
    texture_compress_block(TEXTURE_FORMAT_BC7, pixels, block);
    expect_to_be_true(bc7_mode6_decode(block, decoded));
    for (u32 i = 0; i < 64; ++i) {
        const i32 difference = (i32)decoded[i] - pixels[i];
        expect_to_be_true(difference >= -5 && difference <= 5);
        if (i % 4 == 3) {
            expect_to_be_true(decoded[i] >= 254);  // the lowest bit is shared with the colors
        }
    }
    return true;
}

static u8 test_texture_compress_astc_one_color(void) {
    u8 pixels[64];
    for (u32 i = 0; i < 16; ++i) {
        pixels[i * 4 + 0] = 10;
        pixels[i * 4 + 1] = 128;
        pixels[i * 4 + 2] = 255;
        pixels[i * 4 + 3] = 77;
    }
    // A block of one color has a mark, no area, and 16 bits per channel.
    const u8 expected[TEXTURE_BLOCK_SIZE] = {0xfc, 0xfd, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 10, 10, 128, 128, 255, 255, 77, 77};
    u8 block[TEXTURE_BLOCK_SIZE];
    texture_compress_block(TEXTURE_FORMAT_ASTC_4X4, pixels, block);
    for (u32 i = 0; i < TEXTURE_BLOCK_SIZE; ++i) {
        expect_should_be(expected[i], block[i]);
    }
    return true;
}

static u8 test_texture_file(void) {
    const char* folder = "texture_file_test/a";
    char path[256];
    texture_file_path(path, sizeof(path), ".", folder, "wall", TEXTURE_FORMAT_BC7);
    remove(path);

    u8 blocks[5 * TEXTURE_BLOCK_SIZE];
    for (u32 i = 0; i < sizeof(blocks); ++i) {
        blocks[i] = (u8)(i * 7);
    }
    IMAGE_RESOURCE_DATA image = {.channel_count = 4, .width = 8, .height = 4, .mip_levels = 4, .format = TEXTURE_FORMAT_BC7, .has_transparency = true, .pixels = blocks};
    const TEXTURE_FILE_SOURCE source = texture_file_source((const u8*)"an image file", 13);
    const TEXTURE_FILE_SOURCE changed = texture_file_source((const u8*)"an image filf", 13);
    expect_should_not_be(source.hash, changed.hash);

    IMAGE_RESOURCE_DATA read = {0};
    expect_to_be_false(texture_file_read(path, TEXTURE_FORMAT_BC7, &source, &read));
    expect_to_be_true(texture_file_write(path, &image, source));
    expect_to_be_true(texture_file_write(path, &image, source));  // replaces the first
    expect_to_be_false(texture_file_read(path, TEXTURE_FORMAT_BC7, &changed, &read));
    expect_to_be_false(texture_file_read(path, TEXTURE_FORMAT_ASTC_4X4, &source, &read));
    expect_to_be_true(texture_file_read(path, TEXTURE_FORMAT_BC7, 0, &read));
    free(read.pixels);
    expect_to_be_true(texture_file_read(path, TEXTURE_FORMAT_BC7, &source, &read));
    expect_should_be(8, read.width);
    expect_should_be(4, read.height);
    expect_should_be(4, read.mip_levels);
    expect_should_be(TEXTURE_FORMAT_BC7, read.format);
    expect_to_be_true(read.has_transparency);
    for (u32 i = 0; i < sizeof(blocks); ++i) {
        expect_should_be(blocks[i], read.pixels[i]);
    }
    free(read.pixels);

    // One that was cut off.
    FILE_HANDLE file;
    u64 written = 0;
    expect_to_be_true(filesystem_open(path, FILE_MODE_WRITE, true, &file));
    expect_to_be_true(filesystem_write(&file, 20, blocks, &written));
    filesystem_close(&file);
    expect_to_be_false(texture_file_read(path, TEXTURE_FORMAT_BC7, 0, &read));

    remove(path);
    remove(folder);
    remove("texture_file_test");
    return true;
}

void texture_compress_register_tests(void) {
    test_manager_register_test(test_texture_format_sizes, "Compressed textures: sizes in whole blocks");
    test_manager_register_test(test_texture_compress_bc7_gradient, "Compressed textures: a BC7 block is close to its pixels");
    test_manager_register_test(test_texture_compress_astc_one_color, "Compressed textures: an ASTC block of one color is exact");
    test_manager_register_test(test_texture_file, "Compressed textures: files belong to one version of an image");
}
