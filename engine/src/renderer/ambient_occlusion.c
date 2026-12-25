#include "ambient_occlusion.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "math/ymath.h"
#include "renderer/renderer_frontend.h"
#include "systems/resource_system.h"
#include "systems/shader_system.h"

#define TEXTURE_ID_FIRST 0x7A000000u  // the renderer's own textures have IDs that the texture system never reaches
#define DEPTH_ID_FIRST 0x79000000u
// How far away something still takes light, in world units.
#define OCCLUSION_RADIUS 0.75f
// Above 1 darkens more than the calculation says, which counts light only from the parts of the scene that are on the screen.
#define OCCLUSION_POWER 1.5f
// Searching wider than this share of the picture's height is slow, because the pixels are too far apart for the GPU's cache.
#define OCCLUSION_MAX_SCREEN_SHARE 0.12f
// How much further away, as a share of the distance, something can be and still be smoothed together.
#define SMOOTH_DEPTH_SHARE 0.03f

static const char* const shader_names[AMBIENT_OCCLUSION_PASS_COUNT] = {"shader.builtin.ambient_occlusion", "shader.builtin.ambient_occlusion_smooth"};
static const char* const renderpass_names[AMBIENT_OCCLUSION_PASS_COUNT] = {"renderpass.builtin.ambient_occlusion", "renderpass.builtin.ambient_occlusion_smooth"};
static const char* const source_names[AMBIENT_OCCLUSION_PASS_COUNT] = {"world_depth", "source_texture"};

AMBIENT_OCCLUSION_VIEW ambient_occlusion_view_create(const RENDER_EYES* eyes) {
    AMBIENT_OCCLUSION_VIEW view = {0};
    // Both eyes have the same near and far planes.
    const f32* first = eyes->projections[0].data;
    view.is_perspective = first[15] == 0.0f;
    view.depth_params = view.is_perspective ? (Vector4){{{0.0f, first[14], 1.0f, first[10]}}}
                                            : (Vector4){{{-1.0f / first[10], first[14] / first[10], 0.0f, 1.0f}}};
    for (u32 eye = 0; eye < RENDER_MAX_EYES; ++eye) {
        const f32* projection = eyes->projections[eye < eyes->count ? eye : 0].data;
        view.eye_params[eye] = (Vector4){{{1.0f / projection[0], 1.0f / projection[5],
                                           view.is_perspective ? projection[8] : -projection[12], view.is_perspective ? projection[9] : -projection[13]}}};
    }
    return view;
}

static void texture_create(TEXTURE* texture, u32 id, u32 width, u32 height) {
    u32 generation = 1;
    if (texture->internal_data) {
        generation = texture->generation + 1;
        renderer_texture_destroy(texture);
    }
    yzero_memory(texture, sizeof(TEXTURE));
    texture->id = id;
    renderer_eye_layers_set(texture);
    texture->width = width;
    texture->height = height;
    texture->channel_count = 4;
    texture->flags = TEXTURE_FLAG_HDR | TEXTURE_FLAG_IS_WRITEABLE;
    texture->generation = generation;
    string_ncopy(texture->name, "__ambient_occlusion__", TEXTURE_NAME_MAX_LENGTH);
    renderer_texture_create_writeable(texture);
}

static b8 map_create(TEXTURE_MAP* map, TEXTURE* texture, E_TEXTURE_FILTER filter) {
    yzero_memory(map, sizeof(TEXTURE_MAP));
    map->filter_minify = map->filter_magnify = filter;
    map->repeat_u = map->repeat_v = map->repeat_w = TEXTURE_REPEAT_CLAMP_TO_EDGE;
    map->use = TEXTURE_USE_UNKNOWN;
    map->texture = texture;
    return renderer_texture_map_resources_acquire(map);
}

static b8 stage_create(AMBIENT_OCCLUSION* occlusion, u32 stage_index) {
    AMBIENT_OCCLUSION_STAGE* stage = &occlusion->stages[stage_index];
    RENDER_TARGET_ATTACHMENT_CONFIG attachment = {0};
    attachment.type = RENDER_TARGET_ATTACHMENT_TYPE_COLOR;
    attachment.source = RENDER_TARGET_ATTACHMENT_SOURCE_VIEW;
    attachment.load_operation = RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_DONT_CARE;
    attachment.store_operation = RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE;
    attachment.is_hdr = true;

    RENDERPASS_CONFIG config = {0};
    config.name = renderpass_names[stage_index];
    config.per_eye = true;
    config.depth = 1.0f;
    config.clear_color = (Vector4){{{1.0f, 1.0f, 1.0f, 1.0f}}};
    config.clear_flags = RENDERPASS_CLEAR_COLOR_BUFFER_FLAG;
    config.render_target_count = occlusion->target_count;
    config.target.attachment_count = 1;
    config.target.attachments = &attachment;
    if (!renderer_renderpass_create(&config, &stage->renderpass)) return false;
    stage->renderpass_created = true;

    RESOURCE resource;
    if (!resource_system_load(shader_names[stage_index], RESOURCE_TYPE_SHADER, 0, &resource)) return false;
    b8 created = shader_system_create(&stage->renderpass, (SHADER_CONFIG*)resource.data, renderer_get_backend_api());
    resource_system_unload(&resource);
    if (!created) return false;
    stage->shader = shader_system_get(shader_names[stage_index]);
    stage->source_location = shader_system_uniform_index(stage->shader, source_names[stage_index]);
    return true;
}

static b8 create(AMBIENT_OCCLUSION* occlusion, u8 target_count) {
    occlusion->target_count = target_count;
    for (u32 s = 0; s < AMBIENT_OCCLUSION_PASS_COUNT; ++s) {
        if (!stage_create(occlusion, s)) return false;
    }
    AMBIENT_OCCLUSION_STAGE* calculate = &occlusion->stages[AMBIENT_OCCLUSION_PASS_CALCULATE];
    AMBIENT_OCCLUSION_STAGE* smooth = &occlusion->stages[AMBIENT_OCCLUSION_PASS_SMOOTH];
    occlusion->depth_params_location = shader_system_uniform_index(calculate->shader, "depth_params");
    occlusion->eye_params_location = shader_system_uniform_index(calculate->shader, "eye_params");
    occlusion->settings_location = shader_system_uniform_index(calculate->shader, "settings");
    occlusion->detail_location = shader_system_uniform_index(calculate->shader, "detail");

    occlusion->smooth_settings_location = shader_system_uniform_index(smooth->shader, "settings");

    for (u32 i = 0; i < target_count; ++i) {
        if (!map_create(&occlusion->depth_maps[i], &occlusion->depth_textures[i], TEXTURE_FILTER_MODE_NEAREST) ||
            !map_create(&calculate->maps[i], &calculate->textures[i], TEXTURE_FILTER_MODE_NEAREST) ||
            !map_create(&smooth->maps[i], &smooth->textures[i], TEXTURE_FILTER_MODE_LINEAR)) {
            return false;
        }
        TEXTURE_MAP* depth_map = &occlusion->depth_maps[i];
        TEXTURE_MAP* calculated_map = &calculate->maps[i];
        if (!renderer_shader_instance_resources_acquire(calculate->shader, &depth_map, &calculate->instance_ids[i]) ||
            !renderer_shader_instance_resources_acquire(smooth->shader, &calculated_map, &smooth->instance_ids[i])) {
            return false;
        }
    }
    return true;
}

b8 ambient_occlusion_prepare(AMBIENT_OCCLUSION* occlusion, u8 target_count, u8 attachment_index, u32 picture_width, u32 picture_height) {
    if (occlusion->failed || attachment_index >= target_count || target_count > AMBIENT_OCCLUSION_MAX_TARGETS) return false;
    if (!occlusion->initialized) {
        occlusion->initialized = create(occlusion, target_count);
        occlusion->failed = !occlusion->initialized;
        if (occlusion->failed) {
            PRINT_ERROR("Ambient occlusion can't be used.");
            return false;
        }
    }

    u32 width = YMAX(picture_width / 2u, 1u);
    u32 height = YMAX(picture_height / 2u, 1u);
    for (u32 s = 0; s < AMBIENT_OCCLUSION_PASS_COUNT; ++s) {
        AMBIENT_OCCLUSION_STAGE* stage = &occlusion->stages[s];
        TEXTURE* texture = &stage->textures[attachment_index];
        if (texture->internal_data && texture->width == width && texture->height == height) continue;
        RENDER_TARGET* target = &stage->renderpass.targets[attachment_index];
        if (texture->internal_data) renderer_render_target_destroy(target, false);
        texture_create(texture, TEXTURE_ID_FIRST + attachment_index * AMBIENT_OCCLUSION_PASS_COUNT + s, width, height);
        target->attachments[0].texture = texture;
        renderer_render_target_create(1, target->attachments, &stage->renderpass, width, height, target);
    }
    return true;
}

b8 ambient_occlusion_pass_draw(AMBIENT_OCCLUSION* occlusion, E_AMBIENT_OCCLUSION_PASS pass, u8 attachment_index, const RENDER_EYES* eyes, b8 is_foveated, RENDER_BUFFER* vertex_buffer) {
    AMBIENT_OCCLUSION_STAGE* stage = &occlusion->stages[pass];
    const TEXTURE* texture = &stage->textures[attachment_index];
    f32 width = (f32)texture->width;
    f32 height = (f32)texture->height;

    TEXTURE* depth = 0;
    if (pass == AMBIENT_OCCLUSION_PASS_CALCULATE) {
        depth = renderer_depth_attachment_get(attachment_index);
        if (!depth || !depth->internal_data) return false;
        renderer_depth_texture_copy(&occlusion->depth_textures[attachment_index], depth, DEPTH_ID_FIRST + attachment_index);
        renderer_texture_transition(depth, RHI_RESOURCE_STATE_DEPTH_ATTACHMENT, RHI_RESOURCE_STATE_SHADER_READ);
    }

    stage->renderpass.render_area = (Vector4){{{0.0f, 0.0f, width, height}}};
    if (!renderer_renderpass_begin(&stage->renderpass, &stage->renderpass.targets[attachment_index])) return false;
    renderer_viewport_set((Vector4){{{0.0f, height, width, -height}}});
    renderer_scissor_set((Vector4){{{0.0f, 0.0f, width, height}}});

    if (shader_system_use_by_id(stage->shader->id)) {
        renderer_shader_use(stage->shader);
        renderer_shader_bind_globals(stage->shader);
        if (pass == AMBIENT_OCCLUSION_PASS_CALCULATE) {
            AMBIENT_OCCLUSION_VIEW view = ambient_occlusion_view_create(eyes);
            Vector4 settings = {{{OCCLUSION_RADIUS, OCCLUSION_POWER, OCCLUSION_MAX_SCREEN_SHARE, view.is_perspective ? 1.0f : 0.0f}}};
            shader_system_uniform_set_by_index(occlusion->depth_params_location, &view.depth_params);
            shader_system_uniform_set_by_index(occlusion->eye_params_location, view.eye_params);
            shader_system_uniform_set_by_index(occlusion->settings_location, &settings);
            Vector4 detail = {{{is_foveated ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f}}};
            shader_system_uniform_set_by_index(occlusion->detail_location, &detail);
        } else {
            Vector4 settings = {{{SMOOTH_DEPTH_SHARE, 0.0f, 0.0f, 0.0f}}};
            shader_system_uniform_set_by_index(occlusion->smooth_settings_location, &settings);
        }
        shader_system_apply_global();
        shader_system_bind_instance(stage->instance_ids[attachment_index]);
        shader_system_uniform_set_by_index(stage->source_location, depth ? &occlusion->depth_maps[attachment_index]
                                                                         : &occlusion->stages[AMBIENT_OCCLUSION_PASS_CALCULATE].maps[attachment_index]);
        shader_system_apply_instance(true);
        renderer_renderbuffer_draw(vertex_buffer, 0, 3, false);
    }
    b8 ok = renderer_renderpass_end(&stage->renderpass);
    if (depth) renderer_texture_transition(depth, RHI_RESOURCE_STATE_SHADER_READ, RHI_RESOURCE_STATE_DEPTH_ATTACHMENT);
    return ok;
}

void ambient_occlusion_destroy(AMBIENT_OCCLUSION* occlusion) {
    for (u32 s = 0; s < AMBIENT_OCCLUSION_PASS_COUNT; ++s) {
        AMBIENT_OCCLUSION_STAGE* stage = &occlusion->stages[s];
        if (stage->renderpass_created) renderer_renderpass_destroy(&stage->renderpass);
        for (u32 i = 0; i < occlusion->target_count; ++i) {
            if (stage->maps[i].internal_data) renderer_texture_map_resources_release(&stage->maps[i]);
            if (stage->textures[i].internal_data) renderer_texture_destroy(&stage->textures[i]);
        }
    }
    for (u32 i = 0; i < occlusion->target_count; ++i) {
        if (occlusion->depth_maps[i].internal_data) renderer_texture_map_resources_release(&occlusion->depth_maps[i]);
    }
    yzero_memory(occlusion, sizeof(AMBIENT_OCCLUSION));
}
