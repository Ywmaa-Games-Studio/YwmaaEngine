#include "ui_system.h"

#include "core/event.h"
#include "core/frame_data.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "input/input.h"
#include "memory/linear_allocator.h"
#include "systems/font_system.h"
#include "ui/ui_core.h"
#include "ui/ui_draw.h"
#include "ui/ui_html.h"
#include "ui/ui_text_layout.h"

#ifdef YPLATFORM_WEB
#include <emscripten.h>
#include <emscripten/html5.h>

// web/ui_dom.js (emcc --pre-js) defines Module.uiDom.
EM_JS(void, ui_dom_init, (void* events), {
    if (Module.uiDom) Module.uiDom.init(events);
})
EM_JS(void, ui_dom_flush, (const void* commands, u32 size), {
    if (Module.uiDom) Module.uiDom.flush(commands, size);
})
#endif

#define UI_SYSTEM_FONT_SIZE_MAX 16
#define UI_SYSTEM_DEFAULT_FONT_SIZE 16.0f
#define UI_SYSTEM_TEXT_ARENA_SIZE (1024 * 1024)
#define UI_SYSTEM_HTML_EVENT_CAPACITY 64

typedef struct UI_SYSTEM_FONT_SIZE {
    f32 font_size;  // as styles give it: the em size, like CSS
    FONT_DATA* font;
} UI_SYSTEM_FONT_SIZE;

typedef struct UI_SYSTEM_STATE {
    UI_SYSTEM_CONFIG config;
    char font_name[256];
    UI_CONTEXT context;
    UI_DRAW_LIST draw_list;
    LINEAR_ALLOCATOR text_arena;  // scratch for one text layout at a time
    void* text_arena_block;
    UI_SYSTEM_FONT_SIZE fonts[UI_SYSTEM_FONT_SIZE_MAX];
    u32 font_count;
    f32 em_to_size;  // from the font: CSS font-size to font system size
    f32 width, height;  // framebuffer pixels
    f32 scale;          // framebuffer pixels per UI unit
    f32 wheel;           // steps since the last frame
    b8 touching;         // a finger was down last frame
    Vector2 last_touch;
    b8 mouse_press_latched; // a left press arrived since the last frame, so a press and release inside one frame still clicks
    b8 frame_open;
    b8 html_enabled;
    UI_HTML_STATE html;
    // Written by web/ui_dom.js: count, capacity, then {type, handle} records.
    u32 html_events[2 + UI_SYSTEM_HTML_EVENT_CAPACITY * 2];
} UI_SYSTEM_STATE;

static UI_SYSTEM_STATE* state_ptr = 0;

//START Fonts and measuring
FONT_DATA* ui_system_font_get(f32 font_size) {
    if (!state_ptr || !state_ptr->font_name[0]) return 0;
    if (font_size <= 0.0f) font_size = UI_SYSTEM_DEFAULT_FONT_SIZE;
    if (state_ptr->config.font_type == FONT_TYPE_BITMAP) font_size = 0.0f;  // one size
    for (u32 i = 0; i < state_ptr->font_count; ++i) {
        if (state_ptr->fonts[i].font_size == font_size) return state_ptr->fonts[i].font;
    }
    if (state_ptr->em_to_size <= 0.0f) {
        // Any size gives the face's ratio.
        FONT_DATA* any = font_system_font_get(state_ptr->config.font_type, state_ptr->font_name, (u16)UI_SYSTEM_DEFAULT_FONT_SIZE);
        if (!any) return 0;
        state_ptr->em_to_size = any->em_to_size > 0.0f ? any->em_to_size : 1.0f;
    }
    u16 size = (u16)(font_size * state_ptr->em_to_size + 0.5f);
    FONT_DATA* font = font_system_font_get(state_ptr->config.font_type, state_ptr->font_name, size);
    if (!font) return 0;
    u32 slot = state_ptr->font_count < UI_SYSTEM_FONT_SIZE_MAX ? state_ptr->font_count++ : UI_SYSTEM_FONT_SIZE_MAX - 1;
    state_ptr->fonts[slot] = (UI_SYSTEM_FONT_SIZE){font_size, font};
    return font;
}

static FONT_DATA* font_for_size(void* user_data, f32 font_size) {
    (void)user_data;
    return ui_system_font_get(font_size);
}

// Measures with the font ui_draw will draw with (its size in pixels), then converts back to UI
// units, so layout and drawing agree on where lines break.
static Vector2 measure_text(void* user_data, const char* text, u32 length, f32 font_size, f32 max_width) {
    (void)user_data;
    Vector2 size = {{{0.0f, 0.0f}}};
    f32 scale = state_ptr->scale;
    FONT_DATA* font = ui_system_font_get(font_size * scale);
    if (!font) return size;
    LINEAR_ALLOCATOR* arena = &state_ptr->text_arena;
    u64 mark = arena->allocated;
    UI_TEXT_LAYOUT layout;
    if (ui_text_layout_compute(font, text, length, max_width > 0.0f ? max_width * scale : max_width, arena, &layout)) {
        size = (Vector2){{{layout.width / scale, layout.height / scale}}};
    }
    arena->allocated = mark;
    return size;
}
//END Fonts and measuring

static void scale_refresh(UI_SYSTEM_STATE* state) {
    f32 scale = state->config.scale;
#ifdef YPLATFORM_WEB
    if (scale <= 0.0f) scale = (f32)emscripten_get_device_pixel_ratio();
#endif
    state->scale = scale > 0.0f ? scale : 1.0f;
}

f32 ui_system_scale_get(void) {
    return state_ptr ? state_ptr->scale : 1.0f;
}

//START Events
static b8 on_event(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    (void)sender;
    UI_SYSTEM_STATE* state = listener;
    if (code == EVENT_CODE_MOUSE_WHEEL) {
        state->wheel += (f32)context.data.i8[0];
    } else if (code == EVENT_CODE_BUTTON_PRESSED) {
        if (context.data.u16[0] == BUTTON_LEFT) state->mouse_press_latched = true;
    } else if (code == EVENT_CODE_RESIZED) {
        state->width = (f32)context.data.u16[0];
        state->height = (f32)context.data.u16[1];
        scale_refresh(state);  // the window may have moved to another screen
    }
    return false;  // others may use these too
}
//END Events

b8 ui_system_init(u64* memory_requirement, void* memory, void* config) {
    *memory_requirement = sizeof(UI_SYSTEM_STATE);
    if (!memory) return true;

    UI_SYSTEM_STATE* state = memory;
    yzero_memory(state, sizeof(UI_SYSTEM_STATE));
    if (config) state->config = *(UI_SYSTEM_CONFIG*)config;
    if (state->config.font_name) {
        u32 i = 0;
        for (; state->config.font_name[i] && i < sizeof(state->font_name) - 1; ++i) state->font_name[i] = state->config.font_name[i];
        state->font_name[i] = 0;
    }
    state->config.font_name = state->font_name;
    state->width = state->config.start_width;
    state->height = state->config.start_height;
    scale_refresh(state);

    UI_CONFIG ui_config = {0};
    ui_config.max_boxes = state->config.max_boxes;
    ui_config.measure_text = measure_text;
#ifdef YPLATFORM_WEB
    ui_config.default_backend = UI_BACKEND_HTML;
#else
    ui_config.default_backend = UI_BACKEND_RENDERED;
#endif
    if (!ui_context_create(&ui_config, &state->context)) {
        PRINT_ERROR("ui_system_init: failed to create the UI context.");
        return false;
    }
    ui_context_set_current(&state->context);

    if (!ui_draw_list_create(state->config.max_quads ? state->config.max_quads : 16384, &state->draw_list)) {
        PRINT_ERROR("ui_system_init: failed to create the draw list.");
        return false;
    }
    state->config.max_quads = state->draw_list.quad_capacity;

#ifdef YPLATFORM_WEB
    if (!ui_html_create(state->context.box_capacity, &state->html)) {
        PRINT_ERROR("ui_system_init: failed to create the HTML backend.");
        return false;
    }
    state->html_events[0] = 0;
    state->html_events[1] = UI_SYSTEM_HTML_EVENT_CAPACITY;
    ui_dom_init(state->html_events);
    state->html_enabled = true;
#endif

    state->text_arena_block = yallocate_aligned(UI_SYSTEM_TEXT_ARENA_SIZE, 16, MEMORY_TAG_UI);
    linear_allocator_create(UI_SYSTEM_TEXT_ARENA_SIZE, state->text_arena_block, &state->text_arena);

    event_register(EVENT_CODE_MOUSE_WHEEL, state, on_event);
    event_register(EVENT_CODE_RESIZED, state, on_event);
    event_register(EVENT_CODE_BUTTON_PRESSED, state, on_event);

    state_ptr = state;
    return true;
}

void ui_system_shutdown(void* memory) {
    UI_SYSTEM_STATE* state = memory;
    if (!state) return;
    event_unregister(EVENT_CODE_MOUSE_WHEEL, state, on_event);
    event_unregister(EVENT_CODE_RESIZED, state, on_event);
    event_unregister(EVENT_CODE_BUTTON_PRESSED, state, on_event);
    ui_draw_list_destroy(&state->draw_list);
    ui_html_destroy(&state->html);
    ui_context_destroy(&state->context);
    linear_allocator_destroy(&state->text_arena);
    if (state->text_arena_block) yfree(state->text_arena_block);
    ui_text_layout_shutdown();
    state_ptr = 0;
}

b8 ui_system_update(void* memory, const struct FRAME_DATA* p_frame_data) {
    UI_SYSTEM_STATE* state = memory;
    if (!state) return false;

    UI_INPUT input = {0};
    input.delta_time = p_frame_data ? p_frame_data->delta_time : 0.0f;
    input.scroll.y = state->wheel;
    state->wheel = 0.0f;

    // Touch first: a finger acts as a pointer while it is down, and for the frame it lifts.
    INPUT_TOUCH touch;
    if (input_get_touch_count() > 0 && input_get_touch(0, &touch)) {
        state->last_touch = (Vector2){{{(f32)touch.x / state->scale, (f32)touch.y / state->scale}}};
        input.pointer = state->last_touch;
        input.pointer_present = true;
        input.pointer_down = true;
        state->touching = true;
    } else if (state->touching) {
        input.pointer = state->last_touch;
        input.pointer_present = true;
        input.pointer_down = false;
        state->touching = false;
    } else {
#ifndef YPLATFORM_ANDROID
        i32 x, y;
        input_get_mouse_position(&x, &y);
        input.pointer = (Vector2){{{(f32)x / state->scale, (f32)y / state->scale}}};
        input.pointer_present = true;
        // Hold a press that was already released for one frame; the release is seen next frame.
        input.pointer_down = input_is_button_pressed(BUTTON_LEFT) || state->mouse_press_latched;
#endif
    }

    state->mouse_press_latched = false;

    ui_context_set_current(&state->context);
    ui_input_set(&input);
    if (state->html_enabled) {
        // DOM events since the last frame. Handles are checked against the boxes they were made
        // for, so a click on an element that is already gone does nothing.
        u32 count = state->html_events[0] < UI_SYSTEM_HTML_EVENT_CAPACITY ? state->html_events[0] : UI_SYSTEM_HTML_EVENT_CAPACITY;
        for (u32 i = 0; i < count; ++i) {
            u32 type = state->html_events[2 + i * 2];
            u32 handle = state->html_events[3 + i * 2];
            if (type == UI_HTML_EVENT_CLICK) ui_event_click(ui_html_handle_id(&state->html, handle));
        }
        state->html_events[0] = 0;
    }
    ui_begin_frame(state->width / state->scale, state->height / state->scale);
    state->frame_open = true;
    return true;
}

void ui_system_on_resized(u16 width, u16 height) {
    if (!state_ptr) return;
    state_ptr->width = (f32)width;
    state_ptr->height = (f32)height;
    scale_refresh(state_ptr);
}

void ui_system_end_frame(void) {
    if (!state_ptr || !state_ptr->frame_open) return;
    state_ptr->frame_open = false;
    ui_context_set_current(&state_ptr->context);
    ui_end_frame();

    UI_DRAW_CONFIG draw_config = {0};
    draw_config.font_for_size = font_for_size;
    draw_config.text_arena = &state_ptr->text_arena;
    draw_config.viewport_width = state_ptr->width;
    draw_config.viewport_height = state_ptr->height;
    draw_config.scale = state_ptr->scale;
    ui_draw_build(&state_ptr->context, &draw_config, &state_ptr->draw_list);

#ifdef YPLATFORM_WEB
    if (state_ptr->html_enabled) {
        u32 size = ui_html_diff(&state_ptr->html, &state_ptr->context);
        if (size) ui_dom_flush(state_ptr->html.commands, size);  // nothing changed: no call
    }
#endif
}

const struct UI_DRAW_LIST* ui_system_draw_list_get(void) {
    return state_ptr ? &state_ptr->draw_list : 0;
}
