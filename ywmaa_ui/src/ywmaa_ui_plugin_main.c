#include "ywmaa_ui_plugin_main.h"
#include "ywmaa_ui_file_dialog.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "input/input.h"  // key codes only
#include "memory/linear_allocator.h"

#include "ui/ui_access.h"
#include "ui/ui_common.h"
#include "ui/ui_core.h"
#include "ui/ui_draw.h"
#include "ui/ui_font.h"
#include "ui/ui_html.h"
#include "ui/ui_inspector.h"
#include "ui/ui_paint_software.h"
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
EM_JS(int, ui_dom_has_focusable, (void), {
    return Module.uiDom && Module.uiDom.hasFocusable() ? 1 : 0;
})
// An E_UI_NAV_ACTION. False: there was nothing to go back from.
EM_JS(int, ui_dom_nav, (int action), {
    return !Module.uiDom || Module.uiDom.nav(action) ? 1 : 0;
})
EM_JS(void, ui_dom_nav_scroll, (f32 x, f32 y), {
    if (Module.uiDom) Module.uiDom.navScroll(x, y);
})
#endif

#define UI_SYSTEM_TEXT_ARENA_SIZE (1024 * 1024)
#define UI_SYSTEM_HTML_EVENT_WORDS (16 * 1024)  // 64 KiB: room for a long <input> value

// A panel in the world starts small.
#define UI_SYSTEM_PANEL_BOXES 512
#define UI_SYSTEM_PANEL_BYTES_PER_BOX 128  // for the texts of a frame
#define UI_SYSTEM_PANEL_QUADS 4096
#define UI_SYSTEM_PANEL_PASTE_CAPACITY (4 * 1024)

#define UI_SYSTEM_MAX_IMAGES 64
#define UI_SYSTEM_MAX_IMAGE_NAME 128

typedef struct UI_SYSTEM_IMAGE {
    char name[UI_SYSTEM_MAX_IMAGE_NAME];
    f32 max_size;  // pixels
    UI_TEXTURE texture;  // 0: not loaded, or the renderer was rebuilt
    b8 failed;           // don't try every frame
} UI_SYSTEM_IMAGE;

// What all instances use together: the one on the screen, the panels in the world, and other windows of the system. An
// instance's draw data is used or copied before the next instance's is built, so one draw list is enough.
typedef struct UI_SYSTEM_SHARED {
    const UI_HOST_API* host;
    u32 instance_count;
    struct UI_FONTS* fonts;  // 0: text takes no space and isn't drawn
    b8 has_icons;
    b8 has_haptics;
    u64 frame_index;         // of the last frame the fonts have started
    UI_DRAW_LIST draw_list;
    UI_DRAW_COMMAND* commands;  // [draw_list.batch_capacity]
    UI_SYSTEM_IMAGE images[UI_SYSTEM_MAX_IMAGES];
    u32 image_count;
    LINEAR_ALLOCATOR text_arena;  // scratch for one text layout at a time
    b8 has_memory;     // false: everything comes from the engine
    UI_MEMORY memory;
    UI_INSPECTOR* inspector;  // 0: closed
} UI_SYSTEM_SHARED;

typedef struct UI_SYSTEM_STATE {
    UI_SYSTEM_CONFIG config;
    UI_PLUGIN* self;
    UI_WINDOWS windows;
    b8 is_panel;
    UI_CONTEXT context;
    UI_DRAW_DATA draw_data;
    UI_ACCESS_NODE* access_nodes;  // [context.box_capacity], made when a screen reader first listens
    f32 width, height;  // framebuffer pixels
    f32 scale;          // framebuffer pixels per UI unit
    b8 frame_open;
    struct UI_SYSTEM_STATE* outer;  // while a panel is built: the instance that was current before
    b8 html_enabled;
    UI_HTML_STATE html;
    // [UI_HTML_EVENT_HEADER_WORDS + UI_SYSTEM_HTML_EVENT_WORDS], written by web/ui_dom.js; layout in ui_html.h.
    u32* html_events;
} UI_SYSTEM_STATE;

static UI_SYSTEM_SHARED shared;
static UI_SYSTEM_STATE* current = 0;  // the instance the ui_* functions build into

UI_MEMORY* ui_system_memory_get(void) {
    return shared.has_memory ? &shared.memory : 0;
}

static b8 plugin_init(UI_PLUGIN* self, const UI_HOST_API* host, const void* config);
static void plugin_shutdown(UI_PLUGIN* self);
static void plugin_frame_begin(UI_PLUGIN* self, const UI_FRAME_INPUT* frame);
static void plugin_frame_end(UI_PLUGIN* self);
static const UI_DRAW_DATA* plugin_draw_data_get(UI_PLUGIN* self);

// Makes an instance the current one. Returns the one before.
static UI_SYSTEM_STATE* instance_enter(UI_SYSTEM_STATE* state) {
    UI_SYSTEM_STATE* before = current;
    current = state;
    ui_context_set_current(state ? &state->context : 0);
    return before;
}

//START Fonts and measuring
static Vector2 measure_text(void* user_data, const UI_TEXT_DESC* text, f32 max_width) {
    return ui_text_box_measure(shared.fonts, text, ((UI_SYSTEM_STATE*)user_data)->scale, max_width, &shared.text_arena);
}

static void text_query(void* user_data, UI_TEXT_QUERY* query) {
    ui_text_box_query(shared.fonts, query, ((UI_SYSTEM_STATE*)user_data)->scale, &shared.text_arena);
}
//END Fonts and measuring

//START Clipboard
static void clipboard_set(void* user_data, const char* text, u32 length) {
    (void)user_data;
    shared.host->clipboard_set(text, length);
}

static void clipboard_request(void* user_data) {
    (void)user_data;
    shared.host->clipboard_request();  // answered by a UI_FRAME_EVENT_PASTE
}
//END Clipboard

//START Vibration
static void haptic(void* user_data, E_UI_HAPTIC kind) {
    (void)user_data;
    if (shared.has_haptics && shared.host->haptic) shared.host->haptic(kind);
}

void ui_system_haptics_enable(b8 enable) {
    shared.has_haptics = enable;
}

b8 ui_system_haptics_enabled(void) {
    return shared.has_haptics;
}
//END Vibration

//START Windows of the system
#if defined(YPLATFORM_WEB) || defined(YPLATFORM_ANDROID)
#define UI_SYSTEM_HAS_WINDOWS 0
#else
#define UI_SYSTEM_HAS_WINDOWS 1
#endif

#if UI_SYSTEM_HAS_WINDOWS
#define DRAG_PICTURE_WIDTH 480.0f  // UI units, at most
#define DRAG_PICTURE_HEIGHT 96.0f
#define DRAG_PICTURE_MARGIN 10.0f  // for the shadow
#define DRAG_PICTURE_X 12.0f       // from the pointer to the box. More than the margin, so that the picture isn't under it
#define DRAG_PICTURE_Y 14.0f
#define DRAG_PICTURE_MAX_COMMANDS 16

static UI_PLUGIN* windows_plugin(void* user_data) {
    return ((UI_SYSTEM_STATE*)user_data)->self;
}

static b8 windows_begin(void* user_data, u64 key, const UI_SYSTEM_WINDOW_CONFIG* config, UI_SYSTEM_WINDOW_INFO* out_info) {
    UI_SYSTEM_STATE* state = user_data;
    UI_SYSTEM_CONFIG plugin_config = state->config;
    plugin_config.max_boxes = state->context.box_capacity;
    plugin_config.max_quads = shared.draw_list.quad_capacity;
    const f32 scale = state->scale;
    const UI_HOST_WINDOW_CONFIG host_config = {
        .title = config->title, .size = {{{config->size.x * scale, config->size.y * scale}}}, .min_size = {{{config->min_size.x * scale, config->min_size.y * scale}}},
        .has_position = config->has_position, .position = config->position, .is_placed_again = config->is_placed_again, .owner = config->owner, .plugin_config = &plugin_config};
    UI_HOST_WINDOW_INFO info;
    if (!shared.host->windows->begin(windows_plugin(user_data), key, &host_config, &info)) return false;
    *out_info = (UI_SYSTEM_WINDOW_INFO){.size = {{{info.width / current->scale, info.height / current->scale}}}, .position_known = info.position_known,
                                        .position = info.position, .needs_title_bar = info.needs_title_bar, .is_maximized = info.is_maximized,
                                        .close_requested = info.close_requested};
    return true;
}

static void windows_end(void* user_data) {
    (void)user_data;
    shared.host->windows->end();
}

static void windows_move_begin(void* user_data) {
    (void)user_data;
    shared.host->windows->move_begin();
}

static void windows_resize_begin(void* user_data, u32 edges) {
    (void)user_data;
    shared.host->windows->resize_begin(edges);
}

static const UI_HOST_DRAG* windows_drag_get(void* user_data) {
    (void)user_data;
    static UI_HOST_DRAG drag;
    const UI_HOST_DRAG* from = shared.host->windows->drag_get();
    if (!from) return 0;
    drag = *from;
    drag.position.x /= current->scale;
    drag.position.y /= current->scale;
    return &drag;
}

typedef struct DRAG_PICTURE {
    u8* pixels;
    u32 width;
} DRAG_PICTURE;

static void drag_picture_send(void* user_data, UI_PIXEL_RECT area, const void* pixels) {
    const DRAG_PICTURE* picture = user_data;
    const u32 row = (u32)(area.x1 - area.x0) * 4;
    for (i32 y = area.y0; y < area.y1; ++y) {
        ycopy_memory(picture->pixels + ((u64)y * picture->width + (u32)area.x0) * 4, (const u8*)pixels + (u64)(y - area.y0) * row, row);
    }
}

// Paints without the GPU what an instance has drawn.
static b8 drag_picture_paint(const UI_DRAW_DATA* data, u32 width, u32 height, f32 grey, u8* out_pixels) {
    // The painter needs the pixels of the textures: here they can only be glyphs.
    UI_PICTURE pictures[DRAG_PICTURE_MAX_COMMANDS];
    UI_DRAW_COMMAND commands[DRAG_PICTURE_MAX_COMMANDS];
    UI_DRAW_DATA painted = *data;
    painted.commands = commands;
    painted.command_count = 0;
    for (u32 i = 0; i < data->command_count && painted.command_count < DRAG_PICTURE_MAX_COMMANDS; ++i) {
        UI_DRAW_COMMAND command = data->commands[i];
        if (command.texture) {
            UI_PICTURE* picture = &pictures[painted.command_count];
            u32 page_size, channels;
            const u8* pixels = ui_fonts_texture_pixels(shared.fonts, command.texture, &page_size, &channels);
            if (!pixels) continue;
            *picture = (UI_PICTURE){.pixels = pixels, .width = page_size, .height = page_size, .row_size = page_size * channels,
                                    .format = channels == 4 ? UI_PICTURE_RGBA : UI_PICTURE_ALPHA, .bits_per_pixel = channels * 8};
            command.texture = ui_picture_texture(picture);
        }
        commands[painted.command_count++] = command;
    }
    const u32 buffer_size = width * 4 * (height < 32 ? height : 32);
    void* buffer = shared.host->allocate(buffer_size);
    if (!buffer) return false;
    DRAG_PICTURE picture = {out_pixels, width};
    UI_SOFTWARE_PAINTER painter;
    const b8 has_painter = ui_software_create(&(UI_SOFTWARE_CONFIG){.width = width, .height = height, .format = &ui_pixels_rgba, .buffers = {buffer}, .buffer_size = buffer_size,
                                                                    .send = drag_picture_send, .user_data = &picture, .background = {{{grey, grey, grey, 1.0f}}},
                                                                    .command_memory = 32 * 1024}, &painter);
    if (has_painter) {
        ui_software_draw_data(&painter, &painted);
        ui_software_destroy(&painter);
    }
    shared.host->free(buffer);
    return has_painter;
}

// Builds the box in an instance of its own, which nobody sees, and paints it.
static b8 windows_drag_begin(void* user_data, void (*build)(void* build_data), void* build_data, const UI_HOST_DRAG_CONTENT* content) {
    const f32 scale = current->scale;
    UI_PLUGIN maker = *windows_plugin(user_data);
    maker.state = 0;
    maker.is_panel = true;
    maker.is_window = false;
    const UI_SYSTEM_CONFIG config = {.max_boxes = 64, .max_quads = 1024, .scale = scale};
    if (!plugin_init(&maker, shared.host, &config)) return false;
    UI_INSPECTOR* inspector = shared.inspector;
    shared.inspector = 0;
    UI_FRAME_INPUT frame = {.width = DRAG_PICTURE_WIDTH * scale, .height = DRAG_PICTURE_HEIGHT * scale, .scale = scale, .frame_index = shared.frame_index};
    plugin_frame_begin(&maker, &frame);
    build(build_data);
    // Boxes over everything are only drawn straight in the root.
    UI_CONTEXT* context = ui_context_get_current();
    const u32 box_index = context->boxes[context->root].first_child;
    context->boxes[box_index].layout.float_offset = (Vector2){{{DRAG_PICTURE_MARGIN, DRAG_PICTURE_MARGIN}}};
    plugin_frame_end(&maker);
    shared.inspector = inspector;

    const UI_RECT rect = ((UI_SYSTEM_STATE*)maker.state)->context.boxes[box_index].rect;
    const u32 width = (u32)((rect.w + DRAG_PICTURE_MARGIN * 2.0f) * scale + 0.999f), height = (u32)((rect.h + DRAG_PICTURE_MARGIN * 2.0f) * scale + 0.999f);
    const u64 size = (u64)width * height * 4;
    u8* on_black = shared.host->allocate(size);
    u8* on_white = shared.host->allocate(size);
    b8 is_begun = false;
    const UI_DRAW_DATA* data = plugin_draw_data_get(&maker);
    if (on_black && on_white && drag_picture_paint(data, width, height, 0.0f, on_black) && drag_picture_paint(data, width, height, 1.0f, on_white)) {
        // What is brighter on white is see-through.
        for (u64 i = 0; i < size; i += 4) {
            i32 through = 0;
            for (u32 c = 0; c < 3; ++c) through += on_white[i + c] - on_black[i + c];
            through = (through + 1) / 3;
            on_black[i + 3] = (u8)(255 - (through < 0 ? 0 : through > 255 ? 255 : through));
            for (u32 c = 0; c < 3; ++c) on_black[i + c] = on_black[i + c] < on_black[i + 3] ? on_black[i + c] : on_black[i + 3];
        }
        is_begun = shared.host->windows->drag_begin(&(UI_HOST_DRAG_PICTURE){
            .width = width, .height = height, .pixels = on_black,
            .offset = {{{(DRAG_PICTURE_X - DRAG_PICTURE_MARGIN) * scale, (DRAG_PICTURE_Y - DRAG_PICTURE_MARGIN) * scale}}}}, content);
    }
    if (on_black) shared.host->free(on_black);
    if (on_white) shared.host->free(on_white);
    plugin_shutdown(&maker);
    return is_begun;
}
#endif
//END Windows of the system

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
        case KEY_B: return UI_KEY_B;
        case KEY_D: return UI_KEY_D;
        case KEY_E: return UI_KEY_E;
        case KEY_F: return UI_KEY_F;
        case KEY_G: return UI_KEY_G;
        case KEY_H: return UI_KEY_H;
        case KEY_I: return UI_KEY_I;
        case KEY_J: return UI_KEY_J;
        case KEY_K: return UI_KEY_K;
        case KEY_L: return UI_KEY_L;
        case KEY_M: return UI_KEY_M;
        case KEY_N: return UI_KEY_N;
        case KEY_O: return UI_KEY_O;
        case KEY_P: return UI_KEY_P;
        case KEY_Q: return UI_KEY_Q;
        case KEY_R: return UI_KEY_R;
        case KEY_S: return UI_KEY_S;
        case KEY_T: return UI_KEY_T;
        case KEY_U: return UI_KEY_U;
        case KEY_W: return UI_KEY_W;
        case KEY_F1: return UI_KEY_F1;
        case KEY_F2: return UI_KEY_F2;
        case KEY_F3: return UI_KEY_F3;
        case KEY_F4: return UI_KEY_F4;
        case KEY_F5: return UI_KEY_F5;
        case KEY_F6: return UI_KEY_F6;
        case KEY_F7: return UI_KEY_F7;
        case KEY_F8: return UI_KEY_F8;
        case KEY_F9: return UI_KEY_F9;
        case KEY_F10: return UI_KEY_F10;
        case KEY_F11: return UI_KEY_F11;
        case KEY_F12: return UI_KEY_F12;
        case KEY_0: return UI_KEY_0;
        case KEY_COMMA: return UI_KEY_COMMA;
        case KEY_PERIOD: return UI_KEY_PERIOD;
        case KEY_SLASH: return UI_KEY_SLASH;
        case KEY_EQUAL: return UI_KEY_EQUAL;
        case KEY_MINUS: return UI_KEY_MINUS;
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
    if (frame_modifiers & UI_FRAME_MODIFIER_ALT) modifiers |= UI_MODIFIER_ALT;
    return modifiers;
}

// On web the page moves its own focus. What the engine draws there itself is only reached when no HTML is in the way.
static void nav_apply(const UI_SYSTEM_STATE* state, E_UI_NAV_ACTION action) {
#ifdef YPLATFORM_WEB
    if (state->html_enabled && (action == UI_NAV_END || ui_dom_has_focusable())) {
        if (!ui_dom_nav((i32)action)) shared.host->nav_end();
        return;
    }
#endif
    (void)state;
    ui_nav_action(action);
}

static void events_apply(const UI_SYSTEM_STATE* state, const UI_FRAME_INPUT* input) {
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
            case UI_FRAME_EVENT_NAV:
                nav_apply(state, event->nav);
                break;
            case UI_FRAME_EVENT_ACCESS:
                ui_access_action(event->access, event->access_id, event->access_value);
                break;
            case UI_FRAME_EVENT_KEY_UP:
                break;
        }
    }
}
//END Keyboard

u32 ui_system_font_add(const UI_FONT_CONFIG* config) {
    return ui_fonts_family_add(shared.fonts, config);
}

const struct UI_FONTS* ui_system_fonts_get(void) {
    return shared.fonts;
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
    if (!current || !name || !shared.host->image_load) return 0;
    max_size *= current->scale;
    UI_SYSTEM_IMAGE* image = 0;
    for (u32 i = 0; i < shared.image_count && !image; ++i) {
        if (shared.images[i].max_size == max_size && strings_equal(shared.images[i].name, name)) image = &shared.images[i];
    }
    if (!image) {
        if (shared.image_count == UI_SYSTEM_MAX_IMAGES || string_length(name) >= UI_SYSTEM_MAX_IMAGE_NAME) return 0;
        image = &shared.images[shared.image_count++];
        string_ncopy(image->name, name, UI_SYSTEM_MAX_IMAGE_NAME - 1);
        image->max_size = max_size;
    }
    if (image->texture || image->failed) return image->texture;
    u32 width = 0, height = 0;
    u8* pixels = shared.host->image_load(name, &width, &height);
    if (pixels) {
        while (max_size > 0.0f && width >= 2 && height >= 2 && (f32)(width > height ? width : height) * 0.5f >= max_size) image_halve(pixels, &width, &height);
        image->texture = shared.host->texture_create(width, height, pixels);
        shared.host->free(pixels);
    }
    image->failed = !image->texture;
    if (image->failed) PRINT_WARNING("ywmaa_ui: couldn't load the image '%s'.", name);
    return image->texture;
}

static void images_release(void) {
    for (u32 i = 0; i < shared.image_count; ++i) {
        if (shared.images[i].texture) shared.host->texture_destroy(shared.images[i].texture);
        shared.images[i].texture = 0;
    }
}
//END Images

f32 ui_system_scale_get(void) {
    return current ? current->scale : 1.0f;
}

const struct UI_DRAW_LIST* ui_system_draw_list_get(void) {
    return shared.instance_count ? &shared.draw_list : 0;
}

//START Inspector
void ui_system_inspector_set(b8 is_open) {
    if (!shared.instance_count || is_open == (shared.inspector != 0)) return;
    if (is_open) {
        shared.inspector = ui_inspector_create(ui_system_memory_get());
    } else {
        ui_inspector_destroy(shared.inspector);
        shared.inspector = 0;
    }
    shared.host->redraw_request(0.0f);
}

b8 ui_system_inspector_is_open(void) {
    return shared.inspector != 0;
}

// Panels are built before the screen, so its window shows them as they are in this frame.
static void inspector_build(UI_SYSTEM_STATE* state) {
    ui_inspector_update(shared.inspector, state->is_panel ? "Panel" : "Screen");
    if (!state->is_panel && !ui_inspector_window(shared.inspector)) ui_system_inspector_set(false);
}
//END Inspector

//START Shared
static void shared_release(void) {
    if (--shared.instance_count) return;
    ui_inspector_destroy(shared.inspector);
    ui_draw_list_destroy(&shared.draw_list);
    if (shared.text_arena.owns_memory) linear_allocator_destroy(&shared.text_arena);
    else ui_memory_free(ui_system_memory_get(), shared.text_arena.memory);
    ui_memory_free(ui_system_memory_get(), shared.commands);
    images_release();
    ui_fonts_destroy(shared.fonts);
    yzero_memory(&shared, sizeof(shared));
}

// The draw list has room for the instance that needs the most.
static b8 shared_quads_reserve(u32 max_quads) {
    if (max_quads <= shared.draw_list.quad_capacity) return true;
    ui_draw_list_destroy(&shared.draw_list);
    ui_memory_free(ui_system_memory_get(), shared.commands);
    shared.commands = 0;
    if (!ui_draw_list_create_in(ui_system_memory_get(), max_quads, &shared.draw_list)) return false;
    shared.commands = ui_memory_allocate(ui_system_memory_get(), sizeof(UI_DRAW_COMMAND) * shared.draw_list.batch_capacity);
    return shared.commands != 0;
}

// With the first instance. The config's strings are only used here.
static void shared_fonts_create(const UI_SYSTEM_CONFIG* config) {
    UI_FONTS_CONFIG fonts_config = config->fonts;
    fonts_config.memory = ui_system_memory_get();
    fonts_config.alpha_textures = false;  // the engine's textures are RGBA
    shared.fonts = ui_fonts_create(shared.host, &fonts_config);
    UI_FONT_CONFIG default_font = config->default_font;
    if (!default_font.name) default_font.name = config->font;
    b8 has_font = default_font.name && ui_fonts_family_add(shared.fonts, &default_font) != INVALID_ID;
    // First, so that looking for an icon doesn't load the big ones.
    shared.has_icons = config->icon_font.name && ui_fonts_fallback_add(shared.fonts, &config->icon_font);
    for (u32 i = 0; i < UI_FONT_MAX_FALLBACKS && config->fallback_fonts[i].name; ++i) ui_fonts_fallback_add(shared.fonts, &config->fallback_fonts[i]);
    if (!has_font) PRINT_WARNING("ywmaa_ui: no font, so the engine-drawn UI shows no text.");
}

static b8 shared_acquire(const UI_HOST_API* host, const UI_SYSTEM_CONFIG* config, u32 max_quads) {
    if (shared.instance_count && shared.host != host) {
        PRINT_ERROR("ywmaa_ui: it already runs in another UI host.");
        return false;
    }
    shared.host = host;
    if (!shared.instance_count++) {
        shared.has_memory = config->memory.block || config->memory.allocate;
        if (shared.has_memory && !ui_memory_create(&config->memory, &shared.memory)) {
            shared.instance_count = 0;
            shared.has_memory = false;
            return false;
        }
        u64 scratch_size = config->text_scratch_size ? config->text_scratch_size : UI_SYSTEM_TEXT_ARENA_SIZE;
        if (shared.has_memory) ui_memory_arena_create(&shared.memory, scratch_size, &shared.text_arena);
        else linear_allocator_create(scratch_size, 0, &shared.text_arena);
        shared.has_haptics = !config->no_haptics;
        shared_fonts_create(config);
    }
    if (shared.text_arena.memory && shared_quads_reserve(max_quads)) return true;
    PRINT_ERROR("ywmaa_ui: failed to create the draw list.");
    shared_release();
    return false;
}
//END Shared

//START Plugin
static void plugin_shutdown(UI_PLUGIN* self) {
    UI_SYSTEM_STATE* state = self->state;
    if (!state) return;
#if UI_SYSTEM_HAS_FILE_DIALOG
    if (!state->is_panel) ui_file_dialogs_stop();
#endif
    if (!state->is_panel) ui_theme_follow_stop();
    ui_html_destroy(&state->html);
    ui_inspector_context_forget(shared.inspector, &state->context);
    ui_context_destroy(&state->context);
    if (current == state) current = 0;
    self->state = 0;
    const UI_HOST_API* host = shared.host;
    host->free(state->html_events);
    host->free(state->access_nodes);
    host->free(state);
    shared_release();
}

// HTML panels get the icon font from the program's files, like everything the engine draws itself.
#ifdef YPLATFORM_WEB
static void html_icon_font_load(UI_SYSTEM_STATE* state) {
    u64 size = 0;
    void* file = state->html_enabled ? shared.host->font_file_load(state->config.icon_font.name, &size) : 0;
    if (!file) return;
    ui_dom_icon_font(file, (u32)size);
    shared.host->font_file_free(file);
}
#endif

static b8 state_create(UI_SYSTEM_STATE* state) {
    UI_CONFIG ui_config = {0};
    ui_config.max_boxes = state->config.max_boxes;
    if (state->is_panel) {
        if (!ui_config.max_boxes) ui_config.max_boxes = UI_SYSTEM_PANEL_BOXES;
        ui_config.frame_memory_size = (u64)ui_config.max_boxes * UI_SYSTEM_PANEL_BYTES_PER_BOX;
        ui_config.paste_capacity = UI_SYSTEM_PANEL_PASTE_CAPACITY;
    }
    if (state->config.frame_memory_size) ui_config.frame_memory_size = state->config.frame_memory_size;
    if (state->config.paste_capacity) ui_config.paste_capacity = state->config.paste_capacity;
    ui_config.undo_capacity = state->config.undo_capacity;
    ui_config.undo_changes = state->config.undo_changes;
    ui_config.memory = ui_system_memory_get();
    ui_config.measure_user_data = ui_config.platform_user_data = state;
    ui_config.measure_text = measure_text;
    ui_config.text_query = text_query;
    ui_config.clipboard_set = clipboard_set;
    ui_config.clipboard_request = clipboard_request;
    ui_config.haptic = haptic;
#if UI_SYSTEM_HAS_WINDOWS
    if ((!state->is_panel || state->self->is_window) && shared.host->windows) {
        state->windows = (UI_WINDOWS){windows_begin, windows_end, windows_move_begin, windows_resize_begin, windows_drag_begin, windows_drag_get, state};
        ui_config.drag_windows = &state->windows;
        if (!state->is_panel) ui_config.windows = &state->windows;  // a window can't open others
    }
#endif
    ui_config.default_backend = UI_BACKEND_RENDERED;
#ifdef YPLATFORM_WEB
    if (!state->is_panel) ui_config.default_backend = UI_BACKEND_HTML;  // the page can't be drawn into the scene
#endif
    if (!ui_context_create(&ui_config, &state->context)) {
        PRINT_ERROR("ywmaa_ui: failed to create the UI context.");
        return false;
    }
    ui_context_set_current(&state->context);
    if (shared.has_icons) ui_icons_enable(true);

#ifdef YPLATFORM_WEB
    if (state->is_panel) return true;
    state->html_events = shared.host->allocate(sizeof(u32) * (UI_HTML_EVENT_HEADER_WORDS + UI_SYSTEM_HTML_EVENT_WORDS));
    if (!state->html_events) return false;
    if (!ui_html_create(state->context.box_capacity, &state->html)) {
        PRINT_ERROR("ywmaa_ui: failed to create the HTML backend.");
        return false;
    }
    state->html_events[0] = 0;
    state->html_events[1] = UI_SYSTEM_HTML_EVENT_WORDS;
    ui_dom_init(state->html_events);
    state->html.fonts = shared.fonts;
    state->html_enabled = true;
    if (shared.has_icons) html_icon_font_load(state);
#endif
    return true;
}

static b8 plugin_init(UI_PLUGIN* self, const UI_HOST_API* host, const void* config) {
    UI_SYSTEM_STATE* state = host->allocate(sizeof(UI_SYSTEM_STATE));
    if (!state) return false;
    state->scale = 1.0f;
    state->is_panel = self->is_panel;
    state->self = self;
    if (config) state->config = *(const UI_SYSTEM_CONFIG*)config;
    u32 max_quads = state->config.max_quads ? state->config.max_quads : state->is_panel ? UI_SYSTEM_PANEL_QUADS : 16384;
    if (!shared_acquire(host, &state->config, max_quads)) {
        host->free(state);
        return false;
    }
    self->state = state;
    UI_SYSTEM_STATE* before = instance_enter(state);
    b8 created = state_create(state);
    if (!created) plugin_shutdown(self);
    if (before || !created) instance_enter(before);
    // The caller's strings may be gone from here on.
    state = self->state;
    if (state) yzero_memory(&state->config.default_font, sizeof(state->config.default_font));
#if UI_SYSTEM_HAS_FILE_DIALOG
    if (state && !state->is_panel) ui_file_dialogs_start();
#endif
    return created;
}

static void plugin_frame_begin(UI_PLUGIN* self, const UI_FRAME_INPUT* frame) {
    UI_SYSTEM_STATE* state = self->state;
    state->outer = instance_enter(state);
    // Once per frame, because it may empty the atlas, which other instances have drawn with.
    if (frame->frame_index != shared.frame_index || !frame->frame_index) ui_fonts_frame_begin(shared.fonts);
    shared.frame_index = frame->frame_index;
    state->width = frame->width;
    state->height = frame->height;
    f32 scale = state->config.scale > 0.0f ? state->config.scale : frame->scale;
    state->scale = scale > 0.0f ? scale : 1.0f;

    if (frame->pointers_cancelled) ui_pointer_cancel();
    events_apply(state, frame);
    ui_nav_scroll_set(frame->nav_scroll);
    UI_INPUT input = {.delta_time = frame->delta_time, .modifiers = ui_modifiers_from(frame->modifiers)};
    for (u32 i = 0; i < frame->pointer_count && i < UI_MAX_POINTERS; ++i) {
        input.pointers[i] = frame->pointers[i];
        input.pointers[i].position.x /= state->scale;
        input.pointers[i].position.y /= state->scale;
        input.pointer_count++;
    }
    input.files = frame->files;
    input.files.position.x /= state->scale;
    input.files.position.y /= state->scale;
    ui_input_set(&input);
    if (!state->html_enabled) {
        ui_event_composition(frame->composition, frame->composition_length, frame->composition_cursor);
        ui_keyboard_inset_set(frame->keyboard_inset / state->scale);
    }
    ui_safe_area_set((UI_EDGES){frame->safe_left / state->scale, frame->safe_top / state->scale, frame->safe_right / state->scale, frame->safe_bottom / state->scale});
    if (state->html_enabled) {
        // DOM events since the last frame: clicks, focus, what was typed into <input>s.
#ifdef YPLATFORM_WEB
        if (frame->nav_scroll.x != 0.0f || frame->nav_scroll.y != 0.0f) ui_dom_nav_scroll(frame->nav_scroll.x * frame->delta_time, frame->nav_scroll.y * frame->delta_time);
#endif
        ui_html_events_apply(&state->html, state->html_events);
#ifdef YPLATFORM_WEB
        ui_pointer_external_set(ui_dom_wants_pointer() != 0);
#endif
    }
    ui_begin_frame(state->width / state->scale, state->height / state->scale);
    if (ui_nav_ended()) shared.host->nav_end();
    state->frame_open = true;
#if UI_SYSTEM_HAS_FILE_DIALOG
    if (!state->is_panel) ui_file_dialogs_windows_build(state->context.config.windows);
#endif
}

static void accessibility_update(UI_SYSTEM_STATE* state) {
    if (state->is_panel || !shared.host->accessibility_wanted()) return;
    if (!state->access_nodes) state->access_nodes = shared.host->allocate(sizeof(UI_ACCESS_NODE) * state->context.box_capacity);
    if (!state->access_nodes) return;
    shared.host->accessibility_set(state->access_nodes, ui_access_nodes_build(state->scale, state->access_nodes, state->context.box_capacity));
}

static void plugin_frame_end(UI_PLUGIN* self) {
    UI_SYSTEM_STATE* state = self->state;
    if (!state->frame_open) return;
    state->frame_open = false;
    instance_enter(state);
#if UI_SYSTEM_HAS_FILE_DIALOG
    if (!state->is_panel) ui_file_dialogs_inside_build();
#endif
    ui_toasts_build();
    ui_drag_preview();
    if (shared.inspector) inspector_build(state);
    ui_end_frame();
    shared.host->cursor_set(ui_cursor_get());
    f32 delay = ui_next_frame_delay();
    if (delay < UI_FRAME_DELAY_NONE) shared.host->redraw_request(delay);

    UI_DRAW_CONFIG draw_config = {0};
    draw_config.fonts = shared.fonts;
    draw_config.text_arena = &shared.text_arena;
    draw_config.viewport_width = state->width;
    draw_config.viewport_height = state->height;
    draw_config.scale = state->scale;
    draw_config.theme = ui_theme_get();
    ui_draw_build(&state->context, &draw_config, &shared.draw_list);
    if (ui_fonts_frame_end(shared.fonts)) shared.host->redraw_request(0.0f);

    UI_TEXT_INPUT_REQUEST text_input;
    if (ui_text_input_request_get(&text_input)) {
        UI_RECT* caret = &text_input.caret;
        *caret = (UI_RECT){caret->x * state->scale, caret->y * state->scale, caret->w * state->scale, caret->h * state->scale};
        shared.host->text_input_set(&text_input);
    }
    if (ui_text_input_cancelled()) shared.host->text_input_cancel();
    accessibility_update(state);

    const UI_DRAW_LIST* list = &shared.draw_list;
    for (u32 i = 0; i < list->batch_count; ++i) {
        const UI_DRAW_BATCH* batch = &list->batches[i];
        shared.commands[i] = (UI_DRAW_COMMAND){
            .texture = batch->texture, .scissor = batch->scissor, .vertex_offset = batch->first_quad * 4, .index_count = batch->quad_count * 6};
    }
    state->draw_data = (UI_DRAW_DATA){
        .format = UI_VERTEX_FORMAT_BOX, .vertices = list->vertices, .vertex_count = list->quad_count * 4, .commands = shared.commands, .command_count = list->batch_count};

#ifdef YPLATFORM_WEB
    if (state->html_enabled) {
        state->html.inspect = !shared.inspector ? UI_HTML_INSPECT_CLOSED : ui_inspector_is_picking(shared.inspector) ? UI_HTML_INSPECT_PICKING : UI_HTML_INSPECT_OPEN;
        state->html.inspect_id = ui_inspector_outlined(shared.inspector, &state->context);
        u32 size = ui_html_diff(&state->html, &state->context);
        if (size) ui_dom_flush(state->html.commands, size);  // nothing changed: no call
    }
#endif
    // The game goes on building the UI around the panel.
    if (state->is_panel) instance_enter(state->outer);
}

static const UI_DRAW_DATA* plugin_draw_data_get(UI_PLUGIN* self) {
    return &((UI_SYSTEM_STATE*)self->state)->draw_data;
}

static u32 plugin_wants(UI_PLUGIN* self) {
    UI_SYSTEM_STATE* before = instance_enter(self->state);
    u32 wants = 0;
    if (ui_wants_pointer()) wants |= UI_WANT_POINTER;
    if (ui_wants_keyboard()) wants |= UI_WANT_KEYBOARD;
    else if (ui_has_focusable()) wants |= UI_WANT_TAB;
    if (ui_has_focusable()) wants |= UI_WANT_NAV;
    if (ui_wants_files()) wants |= UI_WANT_FILES;
#ifdef YPLATFORM_WEB
    if (current->html_enabled && ui_dom_has_focusable()) wants |= UI_WANT_NAV;
    if (current->html_enabled && ui_dom_wants_pointer()) wants |= UI_WANT_PAGE;
#endif
    instance_enter(before);
    return wants;
}

static b8 plugin_contains_point(UI_PLUGIN* self, Vector2 point) {
    UI_SYSTEM_STATE* state = self->state;
#ifdef YPLATFORM_WEB
    // The browser hit-tests the HTML panels.
    if (state->html_enabled && ui_dom_wants_pointer()) return true;
#endif
    UI_SYSTEM_STATE* before = instance_enter(state);
    // A modal covers the whole window.
    b8 contains = ui_modal_is_active() || ui_contains_point((Vector2){{{point.x / state->scale, point.y / state->scale}}});
    instance_enter(before);
    return contains;
}

static void plugin_keyboard_release(UI_PLUGIN* self) {
    if (ui_inspector_is_used(shared.inspector)) return;  // popups stay open to be looked at
    UI_SYSTEM_STATE* before = instance_enter(self->state);
    ui_keyboard_release();
    instance_enter(before);
}

// These two do nothing when another instance has already done it.
static void plugin_gpu_release(UI_PLUGIN* self) {
    (void)self;
    images_release();  // loaded again when asked for
    ui_fonts_gpu_release(shared.fonts);
}

static b8 plugin_gpu_rebuild(UI_PLUGIN* self) {
    (void)self;
    return ui_fonts_gpu_rebuild(shared.fonts);
}

b8 ywmaa_ui_create(void* out_interface) {
    if (!out_interface) return false;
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
