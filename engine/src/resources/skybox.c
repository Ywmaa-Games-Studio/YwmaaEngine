#include "skybox.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "platform/platform.h"
#include "renderer/render_commands.h"
#include "renderer/renderer_frontend.h"
#include "resources/loaders/loader_utils.h"
#include "systems/asset_system.h"
#include "systems/geometry_system.h"
#include "systems/resource_system.h"
#include "systems/shader_system.h"

#include <string.h>

typedef struct SKY_LOADED {
    u8* faces;  // Of all six sides behind one another, RGBA8.
    u32 width, height;
    u8* irradiance;  // 0 if there is no light.
    u8* prefilter;
} SKY_LOADED;

static u32 kind = INVALID_ID;
// Of all that are there, for texture_system_stats_get().
static u32 picture_count;
static u64 picture_bytes;

u64 sky_system_picture_bytes(u32* out_count) {
    *out_count = picture_count;
    return picture_bytes;
}

static b8 sky_load(ASSET_LOAD* load) {
    SKY_LOADED* loaded = load->data;
    resource_sources_add(load, load->name, 0);
    RESOURCE sky;
    if (!resource_system_load(load->name, RESOURCE_TYPE_SKY, 0, &sky)) return false;
    const SKY_CONFIG* config = sky.data;
    const u8* sides[6];
    u64 side_size = 0;
    b8 ok = true;
    for (u32 i = 0; i < 6 && ok; ++i) {
        IMAGE_RESOURCE_PARAMS params = {0};
        RESOURCE picture;
        ok = resource_system_load(config->faces[i], RESOURCE_TYPE_IMAGE, &params, &picture);
        if (!ok) break;
        resource_sources_add(load, picture.full_path, 0);
        const IMAGE_RESOURCE_DATA* image = picture.data;
        if (i == 0) {
            loaded->width = image->width;
            loaded->height = image->height;
            side_size = (u64)image->width * image->height * 4;
            loaded->faces = yallocate(side_size * 6, MEMORY_TAG_TEXTURE);
        }
        ok = image->width == loaded->width && image->height == loaded->height && image->channel_count == 4;
        sides[i] = loaded->faces + side_size * i;
        if (ok) {
            memcpy(loaded->faces + side_size * i, image->pixels, side_size);
        } else {
            PRINT_ERROR("The pictures of the sky '%s' need to have the same size.", load->name);
        }
        resource_system_unload(&picture);
    }
    resource_system_unload(&sky);
    if (!ok) return false;

    const f64 start = platform_get_absolute_time();
    loaded->irradiance = yallocate(IBL_IRRADIANCE_SIZE * IBL_IRRADIANCE_SIZE * 4 * 6, MEMORY_TAG_TEXTURE);
    loaded->prefilter = yallocate(IBL_PREFILTER_SIZE * IBL_PREFILTER_SIZE * 4 * 6, MEMORY_TAG_TEXTURE);
    if (ibl_bake_cubemaps_from_faces(sides, loaded->width, loaded->height, 4, IBL_IRRADIANCE_SIZE, IBL_PREFILTER_SIZE, 0.45f, loaded->irradiance, loaded->prefilter)) {
        PRINT_INFO("The light of the sky '%s' was calculated in %.1f ms.", load->name, (platform_get_absolute_time() - start) * 1000.0);
    } else {
        yfree(loaded->irradiance);
        loaded->irradiance = 0;
    }
    return true;
}

static void sky_discard(void* data) {
    SKY_LOADED* loaded = data;
    if (loaded->faces) yfree(loaded->faces);
    if (loaded->irradiance) yfree(loaded->irradiance);
    if (loaded->prefilter) yfree(loaded->prefilter);
}

// Takes the pixels.
static b8 cubemap_create(TEXTURE* texture, TEXTURE_MAP* map, u32 id, const char* name, u32 width, u32 height, u8** pixels) {
    *texture = (TEXTURE){.id = id, .type = TEXTURE_TYPE_CUBE, .generation = INVALID_ID};
    TEXTURE next = {.type = TEXTURE_TYPE_CUBE, .width = width, .height = height, .channel_count = 4};
    string_ncopy(next.name, name, TEXTURE_NAME_MAX_LENGTH - 1);
    renderer_texture_replace_later(texture, &next, *pixels, yfree, *pixels);
    *pixels = 0;
    *map = (TEXTURE_MAP){.texture = texture, .use = TEXTURE_USE_MAP_CUBEMAP, .filter_magnify = TEXTURE_FILTER_MODE_LINEAR, .filter_minify = TEXTURE_FILTER_MODE_LINEAR,
                         .repeat_u = TEXTURE_REPEAT_CLAMP_TO_EDGE, .repeat_v = TEXTURE_REPEAT_CLAMP_TO_EDGE, .repeat_w = TEXTURE_REPEAT_CLAMP_TO_EDGE};
    return renderer_texture_map_resources_acquire(map);
}

static void sky_unused(const void* data) {
    Skybox* sky = *(Skybox* const*)data;
    --picture_count;
    picture_bytes -= sky->picture_bytes;
    if (sky->instance_id != INVALID_ID) renderer_shader_instance_resources_free_unused(shader_system_get("shader.builtin.skybox"), sky->instance_id);
    TEXTURE* textures[] = {&sky->cubemap_texture, &sky->irradiance_texture, &sky->prefilter_texture};
    TEXTURE_MAP* maps[] = {&sky->cubemap, &sky->irradiance_map, &sky->prefilter_map};
    for (u32 i = 0; i < 3; ++i) {
        if (!maps[i]->texture) continue;
        renderer_texture_map_resources_release(maps[i]);
        renderer_texture_free_unused(textures[i]);
    }
    yfree(sky);
}

static void sky_destroy(void* value) {
    geometry_system_destroy(((Skybox*)value)->g);
    render_retire_add(sky_unused, &value, sizeof(value));
}

static void* sky_finish(ASSET_LOAD* load, void* old) {
    (void)old;
    SKY_LOADED* loaded = load->data;
    if (!geometry_system_is_running()) return 0;
    Skybox* sky = yallocate_aligned(sizeof(Skybox), 8, MEMORY_TAG_SCENE);
    *sky = (Skybox){.instance_id = INVALID_ID, .render_frame_number = INVALID_ID_U64};
    b8 ok = cubemap_create(&sky->cubemap_texture, &sky->cubemap, 0x7E000104u, load->name, loaded->width, loaded->height, &loaded->faces);
    sky->picture_bytes = (u64)loaded->width * loaded->height * 4 * 6;
    ++picture_count;
    picture_bytes += sky->picture_bytes;
    if (loaded->irradiance) {
        sky->ibl_baked = cubemap_create(&sky->irradiance_texture, &sky->irradiance_map, 0x7E000002u, "__ibl_irradiance__", IBL_IRRADIANCE_SIZE, IBL_IRRADIANCE_SIZE, &loaded->irradiance);
        sky->ibl_baked = cubemap_create(&sky->prefilter_texture, &sky->prefilter_map, 0x7E000003u, "__ibl_prefilter__", IBL_PREFILTER_SIZE, IBL_PREFILTER_SIZE, &loaded->prefilter) && sky->ibl_baked;
    }
    GEOMETRY_CONFIG box = geometry_system_generate_cube_config(10.0f, 10.0f, 10.0f, 1.0f, 1.0f, "sky", 0);
    sky->g = geometry_system_create(&box);
    geometry_system_config_dispose_later(&box);
    TEXTURE_MAP* maps[1] = {&sky->cubemap};
    ok = ok && sky->g && renderer_shader_instance_resources_acquire(shader_system_get("shader.builtin.skybox"), maps, &sky->instance_id);
    if (ok) return sky;
    PRINT_ERROR("There is no room for the sky '%s' on the GPU.", load->name);
    sky_destroy(sky);
    return 0;
}

void sky_system_init(void) {
    static const char* const extensions[] = {".y_sky", 0};
    kind = asset_system_kind_add(&(ASSET_KIND){
        .name = "sky",
        .folder = "skies",
        .extensions = extensions,
        .data_size = sizeof(SKY_LOADED),
        .uses_gpu = true,
        .load = sky_load,
        .finish = sky_finish,
        .discard = sky_discard,
        .destroy = sky_destroy});
}

SKY_HANDLE sky_acquire(const char* name) {
    return (SKY_HANDLE){asset_system_acquire(kind, name)};
}

void sky_release(SKY_HANDLE handle) {
    asset_system_release(handle.asset);
}

Skybox* sky_get(SKY_HANDLE handle) {
    return asset_system_value_get(handle.asset, kind);
}
