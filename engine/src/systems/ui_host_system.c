#include "ui_host_system.h"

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
#include "renderer/renderer_frontend.h"
#include "renderer/views/render_view_ui.h"
#include "renderer/views/render_view_ui_panels.h"
#include "systems/resource_system.h"
#include "ui/ui_gamepad.h"
#include "ui/ui_world_panel.h"

#include <stdint.h>

#define PASTE_CAPACITY (64 * 1024)
#define POINTER_ID_MOUSE 0
#define POINTER_ID_TOUCH_FIRST 1  // + the touch's own ID
#define POINTER_ID_XR_FIRST 0xFFFFFF00u  // + the hand
#define XR_SCROLL_SPEED 12.0f  // wheel steps per second with the thumbstick held all the way
#define XR_STICK_DEAD_ZONE 0.25f

// A finger, from landing until the frame that shows it lifted.
typedef struct UI_HOST_TOUCH {
    u32 id;
    Vector2 position;
    b8 is_down;  // on the screen now
    b8 shown;    // some frame has shown it down
} UI_HOST_TOUCH;

typedef struct UI_HOST_SYSTEM_STATE {
    UI_HOST host;
    f32 width, height, scale;
    Vector2 wheel;  // steps since the last frame, right and up positive
    b8 buttons_latched[BUTTON_MAX_BUTTONS];  // pressed since the last frame, so a press and release inside one frame still clicks
    b8 cancelled;
    UI_HOST_TOUCH touches[INPUT_MAX_TOUCHES];
    u32 touch_count;
    UI_FRAME_EVENT events[UI_HOST_MAX_EVENTS];
    u32 event_count;
    u32 shown_event_count, shown_paste_length;  // in the current frame, whose UIs still read them
    char* paste;  // [PASTE_CAPACITY], made by the first paste
    u32 paste_length;
    UI_TEXT_INPUT_REQUEST text_input;  // of this frame
    b8 has_text_input, text_input_cancelled;
    b8 xr_trigger_down[XR_HAND_COUNT];
    UI_GAMEPAD gamepad;
    const char* title;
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

static void api_text_input_set(const UI_TEXT_INPUT_REQUEST* request) {
    if (!state_ptr || !request) return;
    state_ptr->text_input = *request;
    const UI_WORLD_PANEL* panel = state_ptr->host.building_panel;
    if (panel) state_ptr->text_input.caret = panel_rect_to_screen(state_ptr, panel, request->caret);
    state_ptr->has_text_input = true;
}

static void api_text_input_cancel(void) {
    if (state_ptr) state_ptr->text_input_cancelled = true;
}

// Panels in the world aren't read, and in XR there is no window.
static b8 api_accessibility_wanted(void) {
    return state_ptr && !state_ptr->host.building_panel && platform_access_is_active();
}

static void api_accessibility_set(const UI_ACCESS_NODE* nodes, u32 count) {
    if (api_accessibility_wanted()) platform_access_add(nodes, count, state_ptr->host.access_salt);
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

static UI_FRAME_EVENT* event_push(UI_HOST_SYSTEM_STATE* state, E_UI_FRAME_EVENT_TYPE type) {
    if (state->event_count >= UI_HOST_MAX_EVENTS) return 0;
    UI_FRAME_EVENT* event = &state->events[state->event_count++];
    *event = (UI_FRAME_EVENT){.type = type, .modifiers = modifiers_get()};
    return event;
}

static UI_HOST_TOUCH* touch_find(UI_HOST_SYSTEM_STATE* state, u32 id) {
    for (u32 i = 0; i < state->touch_count; ++i) {
        if (state->touches[i].id == id) return &state->touches[i];
    }
    return 0;
}

static void size_set(UI_HOST_SYSTEM_STATE* state, u16 width, u16 height) {
    state->width = (f32)width;
    state->height = (f32)height;
}

static const u16 listened_events[] = {
    EVENT_CODE_MOUSE_WHEEL, EVENT_CODE_RESIZED, EVENT_CODE_BUTTON_PRESSED, EVENT_CODE_INPUT_CANCELLED,
    EVENT_CODE_TOUCH_PRESSED, EVENT_CODE_KEY_PRESSED, EVENT_CODE_KEY_REPEATED, EVENT_CODE_KEY_RELEASED,
    EVENT_CODE_KEY_CHAR, EVENT_CODE_CLIPBOARD_TEXT};

static b8 on_event(u16 code, void* sender, void* listener, EVENT_CONTEXT context) {
    (void)sender;
    UI_HOST_SYSTEM_STATE* state = listener;
    if (code == EVENT_CODE_RESIZED) {
        size_set(state, context.data.u16[0], context.data.u16[1]);
        return false;
    }
    if (!state->host.plugin_count && !state->host.panel_count) return false;
    UI_FRAME_EVENT* event;
    switch (code) {
        case EVENT_CODE_MOUSE_WHEEL:
            state->wheel.x += context.data.f32[1];
            state->wheel.y += context.data.f32[2];
            break;
        case EVENT_CODE_BUTTON_PRESSED:
            if (context.data.u16[0] < BUTTON_MAX_BUTTONS) state->buttons_latched[context.data.u16[0]] = true;
            break;
        case EVENT_CODE_INPUT_CANCELLED:
            yzero_memory(state->buttons_latched, sizeof(state->buttons_latched));
            state->cancelled = true;
            break;
        case EVENT_CODE_TOUCH_PRESSED: {
            UI_HOST_TOUCH* touch = touch_find(state, context.data.u32[1]);
            // One already here with this ID has lifted, and not all frames of it were shown: leave it to finish.
            if (!touch && state->touch_count < INPUT_MAX_TOUCHES) {
                state->touches[state->touch_count++] = (UI_HOST_TOUCH){
                    .id = context.data.u32[1], .position = (Vector2){{{(f32)context.data.i16[0], (f32)context.data.i16[1]}}}};
            }
        } break;
        case EVENT_CODE_KEY_PRESSED:
        case EVENT_CODE_KEY_REPEATED:
        case EVENT_CODE_KEY_RELEASED:
            event = event_push(state, code == EVENT_CODE_KEY_RELEASED ? UI_FRAME_EVENT_KEY_UP : UI_FRAME_EVENT_KEY_DOWN);
            if (event) {
                event->key = context.data.u16[0];
                event->repeat = code == EVENT_CODE_KEY_REPEATED;
            }
            break;
        case EVENT_CODE_KEY_CHAR:
            event = event_push(state, UI_FRAME_EVENT_CHAR);
            if (event) event->codepoint = context.data.u32[0];
            break;
        case EVENT_CODE_CLIPBOARD_TEXT: {
            const char* text = (const char*)(uintptr_t)context.data.u64[0];
            u32 length = context.data.u32[2];
            if (!ui_host_wants_keyboard() || !text || !length) break;
            if (!state->paste) state->paste = api_allocate(PASTE_CAPACITY);
            if (!state->paste || state->paste_length + length > PASTE_CAPACITY) {
                PRINT_WARNING("UI: pasted text dropped, it is longer than %u bytes.", PASTE_CAPACITY);
                break;
            }
            event = event_push(state, UI_FRAME_EVENT_PASTE);
            if (!event) break;
            event->text = state->paste + state->paste_length;
            event->text_length = length;
            ycopy_memory(state->paste + state->paste_length, text, length);
            state->paste_length += length;
        } break;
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

// The XR controllers' rays.
static void rays_collect(UI_HOST_SYSTEM_STATE* state, f32 delta_time) {
    UI_HOST_RAY rays[XR_HAND_COUNT] = {0};
    u32 count = 0;
    Matrice4 view, projection;
    if (state->host.panel_count && input_xr_active() && renderer_camera_matrices_get(&view, &projection)) {
        Matrice4 to_world = Matrice4_inverse(view);  // the tracking space's origin is at the camera
        for (u32 hand = 0; hand < XR_HAND_COUNT; ++hand) {
            INPUT_XR_CONTROLLER controller;
            input_get_xr_controller((E_XR_HAND)hand, &controller);
            if (!controller.aim_active) {
                state->xr_trigger_down[hand] = false;
                continue;
            }
            // Pressed further than released, so that it doesn't flicker in between.
            state->xr_trigger_down[hand] = controller.trigger > (state->xr_trigger_down[hand] ? 0.35f : 0.6f);
            Vector3 forward = rotated(controller.aim_orientation, (Vector3){{{0.0f, 0.0f, -1.0f}}});
            Vector4 origin = Vector4_multiply_Matrice4((Vector4){{{controller.aim_position.x, controller.aim_position.y, controller.aim_position.z, 1.0f}}}, to_world);
            Vector4 direction = Vector4_multiply_Matrice4((Vector4){{{forward.x, forward.y, forward.z, 0.0f}}}, to_world);
            UI_HOST_RAY* ray = &rays[count++];
            ray->ray.origin = (Vector3){{{origin.x, origin.y, origin.z}}};
            ray->ray.direction = Vector3_normalized((Vector3){{{direction.x, direction.y, direction.z}}});
            ray->pointer.id = POINTER_ID_XR_FIRST + hand;
            ray->pointer.type = UI_POINTER_TYPE_RAY;
            ray->pointer.buttons = state->xr_trigger_down[hand] ? UI_POINTER_BUTTON_LEFT : 0;
            // Like a wheel: pushing the stick right moves the content left.
            ray->pointer.scroll = (Vector2){{{-stick_scroll(controller.thumbstick.x) * XR_SCROLL_SPEED * delta_time,
                                              stick_scroll(controller.thumbstick.y) * XR_SCROLL_SPEED * delta_time}}};
        }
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
    };
    if (!ui_host_create(&api, &state->host)) return false;
    state->host.ray_from_point = ray_from_point;
    state->host.panel_picture_destroy = render_view_ui_panel_picture_destroy;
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
    api_free(state->paste);
    state_ptr = 0;
}

// Fills in the frame's pointers and returns how many.
static u32 pointers_collect(UI_HOST_SYSTEM_STATE* state, UI_POINTER* out_pointers) {
    u32 count = 0;
    for (u32 i = 0; i < state->touch_count; ++i) state->touches[i].is_down = false;
    INPUT_TOUCH current;
    for (u32 i = 0; i < input_get_touch_count() && input_get_touch(i, &current); ++i) {
        UI_HOST_TOUCH* touch = touch_find(state, current.id);
        if (!touch) {
            if (state->touch_count >= INPUT_MAX_TOUCHES) break;
            touch = &state->touches[state->touch_count++];
            *touch = (UI_HOST_TOUCH){.id = current.id};
        }
        touch->position = (Vector2){{{(f32)current.x, (f32)current.y}}};
        touch->is_down = true;
    }
    u32 kept = 0;
    for (u32 i = 0; i < state->touch_count; ++i) {
        UI_HOST_TOUCH touch = state->touches[i];
        // One that landed and lifted since the last frame shows its press now and its release next frame.
        b8 down = touch.is_down || !touch.shown;
        out_pointers[count++] = (UI_POINTER){
            .id = POINTER_ID_TOUCH_FIRST + touch.id, .type = UI_POINTER_TYPE_TOUCH, .position = touch.position, .buttons = down ? UI_POINTER_BUTTON_LEFT : 0};
        touch.shown = true;
        if (down) state->touches[kept++] = touch;
    }
    state->touch_count = kept;

#ifndef YPLATFORM_ANDROID
    // Some platforms move the mouse along with a finger. A locked mouse steers the game, and has no position.
    if (count == 0 && !input_mouse_locked()) {
        i32 x, y;
        input_get_mouse_position(&x, &y);
        UI_POINTER mouse = {.id = POINTER_ID_MOUSE, .type = UI_POINTER_TYPE_MOUSE, .position = (Vector2){{{(f32)x, (f32)y}}}};
        mouse.scroll = (Vector2){{{-state->wheel.x, state->wheel.y}}};  // scrolling right moves the content left
        // A press that was already released is held for one frame; the release is seen in the next.
        if (input_is_button_pressed(BUTTON_LEFT) || state->buttons_latched[BUTTON_LEFT]) mouse.buttons |= UI_POINTER_BUTTON_LEFT;
        if (input_is_button_pressed(BUTTON_RIGHT) || state->buttons_latched[BUTTON_RIGHT]) mouse.buttons |= UI_POINTER_BUTTON_RIGHT;
        if (input_is_button_pressed(BUTTON_MIDDLE) || state->buttons_latched[BUTTON_MIDDLE]) mouse.buttons |= UI_POINTER_BUTTON_MIDDLE;
        out_pointers[count++] = mouse;
    }
#endif
    return count;
}

// Drops the events that the last frame showed, and keeps those that came in since it began.
static void shown_events_drop(UI_HOST_SYSTEM_STATE* state) {
    if (!state->shown_event_count) return;
    u32 kept = 0;
    for (u32 i = state->shown_event_count; i < state->event_count; ++i) {
        UI_FRAME_EVENT event = state->events[i];
        if (event.type == UI_FRAME_EVENT_PASTE) event.text -= state->shown_paste_length;
        state->events[kept++] = event;
    }
    state->event_count = kept;
    state->paste_length -= state->shown_paste_length;
    for (u32 i = 0; i < state->paste_length; ++i) state->paste[i] = state->paste[state->shown_paste_length + i];
    state->shown_event_count = state->shown_paste_length = 0;
}

b8 ui_host_system_update(void* memory, const struct FRAME_DATA* p_frame_data) {
    UI_HOST_SYSTEM_STATE* state = memory;
    if (!state) return false;
    if (!state->host.plugin_count && !state->host.panel_count) return true;
    shown_events_drop(state);

    UI_POINTER pointers[INPUT_MAX_TOUCHES + 1];
    UI_FRAME_INPUT input = {0};
    input.delta_time = p_frame_data ? p_frame_data->delta_time : 0.0f;
    // Also while the game has the gamepads, so that a button it was held for doesn't do something in a UI that opens.
    UI_FRAME_EVENT nav_events[UI_GAMEPAD_MAX_EVENTS];
    const u32 nav_count = ui_gamepad_update(&state->gamepad, input.delta_time, nav_events, &input.nav_scroll);
    for (u32 i = 0; i < nav_count && ui_host_wants_gamepad(); ++i) {
        UI_FRAME_EVENT* event = event_push(state, UI_FRAME_EVENT_NAV);
        if (!event) break;
        event->nav = nav_events[i].nav;
        event->repeat = nav_events[i].repeat;
    }
    PLATFORM_ACCESS_ACTION action;
    while (platform_access_action_next(&action)) {
        UI_FRAME_EVENT* event = event_push(state, UI_FRAME_EVENT_ACCESS);
        if (!event) break;
        event->access = action.action;
        event->access_id = action.id;
        event->access_value = action.value;
    }
    input.pointers = pointers;
    input.pointer_count = pointers_collect(state, pointers);
    input.events = state->events;
    input.event_count = state->event_count;
    input.pointers_cancelled = state->cancelled;
    input.width = state->width;
    input.height = state->height;
    // In XR it is drawn into the eyes' pictures, not on the screen.
    b8 on_screen = !input_xr_active();
    input.scale = on_screen ? platform_display_scale_get() : 1.0f;
    if (on_screen) platform_safe_area_get(&input.safe_left, &input.safe_top, &input.safe_right, &input.safe_bottom);
    input.keyboard_inset = (f32)platform_keyboard_inset_get();
    u32 selection_start;
    if (!input_get_composition(&input.composition, &input.composition_length, &selection_start, &input.composition_cursor)) {
        input.composition_length = input.composition_cursor = 0;
    }
    ui_host_set_current(&state->host);
    rays_collect(state, input.delta_time);
    state->shown_event_count = state->event_count;
    state->shown_paste_length = state->paste_length;
    ui_host_frame_begin(&input);

    state->wheel = (Vector2){0};
    state->cancelled = false;
    yzero_memory(state->buttons_latched, sizeof(state->buttons_latched));
    return true;
}

void ui_host_system_end_frame(void) {
    if (!state_ptr || !state_ptr->host.in_frame) return;
    ui_host_set_current(&state_ptr->host);
    platform_access_begin(state_ptr->title, state_ptr->width, state_ptr->height, input_has_focus());
    ui_host_frame_end(platform_get_absolute_time());
    platform_access_end();
    shown_events_drop(state_ptr);
    const UI_TEXT_INPUT_REQUEST* request = &state_ptr->text_input;
    PLATFORM_TEXT_INPUT text_input = {
        .caret_x = request->caret.x, .caret_y = request->caret.y, .caret_width = request->caret.w, .caret_height = request->caret.h,
        .type = request->is_number ? PLATFORM_TEXT_INPUT_TYPE_NUMBER : PLATFORM_TEXT_INPUT_TYPE_TEXT, .is_multiline = request->is_multiline};
    // The Quest closes its keyboard again when the trigger that opened it is let go, so that comes first.
    b8 trigger_down = false;
    for (u32 hand = 0; hand < XR_HAND_COUNT && input_xr_active(); ++hand) trigger_down |= state_ptr->xr_trigger_down[hand];
    if (!trigger_down || !state_ptr->has_text_input) {
        platform_text_input_set(state_ptr->has_text_input ? &text_input : 0);
        if (state_ptr->text_input_cancelled) platform_text_input_cancel();
        state_ptr->text_input_cancelled = false;
    }
    // Here and not at the start: panels ask while they are built, before this function.
    state_ptr->has_text_input = false;
    // Typing into a focused text input doesn't trigger game keybinds.
    input_keymaps_suspend(ui_host_wants_keyboard());
    // Presses and the wheel over the UI don't trigger game actions.
    input_pointer_suspend(ui_host_wants_pointer());
    // The buttons that move around in a UI don't, either.
    input_gamepads_suspend(ui_host_wants_gamepad());
}

void ui_host_system_on_resized(u16 width, u16 height) {
    if (state_ptr) size_set(state_ptr, width, height);
}

b8 ui_host_system_needs_frame(void) {
    return state_ptr && (ui_host_needs_frame(platform_get_absolute_time()) || platform_access_needs_frame());
}
//END System
