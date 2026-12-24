#include "ui_system.h"

#include "core/event.h"
#include "core/frame_data.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "input/input.h"
#include "memory/linear_allocator.h"
#include "platform/platform.h"

#include <stdint.h>
#include "systems/font_system.h"
#include "ui/ui_core.h"
#include "ui/ui_draw.h"
#include "ui/ui_html.h"
#include "ui/ui_text_layout.h"
#include "ui/ui_widgets.h"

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
EM_JS(int, ui_dom_wants_pointer, (void), {
    return Module.uiDom ? (Module.uiDom.wantsPointer() ? 1 : 0) : 0;
})
#endif

#define UI_SYSTEM_FONT_SIZE_MAX 16
#define UI_SYSTEM_DEFAULT_FONT_SIZE 16.0f
#define UI_SYSTEM_TEXT_ARENA_SIZE (1024 * 1024)
#define UI_SYSTEM_HTML_EVENT_WORDS (16 * 1024)  // 64 KiB: room for a long <input> value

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
    b8 touch_press_latched; // the same for a finger
    b8 mouse_press_latched[BUTTON_MAX_BUTTONS]; // a press arrived since the last frame, so a press and release inside one frame still clicks
    b8 frame_open;
    f64 last_frame_time;
    b8 cursor_set;  // the UI chose the mouse cursor's shape
    b8 html_enabled;
    UI_HTML_STATE html;
    // Written by web/ui_dom.js; layout in ui_html.h.
    u32 html_events[UI_HTML_EVENT_HEADER_WORDS + UI_SYSTEM_HTML_EVENT_WORDS];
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
// Text input clicks: the caret position under x, laid out as ui_draw lays the input out.
static u32 text_hit(void* user_data, const char* text, u32 length, f32 font_size, f32 content_width, f32 scroll, f32 x) {
    (void)user_data;
    f32 scale = state_ptr->scale;
    FONT_DATA* font = ui_system_font_get(font_size * scale);
    if (!font || !text) return length;
    LINEAR_ALLOCATOR* arena = &state_ptr->text_arena;
    u64 mark = arena->allocated;
    u32 offset = length;
    UI_TEXT_LAYOUT layout;
    if (ui_text_layout_compute(font, text, length, 0.0f, arena, &layout)) {
        f32 s = scroll * scale, left;
        f32 container = ui_text_layout_scroll_window(&layout, content_width * scale, &s, &left);
        offset = ui_text_layout_hit(&layout, container, left + x * scale, 0.0f);
    }
    arena->allocated = mark;
    return offset;
}
//END Fonts and measuring

//START Clipboard
static void clipboard_set(void* user_data, const char* text, u32 length) {
    (void)user_data;
    platform_clipboard_set_text(text, length);
}

static void clipboard_request(void* user_data) {
    (void)user_data;
    platform_clipboard_request_text();  // answered by EVENT_CODE_CLIPBOARD_TEXT
}
//END Clipboard

//START Cursor
// Off the UI the shape is set back once, then left to the game.
static void cursor_update(UI_SYSTEM_STATE* state) {
    static const E_PLATFORM_CURSOR shapes[] = {
        [UI_CURSOR_DEFAULT] = PLATFORM_CURSOR_ARROW,
        [UI_CURSOR_ARROW] = PLATFORM_CURSOR_ARROW,
        [UI_CURSOR_TEXT] = PLATFORM_CURSOR_TEXT,
        [UI_CURSOR_HAND] = PLATFORM_CURSOR_HAND,
        [UI_CURSOR_RESIZE_HORIZONTAL] = PLATFORM_CURSOR_RESIZE_HORIZONTAL,
        [UI_CURSOR_RESIZE_VERTICAL] = PLATFORM_CURSOR_RESIZE_VERTICAL,
        [UI_CURSOR_MOVE] = PLATFORM_CURSOR_MOVE,
        [UI_CURSOR_CROSSHAIR] = PLATFORM_CURSOR_CROSSHAIR,
        [UI_CURSOR_NOT_ALLOWED] = PLATFORM_CURSOR_NOT_ALLOWED,
    };
    E_UI_CURSOR cursor = ui_cursor_get();
    if (cursor == UI_CURSOR_DEFAULT && !state->cursor_set) return;
    state->cursor_set = cursor != UI_CURSOR_DEFAULT;
    platform_cursor_set(shapes[cursor]);
}
//END Cursor

//START Keyboard
static E_UI_KEY ui_key_from(u16 key) {
    switch (key) {
        case KEY_LEFT: return UI_KEY_LEFT;
        case KEY_RIGHT: return UI_KEY_RIGHT;
        case KEY_UP: return UI_KEY_UP;
        case KEY_DOWN: return UI_KEY_DOWN;
        case KEY_HOME: return UI_KEY_HOME;
        case KEY_END: return UI_KEY_END;
        case KEY_BACKSPACE: return UI_KEY_BACKSPACE;
        case KEY_DELETE: return UI_KEY_DELETE;
        case KEY_ENTER: return UI_KEY_ENTER;
        case KEY_ESCAPE: return UI_KEY_ESCAPE;
        case KEY_TAB: return UI_KEY_TAB;
        case KEY_SPACE: return UI_KEY_SPACE;
        case KEY_PAGEUP: return UI_KEY_PAGE_UP;
        case KEY_PAGEDOWN: return UI_KEY_PAGE_DOWN;
        case KEY_A: return UI_KEY_A;
        case KEY_C: return UI_KEY_C;
        case KEY_V: return UI_KEY_V;
        case KEY_X: return UI_KEY_X;
        case KEY_APPS: return UI_KEY_MENU;
        default: return UI_KEY_NONE;
    }
}

static b8 any_pressed(E_KEYS a, E_KEYS b, E_KEYS c) {
    return input_is_key_pressed(a) || input_is_key_pressed(b) || input_is_key_pressed(c);
}

static u32 ui_modifiers(void) {
    u32 modifiers = 0;
    if (any_pressed(KEY_SHIFT, KEY_LSHIFT, KEY_RSHIFT)) modifiers |= UI_MODIFIER_SHIFT;
    b8 control = any_pressed(KEY_CONTROL, KEY_LCONTROL, KEY_RCONTROL);
#if defined(YPLATFORM_APPLE)
    // Cmd+C, Cmd+V; Option+arrow moves by word.
    if (input_is_key_pressed(KEY_LSUPER) || input_is_key_pressed(KEY_RSUPER)) modifiers |= UI_MODIFIER_SHORTCUT;
    if (input_is_key_pressed(KEY_LALT) || input_is_key_pressed(KEY_RALT)) modifiers |= UI_MODIFIER_WORD;
#else
    if (control) modifiers |= UI_MODIFIER_SHORTCUT | UI_MODIFIER_WORD;
#endif
    (void)control;
    return modifiers;
}
//END Keyboard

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

b8 ui_system_contains_pixel(f32 x, f32 y) {
    if (!state_ptr) return false;
    ui_context_set_current(&state_ptr->context);
    return ui_contains_point((Vector2){{{x / state_ptr->scale, y / state_ptr->scale}}});
}

//START Events
static b8 on_event(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    (void)sender;
    UI_SYSTEM_STATE* state = listener;
    if (code == EVENT_CODE_MOUSE_WHEEL) {
        state->wheel += (f32)context.data.i8[0];
    } else if (code == EVENT_CODE_BUTTON_PRESSED) {
        if (context.data.u16[0] < BUTTON_MAX_BUTTONS) state->mouse_press_latched[context.data.u16[0]] = true;
    } else if (code == EVENT_CODE_INPUT_CANCELLED) {
        yzero_memory(state->mouse_press_latched, sizeof(state->mouse_press_latched));
        ui_context_set_current(&state->context);
        ui_pointer_cancel();
    } else if (code == EVENT_CODE_TOUCH_PRESSED) {
        if (!state->touching && !state->touch_press_latched) {
            state->touch_press_latched = true;
            state->last_touch = (Vector2){{{(f32)context.data.i16[0] / state->scale, (f32)context.data.i16[1] / state->scale}}};
        }
    } else if (code == EVENT_CODE_KEY_PRESSED || code == EVENT_CODE_KEY_REPEATED) {
        u16 key = context.data.u16[0];
        if (ui_wants_keyboard() || (key == KEY_TAB && ui_has_focusable())) {
            b8 is_menu = key == KEY_F10 && any_pressed(KEY_SHIFT, KEY_LSHIFT, KEY_RSHIFT);
            ui_event_key(is_menu ? UI_KEY_MENU : ui_key_from(key), ui_modifiers());
        }
    } else if (code == EVENT_CODE_KEY_CHAR) {
        if (ui_wants_keyboard()) ui_event_char(context.data.u32[0]);
    } else if (code == EVENT_CODE_CLIPBOARD_TEXT) {
        if (ui_wants_keyboard()) ui_event_paste((const char*)(uintptr_t)context.data.u64[0], context.data.u32[2]);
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
    ui_config.text_hit = text_hit;
    ui_config.clipboard_set = clipboard_set;
    ui_config.clipboard_request = clipboard_request;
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
    state->html_events[1] = UI_SYSTEM_HTML_EVENT_WORDS;
    ui_dom_init(state->html_events);
    state->html_enabled = true;
#endif

    state->text_arena_block = yallocate_aligned(UI_SYSTEM_TEXT_ARENA_SIZE, 16, MEMORY_TAG_UI);
    linear_allocator_create(UI_SYSTEM_TEXT_ARENA_SIZE, state->text_arena_block, &state->text_arena);

    event_register(EVENT_CODE_MOUSE_WHEEL, state, on_event);
    event_register(EVENT_CODE_RESIZED, state, on_event);
    event_register(EVENT_CODE_BUTTON_PRESSED, state, on_event);
    event_register(EVENT_CODE_INPUT_CANCELLED, state, on_event);
    event_register(EVENT_CODE_TOUCH_PRESSED, state, on_event);
    event_register(EVENT_CODE_KEY_PRESSED, state, on_event);
    event_register(EVENT_CODE_KEY_REPEATED, state, on_event);
    event_register(EVENT_CODE_KEY_CHAR, state, on_event);
    event_register(EVENT_CODE_CLIPBOARD_TEXT, state, on_event);

    state_ptr = state;
    return true;
}

void ui_system_shutdown(void* memory) {
    UI_SYSTEM_STATE* state = memory;
    if (!state) return;
    event_unregister(EVENT_CODE_MOUSE_WHEEL, state, on_event);
    event_unregister(EVENT_CODE_RESIZED, state, on_event);
    event_unregister(EVENT_CODE_BUTTON_PRESSED, state, on_event);
    event_unregister(EVENT_CODE_INPUT_CANCELLED, state, on_event);
    event_unregister(EVENT_CODE_TOUCH_PRESSED, state, on_event);
    event_unregister(EVENT_CODE_KEY_PRESSED, state, on_event);
    event_unregister(EVENT_CODE_KEY_REPEATED, state, on_event);
    event_unregister(EVENT_CODE_KEY_CHAR, state, on_event);
    event_unregister(EVENT_CODE_CLIPBOARD_TEXT, state, on_event);
    input_keymaps_suspend(false);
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
        input.pointer_is_touch = true;
        state->touching = true;
    } else if (state->touch_press_latched && !state->touching) {
        // The finger landed and lifted since the last frame. Show the press now and the release next frame.
        input.pointer = state->last_touch;
        input.pointer_present = true;
        input.pointer_down = true;
        input.pointer_is_touch = true;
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
        input.pointer_down = input_is_button_pressed(BUTTON_LEFT) || state->mouse_press_latched[BUTTON_LEFT];
        input.right_down = input_is_button_pressed(BUTTON_RIGHT) || state->mouse_press_latched[BUTTON_RIGHT];
        input.middle_down = input_is_button_pressed(BUTTON_MIDDLE) || state->mouse_press_latched[BUTTON_MIDDLE];
#endif
    }

    yzero_memory(state->mouse_press_latched, sizeof(state->mouse_press_latched));
    state->touch_press_latched = false;

    ui_context_set_current(&state->context);
    ui_input_set(&input);
    if (state->html_enabled) {
        // DOM events since the last frame: clicks, focus, what was typed into <input>s.
        ui_html_events_apply(&state->html, state->html_events);
#ifdef YPLATFORM_WEB
        ui_pointer_external_set(ui_dom_wants_pointer() != 0);
#endif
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

b8 ui_system_needs_frame(void) {
    if (!state_ptr) return false;
    ui_context_set_current(&state_ptr->context);
    f32 delay = ui_next_frame_delay();
    return delay < UI_FRAME_DELAY_NONE && platform_get_absolute_time() - state_ptr->last_frame_time >= delay;
}

void ui_system_end_frame(void) {
    if (!state_ptr || !state_ptr->frame_open) return;
    state_ptr->frame_open = false;
    ui_context_set_current(&state_ptr->context);
    ui_drag_preview();
    ui_end_frame();
    cursor_update(state_ptr);
    state_ptr->last_frame_time = platform_get_absolute_time();
    // Typing into a focused text input doesn't trigger game keybinds.
    input_keymaps_suspend(ui_wants_keyboard());
    // Presses and the wheel over the UI don't trigger game actions.
    input_pointer_suspend(ui_wants_pointer());

    UI_DRAW_CONFIG draw_config = {0};
    draw_config.font_for_size = font_for_size;
    draw_config.text_arena = &state_ptr->text_arena;
    draw_config.viewport_width = state_ptr->width;
    draw_config.viewport_height = state_ptr->height;
    draw_config.scale = state_ptr->scale;
    draw_config.focus_ring_color = ui_theme_get()->focus_ring;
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
