#include "vfs_pak_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <core/ythread.h>
#include <data_structures/darray.h>
#include <io/filesystem.h>
#include <io/vfs.h>
#include <io/vfs_pak.h>

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PAK_TEST_DIR ".zig-cache/vfs_pak_test"

typedef struct TEST_PAK_ITEM {
    const char* rel_path;
    const u8* data;
    u64 size;
    ASSET_ID id;
    b8 compress;
} TEST_PAK_ITEM;

static int cmp_test_items(const void* a, const void* b) {
    return strcmp(((const TEST_PAK_ITEM*)a)->rel_path, ((const TEST_PAK_ITEM*)b)->rel_path);
}

static u8* build_test_pak(TEST_PAK_ITEM* items, u32 count, u64* out_size) {
    if (count) qsort(items, count, sizeof(TEST_PAK_ITEM), cmp_test_items);
    char* strings = darray_create(char);
    const char nul = 0;
    darray_push(strings, nul);

    YPAK_ENTRY* entries = yallocate_aligned(sizeof(YPAK_ENTRY) * (count ? count : 1u), 8, MEMORY_TAG_RESOURCE);
    YPAK_ID_ENTRY* ids = darray_create(YPAK_ID_ENTRY);
    u8* payloads = darray_create(u8);

    for (u32 i = 0; i < count; ++i) {
        const u32 po = (u32)darray_length(strings);
        for (const char* c = items[i].rel_path;; ++c) {
            darray_push(strings, *c);
            if (!*c) break;
        }
        const u32 crc = ypak_crc32(items[i].data, items[i].size);
        u32 comp = YPAK_COMPRESS_NONE;
        const u8* src = items[i].data;
        u64 stored = items[i].size;
        u8* cbuf = 0;
        if (items[i].compress && items[i].size > 0) {
            const u64 bound = ypak_lz4_compress_bound(items[i].size);
            cbuf = yallocate(bound, MEMORY_TAG_RESOURCE);
            u64 csize = 0;
            if (ypak_lz4_compress(items[i].data, items[i].size, cbuf, bound, &csize) && csize < items[i].size) {
                comp = YPAK_COMPRESS_LZ4;
                src = cbuf;
                stored = csize;
            }
        }
        const u8 zero = 0;
        while (darray_length(payloads) % 16 != 0) darray_push(payloads, zero);
        const u64 off = darray_length(payloads);
        for (u64 b = 0; b < stored; ++b) darray_push(payloads, src[b]);
        entries[i] = (YPAK_ENTRY){
            .id = items[i].id,
            .path_offset = po,
            .asset_type = ASSET_TYPE_NONE,
            .data_offset = off,
            .stored_size = stored,
            .uncompressed_size = items[i].size,
            .compression = comp,
            .crc32 = crc,
        };
        if (asset_id_is_valid(items[i].id)) {
            const YPAK_ID_ENTRY ide = {.id = items[i].id, .entry_index = i, .source_entry_index = YPAK_NONE_INDEX};
            darray_push(ids, ide);
        }
        yfree(cbuf);
    }

    const u32 id_count = (u32)darray_length(ids);
    const u64 strings_sz = darray_length(strings);
    const u64 entries_sz = sizeof(YPAK_ENTRY) * count;
    const u64 ids_sz = sizeof(YPAK_ID_ENTRY) * id_count;
    const u64 payload_sz = darray_length(payloads);

    const u64 entries_off = sizeof(YPAK_HEADER);
    const u64 ids_off = entries_off + entries_sz;
    const u64 strings_off = ids_off + ids_sz;
    const u64 data_base = (strings_off + strings_sz + 15ULL) & ~15ULL;
    const u64 total = data_base + payload_sz;
    for (u32 i = 0; i < count; ++i) entries[i].data_offset += data_base;

    YPAK_HEADER h = {
        .magic = YPAK_MAGIC,
        .version = YPAK_VERSION,
        .target = ASSET_TARGET_PC,
        .entry_count = count,
        .id_entry_count = id_count,
        .entries_offset = entries_off,
        .id_table_offset = ids_off,
        .strings_offset = strings_off,
        .strings_size = strings_sz,
        .total_file_size = total,
    };
    u8* buf = yallocate_aligned(total, 16, MEMORY_TAG_RESOURCE);
    memcpy(buf, &h, sizeof(h));
    if (entries_sz) memcpy(buf + entries_off, entries, entries_sz);
    if (ids_sz) memcpy(buf + ids_off, ids, ids_sz);
    memcpy(buf + strings_off, strings, strings_sz);
    if (payload_sz) memcpy(buf + data_base, payloads, payload_sz);

    yfree(entries);
    darray_destroy(ids);
    darray_destroy(strings);
    darray_destroy(payloads);
    *out_size = total;
    return buf;
}

static u8 lz4_round_trip_and_corruption(void) {
    // Empty
    u64 csize = 0;
    expect_to_be_true(ypak_lz4_compress(0, 0, 0, 0, &csize));
    expect_should_be(0, csize);
    expect_to_be_true(ypak_lz4_decompress(0, 0, 0, 0));

    // 1 byte
    const u8 one = 0x5Au;
    u8 out_one = 0;
    u8 cbuf_small[32];
    expect_to_be_true(ypak_lz4_compress(&one, 1, cbuf_small, sizeof(cbuf_small), &csize));
    expect_to_be_true(ypak_lz4_decompress(cbuf_small, csize, &out_one, 1));
    expect_should_be(one, out_one);

    // Repetitive 64 KiB
    const u64 rep_sz = 65536u;
    u8* rep = yallocate(rep_sz, MEMORY_TAG_ARRAY);
    for (u64 i = 0; i < rep_sz; ++i) rep[i] = (u8)((i % 13u) + 'A');
    const u64 bound = ypak_lz4_compress_bound(rep_sz);
    u8* comp = yallocate(bound, MEMORY_TAG_ARRAY);
    u8* dec = yallocate(rep_sz, MEMORY_TAG_ARRAY);
    expect_to_be_true(ypak_lz4_compress(rep, rep_sz, comp, bound, &csize));
    expect_to_be_true(csize < rep_sz / 10u);
    expect_to_be_true(ypak_lz4_decompress(comp, csize, dec, rep_sz));
    expect_should_be(0, memcmp(rep, dec, rep_sz));

    // Corrupted inputs rejected safely.
    expect_to_be_false(ypak_lz4_decompress(comp, csize - 1, dec, rep_sz));
    expect_to_be_false(ypak_lz4_decompress(comp, csize, dec, rep_sz + 1));
    expect_to_be_false(ypak_lz4_decompress(comp, csize, dec, rep_sz - 1));
    const u8 bad_offset[] = {0x10, 'A', 0x00, 0x00};  // offset 0
    expect_to_be_false(ypak_lz4_decompress(bad_offset, sizeof(bad_offset), dec, 16));
    const u8 bad_oob[] = {0x10, 'A', 0xFF, 0x00};  // offset > dst cursor
    expect_to_be_false(ypak_lz4_decompress(bad_oob, sizeof(bad_oob), dec, 16));

    // Incompressible pseudo-random 8 KiB
    const u64 rnd_sz = 8192u;
    u8* rnd = yallocate(rnd_sz, MEMORY_TAG_ARRAY);
    u32 rng = 0x12345678u;
    for (u64 i = 0; i < rnd_sz; ++i) {
        rng = rng * 1664525u + 1013904223u;
        rnd[i] = (u8)(rng >> 24);
    }
    expect_to_be_true(ypak_lz4_compress(rnd, rnd_sz, comp, bound, &csize));
    expect_to_be_true(ypak_lz4_decompress(comp, csize, dec, rnd_sz));
    expect_should_be(0, memcmp(rnd, dec, rnd_sz));

    yfree(rnd);
    yfree(dec);
    yfree(comp);
    yfree(rep);
    return true;
}

typedef struct LIST_STATE {
    char names[16][64];
    u32 count;
} LIST_STATE;

static b8 collect_entry(const FILESYSTEM_ENTRY* e, void* user) {
    LIST_STATE* s = user;
    if (s->count < 16) snprintf(s->names[s->count++], 64, "%s", e->name);
    return true;
}

static u8 pak_mount_read_seek_and_readonly(void) {
    const char* text_content = "line1\nline2\nline3\n";
    char big_text[4096];
    for (u32 i = 0; i < sizeof(big_text) - 1; ++i) big_text[i] = (char)('a' + (i % 10));
    big_text[sizeof(big_text) - 1] = 0;

    const ASSET_ID text_id = {0x11111111ULL, 0x22222222ULL};
    TEST_PAK_ITEM items[] = {
        {"dir/hello.txt", (const u8*)text_content, strlen(text_content), text_id, false},
        {"dir/big.txt", (const u8*)big_text, sizeof(big_text) - 1, ASSET_ID_NONE, true},
    };
    u64 pak_sz = 0;
    u8* pak_bytes = build_test_pak(items, 2, &pak_sz);
    filesystem_create_parent_folders(PAK_TEST_DIR "/base.ypak");
    expect_to_be_true(filesystem_write_file(PAK_TEST_DIR "/base.ypak", pak_bytes, pak_sz));

    // Mount file-backed.
    VFS_PAK* pak = vfs_pak_mount("tpak", PAK_TEST_DIR "/base.ypak", 0);
    expect_to_be_true(pak != 0);
    expect_should_be(2, vfs_pak_entry_count(pak));
    expect_to_be_true(vfs_mounts_same("tpak", "tpak"));
    expect_to_be_true(filesystem_exists("tpak://dir"));
    expect_to_be_true(filesystem_exists("tpak://dir/hello.txt"));
    expect_to_be_false(filesystem_exists("tpak://dir/missing.txt"));

    char id_path[VFS_PATH_MAX];
    expect_to_be_true(vfs_pak_find_by_id("tpak", text_id, id_path));
    expect_should_be(0, strcmp(id_path, "tpak://dir/hello.txt"));

    u64 size = 0;
    i64 mod = 123;
    expect_to_be_true(filesystem_file_info("tpak://dir/hello.txt", &size, &mod));
    expect_should_be(strlen(text_content), size);

    // Read whole file (compressed & uncompressed).
    u64 read_sz = 0;
    char* got_big = filesystem_read_file("tpak://dir/big.txt", &read_sz);
    expect_to_be_true(got_big != 0);
    expect_should_be(sizeof(big_text) - 1, read_sz);
    expect_should_be(0, memcmp(got_big, big_text, read_sz));
    yfree(got_big);

    // Streaming open, seek, tell, read_line, read_some.
    FILE_HANDLE fh;
    expect_to_be_true(filesystem_open("tpak://dir/hello.txt", FILE_MODE_READ, true, &fh));
    expect_to_be_true(fh.is_virtual);
    char line[64];
    char* lp = line;
    u64 llen = 0;
    expect_to_be_true(filesystem_read_line(&fh, sizeof(line), &lp, &llen));
    expect_should_be(0, strcmp(line, "line1\n"));
    expect_to_be_true(filesystem_seek(&fh, -6, FILE_SEEK_END));
    u64 pos = 0;
    expect_to_be_true(filesystem_tell(&fh, &pos));
    expect_should_be(12, pos);
    expect_to_be_true(filesystem_read_some(&fh, 32, line, &llen));
    line[llen] = 0;
    expect_should_be(0, strcmp(line, "line3\n"));
    filesystem_close(&fh);

    // Visit directory.
    LIST_STATE list = {0};
    expect_to_be_true(filesystem_visit("tpak://dir", collect_entry, &list));
    expect_should_be(2, list.count);

    // Reject writes cleanly.
    expect_to_be_false(filesystem_open("tpak://dir/new.txt", FILE_MODE_WRITE, true, &fh));

    vfs_pak_unmount(pak);
    expect_to_be_false(vfs_pak_has_mount("tpak"));

    // Memory-backed mount (copy_bytes = false).
    VFS_PAK* mpak = vfs_pak_mount_memory("mpak", pak_bytes, pak_sz, false, 0);
    expect_to_be_true(mpak != 0);
    char* got_mem = filesystem_read_file("mpak://dir/big.txt", &read_sz);
    expect_to_be_true(got_mem != 0);
    expect_should_be(0, memcmp(got_mem, big_text, read_sz));
    yfree(got_mem);
    vfs_pak_unmount(mpak);

    yfree(pak_bytes);
    return true;
}

static u8 pak_priority_stacking(void) {
    const char* base_a = "base_a";
    const char* base_b = "base_b";
    const char* patch_a = "patch_a";
    const char* patch_c = "patch_c";

    TEST_PAK_ITEM base_items[] = {
        {"a.txt", (const u8*)base_a, strlen(base_a), ASSET_ID_NONE, false},
        {"b.txt", (const u8*)base_b, strlen(base_b), ASSET_ID_NONE, false},
    };
    TEST_PAK_ITEM patch_items[] = {
        {"a.txt", (const u8*)patch_a, strlen(patch_a), ASSET_ID_NONE, false},
        {"c.txt", (const u8*)patch_c, strlen(patch_c), ASSET_ID_NONE, false},
    };

    u64 base_sz = 0, patch_sz = 0;
    u8* base_buf = build_test_pak(base_items, 2, &base_sz);
    u8* patch_buf = build_test_pak(patch_items, 2, &patch_sz);

    VFS_PAK* p0 = vfs_pak_mount_memory("stack", base_buf, base_sz, true, 0);
    VFS_PAK* p1 = vfs_pak_mount_memory("stack", patch_buf, patch_sz, true, 10);
    yfree(base_buf);
    yfree(patch_buf);
    expect_to_be_true(p0 && p1);

    u64 sz = 0;
    char* s = filesystem_read_file("stack://a.txt", &sz);
    expect_to_be_true(s && strcmp(s, "patch_a") == 0);
    yfree(s);
    s = filesystem_read_file("stack://b.txt", &sz);
    expect_to_be_true(s && strcmp(s, "base_b") == 0);
    yfree(s);
    s = filesystem_read_file("stack://c.txt", &sz);
    expect_to_be_true(s && strcmp(s, "patch_c") == 0);
    yfree(s);

    LIST_STATE list = {0};
    expect_to_be_true(filesystem_visit("stack://", collect_entry, &list));
    expect_should_be(3, list.count);  // a.txt deduplicated

    vfs_pak_unmount(p1);
    s = filesystem_read_file("stack://a.txt", &sz);
    expect_to_be_true(s && strcmp(s, "base_a") == 0);
    yfree(s);
    expect_to_be_false(filesystem_exists("stack://c.txt"));
    vfs_pak_unmount(p0);
    return true;
}

typedef struct WORKER_CTX {
    const char* expected_big;
    u64 expected_big_len;
    _Atomic u32 ok;
} WORKER_CTX;

static u32 pak_worker(void* user) {
    WORKER_CTX* ctx = user;
    for (u32 i = 0; i < 40; ++i) {
        u64 sz = 0;
        char* big = filesystem_read_file("mtpak://big.txt", &sz);
        if (!big || sz != ctx->expected_big_len || memcmp(big, ctx->expected_big, sz) != 0) {
            yfree(big);
            atomic_store(&ctx->ok, 0);
            return 0;
        }
        yfree(big);
    }
    return 0;
}

static u8 pak_concurrent_reads(void) {
    char big[8192];
    for (u32 i = 0; i < sizeof(big) - 1; ++i) big[i] = (char)('0' + (i % 7));
    big[sizeof(big) - 1] = 0;
    TEST_PAK_ITEM items[] = {{"big.txt", (const u8*)big, sizeof(big) - 1, ASSET_ID_NONE, true}};
    u64 pak_sz = 0;
    u8* pak_buf = build_test_pak(items, 1, &pak_sz);
    filesystem_create_parent_folders(PAK_TEST_DIR "/mt.ypak");
    expect_to_be_true(filesystem_write_file(PAK_TEST_DIR "/mt.ypak", pak_buf, pak_sz));
    yfree(pak_buf);

    VFS_PAK* pak = vfs_pak_mount("mtpak", PAK_TEST_DIR "/mt.ypak", 0);
    expect_to_be_true(pak != 0);

    WORKER_CTX ctx = {.expected_big = big, .expected_big_len = sizeof(big) - 1};
    atomic_store(&ctx.ok, 1);
    YTHREAD threads[4];
    for (u32 i = 0; i < 4; ++i) expect_to_be_true(ythread_create(pak_worker, &ctx, false, &threads[i]));
    for (u32 i = 0; i < 4; ++i) ythread_join(&threads[i]);
    expect_should_be(1, atomic_load(&ctx.ok));
    vfs_pak_unmount(pak);
    return true;
}

static u8 pak_corrupt_rejected(void) {
    const u8 garbage[64] = {1, 2, 3, 4};
    expect_to_be_true(vfs_pak_mount_memory("bad", garbage, sizeof(garbage), true, 0) == 0);
    YPAK_HEADER bad_h = {.magic = YPAK_MAGIC, .version = 999, .total_file_size = sizeof(bad_h)};
    expect_to_be_true(vfs_pak_mount_memory("bad", &bad_h, sizeof(bad_h), true, 0) == 0);
    expect_to_be_true(vfs_pak_mount("bad", PAK_TEST_DIR "/does_not_exist.ypak", 0) == 0);
    return true;
}

void vfs_pak_register_tests(void) {
    test_manager_register_test(lz4_round_trip_and_corruption, "vfs_pak: LZ4 round-trip and corrupt stream rejection");
    test_manager_register_test(pak_mount_read_seek_and_readonly, "vfs_pak: mount, read, seek, line read, visit, find_by_id, read-only");
    test_manager_register_test(pak_priority_stacking, "vfs_pak: priority-stacked patch archive override and unmount");
    test_manager_register_test(pak_concurrent_reads, "vfs_pak: concurrent multi-threaded reads");
    test_manager_register_test(pak_corrupt_rejected, "vfs_pak: corrupt and invalid archives rejected cleanly");
}
