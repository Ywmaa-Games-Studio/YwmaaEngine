#include "yname_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <core/yname.h>
#include <core/ythread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#define THREAD_COUNT 4
#define NAME_COUNT 5000  // More than the first table holds, so it grows while others look in it.

static u8 yname_same_text_same_name(void) {
    expect_to_be_true(yname_system_init());
    char copy[] = "mesh:Body";
    const yname body = yname_create("mesh:Body");
    expect_to_be_true(body != YNAME_NONE);
    expect_to_be_true(body == yname_create(copy));
    expect_to_be_true(body == yname_hash(copy));
    expect_to_be_true(body != yname_create("mesh:body"));
    copy[0] = 'x';  // The text was copied.
    expect_to_be_true(strcmp(yname_string(body), "mesh:Body") == 0);

    // Files may contain names, so the numbers must never change.
    expect_to_be_true(yname_hash("a") == 0xaf63dc4c8601ec8cULL);

    expect_to_be_true(yname_create("") == YNAME_NONE);
    expect_to_be_true(yname_create(0) == YNAME_NONE);
    expect_to_be_true(strcmp(yname_string(YNAME_NONE), "") == 0);
    expect_to_be_true(strcmp(yname_string(yname_hash("nobody made this one")), "") == 0);
    yname_system_shutdown();
    return true;
}

typedef struct NAME_CHECK {
    u32 first;
    b8 ok;
    _Atomic b8 is_done;
    yname names[NAME_COUNT];
} NAME_CHECK;

static u32 name_thread(void* data) {
    NAME_CHECK* check = data;
    check->ok = true;
    for (u32 i = 0; i < NAME_COUNT; ++i) {
        // Every thread makes the same names, in another order.
        const u32 index = (i + check->first) % NAME_COUNT;
        char text[32];
        snprintf(text, sizeof(text), "bone_%u", index);
        check->names[index] = yname_create(text);
        if (strcmp(yname_string(check->names[index]), text) != 0) check->ok = false;
    }
    atomic_store(&check->is_done, true);
    return 0;
}

static u8 yname_same_on_all_threads(void) {
    static NAME_CHECK checks[THREAD_COUNT];
    YTHREAD threads[THREAD_COUNT];
    expect_to_be_true(yname_system_init());
    for (u32 i = 0; i < THREAD_COUNT; ++i) {
        atomic_store(&checks[i].is_done, false);
        checks[i].first = i * NAME_COUNT / THREAD_COUNT;
        expect_to_be_true(ythread_create(name_thread, &checks[i], false, &threads[i]));
    }
    // Nothing waits for a thread by itself.
    for (u32 i = 0; i < THREAD_COUNT; ++i) {
        while (!atomic_load(&checks[i].is_done)) ythread_sleep(&threads[i], 1);
        ythread_detach(&threads[i]);
    }
    b8 ok = true;
    for (u32 i = 0; i < THREAD_COUNT; ++i) {
        ok = ok && checks[i].ok && memcmp(checks[i].names, checks[0].names, sizeof(checks[0].names)) == 0;
    }
    yname_system_shutdown();
    expect_to_be_true(ok);
    return true;
}

void yname_register_tests(void) {
    test_manager_register_test(yname_same_text_same_name, "The same text has the same name");
    test_manager_register_test(yname_same_on_all_threads, "Names are the same on all threads");
}
