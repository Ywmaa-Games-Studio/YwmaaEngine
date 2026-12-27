#include "picture_effects.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "renderer/ambient_occlusion.h"
#include "renderer/renderer_frontend.h"
#include "systems/material_shader_system.h"
#include "systems/material_system.h"
#include "systems/shader_system.h"

#define IMAGE_ID_FIRST 0x76000000u  // see ambient_occlusion.c
#define DEPTH_ID_FIRST 0x75000000u

PICTURE_PLAN picture_plan_create(MATERIAL* const* materials, const MATERIAL_SHADER_INFO* const* infos, u32 count) {
    PICTURE_PLAN plan = {0};
    b8 is_display_seen = false;
    for (u32 i = 0; i < count && i < PICTURE_EFFECTS_MAX; ++i) {
        const MATERIAL_SHADER_INFO* info = infos[i];
        if (!info || !info->is_picture) continue;
        const PICTURE_STEP step = {materials[i], i};
        plan.reads_depth |= info->reads_depth;
        if (info->is_light_stage) {
            plan.light[plan.light_count++] = step;
        } else if (!is_display_seen && material_shader_is_fusable(info)) {
            plan.fused = step;
        } else {
            plan.display[plan.display_count++] = step;
        }
        is_display_seen |= !info->is_light_stage;
    }
    return plan;
}

RENDERPASS* picture_effects_light_pass_get(PICTURE_EFFECTS* effects) {
    if (effects->has_light_pass) return &effects->light_pass;
    if (effects->light_pass_failed) return 0;
    RENDER_TARGET_ATTACHMENT_CONFIG attachment = {
        .type = RENDER_TARGET_ATTACHMENT_TYPE_COLOR,
        .source = RENDER_TARGET_ATTACHMENT_SOURCE_VIEW,
        .load_operation = RENDER_TARGET_ATTACHMENT_LOAD_OPERATION_DONT_CARE,
        .store_operation = RENDER_TARGET_ATTACHMENT_STORE_OPERATION_STORE,
        .is_hdr = true};
    RENDERPASS_CONFIG config = {0};
    config.name = "renderpass.builtin.picture";
    config.per_eye = true;
    config.depth = 1.0f;
    config.clear_color = (Vector4){{{0.0f, 0.0f, 0.0f, 1.0f}}};
    config.clear_flags = RENDERPASS_CLEAR_COLOR_BUFFER_FLAG;
    // Only an example for those of the images.
    config.render_target_count = 1;
    config.target.attachment_count = 1;
    config.target.attachments = &attachment;
    effects->has_light_pass = renderer_renderpass_create(&config, &effects->light_pass);
    effects->light_pass_failed = !effects->has_light_pass;
    if (effects->light_pass_failed) PRINT_ERROR("The pass for effects over the whole picture can't be made.");
    return effects->has_light_pass ? &effects->light_pass : 0;
}

static b8 map_create(TEXTURE_MAP* map, TEXTURE* texture, E_TEXTURE_FILTER filter) {
    *map = (TEXTURE_MAP){.texture = texture, .filter_minify = filter, .filter_magnify = filter, .use = TEXTURE_USE_UNKNOWN,
                         .repeat_u = TEXTURE_REPEAT_CLAMP_TO_EDGE, .repeat_v = TEXTURE_REPEAT_CLAMP_TO_EDGE, .repeat_w = TEXTURE_REPEAT_CLAMP_TO_EDGE};
    return renderer_texture_map_resources_acquire(map);
}

static b8 image_prepare(PICTURE_IMAGE* image, b8 is_hdr, RENDERPASS* pass, u32 width, u32 height) {
    static u32 next_id = IMAGE_ID_FIRST;
    TEXTURE* texture = &image->texture;
    if (texture->internal_data && texture->width == width && texture->height == height) return true;
    const u32 id = texture->id ? texture->id : next_id++;
    const u32 generation = texture->generation + 1;
    if (texture->internal_data) {
        renderer_render_target_destroy(&image->target, false);
        renderer_texture_destroy(texture);
    }
    *texture = (TEXTURE){.id = id, .width = width, .height = height, .channel_count = 4, .generation = generation,
                         .flags = TEXTURE_FLAG_IS_WRITEABLE | (is_hdr ? TEXTURE_FLAG_HDR : TEXTURE_FLAG_WINDOW_FORMAT)};
    renderer_eye_layers_set(texture);
    string_ncopy(texture->name, "__picture_effect__", TEXTURE_NAME_MAX_LENGTH);
    renderer_texture_create_writeable(texture);
    if (!texture->internal_data) return false;
    image->attachment = pass->targets[0].attachments[0];
    image->attachment.texture = texture;
    image->target = (RENDER_TARGET){.attachment_count = 1, .attachments = &image->attachment};
    renderer_render_target_create(1, &image->attachment, pass, width, height, &image->target);
    return image->map.internal_data || map_create(&image->map, texture, TEXTURE_FILTER_MODE_LINEAR);
}

b8 picture_images_prepare(PICTURE_IMAGE images[2], u32 pass_count, b8 is_hdr, RENDERPASS* pass, u32 width, u32 height) {
    for (u32 i = 0; i < 2 && i < pass_count; ++i) {
        if (!image_prepare(&images[i], is_hdr, pass, width, height)) return false;
    }
    return true;
}

b8 picture_step_reads_depth(const PICTURE_STEP* step) {
    return material_shader_get(step->material->material_shader)->info.reads_depth;
}

b8 picture_depth_read_begin(PICTURE_EFFECTS* effects, u8 output_index) {
    TEXTURE* depth = renderer_depth_attachment_get(output_index);
    if (!depth || !depth->internal_data) return false;
    TEXTURE_MAP* map = &effects->depth_maps[output_index];
    renderer_depth_texture_copy(&effects->depth_textures[output_index], depth, DEPTH_ID_FIRST + output_index);
    if (!map->internal_data && !map_create(map, &effects->depth_textures[output_index], TEXTURE_FILTER_MODE_NEAREST)) return false;
    renderer_texture_transition(depth, RHI_RESOURCE_STATE_DEPTH_ATTACHMENT, RHI_RESOURCE_STATE_SHADER_READ);
    return true;
}

void picture_depth_read_end(u8 output_index) {
    renderer_texture_transition(renderer_depth_attachment_get(output_index), RHI_RESOURCE_STATE_SHADER_READ, RHI_RESOURCE_STATE_DEPTH_ATTACHMENT);
}

u32 picture_instance_get(MATERIAL_PICTURE_SHADER* shader, u32 place, TEXTURE_MAP** maps) {
    if (shader->instances[place] == INVALID_ID &&
        !renderer_shader_instance_resources_acquire(shader_system_get_by_id(shader->id), maps, &shader->instances[place])) {
        shader->instances[place] = INVALID_ID;
    }
    return shader->instances[place];
}

b8 picture_step_draw(PICTURE_EFFECTS* effects, const PICTURE_STEP* step, const PICTURE_SOURCE* source, RENDER_BUFFER* vertex_buffer) {
    MATERIAL* material = step->material;
    MATERIAL_PICTURE_SHADER* picture = material_picture_shader_get(material->material_shader, false);
    SHADER* shader = picture ? shader_system_get_by_id(picture->id) : 0;
    if (!shader || !shader_system_use_by_id(shader->id)) return false;

    // The shader doesn't read ambient occlusion without a flag, but something has to be there.
    TEXTURE_MAP* occlusion = source->occlusion ? source->occlusion : source->picture;
    TEXTURE_MAP* maps[3 + MATERIAL_MAX_TEXTURES] = {source->picture, occlusion};
    u32 map_count = 2;
    if (picture->depth != INVALID_ID_U16) maps[map_count++] = &effects->depth_maps[source->output_index];
    for (u32 i = 0; i < material->map_count; ++i) maps[map_count++] = &material->maps[i];
    const u32 instance = picture_instance_get(picture, step->place, maps);
    if (instance == INVALID_ID) return false;

    renderer_shader_use(shader);
    renderer_shader_bind_globals(shader);
    const Vector4 depth_params = ambient_occlusion_view_create(source->eyes).depth_params;
    const Vector4 frame = {{{material_system_time_get(), 0.0f, 0.0f, 0.0f}}};
    const Vector4 pass_params = {{{source->occlusion ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f}}};
    // In the order of shader.builtin.picture.
    b8 result = shader_system_uniform_set_by_index(0, &depth_params) && shader_system_uniform_set_by_index(1, &frame) && shader_system_apply_global();
    result = result && shader_system_bind_instance(instance) && shader_system_uniform_set_by_index(2, &pass_params) &&
             shader_system_uniform_set_by_index(3, source->picture) && shader_system_uniform_set_by_index(4, occlusion) &&
             (picture->depth == INVALID_ID_U16 || shader_system_uniform_set_by_index(picture->depth, &effects->depth_maps[source->output_index])) &&
             material_system_apply_values(material, picture->values) && shader_system_apply_instance(true);
    if (result) renderer_renderbuffer_draw(vertex_buffer, 0, 3, false);
    return result;
}

static void images_destroy(PICTURE_IMAGE images[2]) {
    for (u32 i = 0; i < 2; ++i) {
        if (images[i].map.internal_data) renderer_texture_map_resources_release(&images[i].map);
        if (!images[i].texture.internal_data) continue;
        renderer_render_target_destroy(&images[i].target, false);
        renderer_texture_destroy(&images[i].texture);
    }
}

void picture_effects_destroy(PICTURE_EFFECTS* effects) {
    for (u32 i = 0; i < PICTURE_EFFECTS_OUTPUTS; ++i) {
        images_destroy(effects->light[i]);
        images_destroy(effects->display[i]);
    }
    for (u32 i = 0; i < PICTURE_EFFECTS_MAX_TARGETS; ++i) {
        if (effects->depth_maps[i].internal_data) renderer_texture_map_resources_release(&effects->depth_maps[i]);
    }
    if (effects->has_light_pass) renderer_renderpass_destroy(&effects->light_pass);
    yzero_memory(effects, sizeof(*effects));
}
