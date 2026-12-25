#include "ui_host_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <core/plugin_loader.h>
#include <core/ymemory.h>
#include <defines.h>
#include <input/input.h>
#include <math/ymath.h>
#include <ui/ui_host.h>
#include <ui/ui_host_window.h>
#include <ui/ui_world_panel.h>
#ifdef YUI_YWMAA
#include <ui/ui_core.h>
#endif

//START A fake UI: one rectangle that wants the pointer when it is over it, and the keyboard once pressed
typedef struct FAKE_UI {
    UI_RECT rect;
    b8 focused;
    b8 can_tab;
    b8 can_nav;
    b8 takes_files;
    b8 is_on_page;
    b8 goes_back;  // UI_NAV_CANCEL ends it
    b8 pressed;  // on the rectangle
    b8 was_down;
    E_UI_CURSOR cursor;  // while the pointer is on it
    f32 redraw_delay;    // < 0: none
    // What the host did
    UI_FRAME_INPUT input;
    UI_POINTER pointers[UI_MAX_POINTERS];
    UI_FRAME_EVENT events[8];
    u32 frames, clicks, releases, inits, shutdowns, gpu_releases, gpu_rebuilds;
    u32 end_order, shutdown_order;
    UI_DRAW_COMMAND command;
    UI_DRAW_DATA draw;
    const UI_HOST_API* host;
} FAKE_UI;

static u32 fake_order;
static E_UI_CURSOR applied_cursor;
static u32 applied_cursor_count;

static b8 fake_contains(UI_PLUGIN* self, Vector2 p) {
    const UI_RECT r = ((FAKE_UI*)self->state)->rect;
    return p.x >= r.x && p.x < r.x + r.w && p.y >= r.y && p.y < r.y + r.h;
}

static b8 fake_init(UI_PLUGIN* self, const UI_HOST_API* host, const void* config) {
    FAKE_UI* ui = self->state;
    ui->host = host;
    ui->inits++;
    if (config) ui->rect = *(const UI_RECT*)config;
    return true;
}

static void fake_shutdown(UI_PLUGIN* self) {
    FAKE_UI* ui = self->state;
    ui->shutdowns++;
    ui->shutdown_order = ++fake_order;
}

static void fake_frame_begin(UI_PLUGIN* self, const UI_FRAME_INPUT* input) {
    FAKE_UI* ui = self->state;
    ui->frames++;
    ui->input = *input;
    for (u32 i = 0; i < input->pointer_count; ++i) ui->pointers[i] = input->pointers[i];
    for (u32 i = 0; i < input->event_count && i < 8; ++i) {
        ui->events[i] = input->events[i];
        if (input->events[i].type == UI_FRAME_EVENT_KEY_DOWN && input->events[i].key == KEY_TAB && ui->can_tab) ui->focused = true;
        if (input->events[i].type == UI_FRAME_EVENT_NAV && input->events[i].nav == UI_NAV_CANCEL && ui->goes_back) ui->host->nav_end();
    }
    b8 down = input->pointer_count && input->pointers[0].buttons;
    b8 over = input->pointer_count && fake_contains(self, input->pointers[0].position);
    if (down && !ui->was_down) {
        ui->pressed = over;
        ui->focused = over;
    } else if (!down && ui->was_down) {
        if (ui->pressed && over) ui->clicks++;
        ui->pressed = false;
    }
    ui->was_down = down;
}

static void fake_frame_end(UI_PLUGIN* self) {
    FAKE_UI* ui = self->state;
    ui->end_order = ++fake_order;
    b8 over = ui->input.pointer_count && fake_contains(self, ui->pointers[0].position);
    ui->host->cursor_set(over ? ui->cursor : UI_CURSOR_DEFAULT);
    if (ui->redraw_delay >= 0.0f) ui->host->redraw_request(ui->redraw_delay);
    ui->draw = (UI_DRAW_DATA){.format = UI_VERTEX_FORMAT_MESH, .commands = &ui->command, .command_count = ui->rect.w > 0.0f ? 1 : 0};
}

static const UI_DRAW_DATA* fake_draw(UI_PLUGIN* self) {
    return &((FAKE_UI*)self->state)->draw;
}

static u32 fake_wants(UI_PLUGIN* self) {
    FAKE_UI* ui = self->state;
    b8 over = ui->input.pointer_count && fake_contains(self, ui->pointers[0].position);
    return (over || ui->pressed ? UI_WANT_POINTER : 0) | (ui->focused ? UI_WANT_KEYBOARD : 0) | (ui->can_tab && !ui->focused ? UI_WANT_TAB : 0) | (ui->can_nav ? UI_WANT_NAV : 0) | (ui->takes_files ? UI_WANT_FILES : 0) | (ui->is_on_page ? UI_WANT_PAGE : 0);
}

static void fake_keyboard_release(UI_PLUGIN* self) {
    FAKE_UI* ui = self->state;
    ui->focused = false;
    ui->releases++;
}

static void fake_gpu_release(UI_PLUGIN* self) {
    ((FAKE_UI*)self->state)->gpu_releases++;
}

static b8 fake_gpu_rebuild(UI_PLUGIN* self) {
    ((FAKE_UI*)self->state)->gpu_rebuilds++;
    return true;
}

static UI_PLUGIN fake_plugin(const char* name, FAKE_UI* ui) {
    return (UI_PLUGIN){.api_version = UI_PLUGIN_API_VERSION, .name = name, .state = ui, .init = fake_init, .shutdown = fake_shutdown,
                       .frame_begin = fake_frame_begin, .frame_end = fake_frame_end, .draw_data_get = fake_draw, .wants = fake_wants,
                       .contains_point = fake_contains, .keyboard_release = fake_keyboard_release, .gpu_release = fake_gpu_release,
                       .gpu_rebuild = fake_gpu_rebuild};
}
//END A fake UI

//START Host with a lower UI at 0..100 and an upper one at 50..150, both 100 high
static UI_HOST host;
static FAKE_UI lower, upper;

static void* test_allocate(u64 size) {
    void* memory = yallocate_aligned(size, 16, MEMORY_TAG_UI);
    yzero_memory(memory, size);
    return memory;
}

static void test_cursor(E_UI_CURSOR cursor) {
    applied_cursor = cursor;
    applied_cursor_count++;
}

static void host_begin(void) {
    const UI_HOST_API api = {.allocate = test_allocate, .free = yfree, .cursor_set = test_cursor};
    fake_order = 0;
    applied_cursor = UI_CURSOR_DEFAULT;
    applied_cursor_count = 0;
    lower = (FAKE_UI){.redraw_delay = -1.0f, .cursor = UI_CURSOR_HAND};
    upper = (FAKE_UI){.redraw_delay = -1.0f, .cursor = UI_CURSOR_TEXT};
    ui_host_create(&api, &host);
    ui_host_set_current(&host);
}

static b8 add_both(void) {
    UI_PLUGIN a = fake_plugin("lower", &lower), b = fake_plugin("upper", &upper);
    const UI_RECT lower_rect = {0, 0, 100, 100}, upper_rect = {50, 0, 100, 100};
    // Added in the other order: the layer decides.
    return ui_host_plugin_add(&b, 5, &upper_rect) && ui_host_plugin_add(&a, 1, &lower_rect);
}

static void host_end(void) {
    ui_host_destroy(&host);
}

static void frame_with(const UI_POINTER* pointers, u32 pointer_count, const UI_FRAME_EVENT* events, u32 event_count, b8 cancelled) {
    UI_FRAME_INPUT input = {.pointers = pointers, .pointer_count = pointer_count, .events = events, .event_count = event_count,
                            .pointers_cancelled = cancelled, .width = 800, .height = 600, .scale = 1.0f, .delta_time = 0.016f};
    ui_host_frame_begin(&input);
    ui_host_frame_end(1.0);
}

static void frame(f32 x, b8 down) {
    UI_POINTER pointer = {.position = (Vector2){{{x, 50.0f}}}, .buttons = down ? UI_POINTER_BUTTON_LEFT : 0};
    frame_with(&pointer, 1, 0, 0, false);
}
//END Host

static u8 host_layer_order(void) {
    host_begin();
    expect_to_be_true(add_both());
    frame(10.0f, false);
    const UI_DRAW_LAYERS* layers = ui_host_draw_layers_get();
    expect_should_be(2, layers->count);
    expect_to_be_true(layers->layers[0] == &lower.draw);
    expect_to_be_true(layers->layers[1] == &upper.draw);
    // Over the lower one only: both see the pointer, the lower one's cursor counts.
    expect_should_be(1, upper.input.pointer_count);
    expect_should_be(1, lower.input.pointer_count);
    expect_should_be(UI_CURSOR_HAND, applied_cursor);
    // Where they overlap, the lower one doesn't know about the pointer.
    frame(75.0f, false);
    expect_should_be(1, upper.input.pointer_count);
    expect_should_be(0, lower.input.pointer_count);
    expect_should_be(UI_CURSOR_TEXT, applied_cursor);
    expect_to_be_true(ui_host_wants_pointer());
    expect_to_be_true(ui_host_contains_point(10.0f, 10.0f));
    expect_to_be_false(ui_host_contains_point(200.0f, 10.0f));
    // Off both: the cursor goes back once, then it is the game's.
    frame(300.0f, false);
    expect_should_be(UI_CURSOR_DEFAULT, applied_cursor);
    u32 count = applied_cursor_count;
    frame(300.0f, false);
    expect_should_be(count, applied_cursor_count);
    expect_to_be_false(ui_host_wants_pointer());
    // One that draws nothing isn't a layer.
    lower.rect.w = 0.0f;
    frame(300.0f, false);
    expect_should_be(1, ui_host_draw_layers_get()->count);
    host_end();
    return true;
}

static void files_frame(f32 x, b8 is_over, b8 is_dropped) {
    static const char* const paths[] = {"/a.png"};
    UI_FRAME_INPUT input = {.width = 800, .height = 600, .scale = 1.0f, .delta_time = 0.016f};
    input.files = (UI_FILES){.is_over = is_over, .is_dropped = is_dropped, .position = {{{x, 50.0f}}}, .paths = is_dropped ? paths : 0, .count = is_dropped};
    ui_host_frame_begin(&input);
    ui_host_frame_end(1.0);
}

static u8 host_files(void) {
    host_begin();
    add_both();
    // Only the topmost one there gets them.
    files_frame(75.0f, true, false);
    expect_to_be_true(upper.input.files.is_over && !lower.input.files.is_over);
    files_frame(10.0f, true, false);
    expect_to_be_true(!upper.input.files.is_over && lower.input.files.is_over);
    files_frame(300.0f, true, false);
    expect_to_be_true(!upper.input.files.is_over && !lower.input.files.is_over);
    // Dropped without having been dragged there, as on Windows.
    files_frame(75.0f, false, true);
    expect_to_be_true(upper.input.files.is_dropped && !lower.input.files.is_dropped);
    expect_should_be(1, upper.input.files.count);
    // They belong to the one they were over, also if they arrive later and the UI has moved on.
    files_frame(75.0f, true, false);
    files_frame(75.0f, false, false);
    upper.rect.x = 400.0f;
    files_frame(75.0f, false, true);
    expect_to_be_true(upper.input.files.is_dropped && !lower.input.files.is_dropped);
    // That was used up.
    files_frame(75.0f, false, true);
    expect_to_be_true(!upper.input.files.is_dropped && lower.input.files.is_dropped);
    // HTML of the lower one covers what the engine draws of the upper one.
    upper.rect.x = 50.0f;
    lower.is_on_page = true;
    files_frame(75.0f, true, false);
    expect_to_be_true(!upper.input.files.is_over && lower.input.files.is_over);
    lower.is_on_page = false;
    files_frame(75.0f, true, false);
    expect_to_be_true(upper.input.files.is_over && !lower.input.files.is_over);
    expect_to_be_false(ui_host_wants_files());
    lower.takes_files = true;
    expect_to_be_true(ui_host_wants_files());
    host_end();
    return true;
}

static u8 host_pointer_capture(void) {
    host_begin();
    add_both();
    // A drag from the lower one stays there while it passes under the upper one.
    frame(10.0f, true);
    frame(75.0f, true);
    expect_should_be(1, lower.input.pointer_count);
    expect_should_be(0, upper.input.pointer_count);
    frame(20.0f, false);
    expect_should_be(1, lower.clicks);
    frame(75.0f, false);
    expect_should_be(0, lower.input.pointer_count);
    expect_should_be(1, upper.input.pointer_count);

    // A drag from the upper one, let go over the lower one.
    frame(75.0f, true);
    frame(10.0f, true);
    expect_should_be(0, lower.input.pointer_count);
    frame(10.0f, false);
    expect_should_be(0, lower.input.pointer_count);
    expect_should_be(1, lower.clicks);
    expect_should_be(0, upper.clicks);

    // One from the game stays the game's while it moves over a UI.
    frame(300.0f, true);
    expect_should_be(0, upper.input.pointer_count);
    frame(10.0f, true);
    expect_should_be(0, lower.input.pointer_count);
    expect_to_be_false(ui_host_wants_pointer());
    frame(10.0f, false);
    expect_should_be(1, lower.clicks);

    // Losing the window ends the drag; the button still held afterwards belongs to nobody.
    frame(75.0f, true);
    UI_POINTER held = {.position = (Vector2){{{10.0f, 50.0f}}}, .buttons = UI_POINTER_BUTTON_LEFT};
    frame_with(&held, 1, 0, 0, true);
    expect_to_be_true(lower.input.pointers_cancelled);
    expect_to_be_true(upper.input.pointers_cancelled);
    expect_should_be(0, host.presses[0].owner);
    frame(300.0f, false);
    expect_should_be(0, host.press_count);
    host_end();
    return true;
}

static u8 host_two_fingers(void) {
    host_begin();
    add_both();
    UI_POINTER fingers[2] = {
        {.id = 1, .type = UI_POINTER_TYPE_TOUCH, .position = (Vector2){{{10.0f, 50.0f}}}, .buttons = UI_POINTER_BUTTON_LEFT},
        {.id = 2, .type = UI_POINTER_TYPE_TOUCH, .position = (Vector2){{{120.0f, 50.0f}}}, .buttons = UI_POINTER_BUTTON_LEFT}};
    frame_with(fingers, 2, 0, 0, false);
    frame_with(fingers, 2, 0, 0, false);
    expect_should_be(1, lower.input.pointer_count);
    expect_should_be(1, lower.pointers[0].id);
    expect_should_be(1, upper.input.pointer_count);
    expect_should_be(2, upper.pointers[0].id);
    fingers[0].buttons = fingers[1].buttons = 0;
    frame_with(fingers, 2, 0, 0, false);
    expect_should_be(1, lower.clicks);
    expect_should_be(1, upper.clicks);
    // A finger steering the game doesn't get in the way of one on a UI.
    fingers[0].position.x = 400.0f;
    fingers[0].buttons = UI_POINTER_BUTTON_LEFT;
    frame_with(fingers, 2, 0, 0, false);
    fingers[1].buttons = UI_POINTER_BUTTON_LEFT;
    frame_with(fingers, 2, 0, 0, false);
    expect_should_be(1, upper.input.pointer_count);
    fingers[1].buttons = 0;
    frame_with(fingers, 2, 0, 0, false);
    expect_should_be(2, upper.clicks);
    fingers[0].buttons = 0;
    frame_with(fingers, 2, 0, 0, false);
    // Fingers that disappear without a release leave nothing behind.
    fingers[0].buttons = UI_POINTER_BUTTON_LEFT;
    frame_with(fingers, 1, 0, 0, false);
    expect_should_be(1, host.press_count);
    frame_with(0, 0, 0, 0, false);
    expect_should_be(0, host.press_count);
    host_end();
    return true;
}

static u8 host_keyboard_focus(void) {
    host_begin();
    add_both();
    const UI_FRAME_EVENT letter = {.type = UI_FRAME_EVENT_CHAR, .codepoint = 'a'};
    const UI_FRAME_EVENT tab = {.type = UI_FRAME_EVENT_KEY_DOWN, .key = KEY_TAB};
    const UI_FRAME_EVENT key_up = {.type = UI_FRAME_EVENT_KEY_UP, .key = KEY_A};
    // Nobody has it: typing is the game's.
    frame_with(0, 0, &letter, 1, false);
    expect_should_be(0, lower.input.event_count + upper.input.event_count);
    expect_to_be_false(ui_host_wants_keyboard());

    frame(10.0f, true);
    frame(10.0f, false);
    expect_to_be_true(ui_host_wants_keyboard());
    frame_with(0, 0, &letter, 1, false);
    expect_should_be(1, lower.input.event_count);
    expect_should_be('a', lower.events[0].codepoint);
    expect_should_be(0, upper.input.event_count);

    // A press on the upper one takes it. The lower one never saw that press, so the host tells it.
    frame(75.0f, true);
    frame(75.0f, false);
    expect_to_be_true(upper.focused);
    expect_to_be_false(lower.focused);
    expect_should_be(1, lower.releases);
    frame_with(0, 0, &letter, 1, false);
    expect_should_be(0, lower.input.event_count);
    expect_should_be(1, upper.input.event_count);

    // Taken by code, with no press.
    lower.focused = true;
    frame_with(0, 0, 0, 0, false);
    expect_to_be_true(lower.focused);
    expect_to_be_false(upper.focused);
    expect_should_be(1, upper.releases);

    // A press on neither: the one that has it lets go.
    frame(300.0f, true);
    expect_should_be(2, lower.releases);
    expect_to_be_false(ui_host_wants_keyboard());
    frame(300.0f, false);

    // Tab goes to the topmost that can use it, key releases to all.
    lower.can_tab = true;
    const UI_FRAME_EVENT both[2] = {tab, key_up};
    frame_with(0, 0, both, 2, false);
    expect_should_be(1, upper.input.event_count);
    expect_should_be(2, lower.input.event_count);
    expect_to_be_true(lower.focused);
    host_end();
    return true;
}

static void nav_frame(E_UI_NAV_ACTION action) {
    const UI_FRAME_EVENT event = {.type = UI_FRAME_EVENT_NAV, .nav = action};
    UI_FRAME_INPUT input = {.events = &event, .event_count = action != UI_NAV_NONE, .nav_scroll = (Vector2){{{0.0f, 0.5f}}}, .width = 800, .height = 600, .scale = 1.0f, .delta_time = 0.016f};
    ui_host_frame_begin(&input);
    ui_host_frame_end(1.0);
}

static u8 host_gamepad(void) {
    host_begin();
    expect_to_be_true(add_both());
    // The game has it until it says otherwise.
    nav_frame(UI_NAV_DOWN);
    expect_should_be(0, lower.input.event_count);
    expect_should_be(0, upper.input.event_count);
    expect_to_be_false(ui_host_nav_begin(0));  // nothing to focus anywhere
    lower.can_nav = upper.can_nav = true;

    // Through the UIs from the top, and back to the game.
    ui_host_nav_next();
    expect_to_be_true(ui_host_wants_gamepad());
    nav_frame(UI_NAV_DOWN);
    expect_should_be(2, upper.input.event_count);
    expect_should_be(UI_NAV_BEGIN, upper.events[0].nav);
    expect_should_be(UI_NAV_DOWN, upper.events[1].nav);
    expect_float_to_be(0.5f, upper.input.nav_scroll.y);
    expect_should_be(0, lower.input.event_count);
    expect_float_to_be(0.0f, lower.input.nav_scroll.y);
    ui_host_nav_next();
    nav_frame(UI_NAV_UP);
    expect_should_be(1, upper.input.event_count);
    expect_should_be(UI_NAV_END, upper.events[0].nav);
    expect_should_be(2, lower.input.event_count);
    ui_host_nav_next();
    expect_to_be_false(ui_host_wants_gamepad());

    // The player goes back.
    lower.goes_back = true;
    expect_to_be_true(ui_host_nav_begin("lower"));
    expect_to_be_true(ui_host_needs_frame(1.0));
    nav_frame(UI_NAV_NONE);
    nav_frame(UI_NAV_CANCEL);
    expect_to_be_false(ui_host_wants_gamepad());

    // A press in the UI keeps it, one elsewhere ends it.
    expect_to_be_true(ui_host_nav_begin("lower"));
    frame(10.0f, false);
    frame(10.0f, true);
    frame(10.0f, false);
    expect_to_be_true(ui_host_wants_gamepad());
    frame(500.0f, true);
    expect_to_be_false(ui_host_wants_gamepad());
    frame(500.0f, false);

    // Its last widget is gone.
    expect_to_be_true(ui_host_nav_begin("upper"));
    upper.can_nav = false;
    nav_frame(UI_NAV_NONE);
    expect_to_be_false(ui_host_wants_gamepad());
    host_end();
    return true;
}

static UI_ACCESS_NODE access_seen[4];
static u32 access_seen_count;
static b8 test_access_wanted(void) { return true; }
static void test_access_set(const UI_ACCESS_NODE* nodes, u32 count) {
    // As the engine's: the salt keeps two UIs that use the same ID apart.
    for (u32 i = 0; i < count && access_seen_count < 4; ++i) {
        access_seen[access_seen_count] = nodes[i];
        access_seen[access_seen_count++].id ^= host.access_salt;
    }
}

static void access_frame_end(UI_PLUGIN* self) {
    FAKE_UI* ui = self->state;
    const UI_ACCESS_NODE node = {.id = 7, .parent = UI_ACCESS_NO_PARENT, .role = UI_ACCESS_BUTTON};
    if (ui->host->accessibility_wanted()) ui->host->accessibility_set(&node, 1);
    fake_frame_end(self);
}

static u8 host_access(void) {
    host_begin();
    host.api.accessibility_wanted = test_access_wanted;
    host.api.accessibility_set = test_access_set;
    access_seen_count = 0;
    UI_PLUGIN a = fake_plugin("lower", &lower), b = fake_plugin("upper", &upper);
    a.frame_end = b.frame_end = access_frame_end;
    const UI_RECT rect = {0, 0, 100, 100};
    expect_to_be_true(ui_host_plugin_add(&a, 1, &rect) && ui_host_plugin_add(&b, 5, &rect));
    frame(300.0f, false);
    expect_should_be(2, access_seen_count);
    expect_to_be_true(access_seen[0].id != access_seen[1].id);
    // What a reader asks for comes back with the UI's own ID, and to the others with one they don't know.
    const u64 id = access_seen[0].id;
    const UI_FRAME_EVENT event = {.type = UI_FRAME_EVENT_ACCESS, .access = UI_ACCESS_ACTION_PRESS, .access_id = id};
    frame_with(0, 0, &event, 1, false);
    expect_should_be(1, upper.input.event_count);
    expect_should_be(1, lower.input.event_count);
    expect_to_be_true((upper.events[0].access_id == 7) != (lower.events[0].access_id == 7));
    host_end();
    // Hosts without it: plugins can still ask.
    host_begin();
    add_both();
    frame(10.0f, false);
    expect_to_be_false(lower.host->accessibility_wanted());
    host_end();
    return true;
}

static u8 host_plugins_and_redraw(void) {
    host_begin();
    // Without plugins there are no frames.
    frame(10.0f, false);
    expect_to_be_false(host.in_frame);
    expect_to_be_true(ui_host_draw_layers_get() == 0);
    expect_to_be_false(ui_host_needs_frame(100.0));

    UI_PLUGIN old = fake_plugin("old", &lower);
    old.api_version++;
    expect_to_be_false(ui_host_plugin_add(&old, 0, 0));
    expect_should_be(0, lower.inits);
    add_both();
    UI_PLUGIN again = fake_plugin("lower", &lower);
    expect_to_be_false(ui_host_plugin_add(&again, 0, 0));
    expect_should_be(1, lower.inits);

    // The earliest request counts, and lasts for one frame.
    lower.redraw_delay = 0.5f;
    upper.redraw_delay = 2.0f;
    frame(300.0f, false);
    expect_to_be_false(ui_host_needs_frame(1.4));
    expect_to_be_true(ui_host_needs_frame(1.6));
    lower.redraw_delay = upper.redraw_delay = -1.0f;
    frame(300.0f, false);
    expect_to_be_false(ui_host_needs_frame(100.0));

    ui_host_gpu_release();
    expect_to_be_true(ui_host_draw_layers_get() == 0);
    expect_to_be_true(ui_host_gpu_rebuild());
    expect_should_be(1, lower.gpu_releases);
    expect_should_be(1, upper.gpu_rebuilds);

    // Removed in the middle of its press: the rest of the press goes to nobody.
    frame(75.0f, true);
    expect_to_be_true(ui_host_plugin_remove("upper"));
    expect_should_be(1, upper.shutdowns);
    expect_should_be(1, ui_host_plugin_count());
    frame(10.0f, true);
    expect_should_be(0, lower.input.pointer_count);
    frame(10.0f, false);
    frame(10.0f, false);
    expect_should_be(1, lower.input.pointer_count);
    expect_should_be(0, lower.clicks);
    host_end();
    expect_should_be(1, lower.shutdowns);
    return true;
}

#ifdef YUI_YWMAA
//START Several pointers in one UI
static UI_SIGNAL core_signals[2];

// Buttons at x 0..100 and 100..200.
static void core_frame(const UI_POINTER* pointers, u32 count) {
    UI_INPUT input = {.pointer_count = count, .delta_time = 0.016f};
    for (u32 i = 0; i < count; ++i) input.pointers[i] = pointers[i];
    ui_input_set(&input);
    ui_begin_frame(400, 300);
    ui_box_root()->layout.axis = UI_AXIS_X;
    for (u32 i = 0; i < 2; ++i) {
        UI_BOX* box = ui_box_make(i ? "b" : "a", UI_BOX_FLAG_CLICKABLE);
        box->size[UI_AXIS_X] = box->size[UI_AXIS_Y] = UI_FIXED(100);
        core_signals[i] = ui_box_signal(box);
    }
    ui_end_frame();
}

static u8 core_several_pointers(void) {
    UI_CONTEXT context;
    UI_CONFIG config = {.max_boxes = 32};
    expect_to_be_true(ui_context_create(&config, &context));
    ui_context_set_current(&context);
    // Two XR controllers, each over a button.
    UI_POINTER rays[2] = {{.id = 7, .type = UI_POINTER_TYPE_RAY, .position = (Vector2){{{50, 50}}}},
                          {.id = 8, .type = UI_POINTER_TYPE_RAY, .position = (Vector2){{{150, 50}}}}};
    core_frame(rays, 2);
    core_frame(rays, 2);
    expect_to_be_true(core_signals[0].hovered);
    // The second one presses, so it takes over. The first can't get in between until it lets go.
    rays[1].buttons = UI_POINTER_BUTTON_LEFT;
    core_frame(rays, 2);
    expect_to_be_true(core_signals[1].press_started);
    rays[0].buttons = UI_POINTER_BUTTON_LEFT;
    core_frame(rays, 2);
    expect_to_be_true(core_signals[1].pressed);
    expect_to_be_false(core_signals[0].pressed);
    rays[1].buttons = 0;
    core_frame(rays, 2);
    expect_to_be_true(core_signals[1].clicked);
    // The first is still held from before: not a press now, nor a click when released.
    core_frame(rays, 2);
    expect_to_be_false(core_signals[0].press_started);
    rays[0].buttons = 0;
    core_frame(rays, 2);
    expect_to_be_false(core_signals[0].clicked);
    rays[0].buttons = UI_POINTER_BUTTON_LEFT;
    core_frame(rays, 2);
    expect_to_be_true(core_signals[0].press_started);
    // It disappears while held: no click, and the other works right away.
    core_frame(&rays[1], 1);
    expect_to_be_false(core_signals[0].clicked);
    rays[1].buttons = UI_POINTER_BUTTON_LEFT;
    core_frame(&rays[1], 1);
    expect_to_be_true(core_signals[1].press_started);
    ui_context_destroy(&context);
    return true;
}
//END Several pointers in one UI
#endif

//START Panels in the world
static u32 pictures_destroyed;

static void test_picture_destroy(UI_WORLD_PANEL* panel) {
    (void)panel;
    pictures_destroyed++;
}

// The screen looks along -Z, straight on: pixel (400, 300) is x = 0, y = 0, and 100 pixels are one unit.
static b8 test_ray(Vector2 point, UI_RAY* out_ray) {
    *out_ray = (UI_RAY){.origin = {{{(point.x - 400.0f) / 100.0f, (300.0f - point.y) / 100.0f, 10.0f}}}, .direction = {{{0.0f, 0.0f, -1.0f}}}};
    return true;
}

// A pose has to turn the axes to where the matrix takes the rectangle's sides, also for half turns.
static u8 world_rectangle_pose(void) {
    const Quaternion turns[6] = {{{{0.0f, 0.0f, 0.0f, 1.0f}}}, {{{0.0f, 1.0f, 0.0f, 0.0f}}}, {{{1.0f, 0.0f, 0.0f, 0.0f}}},
                                 {{{0.0f, 0.0f, 1.0f, 0.0f}}}, {{{0.5f, -0.5f, 0.5f, 0.5f}}}, {{{0.1f, 0.7f, -0.3f, -0.2f}}}};
    Matrice4 view = Matrice4_multiply(Matrice4_translation((Vector3){{{1.0f, -2.0f, 3.0f}}}), Matrice4_euler_y(0.7f));
    for (u32 i = 0; i < 6; ++i) {
        UI_WORLD_PANEL panel = {.config = {.width = 200, .height = 100, .world_width = 2.0f}};
        ui_world_panel_place(&panel, (Vector3){{{4.0f, 5.0f, 6.0f}}}, turns[i]);
        Vector2 middles[2] = {{{{200.0f, 50.0f}}}, {{{100.0f, 0.0f}}}};  // of its right and upper side
        Vector3 sides[2];
        for (u32 s = 0; s < 2; ++s) sides[s] = Vector3_sub(ui_world_panel_point(&panel, middles[s]), panel.config.position);
        UI_WORLD_PANEL seen = panel;  // the same, in the view's space
        ui_world_rectangle_pose(panel.config.position, sides[0], sides[1], &view, &seen.config.position, &seen.config.orientation);
        for (u32 s = 0; s < 2; ++s) {
            Vector3 world = ui_world_panel_point(&panel, middles[s]);
            Vector4 expected = Vector4_multiply_Matrice4((Vector4){{{world.x, world.y, world.z, 1.0f}}}, view);
            Vector3 point = ui_world_panel_point(&seen, middles[s]);
            for (u32 axis = 0; axis < 3; ++axis) expect_to_be_true(yabs(expected.elements[axis] - point.elements[axis]) < 0.001f);
        }
    }
    return true;
}

static void frame_panels(f32 x, f32 y, b8 down, const UI_FRAME_EVENT* event, UI_WORLD_PANEL* a, UI_WORLD_PANEL* b) {
    UI_POINTER pointer = {.position = (Vector2){{{x, y}}}, .buttons = down ? UI_POINTER_BUTTON_LEFT : 0};
    UI_FRAME_INPUT input = {.pointers = &pointer, .pointer_count = 1, .events = event, .event_count = event ? 1 : 0, .width = 800, .height = 600, .scale = 1.0f, .delta_time = 0.016f};
    ui_host_frame_begin(&input);
    UI_WORLD_PANEL* panels[2] = {a, b};
    for (u32 i = 0; i < 2; ++i) {
        if (panels[i] && ui_world_panel_begin(panels[i])) ui_world_panel_end(panels[i]);
    }
    ui_host_frame_end(1.0);
}

static u8 world_panel_placement(void) {
    UI_WORLD_PANEL panel = {.config = {.width = 200, .height = 100, .world_width = 2.0f, .position = {{{5.0f, 1.0f, -3.0f}}}, .orientation = Quaternion_identity()}};
    Vector2 point;
    f32 distance;
    UI_RAY ray = {.origin = {{{4.5f, 1.25f, 0.0f}}}, .direction = {{{0.0f, 0.0f, -1.0f}}}};
    expect_to_be_true(ui_world_panel_ray_point(&panel, &ray, &point, &distance));
    expect_float_to_be(50.0f, point.x);
    expect_float_to_be(25.0f, point.y);
    expect_float_to_be(3.0f, distance);
    ray.direction = (Vector3){{{0.0f, 0.0f, 1.0f}}};
    expect_to_be_false(ui_world_panel_ray_point(&panel, &ray, &point, &distance));  // away from it
    ray.origin.z = -6.0f;
    expect_to_be_false(ui_world_panel_ray_point(&panel, &ray, &point, &distance));  // from behind

    // A quarter turn to the left, seen from above: the front looks along +X, and the picture's right is at -Z.
    f32 half = Y_PI * 0.25f;
    ui_world_panel_place(&panel, (Vector3){{{0.0f, 0.0f, 0.0f}}}, (Quaternion){{{0.0f, ysin(half), 0.0f, ycos(half)}}});
    ray = (UI_RAY){.origin = {{{4.0f, 0.0f, -0.5f}}}, .direction = {{{-1.0f, 0.0f, 0.0f}}}};
    expect_to_be_true(ui_world_panel_ray_point(&panel, &ray, &point, &distance));
    expect_float_to_be(150.0f, point.x);
    expect_float_to_be(50.0f, point.y);
    Vector3 world = ui_world_panel_point(&panel, point);
    expect_float_to_be(0.0f, world.x);
    expect_float_to_be(-0.5f, world.z);
    expect_float_to_be(1.0f, ui_world_panel_height(&panel));
    return true;
}

static u8 world_panel_input(void) {
    host_begin();
    host.ray_from_point = test_ray;
    host.panel_picture_destroy = test_picture_destroy;
    pictures_destroyed = 0;
    // A UI on the screen at 0..100, a panel in the middle, one behind it that is wider, both 200 pixels per unit.
    const UI_RECT screen_rect = {0, 0, 100, 600}, all = {0, 0, 1000, 400};
    static FAKE_UI near_ui, far_ui;
    near_ui = far_ui = (FAKE_UI){.redraw_delay = -1.0f, .cursor = UI_CURSOR_HAND};
    UI_PLUGIN screen_plugin = fake_plugin("lower", &lower), near_plugin = fake_plugin("panel", &near_ui), far_plugin = fake_plugin("panel", &far_ui);
    expect_to_be_true(ui_host_plugin_add(&screen_plugin, 0, &screen_rect));
    UI_WORLD_PANEL_CONFIG config = {.width = 400, .height = 400, .world_width = 2.0f, .scale = 1.5f};
    UI_WORLD_PANEL* front = ui_world_panel_create(&near_plugin, &config, &all);
    config = (UI_WORLD_PANEL_CONFIG){.width = 1000, .height = 400, .world_width = 5.0f, .position = {{{0.0f, 0.0f, -2.0f}}}};
    UI_WORLD_PANEL* back = ui_world_panel_create(&far_plugin, &config, &all);
    expect_to_be_true((front && back));
    expect_to_be_true(front->entry.plugin.is_panel);

    frame_panels(400, 300, false, 0, front, back);  // they have no picture yet, so nothing hits them
    expect_should_be(0, near_ui.input.pointer_count);
    expect_should_be(400, (u32)near_ui.input.width);
    expect_float_to_be(1.5f, near_ui.input.scale);
    expect_to_be_true((front->dirty && back->dirty));
    frame_panels(400, 300, false, 0, front, back);
    expect_should_be(1, near_ui.input.pointer_count);
    expect_should_be(0, far_ui.input.pointer_count);  // the front one covers it
    expect_float_to_be(200.0f, near_ui.pointers[0].position.x);
    expect_to_be_true(ui_host_wants_pointer());
    expect_to_be_true(ui_host_contains_point(400, 300));
    expect_should_be(UI_CURSOR_HAND, applied_cursor);
    frame_panels(600, 300, false, 0, front, back);
    expect_should_be(0, near_ui.input.pointer_count);
    expect_should_be(1, far_ui.input.pointer_count);
    expect_float_to_be(900.0f, far_ui.pointers[0].position.x);
    frame_panels(400, 550, false, 0, front, back);
    expect_to_be_false(ui_host_wants_pointer());

    // A press stays with its panel, also outside of it and over the screen's UI, and brings it the keyboard.
    frame_panels(400, 300, true, 0, front, back);
    frame_panels(50, 300, true, 0, front, back);
    expect_should_be(1, near_ui.input.pointer_count);
    expect_should_be(0, lower.input.pointer_count);
    expect_float_to_be(-500.0f, near_ui.pointers[0].position.x);
    frame_panels(400, 300, true, 0, front, back);
    frame_panels(400, 300, false, 0, front, back);
    expect_should_be(1, near_ui.clicks);
    expect_to_be_true(ui_host_wants_keyboard());
    UI_FRAME_EVENT typed = {.type = UI_FRAME_EVENT_CHAR, .codepoint = 'x'};
    frame_panels(400, 550, false, &typed, front, back);
    expect_should_be(1, near_ui.input.event_count);
    expect_should_be(0, far_ui.input.event_count);
    expect_should_be(0, lower.input.event_count);

    // A press on the screen's UI takes it away. So does not building the panel.
    frame_panels(50, 300, true, 0, front, back);
    expect_should_be(1, near_ui.releases);
    frame_panels(50, 300, false, 0, front, back);
    frame_panels(400, 300, true, 0, front, back);
    frame_panels(400, 300, false, 0, 0, back);
    expect_should_be(2, near_ui.releases);
    expect_to_be_false(ui_host_wants_keyboard());

    // Time adds up while it isn't built.
    frame_panels(400, 550, false, 0, front, back);
    expect_float_to_be(0.032f, near_ui.input.delta_time);
    ui_world_panel_show(front, false);
    u32 frames = near_ui.frames;
    frame_panels(400, 300, false, 0, front, back);
    expect_should_be(frames, near_ui.frames);
    expect_should_be(1, far_ui.input.pointer_count);

    ui_world_panel_destroy(back);
    expect_should_be(1, far_ui.shutdowns);
    host_end();
    expect_should_be(1, near_ui.shutdowns);
    expect_should_be(2, pictures_destroyed);
    return true;
}

// Two controllers, each on a panel of its own at the same time.
static u8 world_panel_rays(void) {
    host_begin();
    const UI_RECT all = {0, 0, 400, 400};
    static FAKE_UI uis[2];
    UI_WORLD_PANEL* panels[2];
    for (u32 i = 0; i < 2; ++i) {
        uis[i] = (FAKE_UI){.redraw_delay = -1.0f};
        UI_PLUGIN plugin = fake_plugin("panel", &uis[i]);
        UI_WORLD_PANEL_CONFIG config = {.width = 400, .height = 400, .world_width = 1.0f, .position = {{{i * 2.0f, 0.0f, -1.0f}}}};
        panels[i] = ui_world_panel_create(&plugin, &config, &all);
    }
    for (u32 f = 0; f < 4; ++f) {
        UI_HOST_RAY rays[2] = {0};
        for (u32 i = 0; i < 2; ++i) {
            rays[i].pointer = (UI_POINTER){.id = 100 + i, .type = UI_POINTER_TYPE_RAY, .buttons = f == 2 ? UI_POINTER_BUTTON_LEFT : 0, .scroll = {{{0.0f, 0.5f * i}}}};
            rays[i].ray = (UI_RAY){.origin = {{{i * 2.0f, 0.0f, 1.0f}}}, .direction = {{{0.0f, 0.0f, -1.0f}}}};
        }
        ui_host_rays_set(rays, 2);
        frame_panels(0, 0, false, 0, panels[0], panels[1]);
    }
    for (u32 i = 0; i < 2; ++i) {
        expect_should_be(1, uis[i].clicks);
        expect_should_be(1, uis[i].input.pointer_count);
        expect_should_be(100 + i, uis[i].pointers[0].id);
        expect_float_to_be(200.0f, uis[i].pointers[0].position.x);
        expect_float_to_be(0.5f * i, uis[i].pointers[0].scroll.y);
        const UI_HOST_RAY* ray = ui_host_ray_get(100 + i);
        expect_to_be_true((ray && ray->panel == panels[i]));
        expect_float_to_be(2.0f, ray->distance);
    }
    expect_to_be_true(ui_host_ray_get(7) == 0);
    expect_to_be_false(ui_host_wants_pointer());  // the mouse is somewhere else
    host_end();
    return true;
}

static u8 world_panel_redraw(void) {
    host_begin();
    const UI_RECT all = {0, 0, 400, 400};
    static FAKE_UI ui;
    ui = (FAKE_UI){.redraw_delay = -1.0f};
    UI_PLUGIN plugin = fake_plugin("panel", &ui);
    UI_WORLD_PANEL_CONFIG config = {.width = 400, .height = 400, .world_width = 1.0f};
    UI_WORLD_PANEL* panel = ui_world_panel_create(&plugin, &config, &all);
    frame_panels(0, 0, false, 0, panel, 0);
    expect_to_be_true(panel->dirty);
    expect_should_be(1, panel->drawing.data.command_count);
    ui_world_panel_drawn(panel);
    expect_to_be_true(panel->drawing.memory == 0);
    frame_panels(0, 0, false, 0, panel, 0);
    expect_to_be_false(panel->dirty);
    ui.command.scissor.w = 7.0f;
    frame_panels(0, 0, false, 0, panel, 0);
    expect_to_be_true(panel->dirty);
    expect_float_to_be(7.0f, panel->drawing.data.commands[0].scissor.w);
    ui_world_panel_drawn(panel);
    ui_world_panel_redraw(panel);
    frame_panels(0, 0, false, 0, panel, 0);
    expect_to_be_true(panel->dirty);
    ui_world_panel_drawn(panel);
    ui_host_gpu_release();
    expect_should_be(1, ui.gpu_releases);
    expect_to_be_true(ui_host_gpu_rebuild());
    frame_panels(0, 0, false, 0, panel, 0);
    expect_to_be_true(panel->dirty);
    host_end();
    return true;
}
//END Panels in the world

//START Windows of the system
static struct {
    u32 opened, closed, moves, begins, ends;
    b8 refuses;
    UI_POINTER pointer;
    b8 close_requested;
    E_UI_CURSOR cursor;
} system_fake;

static b8 system_open(UI_HOST_WINDOW* window, const UI_HOST_WINDOW_CONFIG* config) {
    if (system_fake.refuses) return false;
    system_fake.opened++;
    return true;
}
static void system_close(UI_HOST_WINDOW* window) {
    system_fake.closed++;
}
static void system_begin(UI_HOST_WINDOW* window, const UI_HOST_WINDOW_CONFIG* config, UI_FRAME_INPUT* input, UI_HOST_WINDOW_INFO* out_info) {
    system_fake.begins++;
    input->pointers = &system_fake.pointer;
    input->pointer_count = 1;
    input->width = config->size.x;
    *out_info = (UI_HOST_WINDOW_INFO){.width = config->size.x, .height = config->size.y, .scale = 1.0f, .close_requested = system_fake.close_requested};
}
static void system_end(UI_HOST_WINDOW* window) {
    system_fake.ends++;
}
static void system_cursor(E_UI_CURSOR cursor) {
    system_fake.cursor = cursor;
}
static void system_move(UI_HOST_WINDOW* window) {
    system_fake.moves++;
}
static const UI_HOST_WINDOW_BACKEND system_backend = {.open = system_open, .close = system_close, .begin = system_begin, .end = system_end,
                                                      .cursor_apply = system_cursor, .move_begin = system_move};

// The window's instance has its own state, so a window is a plugin with another one.
static FAKE_UI window_ui;
static b8 window_init(UI_PLUGIN* self, const UI_HOST_API* api, const void* config) {
    if (self->is_panel) self->state = &window_ui;
    return fake_init(self, api, config);
}

static UI_PLUGIN* windows_host_begin(void) {
    host_begin();
    system_fake = (typeof(system_fake)){.pointer = {.position = {{{300.0f, 300.0f}}}}};
    window_ui = (FAKE_UI){.redraw_delay = -1.0f, .cursor = UI_CURSOR_TEXT};
    ui_host_windows_enable(&host, &system_backend);
    UI_PLUGIN plugin = fake_plugin("lower", &lower);
    plugin.init = window_init;
    const UI_RECT rect = {0, 0, 100, 100};
    ui_host_plugin_add(&plugin, 1, &rect);
    return ui_host_plugin_get("lower");
}

static const UI_RECT window_rect = {0, 0, 50, 50};
static b8 window_frame(UI_PLUGIN* self, u64 key, UI_HOST_WINDOW_INFO* out_info) {
    const UI_FRAME_INPUT input = {.width = 800, .height = 600, .scale = 1.0f, .delta_time = 0.016f};
    const UI_HOST_WINDOW_CONFIG config = {.title = "W", .size = {{{400.0f, 200.0f}}}, .plugin_config = &window_rect};
    ui_host_frame_begin(&input);
    b8 is_built = key && host.api.windows->begin(self, key, &config, out_info);
    if (is_built) host.api.windows->end();
    ui_host_frame_end(1.0);
    return is_built;
}

static u8 window_life(void) {
    UI_PLUGIN* plugin = windows_host_begin();
    UI_HOST_WINDOW_INFO info;
    expect_to_be_true(plugin != 0 && host.api.windows != 0);
    // It opens with its first frame, and only then.
    expect_to_be_true(window_frame(plugin, 7, &info));
    expect_to_be_true(window_frame(plugin, 7, &info));
    expect_should_be(1, system_fake.opened);
    expect_should_be(1, window_ui.inits);
    expect_should_be(2, window_ui.frames);
    expect_float_to_be(400.0f, window_ui.input.width);
    expect_float_to_be(800.0f, lower.input.width);
    expect_to_be_true(ui_host_window_find(7) != 0);
    // The main window's keys mean something else.
    expect_to_be_false(window_frame(plugin, UI_HOST_WINDOW_OUTSIDE, &info));
    expect_should_be(1, system_fake.closed);  // not built, so it closed
    expect_should_be(1, window_ui.shutdowns);
    expect_to_be_true(ui_host_window_find(7) == 0);

    // The user's wish is only passed on.
    system_fake.close_requested = true;
    window_frame(plugin, 8, &info);
    expect_to_be_true(info.close_requested);
    expect_to_be_true(ui_host_window_find(8) != 0);
    system_fake.refuses = true;
    expect_to_be_false(window_frame(plugin, 9, &info));
    expect_should_be(system_fake.opened, system_fake.closed);

    // Nothing stays open without the plugin or the host.
    system_fake.refuses = false;
    window_frame(plugin, 8, &info);
    ui_host_plugin_remove("lower");
    expect_should_be(system_fake.opened, system_fake.closed);
    expect_should_be(window_ui.inits, window_ui.shutdowns);
    host_end();
    return true;
}

static u8 window_drawing(void) {
    UI_PLUGIN* plugin = windows_host_begin();
    UI_HOST_WINDOW_INFO info;
    window_frame(plugin, 7, &info);
    UI_HOST_WINDOW* window = ui_host_window_find(7);
    expect_to_be_true(window->is_changed);
    expect_should_be(1, window->drawing.data.command_count);
    ui_host_window_drawn(window);
    window_frame(plugin, 7, &info);
    expect_to_be_false(window->is_changed);  // so it isn't drawn
    window_ui.command.scissor.w = 5.0f;
    window_frame(plugin, 7, &info);
    expect_to_be_true(window->is_changed);
    // A copy: the instances share the original.
    window_ui.command.scissor.w = 6.0f;
    expect_float_to_be(5.0f, window->drawing.data.commands[0].scissor.w);

    // Its redraws are its own.
    ui_host_window_drawn(window);
    expect_to_be_false(ui_host_windows_need_frame(100.0));
    window_ui.redraw_delay = 0.5f;
    window_frame(plugin, 7, &info);
    expect_to_be_false(ui_host_windows_need_frame(1.2));
    expect_to_be_true(ui_host_windows_need_frame(1.6));
    expect_to_be_false(ui_host_needs_frame(1.6));

    // After the renderer was rebuilt it has to be drawn again, whatever it shows.
    ui_host_window_drawn(window);
    ui_host_gpu_release();
    expect_should_be(1, window_ui.gpu_releases);
    expect_to_be_true(ui_host_gpu_rebuild());
    expect_to_be_true(window->is_changed);
    window_frame(plugin, 7, &info);
    expect_to_be_true(window->is_changed && window->drawing.data.command_count == 1);
    host_end();
    return true;
}

static u8 window_input(void) {
    UI_PLUGIN* plugin = windows_host_begin();
    UI_HOST_WINDOW_INFO info;
    // The cursor of one doesn't change the other's.
    system_fake.pointer.position = (Vector2){{{10.0f, 10.0f}}};
    window_frame(plugin, 7, &info);
    expect_should_be(UI_CURSOR_TEXT, system_fake.cursor);
    expect_should_be(UI_CURSOR_DEFAULT, applied_cursor);

    // A press in one takes the keyboard from the other.
    lower.focused = true;
    system_fake.pointer.buttons = UI_POINTER_BUTTON_LEFT;
    window_frame(plugin, 7, &info);
    expect_to_be_true(ui_host_window_wants_keyboard(ui_host_window_find(7)));
    expect_to_be_false(lower.focused);
    system_fake.pointer.buttons = 0;
    window_frame(plugin, 7, &info);
    UI_POINTER press = {.position = {{{10.0f, 10.0f}}}, .buttons = UI_POINTER_BUTTON_LEFT};
    frame_with(&press, 1, 0, 0, false);
    expect_to_be_true(lower.focused);
    expect_to_be_false(window_ui.focused);
    host_end();
    return true;
}
//END Windows of the system

static b8 test_builtin_create(void* out_interface) {
    expect_should_be(0, *(u32*)out_interface);  // cleared before it is filled
    *(u32*)out_interface = 42;
    return true;
}

static u8 plugin_loader_builtin(void) {
    u32 value = 7;
    expect_to_be_true(plugin_builtin_register("test_builtin", test_builtin_create));
    expect_to_be_true(plugin_load("test_builtin"));
    expect_to_be_true(plugin_create_interface("test_builtin", &value, sizeof(value)));
    expect_should_be(42, value);
    expect_to_be_false(plugin_builtin_register("", test_builtin_create));
    expect_to_be_false(plugin_load("no_such_plugin"));
    expect_to_be_false(plugin_load("no_such_plugin"));
    return true;
}

void ui_host_register_tests() {
    test_manager_register_test(host_layer_order, "UI host: drawing, pointer and cursor by layer");
    test_manager_register_test(host_pointer_capture, "UI host: a press stays with the UI it started in");
    test_manager_register_test(host_two_fingers, "UI host: two fingers on two UIs");
    test_manager_register_test(host_keyboard_focus, "UI host: one UI has the keyboard");
    test_manager_register_test(host_gamepad, "UI host: gamepads go to one UI, or the game");
    test_manager_register_test(host_access, "UI host: screen reader nodes and actions of two UIs");
    test_manager_register_test(host_plugins_and_redraw, "UI host: adding, removing, redraws and GPU rebuilds");
#ifdef YUI_YWMAA
    test_manager_register_test(core_several_pointers, "UI: several pointers, one at a time");
#endif
    test_manager_register_test(world_panel_placement, "World panel: where a ray hits it");
    test_manager_register_test(world_rectangle_pose, "World panel: its pose in another space");
    test_manager_register_test(world_panel_input, "World panel: mouse, keyboard, hiding and time");
    test_manager_register_test(world_panel_rays, "World panel: two controllers on two panels");
    test_manager_register_test(world_panel_redraw, "World panel: drawn only when it changes");
    test_manager_register_test(window_life, "UI windows: open while they are built, and close with their plugin");
    test_manager_register_test(window_drawing, "UI windows: drawn only when they change, and after a rebuild");
    test_manager_register_test(window_input, "UI windows: each has its cursor, and one the keyboard");
    test_manager_register_test(host_files, "UI host: files go to the topmost UI under them");
    test_manager_register_test(plugin_loader_builtin, "Plugin loader: compiled-in plugins");
}
