#include "render_view_ui_windows.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "math/ymath.h"
#include "platform/platform_window.h"
#include "renderer/render_ui_draw.h"
#include "renderer/renderer_frontend.h"
#include "ui/ui_host.h"

#define MISSES_MAX 120  // frames in a row without an image, then only the next change is tried again

typedef struct WINDOW_STATE {
    u32 generation;  // of the window's handle
    u32 width, height;
    b8 is_marked;  // its picture is outdated
    u32 misses;
    u32 lost_count;  // platform_window_lost_count when it was marked last
} WINDOW_STATE;

static struct {
    b8 created, failed;  // made for the first window
    RENDERPASS pass;
    UI_DRAWER drawer;
    WINDOW_STATE windows[PLATFORM_WINDOWS_MAX];
} state;

//START Life
static b8 resources_create(void) {
    if (state.created || state.failed) return state.created;
    RENDER_TARGET_ATTACHMENT_CONFIG attachment = {0};
    attachment.type = RENDER_TARGET_ATTACHMENT_TYPE_COLOR;
    attachment.source = RENDER_TARGET_ATTACHMENT_SOURCE_DEFAULT;
    attachment.load_operation = RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_DONT_CARE;
    attachment.store_operation = RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE;
    attachment.present_after = true;
    RENDERPASS_CONFIG pass = {0};
    pass.name = "renderpass.builtin.ui_window";
    pass.depth = 1.0f;
    pass.clear_flags = RENDERPASS_CLEAR_COLOR_BUFFER_FLAG;
    pass.render_target_count = 1;
    pass.target.attachment_count = 1;
    pass.target.attachments = &attachment;
    state.created = renderer_renderpass_create(&pass, &state.pass);
    state.failed = !state.created;
    if (state.failed) {
        PRINT_ERROR("Nothing can be drawn into other windows.");
        return false;
    }
    ui_drawer_create(&(UI_DRAWER_CONFIG){.pass = &state.pass, .shader_name_suffix = ".window", .max_quads = 16384,
                                         .max_mesh_vertices = 128 * 1024, .max_mesh_indices = 384 * 1024}, &state.drawer);
    return true;
}

void render_view_ui_windows_create(void) {
    yzero_memory(&state, sizeof(state));
}

void render_view_ui_windows_destroy(void) {
    if (state.created) {
        ui_drawer_destroy(&state.drawer);
        renderer_renderpass_destroy(&state.pass);
    }
    yzero_memory(&state, sizeof(state));
}

void render_view_ui_windows_texture_forget(const struct TEXTURE_MAP* map) {
    if (state.created) ui_drawer_texture_forget(&state.drawer, map);
}
//END Life

//START Frame
static b8 is_ready(u32 index) {
    WINDOW_STATE* window = &state.windows[index];
    const u32 lost_count = platform_window_lost_count(index);
    if (window->generation && window->lost_count != lost_count) {
        window->lost_count = lost_count;
        window->is_marked = true;
    }
    return window->is_marked && window->misses < MISSES_MAX && platform_window_can_draw((PLATFORM_WINDOW){index, window->generation});
}

b8 render_view_ui_windows_waiting(void) {
    for (u32 i = 1; i < PLATFORM_WINDOWS_MAX && !state.failed; ++i) {
        if (is_ready(i)) return true;
    }
    return false;
}

b8 render_view_ui_windows_prepare(const RENDER_PACKET* packet) {
    b8 is_wanted = false;
    for (u32 i = 0; i < packet->window_count; ++i) {
        const RENDER_WINDOW_PACKET* window = &packet->windows[i];
        u32 width, height;
        if (window->window.index == 0 || !platform_window_size_get(window->window, &width, &height)) continue;
        WINDOW_STATE* known = &state.windows[window->window.index];
        if (known->generation != window->window.generation) {
            *known = (WINDOW_STATE){.generation = window->window.generation, .is_marked = true};
        }
        if (window->is_changed || known->width != width || known->height != height) {
            known->is_marked = true;
            known->misses = 0;
        }
        known->width = width;
        known->height = height;
        if (!is_ready(window->window.index) || !resources_create()) continue;
        is_wanted = true;
        for (u32 l = 0; window->ui_layers && l < window->ui_layers->count; ++l) {
            ui_drawer_prepare(&state.drawer, window->ui_layers->layers[l]->format);
        }
    }
    return is_wanted;
}

// More changed than fits into the buffers: then it is another window's turn. One that never fits is cut off.
static b8 has_room(const UI_DRAW_LAYERS* layers) {
    if (!layers || (!state.drawer.used_vertices[0] && !state.drawer.used_vertices[1])) return true;
    UI_DRAW_DATA sums[2] = {{.format = UI_VERTEX_FORMAT_BOX}, {.format = UI_VERTEX_FORMAT_MESH}};
    for (u32 i = 0; i < layers->count; ++i) {
        UI_DRAW_DATA* sum = &sums[layers->layers[i]->format == UI_VERTEX_FORMAT_MESH];
        sum->vertex_count += layers->layers[i]->vertex_count;
        sum->index_count += layers->layers[i]->index_count;
        sum->indices = layers->layers[i]->indices;
    }
    return ui_drawer_has_room(&state.drawer, &sums[0]) && ui_drawer_has_room(&state.drawer, &sums[1]);
}

static void window_draw(const RENDER_WINDOW_PACKET* window, u64 frame_number) {
    WINDOW_STATE* known = &state.windows[window->window.index];
    RENDER_TARGET* target = renderer_window_begin(window->window, known->width, known->height, &state.pass);
    if (!target) {
        known->misses++;
        return;
    }
    // Its own size: while a window is being resized, that can be another one.
    const f32 width = (f32)target->attachments[0].texture->width, height = (f32)target->attachments[0].texture->height;
    state.pass.render_area = (Vector4){{{0.0f, 0.0f, width, height}}};
    state.pass.clear_color = window->clear_color;
    if (!renderer_renderpass_begin(&state.pass, target)) return;
    known->is_marked = false;
    known->misses = 0;
    renderer_viewport_set((Vector4){{{0.0f, height, width, -height}}});
    renderer_scissor_set((Vector4){{{0.0f, 0.0f, width, height}}});
    ui_drawer_pass_begin(&state.drawer);
    // The projection is the same for windows of all sizes, because shaders have one per frame.
    Matrice4 projection = Matrice4_orthographic(0.0f, 1.0f, 1.0f, 0.0f, -100.0f, 100.0f);
    Matrice4 view = Matrice4_identity();
    Matrice4 model = Matrice4_scale((Vector3){{{1.0f / width, 1.0f / height, 1.0f}}});
    for (u32 i = 0; window->ui_layers && i < window->ui_layers->count; ++i) {
        const UI_DRAW_DATA* layer = window->ui_layers->layers[i];
        if (!ui_drawer_draw(&state.drawer, layer, &projection, &view, &model, frame_number)) {
            PRINT_ERROR("UI layer %u of a window not drawn: %u vertices, %u indices.", i, layer->vertex_count, layer->index_count);
        }
    }
    renderer_renderpass_end(&state.pass);
    ui_drawer_pass_ended(&state.drawer);
}

void render_view_ui_windows_draw(const RENDER_PACKET* packet, u64 frame_number) {
    if (!state.created) return;
    b8 has_begun = false;
    for (u32 i = 0; i < packet->window_count; ++i) {
        // Another one goes first each time, so that all get their turn when there isn't room for all.
        const RENDER_WINDOW_PACKET* window = &packet->windows[(i + frame_number) % packet->window_count];
        if (window->window.index == 0 || !platform_window_is_open(window->window) || !is_ready(window->window.index)) continue;
        if (!has_begun) ui_drawer_frame_begin(&state.drawer, frame_number);
        has_begun = true;
        if (has_room(window->ui_layers)) window_draw(window, frame_number);
    }
}
//END Frame
