#ifdef YUI_YWMAA
#include "ui_dock_window_tests.h"
#include "../expect.h"
#include "../test_manager.h"
#include "ui_test_pointer.h"

#include <core/ymemory.h>
#include <string.h>
#include <ui/ui_core.h>
#include <ui/ui_dock.h>
#include <ui/ui_widgets.h>

// Tabs that become windows of the system. Here a window is only a context.

static Vector2 measure_text(void* user_data, const UI_TEXT_DESC* text, f32 max_width) {
    return (Vector2){{{(f32)text->length * 8.0f, 16.0f}}};
}

//START Windows that only exist here
#define FAKE_WINDOWS 3
typedef struct FAKE_WINDOW {
    u64 key;  // 0: not open
    UI_CONTEXT context;
    UI_SYSTEM_WINDOW_CONFIG config;
    char title[32];
    TEST_POINTER pointer;
    b8 is_built, was_placed_again;
} FAKE_WINDOW;

static struct {
    FAKE_WINDOW windows[FAKE_WINDOWS];
    FAKE_WINDOW* building;
    b8 refuses, refuses_drags;
    u64 close_key;  // the user wants to close it
    b8 needs_title_bar;
    u32 drags_begun, moves, resized_edges;
    UI_HOST_DRAG drag;
    b8 is_dragging;
} fake;
static UI_CONTEXT main_context;
static UI_DOCK_SPACE dock;

static UI_CONTEXT* context_make(UI_CONTEXT* context, const UI_WINDOWS* windows) {
    ui_context_create(&(UI_CONFIG){.max_boxes = 512, .measure_text = measure_text, .windows = windows}, context);
    return context;
}

static FAKE_WINDOW* fake_find(u64 key) {
    for (u32 i = 0; i < FAKE_WINDOWS; ++i) {
        if (fake.windows[i].key == key) return &fake.windows[i];
    }
    return 0;
}

static b8 fake_begin(void* user_data, u64 key, const UI_SYSTEM_WINDOW_CONFIG* config, UI_SYSTEM_WINDOW_INFO* out_info) {
    FAKE_WINDOW* window = fake_find(key);
    if (!window) {
        window = fake.refuses ? 0 : fake_find(0);
        if (!window) return false;
        yzero_memory(window, sizeof(*window));
        window->key = key;
        context_make(&window->context, user_data);
    }
    window->config = *config;
    window->was_placed_again |= config->is_placed_again;
    strncpy(window->title, config->title, sizeof(window->title) - 1);
    window->is_built = true;
    fake.building = window;
    *out_info = (UI_SYSTEM_WINDOW_INFO){.size = config->size, .position_known = true, .position = {{{700.0f, 50.0f}}},
                                        .needs_title_bar = fake.needs_title_bar, .close_requested = fake.close_key == key};
    ui_context_set_current(&window->context);
    test_pointer_set(&window->pointer);
    ui_begin_frame(config->size.x, config->size.y);
    return true;
}
static void fake_end(void* user_data) {
    ui_end_frame();
    fake.building = 0;
    ui_context_set_current(&main_context);
}
static void fake_move(void* user_data) {
    fake.moves++;
}
static void fake_resize(void* user_data, u32 edges) {
    fake.resized_edges = edges;
}
static b8 fake_drag_begin(void* user_data, void (*build)(void* build_data), void* build_data, const UI_HOST_DRAG_CONTENT* content) {
    fake.drags_begun++;
    return !fake.refuses_drags;
}
static const UI_HOST_DRAG* fake_drag_get(void* user_data) {
    return fake.is_dragging ? &fake.drag : 0;
}
static const UI_WINDOWS fake_windows = {fake_begin, fake_end, fake_move, fake_resize, fake_drag_begin, fake_drag_get, (void*)&fake_windows};
//END Windows that only exist here

//START A dock: A and B as tabs on the left, C on the right
static const char* const titles[] = {"A", "B", "C", "D"};
#define NOWHERE 9
static u32 drawn[4];  // in which window a pane was drawn last, 0 is the main one
static u32 left, right;

static void draw_pane(u32 pane, void* user_data) {
    drawn[pane] = fake.building ? 1 + (u32)(fake.building - fake.windows) : 0;
}

static void begin(const UI_WINDOWS* windows) {
    yzero_memory(&fake, sizeof(fake));
    ui_context_set_current(context_make(&main_context, windows));
    ui_dock_init(&dock);
    ui_dock_split(&dock, dock.root, UI_AXIS_X, 0.4f, &left, &right);
    ui_dock_add_tab(&dock, left, 0);
    ui_dock_add_tab(&dock, left, 1);
    ui_dock_add_tab(&dock, right, 2);
}

static void end(void) {
    for (u32 i = 0; i < FAKE_WINDOWS; ++i) {
        if (fake.windows[i].key) ui_context_destroy(&fake.windows[i].context);
    }
    ui_context_destroy(&main_context);
}

static void frame(f32 x, f32 y, b8 is_down) {
    for (u32 i = 0; i < 4; ++i) drawn[i] = NOWHERE;
    for (u32 i = 0; i < FAKE_WINDOWS; ++i) fake.windows[i].is_built = false;
    ui_context_set_current(&main_context);
    test_pointer_set(&(TEST_POINTER){.pointer = {{{x, y}}}, .pointer_present = true, .pointer_down = is_down});
    ui_begin_frame(800.0f, 600.0f);
    ui_dock_render_ex(&dock, "dock", &(UI_DOCK_CONFIG){.titles = titles, .draw_pane = draw_pane, .can_move = true, .can_close = true});
    ui_end_frame();
    // As the host does.
    for (u32 i = 0; i < FAKE_WINDOWS; ++i) {
        FAKE_WINDOW* window = &fake.windows[i];
        if (!window->key || window->is_built) continue;
        ui_context_destroy(&window->context);
        window->key = 0;
    }
}
static void idle(void) {
    frame(790.0f, 590.0f, false);
}

static Vector2 tab_place(u32 pane) {
    u32 count = 0;
    const UI_DRAW_ITEM* items = ui_draw_order_get(&count);
    for (u32 i = 0; i < count; ++i) {
        const UI_BOX* box = &main_context.boxes[items[i].box];
        const b8 is_title = box->text && box->text_length == 1 && box->text[0] == titles[pane][0];
        if (is_title) return (Vector2){{{box->rect.x + box->rect.w * 0.5f, box->rect.y + box->rect.h * 0.5f}}};
    }
    return (Vector2){0};
}

// Drags a tab of the main window, up to where the system takes over.
static void tab_drag(u32 pane) {
    idle();
    const Vector2 from = tab_place(pane);
    frame(from.x, from.y, false);
    frame(from.x, from.y, true);
    frame(from.x + 60.0f, from.y + 200.0f, true);
    fake.is_dragging = !fake.refuses_drags;
    fake.drag = (UI_HOST_DRAG){.state = UI_HOST_DRAG_ACTIVE, .window = UI_HOST_WINDOW_MAIN, .position = {{{from.x + 60.0f, from.y + 200.0f}}}};
}

static void drop(u64 window, f32 x, f32 y) {
    fake.drag.window = window;
    fake.drag.position = (Vector2){{{x, y}}};
    idle();
    fake.drag.state = UI_HOST_DRAG_DROPPED;
    idle();
    fake.is_dragging = false;
    idle();
}
//END A dock

static u8 test_out_and_back(void) {
    begin(&fake_windows);
    tab_drag(1);
    expect_should_be(1, fake.drags_begun);
    fake.drag.desktop_known = true;
    fake.drag.desktop_position = (Vector2){{{1000.0f, 300.0f}}};
    drop(UI_HOST_WINDOW_OUTSIDE, 0.0f, 0.0f);
    // It has a window with its title, and the main one doesn't show it.
    FAKE_WINDOW* window = &fake.windows[0];
    expect_should_be(1, dock.float_count);
    expect_to_be_true(dock.floats[0].is_system);
    expect_should_be(0, strcmp(window->title, "B"));
    expect_should_be(1, drawn[1]);
    expect_should_be(0, drawn[0]);
    expect_should_be(1, dock.nodes[left].tab_count);
    // From then on the system knows better where the window is.
    idle();
    expect_float_to_be(700.0f, dock.floats[0].position.x);

    // C goes there too, below B.
    tab_drag(2);
    drop(window->key, window->config.size.x * 0.5f, window->config.size.y - 10.0f);
    expect_should_be(1, drawn[1]);
    expect_should_be(1, drawn[2]);
    expect_should_be(UI_DOCK_SPLIT_Y, dock.nodes[dock.floats[0].root].type);

    // The user closes it: the panes go back, and the window is gone.
    fake.close_key = window->key;
    idle();
    fake.close_key = 0;
    idle();
    expect_should_be(0, dock.float_count);
    expect_to_be_true(window->key == 0);
    expect_to_be_true(ui_dock_find(&dock, 1) != UI_DOCK_NONE && ui_dock_find(&dock, 2) != UI_DOCK_NONE);
    end();
    return true;
}

static u8 test_cancelled_and_refused(void) {
    begin(&fake_windows);
    tab_drag(1);
    fake.drag.window = UI_HOST_WINDOW_OUTSIDE;
    idle();
    fake.drag.state = UI_HOST_DRAG_CANCELLED;
    idle();
    fake.is_dragging = false;
    idle();
    expect_should_be(0, dock.float_count);
    expect_should_be(2, dock.nodes[left].tab_count);
    expect_to_be_true(main_context.dock_system_drag == 0);

    // The system doesn't drag: the tab is dragged inside, and let go outside it still gets a window.
    fake.refuses_drags = true;
    tab_drag(1);
    frame(-50.0f, 100.0f, true);
    frame(-50.0f, 100.0f, false);
    idle();
    expect_should_be(1, dock.float_count);
    expect_to_be_true(dock.floats[0].is_system);
    ui_dock_window_return(&dock, 0);
    idle();
    expect_should_be(1, dock.nodes[left].tab_ids[1]);

    // There can't be another window: it floats inside, and nothing is lost.
    fake.refuses = true;
    ui_dock_float_system(&dock, 1, 0, (Vector2){{{300.0f, 200.0f}}});
    idle();
    idle();
    expect_should_be(1, dock.float_count);
    expect_to_be_false(dock.floats[0].is_system);
    expect_should_be(0, drawn[1]);
    end();
    return true;
}

static u8 test_one_window_only(void) {
    begin(0);
    tab_drag(1);
    expect_should_be(0, fake.drags_begun);
    fake.is_dragging = false;
    frame(-50.0f, 100.0f, true);
    frame(-50.0f, 100.0f, false);
    idle();
    expect_should_be(1, dock.float_count);
    expect_to_be_false(dock.floats[0].is_system);
    expect_should_be(0, drawn[1]);

    // A layout from where there can be more: it is inside, and saved as what it was.
    ui_dock_float_system(&dock, 1, 0, (Vector2){{{300.0f, 200.0f}}});
    idle();
    expect_should_be(0, drawn[1]);
    char text[1024];
    ui_dock_serialize(&dock, text, sizeof(text));
    expect_to_be_true(strstr(text, "system ") != 0);
    end();
    return true;
}

static u8 test_places(void) {
    const Vector2 size = {{{300.0f, 200.0f}}};
    begin(&fake_windows);
    // Back to its place among the tabs.
    ui_dock_add_tab(&dock, left, 3);
    ui_dock_float_system(&dock, 1, 0, size);
    expect_should_be(2, dock.nodes[left].tab_count);
    ui_dock_window_return(&dock, 0);
    expect_should_be(1, dock.nodes[left].tab_ids[1]);
    expect_should_be(1, dock.nodes[left].active_tab);

    // It was the only one there: the split comes back as it was.
    ui_dock_float_system(&dock, 2, 0, size);
    expect_should_be(UI_DOCK_TABS, dock.nodes[dock.root].type);
    ui_dock_window_return(&dock, 0);
    expect_should_be(UI_DOCK_SPLIT_X, dock.nodes[dock.root].type);
    expect_float_to_be(0.4f, dock.nodes[dock.root].ratio);
    expect_should_be(2, dock.nodes[dock.nodes[dock.root].right].tab_ids[0]);

    // The pane next to it was closed: it goes where there is room.
    ui_dock_float_system(&dock, 1, 0, size);
    ui_dock_close(&dock, 0);
    ui_dock_window_return(&dock, 0);
    expect_should_be(0, dock.float_count);
    expect_to_be_true(ui_dock_find(&dock, 1) != UI_DOCK_NONE);

    // Nothing is left in the main window: the first one that closes fills it.
    ui_dock_init(&dock);
    ui_dock_add_tab(&dock, dock.root, 0);
    ui_dock_float_system(&dock, 0, 0, size);
    expect_should_be(1, dock.float_count);
    ui_dock_window_return(&dock, 0);
    expect_should_be(1, dock.nodes[dock.root].tab_count);
    expect_should_be(0, dock.nodes[dock.root].tab_ids[0]);
    end();
    return true;
}

static u8 test_saved(void) {
    begin(&fake_windows);
    const Vector2 position = {{{1200.0f, 80.0f}}}, size = {{{300.0f, 200.0f}}};
    ui_dock_float_system(&dock, 1, &position, size);
    ui_dock_float(&dock, 2, (Vector2){{{20.0f, 30.0f}}}, size);
    char text[1024];
    expect_to_be_true(ui_dock_serialize(&dock, text, sizeof(text)) > 0);
    UI_DOCK_SPACE copy;
    expect_to_be_true(ui_dock_deserialize(&copy, text));
    expect_should_be(2, copy.float_count);
    expect_to_be_true(copy.floats[0].is_system && copy.floats[0].has_position);
    expect_float_to_be(1200.0f, copy.floats[0].position.x);
    expect_should_be(0, copy.floats[0].home_pane);
    expect_should_be(1, copy.floats[0].home_index);
    expect_to_be_false(copy.floats[1].is_system);

    // Loading puts a window that is open back to where it was, once.
    idle();
    idle();
    fake.windows[0].was_placed_again = false;
    idle();
    expect_to_be_false(fake.windows[0].was_placed_again);
    dock = copy;
    idle();
    expect_should_be(1, drawn[1]);
    expect_to_be_true(fake.windows[0].was_placed_again);
    expect_float_to_be(1200.0f, fake.windows[0].config.position.x);
    idle();
    expect_to_be_false(fake.windows[0].config.is_placed_again);
    ui_dock_window_return(&dock, 0);
    expect_should_be(1, dock.nodes[left].tab_ids[1]);

    // Saved before windows could be the system's.
#define TWO_NODES "2 0\n3 0.5000 0 0 0 1 0\n3 0.5000 0 0 0 1 1\n"
    expect_to_be_true(ui_dock_deserialize(&copy, TWO_NODES "window 0 1 10.0 20.0 300.0 200.0\n"));
    expect_should_be(1, copy.float_count);
    expect_to_be_false(copy.floats[0].is_system);
    expect_float_to_be(20.0f, copy.floats[0].position.y);
    // Broken ones change nothing.
    expect_to_be_false(ui_dock_deserialize(&copy, TWO_NODES "system 0 1 10.0 20.0 300.0 200.0 1 0\n"));
    expect_to_be_false(ui_dock_deserialize(&copy, TWO_NODES "system 0 1 10.0 20.0 300.0 200.0 1 0 9 0 0 0.5\n"));
    expect_should_be(1, copy.float_count);
    end();
    return true;
}

static u8 test_title_bar(void) {
    begin(&fake_windows);
    fake.needs_title_bar = true;
    ui_dock_float_system(&dock, 1, 0, (Vector2){{{300.0f, 200.0f}}});
    idle();
    idle();
    FAKE_WINDOW* window = &fake.windows[0];
    window->pointer = (TEST_POINTER){.pointer = {{{150.0f, 18.0f}}}, .pointer_present = true};
    idle();
    window->pointer.pointer_down = true;
    idle();
    expect_should_be(0, fake.moves);  // a click isn't a move yet
    window->pointer.pointer.x += 20.0f;
    idle();
    expect_to_be_true(fake.moves > 0);

    window->pointer = (TEST_POINTER){.pointer = {{{298.0f, 100.0f}}}, .pointer_present = true};
    idle();
    idle();
    window->pointer.pointer_down = true;
    idle();
    expect_should_be(UI_WINDOW_EDGE_RIGHT, fake.resized_edges);
    window->pointer.pointer_down = false;
    idle();

    // Where the system draws the bar, there is nothing of that.
    fake.needs_title_bar = false;
    fake.resized_edges = 0;
    idle();
    idle();
    window->pointer.pointer_down = true;
    idle();
    expect_should_be(0, fake.resized_edges);
    end();
    return true;
}

void ui_dock_window_register_tests(void) {
    test_manager_register_test(test_out_and_back, "UI dock windows: a tab gets one, others join it, and closing it puts them back");
    test_manager_register_test(test_cancelled_and_refused, "UI dock windows: a drag that is cancelled or refused, and no room for another window");
    test_manager_register_test(test_one_window_only, "UI dock windows: where there is only one window, tabs float inside");
    test_manager_register_test(test_places, "UI dock windows: panes find their place again");
    test_manager_register_test(test_saved, "UI dock windows: saved and loaded, also old and broken layouts");
    test_manager_register_test(test_title_bar, "UI dock windows: a bar and edges where the system draws none");
}
#endif
