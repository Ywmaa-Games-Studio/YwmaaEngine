#include "ui_gui_tests.h"
#include "../test_manager.h"
#include "../expect.h"

#include <core/ymemory.h>
#include <defines.h>
#include <input/input.h>
#include <math/ymath.h>
#include <stdio.h>
#include <string.h>
#include <systems/performance_overlay.h>
#include <ui/gui.h>
#include <ui/ui_host.h>
#include <ui/ui_world_panel.h>
#include <ui/ui_xr_ray.h>
#ifdef YUI_YWMAA
#include <ui/ui_core.h>
#include <ywmaa_ui_plugin_main.h>
#endif
#ifdef YUI_IMGUI
#include <imgui_ui_plugin_main.h>
#endif

// The common widgets, on the real UIs, in a host without an engine.

//START Host
static UI_HOST host;
static u32 allocations, textures;

static void* test_allocate(u64 size) {
    allocations++;
    void* memory = yallocate_aligned(size, 16, MEMORY_TAG_UI);
    yzero_memory(memory, size);
    return memory;
}

static void test_free(void* memory) {
    if (!memory) return;
    allocations--;
    yfree(memory);
}

static void test_log(E_UI_LOG_LEVEL level, const char* message) {
    (void)level;
    printf("%s\n", message);
}

static UI_TEXTURE test_texture_create(u32 width, u32 height, const u8* pixels) {
    if (!width || !height || !pixels) return 0;
    textures++;
    return (UI_TEXTURE)test_allocate(16);
}

static void test_texture_update(UI_TEXTURE texture, const u8* pixels) {
    (void)texture;
    (void)pixels;
}

static void test_texture_destroy(UI_TEXTURE texture) {
    textures--;
    test_free(texture);
}

static void* test_font_load(const char* name, u64* out_size) {
    (void)name;
    FILE* file = fopen("assets/fonts/NotoSansArabic-Regular.ttf", "rb");
    if (!file) return 0;
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    rewind(file);
    void* data = test_allocate((u64)size);
    *out_size = fread(data, 1, (size_t)size, file);
    fclose(file);
    return data;
}

static char clipboard[64];
static b8 clipboard_requested;

static void test_clipboard_set(const char* text, u32 length) {
    u32 count = length < sizeof(clipboard) - 1 ? length : sizeof(clipboard) - 1;
    memcpy(clipboard, text, count);
    clipboard[count] = 0;
}

static void test_clipboard_request(void) {
    clipboard_requested = true;
}

static void host_begin(void) {
    allocations = textures = 0;
    clipboard_requested = false;
    const UI_HOST_API api = {
        .allocate = test_allocate, .free = test_free, .log = test_log, .clipboard_set = test_clipboard_set, .clipboard_request = test_clipboard_request,
        .texture_create = test_texture_create, .texture_update = test_texture_update, .texture_destroy = test_texture_destroy,
        .font_file_load = test_font_load, .font_file_free = test_free};
    ui_host_create(&api, &host);
    ui_host_set_current(&host);
}

static void frame_begin(Vector2 pointer, u32 buttons, const UI_FRAME_EVENT* events, u32 event_count) {
    UI_POINTER mouse = {.id = 0, .position = pointer, .buttons = buttons};
    UI_FRAME_INPUT input = {.pointers = &mouse, .pointer_count = 1, .events = events, .event_count = event_count, .width = 800, .height = 600, .scale = 1.0f, .delta_time = 0.016f};
    ui_host_frame_begin(&input);
}
//END Host

//START The same window in any UI
typedef struct GUI_VALUES {
    u32 clicks;
    b8 checked;
    f32 amount;
    i32 choice;
    i32 tab;
    b8 tree_open;
    char name[32];
} GUI_VALUES;

static void window_build(GUI_VALUES* v) {
    static const char* const items[3] = {"One", "Two", "Three"};
    GUI_WINDOW_CONFIG config = {.position = {{{100, 50}}}, .size = {{{300, 500}}}};
    if (gui_window_begin("Test window", &config, 0)) {
        gui_label("A label");
        gui_paragraph("A longer text that wraps when the window is too narrow for it.");
        gui_separator();
        if (gui_button("Press")) v->clicks++;
        gui_tooltip("Counts");
        gui_checkbox("Check", &v->checked);
        gui_slider("##amount", &v->amount, 0.0f, 10.0f);
        gui_text_input("##name", v->name, sizeof(v->name));
        gui_row_begin();
        gui_label("In a");
        gui_label("row");
        gui_row_end();
        gui_dropdown("##choice", &v->choice, items, 3);
        gui_tabs("tabs", &v->tab, items, 3);
        gui_scroll_begin("scroll", 80.0f);
        for (u32 i = 0; i < 10; ++i) {
            gui_id_push(i);
            gui_label("Item");
            gui_id_pop();
        }
        gui_scroll_end();
        if (gui_tree_item_begin("Tree", &v->tree_open)) {
            gui_tree_leaf("Leaf");
            gui_tree_item_end();
        }
    }
    gui_window_end();
}

static void frame(GUI_VALUES* v, f32 x, f32 y, b8 down) {
    frame_begin((Vector2){{{x, y}}}, down ? UI_POINTER_BUTTON_LEFT : 0, 0, 0);
    window_build(v);
    ui_host_frame_end(0.0);
}

static void click(GUI_VALUES* v, f32 x, f32 y) {
    frame(v, x, y, false);
    frame(v, x, y, false);
    frame(v, x, y, true);
    frame(v, x, y, true);
    frame(v, x, y, false);
    frame(v, x, y, false);
}

static u8 widgets_work(b8 (*create)(void*), const char* name, const void* config) {
    host_begin();
    UI_PLUGIN plugin = {0};
    expect_to_be_true(create(&plugin));
    expect_to_be_true(ui_host_plugin_add(&plugin, 0, config));
    GUI_VALUES v = {0};
    for (u32 i = 0; i < 3; ++i) frame(&v, 700, 590, false);
    expect_to_be_true(ui_host_draw_layers_get() != 0);
    expect_to_be_true(textures > 0);
    expect_to_be_true(ui_host_contains_point(200, 100));
    expect_to_be_false(ui_host_contains_point(700, 590));
    expect_to_be_false(ui_host_wants_pointer());

    // Where the widgets are differs between UIs: click down the window until each has reacted.
    f32 button_y = 0.0f, check_y = 0.0f, slider_y = 0.0f, input_y = 0.0f;
    for (f32 y = 76.0f; y < 420.0f && !input_y; y += 6.0f) {
        GUI_VALUES before = v;
        click(&v, 125, y);
        if (v.clicks != before.clicks && !button_y) button_y = y;
        if (v.checked != before.checked && !check_y) check_y = y;
        if (v.amount != before.amount && !slider_y) slider_y = y;
        if (slider_y && ui_host_wants_keyboard()) input_y = y;
    }
    expect_to_be_true(button_y > 0.0f);
    expect_to_be_true(check_y > button_y);
    expect_to_be_true(slider_y > check_y);
    expect_to_be_true(input_y > slider_y);
    expect_to_be_true(v.amount > 0.0f && v.amount < 5.0f);

    // Type, then paste.
    UI_FRAME_EVENT typed[2] = {{.type = UI_FRAME_EVENT_CHAR, .codepoint = 'h'}, {.type = UI_FRAME_EVENT_CHAR, .codepoint = 'i'}};
    frame_begin((Vector2){{{125, input_y}}}, 0, typed, 2);
    window_build(&v);
    ui_host_frame_end(0.0);
    for (u32 i = 0; i < 4; ++i) frame(&v, 125, input_y, false);
    expect_to_be_true(strcmp(v.name, "hi") == 0);
    UI_FRAME_EVENT paste_key = {.type = UI_FRAME_EVENT_KEY_DOWN, .key = KEY_V, .modifiers = UI_FRAME_MODIFIER_CONTROL};
    frame_begin((Vector2){{{125, input_y}}}, 0, &paste_key, 1);
    window_build(&v);
    ui_host_frame_end(0.0);
    frame(&v, 125, input_y, false);
    expect_to_be_true(clipboard_requested);
    UI_FRAME_EVENT paste = {.type = UI_FRAME_EVENT_PASTE, .text = " there", .text_length = 6};
    frame_begin((Vector2){{{125, input_y}}}, 0, &paste, 1);
    window_build(&v);
    ui_host_frame_end(0.0);
    for (u32 i = 0; i < 6; ++i) frame(&v, 125, input_y, false);
    expect_to_be_true(strcmp(v.name, "hi there") == 0);

    // A press on nothing gives the keyboard back.
    click(&v, 700, 590);
    expect_to_be_false(ui_host_wants_keyboard());

    // Its textures don't survive a renderer rebuild, and come back.
    ui_host_gpu_release();
    expect_should_be(0, textures);
    expect_to_be_true(ui_host_gpu_rebuild());
    frame(&v, 700, 590, false);
    frame(&v, 700, 590, false);
    expect_to_be_true(textures > 0);

    expect_to_be_true(host.plugin_count == 1 && strcmp(host.plugins[0]->plugin.name, name) == 0);
    ui_host_destroy(&host);
    ui_host_set_current(0);
    expect_should_be(0, textures);
    expect_should_be(0, allocations);
    return true;
}

// The same widgets by keys, in two languages.
static void keys_window_build(GUI_VALUES* v, b8 other) {
    static const char* const items[3] = {"One", "Two", "Three"};
    GUI_WINDOW_CONFIG config = {.position = {{{100, 50}}}, .size = {{{300, 500}}}};
    if (gui_window_begin_key("window", other ? "Fenster" : "Window", &config, 0)) {
        if (gui_button_key("press", other ? "Bitte hier klicken" : "Press this")) v->clicks++;
        gui_checkbox_key("check", other ? "Eingeschaltet" : "Switched on", &v->checked);
        gui_slider_key("amount", other ? "Menge" : "Amount", &v->amount, 0.0f, 10.0f);
        gui_text_input_key("name", other ? "Ihr Name" : "Name", v->name, sizeof(v->name));
        gui_dropdown_key("choice", other ? "Auswahl" : "Choice", &v->choice, items, 3);
        if (gui_tree_item_begin_key("tree", other ? "Baum" : "Tree", &v->tree_open)) {
            gui_tree_leaf_key("leaf", other ? "Blatt" : "Leaf");
            gui_tree_item_end();
        }
        if (gui_button_key(0, "Without a key")) v->tab++;
    }
    gui_window_end();
}

static void keys_frame(GUI_VALUES* v, f32 x, f32 y, b8 down, b8 other) {
    frame_begin((Vector2){{{x, y}}}, down ? UI_POINTER_BUTTON_LEFT : 0, 0, 0);
    keys_window_build(v, other);
    ui_host_frame_end(0.0);
}

// Clicks, drags and typing go on when the texts change in the middle.
static u8 keys_work(b8 (*create)(void*), const void* config) {
    host_begin();
    UI_PLUGIN plugin = {0};
    expect_to_be_true(create(&plugin));
    expect_to_be_true(ui_host_plugin_add(&plugin, 0, config));
    GUI_VALUES v = {0};
    for (u32 i = 0; i < 3; ++i) keys_frame(&v, 700, 590, false, false);

    b8 was_checked = false;
    f32 slider_y = 0.0f, input_y = 0.0f;
    for (f32 y = 76.0f; y < 420.0f && !input_y; y += 6.0f) {
        const f32 amount = v.amount;
        // Pressed in one language and released in the other.
        for (u32 i = 0; i < 6; ++i) keys_frame(&v, 125, y, i == 2 || i == 3, i >= 3);
        was_checked |= v.checked;
        if (v.amount != amount && !slider_y) slider_y = y;
        if (slider_y && ui_host_wants_keyboard()) input_y = y;
    }
    expect_to_be_true(v.clicks > 0);
    expect_to_be_true(was_checked);
    expect_to_be_true(slider_y > 0.0f);
    expect_to_be_true(input_y > slider_y);

    for (u32 i = 0; i < 2; ++i) {
        const UI_FRAME_EVENT typed = {.type = UI_FRAME_EVENT_CHAR, .codepoint = 'a' + i};
        frame_begin((Vector2){{{125, input_y}}}, 0, &typed, 1);
        keys_window_build(&v, i);
        ui_host_frame_end(0.0);
        for (u32 k = 0; k < 3; ++k) keys_frame(&v, 125, input_y, false, i);
        expect_to_be_true(ui_host_wants_keyboard());
    }
    expect_to_be_true(strcmp(v.name, "ab") == 0);

    for (u32 i = 0; i < 2; ++i) keys_frame(&v, 125, slider_y, false, false);
    for (u32 i = 0; i < 2; ++i) keys_frame(&v, 125, slider_y, true, false);
    const f32 before = v.amount;
    for (u32 i = 0; i < 2; ++i) keys_frame(&v, 180, slider_y, true, true);
    expect_to_be_true(v.amount > before + 0.5f);
    keys_frame(&v, 180, slider_y, false, true);

    ui_host_destroy(&host);
    ui_host_set_current(0);
    expect_should_be(0, allocations);
    return true;
}
//END The same window in any UI

//START The performance overlay
static void overlay_frame(b8 is_down) {
    frame_begin((Vector2){{{760, 20}}}, is_down ? UI_POINTER_BUTTON_LEFT : 0, 0, 0);
    const UI_COMMON_OVERLAY_LINE lines[2] = {{.label = "60 FPS", .is_large = true}, {.label = "Frame", .value = "16.7 ms"}};
    const f32 graph[4] = {10.0f, 20.0f, 90.0f, 0.0f};
    UI_COMMON_OVERLAY overlay = {.key = "overlay", .corner = UI_COMMON_CORNER_TOP_RIGHT, .width = 15.0f, .lines = lines, .line_count = 2, .graph = graph, .graph_count = 4, .graph_max = 50.0f, .graph_good = 16.7f};
    gui_overlay(&overlay);
    // Only as wide as its text, and in every corner.
    for (u32 i = 0; i < 4; ++i) {
        gui_id_push(i);
        gui_overlay(&(UI_COMMON_OVERLAY){.key = i % 2 ? "odd" : "even", .corner = (E_UI_COMMON_CORNER)i, .lines = lines, .line_count = 1});
        gui_id_pop();
    }
    ui_host_frame_end(0.0);
}

static u8 overlay_works(b8 (*create)(void*), const void* config) {
    host_begin();
    UI_PLUGIN plugin = {0};
    expect_to_be_true(create(&plugin) && ui_host_plugin_add(&plugin, 0, config));
    for (u32 i = 0; i < 3; ++i) overlay_frame(false);
    const UI_DRAW_LAYERS* layers = ui_host_draw_layers_get();
    expect_to_be_true(layers && layers->count == 1);
    // The game below gets the pointer.
    expect_to_be_false(ui_host_contains_point(760, 20));
    for (u32 i = 0; i < 3; ++i) overlay_frame(true);
    expect_to_be_false(ui_host_wants_pointer());
    ui_host_destroy(&host);
    ui_host_set_current(0);
    expect_should_be(0, allocations);
    return true;
}

// The numbers, without a UI.
static u8 performance_is_measured(void) {
    ui_host_set_current(0);
    performance_overlay_key_set((E_KEYS)0);
    performance_overlay_set(PERFORMANCE_OVERLAY_HIDDEN);
    expect_to_be_false(performance_overlay_set_by_name("fast"));
    expect_to_be_true(performance_overlay_set_by_name("fps") && performance_overlay_get() == PERFORMANCE_OVERLAY_FPS);
    // The first frame began before anybody measured.
    performance_overlay_frame_begin(5.0, true);
    expect_to_be_true(performance_overlay_times_get().fps == 0.0f);
    // 50 pictures a second, though others are drawn in between.
    for (u32 i = 0; i < 400; ++i) {
        performance_overlay_frame_begin(0.005, false);
        performance_overlay_frame_begin(i == 398 ? 0.095 : 0.015, true);
        performance_overlay_build();
    }
    for (u32 i = 0; i < 30; ++i) {
        performance_overlay_frame_begin(0.02, true);
        performance_overlay_build();
    }
    const PERFORMANCE_TIMES times = performance_overlay_times_get();
    expect_to_be_true(yabs(times.fps - 50.0f) < 0.1f && yabs(times.frame_ms - 20.0f) < 0.1f && yabs(times.slowest_ms - 100.0f) < 0.1f);
    // The four slowest of about 430: 100, 20, 20 and 20 ms.
    expect_to_be_true(yabs(times.low_fps - 25.0f) < 0.1f);
    performance_overlay_next();
    expect_to_be_true(performance_overlay_get() == PERFORMANCE_OVERLAY_DETAILED);
    performance_overlay_next();
    expect_to_be_true(performance_overlay_get() == PERFORMANCE_OVERLAY_HIDDEN);
    // Shown again, it begins anew.
    performance_overlay_next();
    expect_to_be_true(performance_overlay_times_get().slowest_ms == 0.0f);
    performance_overlay_set(PERFORMANCE_OVERLAY_HIDDEN);
    performance_overlay_key_set(KEY_F3);
    return true;
}
//END The performance overlay

#ifdef YUI_YWMAA
static const UI_SYSTEM_CONFIG ywmaa_config = {.font = "test"};

static u8 gui_on_ywmaa_ui(void) {
    return widgets_work(ywmaa_ui_create, "ywmaa_ui", &ywmaa_config);
}

static u8 overlay_on_ywmaa_ui(void) { return overlay_works(ywmaa_ui_create, &ywmaa_config); }

static u8 keys_on_ywmaa_ui(void) {
    return keys_work(ywmaa_ui_create, &ywmaa_config);
}

static u32 vibrations;
static void count_haptic(E_UI_HAPTIC haptic) {
    (void)haptic;
    vibrations++;
}

// A finger drags something; the plugin asks the host, if it can and the program wants it.
static void finger_drags(void) {
    for (u32 i = 0; i < 5; ++i) {
        const UI_POINTER finger = {.id = 9, .type = UI_POINTER_TYPE_TOUCH, .position = {{{i < 3 ? 20.0f : 60.0f, 20.0f}}}, .buttons = i == 2 || i == 3 ? UI_POINTER_BUTTON_LEFT : 0};
        ui_host_frame_begin(&(UI_FRAME_INPUT){.pointers = &finger, .pointer_count = 1, .width = 800, .height = 600, .scale = 1.0f, .delta_time = 0.016f});
        UI_BOX* box = ui_box_make("source", UI_BOX_FLAG_CLICKABLE);
        box->size[UI_AXIS_X] = UI_FIXED(100.0f);
        box->size[UI_AXIS_Y] = UI_FIXED(40.0f);
        ui_drag_source(box, 1, 1, 0);
        ui_host_frame_end(0.0);
    }
}

static u8 ywmaa_ui_vibrates(void) {
    for (u32 round = 0; round < 3; ++round) {
        host_begin();
        host.api.haptic = round ? count_haptic : 0;
        vibrations = 0;
        UI_PLUGIN plugin = {0};
        ywmaa_ui_create(&plugin);
        UI_SYSTEM_CONFIG config = {.font = "test", .no_haptics = round == 2};
        expect_to_be_true(ui_host_plugin_add(&plugin, 0, &config));
        expect_should_be(round != 2, ui_system_haptics_enabled());
        finger_drags();
        expect_should_be(round == 1, vibrations);
        ui_system_haptics_enable(round == 2);  // the other way round while it runs
        finger_drags();
        expect_should_be(round > 0, vibrations);
        ui_host_destroy(&host);
        ui_host_set_current(0);
    }
    return true;
}

static u32 app_allocations, app_allocations_total;

static void* app_allocate(void* user_data, u64 size) {
    (void)user_data;
    app_allocations++;
    app_allocations_total++;
    return yallocate_aligned(size, 16, MEMORY_TAG_UI);
}

static void app_free(void* user_data, void* memory) {
    (void)user_data;
    app_allocations--;
    yfree(memory);
}

static u8 gui_on_ywmaa_ui_memory(void) {
    // Everything in one block, with a smaller atlas. It is full of garbage, as a block may be.
    const u64 block_size = 16 * 1024 * 1024;
    void* block = yallocate_aligned(block_size, 16, MEMORY_TAG_UI);
    memset(block, 0xCD, block_size);
    UI_SYSTEM_CONFIG config = {.font = "test", .fonts = {.page_size = 512}, .memory = {.block = block, .block_size = block_size}};
    u8 result = widgets_work(ywmaa_ui_create, "ywmaa_ui", &config);

    // While it is locked, the frames work and nothing is refused.
    host_begin();
    UI_PLUGIN plugin = {0};
    ywmaa_ui_create(&plugin);
    expect_to_be_true(ui_host_plugin_add(&plugin, 0, &config));
    GUI_VALUES v = {.amount = 2.0f, .tree_open = true};
    for (u32 i = 0; i < 4; ++i) frame(&v, 700, 590, false);
    UI_MEMORY* memory = ui_system_memory_get();
    expect_to_be_true(memory && memory->used > 0 && memory->peak <= block_size);
    const u32 count = memory->allocation_count;
    ui_memory_lock(memory, true);
    for (u32 i = 0; i < 20; ++i) frame(&v, 100.0f + (f32)i * 10.0f, 200, (i & 4) != 0);
    expect_should_be(0, memory->refused_count);
    expect_should_be(count, memory->allocation_count);
    ui_memory_lock(memory, false);
    ui_host_destroy(&host);
    ui_host_set_current(0);
    expect_should_be(0, allocations);
    yfree(block);
    if (result != true) return result;

    // From the program's functions, which get everything back.
    app_allocations = app_allocations_total = 0;
    config.memory = (UI_MEMORY_CONFIG){.allocate = app_allocate, .free = app_free};
    result = widgets_work(ywmaa_ui_create, "ywmaa_ui", &config);
    expect_to_be_true(app_allocations_total > 0);
    expect_should_be(0, app_allocations);
    return result;
}
#endif

#ifdef YUI_IMGUI
static u8 gui_on_imgui_ui(void) {
    return widgets_work(imgui_ui_create, "imgui_ui", 0);
}
#endif

#if defined(YUI_YWMAA) && defined(YUI_IMGUI)
static u8 gui_targets(void) {
    host_begin();
    UI_PLUGIN plugin = {0};
    ywmaa_ui_create(&plugin);
    expect_to_be_true(ui_host_plugin_add(&plugin, 0, &ywmaa_config));
    imgui_ui_create(&plugin);
    expect_to_be_true(ui_host_plugin_add(&plugin, 1, 0));

    expect_to_be_true(gui_target_get() == 0);  // no frame yet
    frame_begin((Vector2){{{700, 590}}}, 0, 0, 0);
    expect_to_be_true(gui_is("imgui_ui"));  // the topmost
    expect_to_be_true(gui_target_push("ywmaa_ui"));
    expect_to_be_true(gui_is("ywmaa_ui"));
    expect_to_be_false(gui_target_push("no_such_ui"));
    expect_to_be_true(gui_target_get() == 0);
    expect_to_be_false(gui_button("Not built"));
    gui_target_pop();
    expect_to_be_true(gui_is("ywmaa_ui"));
    gui_target_pop();
    expect_to_be_true(gui_is("imgui_ui"));
    expect_to_be_true(gui_target_default_set("ywmaa_ui"));
    expect_to_be_true(gui_is("ywmaa_ui"));
    expect_to_be_false(gui_target_default_set("no_such_ui"));
    expect_to_be_true(gui_is("imgui_ui"));
    ui_host_frame_end(0.0);

    // One window in each: two layers, and each has its own pointer.
    GUI_VALUES lower = {0}, upper = {0};
    static const GUI_WINDOW_CONFIG right = {.position = {{{500, 50}}}, .size = {{{200, 200}}}};
    for (u32 i = 0; i < 4; ++i) {
        frame_begin((Vector2){{{600, 150}}}, 0, 0, 0);
        gui_target_push("ywmaa_ui");
        window_build(&lower);
        gui_target_pop();
        if (gui_window_begin("Upper", &right, 0)) gui_checkbox("Check", &upper.checked);
        gui_window_end();
        ui_host_frame_end(0.0);
    }
    expect_should_be(2, ui_host_draw_layers_get()->count);
    expect_should_be(UI_VERTEX_FORMAT_BOX, ui_host_draw_layers_get()->layers[0]->format);
    expect_should_be(UI_VERTEX_FORMAT_MESH, ui_host_draw_layers_get()->layers[1]->format);
    UI_PLUGIN* imgui = ui_host_plugin_get("imgui_ui");
    UI_PLUGIN* ywmaa = ui_host_plugin_get("ywmaa_ui");
    expect_to_be_true(imgui->wants(imgui) & UI_WANT_POINTER);
    expect_to_be_false(ywmaa->wants(ywmaa) & UI_WANT_POINTER);
    ui_host_destroy(&host);
    ui_host_set_current(0);
    expect_should_be(0, textures);
    expect_should_be(0, allocations);
    return true;
}
#endif

//START Panels
#if defined(YUI_YWMAA) || defined(YUI_IMGUI)
// The UI on the screen and three panels, all of one plugin, built inside each other's frames.
static u8 panels_work(b8 (*create)(void*), const char* name, const void* config, u64 max_bytes) {
    host_begin();
    UI_PLUGIN plugin = {0};
    expect_to_be_true(create(&plugin));
    expect_to_be_true(ui_host_plugin_add(&plugin, 0, config));
    GUI_VALUES on_screen = {0}, in_panels[3] = {0};
    UI_WORLD_PANEL* panels[3];
    u64 before = 0, after = 0;
    for (u32 i = 0; i < 3; ++i) {
        for (u32 n = 0; n < 2; ++n) frame(&on_screen, 700, 590, false);
        before = ymemory_get_tag_usage(MEMORY_TAG_UI);
        expect_to_be_true(create(&plugin));
        UI_WORLD_PANEL_CONFIG panel_config = {.width = 500, .height = 600, .world_width = 5.0f, .position = {{{i * 10.0f, 0.0f, 0.0f}}}};
        panels[i] = ui_world_panel_create(&plugin, &panel_config, 0);
        expect_to_be_true(panels[i] != 0);
        after = ymemory_get_tag_usage(MEMORY_TAG_UI);
        expect_to_be_true((after - before <= max_bytes));
    }
    u32 textures_before = textures;
    u32 redraws[3] = {0};
    // The second panel is clicked with a ray, down the whole window.
    for (u32 f = 0; f < 420; ++f) {
        f32 y = 76.0f + (f32)(f / 6) * 6.0f;
        u32 step = f % 6;
        UI_HOST_RAY ray = {.pointer = {.id = 50, .type = UI_POINTER_TYPE_RAY, .buttons = (step == 2 || step == 3) && f < 400 ? UI_POINTER_BUTTON_LEFT : 0},
                           .ray = {.origin = {{{10.0f + (125.0f - 250.0f) / 100.0f, (300.0f - y) / 100.0f, 2.0f}}}, .direction = {{{0.0f, 0.0f, -1.0f}}}}};
        ui_host_rays_set(&ray, 1);
        frame_begin((Vector2){{{700, 590}}}, 0, 0, 0);
        for (u32 i = 0; i < 3; ++i) {
            if (i == 1) window_build(&on_screen);  // before, between and after others
            expect_to_be_true(ui_world_panel_begin(panels[i]));
            expect_to_be_true(gui_is(name));
            window_build(&in_panels[i]);
            ui_world_panel_end(panels[i]);
            if (panels[i]->dirty) {
                redraws[i]++;
                expect_to_be_true(panels[i]->drawing.data.vertex_count > 100);
            }
            ui_world_panel_drawn(panels[i]);
        }
        ui_host_frame_end(0.0);
    }
    expect_to_be_true(in_panels[1].clicks > 0);
    expect_to_be_true(in_panels[1].checked);
    expect_should_be(0, in_panels[0].clicks + in_panels[2].clicks + on_screen.clicks);
    expect_to_be_false((in_panels[0].checked || in_panels[2].checked || on_screen.checked));
    expect_to_be_true(redraws[1] > 5);
    expect_to_be_true((redraws[0] < 5 && redraws[2] < 5));
    expect_to_be_true(textures <= textures_before + 1);  // one atlas for all; it may have grown
    expect_should_be(1, ui_host_draw_layers_get()->count);
    expect_to_be_true(ui_host_draw_layers_get()->layers[0]->vertex_count > 100);

    ui_host_gpu_release();
    expect_should_be(0, textures);
    expect_to_be_true(ui_host_gpu_rebuild());
    ui_world_panel_destroy(panels[0]);
    frame(&on_screen, 700, 590, false);
    expect_to_be_true(textures > 0);
    // The panels go on without the UI on the screen, which was the first to start.
    expect_to_be_true(ui_host_plugin_remove(name));
    for (u32 n = 0; n < 3; ++n) {
        frame_begin((Vector2){{{700, 590}}}, 0, 0, 0);
        expect_to_be_true(ui_world_panel_begin(panels[2]));
        window_build(&in_panels[2]);
        ui_world_panel_end(panels[2]);
        ui_host_frame_end(0.0);
    }
    expect_to_be_true(panels[2]->dirty);
    ui_host_destroy(&host);
    ui_host_set_current(0);
    expect_should_be(0, textures);
    expect_should_be(0, allocations);
    return true;
}
#endif

#if defined(YUI_YWMAA) || defined(YUI_IMGUI)
// A hand or controller points at a button of a panel. Returns how often it was clicked.
typedef struct HAND_STEP {
    E_UI_XR_RAY_SOURCE source;
    b8 is_pressed;
    u32 frames;
} HAND_STEP;

static u32 hand_steps(UI_WORLD_PANEL* panel, UI_XR_RAY* xr_ray, f32 y, const HAND_STEP* steps, u32 count) {
    u32 clicks = 0;
    for (u32 i = 0; i < count; ++i) {
        for (u32 f = 0; f < steps[i].frames; ++f) {
            const b8 is_there = ui_xr_ray_update(xr_ray, steps[i].source, steps[i].is_pressed);
            UI_HOST_RAY ray = {.pointer = {.id = 50, .type = steps[i].source == UI_XR_RAY_HAND ? UI_POINTER_TYPE_HAND : UI_POINTER_TYPE_RAY, .buttons = xr_ray->is_down ? UI_POINTER_BUTTON_LEFT : 0},
                               .ray = {.origin = {{{-1.5f, (300.0f - y) / 100.0f, 2.0f}}}, .direction = {{{0.0f, 0.0f, -1.0f}}}}};
            ui_host_rays_set(&ray, is_there ? 1 : 0);
            frame_begin((Vector2){{{700, 590}}}, 0, 0, 0);
            if (ui_world_panel_begin(panel)) {
                if (gui_window_begin("Hands", &(GUI_WINDOW_CONFIG){.position = {{{0.0f, 0.0f}}}, .size = {{{400.0f, 400.0f}}}}, 0)) {
                    if (gui_button("Press")) clicks++;
                }
                gui_window_end();
                ui_world_panel_end(panel);
            }
            ui_world_panel_drawn(panel);
            ui_host_frame_end(0.0);
        }
    }
    return clicks;
}

static u8 hands_let_go(b8 (*create)(void*), const void* config) {
    host_begin();
    UI_PLUGIN plugin = {0};
    expect_to_be_true(create(&plugin));
    expect_to_be_true(ui_host_plugin_add(&plugin, 0, config));
    expect_to_be_true(create(&plugin));
    UI_WORLD_PANEL_CONFIG panel_config = {.width = 500, .height = 600, .world_width = 5.0f};
    UI_WORLD_PANEL* panel = ui_world_panel_create(&plugin, &panel_config, 0);
    expect_to_be_true(panel != 0);
    const E_UI_XR_RAY_SOURCE none = UI_XR_RAY_NONE, hand = UI_XR_RAY_HAND, controller = UI_XR_RAY_CONTROLLER;
    UI_XR_RAY ray = {0};
    // Where the button is.
    f32 y = 10.0f;
    const HAND_STEP click[] = {{hand, false, 3}, {hand, true, 2}, {hand, false, 2}};
    while (y < 300.0f && !hand_steps(panel, &ray, y, click, 3)) y += 6.0f;
    expect_to_be_true(y < 300.0f);
    y += 4.0f;
    expect_should_be(1, hand_steps(panel, &ray, y, click, 3));

    const HAND_STEP lost[] = {{hand, true, 3}, {none, false, 3}};
    expect_should_be(0, hand_steps(panel, &ray, y, lost, 2));
    const HAND_STEP back[] = {{hand, true, 3}, {hand, false, 3}};  // it comes back pinching
    expect_should_be(0, hand_steps(panel, &ray, y, back, 2));
    expect_should_be(1, hand_steps(panel, &ray, y, click, 3));

    // From one to the other in the middle of a press, with the other one pressed, too.
    const HAND_STEP to_controller[] = {{hand, true, 3}, {controller, true, 3}, {controller, false, 3}};
    expect_should_be(0, hand_steps(panel, &ray, y, to_controller, 3));
    const HAND_STEP by_controller[] = {{controller, true, 2}, {controller, false, 2}};
    expect_should_be(1, hand_steps(panel, &ray, y, by_controller, 2));
    const HAND_STEP to_hand[] = {{controller, true, 3}, {hand, true, 3}, {hand, false, 3}};
    expect_should_be(0, hand_steps(panel, &ray, y, to_hand, 3));
    expect_should_be(1, hand_steps(panel, &ray, y, click, 3));
    const HAND_STEP slowly[] = {{hand, true, 3}, {none, false, 1}, {controller, true, 3}, {controller, false, 3}};
    expect_should_be(0, hand_steps(panel, &ray, y, slowly, 4));

    // Only controllers: a trigger that is held while one comes into view presses, as it always did.
    ray = (UI_XR_RAY){0};
    hand_steps(panel, &ray, y, &(HAND_STEP){none, false, 3}, 1);
    const HAND_STEP held[] = {{controller, true, 3}, {none, false, 2}, {controller, true, 3}, {controller, false, 2}};
    for (u32 i = 0; i < 2; ++i) {
        expect_to_be_true(ui_xr_ray_update(&ray, controller, true));
        expect_to_be_true(ray.is_down);
        expect_to_be_false(ui_xr_ray_update(&ray, none, false));
        expect_to_be_false(ray.is_down);
    }
    hand_steps(panel, &ray, y, held, 4);
    expect_to_be_false(ray.is_down);
    ui_world_panel_destroy(panel);
    ui_host_destroy(&host);
    ui_host_set_current(0);
    expect_should_be(0, allocations);
    return true;
}
#endif

#ifdef YUI_YWMAA
static u8 hands_on_ywmaa_ui(void) {
    return hands_let_go(ywmaa_ui_create, &ywmaa_config);
}

static u8 panels_of_ywmaa_ui(void) {
    return panels_work(ywmaa_ui_create, "ywmaa_ui", &ywmaa_config, 512 * 1024);
}
#endif

#ifdef YUI_IMGUI
static u8 overlay_on_imgui_ui(void) { return overlay_works(imgui_ui_create, 0); }

static u8 keys_on_imgui_ui(void) {
    return keys_work(imgui_ui_create, 0);
}

static u8 hands_on_imgui_ui(void) {
    return hands_let_go(imgui_ui_create, 0);
}

static u8 panels_of_imgui_ui(void) {
    return panels_work(imgui_ui_create, "imgui_ui", 0, 512 * 1024);
}
#endif
//END Panels

static u8 gui_without_ui(void) {
    b8 open = true, value = false;
    f32 amount = 3.0f;
    char text[8] = "same";
    for (u32 with_host = 0; with_host < 2; ++with_host) {
        ui_host_set_current(0);
        if (with_host) {
            host_begin();
            frame_begin((Vector2){{{0, 0}}}, 0, 0, 0);
        }
        expect_to_be_true(gui_target_get() == 0);
        expect_to_be_false(gui_target_push("ywmaa_ui"));
        expect_to_be_false(gui_window_begin("Window", 0, &open));
        gui_window_end();
        gui_target_pop();
        gui_label("text");
        gui_row_begin();
        gui_row_end();
        expect_to_be_false(gui_button("Button"));
        expect_to_be_false(gui_checkbox("Check", &value));
        expect_to_be_false(gui_slider("Slider", &amount, 0.0f, 1.0f));
        expect_should_be(0, gui_text_input("Text", text, sizeof(text)));
        if (with_host) {
            ui_host_frame_end(0.0);
            expect_to_be_true(ui_host_draw_layers_get() == 0);
            ui_host_destroy(&host);
        }
    }
    expect_to_be_true(open && !value && amount == 3.0f && strcmp(text, "same") == 0);
    ui_host_set_current(0);
    return true;
}

void ui_gui_register_tests() {
    test_manager_register_test(performance_is_measured, "Performance overlay: frame rate, slowest frames, and choosing what is shown");
    test_manager_register_test(gui_without_ui, "Common widgets: without a UI they do nothing");
#ifdef YUI_YWMAA
    test_manager_register_test(gui_on_ywmaa_ui, "Common widgets: ywmaa_ui");
    test_manager_register_test(overlay_on_ywmaa_ui, "Common widgets: an overlay lets the pointer through, ywmaa_ui");
    test_manager_register_test(keys_on_ywmaa_ui, "Common widgets: texts that change while they are used, ywmaa_ui");
    test_manager_register_test(ywmaa_ui_vibrates, "ywmaa_ui: vibration through the host, switched off, and without the function");
    test_manager_register_test(gui_on_ywmaa_ui_memory, "Common widgets: ywmaa_ui in the program's memory");
    test_manager_register_test(panels_of_ywmaa_ui, "World panels: several of ywmaa_ui");
    test_manager_register_test(hands_on_ywmaa_ui, "World panels: losing a hand and changing to a controller while pressing, ywmaa_ui");
#endif
#ifdef YUI_IMGUI
    test_manager_register_test(gui_on_imgui_ui, "Common widgets: imgui_ui");
    test_manager_register_test(overlay_on_imgui_ui, "Common widgets: an overlay lets the pointer through, imgui_ui");
    test_manager_register_test(keys_on_imgui_ui, "Common widgets: texts that change while they are used, imgui_ui");
    test_manager_register_test(panels_of_imgui_ui, "World panels: several of imgui_ui");
    test_manager_register_test(hands_on_imgui_ui, "World panels: losing a hand and changing to a controller while pressing, imgui_ui");
#endif
#if defined(YUI_YWMAA) && defined(YUI_IMGUI)
    test_manager_register_test(gui_targets, "Common widgets: choosing between two UIs");
#endif
}
