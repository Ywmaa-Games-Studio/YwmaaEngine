#include "skybox.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "renderer/renderer_frontend.h"
#include "renderer/ibl_baker.h"
#include "systems/geometry_system.h"
#include "systems/resource_system.h"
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

b8 skybox_load(Skybox* sb) {
    if (!sb) {
        PRINT_ERROR("skybox_load requires a valid pointer to sb!");
        return false;
    }

    sb->cubemap.texture = texture_system_acquire_cube(sb->config.cubemap_name, true);
    if (!renderer_texture_map_resources_acquire(&sb->cubemap)) {
        PRINT_ERROR("Unable to acquire resources for cube map texture.");
        return false;
    }

    //START Bake irradiance and prefiltered specular cubemaps for split-sum IBL.
    sb->ibl_baked = false;
    if (sb->config.cubemap_name && sb->config.cubemap_name[0] != 0) {
        const char* suffixes[6] = {"r", "l", "u", "d", "f", "b"};
        RESOURCE face_res[6];
        yzero_memory(face_res, sizeof(face_res));
        const u8* face_ptrs[6] = {0};
        b8 faces_ok = true;
        u32 src_w = 0, src_h = 0;
        u8 src_ch = 0;

        for (u32 f = 0; f < 6; ++f) {
            char face_name[TEXTURE_NAME_MAX_LENGTH];
            string_format(face_name, "%s_%s", sb->config.cubemap_name, suffixes[f]);
            IMAGE_RESOURCE_PARAMS img_params = {0};
            img_params.flip_y = false;
            if (!resource_system_load(face_name, RESOURCE_TYPE_IMAGE, &img_params, &face_res[f]) || !face_res[f].data) {
                faces_ok = false;
                break;
            }
            IMAGE_RESOURCE_DATA* img = (IMAGE_RESOURCE_DATA*)face_res[f].data;
            if (f == 0) {
                src_w = img->width;
                src_h = img->height;
                src_ch = img->channel_count;
            } else if (img->width != src_w || img->height != src_h || img->channel_count != src_ch) {
                faces_ok = false;
                break;
            }
            face_ptrs[f] = img->pixels;
        }

        if (faces_ok && src_w > 0 && src_h > 0 && src_ch >= 3) {
            const u32 irr_size = 16;
            const u32 pref_size = 32;
            u8* irr_pixels = (u8*)yallocate((u64)irr_size * irr_size * 4 * 6, MEMORY_TAG_ARRAY);
            u8* pref_pixels = (u8*)yallocate((u64)pref_size * pref_size * 4 * 6, MEMORY_TAG_ARRAY);
            if (irr_pixels && pref_pixels &&
                ibl_bake_cubemaps_from_faces(face_ptrs, src_w, src_h, src_ch, irr_size, pref_size, 0.45f, irr_pixels, pref_pixels)) {
                yzero_memory(&sb->irradiance_texture, sizeof(TEXTURE));
                sb->irradiance_texture.id = 0x7E000002u;
                sb->irradiance_texture.type = TEXTURE_TYPE_CUBE;
                sb->irradiance_texture.width = irr_size;
                sb->irradiance_texture.height = irr_size;
                sb->irradiance_texture.channel_count = 4;
                sb->irradiance_texture.generation = 1;
                string_ncopy(sb->irradiance_texture.name, "__ibl_irradiance__", TEXTURE_NAME_MAX_LENGTH);
                renderer_texture_create(irr_pixels, &sb->irradiance_texture);

                yzero_memory(&sb->irradiance_map, sizeof(TEXTURE_MAP));
                sb->irradiance_map.filter_magnify = sb->irradiance_map.filter_minify = TEXTURE_FILTER_MODE_LINEAR;
                sb->irradiance_map.repeat_u = sb->irradiance_map.repeat_v = sb->irradiance_map.repeat_w = TEXTURE_REPEAT_CLAMP_TO_EDGE;
                sb->irradiance_map.use = TEXTURE_USE_MAP_CUBEMAP;
                sb->irradiance_map.texture = &sb->irradiance_texture;

                yzero_memory(&sb->prefilter_texture, sizeof(TEXTURE));
                sb->prefilter_texture.id = 0x7E000003u;
                sb->prefilter_texture.type = TEXTURE_TYPE_CUBE;
                sb->prefilter_texture.width = pref_size;
                sb->prefilter_texture.height = pref_size;
                sb->prefilter_texture.channel_count = 4;
                sb->prefilter_texture.generation = 1;
                string_ncopy(sb->prefilter_texture.name, "__ibl_prefilter__", TEXTURE_NAME_MAX_LENGTH);
                renderer_texture_create(pref_pixels, &sb->prefilter_texture);

                yzero_memory(&sb->prefilter_map, sizeof(TEXTURE_MAP));
                sb->prefilter_map.filter_magnify = sb->prefilter_map.filter_minify = TEXTURE_FILTER_MODE_LINEAR;
                sb->prefilter_map.repeat_u = sb->prefilter_map.repeat_v = sb->prefilter_map.repeat_w = TEXTURE_REPEAT_CLAMP_TO_EDGE;
                sb->prefilter_map.use = TEXTURE_USE_MAP_CUBEMAP;
                sb->prefilter_map.texture = &sb->prefilter_texture;

                if (renderer_texture_map_resources_acquire(&sb->irradiance_map) &&
                    renderer_texture_map_resources_acquire(&sb->prefilter_map)) {
                    sb->ibl_baked = true;
                    PRINT_INFO("IBL cubemaps baked for skybox '%s' (irradiance %ux%u, prefilter %ux%u).", sb->config.cubemap_name, irr_size, irr_size, pref_size, pref_size);
                } else {
                    renderer_texture_map_resources_release(&sb->irradiance_map);
                    renderer_texture_map_resources_release(&sb->prefilter_map);
                    renderer_texture_destroy(&sb->irradiance_texture);
                    renderer_texture_destroy(&sb->prefilter_texture);
                }
            }
            if (irr_pixels) yfree(irr_pixels);
            if (pref_pixels) yfree(pref_pixels);
        }

        for (u32 f = 0; f < 6; ++f) {
            if (face_res[f].data) {
                resource_system_unload(&face_res[f]);
            }
        }
    }
    //END Bake irradiance and prefiltered specular cubemaps for split-sum IBL.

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
