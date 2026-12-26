#include "render_commands_tests.h"
#include "../expect.h"
#include "../test_manager.h"

#include <core/ymemory.h>
#include <renderer/render_commands.h>

static u32 order[8], count;

static void note(const void* data) {
    order[count++] = *(const u32*)data;
}

// Adds another one while the list runs.
static void note_and_add(const void* data) {
    note(data);
    const u32 next = *(const u32*)data + 1;
    render_command_add(note, &next, sizeof(next));
    render_retire_add(note, &next, sizeof(next));
}

static u8 commands_run_in_order(void) {
    const YMEMORY_CHECKPOINT checkpoint = ymemory_checkpoint_begin();
    count = 0;
    for (u32 i = 1; i <= 2; ++i) render_command_add(note, &i, sizeof(i));
    const u32 third = 3;
    render_command_add(note_and_add, &third, sizeof(third));
    expect_to_be_true(render_commands_are_waiting() && count == 0);
    render_commands_run();
    expect_to_be_true(!render_commands_are_waiting() && count == 4);
    for (u32 i = 0; i < 4; ++i) expect_should_be(i + 1, order[i]);
    // More than fits.
    static const u8 large[RENDER_COMMAND_MAX_SIZE + 1];
    render_command_add(note, large, sizeof(large));
    expect_to_be_false(render_commands_are_waiting());

    // What note_and_add retired goes after some pictures, and not before.
    u32 pictures = 0;
    for (; count == 4 && pictures < 100; ++pictures) {
        expect_to_be_true(render_retired_update() || count == 5);
        render_commands_picture_drawn();
    }
    expect_to_be_true(count == 5 && order[4] == 4 && pictures > 3 && pictures < 10);
    expect_to_be_false(render_retired_update());

    // At the end nothing waits.
    render_retire_add(note, &third, sizeof(third));
    render_retired_run_all();
    expect_to_be_true(count == 6 && !render_retired_update());
    render_commands_shutdown();
    expect_to_be_true(ymemory_checkpoint_end(&checkpoint, "render commands"));
    return true;
}

void render_commands_register_tests(void) {
    test_manager_register_test(commands_run_in_order, "Render commands run in order, and what is retired goes only after some pictures");
}
