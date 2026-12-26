#include "texture_system.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "platform/platform.h"
#include "renderer/render_commands.h"
#include "renderer/renderer_frontend.h"
#include "resources/loaders/loader_utils.h"
#include "resources/skybox.h"
#include "systems/asset_system.h"
#include "systems/resource_system.h"

// Textures are pointed to, so they never move. Memory for more of them comes when they are needed.
#define TEXTURES_PER_BLOCK 256u

typedef struct TEXTURE_SYSTEM_STATE {
    TEXTURE_SYSTEM_CONFIG config;
    TEXTURE default_texture;
    TEXTURE default_diffuse_texture;
    TEXTURE default_black_texture;
    TEXTURE default_normal_texture;
    TEXTURE default_cube_texture;

    TEXTURE** blocks;
    u32 block_count;
    u32* free_places;  // As many as the blocks have room for.
    u32 free_count;
    u32 kind;

    // Loading, for texture_system_stats_get(). Behind render_resources_lock().
    u32 loading_count;
    f64 loading_start_time;
    f32 loading_seconds;
} TEXTURE_SYSTEM_STATE;

static TEXTURE_SYSTEM_STATE* state_ptr = 0;
static b8 create_default_textures(TEXTURE_SYSTEM_STATE* state);

//START Places for textures
static TEXTURE* place_take(void) {
    if (!state_ptr->free_count) {
        const u32 first = state_ptr->block_count * TEXTURES_PER_BLOCK;
        if (first >= state_ptr->config.max_texture_count) {
            PRINT_ERROR("There is no room for more than %u textures.", state_ptr->config.max_texture_count);
            return 0;
        }
        TEXTURE* block = yallocate_aligned(sizeof(TEXTURE) * TEXTURES_PER_BLOCK, 8, MEMORY_TAG_TEXTURE);
        state_ptr->blocks[state_ptr->block_count++] = block;
        if (state_ptr->free_places) yfree(state_ptr->free_places);
        state_ptr->free_places = yallocate_aligned(sizeof(u32) * state_ptr->block_count * TEXTURES_PER_BLOCK, 8, MEMORY_TAG_TEXTURE);
        for (u32 i = TEXTURES_PER_BLOCK; i-- > 0;) {
            block[i] = (TEXTURE){.id = INVALID_ID, .generation = INVALID_ID};
            state_ptr->free_places[state_ptr->free_count++] = first + i;
        }
    }
    const u32 place = state_ptr->free_places[--state_ptr->free_count];
    TEXTURE* texture = &state_ptr->blocks[place / TEXTURES_PER_BLOCK][place % TEXTURES_PER_BLOCK];
    *texture = (TEXTURE){.id = place, .generation = INVALID_ID, .type = TEXTURE_TYPE_2D};
    return texture;
}

static void place_free(TEXTURE* texture) {
    const u32 place = texture->id;
    renderer_texture_free_unused(texture);
    *texture = (TEXTURE){.id = INVALID_ID, .generation = INVALID_ID};
    state_ptr->free_places[state_ptr->free_count++] = place;
}
//END Places for textures

//START Textures as assets
typedef struct TEXTURE_LOADED {
    RESOURCE image;
    b8 has_image;
    b8 is_counted;
} TEXTURE_LOADED;

static void* texture_asset_create(const char* name) {
    TEXTURE* texture = place_take();
    if (texture) string_ncopy(texture->name, name, TEXTURE_NAME_MAX_LENGTH - 1);
    return texture;
}

static b8 texture_asset_load(ASSET_LOAD* load) {
    TEXTURE_LOADED* loaded = load->data;
    render_resources_lock();
    if (state_ptr->loading_count++ == 0) state_ptr->loading_start_time = platform_get_absolute_time();
    render_resources_unlock();
    loaded->is_counted = true;
    resource_sources_add(load, load->name, 0);
    IMAGE_RESOURCE_PARAMS params = {.flip_y = true, .generate_mips = true, .format = renderer_texture_format_get()};
    loaded->has_image = resource_system_load(load->name, RESOURCE_TYPE_IMAGE, &params, &loaded->image);
    return loaded->has_image;
}

static void image_done(void* user) {
    resource_system_unload(user);
    yfree(user);
}

static void* texture_asset_finish(ASSET_LOAD* load, void* old) {
    TEXTURE_LOADED* loaded = load->data;
    TEXTURE* texture = old;
    if (!texture) return 0;
    const IMAGE_RESOURCE_DATA* image = loaded->image.data;
    TEXTURE next = {.type = TEXTURE_TYPE_2D, .width = image->width, .height = image->height, .channel_count = image->channel_count,
                    .mip_levels = (u8)image->mip_levels, .format = image->format, .flags = image->has_transparency ? TEXTURE_FLAG_HAS_TRANSPARENCY : 0};
    string_ncopy(next.name, texture->name, TEXTURE_NAME_MAX_LENGTH - 1);
    // The pixels are needed until they are on the GPU.
    RESOURCE* kept = yallocate_aligned(sizeof(RESOURCE), 8, MEMORY_TAG_TEXTURE);
    *kept = loaded->image;
    loaded->has_image = false;
    renderer_texture_replace_later(texture, &next, image->pixels, image_done, kept);
    return texture;
}

static void texture_asset_discard(void* data) {
    TEXTURE_LOADED* loaded = data;
    if (loaded->has_image) resource_system_unload(&loaded->image);
    if (!loaded->is_counted || !state_ptr) return;
    render_resources_lock();
    if (state_ptr->loading_count && --state_ptr->loading_count == 0) state_ptr->loading_seconds += (f32)(platform_get_absolute_time() - state_ptr->loading_start_time);
    render_resources_unlock();
}

static void texture_unused(const void* data) {
    place_free(*(TEXTURE* const*)data);
}

static void texture_asset_destroy(void* value) {
    render_retire_add(texture_unused, &value, sizeof(value));
}

static const char* const texture_extensions[] = {".tga", ".png", ".jpg", ".bmp", 0};
static const ASSET_KIND texture_kind = {
    .name = "texture",
    .folder = "textures",
    .extensions = texture_extensions,
    .data_size = sizeof(TEXTURE_LOADED),
    .uses_gpu = true,
    .create = texture_asset_create,
    .load = texture_asset_load,
    .finish = texture_asset_finish,
    .discard = texture_asset_discard,
    .destroy = texture_asset_destroy};
//END Textures as assets

b8 texture_system_init(u64* memory_requirement, void* state, void* config) {
    TEXTURE_SYSTEM_CONFIG* typed_config = (TEXTURE_SYSTEM_CONFIG*)config;
    if (typed_config->max_texture_count == 0) {
        PRINT_ERROR("texture_system_initialize - typed_config->max_texture_count must be > 0.");
        return false;
    }
    const u32 max_blocks = (typed_config->max_texture_count + TEXTURES_PER_BLOCK - 1) / TEXTURES_PER_BLOCK;
    const u64 struct_size = get_aligned(sizeof(TEXTURE_SYSTEM_STATE), 8);
    *memory_requirement = struct_size + sizeof(TEXTURE*) * max_blocks;
    if (!state) return true;

    state_ptr = state;
    yzero_memory(state_ptr, *memory_requirement);
    state_ptr->config = *typed_config;
    state_ptr->blocks = (TEXTURE**)((u8*)state + struct_size);
    create_default_textures(state_ptr);
    state_ptr->kind = asset_system_kind_add(&texture_kind);
    return true;
}

void texture_system_shutdown(void* state) {
    (void)state;
    if (!state_ptr) return;
    // The assets are gone by now, and with them what the blocks had.
    TEXTURE* defaults[] = {&state_ptr->default_texture, &state_ptr->default_diffuse_texture, &state_ptr->default_black_texture, &state_ptr->default_normal_texture, &state_ptr->default_cube_texture};
    for (u32 i = 0; i < sizeof(defaults) / sizeof(defaults[0]); ++i) renderer_texture_destroy(defaults[i]);
    for (u32 i = 0; i < state_ptr->block_count; ++i) yfree(state_ptr->blocks[i]);
    if (state_ptr->free_places) yfree(state_ptr->free_places);
    state_ptr = 0;
}

TEXTURE_HANDLE texture_acquire(const char* name) {
    return (TEXTURE_HANDLE){state_ptr ? asset_system_acquire(state_ptr->kind, name) : (ASSET_HANDLE){0}};
}

void texture_release(TEXTURE_HANDLE handle) {
    asset_system_release(handle.asset);
}

TEXTURE* texture_get(TEXTURE_HANDLE handle, E_TEXTURE_USE use) {
    TEXTURE* texture = state_ptr ? asset_system_value_get(handle.asset, state_ptr->kind) : 0;
    return texture ? texture : texture_system_get_default_for_use(use);
}

TEXTURE* texture_system_acquire(const char* name, b8 auto_release) {
    if (strings_equali(name, DEFAULT_TEXTURE_NAME)) return texture_system_get_default_texture();
    const TEXTURE_HANDLE handle = texture_acquire(name);
    if (!auto_release) asset_system_reference_add(handle.asset);
    return texture_get(handle, TEXTURE_USE_UNKNOWN);
}

void texture_system_release(const char* name) {
    if (state_ptr && !strings_equali(name, DEFAULT_TEXTURE_NAME)) asset_system_release(asset_system_find(state_ptr->kind, name));
}

void texture_system_wrap_internal(const char* name, u32 width, u32 height, u8 channel_count, b8 has_transparency, b8 is_writeable, void* internal_data, TEXTURE* out_texture) {
    TEXTURE* t = out_texture;
    t->id = INVALID_ID;
    t->type = TEXTURE_TYPE_2D;
    string_ncopy(t->name, name, TEXTURE_NAME_MAX_LENGTH);
    t->width = width;
    t->height = height;
    t->channel_count = channel_count;
    t->generation = INVALID_ID;
    t->flags |= has_transparency ? TEXTURE_FLAG_HAS_TRANSPARENCY : 0;
    t->flags |= is_writeable ? TEXTURE_FLAG_IS_WRITEABLE : 0;
    t->flags |= TEXTURE_FLAG_IS_WRAPPED;
    t->internal_data = internal_data;
}

b8 texture_system_set_internal(TEXTURE* t, void* internal_data) {
    if (t) {
        t->internal_data = internal_data;
        t->generation++;
        return true;
    }
    return false;
}

b8 texture_system_resize(TEXTURE* t, u32 width, u32 height, b8 regenerate_internal_data) {
    if (t) {
        if (!(t->flags & TEXTURE_FLAG_IS_WRITEABLE)) {
            PRINT_WARNING("texture_system_resize should not be called on textures that are not writeable.");
            return false;
        }
        t->width = width;
        t->height = height;
        // Only allow this for writeable textures that are not wrapped.
        // Wrapped textures can call texture_system_set_internal then call
        // this function to get the above parameter updates and a generation
        // update.
        if (!(t->flags & TEXTURE_FLAG_IS_WRAPPED) && regenerate_internal_data) {
            // Regenerate internals for the new size.
            renderer_texture_resize(t, width, height);
            return false;
        }
        t->generation++;
        return true;
    }
    return false;
}

#define RETURN_TEXT_PTR_OR_NULL(texture, func_name)                                              \
    if (state_ptr) {                                                                             \
        return &texture;                                                                         \
    }                                                                                            \
    PRINT_ERROR("%s called before texture system initialization! Null pointer returned.", func_name); \
    return 0;

TEXTURE* texture_system_get_default_texture(void) {
    RETURN_TEXT_PTR_OR_NULL(state_ptr->default_texture, "texture_system_get_default_texture");
}

TEXTURE* texture_system_get_default_diffuse_texture(void) {
    RETURN_TEXT_PTR_OR_NULL(state_ptr->default_diffuse_texture, "texture_system_get_default_diffuse_texture");
}


TEXTURE* texture_system_get_default_black_texture(void) {
    RETURN_TEXT_PTR_OR_NULL(state_ptr->default_black_texture, "texture_system_get_default_black_texture");
}

TEXTURE* texture_system_get_default_normal_texture(void) {
    RETURN_TEXT_PTR_OR_NULL(state_ptr->default_normal_texture, "texture_system_get_default_normal_texture");
}

TEXTURE* texture_system_get_default_cube_texture(void) {
    RETURN_TEXT_PTR_OR_NULL(state_ptr->default_cube_texture, "texture_system_get_default_cube_texture");
}

TEXTURE* texture_system_get_default_for_use(E_TEXTURE_USE use) {
    switch (use) {
        case TEXTURE_USE_MAP_DIFFUSE:
        case TEXTURE_USE_MAP_METALLIC_ROUGHNESS:
        case TEXTURE_USE_MAP_OCCLUSION:
            return texture_system_get_default_diffuse_texture();
        case TEXTURE_USE_MAP_NORMAL:
            return texture_system_get_default_normal_texture();
        case TEXTURE_USE_MAP_EMISSIVE:
            return texture_system_get_default_black_texture();
        case TEXTURE_USE_MAP_CUBEMAP:
            return texture_system_get_default_cube_texture();
        default:
            return texture_system_get_default_texture();
    }
}

void texture_system_stats_get(TEXTURE_SYSTEM_STATS* out_stats) {
    *out_stats = (TEXTURE_SYSTEM_STATS){0};
    if (!state_ptr) return;
    render_resources_lock();
    out_stats->loading_seconds = state_ptr->loading_seconds;
    for (u32 i = 0; i < state_ptr->block_count * TEXTURES_PER_BLOCK; ++i) {
        const TEXTURE* t = &state_ptr->blocks[i / TEXTURES_PER_BLOCK][i % TEXTURES_PER_BLOCK];
        if (t->id == INVALID_ID || !t->internal_data) continue;
        out_stats->count++;
        out_stats->compressed_count += t->format != TEXTURE_FORMAT_RGBA8;
        out_stats->bytes += texture_format_chain_size(t->format, t->width, t->height, YMAX(t->mip_levels, 1));
    }
    render_resources_unlock();
    u32 sky_count;
    out_stats->bytes += sky_system_picture_bytes(&sky_count);
    out_stats->count += sky_count;
}

static b8 create_default_textures(TEXTURE_SYSTEM_STATE* state) {
    if (!state) {
        PRINT_ERROR("Texture system state is NULL!");
        return false;
    }
    // NOTE: Create default texture, a 256x256 blue/white checkerboard pattern.
    // This is done in code to eliminate asset dependencies.
    PRINT_DEBUG("Creating default texture...");
    const u32 tex_dimension = 256;
    const u32 channels = 4;
    const u32 pixel_count = tex_dimension * tex_dimension;
    u8 pixels[262144];  // pixel_count * channels
    yset_memory(pixels, 255, sizeof(u8) * pixel_count * channels);

    // Each pixel.
    for (u64 row = 0; row < tex_dimension; ++row) {
        for (u64 col = 0; col < tex_dimension; ++col) {
            u64 index = (row * tex_dimension) + col;
            u64 index_bpp = index * channels;
            if (row % 2) {
                if (col % 2) {
                    pixels[index_bpp + 0] = 0;
                    pixels[index_bpp + 1] = 0;
                }
            } else {
                if (!(col % 2)) {
                    pixels[index_bpp + 0] = 0;
                    pixels[index_bpp + 1] = 0;
                }
            }
        }
    }
    string_ncopy(state->default_texture.name, DEFAULT_TEXTURE_NAME, TEXTURE_NAME_MAX_LENGTH);
    state->default_texture.width = tex_dimension;
    state->default_texture.height = tex_dimension;
    state->default_texture.channel_count = 4;
    state->default_texture.generation = INVALID_ID;
    state->default_texture.flags = 0;
    state->default_texture.type = TEXTURE_TYPE_2D;
    renderer_texture_create(pixels, &state->default_texture);
    // Manually set the texture generation to invalid since this is a default texture.
    state->default_texture.generation = INVALID_ID;

    // Diffuse texture.
#ifdef DEBUG_LOG
    PRINT_TRACE("Creating default diffuse texture...");
#endif
    u8 diff_pixels[16 * 16 * 4];
    // Default diffuse map is all white.
    yset_memory(diff_pixels, 255, sizeof(u8) * 16 * 16 * 4);
    string_ncopy(state->default_diffuse_texture.name, DEFAULT_DIFFUSE_TEXTURE_NAME, TEXTURE_NAME_MAX_LENGTH);
    state->default_diffuse_texture.width = 16;
    state->default_diffuse_texture.height = 16;
    state->default_diffuse_texture.channel_count = 4;
    state->default_diffuse_texture.generation = INVALID_ID;
    state->default_diffuse_texture.flags = 0;
    state->default_diffuse_texture.type = TEXTURE_TYPE_2D;
    renderer_texture_create(diff_pixels, &state->default_diffuse_texture);
    // Manually set the texture generation to invalid since this is a default texture.
    state->default_diffuse_texture.generation = INVALID_ID;
    // Black texture.
#ifdef DEBUG_LOG
    PRINT_TRACE("Creating default black texture...");
#endif
    u8 black_pixels[16 * 16 * 4];
    // All black, also its alpha.
    yset_memory(black_pixels, 0, sizeof(u8) * 16 * 16 * 4);
    string_ncopy(state->default_black_texture.name, DEFAULT_BLACK_TEXTURE_NAME, TEXTURE_NAME_MAX_LENGTH);
    state->default_black_texture.width = 16;
    state->default_black_texture.height = 16;
    state->default_black_texture.channel_count = 4;
    state->default_black_texture.generation = INVALID_ID;
    state->default_black_texture.flags = 0;
    state->default_black_texture.type = TEXTURE_TYPE_2D;
    renderer_texture_create(black_pixels, &state->default_black_texture);
    // Manually set the texture generation to invalid since this is a default texture.
    state->default_black_texture.generation = INVALID_ID;

    // Normal texture.
#ifdef DEBUG_LOG
    PRINT_TRACE("Creating default normal texture...");
#endif
    u8 normal_pixels[16 * 16 * 4];  // w * h * channels
    yset_memory(normal_pixels, 0, sizeof(u8) * 16 * 16 * 4);

    // Each pixel.
    for (u64 row = 0; row < 16; ++row) {
        for (u64 col = 0; col < 16; ++col) {
            u64 index = (row * 16) + col;
            u64 index_bpp = index * channels;
            // Set blue, z-axis by default and alpha.
            normal_pixels[index_bpp + 0] = 128;
            normal_pixels[index_bpp + 1] = 128;
            normal_pixels[index_bpp + 2] = 255;
            normal_pixels[index_bpp + 3] = 255;
        }
    }

    string_ncopy(state->default_normal_texture.name, DEFAULT_NORMAL_TEXTURE_NAME, TEXTURE_NAME_MAX_LENGTH);
    state->default_normal_texture.width = 16;
    state->default_normal_texture.height = 16;
    state->default_normal_texture.channel_count = 4;
    state->default_normal_texture.generation = INVALID_ID;
    state->default_normal_texture.flags = 0;
    state->default_normal_texture.type = TEXTURE_TYPE_2D;
    renderer_texture_create(normal_pixels, &state->default_normal_texture);
    // Manually set the texture generation to invalid since this is a default texture.
    state->default_normal_texture.generation = INVALID_ID;

    // Default cubemap texture (1x1x6 RGBA8 neutral sky/ground tone).
#ifdef DEBUG_LOG
    PRINT_TRACE("Creating default cubemap texture...");
#endif
    const u8 cube_pixels[6 * 4] = {
        128, 136, 148, 255, // +X right
        128, 136, 148, 255, // -X left
        160, 185, 220, 255, // +Y up (sky)
        70,  65,  60,  255, // -Y down (ground)
        128, 136, 148, 255, // +Z front
        128, 136, 148, 255  // -Z back
    };
    string_ncopy(state->default_cube_texture.name, DEFAULT_CUBE_TEXTURE_NAME, TEXTURE_NAME_MAX_LENGTH);
    state->default_cube_texture.width = 1;
    state->default_cube_texture.height = 1;
    state->default_cube_texture.channel_count = 4;
    state->default_cube_texture.generation = INVALID_ID;
    state->default_cube_texture.flags = 0;
    state->default_cube_texture.type = TEXTURE_TYPE_CUBE;
    renderer_texture_create(cube_pixels, &state->default_cube_texture);
    // Manually set the texture generation to invalid since this is a default texture.
    state->default_cube_texture.generation = INVALID_ID;

    return true;
}

