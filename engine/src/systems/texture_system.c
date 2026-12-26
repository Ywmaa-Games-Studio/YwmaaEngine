#include "texture_system.h"

#include "core/logger.h"
#include "core/ystring.h"
#include "core/ymemory.h"
#include "data_structures/hashtable.h"

#include "renderer/renderer_frontend.h"

#include "systems/resource_system.h"
#include "systems/job_system.h"
#include "platform/platform.h"

// enable debug logging for this file
//#define DEBUG_LOG 1
typedef struct TEXTURE_SYSTEM_STATE {
    TEXTURE_SYSTEM_CONFIG config;
    TEXTURE default_texture;
    TEXTURE default_diffuse_texture;
    TEXTURE default_black_texture;
    TEXTURE default_normal_texture;
    TEXTURE default_cube_texture;

    // Array of registered textures.
    TEXTURE* registered_textures;

    // Hashtable for texture lookups.
    HASHTABLE registered_texture_table;

    // Per-slot monotonic async load token (0 = no active load) to drop stale uploads after release/reuse.
    u64* slot_load_tokens;
    u64 next_load_token;

    // Loading, for texture_system_stats_get().
    u32 loading_count;
    f64 loading_start_time;
    f32 loading_seconds;
} TEXTURE_SYSTEM_STATE;

typedef struct TEXTURE_REFERENCE {
    u64 reference_count;
    u32 handle;
    b8 auto_release;
} TEXTURE_REFERENCE;

// Also used as result_data from job.
typedef struct TEXTURE_LOAD_PARAMS {
    char* resource_name;
    u32 slot_id;
    u64 load_token;
    TEXTURE temp_texture;
    u32 current_generation;
    RESOURCE image_resource;
} TEXTURE_LOAD_PARAMS;

static TEXTURE_SYSTEM_STATE* state_ptr = 0;
static b8 create_default_textures(TEXTURE_SYSTEM_STATE* state);
static void destroy_default_textures(TEXTURE_SYSTEM_STATE* state);
static b8 load_texture(const char* texture_name, u32 slot_id, TEXTURE* t);
static b8 load_cube_textures(const char* name, TEXTURE* t);
static void destroy_texture(TEXTURE* t);
static b8 process_texture_reference(const char* name, E_TEXTURE_TYPE type, i8 reference_diff, b8 auto_release, b8 skip_load, u32* out_texture_id);

b8 texture_system_init(u64* memory_requirement, void* state, void* config) {
    TEXTURE_SYSTEM_CONFIG* typed_config = (TEXTURE_SYSTEM_CONFIG*)config;
    if (typed_config->max_texture_count == 0) {
        PRINT_ERROR("texture_system_initialize - typed_config->max_texture_count must be > 0.");
        return false;
    }

    // Single block layout: state struct, texture array, reference hashtable, per-slot load tokens.
    u64 struct_req = get_aligned(sizeof(TEXTURE_SYSTEM_STATE), 8);
    u64 array_req = get_aligned(sizeof(TEXTURE) * typed_config->max_texture_count, 8);
    u64 table_req = get_aligned(sizeof(TEXTURE_REFERENCE) * typed_config->max_texture_count, 8);
    u64 tokens_req = sizeof(u64) * typed_config->max_texture_count;
    *memory_requirement = struct_req + array_req + table_req + tokens_req;
    if (!state) {
        return true;
    }

    u8* base = (u8*)state;
    state_ptr = (TEXTURE_SYSTEM_STATE*)base;
    state_ptr->config = *typed_config;
    state_ptr->loading_count = 0;
    state_ptr->loading_seconds = 0;
    state_ptr->next_load_token = 1ULL;

    u8* array_block = base + struct_req;
    state_ptr->registered_textures = (TEXTURE*)array_block;

    u8* hashtable_block = array_block + array_req;
    state_ptr->slot_load_tokens = (u64*)(hashtable_block + table_req);
    yzero_memory(state_ptr->slot_load_tokens, tokens_req);

    // Create a hashtable for texture lookups.
    hashtable_create(sizeof(TEXTURE_REFERENCE), typed_config->max_texture_count, hashtable_block, false, &state_ptr->registered_texture_table);

    // Fill the hashtable with invalid references to use as a default.
    TEXTURE_REFERENCE invalid_ref;
    invalid_ref.auto_release = false;
    invalid_ref.handle = INVALID_ID;  // Primary reason for needing default values.
    invalid_ref.reference_count = 0;
    hashtable_fill(&state_ptr->registered_texture_table, &invalid_ref);

    // Invalidate all textures in the array.
    u32 count = state_ptr->config.max_texture_count;
    for (u32 i = 0; i < count; ++i) {
        state_ptr->registered_textures[i].id = INVALID_ID;
        state_ptr->registered_textures[i].generation = INVALID_ID;
        state_ptr->registered_textures[i].internal_data = NULL;
    }

    // Create default textures for use in the system.
    create_default_textures(state_ptr);

    return true;
}

void texture_system_shutdown(void* state) {
    if (state_ptr) {
        // Destroy all loaded textures.
        for (u32 i = 0; i < state_ptr->config.max_texture_count; ++i) {
            TEXTURE* t = &state_ptr->registered_textures[i];
            if (t->generation != INVALID_ID) {
                renderer_texture_destroy(t);
            }
        }

        destroy_default_textures(state_ptr);

        state_ptr = 0;
    }
}

TEXTURE* texture_system_acquire(const char* name, b8 auto_release) {
    // Return default texture, but warn about it since this should be returned via get_default_texture();
    // TODO: Check against other default texture names?
    if (strings_equali(name, DEFAULT_TEXTURE_NAME)) {
        PRINT_WARNING("texture_system_acquire called for default texture. Use texture_system_get_default_texture for texture 'default'.");
        return &state_ptr->default_texture;
    }

    u32 id = INVALID_ID;
    // NOTE: Increments reference count, or creates new entry.
    if (!process_texture_reference(name, TEXTURE_TYPE_2D, 1, auto_release, false, &id)) {
        PRINT_ERROR("texture_system_acquire failed to obtain a new texture id.");
        return 0;
    }
    return &state_ptr->registered_textures[id];
}

TEXTURE* texture_system_acquire_cube(const char* name, b8 auto_release) {
    // Return default texture, but warn about it since this should be returned via get_default_texture();
    // TODO: Check against other default texture names?
    if (strings_equali(name, DEFAULT_TEXTURE_NAME)) {
        PRINT_WARNING("texture_system_acquire_cube called for default texture. Use texture_system_get_default_texture for texture 'default'.");
        return &state_ptr->default_texture;
    }

    u32 id = INVALID_ID;
    // NOTE: Increments reference count, or creates new entry.
    if (!process_texture_reference(name, TEXTURE_TYPE_CUBE, 1, auto_release, false, &id)) {
        PRINT_ERROR("texture_system_acquire_cube failed to obtain a new texture id.");
        return 0;
    }

    return &state_ptr->registered_textures[id];
}

TEXTURE* texture_system_aquire_writeable(const char* name, u32 width, u32 height, u8 channel_count, b8 has_transparency) {
    u32 id = INVALID_ID;
    // NOTE: Wrapped textures are never auto-released because it means that thier
    // resources are created and managed somewhere within the renderer internals.
    if (!process_texture_reference(name, TEXTURE_TYPE_2D, 1, false, true, &id)) {
        PRINT_ERROR("texture_system_aquire_writeable failed to obtain a new texture id.");
        return 0;
    }

    TEXTURE* t = &state_ptr->registered_textures[id];
    t->id = id;
    t->type = TEXTURE_TYPE_2D;
    string_ncopy(t->name, name, TEXTURE_NAME_MAX_LENGTH);
    t->width = width;
    t->height = height;
    t->channel_count = channel_count;
    t->generation = INVALID_ID;
    t->flags |= has_transparency ? TEXTURE_FLAG_HAS_TRANSPARENCY : 0;
    t->flags |= TEXTURE_FLAG_IS_WRITEABLE;
    t->internal_data = 0;
    renderer_texture_create_writeable(t);
    return t;
}

void texture_system_release(const char* name) {
    // Ignore release requests for the default texture.
    // TODO: Check against other default texture names as well?
    if (strings_equali(name, DEFAULT_TEXTURE_NAME)) {
        return;
    }
    u32 id = INVALID_ID;
    // NOTE: Decrement the reference count.
    if (!process_texture_reference(name, TEXTURE_TYPE_2D, -1, false, false, &id)) {
        PRINT_ERROR("texture_system_release failed to release texture '%s' properly.", name);
    }
}

void texture_system_wrap_internal(const char* name, u32 width, u32 height, u8 channel_count, b8 has_transparency, b8 is_writeable, b8 register_texture, void* internal_data, TEXTURE* out_texture) {
    u32 id = INVALID_ID;
    TEXTURE* t = 0;
    if (register_texture) {
        // NOTE: Wrapped textures are never auto-released because it means that their
        // resources are created and managed somewhere within the renderer internals.
        if (!process_texture_reference(name, TEXTURE_TYPE_2D, 1, false, true, &id)) {
            PRINT_ERROR("texture_system_wrap_internal failed to obtain a new texture id.");
            return;
        }
        t = &state_ptr->registered_textures[id];
    } else {
        if (out_texture) {
            t = out_texture;
        } else {
            t = yallocate_aligned(sizeof(TEXTURE), 8, MEMORY_TAG_TEXTURE);
            #ifdef DEBUG_LOG
            // PRINT_TRACE("texture_system_wrap_internal created texture '%s', but not registering, resulting in an allocation. It is up to the caller to free this memory.", name);
            #endif
        }
    }

    t->id = id;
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

b8 texture_system_write_data(TEXTURE* t, u32 offset, u32 size, void* data) {
    if (t) {
        renderer_texture_write_data(t, offset, size, data);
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
    if (!state_ptr) {
        return;
    }
    out_stats->loading_seconds = state_ptr->loading_seconds;
    for (u32 i = 0; i < state_ptr->config.max_texture_count; ++i) {
        const TEXTURE* t = &state_ptr->registered_textures[i];
        if (t->id == INVALID_ID || !t->internal_data || t->flags & TEXTURE_FLAG_IS_WRITEABLE) {
            continue;
        }
        out_stats->count++;
        out_stats->compressed_count += t->format != TEXTURE_FORMAT_RGBA8;
        out_stats->bytes += texture_format_chain_size(t->format, t->width, t->height, YMAX(t->mip_levels, 1)) * (t->type == TEXTURE_TYPE_CUBE ? 6 : 1);
    }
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

static void destroy_default_textures(TEXTURE_SYSTEM_STATE* state) {
    if (state) {
        destroy_texture(&state->default_texture);
        destroy_texture(&state->default_diffuse_texture);
        destroy_texture(&state->default_black_texture);
        destroy_texture(&state->default_normal_texture);
        destroy_texture(&state->default_cube_texture);
    }
}

static b8 load_cube_textures(const char* name, TEXTURE* t) {
    RESOURCE sky;
    if (!resource_system_load(name, RESOURCE_TYPE_SKY, 0, &sky)) return false;
    const SKY_CONFIG* config = sky.data;
    u8* pixels = 0;
    u64 image_size = 0;
    for (u8 i = 0; i < 6; ++i) {
        IMAGE_RESOURCE_PARAMS params = {0};
        params.flip_y = false;
        params.generate_mips = false;

        RESOURCE img_resource;
        if (!resource_system_load(config->faces[i], RESOURCE_TYPE_IMAGE, &params, &img_resource)) {
            PRINT_ERROR("load_cube_textures() - Failed to load image resource for texture '%s'", config->faces[i]);
            if (pixels) yfree(pixels);
            resource_system_unload(&sky);
            return false;
        }

        IMAGE_RESOURCE_DATA* resource_data = img_resource.data;
        if (!pixels) {
            t->width = resource_data->width;
            t->height = resource_data->height;
            t->channel_count = resource_data->channel_count;
            t->flags = 0;
            t->generation = 0;
            // Take a copy of the name.
            string_ncopy(t->name, name, TEXTURE_NAME_MAX_LENGTH);

            image_size = t->width * t->height * t->channel_count;
            // NOTE: no need for transparency in cube maps, so not checking for it.

            pixels = yallocate(sizeof(u8) * image_size * 6, MEMORY_TAG_ARRAY);
        } else {
            // Verify all textures are the same size.
            if (t->width != resource_data->width || t->height != resource_data->height || t->channel_count != resource_data->channel_count) {
                PRINT_ERROR("load_cube_textures - All textures must be the same resolution and bit depth.");
                resource_system_unload(&img_resource);
                resource_system_unload(&sky);
                yfree(pixels);
                return false;
            }
        }

        // Copy to the relevant portion of the array.
        ycopy_memory(pixels + image_size * i, resource_data->pixels, image_size);

        // Clean up data.
        resource_system_unload(&img_resource);
    }

    // Acquire internal texture resources and upload to GPU.
    renderer_texture_create(pixels, t);

    yfree(pixels);
    resource_system_unload(&sky);
    return true;
}

static void texture_load_ended(void) {
    if (state_ptr && state_ptr->loading_count > 0 && --state_ptr->loading_count == 0) {
        state_ptr->loading_seconds += (f32)(platform_get_absolute_time() - state_ptr->loading_start_time);
    }
}

static void texture_load_job_success(void* params) {
    TEXTURE_LOAD_PARAMS* texture_params = (TEXTURE_LOAD_PARAMS*)params;

    const b8 is_current = state_ptr &&
                          texture_params->load_token != 0ULL &&
                          texture_params->slot_id < state_ptr->config.max_texture_count &&
                          state_ptr->slot_load_tokens[texture_params->slot_id] == texture_params->load_token &&
                          state_ptr->registered_textures[texture_params->slot_id].id == texture_params->slot_id;
    if (!is_current) {
        PRINT_TRACE("Discarding stale async texture load for '%s' (slot %u).",
                    texture_params->resource_name ? texture_params->resource_name : "<null>",
                    texture_params->slot_id);
        texture_load_ended();
        if (texture_params->image_resource.data) {
            resource_system_unload(&texture_params->image_resource);
        }
        if (texture_params->resource_name) {
            yfree(texture_params->resource_name);
            texture_params->resource_name = 0;
        }
        return;
    }

    state_ptr->slot_load_tokens[texture_params->slot_id] = 0ULL;
    TEXTURE* target = &state_ptr->registered_textures[texture_params->slot_id];

    // This also handles the GPU upload. Can't be jobified until the renderer is multithreaded.
    IMAGE_RESOURCE_DATA* resource_data = (IMAGE_RESOURCE_DATA*)texture_params->image_resource.data;
    renderer_texture_create(resource_data->pixels, &texture_params->temp_texture);

    // Take a copy of the old texture.
    TEXTURE old = *target;

    // Assign the temp texture to the slot, preserving the slot id.
    *target = texture_params->temp_texture;
    target->id = old.id;

    // Destroy the old texture.
    renderer_texture_destroy(&old);
    yzero_memory(&old, sizeof(TEXTURE));

    if (texture_params->current_generation == INVALID_ID) {
        target->generation = 0;
    } else {
        target->generation = texture_params->current_generation + 1;
    }

    PRINT_TRACE("Successfully loaded texture '%s'.", texture_params->resource_name);
    texture_load_ended();

    // Clean up data.
    resource_system_unload(&texture_params->image_resource);
    if (texture_params->resource_name) {
        yfree(texture_params->resource_name);
        texture_params->resource_name = 0;
    }
}

static void texture_load_job_fail(void* params) {
    TEXTURE_LOAD_PARAMS* texture_params = (TEXTURE_LOAD_PARAMS*)params;

    if (state_ptr &&
        texture_params->load_token != 0ULL &&
        texture_params->slot_id < state_ptr->config.max_texture_count &&
        state_ptr->slot_load_tokens[texture_params->slot_id] == texture_params->load_token) {
        state_ptr->slot_load_tokens[texture_params->slot_id] = 0ULL;
    }

    PRINT_ERROR("Failed to load texture '%s'.", texture_params->resource_name);
    texture_load_ended();

    if (texture_params->image_resource.data) {
        resource_system_unload(&texture_params->image_resource);
    }
    if (texture_params->resource_name) {
        yfree(texture_params->resource_name);
        texture_params->resource_name = 0;
    }
}

static b8 texture_load_job_start(void* params, void* result_data) {
    TEXTURE_LOAD_PARAMS* load_params = (TEXTURE_LOAD_PARAMS*)params;

    IMAGE_RESOURCE_PARAMS resource_params = {0};
    resource_params.flip_y = true;
    resource_params.generate_mips = true;
    resource_params.format = renderer_texture_format_get();

    b8 result = resource_system_load(load_params->resource_name, RESOURCE_TYPE_IMAGE, &resource_params, &load_params->image_resource);

    IMAGE_RESOURCE_DATA* resource_data = load_params->image_resource.data;
    if (!result || !resource_data) {
        ycopy_memory(result_data, load_params, sizeof(TEXTURE_LOAD_PARAMS));
        return false;
    }

    // Use a temporary texture to load into (never touch slot memory or state_ptr from the worker thread).
    load_params->temp_texture.width = resource_data->width;
    load_params->temp_texture.height = resource_data->height;
    load_params->temp_texture.channel_count = resource_data->channel_count;
    load_params->temp_texture.mip_levels = (u8)resource_data->mip_levels;
    load_params->temp_texture.format = resource_data->format;

    // Take a copy of the name.
    string_ncopy(load_params->temp_texture.name, load_params->resource_name, TEXTURE_NAME_MAX_LENGTH);
    load_params->temp_texture.generation = INVALID_ID;
    load_params->temp_texture.flags |= resource_data->has_transparency ? TEXTURE_FLAG_HAS_TRANSPARENCY : 0;

    // NOTE: The load params are also used as the result data here, only the image_resource field is populated now.
    ycopy_memory(result_data, load_params, sizeof(TEXTURE_LOAD_PARAMS));

    return result;
}

static b8 load_texture(const char* texture_name, u32 slot_id, TEXTURE* t) {
    // Kick off a texture loading job. Only handles loading from disk
    // to CPU. GPU upload is handled after completion of this job.
    u64 token = state_ptr->next_load_token++;
    if (token == 0ULL) {
        token = state_ptr->next_load_token++;
    }
    state_ptr->slot_load_tokens[slot_id] = token;

    TEXTURE_LOAD_PARAMS params;
    params.resource_name = string_duplicate(texture_name);
    params.slot_id = slot_id;
    params.load_token = token;
    params.image_resource = (RESOURCE){0};
    params.current_generation = t->generation;
    params.temp_texture = (TEXTURE){0};
    // Mark slot generation invalid on the main thread before submitting so workers never mutate slot state.
    t->generation = INVALID_ID;

    if (state_ptr->loading_count++ == 0) {
        state_ptr->loading_start_time = platform_get_absolute_time();
    }
    JOB_INFO job = job_create(texture_load_job_start, texture_load_job_success, texture_load_job_fail, &params, sizeof(TEXTURE_LOAD_PARAMS), sizeof(TEXTURE_LOAD_PARAMS));
    job_system_submit(job);
    return true;
}

static void destroy_texture(TEXTURE* t) {
    if (state_ptr && t && t->id < state_ptr->config.max_texture_count) {
        state_ptr->slot_load_tokens[t->id] = 0ULL;
    }

    // Clean up backend resources.
    renderer_texture_destroy(t);

    yzero_memory(t->name, sizeof(char) * TEXTURE_NAME_MAX_LENGTH);
    yzero_memory(t, sizeof(TEXTURE));
    t->id = INVALID_ID;
    t->generation = INVALID_ID;
}

static b8 process_texture_reference(const char* name, E_TEXTURE_TYPE type, i8 reference_diff, b8 auto_release, b8 skip_load, u32* out_texture_id) {
    *out_texture_id = INVALID_ID;
    if (state_ptr) {
        TEXTURE_REFERENCE ref;
        if (hashtable_get(&state_ptr->registered_texture_table, name, &ref)) {
            // If the reference count starts off at zero, one of two things can be
            // true. If incrementing references, this means the entry is new. If
            // decrementing, then the texture doesn't exist _if_ not auto-releasing.
            if (ref.reference_count == 0 && reference_diff > 0) {
                if (reference_diff > 0) {
                    // This can only be changed the first time a texture is loaded.
                    ref.auto_release = auto_release;
                } else {
                    if (ref.auto_release) {
                        PRINT_WARNING("Tried to release non-existent texture: '%s'", name);
                        return false;
                    } else {
                        PRINT_WARNING("Tried to release a texture where autorelease=false, but references was already 0.");
                        // Still count this as a success, but warn about it.
                        return true;
                    }
                }
            }

            ref.reference_count += reference_diff;

            // Take a copy of the name since it would be wiped out if destroyed,
            // (as passed in name is generally a pointer to the actual texture's name).
            char name_copy[TEXTURE_NAME_MAX_LENGTH];
            string_ncopy(name_copy, name, TEXTURE_NAME_MAX_LENGTH);

            // If decrementing, this means a release.
            if (reference_diff < 0) {
                // Check if the reference count has reached 0. If it has, and the reference
                // is set to auto-release, destroy the texture.
                if (ref.reference_count == 0 && ref.auto_release) {
                    TEXTURE* t = &state_ptr->registered_textures[ref.handle];

                    // Destroy/reset texture.
                    destroy_texture(t);

                    // Reset the reference.
                    ref.handle = INVALID_ID;
                    ref.auto_release = false;
#ifdef DEBUG_LOG
                    PRINT_TRACE("Released texture '%s'., Texture unloaded because reference count=0 and auto_release=true.", name_copy);
#endif
                } else {
#ifdef DEBUG_LOG
                    PRINT_TRACE("Released texture '%s', now has a reference count of '%i' (auto_release=%s).", name_copy, ref.reference_count, ref.auto_release ? "true" : "false");
#endif
                }

            } else {
                // Incrementing. Check if the handle is new or not.
                if (ref.handle == INVALID_ID) {
                    // This means no texture exists here. Find a free index first.
                    u32 count = state_ptr->config.max_texture_count;

                    for (u32 i = 0; i < count; ++i) {
                        if (state_ptr->registered_textures[i].id == INVALID_ID) {
                            // A free slot has been found. Use its index as the handle.
                            ref.handle = i;
                            *out_texture_id = i;
                            break;
                        }
                    }

                    // An empty slot was not found, bleat about it and boot out.
                    if (*out_texture_id == INVALID_ID) {
                        PRINT_ERROR("process_texture_reference - Texture system cannot hold anymore textures. Adjust configuration to allow more.");
                        return false;
                    } else {
                        TEXTURE* t = &state_ptr->registered_textures[ref.handle];
                        t->type = type;
                        // Create new texture.
                        if (skip_load) {
#ifdef DEBUG_LOG
                            PRINT_TRACE("Load skipped for texture '%s'. This is expected behaviour.");
#endif
                        } else {
                            t->id = ref.handle;
                            if (type == TEXTURE_TYPE_CUBE) {
                                if (!load_cube_textures(name, t)) {
                                    t->id = INVALID_ID;
                                    *out_texture_id = INVALID_ID;
                                    PRINT_ERROR("Failed to load cube texture '%s'.", name);
                                    return false;
                                }
                            } else {
                                if (!load_texture(name, ref.handle, t)) {
                                    t->id = INVALID_ID;
                                    *out_texture_id = INVALID_ID;
                                    PRINT_ERROR("Failed to load texture '%s'.", name);
                                    return false;
                                }
                            }
                        }
#ifdef DEBUG_LOG
                        PRINT_TRACE("Texture '%s' does not yet exist. Created, and ref_count is now %i.", name, ref.reference_count);
#endif
                    }
                } else {
                    *out_texture_id = ref.handle;
#ifdef DEBUG_LOG
                    PRINT_TRACE("Texture '%s' already exists, ref_count increased to %i.", name, ref.reference_count);
#endif
                }
            }

            // Either way, update the entry.
            hashtable_set(&state_ptr->registered_texture_table, name_copy, &ref);
            return true;
        }

        // NOTE: This would only happen in the event something went wrong with the state.
        PRINT_ERROR("process_texture_reference failed to acquire id for name '%s'. INVALID_ID returned.", name);
        return false;
    }

    PRINT_ERROR("process_texture_reference called before texture system is initialized.");
    return false;
}
