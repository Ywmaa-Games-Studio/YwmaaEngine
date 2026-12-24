#include "ywmaa_ui_plugin_main.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "input/input.h"  // key codes only
#include "memory/linear_allocator.h"

#include "ui/ui_common.h"
#include "ui/ui_core.h"
#include "ui/ui_draw.h"
#include "ui/ui_font.h"
#include "ui/ui_html.h"
#include "ui/ui_text_box.h"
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
EM_JS(void, ui_dom_icon_font, (const void* file, u32 size), {
    if (Module.uiDom) Module.uiDom.iconFont(file, size);
})
EM_JS(int, ui_dom_wants_pointer, (void), {
    return Module.uiDom ? (Module.uiDom.wantsPointer() ? 1 : 0) : 0;
})
#endif

#define UI_SYSTEM_TEXT_ARENA_SIZE (1024 * 1024)
#define UI_SYSTEM_HTML_EVENT_WORDS (16 * 1024)  // 64 KiB: room for a long <input> value

#define UI_SYSTEM_MAX_IMAGES 64
#define UI_SYSTEM_MAX_IMAGE_NAME 128

typedef struct UI_SYSTEM_IMAGE {
    char name[UI_SYSTEM_MAX_IMAGE_NAME];
    f32 max_size;
    UI_TEXTURE texture;  // 0: not loaded, or the renderer was rebuilt
    b8 failed;           // don't try every frame
} UI_SYSTEM_IMAGE;

typedef struct UI_SYSTEM_STATE {
    const UI_HOST_API* host;
    UI_SYSTEM_CONFIG config;
    struct UI_FONTS* fonts;  // 0: text takes no space and isn't drawn
    UI_CONTEXT context;
    UI_DRAW_LIST draw_list;
    UI_DRAW_COMMAND* commands;  // [draw_list.batch_capacity]
    UI_DRAW_DATA draw_data;
    UI_SYSTEM_IMAGE images[UI_SYSTEM_MAX_IMAGES];
    u32 image_count;
    LINEAR_ALLOCATOR text_arena;  // scratch for one text layout at a time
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
static Vector2 measure_text(void* user_data, const UI_TEXT_DESC* text, f32 max_width) {
    (void)user_data;
    return ui_text_box_measure(state_ptr->fonts, text, state_ptr->scale, max_width, &state_ptr->text_arena);
}

static void text_query(void* user_data, UI_TEXT_QUERY* query) {
    (void)user_data;
    ui_text_box_query(state_ptr->fonts, query, state_ptr->scale, &state_ptr->text_arena);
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
        case KEY_Z: return UI_KEY_Z;
        case KEY_Y: return UI_KEY_Y;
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

u32 ui_system_font_add(const UI_FONT_CONFIG* config) {
    return state_ptr ? ui_fonts_family_add(state_ptr->fonts, config) : INVALID_ID;
}

const struct UI_FONTS* ui_system_fonts_get(void) {
    return state_ptr ? state_ptr->fonts : 0;
}

//START Images
// Halves an RGBA image in place. Colors count as much as they are opaque, or edges would get dark.
static void image_halve(u8* pixels, u32* width, u32* height) {
    u32 to_width = *width / 2, to_height = *height / 2;
    for (u32 y = 0; y < to_height; ++y) {
        for (u32 x = 0; x < to_width; ++x) {
            const u8* top = pixels + (((u64)y * 2) * *width + x * 2) * 4;
            const u8* from[4] = {top, top + 4, top + (u64)*width * 4, top + (u64)*width * 4 + 4};
            u32 alpha = 0, color[3] = {0};
            for (u32 i = 0; i < 4; ++i) {
                alpha += from[i][3];
                for (u32 c = 0; c < 3; ++c) color[c] += (u32)from[i][c] * from[i][3];
            }
            u8* to = pixels + ((u64)y * to_width + x) * 4;
            for (u32 c = 0; c < 3; ++c) to[c] = alpha ? (u8)((color[c] + alpha / 2) / alpha) : 0;
            to[3] = (u8)((alpha + 2) / 4);
        }
    }
    *width = to_width;
    *height = to_height;
}

UI_TEXTURE ui_system_image_get(const char* name, f32 max_size) {
    UI_SYSTEM_STATE* state = state_ptr;
    if (!state || !name || !state->host->image_load) return 0;
    UI_SYSTEM_IMAGE* image = 0;
    for (u32 i = 0; i < state->image_count && !image; ++i) {
        if (state->images[i].max_size == max_size && strings_equal(state->images[i].name, name)) image = &state->images[i];
    }
    if (!image) {
        if (state->image_count == UI_SYSTEM_MAX_IMAGES || string_length(name) >= UI_SYSTEM_MAX_IMAGE_NAME) return 0;
        image = &state->images[state->image_count++];
        string_ncopy(image->name, name, UI_SYSTEM_MAX_IMAGE_NAME - 1);
        image->max_size = max_size;
    }
    if (image->texture || image->failed) return image->texture;
    u32 width = 0, height = 0;
    u8* pixels = state->host->image_load(name, &width, &height);
    if (pixels) {
        f32 most = max_size * state->scale;
        while (most > 0.0f && width >= 2 && height >= 2 && (f32)(width > height ? width : height) * 0.5f >= most) image_halve(pixels, &width, &height);
        image->texture = state->host->texture_create(width, height, pixels);
        state->host->free(pixels);
    }
    image->failed = !image->texture;
    if (image->failed) PRINT_WARNING("ywmaa_ui: couldn't load the image '%s'.", name);
    return image->texture;
}

static void images_release(UI_SYSTEM_STATE* state) {
    for (u32 i = 0; i < state->image_count; ++i) {
        if (state->images[i].texture) state->host->texture_destroy(state->images[i].texture);
        state->images[i].texture = 0;
    }
}
//END Images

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
    if (state->text_arena.memory) linear_allocator_destroy(&state->text_arena);
    state->host->free(state->commands);
    images_release(state);
    ui_fonts_destroy(state->fonts);
    state_ptr = 0;
    self->state = 0;
    state->host->free(state);
}

// HTML panels get the icon font from the program's files, like everything the engine draws itself.
static void html_icon_font_load(UI_SYSTEM_STATE* state) {
#ifdef YPLATFORM_WEB
    u64 size = 0;
    void* file = state->html_enabled ? state->host->font_file_load(state->config.icon_font.name, &size) : 0;
    if (!file) return;
    ui_dom_icon_font(file, (u32)size);
    state->host->font_file_free(file);
#else
    (void)state;
#endif
}

static b8 state_create(UI_SYSTEM_STATE* state) {
    UI_CONFIG ui_config = {0};
    ui_config.max_boxes = state->config.max_boxes;
    ui_config.measure_text = measure_text;
    ui_config.text_query = text_query;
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

    // The caller's strings are only used here.
    state->fonts = ui_fonts_create(state->host);
    state->html.fonts = state->fonts;
    UI_FONT_CONFIG default_font = state->config.default_font;
    if (!default_font.name) default_font.name = state->config.font;
    b8 has_font = default_font.name && ui_fonts_family_add(state->fonts, &default_font) != INVALID_ID;
    // First, so that looking for an icon doesn't load the big ones.
    if (state->config.icon_font.name && ui_fonts_fallback_add(state->fonts, &state->config.icon_font)) {
        ui_icons_enable(true);
        html_icon_font_load(state);
    }
    for (u32 i = 0; i < UI_FONT_MAX_FALLBACKS && state->config.fallback_fonts[i].name; ++i) ui_fonts_fallback_add(state->fonts, &state->config.fallback_fonts[i]);
    if (!has_font) PRINT_WARNING("ywmaa_ui: no font, so the engine-drawn UI shows no text.");

    linear_allocator_create(UI_SYSTEM_TEXT_ARENA_SIZE, 0, &state->text_arena);
    return state->commands && state->text_arena.memory;
}

static b8 plugin_init(UI_PLUGIN* self, const UI_HOST_API* host, const void* config) {
    UI_SYSTEM_STATE* state = host->allocate(sizeof(UI_SYSTEM_STATE));
    if (!state) return false;
    state->host = host;
    state->scale = 1.0f;
    if (config) state->config = *(const UI_SYSTEM_CONFIG*)config;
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
    ui_fonts_frame_begin(state->fonts);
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
    if (!state->html_enabled) {
        ui_event_composition(frame->composition, frame->composition_length, frame->composition_cursor);
        ui_keyboard_inset_set(frame->keyboard_inset / state->scale);
    }
    ui_safe_area_set((UI_EDGES){frame->safe_left / state->scale, frame->safe_top / state->scale, frame->safe_right / state->scale, frame->safe_bottom / state->scale});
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
    ui_toasts_build();
    ui_drag_preview();
    ui_end_frame();
    state->host->cursor_set(ui_cursor_get());
    f32 delay = ui_next_frame_delay();
    if (delay < UI_FRAME_DELAY_NONE) state->host->redraw_request(delay);

    UI_DRAW_CONFIG draw_config = {0};
    draw_config.fonts = state->fonts;
    draw_config.text_arena = &state->text_arena;
    draw_config.viewport_width = state->width;
    draw_config.viewport_height = state->height;
    draw_config.scale = state->scale;
    draw_config.focus_ring_color = ui_theme_get()->focus_ring;
    ui_draw_build(&state->context, &draw_config, &state->draw_list);
    if (ui_fonts_frame_end(state->fonts)) state->host->redraw_request(0.0f);

    UI_TEXT_INPUT_REQUEST text_input;
    if (ui_text_input_request_get(&text_input)) {
        UI_RECT* caret = &text_input.caret;
        *caret = (UI_RECT){caret->x * state->scale, caret->y * state->scale, caret->w * state->scale, caret->h * state->scale};
        state->host->text_input_set(&text_input);
    }
    if (ui_text_input_cancelled()) state->host->text_input_cancel();

    const UI_DRAW_LIST* list = &state->draw_list;
    for (u32 i = 0; i < list->batch_count; ++i) {
        const UI_DRAW_BATCH* batch = &list->batches[i];
        state->commands[i] = (UI_DRAW_COMMAND){
            .texture = batch->texture, .scissor = batch->scissor, .vertex_offset = batch->first_quad * 4, .index_count = batch->quad_count * 6};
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

static void plugin_gpu_release(UI_PLUGIN* self) {
    images_release(self->state);  // loaded again when asked for
    ui_fonts_gpu_release(((UI_SYSTEM_STATE*)self->state)->fonts);
}

static b8 plugin_gpu_rebuild(UI_PLUGIN* self) {
    return ui_fonts_gpu_rebuild(((UI_SYSTEM_STATE*)self->state)->fonts);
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
        .gpu_release = plugin_gpu_release,
        .gpu_rebuild = plugin_gpu_rebuild,
        .common = ui_common_widgets_get(),
    };
    return true;
}
//END Plugin
