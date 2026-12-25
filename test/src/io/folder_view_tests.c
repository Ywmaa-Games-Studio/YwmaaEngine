// Folders of the disk, read on a thread.
#include "folder_view_tests.h"

#include "../expect.h"
#include "../test_manager.h"

#include <io/filesystem.h>
#include <io/folder_view.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static char folder[256];

static const char* in_folder(const char* name) {
    static char paths[4][512];
    static u32 next = 0;
    char* path = paths[next++ % 4];
    snprintf(path, 512, "%s/%s", folder, name);
    return path;
}

static void wait_a_bit(void) {
    nanosleep(&(struct timespec){.tv_nsec = 1000000}, 0);
}

static FOLDER_RESULT get(FOLDER_VIEW* view, FOLDER_QUERY query) {
    FOLDER_RESULT result;
    if (!query.folder) query.folder = folder;
    for (u32 i = 0; i < 5000; ++i) {
        folder_view_get(view, &query, &result);
        if (result.state != FOLDER_LOADING) break;
        wait_a_bit();
    }
    return result;
}

static b8 names_are(const FOLDER_RESULT* result, const char* names) {
    char all[512] = {0};
    for (u32 i = 0; i < result->count; ++i) snprintf(all + strlen(all), sizeof(all) - strlen(all), "%s%s", i ? "|" : "", result->entries[i]->name);
    if (strcmp(all, names) != 0) printf("  %s instead of %s\n", all, names);
    return strcmp(all, names) == 0;
}

static u8 test_folder(void) {
    snprintf(folder, sizeof(folder), "/tmp/ywmaa folder XXXXXX");
    expect_to_be_true(mkdtemp(folder) != 0);
    FOLDER_VIEW* view = folder_view_create();
    folder_view_folder_create(view, in_folder("مجلد"));
    while (folder_view_create_state(view) == FOLDER_LOADING) wait_a_bit();
    expect_should_be(FOLDER_READY, folder_view_create_state(view));
    folder_view_folder_create(view, in_folder("مجلد"));  // it is there already
    while (folder_view_create_state(view) == FOLDER_LOADING) wait_a_bit();
    expect_should_be(FOLDER_FAILED, folder_view_create_state(view));
    expect_to_be_true(filesystem_write_file(in_folder("pic 10.png"), "12345", 5));
    expect_to_be_true(filesystem_write_file(in_folder("pic 9.png"), "1234567", 7));
    expect_to_be_true(filesystem_write_file(in_folder("Notes.txt"), "1", 1));
    expect_to_be_true(filesystem_write_file(in_folder(".hidden.png"), "", 0));

    FOLDER_RESULT result = get(view, (FOLDER_QUERY){0});
    expect_should_be(FOLDER_READY, result.state);
    expect_to_be_true(result.is_changed);
    expect_to_be_true(names_are(&result, "مجلد|Notes.txt|pic 9.png|pic 10.png"));
    expect_should_be(FOLDER_ENTRY_FOLDER, result.entries[0]->kind);
    expect_should_be(7, result.entries[2]->size);
    const time_t now = time(0);
    expect_to_be_true(result.entries[1]->modified > (i64)now - 60 && result.entries[1]->modified <= (i64)now + 1);
    expect_to_be_true(result.entries[1]->year >= 2024 && result.entries[1]->month >= 1 && result.entries[1]->month <= 12);
    result.entries[3]->is_selected = true;
    result = get(view, (FOLDER_QUERY){0});
    expect_to_be_false(result.is_changed);

    // The folders stay first, and marks stay with their files.
    result = get(view, (FOLDER_QUERY){.sort = FOLDER_SORT_SIZE});
    expect_to_be_true(names_are(&result, "مجلد|Notes.txt|pic 10.png|pic 9.png"));
    expect_to_be_true(result.entries[2]->is_selected && !result.entries[3]->is_selected);
    result = get(view, (FOLDER_QUERY){.is_descending = true});
    expect_to_be_true(names_are(&result, "مجلد|pic 10.png|pic 9.png|Notes.txt"));

    result = get(view, (FOLDER_QUERY){.patterns = "*.PNG"});
    expect_to_be_true(result.is_changed);
    expect_to_be_true(names_are(&result, "مجلد|pic 9.png|pic 10.png"));
    result = get(view, (FOLDER_QUERY){.patterns = "*.PNG", .shows_hidden = true});
    expect_to_be_true(names_are(&result, "مجلد|.hidden.png|pic 9.png|pic 10.png"));
    result = get(view, (FOLDER_QUERY){.search = "PIC 1"});
    expect_to_be_true(names_are(&result, "pic 10.png"));
    result = get(view, (FOLDER_QUERY){.search = "جل"});
    expect_to_be_true(names_are(&result, "مجلد"));
    result = get(view, (FOLDER_QUERY){.only_folders = true});
    expect_to_be_true(names_are(&result, "مجلد"));

    // What is new shows after a refresh.
    expect_to_be_true(filesystem_remove(in_folder("pic 9.png")));
    result = get(view, (FOLDER_QUERY){0});
    expect_should_be(4, result.count);
    result = get(view, (FOLDER_QUERY){.refresh = 1});
    expect_should_be(3, result.count);
    result = get(view, (FOLDER_QUERY){.folder = in_folder("not there"), .refresh = 1});
    expect_should_be(FOLDER_FAILED, result.state);
    result = get(view, (FOLDER_QUERY){.folder = in_folder("مجلد"), .refresh = 1});
    expect_should_be(FOLDER_READY, result.state);
    expect_should_be(0, result.count);
    folder_view_destroy(view);
    remove(in_folder("مجلد"));
    remove(in_folder("pic 10.png"));
    remove(in_folder("Notes.txt"));
    remove(in_folder(".hidden.png"));
    expect_should_be(0, remove(folder));
    return true;
}

static u8 test_big_folder(void) {
    enum { COUNT = 4000 };  // sorted on a thread
    snprintf(folder, sizeof(folder), "/tmp/ywmaa folder XXXXXX");
    expect_to_be_true(mkdtemp(folder) != 0);
    char name[32];
    for (u32 i = 0; i < COUNT; ++i) {
        snprintf(name, sizeof(name), "f%u", (i * 1777) % COUNT);
        fclose(fopen(in_folder(name), "w"));
    }
    FOLDER_VIEW* view = folder_view_create();
    FOLDER_RESULT result = get(view, (FOLDER_QUERY){0});
    expect_should_be(COUNT, result.count);
    b8 is_sorted = true;
    for (u32 i = 0; i < result.count; ++i) {
        snprintf(name, sizeof(name), "f%u", i);
        is_sorted &= strcmp(result.entries[i]->name, name) == 0;
    }
    expect_to_be_true(is_sorted);
    // Gone while a thread still works.
    folder_view_get(view, &(FOLDER_QUERY){.folder = folder, .is_descending = true}, &result);
    folder_view_get(view, &(FOLDER_QUERY){.folder = folder, .refresh = 1}, &result);
    folder_view_destroy(view);
    for (u32 i = 0; i < COUNT; ++i) {
        snprintf(name, sizeof(name), "f%u", i);
        remove(in_folder(name));
    }
    expect_should_be(0, remove(folder));
    return true;
}

static u8 test_places(void) {
    snprintf(folder, sizeof(folder), "/tmp/ywmaa folder XXXXXX");
    expect_to_be_true(mkdtemp(folder) != 0);
    char home_before[512] = {0}, config_before[512] = {0};
    if (getenv("HOME")) snprintf(home_before, sizeof(home_before), "%s", getenv("HOME"));
    if (getenv("XDG_CONFIG_HOME")) snprintf(config_before, sizeof(config_before), "%s", getenv("XDG_CONFIG_HOME"));
    setenv("HOME", folder, 1);
    unsetenv("XDG_CONFIG_HOME");
    static const char dirs[] = "# comment\nXDG_MUSIC_DIR=\"$HOME/موسيقى\"\nXDG_DESKTOP_DIR=\"$HOME/\"\n";
    expect_to_be_true(filesystem_create_parent_folders(in_folder(".config/user-dirs.dirs")));
    expect_to_be_true(filesystem_write_file(in_folder(".config/user-dirs.dirs"), dirs, sizeof(dirs) - 1));
    expect_to_be_true(filesystem_folder_create(in_folder("موسيقى")));
    expect_to_be_true(filesystem_folder_create(in_folder("Documents")));

    FOLDER_VIEW* view = folder_view_create();
    FOLDER_RESULT places = {.state = FOLDER_LOADING};
    for (u32 i = 0; i < 5000 && places.state == FOLDER_LOADING; ++i) {
        folder_view_places_get(view, &places);
        wait_a_bit();
    }
    expect_should_be(FOLDER_READY, places.state);
    expect_to_be_true(places.count >= 4);
    expect_should_be(FOLDER_ENTRY_HOME, places.entries[0]->kind);
    expect_should_be(0, strcmp(places.entries[0]->name, folder));
    expect_should_be(FOLDER_ENTRY_DOCUMENTS, places.entries[1]->kind);  // the desktop is the home folder here, so it has none
    expect_should_be(FOLDER_ENTRY_MUSIC, places.entries[2]->kind);
    expect_should_be(0, strcmp(places.entries[2]->name, in_folder("موسيقى")));
    expect_should_be(FOLDER_ENTRY_DRIVE, places.entries[3]->kind);
    folder_view_destroy(view);

    if (home_before[0]) setenv("HOME", home_before, 1);
    if (config_before[0]) setenv("XDG_CONFIG_HOME", config_before, 1);
    remove(in_folder(".config/user-dirs.dirs"));
    remove(in_folder(".config"));
    remove(in_folder("موسيقى"));
    remove(in_folder("Documents"));
    expect_should_be(0, remove(folder));
    return true;
}

void folder_view_register_tests(void) {
    test_manager_register_test(test_folder, "Folder view: reads, sorts, filters, searches and makes folders");
    test_manager_register_test(test_big_folder, "Folder view: a big folder is sorted on a thread, also when nobody waits for it");
    test_manager_register_test(test_places, "Folder view: the user's folders, with their names in user-dirs.dirs");
}
