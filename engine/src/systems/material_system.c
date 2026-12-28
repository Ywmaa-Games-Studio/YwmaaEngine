#include "material_system.h"

#include "core/engine.h"
#include "core/logger.h"
#include "core/ymemory.h"
#include "core/ystring.h"
#include "math/ymath.h"
#include "platform/platform.h"
#include "renderer/renderer_frontend.h"
#include "renderer/render_commands.h"
#include "renderer/render_extract.h"
#include "renderer/ibl_baker.h"
#include "renderer/material_buffer.h"
#include "resources/loaders/loader_utils.h"
#include "resources/loaders/material_loader.h"

#include "systems/asset_system.h"
#include "systems/material_shader_system.h"
#include "systems/texture_system.h"
#include "systems/resource_system.h"
#include "systems/shader_system.h"
#include "systems/light_system.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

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
    u16 light_options;
    u16 ambient_color;
    u16 view_position;
    u16 time;
    u16 model;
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

/** @brief Where MATERIAL_CONFIG has the values of the built-in shader. */
typedef struct MATERIAL_CONFIG_VALUE {
    const char* name;
    u32 offset;
    /** @brief How many f32. */
    u32 count;
} MATERIAL_CONFIG_VALUE;

#define CONFIG_VALUE(name, count) {#name, offsetof(MATERIAL_CONFIG, name), count}
static const MATERIAL_CONFIG_VALUE config_values[] = {
    CONFIG_VALUE(albedo, 4), CONFIG_VALUE(emissive, 3), CONFIG_VALUE(emissive_strength, 1), CONFIG_VALUE(metallic, 1),
    CONFIG_VALUE(roughness, 1), CONFIG_VALUE(roughness_range, 2), CONFIG_VALUE(normal_scale, 1), CONFIG_VALUE(occlusion, 1)};

typedef struct MATERIAL_SYSTEM_STATE {
    MATERIAL_SYSTEM_CONFIG config;

    RENDER_MATERIAL_BUFFER values;
    /** @brief renderer_resources_revision_get() when the numbers of the textures were looked up. */
    u64 textures_revision;
    /** @brief No registered material from here on was ever used. */
    u32 registered_end;

    MATERIAL default_material;
    MATERIAL placeholder_material;
    u32 kind;

    /** @brief See material_system_shadow_revision_get(). */
    u64 shadow_revision;
    /** @brief See material_system_revision_get(). */
    u64 revision;
    /** @brief See material_system_moves_revision_get(). */
    u64 moves_revision;
    /** @brief See material_system_has_animated_shadows(). */
    b8 has_animated_shadows;
    /** @brief What shaders get as the time, in seconds. */
    f32 time;

    // Array of registered materials.
    MATERIAL* registered_materials;

    // Known locations for the material shader.
    MATERIAL_SHADER_UNIFORM_LOCATIONS material_locations;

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
    f32 sky_brightness;
    TEXTURE_MAP default_env_cubemap;
    TEXTURE brdf_lut_texture;
    TEXTURE_MAP brdf_lut_map;
    b8 brdf_lut_created;
} MATERIAL_SYSTEM_STATE;

static MATERIAL_SYSTEM_STATE* state_ptr = 0;
// See material_system_fixed_time_set().
static f32 fixed_time = -1.0f;

static b8 fixed_material_create(MATERIAL* m, const char* name, Vector4 albedo);
static b8 load_material(const MATERIAL_CONFIG* config, MATERIAL* m);
static void destroy_material(MATERIAL* m);
static void material_clear(MATERIAL* m);

//START Materials as assets
typedef struct MATERIAL_LOADED {
    RESOURCE file;
    b8 has_file;
} MATERIAL_LOADED;

static b8 material_asset_load(ASSET_LOAD* load) {
    MATERIAL_LOADED* loaded = load->data;
    resource_sources_add(load, load->name, 0);
    loaded->has_file = resource_system_load(load->name, RESOURCE_TYPE_MATERIAL, 0, &loaded->file);
    return loaded->has_file;
}

// A new one each time: pictures that are under way are still drawn with the old one.
static void* material_asset_finish(ASSET_LOAD* load, void* old_value) {
    const MATERIAL* old = old_value;
    const MATERIAL_LOADED* loaded = load->data;
    u32 place = 0;
    while (place < state_ptr->config.max_material_count && state_ptr->registered_materials[place].id != INVALID_ID) ++place;
    if (place == state_ptr->config.max_material_count) {
        PRINT_ERROR("There is no room for more than %u materials.", place);
        return 0;
    }
    MATERIAL* m = &state_ptr->registered_materials[place];
    if (!load_material(loaded->file.data, m)) {
        PRINT_ERROR("Failed to load material '%s'.", load->name);
        material_clear(m);
        return 0;
    }
    m->id = place;
    m->generation = 0;
    for (u32 i = 0; old && i < old->map_count; ++i) asset_system_part_reload(old->textures[i].asset);
    state_ptr->registered_end = YMAX(state_ptr->registered_end, place + 1);
    state_ptr->revision++;
    return m;
}

// Also when its shader is wrong: the shader is read again when it changes, and then the material can be used.
static E_ASSET_USABLE material_asset_usable(void* value) {
    const MATERIAL* m = value;
    return m->is_ready && !m->is_outline_pending ? ASSET_USABLE_YES : ASSET_USABLE_LATER;
}

static void material_asset_discard(void* data) {
    MATERIAL_LOADED* loaded = data;
    if (loaded->has_file) resource_system_unload(&loaded->file);
}

static void material_unused(const void* data) {
    destroy_material(*(MATERIAL* const*)data);
}

static void material_asset_destroy(void* value) {
    const MATERIAL* m = value;
    // Another one is drawn in its place from now on.
    state_ptr->revision++;
    if (material_has_own_shadow(m)) state_ptr->shadow_revision++;
    render_retire_add(material_unused, &value, sizeof(value));
}

static const char* const material_extensions[] = {".y_material", 0};
static const ASSET_KIND material_kind = {
    .name = "material",
    .folder = "materials",
    .extensions = material_extensions,
    .data_size = sizeof(MATERIAL_LOADED),
    .uses_gpu = true,
    .load = material_asset_load,
    .finish = material_asset_finish,
    .usable = material_asset_usable,
    .discard = material_asset_discard,
    .destroy = material_asset_destroy};
//END Materials as assets

b8 material_system_init(u64* memory_requirement, void* state, void* config) {
    MATERIAL_SYSTEM_CONFIG* typed_config = (MATERIAL_SYSTEM_CONFIG*)config;
    if (typed_config->max_material_count == 0) {
        PRINT_ERROR("material_system_initialize - typed_config->max_material_count must be > 0.");
        return false;
    }

    // Block of memory will contain state structure, then block for array.
    u64 struct_requirement = sizeof(MATERIAL_SYSTEM_STATE);
    u64 array_requirement = sizeof(MATERIAL) * typed_config->max_material_count;
    *memory_requirement = struct_requirement + array_requirement;

    if (!state) {
        return true;
    }

    state_ptr = state;
    state_ptr->config = *typed_config;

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
    state_ptr->sky_brightness = 1.0f;
    state_ptr->material_locations.light_options = INVALID_ID_U16;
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
    state_ptr->material_locations.time = INVALID_ID_U16;
    state_ptr->material_locations.ambient_color = INVALID_ID_U16;
    state_ptr->material_locations.model = INVALID_ID_U16;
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

    // Invalidate all materials in the array.
    u32 count = state_ptr->config.max_material_count;
    for (u32 i = 0; i < count; ++i) {
        material_clear(&state_ptr->registered_materials[i]);
    }

    const MATERIAL_SHADER_VERSION* builtin = material_shader_get(MATERIAL_SHADER_BUILTIN);
    if (!builtin) {
        PRINT_ERROR("The material system needs the built-in material's shader, which a world view loads.");
        return false;
    }

    state_ptr->ui_shader_id = shader_system_get("shader.builtin.ui")->id;

    if (!fixed_material_create(&state_ptr->default_material, DEFAULT_MATERIAL_NAME, Vector4_one()) ||
        !fixed_material_create(&state_ptr->placeholder_material, "placeholder", (Vector4){{{0.5f, 0.5f, 0.5f, 1.0f}}})) {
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
    SHADER* s = shader_system_get_by_id(builtin->world_shader);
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
    state_ptr->material_locations.light_options = shader_system_uniform_index(s, "light_options");
    state_ptr->material_locations.ambient_color = shader_system_uniform_index(s, "ambient_color");
    state_ptr->material_locations.view_position = shader_system_uniform_index(s, "view_position");
    state_ptr->material_locations.time = shader_system_uniform_index(s, "time");
    state_ptr->material_locations.model = shader_system_uniform_index(s, "model");
    state_ptr->material_locations.render_mode = shader_system_uniform_index(s, "mode");
    state_ptr->material_locations.dir_light = shader_system_uniform_index(s, "dir_light");

    s = shader_system_get_by_id(state_ptr->ui_shader_id);
    state_ptr->ui_locations.projection = shader_system_uniform_index(s, "projection");
    state_ptr->ui_locations.view = shader_system_uniform_index(s, "view");
    state_ptr->ui_locations.diffuse_color = shader_system_uniform_index(s, "diffuse_color");
    state_ptr->ui_locations.diffuse_texture = shader_system_uniform_index(s, "diffuse_texture");
    state_ptr->ui_locations.model = shader_system_uniform_index(s, "model");

    state_ptr->kind = asset_system_kind_add(&material_kind);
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

        destroy_material(&s->default_material);
        destroy_material(&s->placeholder_material);

        renderer_texture_map_resources_release(&s->default_env_cubemap);
        if (s->brdf_lut_created) {
            renderer_texture_map_resources_release(&s->brdf_lut_map);
            renderer_texture_destroy(&s->brdf_lut_texture);
            s->brdf_lut_created = false;
        }
    }
    // They were loaded by the world's view, which is gone by now, but the materials needed them.
    material_shaders_shutdown();

    state_ptr = 0;
}

MATERIAL_HANDLE material_acquire(const char* name) {
    if (!state_ptr || !name || strings_equali(name, DEFAULT_MATERIAL_NAME)) return (MATERIAL_HANDLE){0};
    return (MATERIAL_HANDLE){asset_system_acquire(state_ptr->kind, name)};
}

void material_release(MATERIAL_HANDLE handle) {
    asset_system_release(handle.asset);
}

MATERIAL* material_get(MATERIAL_HANDLE handle) {
    return state_ptr ? asset_system_value_get(handle.asset, state_ptr->kind) : 0;
}

MATERIAL* material_system_acquire(const char* name) {
    if (name && strings_equali(name, DEFAULT_MATERIAL_NAME)) return material_system_get_default();
    const MATERIAL_HANDLE handle = material_acquire(name);
    asset_system_wait(handle.asset);
    MATERIAL* m = material_get(handle);
    if (!m) material_release(handle);
    return m;
}

void material_system_release(const char* name) {
    if (state_ptr && !strings_equali(name, DEFAULT_MATERIAL_NAME)) asset_system_release(asset_system_find(state_ptr->kind, name));
}

MATERIAL* material_system_get_placeholder(void) {
    return state_ptr ? &state_ptr->placeholder_material : 0;
}

MATERIAL* material_system_get_default(void) {
    if (state_ptr) {
        return &state_ptr->default_material;
    }

    PRINT_ERROR("material_system_get_default called before system is initialized.");
    return 0;
}

// UI materials have the values of the built-in shader too. Theirs only reads the color, which is the first one.
static const MATERIAL_SHADER_VERSION* version_get(const MATERIAL* m) {
    return material_shader_get(m->shader_id == state_ptr->ui_shader_id ? MATERIAL_SHADER_BUILTIN : m->material_shader);
}

// The built-in shader has its values and textures in the config itself, with any look.
static b8 is_custom(const MATERIAL* m) {
    return m->config && material_config_is_custom(m->config);
}

// Remembers a value for a shader that can be read again, or may not be there yet. False if the built-in shader has no such value.
static b8 config_value_set(MATERIAL* m, const char* name, const f32* numbers, const f64* converted, u32 count) {
    if (is_custom(m)) {
        material_config_custom_value_set(m->config, name, converted, count);
        return true;
    }
    for (u32 i = 0; i < sizeof(config_values) / sizeof(config_values[0]); ++i) {
        if (!strings_equal(config_values[i].name, name) || config_values[i].count != count) continue;
        ycopy_memory((u8*)m->config + config_values[i].offset, numbers, count * sizeof(f32));
        return true;
    }
    return false;
}

// The color of the outline and how wide it is, behind the author's values.
static Vector4 outline_read(const MATERIAL* m, const MATERIAL_SHADER_INFO* info) {
    Vector4 outline;
    ycopy_memory(&outline, (const u8*)material_buffer_read(&state_ptr->values, m->place) + info->outline_offset, sizeof(outline));
    return outline;
}

// The outline can follow one of the values, and what is drawn gets larger by both.
static void move_max_update(MATERIAL* m, const MATERIAL_SHADER_INFO* info) {
    f32 move_max = 0.0f;
    m->outline_width = 0.0f;
    if (info && !info->is_picture && m->shader_id != state_ptr->ui_shader_id) {
        const void* data = material_buffer_read(&state_ptr->values, m->place);
        Vector4 outline = outline_read(m, info);
        if (!m->is_outline_own && outline.w != material_shader_outline_width(info, data)) {
            outline.w = material_shader_outline_width(info, data);
            material_buffer_write(&state_ptr->values, m->place, info->outline_offset, &outline, sizeof(outline));
        }
        // What is see-through is drawn in its own order, where an outline has no place.
        if (m->alpha != MATERIAL_ALPHA_BLEND) m->outline_width = outline.w;
        // In corners it goes up to twice as far.
        move_max = material_shader_move_max(info, data) + 2.0f * m->outline_width;
    }
    if (m->move_max != move_max) state_ptr->moves_revision++;
    m->move_max = move_max;
}

// "outline" and "outline_color", which every material has.
static b8 outline_value_set(MATERIAL* m, b8 is_color, const f32* numbers) {
    const f32 width = is_color ? 0.0f : YMAX(numbers[0], 0.0f);
    if (m->config && is_color) {
        ycopy_memory(m->config->outline_color.elements, numbers, sizeof(m->config->outline_color));
        m->config->has_outline_color = true;
    } else if (m->config) {
        m->config->outline = width;
    }
    const MATERIAL_SHADER_VERSION* version = m->is_bound ? version_get(m) : 0;
    if (!version) return true;
    Vector4 outline = outline_read(m, &version->info);
    if (is_color) {
        ycopy_memory(outline.elements, numbers, 3 * sizeof(f32));
        u32 flags;
        ycopy_memory(&flags, (const u8*)material_buffer_read(&state_ptr->values, m->place) + version->info.flags_offset, sizeof(flags));
        flags |= MATERIAL_FLAG_OUTLINE_COLOR;
        material_buffer_write(&state_ptr->values, m->place, version->info.flags_offset, &flags, sizeof(flags));
    } else {
        outline.w = width;
        m->is_outline_own = true;
    }
    material_buffer_write(&state_ptr->values, m->place, version->info.outline_offset, &outline, sizeof(outline));
    move_max_update(m, &version->info);
    return true;
}

b8 material_system_value_set(MATERIAL* m, const char* name, const f32* numbers, u32 count) {
    if (strings_equal(name, "outline") && count == 1) return outline_value_set(m, false, numbers);
    if (strings_equal(name, "outline_color") && (count == 3 || count == 4)) return outline_value_set(m, true, numbers);
    const b8 is_cutoff = strings_equal(name, "alpha_cutoff") && count == 1;
    const MATERIAL_SHADER_VERSION* version = m->is_bound ? version_get(m) : 0;
    const MATERIAL_SHADER_VALUE* value = version && !is_cutoff ? material_shader_value_find(&version->info, name) : 0;
    const b8 is_known = is_cutoff || !version || (value && value->numbers_per_element * value->element_count == count);
    if (!is_known || count == 0 || count > MATERIAL_SHADER_MAX_NUMBERS) {
        PRINT_ERROR("Material '%s' has no value '%s' of %u numbers.", m->name, name, count);
        return false;
    }

    f64 converted[MATERIAL_SHADER_MAX_NUMBERS];
    for (u32 i = 0; i < count; ++i) converted[i] = numbers[i];
    if (m->config && is_cutoff) m->config->alpha_cutoff = numbers[0];
    if (m->config && !is_cutoff && !config_value_set(m, name, numbers, converted, count)) {
        PRINT_ERROR("Material '%s' has no value '%s' of %u numbers.", m->name, name, count);
        return false;
    }
    if (!version) return true;

    const u32 size = version->info.values_size;
    const u8* old = material_buffer_read(&state_ptr->values, m->place);
    u8* data = yallocate_aligned(size, 16, MEMORY_TAG_MATERIAL_INSTANCE);
    ycopy_memory(data, old, size);
    if (is_cutoff) {
        ycopy_memory(data + version->info.alpha_cutoff_offset, numbers, sizeof(f32));
    } else {
        material_shader_value_write(value, converted, data);
    }
    // Any value of an author's shader could move the holes or the vertices.
    const b8 is_in_shadow = material_has_own_shadow(m) && (is_custom(m) || is_cutoff || strings_equal(name, "albedo"));
    if (is_in_shadow && memcmp(old, data, size) != 0) state_ptr->shadow_revision++;
    material_buffer_write(&state_ptr->values, m->place, 0, data, size);
    yfree(data);
    move_max_update(m, &version->info);
    return true;
}

u64 material_system_revision_get(void) {
    const RENDER_EXTRACT_FRAME* active = render_extract_active_get();
    if (active && active->materials.valid) return active->materials.revision;
    return state_ptr ? state_ptr->revision : 0;
}

f32 material_system_time_get(void) {
    const RENDER_EXTRACT_FRAME* active = render_extract_active_get();
    if (active && active->materials.valid) return active->materials.time;
    return state_ptr ? state_ptr->time : 0.0f;
}

u64 material_system_moves_revision_get(void) {
    return state_ptr ? state_ptr->moves_revision : 0;
}

b8 material_system_has_animated_shadows(void) {
    const RENDER_EXTRACT_FRAME* active = render_extract_active_get();
    if (active && active->materials.valid) return active->materials.has_animated_shadows;
    return state_ptr && state_ptr->has_animated_shadows;
}

void material_system_fixed_time_set(f32 time) {
    fixed_time = time;
}

MATERIAL* material_system_drawn_get(MATERIAL* m) {
    // Those for UI and for the whole picture can't be used in a world.
    return m && m->is_ready && m->material_shader != INVALID_ID && !m->is_picture ? m : &state_ptr->default_material;
}

u64 material_system_shadow_revision_get(void) {
    const RENDER_EXTRACT_FRAME* active = render_extract_active_get();
    if (active && active->materials.valid) return active->materials.shadow_revision;
    return state_ptr ? state_ptr->shadow_revision : 0;
}

// Textures get new numbers when they finish loading or are replaced.
static void texture_numbers_write(MATERIAL* m) {
    if (!m->is_bound || m->map_count == 0) return;
    u32 numbers[MATERIAL_MAX_TEXTURES];
    for (u32 i = 0; i < m->map_count; ++i) {
        numbers[i] = renderer_texture_number_get(&m->maps[i]);
    }
    material_buffer_write(&state_ptr->values, m->place, version_get(m)->info.values_size, numbers, m->map_count * sizeof(u32));
}

static const RENDER_MATERIAL_BUFFER* material_buffer_active_get(void) {
    const RENDER_EXTRACT_FRAME* active = render_extract_active_get();
    if (active && active->materials.valid && active->materials.buffer) {
        return active->materials.buffer;
    }
    return &state_ptr->values;
}

static void textures_numbers_refresh_if_needed(void) {
    const u64 revision = renderer_resources_revision_get();
    if (state_ptr->textures_revision != revision) {
        state_ptr->textures_revision = revision;
        texture_numbers_write(&state_ptr->default_material);
        texture_numbers_write(&state_ptr->placeholder_material);
        for (u32 i = 0; i < state_ptr->registered_end; ++i) {
            if (state_ptr->registered_materials[i].id != INVALID_ID) {
                texture_numbers_write(&state_ptr->registered_materials[i]);
            }
        }
    }
}

void material_system_extract_snapshot(RENDER_EXTRACT_MATERIAL_SNAPSHOT* dst) {
    if (!dst || !state_ptr) {
        return;
    }
    textures_numbers_refresh_if_needed();
    render_extract_copy_materials(dst, &state_ptr->values, state_ptr->shadow_revision);
    dst->revision = state_ptr->revision;
    dst->time = state_ptr->time;
    dst->has_animated_shadows = state_ptr->has_animated_shadows;
}

b8 material_system_upload(void) {
    const RENDER_EXTRACT_FRAME* active = render_extract_active_get();
    if (active && active->materials.valid && active->materials.buffer) {
        return renderer_material_buffer_update(active->materials.buffer);
    }
    textures_numbers_refresh_if_needed();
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

void material_system_ibl_maps_set(TEXTURE_MAP* env_cubemap, TEXTURE_MAP* irradiance_map, TEXTURE_MAP* prefilter_map, f32 brightness) {
    if (!state_ptr) {
        return;
    }
    state_ptr->env_cubemap = env_cubemap;
    state_ptr->irradiance_map = irradiance_map;
    state_ptr->prefilter_map = prefilter_map;
    state_ptr->sky_brightness = brightness;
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
        // Another shader may have been in use since.
        return shader_system_apply_global();
    }
    if (shader_id != state_ptr->ui_shader_id) {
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
        Vector4 light_options = {{{gfx.ibl_enabled ? 1.0f : 0.0f, gfx.ibl_intensity * state_ptr->sky_brightness, gfx.debug_shadow_cascades ? 1.0f : 0.0f, 0.0f}}};
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.light_options, &light_options));
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.ambient_color, ambient_color));
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.view_position, eyes->positions));
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.render_mode, &render_mode));
        const DIRECTIONAL_LIGHT* dir_light = light_system_directional_light_get();
        const DIRECTIONAL_LIGHT_DATA no_light = {0};
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.dir_light, dir_light ? &dir_light->data : &no_light));
        const f32 time = material_system_time_get();
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->material_locations.time, &time));
    } else {
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->ui_locations.projection, eyes->projections));
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->ui_locations.view, eyes->views));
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
        const RENDER_MATERIAL_BUFFER* values = material_buffer_active_get();
        if (m->shader_id == state_ptr->ui_shader_id) {
            MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->ui_locations.diffuse_color, material_buffer_read(values, m->place)));
            MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(state_ptr->ui_locations.diffuse_texture, &m->maps[MATERIAL_MAP_ALBEDO]));
        } else {
            // This is for draws one by one, multi-draw reads all of it from the material buffer.
            const u16 location = version_get(m)->world_values_location;
            MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(location, material_buffer_read(values, m->place)));
            for (u32 i = 0; i < m->map_count; ++i) {
                MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index((u16)(location + 1 + i), &m->maps[i]));
            }
        }
    }
    MATERIAL_APPLY_OR_FAIL(shader_system_apply_instance(needs_update));

    return true;
}

b8 material_system_apply_values(MATERIAL* m, u16 location) {
    MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(location, material_buffer_read(material_buffer_active_get(), m->place)));
    for (u32 i = 0; i < m->map_count; ++i) {
        MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index((u16)(location + 1 + i), &m->maps[i]));
    }
    return true;
}

// For draws one by one with a shader that has the material's values and textures from a location on.
static b8 values_apply(MATERIAL* m, u32 instance, u16 location, u32* frame_number, u64 renderer_frame_number) {
    const b8 needs_update = *frame_number != (u32)renderer_frame_number;
    MATERIAL_APPLY_OR_FAIL(shader_system_bind_instance(instance));
    if (needs_update && !material_system_apply_values(m, location)) return false;
    MATERIAL_APPLY_OR_FAIL(shader_system_apply_instance(needs_update));
    *frame_number = (u32)renderer_frame_number;
    return true;
}

b8 material_system_apply_shadow_global(u32 material_shader, u32 variant, const Matrice4* light_space, Vector3 view_position) {
    const MATERIAL_SHADOW_SHADER* locations = material_shadow_shader_get(material_shader_get(material_shader), variant);
    MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(locations->light_space, light_space));
    MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(locations->view_position, &view_position));
    const f32 time = material_system_time_get();
    MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(locations->time, &time));
    MATERIAL_APPLY_OR_FAIL(shader_system_apply_global());
    return true;
}

b8 material_system_apply_shadow(MATERIAL* m, u64 renderer_frame_number, const Matrice4* to_light, const Matrice4* model) {
    if (m->shadow_internal_id == INVALID_ID) return false;
    const MATERIAL_SHADOW_SHADER* shadow = material_shadow_shader_get(version_get(m), m->variant);
    if (!values_apply(m, m->shadow_internal_id, shadow->values, &m->shadow_frame_number, renderer_frame_number)) return false;
    MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(shadow->model, to_light));
    MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(shadow->world, model));
    return true;
}

b8 material_system_apply_pick_global(u32 material_shader, const Matrice4* projection, const Matrice4* view) {
    const MATERIAL_PICK_SHADER* pick = &material_shader_get(material_shader)->pick;
    const f32 time = material_system_time_get();
    MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(pick->projection, projection));
    MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(pick->view, view));
    MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(pick->time, &time));
    MATERIAL_APPLY_OR_FAIL(shader_system_apply_global());
    return true;
}

b8 material_system_apply_pick(MATERIAL* m, u64 renderer_frame_number, const Matrice4* model, Vector3 id_color) {
    if (m->pick_internal_id == INVALID_ID) return false;
    const MATERIAL_PICK_SHADER* pick = &version_get(m)->pick;
    if (!values_apply(m, m->pick_internal_id, pick->values, &m->pick_frame_number, renderer_frame_number)) return false;
    const Vector4 color = {{{id_color.x, id_color.y, id_color.z, 1.0f}}};
    MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(pick->model, model));
    MATERIAL_APPLY_OR_FAIL(shader_system_uniform_set_by_index(pick->id_color, &color));
    return true;
}

b8 material_system_apply_local(MATERIAL* m, const Matrice4* model) {
    const b8 is_ui = m->shader_id == state_ptr->ui_shader_id;
    return shader_system_uniform_set_by_index(is_ui ? state_ptr->ui_locations.model : state_ptr->material_locations.model, model);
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
    out_globals->time = material_system_time_get();

    RENDERER_GRAPHICS_SETTINGS gfx = renderer_graphics_settings_get();
    out_globals->light_options = (Vector4){{{
        gfx.ibl_enabled ? 1.0f : 0.0f,
        gfx.ibl_intensity * state_ptr->sky_brightness,
        gfx.debug_shadow_cascades ? 1.0f : 0.0f,
        0.0f}}};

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

// Without a name, the texture is one that changes nothing.
static b8 map_create(TEXTURE_MAP* map, TEXTURE_HANDLE* out_texture, E_TEXTURE_USE use, const char* texture_name, const char* material_name) {
    // TODO: Make this configurable.
    map->filter_minify = map->filter_magnify = TEXTURE_FILTER_MODE_LINEAR;
    map->repeat_u = map->repeat_v = map->repeat_w = TEXTURE_REPEAT_REPEAT;
    map->use = use;
    map->texture = use == TEXTURE_USE_MAP_NORMAL ? texture_system_get_default_normal_texture() : texture_system_get_default_diffuse_texture();
    if (texture_name[0]) {
        // If it can't be loaded, the log says so, and the renderer shows the default one for this use.
        *out_texture = texture_acquire(texture_name);
        map->texture = texture_get(*out_texture, use);
    }
    if (!renderer_texture_map_resources_acquire(map)) {
        PRINT_ERROR("Unable to acquire resources for a texture map of material '%s'.", material_name);
        return false;
    }
    return true;
}

//START Binding a material to a version of its shader
static const MATERIAL_CUSTOM_VALUE* custom_value_find(const MATERIAL_CONFIG* config, const char* name) {
    for (u32 i = 0; i < config->custom_value_count; ++i) {
        if (strings_equal(config->custom_values[i].name, name)) return &config->custom_values[i];
    }
    return 0;
}

// Says what a .y_material file has that its shader can't use.
static void custom_values_check(const MATERIAL_CONFIG* config, const MATERIAL_SHADER_INFO* info) {
    for (u32 i = 0; i < config->custom_value_count; ++i) {
        const MATERIAL_CUSTOM_VALUE* custom = &config->custom_values[i];
        const MATERIAL_SHADER_VALUE* value = material_shader_value_find(info, custom->name);
        b8 is_texture = false;
        for (u32 t = 0; t < info->texture_count; ++t) is_texture = is_texture || strings_equal(info->textures[t].name, custom->name);
        if (is_texture && custom->number_count > 0) {
            PRINT_WARNING("Material '%s': '%s' has to be a texture.", config->name, custom->name);
        } else if (value && custom->number_count != value->numbers_per_element * value->element_count) {
            PRINT_WARNING("Material '%s': '%s' needs %u numbers.", config->name, custom->name, value->numbers_per_element * value->element_count);
        } else if (!value && !is_texture) {
            PRINT_WARNING("Material '%s': its shader '%s' has no '%s'.", config->name, config->shader_name, custom->name);
        }
    }
}

static b8 values_create(MATERIAL* m, const MATERIAL_CONFIG* config, const MATERIAL_SHADER_INFO* info, const char* const* texture_names) {
    const u32 size = material_shader_data_size(info);
    if (!material_buffer_acquire(&state_ptr->values, size, &m->place)) {
        PRINT_ERROR("There is no room left for the values of material '%s'.", m->name);
        return false;
    }
    // Its textures get their numbers with the next upload.
    state_ptr->textures_revision = 0;

    u8* data = yallocate_aligned(size, 16, MEMORY_TAG_MATERIAL_INSTANCE);
    material_shader_defaults_write(info, data);
    u32 flags = (config->alpha == MATERIAL_ALPHA_BLEND ? MATERIAL_FLAG_BLEND : 0) | (config->has_outline_color ? MATERIAL_FLAG_OUTLINE_COLOR : 0);
    for (u32 i = 0; i < info->texture_count; ++i) {
        if (texture_names[i][0]) flags |= 1u << i;
    }
    if (is_custom(m)) {
        custom_values_check(config, info);
        for (u32 i = 0; i < info->value_count; ++i) {
            const MATERIAL_SHADER_VALUE* value = &info->values[i];
            const MATERIAL_CUSTOM_VALUE* custom = custom_value_find(config, value->name);
            if (custom && custom->number_count == value->numbers_per_element * value->element_count) material_shader_value_write(value, custom->numbers, data);
        }
    } else {
        for (u32 i = 0; i < sizeof(config_values) / sizeof(config_values[0]); ++i) {
            const MATERIAL_SHADER_VALUE* value = material_shader_value_find(info, config_values[i].name);
            f64 numbers[4];
            for (u32 n = 0; n < config_values[i].count; ++n) numbers[n] = ((const f32*)((const u8*)config + config_values[i].offset))[n];
            if (value && value->numbers_per_element == config_values[i].count) material_shader_value_write(value, numbers, data);
        }
        const char* occlusion_map = config->map_names[MATERIAL_MAP_OCCLUSION];
        if (occlusion_map[0] && strings_equal(occlusion_map, config->map_names[MATERIAL_MAP_METALLIC_ROUGHNESS])) {
            flags = (flags & ~(1u << MATERIAL_MAP_OCCLUSION)) | MATERIAL_FLAG_OCCLUSION_PACKED;
        }
    }
    ycopy_memory(data + info->alpha_cutoff_offset, &config->alpha_cutoff, sizeof(f32));
    ycopy_memory(data + info->flags_offset, &flags, sizeof(flags));
    m->is_outline_own = config->outline >= 0.0f;
    const Vector4 outline = {{{config->outline_color.x, config->outline_color.y, config->outline_color.z, YMAX(config->outline, 0.0f)}}};
    ycopy_memory(data + info->outline_offset, &outline, sizeof(outline));
    material_buffer_write(&state_ptr->values, m->place, 0, data, size);
    yfree(data);
    return true;
}

static void maps_release(MATERIAL* m) {
    for (u32 i = 0; i < m->map_count; ++i) {
        texture_release(m->textures[i]);
        m->textures[i] = (TEXTURE_HANDLE){0};
        renderer_texture_map_resources_release(&m->maps[i]);
    }
    yzero_memory(m->maps, sizeof(m->maps));
    m->map_count = 0;
}

// Gives back what material_bind() took. No picture may be drawn with it any more.
static void material_unbind(MATERIAL* m) {
    // Its shader may go too, and then nothing may still be drawn with it.
    if (m->is_ready && m->config) state_ptr->revision++;
    m->is_ready = false;
    if (!m->is_bound) return;
    const MATERIAL_SHADER_VERSION* version = version_get(m);
    maps_release(m);
    if (m->shadow_internal_id != INVALID_ID) {
        renderer_shader_instance_resources_free_unused(shader_system_get_by_id(material_shadow_shader_get(version, m->variant)->id), m->shadow_internal_id);
    }
    if (m->pick_internal_id != INVALID_ID) {
        renderer_shader_instance_resources_free_unused(shader_system_get_by_id(version->pick.id), m->pick_internal_id);
    }
    if (m->internal_id != INVALID_ID) {
        renderer_shader_instance_resources_free_unused(shader_system_get_by_id(m->shader_id), m->internal_id);
    }
    material_buffer_release(&state_ptr->values, m->place, material_shader_data_size(&version->info));
    m->internal_id = INVALID_ID;
    m->shadow_internal_id = INVALID_ID;
    m->pick_internal_id = INVALID_ID;
    m->render_frame_number = INVALID_ID;
    m->shadow_frame_number = INVALID_ID;
    m->pick_frame_number = INVALID_ID;
    m->has_vertex = false;
    m->is_picture = false;
    m->has_outline = false;
    m->is_outline_pending = false;
    m->has_animated_shadow = false;
    move_max_update(m, 0);
    m->is_bound = false;
}

// Gives a material its textures and values, in the way that its shader has them. False if something ran out.
static b8 material_bind(MATERIAL* m, const MATERIAL_CONFIG* config) {
    const MATERIAL_SHADER_VERSION* version = version_get(m);
    const b8 is_picture = version->info.is_picture;
    if (m->shader_id != state_ptr->ui_shader_id) m->shader_id = version->world_shader;
    // The passes over the picture have instances of their own.
    SHADER* shader = is_picture ? 0 : shader_system_get_by_id(m->shader_id);

    const char* names[MATERIAL_MAX_TEXTURES];
    TEXTURE_MAP* maps[MATERIAL_MAX_TEXTURES];
    b8 result = true;
    for (u32 i = 0; i < version->info.texture_count && result; ++i) {
        const MATERIAL_CUSTOM_VALUE* custom = is_custom(m) ? custom_value_find(config, version->info.textures[i].name) : 0;
        // The built-in shader has its textures in the order of E_MATERIAL_MAP.
        names[i] = !is_custom(m) ? config->map_names[i] : (custom ? custom->texture_name : "");
        maps[i] = &m->maps[i];
        m->map_count = i + 1;
        result = map_create(maps[i], &m->textures[i], version->info.textures[i].use, names[i], m->name);
    }
    if (!result || (!is_picture && !renderer_shader_instance_resources_acquire(shader, maps, &m->internal_id))) {
        PRINT_ERROR("Failed to acquire renderer resources for material '%s'.", m->name);
        maps_release(m);
        m->internal_id = INVALID_ID;
        return false;
    }
    if (!values_create(m, config, &version->info, names)) {
        if (!is_picture) renderer_shader_instance_resources_free_unused(shader, m->internal_id);
        maps_release(m);
        m->internal_id = INVALID_ID;
        return false;
    }
    m->is_bound = true;
    m->has_vertex = version->info.has_vertex;
    m->is_picture = is_picture;
    m->has_animated_shadow = version->info.uses_time && !is_picture && material_has_own_shadow(m);
    move_max_update(m, &version->info);
    return true;
}

// The material's instance of another of its shaders, or INVALID_ID if there is no room.
static u32 instance_acquire(MATERIAL* m, u32 shader) {
    TEXTURE_MAP* maps[MATERIAL_MAX_TEXTURES];
    for (u32 i = 0; i < m->map_count; ++i) maps[i] = &m->maps[i];
    u32 instance = INVALID_ID;
    return renderer_shader_instance_resources_acquire(shader_system_get_by_id(shader), maps, &instance) ? instance : INVALID_ID;
}

// Whether a material can be drawn now. Its shadows get their resources here, because only now is there surely a shader.
static void readiness_update(MATERIAL* m) {
    if (m->is_ready || !m->is_bound || material_shader_status_get(m->material_shader, m->variant) != RHI_SHADER_READY) return;
    const MATERIAL_SHADER_VERSION* version = version_get(m);
    const u32 shadow_shader = material_shadow_shader_get(version, m->variant)->id;
    if (material_has_own_shadow(m) && shadow_shader != INVALID_ID) {
        m->shadow_internal_id = instance_acquire(m, shadow_shader);
        if (m->shadow_internal_id == INVALID_ID) PRINT_WARNING("Material '%s' has no shadows: there are no resources left.", m->name);
    }
    if (version->pick.id != INVALID_ID) {
        m->pick_internal_id = instance_acquire(m, version->pick.id);
        if (m->pick_internal_id == INVALID_ID) PRINT_WARNING("What has material '%s' can't be picked: there are no resources left.", m->name);
    }
    m->is_ready = true;
    state_ptr->revision++;
    if (material_has_own_shadow(m)) state_ptr->shadow_revision++;
}

// The outline's shader is only asked for when there is an outline, which can also start later.
static void outline_update(MATERIAL* m) {
    const b8 is_wanted = m->is_ready && m->outline_width > 0.0f && m->material_shader != INVALID_ID;
    m->is_outline_pending = false;
    b8 has_outline = is_wanted && m->has_outline;
    if (is_wanted && !has_outline) {
        const u32 variant = m->variant | SHADER_VARIANT_OUTLINE;
        if (!m->has_outline_variant) material_shader_variant_acquire(m->material_shader, variant);
        m->has_outline_variant = true;
        const E_RHI_SHADER_STATUS status = material_shader_status_get(m->material_shader, variant);
        m->is_outline_pending = status == RHI_SHADER_PENDING;
        has_outline = status == RHI_SHADER_READY;
    }
    if (m->has_outline == has_outline) return;
    m->has_outline = has_outline;
    state_ptr->revision++;
}

void material_system_update(void) {
    if (!state_ptr) return;
    // Starts again every hour, or the numbers would get too coarse. Pictures always show the same moment.
    state_ptr->time = fixed_time >= 0.0f ? fixed_time : engine_pictures_get() ? 10.0f : (f32)fmod(platform_get_absolute_time(), 3600.0);

    const u64 old_revision = state_ptr->revision;
    const u32 changed_shaders = material_shaders_update();
    if (changed_shaders) renderer_device_wait_idle();
    for (u32 shader = 0; shader < MATERIAL_SHADERS_MAX; ++shader) {
        if (!(changed_shaders & (1u << shader))) continue;
        for (u32 i = 0; i < state_ptr->registered_end; ++i) {
            MATERIAL* m = &state_ptr->registered_materials[i];
            if (m->id != INVALID_ID && m->material_shader == shader) material_unbind(m);
        }
        material_shader_swap(shader);
        for (u32 i = 0; i < state_ptr->registered_end; ++i) {
            MATERIAL* m = &state_ptr->registered_materials[i];
            if (m->id != INVALID_ID && m->material_shader == shader) material_bind(m, m->config);
        }
        state_ptr->revision++;
        state_ptr->shadow_revision++;
    }

    state_ptr->has_animated_shadows = false;
    for (u32 i = 0; i < state_ptr->registered_end; ++i) {
        MATERIAL* m = &state_ptr->registered_materials[i];
        if (m->id == INVALID_ID) continue;
        readiness_update(m);
        outline_update(m);
        state_ptr->has_animated_shadows |= m->is_ready && m->has_animated_shadow;
    }
    // For programs that only draw when something changes, and camera textures.
    if (state_ptr->revision != old_revision) engine_request_redraw();
}
//END Binding a material to a version of its shader

static void material_clear(MATERIAL* m) {
    *m = (MATERIAL){.id = INVALID_ID, .generation = INVALID_ID, .shader_id = INVALID_ID, .material_shader = INVALID_ID, .internal_id = INVALID_ID,
                    .shadow_internal_id = INVALID_ID, .pick_internal_id = INVALID_ID, .render_frame_number = INVALID_ID, .shadow_frame_number = INVALID_ID,
                    .pick_frame_number = INVALID_ID};
}

static b8 load_material(const MATERIAL_CONFIG* config, MATERIAL* m) {
    material_clear(m);
    string_ncopy(m->name, config->name, MATERIAL_NAME_MAX_LENGTH - 1);

    if (config->shader_name && strings_equal(config->shader_name, "shader.builtin.ui")) {
        m->shader_id = state_ptr->ui_shader_id;
        m->is_ready = material_bind(m, config);
        return m->is_ready;
    }

    m->alpha = config->alpha;
    m->variant = (config->alpha == MATERIAL_ALPHA_CUTOUT ? SHADER_VARIANT_CUTOUT : 0) | (config->double_sided ? SHADER_VARIANT_DOUBLE_SIDED : 0);
    const b8 is_builtin = !material_config_is_custom(config);
    const E_MATERIAL_LOOK look = is_builtin && config->look == MATERIAL_LOOK_OF_SHADER ? engine_material_look_get() : config->look;
    if (is_builtin && (look == MATERIAL_LOOK_OF_SHADER || look == MATERIAL_LOOK_PBR)) {
        m->material_shader = MATERIAL_SHADER_BUILTIN;
        if (!material_bind(m, config)) return false;
        readiness_update(m);
        outline_update(m);
        return true;
    }

    // Without a shader that works, it is drawn like the default material until there is one.
    m->material_shader = material_shader_acquire(is_builtin ? MATERIAL_SHADER_BUILTIN_PATH : config->shader_name, look, m->variant);
    m->config = material_config_copy(config);
    if (material_shader_get(m->material_shader) && material_bind(m, m->config)) {
        readiness_update(m);
        outline_update(m);
    }
    return true;
}

// Frees what no picture is drawn with any more.
static void destroy_material(MATERIAL* m) {
    material_unbind(m);
    if (m->material_shader != INVALID_ID && m->has_outline_variant) material_shader_release(m->material_shader, m->variant | SHADER_VARIANT_OUTLINE);
    if (m->material_shader != INVALID_ID) material_shader_release(m->material_shader, m->variant);
    if (m->config) {
        material_config_free(m->config);
        yfree(m->config);
    }
    material_clear(m);
}

static b8 fixed_material_create(MATERIAL* m, const char* name, Vector4 albedo) {
    MATERIAL_CONFIG config = material_config_default();
    config.shader_name = MATERIAL_SHADER_BUILTIN_NAME;
    config.albedo = albedo;
    // What others are drawn with until they are ready can't be late itself.
    config.look = MATERIAL_LOOK_PBR;
    string_ncopy(config.name, name, MATERIAL_NAME_MAX_LENGTH - 1);
    return load_material(&config, m);
}
