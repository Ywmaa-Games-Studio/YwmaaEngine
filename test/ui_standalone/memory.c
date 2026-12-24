// The UI in little memory, as on a microcontroller: part of `zig build test`, as a 64-bit and as a 32-bit program.
// A settings panel runs in PANEL_LIMIT bytes without an allocation after its start, and the UI goes on when memory runs
// out. The library is compiled with ui_capacities_small.h.
//
//     ui_memory_test <font.ttf>

#include "ui_standalone.h"

#include "core/ymemory.h"
#include "ui/ui_draw.h"
#include "ui/ui_font.h"
#include "ui/ui_text_box.h"
#include "ui/ui_widgets.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// UI_CONTEXT and everything the UI allocates, also while it loads the font. Not the font file, which stays in flash.
#define PANEL_LIMIT (64 * 1024)
#define WIDTH 320
#define HEIGHT 240

static u32 failures;
#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            failures++; \
            if (failures <= 20) printf("[FAILED] memory.c:%d: %s\n", __LINE__, #condition); \
        } \
    } while (0)

//START malloc: this program's own, so that every call is seen, whoever makes it
static _Alignas(16) u8 heap[8 * 1024 * 1024];
static size_t heap_used;
static u32 malloc_calls;

void* malloc(size_t size) {
    malloc_calls++;
    size = (size + 15) & ~(size_t)15;
    if (size > sizeof(heap) - heap_used) return 0;
    void* block = heap + heap_used;
    heap_used += size;
    return block;
}
void* calloc(size_t count, size_t size) {
    void* block = malloc(count * size);  // never given twice, so it is still zero
    return block;
}
void* realloc(void* old, size_t size) {
    u8* block = malloc(size);
    // The old size isn't known, but what follows it is in the heap too.
    if (block && old) memmove(block, old, size < (size_t)(block - (u8*)old) ? size : (size_t)(block - (u8*)old));
    return block;
}
void free(void* block) {
    (void)block;
}
//END malloc

//START The program: display, font file and log
static u32 log_count;
static char log_last[256];
static b8 log_shown = false;  // for looking into a failure

static void log_write(E_LOG_LEVEL level, const char* line) {
    if (level > LOG_LEVEL_WARNING) return;
    log_count++;
    strncpy(log_last, line, sizeof(log_last) - 1);
    if (log_shown) printf("  %s\n", line);
}

static const char* font_path;
static u8 font_file[1024 * 1024];
static u64 font_size;

static void* font_file_load(const char* name, u64* out_size) {
    (void)name;
    *out_size = font_size;
    return font_file;
}
static void font_file_free(void* file) {
    (void)file;
}

static const u8* atlas;  // the UI's own pixels, one byte each
static UI_TEXTURE texture_create(u32 width, u32 height, const u8* pixels) {
    (void)width;
    (void)height;
    atlas = pixels;
    return (UI_TEXTURE)(uintptr_t)1;
}
static void texture_update(UI_TEXTURE texture, const u8* pixels) {
    (void)texture;
    (void)pixels;
}
static void texture_destroy(UI_TEXTURE texture) {
    (void)texture;
}

static const UI_HOST_API host = {
    .texture_create = texture_create, .texture_update = texture_update, .texture_destroy = texture_destroy, .font_file_load = font_file_load, .font_file_free = font_file_free};
//END The program: display, font file and log

//START A UI with all it needs
typedef struct SIZES {
    u32 boxes, quads, frame_memory, text_scratch, undo, atlas;
} SIZES;

static const SIZES PANEL = {.boxes = 16, .quads = 32, .frame_memory = 1024, .text_scratch = sizeof(void*) == 4 ? 8 * 1024 : 12 * 1024, .undo = 0, .atlas = 128};

typedef struct APP {
    UI_CONTEXT context;
    UI_MEMORY memory;
    LINEAR_ALLOCATOR scratch;
    UI_DRAW_LIST list;
    struct UI_FONTS* fonts;
    b8 is_running;
} APP;

static APP app;

static u32 drawn_quads, drawn_glyphs;
static UI_VERTEX drawn[4 * 4096];

static void draw(void* user_data, const UI_DRAW_LIST* list) {
    (void)user_data;
    u32 quads = 0;
    for (u32 b = 0; b < list->batch_count; ++b) {
        const UI_DRAW_BATCH* batch = &list->batches[b];
        CHECK(batch->first_quad == quads);
        quads += batch->quad_count;
        for (u32 q = 0; q < batch->quad_count; ++q) {
            const UI_VERTEX* v = &list->vertices[(batch->first_quad + q) * 4];
            if (v->params.z != (f32)UI_VERTEX_MODE_GLYPH) continue;
            CHECK(batch->texture != 0);
            drawn_glyphs++;
        }
    }
    CHECK(quads == list->quad_count);
    if (drawn_quads + quads <= 4096) memcpy(&drawn[drawn_quads * 4], list->vertices, sizeof(UI_VERTEX) * 4 * quads);
    drawn_quads += quads;
}

static Vector2 measure(void* user_data, const UI_TEXT_DESC* text, f32 max_width) {
    APP* a = user_data;
    return ui_text_box_measure(a->fonts, text, 1.0f, max_width, &a->scratch);
}

static void query(void* user_data, UI_TEXT_QUERY* q) {
    APP* a = user_data;
    ui_text_box_query(a->fonts, q, 1.0f, &a->scratch);
}

static void app_stop(void) {
    ui_draw_list_destroy(&app.list);
    ui_context_destroy(&app.context);
    ui_memory_free(&app.memory, app.scratch.memory);
    app.scratch = (LINEAR_ALLOCATOR){0};
    ui_fonts_destroy(app.fonts);
    app.fonts = 0;
    app.is_running = false;
}

static u64 parts[5];  // bytes of the fonts, the scratch, the context's, the draw list, and the peak while loading

static b8 app_start(const UI_MEMORY_CONFIG* memory, const SIZES* sizes) {
    memset(&app, 0, sizeof(app));
    if (!ui_memory_create(memory, &app.memory)) return false;
    // The font first: what loading it needs for a moment is free again for the rest.
    app.fonts = ui_fonts_create(&host, &(UI_FONTS_CONFIG){.memory = &app.memory, .page_size = sizes->atlas, .max_pages = 1, .kerning_capacity = 64, .glyph_capacity = 32, .alpha_textures = true});
    ui_fonts_family_add(app.fonts, &(UI_FONT_CONFIG){.name = "font"});
    parts[0] = app.memory.used;
    ui_memory_arena_create(&app.memory, sizes->text_scratch, &app.scratch);
    parts[1] = app.memory.used - parts[0];
    const char* characters = "ABDGSTVabcdefghilmnoprstuvwy .";
    if (app.scratch.memory) ui_text_box_prepare(app.fonts, &(UI_TEXT_DESC){.text = characters, .length = (u32)strlen(characters), .font_size = ui_theme_get()->font_size}, 1.0f, &app.scratch);
    parts[0] = app.memory.used - parts[1];
    parts[4] = app.memory.peak;

    UI_CONFIG config = {
        .max_boxes = sizes->boxes, .frame_memory_size = sizes->frame_memory, .paste_capacity = sizes->undo ? 64 : UI_CAPACITY_NONE,
        .undo_capacity = sizes->undo ? sizes->undo : UI_CAPACITY_NONE, .undo_changes = 16, .memory = &app.memory,
        .measure_text = measure, .text_query = query, .measure_user_data = &app, .platform_user_data = &app};
    u64 before = app.memory.used;
    app.is_running = ui_context_create(&config, &app.context);
    parts[2] = app.memory.used - before;
    before = app.memory.used;
    app.is_running = app.is_running && ui_draw_list_create_in(&app.memory, sizes->quads, &app.list);
    parts[3] = app.memory.used - before;
    if (!app.is_running) return false;
    app.list.flush = draw;
    ui_context_set_current(&app.context);
    return true;
}

// The middle of the first box with this role, for the finger.
static Vector2 middle_of(E_UI_ROLE role) {
    for (u32 i = 1; i < app.context.box_capacity; ++i) {
        const UI_BOX* box = &app.context.boxes[i];
        if (box->id && box->role == role) return (Vector2){{{box->rect.x + box->rect.w * 0.5f, box->rect.y + box->rect.h * 0.5f}}};
    }
    return (Vector2){{{-1.0f, -1.0f}}};
}

static void frame(u32 number, void (*build)(void)) {
    if (!app.is_running) return;
    // A finger that wanders over the panel, and presses for some frames.
    UI_INPUT input = {.pointer_count = 1, .delta_time = 1.0f / 60.0f};
    input.pointers[0] = (UI_POINTER){.id = 1, .position = {{{(f32)(number * 7 % WIDTH), (f32)(number * 3 % HEIGHT)}}}, .buttons = number % 32 > 20 ? UI_POINTER_BUTTON_LEFT : 0};
    if (number % 200 >= 100) {  // now and then it aims: drags the slider, then clicks the button
        E_UI_ROLE role = number % 200 < 140 ? UI_ROLE_SLIDER : UI_ROLE_BUTTON;
        input.pointers[0].position = middle_of(role);
        if (role == UI_ROLE_SLIDER) input.pointers[0].position.x += (f32)(number % 20);
    }
    ui_input_set(&input);
    ui_fonts_frame_begin(app.fonts);
    ui_begin_frame(WIDTH, HEIGHT);
    build();
    ui_toasts_build();
    ui_drag_preview();
    ui_end_frame();
    drawn_quads = drawn_glyphs = 0;
    ui_draw_build(&app.context, &(UI_DRAW_CONFIG){.fonts = app.fonts, .text_arena = &app.scratch, .viewport_width = WIDTH, .viewport_height = HEIGHT, .scale = 1.0f, .theme = ui_theme_get()}, &app.list);
    ui_fonts_frame_end(app.fonts);
}
//END A UI with all it needs

static f32 volume = 0.5f;
static u32 clicks;

static void panel_build(void) {
    UI_BOX* panel = ui_panel_begin("settings", 0);
    panel->size[0] = UI_FIXED(WIDTH);
    ui_label("Settings");
    ui_slider("Volume##volume", &volume, 0.0f, 1.0f);
    if (ui_button("Apply")) clicks++;
    ui_paragraph("This paragraph is long enough that it wraps to several lines on a small display.");
    ui_panel_end();
}

static void other_text_build(void) {
    panel_build();
    ui_label("XYZ 0123456789 !?");
}

// The panel, in one block, and nothing is allocated after the start.
static void test_panel(void) {
    static _Alignas(16) u8 block[PANEL_LIMIT * 2];
    const u64 fixed = sizeof(app.context) + sizeof(app.memory) + sizeof(app.scratch) + sizeof(app.list);
    b8 is_32_bit = sizeof(void*) == 4;
    log_count = 0;
    CHECK(app_start(&(UI_MEMORY_CONFIG){.block = block, .block_size = is_32_bit ? PANEL_LIMIT - fixed : sizeof(block)}, &PANEL));
    ui_memory_lock(&app.memory, true);
    u32 allocations = app.memory.allocation_count, mallocs = malloc_calls;
    f32 volume_before = volume;
    for (u32 i = 0; i < 1000; ++i) {
        frame(i, panel_build);
        CHECK(drawn_quads > 60 && drawn_glyphs > 50);
    }
    CHECK(app.memory.allocation_count == allocations);
    CHECK(app.memory.refused_count == 0);
    CHECK(malloc_calls == mallocs);
    CHECK(log_count == 0);
    CHECK(volume != volume_before && clicks > 0);  // it was used, and not only drawn
    CHECK(app.context.live_count <= PANEL.boxes);
    u64 total = fixed + app.memory.peak;
    if (is_32_bit) CHECK(total <= PANEL_LIMIT);
    printf("Panel, %u-bit: %u bytes%s. UI_CONTEXT %u, boxes and frame %u, quads %u, text scratch %u, fonts with atlas %u; loading the font takes %u for a moment. %u quads, %u boxes.\n",
           (u32)sizeof(void*) * 8, (u32)total, is_32_bit ? " of 65536" : "", (u32)sizeof(UI_CONTEXT), (u32)parts[2], (u32)parts[3], (u32)parts[1], (u32)parts[0], (u32)(parts[4] - parts[0] - parts[1]),
           drawn_quads, app.context.live_count);

    // This test sees it when something is allocated: new characters need memory. They are missing, and the rest is there.
    for (u32 i = 0; i < 100; ++i) frame(i, other_text_build);
    CHECK(app.memory.refused_count > 0);
    CHECK(app.memory.allocation_count == allocations);
    CHECK(log_count > 0 && log_count < 20);  // not every frame
    CHECK(drawn_glyphs > 50);
    // With room again, it goes on allocating.
    ui_memory_lock(&app.memory, false);
    void* more = ui_memory_allocate(&app.memory, 64);
    CHECK(more != 0);
    ui_memory_free(&app.memory, more);
    app_stop();
    CHECK(app.memory.used == 0);
}

//START Every widget
static char typed[48];
static i32 chosen;
static b8 is_open = true, is_on;
static UI_TABLE_STATE table;

static void widgets_build(void) {
    static const char* const items[] = {"One", "Two", "Three"};
    static const UI_TABLE_COLUMN columns[] = {{.title = "Name", .width = 60}, {.title = "Size", .width = 40}};
    UI_THEME light = ui_theme_default_light();
    ui_scroll_begin("all", 0);
    panel_build();
    ui_text_input("name", typed, sizeof(typed));
    UI_BOX* faded = ui_column_begin("faded");
    ui_box_opacity_set(faded, 0.5f);
    ui_checkbox("Check", &is_on);
    ui_switch("Switch", &is_on);
    ui_column_end();
    ui_theme_push(&light);
    ui_dropdown("drop", &chosen, items, 3);
    ui_combo("combo", &chosen, items, 3);
    ui_tabs("tabs", &chosen, items, 3);
    ui_tooltip("Help");
    ui_accessible_name("Tabs");
    ui_theme_pop();
    ui_rich_text("rich", (const UI_TEXT_SPAN[]){{.text = "one "}, {.text = "two", .flags = UI_TEXT_RUN_FLAG_UNDERLINE, .link = 1}}, 2);
    ui_progress("progress", 0.4f);
    ui_separator("line");
    ui_number_input("number", &volume, 0.0f, 1.0f, 0.1f);
    ui_grid_begin("grid", (const UI_SIZE[]){UI_FIT(), UI_GROW(1)}, 2);
    ui_label("a");
    ui_label("b");
    ui_grid_end();
    if (ui_tree_item_begin("tree", &is_open, false)) {
        ui_tree_item_begin("leaf", &is_open, true);
        ui_tree_item_end();
    }
    is_open = true;
    UI_VLIST_RANGE rows = ui_table_begin("table", &table, columns, 2, 20, 80.0f);
    for (u32 i = rows.first; i < rows.last; ++i) {
        ui_table_row_begin(i, i == 1);
        ui_table_cell("cell");
        ui_table_cell("12");
        ui_table_row_end();
    }
    ui_table_end();
    UI_PAINT_LIST* paint = ui_paint_list_begin(8);
    ui_paint_rect(paint, 0, 0, 10, 10, 2, light.accent);
    ui_paint_text(paint, 0, 0, 12, light.text, "paint");
    ui_custom_canvas("canvas", "Canvas", 40, 20, paint);
    if (ui_context_menu_begin("menu", 0)) {
        ui_menu_item("Copy");
        ui_menu_end();
    }
    ui_scroll_end();
    static Vector2 position = {{{20.0f, 20.0f}}}, size = {{{120.0f, 80.0f}}};
    if (ui_window_begin("window", &position, &size, &is_open)) {
        ui_label("in it");
        ui_window_end();
    }
    is_open = true;
}

static void widgets_frame(u32 number) {
    static const E_UI_KEY keys[] = {UI_KEY_TAB, UI_KEY_DOWN, UI_KEY_ENTER, UI_KEY_BACKSPACE, UI_KEY_Z, UI_KEY_RIGHT, UI_KEY_V, UI_KEY_ESCAPE};
    if (!app.is_running) return;
    if (number % 3 == 0) ui_event_key(keys[number / 3 % 8], number % 2 ? UI_MODIFIER_SHORTCUT : 0);
    if (number % 5 == 0) ui_event_char('a' + number % 26);
    if (number % 11 == 0) ui_event_paste("pasted", 6);
    if (number % 13 == 0) ui_event_composition("ab", 2, 1);
    if (number % 40 == 0) ui_toast(UI_TOAST_INFO, "Saved", 0.2f);
    frame(number, widgets_build);
}
//END Every widget

// Drawing in pieces gives the same quads as drawing at once.
static void test_flush(void) {
    static UI_VERTEX whole[4 * 1024];
    SIZES sizes = {.boxes = 200, .quads = 1024, .frame_memory = 64 * 1024, .text_scratch = 32 * 1024, .undo = 256, .atlas = 256};
    static const u32 capacities[] = {1, 3, 32};
    u32 whole_quads = 0;
    for (u32 c = 0; c < 4; ++c) {
        sizes.quads = c ? capacities[c - 1] : 1024;
        heap_used = 0;
        memset(heap, 0, sizeof(heap));
        memset(&table, 0, sizeof(table));
        volume = 0.5f;
        typed[0] = 0;
        chosen = 0;
        is_on = false;
        CHECK(app_start(0, &sizes));
        for (u32 i = 0; i < 20; ++i) frame(0, widgets_build);
        if (!c) {
            CHECK(drawn_quads > 100 && drawn_quads < 1024);
            whole_quads = drawn_quads;
            memcpy(whole, drawn, sizeof(whole));
        } else {
            CHECK(drawn_quads == whole_quads);
            CHECK(memcmp(whole, drawn, sizeof(UI_VERTEX) * 4 * whole_quads) == 0);
        }
        CHECK(!app.list.overflowed);
        app_stop();
        CHECK(app.memory.used == 0);
    }
}

//START Running out of memory
static u32 allocations_left, allocations_live;

static void* limited_allocate(void* user_data, u64 size) {
    CHECK(user_data == &allocations_left);
    if (!allocations_left) return 0;
    allocations_left--;
    allocations_live++;
    return malloc((size_t)size);
}

static void limited_free(void* user_data, void* memory) {
    CHECK(user_data == &allocations_left && memory != 0);
    allocations_live--;
}

// The program's own functions, which stop giving memory after the first n allocations, for every n.
static void test_allocation_fails(void) {
    const UI_MEMORY_CONFIG config = {.allocate = limited_allocate, .free = limited_free, .user_data = &allocations_left};
    SIZES sizes = {.boxes = 200, .quads = 64, .frame_memory = 16 * 1024, .text_scratch = 16 * 1024, .undo = 256, .atlas = 256};
    u32 n = 0, not_started = 0;
    for (b8 complete = false; !complete && n < 5000; ++n) {
        heap_used = 0;
        allocations_left = n;
        log_count = 0;
        b8 started = app_start(&config, &sizes);
        for (u32 i = 0; i < 12; ++i) widgets_frame(i);
        complete = app.memory.refused_count == 0;
        CHECK(complete || log_count > 0);
        if (!started) not_started++;
        app_stop();
        CHECK(allocations_live == 0 && app.memory.used == 0);
    }
    CHECK(n > 50 && n < 5000 && not_started > 5);
    printf("Memory stops after any of %u allocations: it goes on, and frees everything.\n", n - 1);
}

// Blocks of every size, from far too small to big enough.
static void test_block_sizes(void) {
    static _Alignas(16) u8 block[160 * 1024];
    SIZES sizes = {.boxes = 60, .quads = 16, .frame_memory = 4 * 1024, .text_scratch = 9 * 1024, .undo = 64, .atlas = 128};
    u32 started = 0;
    for (u32 size = 0; size <= sizeof(block); size += 501) {
        memset(block, 0xCD, sizeof(block));  // it isn't zero at the start
        log_count = 0;
        u32 offset = size % 7;
        b8 ok = app_start(&(UI_MEMORY_CONFIG){.block = block + offset, .block_size = size > offset ? size - offset : 0}, &sizes);
        CHECK(ok || log_count > 0);
        started += ok;
        for (u32 i = 0; i < 20; ++i) widgets_frame(i);
        for (u32 i = size; i < sizeof(block); ++i) {
            if (block[i] == 0xCD) continue;
            CHECK(!"written behind the block");
            break;
        }
        if (app.memory.config.block) app_stop();
        CHECK(app.memory.used == 0);
    }
    CHECK(started > 50);
}

// Enough to start, but too little for what is built: boxes, frame memory, text scratch, atlas.
static void test_capacities_run_out(void) {
    const SIZES enough = {.boxes = 200, .quads = 16, .frame_memory = 32 * 1024, .text_scratch = 16 * 1024, .undo = 64, .atlas = 256};
    for (u32 part = 0; part < 4; ++part) {
        for (u32 step = 0; step < 48; ++step) {
            SIZES sizes = enough;
            if (part == 0) sizes.boxes = 1 + step;
            if (part == 1) sizes.frame_memory = 1 + step * step * 4;
            if (part == 2) sizes.text_scratch = 1 + step * 100;
            if (part == 3) sizes.atlas = 1 + step;
            heap_used = 0;
            memset(heap, 0, sizeof(heap));
            log_count = 0;
            CHECK(app_start(0, &sizes));
            for (u32 i = 0; i < 48; ++i) widgets_frame(i);
            // A small atlas isn't an error by itself: what fits is shown.
            if (part < 3 && step < 8) CHECK(log_count > 0);
            app_stop();
            CHECK(app.memory.used == 0);
        }
    }
}

static void test_undo(void) {
    static _Alignas(16) u8 block[160 * 1024];
    SIZES sizes = PANEL;
    sizes.undo = 32;
    CHECK(app_start(&(UI_MEMORY_CONFIG){.block = block, .block_size = sizeof(block)}, &sizes));
    ui_memory_lock(&app.memory, true);
    UI_TEXT_HISTORY* history = &app.context.history;
    char text[64] = "";
    UI_TEXT_EDIT_BUFFER buffer = {.text = text, .capacity = sizeof(text)};
    UI_TEXT_EDIT_STATE state = {0};
    ui_text_history_sync(history, &buffer);
    for (u32 i = 0; i < 60; ++i) {
        UI_TEXT_EDIT_STATE before = state;
        ui_text_edit_insert(&buffer, &state, i % 4 == 3 ? " " : "x", 1);
        ui_text_history_record(history, &buffer, before, state);
        if (i == 19) {
            CHECK(ui_text_history_undo(history, &buffer, &state));
            CHECK(buffer.length < 20 && buffer.length > 10);
            CHECK(ui_text_history_redo(history, &buffer, &state));
            CHECK(buffer.length == 20);
        }
    }
    // Too long for its memory: no undo, but the text is there.
    CHECK(buffer.length == 60);
    CHECK(!ui_text_history_undo(history, &buffer, &state));
    CHECK(app.memory.refused_count == 0);
    app_stop();
}
//END Running out of memory

static void test_block(void) {
    static _Alignas(16) u8 block[1024];
    UI_MEMORY memory;
    CHECK(!ui_memory_create(&(UI_MEMORY_CONFIG){.block = block, .block_size = 8}, &memory));
    CHECK(ui_memory_create(&(UI_MEMORY_CONFIG){.block = block, .block_size = sizeof(block)}, &memory));
    const u32 header = sizeof(void*) * 2;
    u8* a = ui_memory_allocate(&memory, 100);
    u8* b = ui_memory_allocate(&memory, 100);
    u8* c = ui_memory_allocate(&memory, 100);
    CHECK(a && b && c && (uintptr_t)a % header == 0 && (uintptr_t)b % header == 0);
    memset(b, 0xFF, 100);
    ui_memory_free(&memory, b);
    CHECK(!ui_memory_allocate(&memory, 900) && memory.refused_count == 1);
    u8* small = ui_memory_allocate(&memory, 10);  // where b was, and cleared
    CHECK(small == b && small[0] == 0 && small[9] == 0);
    ui_memory_free(&memory, a);
    ui_memory_free(&memory, small);
    CHECK(ui_memory_allocate(&memory, 200) == a);  // free neighbours are one again
    ui_memory_lock(&memory, true);
    ui_memory_free(&memory, a);
    CHECK(!ui_memory_allocate(&memory, 1));
    ui_memory_lock(&memory, false);
    ui_memory_free(&memory, c);
    CHECK(memory.used == 0);
    CHECK(ui_memory_allocate(&memory, sizeof(block) - header) != 0 && memory.peak == sizeof(block));
    CHECK(!ui_memory_allocate(&memory, 0));
    CHECK(!ui_memory_allocate(&memory, ~(u64)0));

    // A program with other sizes than the library is refused.
    static UI_CONTEXT context;
    CHECK(!ui_context_create_checked(0, &context, sizeof(UI_CONTEXT) - 8, sizeof(UI_BOX)));
}

int main(int argument_count, char** arguments) {
    if (argument_count < 2) return 2;
    font_path = arguments[1];
    FILE* file = fopen(font_path, "rb");
    if (!file) return 2;
    font_size = fread(font_file, 1, sizeof(font_file), file);
    fclose(file);
    printf("\n");
    ui_standalone_log_set(log_write);

    test_block();
    test_panel();
    test_flush();
    test_allocation_fails();
    test_block_sizes();
    test_capacities_run_out();
    test_undo();
    if (failures) printf("UI in little memory: %u checks failed. The last message was: %s\n", failures, log_last);
    return failures ? 1 : 0;
}
