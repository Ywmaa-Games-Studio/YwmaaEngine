#include "shader_cache_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <renderer/shader_cache.h>
#include <stdio.h>
#include <string.h>

#define TEST_FOLDER ".zig-cache/shader_cache_test"

static b8 test_begin(void) {
    if (!vfs_mount("cache", TEST_FOLDER, false)) return false;
    shader_cache_clear();
    return true;
}

static SHADER_CACHE_SOURCE source_make(void) {
    static const u32 bindings[] = {0, 1, 2, 3};
    return (SHADER_CACHE_SOURCE){.text = "fn vs_main() {}", .entry_point = "vs_main", .stage = 0, .spirv_minor = 5, .compiler = "naga 1", .bindings = bindings, .bindings_size = sizeof(bindings)};
}

static b8 entry_is(const char* path, CONTENT_HASH key, const char* expected) {
    u64 size = 0;
    char* bytes = shader_cache_read(path, key, &size);
    const b8 is_same = expected ? bytes && size == strlen(expected) && memcmp(bytes, expected, size) == 0 : !bytes && size == 0;
    yfree(bytes);
    return is_same;
}

// Everything that changes the SPIR-V changes the key.
static u8 test_shader_cache_source_keys(void) {
    const u32 other_bindings[] = {0, 1, 2, 4};
    SHADER_CACHE_SOURCE sources[8];
    for (u32 i = 0; i < 8; ++i) sources[i] = source_make();
    sources[1].text = "fn vs_main() { }";
    sources[2].entry_point = "fs_main";
    sources[3].stage = 1;
    sources[4].spirv_minor = 6;
    sources[5].compiler = "naga 2";
    sources[6].bindings = other_bindings;
    sources[7].bindings_size = 0;
    for (u32 a = 0; a < 8; ++a) {
        for (u32 b = 0; b < 8; ++b) expect_to_be_true(content_hash_same(shader_cache_source_key(&sources[a]), shader_cache_source_key(&sources[b])) == (a == b));
    }
    // What is in one text can't pass for what is in another.
    SHADER_CACHE_SOURCE moved = source_make(), other = source_make();
    moved.compiler = "ab", moved.entry_point = "c";
    other.compiler = "a", other.entry_point = "bc";
    expect_to_be_false(content_hash_same(shader_cache_source_key(&moved), shader_cache_source_key(&other)));
    // Texts from another place in memory are the same.
    char text[64];
    snprintf(text, sizeof(text), "%s", source_make().text);
    sources[0].text = text;
    const SHADER_CACHE_SOURCE same = source_make();
    expect_to_be_true(content_hash_same(shader_cache_source_key(&sources[0]), shader_cache_source_key(&same)));
    return true;
}

static u8 test_shader_cache_reads_what_was_written(void) {
    expect_to_be_true(test_begin());
    const SHADER_CACHE_SOURCE source = source_make();
    const CONTENT_HASH key = shader_cache_source_key(&source);
    char path[SHADER_CACHE_PATH_MAX];
    shader_cache_source_path(key, path);
    expect_to_be_true(entry_is(path, key, 0));
    expect_to_be_true(shader_cache_write(path, key, "words", 5));
    expect_to_be_true(entry_is(path, key, "words"));
    expect_to_be_true(shader_cache_write(path, key, "other words", 11));
    expect_to_be_true(entry_is(path, key, "other words"));
    shader_cache_clear();
    expect_to_be_true(entry_is(path, key, 0));
    return true;
}

// Each byte that is wrong, each end that is missing, and what isn't a cache file at all.
static u8 test_shader_cache_broken_files(void) {
    expect_to_be_true(test_begin());
    const SHADER_CACHE_SOURCE source = source_make();
    const CONTENT_HASH key = shader_cache_source_key(&source);
    char path[SHADER_CACHE_PATH_MAX];
    shader_cache_source_path(key, path);
    expect_to_be_true(shader_cache_write(path, key, "words of SPIR-V", 15));
    u64 size = 0;
    u8* file = filesystem_read_file(path, &size);
    expect_to_be_true(file != 0);
    for (u64 i = 0; i < size; ++i) {
        file[i] ^= 0x10;
        expect_to_be_true(filesystem_write_file(path, file, size));
        expect_to_be_true(entry_is(path, key, 0));
        file[i] ^= 0x10;
        expect_to_be_true(filesystem_write_file(path, file, i));
        expect_to_be_true(entry_is(path, key, 0));
    }
    // More than there should be.
    u8 longer[128] = {0};
    expect_to_be_true(size < sizeof(longer));
    memcpy(longer, file, size);
    expect_to_be_true(filesystem_write_file(path, longer, size + 1));
    expect_to_be_true(entry_is(path, key, 0));
    // And it can be made again.
    expect_to_be_true(filesystem_write_file(path, file, size));
    expect_to_be_true(entry_is(path, key, "words of SPIR-V"));
    // The entry of something else under this name.
    CONTENT_HASH other = key;
    other.hi++;
    expect_to_be_true(entry_is(path, other, 0));
    yfree(file);
    shader_cache_clear();
    return true;
}

// The file of a GPU has one name, and only the driver that made it gets it back.
static u8 test_shader_cache_devices(void) {
    expect_to_be_true(test_begin());
    const SHADER_CACHE_DEVICE device = {.vendor = 0x5143, .device = 0x43050a01, .driver_version = 7, .cache_id = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16}};
    char path[SHADER_CACHE_PATH_MAX], other_path[SHADER_CACHE_PATH_MAX];
    shader_cache_device_path(&device, path);
    expect_to_be_true(shader_cache_write(path, shader_cache_device_key(&device), "pipelines", 9));
    expect_to_be_true(entry_is(path, shader_cache_device_key(&device), "pipelines"));

    SHADER_CACHE_DEVICE newer = device, other_id = device, other_gpu = device;
    newer.driver_version = 8;
    other_id.cache_id[15] = 0;
    other_gpu.device++;
    shader_cache_device_path(&newer, other_path);
    expect_to_be_true(strcmp(path, other_path) == 0);
    expect_to_be_true(entry_is(path, shader_cache_device_key(&newer), 0));
    expect_to_be_true(entry_is(path, shader_cache_device_key(&other_id), 0));
    expect_to_be_true(entry_is(path, shader_cache_device_key(&other_gpu), 0));
    shader_cache_device_path(&other_gpu, other_path);
    expect_to_be_false(strcmp(path, other_path) == 0);

    // Vulkan's own header, before a driver sees the bytes.
    u32 bytes[10] = {32, 1, device.vendor, device.device};
    memcpy(bytes + 4, device.cache_id, sizeof(device.cache_id));
    expect_to_be_true(shader_cache_pipelines_fit(bytes, sizeof(bytes), &device));
    expect_to_be_true(shader_cache_pipelines_fit(bytes, 32, &device));
    expect_to_be_false(shader_cache_pipelines_fit(bytes, 31, &device));
    expect_to_be_false(shader_cache_pipelines_fit(bytes, 0, &device));
    expect_to_be_false(shader_cache_pipelines_fit(bytes, sizeof(bytes), &other_id));
    expect_to_be_false(shader_cache_pipelines_fit(bytes, sizeof(bytes), &other_gpu));
    for (u32 i = 0; i < 2; ++i) {
        const u32 before = bytes[i];
        bytes[i] = 1000;
        expect_to_be_false(shader_cache_pipelines_fit(bytes, sizeof(bytes), &device));
        bytes[i] = before;
    }
    shader_cache_clear();
    return true;
}

static void count_file(const char* name, b8 is_folder, void* user) {
    (void)name;
    if (!is_folder) ++*(u32*)user;
}

static u8 test_shader_cache_trims(void) {
    expect_to_be_true(test_begin());
    SHADER_CACHE_SOURCE source = source_make();
    char path[SHADER_CACHE_PATH_MAX];
    for (u32 i = 0; i < 6; ++i) {
        source.spirv_minor = i;
        const CONTENT_HASH key = shader_cache_source_key(&source);
        shader_cache_source_path(key, path);
        expect_to_be_true(shader_cache_write(path, key, "words", 5));
    }
    expect_to_be_true(filesystem_write_file(SHADER_CACHE_FOLDER "/notes.txt", "mine", 4));
    expect_to_be_true(filesystem_write_file(SHADER_CACHE_FOLDER "/1_2.pipelines", "mine", 4));
    u32 count = 0;
    shader_cache_trim(6);
    filesystem_list(SHADER_CACHE_FOLDER, count_file, &count);
    expect_should_be(8, count);
    shader_cache_trim(2);
    count = 0;
    filesystem_list(SHADER_CACHE_FOLDER, count_file, &count);
    expect_should_be(4, count);
    shader_cache_clear();
    count = 0;
    filesystem_list(SHADER_CACHE_FOLDER, count_file, &count);
    expect_should_be(1, count);
    expect_to_be_true(filesystem_remove(SHADER_CACHE_FOLDER "/notes.txt"));
    return true;
}

void shader_cache_register_tests(void) {
    test_manager_register_test(test_shader_cache_source_keys, "Shader cache: another text, naga, SPIR-V version, stage or binding is another entry");
    test_manager_register_test(test_shader_cache_reads_what_was_written, "Shader cache: what was written is read, and can be replaced and cleared");
    test_manager_register_test(test_shader_cache_broken_files, "Shader cache: a file with a wrong byte or a missing end counts as not there");
    test_manager_register_test(test_shader_cache_devices, "Shader cache: another driver or GPU doesn't get the pipelines");
    test_manager_register_test(test_shader_cache_trims, "Shader cache: the oldest SPIR-V goes, files of others stay");
}
