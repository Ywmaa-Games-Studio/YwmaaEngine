#include "ui_system.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "input/input.h"  // key codes only
#include "memory/linear_allocator.h"

#include "systems/font_system.h"
#include "systems/ui_host_system.h"
#include "ui/ui_core.h"
#include "ui/ui_draw.h"
#include "ui/ui_html.h"
#include "ui/ui_text_layout.h"
#include "ui/ui_widgets.h"

#ifdef YPLATFORM_WEB
#include <emscripten.h>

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
    const UI_HOST_API* host;
    UI_SYSTEM_CONFIG config;
    char font_name[256];
    UI_CONTEXT context;
    UI_DRAW_LIST draw_list;
    UI_DRAW_COMMAND* commands;  // [draw_list.batch_capacity]
    UI_DRAW_DATA draw_data;
    LINEAR_ALLOCATOR text_arena;  // scratch for one text layout at a time
    void* text_arena_block;
    UI_SYSTEM_FONT_SIZE fonts[UI_SYSTEM_FONT_SIZE_MAX];
    u32 font_count;
    f32 em_to_size;  // from the font: CSS font-size to font system size
    f32 width, height;  // framebuffer pixels
    f32 scale;          // framebuffer pixels per UI unit
    b8 frame_open;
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
    state_ptr->host->clipboard_set(text, length);
}

static void clipboard_request(void* user_data) {
    (void)user_data;
    state_ptr->host->clipboard_request();  // answered by a UI_FRAME_EVENT_PASTE
}
//END Clipboard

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

static u32 ui_modifiers_from(u32 frame_modifiers) {
    u32 modifiers = 0;
    if (frame_modifiers & UI_FRAME_MODIFIER_SHIFT) modifiers |= UI_MODIFIER_SHIFT;
#if defined(YPLATFORM_APPLE)
    // Cmd+C, Cmd+V; Option+arrow moves by word.
    if (frame_modifiers & UI_FRAME_MODIFIER_SUPER) modifiers |= UI_MODIFIER_SHORTCUT;
    if (frame_modifiers & UI_FRAME_MODIFIER_ALT) modifiers |= UI_MODIFIER_WORD;
#else
    if (frame_modifiers & UI_FRAME_MODIFIER_CONTROL) modifiers |= UI_MODIFIER_SHORTCUT | UI_MODIFIER_WORD;
#endif
    return modifiers;
}

static void events_apply(const UI_FRAME_INPUT* input) {
    for (u32 i = 0; i < input->event_count; ++i) {
        const UI_FRAME_EVENT* event = &input->events[i];
        switch (event->type) {
            case UI_FRAME_EVENT_KEY_DOWN: {
                b8 is_menu = event->key == KEY_F10 && (event->modifiers & UI_FRAME_MODIFIER_SHIFT);
                ui_event_key(is_menu ? UI_KEY_MENU : ui_key_from(event->key), ui_modifiers_from(event->modifiers));
            } break;
            case UI_FRAME_EVENT_CHAR:
                ui_event_char(event->codepoint);
                break;
            case UI_FRAME_EVENT_PASTE:
                ui_event_paste(event->text, event->text_length);
                break;
            case UI_FRAME_EVENT_KEY_UP:
                break;
        }
    }
}
//END Keyboard

f32 ui_system_scale_get(void) {
    return state_ptr ? state_ptr->scale : 1.0f;
}

const struct UI_DRAW_LIST* ui_system_draw_list_get(void) {
    return state_ptr ? &state_ptr->draw_list : 0;
}

//START Plugin
static void plugin_shutdown(UI_PLUGIN* self) {
    UI_SYSTEM_STATE* state = self->state;
    if (!state) return;
    ui_draw_list_destroy(&state->draw_list);
    ui_html_destroy(&state->html);
    ui_context_destroy(&state->context);
    if (state->text_arena_block) linear_allocator_destroy(&state->text_arena);
    state->host->free(state->text_arena_block);
    state->host->free(state->commands);
    ui_text_layout_shutdown();
    state_ptr = 0;
    self->state = 0;
    state->host->free(state);
}

static b8 state_create(UI_SYSTEM_STATE* state) {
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
        PRINT_ERROR("ywmaa_ui: failed to create the UI context.");
        return false;
    }
    ui_context_set_current(&state->context);

    if (!ui_draw_list_create(state->config.max_quads ? state->config.max_quads : 16384, &state->draw_list)) {
        PRINT_ERROR("ywmaa_ui: failed to create the draw list.");
        return false;
    }
    state->config.max_quads = state->draw_list.quad_capacity;
    state->commands = state->host->allocate(sizeof(UI_DRAW_COMMAND) * state->draw_list.batch_capacity);

#ifdef YPLATFORM_WEB
    if (!ui_html_create(state->context.box_capacity, &state->html)) {
        PRINT_ERROR("ywmaa_ui: failed to create the HTML backend.");
        return false;
    }
    state->html_events[0] = 0;
    state->html_events[1] = UI_SYSTEM_HTML_EVENT_WORDS;
    ui_dom_init(state->html_events);
    state->html_enabled = true;
#endif

    state->text_arena_block = state->host->allocate(UI_SYSTEM_TEXT_ARENA_SIZE);
    if (!state->commands || !state->text_arena_block) return false;
    linear_allocator_create(UI_SYSTEM_TEXT_ARENA_SIZE, state->text_arena_block, &state->text_arena);
    return true;
}

static b8 plugin_init(UI_PLUGIN* self, const UI_HOST_API* host, const void* config) {
    UI_SYSTEM_STATE* state = host->allocate(sizeof(UI_SYSTEM_STATE));
    if (!state) return false;
    state->host = host;
    state->scale = 1.0f;
    if (config) state->config = *(const UI_SYSTEM_CONFIG*)config;
    if (state->config.font_name) {
        u32 i = 0;
        for (; state->config.font_name[i] && i < sizeof(state->font_name) - 1; ++i) state->font_name[i] = state->config.font_name[i];
        state->font_name[i] = 0;
    }
    state->config.font_name = state->font_name;
    self->state = state;
    state_ptr = state;
    if (!state_create(state)) {
        plugin_shutdown(self);
        return false;
    }
    return true;
}

static void plugin_frame_begin(UI_PLUGIN* self, const UI_FRAME_INPUT* frame) {
    UI_SYSTEM_STATE* state = self->state;
    ui_context_set_current(&state->context);
    state->width = frame->width;
    state->height = frame->height;
    f32 scale = state->config.scale > 0.0f ? state->config.scale : frame->scale;
    state->scale = scale > 0.0f ? scale : 1.0f;

    if (frame->pointers_cancelled) ui_pointer_cancel();
    events_apply(frame);
    UI_INPUT input = {.delta_time = frame->delta_time};
    for (u32 i = 0; i < frame->pointer_count && i < UI_MAX_POINTERS; ++i) {
        input.pointers[i] = frame->pointers[i];
        input.pointers[i].position.x /= state->scale;
        input.pointers[i].position.y /= state->scale;
        input.pointer_count++;
    }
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
}

static void plugin_frame_end(UI_PLUGIN* self) {
    UI_SYSTEM_STATE* state = self->state;
    if (!state->frame_open) return;
    state->frame_open = false;
    ui_context_set_current(&state->context);
    ui_drag_preview();
    ui_end_frame();
    state->host->cursor_set(ui_cursor_get());
    f32 delay = ui_next_frame_delay();
    if (delay < UI_FRAME_DELAY_NONE) state->host->redraw_request(delay);

    UI_DRAW_CONFIG draw_config = {0};
    draw_config.font_for_size = font_for_size;
    draw_config.text_arena = &state->text_arena;
    draw_config.viewport_width = state->width;
    draw_config.viewport_height = state->height;
    draw_config.scale = state->scale;
    draw_config.focus_ring_color = ui_theme_get()->focus_ring;
    ui_draw_build(&state->context, &draw_config, &state->draw_list);

    const UI_DRAW_LIST* list = &state->draw_list;
    for (u32 i = 0; i < list->batch_count; ++i) {
        const UI_DRAW_BATCH* batch = &list->batches[i];
        state->commands[i] = (UI_DRAW_COMMAND){
            .texture = ui_texture_from_map(batch->texture), .scissor = batch->scissor, .vertex_offset = batch->first_quad * 4, .index_count = batch->quad_count * 6};
    }
    state->draw_data = (UI_DRAW_DATA){
        .format = UI_VERTEX_FORMAT_BOX, .vertices = list->vertices, .vertex_count = list->quad_count * 4, .commands = state->commands, .command_count = list->batch_count};

#ifdef YPLATFORM_WEB
    if (state->html_enabled) {
        u32 size = ui_html_diff(&state->html, &state->context);
        if (size) ui_dom_flush(state->html.commands, size);  // nothing changed: no call
    }
#endif
}

static const UI_DRAW_DATA* plugin_draw_data_get(UI_PLUGIN* self) {
    return &((UI_SYSTEM_STATE*)self->state)->draw_data;
}

static u32 plugin_wants(UI_PLUGIN* self) {
    ui_context_set_current(&((UI_SYSTEM_STATE*)self->state)->context);
    u32 wants = 0;
    if (ui_wants_pointer()) wants |= UI_WANT_POINTER;
    if (ui_wants_keyboard()) wants |= UI_WANT_KEYBOARD;
    else if (ui_has_focusable()) wants |= UI_WANT_TAB;
    return wants;
}

static b8 plugin_contains_point(UI_PLUGIN* self, Vector2 point) {
    UI_SYSTEM_STATE* state = self->state;
    ui_context_set_current(&state->context);
#ifdef YPLATFORM_WEB
    // The browser hit-tests the HTML panels.
    if (ui_dom_wants_pointer()) return true;
#endif
    if (ui_modal_is_active()) return true;  // it covers the whole window
    return ui_contains_point((Vector2){{{point.x / state->scale, point.y / state->scale}}});
}

static void plugin_keyboard_release(UI_PLUGIN* self) {
    ui_context_set_current(&((UI_SYSTEM_STATE*)self->state)->context);
    ui_keyboard_release();
}

b8 ywmaa_ui_create(void* out_interface) {
    // It has one set of global widget functions, so it can only run once.
    if (!out_interface || state_ptr) return false;
    *(UI_PLUGIN*)out_interface = (UI_PLUGIN){
        .api_version = UI_PLUGIN_API_VERSION,
        .name = "ywmaa_ui",
        .init = plugin_init,
        .shutdown = plugin_shutdown,
        .frame_begin = plugin_frame_begin,
        .frame_end = plugin_frame_end,
        .draw_data_get = plugin_draw_data_get,
        .wants = plugin_wants,
        .contains_point = plugin_contains_point,
        .keyboard_release = plugin_keyboard_release,
    };
    return true;
}
//END Plugin
