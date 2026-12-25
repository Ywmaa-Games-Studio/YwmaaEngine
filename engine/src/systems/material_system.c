#include "material_system.h"

#include "core/logger.h"
#include "core/ystring.h"
#include "data_structures/hashtable.h"
#include "math/ymath.h"
#include "renderer/renderer_frontend.h"
#include "renderer/ibl_baker.h"
#include "renderer/material_buffer.h"

#include "systems/texture_system.h"
#include "systems/resource_system.h"
#include "systems/shader_system.h"
#include "systems/light_system.h"

// enable debug logging for this file
//#define DEBUG_LOG 1
typedef struct MATERIAL_SHADER_UNIFORM_LOCATIONS {
    u16 projection;
    u16 view;
    u16 light_space_0;
    u16 light_space_1;
    u16 light_space_2;
    u16 light_space_3;
    u16 cascade_splits;
    u16 shadow_windows;
    u16 shadow_map;
    u16 env_cubemap;
    u16 irradiance_map;
    u16 prefilter_map;
    u16 brdf_lut;
    u16 pbr_params;
    u16 ambient_color;
    u16 view_position;
    u16 diffuse_texture;
    u16 specular_texture;
    u16 normal_texture;
    u16 model;
    u16 material_values;
    u32 render_mode;
    u16 dir_light;
} MATERIAL_SHADER_UNIFORM_LOCATIONS;

typedef struct UI_SHADER_UNIFORM_LOCATIONS {
    u16 projection;
    u16 view;
    u16 diffuse_color;
    u16 diffuse_texture;
    u16 model;
} UI_SHADER_UNIFORM_LOCATIONS;

typedef struct MATERIAL_VALUE {
    const char* name;
    u32 offset;
    /** @brief How many f32. */
    u32 count;
} MATERIAL_VALUE;

// The values of the built-in material, laid out like material_values in shader.wgsl. The numbers of its textures follow
// directly, as u32.
static const MATERIAL_VALUE builtin_values[] = {{"diffuse_color", 0, 4}, {"shininess", 16, 1}};
#define BUILTIN_VALUES_SIZE 20
#define BUILTIN_TEXTURE_COUNT 3
#define BUILTIN_DATA_SIZE (BUILTIN_VALUES_SIZE + BUILTIN_TEXTURE_COUNT * sizeof(u32))
STATIC_ASSERT(BUILTIN_DATA_SIZE == 32, "The size of material_values in shader.builtin.material.shadercfg.");

typedef struct MATERIAL_SYSTEM_STATE {
    MATERIAL_SYSTEM_CONFIG config;

    RENDER_MATERIAL_BUFFER values;
    /** @brief renderer_resources_revision_get() when the numbers of the textures were looked up. */
    u64 textures_revision;
    /** @brief No registered material from here on was ever used. */
    u32 registered_end;

    MATERIAL default_material;

    // Array of registered materials.
    MATERIAL* registered_materials;

    // Hashtable for material lookups.
    HASHTABLE registered_material_table;

    // Known locations for the material shader.
    MATERIAL_SHADER_UNIFORM_LOCATIONS material_locations;
    u32 material_shader_id;

    // Known locations for the UI shader.
    UI_SHADER_UNIFORM_LOCATIONS ui_locations;
    u32 ui_shader_id;

    // Active directional cascaded shadow map state.
    Matrice4 shadow_light_spaces[4];
    Vector4 shadow_cascade_splits;
    Vector4 shadow_windows[4];
    TEXTURE_MAP* shadow_map;

    // Active environment cubemaps and precomputed BRDF LUT for split-sum IBL.
    TEXTURE_MAP* env_cubemap;
    TEXTURE_MAP* irradiance_map;
    TEXTURE_MAP* prefilter_map;
    TEXTURE_MAP default_env_cubemap;
    TEXTURE brdf_lut_texture;
    TEXTURE_MAP brdf_lut_map;
    b8 brdf_lut_created;
} MATERIAL_SYSTEM_STATE;

typedef struct MATERIAL_REFERENCE {
    u64 reference_count;
    u32 handle;
    b8 auto_release;
} MATERIAL_REFERENCE;

static MATERIAL_SYSTEM_STATE* state_ptr = 0;

b8 create_default_material(MATERIAL_SYSTEM_STATE* state);
b8 load_material(MATERIAL_CONFIG config, MATERIAL* m);
void destroy_material(MATERIAL* m);

b8 material_system_init(u64* memory_requirement, void* state, void* config) {
    MATERIAL_SYSTEM_CONFIG* typed_config = (MATERIAL_SYSTEM_CONFIG*)config;
    if (typed_config->max_material_count == 0) {
        PRINT_ERROR("material_system_initialize - typed_config->max_material_count must be > 0.");
        return false;
    }

    // Block of memory will contain state structure, then block for array, then block for hashtable.
    u64 struct_requirement = sizeof(MATERIAL_SYSTEM_STATE);
    u64 array_requirement = sizeof(MATERIAL) * typed_config->max_material_count;
    u64 hashtable_requirement = sizeof(MATERIAL_REFERENCE) * typed_config->max_material_count;
    *memory_requirement = struct_requirement + array_requirement + hashtable_requirement;

    if (!state) {
        return true;
    }

    state_ptr = state;
    state_ptr->config = *typed_config;

    state_ptr->material_shader_id = INVALID_ID;
    state_ptr->material_locations.view = INVALID_ID_U16;
    state_ptr->material_locations.projection = INVALID_ID_U16;
    state_ptr->material_locations.light_space_0 = INVALID_ID_U16;
    state_ptr->material_locations.light_space_1 = INVALID_ID_U16;
    state_ptr->material_locations.light_space_2 = INVALID_ID_U16;
    state_ptr->material_locations.light_space_3 = INVALID_ID_U16;
    state_ptr->material_locations.cascade_splits = INVALID_ID_U16;
    state_ptr->material_locations.shadow_windows = INVALID_ID_U16;
    state_ptr->material_locations.shadow_map = INVALID_ID_U16;
    state_ptr->material_locations.env_cubemap = INVALID_ID_U16;
    state_ptr->material_locations.irradiance_map = INVALID_ID_U16;
    state_ptr->material_locations.prefilter_map = INVALID_ID_U16;
    state_ptr->material_locations.brdf_lut = INVALID_ID_U16;
    state_ptr->material_locations.pbr_params = INVALID_ID_U16;
    for (u32 c = 0; c < 4; ++c) {
        state_ptr->shadow_light_spaces[c] = Matrice4_identity();
    }
    state_ptr->shadow_cascade_splits = Vector4_zero();
    yzero_memory(state_ptr->shadow_windows, sizeof(state_ptr->shadow_windows));
    state_ptr->shadow_map = 0;
    state_ptr->env_cubemap = 0;
    state_ptr->irradiance_map = 0;
    state_ptr->prefilter_map = 0;
    yzero_memory(&state_ptr->default_env_cubemap, sizeof(TEXTURE_MAP));
    yzero_memory(&state_ptr->brdf_lut_texture, sizeof(TEXTURE));
    yzero_memory(&state_ptr->brdf_lut_map, sizeof(TEXTURE_MAP));
    state_ptr->brdf_lut_created = false;
    state_ptr->material_locations.diffuse_texture = INVALID_ID_U16;
    state_ptr->material_locations.specular_texture = INVALID_ID_U16;
    state_ptr->material_locations.normal_texture = INVALID_ID_U16;
    state_ptr->material_locations.ambient_color = INVALID_ID_U16;
    state_ptr->material_locations.model = INVALID_ID_U16;
    state_ptr->material_locations.material_values = INVALID_ID_U16;
    state_ptr->material_locations.render_mode = INVALID_ID_U16;

    state_ptr->ui_shader_id = INVALID_ID;
    state_ptr->ui_locations.diffuse_color = INVALID_ID_U16;
    state_ptr->ui_locations.diffuse_texture = INVALID_ID_U16;
    state_ptr->ui_locations.view = INVALID_ID_U16;
    state_ptr->ui_locations.projection = INVALID_ID_U16;
    state_ptr->ui_locations.model = INVALID_ID_U16;

    // The array block is after the state. Already allocated, so just set the pointer.
    void* array_block = state + struct_requirement;
    state_ptr->registered_materials = array_block;

    // Hashtable block is after array.
    void* hashtable_block = array_block + array_requirement;

    // Create a hashtable for MATERIAL lookups.
    hashtable_create(sizeof(MATERIAL_REFERENCE), typed_config->max_material_count, hashtable_block, false, &state_ptr->registered_material_table);

    // Fill the hashtable with invalid references to use as a default.
    MATERIAL_REFERENCE invalid_ref;
    invalid_ref.auto_release = false;
    invalid_ref.handle = INVALID_ID;  // Primary reason for needing default values.
    invalid_ref.reference_count = 0;
    hashtable_fill(&state_ptr->registered_material_table, &invalid_ref);

    // Invalidate all materials in the array.
    u32 count = state_ptr->config.max_material_count;
    for (u32 i = 0; i < count; ++i) {
        state_ptr->registered_materials[i].id = INVALID_ID;
        state_ptr->registered_materials[i].generation = INVALID_ID;
        state_ptr->registered_materials[i].internal_id = INVALID_ID;
        state_ptr->registered_materials[i].render_frame_number = INVALID_ID;
    }

    if (!create_default_material(state_ptr)) {
        PRINT_ERROR("Failed to create default material. Application cannot continue.");
        return false;
    }

    state_ptr->default_env_cubemap.use = TEXTURE_USE_MAP_CUBEMAP;
    state_ptr->default_env_cubemap.filter_minify = state_ptr->default_env_cubemap.filter_magnify = TEXTURE_FILTER_MODE_LINEAR;
    state_ptr->default_env_cubemap.repeat_u = state_ptr->default_env_cubemap.repeat_v = state_ptr->default_env_cubemap.repeat_w = TEXTURE_REPEAT_CLAMP_TO_EDGE;
    state_ptr->default_env_cubemap.texture = texture_system_get_default_cube_texture();
    if (!renderer_texture_map_resources_acquire(&state_ptr->default_env_cubemap)) {
        PRINT_ERROR("Unable to acquire resources for default environment cubemap.");
        return false;
    }

    // Split-sum GGX BRDF integration LUT.
    state_ptr->brdf_lut_texture.id = 0x7E000001u;
    state_ptr->brdf_lut_texture.type = TEXTURE_TYPE_2D;
    state_ptr->brdf_lut_texture.width = IBL_BRDF_LUT_SIZE;
    state_ptr->brdf_lut_texture.height = IBL_BRDF_LUT_SIZE;
    state_ptr->brdf_lut_texture.channel_count = 4;
    state_ptr->brdf_lut_texture.generation = 1;
    string_ncopy(state_ptr->brdf_lut_texture.name, "__ibl_brdf_lut__", TEXTURE_NAME_MAX_LENGTH);
    renderer_texture_create(ibl_brdf_lut_get(), &state_ptr->brdf_lut_texture);

    state_ptr->brdf_lut_map.use = TEXTURE_USE_UNKNOWN;
    state_ptr->brdf_lut_map.filter_minify = state_ptr->brdf_lut_map.filter_magnify = TEXTURE_FILTER_MODE_LINEAR;
    state_ptr->brdf_lut_map.repeat_u = state_ptr->brdf_lut_map.repeat_v = state_ptr->brdf_lut_map.repeat_w = TEXTURE_REPEAT_CLAMP_TO_EDGE;
    state_ptr->brdf_lut_map.texture = &state_ptr->brdf_lut_texture;
    if (!renderer_texture_map_resources_acquire(&state_ptr->brdf_lut_map)) {
        renderer_texture_destroy(&state_ptr->brdf_lut_texture);
        PRINT_ERROR("Unable to acquire resources for IBL BRDF LUT.");
        return false;
    }
    state_ptr->brdf_lut_created = true;

    // Get the uniform indices.
    // Save off the locations for known types for quick lookups.
    SHADER* s = shader_system_get("shader.builtin.material");
    state_ptr->material_shader_id = s->id;
    state_ptr->material_locations.projection = shader_system_uniform_index(s, "projection");
    state_ptr->material_locations.view = shader_system_uniform_index(s, "view");
    state_ptr->material_locations.light_space_0 = shader_system_uniform_index(s, "light_space_0");
    state_ptr->material_locations.light_space_1 = shader_system_uniform_index(s, "light_space_1");
    state_ptr->material_locations.light_space_2 = shader_system_uniform_index(s, "light_space_2");
    state_ptr->material_locations.light_space_3 = shader_system_uniform_index(s, "light_space_3");
    state_ptr->material_locations.cascade_splits = shader_system_uniform_index(s, "cascade_splits");
    state_ptr->material_locations.shadow_windows = shader_system_uniform_index(s, "shadow_windows");
    state_ptr->material_locations.shadow_map = shader_system_uniform_index(s, "shadow_map");
    state_ptr->material_locations.env_cubemap = shader_system_uniform_index(s, "env_cubemap");
    state_ptr->material_locations.irradiance_map = shader_system_uniform_index(s, "irradiance_map");
    state_ptr->material_locations.prefilter_map = shader_system_uniform_index(s, "prefilter_map");
    state_ptr->material_locations.brdf_lut = shader_system_uniform_index(s, "brdf_lut");
    state_ptr->material_locations.pbr_params = shader_system_uniform_index(s, "pbr_params");
    state_ptr->material_locations.ambient_color = shader_system_uniform_index(s, "ambient_color");
    state_ptr->material_locations.view_position = shader_system_uniform_index(s, "view_position");
    state_ptr->material_locations.diffuse_texture = shader_system_uniform_index(s, "diffuse_texture");
    state_ptr->material_locations.specular_texture = shader_system_uniform_index(s, "specular_texture");
    state_ptr->material_locations.normal_texture = shader_system_uniform_index(s, "normal_texture");
    state_ptr->material_locations.model = shader_system_uniform_index(s, "model");
    state_ptr->material_locations.material_values = shader_system_uniform_index(s, "material_values");
    state_ptr->material_locations.render_mode = shader_system_uniform_index(s, "mode");
    state_ptr->material_locations.dir_light = shader_system_uniform_index(s, "dir_light");

    s = shader_system_get("shader.builtin.ui");
    state_ptr->ui_shader_id = s->id;
    state_ptr->ui_locations.projection = shader_system_uniform_index(s, "projection");
    state_ptr->ui_locations.view = shader_system_uniform_index(s, "view");
    state_ptr->ui_locations.diffuse_color = shader_system_uniform_index(s, "diffuse_color");
    state_ptr->ui_locations.diffuse_texture = shader_system_uniform_index(s, "diffuse_texture");
    state_ptr->ui_locations.model = shader_system_uniform_index(s, "model");

    return true;
}

void material_system_shutdown(void* state) {
    MATERIAL_SYSTEM_STATE* s = (MATERIAL_SYSTEM_STATE*)state;
    if (s) {
        // Invalidate all materials in the array.
        u32 count = s->config.max_material_count;
        for (u32 i = 0; i < count; ++i) {
            if (s->registered_materials[i].id != INVALID_ID) {
                destroy_material(&s->registered_materials[i]);
            }
        }

        // Destroy the default material.
        destroy_material(&s->default_material);

        renderer_texture_map_resources_release(&s->default_env_cubemap);
        if (s->brdf_lut_created) {
            renderer_texture_map_resources_release(&s->brdf_lut_map);
            renderer_texture_destroy(&s->brdf_lut_texture);
            s->brdf_lut_created = false;
        }
    }

    state_ptr = 0;
}

MATERIAL* material_system_acquire(const char* name) {
    // Load material configuration from resource;
    RESOURCE material_resource;
    if (!resource_system_load(name, RESOURCE_TYPE_MATERIAL, 0, &material_resource)) {
        PRINT_ERROR("Failed to load material resource, returning nullptr.");
        return 0;
    }

    // Now acquire from loaded config.
    MATERIAL* m = NULL;
    if (material_resource.data) {
        m = material_system_acquire_from_config(*(MATERIAL_CONFIG*)material_resource.data);
    }

    // Clean up
    resource_system_unload(&material_resource);

    if (!m) {
        PRINT_ERROR("Failed to load material resource, returning nullptr.");
    }

    return m;
}

MATERIAL* material_system_acquire_from_config(MATERIAL_CONFIG config) {
    // Return default material.
    if (strings_equali(config.name, DEFAULT_MATERIAL_NAME)) {
        return &state_ptr->default_material;
    }

    MATERIAL_REFERENCE ref;
    if (state_ptr && hashtable_get(&state_ptr->registered_material_table, config.name, &ref)) {
        // This can only be changed the first time a material is loaded.
        if (ref.reference_count == 0) {
            ref.auto_release = config.auto_release;
        }
        ref.reference_count++;
        if (ref.handle == INVALID_ID) {
            // This means no material exists here. Find a free index first.
            u32 count = state_ptr->config.max_material_count;
            MATERIAL* m = 0;
            for (u32 i = 0; i < count; ++i) {
                if (state_ptr->registered_materials[i].id == INVALID_ID) {
                    // A free slot has been found. Use its index as the handle.
                    ref.handle = i;
                    m = &state_ptr->registered_materials[i];
                    state_ptr->registered_end = YMAX(state_ptr->registered_end, i + 1);
                    break;
                }
            }

            // Make sure an empty slot was actually found.
            if (!m || ref.handle == INVALID_ID) {
                PRINT_ERROR("material_system_acquire - Material system cannot hold anymore materials. Adjust configuration to allow more.");
                return 0;
            }

            // Create new material.
            if (!load_material(config, m)) {
                PRINT_ERROR("Failed to load material '%s'.", config.name);
                m->id = INVALID_ID;  // The slot is free again. It has no place in the buffer.
                return 0;
            }

            if (m->generation == INVALID_ID) {
                m->generation = 0;
            } else {
                m->generation++;
            }

            // Also use the handle as the material id.
            m->id = ref.handle;
#ifdef DEBUG_LOG
            PRINT_TRACE("Material '%s' does not yet exist. Created, and ref_count is now %i.", config.name, ref.reference_count);
#endif
        } else {
#ifdef DEBUG_LOG
            PRINT_TRACE("Material '%s' already exists, ref_count increased to %i.", config.name, ref.reference_count);
#endif
        }

        // Update the entry.
        hashtable_set(&state_ptr->registered_material_table, config.name, &ref);
        return &state_ptr->registered_materials[ref.handle];
    }

    // NOTE: This would only happen in the event something went wrong with the state.
    PRINT_ERROR("material_system_acquire_from_config failed to acquire material '%s'. Null pointer will be returned.", config.name);
    return 0;
}

void material_system_release(const char* name) {
    // Ignore release requests for the default material.
    if (strings_equali(name, DEFAULT_MATERIAL_NAME)) {
        return;
    }
    MATERIAL_REFERENCE ref;
    if (state_ptr && hashtable_get(&state_ptr->registered_material_table, name, &ref)) {
        if (ref.reference_count == 0) {
            PRINT_WARNING("Tried to release non-existent material: '%s'", name);
            return;
        }

        // Take a copy of the name since it would be wiped out if destroyed,
        // (as passed in name is generally a pointer to the actual material's name).
        char name_copy[MATERIAL_NAME_MAX_LENGTH];
        string_ncopy(name_copy, name, MATERIAL_NAME_MAX_LENGTH);

        ref.reference_count--;
        if (ref.reference_count == 0 && ref.auto_release) {
            MATERIAL* m = &state_ptr->registered_materials[ref.handle];

            // Destroy/reset material.
            destroy_material(m);

            // Reset the reference.
            ref.handle = INVALID_ID;
            ref.auto_release = false;
#ifdef DEBUG_LOG
            PRINT_TRACE("Released material '%s'., Material unloaded because reference count=0 and auto_release=true.", name_copy);
#endif
        } else {
#ifdef DEBUG_LOG
            PRINT_TRACE("Released material '%s', now has a reference count of '%i' (auto_release=%s).", name_copy, ref.reference_count, ref.auto_release ? "true" : "false");
#endif
        }

        // Update the entry.
        hashtable_set(&state_ptr->registered_material_table, name_copy, &ref);
    } else {
        PRINT_ERROR("material_system_release failed to release material '%s'.", name);
    }
}

MATERIAL* material_system_get_default(void) {
    if (state_ptr) {
        return &state_ptr->default_material;
    }

    PRINT_ERROR("material_system_get_default called before system is initialized.");
    return 0;
}

b8 material_system_value_set(MATERIAL* m, const char* name, const f32* numbers, u32 count) {
    for (u32 i = 0; i < sizeof(builtin_values) / sizeof(builtin_values[0]); ++i) {
        const MATERIAL_VALUE* value = &builtin_values[i];
        if (strings_equal(value->name, name) && value->count == count) {
            material_buffer_write(&state_ptr->values, m->place, value->offset, numbers, count * sizeof(f32));
            return true;
        }
    }
    PRINT_ERROR("Material '%s' has no value '%s' of %u numbers.", m->name, name, count);
    return false;
}

// Textures get new numbers when they finish loading or are replaced.
static void texture_numbers_write(MATERIAL* m) {
    const TEXTURE_MAP* maps[BUILTIN_TEXTURE_COUNT] = {&m->diffuse_map, &m->specular_map, &m->normal_map};
    u32 numbers[BUILTIN_TEXTURE_COUNT];
    for (u32 i = 0; i < BUILTIN_TEXTURE_COUNT; ++i) {
        numbers[i] = renderer_texture_number_get(maps[i]);
    }
    material_buffer_write(&state_ptr->values, m->place, BUILTIN_VALUES_SIZE, numbers, sizeof(numbers));
}

b8 material_system_upload(void) {
    const u64 revision = renderer_resources_revision_get();
    if (state_ptr->textures_revision != revision) {
        state_ptr->textures_revision = revision;
        texture_numbers_write(&state_ptr->default_material);
        for (u32 i = 0; i < state_ptr->registered_end; ++i) {
            if (state_ptr->registered_materials[i].id != INVALID_ID) {
                texture_numbers_write(&state_ptr->registered_materials[i]);
            }
        }
    }
    return renderer_material_buffer_update(&state_ptr->values);
}

#define MATERIAL_APPLY_OR_FAIL(expr)                  \
    if (!expr) {                                      \
        PRINT_ERROR("Failed to apply material: %s", expr); \
        return false;                                 \
    }

void material_system_shadow_state_set(const Matrice4* light_spaces, const Vector4* shadow_windows, const Vector4* cascade_splits, TEXTURE_MAP* shadow_map) {
    if (!state_ptr) {
        return;
    }
    if (light_spaces) {
        for (u32 c = 0; c < 4; ++c) {
            state_ptr->shadow_light_spaces[c] = light_spaces[c];
        }
    }
    if (shadow_windows) {
        ycopy_memory(state_ptr->shadow_windows, shadow_windows, sizeof(state_ptr->shadow_windows));
    }
    if (cascade_splits) {
        state_ptr->shadow_cascade_splits = *cascade_splits;
    }
    state_ptr->shadow_map = shadow_map;
}

void material_system_ibl_maps_set(TEXTURE_MAP* env_cubemap, TEXTURE_MAP* irradiance_map, TEXTURE_MAP* prefilter_map) {
    if (!state_ptr) {
        return;
    }
    state_ptr->env_cubemap = env_cubemap;
    state_ptr->irradiance_map = irradiance_map;
    state_ptr->prefilter_map = prefilter_map;
}

b8 material_system_apply_global(u32 shader_id,\
                    u64 renderer_frame_number,\
                    const RENDER_EYES* eyes,\
                    const Vector4* ambient_color,\
                    u32 render_mode) {
    SHADER* s = shader_system_get_by_id(shader_id);
    if (!s) {
        return false;
    }
    if (s->render_frame_number == renderer_frame_number) {
        return true;
    }
    if (shader_id == state_ptr->material_shader_id) {
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.projection, eyes->projections));
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.view, eyes->views));
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.light_space_0, &state_ptr->shadow_light_spaces[0]));
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.light_space_1, &state_ptr->shadow_light_spaces[1]));
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.light_space_2, &state_ptr->shadow_light_spaces[2]));
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.light_space_3, &state_ptr->shadow_light_spaces[3]));
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.cascade_splits, &state_ptr->shadow_cascade_splits));
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.shadow_windows, state_ptr->shadow_windows));
        if (state_ptr->shadow_map) {
            MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.shadow_map, state_ptr->shadow_map));
        }
        TEXTURE_MAP* env_map = (state_ptr->env_cubemap && state_ptr->env_cubemap->texture && state_ptr->env_cubemap->internal_data)
            ? state_ptr->env_cubemap
            : &state_ptr->default_env_cubemap;
        TEXTURE_MAP* irr_map = (state_ptr->irradiance_map && state_ptr->irradiance_map->texture && state_ptr->irradiance_map->internal_data)
            ? state_ptr->irradiance_map
            : env_map;
        TEXTURE_MAP* pref_map = (state_ptr->prefilter_map && state_ptr->prefilter_map->texture && state_ptr->prefilter_map->internal_data)
            ? state_ptr->prefilter_map
            : env_map;
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.env_cubemap, env_map));
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.irradiance_map, irr_map));
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.prefilter_map, pref_map));
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.brdf_lut, &state_ptr->brdf_lut_map));
        RENDERER_GRAPHICS_SETTINGS gfx = renderer_graphics_settings_get();
        Vector4 pbr_params = {{{gfx.pbr_enabled ? 1.0f : 0.0f, gfx.ibl_enabled ? 1.0f : 0.0f, gfx.ibl_intensity, gfx.debug_shadow_cascades ? 1.0f : 0.0f}}};
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.pbr_params, &pbr_params));
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.ambient_color, ambient_color));
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.view_position, eyes->positions));
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.render_mode, &render_mode));
        const DIRECTIONAL_LIGHT* dir_light = light_system_directional_light_get();
        const DIRECTIONAL_LIGHT_DATA no_light = {0};
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.dir_light, dir_light ? &dir_light->data : &no_light));
    } else if (shader_id == state_ptr->ui_shader_id) {
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->ui_locations.projection, eyes->projections));
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->ui_locations.view, eyes->views));
    } else {
        PRINT_ERROR("material_system_apply_global(): Unrecognized shader id '%d' ", shader_id);
        return false;
    }
    MATERIAL_APPLY_OR_FAIL(shader_system_apply_global());
    // Sync the frame number.
    s->render_frame_number = renderer_frame_number;
    return true;
}

b8 material_system_apply_instance(MATERIAL* m, b8 needs_update) {
    // Apply instance-level uniforms.
    MATERIAL_APPLY_OR_FAIL(shader_system_bind_instance(m->internal_id));
    if (needs_update) {
        if (m->shader_id == state_ptr->material_shader_id) {
            // Material shader. This is for draws one by one, multi-draw reads all of it from the material buffer.
            MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.material_values, material_buffer_read(&state_ptr->values, m->place)));
            MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.diffuse_texture, &m->diffuse_map));
            MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.specular_texture, &m->specular_map));
            MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.normal_texture, &m->normal_map));
        } else if (m->shader_id == state_ptr->ui_shader_id) {
            // UI shader
            MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->ui_locations.diffuse_color, material_buffer_read(&state_ptr->values, m->place)));
            MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->ui_locations.diffuse_texture, &m->diffuse_map));
        } else {
            PRINT_ERROR("material_system_apply_instance(): Unrecognized shader id '%d' on shader '%s'.", m->shader_id, m->name);
            return false;
        }
    }
    MATERIAL_APPLY_OR_FAIL(shader_system_apply_instance(needs_update));

    return true;
}

b8 material_system_apply_local(MATERIAL* m, const Matrice4* model) {
    if (m->shader_id == state_ptr->material_shader_id) {
        return shader_system_uniform_set_by_index(state_ptr->material_locations.model, model);
    } else if (m->shader_id == state_ptr->ui_shader_id) {
        return shader_system_uniform_set_by_index(state_ptr->ui_locations.model, model);
    }

    PRINT_ERROR("Unrecognized shader id '%d'", m->shader_id);
    return false;
}

void material_system_world_globals_get(
    const RENDER_EYES* eyes,
    const Vector4* ambient_color,
    u32 render_mode,
    RHI_MDI_WORLD_GLOBALS* out_globals) {
    if (!out_globals) {
        return;
    }
    yzero_memory(out_globals, sizeof(RHI_MDI_WORLD_GLOBALS));
    if (!state_ptr) {
        return;
    }
    if (eyes) {
        out_globals->eyes = *eyes;
    }
    for (u32 i = 0; i < 4; ++i) {
        out_globals->light_spaces[i] = state_ptr->shadow_light_spaces[i];
    }
    out_globals->cascade_splits = state_ptr->shadow_cascade_splits;
    ycopy_memory(out_globals->shadow_windows, state_ptr->shadow_windows, sizeof(out_globals->shadow_windows));
    if (ambient_color) {
        out_globals->ambient_color = *ambient_color;
    }
    out_globals->mode = (i32)render_mode;

    RENDERER_GRAPHICS_SETTINGS gfx = renderer_graphics_settings_get();
    out_globals->pbr_params = (Vector4){{{
        gfx.pbr_enabled ? 1.0f : 0.0f,
        gfx.ibl_enabled ? 1.0f : 0.0f,
        gfx.ibl_intensity,
        gfx.debug_shadow_cascades ? 1.0f : 0.0f}}};

    DIRECTIONAL_LIGHT* dir_light = light_system_directional_light_get();
    if (dir_light) {
        out_globals->dir_light_color = dir_light->data.color;
        out_globals->dir_light_direction = dir_light->data.direction;
    }

    out_globals->shadow_map = state_ptr->shadow_map;
    TEXTURE_MAP* env_map = (state_ptr->env_cubemap && state_ptr->env_cubemap->texture && state_ptr->env_cubemap->internal_data)
        ? state_ptr->env_cubemap
        : &state_ptr->default_env_cubemap;
    TEXTURE_MAP* irr_map = (state_ptr->irradiance_map && state_ptr->irradiance_map->texture && state_ptr->irradiance_map->internal_data)
        ? state_ptr->irradiance_map
        : env_map;
    TEXTURE_MAP* pref_map = (state_ptr->prefilter_map && state_ptr->prefilter_map->texture && state_ptr->prefilter_map->internal_data)
        ? state_ptr->prefilter_map
        : env_map;
    out_globals->env_cubemap = env_map;
    out_globals->irradiance_map = irr_map;
    out_globals->prefilter_map = pref_map;
    out_globals->brdf_lut = &state_ptr->brdf_lut_map;
}

void material_system_dump(void) {
    MATERIAL_REFERENCE* refs = (MATERIAL_REFERENCE*)state_ptr->registered_material_table.memory;
    for (u32 i = 0; i < state_ptr->registered_material_table.element_count; ++i) {
        MATERIAL_REFERENCE* r = &refs[i];
        if (r->reference_count > 0 || r->handle != INVALID_ID) {
            PRINT_DEBUG("Found material ref (handle/refCount): (%u/%u)", r->handle, r->reference_count);
            if (r->handle != INVALID_ID) {
                PRINT_TRACE("Material name: %s", state_ptr->registered_materials[r->handle].name);
            }
        }
    }
}

static b8 values_create(MATERIAL* m, const Vector4* diffuse_color, f32 shininess) {
    if (!material_buffer_acquire(&state_ptr->values, BUILTIN_DATA_SIZE, &m->place)) {
        PRINT_ERROR("There is no room left for the values of material '%s'.", m->name);
        return false;
    }
    // Its textures get their numbers with the next upload.
    state_ptr->textures_revision = 0;
    return material_system_value_set(m, "diffuse_color", diffuse_color->elements, 4) && material_system_value_set(m, "shininess", &shininess, 1);
}

b8 load_material(MATERIAL_CONFIG config, MATERIAL* m) {
    yzero_memory(m, sizeof(MATERIAL));

    // name
    string_ncopy(m->name, config.name, MATERIAL_NAME_MAX_LENGTH);

    m->shader_id = shader_system_get_id(config.shader_name);

    // Diffuse map
    // TODO: Make this configurable.
    // TODO: DRY
    m->diffuse_map.filter_minify = m->diffuse_map.filter_magnify = TEXTURE_FILTER_MODE_LINEAR;
    m->diffuse_map.repeat_u = m->diffuse_map.repeat_v = m->diffuse_map.repeat_w = TEXTURE_REPEAT_REPEAT;
    if (string_length(config.diffuse_map_name) > 0) {
        m->diffuse_map.use = TEXTURE_USE_MAP_DIFFUSE;
        m->diffuse_map.texture = texture_system_acquire(config.diffuse_map_name, true);
        if (!m->diffuse_map.texture) {
            // Configured, but not found.
            PRINT_WARNING("Unable to load diffuse texture '%s' for material '%s', using default.", config.diffuse_map_name, m->name);
            m->diffuse_map.texture = texture_system_get_default_texture();
        }
    } else {
        // This is done when a texture is not configured, as opposed to when it is configured and not found (above).
        m->diffuse_map.use = TEXTURE_USE_MAP_DIFFUSE;
        m->diffuse_map.texture = texture_system_get_default_diffuse_texture();
    }

    if (!renderer_texture_map_resources_acquire(&m->diffuse_map)) {
        PRINT_ERROR("Unable to acquire resources for diffuse texture map.");
        return false;
    }

    // Specular map
    // TODO: Make this configurable.
    m->specular_map.filter_minify = m->specular_map.filter_magnify = TEXTURE_FILTER_MODE_LINEAR;
    m->specular_map.repeat_u = m->specular_map.repeat_v = m->specular_map.repeat_w = TEXTURE_REPEAT_REPEAT;
    if (string_length(config.specular_map_name) > 0) {
        m->specular_map.use = TEXTURE_USE_MAP_SPECULAR;
        m->specular_map.texture = texture_system_acquire(config.specular_map_name, true);
        if (!m->specular_map.texture) {
            PRINT_WARNING("Unable to load specular texture '%s' for material '%s', using default.", config.specular_map_name, m->name);
            m->specular_map.texture = texture_system_get_default_specular_texture();
        }
    } else {
        // NOTE: Only set for clarity, as call to kzero_memory above does this already.
        m->specular_map.use = TEXTURE_USE_MAP_SPECULAR;
        m->specular_map.texture = texture_system_get_default_specular_texture();
    }
    if (!renderer_texture_map_resources_acquire(&m->specular_map)) {
        PRINT_ERROR("Unable to acquire resources for specular texture map.");
        return false;
    }

    // Normal map
    // TODO: Make this configurable.
    m->normal_map.filter_minify = m->normal_map.filter_magnify = TEXTURE_FILTER_MODE_LINEAR;
    m->normal_map.repeat_u = m->normal_map.repeat_v = m->normal_map.repeat_w = TEXTURE_REPEAT_REPEAT;
    if (string_length(config.normal_map_name) > 0) {
        m->normal_map.use = TEXTURE_USE_MAP_NORMAL;
        m->normal_map.texture = texture_system_acquire(config.normal_map_name, true);
        if (!m->normal_map.texture) {
            PRINT_WARNING("Unable to load normal texture '%s' for material '%s', using default.", config.normal_map_name, m->name);
            m->normal_map.texture = texture_system_get_default_normal_texture();
        }
    } else {
        // Use default
        m->normal_map.use = TEXTURE_USE_MAP_NORMAL;
        m->normal_map.texture = texture_system_get_default_normal_texture();
    }
    if (!renderer_texture_map_resources_acquire(&m->normal_map)) {
        PRINT_ERROR("Unable to acquire resources for normal texture map.");
        return false;
    }

    // TODO: other maps

    // Send it off to the renderer to acquire resources.
    SHADER* s = shader_system_get(config.shader_name);
    if (!s) {
        PRINT_ERROR("Unable to load material because its shader was not found: '%s'. This is likely a problem with the material asset.", config.shader_name);
        return false;
    }

    // Gather a list of pointers to texture maps;
    TEXTURE_MAP* maps[3] = {&m->diffuse_map, &m->specular_map, &m->normal_map};
    if (!renderer_shader_instance_resources_acquire(s, maps, &m->internal_id)) {
        PRINT_ERROR("Failed to acquire renderer resources for material '%s'.", m->name);
        return false;
    }

    return values_create(m, &config.diffuse_color, config.shiness);
}

void destroy_material(MATERIAL* m) {
#ifdef DEBUG_LOG
    PRINT_TRACE("Destroying material '%s'...", m->name);
#endif

    // Release texture references.
    if (m->diffuse_map.texture) {
        texture_system_release(m->diffuse_map.texture->name);
    }
    if (m->specular_map.texture) {
        texture_system_release(m->specular_map.texture->name);
    }

    if (m->normal_map.texture) {
        texture_system_release(m->normal_map.texture->name);
    }

    // Release texture map resources.
    renderer_texture_map_resources_release(&m->diffuse_map);
    renderer_texture_map_resources_release(&m->specular_map);
    renderer_texture_map_resources_release(&m->normal_map);

    // Release renderer resources.
    if (m->shader_id != INVALID_ID && m->internal_id != INVALID_ID) {
        renderer_shader_instance_resources_release(shader_system_get_by_id(m->shader_id), m->internal_id);
        m->shader_id = INVALID_ID;
    }

    material_buffer_release(&state_ptr->values, m->place, BUILTIN_DATA_SIZE);

    // Zero it out, invalidate IDs.
    yzero_memory(m, sizeof(MATERIAL));
    m->id = INVALID_ID;
    m->generation = INVALID_ID;
    m->internal_id = INVALID_ID;
    m->render_frame_number = INVALID_ID;
}

b8 create_default_material(MATERIAL_SYSTEM_STATE* state) {
    yzero_memory(&state->default_material, sizeof(MATERIAL));
    state->default_material.id = INVALID_ID;
    state->default_material.generation = INVALID_ID;
    string_ncopy(state->default_material.name, DEFAULT_MATERIAL_NAME, MATERIAL_NAME_MAX_LENGTH);

    state->default_material.diffuse_map.use = TEXTURE_USE_MAP_DIFFUSE;
    state->default_material.diffuse_map.texture = texture_system_get_default_texture();
    state->default_material.diffuse_map.filter_minify = state->default_material.diffuse_map.filter_magnify = TEXTURE_FILTER_MODE_LINEAR;
    state->default_material.diffuse_map.repeat_u = state->default_material.diffuse_map.repeat_v = state->default_material.diffuse_map.repeat_w = TEXTURE_REPEAT_REPEAT;
    if (!renderer_texture_map_resources_acquire(&state->default_material.diffuse_map)) {
        PRINT_ERROR("Unable to acquire resources for default diffuse texture map.");
        return false;
    }

    state->default_material.specular_map.use = TEXTURE_USE_MAP_SPECULAR;
    state->default_material.specular_map.texture = texture_system_get_default_specular_texture();
    state->default_material.specular_map.filter_minify = state->default_material.specular_map.filter_magnify = TEXTURE_FILTER_MODE_LINEAR;
    state->default_material.specular_map.repeat_u = state->default_material.specular_map.repeat_v = state->default_material.specular_map.repeat_w = TEXTURE_REPEAT_REPEAT;
    if (!renderer_texture_map_resources_acquire(&state->default_material.specular_map)) {
        PRINT_ERROR("Unable to acquire resources for default specular texture map.");
        return false;
    }

    state->default_material.normal_map.use = TEXTURE_USE_MAP_NORMAL;
    state->default_material.normal_map.texture = texture_system_get_default_normal_texture();
    state->default_material.normal_map.filter_minify = state->default_material.normal_map.filter_magnify = TEXTURE_FILTER_MODE_LINEAR;
    state->default_material.normal_map.repeat_u = state->default_material.normal_map.repeat_v = state->default_material.normal_map.repeat_w = TEXTURE_REPEAT_REPEAT;
    if (!renderer_texture_map_resources_acquire(&state->default_material.normal_map)) {
        PRINT_ERROR("Unable to acquire resources for default normal texture map.");
        return false;
    }

    TEXTURE_MAP* maps[3] = {&state->default_material.diffuse_map, &state->default_material.specular_map, &state->default_material.normal_map};

    SHADER* s = shader_system_get("shader.builtin.material");
    if (!renderer_shader_instance_resources_acquire(s, maps, &state->default_material.internal_id)) {
        PRINT_ERROR("Failed to acquire renderer resources for default texture. Application cannot continue.");
        return false;
    }

    // Make sure to assign the shader id.
    state->default_material.shader_id = s->id;

    const Vector4 white = Vector4_one();
    return values_create(&state->default_material, &white, 0.0f);
}
