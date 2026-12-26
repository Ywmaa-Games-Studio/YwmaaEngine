#include "picked_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <core/event.h>
#include <core/ymemory.h>
#include <io/file_read_async.h>
#include <io/filesystem.h>
#include <io/picked.h>
#include <platform/platform.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

//START A phone that keeps files in memory
#define FILES_MAX 16
static struct {
    struct {
        char name[64];
        char content[64];
    } files[FILES_MAX];
    u32 count, released, removed, lists;
    b8 cant_list, cant_save;
    u32 write_node;
} fake;

static u64 fake_file(const char* name, const char* content) {
    snprintf(fake.files[fake.count].name, 64, "%s", name);
    snprintf(fake.files[fake.count].content, 64, "%s", content);
    return ++fake.count;
}
static void* fake_read(u64 reference, const char* path) {
    FILE* file = tmpfile();
    fputs(fake.files[reference - 1].content, file);
    rewind(file);
    return file;
}
static void* fake_write(u32 node, u64 reference, const char* path) {
    fake.write_node = node;
    return fake.cant_save ? 0 : tmpfile();
}
static b8 fake_create(u64 parent, const char* name, b8 is_folder, u64* out_reference) {
    *out_reference = fake_file(name, "");
    return true;
}
static b8 fake_remove(u64 reference) {
    fake.removed++;
    return true;
}
static b8 fake_list(u32 node, u64 reference) {
    fake.lists++;
    if (fake.cant_list) return false;
    picked_add(node, &(PICKED_ITEM){.name = "late.txt", .reference = fake_file("late.txt", "late"), .size = 4});
    return true;
}
static void fake_release(u64 reference) { fake.released++; }
static const PICKED_BACKEND fake_phone = {fake_read, fake_write, fake_create, fake_remove, fake_list, fake_release};
//END A phone that keeps files in memory

static struct {
    u32 saves, save_result, reads, read_request, is_read;
    u64 read_bytes;
    char path[256];
    u32 cancels_too;
} seen;

static b8 on_file(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    if (code == EVENT_CODE_FILE_SAVED) {
        seen.saves++;
        seen.save_result = context.data.u32[0];
        snprintf(seen.path, sizeof(seen.path), "%s", filesystem_saved_path_get());
        return false;
    }
    seen.reads++;
    seen.read_request = context.data.u32[0];
    seen.is_read = context.data.u32[1];
    seen.read_bytes = context.data.u64[1];
    if (seen.cancels_too) filesystem_read_cancel(seen.cancels_too);
    return false;
}

static void* events;
static u64 events_size;

static void begin(void) {
    yzero_memory(&fake, sizeof(fake));
    yzero_memory(&seen, sizeof(seen));
    event_system_init(&events_size, 0, 0);
    events = yallocate_aligned(events_size, 16, MEMORY_TAG_ENGINE);
    yzero_memory(events, events_size);
    event_system_init(&events_size, events, 0);
    event_register(EVENT_CODE_FILE_SAVED, 0, on_file);
    event_register(EVENT_CODE_FILE_READ, 0, on_file);
    picked_start(&fake_phone);
}

static void end(void) {
    file_reads_stop();
    picked_stop();
    event_system_shutdown(events);
    yfree(events);
}

static b8 text_is(const char* path, const char* text) {
    u64 size = 0;
    char* content = filesystem_read_file(path, &size);
    const b8 is_same = content && size == strlen(text) && strcmp(content, text) == 0;
    if (content) yfree(content);
    return is_same;
}

static u8 test_files(void) {
    begin();
    char path[256];
    const u32 node = picked_add(0, &(PICKED_ITEM){.name = "صورة جديدة.png", .reference = fake_file("a", "hello"), .size = 5});
    expect_should_be(strlen("picked://1/صورة جديدة.png"), picked_path_get(node, path, sizeof(path)));
    expect_should_be(0, strcmp(path, "picked://1/صورة جديدة.png"));
    expect_should_be(strlen(path), picked_path_get(node, 0, 0));
    expect_to_be_true(filesystem_is_picked(path));
    expect_to_be_false(filesystem_is_picked("/home/me/a.png"));
    expect_to_be_true(filesystem_exists(path));
    expect_to_be_true(text_is(path, "hello"));
    u64 size = 0;
    expect_to_be_true(filesystem_file_size(path, &size));
    expect_should_be(5, size);

    // The same name twice, and one with a slash.
    const u32 other = picked_add(0, &(PICKED_ITEM){.name = "a/b.txt", .reference = fake_file("b", "other"), .size = 5, .is_writable = true});
    char other_path[256];
    picked_path_get(other, other_path, sizeof(other_path));
    expect_should_be(0, strcmp(other_path, "picked://2/a_b.txt"));
    expect_to_be_true(text_is(other_path, "other"));

    // Addresses that nobody gave.
    static const char* const wrong[] = {"picked://", "picked://1", "picked://0/a", "picked://9/a", "picked://1/other", "picked://-1/a", "picked://1/صورة جديدة.png/x",
                                        "picked://99999999999999999999/a", "picked://2/../1"};
    for (u32 i = 0; i < sizeof(wrong) / sizeof(wrong[0]); ++i) expect_to_be_false(filesystem_exists(wrong[i]));

    // What was only opened can't be written, renamed or removed.
    expect_to_be_false(filesystem_is_writable(path));
    expect_to_be_false(filesystem_write_file(path, "x", 1));
    expect_to_be_false(filesystem_rename(path, "picked://1/b"));
    expect_to_be_false(filesystem_remove(path));

    filesystem_release(path);
    expect_should_be(1, fake.released);
    expect_to_be_false(filesystem_exists(path));
    expect_to_be_true(filesystem_exists(other_path));
    end();
    return true;
}

static u8 test_saves(void) {
    begin();
    char path[256];
    const u32 node = picked_add(0, &(PICKED_ITEM){.name = "notes.txt", .reference = fake_file("notes", ""), .is_writable = true});
    picked_path_get(node, path, sizeof(path));
    expect_to_be_true(filesystem_write_file(path, "abc", 3));
    expect_should_be(node, fake.write_node);
    picked_update();
    expect_should_be(0, seen.saves);  // the system isn't done
    picked_save_ended(node, FILE_SAVE_DONE, 3);
    expect_should_be(0, seen.saves);  // it comes with the frame
    picked_update();
    picked_update();
    expect_should_be(1, seen.saves);
    expect_should_be(FILE_SAVE_DONE, seen.save_result);
    expect_should_be(0, strcmp(seen.path, path));
    expect_to_be_true(filesystem_saved_path_get() == 0);
    u64 size = 0;
    expect_to_be_true(filesystem_file_size(path, &size));
    expect_should_be(3, size);

    expect_to_be_true(filesystem_write_file(path, "abcdef", 6));
    picked_save_ended(node, FILE_SAVE_FAILED, 6);
    picked_update();
    expect_should_be(2, seen.saves);
    expect_should_be(FILE_SAVE_FAILED, seen.save_result);

    // It fails at once: then there is no event.
    fake.cant_save = true;
    expect_to_be_false(filesystem_write_file(path, "abc", 3));
    picked_update();
    expect_should_be(2, seen.saves);
    FILE_HANDLE file;
    expect_to_be_false(filesystem_open(path, FILE_MODE_READ | FILE_MODE_WRITE, true, &file));
    end();
    return true;
}

static b8 count_entry(const FILESYSTEM_ENTRY* entry, void* user) {
    char* names = user;
    strcat(names, entry->name);
    strcat(names, entry->is_folder ? "/ " : " ");
    return true;
}

static u8 test_folders(void) {
    begin();
    const u32 root = picked_add(0, &(PICKED_ITEM){.name = "Pictures", .reference = fake_file("Pictures", ""), .is_folder = true, .is_listed = true, .is_writable = true});
    const u32 year = picked_add(root, &(PICKED_ITEM){.name = "2026", .reference = fake_file("2026", ""), .is_folder = true, .is_listed = true});
    picked_add(year, &(PICKED_ITEM){.name = "a b.png", .reference = fake_file("a b.png", "png"), .size = 3});
    picked_add(root, &(PICKED_ITEM){.name = "later", .reference = fake_file("later", ""), .is_folder = true});
    char names[256] = "";
    expect_to_be_true(filesystem_visit("picked://1/Pictures", count_entry, names));
    expect_should_be(0, strcmp(names, "2026/ later/ "));
    expect_to_be_true(text_is("picked://1/Pictures/2026/a b.png", "png"));
    expect_to_be_true(text_is("picked://1/Pictures/./2026//a b.png", "png"));
    expect_to_be_false(filesystem_exists("picked://1/Pictures/2026/b.png"));
    expect_to_be_false(filesystem_open("picked://1/Pictures/2026", FILE_MODE_READ, true, &(FILE_HANDLE){0}));
    expect_should_be(0, fake.lists);

    // A folder that wasn't read yet is read once, when something in it is asked for.
    fake.cant_list = true;
    expect_to_be_false(filesystem_exists("picked://1/Pictures/later/late.txt"));
    fake.cant_list = false;
    expect_to_be_true(text_is("picked://1/Pictures/later/late.txt", "late"));
    expect_to_be_true(filesystem_exists("picked://1/Pictures/later/late.txt"));
    expect_should_be(2, fake.lists);

    // Writing makes the folders it needs, and each only once.
    expect_to_be_true(filesystem_write_file("picked://1/Pictures/new/أ ب/c.txt", "c", 1));
    picked_save_ended(fake.write_node, FILE_SAVE_DONE, 1);
    picked_update();
    expect_should_be(0, strcmp(seen.path, "picked://1/Pictures/new/أ ب/c.txt"));
    const u32 made = fake.count;
    expect_to_be_true(filesystem_write_file("picked://1/Pictures/new/أ ب/c.txt", "d", 1));
    picked_save_ended(fake.write_node, FILE_SAVE_DONE, 1);
    expect_should_be(made, fake.count);
    expect_to_be_true(filesystem_folder_create("picked://1/Pictures/empty"));
    expect_to_be_false(filesystem_folder_create("picked://1/Pictures/empty"));
    expect_to_be_false(filesystem_folder_create("picked://1/Pictures/no/no"));

    expect_to_be_false(filesystem_remove("picked://1/Pictures"));
    expect_to_be_false(filesystem_remove("picked://1/Pictures/2026"));  // it isn't empty
    expect_to_be_true(filesystem_remove("picked://1/Pictures/2026/a b.png"));
    expect_to_be_false(filesystem_exists("picked://1/Pictures/2026/a b.png"));
    expect_to_be_true(filesystem_remove("picked://1/Pictures/2026"));
    expect_should_be(2, fake.removed);
    filesystem_release("picked://1/Pictures/new");  // only all of it
    expect_should_be(0, fake.released);
    filesystem_release("picked://1/Pictures");
    expect_to_be_true(fake.released > 5);
    expect_to_be_false(filesystem_exists("picked://1/Pictures"));

    // One that can only be read.
    picked_add(0, &(PICKED_ITEM){.name = "Music", .reference = fake_file("Music", ""), .is_folder = true, .is_listed = true});
    char path[64];
    snprintf(path, sizeof(path), "picked://%u/Music", (u32)strtoul(seen.path + 9, 0, 10));
    for (u32 i = 1; i < 32 && !filesystem_exists(path); ++i) snprintf(path, sizeof(path), "picked://%u/Music", i);
    expect_to_be_true(filesystem_exists(path));
    expect_to_be_false(filesystem_is_writable(path));
    strcat(path, "/a.txt");
    expect_to_be_false(filesystem_write_file(path, "a", 1));
    end();
    return true;
}

static void reads_wait(u32 count) {
    const f64 start = platform_get_absolute_time();
    while (seen.reads < count && platform_get_absolute_time() - start < 5.0) {
        file_reads_update();
        platform_sleep(1);
    }
}

static u8 test_async_reads(void) {
    begin();
    // Bigger than one piece of the thread.
    const u64 size = 9u * 1024 * 1024 + 7;
    u8* bytes = malloc(size);
    u8* read = calloc(1, size + 1);
    for (u64 i = 0; i < size; ++i) bytes[i] = (u8)(i * 31 + (i >> 13));
    char path[256];
    snprintf(path, sizeof(path), "%s/ywmaa_read_async_%llu.bin", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (unsigned long long)(u64)bytes);
    expect_to_be_true(filesystem_write_file(path, bytes, size));
    u64 known = 0;
    expect_to_be_true(filesystem_file_size(path, &known));
    expect_should_be(size, known);

    u32 request = 0;
    expect_to_be_true(filesystem_read_async(path, 0, size, read, &request));
    expect_should_be(0, seen.reads);  // only with a frame
    reads_wait(1);
    expect_should_be(1, seen.reads);
    expect_should_be(request, seen.read_request);
    expect_should_be(1, seen.is_read);
    expect_should_be(size, seen.read_bytes);
    expect_should_be(0, memcmp(read, bytes, size));

    // A part in the middle, and one over the end.
    u8 part[100];
    filesystem_read_async(path, 5000000, 100, part, 0);
    reads_wait(2);
    expect_should_be(0, memcmp(part, bytes + 5000000, 100));
    filesystem_read_async(path, size - 10, 100, part, 0);
    reads_wait(3);
    expect_should_be(1, seen.is_read);
    expect_should_be(10, seen.read_bytes);

    filesystem_read_async("/nowhere/at/all", 0, 10, part, 0);
    reads_wait(4);
    expect_should_be(4, seen.reads);
    expect_should_be(0, seen.is_read);

    // Files the user chose go the same way.
    picked_add(0, &(PICKED_ITEM){.name = "a.txt", .reference = fake_file("a", "hello"), .size = 5});
    memset(part, 0, sizeof(part));
    filesystem_read_async("picked://1/a.txt", 1, 100, part, 0);
    reads_wait(5);
    expect_should_be(4, seen.read_bytes);
    expect_should_be(0, strcmp((char*)part, "ello"));

    // Cancelled: no event, and the memory stays as it is.
    memset(read, 0xCC, size);
    filesystem_read_async(path, 0, size, read, &request);
    filesystem_read_cancel(request);
    const u8 first = read[size - 1];
    filesystem_read_async(path, 0, 100, part, &request);
    reads_wait(6);
    expect_should_be(6, seen.reads);
    expect_should_be(request, seen.read_request);
    expect_should_be(first, read[size - 1]);
    // From inside the event of another one.
    filesystem_read_async(path, 0, 100, part, 0);
    filesystem_read_async(path, 0, 100, part, &seen.cancels_too);
    reads_wait(7);
    platform_sleep(30);
    file_reads_update();
    expect_should_be(7, seen.reads);
    // The program ends while it is read.
    seen.cancels_too = 0;
    filesystem_read_async(path, 0, size, read, 0);
    end();
    platform_sleep(20);
    filesystem_remove(path);
    free(bytes);
    free(read);
    return true;
}

void picked_register_tests(void) {
    test_manager_register_test(test_files, "Chosen files: addresses, reading, and what can't be done");
    test_manager_register_test(test_saves, "Chosen files: a save is over when the system says so");
    test_manager_register_test(test_folders, "Chosen folders: listing, new files, reading later, removing");
    test_manager_register_test(test_async_reads, "Asynchronous reads: big files, parts, errors, cancelling");
}
