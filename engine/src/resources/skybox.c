#include "skybox.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "renderer/renderer_frontend.h"
#include "renderer/ibl_baker.h"
#include "systems/geometry_system.h"
#include "systems/shader_system.h"
#include "systems/texture_system.h"

b8 skybox_create(SKYBOX_CONFIG config, Skybox* out_skybox) {
    if (!out_skybox) {
        PRINT_ERROR("skybox_create requires a valid pointer to out_skybox!");
        return false;
    }

    out_skybox->config = config;

    return true;
}

b8 skybox_init(Skybox* sb) {
    if (!sb) {
        PRINT_ERROR("skybox_init requires a valid pointer to sb!");
        return false;
    }
    TEXTURE_MAP* cube_map = &sb->cubemap;
    cube_map->filter_magnify = cube_map->filter_minify = TEXTURE_FILTER_MODE_LINEAR;
    cube_map->repeat_u = cube_map->repeat_v = cube_map->repeat_w = TEXTURE_REPEAT_CLAMP_TO_EDGE;
    cube_map->use = TEXTURE_USE_MAP_CUBEMAP;

    sb->instance_id = INVALID_ID;

    sb->config.g_config = geometry_system_generate_cube_config(10.0f, 10.0f, 10.0f, 1.0f, 1.0f, sb->config.cubemap_name, 0);
    // Clear out the material name.
    sb->config.g_config.material_name[0] = 0;

    return true;
}

static void light_cubemap_create(TEXTURE* texture, TEXTURE_MAP* map, u32 id, const char* name, u32 size, const u8* pixels) {
    yzero_memory(texture, sizeof(TEXTURE));
    texture->id = id;
    texture->type = TEXTURE_TYPE_CUBE;
    texture->width = texture->height = size;
    texture->channel_count = 4;
    texture->generation = 1;
    string_ncopy(texture->name, name, TEXTURE_NAME_MAX_LENGTH);
    renderer_texture_create(pixels, texture);

    yzero_memory(map, sizeof(TEXTURE_MAP));
    map->filter_magnify = map->filter_minify = TEXTURE_FILTER_MODE_LINEAR;
    map->repeat_u = map->repeat_v = map->repeat_w = TEXTURE_REPEAT_CLAMP_TO_EDGE;
    map->use = TEXTURE_USE_MAP_CUBEMAP;
    map->texture = texture;
}

b8 skybox_load(Skybox* sb) {
    if (!sb) {
        PRINT_ERROR("skybox_load requires a valid pointer to sb!");
        return false;
    }

    sb->cubemap.texture = texture_system_acquire_cube(sb->config.cubemap_name, true);
    if (!sb->cubemap.texture) return false;
    if (!renderer_texture_map_resources_acquire(&sb->cubemap)) {
        PRINT_ERROR("Unable to acquire resources for cube map texture.");
        return false;
    }

    sb->ibl_baked = false;
    const IBL_SKY_LIGHT* light = ibl_sky_light_get(sb->config.cubemap_name);
    if (light) {
        light_cubemap_create(&sb->irradiance_texture, &sb->irradiance_map, 0x7E000002u, "__ibl_irradiance__", IBL_IRRADIANCE_SIZE, light->irradiance);
        light_cubemap_create(&sb->prefilter_texture, &sb->prefilter_map, 0x7E000003u, "__ibl_prefilter__", IBL_PREFILTER_SIZE, light->prefilter);
        if (renderer_texture_map_resources_acquire(&sb->irradiance_map) &&
            renderer_texture_map_resources_acquire(&sb->prefilter_map)) {
            sb->ibl_baked = true;
        } else {
            renderer_texture_map_resources_release(&sb->irradiance_map);
            renderer_texture_map_resources_release(&sb->prefilter_map);
            renderer_texture_destroy(&sb->irradiance_texture);
            renderer_texture_destroy(&sb->prefilter_texture);
        }
    }

    sb->g = geometry_system_acquire_from_config(sb->config.g_config, true);
    sb->render_frame_number = INVALID_ID_U64;

    SHADER* skybox_shader = shader_system_get("shader.builtin.skybox");  // TODO: allow configurable shader.
    TEXTURE_MAP* maps[1] = {&sb->cubemap};
    if (!renderer_shader_instance_resources_acquire(skybox_shader, maps, &sb->instance_id)) {
        PRINT_ERROR("Unable to acquire shader resources for skybox texture.");
        return false;
    }

    return true;
}

b8 skybox_unload(Skybox* sb) {
    if (!sb) {
        PRINT_ERROR("skybox_unload requires a valid pointer to sb!");
        return false;
    }

    SHADER* skybox_shader = shader_system_get("shader.builtin.skybox");  // TODO: allow configurable shader.
    renderer_shader_instance_resources_release(skybox_shader, sb->instance_id);
    sb->instance_id = INVALID_ID;
    if (sb->ibl_baked) {
        renderer_texture_map_resources_release(&sb->irradiance_map);
        renderer_texture_map_resources_release(&sb->prefilter_map);
        renderer_texture_destroy(&sb->irradiance_texture);
        renderer_texture_destroy(&sb->prefilter_texture);
        sb->ibl_baked = false;
    }
    renderer_texture_map_resources_release(&sb->cubemap);

    sb->render_frame_number = INVALID_ID_U64;

    geometry_system_config_dispose(&sb->config.g_config);
    if (sb->config.cubemap_name) {
        if (sb->cubemap.texture) {
            texture_system_release(sb->config.cubemap_name);
            sb->cubemap.texture = 0;
        }

        // yfree((void*)sb->config.cubemap_name);
        sb->config.cubemap_name = 0;
    }

    geometry_system_release(sb->g);

    return true;
}

/**
 * @brief Destroys the provided Skybox.
 *
 * @param sb A pointer to the Skybox to be destroyed.
 */
void skybox_destroy(Skybox* sb) {
    if (!sb) {
        PRINT_ERROR("skybox_destroy requires a valid pointer to sb!");
        return;
    }

    // If loaded, unload first, then destroy.
    if (sb->instance_id != INVALID_ID) {
        b8 result = skybox_unload(sb);
        if (!result) {
            PRINT_ERROR("skybox_destroy() - Failed to successfully unload skybox before destruction.");
        }
    }

    yzero_memory(sb, sizeof(Skybox));
}
