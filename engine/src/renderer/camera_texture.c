#include "camera_texture.h"

#include "core/engine.h"
#include "core/frame_data.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "memory/linear_allocator.h"
#include "platform/xr/platform_xr.h"
#include "renderer/camera.h"
#include "renderer/debug_lines.h"
#include "renderer/render_extract.h"
#include "renderer/render_scene.h"
#include "renderer/renderer_frontend.h"
#include "renderer/views/render_view_ui.h"
#include "systems/material_system.h"
#include "systems/light_system.h"
#include "systems/ui_host_system.h"

#define TEXTURE_ID_FIRST 0x78000000u  // the renderer's own textures have IDs that the texture system never reaches
// New images are only made for a size that stays this many frames.
#define SIZE_SETTLE_FRAMES 6

struct CAMERA_TEXTURE {
    CAMERA_TEXTURE* next;
    u32 id;
    struct RENDER_SCENE* scene;
    Camera* camera;
    b8 shows_debug_lines;
    b8 has_own_light;
    DIRECTIONAL_LIGHT_DATA light;
    u32 width, height;                // of the picture
    u32 wanted_width, wanted_height;  // of the place it is shown in
    u32 settle_frames;
    b8 is_shown;
    u64 drawn_content;
    b8 is_exact;
    //START Of the thread that draws. The main thread waits for it before it touches them.
    TEXTURE picture;
    TEXTURE_MAP map;
    RENDER_TARGET target;
    RENDER_TARGET_ATTACHMENT attachment;
    u32 generation;
    //END Of the thread that draws
#if defined(RENDER_EXTRACT_NO_THREADS)
    b8 has_picture, is_lost;
    u64 draw_count;
#else
    _Atomic b8 has_picture, is_lost;
    _Atomic u64 draw_count;
#endif
};

static CAMERA_TEXTURE* textures;
static u32 texture_count;
static u32 last_id = INVALID_ID;
static u32 next_id;
// Reused every frame.
static CAMERA_TEXTURE_TURN* turns;
static CAMERA_TEXTURE** turn_textures;
static u32 turn_capacity;

CAMERA_TEXTURE* camera_texture_create(const CAMERA_TEXTURE_CONFIG* config) {
    if (texture_count == turn_capacity) {
        const u32 capacity = turn_capacity ? turn_capacity * 2 : 8;
        if (turns) yfree(turns);
        if (turn_textures) yfree(turn_textures);
        turns = yallocate_aligned(sizeof(CAMERA_TEXTURE_TURN) * capacity, 8, MEMORY_TAG_ENGINE);
        turn_textures = yallocate_aligned(sizeof(CAMERA_TEXTURE*) * capacity, 8, MEMORY_TAG_ENGINE);
        turn_capacity = capacity;
    }
    CAMERA_TEXTURE* texture = yallocate_aligned(sizeof(CAMERA_TEXTURE), 16, MEMORY_TAG_ENGINE);
    if (!texture || !turns || !turn_textures) return 0;
    yzero_memory(texture, sizeof(CAMERA_TEXTURE));
    texture->id = next_id++ & 0xFFFFFFu;
    texture->scene = config->scene;
    texture->camera = config->camera;
    texture->shows_debug_lines = config->shows_debug_lines;
    texture->has_own_light = config->has_own_light;
    texture->light = (DIRECTIONAL_LIGHT_DATA){.color = config->light_color, .direction = config->light_direction};
    texture->wanted_width = config->width;
    texture->wanted_height = config->height;
    // In the order they were made.
    CAMERA_TEXTURE** end = &textures;
    while (*end) end = &(*end)->next;
    *end = texture;
    ++texture_count;
    return texture;
}

static void gpu_release(CAMERA_TEXTURE* texture) {
    renderer_render_thread_flush();
    texture->has_picture = false;
    texture->drawn_content = 0;
    if (texture->map.internal_data) {
        render_view_ui_texture_forget(&texture->map);
        renderer_texture_map_resources_release(&texture->map);
    }
    if (!texture->picture.internal_data) return;
    renderer_device_wait_idle();
    renderer_render_target_destroy(&texture->target, false);
    renderer_texture_destroy(&texture->picture);
}

void camera_texture_destroy(CAMERA_TEXTURE* texture) {
    if (!texture) return;
    gpu_release(texture);
    CAMERA_TEXTURE** link = &textures;
    while (*link && *link != texture) link = &(*link)->next;
    if (*link) *link = texture->next;
    yfree(texture);
    if (--texture_count == 0) {
        yfree(turns);
        yfree(turn_textures);
        turns = 0;
        turn_textures = 0;
        turn_capacity = 0;
    }
}

void camera_textures_gpu_release_all(void) {
    for (CAMERA_TEXTURE* texture = textures; texture; texture = texture->next) gpu_release(texture);
}

void camera_texture_view_set(CAMERA_TEXTURE* texture, struct RENDER_SCENE* scene, Camera* camera) {
    texture->scene = scene;
    texture->camera = camera;
}

void camera_texture_size_set(CAMERA_TEXTURE* texture, u32 width, u32 height) {
    if (texture->wanted_width == width && texture->wanted_height == height) return;
    texture->wanted_width = width;
    texture->wanted_height = height;
    texture->settle_frames = 0;
}

UI_TEXTURE camera_texture_ui_get(CAMERA_TEXTURE* texture) {
    texture->is_shown = true;
    if (texture->has_picture) return ui_texture_from_map(&texture->map);
    if (texture->scene && texture->camera && texture->wanted_width && texture->wanted_height) engine_request_redraw();
    return 0;
}

void camera_texture_redraw(CAMERA_TEXTURE* texture) {
    texture->drawn_content = 0;
    engine_request_redraw();
}

u64 camera_texture_draw_count_get(const CAMERA_TEXTURE* texture) {
    return texture->draw_count;
}

//START Whose turn it is
static u64 hash_add(u64 hash, const void* data, u64 size) {
    const u8* bytes = data;
    u64 word;
    for (; size >= 8; size -= 8, bytes += 8) {
        ycopy_memory(&word, bytes, 8);
        hash = (hash ^ word) * 0x9E3779B97F4A7C15ull;
        hash ^= hash >> 32;
    }
    if (!size) return hash;
    word = 0;
    ycopy_memory(&word, bytes, size);
    hash = (hash ^ word) * 0x9E3779B97F4A7C15ull;
    return hash ^ (hash >> 32);
}

// What is the same for all of them.
static u64 shared_content_get(void) {
    const u64 revisions[3] = {renderer_resources_revision_get(), renderer_graphics_settings_revision_get(), material_system_revision_get()};
    return hash_add(1, revisions, sizeof(revisions));
}

// Of all scenes together.
static u64 lights_content_get(u64 hash) {
    const DIRECTIONAL_LIGHT* sun = light_system_directional_light_get();
    if (sun) hash = hash_add(hash, &sun->data, sizeof(sun->data));
    static POINT_LIGHT_DATA lights[MAX_POINT_LIGHTS];
    const u32 light_count = light_system_point_lights_get(lights);
    hash = hash_add(hash, &light_count, sizeof(light_count));
    return hash_add(hash, lights, sizeof(POINT_LIGHT_DATA) * light_count);
}

static u64 lines_content_get(u64 hash) {
    u32 count = 0;
    const DEBUG_LINE_VERTEX* vertices = 0;
    debug_lines_raw_snapshot(&count, 0, &vertices);
    // The four vertices of a line are the same.
    for (u32 i = 0; i < count; ++i) hash = hash_add(hash, &vertices[i * 4], sizeof(DEBUG_LINE_VERTEX));
    return hash;
}

static f32 aspect_get(const CAMERA_TEXTURE* texture) {
    return (f32)texture->wanted_width / (f32)texture->wanted_height;
}

static u64 content_get(CAMERA_TEXTURE* texture, u64 shared, u64 lights, u64 lines) {
    const Matrice4 matrices[2] = {camera_view_get(texture->camera), camera_projection_get(texture->camera, aspect_get(texture))};
    const u64 values[4] = {texture->shows_debug_lines ? lines : 0, (u64)(uintptr_t)texture->scene, render_scene_picture_revision_get(texture->scene),
                           (u64)texture->width << 32 | texture->height};
    const u64 hash = hash_add(hash_add(texture->has_own_light ? shared : lights, matrices, sizeof(matrices)), values, sizeof(values));
    return hash ? hash : 1;
}

u32 camera_texture_turn_get(const CAMERA_TEXTURE_TURN* all, u32 count, u32 last, b8* out_is_waiting) {
    u32 chosen = INVALID_ID;
    *out_is_waiting = false;
    // First those that show something old, then those whose picture isn't exact yet.
    for (u32 is_exact_pass = 0; is_exact_pass < 2; ++is_exact_pass) {
        for (u32 n = 0; n < count; ++n) {
            const u32 i = last < count ? (last + 1 + n) % count : n;
            const CAMERA_TEXTURE_TURN* turn = &all[i];
            const b8 is_old = turn->content != turn->drawn_content;
            if (!turn->is_shown || (is_exact_pass ? is_old || turn->is_exact : !is_old)) continue;
            if (chosen == INVALID_ID) chosen = i;
            else *out_is_waiting = true;
        }
    }
    return chosen;
}

b8 camera_textures_packet_add(RENDER_PACKET* packet, FRAME_DATA* frame_data) {
    if (!textures || platform_xr_requested()) return true;
    const u64 shared = shared_content_get(), lights = lights_content_get(shared);
    const u64 lines = lines_content_get(1);
    u32 count = 0, last = INVALID_ID;
    b8 is_waiting = false;
    for (CAMERA_TEXTURE* texture = textures; texture; texture = texture->next) {
        const b8 is_shown = texture->is_shown && texture->scene && texture->camera && texture->wanted_width && texture->wanted_height;
        texture->is_shown = false;
        if (texture->is_lost) {
            texture->is_lost = false;
            texture->drawn_content = 0;
        }
        if (is_shown && (texture->width != texture->wanted_width || texture->height != texture->wanted_height)) {
            if (!texture->width || ++texture->settle_frames > SIZE_SETTLE_FRAMES) {
                texture->width = texture->wanted_width;
                texture->height = texture->wanted_height;
            } else {
                is_waiting = true;
            }
        }
        if (texture->id == last_id) last = count;
        turn_textures[count] = texture;
        turns[count++] = (CAMERA_TEXTURE_TURN){
            .is_shown = is_shown,
            .content = is_shown ? content_get(texture, shared, lights, lines) : 0,
            .drawn_content = texture->drawn_content,
            .is_exact = texture->is_exact};
    }
    b8 are_others_waiting;
    const u32 chosen = camera_texture_turn_get(turns, count, last, &are_others_waiting);
    if (is_waiting || are_others_waiting) engine_request_redraw();
    if (chosen == INVALID_ID) return true;

    CAMERA_TEXTURE* texture = turn_textures[chosen];
    // Culling and shadows remember the last frame, which was another camera's, or may be a little late while something moves.
    const RENDERER_GRAPHICS_SETTINGS settings = renderer_graphics_settings_get();
    const b8 can_be_late = settings.hiz_occlusion_enabled || settings.shadow_lag_enabled;
    const b8 is_exact = !can_be_late || last_id != texture->id || turns[chosen].content == turns[chosen].drawn_content;
    packet->camera = (RENDER_CAMERA_PACKET){
        .texture = texture,
        .width = texture->width,
        .height = texture->height,
        .shows_debug_lines = texture->shows_debug_lines,
        .has_own_light = texture->has_own_light,
        .light_color = texture->light.color,
        .light_direction = texture->light.direction,
        .view_count = 2,
        .views = linear_allocator_allocate(frame_data->frame_allocator, sizeof(RENDER_VIEW_PACKET) * 2)};
    if (!packet->camera.views ||
        !render_scene_camera_packets_build(texture->scene, texture->camera, aspect_get(texture), is_exact, frame_data, packet->camera.views)) {
        packet->camera = (RENDER_CAMERA_PACKET){0};
        return false;
    }
    texture->drawn_content = turns[chosen].content;
    texture->is_exact = is_exact;
    last_id = texture->id;
    // Nothing else may ask for a frame, but this picture isn't the last one.
    if (!is_exact) engine_request_redraw();
    return true;
}
//END Whose turn it is

//START On the thread that draws
TEXTURE* camera_texture_picture_prepare(CAMERA_TEXTURE* texture, u32 width, u32 height, RENDERPASS* pass, RENDER_TARGET** out_target) {
    TEXTURE* picture = &texture->picture;
    if (!picture->internal_data || picture->width != width || picture->height != height) {
        if (picture->internal_data) {
            renderer_render_target_destroy(&texture->target, false);
            renderer_texture_destroy(picture);
        }
        texture->generation = (texture->generation + 1) & 0x7F;  // WebGPU keeps 8 bits, and the highest values mean invalid
        *picture = (TEXTURE){
            .id = TEXTURE_ID_FIRST + texture->id,
            .type = TEXTURE_TYPE_2D,
            .width = width,
            .height = height,
            .channel_count = 4,
            .flags = TEXTURE_FLAG_IS_WRITEABLE | TEXTURE_FLAG_WINDOW_FORMAT,
            .generation = texture->generation};
        string_ncopy(picture->name, "__camera_texture__", TEXTURE_NAME_MAX_LENGTH);
        renderer_texture_create_writeable(picture);
        if (!picture->internal_data) return 0;
        texture->attachment = pass->targets[0].attachments[0];
        texture->attachment.texture = picture;
        texture->target = (RENDER_TARGET){.attachment_count = 1, .attachments = &texture->attachment};
        renderer_render_target_create(1, &texture->attachment, pass, width, height, &texture->target);
    }
    if (!texture->map.internal_data) {
        texture->map = (TEXTURE_MAP){
            .texture = picture,
            .use = TEXTURE_USE_MAP_DIFFUSE,
            .filter_minify = TEXTURE_FILTER_MODE_LINEAR,
            .filter_magnify = TEXTURE_FILTER_MODE_LINEAR,
            .repeat_u = TEXTURE_REPEAT_CLAMP_TO_EDGE,
            .repeat_v = TEXTURE_REPEAT_CLAMP_TO_EDGE,
            .repeat_w = TEXTURE_REPEAT_CLAMP_TO_EDGE};
        if (!renderer_texture_map_resources_acquire(&texture->map)) return 0;
    }
    *out_target = &texture->target;
    return picture;
}

void camera_texture_drawn_set(CAMERA_TEXTURE* texture, b8 is_drawn) {
    if (is_drawn) {
        texture->has_picture = true;
        ++texture->draw_count;
    } else {
        texture->is_lost = true;
        engine_request_redraw();
    }
}
//END On the thread that draws
