#include "render_view_ui_lines.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "renderer/debug_lines.h"
#include "renderer/render_ui_draw.h"
#include "renderer/renderer_frontend.h"
#include "systems/resource_system.h"
#include "systems/shader_system.h"

#define SHADER_NAME "shader.builtin.debug_lines"
// One per frame in flight (at most 2 in Vulkan) plus one spare, so the CPU never writes what the GPU may still be reading.
#define REGION_COUNT 3
#define REGION_SIZE (sizeof(DEBUG_LINE_VERTEX) * 4 * DEBUG_LINES_MAX)

static b8 buffers_create(RENDER_VIEW_UI_LINES* lines) {
    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_VERTEX_DYNAMIC, (u64)REGION_SIZE * REGION_COUNT, false, &lines->vertex_buffer) ||
        !renderer_renderbuffer_bind(&lines->vertex_buffer, 0)) {
        return false;
    }
    const u64 index_bytes = sizeof(u32) * 6 * DEBUG_LINES_MAX;
    if (!renderer_renderbuffer_create(RENDERBUFFER_TYPE_INDEX, index_bytes, false, &lines->index_buffer) ||
        !renderer_renderbuffer_bind(&lines->index_buffer, 0)) {
        return false;
    }
    u32* indices = yallocate_aligned(index_bytes, 4, MEMORY_TAG_RENDERER);
    for (u32 i = 0; i < DEBUG_LINES_MAX; ++i) ui_quad_indices(i, &indices[i * 6]);
    b8 loaded = renderer_renderbuffer_load_range(&lines->index_buffer, 0, index_bytes, indices);
    yfree(indices);
    return loaded;
}

static b8 resources_create(RENDER_VIEW_UI_LINES* lines, RENDER_VIEW_UI_DEPTH* depth) {
    RESOURCE config;
    if (!render_view_ui_depth_ensure(depth) || !resource_system_load(SHADER_NAME, RESOURCE_TYPE_SHADER, 0, &config)) return false;
    b8 created = shader_system_create(lines->screen_pass, (SHADER_CONFIG*)config.data, renderer_get_backend_api());
    resource_system_unload(&config);
    if (!created) return false;
    lines->shader = shader_system_get(SHADER_NAME);
    lines->projection_location = shader_system_uniform_index(lines->shader, "projection");
    lines->view_location = shader_system_uniform_index(lines->shader, "view");
    lines->screen_location = shader_system_uniform_index(lines->shader, "screen");
    lines->depth_location = shader_system_uniform_index(lines->shader, "world_depth");
    for (u32 i = 0; i < RENDER_VIEW_UI_MAX_ATTACHMENTS; ++i) {
        TEXTURE_MAP* map = &depth->maps[i];
        if (!renderer_shader_instance_resources_acquire(lines->shader, &map, &lines->instance_ids[i])) return false;
    }
    return buffers_create(lines);
}

void render_view_ui_lines_create(RENDERPASS* screen_pass, RENDER_VIEW_UI_LINES* out_lines) {
    yzero_memory(out_lines, sizeof(RENDER_VIEW_UI_LINES));
    out_lines->screen_pass = screen_pass;
}

void render_view_ui_lines_destroy(RENDER_VIEW_UI_LINES* lines) {
    if (lines->created) {
        for (u32 i = 0; i < RENDER_VIEW_UI_MAX_ATTACHMENTS; ++i) renderer_shader_instance_resources_release(lines->shader, lines->instance_ids[i]);
    }
    if (lines->vertex_buffer.internal_data) renderer_renderbuffer_destroy(&lines->vertex_buffer);
    if (lines->index_buffer.internal_data) renderer_renderbuffer_destroy(&lines->index_buffer);
    yzero_memory(lines, sizeof(RENDER_VIEW_UI_LINES));
}

b8 render_view_ui_lines_prepare(RENDER_VIEW_UI_LINES* lines, RENDER_VIEW_UI_DEPTH* depth, u8 attachment_index) {
    lines->count = 0;
    if (!debug_lines_count() || lines->failed || attachment_index >= RENDER_VIEW_UI_MAX_ATTACHMENTS || !renderer_world_eyes_get()) return false;
    const TEXTURE* texture = renderer_depth_attachment_get(attachment_index);
    if (!texture || !texture->internal_data) return false;
    if (!lines->created) {
        lines->created = resources_create(lines, depth);
        lines->failed = !lines->created;
        if (lines->failed) {
            PRINT_ERROR("Debug lines can't be drawn.");
            return false;
        }
    }
    lines->region = (lines->region + 1) % REGION_COUNT;
    if (!renderer_renderbuffer_load_range(&lines->vertex_buffer, (u64)lines->region * REGION_SIZE, sizeof(DEBUG_LINE_VERTEX) * 4 * debug_lines_count(), debug_lines_vertices())) return false;
    lines->count = debug_lines_count();
    return true;
}

void render_view_ui_lines_draw(RENDER_VIEW_UI_LINES* lines, RENDER_VIEW_UI_DEPTH* depth, u8 attachment_index) {
    const RENDER_EYES* eyes = renderer_world_eyes_get();
    if (!lines->count || !eyes) return;
    if (!shader_system_use_by_id(lines->shader->id) || !renderer_shader_use(lines->shader)) return;
    const TEXTURE* target = &depth->textures[attachment_index];
    Vector4 screen = {{{(f32)target->width, (f32)target->height, 0.0f, 0.0f}}};
    renderer_shader_bind_globals(lines->shader);
    shader_system_uniform_set_by_index(lines->projection_location, eyes->projections);
    shader_system_uniform_set_by_index(lines->view_location, eyes->views);
    shader_system_uniform_set_by_index(lines->screen_location, &screen);
    shader_system_apply_global();
    shader_system_bind_instance(lines->instance_ids[attachment_index]);
    shader_system_uniform_set_by_index(lines->depth_location, &depth->maps[attachment_index]);
    shader_system_apply_instance(true);
    renderer_renderbuffer_draw(&lines->vertex_buffer, (u64)lines->region * REGION_SIZE, 0, true);
    renderer_renderbuffer_draw(&lines->index_buffer, 0, lines->count * 6, false);
    shader_system_after_renderpass(lines->shader->id);
}
