#include "ui_host_system.h"

#include "core/engine.h"
#include "core/event.h"
#include "core/frame_data.h"
#include "core/logger.h"
#include "core/plugin_loader.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "input/input.h"
#include "math/ymath.h"
#include "platform/platform.h"
#include "platform/platform_access.h"
#include "platform/platform_file_drop.h"
#include "platform/platform_window.h"
#include "renderer/renderer_frontend.h"
#include "renderer/views/render_view_ui.h"
#include "renderer/views/render_view_ui_panels.h"
#include "systems/resource_system.h"
#include "ui/ui_gamepad.h"
#include "ui/ui_pointers.h"
#include "ui/ui_xr_ray.h"
#include "ui/ui_host_window.h"
#include "ui/ui_world_panel.h"

#include <stdint.h>

#define PASTE_CAPACITY (64 * 1024)
#define POINTER_ID_XR_FIRST 0xFFFFFF00u  // + the hand
#define XR_SCROLL_SPEED 12.0f  // wheel steps per second with the thumbstick held all the way
#define XR_STICK_DEAD_ZONE 0.25f

// What came in for a window since its last frame, and what its UI asks for.
typedef struct WINDOW_INPUT {
    Vector2 wheel;  // steps since the last frame, right and up positive
    f32 zoom;       // of touchpad pinches since the last frame, 0 for none
    b8 buttons_latched[BUTTON_MAX_BUTTONS];  // pressed since the last frame, so a press and release inside one frame still clicks
    b8 cancelled;
    UI_POINTERS pointers;
    UI_FRAME_EVENT events[UI_HOST_MAX_EVENTS];
    u32 event_count;
    u32 shown_event_count, shown_paste_length;  // in the current frame, whose UIs still read them
    char* paste;  // [PASTE_CAPACITY], made by the first paste
    u32 paste_length;
    UI_TEXT_INPUT_REQUEST text_input;  // of this frame
    b8 has_text_input, text_input_cancelled;
    b8 files_dropped;        // since the last frame
    Vector2 files_position;
    const char** file_paths;  // of the last drop, for UI_FILES
} WINDOW_INPUT;

// Another window of the system, for UI_HOST_WINDOW.system.
typedef struct UI_SYSTEM_WINDOW {
    PLATFORM_WINDOW window;
    WINDOW_INPUT input;
    UI_POINTER shown_pointers[UI_POINTERS_MAX];
    char title[128];
    f32 width, height, scale;  // as last known
    b8 close_requested;
    INPUT_STATE* state_before;  // while it is built
} UI_SYSTEM_WINDOW;

typedef struct UI_HOST_SYSTEM_STATE {
    UI_HOST host;
    f32 width, height, scale;
    WINDOW_INPUT input;  // of the main window
    UI_XR_RAY xr_rays[XR_HAND_COUNT];
    UI_GAMEPAD gamepad;
    const char* title;
    //START Other windows
    const UI_SYSTEM_WINDOW* mouse_window;  // the one the mouse moved in last, 0: the main one
    b8 has_drag;
    UI_HOST_DRAG drag;  // of this frame
    u64 shown_hash;     // of what the UI shows in the main window
    RENDER_WINDOW_PACKET packets[UI_HOST_MAX_WINDOWS * 2];
    UI_DRAW_LAYERS layers[UI_HOST_MAX_WINDOWS];
    //END Other windows
} UI_HOST_SYSTEM_STATE;

static UI_HOST_SYSTEM_STATE* state_ptr = 0;

//START Services for plugins
// Its TEXTURE_MAP is first, so a UI_TEXTURE points at a TEXTURE_MAP, whether the host or the engine made it.
typedef struct UI_HOST_TEXTURE {
    TEXTURE_MAP map;
    TEXTURE texture;
} UI_HOST_TEXTURE;

static void* api_allocate(u64 size) {
    void* memory = yallocate_aligned(size, 16, MEMORY_TAG_UI);
    if (memory) yzero_memory(memory, size);
    return memory;
}

static void api_free(void* memory) {
    if (memory) yfree(memory);
}

static void api_log(E_UI_LOG_LEVEL level, const char* message) {
    switch (level) {
        case UI_LOG_ERROR: PRINT_ERROR("%s", message); break;
        case UI_LOG_WARNING: PRINT_WARNING("%s", message); break;
        default: PRINT_INFO("%s", message); break;
    }
}

static void api_clipboard_set(const char* text, u32 length) {
    platform_clipboard_set_text(text, length);
}

static void api_clipboard_request(void) {
    platform_clipboard_request_text();  // answered by EVENT_CODE_CLIPBOARD_TEXT
}

static UI_TEXTURE api_texture_create(u32 width, u32 height, const u8* pixels) {
    if (!width || !height || !pixels) return 0;
    UI_HOST_TEXTURE* texture = api_allocate(sizeof(UI_HOST_TEXTURE));
    if (!texture) return 0;
    string_ncopy(texture->texture.name, "__ui_host_texture__", TEXTURE_NAME_MAX_LENGTH);
    texture->texture.width = width;
    texture->texture.height = height;
    texture->texture.channel_count = 4;
    texture->texture.type = TEXTURE_TYPE_2D;
    texture->texture.flags = TEXTURE_FLAG_HAS_TRANSPARENCY;
    texture->texture.generation = INVALID_ID;
    renderer_texture_create(pixels, &texture->texture);
    texture->texture.generation = 0;
    texture->map.texture = &texture->texture;
    texture->map.use = TEXTURE_USE_MAP_DIFFUSE;
    texture->map.filter_minify = texture->map.filter_magnify = TEXTURE_FILTER_MODE_LINEAR;
    texture->map.repeat_u = texture->map.repeat_v = texture->map.repeat_w = TEXTURE_REPEAT_CLAMP_TO_EDGE;
    if (!renderer_texture_map_resources_acquire(&texture->map)) {
        PRINT_ERROR("UI host: failed to acquire a texture's sampler.");
        renderer_texture_destroy(&texture->texture);
        api_free(texture);
        return 0;
    }
    return ui_texture_from_map(&texture->map);
}

static void api_texture_update(UI_TEXTURE handle, const u8* pixels) {
    if (!handle || !pixels) return;
    TEXTURE* texture = ui_texture_map_get(handle)->texture;
    renderer_texture_write_data(texture, 0, texture->width * texture->height * 4, pixels);
}

static void api_texture_destroy(UI_TEXTURE handle) {
    if (!handle) return;
    UI_HOST_TEXTURE* texture = (UI_HOST_TEXTURE*)ui_texture_map_get(handle);
    render_view_ui_texture_forget(&texture->map);
    renderer_texture_map_resources_release(&texture->map);
    renderer_texture_destroy(&texture->texture);
    api_free(texture);
}

static void* api_font_file_load(const char* name, u64* out_size) {
    if (out_size) *out_size = 0;
    RESOURCE resource;
    if (!name || !resource_system_load(name, RESOURCE_TYPE_SYSTEM_FONT, 0, &resource)) {
        PRINT_ERROR("UI host: failed to load font '%s'.", name ? name : "");
        return 0;
    }
    const SYSTEM_FONT_RESOURCE_DATA* font = resource.data;
    void* file = font->binary_size ? api_allocate(font->binary_size) : 0;
    if (file) {
        ycopy_memory(file, font->font_binary, font->binary_size);
        if (out_size) *out_size = font->binary_size;
    }
    resource_system_unload(&resource);
    return file;
}

static void* api_file_load(const char* path, u64* out_size) {
    if (out_size) *out_size = 0;
    RESOURCE resource;
    if (!path || !resource_system_load(path, RESOURCE_TYPE_BINARY, 0, &resource)) return 0;
    void* file = resource.data_size ? api_allocate(resource.data_size) : 0;
    if (file) {
        ycopy_memory(file, resource.data, resource.data_size);
        if (out_size) *out_size = resource.data_size;
    }
    resource_system_unload(&resource);
    return file;
}

static u8* api_image_load(const char* name, u32* out_width, u32* out_height) {
    if (!name) return 0;
    // The image loader looks for the extension itself.
    char base_name[256];
    string_ncopy(base_name, name, sizeof(base_name) - 1);
    base_name[sizeof(base_name) - 1] = 0;
    for (char* c = base_name + string_length(base_name); c > base_name && *c != '/'; --c) {
        if (*c != '.') continue;
        *c = 0;
        break;
    }
    IMAGE_RESOURCE_PARAMS params = {.flip_y = false};
    RESOURCE resource;
    if (!resource_system_load(base_name, RESOURCE_TYPE_IMAGE, &params, &resource)) return 0;
    const IMAGE_RESOURCE_DATA* image = resource.data;
    u64 size = (u64)image->width * image->height * 4;
    u8* pixels = api_allocate(size);
    if (pixels) {
        ycopy_memory(pixels, image->pixels, size);
        *out_width = image->width;
        *out_height = image->height;
    }
    resource_system_unload(&resource);
    return pixels;
}

static void api_cursor_set(E_UI_CURSOR cursor) {
    static const E_PLATFORM_CURSOR shapes[UI_CURSOR_COUNT] = {
        [UI_CURSOR_DEFAULT] = PLATFORM_CURSOR_ARROW,
        [UI_CURSOR_ARROW] = PLATFORM_CURSOR_ARROW,
        [UI_CURSOR_TEXT] = PLATFORM_CURSOR_TEXT,
        [UI_CURSOR_HAND] = PLATFORM_CURSOR_HAND,
        [UI_CURSOR_RESIZE_HORIZONTAL] = PLATFORM_CURSOR_RESIZE_HORIZONTAL,
        [UI_CURSOR_RESIZE_VERTICAL] = PLATFORM_CURSOR_RESIZE_VERTICAL,
        [UI_CURSOR_MOVE] = PLATFORM_CURSOR_MOVE,
        [UI_CURSOR_CROSSHAIR] = PLATFORM_CURSOR_CROSSHAIR,
        [UI_CURSOR_NOT_ALLOWED] = PLATFORM_CURSOR_NOT_ALLOWED,
        [UI_CURSOR_RESIZE_NWSE] = PLATFORM_CURSOR_RESIZE_NWSE,
        [UI_CURSOR_RESIZE_NESW] = PLATFORM_CURSOR_RESIZE_NESW,
    };
    if ((u32)cursor < UI_CURSOR_COUNT) platform_cursor_set(shapes[cursor]);
}

// Around where a rectangle of a panel is on the screen.
static UI_RECT panel_rect_to_screen(const UI_HOST_SYSTEM_STATE* state, const UI_WORLD_PANEL* panel, UI_RECT rect) {
    Matrice4 view, projection;
    if (!renderer_camera_matrices_get(&view, &projection)) return (UI_RECT){0};
    Matrice4 view_projection = Matrice4_multiply(view, projection);
    f32 left = 0.0f, right = 0.0f, top = 0.0f, bottom = 0.0f;
    for (u32 i = 0; i < 4; ++i) {
        Vector2 corner = {{{rect.x + (i & 1 ? rect.w : 0.0f), rect.y + (i & 2 ? rect.h : 0.0f)}}};
        Vector3 point = ui_world_panel_point(panel, corner);
        Vector4 clip = Vector4_multiply_Matrice4((Vector4){{{point.x, point.y, point.z, 1.0f}}}, view_projection);
        if (clip.w <= 0.0001f) return (UI_RECT){0};
        f32 x = (clip.x / clip.w * 0.5f + 0.5f) * state->width;
        f32 y = (0.5f - clip.y / clip.w * 0.5f) * state->height;
        left = i ? YMIN(left, x) : x;
        right = i ? YMAX(right, x) : x;
        top = i ? YMIN(top, y) : y;
        bottom = i ? YMAX(bottom, y) : y;
    }
    return (UI_RECT){left, top, right - left, bottom - top};
}

static WINDOW_INPUT* building_input(void) {
    const UI_HOST_WINDOW* window = state_ptr->host.building_window;
    return window ? &((UI_SYSTEM_WINDOW*)window->system)->input : &state_ptr->input;
}

static void api_text_input_set(const UI_TEXT_INPUT_REQUEST* request) {
    if (!state_ptr || !request) return;
    WINDOW_INPUT* input = building_input();
    input->text_input = *request;
    const UI_WORLD_PANEL* panel = state_ptr->host.building_panel;
    if (panel) input->text_input.caret = panel_rect_to_screen(state_ptr, panel, request->caret);
    input->has_text_input = true;
}

static void api_text_input_cancel(void) {
    if (state_ptr) building_input()->text_input_cancelled = true;
}

// Panels in the world and other windows aren't read, and in XR there is no window.
static b8 api_accessibility_wanted(void) {
    return state_ptr && !state_ptr->host.building_panel && !state_ptr->host.building_window && platform_access_is_active();
}

static void api_accessibility_set(const UI_ACCESS_NODE* nodes, u32 count) {
    if (api_accessibility_wanted()) platform_access_add(nodes, count, state_ptr->host.access_salt);
}

static void api_haptic(E_UI_HAPTIC haptic) {
    switch (haptic) {
        case UI_HAPTIC_TICK: input_haptic(INPUT_HAPTIC_TICK); break;
        case UI_HAPTIC_PRESS: input_haptic(INPUT_HAPTIC_PRESS); break;
        case UI_HAPTIC_LONG_PRESS: input_haptic(INPUT_HAPTIC_LONG_PRESS); break;
    }
}

UI_TEXTURE ui_texture_from_map(struct TEXTURE_MAP* map) {
    return (UI_TEXTURE)map;
}

struct TEXTURE_MAP* ui_texture_map_get(UI_TEXTURE texture) {
    return (TEXTURE_MAP*)texture;
}
//END Services for plugins

//START Events
static u32 modifiers_get(void) {
    u32 modifiers = 0;
    if (input_is_key_pressed(KEY_SHIFT) || input_is_key_pressed(KEY_LSHIFT) || input_is_key_pressed(KEY_RSHIFT)) modifiers |= UI_FRAME_MODIFIER_SHIFT;
    if (input_is_key_pressed(KEY_CONTROL) || input_is_key_pressed(KEY_LCONTROL) || input_is_key_pressed(KEY_RCONTROL)) modifiers |= UI_FRAME_MODIFIER_CONTROL;
    if (input_is_key_pressed(KEY_LALT) || input_is_key_pressed(KEY_RALT)) modifiers |= UI_FRAME_MODIFIER_ALT;
    if (input_is_key_pressed(KEY_LSUPER) || input_is_key_pressed(KEY_RSUPER)) modifiers |= UI_FRAME_MODIFIER_SUPER;
    return modifiers;
}

static UI_FRAME_EVENT* event_push(WINDOW_INPUT* input, E_UI_FRAME_EVENT_TYPE type) {
    if (input->event_count >= UI_HOST_MAX_EVENTS) return 0;
    UI_FRAME_EVENT* event = &input->events[input->event_count++];
    *event = (UI_FRAME_EVENT){.type = type, .modifiers = modifiers_get()};
    return event;
}

static void size_set(UI_HOST_SYSTEM_STATE* state, u16 width, u16 height) {
    state->width = (f32)width;
    state->height = (f32)height;
}

static const u16 listened_events[] = {
    EVENT_CODE_MOUSE_WHEEL, EVENT_CODE_RESIZED, EVENT_CODE_BUTTON_PRESSED, EVENT_CODE_INPUT_CANCELLED,
    EVENT_CODE_TOUCH_PRESSED, EVENT_CODE_KEY_PRESSED, EVENT_CODE_KEY_REPEATED, EVENT_CODE_KEY_RELEASED,
    EVENT_CODE_KEY_CHAR, EVENT_CODE_CLIPBOARD_TEXT, EVENT_CODE_TOUCHPAD_PINCH, EVENT_CODE_FILES_DROPPED,
    EVENT_CODE_MOUSE_MOVED, EVENT_CODE_WINDOW_INPUT, EVENT_CODE_WINDOW_CLOSE_REQUESTED};

// Remembers an event for the window's next frame.
static void event_collect(WINDOW_INPUT* input, u16 code, EVENT_CONTEXT data, b8 wants_keyboard) {
    UI_FRAME_EVENT* event;
    switch (code) {
        case EVENT_CODE_MOUSE_WHEEL:
            input->wheel.x += data.data.f32[1];
            input->wheel.y += data.data.f32[2];
            break;
        case EVENT_CODE_TOUCHPAD_PINCH:
            input->zoom = (input->zoom > 0.0f ? input->zoom : 1.0f) * data.data.f32[2];
            break;
        case EVENT_CODE_FILES_DROPPED:
            input->files_dropped = true;
            input->files_position = (Vector2){{{data.data.f32[0], data.data.f32[1]}}};
            break;
        case EVENT_CODE_BUTTON_PRESSED:
            if (data.data.u16[0] < BUTTON_MAX_BUTTONS) input->buttons_latched[data.data.u16[0]] = true;
            break;
        case EVENT_CODE_INPUT_CANCELLED:
            yzero_memory(input->buttons_latched, sizeof(input->buttons_latched));
            input->cancelled = true;
            break;
        case EVENT_CODE_TOUCH_PRESSED:
            ui_pointers_touch_pressed(&input->pointers, data.data.u32[1], (Vector2){{{(f32)data.data.i16[0], (f32)data.data.i16[1]}}});
            break;
        case EVENT_CODE_KEY_PRESSED:
        case EVENT_CODE_KEY_REPEATED:
        case EVENT_CODE_KEY_RELEASED:
            event = event_push(input, code == EVENT_CODE_KEY_RELEASED ? UI_FRAME_EVENT_KEY_UP : UI_FRAME_EVENT_KEY_DOWN);
            if (event) {
                event->key = data.data.u16[0];
                event->repeat = code == EVENT_CODE_KEY_REPEATED;
            }
            break;
        case EVENT_CODE_KEY_CHAR:
            event = event_push(input, UI_FRAME_EVENT_CHAR);
            if (event) event->codepoint = data.data.u32[0];
            break;
        case EVENT_CODE_CLIPBOARD_TEXT: {
            const char* text = (const char*)(uintptr_t)data.data.u64[0];
            u32 length = data.data.u32[2];
            if (!wants_keyboard || !text || !length) break;
            if (!input->paste) input->paste = api_allocate(PASTE_CAPACITY);
            if (!input->paste || input->paste_length + length > PASTE_CAPACITY) {
                PRINT_WARNING("UI: pasted text dropped, it is longer than %u bytes.", PASTE_CAPACITY);
                break;
            }
            event = event_push(input, UI_FRAME_EVENT_PASTE);
            if (!event) break;
            event->text = input->paste + input->paste_length;
            event->text_length = length;
            ycopy_memory(input->paste + input->paste_length, text, length);
            input->paste_length += length;
        } break;
    }
}

static UI_HOST_WINDOW* window_from(UI_HOST_SYSTEM_STATE* state, PLATFORM_WINDOW window) {
    for (u32 i = 0; i < state->host.window_count; ++i) {
        if (platform_window_equal(((UI_SYSTEM_WINDOW*)state->host.windows[i]->system)->window, window)) return state->host.windows[i];
    }
    return 0;
}

static void on_window_input(UI_HOST_SYSTEM_STATE* state, const WINDOW_INPUT_EVENT* event) {
    UI_HOST_WINDOW* window = window_from(state, event->window);
    if (!window) return;
    UI_SYSTEM_WINDOW* system = window->system;
    event_collect(&system->input, event->code, event->data, ui_host_window_wants_keyboard(window));
    if (event->code == EVENT_CODE_MOUSE_MOVED) {
        const b8 is_hovering = !input_is_button_pressed(BUTTON_LEFT) && !input_is_button_pressed(BUTTON_RIGHT) && !input_is_button_pressed(BUTTON_MIDDLE);
        if (is_hovering && state->mouse_window == system) return;
        state->mouse_window = system;
    }
    // It may change what the main window shows, also apart from the UI.
    engine_request_redraw();
}

static b8 on_event(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    (void)sender;
    UI_HOST_SYSTEM_STATE* state = listener;
    if (code == EVENT_CODE_RESIZED) {
        size_set(state, context.data.u16[0], context.data.u16[1]);
        return false;
    }
    if (!state->host.plugin_count && !state->host.panel_count) return false;
    if (code == EVENT_CODE_WINDOW_INPUT) {
        on_window_input(state, (const WINDOW_INPUT_EVENT*)(uintptr_t)context.data.u64[0]);
    } else if (code == EVENT_CODE_WINDOW_CLOSE_REQUESTED) {
        const UI_HOST_WINDOW* window = window_from(state, (PLATFORM_WINDOW){context.data.u32[0], context.data.u32[1]});
        if (!window) return false;
        ((UI_SYSTEM_WINDOW*)window->system)->close_requested = true;
        engine_request_frame();
        return true;  // it closes when its UI agrees
    } else if (code == EVENT_CODE_MOUSE_MOVED) {
        if (state->mouse_window) engine_request_frame();  // nothing in the other window is hovered any more
        state->mouse_window = 0;
    } else {
        event_collect(&state->input, code, context, ui_host_wants_keyboard());
    }
    return false;  // others may use these too
}
//END Events

//START Panels
static b8 ray_from_point(Vector2 point, UI_RAY* out_ray) {
    Matrice4 view, projection;
    if (!state_ptr || input_xr_active() || state_ptr->width <= 0.0f || state_ptr->height <= 0.0f || !renderer_camera_matrices_get(&view, &projection)) return false;
    Matrice4 inverse = Matrice4_inverse(Matrice4_multiply(view, projection));
    Vector3 ends[2];  // where the point is on the near and the far plane
    for (u32 i = 0; i < 2; ++i) {
        Vector4 end = {{{point.x / state_ptr->width * 2.0f - 1.0f, 1.0f - point.y / state_ptr->height * 2.0f, i ? 1.0f : -1.0f, 1.0f}}};
        end = Vector4_multiply_Matrice4(end, inverse);
        if (yabs(end.w) < 1.0e-12f) return false;
        ends[i] = (Vector3){{{end.x / end.w, end.y / end.w, end.z / end.w}}};
    }
    *out_ray = (UI_RAY){ends[0], Vector3_normalized(Vector3_sub(ends[1], ends[0]))};
    return true;
}

static Vector3 rotated(Quaternion q, Vector3 v) {
    Vector3 u = {{{q.x, q.y, q.z}}};
    Vector3 t = Vector3_multiply_scalar(Vector3_cross(u, v), 2.0f);
    return Vector3_add(Vector3_add(v, Vector3_multiply_scalar(t, q.w)), Vector3_cross(u, t));
}

static f32 stick_scroll(f32 value) {
    f32 amount = yabs(value) - XR_STICK_DEAD_ZONE;
    if (amount <= 0.0f) return 0.0f;
    amount /= 1.0f - XR_STICK_DEAD_ZONE;
    return value < 0.0f ? -amount * amount : amount * amount;
}

// The rays of the XR controllers, or of the hands themselves: a pinch is the trigger.
static void rays_collect(UI_HOST_SYSTEM_STATE* state, f32 delta_time) {
    UI_HOST_RAY rays[XR_HAND_COUNT] = {0};
    u32 count = 0;
    Matrice4 view, projection;
    if (state->host.panel_count && input_xr_active() && renderer_camera_matrices_get(&view, &projection)) {
        Matrice4 to_world = Matrice4_inverse(view);  // the tracking space's origin is at the camera
        for (u32 hand = 0; hand < XR_HAND_COUNT; ++hand) {
            UI_XR_RAY* xr_ray = &state->xr_rays[hand];
            INPUT_XR_CONTROLLER controller;
            INPUT_XR_HAND tracked;
            input_get_xr_controller((E_XR_HAND)hand, &controller);
            input_get_xr_hand((E_XR_HAND)hand, &tracked);
            const b8 is_hand = tracked.aim_active;
            // Pressed further than released, so that it doesn't flicker in between.
            const b8 is_pressed = is_hand ? tracked.pinching[XR_FINGER_INDEX] : controller.trigger > (xr_ray->is_down ? 0.35f : 0.6f);
            const E_UI_XR_RAY_SOURCE source = is_hand ? UI_XR_RAY_HAND : (controller.aim_active ? UI_XR_RAY_CONTROLLER : UI_XR_RAY_NONE);
            if (!ui_xr_ray_update(xr_ray, source, is_pressed)) continue;
            const Vector3 position = is_hand ? tracked.aim_position : controller.aim_position;
            Vector3 forward = rotated(is_hand ? tracked.aim_orientation : controller.aim_orientation, (Vector3){{{0.0f, 0.0f, -1.0f}}});
            Vector4 origin = Vector4_multiply_Matrice4((Vector4){{{position.x, position.y, position.z, 1.0f}}}, to_world);
            Vector4 direction = Vector4_multiply_Matrice4((Vector4){{{forward.x, forward.y, forward.z, 0.0f}}}, to_world);
            UI_HOST_RAY* ray = &rays[count++];
            ray->ray.origin = (Vector3){{{origin.x, origin.y, origin.z}}};
            ray->ray.direction = Vector3_normalized((Vector3){{{direction.x, direction.y, direction.z}}});
            ray->pointer.id = POINTER_ID_XR_FIRST + hand;
            ray->pointer.type = is_hand ? UI_POINTER_TYPE_HAND : UI_POINTER_TYPE_RAY;
            ray->pointer.buttons = xr_ray->is_down ? UI_POINTER_BUTTON_LEFT : 0;
            // Like a wheel: pushing the stick right moves the content left.
            ray->pointer.scroll = (Vector2){{{-stick_scroll(controller.thumbstick.x) * XR_SCROLL_SPEED * delta_time,
                                              stick_scroll(controller.thumbstick.y) * XR_SCROLL_SPEED * delta_time}}};
        }
    } else {
        yzero_memory(state->xr_rays, sizeof(state->xr_rays));
    }
    ui_host_rays_set(rays, count);
}

struct UI_WORLD_PANEL* ui_host_panel_load(const char* name, const UI_WORLD_PANEL_CONFIG* config, const void* plugin_config) {
    UI_PLUGIN plugin;
    if (!plugin_create_interface(name, &plugin, sizeof(UI_PLUGIN))) return 0;
    return ui_world_panel_create(&plugin, config, plugin_config);
}

b8 ui_host_xr_hand_on_panel(u32 hand) {
    const UI_HOST_RAY* ray = state_ptr ? ui_host_ray_get(POINTER_ID_XR_FIRST + hand) : 0;
    return ray && ray->panel;
}
//END Panels

//START System
static const UI_HOST_WINDOW_BACKEND window_backend;
static void input_release(WINDOW_INPUT* input);

b8 ui_host_plugin_load(const char* name, i32 layer, const void* config) {
    UI_PLUGIN plugin;
    if (!plugin_create_interface(name, &plugin, sizeof(UI_PLUGIN))) return false;
    return ui_host_plugin_add(&plugin, layer, config);
}

// engine_ui_set: "" for no override.
static char override_names[256];

void engine_ui_set(const char* names) {
    string_ncopy(override_names, names && names[0] ? names : "none", sizeof(override_names) - 1);
}

// Is the plugin "<name>_ui", or "<name>", in the comma-separated list?
static b8 list_has(const char* list, const char* plugin_name) {
    u32 name_length = string_length(plugin_name);
    while (*list) {
        u32 length = 0;
        while (list[length] && list[length] != ',') ++length;
        b8 matches = length > 0 && length <= name_length && strings_nequal(list, plugin_name, length) &&
                     (length == name_length || strings_equal(plugin_name + length, "_ui"));
        if (matches) return true;
        list += length + (list[length] == ',');
    }
    return false;
}

b8 ui_host_system_init(u64* memory_requirement, void* memory, void* config) {
    *memory_requirement = sizeof(UI_HOST_SYSTEM_STATE);
    if (!memory) return true;

    UI_HOST_SYSTEM_STATE* state = memory;
    yzero_memory(state, sizeof(UI_HOST_SYSTEM_STATE));
    const UI_HOST_SYSTEM_CONFIG* typed_config = config;
    size_set(state, typed_config->start_width, typed_config->start_height);
    state->title = typed_config->title;

    const UI_HOST_API api = {
        .allocate = api_allocate,
        .free = api_free,
        .log = api_log,
        .clipboard_set = api_clipboard_set,
        .clipboard_request = api_clipboard_request,
        .texture_create = api_texture_create,
        .texture_update = api_texture_update,
        .texture_destroy = api_texture_destroy,
        .font_file_load = api_font_file_load,
        .font_file_free = api_free,
        .file_load = api_file_load,
        .image_load = api_image_load,
        .cursor_set = api_cursor_set,
        .text_input_set = api_text_input_set,
        .text_input_cancel = api_text_input_cancel,
        .accessibility_wanted = api_accessibility_wanted,
        .accessibility_set = api_accessibility_set,
        .haptic = api_haptic,
    };
    if (!ui_host_create(&api, &state->host)) return false;
    state->host.ray_from_point = ray_from_point;
    state->host.panel_picture_destroy = render_view_ui_panel_picture_destroy;
    if (platform_windows_supported()) ui_host_windows_enable(&state->host, &window_backend);
    ui_host_set_current(&state->host);
    state_ptr = state;

    for (u32 i = 0; i < sizeof(listened_events) / sizeof(listened_events[0]); ++i) event_register(listened_events[i], state, on_event);

    for (u32 i = 0; i < typed_config->plugin_count && i < UI_HOST_MAX_PLUGINS; ++i) {
        const UI_PLUGIN_CONFIG* plugin = &typed_config->plugins[i];
        if (override_names[0] && (!plugin->name || !list_has(override_names, plugin->name))) continue;
        if (!ui_host_plugin_load(plugin->name, plugin->layer, plugin->config)) {
            PRINT_ERROR("UI plugin '%s' could not be started.", plugin->name ? plugin->name : "");
            return false;
        }
    }
    if (override_names[0] && !state->host.plugin_count && !strings_equal(override_names, "none")) {
        PRINT_WARNING("--ui=%s names no UI this program has, so it runs without one.", override_names);
    }
#ifndef YPLATFORM_WINDOWS  // there the platform does it, before the window is shown
    if (state->host.plugin_count) platform_access_startup(0);
#endif
    return true;
}

void ui_host_system_shutdown(void* memory) {
    UI_HOST_SYSTEM_STATE* state = memory;
    if (!state || !state_ptr) return;
    for (u32 i = 0; i < sizeof(listened_events) / sizeof(listened_events[0]); ++i) event_unregister(listened_events[i], state, on_event);
    input_keymaps_suspend(false);
    input_pointer_suspend(false);
    input_gamepads_suspend(false);
    platform_access_shutdown();
    ui_host_destroy(&state->host);
    input_release(&state->input);
    state_ptr = 0;
}

// Drops the events that the last frame showed, and keeps those that came in since it began.
static void shown_events_drop(WINDOW_INPUT* input) {
    if (!input->shown_event_count) return;
    u32 kept = 0;
    for (u32 i = input->shown_event_count; i < input->event_count; ++i) {
        UI_FRAME_EVENT event = input->events[i];
        if (event.type == UI_FRAME_EVENT_PASTE) event.text -= input->shown_paste_length;
        input->events[kept++] = event;
    }
    input->event_count = kept;
    input->paste_length -= input->shown_paste_length;
    for (u32 i = 0; i < input->paste_length; ++i) input->paste[i] = input->paste[input->shown_paste_length + i];
    input->shown_event_count = input->shown_paste_length = 0;
}

// Files that are over the window, or were dropped on it.
static UI_FILES files_collect(WINDOW_INPUT* input) {
    UI_FILES files = {0};
    if (!input->files_dropped) {
        files.is_over = platform_file_drag_get(&files.position.x, &files.position.y);
        return files;
    }
    input->files_dropped = false;
    if (input->file_paths) api_free(input->file_paths);
    const u32 count = platform_dropped_file_count();
    input->file_paths = count ? api_allocate(sizeof(char*) * count) : 0;
    if (!input->file_paths) return files;
    for (u32 i = 0; i < count; ++i) input->file_paths[i] = platform_dropped_file_get(i);
    return (UI_FILES){.is_dropped = true, .position = input->files_position, .paths = input->file_paths, .count = count};
}

// Everything that came in for the window whose input state is current. pointers has room for UI_POINTERS_MAX.
static void input_fill(WINDOW_INPUT* input, b8 has_mouse, UI_POINTER* pointers, UI_FRAME_INPUT* out) {
    out->pointers = pointers;
    out->pointer_count = ui_pointers_collect(&input->pointers, input->wheel, input->zoom, input->buttons_latched, pointers);
    // It went on to another window.
    if (!has_mouse && out->pointer_count == 1 && pointers[0].type == UI_POINTER_TYPE_MOUSE && !pointers[0].buttons) out->pointer_count = 0;
    out->modifiers = modifiers_get();
    out->events = input->events;
    out->event_count = input->event_count;
    out->pointers_cancelled = input->cancelled;
    out->files = files_collect(input);
    u32 selection_start;
    if (!input_get_composition(&out->composition, &out->composition_length, &selection_start, &out->composition_cursor)) {
        out->composition_length = out->composition_cursor = 0;
    }
    input->shown_event_count = input->event_count;
    input->shown_paste_length = input->paste_length;
    input->wheel = (Vector2){0};
    input->zoom = 0.0f;
    input->cancelled = false;
    yzero_memory(input->buttons_latched, sizeof(input->buttons_latched));
}

// After the frame, for the same window.
static void text_input_apply(WINDOW_INPUT* input) {
    const UI_TEXT_INPUT_REQUEST* request = &input->text_input;
    PLATFORM_TEXT_INPUT text_input = {
        .caret_x = request->caret.x, .caret_y = request->caret.y, .caret_width = request->caret.w, .caret_height = request->caret.h,
        .type = request->is_number ? PLATFORM_TEXT_INPUT_TYPE_NUMBER : PLATFORM_TEXT_INPUT_TYPE_TEXT, .is_multiline = request->is_multiline};
    platform_text_input_set(input->has_text_input ? &text_input : 0);
    if (input->text_input_cancelled) platform_text_input_cancel();
    input->text_input_cancelled = false;
}

static void input_release(WINDOW_INPUT* input) {
    if (input->file_paths) api_free(input->file_paths);
    input->file_paths = 0;
    api_free(input->paste);
    input->paste = 0;
}

static PLATFORM_WINDOW owner_unpack(u64 owner) {
    return (PLATFORM_WINDOW){(u32)owner, (u32)(owner >> 32)};
}

//START Other windows
static i32 units_from(f32 pixels, f32 scale) {
    return (i32)(pixels / scale + 0.5f);
}

static b8 window_open(UI_HOST_WINDOW* window, const UI_HOST_WINDOW_CONFIG* config) {
    if (!platform_windows_supported()) return false;
    UI_SYSTEM_WINDOW* system = api_allocate(sizeof(UI_SYSTEM_WINDOW));
    if (!system) return false;
    const f32 scale = platform_display_scale_get();
    string_ncopy(system->title, config->title ? config->title : "", sizeof(system->title) - 1);
    const PLATFORM_WINDOW_CONFIG platform_config = {
        .title = system->title, .width = units_from(config->size.x, scale), .height = units_from(config->size.y, scale),
        .min_width = units_from(config->min_size.x, scale), .min_height = units_from(config->min_size.y, scale),
        .has_position = config->has_position, .x = (i32)config->position.x, .y = (i32)config->position.y,
        .owner = owner_unpack(config->owner)};
    if (platform_window_open(&platform_config, &system->window) != PLATFORM_ERROR_SUCCESS) {
        api_free(system);
        return false;
    }
    system->width = config->size.x;
    system->height = config->size.y;
    system->scale = scale;
    window->system = system;
    return true;
}

static void window_close(UI_HOST_WINDOW* window) {
    UI_SYSTEM_WINDOW* system = window->system;
    if (state_ptr && state_ptr->mouse_window == system) state_ptr->mouse_window = 0;
    platform_window_close(system->window);
    input_release(&system->input);
    api_free(system);
    window->system = 0;
}

static void window_begin(UI_HOST_WINDOW* window, const UI_HOST_WINDOW_CONFIG* config, UI_FRAME_INPUT* input, UI_HOST_WINDOW_INFO* out_info) {
    UI_SYSTEM_WINDOW* system = window->system;
    system->state_before = input_state_get_current();
    PLATFORM_WINDOW_INFO info;
    if (platform_window_info_get(system->window, &info)) {
        if (info.width && info.height) {
            system->width = (f32)info.width;
            system->height = (f32)info.height;
        }
        system->scale = info.scale;
        input_state_set_current(platform_window_input_get(system->window));
        char title[sizeof(system->title)] = {0};
        string_ncopy(title, config->title ? config->title : "", sizeof(title) - 1);
        if (!strings_equal(title, system->title)) {
            ycopy_memory(system->title, title, sizeof(title));
            platform_window_title_set(system->window, title);
        }
        if (config->is_placed_again) {
            platform_window_size_set(system->window, units_from(config->size.x, info.scale), units_from(config->size.y, info.scale));
            if (config->has_position) platform_window_position_set(system->window, (i32)config->position.x, (i32)config->position.y);
        }
        shown_events_drop(&system->input);
        input_fill(&system->input, state_ptr->mouse_window == system, system->shown_pointers, input);
    } else {
        system->close_requested = true;  // the system closed it by itself
    }
    input->width = system->width;
    input->height = system->height;
    input->scale = system->scale;
    *out_info = (UI_HOST_WINDOW_INFO){.width = system->width, .height = system->height, .scale = system->scale, .position_known = info.position_known,
                                      .position = {{{(f32)info.x, (f32)info.y}}}, .needs_title_bar = info.needs_title_bar, .is_maximized = info.is_maximized,
                                      .close_requested = system->close_requested};
    system->close_requested = false;
}

static void window_end(UI_HOST_WINDOW* window) {
    UI_SYSTEM_WINDOW* system = window->system;
    if (platform_window_is_open(system->window)) {
        shown_events_drop(&system->input);
        text_input_apply(&system->input);
        input_keymaps_suspend(ui_host_window_wants_keyboard(window));
    }
    system->input.has_text_input = false;
    input_state_set_current(system->state_before);
}

static void window_move_begin(UI_HOST_WINDOW* window) {
    platform_window_move_begin(((UI_SYSTEM_WINDOW*)window->system)->window);
}

static void window_resize_begin(UI_HOST_WINDOW* window, u32 edges) {
    u32 platform_edges = 0;
    if (edges & UI_WINDOW_EDGE_LEFT) platform_edges |= PLATFORM_WINDOW_EDGE_LEFT;
    if (edges & UI_WINDOW_EDGE_RIGHT) platform_edges |= PLATFORM_WINDOW_EDGE_RIGHT;
    if (edges & UI_WINDOW_EDGE_TOP) platform_edges |= PLATFORM_WINDOW_EDGE_TOP;
    if (edges & UI_WINDOW_EDGE_BOTTOM) platform_edges |= PLATFORM_WINDOW_EDGE_BOTTOM;
    platform_window_resize_begin(((UI_SYSTEM_WINDOW*)window->system)->window, platform_edges);
}

static b8 window_drag_begin(const UI_HOST_DRAG_PICTURE* picture, const UI_HOST_DRAG_CONTENT* content) {
    const PLATFORM_DRAG_PICTURE platform_picture = {picture->width, picture->height, picture->pixels, (i32)picture->offset.x, (i32)picture->offset.y};
    if (!content) return platform_window_drag_begin(&platform_picture);
    return platform_drag_out_begin(&(PLATFORM_DRAG_CONTENT){content->files, content->file_count, content->text, content->is_for_own_windows}, &platform_picture);
}

static const UI_HOST_DRAG* window_drag_get(void) {
    return state_ptr && state_ptr->has_drag ? &state_ptr->drag : 0;
}

static const UI_HOST_WINDOW_BACKEND window_backend = {
    .open = window_open, .close = window_close, .begin = window_begin, .end = window_end, .cursor_apply = api_cursor_set,
    .move_begin = window_move_begin, .resize_begin = window_resize_begin, .drag_begin = window_drag_begin, .drag_get = window_drag_get,
};

static void drag_update(UI_HOST_SYSTEM_STATE* state) {
    const PLATFORM_WINDOW_DRAG drag = platform_window_drag_get();
    state->has_drag = drag.state != PLATFORM_DRAG_NONE;
    if (!state->has_drag) return;
    const UI_HOST_WINDOW* window = window_from(state, drag.window);
    state->drag = (UI_HOST_DRAG){
        .state = drag.state == PLATFORM_DRAG_DROPPED ? UI_HOST_DRAG_DROPPED : drag.state == PLATFORM_DRAG_CANCELLED ? UI_HOST_DRAG_CANCELLED : UI_HOST_DRAG_ACTIVE,
        .window = window ? window->key : platform_window_equal(drag.window, platform_window_main_get()) ? UI_HOST_WINDOW_MAIN : UI_HOST_WINDOW_OUTSIDE,
        .position = {{{drag.x, drag.y}}},
        .desktop_known = drag.desktop_known,
        .desktop_position = {{{(f32)drag.desktop_x, (f32)drag.desktop_y}}},
        .is_out = drag.is_out,
        .is_copied = drag.is_copied,
    };
}

// Pictures that the renderer draws into look different without the drawing changing.
static b8 has_live_picture(const UI_DRAW_DATA* data) {
    for (u32 i = 0; i < data->command_count; ++i) {
        const TEXTURE_MAP* map = ui_texture_map_get(data->commands[i].texture);
        if (map && map->texture && (map->texture->flags & TEXTURE_FLAG_IS_WRITEABLE)) return true;
    }
    return false;
}

void ui_host_system_windows_add(struct RENDER_PACKET* packet) {
    UI_HOST_SYSTEM_STATE* state = state_ptr;
    if (!state || !state->host.window_count) return;
    // After those of the program itself.
    u32 count = 0;
    for (; count < packet->window_count && count < UI_HOST_MAX_WINDOWS; ++count) state->packets[count] = packet->windows[count];
    for (u32 i = 0; i < state->host.window_count; ++i) {
        UI_HOST_WINDOW* window = state->host.windows[i];
        const UI_SYSTEM_WINDOW* system = window->system;
        if (!platform_window_is_open(system->window)) continue;
        state->layers[i] = (UI_DRAW_LAYERS){.layers = {&window->drawing.data}, .count = window->drawing.data.command_count ? 1 : 0};
        state->packets[count++] = (RENDER_WINDOW_PACKET){.window = system->window, .ui_layers = &state->layers[i], .clear_color = {{{0.0f, 0.0f, 0.0f, 1.0f}}},
                                                         .is_changed = window->is_changed || has_live_picture(&window->drawing.data)};
        ui_host_window_drawn(window);  // the renderer remembers it until it has drawn it
    }
    packet->windows = state->packets;
    packet->window_count = count;
}

b8 ui_host_system_windows_need_frame(void) {
    return state_ptr && ui_host_windows_need_frame(platform_get_absolute_time());
}
//END Other windows

b8 ui_host_system_update(void* memory, const struct FRAME_DATA* p_frame_data) {
    UI_HOST_SYSTEM_STATE* state = memory;
    if (!state) return false;
    if (!state->host.plugin_count && !state->host.panel_count) return true;
    shown_events_drop(&state->input);

    UI_POINTER pointers[UI_POINTERS_MAX];
    UI_FRAME_INPUT input = {0};
    input.delta_time = p_frame_data ? p_frame_data->delta_time : 0.0f;
    // Also while the game has the gamepads, so that a button it was held for doesn't do something in a UI that opens.
    UI_FRAME_EVENT nav_events[UI_GAMEPAD_MAX_EVENTS];
    const u32 nav_count = ui_gamepad_update(&state->gamepad, input.delta_time, nav_events, &input.nav_scroll);
    for (u32 i = 0; i < nav_count && ui_host_wants_gamepad(); ++i) {
        UI_FRAME_EVENT* event = event_push(&state->input, UI_FRAME_EVENT_NAV);
        if (!event) break;
        event->nav = nav_events[i].nav;
        event->repeat = nav_events[i].repeat;
    }
    PLATFORM_ACCESS_ACTION action;
    while (platform_access_action_next(&action)) {
        UI_FRAME_EVENT* event = event_push(&state->input, UI_FRAME_EVENT_ACCESS);
        if (!event) break;
        event->access = action.action;
        event->access_id = action.id;
        event->access_value = action.value;
    }
    input_fill(&state->input, state->mouse_window == 0, pointers, &input);
    input.width = state->width;
    input.height = state->height;
    // In XR it is drawn into the eyes' pictures, not on the screen.
    b8 on_screen = !input_xr_active();
    input.scale = on_screen ? platform_display_scale_get() : 1.0f;
    if (on_screen) platform_safe_area_get(&input.safe_left, &input.safe_top, &input.safe_right, &input.safe_bottom);
    input.keyboard_inset = (f32)platform_keyboard_inset_get();
    ui_host_set_current(&state->host);
    rays_collect(state, input.delta_time);
    drag_update(state);
    ui_host_frame_begin(&input);
    return true;
}

void ui_host_system_end_frame(b8 is_shown) {
    if (!state_ptr || !state_ptr->host.in_frame) return;
    WINDOW_INPUT* input = &state_ptr->input;
    ui_host_set_current(&state_ptr->host);
    platform_access_begin(state_ptr->title, state_ptr->width, state_ptr->height, input_has_focus());
    ui_host_frame_end(platform_get_absolute_time());
    platform_access_end();
    shown_events_drop(input);
    // The Quest closes its keyboard again when the trigger that opened it is let go, so that comes first.
    b8 trigger_down = false;
    for (u32 hand = 0; hand < XR_HAND_COUNT && input_xr_active(); ++hand) trigger_down |= state_ptr->xr_rays[hand].is_down;
    if (!trigger_down || !input->has_text_input) text_input_apply(input);
    // Here and not at the start: panels ask while they are built, before this function.
    input->has_text_input = false;
    // Typing into a focused text input doesn't trigger game keybinds.
    input_keymaps_suspend(ui_host_wants_keyboard());
    // Presses and the wheel over the UI don't trigger game actions.
    input_pointer_suspend(ui_host_wants_pointer());
    // The buttons that move around in a UI don't, either.
    input_gamepads_suspend(ui_host_wants_gamepad());

    // Something done in another window can change this one.
    if (!state_ptr->host.window_count && is_shown) return;
    const UI_DRAW_LAYERS* layers = ui_host_draw_layers_get();
    u64 hash = 0;
    for (u32 i = 0; layers && i < layers->count; ++i) hash = hash * 31 + ui_drawing_hash(layers->layers[i]);
    if (is_shown) state_ptr->shown_hash = hash;
    else if (hash != state_ptr->shown_hash) engine_request_redraw();
}

void ui_host_system_on_resized(u16 width, u16 height) {
    if (state_ptr) size_set(state_ptr, width, height);
}

b8 ui_host_system_needs_frame(void) {
    return state_ptr && (ui_host_needs_frame(platform_get_absolute_time()) || platform_access_needs_frame());
}
//END System
