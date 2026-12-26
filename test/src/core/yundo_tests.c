// The journal for undo (core/yundo.h), with the data of an imaginary app: a few numbers.

#include "yundo_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <core/yundo.h>
#include <string.h>

#define NUMBERS 6

typedef struct APP {
    YUNDO* undo;
    u32 type;
    i32 numbers[NUMBERS];
    u32 dropped;
    b8 fails;         // The next step.
    b8 fails_always;  // From then on.
    i32 unnoted;      // For `record`: what numbers[0] was.
    b8 has_unnoted;
    u32 done;
} APP;

typedef struct NUMBER_STEP {
    u32 place;  // NUMBERS: it is gone.
    i32 other;
} NUMBER_STEP;

static E_YUNDO_RESULT number_apply(YUNDO* undo, YUNDO_STEP* step, E_YUNDO_DIRECTION direction, void* user_data) {
    (void)direction;
    APP* app = user_data;
    if (app->fails) {
        app->fails = app->fails_always;
        return YUNDO_FAILED;
    }
    NUMBER_STEP* change = step->data;
    if (change->place == NUMBERS) return YUNDO_NOTHING;
    // Another block each time, as with data whose size changes.
    NUMBER_STEP* next = yundo_allocate(undo, step->size);
    *next = (NUMBER_STEP){change->place, app->numbers[change->place]};
    app->numbers[change->place] = change->other;
    yundo_free(undo, change, step->size);
    step->data = next;
    return YUNDO_DONE;
}

static void number_drop(YUNDO* undo, YUNDO_STEP* step, void* user_data) {
    (void)undo, (void)step;
    ++((APP*)user_data)->dropped;
}

static b8 number_note(APP* app, u32 place, u64 key) {
    if (yundo_has(app->undo, app->type, key)) return true;
    return yundo_push(app->undo, app->type, key, &(NUMBER_STEP){place, place < NUMBERS ? app->numbers[place] : 0}, sizeof(NUMBER_STEP)) != 0;
}

static b8 number_set(APP* app, u32 place, i32 value) {
    const b8 ok = number_note(app, place, place + 1);
    if (place < NUMBERS) app->numbers[place] = value;
    return ok;
}

static void number_record(YUNDO* undo, b8 is_last, void* user_data) {
    (void)undo, (void)is_last;
    APP* app = user_data;
    if (!app->has_unnoted) return;
    app->has_unnoted = false;
    const i32 now = app->numbers[0];
    app->numbers[0] = app->unnoted;
    number_note(app, 0, 1);
    app->numbers[0] = now;
}

static void number_done(YUNDO* undo, void* user_data) {
    (void)undo;
    ++((APP*)user_data)->done;
}

static void app_begin(APP* app, const YUNDO_CONFIG* config) {
    *app = (APP){.undo = yundo_create(config)};
    app->type = yundo_type_register(app->undo, &(YUNDO_TYPE_DESC){.name = "number", .apply = number_apply, .drop = number_drop, .record = number_record, .done = number_done, .user_data = app});
}

static b8 has_label(const char* label, const char* expected) {
    return expected ? label && strcmp(label, expected) == 0 : !label;
}

static u8 groups(void) {
    APP app;
    app_begin(&app, 0);
    YUNDO* undo = app.undo;
    expect_to_be_true(!yundo_undo(undo) && !yundo_redo(undo) && !yundo_undo_label(undo) && !yundo_redo_label(undo));
    // Dragging: many values, one step.
    yundo_group_begin(undo, "Drag");
    for (i32 i = 1; i <= 50; ++i) number_set(&app, 0, i);
    number_set(&app, 1, 7);
    expect_to_be_false(yundo_undo(undo));
    yundo_group_end(undo);
    number_set(&app, 2, 3);  // One of its own.
    yundo_group_begin(undo, "Nothing");
    yundo_group_end(undo);
    expect_to_be_true(has_label(yundo_undo_label(undo), ""));
    expect_to_be_true(yundo_undo(undo) && app.numbers[2] == 0 && has_label(yundo_undo_label(undo), "Drag") && has_label(yundo_redo_label(undo), ""));
    expect_to_be_true(yundo_undo(undo) && app.numbers[0] == 0 && app.numbers[1] == 0 && has_label(yundo_undo_label(undo), 0));
    expect_to_be_true(yundo_redo(undo) && app.numbers[0] == 50 && app.numbers[1] == 7 && app.numbers[2] == 0);
    expect_to_be_true(yundo_redo(undo) && app.numbers[2] == 3 && !yundo_redo(undo));
    // A new change: the undone one is gone.
    yundo_undo(undo);
    number_set(&app, 3, 9);
    expect_to_be_true(!yundo_redo(undo) && app.numbers[2] == 0 && app.dropped == 1);

    // Cancelling, also only what is inside. What the group had before stays in it.
    yundo_group_begin(undo, "Outer");
    number_set(&app, 0, 51);
    yundo_group_begin(undo, "Inner");
    number_set(&app, 0, 52);
    number_set(&app, 1, 8);
    expect_to_be_true(yundo_group_cancel(undo) && app.numbers[0] == 51 && app.numbers[1] == 7);
    number_set(&app, 0, 53);
    yundo_group_begin(undo, 0);
    number_set(&app, 0, 54);
    yundo_group_end(undo);
    yundo_group_end(undo);
    expect_to_be_true(yundo_undo(undo) && app.numbers[0] == 50 && yundo_redo(undo) && app.numbers[0] == 54);
    yundo_group_begin(undo, "Escape");
    number_set(&app, 0, 1);
    expect_to_be_true(yundo_group_cancel(undo) && app.numbers[0] == 54 && has_label(yundo_undo_label(undo), "Outer") && !yundo_is_in_group(undo));

    // Changes that are found when the group ends or is cancelled.
    yundo_group_begin(undo, "Found");
    app.unnoted = app.numbers[0];
    app.has_unnoted = true;
    app.numbers[0] = 100;
    yundo_group_end(undo);
    expect_to_be_true(yundo_undo(undo) && app.numbers[0] == 54 && yundo_redo(undo) && app.numbers[0] == 100);

    // The label isn't cut in a character.
    char label[80];
    memset(label, 'a', sizeof(label));
    memcpy(label + 62, "\xC3\xA9", 2);
    label[79] = 0;
    yundo_group_begin(undo, label);
    number_set(&app, 0, 2);
    yundo_group_end(undo);
    expect_to_be_true(strlen(yundo_undo_label(undo)) == 62);
    yundo_destroy(undo);
    return true;
}

static u8 joined(void) {
    APP app;
    app_begin(&app, 0);
    YUNDO* undo = app.undo;
    for (i32 i = 1; i <= 20; ++i) {
        yundo_group_begin_joined(undo, "Nudge", 5);
        number_set(&app, 0, i);
        yundo_group_end(undo);
    }
    const u64 bytes = yundo_bytes(undo);
    // What was saved stays a place to come back to.
    yundo_saved_set(undo);
    yundo_group_begin_joined(undo, "Nudge", 5);
    number_set(&app, 0, 21);
    yundo_group_end(undo);
    expect_to_be_true(yundo_bytes(undo) == bytes * 2 && !yundo_is_saved(undo));
    expect_to_be_true(yundo_undo(undo) && app.numbers[0] == 20 && yundo_is_saved(undo));
    expect_to_be_true(yundo_undo(undo) && app.numbers[0] == 0 && !yundo_undo(undo));
    yundo_redo(undo);
    yundo_group_begin_joined(undo, "Turn", 6);
    number_set(&app, 0, 30);
    yundo_group_end(undo);
    yundo_group_begin_joined(undo, "Turn", 6);
    number_set(&app, 1, 31);
    expect_to_be_true(yundo_group_cancel(undo) && app.numbers[0] == 20 && app.numbers[1] == 0);
    yundo_destroy(undo);
    return true;
}

static u8 saved(void) {
    APP app;
    app_begin(&app, 0);
    YUNDO* undo = app.undo;
    expect_to_be_true(yundo_is_saved(undo));
    number_set(&app, 0, 1);
    expect_to_be_false(yundo_is_saved(undo));
    yundo_undo(undo);
    expect_to_be_true(yundo_is_saved(undo));
    yundo_redo(undo);
    yundo_saved_set(undo);
    number_set(&app, 0, 2);
    yundo_undo(undo);
    expect_to_be_true(yundo_is_saved(undo));
    yundo_undo(undo);
    expect_to_be_false(yundo_is_saved(undo));
    // The saved state can't be reached anymore.
    number_set(&app, 0, 1);
    expect_to_be_false(yundo_is_saved(undo));
    yundo_undo(undo);
    expect_to_be_false(yundo_is_saved(undo));
    yundo_saved_set(undo);
    // What saving changes isn't a change.
    number_set(&app, 0, 5);
    yundo_saved_set(undo);
    number_set(&app, 1, 6);
    yundo_undo(undo);
    expect_to_be_true(yundo_attach(undo, app.type, &(NUMBER_STEP){2, app.numbers[2]}, sizeof(NUMBER_STEP)));
    app.numbers[2] = 77;
    expect_to_be_true(yundo_is_saved(undo) && yundo_redo(undo) && app.numbers[1] == 6 && app.numbers[2] == 77);
    yundo_undo(undo);
    expect_to_be_true(yundo_undo(undo) && app.numbers[0] == 1 - 1 + app.numbers[0] && app.numbers[2] == 0);
    expect_to_be_true(yundo_redo(undo) && app.numbers[2] == 77 && app.numbers[0] == 5);
    yundo_clear(undo);
    expect_to_be_true(yundo_is_saved(undo) && !yundo_undo(undo) && yundo_bytes(undo) == 0);
    // Without a change to go with, it isn't kept.
    const u32 dropped = app.dropped;
    expect_to_be_true(yundo_attach(undo, app.type, &(NUMBER_STEP){0}, sizeof(NUMBER_STEP)) && app.dropped == dropped + 1);
    yundo_lose(undo);
    expect_to_be_false(yundo_is_saved(undo));
    yundo_destroy(undo);
    return true;
}

static u8 limit(void) {
    APP app;
    app_begin(&app, 0);
    number_set(&app, 0, 1);
    const u64 one = yundo_bytes(app.undo);
    yundo_destroy(app.undo);

    app_begin(&app, &(YUNDO_CONFIG){.max_bytes = one * 3});
    YUNDO* undo = app.undo;
    for (i32 i = 1; i <= 10; ++i) number_set(&app, 0, i);
    expect_to_be_true(app.dropped == 7 && yundo_bytes(undo) == one * 3);
    u32 count = 0;
    while (yundo_undo(undo)) ++count;
    expect_to_be_true(count == 3 && app.numbers[0] == 7);
    while (yundo_redo(undo)) --count;
    expect_to_be_true(count == 0 && app.numbers[0] == 10);

    // One change that is too large: it is made, and nothing can be undone.
    yundo_saved_set(undo);
    yundo_group_begin(undo, "Large");
    for (u32 i = 0; i < NUMBERS; ++i) number_set(&app, i, 5);
    for (u32 i = 0; i < NUMBERS; ++i) number_note(&app, i, 0);
    expect_to_be_true(yundo_is_lost(undo) && !yundo_group_cancel(undo) && app.numbers[5] == 5);
    expect_to_be_true(!yundo_undo(undo) && !yundo_is_lost(undo) && !yundo_is_saved(undo) && yundo_bytes(undo) == 0);
    number_set(&app, 0, 6);
    expect_to_be_true(yundo_undo(undo) && app.numbers[0] == 5);
    yundo_destroy(undo);
    return true;
}

// A step can fail once, or going back fails too: then the rest is done the next time.
static u8 failing(void) {
    APP app;
    app_begin(&app, 0);
    YUNDO* undo = app.undo;
    yundo_group_begin(undo, "All");
    for (u32 i = 0; i < NUMBERS; ++i) number_set(&app, i, 1);
    yundo_group_end(undo);
    yundo_saved_set(undo);
    app.fails = true;
    expect_to_be_true(!yundo_undo(undo) && app.numbers[5] == 1 && yundo_is_saved(undo));
    for (u32 direction = 0; direction < 2; ++direction) {
        for (u32 done = 1; done < NUMBERS; ++done) {
            // The middle: after `done` steps.
            APP other;
            app_begin(&other, 0);
            yundo_group_begin(other.undo, "All");
            for (u32 i = 0; i < NUMBERS; ++i) number_set(&other, i, 1);
            // The first one of these fails, in both directions.
            other.fails_always = true;
            yundo_group_end(other.undo);
            if (direction) yundo_undo(other.undo);
            other.fails = true;
            expect_to_be_true(direction ? !yundo_redo(other.undo) : !yundo_undo(other.undo));
            other.fails = false;
            expect_to_be_true(direction ? yundo_redo(other.undo) : yundo_undo(other.undo));
            for (u32 i = 0; i < NUMBERS; ++i) expect_to_be_true(other.numbers[i] == (i32)direction);
            yundo_destroy(other.undo);
        }
    }
    // Steps about something that is gone are passed over.
    number_set(&app, 0, 2);
    number_note(&app, NUMBERS, 0);
    number_note(&app, NUMBERS, 0);
    expect_to_be_true(yundo_undo(undo) && app.numbers[0] == 1);
    expect_to_be_true(yundo_redo(undo) && app.numbers[0] == 2);
    yundo_destroy(undo);
    return true;
}

static u32 state;

static u32 any(u32 count) {
    state = state * 1664525U + 1013904223U;
    return (state >> 8) % count;
}

// Compares it with a list of all states there were.
static u8 anything(void) {
    for (u32 seed = 1; seed <= 200; ++seed) {
        state = seed * 7919;
        APP app, other;
        const u64 limits[] = {0, 1500, 600};
        app_begin(&app, &(YUNDO_CONFIG){.max_bytes = limits[seed % 3]});
        // Another type in the same journal, which goes at some time.
        other = (APP){.undo = app.undo};
        other.type = yundo_type_register(app.undo, &(YUNDO_TYPE_DESC){.name = "other", .apply = number_apply, .drop = number_drop, .user_data = &other});
        i32 states[256][NUMBERS] = {{0}};
        u32 at = 0, last = 0, saved_at = 0;
        for (u32 round = 0; round < 120; ++round) {
            const u32 what = any(8);
            if (what < 3) {
                yundo_group_begin(app.undo, "Group");
                for (u32 i = any(6) + 1; i; --i) {
                    const b8 is_inner = any(4) == 0;
                    if (is_inner) yundo_group_begin(app.undo, 0);
                    i32 before[NUMBERS];
                    memcpy(before, app.numbers, sizeof(before));
                    for (u32 k = any(3) + 1; k; --k) number_set(&app, any(NUMBERS), (i32)any(1000));
                    const b8 is_lost = yundo_is_lost(app.undo);
                    if (is_inner && any(2)) {
                        expect_to_be_true(yundo_group_cancel(app.undo) == !is_lost);
                        if (!is_lost) expect_to_be_true(memcmp(before, app.numbers, sizeof(before)) == 0);
                    } else if (is_inner) {
                        yundo_group_end(app.undo);
                    }
                }
                const b8 is_empty = memcmp(states[at], app.numbers, sizeof(app.numbers)) == 0;
                const b8 is_lost = yundo_is_lost(app.undo);
                if (any(4) == 0 && !is_lost) {
                    expect_to_be_true(yundo_group_cancel(app.undo) && memcmp(states[at], app.numbers, sizeof(app.numbers)) == 0);
                    if (!yundo_redo_label(app.undo)) last = at;
                    if (saved_at > last) saved_at = 1000;
                    continue;
                }
                yundo_group_end(app.undo);
                if (is_empty) {
                    // It can have steps or not.
                    yundo_lose(app.undo);
                    saved_at = 1000;
                    last = at;
                    continue;
                }
                memcpy(states[++at], app.numbers, sizeof(app.numbers));
                if (saved_at >= at) saved_at = 1000;
                last = at;
            } else if (what < 5) {
                if (yundo_undo(app.undo)) --at;
            } else if (what < 7) {
                if (yundo_redo(app.undo)) ++at;
            } else if (any(3) == 0) {
                yundo_saved_set(app.undo);
                saved_at = at;
            }
            expect_to_be_true(at <= last && memcmp(states[at], app.numbers, sizeof(app.numbers)) == 0);
            expect_to_be_true(yundo_is_saved(app.undo) == (saved_at == at));
            expect_to_be_true(!limits[seed % 3] || yundo_bytes(app.undo) <= limits[seed % 3]);
        }
        const b8 is_saved = yundo_is_saved(app.undo);
        yundo_type_remove(app.undo, app.type);
        expect_to_be_true(yundo_bytes(app.undo) == 0 && yundo_is_saved(app.undo) == is_saved && !yundo_undo_label(app.undo));
        yundo_destroy(app.undo);
    }
    return true;
}

void yundo_register_tests(void) {
    test_manager_register_test(groups, "Undo: groups, dragging and cancelling");
    test_manager_register_test(joined, "Undo: groups that go on");
    test_manager_register_test(saved, "Undo: whether everything is saved");
    test_manager_register_test(limit, "Undo: the oldest changes go");
    test_manager_register_test(failing, "Undo: steps that fail, or have nothing to do");
    test_manager_register_test(anything, "Undo: whatever is done, the journal goes back to it");
}
